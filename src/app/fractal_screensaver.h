/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstdint>
#include <vector>

namespace app {

class FractalScreensaver {
public:
    void reset();
    bool render(std::vector<std::uint16_t>& pixels, float seconds);

private:
    bool initialized_{false};
    float last_seconds_{-1.0f};
    float frame_accumulator_{0.0f};
    double center_x_{-0.743643887037151};
    double center_y_{0.13182590420533};
    double scale_{0.065};
    std::vector<std::uint16_t> internal_pixels_;
};

} // namespace app
