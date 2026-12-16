/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstddef>
#include <cstdint>
#include <string_view>
#include <vector>

namespace app {

enum class ImageFilter : std::uint8_t {
    Original = 0,
    Solarize,
    NeonEdge,
    Thermal,
    Comic,
    GameBoy,
    Vhs,
    Glitch,
    Noir,
    Bloom,
    Count,
};

inline constexpr std::size_t kImageFilterCount = static_cast<std::size_t>(ImageFilter::Count);

std::string_view image_filter_id(ImageFilter filter);
std::string_view image_filter_label(ImageFilter filter);
ImageFilter image_filter_from_id(std::string_view id);
ImageFilter image_filter_from_index(std::size_t index);
std::size_t image_filter_index(ImageFilter filter);
ImageFilter step_image_filter(ImageFilter filter, int direction);

void apply_image_filter_rgb565(std::vector<std::uint16_t>& pixels,
                               int width,
                               int height,
                               ImageFilter filter,
                               std::uint32_t frame_seed = 0);

} // namespace app
