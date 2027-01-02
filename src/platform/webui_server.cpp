/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#include "webui_server.h"

#include "camera_capture.h"
#include "../app/adventure_image.h"
#include "../app/autobot_config.h"
#include "../app/autobot_engine.h"
#include "../app/autobot_groq_quota.h"
#include "../app/autobot_quota.h"
#include "../app/autobot_trivia.h"
#include "../app/chat_client.h"
#include "../app/gemini_client.h"
#include "../app/gemini_video_client.h"
#include "../app/listing_client.h"
#include "../app/meta_client.h"
#include "../app/meta_video_client.h"
#include "../app/openai_client.h"
#include "../app/paths.h"
#include "../app/pixeljoy_client.h"
#include "../app/prompt_presets.h"
#include "../app/settings.h"
#include "../app/word_games.h"
#include "../app/sync_state.h"
#include "autobot_store.h"
#include "chat_store.h"
#include "listings_store.h"
#include "video_store.h"
#include "webui_auth.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cctype>
#include <cerrno>
#include <chrono>
#include <cmath>
#include <csetjmp>
#include <cstdint>
#include <cstdio>
#include <ctime>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <limits>
#include <map>
#include <optional>
#include <poll.h>
#include <sstream>
#include <string>
#include <string_view>
#include <unordered_map>

#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <unistd.h>

#include <jpeglib.h>
#include <png.h>

namespace platform::webui {
namespace {

constexpr std::size_t kRequestLimit = 32 * 1024 * 1024;
constexpr std::size_t kHeaderLimit = 64 * 1024;
constexpr std::size_t kBufferSize = 8 * 1024;
constexpr std::int64_t kSessionLifetimeSeconds = 12 * 60 * 60;
constexpr int kMaxLoginFailures = 5;
constexpr std::int64_t kLoginBlockSeconds = 30;
constexpr std::size_t kMaxPasswordLength = 128;

std::string lowercase(std::string value) {
    std::transform(value.begin(), value.end(), value.begin(), [](unsigned char ch) {
        return static_cast<char>(std::tolower(ch));
    });
    return value;
}

std::string trim(std::string value) {
    auto not_space = [](unsigned char ch) {
        return !std::isspace(ch);
    };

    value.erase(value.begin(), std::find_if(value.begin(), value.end(), not_space));
    value.erase(std::find_if(value.rbegin(), value.rend(), not_space).base(), value.end());
    return value;
}

std::string normalize_hex_color(std::string value) {
    value = lowercase(trim(std::move(value)));
    if (!value.empty() && value.front() == '#') {
        value.erase(value.begin());
    }
    if (value.size() != 6) {
        return "ff0000";
    }
    for (const char ch : value) {
        if (!std::isxdigit(static_cast<unsigned char>(ch))) {
            return "ff0000";
        }
    }
    return value;
}

bool parse_uint32(const std::string& text, std::uint32_t& value) {
    const auto normalized = trim(text);
    if (normalized.empty()) {
        return false;
    }

    try {
        std::size_t consumed = 0;
        const auto parsed = std::stoul(normalized, &consumed, 10);
        if (consumed != normalized.size()) {
            return false;
        }
        if (parsed > std::numeric_limits<std::uint32_t>::max()) {
            return false;
        }
        value = static_cast<std::uint32_t>(parsed);
        return true;
    }
    catch (...) {
        return false;
    }
}

struct StorageCleanupResult {
    std::size_t files{0};
    std::uintmax_t bytes{0};
};

std::uintmax_t directory_storage_bytes(const std::filesystem::path& directory,
                                       bool recursive) {
    if (directory.empty()) {
        return 0;
    }
    std::error_code error;
    if (!std::filesystem::exists(directory, error) || error) {
        return 0;
    }

    std::uintmax_t total = 0;
    const auto add_file = [&](const std::filesystem::directory_entry& entry) {
        std::error_code entry_error;
        if (!entry.is_regular_file(entry_error) || entry_error) {
            return;
        }
        const auto size = std::filesystem::file_size(entry.path(), entry_error);
        if (!entry_error) {
            total += size;
        }
    };

    if (recursive) {
        for (std::filesystem::recursive_directory_iterator it(
                 directory, std::filesystem::directory_options::skip_permission_denied, error),
             end;
             !error && it != end;
             it.increment(error)) {
            add_file(*it);
        }
    }
    else {
        for (std::filesystem::directory_iterator it(
                 directory, std::filesystem::directory_options::skip_permission_denied, error),
             end;
             !error && it != end;
             it.increment(error)) {
            add_file(*it);
        }
    }
    return total;
}

std::uintmax_t image_storage_bytes(const std::filesystem::path& directory) {
    if (directory.empty()) {
        return 0;
    }
    std::error_code error;
    if (!std::filesystem::exists(directory, error) || error) {
        return 0;
    }

    std::uintmax_t total = 0;
    for (std::filesystem::directory_iterator it(
             directory, std::filesystem::directory_options::skip_permission_denied, error),
         end;
         !error && it != end;
         it.increment(error)) {
        std::error_code entry_error;
        if (!it->is_regular_file(entry_error) || entry_error) {
            continue;
        }
        const auto extension = lowercase(it->path().extension().string());
        if (extension != ".jpg" && extension != ".jpeg" && extension != ".png") {
            continue;
        }
        const auto size = std::filesystem::file_size(it->path(), entry_error);
        if (!entry_error) {
            total += size;
        }
    }
    return total;
}

StorageCleanupResult clear_storage_files(const std::filesystem::path& directory,
                                         bool recursive,
                                         std::chrono::seconds minimum_age) {
    StorageCleanupResult result;
    if (directory.empty()) {
        return result;
    }
    std::error_code error;
    if (!std::filesystem::exists(directory, error) || error) {
        return result;
    }

    const auto now = std::filesystem::file_time_type::clock::now();
    const auto remove_entry = [&](const std::filesystem::directory_entry& entry) {
        std::error_code entry_error;
        if (!entry.is_regular_file(entry_error) || entry_error) {
            return;
        }
        if (minimum_age.count() > 0) {
            const auto modified = entry.last_write_time(entry_error);
            if (entry_error || now - modified < minimum_age) {
                return;
            }
        }
        const auto size = std::filesystem::file_size(entry.path(), entry_error);
        if (entry_error) {
            return;
        }
        std::error_code remove_error;
        if (std::filesystem::remove(entry.path(), remove_error) && !remove_error) {
            result.files += 1;
            result.bytes += size;
        }
    };

    if (recursive) {
        for (std::filesystem::recursive_directory_iterator it(
                 directory, std::filesystem::directory_options::skip_permission_denied, error),
             end;
             !error && it != end;
             it.increment(error)) {
            remove_entry(*it);
        }
    }
    else {
        for (std::filesystem::directory_iterator it(
                 directory, std::filesystem::directory_options::skip_permission_denied, error),
             end;
             !error && it != end;
             it.increment(error)) {
            remove_entry(*it);
        }
    }
    return result;
}

void remove_cached_thumbnail(const std::filesystem::path& cache_dir,
                             std::string_view source,
                             std::string_view filename) {
    if (cache_dir.empty() || source.empty() || filename.empty()) {
        return;
    }
    const auto thumbnail = cache_dir /
        (std::string(source) + "-" + std::string(filename) + ".thumb.png");
    std::error_code error;
    std::filesystem::remove(thumbnail, error);
}

constexpr std::chrono::minutes kTemporaryFileMinimumAge{10};

std::string url_decode(std::string_view text) {
    std::string output;
    output.reserve(text.size());

    for (std::size_t index = 0; index < text.size(); ++index) {
        const char ch = text[index];
        if (ch == '+') {
            output.push_back(' ');
            continue;
        }
        if (ch == '%' && index + 2 < text.size()) {
            const auto hex = text.substr(index + 1, 2);
            char* end = nullptr;
            const auto value = static_cast<char>(std::strtol(std::string(hex).c_str(), &end, 16));
            if (end != nullptr && *end == '\0') {
                output.push_back(value);
                index += 2;
                continue;
            }
        }
        output.push_back(ch);
    }

    return output;
}

std::unordered_map<std::string, std::string> parse_urlencoded_form(std::string_view body) {
    std::unordered_map<std::string, std::string> values;
    std::size_t start = 0;
    while (start <= body.size()) {
        const auto amp = body.find('&', start);
        const auto token = body.substr(start, amp == std::string_view::npos ? body.size() - start : amp - start);
        if (!token.empty()) {
            const auto equals = token.find('=');
            if (equals != std::string_view::npos) {
                const auto key = url_decode(token.substr(0, equals));
                const auto value = url_decode(token.substr(equals + 1));
                values.emplace(std::move(key), std::move(value));
            }
        }

        if (amp == std::string_view::npos) {
            break;
        }
        start = amp + 1;
    }
    return values;
}

std::optional<std::string> header_value(const ImageViewerServer::HttpRequest& request, std::string_view key) {
    const auto lowered = lowercase(std::string(key));
    for (const auto& [name, value] : request.headers) {
        if (lowercase(name) == lowered) {
            return value;
        }
    }
    return std::nullopt;
}

std::string cookie_value(const ImageViewerServer::HttpRequest& request, std::string_view name) {
    const auto cookie_header = header_value(request, "Cookie");
    if (!cookie_header) {
        return {};
    }
    std::size_t start = 0;
    while (start <= cookie_header->size()) {
        const auto semicolon = cookie_header->find(';', start);
        const auto part = cookie_header->substr(
            start,
            semicolon == std::string::npos ? std::string::npos : semicolon - start);
        const auto equals = part.find('=');
        if (equals != std::string::npos) {
            const auto key = trim(part.substr(0, equals));
            if (key == name) {
                return trim(part.substr(equals + 1));
            }
        }
        if (semicolon == std::string::npos) {
            break;
        }
        start = semicolon + 1;
    }
    return {};
}

std::string client_address_for_fd(int fd) {
    sockaddr_storage address{};
    socklen_t length = sizeof(address);
    if (::getpeername(fd, reinterpret_cast<sockaddr*>(&address), &length) != 0) {
        return "unknown";
    }
    char text[INET6_ADDRSTRLEN]{};
    if (address.ss_family == AF_INET) {
        const auto* ipv4 = reinterpret_cast<const sockaddr_in*>(&address);
        if (::inet_ntop(AF_INET, &ipv4->sin_addr, text, sizeof(text))) {
            return text;
        }
    }
    else if (address.ss_family == AF_INET6) {
        const auto* ipv6 = reinterpret_cast<const sockaddr_in6*>(&address);
        if (::inet_ntop(AF_INET6, &ipv6->sin6_addr, text, sizeof(text))) {
            return text;
        }
    }
    return "unknown";
}

std::string url_authority(std::string_view url) {
    const auto scheme = url.find("://");
    if (scheme == std::string_view::npos) {
        return {};
    }
    const auto start = scheme + 3;
    const auto end = url.find('/', start);
    return lowercase(std::string(url.substr(start, end == std::string_view::npos ? url.size() - start : end - start)));
}

std::string form_field(const std::unordered_map<std::string, std::string>& fields,
                       std::string_view key) {
    const auto it = fields.find(std::string(key));
    return it == fields.end() ? std::string() : it->second;
}

struct WebUICredentials {
    std::string salt;
    std::string hash;
};

std::filesystem::path webui_credentials_path(const std::filesystem::path& settings_path) {
    return settings_path.parent_path() / "webui-auth.ini";
}

WebUICredentials load_webui_credentials(const std::filesystem::path& path) {
    WebUICredentials credentials;
    std::ifstream input(path);
    if (!input) {
        return credentials;
    }
    std::string line;
    while (std::getline(input, line)) {
        line = trim(line);
        if (line.empty() || line.front() == '#' || line.front() == ';') {
            continue;
        }
        const auto separator = line.find('=');
        if (separator == std::string::npos) {
            continue;
        }
        const auto key = lowercase(trim(line.substr(0, separator)));
        const auto value = trim(line.substr(separator + 1));
        if (key == "password_salt") {
            credentials.salt = value;
        }
        else if (key == "password_hash") {
            credentials.hash = value;
        }
    }
    return credentials;
}

bool save_webui_credentials(const std::filesystem::path& path,
                            std::string_view salt,
                            std::string_view hash,
                            std::string& error) {
    error.clear();
    const auto parent = path.parent_path();
    if (!parent.empty()) {
        std::error_code filesystem_error;
        std::filesystem::create_directories(parent, filesystem_error);
        if (filesystem_error) {
            error = "could not create parent directory: " + filesystem_error.message();
            return false;
        }
    }
    std::ofstream output(path, std::ios::trunc);
    if (!output) {
        error = "could not open WebUI credentials file for writing";
        return false;
    }
    output << "[webui]\n";
    output << "password_salt=" << salt << '\n';
    output << "password_hash=" << hash << '\n';
    if (!output) {
        error = "failed while writing WebUI credentials file";
        return false;
    }
    output.close();
    (void) ::chmod(path.c_str(), S_IRUSR | S_IWUSR);
    return true;
}

constexpr int kThumbnailMaxSide = 320;
constexpr std::uint64_t kThumbnailMaxSourcePixels = 40'000'000ULL;

struct ThumbnailJpegError {
    jpeg_error_mgr base{};
    jmp_buf jump{};
    char message[JMSG_LENGTH_MAX]{};
};

void thumbnail_jpeg_error_exit(j_common_ptr cinfo) {
    auto* error_manager = reinterpret_cast<ThumbnailJpegError*>(cinfo->err);
    (*cinfo->err->format_message)(cinfo, error_manager->message);
    longjmp(error_manager->jump, 1);
}

bool decode_jpeg_for_thumbnail(const std::filesystem::path& path,
                               int& width,
                               int& height,
                               std::vector<std::uint8_t>& rgb,
                               std::string& error) {
    FILE* file = std::fopen(path.c_str(), "rb");
    if (!file) {
        error = "unable to open JPEG";
        return false;
    }
    jpeg_decompress_struct cinfo{};
    ThumbnailJpegError error_manager{};
    cinfo.err = jpeg_std_error(&error_manager.base);
    error_manager.base.error_exit = thumbnail_jpeg_error_exit;
    if (setjmp(error_manager.jump) != 0) {
        error = std::string("JPEG decode failed: ") +
                (error_manager.message[0] ? error_manager.message : "unknown error");
        jpeg_destroy_decompress(&cinfo);
        std::fclose(file);
        return false;
    }

    jpeg_create_decompress(&cinfo);
    jpeg_stdio_src(&cinfo, file);
    jpeg_read_header(&cinfo, TRUE);
    const int source_width = static_cast<int>(cinfo.image_width);
    const int source_height = static_cast<int>(cinfo.image_height);
    if (source_width <= 0 || source_height <= 0 ||
        static_cast<std::uint64_t>(source_width) * static_cast<std::uint64_t>(source_height) >
            kThumbnailMaxSourcePixels) {
        error = "JPEG dimensions are unsupported";
        jpeg_destroy_decompress(&cinfo);
        std::fclose(file);
        return false;
    }

    int denominator = 1;
    const int longest_side = std::max(source_width, source_height);
    for (const int candidate : {2, 4, 8}) {
        if (longest_side / candidate >= kThumbnailMaxSide) {
            denominator = candidate;
        }
    }
    cinfo.out_color_space = JCS_RGB;
    cinfo.scale_num = 1;
    cinfo.scale_denom = denominator;
    jpeg_start_decompress(&cinfo);
    if (cinfo.output_width == 0 || cinfo.output_height == 0 || cinfo.output_components != 3) {
        error = "JPEG decode produced an unsupported pixel format";
        jpeg_destroy_decompress(&cinfo);
        std::fclose(file);
        return false;
    }

    width = static_cast<int>(cinfo.output_width);
    height = static_cast<int>(cinfo.output_height);
    const std::size_t row_stride = static_cast<std::size_t>(width) * 3U;
    rgb.assign(row_stride * static_cast<std::size_t>(height), 0);
    while (cinfo.output_scanline < cinfo.output_height) {
        JSAMPROW row =
            rgb.data() + static_cast<std::size_t>(cinfo.output_scanline) * row_stride;
        jpeg_read_scanlines(&cinfo, &row, 1);
    }
    jpeg_finish_decompress(&cinfo);
    jpeg_destroy_decompress(&cinfo);
    std::fclose(file);
    return true;
}

bool decode_png_for_thumbnail(const std::filesystem::path& path,
                              int& width,
                              int& height,
                              std::vector<std::uint8_t>& rgb,
                              std::string& error) {
    png_image image{};
    image.version = PNG_IMAGE_VERSION;
    if (!png_image_begin_read_from_file(&image, path.c_str())) {
        error = std::string("PNG decode failed: ") + (image.message[0] ? image.message : "invalid PNG");
        return false;
    }
    if (image.width == 0 || image.height == 0 ||
        static_cast<std::uint64_t>(image.width) * static_cast<std::uint64_t>(image.height) >
            kThumbnailMaxSourcePixels) {
        error = "PNG dimensions are unsupported";
        png_image_free(&image);
        return false;
    }
    image.format = PNG_FORMAT_RGBA;
    std::vector<std::uint8_t> rgba(PNG_IMAGE_SIZE(image));
    if (!png_image_finish_read(&image, nullptr, rgba.data(), 0, nullptr)) {
        error = std::string("PNG decode failed: ") + (image.message[0] ? image.message : "decode error");
        png_image_free(&image);
        return false;
    }
    width = static_cast<int>(image.width);
    height = static_cast<int>(image.height);
    const std::size_t pixel_count =
        static_cast<std::size_t>(width) * static_cast<std::size_t>(height);
    rgb.resize(pixel_count * 3U);
    for (std::size_t index = 0; index < pixel_count; ++index) {
        const auto* src = rgba.data() + index * 4U;
        const int alpha = src[3];
        auto* dst = rgb.data() + index * 3U;
        dst[0] = static_cast<std::uint8_t>((static_cast<int>(src[0]) * alpha + 16 * (255 - alpha) + 127) / 255);
        dst[1] = static_cast<std::uint8_t>((static_cast<int>(src[1]) * alpha + 16 * (255 - alpha) + 127) / 255);
        dst[2] = static_cast<std::uint8_t>((static_cast<int>(src[2]) * alpha + 16 * (255 - alpha) + 127) / 255);
    }
    png_image_free(&image);
    return true;
}

bool decode_image_for_thumbnail(const std::filesystem::path& path,
                                int& width,
                                int& height,
                                std::vector<std::uint8_t>& rgb,
                                std::string& error) {
    std::ifstream input(path, std::ios::binary);
    if (!input) {
        error = "unable to open image";
        return false;
    }
    unsigned char signature[8]{};
    input.read(reinterpret_cast<char*>(signature), sizeof(signature));
    const auto count = input.gcount();
    if (count >= 3 && signature[0] == 0xFF && signature[1] == 0xD8 && signature[2] == 0xFF) {
        return decode_jpeg_for_thumbnail(path, width, height, rgb, error);
    }
    if (count >= 8 && png_sig_cmp(signature, 0, 8) == 0) {
        return decode_png_for_thumbnail(path, width, height, rgb, error);
    }
    error = "unsupported thumbnail image format";
    return false;
}

bool downscale_thumbnail(int source_width,
                         int source_height,
                         const std::vector<std::uint8_t>& source_rgb,
                         int& width,
                         int& height,
                         std::vector<std::uint8_t>& output_rgb) {
    if (source_width <= 0 || source_height <= 0 ||
        source_rgb.size() < static_cast<std::size_t>(source_width) * static_cast<std::size_t>(source_height) * 3U) {
        return false;
    }
    if (source_width <= kThumbnailMaxSide && source_height <= kThumbnailMaxSide) {
        width = source_width;
        height = source_height;
        output_rgb = source_rgb;
        return true;
    }
    const double scale = std::min(static_cast<double>(kThumbnailMaxSide) / source_width,
                                  static_cast<double>(kThumbnailMaxSide) / source_height);
    width = std::max(1, static_cast<int>(std::lround(static_cast<double>(source_width) * scale)));
    height = std::max(1, static_cast<int>(std::lround(static_cast<double>(source_height) * scale)));
    output_rgb.resize(static_cast<std::size_t>(width) * static_cast<std::size_t>(height) * 3U);
    for (int y = 0; y < height; ++y) {
        const int source_y = std::min(source_height - 1,
                                      static_cast<int>((static_cast<long long>(y) * source_height) / height));
        for (int x = 0; x < width; ++x) {
            const int source_x = std::min(source_width - 1,
                                          static_cast<int>((static_cast<long long>(x) * source_width) / width));
            const auto source_offset =
                (static_cast<std::size_t>(source_y) * static_cast<std::size_t>(source_width) +
                 static_cast<std::size_t>(source_x)) * 3U;
            const auto destination_offset =
                (static_cast<std::size_t>(y) * static_cast<std::size_t>(width) +
                 static_cast<std::size_t>(x)) * 3U;
            output_rgb[destination_offset] = source_rgb[source_offset];
            output_rgb[destination_offset + 1] = source_rgb[source_offset + 1];
            output_rgb[destination_offset + 2] = source_rgb[source_offset + 2];
        }
    }
    return true;
}

bool write_png_thumbnail(const std::filesystem::path& path,
                         int width,
                         int height,
                         const std::vector<std::uint8_t>& rgb,
                         std::string& error) {
    png_image image{};
    image.version = PNG_IMAGE_VERSION;
    image.width = static_cast<png_uint_32>(width);
    image.height = static_cast<png_uint_32>(height);
    image.format = PNG_FORMAT_RGB;
    if (!png_image_write_to_file(&image, path.c_str(), 0, rgb.data(), 0, nullptr)) {
        error = std::string("PNG thumbnail encode failed: ") +
                (image.message[0] ? image.message : "unknown error");
        return false;
    }
    return true;
}

std::optional<std::filesystem::path> ensure_thumbnail(const std::filesystem::path& cache_dir,
                                                      std::string_view cache_key,
                                                      const std::filesystem::path& source_path) {
    std::error_code error;
    std::filesystem::create_directories(cache_dir, error);
    if (error) {
        return std::nullopt;
    }
    const auto source_mtime = std::filesystem::last_write_time(source_path, error);
    if (error) {
        return std::nullopt;
    }
    const auto thumbnail_path = cache_dir / (std::string(cache_key) + ".thumb.png");
    if (std::filesystem::exists(thumbnail_path, error) && !error) {
        const auto thumbnail_mtime = std::filesystem::last_write_time(thumbnail_path, error);
        if (!error && thumbnail_mtime >= source_mtime &&
            std::filesystem::file_size(thumbnail_path, error) > 0 && !error) {
            return thumbnail_path;
        }
    }

    int source_width = 0;
    int source_height = 0;
    std::vector<std::uint8_t> rgb;
    std::string decode_error;
    if (!decode_image_for_thumbnail(source_path, source_width, source_height, rgb, decode_error)) {
        return std::nullopt;
    }
    int width = 0;
    int height = 0;
    std::vector<std::uint8_t> thumbnail_rgb;
    if (!downscale_thumbnail(source_width, source_height, rgb, width, height, thumbnail_rgb)) {
        return std::nullopt;
    }
    const auto temp_path = cache_dir / (std::string(cache_key) + ".tmp.png");
    std::string write_error;
    if (!write_png_thumbnail(temp_path, width, height, thumbnail_rgb, write_error)) {
        std::filesystem::remove(temp_path, error);
        return std::nullopt;
    }
    std::filesystem::rename(temp_path, thumbnail_path, error);
    if (error) {
        std::filesystem::remove(temp_path, error);
        return std::nullopt;
    }
    return thumbnail_path;
}

bool is_jpeg_sof_marker(unsigned char marker) {
    switch (marker) {
    case 0xC0:
    case 0xC1:
    case 0xC2:
    case 0xC3:
    case 0xC5:
    case 0xC6:
    case 0xC7:
    case 0xC9:
    case 0xCA:
    case 0xCB:
    case 0xCD:
    case 0xCE:
    case 0xCF:
        return true;
    default:
        return false;
    }
}

std::string escape_html(std::string_view text) {
    std::string output;
    output.reserve(text.size() + 16);
    for (char ch : text) {
        switch (ch) {
        case '&': output += "&amp;"; break;
        case '<': output += "&lt;"; break;
        case '>': output += "&gt;"; break;
        case '"': output += "&quot;"; break;
        case '\'': output += "&#39;"; break;
        default: output.push_back(ch); break;
        }
    }
    return output;
}

std::string bool_option(bool value) {
    return value ? "yes" : "no";
}

std::string select_option(std::string_view value, std::string_view current) {
    if (value == current) {
        return " selected";
    }
    return "";
}

std::string message_box(std::string_view title, std::string_view message, bool success) {
    std::ostringstream out;
    out << "<div class=\"message " << (success ? "ok" : "error") << "\">"
        << "<strong>" << escape_html(title) << "</strong>"
        << "<div style=\"white-space:pre-wrap\">" << escape_html(message) << "</div>"
        << "</div>";
    return out.str();
}

std::string json_escape(std::string_view text) {
    std::ostringstream out;
    for (const char ch : text) {
        switch (ch) {
        case '\\': out << "\\\\"; break;
        case '"': out << "\\\""; break;
        case '\b': out << "\\b"; break;
        case '\f': out << "\\f"; break;
        case '\n': out << "\\n"; break;
        case '\r': out << "\\r"; break;
        case '\t': out << "\\t"; break;
        default:
            if (static_cast<unsigned char>(ch) < 0x20) {
                out << "\\u" << std::hex << std::uppercase << std::setw(4) << std::setfill('0')
                    << static_cast<int>(static_cast<unsigned char>(ch)) << std::dec;
            }
            else {
                out << ch;
            }
            break;
        }
    }
    return out.str();
}

std::string json_error_body(std::string_view message) {
    return std::string("{\"ok\":false,\"error\":\"") + json_escape(message) + "\"}";
}

std::string unique_upload_name(std::string_view prefix, std::string_view extension) {
    static std::atomic<std::uint64_t> sequence{0};
    const auto now = std::chrono::system_clock::now();
    const auto now_time = std::chrono::system_clock::to_time_t(now);

    std::tm local_time{};
#if defined(_WIN32)
    localtime_s(&local_time, &now_time);
#else
    localtime_r(&now_time, &local_time);
#endif

    char timestamp[32]{};
    std::strftime(timestamp, sizeof(timestamp), "%Y%m%d-%H%M%S", &local_time);

    std::ostringstream out;
    out << prefix;
    if (prefix.empty() || prefix.back() != '_') {
        out << '-';
    }
    out << timestamp << '-' << sequence.fetch_add(1, std::memory_order_relaxed) << extension;
    return out.str();
}

std::tm local_tm_from_file_time(std::filesystem::file_time_type time_point) {
    using namespace std::chrono;
    const auto now_system = system_clock::now();
    const auto now_file = std::filesystem::file_time_type::clock::now();
    const auto system_time = time_point_cast<system_clock::duration>(time_point - now_file + now_system);
    const auto system_time_t = system_clock::to_time_t(system_time);

    std::tm local_time{};
#if defined(_WIN32)
    localtime_s(&local_time, &system_time_t);
#else
    localtime_r(&system_time_t, &local_time);
#endif
    return local_time;
}

std::int64_t current_unix_seconds() {
    return std::chrono::duration_cast<std::chrono::seconds>(
               std::chrono::system_clock::now().time_since_epoch())
        .count();
}

std::string current_utc_timestamp() {
    const auto now = std::chrono::system_clock::now();
    const auto now_time = std::chrono::system_clock::to_time_t(now);
    std::tm utc_time{};
#if defined(_WIN32)
    gmtime_s(&utc_time, &now_time);
#else
    gmtime_r(&now_time, &utc_time);
#endif
    std::array<char, 32> buffer{};
    std::strftime(buffer.data(), buffer.size(), "%Y-%m-%dT%H:%M:%SZ", &utc_time);
    return buffer.data();
}

std::string current_local_date() {
    const auto now = std::chrono::system_clock::now();
    const auto now_time = std::chrono::system_clock::to_time_t(now);
    std::tm local_time{};
#if defined(_WIN32)
    localtime_s(&local_time, &now_time);
#else
    localtime_r(&now_time, &local_time);
#endif
    std::array<char, 16> buffer{};
    std::strftime(buffer.data(), buffer.size(), "%Y-%m-%d", &local_time);
    return buffer.data();
}

std::string build_online_listing_prompt(std::string_view seller_notes,
                                        std::string_view personality_prompt,
                                        std::string_view custom_instructions) {
    const auto clean = [](std::string_view value) {
        return trim(std::string(value));
    };
    const auto seller_notes_clean = clean(seller_notes);
    const auto personality_prompt_clean = clean(personality_prompt);
    const auto custom_instructions_clean = clean(custom_instructions);

    std::vector<std::string> sections = {
        "You are writing a copy-ready eBay listing from one uploaded image.",
        "Use the image as the primary source and the seller notes as supporting context.",
        "Write in first person when it fits the item, especially for hand-engraved coins.",
        "Keep the tone warm, confident, and lightly lively.",
        "Light emojis are okay when they fit naturally, but do not overuse them.",
        "Do not ask what you see. If something is uncertain, say 'appears to be' or keep it general.",
        "Keep the listing practical, honest, and easy to paste into eBay.",
        "Never invent a year, mint mark, denomination, or price.",
        "If the year is not clearly visible or not supplied, say so instead of guessing.",
        "If a price is not supplied, do not suggest one.",
        "Shipping / notes should sound natural and concise.",
        "- All orders include free shipping.",
        "- I usually ship in a regular envelope.",
        "- Auctions under $20 go out with eBay Standard Delivery for letters.",
        "- Auctions over $20 are sent in a stamped letter with Lettertrack Pro for tracking.",
        "- Orders with more than 6 coins ship USPS First Class Ground.",
        "- Lettertrack Pro tracking numbers do not open on eBay.",
        "Output only these sections in this order, using markdown-style headings and short readable paragraphs:",
        "1. Title",
        "2. Listing description",
        "3. What is included",
        "4. Shipping / notes",
        "5. Suggested search keywords",
    };
    if (!custom_instructions_clean.empty()) {
        sections.push_back("Custom listing instructions:");
        sections.push_back(custom_instructions_clean);
    }
    if (!personality_prompt_clean.empty()) {
        sections.push_back("Listing style prompt:");
        sections.push_back(personality_prompt_clean);
    }
    sections.push_back("Seller notes:");
    sections.push_back(seller_notes_clean.empty() ? "None provided." : seller_notes_clean);
    sections.push_back("Write the final eBay listing now.");

    std::string combined;
    for (const auto& section : sections) {
        if (!combined.empty()) {
            combined.append("\n\n");
        }
        combined.append(section);
    }
    return combined;
}

std::string format_day_label(std::filesystem::file_time_type time_point) {
    const auto local_time = local_tm_from_file_time(time_point);
    char buffer[32]{};
    std::strftime(buffer, sizeof(buffer), "%Y-%m-%d", &local_time);
    return buffer;
}

std::string format_time_label(std::filesystem::file_time_type time_point) {
    const auto local_time = local_tm_from_file_time(time_point);
    char buffer[32]{};
    std::strftime(buffer, sizeof(buffer), "%H:%M:%S", &local_time);
    return buffer;
}

std::string format_date_time_label(std::filesystem::file_time_type time_point) {
    const auto local_time = local_tm_from_file_time(time_point);
    char buffer[64]{};
    std::strftime(buffer, sizeof(buffer), "%b %d, %Y • %I:%M %p", &local_time);
    return buffer;
}

bool parse_date_key(std::string_view key, int& year, int& month, int& day) {
    if (key.size() != 10 || key[4] != '-' || key[7] != '-') {
        return false;
    }
    for (std::size_t index = 0; index < key.size(); ++index) {
        if (index == 4 || index == 7) {
            continue;
        }
        if (key[index] < '0' || key[index] > '9') {
            return false;
        }
    }
    year = (key[0] - '0') * 1000 + (key[1] - '0') * 100 + (key[2] - '0') * 10 + (key[3] - '0');
    month = (key[5] - '0') * 10 + (key[6] - '0');
    day = (key[8] - '0') * 10 + (key[9] - '0');
    return year >= 1970 && year <= 9999 && month >= 1 && month <= 12 && day >= 1 && day <= 31;
}

std::string format_month_label(std::string_view day_key) {
    int year = 0;
    int month = 0;
    int day = 0;
    if (!parse_date_key(day_key, year, month, day)) {
        return std::string(day_key.substr(0, std::min<std::size_t>(7, day_key.size())));
    }
    static constexpr std::array<const char*, 12> kMonths = {
        "January", "February", "March", "April", "May", "June",
        "July", "August", "September", "October", "November", "December"};
    return std::string(kMonths[static_cast<std::size_t>(month - 1)]) + " " + std::to_string(year);
}

std::string format_day_long_label(std::string_view day_key) {
    int year = 0;
    int month = 0;
    int day = 0;
    if (!parse_date_key(day_key, year, month, day)) {
        return std::string(day_key);
    }
    std::tm local_time{};
    local_time.tm_year = year - 1900;
    local_time.tm_mon = month - 1;
    local_time.tm_mday = day;
    local_time.tm_hour = 12;
    local_time.tm_isdst = -1;
    const std::time_t time = std::mktime(&local_time);
    if (time == static_cast<std::time_t>(-1)) {
        return std::string(day_key);
    }
    char buffer[64]{};
    std::strftime(buffer, sizeof(buffer), "%A, %B %d, %Y", &local_time);
    return buffer;
}

std::string url_encode(std::string_view value) {
    std::ostringstream out;
    out << std::hex << std::uppercase;
    for (unsigned char ch : value) {
        if (std::isalnum(ch) || ch == '-' || ch == '_' || ch == '.' || ch == '~') {
            out << static_cast<char>(ch);
        }
        else {
            out << '%' << std::setw(2) << std::setfill('0') << static_cast<int>(ch);
        }
    }
    return out.str();
}

bool string_ends_with(std::string_view value, std::string_view suffix) {
    return value.size() >= suffix.size() &&
           value.substr(value.size() - suffix.size()) == suffix;
}

std::string upload_extension(std::string_view content_type, std::string_view filename) {
    const auto lowered_content_type = lowercase(std::string(content_type));
    const auto lowered_filename = lowercase(std::string(filename));

    if (lowered_content_type.find("png") != std::string::npos ||
        string_ends_with(lowered_filename, ".png")) {
        return ".png";
    }
    if (lowered_content_type.find("jpeg") != std::string::npos ||
        lowered_content_type.find("jpg") != std::string::npos ||
        string_ends_with(lowered_filename, ".jpg") ||
        string_ends_with(lowered_filename, ".jpeg")) {
        return ".jpg";
    }
    return {};
}

bool socket_send_all(int client_fd, std::string_view data) {
    std::size_t sent_total = 0;
    while (sent_total < data.size()) {
#ifdef MSG_NOSIGNAL
        const ssize_t sent = ::send(client_fd,
                                    data.data() + sent_total,
                                    data.size() - sent_total,
                                    MSG_NOSIGNAL);
#else
        const ssize_t sent = ::send(client_fd,
                                    data.data() + sent_total,
                                    data.size() - sent_total,
                                    0);
#endif
        if (sent < 0) {
            if (errno == EINTR) {
                continue;
            }
            return false;
        }
        if (sent == 0) {
            return false;
        }
        sent_total += static_cast<std::size_t>(sent);
    }
    return true;
}

std::string http_status_text(int status_code) {
    switch (status_code) {
    case 200: return "OK";
    case 302: return "Found";
    case 400: return "Bad Request";
    case 404: return "Not Found";
    case 405: return "Method Not Allowed";
    case 415: return "Unsupported Media Type";
    case 500: return "Internal Server Error";
    default: return "OK";
    }
}

std::string make_http_response(int status_code,
                               std::string_view content_type,
                               std::string_view body,
                               std::string_view extra_headers = {}) {
    std::ostringstream out;
    out << "HTTP/1.1 " << status_code << ' ' << http_status_text(status_code) << "\r\n";
    out << "Content-Type: " << content_type << "\r\n";
    out << "Content-Length: " << body.size() << "\r\n";
    out << "Cache-Control: no-store, no-cache, must-revalidate, max-age=0\r\n";
    out << "Pragma: no-cache\r\n";
    out << "X-Content-Type-Options: nosniff\r\n";
    out << "X-Frame-Options: DENY\r\n";
    out << "Referrer-Policy: same-origin\r\n";
    out << "Connection: close\r\n";
    if (!extra_headers.empty()) {
        out << extra_headers;
        if (extra_headers.back() != '\n') {
            out << "\r\n";
        }
    }
    out << "\r\n";
    out << body;
    return out.str();
}

std::string make_error_page(int status_code, std::string_view title, std::string_view message) {
    std::ostringstream out;
    out << "<!doctype html><html><head><meta charset=\"utf-8\">"
        << "<meta name=\"viewport\" content=\"width=device-width, initial-scale=1\">"
        << "<title>DaliCam Web UI</title>"
        << "<style>"
        << ":root{color-scheme:dark;}"
        << "body{font-family:system-ui,sans-serif;background:#111;color:#eee;margin:0;padding:24px;}"
        << "a{color:#9fd3ff;}"
        << "</style></head><body>"
        << "<h1>" << status_code << ' ' << escape_html(title) << "</h1>"
        << "<p>" << escape_html(message) << "</p>"
        << "<p><a href=\"/\">Back to home</a> | <a href=\"/camera\">Open camera viewer</a></p>"
        << "</body></html>";
    return out.str();
}

} // namespace

ImageViewerServer::ImageViewerServer(std::filesystem::path camera_dir,
                                     std::filesystem::path generated_dir,
                                     std::filesystem::path uploads_dir,
                                     std::filesystem::path settings_path,
                                     std::filesystem::path state_path,
                                     uint16_t port)
    : camera_dir_(std::move(camera_dir)),
      generated_dir_(std::move(generated_dir)),
      adventures_dir_(generated_dir_.parent_path() / "adventures"),
      uploads_dir_(std::move(uploads_dir)),
      settings_path_(std::move(settings_path)),
      state_path_(std::move(state_path)),
      listings_dir_(platform::listings::root_from_settings_path(settings_path_)),
      chat_dir_(platform::chat::root_from_settings_path(settings_path_)),
      videos_dir_(platform::videos::root_from_generated_dir(generated_dir_)),
      port_(port) {
}

std::string ImageViewerServer::source_key(Source source) {
    switch (source) {
    case Source::Camera:
        return "camera";
    case Source::Generated:
        return "generated";
    case Source::Uploads:
        return "uploads";
    }
    return "";
}

ImageViewerServer::~ImageViewerServer() {
    stop();
}

bool ImageViewerServer::start(std::string& error) {
    error.clear();
    if (running_.load()) {
        error = "web server is already running";
        return false;
    }

    stop_requested_.store(false);

    listen_fd_ = ::socket(AF_INET, SOCK_STREAM, 0);
    if (listen_fd_ < 0) {
        error = "socket() failed: " + std::string(std::strerror(errno));
        return false;
    }

    int reuse_address = 1;
    (void) ::setsockopt(listen_fd_, SOL_SOCKET, SO_REUSEADDR, &reuse_address, sizeof(reuse_address));

    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = htonl(INADDR_ANY);
    address.sin_port = htons(port_);

    if (::bind(listen_fd_, reinterpret_cast<sockaddr*>(&address), sizeof(address)) < 0) {
        error = "bind() failed on port " + std::to_string(port_) + ": " + std::string(std::strerror(errno));
        ::close(listen_fd_);
        listen_fd_ = -1;
        return false;
    }

    if (::listen(listen_fd_, 4) < 0) {
        error = "listen() failed: " + std::string(std::strerror(errno));
        ::close(listen_fd_);
        listen_fd_ = -1;
        return false;
    }

    try {
        worker_ = std::thread(&ImageViewerServer::run, this);
    }
    catch (...) {
        error = "failed to start web server thread";
        ::close(listen_fd_);
        listen_fd_ = -1;
        return false;
    }

    running_.store(true);
    return true;
}

void ImageViewerServer::stop() {
    stop_requested_.store(true);
    if (worker_.joinable()) {
        worker_.join();
    }
    running_.store(false);
}

bool ImageViewerServer::running() const noexcept {
    return running_.load();
}

uint16_t ImageViewerServer::port() const noexcept {
    return port_;
}

std::filesystem::path ImageViewerServer::source_dir(Source source) const {
    switch (source) {
    case Source::Camera:
        return camera_dir_;
    case Source::Generated:
        return generated_dir_;
    case Source::Uploads:
        return uploads_dir_;
    }
    return camera_dir_;
}

std::string ImageViewerServer::source_label(Source source) const {
    switch (source) {
    case Source::Camera:
        return "Camera";
    case Source::Generated:
        return "Generated";
    case Source::Uploads:
        return "Uploads";
    }
    return "Camera";
}

std::vector<ImageViewerServer::ImageInfo> ImageViewerServer::list_images(Source source) const {
    const auto directory = source_dir(source);
    std::error_code error;
    if (!std::filesystem::exists(directory, error) || error) {
        return {};
    }

    std::vector<ImageInfo> images;
    for (std::filesystem::directory_iterator it(directory, error); !error && it != std::filesystem::directory_iterator(); ++it) {
        const auto& entry = *it;
        std::error_code entry_error;
        if (!entry.is_regular_file(entry_error) || entry_error) {
            continue;
        }

        const auto ext = lowercase(entry.path().extension().string());
        if (ext != ".jpg" && ext != ".jpeg" && ext != ".png") {
            continue;
        }

        const auto write_time = entry.last_write_time(entry_error);
        if (entry_error) {
            continue;
        }

        ImageInfo info;
        info.path = entry.path();
        info.filename = entry.path().filename().string();
        info.size_bytes = std::filesystem::file_size(entry.path(), entry_error);
        if (entry_error) {
            continue;
        }

        if (ext == ".jpg" || ext == ".jpeg") {
            int width = -1;
            int height = -1;
            std::string dimension_error;
            if (read_jpeg_dimensions(entry.path(), width, height, dimension_error)) {
                info.width = width;
                info.height = height;
            }
        } else if (ext == ".png") {
            int width = -1;
            int height = -1;
            std::string dimension_error;
            if (read_png_dimensions(entry.path(), width, height, dimension_error)) {
                info.width = width;
                info.height = height;
            }
        }

        info.modified_at = write_time;
        images.push_back(std::move(info));
    }

    std::sort(images.begin(), images.end(), [](const ImageInfo& a, const ImageInfo& b) {
        return a.modified_at > b.modified_at;
    });
    return images;
}

std::optional<ImageViewerServer::ImageInfo> ImageViewerServer::latest_image(Source source) const {
    const auto images = list_images(source);
    if (images.empty()) {
        return std::nullopt;
    }
    return images.front();
}

std::optional<ImageViewerServer::ImageInfo> ImageViewerServer::image_by_name(Source source, std::string_view filename) const {
    if (filename.empty()) {
        return std::nullopt;
    }

    const auto images = list_images(source);
    const auto target = std::filesystem::path(filename).filename();
    for (const auto& image : images) {
        if (image.filename == target.string()) {
            return image;
        }
    }
    return std::nullopt;
}

std::optional<ImageViewerServer::LatestImage> ImageViewerServer::latest_image_any() const {
    std::optional<LatestImage> latest;

    for (const auto source : {Source::Camera, Source::Generated, Source::Uploads}) {
        const auto image = latest_image(source);
        if (!image) {
            continue;
        }
        if (!latest || image->modified_at > latest->image.modified_at) {
            latest = LatestImage{source, *image};
        }
    }

    return latest;
}

std::vector<ImageViewerServer::VideoInfo> ImageViewerServer::list_videos() const {
    std::vector<VideoInfo> videos;
    std::error_code error;
    if (!std::filesystem::exists(videos_dir_, error) || error) {
        return videos;
    }
    for (std::filesystem::directory_iterator it(videos_dir_, error);
         !error && it != std::filesystem::directory_iterator();
         ++it) {
        const auto& entry = *it;
        std::error_code entry_error;
        if (!entry.is_regular_file(entry_error) || entry_error) {
            continue;
        }
        if (lowercase(entry.path().extension().string()) != ".mp4") {
            continue;
        }
        VideoInfo info;
        info.path = entry.path();
        info.filename = entry.path().filename().string();
        info.size_bytes = std::filesystem::file_size(entry.path(), entry_error);
        if (entry_error) {
            continue;
        }
        info.modified_at = entry.last_write_time(entry_error);
        if (entry_error) {
            info.modified_at = {};
        }
        videos.push_back(std::move(info));
    }
    std::sort(videos.begin(), videos.end(), [](const VideoInfo& a, const VideoInfo& b) {
        return a.modified_at > b.modified_at;
    });
    return videos;
}

std::optional<std::filesystem::path> ImageViewerServer::video_file_by_name(std::string_view filename) const {
    if (filename.empty()) {
        return std::nullopt;
    }
    const std::filesystem::path candidate(filename);
    if (candidate.filename().string() != filename || candidate.is_absolute()) {
        return std::nullopt;
    }
    const auto path = videos_dir_ / candidate;
    std::error_code error;
    if (!std::filesystem::is_regular_file(path, error) || error) {
        return std::nullopt;
    }
    return path;
}

void ImageViewerServer::refresh_video_jobs() const {
    std::string jobs_error;
    auto jobs = platform::videos::load_jobs(videos_dir_, jobs_error);
    if (jobs.empty()) {
        return;
    }
    std::string directory_error;
    (void) platform::videos::ensure_directories(videos_dir_, directory_error);

    const auto settings = load_settings_snapshot();
    const auto temp_dir = std::filesystem::temp_directory_path() / "dalicam-webui";
    std::error_code filesystem_error;
    std::filesystem::create_directories(temp_dir, filesystem_error);
    if (filesystem_error) {
        return;
    }

    const auto now = current_unix_seconds();
    bool changed = false;
    for (auto& job : jobs) {
        if (job.provider.empty()) {
            job.provider = std::string(app::provider_to_string(app::GenerationProvider::Meta));
            changed = true;
        }
        if (job.id.empty() || job.status == "failed") {
            continue;
        }
        std::error_code file_error;
        const bool local_ready = !job.local_file.empty() &&
                                 std::filesystem::is_regular_file(videos_dir_ / job.local_file, file_error) &&
                                 !file_error;
        if (local_ready) {
            continue;
        }
        const auto provider = app::Settings::provider_from_setting(job.provider);
        if (provider == app::GenerationProvider::OpenAI) {
            continue;
        }
        const auto& api_key = provider == app::GenerationProvider::Gemini
                                  ? settings.gemini_api_key
                                  : settings.meta_api_key;
        if (api_key.empty()) {
            continue;
        }
        if (job.last_polled_at > 0 && now - job.last_polled_at < 5) {
            continue;
        }
        job.last_polled_at = now;

        if (job.status.empty() || job.status == "queued" || job.status == "in_progress") {
            if (provider == app::GenerationProvider::Gemini) {
                const auto polled = app::poll_gemini_video_job(api_key, job.id, temp_dir);
                job.updated_at = current_utc_timestamp();
                if (polled.ok) {
                    if (!polled.status.empty()) {
                        job.status = polled.status;
                    }
                    if (job.status == "completed") {
                        job.progress = 100;
                    }
                    job.error.clear();
                }
                else if (polled.status == "failed") {
                    job.status = "failed";
                    job.error = polled.message;
                }
                else {
                    job.error = polled.message;
                }
            }
            else {
                const auto polled = app::poll_meta_video_job(api_key, job.id, temp_dir);
                job.updated_at = current_utc_timestamp();
                if (polled.ok) {
                    if (!polled.status.empty()) {
                        job.status = polled.status;
                    }
                    if (polled.progress > 0 || job.status == "completed") {
                        job.progress = polled.progress;
                    }
                    job.error.clear();
                }
                else if (polled.status == "failed") {
                    job.status = "failed";
                    job.error = polled.message;
                }
                else {
                    job.error = polled.message;
                }
            }
            changed = true;
        }

        if (job.status == "completed") {
            const auto filename = unique_upload_name("video", ".mp4");
            const auto output_path = videos_dir_ / filename;
            std::string download_error;
            const bool downloaded = provider == app::GenerationProvider::Gemini
                                        ? app::download_gemini_video(api_key, job.id, output_path, temp_dir, download_error)
                                        : app::download_meta_video(api_key, job.id, output_path, temp_dir, download_error);
            if (downloaded) {
                job.local_file = filename;
                job.progress = 100;
                job.error.clear();
                job.updated_at = current_utc_timestamp();
            }
            else {
                job.error = download_error;
                job.updated_at = current_utc_timestamp();
            }
            changed = true;
        }
    }

    if (changed) {
        std::string save_error;
        (void) platform::videos::save_jobs(videos_dir_, jobs, save_error);
    }
}

bool ImageViewerServer::send_redirect(int client_fd,
                                      std::string_view location,
                                      std::string_view set_cookie) {
    std::string headers;
    headers.reserve(location.size() + set_cookie.size() + 48);
    headers.append("Location: ");
    headers.append(location);
    headers.append("\r\n");
    if (!set_cookie.empty()) {
        headers.append("Set-Cookie: ");
        headers.append(set_cookie);
        headers.append("\r\n");
    }
    return send_all(client_fd, make_http_response(302, "text/html; charset=utf-8", "", headers));
}

std::string ImageViewerServer::request_session_token(const HttpRequest& request) const {
    return cookie_value(request, "dalicam_session");
}

bool ImageViewerServer::is_authenticated(const HttpRequest& request) {
    const auto token = request_session_token(request);
    if (token.empty()) {
        return false;
    }
    const auto iterator = sessions_.find(token);
    if (iterator == sessions_.end()) {
        return false;
    }
    const auto now = current_unix_seconds();
    if (iterator->second <= now) {
        sessions_.erase(iterator);
        return false;
    }
    return true;
}

std::string ImageViewerServer::create_session() {
    const auto now = current_unix_seconds();
    for (int attempt = 0; attempt < 8; ++attempt) {
        const auto token = auth::random_hex(32);
        if (!token.empty() && !sessions_.count(token)) {
            sessions_[token] = now + kSessionLifetimeSeconds;
            return token;
        }
    }
    return {};
}

bool ImageViewerServer::same_origin_request(const HttpRequest& request) {
    const auto origin = header_value(request, "Origin");
    const auto referer = header_value(request, "Referer");
    if (!origin && !referer) {
        return true;
    }
    const auto host = header_value(request, "Host");
    if (!host) {
        return false;
    }
    const auto expected_authority = lowercase(trim(*host));
    if (origin) {
        if (*origin == "null") {
            return false;
        }
        return url_authority(*origin) == expected_authority;
    }
    return url_authority(*referer) == expected_authority;
}

bool ImageViewerServer::login_is_blocked(const std::string& address) const {
    const auto iterator = login_throttles_.find(address);
    if (iterator == login_throttles_.end()) {
        return false;
    }
    const auto now = current_unix_seconds();
    return iterator->second.blocked_until > now;
}

void ImageViewerServer::record_login_failure(const std::string& address) {
    const auto now = current_unix_seconds();
    auto& throttle = login_throttles_[address];
    if (throttle.blocked_until != 0 && throttle.blocked_until <= now) {
        throttle.failures = 0;
        throttle.blocked_until = 0;
    }
    ++throttle.failures;
    if (throttle.failures >= kMaxLoginFailures) {
        throttle.blocked_until = now + kLoginBlockSeconds;
    }
}

void ImageViewerServer::clear_login_failures(const std::string& address) {
    login_throttles_.erase(address);
}

bool ImageViewerServer::handle_client(int client_fd) {
    const timeval socket_timeout{10, 0};
    (void) ::setsockopt(client_fd, SOL_SOCKET, SO_RCVTIMEO, &socket_timeout, sizeof(socket_timeout));
    (void) ::setsockopt(client_fd, SOL_SOCKET, SO_SNDTIMEO, &socket_timeout, sizeof(socket_timeout));

    HttpRequest request;
    std::string error;
    if (!read_request(client_fd, request, error)) {
        const auto body = make_error_page(400, "Bad Request", error.empty() ? "failed to read request" : error);
        return send_text(client_fd, 400, "Bad Request", "text/html; charset=utf-8", body);
    }

    const auto query_pos = request.path.find('?');
    const std::string path = strip_query(request.path);
    const auto query_fields = query_pos == std::string::npos
                                  ? std::unordered_map<std::string, std::string>{}
                                  : parse_urlencoded_form(std::string_view(request.path).substr(query_pos + 1));
    std::optional<std::string> requested_day;
    if (const auto day_it = query_fields.find("day"); day_it != query_fields.end() && !day_it->second.empty()) {
        int year = 0;
        int month = 0;
        int day = 0;
        if (parse_date_key(day_it->second, year, month, day)) {
            requested_day = day_it->second;
        }
    }

    if (request.method == "POST" && !same_origin_request(request)) {
        return send_text(client_fd, 403, "Forbidden", "application/json", json_error_body("Cross-origin request rejected."));
    }

    const auto client_address = client_address_for_fd(client_fd);
    if (path == "/login") {
        if (request.method == "GET") {
            if (is_authenticated(request)) {
                return send_redirect(client_fd, "/");
            }
            return send_text(client_fd, 200, "OK", "text/html; charset=utf-8", build_login_page());
        }
        if (request.method == "POST") {
            if (login_is_blocked(client_address)) {
                return send_text(client_fd, 429, "Too Many Requests", "text/html; charset=utf-8",
                                 build_login_page("Too many failed attempts. Try again shortly."));
            }
            const auto fields = parse_urlencoded_form(request.body);
            const auto password = form_field(fields, "password");
            const auto credentials = load_webui_credentials(webui_credentials_path(settings_path_));
            if (auth::verify_password(credentials.salt, credentials.hash, password)) {
                clear_login_failures(client_address);
                const auto token = create_session();
                if (!token.empty()) {
                    const auto cookie = "dalicam_session=" + token +
                                        "; Path=/; HttpOnly; SameSite=Strict; Max-Age=" +
                                        std::to_string(kSessionLifetimeSeconds);
                    return send_redirect(client_fd, "/", cookie);
                }
                return send_text(client_fd, 500, "Internal Server Error", "text/html; charset=utf-8",
                                 build_login_page("Could not create a login session."));
            }
            record_login_failure(client_address);
            return send_text(client_fd, 401, "Unauthorized", "text/html; charset=utf-8",
                             build_login_page("Incorrect password."));
        }
        return send_text(client_fd, 405, "Method Not Allowed", "text/html; charset=utf-8",
                         build_login_page("Method not allowed."));
    }

    if (!is_authenticated(request)) {
        if (request.method == "GET" &&
            path.rfind("/api/", 0) != 0 &&
            path.rfind("/video-gallery/", 0) != 0) {
            return send_redirect(client_fd, "/login");
        }
        return send_text(client_fd, 401, "Unauthorized", "application/json",
                         json_error_body("Authentication required."));
    }

    const auto session_token = request_session_token(request);
    if (request.method == "POST" && path == "/logout") {
        if (!session_token.empty()) {
            sessions_.erase(session_token);
        }
        return send_redirect(client_fd, "/login",
                             "dalicam_session=; Path=/; HttpOnly; SameSite=Strict; Max-Age=0");
    }

    if (request.method == "POST" && path == "/password") {
        const auto fields = parse_urlencoded_form(request.body);
        const auto credentials = load_webui_credentials(webui_credentials_path(settings_path_));
        const auto current_password = form_field(fields, "current_password");
        const auto new_password = form_field(fields, "new_password");
        const auto confirm_password = form_field(fields, "confirm_password");
        std::string message;
        bool success = false;
        int status_code = 400;
        if (!auth::verify_password(credentials.salt, credentials.hash, current_password)) {
            message = "Current password is incorrect.";
        }
        else if (new_password.empty()) {
            message = "New password cannot be empty.";
        }
        else if (new_password.size() > kMaxPasswordLength) {
            message = "New password is too long (maximum 128 characters).";
        }
        else if (new_password != confirm_password) {
            message = "New password and confirmation do not match.";
        }
        else {
            const auto salt = auth::random_hex(16);
            const auto hash = auth::password_hash(salt, new_password);
            std::string save_error;
            if (!save_webui_credentials(webui_credentials_path(settings_path_),
                                        salt,
                                        hash,
                                        save_error)) {
                message = "Could not save the new password: " + save_error;
                status_code = 500;
            }
            else {
                success = true;
                status_code = 200;
                message = "WebUI password updated.";
                for (auto iterator = sessions_.begin(); iterator != sessions_.end();) {
                    if (iterator->first == session_token) {
                        ++iterator;
                    }
                    else {
                        iterator = sessions_.erase(iterator);
                    }
                }
            }
        }
        const auto body = build_settings_page(
            load_settings_snapshot(),
            current_image_from_state(),
            message_box(success ? "Password updated" : "Password change failed", message, success));
        return send_text(client_fd,
                         status_code,
                         status_code == 200 ? "OK" : (status_code == 500 ? "Internal Server Error" : "Bad Request"),
                         "text/html; charset=utf-8",
                         body);
    }

    if (request.method == "POST" && path == "/settings/clear-thumbnails") {
        const auto temp_root = settings_path_.parent_path() / "temp";
        const auto cleared = clear_storage_files(temp_root / "thumbnails",
                                                 true,
                                                 std::chrono::seconds(0));
        std::ostringstream detail;
        detail << "Removed " << cleared.files << " cached thumbnail"
               << (cleared.files == 1 ? "" : "s") << " (" << format_bytes(cleared.bytes)
               << " freed). Captured, uploaded, and generated images were not touched.";
        const auto body = build_settings_page(load_settings_snapshot(),
                                              current_image_from_state(),
                                              message_box("Thumbnail cache cleared", detail.str(), true));
        return send_text(client_fd, 200, "OK", "text/html; charset=utf-8", body);
    }

    if (request.method == "POST" && path == "/settings/clear-temp") {
        const auto temp_root = settings_path_.parent_path() / "temp";
        const auto cleared = clear_storage_files(temp_root,
                                                 false,
                                                 std::chrono::duration_cast<std::chrono::seconds>(
                                                     kTemporaryFileMinimumAge));
        std::ostringstream detail;
        detail << "Removed " << cleared.files << " temporary file"
               << (cleared.files == 1 ? "" : "s") << " older than 10 minutes ("
               << format_bytes(cleared.bytes)
               << " freed). Captured, uploaded, and generated images were not touched.";
        const auto body = build_settings_page(load_settings_snapshot(),
                                              current_image_from_state(),
                                              message_box("Temporary files cleared", detail.str(), true));
        return send_text(client_fd, 200, "OK", "text/html; charset=utf-8", body);
    }

    if (request.method == "GET" && path == "/games") {
        return send_text(client_fd, 200, "OK", "text/html; charset=utf-8", build_games_page());
    }

    if (request.method == "POST" && path == "/games") {
        auto settings = load_settings_snapshot();
        const auto fields = parse_urlencoded_form(request.body);
        auto fail = [&](const std::string& detail) {
            const auto body = build_games_page(
                message_box("Game settings not saved", detail, false));
            return send_text(client_fd, 400, "Bad Request", "text/html; charset=utf-8", body);
        };

        if (const auto it = fields.find("tetris_start_level"); it != fields.end()) {
            std::uint32_t level = 0;
            if (!parse_uint32(it->second, level) || level < 1 ||
                level > app::Settings::kTetrisMaxLevel) {
                return fail("Starting level must be between 1 and " +
                            std::to_string(app::Settings::kTetrisMaxLevel) + ".");
            }
            settings.tetris_start_level = level;
        }
        if (const auto it = fields.find("tetris_speed"); it != fields.end()) {
            const auto speed = lowercase(it->second);
            if (speed != "slow" && speed != "normal" && speed != "fast") {
                return fail("Game speed must be slow, normal, or fast.");
            }
            settings.tetris_speed = speed;
        }

        struct KeyField {
            const char* field;
            const char* label;
            std::string* value;
        };
        const std::array<KeyField, 7> key_fields = {{
            {"tetris_left", "Move left", &settings.tetris_key_left},
            {"tetris_right", "Move right", &settings.tetris_key_right},
            {"tetris_soft_drop", "Soft drop", &settings.tetris_key_soft_drop},
            {"tetris_hard_drop", "Hard drop", &settings.tetris_key_hard_drop},
            {"tetris_rotate_cw", "Rotate clockwise", &settings.tetris_key_rotate_cw},
            {"tetris_rotate_ccw", "Rotate counter-clockwise", &settings.tetris_key_rotate_ccw},
            {"tetris_hold", "Hold piece", &settings.tetris_key_hold},
        }};
        std::map<std::string, std::string> used_keys;
        for (const auto& key_field : key_fields) {
            const auto it = fields.find(key_field.field);
            if (it == fields.end()) {
                continue;
            }
            const auto normalized = app::Settings::normalize_game_key(it->second);
            if (normalized.empty()) {
                return fail(std::string(key_field.label) + " has an unsupported key value.");
            }
            const auto duplicate = used_keys.find(normalized);
            if (duplicate != used_keys.end()) {
                return fail(std::string("Each action must use a different key: ") +
                            key_field.label + " and " + duplicate->second +
                            " are both mapped to " + normalized + ".");
            }
            used_keys.emplace(normalized, key_field.label);
            *key_field.value = normalized;
        }

        std::string save_error;
        if (!settings.save(settings_path_, save_error)) {
            const auto body = build_games_page(
                message_box("Save failed", save_error, false));
            return send_text(client_fd, 500, "Internal Server Error", "text/html; charset=utf-8", body);
        }
        const auto body = build_games_page(
            message_box("Game settings saved",
                        "Tetris start level, speed, and controls were written to disk.",
                        true));
        return send_text(client_fd, 200, "OK", "text/html; charset=utf-8", body);
    }

    std::optional<Source> bulk_delete_source;
    if (path == "/camera/bulk-delete") {
        bulk_delete_source = Source::Camera;
    }
    else if (path == "/generated/bulk-delete") {
        bulk_delete_source = Source::Generated;
    }
    else if (path == "/uploads/bulk-delete") {
        bulk_delete_source = Source::Uploads;
    }
    if (request.method == "POST" && bulk_delete_source) {
        const auto fields = parse_urlencoded_form(request.body);
        const auto files_text = form_field(fields, "files");
        std::size_t start = 0;
        int deleted = 0;
        int failed = 0;
        bool removed_any = false;
        while (start <= files_text.size()) {
            const auto newline = files_text.find('\n', start);
            auto filename = files_text.substr(
                start,
                newline == std::string::npos ? std::string::npos : newline - start);
            if (!filename.empty() && filename.back() == '\r') {
                filename.pop_back();
            }
            filename = trim(filename);
            if (!filename.empty()) {
                if (const auto image = image_by_name(*bulk_delete_source, filename)) {
                    std::error_code remove_error;
                    if (std::filesystem::remove(image->path, remove_error) && !remove_error) {
                        platform::image_metadata::remove(image->path);
                        remove_cached_thumbnail(settings_path_.parent_path() / "temp" / "thumbnails",
                                                source_key(*bulk_delete_source),
                                                image->filename);
                        ++deleted;
                        removed_any = true;
                    }
                    else {
                        ++failed;
                    }
                }
                else {
                    ++failed;
                }
            }
            if (newline == std::string::npos) {
                break;
            }
            start = newline + 1;
        }
        if (removed_any) {
            write_sync_state(latest_image_any(), "gallery");
        }
        std::ostringstream body;
        body << "{\"ok\":true,\"deleted\":" << deleted << ",\"failed\":" << failed << '}';
        return send_text(client_fd, 200, "OK", "application/json", body.str());
    }

    if (request.method == "GET" && (path == "/" || path == "/settings")) {
        const auto settings = load_settings_snapshot();
        std::optional<LatestImage> current = current_image_from_state();
        bool selected_from_query = false;
        if (const auto source_it = query_fields.find("source"); source_it != query_fields.end()) {
            if (const auto filename_it = query_fields.find("file"); filename_it != query_fields.end() && !filename_it->second.empty()) {
                std::optional<Source> source;
                const auto lowered_source = lowercase(source_it->second);
                if (lowered_source == "camera") {
                    source = Source::Camera;
                }
                else if (lowered_source == "generated") {
                    source = Source::Generated;
                }
                else if (lowered_source == "uploads") {
                    source = Source::Uploads;
                }
                if (source) {
                    if (const auto image = image_by_name(*source, filename_it->second)) {
                        current = LatestImage{*source, *image};
                        selected_from_query = true;
                    }
                }
            }
        }
        if (selected_from_query && current) {
            write_sync_state(current, "settings");
        }
        std::optional<platform::image_metadata::ImageMetadata> remix_metadata;
        std::string remix_filename;
        if (current && query_fields.find("remix") != query_fields.end()) {
            auto metadata = platform::image_metadata::load(current->image.path);
            if (metadata.present) {
                remix_metadata = std::move(metadata);
                remix_filename = current->image.filename;
            }
        }
        const auto body = build_settings_page(settings, current, std::nullopt,
                                              remix_metadata, remix_filename);
        return send_text(client_fd, 200, "OK", "text/html; charset=utf-8", body);
    }

    if (request.method == "GET" && path == "/api/state") {
        app::SyncState state;
        std::string state_error;
        (void) app::load_sync_state(state_path_, state, state_error);
        const auto body = build_state_json(state, current_image_from_state());
        return send_text(client_fd, 200, "OK", "application/json", body);
    }

    if (request.method == "POST" && path == "/api/state/clear-image") {
        app::SyncState state;
        std::string state_error;
        (void) app::load_sync_state(state_path_, state, state_error);
        state.latest_source.clear();
        state.latest_filename.clear();
        state.selected_source.clear();
        state.selected_filename.clear();
        state.selection_cleared = true;
        state.updated_at_ms = app::current_unix_time_ms();
        std::string save_error;
        if (!app::save_sync_state(state_path_, state, save_error)) {
            return send_text(client_fd, 500, "Internal Server Error", "application/json",
                             json_error_body(save_error));
        }
        return send_text(client_fd, 200, "OK", "application/json",
                         build_state_json(state, std::nullopt));
    }

    if (request.method == "GET" && path == "/autobot") {
        return send_text(client_fd, 200, "OK", "text/html; charset=utf-8", build_autobot_page());
    }

    if (request.method == "POST" && path == "/autobot/chat") {
        const auto settings = load_settings_snapshot();
        const auto fields = parse_urlencoded_form(request.body);
        const auto it = fields.find("message");
        const auto message = it == fields.end() ? std::string() : trim(it->second);
        if (message.empty()) {
            const auto body = build_autobot_page(
                message_box("AutoBot chat", "Type a message first.", false));
            return send_text(client_fd, 400, "Bad Request", "text/html; charset=utf-8", body);
        }
        app::Paths autobot_paths(settings_path_.parent_path());
        const auto root = autobot_paths.autobot_dir();
        platform::autobot::Memory memory;
        platform::autobot::ChatState chat;
        std::string store_error;
        (void) platform::autobot::ensure_directories(root, store_error);
        (void) platform::autobot::load_memory(root, memory, store_error);
        (void) platform::autobot::load_chat(root, chat, store_error);
        const auto result = app::send_autobot_chat_request(settings,
                                                           autobot_paths,
                                                           memory,
                                                           chat,
                                                           message,
                                                           nullptr);
        std::string save_error;
        (void) platform::autobot::save_memory(root, memory, save_error);
        if (result.status == app::AutoBotChatResult::Status::Ok) {
            (void) platform::autobot::save_chat(root, chat, save_error);
        }
        const bool ok = result.status == app::AutoBotChatResult::Status::Ok;
        const std::string detail = ok
                                       ? "AutoBot replied and saved the conversation."
                                       : (result.error.empty() ? "AutoBot chat failed." : result.error);
        const auto body = build_autobot_page(message_box(ok ? "AutoBot chat" : "AutoBot chat failed",
                                                         detail,
                                                         ok));
        return send_text(client_fd, ok ? 200 : 502, ok ? "OK" : "Bad Gateway",
                         "text/html; charset=utf-8", body);
    }

    if (request.method == "POST" && path == "/autobot/mode") {
        auto settings = load_settings_snapshot();
        const auto fields = parse_urlencoded_form(request.body);
        const auto it = fields.find("mode");
        const auto mode = lowercase(trim(it == fields.end() ? std::string() : it->second));
        if (!app::Settings::is_supported_autobot_mode(mode)) {
            const auto body = build_autobot_page(
                message_box("AutoBot mode not saved", "Choose Calm, Scene, or Trivia.", false));
            return send_text(client_fd, 400, "Bad Request", "text/html; charset=utf-8", body);
        }
        settings.autobot_mode = mode;
        std::string save_error;
        if (!settings.save(settings_path_, save_error)) {
            const auto body = build_autobot_page(
                message_box("AutoBot mode not saved", save_error, false));
            return send_text(client_fd, 500, "Internal Server Error", "text/html; charset=utf-8", body);
        }
        const auto body = build_autobot_page(
            message_box("AutoBot mode saved", "AutoBot mode will use this setting the next time it opens on the device.", true));
        return send_text(client_fd, 200, "OK", "text/html; charset=utf-8", body);
    }

    if (request.method == "POST" && path == "/autobot/pixeljoy/scan") {
        app::Paths autobot_paths(settings_path_.parent_path());
        const auto result = app::scan_pixeljoy_panels(autobot_paths, 12);
        const bool ok = result.ok && result.output.find("rssi=") != std::string::npos;
        const auto body = build_autobot_page(
            message_box("PixelJoy scan",
                        result.output.empty()
                            ? (ok ? std::string("Scan complete.") : std::string("No PixelJoy panels found."))
                            : result.output,
                        ok));
        return send_text(client_fd, ok ? 200 : 502, ok ? "OK" : "Bad Gateway",
                         "text/html; charset=utf-8", body);
    }

    if (request.method == "POST" && path == "/autobot/pixeljoy/test") {
        const auto settings = load_settings_snapshot();
        app::Paths autobot_paths(settings_path_.parent_path());
        const auto result = app::test_pixeljoy_text(settings, autobot_paths, "MOTE TEST");
        const auto body = build_autobot_page(
            message_box(result.ok ? "PixelJoy test sent" : "PixelJoy test failed",
                        result.output.empty()
                            ? (result.ok ? std::string("Text sent to PixelJoy.")
                                         : std::string("PixelJoy send failed."))
                            : result.output,
                        result.ok));
        return send_text(client_fd, result.ok ? 200 : 502, result.ok ? "OK" : "Bad Gateway",
                         "text/html; charset=utf-8", body);
    }

    if (request.method == "POST" && path == "/autobot/clear-chat") {
        app::Paths autobot_paths(settings_path_.parent_path());
        const auto root = autobot_paths.autobot_dir();
        platform::autobot::ChatState chat;
        std::string save_error;
        if (!platform::autobot::save_chat(root, chat, save_error)) {
            const auto body = build_autobot_page(
                message_box("AutoBot chat not cleared", save_error, false));
            return send_text(client_fd, 500, "Internal Server Error", "text/html; charset=utf-8", body);
        }
        const auto body = build_autobot_page(
            message_box("AutoBot chat cleared", "Saved AutoBot chat history was cleared.", true));
        return send_text(client_fd, 200, "OK", "text/html; charset=utf-8", body);
    }

    if (request.method == "GET" && path == "/listings") {
        return send_text(client_fd, 200, "OK", "text/html; charset=utf-8", build_listings_page());
    }

    if (request.method == "GET" && path == "/api/listings/state") {
        return send_text(client_fd, 200, "OK", "application/json", build_listings_state_json());
    }

    if (request.method == "GET" && path == "/api/listings/image") {
        std::string state_error;
        const auto state = platform::listings::load_state(listings_dir_, state_error);
        const auto image_path = state.active_image_filename.empty()
                                    ? std::filesystem::path()
                                    : platform::listings::uploads_dir(listings_dir_) / state.active_image_filename;
        std::error_code filesystem_error;
        if (image_path.empty() || !std::filesystem::is_regular_file(image_path, filesystem_error) || filesystem_error) {
            return send_text(client_fd,
                             404,
                             "Not Found",
                             "application/json",
                             json_error_body("No active listing image is available."));
        }
        std::string file_error;
        return send_file(client_fd, image_path, content_type_for_path(image_path), file_error);
    }

    if (request.method == "POST" && path == "/api/listings/upload") {
        const auto content_type = header_value(request, "Content-Type").value_or("");
        const auto filename = header_value(request, "X-Filename").value_or("");
        const auto extension = upload_extension(content_type, filename);
        if (extension.empty()) {
            return send_text(client_fd,
                             415,
                             "Unsupported Media Type",
                             "application/json",
                             json_error_body("Please upload a PNG or JPEG image."));
        }
        if (request.body.empty()) {
            return send_text(client_fd, 400, "Bad Request", "application/json", json_error_body("Image upload is empty."));
        }

        std::string store_error;
        if (!platform::listings::ensure_directories(listings_dir_, store_error)) {
            return send_text(client_fd, 500, "Internal Server Error", "application/json", json_error_body(store_error));
        }

        const auto upload_path = platform::listings::uploads_dir(listings_dir_) /
                                 unique_upload_name("listing", extension);
        std::ofstream file(upload_path, std::ios::binary);
        if (!file) {
            return send_text(client_fd, 500, "Internal Server Error", "application/json",
                             json_error_body("Unable to create listing upload file"));
        }
        file.write(request.body.data(), static_cast<std::streamsize>(request.body.size()));
        if (!file) {
            return send_text(client_fd, 500, "Internal Server Error", "application/json",
                             json_error_body("Unable to write listing upload file"));
        }
        file.close();

        auto state = platform::listings::load_state(listings_dir_, store_error);
        state.active_image_filename = upload_path.filename().string();
        state.active_image_original_name = filename.empty() ? upload_path.filename().string() : filename;
        state.active_image_mime_type = content_type.empty()
                                           ? (extension == ".png" ? "image/png" : "image/jpeg")
                                           : content_type;
        state.active_image_created_at = current_utc_timestamp();
        const auto today = current_local_date();
        if (state.daily_upload_date != today) {
            state.daily_upload_date = today;
            state.daily_upload_count = 0;
        }
        ++state.daily_upload_count;
        if (!platform::listings::save_state(listings_dir_, state, store_error)) {
            return send_text(client_fd, 500, "Internal Server Error", "application/json", json_error_body(store_error));
        }
        return send_text(client_fd, 200, "OK", "application/json", build_listings_state_json());
    }

    if (request.method == "POST" && path == "/api/listings/active-image") {
        const auto fields = parse_urlencoded_form(request.body);
        const auto action_it = fields.find("action");
        const auto action = action_it != fields.end() ? lowercase(trim(action_it->second)) : std::string();
        if (action == "clear") {
            std::string store_error;
            auto state = platform::listings::load_state(listings_dir_, store_error);
            state.active_image_filename.clear();
            state.active_image_original_name.clear();
            state.active_image_mime_type.clear();
            state.active_image_created_at.clear();
            if (!platform::listings::save_state(listings_dir_, state, store_error)) {
                return send_text(client_fd, 500, "Internal Server Error", "application/json", json_error_body(store_error));
            }
        }
        return send_text(client_fd, 200, "OK", "application/json", build_listings_state_json());
    }

    if (request.method == "POST" && path == "/api/listings/personalities") {
        const auto fields = parse_urlencoded_form(request.body);
        const auto field = [&](std::string_view name) -> std::string {
            const auto it = fields.find(std::string(name));
            return it == fields.end() ? std::string() : it->second;
        };
        const auto action = lowercase(trim(field("action")));
        std::string store_error;
        auto personalities = platform::listings::load_personalities(listings_dir_, store_error);
        if (!store_error.empty()) {
            return send_text(client_fd, 500, "Internal Server Error", "application/json", json_error_body(store_error));
        }
        auto state = platform::listings::load_state(listings_dir_, store_error);

        if (action == "select") {
            const auto id = trim(field("id"));
            const auto found = std::any_of(personalities.begin(), personalities.end(), [&](const auto& personality) {
                return personality.id == id;
            });
            if (!found) {
                return send_text(client_fd, 400, "Bad Request", "application/json",
                                 json_error_body("Listing style not found."));
            }
            state.selected_personality_id = id;
        }
        else if (action == "create" || action == "update") {
            const auto name = trim(field("name"));
            const auto prompt = trim(field("prompt"));
            if (name.empty()) {
                return send_text(client_fd, 400, "Bad Request", "application/json",
                                 json_error_body("Listing style name is required."));
            }
            if (prompt.empty()) {
                return send_text(client_fd, 400, "Bad Request", "application/json",
                                 json_error_body("Listing style prompt is required."));
            }
            if (action == "create") {
                platform::listings::Personality personality;
                personality.id = unique_upload_name("p", "");
                personality.name = name;
                personality.prompt = prompt;
                personalities.push_back(personality);
                state.selected_personality_id = personality.id;
            }
            else {
                const auto id = trim(field("id"));
                auto it = std::find_if(personalities.begin(), personalities.end(), [&](const auto& personality) {
                    return personality.id == id;
                });
                if (it == personalities.end()) {
                    return send_text(client_fd, 404, "Not Found", "application/json",
                                     json_error_body("Listing style not found."));
                }
                it->name = name;
                it->prompt = prompt;
                state.selected_personality_id = it->id;
            }
        }
        else if (action == "delete") {
            const auto id = trim(field("id"));
            if (personalities.size() <= 1) {
                return send_text(client_fd, 400, "Bad Request", "application/json",
                                 json_error_body("Keep at least one listing style."));
            }
            const auto before = personalities.size();
            personalities.erase(
                std::remove_if(personalities.begin(), personalities.end(), [&](const auto& personality) {
                    return personality.id == id;
                }),
                personalities.end());
            if (personalities.size() == before) {
                return send_text(client_fd, 404, "Not Found", "application/json",
                                 json_error_body("Listing style not found."));
            }
            if (state.selected_personality_id == id) {
                state.selected_personality_id = personalities.empty() ? std::string() : personalities.front().id;
            }
        }
        else {
            return send_text(client_fd, 400, "Bad Request", "application/json",
                             json_error_body("Unsupported listing style action."));
        }

        if (!platform::listings::save_personalities(listings_dir_, personalities, store_error)) {
            return send_text(client_fd, 500, "Internal Server Error", "application/json", json_error_body(store_error));
        }
        if (!platform::listings::save_state(listings_dir_, state, store_error)) {
            return send_text(client_fd, 500, "Internal Server Error", "application/json", json_error_body(store_error));
        }
        return send_text(client_fd, 200, "OK", "application/json", build_listings_state_json());
    }

    if (request.method == "POST" && path == "/api/listings/deepseek-settings") {
        const auto fields = parse_urlencoded_form(request.body);
        const auto field = [&](std::string_view name) -> std::string {
            const auto it = fields.find(std::string(name));
            return it == fields.end() ? std::string() : it->second;
        };
        std::string store_error;
        auto state = platform::listings::load_state(listings_dir_, store_error);
        const auto enabled_it = fields.find("enabled");
        if (enabled_it != fields.end()) {
            const auto enabled = lowercase(trim(enabled_it->second));
            state.deepseek_enabled = enabled == "yes" || enabled == "true" ||
                                     enabled == "1" || enabled == "on";
        }
        const auto thinking_it = fields.find("reasoning");
        if (thinking_it != fields.end()) {
            const auto thinking = lowercase(trim(thinking_it->second));
            if (!app::Settings::is_supported_deepseek_thinking(thinking)) {
                return send_text(client_fd, 400, "Bad Request", "application/json",
                                 json_error_body("Unsupported DeepSeek reasoning setting."));
            }
            state.deepseek_thinking = thinking;
        }
        if (!platform::listings::save_state(listings_dir_, state, store_error)) {
            return send_text(client_fd, 500, "Internal Server Error", "application/json", json_error_body(store_error));
        }
        return send_text(client_fd, 200, "OK", "application/json", build_listings_state_json());
    }

    if (request.method == "POST" && path == "/api/listings/custom-instructions") {
        const auto fields = parse_urlencoded_form(request.body);
        std::string store_error;
        auto state = platform::listings::load_state(listings_dir_, store_error);
        const auto it = fields.find("instructions");
        state.custom_instructions = it == fields.end() ? std::string() : it->second;
        if (!platform::listings::save_state(listings_dir_, state, store_error)) {
            return send_text(client_fd, 500, "Internal Server Error", "application/json", json_error_body(store_error));
        }
        return send_text(client_fd, 200, "OK", "application/json", build_listings_state_json());
    }

    if (request.method == "POST" && path == "/api/listings/generate") {
        const auto fields = parse_urlencoded_form(request.body);
        const auto field = [&](std::string_view name) -> std::string {
            const auto it = fields.find(std::string(name));
            return it == fields.end() ? std::string() : it->second;
        };
        std::string store_error;
        auto state = platform::listings::load_state(listings_dir_, store_error);
        if (state.active_image_filename.empty()) {
            return send_text(client_fd, 400, "Bad Request", "application/json",
                             json_error_body("Upload an item image first."));
        }
        const auto image_path = platform::listings::uploads_dir(listings_dir_) / state.active_image_filename;
        std::error_code filesystem_error;
        if (!std::filesystem::is_regular_file(image_path, filesystem_error) || filesystem_error) {
            return send_text(client_fd, 400, "Bad Request", "application/json",
                             json_error_body("Uploaded item image is missing. Upload it again."));
        }

        auto personalities = platform::listings::load_personalities(listings_dir_, store_error);
        if (personalities.empty()) {
            return send_text(client_fd, 400, "Bad Request", "application/json",
                             json_error_body("Create a listing style first."));
        }
        auto requested_id = trim(field("personality_id"));
        if (requested_id.empty()) {
            requested_id = state.selected_personality_id;
        }
        auto personality_it = std::find_if(personalities.begin(), personalities.end(), [&](const auto& personality) {
            return personality.id == requested_id;
        });
        if (personality_it == personalities.end()) {
            personality_it = personalities.begin();
        }

        const auto seller_notes = field("seller_notes");
        const auto custom_instructions = fields.find("custom_instructions") != fields.end()
                                             ? field("custom_instructions")
                                             : state.custom_instructions;
        const auto settings = load_settings_snapshot();
        app::ListingGenerationResult result;
        const auto prompt = build_online_listing_prompt(seller_notes, personality_it->prompt, custom_instructions);
        const auto temp_dir = std::filesystem::temp_directory_path() / "dalicam-webui";
        std::filesystem::create_directories(temp_dir, filesystem_error);
        if (filesystem_error) {
            return send_text(client_fd, 500, "Internal Server Error", "application/json",
                             json_error_body("Unable to create temporary directory."));
        }
        if (state.deepseek_enabled) {
            if (settings.deepseek_api_key.empty()) {
                return send_text(client_fd, 400, "Bad Request", "application/json",
                                 json_error_body("Set the DeepSeek API key in the Chatbot page first."));
            }
            const auto model = settings.deepseek_chat_model.empty()
                                   ? std::string(app::kDefaultDeepSeekChatModel)
                                   : settings.deepseek_chat_model;
            result = app::generate_deepseek_listing_request(settings.deepseek_api_key,
                                                            model,
                                                            prompt,
                                                            image_path,
                                                            temp_dir,
                                                            state.deepseek_thinking);
        }
        else {
            const auto provider = app::Settings::provider_from_setting(settings.generation_provider);
            const auto provider_name = std::string(app::provider_label(provider));
            const auto& api_key = provider == app::GenerationProvider::OpenAI
                                      ? settings.openai_api_key
                                      : (provider == app::GenerationProvider::Meta ? settings.meta_api_key
                                                                                   : settings.gemini_api_key);
            const auto& model = provider == app::GenerationProvider::OpenAI
                                    ? settings.openai_model
                                    : (provider == app::GenerationProvider::Meta ? settings.meta_model
                                                                                 : settings.gemini_model);
            if (api_key.empty()) {
                return send_text(client_fd, 400, "Bad Request", "application/json",
                                 json_error_body("Set the " + provider_name + " API key in DaliCam settings first."));
            }
            result = app::generate_listing_request(provider,
                                                   api_key,
                                                   model,
                                                   prompt,
                                                   image_path,
                                                   temp_dir);
        }
        if (!result.ok) {
            return send_text(client_fd,
                             502,
                             "Bad Gateway",
                             "application/json",
                             json_error_body(result.message.empty() ? "The listing request did not complete." : result.message));
        }

        state.last_draft = result.listing_text;
        state.last_draft_at = current_utc_timestamp();
        state.last_draft_personality_id = personality_it->id;
        state.last_draft_seller_notes = seller_notes;
        if (!platform::listings::save_state(listings_dir_, state, store_error)) {
            return send_text(client_fd, 500, "Internal Server Error", "application/json", json_error_body(store_error));
        }
        return send_text(client_fd, 200, "OK", "application/json", build_listings_state_json());
    }

    if (request.method == "GET" && path == "/chatbot") {
        return send_text(client_fd, 200, "OK", "text/html; charset=utf-8", build_chatbot_page());
    }

    if (request.method == "GET" && path == "/api/chat/state") {
        return send_text(client_fd, 200, "OK", "application/json", build_chat_state_json());
    }

    if (request.method == "POST" && path == "/api/chat/provider") {
        const auto fields = parse_urlencoded_form(request.body);
        const auto field = [&](std::string_view name) -> std::string {
            const auto it = fields.find(std::string(name));
            return it == fields.end() ? std::string() : it->second;
        };
        const auto requested = lowercase(trim(field("provider")));
        const bool valid = requested == "gemini" || requested == "openai" ||
                           requested == "meta" || requested == "deepseek";
        if (!valid) {
            return send_text(client_fd, 400, "Bad Request", "application/json",
                             json_error_body("Unsupported chat provider."));
        }
        auto settings = load_settings_snapshot();
        settings.chat_provider = requested;
        std::string save_error;
        if (!settings.save(settings_path_, save_error)) {
            return send_text(client_fd, 500, "Internal Server Error", "application/json",
                             json_error_body(save_error));
        }
        return send_text(client_fd, 200, "OK", "application/json", build_chat_state_json());
    }

    if (request.method == "POST" && path == "/api/chat/deepseek-settings") {
        const auto fields = parse_urlencoded_form(request.body);
        const auto field = [&](std::string_view name) -> std::string {
            const auto it = fields.find(std::string(name));
            return it == fields.end() ? std::string() : it->second;
        };
        auto settings = load_settings_snapshot();
        const auto api_key = trim(field("api_key"));
        if (!api_key.empty()) {
            settings.deepseek_api_key = api_key;
        }
        const auto thinking_mode = lowercase(trim(field("thinking_mode")));
        if (!thinking_mode.empty()) {
            if (!app::Settings::is_supported_deepseek_thinking(thinking_mode)) {
                return send_text(client_fd, 400, "Bad Request", "application/json",
                                 json_error_body("Unsupported DeepSeek thinking mode."));
            }
            settings.deepseek_thinking = thinking_mode;
        }
        std::string save_error;
        if (!settings.save(settings_path_, save_error)) {
            return send_text(client_fd, 500, "Internal Server Error", "application/json",
                             json_error_body(save_error));
        }
        return send_text(client_fd, 200, "OK", "application/json", build_chat_state_json());
    }

    if (request.method == "POST" && path == "/api/chat/voice-settings") {
        const auto fields = parse_urlencoded_form(request.body);
        const auto field = [&](std::string_view name) -> std::string {
            const auto it = fields.find(std::string(name));
            return it == fields.end() ? std::string() : it->second;
        };
        auto settings = load_settings_snapshot();
        const auto enabled = lowercase(trim(field("enabled")));
        if (!enabled.empty()) {
            if (enabled != "yes" && enabled != "no" && enabled != "on" && enabled != "off") {
                return send_text(client_fd, 400, "Bad Request", "application/json",
                                 json_error_body("Unsupported voice mode value."));
            }
            settings.voice_mode_enabled = enabled == "yes" || enabled == "on";
        }
        const auto voice = trim(field("voice"));
        if (!voice.empty()) {
            if (!app::Settings::is_supported_voice(voice)) {
                return send_text(client_fd, 400, "Bad Request", "application/json",
                                 json_error_body("Unsupported Gemini voice."));
            }
            settings.voice_name = voice;
        }
        std::string save_error;
        if (!settings.save(settings_path_, save_error)) {
            return send_text(client_fd, 500, "Internal Server Error", "application/json",
                             json_error_body(save_error));
        }
        return send_text(client_fd, 200, "OK", "application/json", build_chat_state_json());
    }

    if (request.method == "POST" && path == "/api/chat/model") {
        const auto fields = parse_urlencoded_form(request.body);
        const auto field = [&](std::string_view name) -> std::string {
            const auto it = fields.find(std::string(name));
            return it == fields.end() ? std::string() : it->second;
        };
        const auto model = trim(field("model"));
        auto settings = load_settings_snapshot();
        const auto provider = app::effective_chat_provider(
            settings.chat_provider,
            app::Settings::provider_from_setting(settings.generation_provider));
        bool supported = false;
        if (provider == app::ChatProvider::OpenAI) {
            supported = app::Settings::is_supported_openai_chat_model(model);
            if (supported) {
                settings.openai_chat_model = model;
            }
        }
        else if (provider == app::ChatProvider::Meta) {
            supported = app::Settings::is_supported_meta_chat_model(model);
            if (supported) {
                settings.meta_chat_model = model;
            }
        }
        else if (provider == app::ChatProvider::DeepSeek) {
            supported = app::Settings::is_supported_deepseek_chat_model(model);
            if (supported) {
                settings.deepseek_chat_model = model;
            }
        }
        else {
            supported = app::Settings::is_supported_gemini_chat_model(model);
            if (supported) {
                settings.gemini_chat_model = model;
            }
        }
        if (!supported) {
            return send_text(client_fd, 400, "Bad Request", "application/json",
                             json_error_body("Unsupported chat model for " +
                                             std::string(app::chat_provider_label(provider)) + "."));
        }
        std::string save_error;
        if (!settings.save(settings_path_, save_error)) {
            return send_text(client_fd, 500, "Internal Server Error", "application/json",
                             json_error_body(save_error));
        }
        return send_text(client_fd, 200, "OK", "application/json", build_chat_state_json());
    }

    if (request.method == "POST" && path == "/api/chat/personalities") {
        const auto fields = parse_urlencoded_form(request.body);
        const auto field = [&](std::string_view name) -> std::string {
            const auto it = fields.find(std::string(name));
            return it == fields.end() ? std::string() : it->second;
        };
        const auto action = lowercase(trim(field("action")));
        std::string store_error;
        auto personalities = platform::chat::load_personalities(chat_dir_, store_error);
        if (!store_error.empty()) {
            return send_text(client_fd, 500, "Internal Server Error", "application/json",
                             json_error_body(store_error));
        }
        auto state = platform::chat::load_state(chat_dir_, store_error);

        if (action == "select") {
            const auto id = trim(field("id"));
            const auto found = std::any_of(personalities.begin(), personalities.end(), [&](const auto& personality) {
                return personality.id == id;
            });
            if (!found) {
                return send_text(client_fd, 400, "Bad Request", "application/json",
                                 json_error_body("Chat persona not found."));
            }
            state.selected_personality_id = id;
        }
        else if (action == "create" || action == "update") {
            const auto name = trim(field("name"));
            const auto prompt = trim(field("prompt"));
            if (name.empty()) {
                return send_text(client_fd, 400, "Bad Request", "application/json",
                                 json_error_body("Chat persona name is required."));
            }
            if (prompt.empty()) {
                return send_text(client_fd, 400, "Bad Request", "application/json",
                                 json_error_body("Chat persona prompt is required."));
            }
            if (action == "create") {
                platform::chat::Personality personality;
                personality.id = unique_upload_name("chatp", "");
                personality.name = name;
                personality.prompt = prompt;
                personalities.push_back(personality);
                state.selected_personality_id = personality.id;
            }
            else {
                const auto id = trim(field("id"));
                auto it = std::find_if(personalities.begin(), personalities.end(), [&](const auto& personality) {
                    return personality.id == id;
                });
                if (it == personalities.end()) {
                    return send_text(client_fd, 404, "Not Found", "application/json",
                                     json_error_body("Chat persona not found."));
                }
                it->name = name;
                it->prompt = prompt;
                state.selected_personality_id = it->id;
            }
        }
        else if (action == "delete") {
            const auto id = trim(field("id"));
            if (personalities.size() <= 1) {
                return send_text(client_fd, 400, "Bad Request", "application/json",
                                 json_error_body("Keep at least one chat persona."));
            }
            const auto before = personalities.size();
            personalities.erase(
                std::remove_if(personalities.begin(), personalities.end(), [&](const auto& personality) {
                    return personality.id == id;
                }),
                personalities.end());
            if (personalities.size() == before) {
                return send_text(client_fd, 404, "Not Found", "application/json",
                                 json_error_body("Chat persona not found."));
            }
            if (state.selected_personality_id == id) {
                state.selected_personality_id = personalities.empty() ? std::string() : personalities.front().id;
            }
        }
        else {
            return send_text(client_fd, 400, "Bad Request", "application/json",
                             json_error_body("Unsupported chat persona action."));
        }

        if (!platform::chat::save_personalities(chat_dir_, personalities, store_error)) {
            return send_text(client_fd, 500, "Internal Server Error", "application/json",
                             json_error_body(store_error));
        }
        if (!platform::chat::save_state(chat_dir_, state, store_error)) {
            return send_text(client_fd, 500, "Internal Server Error", "application/json",
                             json_error_body(store_error));
        }
        return send_text(client_fd, 200, "OK", "application/json", build_chat_state_json());
    }

    if (request.method == "POST" && path == "/api/chat/sessions") {
        const auto fields = parse_urlencoded_form(request.body);
        const auto field = [&](std::string_view name) -> std::string {
            const auto it = fields.find(std::string(name));
            return it == fields.end() ? std::string() : it->second;
        };
        const auto action = lowercase(trim(field("action")));
        std::string store_error;
        auto state = platform::chat::load_state(chat_dir_, store_error);

        if (action == "new") {
            platform::chat::Session session;
            session.id = platform::chat::make_session_id();
            session.title = "New Chat";
            session.created_at = platform::chat::make_message_timestamp();
            session.updated_at = session.created_at;
            if (!platform::chat::save_session(chat_dir_,
                                              session,
                                              store_error,
                                              platform::chat::history_limit_bytes(
                                                  load_settings_snapshot().chat_history_limit_mb))) {
                return send_text(client_fd, 500, "Internal Server Error", "application/json",
                                 json_error_body(store_error));
            }
            state.selected_session_id = session.id;
        }
        else if (action == "select") {
            const auto id = trim(field("id"));
            std::string load_error;
            const auto loaded = platform::chat::load_session(chat_dir_, id, load_error);
            if (!loaded || !loaded->preset_id.empty()) {
                return send_text(client_fd, 404, "Not Found", "application/json",
                                 json_error_body("Chat session not found."));
            }
            state.selected_session_id = id;
        }
        else if (action == "delete") {
            const auto id = trim(field("id"));
            std::string load_error;
            const auto loaded = platform::chat::load_session(chat_dir_, id, load_error);
            if (loaded && !loaded->preset_id.empty()) {
                return send_text(client_fd, 400, "Bad Request", "application/json",
                                 json_error_body("Game sessions are managed on the Games page."));
            }
            if (!platform::chat::delete_session(chat_dir_, id, store_error)) {
                return send_text(client_fd, 404, "Not Found", "application/json",
                                 json_error_body(store_error.empty() ? "Chat session not found." : store_error));
            }
            if (state.selected_session_id == id) {
                auto sessions = platform::chat::list_sessions(chat_dir_, store_error);
                state.selected_session_id.clear();
                for (const auto& summary : sessions) {
                    if (summary.preset_id.empty()) {
                        state.selected_session_id = summary.id;
                        break;
                    }
                }
            }
        }
        else {
            return send_text(client_fd, 400, "Bad Request", "application/json",
                             json_error_body("Unsupported chat session action."));
        }

        if (!platform::chat::save_state(chat_dir_, state, store_error)) {
            return send_text(client_fd, 500, "Internal Server Error", "application/json",
                             json_error_body(store_error));
        }
        return send_text(client_fd, 200, "OK", "application/json", build_chat_state_json());
    }

    if (request.method == "POST" && path == "/api/word-games/start") {
        const auto fields = parse_urlencoded_form(request.body);
        const auto field = [&](std::string_view name) -> std::string {
            const auto it = fields.find(std::string(name));
            return it == fields.end() ? std::string() : it->second;
        };
        const auto preset_id = trim(field("preset_id"));
        const auto* preset = app::find_word_game_preset(preset_id);
        if (!preset) {
            return send_text(client_fd, 400, "Bad Request", "application/json",
                             json_error_body("Unknown word game preset."));
        }

        auto settings = load_settings_snapshot();
        const auto provider = app::effective_chat_provider(
            settings.chat_provider,
            app::Settings::provider_from_setting(settings.generation_provider));
        const auto& api_key = provider == app::ChatProvider::OpenAI
                                  ? settings.openai_api_key
                                  : (provider == app::ChatProvider::Meta
                                         ? settings.meta_api_key
                                         : (provider == app::ChatProvider::DeepSeek
                                                ? settings.deepseek_api_key
                                                : settings.gemini_api_key));
        if (api_key.empty()) {
            return send_text(client_fd, 400, "Bad Request", "application/json",
                             json_error_body("Set the " + std::string(app::chat_provider_label(provider)) +
                                             " API key in DaliCam settings first."));
        }
        if (preset->image_per_turn) {
            std::string image_reason;
            if (!app::adventure_image_available(settings, image_reason)) {
                return send_text(client_fd, 400, "Bad Request", "application/json",
                                 json_error_body(image_reason));
            }
        }
        std::string source_image_ref;
        if (preset->requires_start_image) {
            source_image_ref = trim(field("source_image"));
            const std::string source_noun =
                preset->source_image_noun && preset->source_image_noun[0] != '\0'
                    ? preset->source_image_noun
                    : "photo";
            const app::Paths app_paths(settings_path_.parent_path());
            if (source_image_ref.empty()) {
                return send_text(client_fd, 400, "Bad Request", "application/json",
                                 json_error_body("Upload a starting " + source_noun + " first."));
            }
            if (!app::resolve_adventure_source_path(app_paths, source_image_ref)) {
                return send_text(client_fd, 400, "Bad Request", "application/json",
                                 json_error_body("Starting " + source_noun +
                                                 " not found. Upload it again."));
            }
        }

        settings.word_game_preset = preset->id;
        std::string save_error;
        if (!settings.save(settings_path_, save_error)) {
            return send_text(client_fd, 500, "Internal Server Error", "application/json",
                             json_error_body(save_error));
        }

        std::string store_error;
        if (!platform::chat::ensure_directories(chat_dir_, store_error)) {
            return send_text(client_fd, 500, "Internal Server Error", "application/json",
                             json_error_body(store_error));
        }
        auto state = platform::chat::load_state(chat_dir_, store_error);
        platform::chat::Session session;
        session.id = platform::chat::make_session_id();
        session.title = preset->name;
        session.preset_id = preset->id;
        session.created_at = platform::chat::make_message_timestamp();
        session.updated_at = session.created_at;
        session.source_image = source_image_ref;
        if (preset->setup_message != nullptr) {
            platform::chat::Message setup;
            setup.role = "assistant";
            setup.content = preset->setup_message;
            setup.created_at = platform::chat::make_message_timestamp();
            session.messages.push_back(setup);
        }
        if (!platform::chat::save_session(
                chat_dir_,
                session,
                store_error,
                platform::chat::history_limit_bytes(settings.chat_history_limit_mb))) {
            return send_text(client_fd, 500, "Internal Server Error", "application/json",
                             json_error_body(store_error));
        }
        state.selected_game_session_id = session.id;
        if (!state.selected_session_id.empty()) {
            std::string legacy_error;
            const auto legacy = platform::chat::load_session(chat_dir_, state.selected_session_id, legacy_error);
            if (legacy && !legacy->preset_id.empty()) {
                state.selected_session_id.clear();
            }
        }
        if (!platform::chat::save_state(chat_dir_, state, store_error)) {
            return send_text(client_fd, 500, "Internal Server Error", "application/json",
                             json_error_body(store_error));
        }
        std::ostringstream body;
        body << "{\"ok\":true,\"presetId\":\"" << json_escape(preset->id) << "\""
             << ",\"presetName\":\"" << json_escape(preset->name) << "\""
             << ",\"sessionId\":\"" << json_escape(session.id) << "\""
             << ",\"setup\":" << (preset->setup_message != nullptr ? "true" : "false")
             << ",\"starter\":\"" << json_escape(preset->starter_prompt) << "\""
             << ",\"sourceImage\":\"" << json_escape(session.source_image) << "\"}";
        return send_text(client_fd, 200, "OK", "application/json", body.str());
    }

    if (request.method == "POST" && path == "/api/word-games/source-image") {
        const auto content_type = header_value(request, "Content-Type").value_or("");
        const auto filename = header_value(request, "X-Filename").value_or("");
        const auto extension = upload_extension(content_type, filename);
        if (extension.empty()) {
            return send_text(client_fd, 415, "Unsupported Media Type", "application/json",
                             json_error_body("Please upload a PNG or JPEG image."));
        }
        if (request.body.empty()) {
            return send_text(client_fd, 400, "Bad Request", "application/json",
                             json_error_body("Image upload is empty."));
        }
        std::error_code filesystem_error;
        std::filesystem::create_directories(uploads_dir_, filesystem_error);
        if (filesystem_error) {
            return send_text(client_fd, 500, "Internal Server Error", "application/json",
                             json_error_body("Unable to create uploads directory."));
        }
        const auto upload_path = uploads_dir_ / unique_upload_name("photo", extension);
        std::ofstream file(upload_path, std::ios::binary);
        if (!file) {
            return send_text(client_fd, 500, "Internal Server Error", "application/json",
                             json_error_body("Unable to create upload file."));
        }
        file.write(request.body.data(), static_cast<std::streamsize>(request.body.size()));
        if (!file) {
            return send_text(client_fd, 500, "Internal Server Error", "application/json",
                             json_error_body("Unable to write upload file."));
        }
        file.flush();
        file.close();
        const auto ref = app::make_adventure_source_ref("uploads", upload_path.filename().string());
        std::ostringstream body;
        body << "{\"ok\":true,\"sourceImage\":\"" << json_escape(ref) << "\""
             << ",\"filename\":\"" << json_escape(upload_path.filename().string()) << "\""
             << ",\"imageUrl\":\"/uploads/raw/" << json_escape(url_encode(upload_path.filename().string())) << "\"}";
        return send_text(client_fd, 200, "OK", "application/json", body.str());
    }

    if (request.method == "GET" && path == "/api/word-games/state") {
        return send_text(client_fd, 200, "OK", "application/json", build_game_bot_state_json());
    }

    if (request.method == "POST" && path == "/api/word-games/select") {
        const auto fields = parse_urlencoded_form(request.body);
        const auto field = [&](std::string_view name) -> std::string {
            const auto it = fields.find(std::string(name));
            return it == fields.end() ? std::string() : it->second;
        };
        const auto* preset = app::find_word_game_preset(trim(field("preset_id")));
        if (!preset) {
            return send_text(client_fd, 400, "Bad Request", "application/json",
                             json_error_body("Unknown word game preset."));
        }
        auto settings = load_settings_snapshot();
        settings.word_game_preset = preset->id;
        std::string save_error;
        if (!settings.save(settings_path_, save_error)) {
            return send_text(client_fd, 500, "Internal Server Error", "application/json",
                             json_error_body(save_error));
        }
        std::string store_error;
        if (!platform::chat::ensure_directories(chat_dir_, store_error)) {
            return send_text(client_fd, 500, "Internal Server Error", "application/json",
                             json_error_body(store_error));
        }
        auto state = platform::chat::load_state(chat_dir_, store_error);
        const auto sessions = platform::chat::list_sessions(chat_dir_, store_error);
        std::string chosen_id;
        if (!state.selected_game_session_id.empty()) {
            const auto it = std::find_if(sessions.begin(), sessions.end(), [&](const auto& summary) {
                return summary.id == state.selected_game_session_id && summary.preset_id == preset->id;
            });
            if (it != sessions.end()) {
                chosen_id = it->id;
            }
        }
        if (chosen_id.empty()) {
            const auto it = std::find_if(sessions.begin(), sessions.end(), [&](const auto& summary) {
                return summary.preset_id == preset->id;
            });
            if (it != sessions.end()) {
                chosen_id = it->id;
            }
        }
        state.selected_game_session_id = chosen_id;
        if (!platform::chat::save_state(chat_dir_, state, store_error)) {
            return send_text(client_fd, 500, "Internal Server Error", "application/json",
                             json_error_body(store_error));
        }
        return send_text(client_fd, 200, "OK", "application/json", build_game_bot_state_json());
    }

    if (request.method == "POST" && path == "/api/word-games/send") {
        const auto fields = parse_urlencoded_form(request.body);
        const auto field = [&](std::string_view name) -> std::string {
            const auto it = fields.find(std::string(name));
            return it == fields.end() ? std::string() : it->second;
        };
        const auto message_text = trim(field("message"));
        if (message_text.empty()) {
            return send_text(client_fd, 400, "Bad Request", "application/json",
                             json_error_body("Enter a game message first."));
        }
        const auto settings = load_settings_snapshot();
        const auto* preset = app::find_word_game_preset(
            app::normalize_word_game_preset_id(settings.word_game_preset));
        if (!preset) {
            return send_text(client_fd, 400, "Bad Request", "application/json",
                             json_error_body("Unknown word game preset."));
        }
        const auto provider = app::effective_chat_provider(
            settings.chat_provider,
            app::Settings::provider_from_setting(settings.generation_provider));
        const auto& api_key = provider == app::ChatProvider::OpenAI
                                  ? settings.openai_api_key
                                  : (provider == app::ChatProvider::Meta
                                         ? settings.meta_api_key
                                         : (provider == app::ChatProvider::DeepSeek
                                                ? settings.deepseek_api_key
                                                : settings.gemini_api_key));
        const auto& model = provider == app::ChatProvider::OpenAI
                                ? settings.openai_chat_model
                                : (provider == app::ChatProvider::Meta
                                       ? settings.meta_chat_model
                                       : (provider == app::ChatProvider::DeepSeek
                                              ? settings.deepseek_chat_model
                                              : settings.gemini_chat_model));
        if (api_key.empty()) {
            return send_text(client_fd, 400, "Bad Request", "application/json",
                             json_error_body("Set the " + std::string(app::chat_provider_label(provider)) +
                                             " API key in DaliCam settings first."));
        }
        if (preset->image_per_turn) {
            std::string image_reason;
            if (!app::adventure_image_available(settings, image_reason)) {
                return send_text(client_fd, 400, "Bad Request", "application/json",
                                 json_error_body(image_reason));
            }
        }
        std::string store_error;
        if (!platform::chat::ensure_directories(chat_dir_, store_error)) {
            return send_text(client_fd, 500, "Internal Server Error", "application/json",
                             json_error_body(store_error));
        }
        auto state = platform::chat::load_state(chat_dir_, store_error);
        std::optional<platform::chat::Session> session;
        if (!state.selected_game_session_id.empty()) {
            auto loaded = platform::chat::load_session(chat_dir_, state.selected_game_session_id, store_error);
            if (loaded && loaded->preset_id == preset->id) {
                session = std::move(loaded);
            }
        }
        if (!session) {
            platform::chat::Session fresh;
            fresh.id = platform::chat::make_session_id();
            fresh.title = preset->name;
            fresh.preset_id = preset->id;
            fresh.created_at = platform::chat::make_message_timestamp();
            fresh.updated_at = fresh.created_at;
            if (preset->setup_message != nullptr) {
                platform::chat::Message setup;
                setup.role = "assistant";
                setup.content = preset->setup_message;
                setup.created_at = fresh.created_at;
                fresh.messages.push_back(setup);
            }
            session = std::move(fresh);
        }
        std::optional<std::filesystem::path> source_image_path;
        if (preset->requires_start_image) {
            const app::Paths app_paths(settings_path_.parent_path());
            source_image_path = app::resolve_adventure_source_path(app_paths, session->source_image);
            if (!source_image_path) {
                const std::string source_noun =
                    preset->source_image_noun && preset->source_image_noun[0] != '\0'
                        ? preset->source_image_noun
                        : "photo";
                return send_text(
                    client_fd,
                    400,
                    "Bad Request",
                    "application/json",
                    json_error_body("Starting " + source_noun + " is missing. Upload a new " +
                                    source_noun + " and start a new " + preset->name + "."));
            }
        }
        std::vector<app::ChatTurn> history;
        std::size_t total_chars = 0;
        for (auto it = session->messages.rbegin();
             it != session->messages.rend() && history.size() < 30;
             ++it) {
            std::string history_content = it->content;
            if (preset->image_per_turn && it->role == "assistant" &&
                !it->image_prompt.empty()) {
                history_content += "\n<scene_image>";
                history_content += it->image_prompt;
                history_content += "</scene_image>";
            }
            if (!history.empty() && total_chars + history_content.size() > 24000) {
                break;
            }
            total_chars += history_content.size();
            history.push_back(app::ChatTurn{it->role, std::move(history_content)});
        }
        std::reverse(history.begin(), history.end());
        history.push_back(app::ChatTurn{"user", message_text});
        const auto temp_dir = std::filesystem::temp_directory_path() / "dalicam-webui";
        const auto completion = app::send_chat_request(provider,
                                                       api_key,
                                                       model,
                                                       preset->system_prompt,
                                                       history,
                                                       temp_dir,
                                                       settings.deepseek_thinking);
        if (!completion.ok) {
            return send_text(client_fd, 502, "Bad Gateway", "application/json",
                             json_error_body(completion.message.empty()
                                                 ? "Game request failed."
                                                 : completion.message));
        }
        const auto now = platform::chat::make_message_timestamp();
        std::string visible_reply = completion.reply;
        std::string image_prompt;
        std::string image_file;
        std::string image_error;
        if (preset->image_per_turn) {
            auto parts = app::split_illustrated_reply(completion.reply);
            visible_reply = std::move(parts.visible_text);
            image_prompt = std::move(parts.image_prompt);
            const app::Paths paths(settings_path_.parent_path());
            const auto image_result = app::generate_adventure_image(settings,
                                                                    paths,
                                                                    parts.image_prompt,
                                                                    session->id,
                                                                    preset->id,
                                                                    preset->name,
                                                                    source_image_path);
            if (image_result.ok) {
                image_file = image_result.filename;
            }
            else {
                image_error = image_result.message.empty()
                                  ? std::string("Image generation failed.")
                                  : image_result.message;
            }
        }
        platform::chat::Message user_message;
        user_message.role = "user";
        user_message.content = message_text;
        user_message.created_at = now;
        session->messages.push_back(std::move(user_message));
        platform::chat::Message assistant_message;
        assistant_message.role = "assistant";
        assistant_message.content = visible_reply;
        assistant_message.created_at = now;
        assistant_message.image_file = image_file;
        assistant_message.image_prompt = image_prompt;
        assistant_message.image_error = image_error;
        session->messages.push_back(std::move(assistant_message));
        if (session->title.empty() || session->title == "New Chat") {
            session->title = preset->name;
        }
        if (session->created_at.empty()) {
            session->created_at = now;
        }
        session->updated_at = now;
        if (!platform::chat::save_session(chat_dir_,
                                          *session,
                                          store_error,
                                          platform::chat::history_limit_bytes(
                                              settings.chat_history_limit_mb))) {
            return send_text(client_fd, 500, "Internal Server Error", "application/json",
                             json_error_body(store_error));
        }
        state.selected_game_session_id = session->id;
        if (!platform::chat::save_state(chat_dir_, state, store_error)) {
            return send_text(client_fd, 500, "Internal Server Error", "application/json",
                             json_error_body(store_error));
        }
        return send_text(client_fd, 200, "OK", "application/json", build_game_bot_state_json());
    }

    if (request.method == "POST" && path == "/api/chat/send") {
        const auto fields = parse_urlencoded_form(request.body);
        const auto field = [&](std::string_view name) -> std::string {
            const auto it = fields.find(std::string(name));
            return it == fields.end() ? std::string() : it->second;
        };
        const auto message_text = trim(field("message"));
        if (message_text.empty()) {
            return send_text(client_fd, 400, "Bad Request", "application/json",
                             json_error_body("Enter a chat message first."));
        }

        const auto settings = load_settings_snapshot();
        const auto provider = app::effective_chat_provider(
            settings.chat_provider,
            app::Settings::provider_from_setting(settings.generation_provider));
        const auto& api_key = provider == app::ChatProvider::OpenAI
                                  ? settings.openai_api_key
                                  : (provider == app::ChatProvider::Meta
                                         ? settings.meta_api_key
                                         : (provider == app::ChatProvider::DeepSeek
                                                ? settings.deepseek_api_key
                                                : settings.gemini_api_key));
        const auto& model = provider == app::ChatProvider::OpenAI
                                ? settings.openai_chat_model
                                : (provider == app::ChatProvider::Meta
                                       ? settings.meta_chat_model
                                       : (provider == app::ChatProvider::DeepSeek
                                              ? settings.deepseek_chat_model
                                              : settings.gemini_chat_model));
        if (api_key.empty()) {
            return send_text(client_fd, 400, "Bad Request", "application/json",
                             json_error_body("Set the " + std::string(app::chat_provider_label(provider)) +
                                             " API key in DaliCam settings first."));
        }

        std::string store_error;
        if (!platform::chat::ensure_directories(chat_dir_, store_error)) {
            return send_text(client_fd, 500, "Internal Server Error", "application/json",
                             json_error_body(store_error));
        }
        auto personalities = platform::chat::load_personalities(chat_dir_, store_error);
        if (personalities.empty()) {
            return send_text(client_fd, 500, "Internal Server Error", "application/json",
                             json_error_body("No chat personalities are available."));
        }
        auto state = platform::chat::load_state(chat_dir_, store_error);
        auto personality_it = std::find_if(personalities.begin(), personalities.end(), [&](const auto& personality) {
            return personality.id == state.selected_personality_id;
        });
        if (personality_it == personalities.end()) {
            personality_it = personalities.begin();
            state.selected_personality_id = personality_it->id;
        }

        std::optional<platform::chat::Session> session;
        if (!state.selected_session_id.empty()) {
            auto loaded = platform::chat::load_session(chat_dir_, state.selected_session_id, store_error);
            if (loaded && loaded->preset_id.empty()) {
                session = std::move(loaded);
            }
        }
        if (!session) {
            platform::chat::Session fresh;
            fresh.id = platform::chat::make_session_id();
            fresh.title = "New Chat";
            fresh.created_at = platform::chat::make_message_timestamp();
            fresh.updated_at = fresh.created_at;
            session = std::move(fresh);
        }

        std::vector<app::ChatTurn> history;
        std::size_t total_chars = 0;
        for (auto it = session->messages.rbegin();
             it != session->messages.rend() && history.size() < 30;
             ++it) {
            if (!history.empty() && total_chars + it->content.size() > 24000) {
                break;
            }
            history.push_back(app::ChatTurn{it->role, it->content});
            total_chars += it->content.size();
        }
        std::reverse(history.begin(), history.end());
        history.push_back(app::ChatTurn{"user", message_text});

        const std::string system_prompt = personality_it->prompt;
        const auto temp_dir = std::filesystem::temp_directory_path() / "dalicam-webui";
        const auto completion = app::send_chat_request(provider,
                                                       api_key,
                                                       model,
                                                       system_prompt,
                                                       history,
                                                       temp_dir,
                                                       settings.deepseek_thinking);
        if (!completion.ok) {
            return send_text(client_fd, 502, "Bad Gateway", "application/json",
                             json_error_body(completion.message.empty()
                                                 ? "Chat request failed."
                                                 : completion.message));
        }

        const auto now = platform::chat::make_message_timestamp();
        session->messages.push_back(platform::chat::Message{"user", message_text, now});
        session->messages.push_back(platform::chat::Message{"assistant", completion.reply, now});
        if (session->title.empty() || session->title == "New Chat") {
            session->title = platform::chat::make_session_title(message_text);
        }
        if (session->created_at.empty()) {
            session->created_at = now;
        }
        session->updated_at = now;
        if (!platform::chat::save_session(chat_dir_,
                                          *session,
                                          store_error,
                                          platform::chat::history_limit_bytes(
                                              settings.chat_history_limit_mb))) {
            return send_text(client_fd, 500, "Internal Server Error", "application/json",
                             json_error_body(store_error));
        }
        state.selected_session_id = session->id;
        if (!platform::chat::save_state(chat_dir_, state, store_error)) {
            return send_text(client_fd, 500, "Internal Server Error", "application/json",
                             json_error_body(store_error));
        }
        return send_text(client_fd, 200, "OK", "application/json", build_chat_state_json());
    }

    if (request.method == "GET" && path == "/videos") {
        return send_text(client_fd, 200, "OK", "text/html; charset=utf-8", build_videos_page());
    }

    if (request.method == "GET" && path == "/video-gallery") {
        return send_text(client_fd, 200, "OK", "text/html; charset=utf-8", build_video_gallery_page());
    }

    if (request.method == "GET" && path == "/api/videos/state") {
        return send_text(client_fd, 200, "OK", "application/json", build_videos_state_json());
    }

    if (request.method == "GET" && path.rfind("/video-gallery/raw/", 0) == 0) {
        const auto filename = url_decode(path.substr(std::string("/video-gallery/raw/").size()));
        const auto file_path = video_file_by_name(filename);
        if (!file_path) {
            return send_text(client_fd, 404, "Not Found", "application/json",
                             json_error_body("Video not found."));
        }
        std::string file_error;
        if (!send_file(client_fd, *file_path, "video/mp4", file_error)) {
            return send_text(client_fd, 500, "Internal Server Error", "application/json",
                             json_error_body(file_error.empty() ? "Unable to send video." : file_error));
        }
        return true;
    }

    if (request.method == "GET" && path.rfind("/video-gallery/download/", 0) == 0) {
        const auto filename = url_decode(path.substr(std::string("/video-gallery/download/").size()));
        const auto file_path = video_file_by_name(filename);
        if (!file_path) {
            return send_text(client_fd, 404, "Not Found", "application/json",
                             json_error_body("Video not found."));
        }
        const auto headers = std::string("Content-Disposition: attachment; filename=\"") +
                             std::filesystem::path(filename).filename().string() + "\"\r\n";
        std::string file_error;
        if (!send_file(client_fd, *file_path, "video/mp4", file_error, headers)) {
            return send_text(client_fd, 500, "Internal Server Error", "application/json",
                             json_error_body(file_error.empty() ? "Unable to send video." : file_error));
        }
        return true;
    }

    if (request.method == "POST" && path.rfind("/video-gallery/delete/", 0) == 0) {
        const auto filename = url_decode(path.substr(std::string("/video-gallery/delete/").size()));
        const auto file_path = video_file_by_name(filename);
        if (!file_path) {
            const auto body = build_video_gallery_page(
                message_box("Delete failed", "No matching video was found.", false));
            return send_text(client_fd, 404, "Not Found", "text/html; charset=utf-8", body);
        }
        std::error_code remove_error;
        const auto removed = std::filesystem::remove(*file_path, remove_error);
        if (!removed || remove_error) {
            const auto body = build_video_gallery_page(message_box(
                "Delete failed",
                remove_error ? remove_error.message() : "The video could not be deleted.",
                false));
            return send_text(client_fd, 500, "Internal Server Error", "text/html; charset=utf-8", body);
        }
        std::string jobs_error;
        auto jobs = platform::videos::load_jobs(videos_dir_, jobs_error);
        const auto before = jobs.size();
        jobs.erase(std::remove_if(jobs.begin(), jobs.end(), [&](const auto& job) {
                       return job.local_file == filename;
                   }),
                   jobs.end());
        if (jobs.size() != before) {
            (void) platform::videos::save_jobs(videos_dir_, jobs, jobs_error);
        }
        const auto body = build_video_gallery_page(
            message_box("Video deleted", "The video was removed from storage.", true));
        return send_text(client_fd, 200, "OK", "text/html; charset=utf-8", body);
    }

    if (request.method == "POST" && path == "/api/videos/generate") {
        const auto fields = parse_urlencoded_form(request.body);
        const auto field = [&](std::string_view name) -> std::string {
            const auto it = fields.find(std::string(name));
            return it == fields.end() ? std::string() : it->second;
        };
        const auto prompt = trim(field("prompt"));
        if (prompt.empty()) {
            return send_text(client_fd, 400, "Bad Request", "application/json",
                             json_error_body("Enter a video prompt first."));
        }

        const auto settings = load_settings_snapshot();
        const auto provider = app::Settings::provider_from_setting(settings.generation_provider);
        if (provider == app::GenerationProvider::OpenAI) {
            return send_text(client_fd, 400, "Bad Request", "application/json",
                             json_error_body("Video generation is not available for OpenAI. "
                                             "Select Meta or Gemini in DaliCam settings."));
        }

        const int min_duration = provider == app::GenerationProvider::Gemini ? 3 : 4;
        const int max_duration = provider == app::GenerationProvider::Gemini ? 15 : 30;
        int duration = 0;
        try {
            duration = std::stoi(trim(field("duration")));
        }
        catch (...) {
            duration = 0;
        }
        if (duration < min_duration || duration > max_duration) {
            return send_text(client_fd, 400, "Bad Request", "application/json",
                             json_error_body("Video duration must be between " +
                                             std::to_string(min_duration) + " and " +
                                             std::to_string(max_duration) + " seconds for " +
                                             std::string(app::provider_label(provider)) + "."));
        }
        auto ratio = trim(field("ratio"));
        if (ratio.empty()) {
            ratio = "16:9";
        }
        if (provider == app::GenerationProvider::Gemini) {
            if (ratio != "16:9" && ratio != "9:16") {
                return send_text(client_fd, 400, "Bad Request", "application/json",
                                 json_error_body("Gemini Omni supports 16:9 or 9:16 aspect ratio."));
            }
        }
        else {
            const std::array<std::string_view, 6> ratios{{"16:9", "9:16", "4:3", "3:4", "1:1", "21:9"}};
            if (std::find(ratios.begin(), ratios.end(), ratio) == ratios.end()) {
                return send_text(client_fd, 400, "Bad Request", "application/json",
                                 json_error_body("Unsupported video aspect ratio."));
            }
        }

        std::string resolution;
        if (provider == app::GenerationProvider::Gemini) {
            resolution = trim(field("resolution"));
            if (resolution.empty()) {
                resolution = std::string(app::kGeminiVideoDefaultResolution);
            }
            if (resolution != "360p" && resolution != "720p" &&
                resolution != "1080p" && resolution != "4k") {
                return send_text(client_fd, 400, "Bad Request", "application/json",
                                 json_error_body("Unsupported Gemini video resolution."));
            }
        }

        std::optional<std::filesystem::path> reference_image_path;
        const auto reference_source = lowercase(trim(field("reference_source")));
        const auto reference_filename = trim(field("reference_filename"));
        if (!reference_source.empty() && !reference_filename.empty()) {
            std::optional<Source> source;
            if (reference_source == "camera") {
                source = Source::Camera;
            }
            else if (reference_source == "generated") {
                source = Source::Generated;
            }
            else if (reference_source == "uploads") {
                source = Source::Uploads;
            }
            if (!source) {
                return send_text(client_fd, 400, "Bad Request", "application/json",
                                 json_error_body("Unsupported reference image source."));
            }
            const auto image = image_by_name(*source, reference_filename);
            if (!image) {
                return send_text(client_fd, 400, "Bad Request", "application/json",
                                 json_error_body("Reference image was not found."));
            }
            reference_image_path = image->path;
        }

        const auto& api_key = provider == app::GenerationProvider::Gemini
                                  ? settings.gemini_api_key
                                  : settings.meta_api_key;
        if (api_key.empty()) {
            return send_text(client_fd, 400, "Bad Request", "application/json",
                             json_error_body("Set the " +
                                             std::string(app::provider_label(provider)) +
                                             " API key in DaliCam settings first."));
        }

        const auto temp_dir = std::filesystem::temp_directory_path() / "dalicam-webui";
        std::error_code filesystem_error;
        std::filesystem::create_directories(temp_dir, filesystem_error);
        if (filesystem_error) {
            return send_text(client_fd, 500, "Internal Server Error", "application/json",
                             json_error_body("Unable to create temporary directory."));
        }

        app::MetaVideoJobInfo created;
        if (provider == app::GenerationProvider::Gemini) {
            const auto gemini_created = app::create_gemini_video_job(settings.gemini_api_key,
                                                                     prompt,
                                                                     duration,
                                                                     ratio,
                                                                     resolution,
                                                                     reference_image_path,
                                                                     temp_dir);
            created.ok = gemini_created.ok;
            created.message = gemini_created.message;
            created.id = gemini_created.id;
            created.status = gemini_created.status;
            created.progress = gemini_created.progress;
        }
        else {
            created = app::create_meta_video_job(settings.meta_api_key,
                                                 prompt,
                                                 duration,
                                                 ratio,
                                                 reference_image_path,
                                                 temp_dir);
        }
        if (!created.ok) {
            return send_text(client_fd, 502, "Bad Gateway", "application/json",
                             json_error_body(created.message.empty() ? "Video job could not be created." : created.message));
        }

        std::string jobs_error;
        if (!platform::videos::ensure_directories(videos_dir_, jobs_error)) {
            return send_text(client_fd, 500, "Internal Server Error", "application/json",
                             json_error_body(jobs_error));
        }
        auto jobs = platform::videos::load_jobs(videos_dir_, jobs_error);
        platform::videos::Job job;
        job.id = created.id;
        job.provider = std::string(app::provider_to_string(provider));
        job.prompt = prompt;
        job.status = created.status.empty() ? "queued" : created.status;
        job.progress = created.progress;
        job.duration = duration;
        job.ratio = ratio;
        job.resolution = resolution;
        job.created_at = current_utc_timestamp();
        job.updated_at = job.created_at;
        job.last_polled_at = current_unix_seconds();
        jobs.insert(jobs.begin(), std::move(job));
        if (!platform::videos::save_jobs(videos_dir_, jobs, jobs_error)) {
            return send_text(client_fd, 500, "Internal Server Error", "application/json",
                             json_error_body(jobs_error));
        }
        return send_text(client_fd, 200, "OK", "application/json", build_videos_state_json());
    }

    if (request.method == "POST" && path == "/upload") {
        const auto content_type = header_value(request, "Content-Type").value_or("");
        const auto filename = header_value(request, "X-Filename").value_or("");
        const auto extension = upload_extension(content_type, filename);
        if (extension.empty()) {
            const auto body = make_error_page(415, "Unsupported Media Type", "Please upload a PNG or JPEG image.");
            return send_text(client_fd, 415, "Unsupported Media Type", "text/html; charset=utf-8", body);
        }

        std::error_code filesystem_error;
        std::filesystem::create_directories(uploads_dir_, filesystem_error);
        if (filesystem_error) {
            const auto body = make_error_page(500, "Internal Server Error", filesystem_error.message());
            return send_text(client_fd, 500, "Internal Server Error", "text/html; charset=utf-8", body);
        }

        const auto upload_path = uploads_dir_ / unique_upload_name("upload", extension);
        std::ofstream file(upload_path, std::ios::binary);
        if (!file) {
            const auto body = make_error_page(500, "Internal Server Error", "Unable to create upload file");
            return send_text(client_fd, 500, "Internal Server Error", "text/html; charset=utf-8", body);
        }
        file.write(request.body.data(), static_cast<std::streamsize>(request.body.size()));
        if (!file) {
            const auto body = make_error_page(500, "Internal Server Error", "Unable to write upload file");
            return send_text(client_fd, 500, "Internal Server Error", "text/html; charset=utf-8", body);
        }
        file.flush();
        file.close();

        std::optional<LatestImage> current;
        if (const auto image = image_by_name(Source::Uploads, upload_path.filename().string())) {
            current = LatestImage{Source::Uploads, *image};
        }
        if (!current) {
            current = latest_image_any();
        }
        write_sync_state(current, "settings");
        const auto settings = load_settings_snapshot();
        const auto body = build_settings_page(settings,
                                              current,
                                              message_box("Upload saved",
                                                          "The image was stored and should appear in the preview shortly.",
                                                          true));
        return send_text(client_fd, 200, "OK", "text/html; charset=utf-8", body);
    }

    if (request.method == "POST" && path == "/capture") {
        app::Settings settings = load_settings_snapshot();
        std::error_code filesystem_error;
        std::filesystem::create_directories(camera_dir_, filesystem_error);
        if (filesystem_error) {
            const auto body = build_settings_page(settings,
                                                  latest_image_any(),
                                                  message_box("Capture failed", filesystem_error.message(), false));
            return send_text(client_fd, 500, "Internal Server Error", "text/html; charset=utf-8", body);
        }

        const auto capture_path = camera_dir_ / unique_upload_name("CAM_", ".jpg");
        const auto result = platform::camera::capture_photo(capture_path);
        if (!result.success) {
            const auto body = build_settings_page(settings,
                                                  latest_image_any(),
                                                  message_box("Capture failed",
                                                              result.error.empty() ? "The camera could not capture a photo." : result.error,
                                                              false));
            return send_text(client_fd, 500, "Internal Server Error", "text/html; charset=utf-8", body);
        }

        std::optional<LatestImage> current;
        if (const auto image = image_by_name(Source::Camera, capture_path.filename().string())) {
            current = LatestImage{Source::Camera, *image};
        }
        if (!current) {
            current = latest_image_any();
        }
        write_sync_state(current, "settings");
        const auto body = build_settings_page(settings,
                                              current,
                                              message_box("Photo captured",
                                                          "The new photo was saved and should appear in the gallery shortly.",
                                                          true));
        return send_text(client_fd, 200, "OK", "text/html; charset=utf-8", body);
    }

    if (request.method == "POST" && path == "/generate") {
        auto settings = load_settings_snapshot();
        const auto fields = parse_urlencoded_form(request.body);
        const auto prompt_it = fields.find("prompt");
        const std::string user_prompt = prompt_it != fields.end() ? prompt_it->second : std::string();
        const auto mode_it = fields.find("generation_mode");
        const std::string generation_mode =
            mode_it != fields.end() ? lowercase(trim(mode_it->second)) : std::string();
        const bool force_new_image = generation_mode == "new";
        const bool require_source = generation_mode == "edit";

        const std::string prompt = app::build_prompt_for_settings(settings, user_prompt);

        std::optional<std::filesystem::path> source_image_path;
        std::string source_kind_name;
        std::string source_filename_value;
        if (!force_new_image) {
            if (const auto source_it = fields.find("source"); source_it != fields.end()) {
                if (const auto filename_it = fields.find("source_filename"); filename_it != fields.end() && !filename_it->second.empty()) {
                    std::optional<Source> source;
                    const auto lowered_source = lowercase(source_it->second);
                    if (lowered_source == "camera") {
                        source = Source::Camera;
                    }
                    else if (lowered_source == "generated") {
                        source = Source::Generated;
                    }
                    else if (lowered_source == "uploads") {
                        source = Source::Uploads;
                    }

                    if (source) {
                        if (const auto image = image_by_name(*source, filename_it->second)) {
                            source_image_path = image->path;
                            source_kind_name = source_key(*source);
                            source_filename_value = image->filename;
                        }
                    }
                }
            }
        }

        if (require_source && !source_image_path) {
            const auto body = build_settings_page(
                settings,
                latest_image_any(),
                message_box("Generation blocked",
                            "Select an image to edit, or choose Generate new image.",
                            false));
            return send_text(client_fd, 400, "Bad Request", "text/html; charset=utf-8", body);
        }

        if (!source_image_path && !settings.allow_text_only_generation) {
            const auto body = build_settings_page(
                settings,
                latest_image_any(),
                message_box("Generation blocked",
                            "Text-only generation is disabled in Settings. Enable Allow text-only generation to create images from prompts only.",
                            false));
            return send_text(client_fd, 400, "Bad Request", "text/html; charset=utf-8", body);
        }

        const auto provider = app::Settings::provider_from_setting(settings.generation_provider);
        const auto provider_name = std::string(app::provider_label(provider));
        const auto& api_key = provider == app::GenerationProvider::OpenAI
                                  ? settings.openai_api_key
                                  : (provider == app::GenerationProvider::Meta ? settings.meta_api_key
                                                                               : settings.gemini_api_key);
        const auto& model = provider == app::GenerationProvider::OpenAI
                                ? settings.openai_model
                                : (provider == app::GenerationProvider::Meta ? settings.meta_model
                                                                             : settings.gemini_model);
        if (api_key.empty()) {
            const auto body = build_settings_page(settings,
                                                  latest_image_any(),
                                                  message_box("Generation blocked",
                                                              "Set the " + provider_name + " API key first.",
                                                              false));
            return send_text(client_fd, 400, "Bad Request", "text/html; charset=utf-8", body);
        }

        std::error_code filesystem_error;
        std::filesystem::create_directories(generated_dir_, filesystem_error);
        if (filesystem_error) {
            const auto body = build_settings_page(settings,
                                                  latest_image_any(),
                                                  message_box("Generation failed", filesystem_error.message(), false));
            return send_text(client_fd, 500, "Internal Server Error", "text/html; charset=utf-8", body);
        }

        const auto temp_dir = std::filesystem::temp_directory_path() / "dalicam-webui";
        std::filesystem::create_directories(temp_dir, filesystem_error);
        if (filesystem_error) {
            const auto body = build_settings_page(settings,
                                                  latest_image_any(),
                                                  message_box("Generation failed", filesystem_error.message(), false));
            return send_text(client_fd, 500, "Internal Server Error", "text/html; charset=utf-8", body);
        }

        const auto output_prefix = provider == app::GenerationProvider::OpenAI
                                       ? "webui-openai"
                                       : (provider == app::GenerationProvider::Meta ? "webui-meta"
                                                                                    : "webui-gemini");
        const auto output_path = generated_dir_ / unique_upload_name(output_prefix, ".jpg");
        const auto result = provider == app::GenerationProvider::OpenAI
                                ? app::generate_openai_image_request(api_key,
                                                                     model,
                                                                     prompt,
                                                                     output_path,
                                                                     temp_dir,
                                                                     source_image_path)
                                : (provider == app::GenerationProvider::Meta
                                       ? app::generate_meta_image_request(api_key,
                                                                         model,
                                                                         prompt,
                                                                         output_path,
                                                                         temp_dir,
                                                                         source_image_path)
                                       : app::generate_gemini_image_request(api_key,
                                                                            model,
                                                                            prompt,
                                                                            output_path,
                                                                            temp_dir,
                                                                            source_image_path));
        if (!result.ok) {
            const auto body = build_settings_page(settings,
                                                  latest_image_any(),
                                                  message_box("Generation failed",
                                                              result.message.empty() ? "The image request did not complete." : result.message,
                                                              false));
            return send_text(client_fd, 500, "Internal Server Error", "text/html; charset=utf-8", body);
        }

        platform::image_metadata::ImageMetadata metadata;
        metadata.prompt = user_prompt;
        metadata.full_prompt = prompt;
        metadata.provider = std::string(app::provider_to_string(provider));
        metadata.model = model;
        metadata.preset_id = settings.default_personality;
        if (app::Settings::is_custom_personality(settings.default_personality)) {
            metadata.preset_label = "Custom";
        }
        else if (const auto* preset = app::find_prompt_preset(settings.default_personality)) {
            metadata.preset_label = std::string(preset->label);
        }
        else {
            metadata.preset_label = settings.default_personality;
        }
        metadata.source = source_kind_name;
        metadata.source_filename = source_filename_value;
        metadata.created_at = platform::image_metadata::current_utc_timestamp();
        std::string metadata_error;
        (void) platform::image_metadata::save(result.image_path, metadata, metadata_error);

        std::optional<LatestImage> current;
        if (const auto image = image_by_name(Source::Generated, output_path.filename().string())) {
            current = LatestImage{Source::Generated, *image};
        }
        if (!current) {
            current = latest_image_any();
        }
        write_sync_state(current, "settings");
        const auto body = build_settings_page(settings,
                                              current,
                                              message_box("Image generated",
                                                          "The new image was saved and should appear in the gallery shortly.",
                                                          true));
        return send_text(client_fd, 200, "OK", "text/html; charset=utf-8", body);
    }

    if (request.method == "POST" && (path == "/" || path == "/settings")) {
        auto settings = load_settings_snapshot();
        const auto old_pixeljoy_settings = settings;
        const auto fields = parse_urlencoded_form(request.body);
        const auto action_it = fields.find("settings_action");
        const std::string action = action_it != fields.end() ? lowercase(action_it->second) : std::string("save");

        if (const auto it = fields.find("generation_provider"); it != fields.end() && !it->second.empty()) {
            settings.generation_provider = it->second;
        }
        if (const auto it = fields.find("gemini_api_key"); it != fields.end() && !it->second.empty()) {
            settings.gemini_api_key = it->second;
        }
        if (const auto it = fields.find("gemini_model"); it != fields.end() && !it->second.empty()) {
            settings.gemini_model = it->second;
        }
        if (const auto it = fields.find("openai_api_key"); it != fields.end() && !it->second.empty()) {
            settings.openai_api_key = it->second;
        }
        if (const auto it = fields.find("openai_model"); it != fields.end() && !it->second.empty()) {
            settings.openai_model = it->second;
        }
        if (const auto it = fields.find("meta_api_key"); it != fields.end() && !it->second.empty()) {
            settings.meta_api_key = it->second;
        }
        if (const auto it = fields.find("meta_model"); it != fields.end() && !it->second.empty()) {
            settings.meta_model = it->second;
        }
        if (const auto it = fields.find("default_personality"); it != fields.end() && !it->second.empty()) {
            settings.default_personality = it->second;
        }
        if (const auto it = fields.find("custom_personality_prompt"); it != fields.end()) {
            settings.custom_personality_prompt = it->second;
        }
        if (const auto it = fields.find("allow_text_only_generation"); it != fields.end()) {
            settings.allow_text_only_generation = it->second == "yes";
        }
        if (const auto it = fields.find("save_source_images"); it != fields.end()) {
            settings.save_source_images = it->second == "yes";
        }
        if (const auto it = fields.find("save_generated_images"); it != fields.end()) {
            settings.save_generated_images = it->second == "yes";
        }
        if (const auto it = fields.find("chat_reading_view"); it != fields.end()) {
            const auto normalized = lowercase(trim(it->second));
            settings.chat_reading_view = normalized == "reading" || normalized == "yes" ||
                                         normalized == "on" || normalized == "1";
        }
        if (const auto it = fields.find("chat_reading_scroll_mode"); it != fields.end()) {
            const auto normalized = lowercase(trim(it->second));
            if (normalized == "auto" || normalized == "restart" || normalized == "manual") {
                settings.chat_reading_scroll_mode = normalized;
            }
        }
        if (const auto it = fields.find("chat_reading_scroll_speed"); it != fields.end()) {
            const auto normalized = lowercase(trim(it->second));
            if (normalized == "slow" || normalized == "normal" || normalized == "fast") {
                settings.chat_reading_scroll_speed = normalized;
            }
        }
        if (const auto it = fields.find("chat_history_limit_mb"); it != fields.end()) {
            std::uint32_t parsed = 0;
            const bool valid_number = parse_uint32(it->second, parsed);
            const bool valid_range = valid_number &&
                (parsed == 0 ||
                 (parsed >= app::Settings::kMinChatHistoryLimitMb &&
                  parsed <= app::Settings::kMaxChatHistoryLimitMb));
            if (!valid_range) {
                const auto body = build_settings_page(
                    settings,
                    latest_image_any(),
                    message_box("Save failed",
                                "Chat history limit must be 0 (no size limit) or between " +
                                    std::to_string(app::Settings::kMinChatHistoryLimitMb) +
                                    " and " +
                                    std::to_string(app::Settings::kMaxChatHistoryLimitMb) +
                                    " MB.",
                                false));
                return send_text(client_fd, 400, "Bad Request", "text/html; charset=utf-8", body);
            }
            settings.chat_history_limit_mb = parsed;
        }
        if (const auto it = fields.find("generated_storage_warning_mb"); it != fields.end()) {
            std::uint32_t parsed = 0;
            if (!parse_uint32(it->second, parsed) ||
                parsed > app::Settings::kMaxGeneratedStorageWarningMb) {
                const auto body = build_settings_page(
                    settings,
                    latest_image_any(),
                    message_box("Save failed",
                                "Generated image warning must be between 0 and " +
                                    std::to_string(app::Settings::kMaxGeneratedStorageWarningMb) +
                                    " MB (0 disables warnings).",
                                false));
                return send_text(client_fd, 400, "Bad Request", "text/html; charset=utf-8", body);
            }
            settings.generated_storage_warning_mb = parsed;
        }
        if (const auto it = fields.find("groq_api_key"); it != fields.end() && !it->second.empty()) {
            settings.groq_api_key = it->second;
        }
        if (const auto it = fields.find("autobot_groq_soft_limit"); it != fields.end()) {
            std::uint32_t parsed = 0;
            if (!parse_uint32(it->second, parsed) ||
                parsed < app::kAutoBotMinGroqSoftLimit ||
                parsed > app::kAutoBotMaxGroqSoftLimit) {
                const auto body = build_settings_page(
                    settings,
                    latest_image_any(),
                    message_box("Save failed",
                                "AutoBot switch-at must be between " +
                                    std::to_string(app::kAutoBotMinGroqSoftLimit) + " and " +
                                    std::to_string(app::kAutoBotMaxGroqSoftLimit) +
                                    " requests per model.",
                                false));
                return send_text(client_fd, 400, "Bad Request", "text/html; charset=utf-8", body);
            }
            settings.autobot_groq_soft_limit = parsed;
        }
        if (const auto it = fields.find("pixeljoy_enabled"); it != fields.end()) {
            const auto normalized = lowercase(trim(it->second));
            settings.pixeljoy_enabled = normalized == "yes" || normalized == "on" ||
                                        normalized == "1" || normalized == "true";
        }
        if (const auto it = fields.find("pixeljoy_address"); it != fields.end()) {
            settings.pixeljoy_address = trim(it->second);
        }
        if (const auto it = fields.find("pixeljoy_model"); it != fields.end()) {
            settings.pixeljoy_model = app::autoBotPixelJoyModelId(it->second);
        }
        if (const auto it = fields.find("pixeljoy_color"); it != fields.end()) {
            settings.pixeljoy_color = app::autoBotPixelJoyColorId(it->second);
        }
        if (const auto it = fields.find("pixeljoy_font_size"); it != fields.end()) {
            settings.pixeljoy_font_size = app::autoBotPixelJoyFontId(it->second);
        }
        if (const auto it = fields.find("pixeljoy_speed"); it != fields.end()) {
            settings.pixeljoy_speed = app::autoBotPixelJoySpeedId(it->second);
        }
        if (const auto it = fields.find("pixeljoy_flip"); it != fields.end()) {
            const auto normalized = lowercase(trim(it->second));
            settings.pixeljoy_flip = normalized == "yes" || normalized == "on" ||
                                     normalized == "1" || normalized == "true";
        }
        if (const auto it = fields.find("pixeljoy_source"); it != fields.end()) {
            settings.pixeljoy_source = app::autoBotPixelJoySourceId(it->second);
        }
        if (const auto it = fields.find("autobot_chat_provider"); it != fields.end() && !it->second.empty()) {
            const auto normalized = lowercase(trim(it->second));
            if (app::Settings::is_supported_autobot_chat_provider(normalized)) {
                settings.autobot_chat_provider = normalized;
            }
        }
        if (const auto it = fields.find("autobot_chat_model"); it != fields.end()) {
            settings.autobot_chat_model = app::Settings::normalize_autobot_chat_model(
                settings.autobot_chat_provider, it->second);
            if (settings.autobot_chat_provider == "groq" &&
                app::Settings::is_supported_autobot_groq_model(settings.autobot_chat_model)) {
                settings.autobot_groq_model = settings.autobot_chat_model;
            }
        }
        if (const auto it = fields.find("autobot_mode"); it != fields.end() && !it->second.empty()) {
            const auto normalized = lowercase(trim(it->second));
            if (app::Settings::is_supported_autobot_mode(normalized)) {
                settings.autobot_mode = normalized;
            }
        }
        if (const auto it = fields.find("autobot_content_source"); it != fields.end() && !it->second.empty()) {
            const auto normalized = lowercase(trim(it->second));
            if (app::Settings::is_supported_autobot_content_source(normalized)) {
                settings.autobot_content_source = normalized;
            }
        }
        if (const auto it = fields.find("autobot_pause_groq"); it != fields.end()) {
            const auto normalized = lowercase(trim(it->second));
            settings.autobot_pause_groq = normalized == "yes" || normalized == "on" || normalized == "1";
        }
        if (const auto it = fields.find("autobot_nws_mix_per_day"); it != fields.end()) {
            std::uint32_t parsed = 0;
            if (!parse_uint32(it->second, parsed) || parsed > app::kAutoBotMaxNwsMixPerDay) {
                const auto body = build_settings_page(
                    settings,
                    latest_image_any(),
                    message_box("Save failed",
                                "AutoBot NWS items per day must be between 0 and " +
                                    std::to_string(app::kAutoBotMaxNwsMixPerDay) + ".",
                                false));
                return send_text(client_fd, 400, "Bad Request", "text/html; charset=utf-8", body);
            }
            settings.autobot_nws_mix_per_day = parsed;
        }
        if (fields.find("autobot_content_source") != fields.end()) {
            settings.autobot_mix_chatbot = fields.find("autobot_mix_chatbot") != fields.end();
            settings.autobot_mix_wiki = fields.find("autobot_mix_wiki") != fields.end();
            settings.autobot_mix_jokes = fields.find("autobot_mix_jokes") != fields.end();
            settings.autobot_mix_quotes = fields.find("autobot_mix_quotes") != fields.end();
            settings.autobot_mix_nws = fields.find("autobot_mix_nws") != fields.end();
        }
        if (const auto it = fields.find("autobot_latitude"); it != fields.end()) {
            std::string normalized;
            if (!app::parseAutoBotCoordinate(it->second, -90.0f, 90.0f, normalized)) {
                const auto body = build_settings_page(
                    settings,
                    latest_image_any(),
                    message_box("Save failed",
                                "AutoBot latitude must be blank or between -90 and 90.",
                                false));
                return send_text(client_fd, 400, "Bad Request", "text/html; charset=utf-8", body);
            }
            settings.autobot_latitude = normalized;
        }
        if (const auto it = fields.find("autobot_longitude"); it != fields.end()) {
            std::string normalized;
            if (!app::parseAutoBotCoordinate(it->second, -180.0f, 180.0f, normalized)) {
                const auto body = build_settings_page(
                    settings,
                    latest_image_any(),
                    message_box("Save failed",
                                "AutoBot longitude must be blank or between -180 and 180.",
                                false));
                return send_text(client_fd, 400, "Bad Request", "text/html; charset=utf-8", body);
            }
            settings.autobot_longitude = normalized;
        }

        if (action == "delete") {
            settings.custom_personality_prompt.clear();
            if (app::Settings::is_custom_personality(settings.default_personality)) {
                settings.default_personality = std::string(app::default_prompt_preset().id);
            }
            std::string save_error;
            if (!settings.save(settings_path_, save_error)) {
                const auto body = build_settings_page(settings, latest_image_any(), message_box("Delete failed", save_error, false));
                return send_text(client_fd, 500, "Internal Server Error", "text/html; charset=utf-8", body);
            }

            const auto body = build_settings_page(settings,
                                                  latest_image_any(),
                                                  message_box("Custom style deleted", "The custom image style prompt was cleared.", true));
            return send_text(client_fd, 200, "OK", "text/html; charset=utf-8", body);
        }

        if (action == "test") {
            const auto preview_prompt = app::build_prompt_for_settings(settings, std::string_view{});
            const auto body = build_settings_page(settings,
                                                  latest_image_any(),
                                                  message_box("Custom style test",
                                                              "Prompt preview:\n\n" + preview_prompt,
                                                              true));
            return send_text(client_fd, 200, "OK", "text/html; charset=utf-8", body);
        }

        std::string save_error;
        if (!settings.save(settings_path_, save_error)) {
            const auto body = build_settings_page(settings, latest_image_any(), message_box("Save failed", save_error, false));
            return send_text(client_fd, 500, "Internal Server Error", "text/html; charset=utf-8", body);
        }
        if (old_pixeljoy_settings.pixeljoy_enabled && !settings.pixeljoy_enabled) {
            app::stop_pixeljoy_stream();
        }
        else if (settings.pixeljoy_enabled) {
            const bool enabled_changed =
                old_pixeljoy_settings.pixeljoy_enabled != settings.pixeljoy_enabled;
            const bool source_changed =
                app::autoBotPixelJoySourceId(old_pixeljoy_settings.pixeljoy_source) !=
                app::autoBotPixelJoySourceId(settings.pixeljoy_source);
            const bool style_changed =
                old_pixeljoy_settings.pixeljoy_color != settings.pixeljoy_color ||
                old_pixeljoy_settings.pixeljoy_font_size != settings.pixeljoy_font_size ||
                old_pixeljoy_settings.pixeljoy_speed != settings.pixeljoy_speed ||
                old_pixeljoy_settings.pixeljoy_flip != settings.pixeljoy_flip ||
                old_pixeljoy_settings.pixeljoy_model != settings.pixeljoy_model ||
                old_pixeljoy_settings.pixeljoy_address != settings.pixeljoy_address;
            const auto pixeljoy_paths = app::Paths(settings_path_.parent_path());
            if (enabled_changed || source_changed) {
                app::send_pixeljoy_current_preview_async(settings, pixeljoy_paths);
            }
            else if (style_changed) {
                app::resend_pixeljoy_text_async(settings, pixeljoy_paths);
            }
        }

        std::string cleanup_warning;
        std::error_code chat_dir_error;
        if (std::filesystem::exists(platform::chat::sessions_dir(chat_dir_), chat_dir_error) &&
            !chat_dir_error) {
            std::string prune_error;
            const auto chat_state = platform::chat::load_state(chat_dir_, prune_error);
            if (!platform::chat::prune_sessions(
                    chat_dir_,
                    chat_state.selected_session_id,
                    platform::chat::history_limit_bytes(settings.chat_history_limit_mb),
                    prune_error)) {
                cleanup_warning = " Chat cleanup warning: " + prune_error;
            }
        }
        const auto body = build_settings_page(
            settings,
            latest_image_any(),
            message_box("Settings saved",
                        "Your settings were written to disk." + cleanup_warning,
                        true));
        return send_text(client_fd, 200, "OK", "text/html; charset=utf-8", body);
    }

    if (request.method == "GET" && path == "/adventures") {
        return send_text(client_fd, 200, "OK", "text/html; charset=utf-8",
                         build_adventure_gallery_page());
    }
    if (request.method == "GET" && path.rfind("/adventures/raw/", 0) == 0) {
        const auto requested = url_decode(path.substr(std::string("/adventures/raw/").size()));
        if (requested.empty() || requested == "." || requested == ".." ||
            std::filesystem::path(requested).filename().string() != requested) {
            return send_text(client_fd, 400, "Bad Request", "text/html; charset=utf-8",
                             make_error_page(400, "Bad Request", "Invalid adventure image name"));
        }
        const auto image_path = adventures_dir_ / requested;
        std::error_code exists_error;
        if (!std::filesystem::is_regular_file(image_path, exists_error) || exists_error) {
            return send_text(client_fd, 404, "Not Found", "text/html; charset=utf-8",
                             make_error_page(404, "Not Found", "Adventure image not found"));
        }
        std::string file_error;
        return send_file(client_fd, image_path, content_type_for_path(image_path), file_error);
    }

    const auto route = parse_route(path);
    if (!route) {
        const auto body = make_error_page(404, "Not Found", "The requested page does not exist");
        return send_text(client_fd, 404, "Not Found", "text/html; charset=utf-8", body);
    }

    if (route->thumb) {
        const auto image = route->filename ? image_by_name(route->source, *route->filename)
                                           : latest_image(route->source);
        if (!image) {
            return send_text(client_fd, 404, "Not Found", "text/html; charset=utf-8",
                             make_error_page(404, "Not Found", "No image is available yet"));
        }
        const auto cache_dir = settings_path_.parent_path() / "temp" / "thumbnails";
        const auto cache_key = source_key(route->source) + "-" + image->filename;
        const auto thumbnail = ensure_thumbnail(cache_dir, cache_key, image->path);
        std::string file_error;
        if (thumbnail) {
            return send_file(client_fd, *thumbnail, "image/png", file_error);
        }
        return send_file(client_fd, image->path, content_type_for_path(image->path), file_error);
    }

    if (route->raw || route->download) {
        const auto image = route->filename ? image_by_name(route->source, *route->filename)
                                           : latest_image(route->source);
        if (!image) {
            const auto body = make_error_page(404, "Not Found", "No image is available yet");
            return send_text(client_fd, 404, "Not Found", "text/html; charset=utf-8", body);
        }

        std::string file_error;
        if (route->download) {
            const auto headers = std::string("Content-Disposition: attachment; filename=\"") + image->filename + "\"\r\n";
            return send_file(client_fd, image->path, content_type_for_path(image->path), file_error, headers);
        }
        return send_file(client_fd, image->path, content_type_for_path(image->path), file_error);
    }

    if (route->delete_request) {
        if (request.method != "POST") {
            const auto body = make_error_page(405, "Method Not Allowed", "Delete requires a POST request.");
            return send_text(client_fd, 405, "Method Not Allowed", "text/html; charset=utf-8", body);
        }

        const auto image = route->filename ? image_by_name(route->source, *route->filename) : std::optional<ImageInfo>{};
        if (!image) {
            const auto body = build_page(route->source,
                                         std::nullopt,
                                         message_box("Delete failed", "No matching image was found.", false),
                                         requested_day);
            return send_text(client_fd, 404, "Not Found", "text/html; charset=utf-8", body);
        }

        std::error_code remove_error;
        const auto removed = std::filesystem::remove(image->path, remove_error);
        if (removed && !remove_error) {
            platform::image_metadata::remove(image->path);
            remove_cached_thumbnail(settings_path_.parent_path() / "temp" / "thumbnails",
                                    source_key(route->source),
                                    image->filename);
        }
        if (!removed || remove_error) {
            const auto body = build_page(route->source,
                                         std::nullopt,
                                         message_box("Delete failed",
                                                     remove_error ? remove_error.message() : "The file could not be deleted.",
                                                     false),
                                         requested_day);
            return send_text(client_fd, 500, "Internal Server Error", "text/html; charset=utf-8", body);
        }

        const auto current = latest_image_any();
        write_sync_state(current, "gallery");
        const auto body = build_page(route->source,
                                     std::nullopt,
                                     message_box("Image deleted",
                                                 "The image was removed from storage.",
                                                 true),
                                     requested_day);
        return send_text(client_fd, 200, "OK", "text/html; charset=utf-8", body);
    }

    std::optional<std::string> selected_filename = route->filename;
    if (!selected_filename && !requested_day) {
        const auto current = current_image_from_state();
        if (current && current->source == route->source) {
            selected_filename = current->image.filename;
        }
    }

    const auto body = build_page(route->source, selected_filename, std::nullopt, requested_day);
    return send_text(client_fd, 200, "OK", "text/html; charset=utf-8", body);
}

void ImageViewerServer::run() {
    while (!stop_requested_.load()) {
        pollfd fd{};
        fd.fd = listen_fd_;
        fd.events = POLLIN;

        const int result = ::poll(&fd, 1, 250);
        if (result < 0) {
            if (errno == EINTR) {
                continue;
            }
            continue;
        }
        if (result == 0) {
            continue;
        }

        if (fd.revents & POLLIN) {
            sockaddr_storage client_address{};
            socklen_t length = sizeof(client_address);
            const int client_fd = ::accept(listen_fd_, reinterpret_cast<sockaddr*>(&client_address), &length);
            if (client_fd < 0) {
                continue;
            }

            (void) handle_client(client_fd);
            ::close(client_fd);
        }
    }

    if (listen_fd_ >= 0) {
        ::close(listen_fd_);
        listen_fd_ = -1;
    }
    running_.store(false);
}

bool ImageViewerServer::read_request(int client_fd, ImageViewerServer::HttpRequest& request, std::string& error) {
    request = {};
    error.clear();

    std::string raw;
    raw.reserve(1024);
    std::array<char, kBufferSize> buffer{};
    std::size_t header_end = std::string::npos;
    std::size_t content_length = 0;

    while (raw.size() < kHeaderLimit) {
        const ssize_t received = ::recv(client_fd, buffer.data(), buffer.size(), 0);
        if (received < 0) {
            if (errno == EINTR) {
                continue;
            }
            error = std::string("recv() failed: ") + std::strerror(errno);
            return false;
        }
        if (received == 0) {
            break;
        }

        raw.append(buffer.data(), static_cast<std::size_t>(received));
        header_end = raw.find("\r\n\r\n");
        if (header_end != std::string::npos) {
            break;
        }
    }

    if (header_end == std::string::npos) {
        error = raw.size() >= kHeaderLimit ? "request headers too large" : "request headers not complete";
        return false;
    }

    const auto header_blob = raw.substr(0, header_end);
    std::istringstream header_stream(header_blob);
    std::string line;
    if (!std::getline(header_stream, line)) {
        error = "request line missing";
        return false;
    }
    if (!line.empty() && line.back() == '\r') {
        line.pop_back();
    }

    {
        std::istringstream request_line(line);
        request_line >> request.method >> request.path;
        std::string version;
        request_line >> version;
        if (request.method.empty() || request.path.empty()) {
            error = "invalid request line";
            return false;
        }
    }

    while (std::getline(header_stream, line)) {
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        const auto colon = line.find(':');
        if (colon == std::string::npos) {
            continue;
        }
        auto name = trim(line.substr(0, colon));
        auto value = trim(line.substr(colon + 1));
        if (!name.empty()) {
            request.headers.emplace(std::move(name), std::move(value));
        }
    }

    if (const auto value = header_value(request, "Content-Length"); value) {
        try {
            content_length = static_cast<std::size_t>(std::stoul(*value));
        }
        catch (...) {
            error = "invalid Content-Length header";
            return false;
        }
    }

    if (content_length > kRequestLimit) {
        error = "request body too large";
        return false;
    }

    const std::size_t body_offset = header_end + 4;
    if (raw.size() > body_offset) {
        const auto initial_body = raw.substr(body_offset);
        request.body = initial_body.substr(0, std::min(initial_body.size(), content_length));
    }

    while (request.body.size() < content_length) {
        const ssize_t received = ::recv(client_fd, buffer.data(), buffer.size(), 0);
        if (received < 0) {
            if (errno == EINTR) {
                continue;
            }
            error = std::string("recv() failed: ") + std::strerror(errno);
            return false;
        }
        if (received == 0) {
            break;
        }
        const auto remaining = content_length - request.body.size();
        const auto take = std::min(static_cast<std::size_t>(received), remaining);
        request.body.append(buffer.data(), take);
    }

    if (request.body.size() < content_length) {
        error = "request body incomplete";
        return false;
    }

    return true;
}

std::string ImageViewerServer::strip_query(std::string path) {
    const auto query = path.find('?');
    if (query != std::string::npos) {
        path.erase(query);
    }

    while (path.size() > 1 && path.back() == '/') {
        path.pop_back();
    }

    return path;
}

std::optional<ImageViewerServer::Route> ImageViewerServer::parse_route(std::string_view path) {
    const auto make_route = [&](Source source,
                                bool raw,
                                bool download,
                                bool delete_request,
                                bool thumb,
                                std::optional<std::string> filename = std::nullopt) {
        return Route{source, raw, download, delete_request, thumb, std::move(filename)};
    };

    const auto match_prefix = [&](std::string_view prefix, Source source) -> std::optional<Route> {
        if (path == prefix) {
            return make_route(source, false, false, false, false);
        }
        if (path == std::string(prefix) + "/raw") {
            return make_route(source, true, false, false, false);
        }
        if (path.rfind(std::string(prefix) + "/raw/", 0) == 0) {
            return make_route(source, true, false, false, false, std::string(path.substr(prefix.size() + 5)));
        }
        if (path == std::string(prefix) + "/thumb") {
            return make_route(source, false, false, false, true);
        }
        if (path.rfind(std::string(prefix) + "/thumb/", 0) == 0) {
            return make_route(source, false, false, false, true, std::string(path.substr(prefix.size() + 7)));
        }
        if (path.rfind(std::string(prefix) + "/download/", 0) == 0) {
            return make_route(source, false, true, false, false, std::string(path.substr(prefix.size() + 10)));
        }
        if (path.rfind(std::string(prefix) + "/delete/", 0) == 0) {
            return make_route(source, false, false, true, false, std::string(path.substr(prefix.size() + 8)));
        }
        if (path.rfind(std::string(prefix) + "/", 0) == 0) {
            return make_route(source, false, false, false, false, std::string(path.substr(prefix.size() + 1)));
        }
        return std::nullopt;
    };

    if (const auto route = match_prefix("/camera", Source::Camera)) {
        return route;
    }
    if (const auto route = match_prefix("/generated", Source::Generated)) {
        return route;
    }
    if (const auto route = match_prefix("/uploads", Source::Uploads)) {
        return route;
    }
    return std::nullopt;
}

bool ImageViewerServer::send_all(int client_fd, std::string_view data) {
    return socket_send_all(client_fd, data);
}

bool ImageViewerServer::send_text(int client_fd,
                                  int status_code,
                                  std::string_view status_text,
                                  std::string_view content_type,
                                  std::string_view body) {
    std::ostringstream out;
    out << "HTTP/1.1 " << status_code << ' ' << status_text << "\r\n"
        << "Content-Type: " << content_type << "\r\n"
        << "Content-Length: " << body.size() << "\r\n"
        << "Cache-Control: no-store, no-cache, must-revalidate, max-age=0\r\n"
        << "Pragma: no-cache\r\n"
        << "X-Content-Type-Options: nosniff\r\n"
        << "X-Frame-Options: DENY\r\n"
        << "Referrer-Policy: same-origin\r\n"
        << "Connection: close\r\n\r\n"
        << body;
    const auto response = out.str();
    return socket_send_all(client_fd, response);
}

bool ImageViewerServer::send_file(int client_fd,
                                  const std::filesystem::path& path,
                                  std::string_view content_type,
                                  std::string& error,
                                  std::string_view extra_headers) {
    error.clear();

    std::error_code filesystem_error;
    const auto size = std::filesystem::file_size(path, filesystem_error);
    if (filesystem_error) {
        error = filesystem_error.message();
        return false;
    }

    std::ostringstream header;
    header << "HTTP/1.1 200 OK\r\n"
           << "Content-Type: " << content_type << "\r\n"
           << "Content-Length: " << size << "\r\n"
           << "Cache-Control: no-store, no-cache, must-revalidate, max-age=0\r\n"
           << "Pragma: no-cache\r\n"
           << "X-Content-Type-Options: nosniff\r\n"
           << "X-Frame-Options: DENY\r\n"
           << "Referrer-Policy: same-origin\r\n"
           << "Connection: close\r\n";
    if (!extra_headers.empty()) {
        header << extra_headers;
        if (extra_headers.back() != '\n') {
            header << "\r\n";
        }
    }
    header << "\r\n";
    const auto header_text = header.str();
    if (!socket_send_all(client_fd, header_text)) {
        error = "failed to send file header";
        return false;
    }

    std::ifstream file(path, std::ios::binary);
    if (!file) {
        error = "failed to open image file";
        return false;
    }

    std::array<char, kBufferSize> buffer{};
    while (file) {
        file.read(buffer.data(), static_cast<std::streamsize>(buffer.size()));
        const auto count = file.gcount();
        if (count > 0) {
            if (!socket_send_all(client_fd, std::string_view(buffer.data(), static_cast<std::size_t>(count)))) {
                error = "failed to send file body";
                return false;
            }
        }
    }

    return true;
}

std::string ImageViewerServer::html_escape(std::string_view text) {
    return escape_html(text);
}

std::string ImageViewerServer::content_type_for_path(const std::filesystem::path& path) {
    const auto ext = lowercase(path.extension().string());
    if (ext == ".jpg" || ext == ".jpeg") {
        return "image/jpeg";
    }
    if (ext == ".png") {
        return "image/png";
    }
    return "application/octet-stream";
}

bool ImageViewerServer::read_jpeg_dimensions(const std::filesystem::path& path,
                                             int& width,
                                             int& height,
                                             std::string& error) {
    error.clear();
    width = -1;
    height = -1;

    std::ifstream file(path, std::ios::binary);
    if (!file) {
        error = "unable to open JPEG file";
        return false;
    }

    const auto read_byte = [&file]() -> std::optional<unsigned char> {
        char byte = 0;
        if (!file.get(byte)) {
            return std::nullopt;
        }
        return static_cast<unsigned char>(byte);
    };

    const auto read_u16_be = [&read_byte]() -> std::optional<std::uint16_t> {
        const auto high = read_byte();
        const auto low = read_byte();
        if (!high || !low) {
            return std::nullopt;
        }
        return static_cast<std::uint16_t>((static_cast<std::uint16_t>(*high) << 8U) |
                                          static_cast<std::uint16_t>(*low));
    };

    const auto first = read_byte();
    const auto second = read_byte();
    if (!first || !second || *first != 0xFF || *second != 0xD8) {
        error = "not a JPEG file";
        return false;
    }

    while (true) {
        auto marker_prefix = read_byte();
        if (!marker_prefix) {
            error = "unexpected end of JPEG file";
            return false;
        }
        while (*marker_prefix != 0xFF) {
            marker_prefix = read_byte();
            if (!marker_prefix) {
                error = "unexpected end of JPEG file";
                return false;
            }
        }

        auto marker = read_byte();
        if (!marker) {
            error = "unexpected end of JPEG file";
            return false;
        }
        while (*marker == 0xFF) {
            marker = read_byte();
            if (!marker) {
                error = "unexpected end of JPEG file";
                return false;
            }
        }

        if (*marker == 0xD9 || *marker == 0xDA) {
            error = "JPEG dimensions not found";
            return false;
        }
        if (*marker >= 0xD0 && *marker <= 0xD7) {
            continue;
        }

        const auto length = read_u16_be();
        if (!length || *length < 2) {
            error = "invalid JPEG marker length";
            return false;
        }

        if (is_jpeg_sof_marker(*marker)) {
            (void) read_byte();
            const auto image_height = read_u16_be();
            const auto image_width = read_u16_be();
            if (!image_height || !image_width) {
                error = "unexpected end of JPEG file";
                return false;
            }
            height = static_cast<int>(*image_height);
            width = static_cast<int>(*image_width);
            return true;
        }

        file.ignore(static_cast<std::streamsize>(*length - 2));
        if (!file) {
            error = "unexpected end of JPEG file";
            return false;
        }
    }
}

bool ImageViewerServer::read_png_dimensions(const std::filesystem::path& path,
                                            int& width,
                                            int& height,
                                            std::string& error) {
    error.clear();
    width = -1;
    height = -1;

    std::ifstream file(path, std::ios::binary);
    if (!file) {
        error = "unable to open PNG file";
        return false;
    }

    std::array<unsigned char, 24> header{};
    file.read(reinterpret_cast<char*>(header.data()), static_cast<std::streamsize>(header.size()));
    if (file.gcount() != static_cast<std::streamsize>(header.size())) {
        error = "PNG header too small";
        return false;
    }

    constexpr std::array<unsigned char, 8> signature{{0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A}};
    if (!std::equal(signature.begin(), signature.end(), header.begin())) {
        error = "not a PNG file";
        return false;
    }

    if (!(header[12] == 'I' && header[13] == 'H' && header[14] == 'D' && header[15] == 'R')) {
        error = "PNG header missing IHDR chunk";
        return false;
    }

    width = static_cast<int>((static_cast<std::uint32_t>(header[16]) << 24U) |
                             (static_cast<std::uint32_t>(header[17]) << 16U) |
                             (static_cast<std::uint32_t>(header[18]) << 8U) |
                             static_cast<std::uint32_t>(header[19]));
    height = static_cast<int>((static_cast<std::uint32_t>(header[20]) << 24U) |
                              (static_cast<std::uint32_t>(header[21]) << 16U) |
                              (static_cast<std::uint32_t>(header[22]) << 8U) |
                              static_cast<std::uint32_t>(header[23]));
    return true;
}

std::string ImageViewerServer::format_bytes(uintmax_t size) {
    constexpr std::array<const char*, 5> units{{"B", "KB", "MB", "GB", "TB"}};
    double value = static_cast<double>(size);
    std::size_t unit = 0;
    while (value >= 1024.0 && unit + 1 < units.size()) {
        value /= 1024.0;
        ++unit;
    }

    std::ostringstream out;
    out << std::fixed << std::setprecision(unit == 0 ? 0 : 1) << value << ' ' << units[unit];
    return out.str();
}

app::Settings ImageViewerServer::load_settings_snapshot() const {
    app::Settings settings;
    std::string error;
    if (std::filesystem::exists(settings_path_)) {
        (void) settings.load(settings_path_, error);
    }
    return settings;
}

std::optional<ImageViewerServer::LatestImage> ImageViewerServer::current_image_from_state() const {
    app::SyncState state;
    std::string error;
    if (!app::load_sync_state(state_path_, state, error)) {
        return latest_image_any();
    }

    if (state.selection_cleared) {
        return std::nullopt;
    }
    const auto resolve = [this](std::string_view source_name, std::string_view filename) -> std::optional<LatestImage> {
        if (source_name.empty() || filename.empty()) {
            return std::nullopt;
        }

        std::optional<Source> source;
        if (source_name == "camera") {
            source = Source::Camera;
        }
        else if (source_name == "generated") {
            source = Source::Generated;
        }
        else if (source_name == "uploads") {
            source = Source::Uploads;
        }

        if (!source) {
            return std::nullopt;
        }

        if (const auto image = image_by_name(*source, filename)) {
            return LatestImage{*source, *image};
        }
        return std::nullopt;
    };

    if (const auto selected = resolve(state.selected_source, state.selected_filename)) {
        return selected;
    }
    if (const auto latest = resolve(state.latest_source, state.latest_filename)) {
        return latest;
    }
    return latest_image_any();
}

void ImageViewerServer::write_sync_state(const std::optional<LatestImage>& latest,
                                         std::string_view mode) const {
    app::SyncState state;
    state.mode = std::string(mode);
    state.updated_at_ms = app::current_unix_time_ms();
    if (latest) {
        state.latest_source = source_key(latest->source);
        state.latest_filename = latest->image.filename;
        state.selected_source = state.latest_source;
        state.selected_filename = latest->image.filename;
    }

    std::string error;
    (void) app::save_sync_state(state_path_, state, error);
}

std::string ImageViewerServer::build_state_json(const app::SyncState& state,
                                                const std::optional<LatestImage>& current) const {
    std::ostringstream out;
    out << '{';
    out << "\"mode\":\"" << json_escape(state.mode) << "\",";
    out << "\"latest_source\":\"" << json_escape(state.latest_source) << "\",";
    out << "\"latest_filename\":\"" << json_escape(state.latest_filename) << "\",";
    out << "\"selected_source\":\"" << json_escape(state.selected_source) << "\",";
    out << "\"selected_filename\":\"" << json_escape(state.selected_filename) << "\",";
    out << "\"updated_at_ms\":" << state.updated_at_ms << ',';
    if (current) {
        const auto current_source = source_key(current->source);
        const auto raw_base = current->source == Source::Camera ? "/camera/raw"
                              : current->source == Source::Generated ? "/generated/raw"
                                                                     : "/uploads/raw";
        const auto gallery_base = current->source == Source::Camera ? "/camera"
                                 : current->source == Source::Generated ? "/generated"
                                                                        : "/uploads";
        const auto cache_buster = state.updated_at_ms > 0 ? std::to_string(state.updated_at_ms)
                                                          : std::to_string(
                                                                std::chrono::duration_cast<std::chrono::milliseconds>(
                                                                    std::chrono::system_clock::now().time_since_epoch()).count());
        out << "\"has_image\":true,";
        out << "\"current_source\":\"" << json_escape(current_source) << "\",";
        out << "\"current_filename\":\"" << json_escape(current->image.filename) << "\",";
        out << "\"current_url\":\"" << json_escape(std::string(raw_base) + "/" + current->image.filename + "?t=" + cache_buster) << "\",";
        out << "\"current_gallery_url\":\"" << json_escape(std::string(gallery_base)) << "\",";
        out << "\"current_size_bytes\":" << current->image.size_bytes << ',';
        out << "\"current_width\":" << current->image.width << ',';
        out << "\"current_height\":" << current->image.height;
    }
    else {
        out << "\"has_image\":false,";
        out << "\"current_source\":\"\",";
        out << "\"current_filename\":\"\",";
        out << "\"current_url\":\"\",";
        out << "\"current_gallery_url\":\"\",";
        out << "\"current_size_bytes\":0,";
        out << "\"current_width\":-1,";
        out << "\"current_height\":-1";
    }
    out << '}';
    return out.str();
}

std::string ImageViewerServer::build_chat_state_json() const {
    std::string store_error;
    const auto settings = load_settings_snapshot();
    const auto provider = app::effective_chat_provider(
        settings.chat_provider,
        app::Settings::provider_from_setting(settings.generation_provider));
    const auto provider_value = std::string(app::chat_provider_to_string(provider));
    const auto provider_name = std::string(app::chat_provider_label(provider));
    const auto& api_key = provider == app::ChatProvider::OpenAI
                              ? settings.openai_api_key
                              : (provider == app::ChatProvider::Meta
                                     ? settings.meta_api_key
                                     : (provider == app::ChatProvider::DeepSeek
                                            ? settings.deepseek_api_key
                                            : settings.gemini_api_key));
    const auto& model = provider == app::ChatProvider::OpenAI
                            ? settings.openai_chat_model
                            : (provider == app::ChatProvider::Meta
                                   ? settings.meta_chat_model
                                   : (provider == app::ChatProvider::DeepSeek
                                          ? settings.deepseek_chat_model
                                          : settings.gemini_chat_model));
    const auto& chat_models = provider == app::ChatProvider::OpenAI
                                  ? app::kOpenAIChatModelOptions
                                  : (provider == app::ChatProvider::Meta
                                         ? app::kMetaChatModelOptions
                                         : (provider == app::ChatProvider::DeepSeek
                                                ? app::kDeepSeekChatModelOptions
                                                : app::kGeminiChatModelOptions));

    auto personalities = platform::chat::load_personalities(chat_dir_, store_error);
    auto state = platform::chat::load_state(chat_dir_, store_error);
    auto sessions = platform::chat::list_sessions(chat_dir_, store_error);

    bool state_changed = false;
    auto selected_personality_id = state.selected_personality_id;
    const auto has_personality = [&](const std::string& id) {
        return std::any_of(personalities.begin(), personalities.end(), [&](const auto& personality) {
            return personality.id == id;
        });
    };
    if (selected_personality_id.empty() || !has_personality(selected_personality_id)) {
        selected_personality_id = personalities.empty() ? std::string() : personalities.front().id;
        state.selected_personality_id = selected_personality_id;
        state_changed = true;
    }

    const auto find_summary = [&](const std::string& id) -> const platform::chat::SessionSummary* {
        const auto it = std::find_if(sessions.begin(), sessions.end(), [&](const auto& summary) {
            return summary.id == id;
        });
        return it == sessions.end() ? nullptr : &*it;
    };
    const auto latest_regular_session_id = [&]() {
        for (const auto& summary : sessions) {
            if (summary.preset_id.empty()) {
                return summary.id;
            }
        }
        return std::string();
    };
    const auto selected_summary = state.selected_session_id.empty()
                                      ? nullptr
                                      : find_summary(state.selected_session_id);
    if (selected_summary && !selected_summary->preset_id.empty()) {
        if (state.selected_game_session_id.empty()) {
            state.selected_game_session_id = state.selected_session_id;
        }
        state.selected_session_id.clear();
        state_changed = true;
    }
    else if (!state.selected_session_id.empty() && !selected_summary) {
        state.selected_session_id.clear();
        state_changed = true;
    }
    if (state.selected_session_id.empty()) {
        const auto fallback = latest_regular_session_id();
        if (!fallback.empty()) {
            state.selected_session_id = fallback;
            state_changed = true;
        }
    }
    if (state_changed) {
        (void) platform::chat::save_state(chat_dir_, state, store_error);
    }

    std::optional<platform::chat::Session> session;
    if (!state.selected_session_id.empty()) {
        auto loaded = platform::chat::load_session(chat_dir_, state.selected_session_id, store_error);
        if (loaded && loaded->preset_id.empty()) {
            session = std::move(loaded);
        }
    }

    std::ostringstream out;
    out << "{\"ok\":true"
        << ",\"provider\":\"" << json_escape(provider_name) << "\""
        << ",\"providerId\":\"" << json_escape(provider_value) << "\""
        << ",\"model\":\"" << json_escape(model) << "\""
        << ",\"apiKeyConfigured\":" << (api_key.empty() ? "false" : "true")
        << ",\"deepseekKeyConfigured\":" << (settings.deepseek_api_key.empty() ? "false" : "true")
        << ",\"groqKeyConfigured\":" << (settings.groq_api_key.empty() ? "false" : "true")
        << ",\"deepseekThinking\":\"" << json_escape(settings.deepseek_thinking) << "\""
        << ",\"chatProviders\":[";
    for (std::size_t index = 0; index < app::kChatProviderOptions.size(); ++index) {
        if (index > 0) {
            out << ',';
        }
        out << "{\"id\":\"" << json_escape(app::kChatProviderOptions[index].id) << "\""
            << ",\"label\":\"" << json_escape(app::kChatProviderOptions[index].label) << "\"}";
    }
    out << "],\"chatModels\":[";
    for (std::size_t index = 0; index < chat_models.size(); ++index) {
        if (index > 0) {
            out << ',';
        }
        out << "{\"id\":\"" << json_escape(chat_models[index].id) << "\""
            << ",\"label\":\"" << json_escape(chat_models[index].label) << "\"}";
    }
    out << "],\"voiceModeEnabled\":" << (settings.voice_mode_enabled ? "true" : "false")
        << ",\"voiceName\":\"" << json_escape(settings.voice_name) << "\""
        << ",\"personalityVoice\":\""
        << json_escape(std::string(app::default_voice_for_personality(selected_personality_id))) << "\""
        << ",\"voiceOptions\":[";
    out << "{\"id\":\"auto\",\"tone\":\"Persona default\"}";
    for (std::size_t index = 0; index < app::kVoiceOptions.size(); ++index) {
        out << ",{\"id\":\"" << json_escape(app::kVoiceOptions[index].id) << "\""
            << ",\"tone\":\"" << json_escape(app::kVoiceOptions[index].tone) << "\"}";
    }
    out << "],\"personalities\":[";
    for (std::size_t index = 0; index < personalities.size(); ++index) {
        if (index > 0) {
            out << ',';
        }
        out << "{\"id\":\"" << json_escape(personalities[index].id) << "\""
            << ",\"name\":\"" << json_escape(personalities[index].name) << "\""
            << ",\"prompt\":\"" << json_escape(personalities[index].prompt) << "\"}";
    }
    const auto* selected_word_preset =
        session ? app::find_word_game_preset(session->preset_id) : nullptr;
    out << "],\"selectedPersonalityId\":\"" << json_escape(selected_personality_id) << "\""
        << ",\"sessionId\":\"" << json_escape(state.selected_session_id) << "\""
        << ",\"sessionTitle\":\"" << json_escape(session ? session->title : std::string()) << "\""
        << ",\"wordGamePresetId\":\"" << json_escape(selected_word_preset ? selected_word_preset->id : "") << "\""
        << ",\"wordGamePresetName\":\"" << json_escape(selected_word_preset ? selected_word_preset->name : "") << "\""
        << ",\"sessions\":[";
    bool first_regular_session = true;
    for (const auto& summary : sessions) {
        if (!summary.preset_id.empty()) {
            continue;
        }
        if (!first_regular_session) {
            out << ',';
        }
        first_regular_session = false;
        out << "{\"id\":\"" << json_escape(summary.id) << "\""
            << ",\"title\":\"" << json_escape(summary.title) << "\""
            << ",\"presetId\":\"" << json_escape(summary.preset_id) << "\""
            << ",\"createdAt\":\"" << json_escape(summary.created_at) << "\""
            << ",\"updatedAt\":\"" << json_escape(summary.updated_at) << "\""
            << ",\"messageCount\":" << summary.message_count << "}";
    }
    out << "],\"messages\":[";
    const auto& messages = session ? session->messages : std::vector<platform::chat::Message>{};
    for (std::size_t index = 0; index < messages.size(); ++index) {
        if (index > 0) {
            out << ',';
        }
        out << "{\"role\":\"" << json_escape(messages[index].role) << "\""
            << ",\"content\":\"" << json_escape(messages[index].content) << "\""
            << ",\"createdAt\":\"" << json_escape(messages[index].created_at) << "\"}";
    }
    out << "]}";
    return out.str();
}

std::string ImageViewerServer::build_game_bot_state_json() const {
    std::string store_error;
    const auto settings = load_settings_snapshot();
    const auto* preset = app::find_word_game_preset(
        app::normalize_word_game_preset_id(settings.word_game_preset));
    if (!preset) {
        return "{\"ok\":false,\"error\":\"Unknown word game preset.\"}";
    }
    const auto provider = app::effective_chat_provider(
        settings.chat_provider,
        app::Settings::provider_from_setting(settings.generation_provider));
    const auto provider_name = std::string(app::chat_provider_label(provider));
    const auto& api_key = provider == app::ChatProvider::OpenAI
                              ? settings.openai_api_key
                              : (provider == app::ChatProvider::Meta
                                     ? settings.meta_api_key
                                     : (provider == app::ChatProvider::DeepSeek
                                            ? settings.deepseek_api_key
                                            : settings.gemini_api_key));
    const auto& model = provider == app::ChatProvider::OpenAI
                            ? settings.openai_chat_model
                            : (provider == app::ChatProvider::Meta
                                   ? settings.meta_chat_model
                                   : (provider == app::ChatProvider::DeepSeek
                                          ? settings.deepseek_chat_model
                                          : settings.gemini_chat_model));
    const auto image_config = app::adventure_image_config(settings);
    std::string image_blocked_reason;
    const bool image_allowed = app::adventure_image_available(settings, image_blocked_reason);

    auto state = platform::chat::load_state(chat_dir_, store_error);
    auto sessions = platform::chat::list_sessions(chat_dir_, store_error);
    bool state_changed = false;
    const auto find_summary = [&](const std::string& id) -> const platform::chat::SessionSummary* {
        const auto it = std::find_if(sessions.begin(), sessions.end(), [&](const auto& summary) {
            return summary.id == id;
        });
        return it == sessions.end() ? nullptr : &*it;
    };
    if (!state.selected_session_id.empty()) {
        const auto selected = find_summary(state.selected_session_id);
        if (selected && !selected->preset_id.empty()) {
            if (state.selected_game_session_id.empty()) {
                state.selected_game_session_id = state.selected_session_id;
            }
            state.selected_session_id.clear();
            state_changed = true;
        }
    }
    const auto selected_game = state.selected_game_session_id.empty()
                                   ? nullptr
                                   : find_summary(state.selected_game_session_id);
    if (state.selected_game_session_id.empty() ||
        !selected_game || selected_game->preset_id != preset->id) {
        std::string chosen_id;
        for (const auto& summary : sessions) {
            if (summary.preset_id == preset->id) {
                chosen_id = summary.id;
                break;
            }
        }
        if (state.selected_game_session_id != chosen_id) {
            state.selected_game_session_id = chosen_id;
            state_changed = true;
        }
    }
    if (state_changed) {
        (void) platform::chat::save_state(chat_dir_, state, store_error);
    }
    std::optional<platform::chat::Session> session;
    if (!state.selected_game_session_id.empty()) {
        auto loaded = platform::chat::load_session(chat_dir_, state.selected_game_session_id, store_error);
        if (loaded && loaded->preset_id == preset->id) {
            session = std::move(loaded);
        }
    }
    std::ostringstream out;
    out << "{\"ok\":true"
        << ",\"provider\":\"" << json_escape(provider_name) << "\""
        << ",\"model\":\"" << json_escape(model) << "\""
        << ",\"apiKeyConfigured\":" << (api_key.empty() ? "false" : "true")
        << ",\"presetId\":\"" << json_escape(preset->id) << "\""
        << ",\"presetName\":\"" << json_escape(preset->name) << "\""
        << ",\"imagePerTurn\":" << (preset->image_per_turn ? "true" : "false")
        << ",\"requiresStartImage\":" << (preset->requires_start_image ? "true" : "false")
        << ",\"sourceImageNoun\":\""
        << json_escape(preset->source_image_noun && preset->source_image_noun[0] != '\0'
                           ? preset->source_image_noun
                           : "photo")
        << "\""
        << ",\"sessionSourceImage\":\"" << json_escape(session ? session->source_image : std::string()) << "\""
        << ",\"imageProvider\":\"" << json_escape(image_config.provider_name) << "\""
        << ",\"imageProviderId\":\"" << json_escape(image_config.provider_id) << "\""
        << ",\"imageModel\":\"" << json_escape(image_config.model) << "\""
        << ",\"imageKeyConfigured\":" << (image_config.api_key.empty() ? "false" : "true")
        << ",\"imageAllowed\":" << (preset->image_per_turn ? (image_allowed ? "true" : "false") : "true")
        << ",\"imageBlockedReason\":\"" << json_escape(preset->image_per_turn ? image_blocked_reason : std::string()) << "\""
        << ",\"imageCostNote\":\"" << json_escape(app::adventure_image_cost_note(image_config.provider)) << "\""
        << ",\"sessionId\":\"" << json_escape(state.selected_game_session_id) << "\""
        << ",\"sessionTitle\":\"" << json_escape(session ? session->title : preset->name) << "\""
        << ",\"messages\":[";
    const auto& messages = session ? session->messages : std::vector<platform::chat::Message>{};
    for (std::size_t index = 0; index < messages.size(); ++index) {
        if (index > 0) {
            out << ',';
        }
        out << "{\"role\":\"" << json_escape(messages[index].role) << "\""
            << ",\"content\":\"" << json_escape(messages[index].content) << "\""
            << ",\"createdAt\":\"" << json_escape(messages[index].created_at) << "\""
            << ",\"imageFile\":\"" << json_escape(messages[index].image_file) << "\""
            << ",\"imageUrl\":\""
            << json_escape(messages[index].image_file.empty()
                               ? std::string()
                               : "/adventures/raw/" + url_encode(messages[index].image_file))
            << "\""
            << ",\"imageError\":\"" << json_escape(messages[index].image_error) << "\"}";
    }
    out << "]}";
    return out.str();
}

std::string ImageViewerServer::build_adventure_gallery_page() const {
    struct AdventureEntry {
        ImageInfo image;
        platform::image_metadata::ImageMetadata metadata;
    };
    std::vector<AdventureEntry> entries;
    std::error_code directory_error;
    if (std::filesystem::exists(adventures_dir_, directory_error) && !directory_error) {
        for (std::filesystem::directory_iterator it(adventures_dir_, directory_error);
             !directory_error && it != std::filesystem::directory_iterator();
             ++it) {
            std::error_code entry_error;
            if (!it->is_regular_file(entry_error) || entry_error) {
                continue;
            }
            const auto extension = lowercase(it->path().extension().string());
            if (extension != ".jpg" && extension != ".jpeg" && extension != ".png") {
                continue;
            }
            AdventureEntry entry;
            entry.image.path = it->path();
            entry.image.filename = it->path().filename().string();
            entry.image.size_bytes = std::filesystem::file_size(it->path(), entry_error);
            if (entry_error) {
                entry.image.size_bytes = 0;
            }
            entry.image.modified_at = std::filesystem::last_write_time(it->path(), entry_error);
            if (entry_error) {
                entry.image.modified_at = {};
            }
            entry.metadata = platform::image_metadata::load(it->path());
            entries.push_back(std::move(entry));
        }
    }
    std::sort(entries.begin(), entries.end(), [](const auto& a, const auto& b) {
        return a.image.modified_at > b.image.modified_at;
    });

    std::ostringstream html;
    html << R"HTML(<!doctype html><html lang="en"><head><meta charset="utf-8">
<meta name="viewport" content="width=device-width, initial-scale=1">
<title>Adventure Gallery - DaliCam</title>
<style>
:root{color-scheme:dark;}
*{box-sizing:border-box;}
body{margin:0;font-family:system-ui,-apple-system,BlinkMacSystemFont,Segoe UI,sans-serif;background:#101010;color:#eee;}
header{padding:16px 20px;background:#181818;border-bottom:1px solid #333;display:flex;flex-wrap:wrap;gap:12px;align-items:center;justify-content:space-between;}
header h1{margin:0;font-size:1.35rem;}
a{color:#9fd3ff;text-decoration:none;}
.actions{display:flex;flex-wrap:wrap;gap:8px;align-items:center;}
a.button{background:#2a2a2a;color:#fff;border-radius:8px;padding:9px 12px;display:inline-block;}
main{padding:16px 20px;max-width:1100px;margin:0 auto;display:grid;gap:14px;}
.card{background:#151515;border:1px solid #2f2f2f;border-radius:10px;padding:14px;}
.small{color:#bbb;font-size:.92rem;}
.grid{display:grid;grid-template-columns:repeat(auto-fill,minmax(240px,1fr));gap:12px;}
.entry{background:#101010;border:1px solid #2a2a2a;border-radius:10px;padding:10px;display:grid;gap:8px;}
.entry img{display:block;width:100%;height:180px;object-fit:contain;background:#000;border-radius:8px;}
.entry .meta{display:flex;flex-wrap:wrap;gap:8px;color:#bbb;font-size:.85rem;}
.entry .prompt{color:#ddd;font-size:.88rem;line-height:1.35;white-space:pre-wrap;overflow-wrap:anywhere;}
.empty{color:#999;text-align:center;padding:30px 10px;}
</style></head><body>
<header><div><h1>Adventure Gallery</h1><div class="small">Illustrated Adventure, Photo Adventure, and Portrait Story images generated by Game Bot</div></div>
<div class="actions"><a class="button" href="/">Settings</a><a class="button" href="/games">Games</a>
<a class="button" href="/chatbot">Chatbot</a><a class="button" href="/generated">Generated</a>
<a class="button" href="/camera">Camera</a><a class="button" href="/uploads">Uploads</a></div></header>
<main><div class="card"><div class="small">)HTML"
         << entries.size() << " image" << (entries.size() == 1 ? "" : "s")
         << " • Saved in <code>" << escape_html(adventures_dir_.string()) << "</code></div></div>";

    if (entries.empty()) {
        html << R"HTML(<div class="card"><div class="empty">No adventure images yet. Start an Illustrated Adventure, Photo Adventure, or Portrait Story Game Bot game and make a move to generate the first picture.</div></div>)HTML";
    }
    else {
        html << "<div class=\"grid\">";
        for (const auto& entry : entries) {
            const auto raw_url = "/adventures/raw/" + url_encode(entry.image.filename);
            const auto cache_buster = std::to_string(
                std::chrono::duration_cast<std::chrono::milliseconds>(
                    std::chrono::system_clock::now().time_since_epoch()).count());
            html << "<article class=\"entry\">"
                 << "<a href=\"" << raw_url << "\" target=\"_blank\" rel=\"noopener\">"
                 << "<img src=\"" << raw_url << "?t=" << cache_buster << "\" alt=\"Adventure image\"></a>"
                 << "<div class=\"meta\"><span>" << escape_html(entry.image.filename) << "</span>"
                 << "<span>" << escape_html(format_bytes(entry.image.size_bytes)) << "</span></div>";
            if (entry.metadata.present) {
                html << "<div class=\"meta\">";
                if (!entry.metadata.provider.empty()) {
                    html << "<span>Provider: " << escape_html(entry.metadata.provider) << "</span>";
                }
                if (!entry.metadata.model.empty()) {
                    html << "<span>Model: " << escape_html(entry.metadata.model) << "</span>";
                }
                if (!entry.metadata.preset_label.empty()) {
                    html << "<span>Game: " << escape_html(entry.metadata.preset_label) << "</span>";
                }
                html << "</div>";
                if (!entry.metadata.prompt.empty()) {
                    html << "<div class=\"prompt\">" << escape_html(entry.metadata.prompt) << "</div>";
                }
            }
            html << "<div class=\"actions\"><a class=\"button\" href=\"" << raw_url
                 << "\" target=\"_blank\" rel=\"noopener\">Open raw</a></div></article>";
        }
        html << "</div>";
    }
    html << "</main></body></html>";
    return html.str();
}

std::string ImageViewerServer::build_chatbot_page() const {
    return R"HTML(<!doctype html>
<html lang="en"><head><meta charset="utf-8">
<meta name="viewport" content="width=device-width, initial-scale=1">
<title>Chatbot - DaliCam</title>
<style>
:root{color-scheme:dark;}
*{box-sizing:border-box;}
body{margin:0;font-family:system-ui,-apple-system,BlinkMacSystemFont,Segoe UI,sans-serif;background:#101010;color:#eee;}
a{color:#9fd3ff;text-decoration:none;}
header{display:flex;flex-wrap:wrap;gap:12px;justify-content:space-between;align-items:center;padding:14px 18px;background:#181818;border-bottom:1px solid #333;}
header h1{margin:0;font-size:1.35rem;}
header .sub{color:#bbb;font-size:.9rem;margin-top:3px;}
main{padding:14px;max-width:1180px;margin:0 auto;}
.layout{display:grid;grid-template-columns:330px minmax(0,1fr);gap:14px;align-items:start;}
@media(max-width:860px){.layout{grid-template-columns:1fr;}}
.card{background:#151515;border:1px solid #2f2f2f;border-radius:10px;padding:14px;min-width:0;}
.section-title{display:flex;justify-content:space-between;align-items:baseline;gap:8px;margin-bottom:10px;}
.field{margin-top:10px;}
label{display:block;font-weight:600;margin-bottom:5px;font-size:.92rem;}
input,select,textarea{width:100%;background:#0d0d0d;color:#eee;border:1px solid #444;border-radius:8px;padding:9px;font:inherit;}
textarea{resize:vertical;}
button,a.button{border:none;border-radius:8px;padding:9px 13px;font:inherit;cursor:pointer;display:inline-block;text-decoration:none;}
button{background:#2d7dff;color:#fff;}
button.secondary,a.button{background:#2a2a2a;color:#fff;}
button.danger{background:#b83b3b;color:#fff;}
button:disabled{opacity:.55;cursor:not-allowed;}
.actions{display:flex;flex-wrap:wrap;gap:8px;align-items:center;margin-top:10px;}
.small{color:#b8b8b8;font-size:.9rem;}
.status{min-height:1.2em;font-size:.9rem;color:#9fd3ff;margin-top:8px;}
.status.error{color:#ff8a8a;}
.editor{margin-top:10px;border-top:1px solid #2b2b2b;padding-top:10px;}
summary{cursor:pointer;font-weight:600;color:#ddd;}
summary .small{font-weight:400;}
.divider{border-top:1px solid #2b2b2b;margin:14px 0;}
.messages{height:45vh;min-height:240px;max-height:540px;overflow-y:auto;background:#0b0b0b;border:1px solid #2b2b2b;border-radius:8px;padding:12px;display:flex;flex-direction:column;gap:10px;}
.msg{max-width:88%;padding:9px 11px;border-radius:10px;}
.msg.user{align-self:flex-end;background:#1d3b66;border:1px solid #2f5a94;}
.msg.assistant{align-self:flex-start;background:#1d2b22;border:1px solid #34533f;}
.msg .who{font-size:.75rem;color:#bbb;margin-bottom:4px;font-weight:700;}
.msg .bubble{white-space:pre-wrap;overflow-wrap:anywhere;line-height:1.45;}
.msg .bubble-image{display:block;width:100%;max-width:520px;border-radius:8px;margin-top:8px;background:#000;}
.msg .image-error{color:#ff9a9a;font-size:.85rem;margin-top:6px;}
.empty{color:#999;text-align:center;padding:24px 8px;}
</style></head><body>
<header><div><h1>Chatbot</h1><div class="sub">Text chat with your selected provider, model, and chat persona.</div></div>
<div class="actions" style="margin-top:0"><a class="button" href="/">Back to DaliCam Home</a><a class="button" href="/games">Games</a><a class="button" href="/autobot">AutoBot</a></div></header>
<main>
<div class="layout">
<section class="card">
  <div class="section-title"><strong>Chat settings</strong><span id="providerNote" class="small"></span></div>
  <div class="field"><label for="chatProviderSelect">Chat provider</label><select id="chatProviderSelect"></select></div>
  <div class="field"><label for="chatModelSelect">Chat model</label><select id="chatModelSelect"></select></div>
  <div class="field"><label for="personalitySelect">Chat Persona</label><select id="personalitySelect"></select></div>
  <div class="actions">
    <button id="newPersonalityBtn" class="secondary" type="button">New Persona</button>
    <button id="editPersonalityBtn" class="secondary" type="button">Edit Persona</button>
    <button id="deletePersonalityBtn" class="danger" type="button">Delete Persona</button>
  </div>
  <div id="personalityEditor" class="editor" hidden>
    <div class="field"><label for="personalityName">Persona name</label><input id="personalityName" type="text" placeholder="e.g. Curious Guide" autocomplete="off"></div>
    <div class="field"><label for="personalityPrompt">Persona prompt</label><textarea id="personalityPrompt" rows="7" placeholder="Describe how this chat persona should behave."></textarea></div>
    <div class="actions">
      <button id="savePersonalityBtn" type="button">Save Persona</button>
      <button id="cancelPersonalityBtn" class="secondary" type="button">Cancel</button>
    </div>
  </div>
  <div id="personalityStatus" class="status"></div>
  <div class="divider"></div>
  <div class="section-title"><strong>Conversations</strong><span class="small">Up to 10 saved chats</span></div>
  <div class="field"><label for="sessionSelect">Saved chats</label><select id="sessionSelect"></select></div>
  <div class="actions">
    <button id="newChatBtn" type="button">New Chat</button>
    <button id="deleteChatBtn" class="danger" type="button">Delete Chat</button>
  </div>
  <div id="sessionStatus" class="status"></div>
  <div class="divider"></div>
  <details id="deepseekPanel" class="editor">
    <summary>DeepSeek chat settings <span id="deepseekKeyState" class="small"></span></summary>
    <div class="field"><label for="deepseekKeyInput">DeepSeek API key</label><input id="deepseekKeyInput" type="password" value="" placeholder="Leave blank to keep the current key" autocomplete="off" spellcheck="false"></div>
    <div class="field"><label for="deepseekThinkingSelect">Thinking mode</label><select id="deepseekThinkingSelect">
      <option value="off">Off (fast casual chat)</option>
      <option value="low">Low</option>
      <option value="high">High</option>
      <option value="max">Max</option>
    </select></div>
    <div class="actions"><button id="saveDeepseekBtn" type="button">Save DeepSeek</button></div>
    <div class="small">DeepSeek off-peak hours are half price: peak is 01:00–04:00 and 06:00–10:00 UTC on weekdays (excluding Chinese public holidays); all other times are off-peak. DeepSeek context caching is automatic and reuses the stable system prompt + conversation prefix.</div>
    <div id="deepseekStatus" class="status"></div>
  </details>
  <details id="voicePanel" class="editor">
    <summary>Device voice settings <span id="voiceState" class="small"></span></summary>
    <div class="field"><label for="voiceModeSelect">Voice mode (device)</label><select id="voiceModeSelect">
      <option value="no">Off</option>
      <option value="yes">On</option>
    </select></div>
    <div class="field"><label for="voiceSelect">Gemini voice</label><select id="voiceSelect"></select></div>
    <div class="actions"><button id="saveVoiceBtn" type="button">Save Voice Settings</button></div>
    <div class="small">Voice input and spoken replies run on the device only. Auto uses each chat persona's assigned voice; custom chat personas fall back to Kore. WebUI does not record or play audio.</div>
    <div id="voiceStatus" class="status"></div>
  </details>
</section>
<section class="card">
  <div class="section-title"><strong id="chatTitle">New Chat</strong><span id="chatMeta" class="small"></span></div>
  <div id="messages" class="messages"><div class="empty">Start a conversation below.</div></div>
  <div class="field"><label for="chatInput">Message</label><textarea id="chatInput" rows="3" placeholder="Ask anything..."></textarea></div>
  <div class="actions">
    <button id="sendBtn" type="button">Send</button>
    <button id="clearInputBtn" class="secondary" type="button">Clear</button>
    <span id="chatStatus" class="status"></span>
  </div>
  <div class="small">Press Ctrl+Enter to send. Chatbot keeps only regular persona chats here; Word Games &amp; Stories live in the detached Game Bot on the <a href="/games">Games</a> page.</div>
</section>
</div>
</main>
<script>
const $ = id => document.getElementById(id);
let state = null;
let busy = false;
let editingExisting = false;
let editingId = '';
function esc(value) { return String(value == null ? '' : value).replace(/[&<>"']/g, c => ({'&':'&amp;','<':'&lt;','>':'&gt;','"':'&quot;',"'":'&#39;'}[c])); }
function setStatus(id, message, isError) { const el = $(id); if (!el) return; el.textContent = message || ''; el.classList.toggle('error', !!isError); }
async function api(url, options) {
  const response = await fetch(url, options);
  let payload = {};
  try { payload = await response.json(); } catch (_error) {}
  if (!response.ok || payload.ok === false) throw new Error(payload.error || ('Request failed (' + response.status + ').'));
  return payload;
}
async function postForm(url, fields) {
  const body = new URLSearchParams();
  for (const [key, value] of Object.entries(fields)) body.set(key, value == null ? '' : String(value));
  return api(url, { method: 'POST', headers: { 'Content-Type': 'application/x-www-form-urlencoded' }, body });
}
function selectedPersonality() {
  if (!state || !Array.isArray(state.personalities)) return null;
  return state.personalities.find(p => p.id === state.selectedPersonalityId) || state.personalities[0] || null;
}
function renderChatProviders() {
  const select = $('chatProviderSelect');
  const list = Array.isArray(state.chatProviders) ? state.chatProviders : [];
  select.innerHTML = '';
  for (const item of list) {
    const opt = document.createElement('option');
    opt.value = item.id;
    opt.textContent = item.label || item.id;
    select.appendChild(opt);
  }
  if (state.providerId) select.value = state.providerId;
  select.disabled = busy || !list.length;
}
function renderModels() {
  const select = $('chatModelSelect');
  const list = Array.isArray(state.chatModels) ? state.chatModels : [];
  select.innerHTML = '';
  for (const item of list) {
    const opt = document.createElement('option');
    opt.value = item.id;
    opt.textContent = item.label || item.id;
    select.appendChild(opt);
  }
  if (state.model) select.value = state.model;
  select.disabled = busy || !list.length;
}
function renderPersonalities() {
  const select = $('personalitySelect');
  const list = Array.isArray(state.personalities) ? state.personalities : [];
  select.innerHTML = '';
  for (const p of list) {
    const opt = document.createElement('option');
    opt.value = p.id;
    opt.textContent = p.name;
    select.appendChild(opt);
  }
  if (state.selectedPersonalityId) select.value = state.selectedPersonalityId;
  select.disabled = busy || !list.length;
  $('deletePersonalityBtn').disabled = list.length <= 1;
  $('editPersonalityBtn').disabled = !list.length;
}
function renderSessions() {
  const select = $('sessionSelect');
  const list = Array.isArray(state.sessions) ? state.sessions : [];
  select.innerHTML = '';
  if (!list.length) {
    const opt = document.createElement('option');
    opt.value = '';
    opt.textContent = 'No saved chats';
    select.appendChild(opt);
    select.disabled = true;
  } else {
    select.disabled = busy;
    for (const session of list) {
      const opt = document.createElement('option');
      opt.value = session.id;
      opt.textContent = (session.title || 'Chat') + ' • ' + (session.messageCount || 0) + ' msgs';
      select.appendChild(opt);
    }
    if (state.sessionId) select.value = state.sessionId;
  }
  $('deleteChatBtn').disabled = !state.sessionId;
  $('newChatBtn').disabled = busy;
}
function renderMessages() {
  const box = $('messages');
  const messages = Array.isArray(state.messages) ? state.messages : [];
  if (!messages.length) {
    box.innerHTML = '<div class="empty">Start a conversation below.</div>';
    return;
  }
  box.innerHTML = messages.map(message => {
    const role = message.role === 'assistant' ? 'assistant' : 'user';
    const who = role === 'assistant' ? 'DaliCam' : 'You';
    return `<div class="msg ${role}"><div class="who">${who}</div><div class="bubble">${esc(message.content)}</div></div>`;
  }).join('');
  box.scrollTop = box.scrollHeight;
}
function renderVoiceOptions() {
  const select = $('voiceSelect');
  const options = Array.isArray(state.voiceOptions) ? state.voiceOptions : [{ id: 'auto', tone: 'Persona default' }];
  select.innerHTML = '';
  for (const item of options) {
    const opt = document.createElement('option');
    opt.value = item.id;
    if (item.id === 'auto') {
      opt.textContent = 'Auto (persona default: ' + (state.personalityVoice || 'Kore') + ')';
    } else {
      opt.textContent = item.id + ' — ' + item.tone;
    }
    select.appendChild(opt);
  }
  select.value = state.voiceName || 'auto';
}
function applyState(next) {
  state = next || state || { provider: '', model: '', apiKeyConfigured: false, chatModels: [], personalities: [], sessions: [], messages: [] };
  $('providerNote').textContent = (state.provider || 'AI') + ' • ' + (state.model || '') + (state.apiKeyConfigured ? ' • key ready' : ' • key missing');
  renderChatProviders();
  renderModels();
  $('deepseekKeyState').textContent = state.deepseekKeyConfigured ? 'key ready' : 'key missing';
  $('deepseekThinkingSelect').value = state.deepseekThinking || 'off';
  $('voiceModeSelect').value = state.voiceModeEnabled ? 'yes' : 'no';
  renderVoiceOptions();
  $('voiceState').textContent = (state.voiceModeEnabled ? 'on' : 'off') + ' • ' + (state.voiceName === 'auto' ? 'Auto' : (state.voiceName || 'auto'));
  const deepseekPanel = $('deepseekPanel');
  if (deepseekPanel && state.providerId === 'deepseek' && !state.deepseekKeyConfigured) {
    deepseekPanel.open = true;
  }
  renderPersonalities();
  renderSessions();
  $('chatTitle').textContent = state.sessionTitle || 'New Chat';
  const count = Array.isArray(state.messages) ? state.messages.length : 0;
  $('chatMeta').textContent = count + ' message' + (count === 1 ? '' : 's');
  renderMessages();
  $('sendBtn').disabled = busy || !state.apiKeyConfigured;
  $('chatInput').disabled = busy;
  const statusEl = $('chatStatus');
  if (!state.apiKeyConfigured) setStatus('chatStatus', 'Set the ' + (state.provider || 'AI') + ' API key in DaliCam Settings before chatting.', true);
  else if (statusEl && statusEl.textContent.startsWith('Set the ')) setStatus('chatStatus', '');
}
function renderPersonalityEditor(personality, isNew) {
  editingExisting = !isNew;
  editingId = isNew ? '' : (personality?.id || '');
  $('personalityName').value = personality?.name || '';
  $('personalityPrompt').value = personality?.prompt || '';
  $('personalityEditor').hidden = false;
  $('personalityName').focus();
}
async function loadState() {
  try {
    const payload = await api('/api/chat/state', { cache: 'no-store' });
    applyState(payload);
  } catch (error) {
    setStatus('chatStatus', error instanceof Error ? error.message : 'Failed to load chat state.', true);
  }
}
async function sendMessage() {
  if (busy || !state) return;
  const input = $('chatInput');
  const text = (input.value || '').trim();
  if (!text) { setStatus('chatStatus', 'Type a message first.', true); return; }
  busy = true;
  $('sendBtn').disabled = true;
  $('sendBtn').textContent = 'Sending…';
  setStatus('chatStatus', 'Waiting for reply…');
  try {
    const payload = await postForm('/api/chat/send', { message: text });
    applyState(payload);
    input.value = '';
    setStatus('chatStatus', 'Reply received.');
  } catch (error) {
    setStatus('chatStatus', error instanceof Error ? error.message : 'Chat request failed.', true);
  } finally {
    busy = false;
    $('sendBtn').textContent = 'Send';
    $('sendBtn').disabled = !state?.apiKeyConfigured;
    $('chatInput').disabled = false;
    input.focus();
  }
}
$('saveVoiceBtn')?.addEventListener('click', async () => {
  setStatus('voiceStatus', 'Saving voice settings…');
  try {
    const payload = await postForm('/api/chat/voice-settings', {
      enabled: $('voiceModeSelect').value || 'no',
      voice: $('voiceSelect').value || 'auto'
    });
    applyState(payload);
    setStatus('voiceStatus', 'Voice settings saved.');
  } catch (error) { setStatus('voiceStatus', error instanceof Error ? error.message : 'Failed to save voice settings.', true); }
});
$('chatProviderSelect')?.addEventListener('change', async () => {
  try {
    const payload = await postForm('/api/chat/provider', { provider: $('chatProviderSelect').value });
    applyState(payload);
    setStatus('personalityStatus', 'Chat provider saved.');
  } catch (error) { setStatus('personalityStatus', error instanceof Error ? error.message : 'Failed to save chat provider.', true); }
});
$('saveDeepseekBtn')?.addEventListener('click', async () => {
  setStatus('deepseekStatus', 'Saving DeepSeek settings…');
  try {
    const payload = await postForm('/api/chat/deepseek-settings', {
      api_key: $('deepseekKeyInput').value || '',
      thinking_mode: $('deepseekThinkingSelect').value || 'off'
    });
    applyState(payload);
    $('deepseekKeyInput').value = '';
    $('deepseekPanel').open = false;
    setStatus('deepseekStatus', 'DeepSeek settings saved.');
  } catch (error) { setStatus('deepseekStatus', error instanceof Error ? error.message : 'Failed to save DeepSeek settings.', true); }
});
$('chatModelSelect')?.addEventListener('change', async () => {
  try {
    const payload = await postForm('/api/chat/model', { model: $('chatModelSelect').value });
    applyState(payload);
    setStatus('personalityStatus', 'Chat model saved.');
  } catch (error) { setStatus('personalityStatus', error instanceof Error ? error.message : 'Failed to save chat model.', true); }
});
$('personalitySelect')?.addEventListener('change', async () => {
  try {
    const payload = await postForm('/api/chat/personalities', { action: 'select', id: $('personalitySelect').value });
    applyState(payload);
    setStatus('personalityStatus', 'Chat persona selected.');
  } catch (error) { setStatus('personalityStatus', error instanceof Error ? error.message : 'Failed to select chat persona.', true); }
});
$('newPersonalityBtn')?.addEventListener('click', () => renderPersonalityEditor({ name: '', prompt: '' }, true));
$('editPersonalityBtn')?.addEventListener('click', () => { const p = selectedPersonality(); if (p) renderPersonalityEditor(p, false); });
$('cancelPersonalityBtn')?.addEventListener('click', () => { $('personalityEditor').hidden = true; });
$('savePersonalityBtn')?.addEventListener('click', async () => {
  const name = $('personalityName').value.trim();
  const prompt = $('personalityPrompt').value.trim();
  if (!name || !prompt) { setStatus('personalityStatus', 'Persona name and prompt are required.', true); return; }
  setStatus('personalityStatus', 'Saving chat persona…');
  try {
    const payload = await postForm('/api/chat/personalities', editingExisting ? { action: 'update', id: editingId, name, prompt } : { action: 'create', name, prompt });
    applyState(payload);
    $('personalityEditor').hidden = true;
    setStatus('personalityStatus', 'Saved "' + name + '".');
  } catch (error) { setStatus('personalityStatus', error instanceof Error ? error.message : 'Failed to save chat persona.', true); }
});
$('deletePersonalityBtn')?.addEventListener('click', async () => {
  const personality = selectedPersonality();
  if (!personality) return;
  if (state.personalities.length <= 1) { setStatus('personalityStatus', 'Keep at least one chat persona.', true); return; }
  if (!confirm('Delete chat persona "' + personality.name + '"?')) return;
  try {
    const payload = await postForm('/api/chat/personalities', { action: 'delete', id: personality.id });
    applyState(payload);
    $('personalityEditor').hidden = true;
    setStatus('personalityStatus', 'Deleted "' + personality.name + '".');
  } catch (error) { setStatus('personalityStatus', error instanceof Error ? error.message : 'Failed to delete chat persona.', true); }
});
$('sessionSelect')?.addEventListener('change', async () => {
  const id = $('sessionSelect').value;
  if (!id) return;
  try {
    const payload = await postForm('/api/chat/sessions', { action: 'select', id });
    applyState(payload);
    setStatus('sessionStatus', 'Conversation restored.');
  } catch (error) { setStatus('sessionStatus', error instanceof Error ? error.message : 'Failed to restore conversation.', true); }
});
$('newChatBtn')?.addEventListener('click', async () => {
  try {
    const payload = await postForm('/api/chat/sessions', { action: 'new' });
    applyState(payload);
    setStatus('sessionStatus', 'Started a new chat.');
    $('chatInput').focus();
  } catch (error) { setStatus('sessionStatus', error instanceof Error ? error.message : 'Failed to start a new chat.', true); }
});
$('deleteChatBtn')?.addEventListener('click', async () => {
  if (!state?.sessionId) return;
  if (!confirm('Delete this saved conversation?')) return;
  try {
    const payload = await postForm('/api/chat/sessions', { action: 'delete', id: state.sessionId });
    applyState(payload);
    setStatus('sessionStatus', 'Conversation deleted.');
  } catch (error) { setStatus('sessionStatus', error instanceof Error ? error.message : 'Failed to delete conversation.', true); }
});
$('sendBtn')?.addEventListener('click', sendMessage);
$('clearInputBtn')?.addEventListener('click', () => { $('chatInput').value = ''; $('chatInput').focus(); });
$('chatInput')?.addEventListener('keydown', event => {
  if ((event.ctrlKey || event.metaKey) && event.key === 'Enter') {
    event.preventDefault();
    sendMessage();
  }
});
loadState();
</script>
</body></html>)HTML";
}

std::string ImageViewerServer::build_listings_state_json() const {
    std::string error;
    auto personalities = platform::listings::load_personalities(listings_dir_, error);
    const auto state = platform::listings::load_state(listings_dir_, error);
    const auto settings = load_settings_snapshot();
    const auto provider = app::Settings::provider_from_setting(settings.generation_provider);
    const auto provider_value = state.deepseek_enabled
                                    ? std::string("deepseek")
                                    : std::string(app::provider_to_string(provider));
    const auto provider_name = state.deepseek_enabled
                                   ? std::string("DeepSeek")
                                   : std::string(app::provider_label(provider));
    const auto model = state.deepseek_enabled
                           ? settings.deepseek_chat_model
                           : (provider == app::GenerationProvider::OpenAI
                                  ? settings.openai_model
                                  : (provider == app::GenerationProvider::Meta
                                         ? std::string(app::kMetaListingModel)
                                         : settings.gemini_model));
    const auto today = current_local_date();
    const auto uploads_today = state.daily_upload_date == today
                                   ? state.daily_upload_count
                                   : 0ull;

    std::string selected_id = state.selected_personality_id;
    const auto has_selected = [&](const std::string& id) {
        return std::any_of(personalities.begin(), personalities.end(), [&](const auto& personality) {
            return personality.id == id;
        });
    };
    if (selected_id.empty() || !has_selected(selected_id)) {
        selected_id = personalities.empty() ? std::string() : personalities.front().id;
    }

    std::error_code filesystem_error;
    const auto active_path = state.active_image_filename.empty()
                                 ? std::filesystem::path()
                                 : platform::listings::uploads_dir(listings_dir_) / state.active_image_filename;
    const bool has_active_image = !active_path.empty() &&
                                  std::filesystem::is_regular_file(active_path, filesystem_error) &&
                                  !filesystem_error;
    const auto rev = std::to_string(
        std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::system_clock::now().time_since_epoch()).count());

    std::ostringstream out;
    out << "{\"ok\":true"
        << ",\"provider\":\"" << json_escape(provider_name) << "\""
        << ",\"provider_id\":\"" << json_escape(provider_value) << "\""
        << ",\"model\":\"" << json_escape(model) << "\""
        << ",\"deepseekEnabled\":" << (state.deepseek_enabled ? "true" : "false")
        << ",\"deepseekThinking\":\"" << json_escape(state.deepseek_thinking) << "\""
        << ",\"deepseekKeyConfigured\":" << (settings.deepseek_api_key.empty() ? "false" : "true")
        << ",\"groqKeyConfigured\":" << (settings.groq_api_key.empty() ? "false" : "true")
        << ",\"deepseekModel\":\"" << json_escape(settings.deepseek_chat_model) << "\""
        << ",\"uploadsToday\":" << uploads_today
        << ",\"uploadDate\":\"" << json_escape(today) << "\""
        << ",\"selectedPersonalityId\":\"" << json_escape(selected_id) << "\""
        << ",\"customInstructions\":\"" << json_escape(state.custom_instructions) << "\""
        << ",\"personalities\":[";
    for (std::size_t index = 0; index < personalities.size(); ++index) {
        if (index > 0) {
            out << ',';
        }
        out << "{\"id\":\"" << json_escape(personalities[index].id) << "\""
            << ",\"name\":\"" << json_escape(personalities[index].name) << "\""
            << ",\"prompt\":\"" << json_escape(personalities[index].prompt) << "\"}";
    }
    out << "],\"activeImage\":";
    if (has_active_image) {
        out << "{\"filename\":\"" << json_escape(state.active_image_filename) << "\""
            << ",\"originalFilename\":\"" << json_escape(state.active_image_original_name) << "\""
            << ",\"createdAt\":\"" << json_escape(state.active_image_created_at) << "\""
            << ",\"imageUrl\":\"/api/listings/image?rev=" << rev << "\"}";
    }
    else {
        out << "null";
    }
    out << ",\"draft\":";
    if (state.last_draft.empty()) {
        out << "null";
    }
    else {
        out << "{\"text\":\"" << json_escape(state.last_draft) << "\""
            << ",\"createdAt\":\"" << json_escape(state.last_draft_at) << "\""
            << ",\"personalityId\":\"" << json_escape(state.last_draft_personality_id) << "\""
            << ",\"sellerNotes\":\"" << json_escape(state.last_draft_seller_notes) << "\"}";
    }
    out << "}";
    return out.str();
}

std::string ImageViewerServer::build_login_page(std::optional<std::string> message) const {
    const auto credentials = load_webui_credentials(webui_credentials_path(settings_path_));
    std::ostringstream html;
    html << "<!doctype html><html><head><meta charset=\"utf-8\">"
         << "<meta name=\"viewport\" content=\"width=device-width, initial-scale=1\">"
         << "<title>DaliCam Login</title>"
         << "<style>"
         << ":root{color-scheme:dark;}"
         << "body{margin:0;min-height:100vh;display:grid;place-items:center;font-family:system-ui,-apple-system,BlinkMacSystemFont,Segoe UI,sans-serif;background:#101010;color:#eee;}"
         << "main{width:min(92vw,420px);background:#151515;border:1px solid #2f2f2f;border-radius:12px;padding:22px;box-sizing:border-box;}"
         << "h1{margin:0 0 6px;font-size:1.35rem;}"
         << "label{display:block;font-weight:600;margin-bottom:6px;}"
         << "input{width:100%;box-sizing:border-box;background:#0d0d0d;color:#eee;border:1px solid #444;border-radius:8px;padding:11px;font:inherit;}"
         << "input[type=password]{letter-spacing:0.05em;}"
         << "button{width:100%;margin-top:12px;border:none;border-radius:8px;padding:11px;font:inherit;background:#2d7dff;color:#fff;cursor:pointer;}"
         << ".message{padding:10px 12px;border-radius:8px;border:1px solid #7a3333;background:#2a1414;margin-bottom:12px;}"
         << ".small{color:#bbb;font-size:0.9rem;margin-top:10px;}"
         << "code{background:#222;padding:2px 6px;border-radius:4px;}"
         << "</style></head><body><main>"
         << "<h1>DaliCam WebUI</h1>"
         << "<div class=\"small\" style=\"margin:0 0 16px\">Enter the WebUI password to continue.</div>";
    if (message && !message->empty()) {
        html << "<div class=\"message\">" << escape_html(*message) << "</div>";
    }
    html << "<form method=\"post\" action=\"/login\">"
         << "<label for=\"password\">Password</label>"
         << "<input id=\"password\" name=\"password\" type=\"password\" autocomplete=\"current-password\" autofocus required>"
         << "<button type=\"submit\">Log in</button>"
         << "</form>";
    if (credentials.hash.empty()) {
        html << "<div class=\"small\">Default password: <code>dali</code>. Change it after logging in.</div>";
    }
    html << "</main></body></html>";
    return html.str();
}

std::string ImageViewerServer::build_settings_page(
    const app::Settings& settings,
    const std::optional<LatestImage>& latest,
    std::optional<std::string> message,
    const std::optional<platform::image_metadata::ImageMetadata>& remix,
    std::string_view remix_filename) const {
    const auto image_generation_provider =
        app::Settings::provider_from_setting(settings.generation_provider);
    const std::string image_generation_provider_label =
        std::string(app::provider_label(image_generation_provider));
    const std::string image_generation_model =
        image_generation_provider == app::GenerationProvider::OpenAI
            ? settings.openai_model
            : (image_generation_provider == app::GenerationProvider::Meta
                   ? settings.meta_model
                   : settings.gemini_model);
    std::ostringstream html;
    html << "<!doctype html><html><head><meta charset=\"utf-8\">"
         << "<meta name=\"viewport\" content=\"width=device-width, initial-scale=1\">"
         << "<title>DaliCam Home</title>"
         << "<style>"
         << ":root{color-scheme:dark;}"
         << "body{margin:0;font-family:system-ui,-apple-system,BlinkMacSystemFont,Segoe UI,sans-serif;background:#101010;color:#eee;}"
         << "header{padding:16px 20px;background:#181818;border-bottom:1px solid #333;}"
         << "main{padding:16px 20px;max-width:980px;margin:0 auto;display:grid;gap:14px;}"
         << ".card{background:#151515;border:1px solid #2f2f2f;border-radius:10px;padding:14px;}"
         << ".grid{display:grid;grid-template-columns:minmax(0,1fr) minmax(0,360px);gap:14px;align-items:start;}"
         << "@media (max-width: 860px){.grid{grid-template-columns:1fr;}}"
         << ".latest-view{display:grid;gap:10px;}"
         << ".latest-view img{display:block;width:100%;max-width:100%;max-height:56vh;object-fit:contain;background:#000;border-radius:8px;}"
         << ".meta{display:flex;flex-wrap:wrap;gap:12px;font-size:0.92rem;color:#bbb;}"
         << ".row{display:grid;grid-template-columns:1fr 1fr;gap:12px;}"
         << "@media (max-width: 640px){.row{grid-template-columns:1fr;}}"
         << "label{display:block;font-weight:600;margin-bottom:6px;}"
         << "input,select,textarea{width:100%;box-sizing:border-box;background:#0d0d0d;color:#eee;border:1px solid #444;border-radius:8px;padding:10px;font:inherit;}"
         << "input[type=password]{letter-spacing:0.05em;}"
         << "textarea{min-height:96px;resize:vertical;}"
         << ".actions{display:flex;gap:10px;flex-wrap:wrap;align-items:center;}"
         << "button,a.button{border:none;border-radius:8px;padding:10px 14px;font:inherit;text-decoration:none;display:inline-block;}"
         << "button{background:#2d7dff;color:#fff;cursor:pointer;}"
         << "button.danger{background:#cc4b4b;}"
         << "button.secondary{background:#2a2a2a;color:#eee;}"
         << "a.button{background:#2a2a2a;color:#fff;}"
         << ".message{padding:12px 14px;border-radius:10px;border:1px solid transparent;}"
         << ".message.ok{background:#112414;border-color:#2f6d3a;}"
         << ".message.error{background:#2a1414;border-color:#7a3333;}"
         << ".message.warn{background:#2a2412;border-color:#7a5f2f;color:#f2d48a;}"
         << ".small{color:#bbb;font-size:0.92rem;}"
         << "code{background:#222;padding:2px 6px;border-radius:4px;}"
         << ".upload-status{min-height:1.2em;color:#9fd3ff;}"
         << ".generate-status{min-height:1.2em;color:#9fd3ff;}"
         << ".side-column{display:grid;gap:14px;}"
         << ".section-title{display:flex;justify-content:space-between;align-items:baseline;gap:8px;margin-bottom:10px;}"
         << "details summary{cursor:pointer;font-weight:600;color:#ddd;}"
         << "details[open] summary{margin-bottom:10px;}"
         << ".settings-group{margin-top:10px;border:1px solid #2a2a2a;border-radius:8px;padding:10px;background:#101010;}"
         << ".generate-status{font-weight:600;color:#ffd479;}"
         << ".modal-backdrop{position:fixed;inset:0;background:rgba(0,0,0,.65);display:flex;align-items:center;justify-content:center;padding:16px;z-index:100;}"
         << ".modal-backdrop[hidden]{display:none;}"
         << ".modal-card{background:#181818;border:1px solid #444;border-radius:12px;padding:18px;max-width:460px;width:100%;box-shadow:0 12px 40px rgba(0,0,0,.55);}"
         << ".modal-card h3{margin:0 0 8px;font-size:1.05rem;}"
         << ".modal-prompt{color:#bbb;background:#0f0f0f;border:1px solid #2a2a2a;border-radius:6px;padding:8px;margin-bottom:10px;overflow-wrap:anywhere;}"
         << ".modal-actions{display:flex;gap:8px;flex-wrap:wrap;margin-top:14px;}"
         << ".modal-actions button{flex:1 1 150px;}"
         << ".generating-overlay{position:fixed;inset:0;background:rgba(4,8,16,.84);display:flex;align-items:center;justify-content:center;padding:16px;z-index:200;}"
         << ".generating-overlay[hidden]{display:none;}"
         << ".generating-card{background:#141a24;border:1px solid #3a4a60;border-radius:12px;padding:20px 24px;max-width:460px;width:100%;text-align:center;box-shadow:0 12px 40px rgba(0,0,0,.55);}"
         << ".generating-spinner{width:34px;height:34px;margin:0 auto 12px;border:4px solid #2b3a4e;border-top-color:#ffd479;border-radius:50%;animation:generating-spin .9s linear infinite;}"
         << "@keyframes generating-spin{to{transform:rotate(360deg);}}"
         << ".generating-title{font-size:1.35rem;font-weight:800;letter-spacing:.08em;color:#ffd479;margin-bottom:8px;}"
         << ".generating-model{font-size:.98rem;color:#cfe4ff;margin-bottom:8px;overflow-wrap:anywhere;}"
         << ".generating-note{font-size:.9rem;color:#bbb;}"
         << "</style></head><body>"
         << "<header><div><h1>DaliCam Home</h1><div class=\"small\">Latest photo, uploads, and settings for the main app.</div></div>"
         << "<div class=\"actions\" style=\"margin-top:0\"><a class=\"button\" href=\"/chatbot\">Chatbot</a><a class=\"button\" href=\"/videos\">Video Editor</a><a class=\"button\" href=\"/video-gallery\">Video Gallery</a><a class=\"button\" href=\"/listings\">Online Listings</a><a class=\"button\" href=\"/games\">Games</a></div></header>"
         << "<main>";

    if (message) {
        html << *message;
    }
    if (remix && remix->present) {
        html << "<div class=\"message ok\"><strong>Remixing " << escape_html(remix_filename) << "</strong>"
             << "<div>Prompt and source image loaded from generation metadata. "
             << "Adjust the prompt or change provider/model/Image Style below (save settings if you change them), then Generate.</div>";
        if (!remix->provider.empty() || !remix->model.empty() || !remix->preset_label.empty()) {
            html << "<div class=\"small\" style=\"margin-top:6px\">Original: "
                 << escape_html(remix->provider.empty() ? "AI" : remix->provider)
                 << (remix->model.empty() ? "" : " / " + escape_html(remix->model))
                 << (remix->preset_label.empty() ? "" : " • style: " + escape_html(remix->preset_label)) << "</div>";
        }
        html << "</div>";
    }

    const auto temp_root = settings_path_.parent_path() / "temp";
    const auto thumbnails_dir = temp_root / "thumbnails";
    const auto chat_bytes = directory_storage_bytes(platform::chat::sessions_dir(chat_dir_), false);
    const auto generated_bytes = image_storage_bytes(generated_dir_);
    const auto camera_bytes = image_storage_bytes(camera_dir_);
    const auto uploads_bytes = image_storage_bytes(uploads_dir_);
    const auto thumbnails_bytes = directory_storage_bytes(thumbnails_dir, true);
    const auto temporary_bytes = directory_storage_bytes(temp_root, false);
    const auto chat_limit_bytes =
        platform::chat::history_limit_bytes(settings.chat_history_limit_mb);
    const bool chat_limit_enabled = chat_limit_bytes > 0;
    const auto warning_bytes =
        static_cast<std::uintmax_t>(settings.generated_storage_warning_mb) * 1024ull * 1024ull;
    const bool generated_warning =
        settings.generated_storage_warning_mb > 0 && generated_bytes >= warning_bytes;
    const bool chat_warning = chat_limit_enabled && chat_bytes >= chat_limit_bytes;

    if (generated_warning) {
        html << "<div class=\"message warn\"><strong>Generated image storage warning</strong>"
             << "<div>Generated images are using " << format_bytes(generated_bytes)
             << ", which has reached your " << settings.generated_storage_warning_mb
             << " MB warning limit. Images are never deleted automatically. Review or remove images manually in the "
             << "<a href=\"/generated\">Generated gallery</a>, or change this warning in Storage &amp; limits below.</div></div>";
    }
    if (chat_warning) {
        html << "<div class=\"message warn\"><strong>Chat history storage warning</strong>"
             << "<div>Chat history is using " << format_bytes(chat_bytes)
             << ", at or above your " << settings.chat_history_limit_mb
             << " MB limit. The oldest chats or messages are pruned automatically when a chat is saved; set the limit to 0 for no size cap.</div></div>";
    }

    const bool webui_default_password =
        load_webui_credentials(webui_credentials_path(settings_path_)).hash.empty();
    html << "<div class=\"card\"><div class=\"section-title\"><strong>WebUI access</strong>"
         << "<form method=\"post\" action=\"/logout\" style=\"margin:0\">"
         << "<button type=\"submit\" class=\"danger\" style=\"padding:6px 10px\">Log out</button></form></div>";
    if (webui_default_password) {
        html << "<div class=\"message error\" style=\"margin-bottom:10px\">The WebUI is using the default password "
             << "(<code>dali</code>). Change it below.</div>";
    }
    html << "<details id=\"webui-access\"" << (webui_default_password ? " open" : "") << ">"
         << "<summary>Change WebUI password</summary>"
         << "<form method=\"post\" action=\"/password\">"
         << "<div class=\"row\"><div><label for=\"current_password\">Current password</label>"
         << "<input id=\"current_password\" name=\"current_password\" type=\"password\" autocomplete=\"current-password\" required></div>"
         << "<div><label for=\"new_password\">New password</label>"
         << "<input id=\"new_password\" name=\"new_password\" type=\"password\" autocomplete=\"new-password\" required></div></div>"
         << "<div style=\"margin-top:10px\"><label for=\"confirm_password\">Confirm new password</label>"
         << "<input id=\"confirm_password\" name=\"confirm_password\" type=\"password\" autocomplete=\"new-password\" required></div>"
         << "<div class=\"actions\" style=\"margin-top:10px\"><button type=\"submit\">Change WebUI password</button></div>"
         << "</form></details>"
         << "</div>";

    html << "<div class=\"grid\">";
    html << "<div class=\"card latest-view\">";
    html << "<div class=\"section-title\"><strong>Latest image</strong>";
    if (latest) {
        html << "<span id=\"latest-source\" class=\"small\">Source: " << escape_html(source_label(latest->source)) << "</span>";
    }
    else {
        html << "<span id=\"latest-source\" class=\"small\">Source: none</span>";
    }
    html << "</div>";

    if (latest) {
        const auto raw_path = latest->source == Source::Camera ? "/camera/raw"
                             : latest->source == Source::Generated ? "/generated/raw"
                                                                   : "/uploads/raw";
        const auto view_path = latest->source == Source::Camera ? "/camera"
                              : latest->source == Source::Generated ? "/generated"
                                                                    : "/uploads";
        const auto cache_buster = std::to_string(
            std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::system_clock::now().time_since_epoch()).count());
        html << "<img id=\"latest-image\" src=\"" << raw_path << "?t=" << cache_buster << "\" alt=\"Latest image\">"
             << "<div class=\"meta\">"
             << "<span id=\"latest-file\">File: " << escape_html(latest->image.filename) << "</span>"
             << "<span id=\"latest-size\">Size: " << escape_html(format_bytes(latest->image.size_bytes)) << "</span>";
        if (latest->image.width > 0 && latest->image.height > 0) {
            html << "<span id=\"latest-dimensions\">Dimensions: " << latest->image.width << " × " << latest->image.height << "</span>";
        }
        else {
            html << "<span id=\"latest-dimensions\"></span>";
        }
        html << "</div>"
             << "<div class=\"actions\">"
             << "<a class=\"button\" href=\"" << view_path << "\">Open viewer</a>"
             << "<button id=\"clear-latest-image\" type=\"button\" class=\"secondary\">Clear image</button>"
             << "</div>";
    } else {
        html << "<img id=\"latest-image\" style=\"display:none\" alt=\"Latest image\">"
             << "<div id=\"latest-file\" class=\"small\">No image is selected. Capture one, generate one, or upload a PNG/JPEG below.</div>"
             << "<div id=\"latest-size\" class=\"small\"></div>"
             << "<div id=\"latest-dimensions\" class=\"small\"></div>";
    }

    html << "</div>";

    html << "<div class=\"side-column\">"
         << "<div class=\"card\">"
         << "<div class=\"section-title\"><strong>Upload image</strong><span class=\"small\">PNG or JPEG</span></div>"
         << "<form id=\"upload-form\">"
         << "<input id=\"upload-file\" type=\"file\" accept=\"image/png,image/jpeg\">"
         << "<div class=\"actions\" style=\"margin-top:10px\">"
         << "<button type=\"submit\">Upload</button>"
         << "<span id=\"upload-status\" class=\"upload-status\"></span>"
         << "</div></form>"
         << "<script>"
         << "(function(){const form=document.getElementById('upload-form');const input=document.getElementById('upload-file');const status=document.getElementById('upload-status');if(!form||!input||!status){return;}form.addEventListener('submit',async function(event){event.preventDefault();const file=input.files&&input.files[0];if(!file){status.textContent='Choose an image first.';return;}status.textContent='Uploading…';try{const response=await fetch('/upload',{method:'POST',headers:{'Content-Type':file.type||'application/octet-stream','X-Filename':file.name||'upload'},body:file});if(!response.ok){const text=await response.text();status.textContent='Upload failed ('+response.status+').';return;}try{sessionStorage.removeItem('dalicam-remix-draft');}catch(_){}window.location.href='/';}catch(error){status.textContent='Upload failed.';}});})();"
         << "</script>"
         << "<div class=\"small\" style=\"margin-top:10px\">Uploaded files are stored separately so we can compare them with captured and generated images.</div>"
         << "</div>"
         << "<div class=\"card\">"
         << "<div class=\"section-title\"><strong>Generate image</strong><span class=\"small\">Press Enter or click Generate</span></div>"
         << "<form id=\"generate-form\" method=\"post\" action=\"/generate\" data-has-image=\"" << (latest ? "yes" : "no") << "\""
         << " data-provider=\"" << escape_html(image_generation_provider_label) << "\""
         << " data-model=\"" << escape_html(image_generation_model) << "\""
         << (remix && remix->present ? " data-remix=\"yes\"" : "") << ">"
         << "<input id=\"generate-source\" type=\"hidden\" name=\"source\" value=\"" << (latest ? source_key(latest->source) : std::string()) << "\">"
         << "<input id=\"generate-source-filename\" type=\"hidden\" name=\"source_filename\" value=\"" << (latest ? escape_html(latest->image.filename) : std::string()) << "\">"
         << "<input id=\"generate-mode\" type=\"hidden\" name=\"generation_mode\" value=\"\">"
         << "<input id=\"generate-prompt\" name=\"prompt\" type=\"text\" value=\""
         << escape_html(remix && remix->present ? remix->prompt : std::string())
         << "\" placeholder=\"Optional prompt — blank uses Image Style only\" autocomplete=\"off\" spellcheck=\"true\">";

    html << "<div class=\"actions\" style=\"margin-top:10px\">"
         << "<button id=\"generate-button\" type=\"submit\">Generate image</button>"
         << "<span id=\"generate-status\" class=\"generate-status\"></span>"
         << "</div></form>"
         << "<div class=\"small\" style=\"margin-top:10px\">Generate asks whether to edit the current image or create a new image from the prompt and Image Style only. Leave the prompt empty to use the selected Image Style only.</div>"
         << "<div style=\"margin-top:12px\">"
         << "<form id=\"capture-form\" method=\"post\" action=\"/capture\">"
         << "<button id=\"capture-button\" type=\"submit\" class=\"danger\">Remote capture</button>"
         << "<span id=\"capture-status\" class=\"generate-status\" style=\"margin-left:10px\"></span>"
         << "</form>"
         << "<div class=\"small\" style=\"margin-top:10px\">Take a photo without touching the device.</div>"
         << "</div>"
         << "<script>"
         << "(function(){const form=document.getElementById('generate-form');const prompt=document.getElementById('generate-prompt');const source=document.getElementById('generate-source');const filename=document.getElementById('generate-source-filename');if(!form||!prompt){return;}const key='dalicam-remix-draft';try{if(form.dataset.remix==='yes'){sessionStorage.setItem(key,JSON.stringify({prompt:prompt.value||'',source:source?source.value:'',file:filename?filename.value:''}));}else{const raw=sessionStorage.getItem(key);if(raw){const draft=JSON.parse(raw);if(draft&&typeof draft.prompt==='string'){prompt.value=draft.prompt;if(source&&draft.source){source.value=draft.source;}if(filename&&draft.file){filename.value=draft.file;}form.dataset.remix='yes';}}}}catch(_){}prompt.addEventListener('input',function(){if(form.dataset.remix!=='yes'){return;}try{sessionStorage.setItem(key,JSON.stringify({prompt:prompt.value||'',source:source?source.value:'',file:filename?filename.value:''}));}catch(_){}});})();"
         << "</script>"
         << "<script>"
         << "(function(){const form=document.getElementById('generate-form');const prompt=document.getElementById('generate-prompt');const button=document.getElementById('generate-button');const status=document.getElementById('generate-status');const modal=document.getElementById('generate-choice');const promptSummary=document.getElementById('generate-choice-prompt');const editBtn=document.getElementById('generate-edit-btn');const newBtn=document.getElementById('generate-new-btn');const cancelBtn=document.getElementById('generate-cancel-btn');const overlay=document.getElementById('generating-overlay');const generatingModel=document.getElementById('generating-model');if(!form||!prompt||!button||!status||!modal||!promptSummary||!editBtn||!newBtn||!cancelBtn){return;}function openChoice(){const hasImage=form.dataset.hasImage==='yes';const text=(prompt.value||'').trim();editBtn.hidden=!hasImage;editBtn.disabled=!hasImage;promptSummary.textContent=text?('Prompt: '+text):'No prompt — Image Style only';modal.hidden=false;(hasImage?editBtn:newBtn).focus();}function closeChoice(){modal.hidden=true;prompt.focus();}function submitChoice(mode){const modeInput=document.getElementById('generate-mode');if(!modeInput){return;}modeInput.value=mode;modal.hidden=true;const modelText=[form.dataset.provider||'',form.dataset.model||''].filter(Boolean).join(' • ');if(generatingModel){generatingModel.textContent=modelText?('Model: '+modelText):'Model: selected provider';}if(overlay){overlay.hidden=false;}button.disabled=true;button.textContent='Generating…';status.textContent='Generating image'+(modelText?(' with '+modelText):'')+'… this can take a moment. Please keep this page open.';prompt.disabled=true;const started=Date.now();fetch(form.action,{method:'POST',headers:{'Content-Type':'application/x-www-form-urlencoded'},body:new URLSearchParams(new FormData(form))}).then(function(response){return response.text();}).then(function(html){try{sessionStorage.removeItem('dalicam-remix-draft');}catch(_){}const wait=Math.max(0,900-(Date.now()-started));setTimeout(function(){document.open();document.write(html);document.close();},wait);}).catch(function(){if(overlay){overlay.hidden=true;}button.disabled=false;button.textContent='Generate image';prompt.disabled=false;status.textContent='Generation failed.';modeInput.value='';});}form.addEventListener('submit',function(event){event.preventDefault();openChoice();});editBtn.addEventListener('click',function(){submitChoice('edit');});newBtn.addEventListener('click',function(){submitChoice('new');});cancelBtn.addEventListener('click',closeChoice);modal.addEventListener('click',function(event){if(event.target===modal){closeChoice();}});document.addEventListener('keydown',function(event){if(modal.hidden){return;}const key=(event.key||'').toLowerCase();if(key==='y'&&!editBtn.hidden&&!editBtn.disabled){event.preventDefault();submitChoice('edit');}else if(key==='g'){event.preventDefault();submitChoice('new');}else if(key==='n'||event.key==='Escape'){event.preventDefault();closeChoice();}});})();"
         << "</script>"
         << "<script>"
         << "(function(){const form=document.getElementById('capture-form');const button=document.getElementById('capture-button');const status=document.getElementById('capture-status');if(!form||!button||!status){return;}form.addEventListener('submit',async function(event){event.preventDefault();if(!window.confirm('Capture a new photo now?')){return;}button.disabled=true;status.textContent='Capturing…';try{const response=await fetch(form.action,{method:'POST'});const html=await response.text();document.open();document.write(html);document.close();}catch(error){button.disabled=false;status.textContent='Capture failed.';}});})();"
         << "</script>"
         << "<script>"
         << "(function(){const latestImage=document.getElementById('latest-image');const latestSource=document.getElementById('latest-source');const latestFile=document.getElementById('latest-file');const latestSize=document.getElementById('latest-size');const latestDimensions=document.getElementById('latest-dimensions');const generateForm=document.getElementById('generate-form');const generateSource=document.getElementById('generate-source');const generateSourceFilename=document.getElementById('generate-source-filename');async function refreshState(){try{const response=await fetch('/api/state',{cache:'no-store'});if(!response.ok){return;}const state=await response.json();if(generateForm){generateForm.dataset.hasImage=state.has_image?'yes':'no';}if(latestImage){if(state.current_url){latestImage.src=state.current_url;latestImage.style.display='';}else{latestImage.style.display='none';}}if(latestSource){latestSource.textContent=state.current_source?('Source: '+state.current_source):'Source: none';}if(latestFile){latestFile.textContent=state.current_filename?('File: '+state.current_filename):'No image';}if(latestSize){latestSize.textContent=state.current_size_bytes>0?('Size: '+state.current_size_bytes+' bytes'):'';}if(latestDimensions){latestDimensions.textContent=(state.current_width>0&&state.current_height>0)?('Dimensions: '+state.current_width+' × '+state.current_height):'';}if(generateForm&&generateForm.dataset.remix!=='yes'){if(generateSource){generateSource.value=state.current_source||'';}if(generateSourceFilename){generateSourceFilename.value=state.current_filename||'';}}}catch(error){}}const clearBtn=document.getElementById('clear-latest-image');if(clearBtn){clearBtn.addEventListener('click',async function(){if(!window.confirm('Clear the current image? Files stay in the gallery, and Generate will create fresh images.')){return;}clearBtn.disabled=true;try{const response=await fetch('/api/state/clear-image',{method:'POST'});if(!response.ok){throw new Error('Clear failed');}try{sessionStorage.removeItem('dalicam-remix-draft');}catch(_){}window.location.href='/';}catch(error){clearBtn.disabled=false;alert('Could not clear the current image.');}});}refreshState();setInterval(refreshState,2000);})();"
         << "</script>"
         << "</div>"
         << "</div>";

    html << "</div>";

    const auto provider = app::Settings::provider_from_setting(settings.generation_provider);
    const auto provider_value = app::provider_to_string(provider);

    auto append_model_options = [&](const auto& models, std::string_view selected_value) {
        for (const auto& model : models) {
            html << "<option value=\"" << escape_html(model.id) << "\""
                 << select_option(model.id, selected_value) << ">" << escape_html(model.label)
                 << "</option>";
        }
    };

    const bool active_api_key_missing =
        provider == app::GenerationProvider::OpenAI
            ? settings.openai_api_key.empty()
            : (provider == app::GenerationProvider::Meta
                   ? settings.meta_api_key.empty()
                   : settings.gemini_api_key.empty());
    html << "<div class=\"card\"><form method=\"post\" action=\"/settings\">"
         << "<details class=\"settings-group\" id=\"api-settings\"" << (active_api_key_missing ? " open" : "") << ">"
         << "<summary>API keys &amp; models</summary>"
         << "<div class=\"row\"><div><label for=\"generation_provider\">Provider</label><select id=\"generation_provider\" name=\"generation_provider\">"
         << "<option value=\"gemini\"" << select_option("gemini", provider_value) << ">Gemini</option>"
         << "<option value=\"openai\"" << select_option("openai", provider_value) << ">OpenAI</option>"
         << "<option value=\"meta\"" << select_option("meta", provider_value) << ">Meta</option>"
         << "</select></div><div class=\"small\">Choose the provider used for image generation, listings, and the Video Editor. Meta and Gemini support video generation; OpenAI video is not available yet.</div></div>"
         << "<div><label for=\"gemini_api_key\">Gemini API key</label>"
         << "<input id=\"gemini_api_key\" name=\"gemini_api_key\" type=\"password\" value=\"\" placeholder=\"Leave blank to keep the current key\" autocomplete=\"off\" spellcheck=\"false\"></div>"
         << "<div class=\"row\"><div><label for=\"gemini_model\">Gemini model</label><select id=\"gemini_model\" name=\"gemini_model\">";

    append_model_options(app::kGeminiModelOptions, settings.gemini_model);

    html << "</select></div><div><label for=\"openai_api_key\">OpenAI API key</label>"
         << "<input id=\"openai_api_key\" name=\"openai_api_key\" type=\"password\" value=\"\" placeholder=\"Leave blank to keep the current key\" autocomplete=\"off\" spellcheck=\"false\"></div></div>"
         << "<div class=\"row\"><div><label for=\"openai_model\">OpenAI model</label><select id=\"openai_model\" name=\"openai_model\">";

    append_model_options(app::kOpenAIModelOptions, settings.openai_model);

    html << "</select></div><div><label for=\"meta_api_key\">Meta API key</label>"
         << "<input id=\"meta_api_key\" name=\"meta_api_key\" type=\"password\" value=\"\" placeholder=\"Leave blank to keep the current key\" autocomplete=\"off\" spellcheck=\"false\"></div></div>"
         << "<div class=\"row\"><div><label for=\"meta_model\">Meta model</label><select id=\"meta_model\" name=\"meta_model\">";

    append_model_options(app::kMetaModelOptions, settings.meta_model);

    html << "</select></div></div></details>"
         << "<div class=\"row\"><div><label for=\"default_personality\">Image Style</label><select id=\"default_personality\" name=\"default_personality\">";
    for (const auto& preset : app::prompt_presets()) {
        html << "<option value=\"" << escape_html(preset.id) << "\"" << select_option(preset.id, settings.default_personality) << ">"
             << escape_html(preset.label) << "</option>";
    }
    html << "<option value=\"custom\"" << select_option("custom", settings.default_personality) << ">Custom</option>";

    html << "</select></div></div>"
         << "<details class=\"settings-group\" id=\"custom-preset\"" << (settings.custom_personality_prompt.empty() ? "" : " open") << ">"
         << "<summary>Custom image style</summary>"
         << "<label for=\"custom_personality_prompt\">Custom image style prompt</label>"
         << "<textarea id=\"custom_personality_prompt\" name=\"custom_personality_prompt\" placeholder=\"Write a custom style prompt here.\">"
         << escape_html(settings.custom_personality_prompt) << "</textarea>"
         << "<div class=\"small\" style=\"margin-top:8px\">Leave it blank to disable the custom image style. Use Test to preview the composed prompt, Save to keep it, or Delete to clear it.</div>"
         << "<div class=\"actions\" style=\"margin-top:10px\">"
         << "<button type=\"submit\" name=\"settings_action\" value=\"test\">Test</button>"
         << "<button type=\"submit\" name=\"settings_action\" value=\"save\">Save custom style</button>"
         << "<button type=\"submit\" name=\"settings_action\" value=\"delete\" class=\"danger\">Delete</button>"
         << "</div></details>"
         << "<details class=\"settings-group\" id=\"chat-reading-settings\""
         << (settings.chat_reading_view ? " open" : "") << ">"
         << "<summary>Chat reading view</summary>"
         << "<div class=\"row\"><div><label for=\"chat_reading_view\">Chatbot view</label>"
         << "<select id=\"chat_reading_view\" name=\"chat_reading_view\">"
         << "<option value=\"standard\"" << select_option("standard", settings.chat_reading_view ? "reading" : "standard") << ">Standard</option>"
         << "<option value=\"reading\"" << select_option("reading", settings.chat_reading_view ? "reading" : "standard") << ">Reading (latest reply, large text)</option>"
         << "</select></div>"
         << "<div><label for=\"chat_reading_scroll_mode\">Reading scroll</label>"
         << "<select id=\"chat_reading_scroll_mode\" name=\"chat_reading_scroll_mode\">"
         << "<option value=\"auto\"" << select_option("auto", settings.chat_reading_scroll_mode) << ">Auto scroll</option>"
         << "<option value=\"restart\"" << select_option("restart", settings.chat_reading_scroll_mode) << ">Restart after pause</option>"
         << "<option value=\"manual\"" << select_option("manual", settings.chat_reading_scroll_mode) << ">Manual</option>"
         << "</select></div></div>"
         << "<div class=\"row\"><div><label for=\"chat_reading_scroll_speed\">Reading scroll speed</label>"
         << "<select id=\"chat_reading_scroll_speed\" name=\"chat_reading_scroll_speed\">"
         << "<option value=\"slow\"" << select_option("slow", settings.chat_reading_scroll_speed) << ">Slow</option>"
         << "<option value=\"normal\"" << select_option("normal", settings.chat_reading_scroll_speed) << ">Normal</option>"
         << "<option value=\"fast\"" << select_option("fast", settings.chat_reading_scroll_speed) << ">Fast</option>"
         << "</select></div></div>"
         << "<div class=\"small\">Reading view shows only the latest assistant reply in a large top bubble for regular Chatbot (not Game Bot). Restart after pause re-scrolls from the beginning after a brief hold at the end.</div>"
         << "</details>"
         << "<details class=\"settings-group\" id=\"storage-settings\""
         << ((generated_warning || chat_warning ||
              settings.chat_history_limit_mb != app::Settings::kDefaultChatHistoryLimitMb ||
              settings.generated_storage_warning_mb != app::Settings::kDefaultGeneratedStorageWarningMb)
                 ? " open"
                 : "")
         << ">"
         << "<summary>Storage &amp; limits</summary>"
         << "<div class=\"row\"><div><label for=\"chat_history_limit_mb\">Chat history limit (MB)</label>"
         << "<input id=\"chat_history_limit_mb\" name=\"chat_history_limit_mb\" type=\"number\" min=\"0\" max=\""
         << app::Settings::kMaxChatHistoryLimitMb << "\" step=\"1\" value=\""
         << settings.chat_history_limit_mb << "\"></div>"
         << "<div><label for=\"generated_storage_warning_mb\">Generated image warning (MB)</label>"
         << "<input id=\"generated_storage_warning_mb\" name=\"generated_storage_warning_mb\" type=\"number\" min=\"0\" max=\""
         << app::Settings::kMaxGeneratedStorageWarningMb << "\" step=\"1\" value=\""
         << settings.generated_storage_warning_mb << "\"></div></div>"
         << "<div class=\"small\">Chat history used: <strong>" << format_bytes(chat_bytes) << "</strong>"
         << (chat_limit_enabled
                 ? " of " + std::to_string(settings.chat_history_limit_mb) + " MB"
                 : std::string(" (no size limit)"))
         << ". Oldest chats or messages are auto-pruned at the limit; set 0 to disable the size limit (still up to "
         << platform::chat::kMaxSessions << " saved chats).</div>"
         << "<div class=\"small\" style=\"margin-top:6px\">Generated images used: <strong>"
         << format_bytes(generated_bytes) << "</strong>"
         << (settings.generated_storage_warning_mb > 0
                 ? " (warning at " + std::to_string(settings.generated_storage_warning_mb) + " MB)"
                 : std::string(" (warnings off)"))
         << ". Warning only — captured and generated images are never deleted automatically. Set 0 to disable the warning.</div>"
         << "<div class=\"meta\" style=\"margin-top:8px\">"
         << "<span>Captured: " << format_bytes(camera_bytes) << "</span>"
         << "<span>Uploads: " << format_bytes(uploads_bytes) << "</span>"
         << "<span>Thumbnails: " << format_bytes(thumbnails_bytes) << "</span>"
         << "<span>Temp files: " << format_bytes(temporary_bytes) << "</span>"
         << "</div></details>"
         << "<details class=\"settings-group\" id=\"autobot-settings\""
         << (settings.groq_api_key.empty() ? " open" : "") << ">"
         << "<summary>AutoBot (Groq)</summary>"
         << "<div class=\"small\" style=\"margin-bottom:10px\">AutoBot tracks each Groq model separately using the request limit/used/reset values returned in Groq's response headers. There is no software total-request cap; limits and counters shown on the device and WebUI come from Groq per model. The AutoBot Groq key is separate from the main image/chat API keys.</div>"
         << "<div class=\"row\"><div><label for=\"groq_api_key\">Groq API key (AutoBot only)</label>"
         << "<input id=\"groq_api_key\" name=\"groq_api_key\" type=\"password\" value=\"\" placeholder=\"Leave blank to keep the current key\" autocomplete=\"off\" spellcheck=\"false\">"
         << "<div class=\"small\">Status: <strong>" << (settings.groq_api_key.empty() ? "not configured" : "key configured") << "</strong></div></div>"
         << "<div class=\"row\"><div><label for=\"autobot_groq_soft_limit\">Switch model at (per model)</label>"
         << "<input id=\"autobot_groq_soft_limit\" name=\"autobot_groq_soft_limit\" type=\"number\" min=\""
         << app::kAutoBotMinGroqSoftLimit << "\" max=\"" << app::kAutoBotMaxGroqSoftLimit
         << "\" step=\"5\" value=\"" << settings.autobot_groq_soft_limit << "\"></div>"
         << "<div class=\"small\">When a model reaches this count (or returns HTTP 429), AutoBot tries the next model. Default 90 leaves 10 requests of headroom per model.</div></div>"
         << "<div class=\"row\"><div><label for=\"autobot_chat_provider\">AutoBot chat provider</label><select id=\"autobot_chat_provider\" name=\"autobot_chat_provider\">";
    for (const auto index : {std::size_t{0}, std::size_t{1}, std::size_t{2}, std::size_t{3}, std::size_t{4}}) {
        html << "<option value=\"" << app::kAutoBotChatProviderIds[index] << "\""
             << select_option(app::kAutoBotChatProviderIds[index], settings.autobot_chat_provider)
             << ">" << app::kAutoBotChatProviderLabels[index] << "</option>";
    }
    html << "</select></div></div>"
         << "<div class=\"row\"><div><label for=\"autobot_chat_model\">AutoBot chat model</label>"
         << "<input id=\"autobot_chat_model\" name=\"autobot_chat_model\" type=\"text\" list=\"autobot-model-options\" value=\""
         << escape_html(settings.autobot_chat_model) << "\" placeholder=\"openai/gpt-oss-20b\"></div>"
         << "<div><label for=\"autobot_mode\">AutoBot mode</label><select id=\"autobot_mode\" name=\"autobot_mode\">";
    for (std::size_t index = 0; index < app::kAutoBotModeIds.size(); ++index) {
        html << "<option value=\"" << app::kAutoBotModeIds[index] << "\""
             << select_option(app::kAutoBotModeIds[index], settings.autobot_mode) << ">"
             << app::kAutoBotModeLabels[index] << "</option>";
    }
    html << "</select></div></div>"
         << "<div class=\"row\"><div><label for=\"autobot_content_source\">AutoBot content source</label><select id=\"autobot_content_source\" name=\"autobot_content_source\">";
    for (std::size_t index = 0; index < app::kAutoBotContentSourceIds.size(); ++index) {
        html << "<option value=\"" << app::kAutoBotContentSourceIds[index] << "\""
             << select_option(app::kAutoBotContentSourceIds[index], settings.autobot_content_source) << ">"
             << app::kAutoBotContentSourceLabels[index] << "</option>";
    }
    html << "</select></div>"
         << "<div><label for=\"autobot_pause_groq\">Pause Groq</label><select id=\"autobot_pause_groq\" name=\"autobot_pause_groq\">"
         << "<option value=\"no\"" << select_option("no", bool_option(settings.autobot_pause_groq)) << ">Off</option>"
         << "<option value=\"yes\"" << select_option("yes", bool_option(settings.autobot_pause_groq)) << ">On</option>"
         << "</select></div></div>"
         << "<div class=\"row\"><div><label for=\"autobot_nws_mix_per_day\">NWS items/day in Mix</label>"
         << "<input id=\"autobot_nws_mix_per_day\" name=\"autobot_nws_mix_per_day\" type=\"number\" min=\"0\" max=\""
         << app::kAutoBotMaxNwsMixPerDay << "\" step=\"1\" value=\""
         << settings.autobot_nws_mix_per_day << "\"></div></div>"
         << "<div class=\"small\" style=\"margin-top:8px\"><strong>Mix categories</strong> — choose which sources can appear when AutoBot content source is Mix.</div>"
         << "<div style=\"display:flex;flex-wrap:wrap;gap:12px;margin-top:6px\">"
         << "<label style=\"display:flex;align-items:center;gap:6px;font-weight:600\"><input type=\"checkbox\" id=\"autobot_mix_chatbot\" name=\"autobot_mix_chatbot\" value=\"yes\" style=\"width:auto\"" << (settings.autobot_mix_chatbot ? " checked" : "") << "> Chatbot</label>"
         << "<label style=\"display:flex;align-items:center;gap:6px;font-weight:600\"><input type=\"checkbox\" id=\"autobot_mix_wiki\" name=\"autobot_mix_wiki\" value=\"yes\" style=\"width:auto\"" << (settings.autobot_mix_wiki ? " checked" : "") << "> Wiki</label>"
         << "<label style=\"display:flex;align-items:center;gap:6px;font-weight:600\"><input type=\"checkbox\" id=\"autobot_mix_jokes\" name=\"autobot_mix_jokes\" value=\"yes\" style=\"width:auto\"" << (settings.autobot_mix_jokes ? " checked" : "") << "> Jokes</label>"
         << "<label style=\"display:flex;align-items:center;gap:6px;font-weight:600\"><input type=\"checkbox\" id=\"autobot_mix_quotes\" name=\"autobot_mix_quotes\" value=\"yes\" style=\"width:auto\"" << (settings.autobot_mix_quotes ? " checked" : "") << "> Quotes</label>"
         << "<label style=\"display:flex;align-items:center;gap:6px;font-weight:600\"><input type=\"checkbox\" id=\"autobot_mix_nws\" name=\"autobot_mix_nws\" value=\"yes\" style=\"width:auto\"" << (settings.autobot_mix_nws ? " checked" : "") << "> NWS</label>"
         << "</div>"
         << "<div class=\"small\">AutoBot chat can instead use the selected DaliCam chat provider/model without consuming Groq requests.</div>"
         << "<div class=\"small\">For Groq, choose the preferred model in <strong>AutoBot chat model</strong> above (GPT-OSS 20B / GPT-OSS 120B / QWEN3.8 27B); AutoBot fails over to the other two Groq models automatically. AutoBot thoughts/trivia use "
         << escape_html(settings.autobot_groq_model) << ".</div>"
         << "<div class=\"row\"><div><label for=\"pixeljoy_enabled\">AutoBot PixelJoy LED replies</label><select id=\"pixeljoy_enabled\" name=\"pixeljoy_enabled\">"
         << "<option value=\"no\"" << select_option("no", bool_option(settings.pixeljoy_enabled)) << ">Off</option>"
         << "<option value=\"yes\"" << select_option("yes", bool_option(settings.pixeljoy_enabled)) << ">On</option>"
         << "</select></div>"
         << "<div><label for=\"pixeljoy_address\">PixelJoy BLE address (optional)</label>"
         << "<input id=\"pixeljoy_address\" name=\"pixeljoy_address\" type=\"text\" value=\""
         << escape_html(settings.pixeljoy_address) << "\" placeholder=\"e.g. 07:53:A2:27:70:E9\" autocomplete=\"off\"></div></div>"
         << "<div class=\"row\"><div><label for=\"pixeljoy_model\">PixelJoy model PID (optional, skips scanning)</label>"
         << "<input id=\"pixeljoy_model\" name=\"pixeljoy_model\" type=\"text\" value=\""
         << escape_html(settings.pixeljoy_model) << "\" placeholder=\"e.g. P0AD\" autocomplete=\"off\"></div></div>"
         << "<div class=\"row\"><div><label for=\"pixeljoy_color\">PixelJoy text color</label>"
         << "<select id=\"pixeljoy_color\" name=\"pixeljoy_color\">";
    {
        const auto selected_color = app::autoBotPixelJoyColorId(settings.pixeljoy_color);
        for (const auto& option : app::kAutoBotPixelJoyColors) {
            html << "<option value=\"" << escape_html(std::string(option.id)) << "\""
                 << select_option(option.id, selected_color) << ">"
                 << escape_html(std::string(option.label)) << "</option>";
        }
    }
    html << "</select></div>"
         << "<div><label for=\"pixeljoy_font_size\">PixelJoy text size</label>"
         << "<select id=\"pixeljoy_font_size\" name=\"pixeljoy_font_size\">";
    {
        const auto selected_font = app::autoBotPixelJoyFontId(settings.pixeljoy_font_size);
        for (std::size_t index = 0; index < app::kAutoBotPixelJoyFontIds.size(); ++index) {
            html << "<option value=\"" << escape_html(std::string(app::kAutoBotPixelJoyFontIds[index])) << "\""
                 << select_option(app::kAutoBotPixelJoyFontIds[index], selected_font) << ">"
                 << escape_html(std::string(app::kAutoBotPixelJoyFontLabels[index])) << "</option>";
        }
    }
    html << "</select></div></div>"
         << "<div class=\"row\"><div><label for=\"pixeljoy_speed\">PixelJoy scroll speed</label>"
         << "<select id=\"pixeljoy_speed\" name=\"pixeljoy_speed\">";
    {
        const auto selected_speed = app::autoBotPixelJoySpeedId(settings.pixeljoy_speed);
        for (std::size_t index = 0; index < app::kAutoBotPixelJoySpeedIds.size(); ++index) {
            html << "<option value=\"" << escape_html(std::string(app::kAutoBotPixelJoySpeedIds[index])) << "\""
                 << select_option(app::kAutoBotPixelJoySpeedIds[index], selected_speed) << ">"
                 << escape_html(std::string(app::kAutoBotPixelJoySpeedLabels[index])) << "</option>";
        }
    }
    html << "</select></div>"
         << "<div><label for=\"pixeljoy_flip\">PixelJoy upside-down flip</label>"
         << "<select id=\"pixeljoy_flip\" name=\"pixeljoy_flip\">"
         << "<option value=\"no\"" << select_option("no", bool_option(settings.pixeljoy_flip)) << ">Off</option>"
         << "<option value=\"yes\"" << select_option("yes", bool_option(settings.pixeljoy_flip)) << ">On</option>"
         << "</select></div></div>"
         << "<div class=\"row\"><div><label for=\"pixeljoy_source\">PixelJoy content source</label>"
         << "<select id=\"pixeljoy_source\" name=\"pixeljoy_source\">";
    {
        const auto selected_source = app::autoBotPixelJoySourceId(settings.pixeljoy_source);
        for (std::size_t index = 0; index < app::kAutoBotPixelJoySourceIds.size(); ++index) {
            html << "<option value=\"" << escape_html(std::string(app::kAutoBotPixelJoySourceIds[index])) << "\""
                 << select_option(app::kAutoBotPixelJoySourceIds[index], selected_source) << ">"
                 << escape_html(std::string(app::kAutoBotPixelJoySourceLabels[index])) << "</option>";
        }
    }
    html << "</select></div></div>"
         << "<div class=\"small\">When On, AutoBot replies/thoughts are sent to the PixelJoy BLE LED panel in a left-scrolling marquee. Content source: Chat replies (new AutoBot chat replies), History (saved AutoBot thoughts playlist when AutoBot opens or a new thought arrives), or Both (default). Setting the model PID (e.g. P0AD) lets the helper connect directly without scanning; leave address blank to scan for the first PixelJoy panel. Font size and scroll speed affect only the LED rendering; Mixed / Rainbow cycles colors across words; Flip rotates the text 180° for an upside-down mounted panel. Uses the bundled pixeljoy bridge (python3 + bleak + Pillow).</div></div>"
         << "<div class=\"row\"><div><label for=\"autobot_latitude\">Latitude</label>"
         << "<input id=\"autobot_latitude\" name=\"autobot_latitude\" type=\"text\" value=\""
         << escape_html(settings.autobot_latitude) << "\" placeholder=\"e.g. 40.7128\" autocomplete=\"off\"></div>"
         << "<div><label for=\"autobot_longitude\">Longitude</label>"
         << "<input id=\"autobot_longitude\" name=\"autobot_longitude\" type=\"text\" value=\""
         << escape_html(settings.autobot_longitude) << "\" placeholder=\"e.g. -74.0060\" autocomplete=\"off\"></div></div>"
         << "<div class=\"small\">Coordinates enable free NWS forecast/alerts for the AutoBot Mode 6 window sky and NWS content source. Leave blank to disable weather context.</div>"
         << "<datalist id=\"autobot-model-options\">";
    for (const auto& model : app::kAutoBotGroqModels) {
        html << "<option value=\"" << escape_html(model.id) << "\"></option>";
    }
    auto append_model_datalist = [&](const auto& models) {
        for (const auto& model : models) {
            html << "<option value=\"" << escape_html(model.id) << "\"></option>";
        }
    };
    append_model_datalist(app::kGeminiChatModelOptions);
    append_model_datalist(app::kOpenAIChatModelOptions);
    append_model_datalist(app::kMetaChatModelOptions);
    append_model_datalist(app::kDeepSeekChatModelOptions);
    html << "</datalist></details>"
         << "<div class=\"row\"><div><label for=\"allow_text_only_generation\">Allow text-only generation</label><select id=\"allow_text_only_generation\" name=\"allow_text_only_generation\">"
         << "<option value=\"yes\"" << select_option("yes", bool_option(settings.allow_text_only_generation)) << ">Yes</option>"
         << "<option value=\"no\"" << select_option("no", bool_option(settings.allow_text_only_generation)) << ">No</option>"
         << "</select></div><div><label for=\"save_source_images\">Save source images</label><select id=\"save_source_images\" name=\"save_source_images\">"
         << "<option value=\"yes\"" << select_option("yes", bool_option(settings.save_source_images)) << ">Yes</option>"
         << "<option value=\"no\"" << select_option("no", bool_option(settings.save_source_images)) << ">No</option>"
         << "</select></div></div>"
         << "<div class=\"row\"><div><label for=\"save_generated_images\">Save generated images</label><select id=\"save_generated_images\" name=\"save_generated_images\">"
         << "<option value=\"yes\"" << select_option("yes", bool_option(settings.save_generated_images)) << ">Yes</option>"
         << "<option value=\"no\"" << select_option("no", bool_option(settings.save_generated_images)) << ">No</option>"
         << "</select></div><div class=\"small\">These values are written to <code>" << escape_html(settings_path_.string()) << "</code>.</div></div>"
         << "<div class=\"actions\"><button type=\"submit\" name=\"settings_action\" value=\"save\">Save settings</button>"
         << "<a class=\"button\" href=\"/camera\">Open camera gallery</a>"
         << "<a class=\"button\" href=\"/generated\">Open generated gallery</a>"
         << "<a class=\"button\" href=\"/adventures\">Open adventure gallery</a>"
         << "<a class=\"button\" href=\"/uploads\">Open uploads gallery</a>"
         << "<a class=\"button\" href=\"/video-gallery\">Open video gallery</a>"
         << "<a class=\"button\" href=\"/listings\">Open Online Listings</a>"
         << "<a class=\"button\" href=\"/autobot\">Open AutoBot</a>"
         << "</div></form>"
         << "<div style=\"margin-top:14px;border-top:1px solid #2a2a2a;padding-top:12px\">"
         << "<div class=\"section-title\"><strong>Storage cleanup</strong><span class=\"small\">Caches only</span></div>"
         << "<div class=\"small\">Thumbnail cache: " << format_bytes(thumbnails_bytes)
         << " • Temporary files: " << format_bytes(temporary_bytes)
         << ". Cleanup never removes captured, uploaded, or generated images.</div>"
         << "<div class=\"actions\" style=\"margin-top:10px\">"
         << "<form method=\"post\" action=\"/settings/clear-thumbnails\" style=\"margin:0\" onsubmit=\"return confirm('Clear cached thumbnails? Gallery images are not deleted.');\"><button type=\"submit\" class=\"secondary\">Clear thumbnail cache</button></form>"
         << "<form method=\"post\" action=\"/settings/clear-temp\" style=\"margin:0\" onsubmit=\"return confirm('Delete temporary files older than 10 minutes? Gallery images are not deleted.');\"><button type=\"submit\" class=\"secondary\">Clear temp files</button></form>"
         << "</div></div>"
         << "</div>"
         << "</main>"
         << "<div id=\"generate-choice\" class=\"modal-backdrop\" hidden>"
         << "<div class=\"modal-card\" role=\"dialog\" aria-modal=\"true\" aria-labelledby=\"generate-choice-title\">"
         << "<h3 id=\"generate-choice-title\">Generate image</h3>"
         << "<div id=\"generate-choice-prompt\" class=\"modal-prompt\"></div>"
         << "<div class=\"small\">Choose whether to edit the current image or generate a brand new image from the prompt and Image Style only. Prompt wording is never used to guess the mode.</div>"
         << "<div class=\"modal-actions\">"
         << "<button type=\"button\" id=\"generate-edit-btn\">Y · Edit current image</button>"
         << "<button type=\"button\" id=\"generate-new-btn\">G · Generate new image</button>"
         << "<button type=\"button\" id=\"generate-cancel-btn\" class=\"secondary\">N · Cancel</button>"
         << "</div></div></div>"
         << "<div id=\"generating-overlay\" class=\"generating-overlay\" hidden aria-live=\"polite\">"
         << "<div class=\"generating-card\" role=\"status\">"
         << "<div class=\"generating-spinner\" aria-hidden=\"true\"></div>"
         << "<div class=\"generating-title\">GENERATING IMAGE</div>"
         << "<div id=\"generating-model\" class=\"generating-model\"></div>"
         << "<div class=\"generating-note\">Please keep this page open while the image is created.</div>"
         << "</div></div>"
         << "</body></html>";

    return html.str();
}

std::string ImageViewerServer::build_games_page(std::optional<std::string> message) const {
    const auto settings = load_settings_snapshot();
    const auto selected_preset_id =
        app::normalize_word_game_preset_id(settings.word_game_preset);
    std::ostringstream html;
    html << R"HTML(<!doctype html>
<html lang="en"><head><meta charset="utf-8">
<meta name="viewport" content="width=device-width, initial-scale=1">
<title>Games - DaliCam</title>
<style>
:root{color-scheme:dark;}
*{box-sizing:border-box;}
body{margin:0;font-family:system-ui,-apple-system,BlinkMacSystemFont,Segoe UI,sans-serif;background:#101010;color:#eee;}
a{color:#9fd3ff;text-decoration:none;}
header{padding:16px 20px;background:#181818;border-bottom:1px solid #333;display:flex;flex-wrap:wrap;gap:12px;align-items:center;justify-content:space-between;}
header h1{margin:0;font-size:1.35rem;}
main{padding:16px 20px;max-width:980px;margin:0 auto;display:grid;gap:14px;}
.card{background:#151515;border:1px solid #2f2f2f;border-radius:10px;padding:14px;}
.row{display:grid;grid-template-columns:1fr 1fr;gap:12px;}
@media (max-width: 640px){.row{grid-template-columns:1fr;}}
label{display:block;font-weight:600;margin-bottom:6px;}
select,textarea{width:100%;box-sizing:border-box;background:#0d0d0d;color:#eee;border:1px solid #444;border-radius:8px;padding:10px;font:inherit;}
input[type=file]{color:#ddd;margin-top:4px;}
.source-preview{display:block;max-width:240px;max-height:150px;margin-top:10px;border-radius:8px;border:1px solid #2f2f2f;background:#000;object-fit:contain;}
textarea{resize:vertical;}
button,a.button{border:none;border-radius:8px;padding:10px 14px;font:inherit;text-decoration:none;display:inline-block;}
button{background:#2d7dff;color:#fff;cursor:pointer;}
button.secondary,a.button{background:#2a2a2a;color:#fff;}
button:disabled{opacity:.55;cursor:not-allowed;}
.actions{display:flex;gap:10px;flex-wrap:wrap;align-items:center;margin-top:12px;}
.field{margin-top:10px;}
.divider{border-top:1px solid #2b2b2b;margin:14px 0;}
.small{color:#bbb;font-size:0.92rem;}
.message{padding:12px 14px;border-radius:10px;border:1px solid transparent;margin-bottom:4px;}
.message.ok{background:#112414;border-color:#2f6d3a;}
.message.error{background:#2a1414;border-color:#7a3333;}
.message.warn{background:#2a2412;border-color:#7a6420;color:#ffe8b0;}
details summary{cursor:pointer;font-weight:600;color:#ddd;}
details[open] summary{margin-bottom:10px;}
.settings-group{margin-top:12px;border:1px solid #2a2a2a;border-radius:8px;padding:10px;background:#101010;}
code{background:#222;padding:2px 6px;border-radius:4px;}
.messages{height:32vh;min-height:200px;max-height:420px;overflow-y:auto;background:#0b0b0b;border:1px solid #2b2b2b;border-radius:8px;padding:12px;display:flex;flex-direction:column;gap:10px;}
.msg{max-width:88%;padding:9px 11px;border-radius:10px;}
.msg.user{align-self:flex-end;background:#1d3b66;border:1px solid #2f5a94;}
.msg.assistant{align-self:flex-start;background:#1d2b22;border:1px solid #34533f;}
.msg .who{font-size:.75rem;color:#bbb;margin-bottom:4px;font-weight:700;}
.msg .bubble{white-space:pre-wrap;overflow-wrap:anywhere;line-height:1.45;}
.empty{color:#999;text-align:center;padding:24px 8px;}
.status{min-height:1.2em;font-size:.9rem;color:#9fd3ff;margin-top:8px;}
.status.error{color:#ff8a8a;}
.section-title{display:flex;justify-content:space-between;align-items:baseline;gap:8px;margin-bottom:10px;}
</style></head><body>
<header><div><h1>Games</h1><div class="small">Detached Game Bot, Tetris vs CPU, and device game settings.</div></div>
<div class="actions" style="margin-top:0"><a class="button" href="/">Home</a>
<a class="button" href="/chatbot">Chatbot</a>
<a class="button" href="/autobot">AutoBot</a>
<a class="button" href="/adventures">Adventure Gallery</a>
<a class="button" href="/listings">Online Listings</a></div></header><main>
)HTML";
    if (message) {
        html << *message;
    }

    html << R"HTML(<div class="card">
<div class="section-title"><strong>Game Bot</strong><span class="small">Detached from Chatbot</span></div>
<div class="small">Choose a game or story preset, then play in its own saved chat below. Game Bot keeps its own preset and sessions and never changes or continues Chatbot chats or personas.</div>
<div class="field"><label for="wordGamePresetSelect">Game or story preset</label><select id="wordGamePresetSelect">)HTML";
    for (const auto& preset : app::word_game_presets()) {
        html << "<option value=\"" << escape_html(preset.id) << "\""
             << (std::string_view(preset.id) == selected_preset_id ? " selected" : "") << ">"
             << escape_html(preset.name) << "</option>";
    }
    html << R"HTML(</select></div>
<div id="wordGameDescription" class="small" style="margin-top:8px"></div>
<div id="sourceImagePanel" hidden style="margin-top:10px">
<label id="sourceImageLabel" for="sourceImageFile">Starting photo</label>
<input id="sourceImageFile" type="file" accept="image/png,image/jpeg">
<div class="actions" style="margin-top:8px"><button id="sourceImageUploadBtn" type="button">Upload starting photo</button>
<span id="sourceImageStatus" class="status"></span></div>
<img id="sourceImagePreview" class="source-preview" alt="Starting image preview" hidden>
</div>
<div id="gameBotImageWarning" class="message warn" hidden style="margin-top:10px"></div>
<div class="actions"><button id="wordGameStartBtn" type="button">Play new game</button>
<a class="button" href="/adventures">Adventure Gallery</a>
<span id="wordGameStatus" class="status"></span></div>
<div class="divider"></div>
<div class="section-title"><strong id="gameBotTitle">Game Bot</strong><span id="gameBotMeta" class="small"></span></div>
<div id="gameBotMessages" class="messages"><div class="empty">Loading Game Bot…</div></div>
<div class="field"><label for="gameBotInput">Message</label><textarea id="gameBotInput" rows="3" placeholder="Describe your move or reply..."></textarea></div>
<div class="actions"><button id="gameBotSendBtn" type="button">Send</button>
<button id="gameBotClearInputBtn" class="secondary" type="button">Clear</button>
<span id="gameBotChatStatus" class="status"></span></div>
<div class="small">Game Bot uses the Chat provider and model selected in Chatbot settings, but has its own game presets and saved game sessions. The selected preset is also used by the device Fn+I shortcut.</div>
</div>
)HTML";

    html << R"HTML(<div class="card"><div class="section-title"><strong>Tetris vs CPU</strong><span class="small">Playable on device</span></div>
<div class="small">Fast-paced two-board race against the computer. Clear lines to level up; levels advance every 10 lines and cap at level 15. The game is endless and runs until you exit with Esc or a board tops out. Includes ghost piece, Hold, wall kicks, and T-spin detection.</div>
<div class="small" style="margin-top:8px">Launch on the device from <strong>Settings &rarr; Games &rarr; Tetris vs CPU</strong> or press <strong>Fn+U</strong>.</div>
</div>)HTML";

    html << R"HTML(<div class="card"><details class="settings-group" id="tetris-settings"><summary>Tetris vs CPU settings</summary>
<form method="post" action="/games">
<div class="small" style="margin-bottom:10px">Defaults used by the device start menu.</div>
<div class="row"><div><label for="tetris_start_level">Starting level (1-)HTML";
    html << app::Settings::kTetrisMaxLevel << R"HTML()</label><select id="tetris_start_level" name="tetris_start_level">)HTML";
    for (std::uint32_t level = 1; level <= app::Settings::kTetrisMaxLevel; ++level) {
        html << "<option value=\"" << level << "\""
             << (settings.tetris_start_level == level ? " selected" : "") << ">"
             << level << "</option>";
    }
    html << R"HTML(</select></div><div><label for="tetris_speed">Game speed</label><select id="tetris_speed" name="tetris_speed">)HTML";
    html << "<option value=\"slow\"" << (settings.tetris_speed == "slow" ? " selected" : "") << ">Slow</option>"
         << "<option value=\"normal\"" << (settings.tetris_speed == "normal" ? " selected" : "") << ">Normal</option>"
         << "<option value=\"fast\"" << (settings.tetris_speed == "fast" ? " selected" : "") << ">Fast</option>";
    html << R"HTML(</select></div></div>
<div class="small" style="margin-top:8px">The device start menu lets you change these before each game; changes here become the defaults.</div>)HTML";

    const std::array<std::pair<const char*, const char*>, 43> key_options = {{
        {"a", "A"}, {"b", "B"}, {"c", "C"}, {"d", "D"}, {"e", "E"}, {"f", "F"},
        {"g", "G"}, {"h", "H"}, {"i", "I"}, {"j", "J"}, {"k", "K"}, {"l", "L"},
        {"m", "M"}, {"n", "N"}, {"o", "O"}, {"p", "P"}, {"q", "Q"}, {"r", "R"},
        {"s", "S"}, {"t", "T"}, {"u", "U"}, {"v", "V"}, {"w", "W"}, {"x", "X"},
        {"y", "Y"}, {"z", "Z"}, {"0", "0"}, {"1", "1"}, {"2", "2"}, {"3", "3"},
        {"4", "4"}, {"5", "5"}, {"6", "6"}, {"7", "7"}, {"8", "8"}, {"9", "9"},
        {"space", "Space"}, {"left", "Left arrow"}, {"right", "Right arrow"},
        {"up", "Up arrow"}, {"down", "Down arrow"}, {"enter", "Enter"}, {"tab", "Tab"},
    }};
    const auto append_key_select = [&](const char* id, const char* label,
                                       const std::string& selected) {
        html << "<div><label for=\"" << id << "\">" << label << "</label>"
             << "<select id=\"" << id << "\" name=\"" << id << "\">";
        for (const auto& option : key_options) {
            html << "<option value=\"" << option.first << "\""
                 << (selected == option.first ? " selected" : "") << ">"
                 << option.second << "</option>";
        }
        html << "</select></div>";
    };

    html << R"HTML(<details class="settings-group" id="tetris-controls" style="margin-top:12px"><summary>Controls (remap keys)</summary>
<div class="row">)HTML";
    append_key_select("tetris_left", "Move left", settings.tetris_key_left);
    append_key_select("tetris_right", "Move right", settings.tetris_key_right);
    append_key_select("tetris_soft_drop", "Soft drop", settings.tetris_key_soft_drop);
    append_key_select("tetris_hard_drop", "Hard drop", settings.tetris_key_hard_drop);
    append_key_select("tetris_rotate_cw", "Rotate clockwise", settings.tetris_key_rotate_cw);
    append_key_select("tetris_rotate_ccw", "Rotate counter-clockwise", settings.tetris_key_rotate_ccw);
    append_key_select("tetris_hold", "Hold piece", settings.tetris_key_hold);
    html << R"HTML(</div><div class="small" style="margin-top:8px">Controls are saved in <code>settings.ini</code> under <code>[games]</code>. Each action must use a different key.</div></details>
<div class="actions"><button type="submit">Save game settings</button>
<a class="button" href="/">Back to Home</a></div></form></details></div>
</main>)HTML";

    html << "<script>const gamePresets = {";
    bool first_preset = true;
    for (const auto& preset : app::word_game_presets()) {
        if (!first_preset) {
            html << ',';
        }
        first_preset = false;
        html << "\"" << json_escape(preset.id) << "\":{\"name\":\"" << json_escape(preset.name)
             << "\",\"tagline\":\"" << json_escape(preset.tagline) << "\"}";
    }
    html << "};</script>\n";

    html << R"JS(<script>
const $ = id => document.getElementById(id);
let gameBotState = null;
let gameBotBusy = false;
let adventureConfirmed = false;
let selectedSourceImage = '';
function esc(value) { return String(value == null ? '' : value).replace(/[&<>"']/g, c => ({'&':'&amp;','<':'&lt;','>':'&gt;','"':'&quot;',"'":'&#39;'}[c])); }
function setStatus(id, message, isError) { const el = $(id); if (!el) return; el.textContent = message || ''; el.className = 'status' + (isError ? ' error' : ''); }
async function apiJson(url, options) {
  const response = await fetch(url, options);
  let payload = {};
  try { payload = await response.json(); } catch (_error) {}
  if (!response.ok || payload.ok === false) throw new Error(payload.error || ('Request failed (' + response.status + ').'));
  return payload;
}
async function postForm(url, fields) {
  const body = new URLSearchParams();
  for (const [key, value] of Object.entries(fields)) body.set(key, value == null ? '' : String(value));
  return apiJson(url, { method: 'POST', headers: { 'Content-Type': 'application/x-www-form-urlencoded' }, body });
}
function imageTurnWarningText() {
  const presetName = gameBotState?.presetName || 'Illustrated Adventure';
  const sourceNoun = gameBotState?.sourceImageNoun || 'photo';
  let text = presetName + ' generates 1 image per gameplay turn using ' +
    (gameBotState?.imageProvider || 'the selected provider') + ' ' +
    (gameBotState?.imageModel || '') + ' (' + (gameBotState?.imageCostNote || 'approximate cost') + ').';
  if (gameBotState?.requiresStartImage) {
    const referenceRole = sourceNoun === 'portrait' ? 'main character reference' : 'visual reference';
    text += ' Your starting ' + sourceNoun + ' is used as the ' + referenceRole + ' every turn; image-editing pricing may differ.';
  }
  text += ' Setup questions do not generate images. Approximate only — confirm current pricing with your provider.';
  return text;
}
function refreshGameBotControls() {
  const hasKey = !!(gameBotState && gameBotState.apiKeyConfigured);
  const imageReady = !gameBotState?.imagePerTurn || !!gameBotState?.imageAllowed;
  const ready = hasKey && imageReady;
  const requiresStartImage = !!gameBotState?.requiresStartImage;
  const needsNewSource = requiresStartImage && !selectedSourceImage;
  const needsSessionSource = requiresStartImage && !(gameBotState?.sessionSourceImage);
  const startBtn = $('wordGameStartBtn');
  const sendBtn = $('gameBotSendBtn');
  const input = $('gameBotInput');
  const presetSelect = $('wordGamePresetSelect');
  const uploadBtn = $('sourceImageUploadBtn');
  const sourceFile = $('sourceImageFile');
  if (startBtn) startBtn.disabled = gameBotBusy || !ready || needsNewSource;
  if (sendBtn) sendBtn.disabled = gameBotBusy || !ready || needsSessionSource;
  if (input) input.disabled = gameBotBusy;
  if (presetSelect) presetSelect.disabled = gameBotBusy;
  if (uploadBtn) uploadBtn.disabled = gameBotBusy;
  if (sourceFile) sourceFile.disabled = gameBotBusy;
}
function renderGameBotMessages() {
  const box = $('gameBotMessages');
  if (!box) return;
  const messages = Array.isArray(gameBotState?.messages) ? gameBotState.messages : [];
  if (!messages.length) {
    box.innerHTML = '<div class="empty">Press <strong>Play new game</strong> to start, or send a move below.</div>';
    return;
  }
  box.innerHTML = messages.map(message => {
    const role = message.role === 'assistant' ? 'assistant' : 'user';
    const who = role === 'assistant' ? 'Game Bot' : 'You';
    let content = `<div class="bubble">${esc(message.content)}</div>`;
    if (message.imageUrl) {
      content += `<img class="bubble-image" src="${esc(message.imageUrl)}" alt="Adventure illustration">`;
    }
    if (message.imageError) {
      content += `<div class="image-error">Image failed: ${esc(message.imageError)}</div>`;
    }
    return `<div class="msg ${role}"><div class="who">${who}</div>${content}</div>`;
  }).join('');
  box.scrollTop = box.scrollHeight;
}
function applyGameBotState(next) {
  const previousPreset = gameBotState?.presetId || '';
  gameBotState = next || gameBotState || { messages: [] };
  if (previousPreset && previousPreset !== gameBotState.presetId) {
    adventureConfirmed = false;
  }
  if (gameBotState.presetId) {
    const presetSelect = $('wordGamePresetSelect');
    if (presetSelect) presetSelect.value = gameBotState.presetId;
  }
  const preset = gamePresets[gameBotState.presetId];
  const description = $('wordGameDescription');
  if (description) description.textContent = preset ? preset.tagline : '';
  const sourcePanel = $('sourceImagePanel');
  if (sourcePanel) sourcePanel.hidden = !gameBotState.requiresStartImage;
  const sourceNoun = gameBotState.sourceImageNoun || 'photo';
  const sourceLabel = $('sourceImageLabel');
  if (sourceLabel) {
    sourceLabel.textContent = 'Starting ' + sourceNoun + ' (required for ' +
      (gameBotState.presetName || 'this game') + ')';
  }
  const uploadSourceBtn = $('sourceImageUploadBtn');
  if (uploadSourceBtn) uploadSourceBtn.textContent = 'Upload starting ' + sourceNoun;
  const warning = $('gameBotImageWarning');
  if (warning) {
    if (gameBotState.imagePerTurn) {
      warning.hidden = false;
      warning.textContent = gameBotState.imageAllowed
        ? imageTurnWarningText()
        : (gameBotState.presetName || 'This adventure') + ' is not ready: ' + (gameBotState.imageBlockedReason || 'check image generation settings.');
    } else {
      warning.hidden = true;
      warning.textContent = '';
    }
  }
  if (gameBotState.requiresStartImage && !selectedSourceImage) {
    if (gameBotState.sessionSourceImage) {
      setStatus('sourceImageStatus', 'Starting ' + sourceNoun + ' attached to this saved game.');
    } else {
      setStatus('sourceImageStatus', 'Upload a starting ' + sourceNoun +
        ' before starting a new ' + (gameBotState.presetName || 'adventure') + '.');
    }
  }
  const title = $('gameBotTitle');
  if (title) title.textContent = 'Game Bot' + (gameBotState.presetName ? ' • ' + gameBotState.presetName : '');
  const count = Array.isArray(gameBotState.messages) ? gameBotState.messages.length : 0;
  const meta = $('gameBotMeta');
  if (meta) meta.textContent = [gameBotState.provider, gameBotState.model, count + ' message' + (count === 1 ? '' : 's')].filter(Boolean).join(' • ');
  renderGameBotMessages();
  refreshGameBotControls();
  const chatStatus = $('gameBotChatStatus');
  if (!gameBotState.apiKeyConfigured) {
    setStatus('gameBotChatStatus', 'Set the ' + (gameBotState.provider || 'AI') + ' API key in Chatbot settings before playing.', true);
  } else if (gameBotState.imagePerTurn && !gameBotState.imageAllowed) {
    setStatus('gameBotChatStatus', gameBotState.imageBlockedReason || (gameBotState.presetName || 'Adventure') + ' is not ready.', true);
  } else if (chatStatus && ((chatStatus.textContent || '').startsWith('Set the ') || (chatStatus.textContent || '').includes('Allow text-only') || (chatStatus.textContent || '').includes(' is not ready'))) {
    setStatus('gameBotChatStatus', '');
  }
}
async function loadGameBot() {
  try {
    applyGameBotState(await apiJson('/api/word-games/state', { cache: 'no-store' }));
  } catch (error) {
    setStatus('gameBotChatStatus', error instanceof Error ? error.message : 'Failed to load Game Bot.', true);
  }
}
async function selectWordGamePreset() {
  if (gameBotBusy) return;
  gameBotBusy = true;
  adventureConfirmed = false;
  selectedSourceImage = '';
  const preview = $('sourceImagePreview');
  if (preview) { preview.hidden = true; preview.src = ''; }
  const sourceFile = $('sourceImageFile');
  if (sourceFile) sourceFile.value = '';
  setStatus('sourceImageStatus', '');
  refreshGameBotControls();
  setStatus('wordGameStatus', 'Loading preset…');
  try {
    const state = await postForm('/api/word-games/select', { preset_id: $('wordGamePresetSelect').value });
    applyGameBotState(state);
    setStatus('wordGameStatus', 'Preset selected. Press Play new game for a fresh game, or continue below.');
  } catch (error) {
    setStatus('wordGameStatus', error instanceof Error ? error.message : 'Could not select preset.', true);
  } finally {
    gameBotBusy = false;
    refreshGameBotControls();
  }
}
async function uploadSourceImage() {
  if (gameBotBusy) return;
  const fileInput = $('sourceImageFile');
  const file = fileInput?.files?.[0];
  const sourceNoun = gameBotState?.sourceImageNoun || 'photo';
  if (!file) { setStatus('sourceImageStatus', 'Choose a starting ' + sourceNoun + ' first.', true); return; }
  gameBotBusy = true;
  refreshGameBotControls();
  setStatus('sourceImageStatus', 'Uploading starting ' + sourceNoun + '…');
  try {
    const response = await fetch('/api/word-games/source-image', {
      method: 'POST',
      headers: { 'Content-Type': file.type || 'application/octet-stream', 'X-Filename': file.name || 'photo' },
      body: file
    });
    let payload = {};
    try { payload = await response.json(); } catch (_error) {}
    if (!response.ok || payload.ok === false) throw new Error(payload.error || ('Upload failed (' + response.status + ').'));
    selectedSourceImage = payload.sourceImage || '';
    const preview = $('sourceImagePreview');
    if (preview) {
      preview.src = payload.imageUrl || '';
      preview.hidden = !payload.imageUrl;
    }
    setStatus('sourceImageStatus', 'Starting ' + sourceNoun + ' ready.');
  } catch (error) {
    selectedSourceImage = '';
    const preview = $('sourceImagePreview');
    if (preview) { preview.hidden = true; preview.src = ''; }
    setStatus('sourceImageStatus', error instanceof Error ? error.message : 'Upload failed.', true);
  } finally {
    gameBotBusy = false;
    refreshGameBotControls();
  }
}
async function startWordGame() {
  if (gameBotBusy) return;
  if (gameBotState?.requiresStartImage && !selectedSourceImage) {
    const sourceNoun = gameBotState?.sourceImageNoun || 'photo';
    setStatus('sourceImageStatus', 'Upload a starting ' + sourceNoun +
      ' before starting a new ' + (gameBotState.presetName || 'adventure') + '.', true);
    return;
  }
  if (gameBotState?.imagePerTurn) {
    if (!window.confirm(imageTurnWarningText() + '\n\nStart a new ' + (gameBotState.presetName || 'game') + '?')) return;
  }
  gameBotBusy = true;
  refreshGameBotControls();
  setStatus('wordGameStatus', 'Starting new game…');
  setStatus('gameBotChatStatus', '');
  let started = null;
  try {
    started = await postForm('/api/word-games/start', {
      preset_id: $('wordGamePresetSelect').value,
      source_image: selectedSourceImage || ''
    });
    if (started.starter) {
      const state = await postForm('/api/word-games/send', { message: started.starter });
      applyGameBotState(state);
    } else {
      applyGameBotState(await apiJson('/api/word-games/state', { cache: 'no-store' }));
    }
    if (gameBotState?.requiresStartImage) {
      selectedSourceImage = '';
      const preview = $('sourceImagePreview');
      if (preview) { preview.hidden = true; preview.src = ''; }
      const sourceFile = $('sourceImageFile');
      if (sourceFile) sourceFile.value = '';
      refreshGameBotControls();
    }
    adventureConfirmed = !!gameBotState?.imagePerTurn;
    setStatus('wordGameStatus', 'Started ' + (started.presetName || 'new game') + (started.setup ? '. Answer the setup questions below.' : '.'));
  } catch (error) {
    let message = error instanceof Error ? error.message : 'Could not start game.';
    if (started) {
      message += ' The new game session was created; press Send below to retry.';
      const input = $('gameBotInput');
      if (input && started.starter) input.value = started.starter;
      try { applyGameBotState(await apiJson('/api/word-games/state', { cache: 'no-store' })); } catch (_error) {}
    }
    setStatus('wordGameStatus', message, true);
  } finally {
    gameBotBusy = false;
    refreshGameBotControls();
  }
}
async function sendGameMessage() {
  if (gameBotBusy) return;
  const input = $('gameBotInput');
  const text = (input?.value || '').trim();
  if (!text) { setStatus('gameBotChatStatus', 'Type a move or reply first.', true); return; }
  if (gameBotState?.imagePerTurn && !adventureConfirmed) {
    if (!window.confirm(imageTurnWarningText() + '\n\nContinue and generate 1 image for this turn?')) return;
    adventureConfirmed = true;
  }
  gameBotBusy = true;
  refreshGameBotControls();
  const sendBtn = $('gameBotSendBtn');
  if (sendBtn) sendBtn.textContent = 'Sending…';
  setStatus('gameBotChatStatus', 'Waiting for Game Bot reply' + (gameBotState?.imagePerTurn ? ' and image…' : '…'));
  try {
    const state = await postForm('/api/word-games/send', { message: text });
    applyGameBotState(state);
    if (input) input.value = '';
    setStatus('gameBotChatStatus', 'Reply received.');
  } catch (error) {
    setStatus('gameBotChatStatus', error instanceof Error ? error.message : 'Game request failed.', true);
  } finally {
    gameBotBusy = false;
    if (sendBtn) sendBtn.textContent = 'Send';
    refreshGameBotControls();
    input?.focus();
  }
}
$('wordGamePresetSelect')?.addEventListener('change', selectWordGamePreset);
$('wordGameStartBtn')?.addEventListener('click', startWordGame);
$('sourceImageUploadBtn')?.addEventListener('click', uploadSourceImage);
$('gameBotSendBtn')?.addEventListener('click', sendGameMessage);
$('gameBotClearInputBtn')?.addEventListener('click', () => { const input = $('gameBotInput'); if (input) { input.value = ''; input.focus(); } });
$('gameBotInput')?.addEventListener('keydown', event => {
  if ((event.ctrlKey || event.metaKey) && event.key === 'Enter') {
    event.preventDefault();
    sendGameMessage();
  }
});
loadGameBot();
</script></body></html>)JS";
    return html.str();
}

std::string ImageViewerServer::build_autobot_page(std::optional<std::string> message) const {
    const auto settings = load_settings_snapshot();
    app::Paths autobot_paths(settings_path_.parent_path());
    const auto root = autobot_paths.autobot_dir();
    platform::autobot::Memory memory;
    platform::autobot::ChatState chat;
    platform::autobot::TriviaState trivia;
    std::vector<platform::autobot::HistoryEntry> history;
    std::string store_error;
    (void) platform::autobot::load_memory(root, memory, store_error);
    (void) platform::autobot::load_chat(root, chat, store_error);
    (void) platform::autobot::load_trivia(root, trivia, store_error);
    (void) platform::autobot::load_history(root, history, store_error);

    app::autobot_groq_quota::State quota;
    (void) app::autobot_groq_quota::load(root, quota, store_error);
    const auto now_epoch = std::time(nullptr);
    if (app::autobot_groq_quota::tick(quota, now_epoch)) {
        std::string quota_save_error;
        (void) app::autobot_groq_quota::save(root, quota, quota_save_error);
    }
    const auto used = app::autobot_groq_quota::total_used(quota);
    std::string quota_models_text;
    for (std::size_t index = 0; index < app::kAutoBotGroqModelCount; ++index) {
        if (index > 0) {
            quota_models_text += " • ";
        }
        quota_models_text += std::string(app::kAutoBotGroqModels[index].label) + " " +
                             std::to_string(app::autobot_groq_quota::used(quota, index)) + "/" +
                             std::to_string(app::autobot_groq_quota::limit(quota, index));
    }
    const auto provider_id = settings.autobot_chat_provider.empty()
                                 ? std::string("groq")
                                 : settings.autobot_chat_provider;
    std::string provider_name = "Groq";
    std::string api_key_status = settings.groq_api_key.empty() ? "not configured" : "configured";
    if (provider_id != "groq") {
        const auto provider = provider_id == "openai"
                                  ? app::ChatProvider::OpenAI
                                  : (provider_id == "meta"
                                         ? app::ChatProvider::Meta
                                         : (provider_id == "deepseek"
                                                ? app::ChatProvider::DeepSeek
                                                : app::ChatProvider::Gemini));
        provider_name = std::string(app::chat_provider_label(provider));
        const auto& key = provider == app::ChatProvider::OpenAI
                              ? settings.openai_api_key
                              : (provider == app::ChatProvider::Meta
                                     ? settings.meta_api_key
                                     : (provider == app::ChatProvider::DeepSeek
                                            ? settings.deepseek_api_key
                                            : settings.gemini_api_key));
        api_key_status = key.empty() ? "not configured" : "configured";
    }

    std::ostringstream html;
    html << R"HTML(<!doctype html>
<html lang="en"><head><meta charset="utf-8">
<meta name="viewport" content="width=device-width, initial-scale=1">
<title>AutoBot - DaliCam</title>
<style>
:root{color-scheme:dark;}
*{box-sizing:border-box;}
body{margin:0;font-family:system-ui,-apple-system,BlinkMacSystemFont,Segoe UI,sans-serif;background:#101010;color:#eee;}
a{color:#9fd3ff;text-decoration:none;}
header{display:flex;flex-wrap:wrap;gap:12px;justify-content:space-between;align-items:center;padding:14px 18px;background:#181818;border-bottom:1px solid #333;}
header h1{margin:0;font-size:1.35rem;}
header .sub{color:#bbb;font-size:.9rem;margin-top:3px;}
main{padding:14px;max-width:1120px;margin:0 auto;}
.layout{display:grid;grid-template-columns:minmax(0,1.3fr) minmax(280px,1fr);gap:14px;align-items:start;}
@media(max-width:860px){.layout{grid-template-columns:1fr;}}
.card{background:#151515;border:1px solid #2f2f2f;border-radius:10px;padding:14px;min-width:0;}
.section-title{display:flex;justify-content:space-between;align-items:baseline;gap:8px;margin-bottom:10px;}
.small{color:#b8b8b8;font-size:.9rem;}
.message{padding:12px 14px;border-radius:10px;border:1px solid transparent;margin-bottom:12px;}
.message.ok{background:#112414;border-color:#2f6d3a;}
.message.error{background:#2a1414;border-color:#7a3333;}
.message.warn{background:#2a2412;border-color:#7a6420;color:#ffe8b0;}
.msg{max-width:88%;padding:9px 11px;border-radius:10px;margin-bottom:8px;}
.msg.user{margin-left:auto;background:#1d3b66;border:1px solid #2f5a94;}
.msg.assistant{background:#1d2b22;border:1px solid #34533f;}
.msg .who{font-size:.75rem;color:#bbb;margin-bottom:4px;font-weight:700;}
.msg .bubble{white-space:pre-wrap;overflow-wrap:anywhere;line-height:1.45;}
.empty{color:#999;text-align:center;padding:20px 8px;}
textarea,input,select{width:100%;background:#0d0d0d;color:#eee;border:1px solid #444;border-radius:8px;padding:9px;font:inherit;}
textarea{resize:vertical;}
label{display:block;font-weight:600;margin-bottom:5px;font-size:.92rem;}
button,a.button{border:none;border-radius:8px;padding:9px 13px;font:inherit;cursor:pointer;display:inline-block;text-decoration:none;}
button{background:#2d7dff;color:#fff;}
button.secondary,a.button{background:#2a2a2a;color:#fff;}
.actions{display:flex;flex-wrap:wrap;gap:8px;align-items:center;margin-top:10px;}
.field{margin-top:10px;}
.status{min-height:1.2em;font-size:.9rem;color:#9fd3ff;margin-top:8px;}
.status.error{color:#ff8a8a;}
.kv{display:grid;grid-template-columns:auto 1fr;gap:6px 12px;font-size:.92rem;}
.kv dt{color:#aaa;}
.kv dd{margin:0;overflow-wrap:anywhere;}
code{background:#222;padding:2px 5px;border-radius:4px;}
</style></head><body>
<header><div><h1>AutoBot</h1><div class="sub">Mote's private thoughts, quizzes, and detached chat window using AutoBot's own provider settings.</div></div>
<div class="actions" style="margin-top:0"><a class="button" href="/">Back to DaliCam Home</a><a class="button" href="/chatbot">Chatbot</a><a class="button" href="/games">Games</a></div></header>
<main>
)HTML";
    if (message) {
        html << *message << "\n";
    }


    const std::string chat_model_display =
        provider_id == "groq" ? settings.autobot_groq_model : settings.autobot_chat_model;
    html << R"HTML(<div class="layout">
<div class="card">
<div class="section-title"><strong>AutoBot Chat</strong><span class="small">)HTML"
         << escape_html(provider_name) << " • " << escape_html(chat_model_display)
         << " • key " << escape_html(api_key_status) << R"HTML(</span></div>
<div class="small">This chat uses AutoBot's own provider/model setting. Groq is available only inside AutoBot settings; choosing another configured DaliCam chat provider does not consume Groq requests.</div>
<div id="autobotMessages" style="margin-top:12px;max-height:460px;overflow-y:auto;">
)HTML";
    if (chat.messages.empty()) {
        html << "<div class=\"empty\">Say hello to Mote. AutoBot chat history is stored separately from the main Chatbot.</div>\n";
    }
    else {
        for (const auto& chat_message : chat.messages) {
            const bool assistant = chat_message.role == "assistant";
            html << "<div class=\"msg " << (assistant ? "assistant" : "user") << "\">"
                 << "<div class=\"who\">" << (assistant ? "Mote" : "You") << "</div>"
                 << "<div class=\"bubble\">" << escape_html(chat_message.content) << "</div></div>\n";
        }
    }
    html << R"HTML(</div>
<form method="post" action="/autobot/chat" style="margin-top:12px">
<label for="autobotMessage">Message Mote</label>
<textarea id="autobotMessage" name="message" rows="2" placeholder="Type a short message..." required></textarea>
<div class="actions"><button type="submit">Send</button></div>
</form>
<form method="post" action="/autobot/clear-chat" style="margin-top:10px" onsubmit="return confirm('Clear saved AutoBot chat history?');">
<button type="submit" class="secondary">Clear AutoBot chat</button>
</form>
</div>
<div class="card">
<div class="section-title"><strong>AutoBot Status</strong><span class="small">Device-first presence</span></div>
<form method="post" action="/autobot/mode" style="margin-bottom:12px">
<label for="autobotMode">Device display mode</label>
<div style="display:flex;gap:8px;align-items:center"><select id="autobotMode" name="mode">)HTML";
    const auto mode_index = [&](std::string_view value) {
        for (std::size_t index = 0; index < app::kAutoBotModeIds.size(); ++index) {
            if (app::kAutoBotModeIds[index] == value) {
                return index;
            }
        }
        return std::size_t{0};
    };
    for (std::size_t index = 0; index < app::kAutoBotModeIds.size(); ++index) {
        html << "<option value=\"" << app::kAutoBotModeIds[index] << "\""
             << (index == mode_index(settings.autobot_mode) ? " selected" : "") << ">"
             << app::kAutoBotModeLabels[index] << "</option>";
    }
    html << R"HTML(</select><button type="submit">Save mode</button></div>
</form>
<dl class="kv">
<dt>Content source</dt><dd>)HTML"
         << escape_html(settings.autobot_content_source) << R"HTML(</dd>
<dt>Groq key</dt><dd>)HTML"
         << (settings.groq_api_key.empty() ? "not configured" : "configured")
         << R"HTML(</dd>
<dt>AutoBot chat</dt><dd>)HTML"
         << escape_html(provider_name) << " / " << escape_html(chat_model_display)
         << R"HTML(</dd>
<dt>Groq model</dt><dd>)HTML"
         << escape_html(settings.autobot_groq_model) << " (switch at "
         << settings.autobot_groq_soft_limit << "/model)"
         << R"HTML(</dd>
<dt>Total requests used</dt><dd>)HTML"
         << used
         << R"HTML(</dd>
<dt>Per-model quota (used/limit)</dt><dd>)HTML"
         << escape_html(quota_models_text)
         << R"HTML(</dd>
<dt>PixelJoy</dt><dd>)HTML"
         << (settings.pixeljoy_enabled ? "On" : "Off")
         << (settings.pixeljoy_address.empty()
                 ? std::string(" (scan)")
                 : " • " + escape_html(settings.pixeljoy_address))
         << (settings.pixeljoy_model.empty()
                 ? std::string()
                 : " (" + escape_html(settings.pixeljoy_model) + ")")
         << " • " << escape_html(std::string(app::kAutoBotPixelJoyColors[app::autoBotPixelJoyColorIndex(settings.pixeljoy_color)].label))
         << " • " << escape_html(std::string(app::kAutoBotPixelJoyFontLabels[app::autoBotPixelJoyFontIndex(settings.pixeljoy_font_size)]))
         << " • " << escape_html(std::string(app::kAutoBotPixelJoySpeedLabels[app::autoBotPixelJoySpeedIndex(settings.pixeljoy_speed)]))
         << " • Flip " << (settings.pixeljoy_flip ? "On" : "Off")
         << " • " << escape_html(std::string(app::kAutoBotPixelJoySourceLabels[app::autoBotPixelJoySourceIndex(settings.pixeljoy_source)]))
         << R"HTML(</dd>
<dt>NWS coordinates</dt><dd>)HTML"
         << (settings.autobot_latitude.empty() || settings.autobot_longitude.empty()
                 ? std::string("not set")
                 : escape_html(settings.autobot_latitude + ", " + settings.autobot_longitude))
         << R"HTML(</dd>
</dl>
<div class="actions" style="margin-top:10px">
<form method="post" action="/autobot/pixeljoy/scan"><button type="submit" class="secondary">Scan PixelJoy panels</button></form>
<form method="post" action="/autobot/pixeljoy/test"><button type="submit" class="secondary">Test PixelJoy (MOTE TEST)</button></form>
</div>
<div class="small" style="margin-top:10px">Scan lists nearby PixelJoy panels and addresses; Test sends "MOTE TEST" using the configured address/color/font (blank address scans for the first panel). Manage the Groq key, AutoBot chat provider/model, content source, request limit, NWS coordinates, and pause control in <a href="/settings">Settings → AutoBot (Groq)</a>.</div>
<div style="margin-top:14px;border-top:1px solid #2b2b2b;padding-top:12px">
<div class="small"><strong>Latest private thought</strong></div>
)HTML";
    if (!history.empty()) {
        html << "<div style=\"margin-top:4px\">" << escape_html(history.front().text)
             << "</div><div class=\"small\" style=\"margin-top:4px\">Mood: "
             << escape_html(history.front().mood) << "</div>";
    }
    else {
        html << "<div class=\"small\" style=\"margin-top:4px\">No thoughts saved yet.</div>";
    }
    html << R"HTML(</div>
<div style="margin-top:14px;border-top:1px solid #2b2b2b;padding-top:12px">
<div class="small"><strong>Trivia</strong></div>
)HTML";
    if (trivia.have_question || trivia.asked > 0) {
        html << "<div class=\"small\" style=\"margin-top:4px\">"
             << escape_html(app::autobot_trivia_category_name(trivia.category)) << " • Score "
             << trivia.correct << "/" << trivia.asked << " • Streak " << trivia.streak
             << " • Best " << trivia.best_streak << "</div>";
        if (trivia.have_question) {
            html << "<div style=\"margin-top:4px\">" << escape_html(trivia.question) << "</div>";
        }
    }
    else {
        html << "<div class=\"small\" style=\"margin-top:4px\">No trivia game saved yet.</div>";
    }
    html << R"HTML(</div>
</div>
</div>
</main></body></html>)HTML";
    return html.str();
}

std::string ImageViewerServer::build_listings_page() const {
    return R"HTML(<!doctype html>
<html lang="en"><head><meta charset="utf-8">
<meta name="viewport" content="width=device-width, initial-scale=1">
<title>Online Listings - DaliCam</title>
<style>
:root{color-scheme:dark;}
*{box-sizing:border-box;}
body{margin:0;font-family:system-ui,-apple-system,BlinkMacSystemFont,Segoe UI,sans-serif;background:#101010;color:#eee;}
a{color:#9fd3ff;text-decoration:none;}
header{display:flex;flex-wrap:wrap;gap:12px;justify-content:space-between;align-items:center;padding:14px 18px;background:#181818;border-bottom:1px solid #333;}
header h1{margin:0;font-size:1.35rem;}
header .sub{color:#bbb;font-size:.9rem;margin-top:3px;}
main{padding:14px;max-width:1120px;margin:0 auto;display:grid;gap:14px;}
.card{background:#151515;border:1px solid #2f2f2f;border-radius:10px;padding:14px;min-width:0;}
.top-grid{display:grid;grid-template-columns:minmax(0,1fr) minmax(0,1fr);gap:14px;align-items:start;}
@media(max-width:820px){.top-grid{grid-template-columns:1fr;}}
.section-title{display:flex;justify-content:space-between;align-items:baseline;gap:8px;margin-bottom:10px;}
.section-title strong{font-size:1rem;}
.small,.muted{color:#b8b8b8;font-size:.9rem;}
.actions{display:flex;flex-wrap:wrap;gap:8px;align-items:center;margin-top:10px;}
button,a.button{border:none;border-radius:8px;padding:9px 13px;font:inherit;cursor:pointer;display:inline-block;text-decoration:none;}
button{background:#2d7dff;color:#fff;}
button.secondary,a.button{background:#2a2a2a;color:#fff;}
button.danger{background:#b83b3b;color:#fff;}
button:disabled{opacity:.55;cursor:wait;}
input,select,textarea{width:100%;background:#0d0d0d;color:#eee;border:1px solid #444;border-radius:8px;padding:9px;font:inherit;}
textarea{min-height:84px;resize:vertical;}
label{display:block;font-weight:600;margin-bottom:5px;font-size:.92rem;}
.field{margin-top:10px;}
.preview-box{margin-top:10px;border:1px solid #2b2b2b;border-radius:8px;background:#0a0a0a;min-height:130px;display:flex;align-items:center;justify-content:center;overflow:hidden;}
.preview-box img{display:block;max-width:100%;max-height:210px;object-fit:contain;}
.preview-empty{padding:24px 12px;color:#aaa;font-size:.9rem;}
.meta{margin-top:8px;color:#bbb;font-size:.88rem;word-break:break-word;}
.status{min-height:1.2em;margin-top:8px;color:#9fd3ff;font-size:.9rem;}
.status.error{color:#ff8a8a;}
.prompt-editor,.custom-panel{margin-top:12px;border-top:1px solid #2b2b2b;padding-top:12px;}
details summary{cursor:pointer;font-weight:600;color:#ddd;}
.output{white-space:pre-wrap;background:#0b0b0b;border:1px solid #2b2b2b;border-radius:8px;padding:12px;min-height:120px;line-height:1.45;margin:10px 0 0;overflow-wrap:anywhere;}
#requestBox{min-height:96px;}
.link-button{background:#2a2a2a;color:#fff;border-radius:8px;padding:9px 13px;display:inline-block;}
input[type=checkbox]{width:auto;}
.badge{display:inline-block;background:#1d2b22;border:1px solid #34533f;border-radius:999px;padding:6px 10px;font-size:.85rem;color:#cfe8d6;white-space:nowrap;}
</style></head>
<body>
<header>
  <div><h1>Online Listings</h1><div class="sub">Upload an item image and let DaliCam write a ready-to-post listing with your selected AI provider and model. DeepSeek can be enabled below for listings only.</div></div>
  <div class="actions" style="margin-top:0"><span id="dailyUploadCounter" class="badge">Today: 0 uploads</span><a class="button" href="/">Back to DaliCam Home</a><a class="button" href="/games">Games</a><a class="button" href="/autobot">AutoBot</a></div>
</header>
<main>
  <div class="top-grid">
    <section class="card">
      <div class="section-title"><strong>1. Upload item image</strong><span id="providerNote" class="small"></span></div>
      <input id="listingFile" type="file" accept="image/png,image/jpeg">
      <div class="actions">
        <button id="uploadBtn" type="button">Upload Image</button>
        <button id="clearImageBtn" class="secondary" type="button">Clear Image</button>
      </div>
      <div class="preview-box">
        <img id="previewImage" alt="Uploaded item image" hidden>
        <div id="previewEmpty" class="preview-empty">No image uploaded yet.</div>
      </div>
      <div id="imageMeta" class="meta">Upload an image to begin.</div>
      <div id="uploadStatus" class="status"></div>
    </section>

    <section class="card">
      <div class="section-title"><strong>2. Listing style</strong><span class="small">Reusable personalities</span></div>
      <label for="personalitySelect">Saved listing styles</label>
      <select id="personalitySelect"></select>
      <div class="actions">
        <button id="editPersonalityBtn" class="secondary" type="button">Edit Selected</button>
        <button id="newPersonalityBtn" class="secondary" type="button">New Style</button>
        <button id="savePersonalityBtn" type="button">Save Style</button>
        <button id="deletePersonalityBtn" class="danger" type="button">Delete</button>
      </div>
      <div id="personalityStatus" class="status"></div>
      <div id="personalityEditor" class="prompt-editor" hidden>
        <label for="personalityName">Style name</label>
        <input id="personalityName" type="text" placeholder="e.g. Online Listing - Standard" autocomplete="off">
        <div class="field">
          <label for="personalityPrompt">Prompt text</label>
          <textarea id="personalityPrompt" rows="9" placeholder="Write the listing style prompt here."></textarea>
        </div>
        <div class="actions">
          <button id="closePersonalityEditorBtn" class="secondary" type="button">Done</button>
        </div>
      </div>

      <details class="custom-panel">
        <summary>Custom listing instructions</summary>
        <div class="small" style="margin-top:8px">Optional extra rules appended to every listing request.</div>
        <textarea id="customInstructions" class="field" rows="5" placeholder="Example: never invent years or prices; if the year is not visible, say 'Year: not visible'."></textarea>
        <div class="actions">
          <button id="saveInstructionsBtn" class="secondary" type="button">Save Instructions</button>
          <button id="clearInstructionsBtn" class="secondary" type="button">Clear</button>
          <button id="loadInstructionsTemplateBtn" class="secondary" type="button">Load Starter Template</button>
        </div>
        <div id="instructionsStatus" class="status"></div>
      </details>

      <details id="deepseekListingPanel" class="custom-panel">
        <summary>DeepSeek listing mode <span id="listingDeepseekKeyState" class="small"></span></summary>
        <div class="small" style="margin-top:8px">Override the main provider for Online Listings only. Uses your DeepSeek API key and chat model; configure them on the Chatbot page.</div>
        <label style="display:flex;align-items:center;gap:8px;margin-top:10px;font-weight:600"><input id="listingDeepseekEnabled" type="checkbox"> Enable DeepSeek for Online Listings</label>
        <div class="field"><label for="listingDeepseekThinking">Reasoning</label>
          <select id="listingDeepseekThinking">
            <option value="off">Off (fast)</option>
            <option value="low">Low</option>
            <option value="high">High</option>
            <option value="max">Max</option>
          </select>
        </div>
        <div class="actions">
          <button id="saveListingDeepseekBtn" type="button">Save Settings</button>
          <span id="listingDeepseekStatus" class="status"></span>
        </div>
      </details>
    </section>
  </div>

  <section class="card">
    <div class="section-title"><strong>3. Request</strong><span class="small">Always generates a listing</span></div>
    <label for="requestBox">Tell me what you want</label>
    <textarea id="requestBox" rows="3" placeholder="Example listing request: write a first-person listing for this engraved coin and keep the shipping copy natural."></textarea>
    <div class="actions">
      <button id="runRequestBtn" type="button">Run Request</button>
      <button id="clearRequestBtn" class="secondary" type="button">Clear</button>
    </div>
    <div id="requestStatus" class="status">Ready.</div>
  </section>

  <section class="card">
    <div class="section-title"><strong>4. Listing output</strong><span class="small">Copy-ready draft</span></div>
    <div class="actions" style="margin-top:0">
      <button id="copyBtn" class="secondary" type="button">Copy Listing</button>
      <button id="downloadBtn" class="secondary" type="button">Download Draft</button>
    </div>
    <pre id="listingOutput" class="output">Upload an image and run a request to see your listing here.</pre>
    <div id="outputStatus" class="status">Ready.</div>
  </section>
</main>
<script>
const CUSTOM_INSTRUCTIONS_TEMPLATE = `You are writing an eBay listing in first person, as if I am the hand engraver or seller.

Voice:
- Write in first person.
- If the item is a hand-engraved coin, speak as the engraver: use phrases like "I engraved", "I added", and "I wanted to".
- If it is not clearly hand-engraved, keep the first-person seller voice but do not claim engraving.
- Keep the tone warm, confident, and lightly lively.
- Light, relatable emojis like 🙂 ✨ or 🔥 are okay when they fit naturally, but do not overuse them.

Coin-safe rules:
- Do not invent the year, price, mint mark, denomination, weight, grade, authenticity, or country.
- Do not assume it is a nickel.
- If the year is not visible or not supplied, write "Year: not visible".
- If a price is not supplied, do not make one up.
- If a detail is uncertain, say "appears to be" or leave it out.
- If the coin type is unclear, say coin / coin-like item instead of guessing.
- Use the seller notes as supporting context, not a replacement for the image.

Shipping / notes should sound natural and concise.
- All orders include free shipping.
- I usually ship in a regular envelope.
- Auctions under $20 go out with eBay Standard Delivery for letters.
- Auctions over $20 are sent in a stamped letter with Lettertrack Pro for tracking.
- Orders with more than 6 coins ship USPS First Class Ground.
- Lettertrack Pro tracking numbers do not open on eBay.

Supported items:
- buffalo nickels
- Indian head pennies
- Lincoln pennies
- Liberty V nickels
- Jefferson nickels
- Ike dollars
- foreign coins

Structure:
- Keep the output copy-ready for eBay.
- Use clear headings and short sections.
- Include only facts that are visible or supplied.
- If the item is a hand-engraved coin, keep the writing in the engraver's voice.
- If it is a normal coin, keep the writing first-person but factual.

Goal:
- Help me create a listing that is accurate, flexible, and easy to edit later.`;

const REQUEST_STORAGE_KEY = 'dalicam-listings-request';
let state = null;
let editingExisting = true;
let editingId = '';
let busy = false;
const $ = (id) => document.getElementById(id);

function setStatus(id, message, isError = false) {
  const el = $(id);
  if (!el) return;
  el.textContent = message || '';
  el.classList.toggle('error', isError);
}

function getSelectedPersonality() {
  if (!state || !Array.isArray(state.personalities)) return null;
  return state.personalities.find(p => p.id === (state.selectedPersonalityId || '')) || state.personalities[0] || null;
}

function renderPersonalities() {
  const select = $('personalitySelect');
  if (!select || !state) return;
  select.innerHTML = '';
  const list = Array.isArray(state.personalities) ? state.personalities : [];
  if (!list.length) {
    const opt = document.createElement('option');
    opt.value = '';
    opt.textContent = 'No personalities yet';
    select.appendChild(opt);
    select.disabled = true;
  } else {
    select.disabled = false;
    for (const p of list) {
      const opt = document.createElement('option');
      opt.value = p.id;
      opt.textContent = p.name;
      select.appendChild(opt);
    }
    select.value = state.selectedPersonalityId || list[0].id;
  }
  const del = $('deletePersonalityBtn');
  if (del) del.disabled = list.length <= 1;
}

function renderPersonalityEditor(p, isNew = false) {
  editingExisting = !isNew;
  editingId = isNew ? '' : (p?.id || '');
  $('personalityName').value = p?.name || '';
  $('personalityPrompt').value = p?.prompt || '';
  $('personalityEditor').hidden = false;
  $('personalityName').focus();
}

function applyState(next) {
  state = next || {};
  const pn = $('providerNote');
  if (pn) pn.textContent = state.provider ? ('Using ' + state.provider + ' • ' + (state.model || 'model from settings')) : '';
  const counter = $('dailyUploadCounter');
  if (counter) {
    const count = Number(state.uploadsToday || 0);
    counter.textContent = 'Today: ' + count + ' upload' + (count === 1 ? '' : 's');
  }
  const dsEnabled = $('listingDeepseekEnabled');
  if (dsEnabled) dsEnabled.checked = !!state.deepseekEnabled;
  const dsThinking = $('listingDeepseekThinking');
  if (dsThinking) dsThinking.value = state.deepseekThinking || 'off';
  const dsKeyState = $('listingDeepseekKeyState');
  if (dsKeyState) dsKeyState.textContent = state.deepseekKeyConfigured ? 'key ready' : 'key missing';
  const wasEditingInstructions = document.activeElement === $('customInstructions');
  const custom = $('customInstructions');
  if (custom && !wasEditingInstructions) {
    custom.value = state.customInstructions || '';
  }
  renderPersonalities();
  const img = $('previewImage');
  const empty = $('previewEmpty');
  const meta = $('imageMeta');
  if (state.activeImage && state.activeImage.imageUrl) {
    img.src = state.activeImage.imageUrl;
    img.hidden = false;
    if (empty) empty.hidden = true;
    if (meta) meta.textContent = (state.activeImage.originalFilename || 'Uploaded image') + (state.activeImage.createdAt ? ' • ' + state.activeImage.createdAt : '');
  } else {
    img.hidden = true;
    img.removeAttribute('src');
    if (empty) empty.hidden = false;
    if (meta) meta.textContent = 'Upload an image to begin.';
  }
  if (state.draft && state.draft.text) {
    $('listingOutput').textContent = state.draft.text;
    setStatus('outputStatus', state.draft.createdAt ? ('Draft ready from ' + state.draft.createdAt + '.') : 'Draft ready.');
  } else {
    $('listingOutput').textContent = 'Upload an image and run a request to see your listing here.';
    setStatus('outputStatus', 'Ready.');
  }
}

async function api(url, options) {
  const response = await fetch(url, options);
  let payload = {};
  try { payload = await response.json(); } catch (_error) {}
  if (!response.ok || payload.ok === false) {
    throw new Error(payload.error || ('Request failed (' + response.status + ').'));
  }
  return payload;
}

async function loadState() {
  try {
    const payload = await api('/api/listings/state', { cache: 'no-store' });
    applyState(payload);
  } catch (error) {
    setStatus('personalityStatus', error instanceof Error ? error.message : 'Failed to load listings state.', true);
  }
}

async function postForm(url, fields) {
  const body = new URLSearchParams();
  for (const [key, value] of Object.entries(fields)) body.set(key, value == null ? '' : String(value));
  return api(url, { method: 'POST', headers: { 'Content-Type': 'application/x-www-form-urlencoded' }, body });
}

async function uploadFile(file) {
  if (!file) { setStatus('uploadStatus', 'Choose an image first.', true); return; }
  setStatus('uploadStatus', 'Uploading ' + file.name + '…');
  try {
    const payload = await api('/api/listings/upload', {
      method: 'POST',
      headers: { 'Content-Type': file.type || 'application/octet-stream', 'X-Filename': file.name || 'upload' },
      body: file,
    });
    applyState(payload);
    setStatus('uploadStatus', 'Uploaded ' + file.name + '.');
  } catch (error) {
    setStatus('uploadStatus', error instanceof Error ? error.message : 'Upload failed.', true);
  }
}

async function runRequest() {
  if (busy) return;
  if (!state || !state.activeImage) { setStatus('requestStatus', 'Upload an item image first.', true); return; }
  const personality = getSelectedPersonality();
  if (!personality) { setStatus('requestStatus', 'Select or create a listing style first.', true); return; }
  const requestText = $('requestBox').value.trim();
  localStorage.setItem(REQUEST_STORAGE_KEY, requestText);
  busy = true;
  $('runRequestBtn').disabled = true;
  $('runRequestBtn').textContent = 'Working…';
  setStatus('requestStatus', 'Generating listing with ' + (state.provider || 'AI') + '…');
  setStatus('outputStatus', 'Working…');
  try {
    const payload = await postForm('/api/listings/generate', {
      seller_notes: requestText,
      personality_id: personality.id,
      custom_instructions: $('customInstructions').value || '',
    });
    applyState(payload);
    setStatus('requestStatus', 'Listing generated.');
    setStatus('outputStatus', 'Listing generated.');
  } catch (error) {
    const message = error instanceof Error ? error.message : 'Listing generation failed.';
    setStatus('requestStatus', message, true);
    setStatus('outputStatus', message, true);
  } finally {
    busy = false;
    $('runRequestBtn').disabled = false;
    $('runRequestBtn').textContent = 'Run Request';
  }
}

async function copyListing() {
  const text = ($('listingOutput').textContent || '').trim();
  if (!text) { setStatus('outputStatus', 'Nothing to copy yet.', true); return; }
  try {
    if (navigator.clipboard?.writeText) await navigator.clipboard.writeText(text);
    else {
      const t = document.createElement('textarea');
      t.value = text; t.style.position = 'fixed'; t.style.left = '-9999px';
      document.body.appendChild(t); t.select(); document.execCommand('copy'); t.remove();
    }
    setStatus('outputStatus', 'Listing copied to clipboard.');
  } catch (_error) { setStatus('outputStatus', 'Copy failed. Select the text manually.', true); }
}

function downloadListing() {
  const text = ($('listingOutput').textContent || '').trim();
  if (!text) { setStatus('outputStatus', 'Nothing to download yet.', true); return; }
  const blob = new Blob([text], { type: 'text/plain;charset=utf-8' });
  const url = URL.createObjectURL(blob);
  const a = document.createElement('a');
  a.href = url; a.download = 'online-listing-' + Date.now() + '.md';
  document.body.appendChild(a); a.click(); a.remove();
  URL.revokeObjectURL(url);
  setStatus('outputStatus', 'Listing downloaded.');
}

$('uploadBtn')?.addEventListener('click', () => $('listingFile').click());
$('listingFile')?.addEventListener('change', () => {
  const file = $('listingFile').files?.[0];
  if (!file) return;
  uploadFile(file).finally(() => { $('listingFile').value = ''; });
});
$('clearImageBtn')?.addEventListener('click', async () => {
  try { applyState(await postForm('/api/listings/active-image', { action: 'clear' })); setStatus('uploadStatus', 'Active image cleared.'); }
  catch (error) { setStatus('uploadStatus', error instanceof Error ? error.message : 'Failed to clear image.', true); }
});
$('personalitySelect')?.addEventListener('change', async () => {
  const id = $('personalitySelect').value;
  if (!id) return;
  try { applyState(await postForm('/api/listings/personalities', { action: 'select', id })); setStatus('personalityStatus', 'Listing style selected.'); }
  catch (error) { setStatus('personalityStatus', error instanceof Error ? error.message : 'Failed to select listing style.', true); }
});
$('editPersonalityBtn')?.addEventListener('click', () => {
  const p = getSelectedPersonality();
  if (p) renderPersonalityEditor(p, false);
});
$('newPersonalityBtn')?.addEventListener('click', () => {
  const p = getSelectedPersonality();
  renderPersonalityEditor({ name: (p?.name || 'Online Listing') + ' Copy', prompt: p?.prompt || '' }, true);
});
$('closePersonalityEditorBtn')?.addEventListener('click', () => { $('personalityEditor').hidden = true; });
$('savePersonalityBtn')?.addEventListener('click', async () => {
  const name = $('personalityName').value.trim();
  const prompt = $('personalityPrompt').value.trim();
  if (!name || !prompt) { setStatus('personalityStatus', 'Persona name and prompt are required.', true); return; }
  setStatus('personalityStatus', 'Saving listing style…');
  try {
    const payload = await postForm('/api/listings/personalities', editingExisting ? { action: 'update', id: editingId, name, prompt } : { action: 'create', name, prompt });
    applyState(payload);
    $('personalityEditor').hidden = true;
    setStatus('personalityStatus', 'Saved “' + name + '”.');
  } catch (error) { setStatus('personalityStatus', error instanceof Error ? error.message : 'Failed to save listing style.', true); }
});
$('deletePersonalityBtn')?.addEventListener('click', async () => {
  const p = getSelectedPersonality();
  if (!p) return;
  if (state.personalities.length <= 1) { setStatus('personalityStatus', 'Keep at least one listing style.', true); return; }
  if (!confirm('Delete listing style “' + p.name + '”?')) return;
  try {
    const payload = await postForm('/api/listings/personalities', { action: 'delete', id: p.id });
    applyState(payload);
    $('personalityEditor').hidden = true;
    setStatus('personalityStatus', 'Deleted “' + p.name + '”.');
  } catch (error) { setStatus('personalityStatus', error instanceof Error ? error.message : 'Failed to delete listing style.', true); }
});
$('saveInstructionsBtn')?.addEventListener('click', async () => {
  try { applyState(await postForm('/api/listings/custom-instructions', { instructions: $('customInstructions').value || '' })); setStatus('instructionsStatus', 'Custom instructions saved.'); }
  catch (error) { setStatus('instructionsStatus', error instanceof Error ? error.message : 'Failed to save instructions.', true); }
});
$('clearInstructionsBtn')?.addEventListener('click', () => {
  $('customInstructions').value = '';
  setStatus('instructionsStatus', 'Cleared locally. Click Save Instructions to persist.');
});
$('loadInstructionsTemplateBtn')?.addEventListener('click', () => {
  $('customInstructions').value = CUSTOM_INSTRUCTIONS_TEMPLATE;
  setStatus('instructionsStatus', 'Starter template loaded. Edit it, then save when ready.');
});
$('saveListingDeepseekBtn')?.addEventListener('click', async () => {
  setStatus('listingDeepseekStatus', 'Saving DeepSeek settings…');
  try {
    const payload = await postForm('/api/listings/deepseek-settings', {
      enabled: $('listingDeepseekEnabled').checked ? 'yes' : 'no',
      reasoning: $('listingDeepseekThinking').value || 'off',
    });
    applyState(payload);
    setStatus('listingDeepseekStatus', 'DeepSeek listing settings saved.');
  } catch (error) {
    setStatus('listingDeepseekStatus', error instanceof Error ? error.message : 'Failed to save DeepSeek settings.', true);
  }
});
$('runRequestBtn')?.addEventListener('click', runRequest);
$('clearRequestBtn')?.addEventListener('click', () => {
  $('requestBox').value = '';
  localStorage.removeItem(REQUEST_STORAGE_KEY);
  setStatus('requestStatus', 'Request cleared.');
});
$('requestBox')?.addEventListener('input', () => {
  localStorage.setItem(REQUEST_STORAGE_KEY, $('requestBox').value || '');
});
$('copyBtn')?.addEventListener('click', copyListing);
$('downloadBtn')?.addEventListener('click', downloadListing);
window.addEventListener('load', async () => {
  const savedRequest = localStorage.getItem(REQUEST_STORAGE_KEY) || '';
  if (savedRequest) $('requestBox').value = savedRequest;
  await loadState();
  if (state?.draft?.sellerNotes && !$('requestBox').value) $('requestBox').value = state.draft.sellerNotes;
});
</script>
</body></html>)HTML";
}

std::string ImageViewerServer::build_videos_state_json() const {
    refresh_video_jobs();
    const auto settings = load_settings_snapshot();
    const auto provider = app::Settings::provider_from_setting(settings.generation_provider);
    const auto provider_value = std::string(app::provider_to_string(provider));
    const auto provider_name = std::string(app::provider_label(provider));
    const bool provider_supported = provider != app::GenerationProvider::OpenAI;
    const auto& api_key = provider == app::GenerationProvider::OpenAI
                              ? settings.openai_api_key
                              : (provider == app::GenerationProvider::Meta
                                     ? settings.meta_api_key
                                     : settings.gemini_api_key);

    std::string model;
    double price_per_second = 0.0;
    int min_duration = 4;
    int max_duration = 30;
    std::string retention_note;
    std::vector<std::string> ratios;
    std::vector<std::string> resolutions;
    if (provider == app::GenerationProvider::Gemini) {
        model = std::string(app::kGeminiVideoModel);
        price_per_second = app::kGeminiVideoPricePerSecond;
        min_duration = 3;
        max_duration = 15;
        ratios = {"16:9", "9:16"};
        resolutions = {"360p", "720p", "1080p", "4k"};
        retention_note = "Gemini Omni supports 3-15 second clips at 360p, 720p, 1080p, or 4K. "
                         "DaliCam downloads completed clips locally.";
    }
    else if (provider == app::GenerationProvider::Meta) {
        model = std::string(app::kMetaVideoModel);
        price_per_second = app::kMetaVideoPricePerSecond;
        ratios = {"16:9", "9:16", "4:3", "3:4", "1:1", "21:9"};
        retention_note = "Meta retains remote video jobs for 30 days; "
                         "DaliCam downloads completed clips locally.";
    }
    else {
        ratios = {"16:9"};
        retention_note = "Video generation is not available for OpenAI. "
                         "Select Meta or Gemini in DaliCam settings.";
    }

    std::string jobs_error;
    auto jobs = platform::videos::load_jobs(videos_dir_, jobs_error);
    std::sort(jobs.begin(), jobs.end(), [](const auto& a, const auto& b) {
        return a.created_at > b.created_at;
    });
    const auto videos = list_videos();

    std::vector<LatestImage> references;
    for (const auto source : {Source::Camera, Source::Generated, Source::Uploads}) {
        for (const auto& image : list_images(source)) {
            references.push_back(LatestImage{source, image});
        }
    }
    std::sort(references.begin(), references.end(), [](const LatestImage& a, const LatestImage& b) {
        return a.image.modified_at > b.image.modified_at;
    });

    std::ostringstream out;
    out << "{\"ok\":true"
        << ",\"provider\":\"" << json_escape(provider_name) << "\""
        << ",\"providerId\":\"" << json_escape(provider_value) << "\""
        << ",\"providerSupported\":" << (provider_supported ? "true" : "false")
        << ",\"apiKeyConfigured\":" << (api_key.empty() ? "false" : "true")
        << ",\"model\":\"" << json_escape(model) << "\""
        << ",\"pricePerSecond\":" << price_per_second
        << ",\"durationMin\":" << min_duration
        << ",\"durationMax\":" << max_duration
        << ",\"retentionNote\":\"" << json_escape(retention_note) << "\""
        << ",\"ratios\":[";
    for (std::size_t index = 0; index < ratios.size(); ++index) {
        if (index > 0) {
            out << ',';
        }
        out << '\"' << json_escape(ratios[index]) << '\"';
    }
    out << "],\"resolutions\":[";
    for (std::size_t index = 0; index < resolutions.size(); ++index) {
        if (index > 0) {
            out << ',';
        }
        out << '\"' << json_escape(resolutions[index]) << '\"';
    }
    out << "],\"prices\":{";
    if (provider == app::GenerationProvider::Gemini) {
        out << "\"360p\":" << app::kGeminiVideoPricePerSecond360p
            << ",\"720p\":" << app::kGeminiVideoPricePerSecond
            << ",\"1080p\":" << app::kGeminiVideoPricePerSecond1080p
            << ",\"4k\":" << app::kGeminiVideoPricePerSecond4k;
    }
    out << "},\"referenceImages\":[";
    for (std::size_t index = 0; index < references.size(); ++index) {
        if (index > 0) {
            out << ',';
        }
        const auto& reference = references[index];
        out << "{\"source\":\"" << json_escape(source_key(reference.source))
            << "\",\"filename\":\"" << json_escape(reference.image.filename)
            << "\",\"label\":\""
            << json_escape(source_label(reference.source) + " • " + reference.image.filename)
            << "\"}";
    }
    out << "],\"jobs\":[";
    for (std::size_t index = 0; index < jobs.size(); ++index) {
        if (index > 0) {
            out << ',';
        }
        const auto& job = jobs[index];
        std::error_code file_error;
        const bool local_ready = !job.local_file.empty() &&
                                 std::filesystem::is_regular_file(videos_dir_ / job.local_file, file_error) &&
                                 !file_error;
        std::string status = job.status.empty() ? "queued" : job.status;
        if (local_ready && status == "completed") {
            status = "ready";
        }
        const std::string video_url = local_ready
                                          ? "/video-gallery/raw/" + url_encode(job.local_file)
                                          : std::string();
        const std::string download_url = local_ready
                                             ? "/video-gallery/download/" + url_encode(job.local_file)
                                             : std::string();
        out << "{\"id\":\"" << json_escape(job.id) << "\""
            << ",\"provider\":\"" << json_escape(job.provider.empty() ? std::string("meta") : job.provider) << "\""
            << ",\"status\":\"" << json_escape(status) << "\""
            << ",\"progress\":" << job.progress
            << ",\"prompt\":\"" << json_escape(job.prompt) << "\""
            << ",\"duration\":" << job.duration
            << ",\"ratio\":\"" << json_escape(job.ratio) << "\""
            << ",\"resolution\":\"" << json_escape(job.resolution) << "\""
            << ",\"createdAt\":\"" << json_escape(job.created_at) << "\""
            << ",\"updatedAt\":\"" << json_escape(job.updated_at) << "\""
            << ",\"error\":\"" << json_escape(job.error) << "\""
            << ",\"localFile\":\"" << json_escape(job.local_file) << "\""
            << ",\"videoUrl\":\"" << json_escape(video_url) << "\""
            << ",\"downloadUrl\":\"" << json_escape(download_url) << "\"}";
    }
    out << "],\"videos\":[";
    for (std::size_t index = 0; index < videos.size(); ++index) {
        if (index > 0) {
            out << ',';
        }
        const auto& video = videos[index];
        const platform::videos::Job* matched_job = nullptr;
        for (const auto& job : jobs) {
            if (job.local_file == video.filename) {
                matched_job = &job;
                break;
            }
        }
        const std::string raw_url = "/video-gallery/raw/" + url_encode(video.filename);
        const std::string download_url = "/video-gallery/download/" + url_encode(video.filename);
        out << "{\"filename\":\"" << json_escape(video.filename) << "\""
            << ",\"url\":\"" << json_escape(raw_url) << "\""
            << ",\"downloadUrl\":\"" << json_escape(download_url) << "\""
            << ",\"sizeBytes\":" << video.size_bytes
            << ",\"modifiedLabel\":\"" << json_escape(format_time_label(video.modified_at)) << "\""
            << ",\"prompt\":\"" << json_escape(matched_job ? matched_job->prompt : std::string()) << "\""
            << ",\"duration\":" << (matched_job ? matched_job->duration : 0)
            << ",\"ratio\":\"" << json_escape(matched_job ? matched_job->ratio : std::string()) << "\""
            << ",\"provider\":\"" << json_escape(matched_job ? matched_job->provider : std::string()) << "\""
            << ",\"createdAt\":\""
            << json_escape(matched_job ? matched_job->created_at : std::string()) << "\"}";
    }
    out << "]}";
    return out.str();
}

std::string ImageViewerServer::build_video_gallery_page(std::optional<std::string> message) const {
    std::ostringstream html;
    html << R"HTML(<!doctype html>
<html lang="en"><head><meta charset="utf-8">
<meta name="viewport" content="width=device-width, initial-scale=1">
<title>Video Gallery - DaliCam</title>
<style>
:root{color-scheme:dark;}
*{box-sizing:border-box;}
body{margin:0;font-family:system-ui,-apple-system,BlinkMacSystemFont,Segoe UI,sans-serif;background:#101010;color:#eee;}
a{color:#9fd3ff;text-decoration:none;}
header{display:flex;flex-wrap:wrap;gap:12px;justify-content:space-between;align-items:center;padding:14px 18px;background:#181818;border-bottom:1px solid #333;}
header h1{margin:0;font-size:1.35rem;}
header .sub{color:#bbb;font-size:.9rem;margin-top:3px;}
.actions{display:flex;flex-wrap:wrap;gap:8px;align-items:center;}
button,a.button{border:none;border-radius:8px;padding:9px 13px;font:inherit;cursor:pointer;display:inline-block;text-decoration:none;}
button{background:#2d7dff;color:#fff;}
button.secondary,a.button{background:#2a2a2a;color:#fff;}
button.danger{background:#b83b3b;color:#fff;}
main{padding:14px;max-width:1120px;margin:0 auto;display:grid;gap:14px;}
.card{background:#151515;border:1px solid #2f2f2f;border-radius:10px;padding:14px;min-width:0;}
.grid{display:grid;grid-template-columns:repeat(auto-fill,minmax(280px,1fr));gap:14px;}
.video-card video{display:block;width:100%;max-height:280px;background:#000;border-radius:8px;}
.meta{color:#bbb;font-size:.88rem;margin-top:8px;white-space:pre-wrap;overflow-wrap:anywhere;}
.small{color:#b8b8b8;font-size:.9rem;}
.status{min-height:1.2em;color:#9fd3ff;}
.message{padding:12px 14px;border-radius:10px;border:1px solid transparent;background:#112414;border-color:#2f6d3a;}
.message.error{background:#2a1414;border-color:#7a3333;}
</style></head><body>
<header><div><h1>Video Gallery</h1><div class="sub">Saved AI-generated video clips stored on DaliCam.</div></div>
<div class="actions"><a class="button" href="/">Back to DaliCam Home</a><a class="button" href="/games">Games</a><a class="button" href="/videos">Video Editor</a></div></header>
<main>
)HTML";
    if (message) {
        html << *message;
    }
    html << R"HTML(<div id="status" class="status"></div>
<div id="gallery" class="grid"></div>
</main>
<script>
const gallery = document.getElementById('gallery');
const statusEl = document.getElementById('status');
function esc(value) { return String(value == null ? '' : value).replace(/[&<>"']/g, c => ({'&':'&amp;','<':'&lt;','>':'&gt;','"':'&quot;',"'":'&#39;'}[c])); }
async function loadVideos() {
  try {
    const response = await fetch('/api/videos/state', { cache: 'no-store' });
    const state = await response.json();
    if (!response.ok || !state.ok) throw new Error(state.error || 'Failed to load videos.');
    const videos = Array.isArray(state.videos) ? state.videos : [];
    const active = (state.jobs || []).filter(job => job.status !== 'ready' && job.status !== 'failed').length;
    statusEl.textContent = active > 0 ? (active + ' video job' + (active === 1 ? '' : 's') + ' still processing…') : '';
    if (!videos.length) {
      gallery.innerHTML = '<div class="card">No videos have been generated yet. Open the <a href="/videos">Video Editor</a> to create one.</div>';
      return;
    }
    gallery.innerHTML = videos.map(video => `
      <section class="card video-card">
        <video controls preload="metadata" src="${esc(video.url)}"></video>
        <div class="meta"><strong>${esc(video.filename)}</strong><br>${esc(video.modifiedLabel || '')}${video.sizeBytes ? ' • ' + Math.round(video.sizeBytes / 1024) + ' KB' : ''}</div>
        ${video.prompt ? `<div class="meta">${esc(video.prompt)}</div>` : ''}
        <div class="actions">
          <a class="button" href="${esc(video.downloadUrl)}">Download</a>
          <form method="post" action="/video-gallery/delete/${encodeURIComponent(video.filename)}" onsubmit="return confirm('Delete this video?');"><button class="danger" type="submit">Delete</button></form>
        </div>
      </section>`).join('');
  } catch (error) {
    statusEl.textContent = error instanceof Error ? error.message : 'Failed to load videos.';
  }
}
loadVideos();
setInterval(loadVideos, 5000);
</script>
</body></html>)HTML";
    return html.str();
}

std::string ImageViewerServer::build_videos_page() const {
    return R"HTML(<!doctype html>
<html lang="en"><head><meta charset="utf-8">
<meta name="viewport" content="width=device-width, initial-scale=1">
<title>Video Editor - DaliCam</title>
<style>
:root{color-scheme:dark;}
*{box-sizing:border-box;}
body{margin:0;font-family:system-ui,-apple-system,BlinkMacSystemFont,Segoe UI,sans-serif;background:#101010;color:#eee;}
a{color:#9fd3ff;text-decoration:none;}
header{display:flex;flex-wrap:wrap;gap:12px;justify-content:space-between;align-items:center;padding:14px 18px;background:#181818;border-bottom:1px solid #333;}
header h1{margin:0;font-size:1.35rem;}
header .sub{color:#bbb;font-size:.9rem;margin-top:3px;}
main{padding:14px;max-width:1120px;margin:0 auto;display:grid;gap:14px;}
.card{background:#151515;border:1px solid #2f2f2f;border-radius:10px;padding:14px;min-width:0;}
.actions{display:flex;flex-wrap:wrap;gap:8px;align-items:center;margin-top:10px;}
button,a.button{border:none;border-radius:8px;padding:9px 13px;font:inherit;cursor:pointer;display:inline-block;text-decoration:none;}
button{background:#2d7dff;color:#fff;}
button.secondary,a.button{background:#2a2a2a;color:#fff;}
button.danger{background:#b83b3b;color:#fff;}
button:disabled{opacity:.55;cursor:wait;}
input,select,textarea{width:100%;background:#0d0d0d;color:#eee;border:1px solid #444;border-radius:8px;padding:9px;font:inherit;}
textarea{min-height:100px;resize:vertical;}
label{display:block;font-weight:600;margin-bottom:5px;font-size:.92rem;}
.row{display:grid;grid-template-columns:repeat(2,minmax(0,1fr));gap:12px;margin-top:10px;}
@media(max-width:720px){.row{grid-template-columns:1fr;}}
.small,.muted{color:#b8b8b8;font-size:.9rem;}
.status{min-height:1.2em;color:#9fd3ff;margin-top:8px;}
.status.error{color:#ff8a8a;}
.cost{font-weight:700;font-size:1.05rem;color:#ffd479;}
.grid{display:grid;grid-template-columns:repeat(auto-fill,minmax(280px,1fr));gap:14px;}
.video-card video{display:block;width:100%;max-height:280px;background:#000;border-radius:8px;}
.job{border:1px solid #313131;border-radius:8px;padding:10px;margin-top:8px;background:#101010;}
.job-head{display:flex;flex-wrap:wrap;gap:8px;justify-content:space-between;align-items:baseline;}
.progress{height:7px;background:#242424;border-radius:999px;overflow:hidden;margin-top:8px;}
.progress > div{height:100%;background:#2d7dff;}
.meta{color:#bbb;font-size:.88rem;margin-top:8px;white-space:pre-wrap;overflow-wrap:anywhere;}
</style></head><body>
<header><div><h1>Video Editor</h1><div id="pageSub" class="sub">Create short videos with your selected AI provider.</div></div>
<div class="actions"><a class="button" href="/">Back to DaliCam Home</a><a class="button" href="/games">Games</a><a class="button" href="/video-gallery">Video Gallery</a></div></header>
<main>
<section class="card">
  <div class="section-title"><strong>Create video</strong><span id="providerNote" class="small"></span></div>
  <label for="videoPrompt">Prompt</label>
  <textarea id="videoPrompt" rows="4" placeholder="Describe the shot: who, where, what happens, and the camera."></textarea>
  <div class="row">
    <div>
      <label>Reference image (optional)</label>
      <div id="referenceValue" class="small">None (text only)</div>
      <input id="referenceSource" type="hidden" value="">
      <input id="referenceFilename" type="hidden" value="">
      <div class="actions" style="margin-top:6px">
        <a class="button" href="/generated">Generated gallery</a>
        <a class="button" href="/camera">Camera gallery</a>
        <a class="button" href="/uploads">Uploads gallery</a>
        <button id="clearReferenceBtn" type="button" class="secondary">Clear reference</button>
      </div>
      <div class="small" style="margin-top:6px">Open a gallery and choose <strong>Use for video editor</strong> on any image.</div>
    </div>
    <div><label for="durationSelect">Duration</label><select id="durationSelect"></select></div>
  </div>
  <div class="row">
    <div><label for="ratioSelect">Aspect ratio</label><select id="ratioSelect"></select></div>
    <div id="resolutionField"><label for="resolutionSelect">Resolution</label><select id="resolutionSelect"></select></div>
  </div>
  <div class="row">
    <div><label>Estimated cost</label><div id="costEstimate" class="cost"></div><div id="retentionNote" class="small"></div></div>
  </div>
  <div class="actions"><button id="generateBtn" type="submit">Generate Video</button><span id="generateStatus" class="status"></span></div>
</section>
<section class="card">
  <div class="section-title"><strong>Video jobs</strong><span class="small">Stored locally and updated automatically</span></div>
  <div id="jobs"></div>
</section>
<section class="card">
  <div class="section-title"><strong>Saved videos</strong><span class="small">Play, download, or delete</span></div>
  <div id="gallery" class="grid"></div>
</section>
</main>
<script>
const $ = id => document.getElementById(id);
let state = { provider: '', model: '', providerSupported: true, apiKeyConfigured: false, pricePerSecond: 0.07, prices: {}, durationMin: 4, durationMax: 30, ratios: ['16:9'], resolutions: [], retentionNote: '', referenceImages: [], jobs: [], videos: [] };
let busy = false;
let selectedVideoReference = { source: '', filename: '' };
try {
  const params = new URLSearchParams(window.location.search || '');
  const querySource = params.get('reference_source') || '';
  const queryFilename = params.get('reference_filename') || '';
  if (querySource && queryFilename) {
    selectedVideoReference = { source: querySource, filename: queryFilename };
    try { sessionStorage.setItem('dalicam-video-reference', JSON.stringify(selectedVideoReference)); } catch (_) {}
    try { history.replaceState(null, '', window.location.pathname); } catch (_) {}
  } else {
    const raw = sessionStorage.getItem('dalicam-video-reference');
    if (raw) {
      const saved = JSON.parse(raw);
      if (saved && typeof saved.source === 'string' && typeof saved.filename === 'string') {
        selectedVideoReference = { source: saved.source, filename: saved.filename };
      }
    }
  }
} catch (_) {}
function esc(value) { return String(value == null ? '' : value).replace(/[&<>"']/g, c => ({'&':'&amp;','<':'&lt;','>':'&gt;','"':'&quot;',"'":'&#39;'}[c])); }
function setStatus(message, isError) { const el = $('generateStatus'); if (!el) return; el.textContent = message || ''; el.classList.toggle('error', !!isError); }
function formatPrice(value) { return Number(value || 0).toFixed(3).replace(/0+$/, '').replace(/\.$/, ''); }
function currentResolution() {
  const field = $('resolutionField');
  const select = $('resolutionSelect');
  if (!field || !select || field.hidden || field.style.display === 'none') return '';
  return select.value || '';
}
function unitPrice() {
  const resolution = currentResolution();
  if (resolution && state.prices && Number.isFinite(Number(state.prices[resolution]))) return Number(state.prices[resolution]);
  return Number(state.pricePerSecond || 0);
}
function updateCost() {
  const duration = Number($('durationSelect').value || state.durationMin || 4);
  const price = unitPrice();
  const cost = duration * price;
  $('costEstimate').textContent = '$' + cost.toFixed(2) + ' (' + duration + 's × $' + formatPrice(price) + '/s)';
}
function selectedReference() {
  return selectedVideoReference;
}
function saveSelectedReference() {
  try { sessionStorage.setItem('dalicam-video-reference', JSON.stringify(selectedVideoReference)); } catch (_) {}
}
function renderReference() {
  const valueEl = $('referenceValue');
  const sourceEl = $('referenceSource');
  const filenameEl = $('referenceFilename');
  const clearBtn = $('clearReferenceBtn');
  const items = Array.isArray(state.referenceImages) ? state.referenceImages : [];
  if (selectedVideoReference.source && selectedVideoReference.filename) {
    const item = items.find(entry => entry.source === selectedVideoReference.source && entry.filename === selectedVideoReference.filename);
    if (!item) {
      selectedVideoReference = { source: '', filename: '' };
      saveSelectedReference();
    } else {
      if (valueEl) valueEl.textContent = item.label || (item.source + ' • ' + item.filename);
      if (sourceEl) sourceEl.value = item.source;
      if (filenameEl) filenameEl.value = item.filename;
      if (clearBtn) clearBtn.disabled = false;
      return;
    }
  }
  if (valueEl) valueEl.textContent = 'None (text only)';
  if (sourceEl) sourceEl.value = '';
  if (filenameEl) filenameEl.value = '';
  if (clearBtn) clearBtn.disabled = true;
}
function populateDurations() {
  const select = $('durationSelect');
  const min = Number(state.durationMin || 4);
  const max = Number(state.durationMax || 30);
  const previous = Number(select.value || 0);
  select.innerHTML = '';
  for (let seconds = min; seconds <= max; ++seconds) {
    const option = document.createElement('option');
    option.value = String(seconds); option.textContent = seconds + ' seconds';
    select.appendChild(option);
  }
  select.value = (previous >= min && previous <= max) ? String(previous) : String(min);
}
function populateRatios() {
  const select = $('ratioSelect');
  const labels = {'16:9':'16:9 (1280×720)','9:16':'9:16 (720×1280)','4:3':'4:3 (960×720)','3:4':'3:4 (720×960)','1:1':'1:1 (720×720)','21:9':'21:9 (1680×720)'};
  const ratios = (Array.isArray(state.ratios) && state.ratios.length) ? state.ratios : ['16:9'];
  const previous = select.value;
  select.innerHTML = '';
  for (const ratio of ratios) {
    const option = document.createElement('option');
    option.value = ratio; option.textContent = labels[ratio] || ratio;
    select.appendChild(option);
  }
  if ([...select.options].some(option => option.value === previous)) select.value = previous;
}
function populateResolutions() {
  const select = $('resolutionSelect');
  const field = $('resolutionField');
  const resolutions = Array.isArray(state.resolutions) ? state.resolutions : [];
  if (!resolutions.length) {
    field.hidden = true;
    field.style.display = 'none';
    select.innerHTML = '';
    return;
  }
  field.hidden = false;
  field.style.display = '';
  const previous = select.value;
  select.innerHTML = '';
  for (const resolution of resolutions) {
    const option = document.createElement('option');
    option.value = resolution;
    option.textContent = resolution === '4k' ? '4K' : resolution;
    select.appendChild(option);
  }
  if ([...select.options].some(option => option.value === previous)) select.value = previous;
  else select.value = resolutions.includes('720p') ? '720p' : resolutions[0];
}
function renderJobs() {
  const jobs = state.jobs || [];
  const container = $('jobs');
  if (!jobs.length) { container.innerHTML = '<div class="small">No video jobs yet.</div>'; return; }
  const statusLabel = status => ({queued:'Queued', in_progress:'Rendering', ready:'Ready', completed:'Download pending', failed:'Failed'}[status] || status);
  container.innerHTML = jobs.map(job => {
    const progress = Math.max(0, Math.min(100, Number(job.progress || 0)));
    const actions = [];
    if (job.localFile && job.downloadUrl) actions.push(`<a class="button" href="${esc(job.downloadUrl)}">Download</a>`);
    const error = job.error ? `<div class="meta" style="color:#ff9a9a">${esc(job.error)}</div>` : '';
    const resolution = job.resolution ? ' • ' + esc(job.resolution) : '';
    return `<div class="job"><div class="job-head"><strong>${esc(statusLabel(job.status))}</strong><span class="small">${esc(job.duration)}s • ${esc(job.ratio)}${resolution}${job.provider ? ' • ' + esc(job.provider) : ''} • ${esc(job.createdAt || '')}</span></div><div class="meta">${esc(job.prompt)}</div><div class="progress"><div style="width:${progress}%"></div></div>${error}<div class="actions">${actions.join('')}</div></div>`;
  }).join('');
}
function renderGallery() {
  const videos = state.videos || [];
  const gallery = $('gallery');
  if (!videos.length) { gallery.innerHTML = '<div class="small">No saved videos yet.</div>'; return; }
  gallery.innerHTML = videos.map(video => `<section class="card video-card"><video controls preload="metadata" src="${esc(video.url)}"></video><div class="meta"><strong>${esc(video.filename)}</strong><br>${esc(video.modifiedLabel || '')}${video.sizeBytes ? ' • ' + Math.round(video.sizeBytes / 1024) + ' KB' : ''}</div>${video.prompt ? `<div class="meta">${esc(video.prompt)}</div>` : ''}<div class="actions"><a class="button" href="${esc(video.downloadUrl)}">Download</a><form method="post" action="/video-gallery/delete/${encodeURIComponent(video.filename)}" onsubmit="return confirm('Delete this video?');"><button class="danger" type="submit">Delete</button></form></div></section>`).join('');
}
function applyState(next) {
  state = next || state;
  const provider = state.provider || 'AI';
  const model = state.model || '';
  $('providerNote').textContent = provider + (model ? ' • ' + model : '') + (state.apiKeyConfigured ? ' • API key ready' : ' • API key missing');
  $('pageSub').textContent = state.providerSupported === false ? (provider + ' video generation is not available.') : ('Create short videos with ' + provider + (model ? ' (' + model + ')' : '') + '. Text prompts work alone or with a reference image.');
  $('retentionNote').textContent = state.retentionNote || '';
  $('generateBtn').disabled = busy || state.providerSupported === false || !state.apiKeyConfigured;
  populateDurations();
  populateRatios();
  populateResolutions();
  renderReference();
  renderJobs();
  renderGallery();
  updateCost();
  const statusEl = $('generateStatus');
  if (state.providerSupported === false) setStatus(state.retentionNote || ('Video generation is not available for ' + provider + '.'), true);
  else if (!state.apiKeyConfigured) setStatus('Set the ' + provider + ' API key in DaliCam Settings before generating video.', true);
  else if (statusEl && (statusEl.textContent.startsWith('Set the ') || statusEl.textContent.startsWith('Video generation is not available'))) setStatus('');
}
async function loadState() {
  try {
    const response = await fetch('/api/videos/state', { cache: 'no-store' });
    const payload = await response.json();
    if (!response.ok || !payload.ok) throw new Error(payload.error || 'Failed to load video state.');
    applyState(payload);
  } catch (error) { setStatus(error instanceof Error ? error.message : 'Failed to load video state.', true); }
}
async function submitVideo() {
  if (busy) return;
  const prompt = ($('videoPrompt').value || '').trim();
  const duration = Number($('durationSelect').value || state.durationMin || 4);
  const ratio = $('ratioSelect').value || '16:9';
  const resolution = currentResolution();
  const reference = selectedReference();
  if (!prompt) { setStatus('Enter a video prompt first.', true); return; }
  const price = unitPrice();
  const cost = duration * price;
  const refText = reference.filename ? ('\nReference image: ' + reference.filename) : '\nReference image: none (text only)';
  const provider = state.provider || 'AI';
  const model = state.model || '';
  const confirmText = 'Start a paid ' + provider + (model ? ' ' + model : '') + ' job?\n\nDuration: ' + duration + ' seconds\nAspect ratio: ' + ratio + (resolution ? '\nResolution: ' + resolution : '') + '\nEstimated cost: $' + cost.toFixed(2) + refText + '\n\nThis can take 1–4 minutes.';
  if (!window.confirm(confirmText)) return;
  busy = true;
  $('generateBtn').disabled = true;
  $('generateBtn').textContent = 'Submitting…';
  setStatus('Creating video job…');
  try {
    const body = new URLSearchParams();
    body.set('prompt', prompt);
    body.set('duration', String(duration));
    body.set('ratio', ratio);
    if (resolution) body.set('resolution', resolution);
    body.set('reference_source', reference.source);
    body.set('reference_filename', reference.filename);
    const response = await fetch('/api/videos/generate', { method: 'POST', headers: { 'Content-Type': 'application/x-www-form-urlencoded' }, body });
    const payload = await response.json();
    if (!response.ok || !payload.ok) throw new Error(payload.error || 'Video job could not be created.');
    applyState(payload);
    setStatus('Video job created. It will update automatically while running.');
  } catch (error) { setStatus(error instanceof Error ? error.message : 'Video job could not be created.', true); }
  finally { busy = false; $('generateBtn').textContent = 'Generate Video'; $('generateBtn').disabled = !state.providerSupported || !state.apiKeyConfigured; }
}
$('generateBtn').addEventListener('click', submitVideo);
$('durationSelect').addEventListener('change', updateCost);
$('resolutionSelect').addEventListener('change', updateCost);
$('clearReferenceBtn')?.addEventListener('click', () => {
  selectedVideoReference = { source: '', filename: '' };
  saveSelectedReference();
  try { history.replaceState(null, '', window.location.pathname); } catch (_) {}
  renderReference();
});
loadState();
setInterval(loadState, 5000);
</script>
</body></html>)HTML";
}

std::string ImageViewerServer::build_page(Source source,
                                           std::optional<std::string> selected_filename,
                                           std::optional<std::string> message,
                                           std::optional<std::string> selected_day) const {
    const auto title = source_label(source);
    const auto images = list_images(source);

    std::vector<std::string> day_order;
    std::unordered_map<std::string, std::vector<const ImageInfo*>> day_images;
    for (const auto& image : images) {
        const auto day = format_day_label(image.modified_at);
        if (day_images.find(day) == day_images.end()) {
            day_order.push_back(day);
        }
        day_images[day].push_back(&image);
    }

    struct DayGroup {
        std::string key;
        std::vector<const ImageInfo*> images;
    };
    struct MonthGroup {
        std::string key;
        std::string label;
        std::vector<DayGroup> days;
        std::size_t image_count{0};
    };
    std::vector<MonthGroup> months;
    std::unordered_map<std::string, std::size_t> month_lookup;
    for (const auto& day : day_order) {
        const auto month_key = day.substr(0, std::min<std::size_t>(7, day.size()));
        auto month_it = month_lookup.find(month_key);
        if (month_it == month_lookup.end()) {
            MonthGroup month;
            month.key = month_key;
            month.label = format_month_label(day);
            months.push_back(std::move(month));
            month_it = month_lookup.emplace(month_key, months.size() - 1).first;
        }
        auto& month = months[month_it->second];
        DayGroup group;
        group.key = day;
        group.images = day_images[day];
        month.image_count += group.images.size();
        month.days.push_back(std::move(group));
    }

    bool day_view = false;
    std::vector<const ImageInfo*> day_entries;
    if (selected_day) {
        int year = 0;
        int month = 0;
        int day = 0;
        if (parse_date_key(*selected_day, year, month, day)) {
            day_view = true;
            const auto iterator = day_images.find(*selected_day);
            if (iterator != day_images.end()) {
                day_entries = iterator->second;
            }
        }
    }

    std::optional<ImageInfo> selected_image;
    if (selected_filename) {
        selected_image = image_by_name(source, *selected_filename);
    }
    if (!selected_image) {
        if (day_view) {
            if (!day_entries.empty()) {
                selected_image = *day_entries.front();
            }
        }
        else if (!images.empty()) {
            selected_image = images.front();
        }
    }

    const std::string gallery_base = source == Source::Camera ? "/camera"
                                    : source == Source::Generated ? "/generated"
                                                                  : "/uploads";
    const std::string raw_base = source == Source::Camera ? "/camera/raw"
                                : source == Source::Generated ? "/generated/raw"
                                                              : "/uploads/raw";
    const std::string thumb_base = gallery_base + "/thumb";
    const auto cache_buster = std::to_string(
        std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::system_clock::now().time_since_epoch()).count());

    const std::string open_month_key = day_view
                                           ? selected_day->substr(0, std::min<std::size_t>(7, selected_day->size()))
                                           : (months.empty() ? std::string() : months.front().key);

    std::ostringstream html;
    html << "<!doctype html><html><head><meta charset=\"utf-8\">"
         << "<meta name=\"viewport\" content=\"width=device-width, initial-scale=1\">"
         << "<title>" << escape_html(title) << " Gallery</title>"
         << "<style>"
         << ":root{color-scheme:dark;}"
         << "body{margin:0;font-family:system-ui,-apple-system,BlinkMacSystemFont,Segoe UI,sans-serif;background:#101010;color:#eee;}"
         << "header{display:flex;flex-wrap:wrap;gap:12px;justify-content:space-between;align-items:center;padding:12px 16px;background:#181818;border-bottom:1px solid #333;}"
         << ".meta{display:flex;flex-wrap:wrap;gap:12px;font-size:0.92rem;color:#bbb;}"
         << ".links{display:flex;flex-wrap:wrap;gap:8px;}"
         << ".links a{color:#fff;text-decoration:none;background:#2a2a2a;border-radius:8px;padding:8px 12px;}"
         << ".shell{padding:14px;display:grid;gap:14px;max-width:1200px;margin:0 auto;}"
         << ".card{background:#151515;border:1px solid #2f2f2f;border-radius:10px;padding:14px;}"
         << ".preview{display:grid;gap:12px;}"
         << ".preview img{display:block;width:100%;max-width:100%;max-height:56vh;object-fit:contain;background:#000;border-radius:8px;}"
         << ".thumb-grid{display:grid;grid-template-columns:repeat(auto-fill,minmax(170px,1fr));gap:10px;}"
         << ".thumb{position:relative;display:grid;gap:8px;background:#101010;border:1px solid #333;border-radius:10px;padding:10px;color:#eee;}"
         << ".thumb:hover{border-color:#5a8cff;}"
         << ".thumb.selected{border-color:#5a8cff;box-shadow:0 0 0 1px #5a8cff;}"
         << ".thumb-select{position:absolute;top:14px;left:14px;width:18px;height:18px;z-index:2;accent-color:#2d7dff;cursor:pointer;}"
         << ".thumb-image{display:block;cursor:zoom-in;}"
         << ".thumb img{display:block;width:100%;height:140px;object-fit:cover;background:#000;border-radius:8px;}"
         << ".thumb-meta{font-size:0.88rem;color:#ddd;overflow:hidden;text-overflow:ellipsis;white-space:nowrap;}"
         << ".thumb-sub{font-size:0.8rem;color:#aaa;}"
         << ".thumb-actions{display:flex;flex-wrap:wrap;gap:8px;}"
         << ".thumb-actions form{margin:0;display:inline-block;}"
         << ".thumb-actions a,.thumb-actions button{padding:8px 10px;border-radius:8px;border:none;font:inherit;text-decoration:none;cursor:pointer;}"
         << ".thumb-actions a{background:#2a2a2a;color:#fff;display:inline-block;}"
         << ".thumb-actions button{background:#cc4b4b;color:#fff;}"
         << ".month-nav{display:flex;flex-wrap:wrap;gap:10px;align-items:center;margin-bottom:12px;}"
         << ".month-nav select{width:auto;min-width:220px;max-width:100%;background:#0d0d0d;color:#eee;border:1px solid #444;border-radius:8px;padding:8px 10px;font:inherit;}"
         << ".month-group{border:1px solid #2a2a2a;border-radius:10px;padding:10px;background:#141414;}"
         << ".month-group + .month-group{margin-top:10px;}"
         << ".month-group summary{cursor:pointer;list-style:none;}"
         << ".month-group summary::-webkit-details-marker{display:none;}"
         << ".month-group summary::marker{display:none;content:'';}"
         << ".month-summary{display:flex;justify-content:space-between;align-items:baseline;gap:10px;font-weight:700;}"
         << ".day-list{display:grid;gap:8px;margin-top:10px;}"
         << ".day-row{display:flex;align-items:center;gap:12px;background:#101010;border:1px solid #2a2a2a;border-radius:8px;padding:8px;color:#eee;text-decoration:none;}"
         << ".day-row:hover{border-color:#5a8cff;background:#121822;}"
         << ".day-cover{width:72px;height:56px;object-fit:cover;border-radius:6px;background:#000;flex:0 0 auto;}"
         << ".day-main{display:grid;gap:4px;min-width:0;flex:1;}"
         << ".day-arrow{font-size:1.5rem;line-height:1;color:#9fd3ff;}"
         << ".day-view-head{display:flex;flex-wrap:wrap;gap:10px;align-items:center;justify-content:space-between;margin-bottom:12px;}"
         << ".day-view-title{display:flex;flex-wrap:wrap;gap:8px;align-items:baseline;}"
         << ".day-nav{display:flex;flex-wrap:wrap;gap:8px;align-items:center;}"
         << ".actions{display:flex;flex-wrap:wrap;gap:8px;}"
         << ".actions a,.section-title a{color:#fff;text-decoration:none;background:#2a2a2a;border-radius:8px;padding:8px 12px;}"
         << ".gallery-btn{border:none;border-radius:8px;padding:8px 12px;font:inherit;text-decoration:none;cursor:pointer;background:#2a2a2a;color:#fff;display:inline-block;}"
         << ".gallery-btn.primary{background:#2d7dff;}"
         << ".gallery-btn.danger{background:#cc4b4b;}"
         << ".gallery-btn:disabled{opacity:.45;cursor:not-allowed;}"
         << ".bulk-toolbar{display:flex;flex-wrap:wrap;gap:8px;align-items:center;margin-bottom:12px;padding:8px 10px;border:1px solid #2a2a2a;border-radius:8px;background:#101010;}"
         << ".bulk-toolbar label{display:flex;align-items:center;gap:6px;font-size:.9rem;color:#ddd;}"
         << ".bulk-toolbar input[type=checkbox]{width:16px;height:16px;accent-color:#2d7dff;}"
         << ".lightbox{position:fixed;inset:0;z-index:100;background:rgba(0,0,0,.93);display:none;flex-direction:column;}"
         << ".lightbox.open{display:flex;}"
         << ".lightbox-top{display:flex;align-items:center;justify-content:space-between;gap:12px;padding:12px 16px;border-bottom:1px solid #2a2a2a;background:#111;}"
         << ".lightbox-top strong{overflow:hidden;text-overflow:ellipsis;white-space:nowrap;}"
         << ".lightbox-stage{flex:1;min-height:0;display:grid;grid-template-columns:auto minmax(0,1fr) auto;align-items:center;gap:10px;padding:12px 16px;}"
         << ".lightbox-stage img{display:block;width:100%;height:100%;min-height:0;max-height:calc(100vh - 180px);object-fit:contain;background:#000;border-radius:8px;}"
         << ".lightbox-info{display:flex;flex-wrap:wrap;gap:10px;justify-content:space-between;align-items:center;padding:10px 16px 14px;border-top:1px solid #2a2a2a;background:#111;}"
         << ".lightbox-info form{margin:0;display:inline-block;}"
         << "@media (max-width:600px){.lightbox-stage{grid-template-columns:1fr;}.lightbox-stage .gallery-btn{display:none;}}"
         << ".section-title{display:flex;justify-content:space-between;align-items:baseline;gap:8px;margin-bottom:10px;}"
         << ".small{color:#bbb;font-size:0.92rem;}"
         << ".prompt-meta{white-space:pre-wrap;overflow-wrap:anywhere;color:#ddd;font-size:0.9rem;line-height:1.35;margin-top:4px;}"
         << ".notice{padding:16px;}"
         << "code{background:#222;padding:2px 6px;border-radius:4px;}"
         << "</style></head><body>"
         << "<header><div><strong>" << escape_html(title) << " Gallery</strong>"
         << "<div class=\"meta\">"
         << "<span>" << images.size() << " image" << (images.size() == 1 ? "" : "s") << "</span>"
         << "<span>" << day_order.size() << " day" << (day_order.size() == 1 ? "" : "s") << "</span>"
         << "<span>" << months.size() << " month" << (months.size() == 1 ? "" : "s") << "</span>";
    if (selected_image) {
        html << "<span>Selected: " << escape_html(selected_image->filename) << "</span>";
        if (selected_image->width > 0 && selected_image->height > 0) {
            html << "<span>Dimensions: " << selected_image->width << " × " << selected_image->height << "</span>";
        }
    }
    html << "</div></div><div class=\"links\">"
         << "<a href=\"/\">Settings</a>"
         << "<a href=\"/camera\">Camera</a>"
         << "<a href=\"/generated\">Generated</a>"
         << "<a href=\"/adventures\">Adventures</a>"
         << "<a href=\"/uploads\">Uploads</a>"
         << "<a href=\"/video-gallery\">Videos</a>"
         << "<a href=\"/videos\">Video Editor</a>"
         << "<a href=\"/listings\">Online Listings</a>"
         << "</div></header>"
         << "<div class=\"shell\">";

    if (message) {
        html << *message;
    }

    if (selected_image) {
        const auto selected_raw = raw_base + "/" + selected_image->filename;
        html << "<section class=\"card preview\">"
             << "<div class=\"section-title\"><strong>" << (day_view ? "Selected image" : "Latest image") << "</strong>"
             << "<span class=\"small\">" << escape_html(source_label(source)) << " • "
             << escape_html(format_date_time_label(selected_image->modified_at)) << "</span></div>"
             << "<img src=\"" << selected_raw << "?t=" << cache_buster << "\" alt=\"Selected image\">"
             << "<div class=\"meta\">"
             << "<span>File: " << escape_html(selected_image->filename) << "</span>"
             << "<span>Date: " << escape_html(format_date_time_label(selected_image->modified_at)) << "</span>"
             << "<span>Size: " << escape_html(format_bytes(selected_image->size_bytes)) << "</span>";
        if (selected_image->width > 0 && selected_image->height > 0) {
            html << "<span>Dimensions: " << selected_image->width << " × " << selected_image->height << "</span>";
        }
        const auto selected_metadata = platform::image_metadata::load(selected_image->path);
        if (selected_metadata.present) {
            html << "<div class=\"meta\">"
                 << "<span>Provider: " << escape_html(selected_metadata.provider.empty() ? "AI" : selected_metadata.provider) << "</span>";
            if (!selected_metadata.model.empty()) {
                html << "<span>Model: " << escape_html(selected_metadata.model) << "</span>";
            }
            if (!selected_metadata.preset_label.empty()) {
                html << "<span>Style: " << escape_html(selected_metadata.preset_label) << "</span>";
            }
            if (!selected_metadata.source_filename.empty()) {
                html << "<span>Source: " << escape_html(selected_metadata.source)
                     << (selected_metadata.source.empty() ? "" : " / ")
                     << escape_html(selected_metadata.source_filename) << "</span>";
            }
            html << "</div>";
            if (!selected_metadata.prompt.empty() || !selected_metadata.full_prompt.empty()) {
                html << "<div class=\"prompt-meta\"><strong>Prompt:</strong> "
                     << escape_html(selected_metadata.prompt.empty() ? selected_metadata.full_prompt : selected_metadata.prompt)
                     << "</div>";
            }
        }
        html << "</div>"
             << "<div class=\"actions\">"
             << "<a href=\"" << gallery_base << "\">All dates</a>";
        const auto selected_source_key = std::string(source_key(source));
        if (selected_metadata.present) {
            html << "<a href=\"/settings?source=" << url_encode(selected_source_key)
                 << "&file=" << url_encode(selected_image->filename)
                 << "&remix=1\">Remix prompt</a>";
        }
        html << "<a href=\"/settings?source=" << url_encode(selected_source_key)
             << "&file=" << url_encode(selected_image->filename) << "\">Use for image editor</a>"
             << "<a href=\"/videos?reference_source=" << url_encode(selected_source_key)
             << "&reference_filename=" << url_encode(selected_image->filename) << "\">Use for video editor</a>"
             << "</div></section>";
    }
    else if (images.empty()) {
        html << "<section class=\"card notice\">No images were found in <code>"
             << escape_html(source_dir(source).string())
             << "</code>.</section>";
    }

    if (day_view) {
        html << "<section class=\"card\"><div class=\"day-view-head\">"
             << "<div class=\"day-view-title\"><strong>" << escape_html(format_day_long_label(*selected_day)) << "</strong>"
             << "<span class=\"small\">" << day_entries.size() << " image" << (day_entries.size() == 1 ? "" : "s") << "</span></div>"
             << "<div class=\"day-nav\"><a href=\"" << gallery_base << "\">← All dates</a>";
        const auto position = std::find(day_order.begin(), day_order.end(), *selected_day);
        if (position != day_order.end()) {
            const auto index = static_cast<std::size_t>(std::distance(day_order.begin(), position));
            if (index > 0) {
                html << "<a href=\"" << gallery_base << "?day=" << day_order[index - 1] << "\">← Newer</a>";
            }
            if (index + 1 < day_order.size()) {
                html << "<a href=\"" << gallery_base << "?day=" << day_order[index + 1] << "\">Older →</a>";
            }
        }
        html << "</div></div>";

        if (day_entries.empty()) {
            html << "<div class=\"small\">No images were found on this date. "
                 << "<a href=\"" << gallery_base << "\">Return to all dates</a>.</div>";
        }
        else {
            const auto source_key_value = std::string(source == Source::Camera ? "camera"
                                                                              : source == Source::Generated ? "generated"
                                                                                                            : "uploads");
            html << "<div class=\"bulk-toolbar\">"
                 << "<label><input type=\"checkbox\" id=\"select-all\"> Select all</label>"
                 << "<span id=\"selected-count\" class=\"small\">0 selected</span>"
                 << "<button type=\"button\" class=\"gallery-btn\" id=\"bulk-clear\">Clear</button>"
                 << "<button type=\"button\" class=\"gallery-btn\" id=\"bulk-download\" disabled>Download selected</button>"
                 << "<button type=\"button\" class=\"gallery-btn danger\" id=\"bulk-delete\" disabled>Delete selected</button>"
                 << "</div>";
            html << "<div class=\"thumb-grid\">";
            for (const auto* entry : day_entries) {
                const std::string select_link = std::string("/settings?source=") + url_encode(source_key_value) +
                                                "&file=" + url_encode(entry->filename);
                const std::string download_link = gallery_base + "/download/" + entry->filename;
                const std::string delete_link = gallery_base + "/delete/" + entry->filename +
                                                "?day=" + url_encode(*selected_day);
                const std::string raw_link = raw_base + "/" + entry->filename;
                const std::string thumb_link = thumb_base + "/" + entry->filename;
                const std::string remix_link = std::string("/settings?source=") + url_encode(source_key_value) +
                                               "&file=" + url_encode(entry->filename) + "&remix=1";
                const std::string video_link = std::string("/videos?reference_source=") + url_encode(source_key_value) +
                                               "&reference_filename=" + url_encode(entry->filename);
                const auto metadata = platform::image_metadata::load(entry->path);
                const std::string source_label_text = metadata.source_filename.empty()
                                                          ? std::string()
                                                          : (metadata.source.empty() ? metadata.source_filename
                                                                                     : metadata.source + " / " + metadata.source_filename);
                const std::string dimensions_text = entry->width > 0 && entry->height > 0
                                                       ? std::to_string(entry->width) + " × " + std::to_string(entry->height)
                                                       : std::string("Unknown");
                html << "<div class=\"thumb\" data-filename=\"" << escape_html(entry->filename)
                     << "\" data-raw=\"" << escape_html(raw_link)
                     << "\" data-thumb=\"" << escape_html(thumb_link)
                     << "\" data-download=\"" << escape_html(download_link)
                     << "\" data-delete=\"" << escape_html(delete_link)
                     << "\" data-date=\"" << escape_html(format_date_time_label(entry->modified_at))
                     << "\" data-size=\"" << escape_html(format_bytes(entry->size_bytes))
                     << "\" data-dimensions=\"" << escape_html(dimensions_text)
                     << "\" data-meta-present=\"" << (metadata.present ? "1" : "0")
                     << "\" data-prompt=\"" << escape_html(metadata.prompt)
                     << "\" data-provider=\"" << escape_html(metadata.provider)
                     << "\" data-model=\"" << escape_html(metadata.model)
                     << "\" data-preset=\"" << escape_html(metadata.preset_label)
                     << "\" data-source=\"" << escape_html(source_label_text)
                     << "\" data-remix=\"" << (metadata.present ? escape_html(remix_link) : std::string())
                     << "\" data-image=\"" << escape_html(select_link)
                     << "\" data-video=\"" << escape_html(video_link) << "\">"
                     << "<input type=\"checkbox\" class=\"thumb-select\" value=\""
                     << escape_html(entry->filename) << "\" aria-label=\"Select " << escape_html(entry->filename) << "\">"
                     << "<a class=\"thumb-image\" href=\"" << raw_link << "\">"
                     << "<img loading=\"lazy\" src=\"" << thumb_link << "?t=" << cache_buster
                     << "\" alt=\"" << escape_html(entry->filename) << "\"></a>"
                     << "<span class=\"thumb-meta\">" << escape_html(entry->filename) << "</span>"
                     << "<span class=\"thumb-sub\">" << escape_html(format_date_time_label(entry->modified_at)) << " • "
                     << escape_html(format_bytes(entry->size_bytes)) << "</span>";
                if (metadata.present && (!metadata.preset_label.empty() || !metadata.model.empty())) {
                    html << "<span class=\"thumb-sub\">" << escape_html(metadata.preset_label)
                         << (metadata.model.empty() ? "" : " • " + escape_html(metadata.model)) << "</span>";
                }
                html << "<div class=\"thumb-actions\">"
                     << "<a href=\"" << select_link << "\">Use for image editor</a>"
                     << "<a href=\"" << escape_html(video_link) << "\">Use for video editor</a>";
                if (metadata.present) {
                    html << "<a href=\"" << escape_html(remix_link) << "\">Remix prompt</a>";
                }
                html << "<a href=\"" << download_link << "\" download>Download</a>"
                     << "<form method=\"post\" action=\"" << delete_link << "\" onsubmit=\"return confirm('Delete this image?');\">"
                     << "<button type=\"submit\">Delete</button>"
                     << "</form>"
                     << "</div></div>";
            }
            html << "</div>";
        }
        html << "</section>";
    }
    else if (!images.empty()) {
        html << "<section class=\"card\"><div class=\"section-title\"><strong>Browse by month</strong>"
             << "<span class=\"small\">" << day_order.size() << " day" << (day_order.size() == 1 ? "" : "s")
             << " • " << images.size() << " image" << (images.size() == 1 ? "" : "s") << "</span></div>";
        html << "<div class=\"month-nav\"><label for=\"month-jump\" class=\"small\">Jump to month</label>"
             << "<select id=\"month-jump\"><option value=\"\">Choose a month…</option>";
        for (const auto& month : months) {
            html << "<option value=\"month-" << month.key << "\">" << escape_html(month.label)
                 << " (" << month.image_count << ")</option>";
        }
        html << "</select><a href=\"" << gallery_base << "\">Newest</a></div>";

        for (const auto& month : months) {
            html << "<details class=\"month-group\" id=\"month-" << month.key << "\""
                 << (month.key == open_month_key ? " open" : "") << ">"
                 << "<summary><span class=\"month-summary\"><span>" << escape_html(month.label) << "</span>"
                 << "<span class=\"small\">" << month.image_count << " image" << (month.image_count == 1 ? "" : "s")
                 << " • " << month.days.size() << " day" << (month.days.size() == 1 ? "" : "s") << "</span></span></summary>"
                 << "<div class=\"day-list\">";
            for (const auto& day : month.days) {
                const auto* cover = day.images.front();
                const auto thumb_link = thumb_base + "/" + cover->filename;
                html << "<a class=\"day-row\" href=\"" << gallery_base << "?day=" << day.key << "\">"
                     << "<img class=\"day-cover\" loading=\"lazy\" src=\"" << thumb_link << "?t=" << cache_buster
                     << "\" alt=\"\">"
                     << "<span class=\"day-main\"><strong>" << escape_html(format_day_long_label(day.key)) << "</strong>"
                     << "<span class=\"small\">" << day.images.size() << " image" << (day.images.size() == 1 ? "" : "s")
                     << " • latest " << escape_html(format_time_label(cover->modified_at)) << "</span></span>"
                     << "<span class=\"day-arrow\">›</span></a>";
            }
            html << "</div></details>";
        }
        html << "<script>"
             << "(function(){const select=document.getElementById('month-jump');if(!select)return;"
             << "select.addEventListener('change',function(){const target=document.getElementById(select.value);"
             << "if(!target)return;target.open=true;target.scrollIntoView({behavior:'smooth',block:'start'});});})();"
             << "</script></section>";
    }

    if (day_view && !day_entries.empty()) {
        html << "<div id=\"lightbox\" class=\"lightbox\" role=\"dialog\" aria-modal=\"true\" aria-label=\"Image viewer\">"
             << "<div class=\"lightbox-top\"><strong id=\"lb-title\">Image</strong>"
             << "<button type=\"button\" class=\"gallery-btn\" id=\"lb-close\">Close (Esc)</button></div>"
             << "<div class=\"lightbox-stage\">"
             << "<button type=\"button\" class=\"gallery-btn\" id=\"lb-prev\" aria-label=\"Previous image\">‹</button>"
             << "<img id=\"lb-image\" alt=\"Selected image\">"
             << "<button type=\"button\" class=\"gallery-btn\" id=\"lb-next\" aria-label=\"Next image\">›</button>"
             << "</div>"
             << "<div class=\"lightbox-info\">"
             << "<div style=\"flex:1 1 100%;display:grid;gap:4px;\">"
             << "<div id=\"lb-meta\" class=\"meta\"></div>"
             << "<div id=\"lb-prompt\" class=\"prompt-meta\"></div></div>"
             << "<div class=\"actions\">"
             << "<a id=\"lb-remix\" class=\"gallery-btn primary\" style=\"display:none\">Remix prompt</a>"
             << "<a id=\"lb-image-use\" class=\"gallery-btn\">Use for image editor</a>"
             << "<a id=\"lb-video-use\" class=\"gallery-btn\">Use for video editor</a>"
             << "<a id=\"lb-download\" class=\"gallery-btn\" download>Download</a>"
             << "<form id=\"lb-delete-form\" method=\"post\" onsubmit=\"return confirm('Delete this image?');\">"
             << "<button type=\"submit\" class=\"gallery-btn danger\">Delete</button></form>"
             << "</div></div></div>";
    }

    html << R"JS(<script>
(function(){
  const galleryBase = ")JS" << gallery_base << R"JS(";
  const lightbox = document.getElementById('lightbox');
  const cards = Array.from(document.querySelectorAll('.thumb'));
  const cardByFilename = new Map(cards.map(card => [card.dataset.filename, card]));

  // Preserve open months and scroll position for this gallery.
  const openKey = 'dalicam-gallery-open:' + location.pathname;
  const monthNodes = Array.from(document.querySelectorAll('details.month-group'));
  try {
    const savedOpen = JSON.parse(sessionStorage.getItem(openKey));
    if (Array.isArray(savedOpen)) {
      monthNodes.forEach(node => { node.open = savedOpen.includes(node.id); });
    }
  } catch (_) {}
  const saveOpenMonths = () => {
    try { sessionStorage.setItem(openKey, JSON.stringify(monthNodes.filter(node => node.open).map(node => node.id))); } catch (_) {}
  };
  monthNodes.forEach(node => node.addEventListener('toggle', saveOpenMonths));

  const scrollKey = 'dalicam-gallery-scroll:' + location.pathname + location.search;
  const savedScroll = sessionStorage.getItem(scrollKey);
  if (savedScroll !== null) {
    requestAnimationFrame(() => { try { window.scrollTo(0, Number(savedScroll) || 0); } catch (_) {} });
  }
  let scrollTimer = 0;
  window.addEventListener('scroll', () => {
    clearTimeout(scrollTimer);
    scrollTimer = setTimeout(() => {
      try { sessionStorage.setItem(scrollKey, String(window.scrollY)); } catch (_) {}
    }, 120);
  }, { passive: true });

  // Bulk selection state.
  const selectionKey = 'dalicam-gallery-selected:' + location.pathname + location.search;
  const checkboxes = Array.from(document.querySelectorAll('.thumb-select'));
  const availableFiles = new Set(checkboxes.map(box => box.value));
  let selectedFiles = new Set();
  try {
    const savedSelected = JSON.parse(sessionStorage.getItem(selectionKey));
    if (Array.isArray(savedSelected)) {
      selectedFiles = new Set(savedSelected.filter(name => availableFiles.has(name)));
    }
  } catch (_) {}
  const saveSelection = () => {
    try { sessionStorage.setItem(selectionKey, JSON.stringify(Array.from(selectedFiles))); } catch (_) {}
  };
  const selectAll = document.getElementById('select-all');
  const selectedCount = document.getElementById('selected-count');
  const bulkClear = document.getElementById('bulk-clear');
  const bulkDownload = document.getElementById('bulk-download');
  const bulkDelete = document.getElementById('bulk-delete');

  function updateSelectionUI() {
    cards.forEach(card => {
      const box = card.querySelector('.thumb-select');
      const checked = !!box && selectedFiles.has(box.value);
      if (box) box.checked = checked;
      card.classList.toggle('selected', checked);
    });
    if (selectedCount) selectedCount.textContent = selectedFiles.size + ' selected';
    if (selectAll) {
      selectAll.checked = cards.length > 0 && selectedFiles.size === cards.length;
      selectAll.indeterminate = selectedFiles.size > 0 && selectedFiles.size < cards.length;
    }
    if (bulkDownload) bulkDownload.disabled = selectedFiles.size === 0;
    if (bulkDelete) bulkDelete.disabled = selectedFiles.size === 0;
  }
  checkboxes.forEach(box => box.addEventListener('change', () => {
    if (box.checked) selectedFiles.add(box.value); else selectedFiles.delete(box.value);
    updateSelectionUI();
    saveSelection();
  }));
  if (selectAll) selectAll.addEventListener('change', () => {
    selectedFiles = selectAll.checked ? new Set(checkboxes.map(box => box.value)) : new Set();
    updateSelectionUI();
    saveSelection();
  });
  if (bulkClear) bulkClear.addEventListener('click', () => {
    selectedFiles = new Set();
    updateSelectionUI();
    saveSelection();
  });
  if (bulkDownload) bulkDownload.addEventListener('click', () => {
    const files = Array.from(selectedFiles);
    files.forEach((name, index) => {
      const card = cardByFilename.get(name);
      if (!card) return;
      setTimeout(() => {
        const link = document.createElement('a');
        link.href = card.dataset.download;
        link.download = name;
        document.body.appendChild(link);
        link.click();
        link.remove();
      }, index * 220);
    });
  });
  if (bulkDelete) bulkDelete.addEventListener('click', async () => {
    const files = Array.from(selectedFiles);
    if (!files.length) return;
    if (!confirm('Delete ' + files.length + ' selected image' + (files.length === 1 ? '' : 's') + '?')) return;
    bulkDelete.disabled = true;
    try {
      const body = new URLSearchParams();
      body.set('files', files.join('\n'));
      const response = await fetch(galleryBase + '/bulk-delete', {
        method: 'POST',
        headers: { 'Content-Type': 'application/x-www-form-urlencoded' },
        body
      });
      const payload = await response.json();
      if (!response.ok || !payload.ok) throw new Error(payload.error || 'Bulk delete failed.');
      selectedFiles = new Set();
      saveSelection();
      window.location.reload();
    } catch (error) {
      alert(error instanceof Error ? error.message : 'Bulk delete failed.');
      updateSelectionUI();
    }
  });
  updateSelectionUI();

  // Lightbox.
  let lightboxIndex = -1;
  function showLightbox(index) {
    if (!lightbox || !cards.length) return;
    lightboxIndex = (index + cards.length) % cards.length;
    const card = cards[lightboxIndex];
    const image = document.getElementById('lb-image');
    const title = document.getElementById('lb-title');
    const meta = document.getElementById('lb-meta');
    const imageUse = document.getElementById('lb-image-use');
    const videoUse = document.getElementById('lb-video-use');
    const download = document.getElementById('lb-download');
    const deleteForm = document.getElementById('lb-delete-form');
    if (image) { image.src = card.dataset.raw; image.alt = card.dataset.filename || 'Image'; }
    if (title) title.textContent = (card.dataset.filename || 'Image') + '  (' + (lightboxIndex + 1) + '/' + cards.length + ')';
    const metaParts = [card.dataset.date, card.dataset.size, card.dataset.dimensions ? 'Dimensions: ' + card.dataset.dimensions : ''];
    if (card.dataset.metaPresent === '1') {
      if (card.dataset.provider) metaParts.push(card.dataset.provider + (card.dataset.model ? ' / ' + card.dataset.model : ''));
      if (card.dataset.preset) metaParts.push('Style: ' + card.dataset.preset);
      if (card.dataset.source) metaParts.push('Source: ' + card.dataset.source);
    }
    if (meta) meta.textContent = metaParts.filter(Boolean).join(' • ');
    const promptEl = document.getElementById('lb-prompt');
    if (promptEl) {
      if (card.dataset.metaPresent === '1') {
        promptEl.style.display = '';
        promptEl.textContent = 'Prompt: ' + (card.dataset.prompt || '(Image Style only)');
      } else {
        promptEl.style.display = 'none';
        promptEl.textContent = '';
      }
    }
    const remixEl = document.getElementById('lb-remix');
    if (remixEl) {
      if (card.dataset.remix) { remixEl.href = card.dataset.remix; remixEl.style.display = ''; }
      else { remixEl.style.display = 'none'; remixEl.removeAttribute('href'); }
    }
    if (imageUse) imageUse.href = card.dataset.image || '';
    if (videoUse) videoUse.href = card.dataset.video || '';
    if (download) { download.href = card.dataset.download; download.download = card.dataset.filename || ''; }
    if (deleteForm) deleteForm.action = card.dataset.delete;
    lightbox.classList.add('open');
    document.body.classList.add('lightbox-open');
  }
  function closeLightbox() {
    if (!lightbox) return;
    lightbox.classList.remove('open');
    document.body.classList.remove('lightbox-open');
    const image = document.getElementById('lb-image');
    if (image) image.removeAttribute('src');
    lightboxIndex = -1;
  }
  cards.forEach((card, index) => {
    const imageLink = card.querySelector('.thumb-image');
    if (imageLink) imageLink.addEventListener('click', event => {
      event.preventDefault();
      showLightbox(index);
    });
  });
  const closeButton = document.getElementById('lb-close');
  const prevButton = document.getElementById('lb-prev');
  const nextButton = document.getElementById('lb-next');
  if (closeButton) closeButton.addEventListener('click', closeLightbox);
  if (prevButton) prevButton.addEventListener('click', () => showLightbox(lightboxIndex - 1));
  if (nextButton) nextButton.addEventListener('click', () => showLightbox(lightboxIndex + 1));
  if (lightbox) lightbox.addEventListener('click', event => { if (event.target === lightbox) closeLightbox(); });
  window.addEventListener('keydown', event => {
    if (!lightbox || !lightbox.classList.contains('open')) return;
    if (event.key === 'Escape') { event.preventDefault(); closeLightbox(); }
    else if (event.key === 'ArrowLeft') { event.preventDefault(); showLightbox(lightboxIndex - 1); }
    else if (event.key === 'ArrowRight') { event.preventDefault(); showLightbox(lightboxIndex + 1); }
  });

  window.dalicamSaveGalleryState = () => {
    saveOpenMonths();
    saveSelection();
    try { sessionStorage.setItem(scrollKey, String(window.scrollY)); } catch (_) {}
  };

  // Refresh gallery when device state changes, preserving state when possible.
  let lastStamp = null;
  async function refresh() {
    try {
      const response = await fetch('/api/state', { cache: 'no-store' });
      if (!response.ok) return;
      const state = await response.json();
      const stamp = state.updated_at_ms || 0;
      if (lastStamp === null) { lastStamp = stamp; return; }
      if (stamp !== lastStamp) {
        if (document.body.classList.contains('lightbox-open')) return;
        window.dalicamSaveGalleryState();
        window.location.reload();
      }
    } catch (_) {}
  }
  refresh();
  setInterval(refresh, 2500);
})();
</script></div></body></html>)JS";
    return html.str();
}

} // namespace platform::webui
