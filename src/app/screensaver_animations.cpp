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

void draw_chat_scope_eyes(std::uint16_t* pixels,
                          const ThemeColors& theme,
                          float seconds,
                          float level,
                          bool live) {
    const ScreenRgb bg = rgb_from_hex(theme.background);
    const ScreenRgb accent = rgb_from_hex(theme.accent);
    const ScreenRgb text = rgb_from_hex(theme.text);
    const std::uint16_t bg565 = to_rgb565(bg);
    const std::uint16_t accent565 = to_rgb565(accent);
    const std::uint16_t text565 = to_rgb565(text);

    const float blink_cycle = std::fmod(seconds, 3.6f);
    float blink = 0.0f;
    if (blink_cycle > 3.34f) {
        const float t = (blink_cycle - 3.34f) / 0.26f;
        blink = std::sin(std::clamp(t, 0.0f, 1.0f) * 3.14159265f);
    }
    float open_scale = 1.0f - blink * 0.90f;
    if (live) {
        open_scale *= 1.0f + 0.16f * std::clamp(level, 0.0f, 1.0f);
    }
    const float eye_y = 47.0f;
    const float base_ry = 13.5f * open_scale;
    const float drift_x = std::sin(seconds * 0.55f) * 2.5f;
    const float drift_y = std::sin(seconds * 0.41f) * 1.2f;
    const float dart_x = live ? std::sin(seconds * 8.5f) * (1.0f + 3.0f * level) : 0.0f;
    const float look_y = drift_y - (live ? 1.5f * level : 0.0f);
    const float pupil_offset_x = drift_x + dart_x;

    for (int eye = 0; eye < 2; ++eye) {
        const int cx = eye == 0 ? 121 : 199;
        const int cy = static_cast<int>(eye_y);
        const float rx = 21.0f;
        const int irx = static_cast<int>(std::lround(rx));
        const int iry = std::max(1, static_cast<int>(std::lround(base_ry)));
        const int halo = live ? 3 : 2;
        draw_filled_ellipse(pixels,
                            cx,
                            cy,
                            irx + halo,
                            iry + halo,
                            scaled_color565(accent, live ? 0.34f : 0.18f));
        draw_filled_ellipse(pixels, cx, cy, irx, iry, bg565);
        if (iry > 2) {
            draw_ellipse_outline(pixels, cx, cy, irx, iry, accent565);
            if (irx > 4 && iry > 4) {
                draw_ellipse_outline(pixels,
                                     cx,
                                     cy,
                                     irx - 1,
                                     iry - 1,
                                     scaled_color565(accent, 0.62f));
            }
        }
        else {
            draw_line(pixels, cx - irx, cy, cx + irx, cy, accent565);
        }
        if (iry >= 4) {
            const int pupil_rx = std::max(2, irx / 3);
            const int pupil_ry = std::max(2, static_cast<int>(std::lround(iry * 0.55f)));
            const int max_dx = std::max(0, irx - pupil_rx - 3);
            const int max_dy = std::max(0, iry - pupil_ry - 2);
            const int px = cx + std::clamp(static_cast<int>(std::lround(pupil_offset_x)),
                                           -max_dx,
                                           max_dx);
            const int py = cy + std::clamp(static_cast<int>(std::lround(look_y)),
                                           -max_dy,
                                           max_dy);
            draw_filled_ellipse(pixels, px, py, pupil_rx, pupil_ry, text565);
            const int highlight_x = px - std::max(1, pupil_rx / 2);
            const int highlight_y = py - std::max(1, pupil_ry / 2);
            put_pixel(pixels, highlight_x, highlight_y, scaled_color565(accent, 0.95f));
        }
    }
}

void fill_screen(std::uint16_t* pixels, std::uint16_t color) {
    std::fill(pixels, pixels + kScreenWidth * kScreenHeight, color);
}

void draw_scope(std::uint16_t* pixels,
                const ThemeColors& theme,
                float seconds,
                const AudioSpectrum* audio,
                bool chat_scope_eyes) {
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

    const int base_y = chat_scope_eyes ? 112 : kScreenHeight / 2;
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
        const float amplitude =
            static_cast<float>(kScreenHeight) * (chat_scope_eyes ? 0.29f : 0.42f);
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
        const float amplitude_scale = chat_scope_eyes ? 0.62f : 1.0f;
        const std::array<WaveLayer, 3> layers{{
            {68.0f * amplitude_scale, 1.25f, 1.7f, 0.0f, accent},
            {44.0f * amplitude_scale, 2.1f, -2.2f, 1.3f, text},
            {26.0f * amplitude_scale, 3.1f, 2.8f, 2.6f, subdued},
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

    if (chat_scope_eyes) {
        draw_chat_scope_eyes(pixels, theme, seconds, live ? audio->level : 0.0f, live);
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
    return mode == "scope" || mode == "rain" || mode == "orbit" || mode == "pulse" ||
           mode == "crt" || mode == "tetriminos" || mode == "plasma" || mode == "fractal";
}

ScreensaverAnimation screensaver_animation_from_mode(std::string_view mode) {
    if (mode == "scope") {
        return ScreensaverAnimation::Scope;
    }
    if (mode == "rain") {
        return ScreensaverAnimation::Rain;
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
                                  const AudioSpectrum* audio,
                                  bool chat_scope_eyes) {
    const std::size_t required =
        static_cast<std::size_t>(kScreenWidth) * static_cast<std::size_t>(kScreenHeight);
    if (pixels.size() < required) {
        return;
    }

    switch (animation) {
        case ScreensaverAnimation::Scope:
            draw_scope(pixels.data(), kTheme, seconds, audio, chat_scope_eyes);
            break;
        case ScreensaverAnimation::Rain:
            draw_rain(pixels.data(), kTheme, seconds);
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
