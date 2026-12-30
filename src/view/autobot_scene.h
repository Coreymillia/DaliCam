/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstdint>
#include <string_view>

namespace view {

constexpr int kAutoBotSceneWidth = 320;
constexpr int kAutoBotSceneHeight = 140;

std::uint32_t autobot_mood_color(std::string_view mood);

void render_autobot_scene(std::uint8_t* buffer,
                          int width,
                          int height,
                          double seconds,
                          std::string_view mood,
                          bool talking,
                          bool blink,
                          std::string_view icon_kind,
                          bool weather_valid);

} // namespace view
