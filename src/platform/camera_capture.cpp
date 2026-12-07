/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#include "camera_capture.h"

#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <string_view>
#include <vector>
#include <jpeglib.h>
#include <sys/wait.h>

namespace platform::camera {
namespace {

std::string shell_quote(std::string_view value) {
    std::string quoted;
    quoted.reserve(value.size() + 2);
    quoted.push_back('\'');
    for (const char character : value) {
        if (character == '\'') {
            quoted.append("'\\''");
        }
        else {
            quoted.push_back(character);
        }
    }
    quoted.push_back('\'');
    return quoted;
}

int system_exit_code(const std::string& command) {
    const int status = std::system(command.c_str());
    if (status == -1) {
        return -1;
    }
#if defined(_WIN32)
    return status;
#else
    if (WIFEXITED(status)) {
        return WEXITSTATUS(status);
    }
    if (WIFSIGNALED(status)) {
        return 128 + WTERMSIG(status);
    }
    return status;
#endif
}

} // namespace

CaptureResult capture_photo(const std::filesystem::path& output_path) {
    CaptureResult result;
    result.path = output_path.string();

    const auto parent = output_path.parent_path();
    if (!parent.empty()) {
        std::error_code filesystem_error;
        std::filesystem::create_directories(parent, filesystem_error);
        if (filesystem_error) {
            result.error = "Unable to create camera directory: " + filesystem_error.message();
            return result;
        }
    }

    std::error_code remove_error;
    std::filesystem::remove(output_path, remove_error);

    const auto command =
        "rpicam-still --nopreview --timeout 2s --rotation 180 --encoding jpg --quality 95 "
        "-o " + shell_quote(output_path.string());

    const int exit_code = system_exit_code(command);
    if (exit_code != 0) {
        result.error = "rpicam-still failed with code " + std::to_string(exit_code);
        return result;
    }

    std::error_code file_error;
    const auto file_size = std::filesystem::file_size(output_path, file_error);
    if (file_error || file_size == 0) {
        result.error = "Camera capture produced an empty file";
        return result;
    }

    result.success = true;
    return result;
}

CaptureResult capture_preview_frame(const std::filesystem::path& output_path) {
    CaptureResult result;
    result.path = output_path.string();

    const auto parent = output_path.parent_path();
    if (!parent.empty()) {
        std::error_code filesystem_error;
        std::filesystem::create_directories(parent, filesystem_error);
        if (filesystem_error) {
            result.error = "Unable to create camera directory: " + filesystem_error.message();
            return result;
        }
    }

    std::error_code remove_error;
    std::filesystem::remove(output_path, remove_error);

    const auto command =
        "rpicam-still --nopreview --immediate --rotation 180 --encoding jpg --quality 85 "
        "-o " + shell_quote(output_path.string());

    const int exit_code = system_exit_code(command);
    if (exit_code != 0) {
        result.error = "rpicam-still failed with code " + std::to_string(exit_code);
        return result;
    }

    std::error_code file_error;
    const auto file_size = std::filesystem::file_size(output_path, file_error);
    if (file_error || file_size == 0) {
        result.error = "Camera preview produced an empty file";
        return result;
    }

    result.success = true;
    return result;
}

bool save_rgb565_jpeg(const std::filesystem::path& output_path,
                      const std::vector<uint16_t>& frame,
                      int width,
                      int height,
                      std::string& error) {
    error.clear();
    if (width <= 0 || height <= 0) {
        error = "invalid preview dimensions";
        return false;
    }
    if (frame.size() < static_cast<size_t>(width) * static_cast<size_t>(height)) {
        error = "preview frame is too small";
        return false;
    }

    const auto parent = output_path.parent_path();
    if (!parent.empty()) {
        std::error_code filesystem_error;
        std::filesystem::create_directories(parent, filesystem_error);
        if (filesystem_error) {
            error = "Unable to create camera directory: " + filesystem_error.message();
            return false;
        }
    }

    FILE* output = std::fopen(output_path.c_str(), "wb");
    if (!output) {
        error = "Unable to open output file: " + std::string(std::strerror(errno));
        return false;
    }

    jpeg_compress_struct cinfo{};
    jpeg_error_mgr jerr{};
    cinfo.err = jpeg_std_error(&jerr);
    jpeg_create_compress(&cinfo);
    jpeg_stdio_dest(&cinfo, output);

    cinfo.image_width = static_cast<JDIMENSION>(width);
    cinfo.image_height = static_cast<JDIMENSION>(height);
    cinfo.input_components = 3;
    cinfo.in_color_space = JCS_RGB;

    jpeg_set_defaults(&cinfo);
    jpeg_set_quality(&cinfo, 90, TRUE);
    jpeg_start_compress(&cinfo, TRUE);

    std::vector<unsigned char> row(static_cast<size_t>(width) * 3u);
    while (cinfo.next_scanline < cinfo.image_height) {
        const size_t row_index = static_cast<size_t>(cinfo.next_scanline) * static_cast<size_t>(width);
        for (int x = 0; x < width; ++x) {
            const uint16_t pixel = frame[row_index + static_cast<size_t>(x)];
            const uint8_t r = static_cast<uint8_t>(((pixel >> 11) & 0x1F) << 3);
            const uint8_t g = static_cast<uint8_t>(((pixel >> 5) & 0x3F) << 2);
            const uint8_t b = static_cast<uint8_t>((pixel & 0x1F) << 3);
            const size_t idx = static_cast<size_t>(x) * 3u;
            row[idx + 0] = r;
            row[idx + 1] = g;
            row[idx + 2] = b;
        }
        JSAMPROW row_ptr = row.data();
        jpeg_write_scanlines(&cinfo, &row_ptr, 1);
    }

    jpeg_finish_compress(&cinfo);
    jpeg_destroy_compress(&cinfo);
    std::fclose(output);

    std::error_code file_error;
    const auto file_size = std::filesystem::file_size(output_path, file_error);
    if (file_error || file_size == 0) {
        error = "JPEG output was not created";
        return false;
    }

    return true;
}

} // namespace platform::camera
