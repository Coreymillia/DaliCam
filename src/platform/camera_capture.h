/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace platform::camera {

struct CaptureResult {
    bool success{false};
    std::string path;
    std::string error;
};

CaptureResult capture_photo(const std::filesystem::path& output_path);
CaptureResult capture_preview_frame(const std::filesystem::path& output_path);
bool save_rgb565_jpeg(const std::filesystem::path& output_path,
                      const std::vector<uint16_t>& frame,
                      int width,
                      int height,
                      std::string& error);

} // namespace platform::camera
