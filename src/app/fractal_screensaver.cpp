/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#include "fractal_screensaver.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>

namespace app {
namespace {

constexpr int kWidth = 320;
constexpr int kHeight = 170;
constexpr int kInternalWidth = 192;
constexpr int kInternalHeight = 102;
constexpr float kFrameInterval = 1.0f / 12.0f;
constexpr double kZoomSpeed = 0.085;
constexpr double kInitialScale = 0.065;
constexpr double kMinScale = 1.0e-11;
constexpr double kInitialCenterX = -0.743643887037151;
constexpr double kInitialCenterY = 0.13182590420533;
constexpr double kMaxMagnitudeSquared = 4.0;
constexpr int kBaseIterations = 72;
constexpr int kMaxExtraIterations = 64;

struct ColorStop {
    float position;
    int r;
    int g;
    int b;
};

constexpr std::array<ColorStop, 10> kColorStops{{
    {0.00f, 3, 5, 16},
    {0.12f, 10, 26, 68},
    {0.26f, 22, 80, 150},
    {0.40f, 45, 165, 200},
    {0.53f, 135, 225, 205},
    {0.65f, 245, 235, 170},
    {0.76f, 255, 165, 75},
    {0.86f, 165, 55, 125},
    {0.95f, 45, 18, 70},
    {1.00f, 3, 5, 16},
}};

std::uint16_t rgb565(int r, int g, int b) {
    r = std::clamp(r, 0, 255);
    g = std::clamp(g, 0, 255);
    b = std::clamp(b, 0, 255);
    return static_cast<std::uint16_t>(((r & 0xF8) << 8) |
                                      ((g & 0xFC) << 3) |
                                      (b >> 3));
}

std::uint16_t blend_rgb565(std::uint16_t a,
                           std::uint16_t b,
                           std::uint16_t c,
                           std::uint16_t d,
                           float wx,
                           float wy) {
    const auto channel = [&](int shift, int bits, float x_weight, float y_weight) {
        const float scale = static_cast<float>((1 << bits) - 1);
        const float av = static_cast<float>((a >> shift) & ((1 << bits) - 1)) / scale;
        const float bv = static_cast<float>((b >> shift) & ((1 << bits) - 1)) / scale;
        const float cv = static_cast<float>((c >> shift) & ((1 << bits) - 1)) / scale;
        const float dv = static_cast<float>((d >> shift) & ((1 << bits) - 1)) / scale;
        const float top = av + (bv - av) * x_weight;
        const float bottom = cv + (dv - cv) * x_weight;
        return static_cast<int>(std::lround((top + (bottom - top) * y_weight) * scale));
    };
    const int red = channel(11, 5, wx, wy);
    const int green = channel(5, 6, wx, wy);
    const int blue = channel(0, 5, wx, wy);
    return static_cast<std::uint16_t>(((red & 0x1F) << 11) |
                                      ((green & 0x3F) << 5) |
                                      (blue & 0x1F));
}

const std::array<std::uint16_t, 256>& fractal_palette() {
    static const std::array<std::uint16_t, 256> palette = []() {
        std::array<std::uint16_t, 256> values{};
        for (int i = 0; i < 256; ++i) {
            const float t = static_cast<float>(i) / 256.0f;
            std::size_t segment = 0;
            while (segment + 2 < kColorStops.size() &&
                   t >= kColorStops[segment + 1].position) {
                ++segment;
            }
            const auto& a = kColorStops[segment];
            const auto& b = kColorStops[segment + 1];
            const float span = std::max(0.0001f, b.position - a.position);
            const float local = std::clamp((t - a.position) / span, 0.0f, 1.0f);
            values[static_cast<std::size_t>(i)] = rgb565(
                static_cast<int>(static_cast<float>(a.r) +
                                 (static_cast<float>(b.r) - a.r) * local + 0.5f),
                static_cast<int>(static_cast<float>(a.g) +
                                 (static_cast<float>(b.g) - a.g) * local + 0.5f),
                static_cast<int>(static_cast<float>(a.b) +
                                 (static_cast<float>(b.b) - a.b) * local + 0.5f));
        }
        return values;
    }();
    return palette;
}

} // namespace

void FractalScreensaver::reset() {
    center_x_ = kInitialCenterX;
    center_y_ = kInitialCenterY;
    scale_ = kInitialScale;
    last_seconds_ = -1.0f;
    frame_accumulator_ = 0.0f;
    initialized_ = true;
}

bool FractalScreensaver::render(std::vector<std::uint16_t>& pixels, float seconds) {
    if (!initialized_ || seconds < last_seconds_ - 0.05f || scale_ < kMinScale) {
        reset();
    }
    const float dt =
        last_seconds_ < 0.0f ? 0.0f : std::clamp(seconds - last_seconds_, 0.0f, 0.25f);
    last_seconds_ = seconds;
    scale_ *= std::exp(-kZoomSpeed * static_cast<double>(dt));
    if (scale_ < kMinScale) {
        scale_ = kInitialScale;
    }

    frame_accumulator_ += dt;
    const bool first_frame = frame_accumulator_ == dt && dt == 0.0f;
    if (!first_frame && frame_accumulator_ < kFrameInterval) {
        return false;
    }
    frame_accumulator_ = std::fmod(frame_accumulator_, kFrameInterval);

    if (pixels.size() < static_cast<std::size_t>(kWidth) * static_cast<std::size_t>(kHeight)) {
        return false;
    }

    const double aspect = static_cast<double>(kWidth) / static_cast<double>(kHeight);
    const double width = scale_ * aspect;
    const double height = scale_;
    const double min_x = center_x_ - width * 0.5;
    const double min_y = center_y_ - height * 0.5;
    const int depth = static_cast<int>(std::log2(
        std::max(1.0, kInitialScale / std::max(kMinScale, scale_))));
    const int max_iterations = kBaseIterations + std::clamp(depth * 6, 0, kMaxExtraIterations);
    const auto& palette = fractal_palette();
    const int palette_shift = static_cast<int>(seconds * 6.0f) & 255;
    internal_pixels_.resize(static_cast<std::size_t>(kInternalWidth) *
                            static_cast<std::size_t>(kInternalHeight));

    for (int iy = 0; iy < kInternalHeight; ++iy) {
        const double ci = min_y + (static_cast<double>(iy) + 0.5) /
                                     static_cast<double>(kInternalHeight) * height;
        for (int ix = 0; ix < kInternalWidth; ++ix) {
            const double cr = min_x + (static_cast<double>(ix) + 0.5) /
                                         static_cast<double>(kInternalWidth) * width;
            double zr = 0.0;
            double zi = 0.0;
            double zr2 = 0.0;
            double zi2 = 0.0;
            int iteration = 0;
            while (iteration < max_iterations && zr2 + zi2 <= kMaxMagnitudeSquared) {
                zi = 2.0 * zr * zi + ci;
                zr = zr2 - zi2 + cr;
                zr2 = zr * zr;
                zi2 = zi * zi;
                ++iteration;
            }

            std::uint16_t color;
            if (iteration >= max_iterations) {
                color = 0x0000;
            }
            else {
                const double magnitude = std::sqrt(zr2 + zi2);
                double smooth = static_cast<double>(iteration);
                if (magnitude > 1.0) {
                    const double log_zn = std::log(magnitude);
                    const double nu = std::log(log_zn / std::log(2.0)) / std::log(2.0);
                    if (std::isfinite(nu) && nu < 50.0 && nu > -50.0) {
                        smooth = static_cast<double>(iteration) + 1.0 - nu;
                    }
                }
                int index = static_cast<int>(smooth * 7.0) + palette_shift;
                index &= 255;
                color = palette[static_cast<std::size_t>(index)];
            }

            internal_pixels_[static_cast<std::size_t>(iy * kInternalWidth + ix)] = color;
        }
    }

    // Bilinear upsample the internal render to the full 320x170 canvas.
    constexpr float kScaleX = static_cast<float>(kWidth) / static_cast<float>(kInternalWidth);
    constexpr float kScaleY = static_cast<float>(kHeight) / static_cast<float>(kInternalHeight);
    for (int oy = 0; oy < kHeight; ++oy) {
        const float sy = (static_cast<float>(oy) + 0.5f) / kScaleY - 0.5f;
        const int y0 = static_cast<int>(std::floor(sy));
        const float wy = sy - static_cast<float>(y0);
        const int cy0 = std::clamp(y0, 0, kInternalHeight - 1);
        const int cy1 = std::clamp(y0 + 1, 0, kInternalHeight - 1);
        for (int ox = 0; ox < kWidth; ++ox) {
            const float sx = (static_cast<float>(ox) + 0.5f) / kScaleX - 0.5f;
            const int x0 = static_cast<int>(std::floor(sx));
            const float wx = sx - static_cast<float>(x0);
            const int cx0 = std::clamp(x0, 0, kInternalWidth - 1);
            const int cx1 = std::clamp(x0 + 1, 0, kInternalWidth - 1);
            const auto top_left = internal_pixels_[static_cast<std::size_t>(cy0 * kInternalWidth + cx0)];
            const auto top_right = internal_pixels_[static_cast<std::size_t>(cy0 * kInternalWidth + cx1)];
            const auto bottom_left = internal_pixels_[static_cast<std::size_t>(cy1 * kInternalWidth + cx0)];
            const auto bottom_right = internal_pixels_[static_cast<std::size_t>(cy1 * kInternalWidth + cx1)];
            pixels[static_cast<std::size_t>(oy * kWidth + ox)] =
                blend_rgb565(top_left, top_right, bottom_left, bottom_right, wx, wy);
        }
    }
    return true;
}

} // namespace app
