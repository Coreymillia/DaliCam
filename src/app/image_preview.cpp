/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#include "image_preview.h"

#include <algorithm>
#include <cmath>
#include <csetjmp>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <string>
#include <system_error>
#include <vector>

#include <jpeglib.h>
#include <png.h>

namespace app {
namespace {

constexpr std::size_t kPreviewCacheCapacity = 12;

struct DecodedImage {
    int width{0};
    int height{0};
    int orientation{1};
    std::vector<std::uint8_t> rgb;
};

struct PreviewCacheEntry {
    std::string path;
    std::filesystem::file_time_type modified_at{};
    int canvas_width{0};
    int canvas_height{0};
    std::vector<std::uint8_t> pixels;
};

std::mutex& preview_cache_mutex() {
    static std::mutex mutex;
    return mutex;
}

std::vector<PreviewCacheEntry>& preview_cache() {
    static std::vector<PreviewCacheEntry> cache;
    return cache;
}

struct JpegErrorManager {
    jpeg_error_mgr base{};
    jmp_buf jump{};
    char message[JMSG_LENGTH_MAX]{};
};

void jpeg_error_exit(j_common_ptr cinfo) {
    auto* error_manager = reinterpret_cast<JpegErrorManager*>(cinfo->err);
    (*cinfo->err->format_message)(cinfo, error_manager->message);
    longjmp(error_manager->jump, 1);
}

std::uint16_t read_u16(const unsigned char* data, bool little_endian) {
    if (little_endian) {
        return static_cast<std::uint16_t>(data[0] | (data[1] << 8));
    }
    return static_cast<std::uint16_t>((data[0] << 8) | data[1]);
}

std::uint32_t read_u32(const unsigned char* data, bool little_endian) {
    if (little_endian) {
        return static_cast<std::uint32_t>(data[0]) |
               (static_cast<std::uint32_t>(data[1]) << 8) |
               (static_cast<std::uint32_t>(data[2]) << 16) |
               (static_cast<std::uint32_t>(data[3]) << 24);
    }
    return (static_cast<std::uint32_t>(data[0]) << 24) |
           (static_cast<std::uint32_t>(data[1]) << 16) |
           (static_cast<std::uint32_t>(data[2]) << 8) |
           static_cast<std::uint32_t>(data[3]);
}

int parse_exif_orientation(const unsigned char* exif_data, std::size_t length) {
    if (!exif_data || length < 14 || std::memcmp(exif_data, "Exif\0\0", 6) != 0) {
        return 1;
    }

    const unsigned char* tiff = exif_data + 6;
    const std::size_t tiff_length = length - 6;
    if (tiff_length < 8) {
        return 1;
    }

    bool little_endian = false;
    if (tiff[0] == 'I' && tiff[1] == 'I') {
        little_endian = true;
    }
    else if (tiff[0] == 'M' && tiff[1] == 'M') {
        little_endian = false;
    }
    else {
        return 1;
    }

    if (read_u16(tiff + 2, little_endian) != 42) {
        return 1;
    }

    const std::uint32_t ifd_offset = read_u32(tiff + 4, little_endian);
    if (ifd_offset > tiff_length - 2) {
        return 1;
    }

    const std::uint16_t entry_count = read_u16(tiff + ifd_offset, little_endian);
    for (std::uint16_t index = 0; index < entry_count; ++index) {
        const std::size_t entry_offset = static_cast<std::size_t>(ifd_offset) + 2U +
                                         static_cast<std::size_t>(index) * 12U;
        if (entry_offset + 12U > tiff_length) {
            break;
        }
        const unsigned char* entry = tiff + entry_offset;
        const std::uint16_t tag = read_u16(entry, little_endian);
        const std::uint16_t type = read_u16(entry + 2, little_endian);
        const std::uint32_t count = read_u32(entry + 4, little_endian);
        if (tag == 0x0112 && type == 3 && count >= 1) {
            const std::uint16_t value = read_u16(entry + 8, little_endian);
            if (value >= 1 && value <= 8) {
                return static_cast<int>(value);
            }
            return 1;
        }
    }
    return 1;
}

int jpeg_exif_orientation(jpeg_saved_marker_ptr marker) {
    while (marker) {
        if (marker->marker == JPEG_APP0 + 1 && marker->data_length >= 6) {
            const int orientation = parse_exif_orientation(marker->data, marker->data_length);
            if (orientation != 1) {
                return orientation;
            }
        }
        marker = marker->next;
    }
    return 1;
}

void oriented_dimensions(int width,
                         int height,
                         int orientation,
                         int& oriented_width,
                         int& oriented_height) {
    if (orientation >= 5 && orientation <= 8) {
        oriented_width = height;
        oriented_height = width;
    }
    else {
        oriented_width = width;
        oriented_height = height;
    }
}

int choose_jpeg_scale_denominator(int oriented_width,
                                  int oriented_height,
                                  int canvas_width,
                                  int canvas_height) {
    if (oriented_width <= 0 || oriented_height <= 0) {
        return 1;
    }
    const double desired_scale = std::min(static_cast<double>(canvas_width) / oriented_width,
                                          static_cast<double>(canvas_height) / oriented_height);
    if (desired_scale >= 1.0) {
        return 1;
    }
    int denominator = 1;
    for (const int candidate : {2, 4, 8}) {
        if (1.0 / static_cast<double>(candidate) >= desired_scale) {
            denominator = candidate;
        }
    }
    return denominator;
}

bool decode_jpeg(const std::filesystem::path& path,
                 int canvas_width,
                 int canvas_height,
                 DecodedImage& image,
                 std::string& error) {
    FILE* file = std::fopen(path.c_str(), "rb");
    if (!file) {
        error = "Unable to open JPEG image";
        return false;
    }

    jpeg_decompress_struct cinfo{};
    JpegErrorManager error_manager{};
    cinfo.err = jpeg_std_error(&error_manager.base);
    error_manager.base.error_exit = jpeg_error_exit;

    if (setjmp(error_manager.jump) != 0) {
        error = std::string("JPEG decode failed: ") +
                (error_manager.message[0] ? error_manager.message : "unknown error");
        jpeg_destroy_decompress(&cinfo);
        std::fclose(file);
        return false;
    }

    jpeg_create_decompress(&cinfo);
    jpeg_stdio_src(&cinfo, file);
    jpeg_save_markers(&cinfo, JPEG_APP0 + 1, 0xFFFF);
    jpeg_read_header(&cinfo, TRUE);

    const int orientation = jpeg_exif_orientation(cinfo.marker_list);
    int oriented_width = 0;
    int oriented_height = 0;
    oriented_dimensions(static_cast<int>(cinfo.image_width),
                        static_cast<int>(cinfo.image_height),
                        orientation,
                        oriented_width,
                        oriented_height);

    cinfo.out_color_space = JCS_RGB;
    cinfo.scale_num = 1;
    cinfo.scale_denom = choose_jpeg_scale_denominator(oriented_width,
                                                      oriented_height,
                                                      canvas_width,
                                                      canvas_height);
    jpeg_start_decompress(&cinfo);

    if (cinfo.output_width == 0 || cinfo.output_height == 0 || cinfo.output_components != 3) {
        error = "JPEG decode produced an unsupported pixel format";
        jpeg_destroy_decompress(&cinfo);
        std::fclose(file);
        return false;
    }

    image.width = static_cast<int>(cinfo.output_width);
    image.height = static_cast<int>(cinfo.output_height);
    image.orientation = orientation;
    const std::size_t row_stride = static_cast<std::size_t>(image.width) * 3U;
    image.rgb.assign(row_stride * static_cast<std::size_t>(image.height), 0);

    while (cinfo.output_scanline < cinfo.output_height) {
        JSAMPROW row =
            image.rgb.data() + static_cast<std::size_t>(cinfo.output_scanline) * row_stride;
        jpeg_read_scanlines(&cinfo, &row, 1);
    }

    jpeg_finish_decompress(&cinfo);
    jpeg_destroy_decompress(&cinfo);
    std::fclose(file);
    return true;
}

bool decode_png(const std::filesystem::path& path, DecodedImage& image, std::string& error) {
    png_image png{};
    png.version = PNG_IMAGE_VERSION;
    if (!png_image_begin_read_from_file(&png, path.c_str())) {
        error = std::string("PNG decode failed: ") + (png.message[0] ? png.message : "invalid PNG");
        return false;
    }

    png.format = PNG_FORMAT_RGBA;
    std::vector<std::uint8_t> rgba(PNG_IMAGE_SIZE(png));
    if (!png_image_finish_read(&png, nullptr, rgba.data(), 0, nullptr)) {
        error = std::string("PNG decode failed: ") + (png.message[0] ? png.message : "decode error");
        png_image_free(&png);
        return false;
    }

    image.width = static_cast<int>(png.width);
    image.height = static_cast<int>(png.height);
    image.orientation = 1;
    const std::size_t pixel_count = static_cast<std::size_t>(image.width) *
                                    static_cast<std::size_t>(image.height);
    image.rgb.resize(pixel_count * 3U);
    for (std::size_t index = 0; index < pixel_count; ++index) {
        const auto* src = rgba.data() + index * 4U;
        const int alpha = src[3];
        auto* dst = image.rgb.data() + index * 3U;
        dst[0] = static_cast<std::uint8_t>((static_cast<int>(src[0]) * alpha + 127) / 255);
        dst[1] = static_cast<std::uint8_t>((static_cast<int>(src[1]) * alpha + 127) / 255);
        dst[2] = static_cast<std::uint8_t>((static_cast<int>(src[2]) * alpha + 127) / 255);
    }
    png_image_free(&png);
    return true;
}

enum class ImageFormat {
    Unknown,
    Jpeg,
    Png,
};

ImageFormat detect_image_format(const std::filesystem::path& path, std::string& error) {
    std::ifstream input(path, std::ios::binary);
    if (!input) {
        error = "Unable to open image";
        return ImageFormat::Unknown;
    }
    unsigned char signature[8]{};
    input.read(reinterpret_cast<char*>(signature), sizeof(signature));
    const auto count = input.gcount();
    if (count >= 3 && signature[0] == 0xFF && signature[1] == 0xD8 && signature[2] == 0xFF) {
        return ImageFormat::Jpeg;
    }
    if (count >= 8 && png_sig_cmp(signature, 0, 8) == 0) {
        return ImageFormat::Png;
    }
    error = "Unsupported image format (expected JPEG or PNG)";
    return ImageFormat::Unknown;
}

void map_oriented_pixel(int orientation,
                        int x,
                        int y,
                        int raw_width,
                        int raw_height,
                        int& sx,
                        int& sy) {
    switch (orientation) {
        case 2:
            sx = raw_width - 1 - x;
            sy = y;
            break;
        case 3:
            sx = raw_width - 1 - x;
            sy = raw_height - 1 - y;
            break;
        case 4:
            sx = x;
            sy = raw_height - 1 - y;
            break;
        case 5:
            sx = y;
            sy = x;
            break;
        case 6:
            sx = y;
            sy = raw_height - 1 - x;
            break;
        case 7:
            sx = raw_width - 1 - y;
            sy = raw_height - 1 - x;
            break;
        case 8:
            sx = raw_width - 1 - y;
            sy = x;
            break;
        default:
            sx = x;
            sy = y;
            break;
    }
}

void sample_rgb(const DecodedImage& image, int x, int y, std::uint8_t& r, std::uint8_t& g, std::uint8_t& b) {
    const std::size_t index = (static_cast<std::size_t>(y) * static_cast<std::size_t>(image.width) +
                               static_cast<std::size_t>(x)) *
                              3U;
    r = image.rgb[index + 0];
    g = image.rgb[index + 1];
    b = image.rgb[index + 2];
}

bool render_decoded_preview(const DecodedImage& image,
                            int canvas_width,
                            int canvas_height,
                            std::vector<std::uint8_t>& buffer,
                            std::string& error) {
    if (image.width <= 0 || image.height <= 0 || image.rgb.empty()) {
        error = "Image contains no pixels";
        return false;
    }

    int oriented_width = 0;
    int oriented_height = 0;
    oriented_dimensions(image.width, image.height, image.orientation, oriented_width, oriented_height);

    double scale = std::min(static_cast<double>(canvas_width) / oriented_width,
                            static_cast<double>(canvas_height) / oriented_height);
    if (scale > 1.0) {
        scale = 1.0;
    }
    const int destination_width = std::clamp(
        static_cast<int>(std::lround(static_cast<double>(oriented_width) * scale)),
        1,
        canvas_width);
    const int destination_height = std::clamp(
        static_cast<int>(std::lround(static_cast<double>(oriented_height) * scale)),
        1,
        canvas_height);
    const int destination_x = (canvas_width - destination_width) / 2;
    const int destination_y = (canvas_height - destination_height) / 2;

    const std::size_t canvas_pixel_count =
        static_cast<std::size_t>(canvas_width) * static_cast<std::size_t>(canvas_height);
    buffer.assign(canvas_pixel_count * 4U, 0);
    for (std::size_t i = 0; i < canvas_pixel_count; ++i) {
        buffer[i * 4U + 3U] = 0xFFU;
    }

    const int samples_x = std::clamp(
        static_cast<int>(std::ceil(static_cast<double>(oriented_width) / destination_width)),
        1,
        4);
    const int samples_y = std::clamp(
        static_cast<int>(std::ceil(static_cast<double>(oriented_height) / destination_height)),
        1,
        4);

    for (int dy = 0; dy < destination_height; ++dy) {
        for (int dx = 0; dx < destination_width; ++dx) {
            int sum_r = 0;
            int sum_g = 0;
            int sum_b = 0;
            int count = 0;
            for (int sample_y = 0; sample_y < samples_y; ++sample_y) {
                const double source_y =
                    (static_cast<double>(dy) +
                     (static_cast<double>(sample_y) + 0.5) / samples_y) *
                    oriented_height / destination_height;
                const int clamped_y =
                    std::clamp(static_cast<int>(source_y), 0, oriented_height - 1);
                for (int sample_x = 0; sample_x < samples_x; ++sample_x) {
                    const double source_x =
                        (static_cast<double>(dx) +
                         (static_cast<double>(sample_x) + 0.5) / samples_x) *
                        oriented_width / destination_width;
                    const int clamped_x =
                        std::clamp(static_cast<int>(source_x), 0, oriented_width - 1);
                    int raw_x = 0;
                    int raw_y = 0;
                    map_oriented_pixel(image.orientation,
                                       clamped_x,
                                       clamped_y,
                                       image.width,
                                       image.height,
                                       raw_x,
                                       raw_y);
                    std::uint8_t r = 0;
                    std::uint8_t g = 0;
                    std::uint8_t b = 0;
                    sample_rgb(image, raw_x, raw_y, r, g, b);
                    sum_r += r;
                    sum_g += g;
                    sum_b += b;
                    ++count;
                }
            }
            const std::size_t destination_index =
                (static_cast<std::size_t>(destination_y + dy) * static_cast<std::size_t>(canvas_width) +
                 static_cast<std::size_t>(destination_x + dx)) *
                4U;
            buffer[destination_index + 0U] = static_cast<std::uint8_t>(sum_b / count);
            buffer[destination_index + 1U] = static_cast<std::uint8_t>(sum_g / count);
            buffer[destination_index + 2U] = static_cast<std::uint8_t>(sum_r / count);
            buffer[destination_index + 3U] = 0xFFU;
        }
    }
    return true;
}

} // namespace

bool render_letterboxed_preview(const std::filesystem::path& input_image,
                                int canvas_width,
                                int canvas_height,
                                std::vector<uint8_t>& buffer,
                                std::string& error) {
    error.clear();

    if (canvas_width <= 0 || canvas_height <= 0) {
        error = "Invalid preview dimensions";
        return false;
    }

    std::error_code filesystem_error;
    const auto modified_at = std::filesystem::last_write_time(input_image, filesystem_error);
    if (filesystem_error) {
        error = "Unable to read image metadata: " + filesystem_error.message();
        return false;
    }

    const std::string cache_key = input_image.lexically_normal().string();
    {
        std::lock_guard<std::mutex> lock(preview_cache_mutex());
        for (const auto& entry : preview_cache()) {
            if (entry.path == cache_key && entry.modified_at == modified_at &&
                entry.canvas_width == canvas_width && entry.canvas_height == canvas_height &&
                entry.pixels.size() ==
                    static_cast<std::size_t>(canvas_width) * static_cast<std::size_t>(canvas_height) * 4U) {
                buffer = entry.pixels;
                return true;
            }
        }
    }

    const ImageFormat format = detect_image_format(input_image, error);
    if (format == ImageFormat::Unknown) {
        return false;
    }

    DecodedImage decoded;
    const bool decoded_ok = format == ImageFormat::Jpeg
                                ? decode_jpeg(input_image, canvas_width, canvas_height, decoded, error)
                                : decode_png(input_image, decoded, error);
    if (!decoded_ok) {
        return false;
    }

    if (!render_decoded_preview(decoded, canvas_width, canvas_height, buffer, error)) {
        return false;
    }

    {
        std::lock_guard<std::mutex> lock(preview_cache_mutex());
        auto& cache = preview_cache();
        auto existing = std::find_if(cache.begin(), cache.end(), [&](const PreviewCacheEntry& entry) {
            return entry.path == cache_key && entry.canvas_width == canvas_width &&
                   entry.canvas_height == canvas_height;
        });
        if (existing != cache.end()) {
            existing->modified_at = modified_at;
            existing->pixels = buffer;
        }
        else {
            if (cache.size() >= kPreviewCacheCapacity) {
                cache.erase(cache.begin());
            }
            PreviewCacheEntry entry;
            entry.path = cache_key;
            entry.modified_at = modified_at;
            entry.canvas_width = canvas_width;
            entry.canvas_height = canvas_height;
            entry.pixels = buffer;
            cache.push_back(std::move(entry));
        }
    }

    return true;
}

} // namespace app
