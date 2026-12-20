/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstdint>
#include <string_view>
#include <vector>

namespace app {

struct AudioSpectrum;

enum class ScreensaverAnimation {
    None,
    Scope,
    Rain,
    Orbit,
    Pulse,
    Crt,
    Tetriminos,
    Plasma,
    Fractal,
};

constexpr int kScreensaverAnimationWidth = 320;
constexpr int kScreensaverAnimationHeight = 170;

bool is_procedural_screensaver_mode(std::string_view mode);
ScreensaverAnimation screensaver_animation_from_mode(std::string_view mode);
void render_screensaver_animation(ScreensaverAnimation animation,
                                  std::vector<std::uint16_t>& pixels,
                                  float seconds,
                                  const AudioSpectrum* audio = nullptr,
                                  bool chat_scope_eyes = false);

} // namespace app
