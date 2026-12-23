/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 *
 * Procedural screensaver drawing routines adapted from OTRZero's
 * Scope, Rain, Orbit, Pulse, and CRT screensaver effects.
 */

#include "screensaver_animations.h"

#include "audio_reactor.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdlib>

namespace app {
namespace {

constexpr int kScreenWidth = kScreensaverAnimationWidth;
constexpr int kScreenHeight = kScreensaverAnimationHeight;

struct ThemeColors {
    std::uint32_t background;
    std::uint32_t accent;
    std::uint32_t text;
    std::uint32_t subdued;
};

constexpr ThemeColors kTheme{
    0x18110d,
    0xd8a24a,
    0xf4e7cf,
    0xc0a17c,
};

struct ScreenRgb {
    int r{0};
    int g{0};
    int b{0};
};

ScreenRgb rgb_from_hex(std::uint32_t hex) {
    return {
        static_cast<int>((hex >> 16) & 0xFFu),
        static_cast<int>((hex >> 8) & 0xFFu),
        static_cast<int>(hex & 0xFFu),
    };
}

ScreenRgb scale_rgb(const ScreenRgb& color, float factor) {
    const auto clamp_channel = [](float value) {
        return static_cast<int>(std::clamp(value, 0.0f, 255.0f) + 0.5f);
    };
    return {
        clamp_channel(static_cast<float>(color.r) * factor),
        clamp_channel(static_cast<float>(color.g) * factor),
        clamp_channel(static_cast<float>(color.b) * factor),
    };
}

std::uint16_t to_rgb565(const ScreenRgb& color) {
    return static_cast<std::uint16_t>(
        ((color.r & 0xF8) << 8) | ((color.g & 0xFC) << 3) | (color.b >> 3));
}

std::uint16_t scaled_color565(const ScreenRgb& color, float factor) {
    return to_rgb565(scale_rgb(color, factor));
}

float hash01(int seed) {
    const float value =
        std::sin(static_cast<float>(seed) * 12.9898f + 78.233f) * 43758.5453f;
    return value - std::floor(value);
}

float triangle_wave(float value) {
    float wrapped = std::fmod(value, 2.0f);
    if (wrapped < 0.0f) {
        wrapped += 2.0f;
    }
    return wrapped < 1.0f ? wrapped : 2.0f - wrapped;
}

void put_pixel(std::uint16_t* pixels, int x, int y, std::uint16_t color) {
    if (static_cast<unsigned int>(x) < static_cast<unsigned int>(kScreenWidth) &&
        static_cast<unsigned int>(y) < static_cast<unsigned int>(kScreenHeight)) {
        pixels[y * kScreenWidth + x] = color;
    }
}

void draw_line(std::uint16_t* pixels,
               int x0,
               int y0,
               int x1,
               int y1,
               std::uint16_t color) {
    const int dx = std::abs(x1 - x0);
    const int dy = -std::abs(y1 - y0);
    const int sx = x0 < x1 ? 1 : -1;
    const int sy = y0 < y1 ? 1 : -1;
    int error = dx + dy;

    while (true) {
        put_pixel(pixels, x0, y0, color);
        if (x0 == x1 && y0 == y1) {
            break;
        }
        const int e2 = 2 * error;
        if (e2 >= dy) {
            error += dy;
            x0 += sx;
        }
        if (e2 <= dx) {
            error += dx;
            y0 += sy;
        }
    }
}

void draw_filled_rect(std::uint16_t* pixels,
                      int x,
                      int y,
                      int w,
                      int h,
                      std::uint16_t color) {
    for (int yy = y; yy < y + h; ++yy) {
        for (int xx = x; xx < x + w; ++xx) {
            put_pixel(pixels, xx, yy, color);
        }
    }
}

void draw_ellipse_outline(std::uint16_t* pixels,
                          int cx,
                          int cy,
                          int rx,
                          int ry,
                          std::uint16_t color) {
    constexpr float kPi = 3.14159265f;
    const int steps = std::max(64, static_cast<int>(static_cast<float>(std::max(rx, ry)) * 6.0f));
    for (int i = 0; i < steps; ++i) {
        const float angle = (static_cast<float>(i) / static_cast<float>(steps)) * 2.0f * kPi;
        const int x = cx + static_cast<int>(std::cos(angle) * static_cast<float>(rx));
        const int y = cy + static_cast<int>(std::sin(angle) * static_cast<float>(ry));
        put_pixel(pixels, x, y, color);
    }
}

void draw_filled_ellipse(std::uint16_t* pixels,
                         int cx,
                         int cy,
                         int rx,
                         int ry,
                         std::uint16_t color) {
    if (rx <= 0 || ry <= 0) {
        return;
    }
    for (int dy = -ry; dy <= ry; ++dy) {
        const float normalized = static_cast<float>(dy) / static_cast<float>(ry);
        const float inside = 1.0f - normalized * normalized;
        if (inside < 0.0f) {
            continue;
        }
        const int span = static_cast<int>(std::sqrt(inside) * static_cast<float>(rx));
        draw_line(pixels, cx - span, cy + dy, cx + span, cy + dy, color);
    }
}

void fill_screen(std::uint16_t* pixels, std::uint16_t color) {
    std::fill(pixels, pixels + kScreenWidth * kScreenHeight, color);
}

void draw_scope(std::uint16_t* pixels,
                const ThemeColors& theme,
                float seconds,
                const AudioSpectrum* audio) {
    const ScreenRgb bg = rgb_from_hex(theme.background);
    const ScreenRgb accent = rgb_from_hex(theme.accent);
    const ScreenRgb text = rgb_from_hex(theme.text);
    const ScreenRgb subdued = rgb_from_hex(theme.subdued);
    fill_screen(pixels, to_rgb565(bg));

    const std::uint16_t grid_color = scaled_color565(subdued, 0.18f);
    for (int y = 20; y < kScreenHeight; y += 20) {
        draw_line(pixels, 0, y, kScreenWidth - 1, y, grid_color);
    }
    for (int x = 40; x < kScreenWidth; x += 40) {
        draw_line(pixels, x, 0, x, kScreenHeight - 1, grid_color);
    }

    const int base_y = kScreenHeight / 2;
    draw_line(pixels,
              0,
              base_y,
              kScreenWidth - 1,
              base_y,
              scaled_color565(subdued, 0.45f));

    const bool live = audio != nullptr && audio->active && audio->level > 0.02f;
    if (live) {
        const std::uint16_t main_color = to_rgb565(accent);
        const std::uint16_t glow_color = scaled_color565(accent, 0.30f);
        const float amplitude = static_cast<float>(kScreenHeight) * 0.42f;
        int prev_y = base_y;
        for (int x = 0; x < kScreenWidth; ++x) {
            const float t = static_cast<float>(x) / static_cast<float>(kScreenWidth - 1);
            const float ft = t * static_cast<float>(kAudioWaveformPoints - 1);
            const std::size_t i0 = static_cast<std::size_t>(ft);
            const std::size_t i1 = std::min(i0 + 1, kAudioWaveformPoints - 1);
            const float frac = ft - static_cast<float>(i0);
            const float sample =
                audio->waveform[i0] * (1.0f - frac) + audio->waveform[i1] * frac;
            const int y = std::clamp(
                static_cast<int>(std::lround(static_cast<float>(base_y) - sample * amplitude)),
                1,
                kScreenHeight - 2);
            if (x > 0) {
                draw_line(pixels, x - 1, prev_y, x, y, main_color);
                draw_line(pixels, x - 1, prev_y - 1, x, y - 1, glow_color);
                draw_line(pixels, x - 1, prev_y + 1, x, y + 1, glow_color);
            }
            else {
                put_pixel(pixels, x, y, main_color);
                put_pixel(pixels, x, y - 1, glow_color);
                put_pixel(pixels, x, y + 1, glow_color);
            }
            prev_y = y;
        }
    }
    else {
        struct WaveLayer {
            float amplitude;
            float cycles;
            float speed;
            float phase;
            ScreenRgb color;
        };
        const std::array<WaveLayer, 3> layers{{
            {68.0f, 1.25f, 1.7f, 0.0f, accent},
            {44.0f, 2.1f, -2.2f, 1.3f, text},
            {26.0f, 3.1f, 2.8f, 2.6f, subdued},
        }};

        constexpr float kPi = 3.14159265f;
        for (const WaveLayer& layer : layers) {
            const std::uint16_t main_color = to_rgb565(layer.color);
            const std::uint16_t glow_color = scaled_color565(layer.color, 0.28f);
            int prev_y = base_y;
            for (int x = 0; x < kScreenWidth; ++x) {
                const float t = static_cast<float>(x) / static_cast<float>(kScreenWidth - 1);
                const float modulation =
                    0.72f + 0.28f * std::sin(seconds * 0.8f + t * 6.0f + layer.phase);
                const float primary =
                    std::sin(t * 2.0f * kPi * layer.cycles + seconds * layer.speed + layer.phase);
                const float secondary =
                    std::sin(t * 2.0f * kPi * layer.cycles * 0.5f - seconds * layer.speed * 0.6f);
                const float y_value = static_cast<float>(base_y) +
                                      primary * layer.amplitude * modulation +
                                      secondary * layer.amplitude * 0.16f;
                const int y =
                    std::clamp(static_cast<int>(std::lround(y_value)), 1, kScreenHeight - 2);
                if (x > 0) {
                    draw_line(pixels, x - 1, prev_y, x, y, main_color);
                    draw_line(pixels, x - 1, prev_y - 1, x, y - 1, glow_color);
                    draw_line(pixels, x - 1, prev_y + 1, x, y + 1, glow_color);
                }
                else {
                    put_pixel(pixels, x, y, main_color);
                    put_pixel(pixels, x, y - 1, glow_color);
                    put_pixel(pixels, x, y + 1, glow_color);
                }
                prev_y = y;
            }
        }
    }

    const int sweep_x =
        static_cast<int>(std::fmod(seconds * 78.0f, static_cast<float>(kScreenWidth)));
    draw_line(pixels, sweep_x, 0, sweep_x, kScreenHeight - 1, scaled_color565(accent, 0.18f));
    if (sweep_x + 1 < kScreenWidth) {
        draw_line(pixels,
                  sweep_x + 1,
                  0,
                  sweep_x + 1,
                  kScreenHeight - 1,
                  scaled_color565(accent, 0.09f));
    }
}

void draw_rain(std::uint16_t* pixels, const ThemeColors& theme, float seconds) {
    const ScreenRgb bg = rgb_from_hex(theme.background);
    const ScreenRgb accent = rgb_from_hex(theme.accent);
    const ScreenRgb text = rgb_from_hex(theme.text);
    fill_screen(pixels, to_rgb565(bg));

    constexpr int kColumns = 32;
    for (int column = 0; column < kColumns; ++column) {
        const float h1 = hash01(column * 13 + 1);
        const float h2 = hash01(column * 7 + 3);
        const float h3 = hash01(column * 5 + 5);
        const int x = column * 10 + static_cast<int>(h1 * 5.0f);
        const int width = h1 > 0.55f ? 2 : 1;
        const float speed = 22.0f + h2 * 52.0f;
        const float trail_length = 12.0f + h1 * 32.0f;
        const float range = static_cast<float>(kScreenHeight) + trail_length;
        const float head_y =
            std::fmod(seconds * speed + h3 * range, range) - trail_length;
        const int trail_pixels = static_cast<int>(trail_length);

        for (int step = 0; step < trail_pixels; ++step) {
            const int y = static_cast<int>(head_y) - step;
            if (y < 0 || y >= kScreenHeight) {
                continue;
            }
            const float ratio = 1.0f - (static_cast<float>(step) / trail_length);
            ScreenRgb color;
            if (step == 0) {
                color = scale_rgb(text, 0.95f);
            }
            else if (step < 3) {
                color = scale_rgb(accent, 0.8f);
            }
            else {
                color = scale_rgb(accent, 0.08f + ratio * ratio * 0.7f);
            }
            const std::uint16_t color565 = to_rgb565(color);
            put_pixel(pixels, x, y, color565);
            if (width > 1) {
                put_pixel(pixels, x + 1, y, color565);
            }
        }
    }
}

void draw_rounded_rect_filled(std::uint16_t* pixels,
                              int x,
                              int y,
                              int w,
                              int h,
                              int radius,
                              std::uint16_t color) {
    if (w <= 0 || h <= 0) {
        return;
    }
    const int r = std::clamp(radius, 0, std::min(w, h) / 2);
    for (int yy = 0; yy < h; ++yy) {
        int dy = 0;
        if (yy < r) {
            dy = r - yy;
        }
        else if (yy >= h - r) {
            dy = yy - (h - 1 - r);
        }
        int inset = 0;
        if (dy > 0) {
            const float remaining =
                static_cast<float>(r * r - dy * dy);
            const float span = remaining > 0.0f ? std::sqrt(remaining) : 0.0f;
            inset = std::max(0, r - static_cast<int>(std::lround(span)));
        }
        if (inset * 2 >= w) {
            continue;
        }
        draw_line(pixels, x + inset, y + yy, x + w - 1 - inset, y + yy, color);
    }
}

constexpr std::array<std::array<std::uint8_t, 7>, 16> kMatrixGlyphs = {{
    {{0x0E, 0x11, 0x01, 0x02, 0x04, 0x08, 0x1F}},
    {{0x1F, 0x11, 0x11, 0x1F, 0x11, 0x11, 0x1F}},
    {{0x04, 0x0E, 0x15, 0x04, 0x0A, 0x11, 0x11}},
    {{0x1F, 0x01, 0x02, 0x04, 0x08, 0x10, 0x1F}},
    {{0x11, 0x1F, 0x15, 0x11, 0x11, 0x0A, 0x04}},
    {{0x0A, 0x1F, 0x1F, 0x0E, 0x04, 0x04, 0x00}},
    {{0x1F, 0x11, 0x01, 0x02, 0x04, 0x04, 0x04}},
    {{0x0E, 0x11, 0x11, 0x0E, 0x11, 0x11, 0x0E}},
    {{0x04, 0x0E, 0x15, 0x15, 0x0E, 0x04, 0x00}},
    {{0x1F, 0x04, 0x04, 0x04, 0x04, 0x04, 0x1F}},
    {{0x11, 0x11, 0x0A, 0x04, 0x0A, 0x11, 0x11}},
    {{0x1F, 0x00, 0x0E, 0x00, 0x0E, 0x00, 0x1F}},
    {{0x15, 0x15, 0x0E, 0x04, 0x0E, 0x15, 0x15}},
    {{0x0E, 0x11, 0x10, 0x1E, 0x10, 0x11, 0x0E}},
    {{0x1F, 0x10, 0x1E, 0x10, 0x10, 0x10, 0x1F}},
    {{0x11, 0x0A, 0x04, 0x1F, 0x04, 0x0A, 0x11}},
}};

void draw_matrix_glyph(std::uint16_t* pixels,
                       int x,
                       int y,
                       int glyph_index,
                       std::uint16_t color) {
    const auto& glyph =
        kMatrixGlyphs[static_cast<std::size_t>(glyph_index) % kMatrixGlyphs.size()];
    for (int row = 0; row < 7; ++row) {
        const std::uint8_t bits = glyph[static_cast<std::size_t>(row)];
        for (int column = 0; column < 5; ++column) {
            if ((bits & (1u << (4 - column))) != 0u) {
                put_pixel(pixels, x + column, y + row, color);
            }
        }
    }
}

void draw_matrix(std::uint16_t* pixels,
                 std::uint32_t background_hex,
                 std::uint32_t trail_hex,
                 std::uint32_t head_hex,
                 float seconds,
                 const AudioSpectrum* audio,
                 bool reactive) {
    const ScreenRgb background = rgb_from_hex(background_hex);
    const ScreenRgb trail = rgb_from_hex(trail_hex);
    const ScreenRgb head = rgb_from_hex(head_hex);
    fill_screen(pixels, to_rgb565(background));

    constexpr int kCellWidth = 6;
    constexpr int kCellHeight = 8;
    constexpr int kColumns = kScreenWidth / kCellWidth;
    constexpr int kRows = kScreenHeight / kCellHeight;

    const float level =
        reactive && audio ? std::clamp(audio->level, 0.0f, 1.0f) : 0.0f;
    const bool live = reactive && audio && audio->active && level > 0.02f;

    for (int column = 0; column < kColumns; ++column) {
        const float h1 = hash01(column * 13 + 1);
        const float h2 = hash01(column * 7 + 3);
        const float h3 = hash01(column * 5 + 5);
        const float band = reactive && audio
                               ? std::clamp(audio->bands[static_cast<std::size_t>(column) %
                                                        kAudioBandCount],
                                            0.0f,
                                            1.0f)
                               : 0.0f;
        const float speed = 4.5f + h2 * 8.0f;
        float trail_length = 8.0f + h3 * 12.0f;
        if (reactive) {
            trail_length += band * 7.0f + level * 3.0f;
        }
        const float range = static_cast<float>(kRows) + trail_length;
        const float head_position =
            std::fmod(seconds * speed + h1 * range, range);
        const int head_row = static_cast<int>(std::floor(head_position));
        const int trail_cells = std::max(1, static_cast<int>(trail_length));
        const float column_gain =
            reactive ? (0.72f + 0.34f * band + (live ? 0.22f * level : 0.0f)) : 1.0f;
        const int x = column * kCellWidth;

        for (int step = 0; step < trail_cells; ++step) {
            const int row = head_row - step;
            if (row < 0 || row >= kRows) {
                continue;
            }
            const float ratio = 1.0f - static_cast<float>(step) / trail_length;
            ScreenRgb color;
            float brightness = 1.0f;
            if (step == 0) {
                color = head;
                brightness = 0.92f + (live ? 0.08f * level : 0.0f);
            }
            else if (step < 3) {
                color = trail;
                brightness = 0.78f + ratio * 0.2f;
            }
            else {
                color = trail;
                brightness = 0.10f + ratio * ratio * 0.66f;
            }
            const std::uint16_t color565 =
                scaled_color565(color, brightness * column_gain);
            const float mutation_rate = 1.6f + h2 * 2.4f;
            const int tick = static_cast<int>(
                std::floor(seconds * mutation_rate + h1 * 9.0f + h3 * 5.0f));
            const int glyph = (column * 7 + row * 13 + tick * 5) %
                              static_cast<int>(kMatrixGlyphs.size());
            draw_matrix_glyph(pixels,
                              x,
                              row * kCellHeight,
                              glyph,
                              color565);
        }
    }
}

struct FaceEmotion {
    float smile;
    float brow_left;
    float brow_right;
    float brow_tilt;
    float eye_open;
    float gaze_x;
    float gaze_y;
    float pupil_scale;
    float wave_amp;
};

constexpr std::array<FaceEmotion, 6> kFaceEmotions = {{
    // Calm
    {4.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 1.0f, 1.0f},
    // Happy
    {7.5f, 1.5f, 1.5f, 0.4f, 0.9f, 0.0f, 0.0f, 1.0f, 1.25f},
    // Curious
    {1.5f, 4.5f, 0.5f, 0.8f, 1.12f, 4.0f, -1.0f, 1.05f, 0.9f},
    // Surprised
    {0.0f, 5.0f, 5.0f, 0.5f, 1.28f, 0.0f, -1.0f, 0.8f, 0.55f},
    // Sleepy
    {2.5f, -1.0f, -1.0f, -0.4f, 0.52f, 0.0f, 2.0f, 1.15f, 0.7f},
    // Grumpy
    {-4.5f, -2.0f, -2.0f, -2.0f, 0.82f, 0.0f, 1.0f, 1.0f, 0.75f},
}};

float lerp_float(float from, float to, float amount) {
    return from + (to - from) * amount;
}

void draw_jitter_bot(std::uint16_t* pixels, float seconds, const AudioSpectrum* audio) {
    const ScreenRgb background{8, 7, 5};
    const ScreenRgb shell{44, 32, 20};
    const ScreenRgb shell_edge{88, 64, 38};
    const ScreenRgb accent{216, 162, 74};
    const ScreenRgb screen_background{9, 14, 11};
    const ScreenRgb phosphor{244, 231, 207};
    fill_screen(pixels, to_rgb565(background));

    const float level = audio ? std::clamp(audio->level, 0.0f, 1.0f) : 0.0f;
    const bool live = audio && audio->active && level > 0.02f;

    // Blend between idle emotions so expression changes do not snap.
    constexpr float kEmotionDuration = 6.5f;
    constexpr float kEmotionBlend = 1.0f;
    const float emotion_clock =
        std::fmod(seconds, kEmotionDuration * static_cast<float>(kFaceEmotions.size()));
    const int emotion_index =
        static_cast<int>(emotion_clock / kEmotionDuration) %
        static_cast<int>(kFaceEmotions.size());
    const int previous_index =
        (emotion_index + static_cast<int>(kFaceEmotions.size()) - 1) %
        static_cast<int>(kFaceEmotions.size());
    const float emotion_local = std::fmod(emotion_clock, kEmotionDuration);
    const float blend = std::clamp(emotion_local / kEmotionBlend, 0.0f, 1.0f);
    const float smooth_blend = blend * blend * (3.0f - 2.0f * blend);
    const auto& from = kFaceEmotions[static_cast<std::size_t>(previous_index)];
    const auto& to = kFaceEmotions[static_cast<std::size_t>(emotion_index)];
    const FaceEmotion emotion{
        lerp_float(from.smile, to.smile, smooth_blend),
        lerp_float(from.brow_left, to.brow_left, smooth_blend),
        lerp_float(from.brow_right, to.brow_right, smooth_blend),
        lerp_float(from.brow_tilt, to.brow_tilt, smooth_blend),
        lerp_float(from.eye_open, to.eye_open, smooth_blend),
        lerp_float(from.gaze_x, to.gaze_x, smooth_blend),
        lerp_float(from.gaze_y, to.gaze_y, smooth_blend),
        lerp_float(from.pupil_scale, to.pupil_scale, smooth_blend),
        lerp_float(from.wave_amp, to.wave_amp, smooth_blend),
    };

    // CRT monitor silhouette with a small antenna and feet.
    draw_line(pixels, 160, 24, 160, 13, scaled_color565(shell_edge, 0.9f));
    const float led_pulse = live
                                ? 0.55f + 0.45f * level
                                : 0.35f + 0.35f * (0.5f + 0.5f * std::sin(seconds * 1.8f));
    draw_filled_ellipse(pixels, 160, 11, 2, 2, scaled_color565(accent, led_pulse));
    draw_filled_rect(pixels, 96, 151, 36, 6, scaled_color565(shell, 1.05f));
    draw_filled_rect(pixels, 188, 151, 36, 6, scaled_color565(shell, 1.05f));
    draw_rounded_rect_filled(pixels, 60, 24, 200, 128, 16, to_rgb565(shell));
    draw_rounded_rect_filled(pixels, 63, 27, 194, 122, 14, scaled_color565(shell, 1.12f));
    draw_rounded_rect_filled(pixels, 74, 36, 172, 106, 10, scaled_color565(accent, 0.62f));
    draw_rounded_rect_filled(pixels, 77, 39, 166, 100, 8, to_rgb565(screen_background));
    draw_filled_ellipse(pixels, 251, 142, 2, 2, scaled_color565(accent, live ? 0.9f : 0.55f));

    // Faint CRT scanlines inside the screen.
    const std::uint16_t scanline = scaled_color565(accent, 0.07f);
    for (int y = 41; y < 139; y += 4) {
        draw_line(pixels, 79, y, 240, y, scanline);
    }

    const float blink_cycle = std::fmod(seconds, 4.2f);
    float blink = 0.0f;
    if (blink_cycle > 3.92f) {
        const float t = (blink_cycle - 3.92f) / 0.28f;
        blink = std::sin(std::clamp(t, 0.0f, 1.0f) * 3.14159265f);
    }
    const float open_scale =
        emotion.eye_open * (1.0f - blink * 0.92f) * (1.0f + 0.12f * level);
    const float gaze_x = emotion.gaze_x + std::sin(seconds * 0.42f) * 3.2f +
                         std::sin(seconds * 1.7f) * 0.6f +
                         (live ? std::sin(seconds * 7.5f) * 1.2f * level : 0.0f);
    const float gaze_y =
        emotion.gaze_y + std::sin(seconds * 0.31f) * 1.4f - 1.0f * level;

    constexpr int kEyeY = 79;
    for (int eye = 0; eye < 2; ++eye) {
        const int cx = eye == 0 ? 125 : 195;
        const int rx = 14;
        const int ry = std::max(1, static_cast<int>(std::lround(10.5f * open_scale)));
        const int halo = 3;
        draw_filled_ellipse(pixels,
                            cx,
                            kEyeY,
                            rx + halo,
                            ry + halo,
                            scaled_color565(accent, 0.16f + 0.22f * level));
        if (ry > 2) {
            draw_filled_ellipse(pixels,
                                cx,
                                kEyeY,
                                rx,
                                ry,
                                scaled_color565(phosphor, 0.86f + 0.14f * level));
            const int pupil_rx = std::max(
                2,
                static_cast<int>(std::lround(static_cast<float>(rx) / 3.0f * emotion.pupil_scale)));
            const int pupil_ry = std::max(
                2,
                static_cast<int>(std::lround(ry * 0.56f * emotion.pupil_scale)));
            const int max_dx = std::max(0, rx - pupil_rx - 3);
            const int max_dy = std::max(0, ry - pupil_ry - 2);
            const int px = cx + std::clamp(static_cast<int>(std::lround(gaze_x)),
                                           -max_dx,
                                           max_dx);
            const int py = kEyeY + std::clamp(static_cast<int>(std::lround(gaze_y)),
                                              -max_dy,
                                              max_dy);
            draw_filled_ellipse(pixels,
                                px,
                                py,
                                pupil_rx,
                                pupil_ry,
                                to_rgb565(screen_background));
            put_pixel(pixels,
                      px - std::max(1, pupil_rx / 2),
                      py - std::max(1, pupil_ry / 2),
                      scaled_color565(phosphor, 0.95f));
        }
        else {
            draw_line(pixels, cx - rx, kEyeY, cx + rx, kEyeY, to_rgb565(phosphor));
        }
    }

    // Eyebrows carry the idle emotion and lift while audio is playing.
    const int left_brow_y =
        64 - static_cast<int>(std::lround(emotion.brow_left + 3.0f * level));
    const int right_brow_y =
        64 - static_cast<int>(std::lround(emotion.brow_right + 3.0f * level));
    const int tilt = static_cast<int>(std::lround(emotion.brow_tilt));
    const std::uint16_t brow_color = scaled_color565(accent, 0.78f + 0.18f * level);
    draw_line(pixels, 112, left_brow_y + 1, 137, left_brow_y - tilt, brow_color);
    draw_line(pixels, 183, right_brow_y - tilt, 208, right_brow_y + 1, brow_color);

    constexpr int kMouthX = 160;
    constexpr int kMouthY = 115;
    constexpr float kMouthHalfWidth = 38.0f;
    constexpr float kPi = 3.14159265f;
    const int mouth_left = kMouthX - static_cast<int>(kMouthHalfWidth);
    const int mouth_right = kMouthX + static_cast<int>(kMouthHalfWidth);
    const std::uint16_t mouth_color =
        scaled_color565(phosphor, live ? 0.88f + 0.12f * level : 0.86f);
    const std::uint16_t mouth_glow =
        scaled_color565(accent, live ? 0.24f + 0.14f * level : 0.20f);

    auto draw_mouth_segment = [&](int x0, int y0, int x1, int y1) {
        draw_line(pixels, x0, y0 - 1, x1, y1 - 1, mouth_glow);
        draw_line(pixels, x0, y0 + 1, x1, y1 + 1, mouth_glow);
        draw_line(pixels, x0, y0, x1, y1, mouth_color);
    };

    int previous_x = mouth_left;
    int previous_y = kMouthY;
    for (int x = mouth_left; x <= mouth_right; ++x) {
        const float t = static_cast<float>(x - kMouthX) / kMouthHalfWidth;
        const float smile_curve = emotion.smile * (1.0f - t * t);
        float y_value = static_cast<float>(kMouthY);
        if (live) {
            // Match the Scope waveform mouth: live output waveform when audio plays.
            const float ft =
                (t * 0.5f + 0.5f) * static_cast<float>(kAudioWaveformPoints - 1);
            const std::size_t i0 = static_cast<std::size_t>(std::clamp(
                static_cast<int>(ft), 0, static_cast<int>(kAudioWaveformPoints - 1)));
            const std::size_t i1 =
                std::min(i0 + 1, static_cast<std::size_t>(kAudioWaveformPoints - 1));
            const float frac = ft - static_cast<float>(i0);
            const float sample =
                audio->waveform[i0] * (1.0f - frac) + audio->waveform[i1] * frac;
            y_value += smile_curve * 0.25f + sample * 14.0f;
        }
        else {
            // Fallback animated wave, shaped by the current idle emotion.
            const float wave =
                std::sin(t * 2.0f * kPi * 1.25f + seconds * 1.7f) * 2.0f * emotion.wave_amp +
                std::sin(t * 2.0f * kPi * 2.1f - seconds * 2.1f + 1.3f) *
                    0.85f * emotion.wave_amp;
            y_value += smile_curve + wave;
        }
        const int y = std::clamp(static_cast<int>(std::lround(y_value)), 102, 136);
        if (x > mouth_left) {
            draw_mouth_segment(previous_x, previous_y, x, y);
        }
        previous_x = x;
        previous_y = y;
    }
}

void draw_sideways_v_filled(std::uint16_t* pixels,
                            int cx,
                            int cy,
                            int rx,
                            int ry,
                            bool point_right,
                            std::uint16_t color) {
    if (ry <= 0 || rx <= 0) {
        return;
    }
    const int base_x = point_right ? cx - rx : cx + rx;
    const int apex_x = point_right ? cx + rx : cx - rx;
    for (int y = cy - ry; y <= cy + ry; ++y) {
        const float ratio =
            1.0f - static_cast<float>(std::abs(y - cy)) / static_cast<float>(ry);
        const int x = base_x + static_cast<int>(std::lround(
            static_cast<float>(apex_x - base_x) * ratio));
        draw_line(pixels, base_x, y, x, y, color);
    }
}

void draw_story_bot(std::uint16_t* pixels, float seconds, const AudioSpectrum* audio) {
    const ScreenRgb background{7, 7, 6};
    const ScreenRgb shell{40, 31, 22};
    const ScreenRgb shell_edge{82, 64, 44};
    const ScreenRgb accent{198, 168, 112};
    const ScreenRgb screen_background{8, 13, 13};
    const ScreenRgb phosphor{236, 232, 214};
    fill_screen(pixels, to_rgb565(background));

    const float level = audio ? std::clamp(audio->level, 0.0f, 1.0f) : 0.0f;
    const bool live = audio && audio->active && level > 0.02f;
    const float brightness = audio ? std::clamp(audio->brightness, 0.0f, 1.0f) : 0.0f;
    const float flux = audio ? std::clamp(audio->flux, 0.0f, 1.0f) : 0.0f;
    const float pitch = audio ? std::clamp(audio->pitch, 0.0f, 1.0f) : 0.0f;

    // Gentle tone mapping: bright/warm delivery smiles, dark/intense delivery gets
    // a focused brow, and emphasis lifts the expression without eye darting.
    const float warm =
        live ? std::clamp((brightness - 0.40f) / 0.30f + (pitch - 0.45f) * 0.35f, 0.0f, 1.0f)
             : 0.0f;
    const float dark = live
                           ? std::clamp((0.42f - brightness) / 0.30f +
                                            (0.42f - pitch) * 0.25f,
                                        0.0f,
                                        1.0f) *
                                 std::clamp(level * 1.4f, 0.0f, 1.0f)
                           : 0.0f;
    const float animated = live
                               ? std::clamp(flux * 1.5f +
                                                std::max(level - 0.45f, 0.0f) * 1.2f,
                                            0.0f,
                                            1.0f)
                               : 0.0f;
    const float idle_sway = std::sin(seconds * 0.17f);
    const float smile = live
                            ? std::clamp(4.2f + warm * 3.2f - dark * 3.4f + animated * 0.8f,
                                         -2.5f,
                                         8.0f)
                            : 4.0f + 0.6f * idle_sway;
    const float brow_lift =
        live ? 0.3f + warm * 0.9f + animated * 1.3f - dark * 1.2f
             : 0.25f + 0.25f * std::sin(seconds * 0.13f);
    const float brow_tilt = live ? 0.1f + warm * 0.25f - dark * 1.8f : 0.05f;
    const float eye_open = live
                               ? std::clamp(1.0f - dark * 0.12f - animated * 0.03f +
                                                warm * 0.01f,
                                            0.82f,
                                            1.05f)
                               : 1.0f + 0.02f * std::sin(seconds * 0.21f);
    const float gaze_x =
        std::sin(seconds * 0.19f) * 1.5f + (live ? warm * 0.6f : 0.0f);
    const float gaze_y =
        std::sin(seconds * 0.14f) * 0.8f + (live ? dark * 0.8f : 0.0f);
    const float pupil_scale =
        live ? 1.0f + warm * 0.02f - dark * 0.04f : 1.0f;

    // CRT monitor silhouette with a small antenna and feet.
    draw_line(pixels, 160, 24, 160, 13, scaled_color565(shell_edge, 0.85f));
    const float led_pulse =
        live ? 0.45f + 0.35f * level + 0.15f * warm
             : 0.30f + 0.20f * (0.5f + 0.5f * std::sin(seconds * 1.1f));
    draw_filled_ellipse(pixels, 160, 11, 2, 2, scaled_color565(accent, led_pulse));
    draw_filled_rect(pixels, 96, 151, 36, 6, scaled_color565(shell, 1.05f));
    draw_filled_rect(pixels, 188, 151, 36, 6, scaled_color565(shell, 1.05f));
    draw_rounded_rect_filled(pixels, 60, 24, 200, 128, 16, to_rgb565(shell));
    draw_rounded_rect_filled(pixels, 63, 27, 194, 122, 14, scaled_color565(shell, 1.10f));
    draw_rounded_rect_filled(pixels, 74, 36, 172, 106, 10, scaled_color565(accent, 0.58f));
    draw_rounded_rect_filled(pixels, 77, 39, 166, 100, 8, to_rgb565(screen_background));
    draw_filled_ellipse(pixels, 251, 142, 2, 2, scaled_color565(accent, live ? 0.75f : 0.45f));

    // Faint CRT scanlines inside the screen.
    const std::uint16_t scanline = scaled_color565(accent, 0.06f);
    for (int y = 41; y < 139; y += 4) {
        draw_line(pixels, 79, y, 240, y, scanline);
    }

    const float blink_cycle = std::fmod(seconds, 5.4f);
    float blink = 0.0f;
    if (blink_cycle > 5.04f) {
        const float t = (blink_cycle - 5.04f) / 0.36f;
        blink = std::sin(std::clamp(t, 0.0f, 1.0f) * 3.14159265f);
    }
    const float open_scale = eye_open * (1.0f - blink * 0.90f);

    constexpr int kEyeY = 79;
    for (int eye = 0; eye < 2; ++eye) {
        const int cx = eye == 0 ? 125 : 195;
        const int rx = 15;
        const int ry = std::max(1, static_cast<int>(std::lround(10.5f * open_scale)));
        const bool point_right = eye == 0;
        if (ry > 2) {
            draw_sideways_v_filled(pixels,
                                   cx,
                                   kEyeY,
                                   rx + 2,
                                   ry + 2,
                                   point_right,
                                   scaled_color565(
                                       accent, 0.12f + 0.12f * level + 0.08f * warm));
            draw_sideways_v_filled(pixels,
                                   cx,
                                   kEyeY,
                                   rx,
                                   ry,
                                   point_right,
                                   scaled_color565(phosphor, 0.84f + 0.10f * level));
            const int pupil_rx = std::max(
                2,
                static_cast<int>(std::lround(static_cast<float>(rx) / 3.5f * pupil_scale)));
            const int pupil_ry = std::max(
                2,
                static_cast<int>(std::lround(ry * 0.45f * pupil_scale)));
            const int pupil_bias_x =
                (point_right ? -1 : 1) * static_cast<int>(std::lround(rx * 0.48f));
            const int max_dx = std::max(1, rx / 6);
            const int px = cx + pupil_bias_x +
                           std::clamp(static_cast<int>(std::lround(gaze_x)),
                                      -max_dx,
                                      max_dx);
            const int vertical_room =
                std::max(0, static_cast<int>(std::lround(ry * 0.72f)) - pupil_ry - 1);
            const int py = kEyeY + std::clamp(static_cast<int>(std::lround(gaze_y)),
                                              -vertical_room,
                                              vertical_room);
            draw_filled_ellipse(pixels,
                                px,
                                py,
                                pupil_rx,
                                pupil_ry,
                                to_rgb565(screen_background));
            put_pixel(pixels,
                      px - std::max(1, pupil_rx / 2),
                      py - std::max(1, pupil_ry / 2),
                      scaled_color565(phosphor, 0.92f));
        }
        else {
            draw_line(pixels, cx - rx, kEyeY, cx + rx, kEyeY, to_rgb565(phosphor));
        }
    }

    const int left_brow_y =
        64 - static_cast<int>(std::lround(brow_lift + (live ? level * 0.8f : 0.0f)));
    const int right_brow_y =
        64 - static_cast<int>(std::lround(brow_lift + (live ? level * 0.8f : 0.0f)));
    const int tilt = static_cast<int>(std::lround(brow_tilt));
    const std::uint16_t brow_color =
        scaled_color565(accent, 0.72f + (live ? 0.10f * warm : 0.0f));
    draw_line(pixels, 112, left_brow_y + 1, 137, left_brow_y - tilt, brow_color);
    draw_line(pixels, 183, right_brow_y - tilt, 208, right_brow_y + 1, brow_color);

    constexpr int kMouthX = 160;
    constexpr int kMouthY = 115;
    constexpr float kMouthHalfWidth = 38.0f;
    constexpr float kPi = 3.14159265f;
    constexpr int kMouthPoints = 41;
    const std::uint16_t mouth_color =
        scaled_color565(phosphor, live ? 0.86f + 0.10f * level : 0.80f);
    const std::uint16_t mouth_glow =
        scaled_color565(accent, live ? 0.18f + 0.10f * level : 0.14f);
    const float mouth_amplitude =
        10.5f * (0.45f + 0.55f * std::sqrt(std::clamp(level, 0.0f, 1.0f)));

    auto draw_mouth_segment = [&](int x0, int y0, int x1, int y1) {
        draw_line(pixels, x0, y0 - 1, x1, y1 - 1, mouth_glow);
        draw_line(pixels, x0, y0 + 1, x1, y1 + 1, mouth_glow);
        draw_line(pixels, x0, y0, x1, y1, mouth_color);
    };
    auto smoothed_waveform = [&](float position) {
        const int center = std::clamp(
            static_cast<int>(std::lround(position)),
            0,
            static_cast<int>(kAudioWaveformPoints - 1));
        float sum = 0.0f;
        int count = 0;
        for (int offset = -1; offset <= 1; ++offset) {
            const int index = std::clamp(
                center + offset,
                0,
                static_cast<int>(kAudioWaveformPoints - 1));
            sum += audio->waveform[static_cast<std::size_t>(index)];
            ++count;
        }
        return sum / static_cast<float>(count);
    };

    int previous_x = 0;
    int previous_y = kMouthY;
    for (int point = 0; point < kMouthPoints; ++point) {
        const float t = -1.0f + 2.0f * static_cast<float>(point) /
                                   static_cast<float>(kMouthPoints - 1);
        const int x = static_cast<int>(std::lround(
            static_cast<float>(kMouthX) + t * kMouthHalfWidth));
        const float smile_curve = smile * (1.0f - t * t);
        float y_value = static_cast<float>(kMouthY);
        if (live) {
            const float waveform_position =
                (t * 0.5f + 0.5f) * static_cast<float>(kAudioWaveformPoints - 1);
            y_value += smile_curve * 0.35f +
                       smoothed_waveform(waveform_position) * mouth_amplitude;
        }
        else {
            const float wave =
                std::sin(t * 2.0f * kPi * 0.9f + seconds * 0.9f) * 1.4f +
                std::sin(t * 2.0f * kPi * 1.35f - seconds * 1.1f + 1.1f) * 0.6f;
            y_value += smile_curve + wave * 0.85f;
        }
        const int y = std::clamp(static_cast<int>(std::lround(y_value)), 102, 136);
        if (point > 0) {
            draw_mouth_segment(previous_x, previous_y, x, y);
        }
        previous_x = x;
        previous_y = y;
    }
}

void draw_orbit(std::uint16_t* pixels, const ThemeColors& theme, float seconds) {
    const ScreenRgb bg = rgb_from_hex(theme.background);
    const ScreenRgb accent = rgb_from_hex(theme.accent);
    const ScreenRgb text = rgb_from_hex(theme.text);
    const ScreenRgb subdued = rgb_from_hex(theme.subdued);
    fill_screen(pixels, to_rgb565(bg));

    const int cx = kScreenWidth / 2;
    const int cy = kScreenHeight / 2;
    const std::uint16_t ring_color = scaled_color565(subdued, 0.30f);
    draw_ellipse_outline(pixels, cx, cy, 48, 25, ring_color);
    draw_ellipse_outline(pixels, cx, cy, 95, 49, ring_color);
    draw_ellipse_outline(pixels, cx, cy, 143, 74, ring_color);

    for (int i = 0; i < 32; ++i) {
        const int x =
            static_cast<int>(hash01(i * 3 + 11) * static_cast<float>(kScreenWidth));
        const int y =
            static_cast<int>(hash01(i * 3 + 12) * static_cast<float>(kScreenHeight));
        const float twinkle = 0.20f + 0.80f * (0.5f + 0.5f * std::sin(seconds * (0.7f + hash01(i * 3 + 13) * 1.8f) + i));
        put_pixel(pixels,
                  x,
                  y,
                  scaled_color565(i % 3 == 0 ? text : subdued,
                                  0.18f + twinkle * 0.6f));
    }

    for (int i = 0; i < 18; ++i) {
        const float h1 = hash01(i * 17 + 101);
        const float h2 = hash01(i * 17 + 102);
        const float h3 = hash01(i * 17 + 103);
        const float rx = 34.0f + h1 * 118.0f;
        const float ry = 12.0f + h2 * 68.0f;
        const float direction = (i % 2 == 0) ? 1.0f : -1.0f;
        const float speed = direction * (0.35f + h3 * 0.9f);
        const float angle = seconds * speed + h2 * 6.2831853f;
        const ScreenRgb base = (i % 4 == 0) ? text : accent;

        for (int trail = 0; trail < 9; ++trail) {
            const float trail_angle =
                angle - direction * 0.045f * static_cast<float>(trail);
            const int x = cx + static_cast<int>(std::cos(trail_angle) * rx);
            const int y = cy + static_cast<int>(std::sin(trail_angle) * ry);
            const float fade = 1.0f - static_cast<float>(trail) / 9.0f;
            const std::uint16_t color =
                scaled_color565(base, 0.12f + fade * fade * 0.88f);
            if (trail == 0) {
                draw_filled_rect(pixels, x - 1, y - 1, 3, 3, color);
            }
            else if (trail < 3) {
                draw_filled_rect(pixels, x, y, 2, 2, color);
            }
            else {
                put_pixel(pixels, x, y, color);
            }
        }
    }

    const int pulse =
        4 + static_cast<int>(2.0f * (0.5f + 0.5f * std::sin(seconds * 2.2f)));
    draw_filled_rect(pixels,
                     cx - pulse / 2,
                     cy - pulse / 2,
                     pulse,
                     pulse,
                     scaled_color565(text, 0.8f));
}

void draw_pulse(std::uint16_t* pixels, const ThemeColors& theme, float seconds) {
    const ScreenRgb bg = rgb_from_hex(theme.background);
    const ScreenRgb accent = rgb_from_hex(theme.accent);
    const ScreenRgb text = rgb_from_hex(theme.text);
    const ScreenRgb subdued = rgb_from_hex(theme.subdued);
    fill_screen(pixels, to_rgb565(bg));

    const std::uint16_t grid_color = scaled_color565(subdued, 0.14f);
    for (int y = 34; y < kScreenHeight; y += 34) {
        draw_line(pixels, 0, y, kScreenWidth - 1, y, grid_color);
    }
    for (int x = 40; x < kScreenWidth; x += 40) {
        draw_line(pixels, x, 0, x, kScreenHeight - 1, grid_color);
    }

    for (int i = 0; i < 6; ++i) {
        const float h1 = hash01(i * 31 + 201);
        const float h2 = hash01(i * 31 + 202);
        const float h3 = hash01(i * 31 + 203);
        const float speed_x = 35.0f + h1 * 45.0f;
        const float speed_y = 28.0f + h2 * 42.0f;
        const float offset_x = h3;
        const float offset_y = hash01(i * 31 + 204);
        const ScreenRgb base = (i % 3 == 0) ? text : accent;

        for (int trail = 12; trail >= 0; --trail) {
            const float t = seconds - static_cast<float>(trail) * 0.028f;
            const float x_norm =
                triangle_wave(t * speed_x / static_cast<float>(kScreenWidth - 8) + offset_x);
            const float y_norm =
                triangle_wave(t * speed_y / static_cast<float>(kScreenHeight - 8) + offset_y);
            const int x =
                4 + static_cast<int>(x_norm * static_cast<float>(kScreenWidth - 8));
            const int y =
                4 + static_cast<int>(y_norm * static_cast<float>(kScreenHeight - 8));
            const float fade = 1.0f - static_cast<float>(trail) / 13.0f;
            const std::uint16_t color =
                scaled_color565(base, 0.10f + fade * fade * 0.9f);
            const int size = trail == 0 ? 4 : (trail < 3 ? 3 : 2);
            draw_filled_rect(pixels, x - size / 2, y - size / 2, size, size, color);
        }
    }
}

void draw_crt(std::uint16_t* pixels, const ThemeColors& theme, float seconds) {
    const ScreenRgb bg = rgb_from_hex(theme.background);
    const ScreenRgb accent = rgb_from_hex(theme.accent);
    const ScreenRgb text = rgb_from_hex(theme.text);
    const ScreenRgb subdued = rgb_from_hex(theme.subdued);
    fill_screen(pixels, to_rgb565(bg));

    const std::uint16_t scanline = scaled_color565(subdued, 0.16f);
    for (int y = 0; y < kScreenHeight; y += 4) {
        draw_line(pixels, 0, y, kScreenWidth - 1, y, scanline);
    }

    const int cx = kScreenWidth / 2;
    const int cy = kScreenHeight / 2;
    const std::uint16_t frame_color = scaled_color565(accent, 0.42f);
    draw_line(pixels, 2, 2, kScreenWidth - 3, 2, frame_color);
    draw_line(pixels, 2, kScreenHeight - 3, kScreenWidth - 3, kScreenHeight - 3, frame_color);
    draw_line(pixels, 2, 2, 2, kScreenHeight - 3, frame_color);
    draw_line(pixels, kScreenWidth - 3, 2, kScreenWidth - 3, kScreenHeight - 3, frame_color);

    const std::uint16_t grid_color = scaled_color565(subdued, 0.38f);
    draw_line(pixels, cx, 2, cx, kScreenHeight - 3, grid_color);
    draw_line(pixels, 2, cy, kScreenWidth - 3, cy, grid_color);
    draw_ellipse_outline(pixels, cx, cy, 22, 12, grid_color);
    draw_ellipse_outline(pixels, cx, cy, 46, 24, grid_color);
    draw_ellipse_outline(pixels, cx, cy, 72, 37, grid_color);

    const float sweep_angle = seconds * 1.15f;
    for (int tail = 3; tail >= 0; --tail) {
        const float angle = sweep_angle - static_cast<float>(tail) * 0.075f;
        const int end_x = cx + static_cast<int>(std::cos(angle) * 220.0f);
        const int end_y = cy + static_cast<int>(std::sin(angle) * 220.0f);
        draw_line(pixels,
                  cx,
                  cy,
                  end_x,
                  end_y,
                  scaled_color565(accent, 0.72f - static_cast<float>(tail) * 0.16f));
    }

    for (int i = 0; i < 5; ++i) {
        const float blip_angle = static_cast<float>(i) * 1.37f + 0.4f;
        const int blip_x =
            cx + static_cast<int>(std::cos(blip_angle) * (18.0f + static_cast<float>(i) * 11.0f));
        const int blip_y =
            cy + static_cast<int>(std::sin(blip_angle) * (10.0f + static_cast<float>(i) * 6.0f));
        const float pulse =
            0.45f + 0.55f * (0.5f + 0.5f * std::sin(seconds * 3.0f + static_cast<float>(i)));
        draw_filled_rect(pixels,
                         blip_x - 1,
                         blip_y - 1,
                         3,
                         3,
                         scaled_color565(text, 0.35f + pulse * 0.65f));
    }

    const int scan_y =
        static_cast<int>(std::fmod(seconds * 42.0f, static_cast<float>(kScreenHeight)));
    draw_line(pixels, 0, scan_y, kScreenWidth - 1, scan_y, scaled_color565(text, 0.65f));
    if (scan_y > 0) {
        draw_line(pixels,
                  0,
                  scan_y - 1,
                  kScreenWidth - 1,
                  scan_y - 1,
                  scaled_color565(accent, 0.22f));
    }
    if (scan_y + 1 < kScreenHeight) {
        draw_line(pixels,
                  0,
                  scan_y + 1,
                  kScreenWidth - 1,
                  scan_y + 1,
                  scaled_color565(accent, 0.16f));
    }
}

void draw_plasma(std::uint16_t* pixels, float seconds) {
    constexpr int kMask = 1023;
    const auto& sin_lut = []() -> const std::array<int, 1024>& {
        static const std::array<int, 1024> table = []() {
            std::array<int, 1024> values{};
            constexpr float kPi = 3.14159265358979323846f;
            for (int i = 0; i < 1024; ++i) {
                values[static_cast<std::size_t>(i)] =
                    static_cast<int>(std::lround(std::sin((static_cast<float>(i) / 1024.0f) *
                                                           2.0f * kPi) * 1024.0f));
            }
            return values;
        }();
        return table;
    }();

    const auto& palette = []() -> const std::array<std::uint16_t, 256>& {
        struct ColorStop {
            float position;
            ScreenRgb color;
        };
        static const std::array<ColorStop, 10> stops{{
            {0.00f, {8, 4, 30}},
            {0.14f, {35, 16, 92}},
            {0.27f, {105, 22, 135}},
            {0.39f, {190, 38, 120}},
            {0.51f, {250, 92, 65}},
            {0.62f, {255, 180, 80}},
            {0.73f, {240, 245, 155}},
            {0.83f, {95, 220, 185}},
            {0.92f, {25, 115, 195}},
            {1.00f, {8, 4, 30}},
        }};
        static const std::array<std::uint16_t, 256> table = [&]() {
            std::array<std::uint16_t, 256> values{};
            for (int i = 0; i < 256; ++i) {
                const float t = static_cast<float>(i) / 256.0f;
                std::size_t segment = 0;
                while (segment + 2 < stops.size() &&
                       t >= stops[segment + 1].position) {
                    ++segment;
                }
                const auto& a = stops[segment];
                const auto& b = stops[segment + 1];
                const float span = std::max(0.0001f, b.position - a.position);
                const float local = std::clamp((t - a.position) / span, 0.0f, 1.0f);
                const ScreenRgb color{
                    static_cast<int>(static_cast<float>(a.color.r) +
                                     (static_cast<float>(b.color.r) - a.color.r) * local + 0.5f),
                    static_cast<int>(static_cast<float>(a.color.g) +
                                     (static_cast<float>(b.color.g) - a.color.g) * local + 0.5f),
                    static_cast<int>(static_cast<float>(a.color.b) +
                                     (static_cast<float>(b.color.b) - a.color.b) * local + 0.5f),
                };
                values[static_cast<std::size_t>(i)] = to_rgb565(color);
            }
            return values;
        }();
        return table;
    }();

    static const std::vector<std::uint16_t> radial_phase = []() {
        std::vector<std::uint16_t> values(
            static_cast<std::size_t>(kScreenWidth) * static_cast<std::size_t>(kScreenHeight));
        const float cx = static_cast<float>(kScreenWidth - 1) * 0.5f;
        const float cy = static_cast<float>(kScreenHeight - 1) * 0.5f;
        for (int y = 0; y < kScreenHeight; ++y) {
            for (int x = 0; x < kScreenWidth; ++x) {
                const float dx = static_cast<float>(x) - cx;
                const float dy = (static_cast<float>(y) - cy) * 1.15f;
                const float distance = std::sqrt(dx * dx + dy * dy);
                values[static_cast<std::size_t>(y * kScreenWidth + x)] =
                    static_cast<std::uint16_t>(static_cast<int>(distance * 5.0f) & kMask);
            }
        }
        return values;
    }();

    const int phase_x = static_cast<int>(seconds * 40.0f) & kMask;
    const int phase_y = static_cast<int>(-seconds * 55.0f) & kMask;
    const int phase_diag = static_cast<int>(seconds * 30.0f) & kMask;
    const int phase_radial = static_cast<int>(-seconds * 50.0f) & kMask;
    const int palette_shift = static_cast<int>(seconds * 4.0f) & 255;

    std::array<int, kScreenWidth> wave_x{};
    for (int x = 0; x < kScreenWidth; ++x) {
        wave_x[static_cast<std::size_t>(x)] =
            sin_lut[static_cast<std::size_t>((x * 7 + phase_x) & kMask)];
    }
    std::array<int, kScreenHeight> wave_y{};
    for (int y = 0; y < kScreenHeight; ++y) {
        wave_y[static_cast<std::size_t>(y)] =
            sin_lut[static_cast<std::size_t>((y * 10 + phase_y) & kMask)];
    }
    constexpr int kDiagCount = kScreenWidth + kScreenHeight - 1;
    std::array<int, kDiagCount> wave_diag{};
    for (int d = 0; d < kDiagCount; ++d) {
        wave_diag[static_cast<std::size_t>(d)] =
            sin_lut[static_cast<std::size_t>((d * 4 + phase_diag) & kMask)];
    }

    for (int y = 0; y < kScreenHeight; ++y) {
        const int wy = wave_y[static_cast<std::size_t>(y)];
        for (int x = 0; x < kScreenWidth; ++x) {
            const int radial = sin_lut[static_cast<std::size_t>(
                (static_cast<int>(radial_phase[static_cast<std::size_t>(y * kScreenWidth + x)]) +
                 phase_radial) &
                kMask)];
            const int value = wave_x[static_cast<std::size_t>(x)] + wy +
                              wave_diag[static_cast<std::size_t>(x + y)] + radial;
            int index = (value + 4096) >> 5;
            index = std::clamp(index, 0, 255);
            index = (index + palette_shift) & 255;
            pixels[static_cast<std::size_t>(y * kScreenWidth + x)] =
                palette[static_cast<std::size_t>(index)];
        }
    }
}

} // namespace

bool is_procedural_screensaver_mode(std::string_view mode) {
    return mode == "scope" || mode == "rain" || mode == "matrix" ||
           mode == "matrix-amber" || mode == "jitter-bot" ||
           mode == "story-bot" || mode == "face" || mode == "orbit" ||
           mode == "pulse" || mode == "crt" || mode == "tetriminos" ||
           mode == "plasma" || mode == "fractal";
}

ScreensaverAnimation screensaver_animation_from_mode(std::string_view mode) {
    if (mode == "scope") {
        return ScreensaverAnimation::Scope;
    }
    if (mode == "rain") {
        return ScreensaverAnimation::Rain;
    }
    if (mode == "matrix") {
        return ScreensaverAnimation::MatrixGreen;
    }
    if (mode == "matrix-amber") {
        return ScreensaverAnimation::MatrixAmber;
    }
    if (mode == "jitter-bot" || mode == "face") {
        return ScreensaverAnimation::JitterBot;
    }
    if (mode == "story-bot") {
        return ScreensaverAnimation::StoryBot;
    }
    if (mode == "orbit") {
        return ScreensaverAnimation::Orbit;
    }
    if (mode == "pulse") {
        return ScreensaverAnimation::Pulse;
    }
    if (mode == "crt") {
        return ScreensaverAnimation::Crt;
    }
    if (mode == "tetriminos") {
        return ScreensaverAnimation::Tetriminos;
    }
    if (mode == "plasma") {
        return ScreensaverAnimation::Plasma;
    }
    if (mode == "fractal") {
        return ScreensaverAnimation::Fractal;
    }
    return ScreensaverAnimation::None;
}

void render_screensaver_animation(ScreensaverAnimation animation,
                                  std::vector<std::uint16_t>& pixels,
                                  float seconds,
                                  const AudioSpectrum* audio) {
    const std::size_t required =
        static_cast<std::size_t>(kScreenWidth) * static_cast<std::size_t>(kScreenHeight);
    if (pixels.size() < required) {
        return;
    }

    switch (animation) {
        case ScreensaverAnimation::Scope:
            draw_scope(pixels.data(), kTheme, seconds, audio);
            break;
        case ScreensaverAnimation::Rain:
            draw_rain(pixels.data(), kTheme, seconds);
            break;
        case ScreensaverAnimation::MatrixGreen:
            draw_matrix(pixels.data(), 0x020604, 0x00FF66, 0xD8FFE6, seconds, audio, true);
            break;
        case ScreensaverAnimation::MatrixAmber:
            draw_matrix(pixels.data(), 0x0B0602, 0xFFB000, 0xFFF1C9, seconds, nullptr, false);
            break;
        case ScreensaverAnimation::JitterBot:
            draw_jitter_bot(pixels.data(), seconds, audio);
            break;
        case ScreensaverAnimation::StoryBot:
            draw_story_bot(pixels.data(), seconds, audio);
            break;
        case ScreensaverAnimation::Orbit:
            draw_orbit(pixels.data(), kTheme, seconds);
            break;
        case ScreensaverAnimation::Pulse:
            draw_pulse(pixels.data(), kTheme, seconds);
            break;
        case ScreensaverAnimation::Crt:
            draw_crt(pixels.data(), kTheme, seconds);
            break;
        case ScreensaverAnimation::Tetriminos:
            fill_screen(pixels.data(), 0x0000);
            break;
        case ScreensaverAnimation::Plasma:
            draw_plasma(pixels.data(), seconds);
            break;
        case ScreensaverAnimation::Fractal:
            fill_screen(pixels.data(), 0x0000);
            break;
        case ScreensaverAnimation::None:
            fill_screen(pixels.data(), 0x0000);
            break;
    }
}

} // namespace app
