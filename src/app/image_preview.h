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

namespace app {

// Decodes an image and writes a letterboxed BGRA8888 raw buffer sized canvas_width x canvas_height.
bool render_letterboxed_preview(const std::filesystem::path& input_image,
                                const std::filesystem::path& output_raw,
                                int canvas_width,
                                int canvas_height,
                                std::vector<uint8_t>& buffer,
                                std::string& error);

} // namespace app
