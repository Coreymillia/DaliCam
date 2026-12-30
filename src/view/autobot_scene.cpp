/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#include "autobot_scene.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <ctime>
#include <string>
#include <string_view>

namespace view {
namespace {

struct Canvas {
    std::uint8_t* buffer{nullptr};
    int width{0};
    int height{0};

    void pixel(int x, int y, std::uint8_t r, std::uint8_t g, std::uint8_t b) const {
        if (!buffer || x < 0 || y < 0 || x >= width || y >= height) {
            return;
        }
        const auto index = static_cast<std::size_t>((y * width + x) * 4);
        // LVGL ARGB8888 is stored as B, G, R, A in memory.
        buffer[index + 0] = b;
        buffer[index + 1] = g;
        buffer[index + 2] = r;
        buffer[index + 3] = 0xFF;
    }

    void rect(int x0, int y0, int x1, int y1, std::uint8_t r, std::uint8_t g,
              std::uint8_t b) const {
        for (int y = std::max(0, y0); y < std::min(height, y1); ++y) {
            for (int x = std::max(0, x0); x < std::min(width, x1); ++x) {
                pixel(x, y, r, g, b);
            }
        }
    }

    void rect_clipped(int x0, int y0, int x1, int y1,
                      int cx0, int cy0, int cx1, int cy1,
                      std::uint8_t r, std::uint8_t g, std::uint8_t b) const {
        rect(std::max(x0, cx0), std::max(y0, cy0),
             std::min(x1, cx1), std::min(y1, cy1), r, g, b);
    }

    void circle(int cx, int cy, int radius, std::uint8_t r, std::uint8_t g,
                std::uint8_t b) const {
        const int r2 = radius * radius;
        for (int y = -radius; y <= radius; ++y) {
            for (int x = -radius; x <= radius; ++x) {
                if (x * x + y * y <= r2) {
                    pixel(cx + x, cy + y, r, g, b);
                }
            }
        }
    }

    void circle_clipped(int cx, int cy, int radius,
                        int cx0, int cy0, int cx1, int cy1,
                        std::uint8_t r, std::uint8_t g, std::uint8_t b) const {
        const int r2 = radius * radius;
        for (int y = -radius; y <= radius; ++y) {
            for (int x = -radius; x <= radius; ++x) {
                const int px = cx + x;
                const int py = cy + y;
                if (x * x + y * y <= r2 && px >= cx0 && py >= cy0 &&
                    px < cx1 && py < cy1) {
                    pixel(px, py, r, g, b);
                }
            }
        }
    }

    void ellipse(int cx, int cy, int rx, int ry, std::uint8_t r, std::uint8_t g,
                 std::uint8_t b) const {
        if (rx <= 0 || ry <= 0) {
            return;
        }
        for (int y = -ry; y <= ry; ++y) {
            const double fy = static_cast<double>(y) / static_cast<double>(ry);
            const int half_width = static_cast<int>(
                static_cast<double>(rx) * std::sqrt(std::max(0.0, 1.0 - fy * fy)));
            for (int x = -half_width; x <= half_width; ++x) {
                pixel(cx + x, cy + y, r, g, b);
            }
        }
    }

    void line(int x0, int y0, int x1, int y1, std::uint8_t r, std::uint8_t g,
              std::uint8_t b) const {
        const int dx = std::abs(x1 - x0);
        const int sx = x0 < x1 ? 1 : -1;
        const int dy = -std::abs(y1 - y0);
        const int sy = y0 < y1 ? 1 : -1;
        int error = dx + dy;
        while (true) {
            pixel(x0, y0, r, g, b);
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
};

struct Rgb {
    std::uint8_t r;
    std::uint8_t g;
    std::uint8_t b;
};

Rgb blend(Rgb a, Rgb b, float t) {
    t = std::clamp(t, 0.0f, 1.0f);
    return Rgb{
        static_cast<std::uint8_t>(a.r + (b.r - a.r) * t),
        static_cast<std::uint8_t>(a.g + (b.g - a.g) * t),
        static_cast<std::uint8_t>(a.b + (b.b - a.b) * t),
    };
}

Rgb mood_rgb(std::string_view mood) {
    const auto value = autobot_mood_color(mood);
    return Rgb{
        static_cast<std::uint8_t>((value >> 16) & 0xFF),
        static_cast<std::uint8_t>((value >> 8) & 0xFF),
        static_cast<std::uint8_t>(value & 0xFF),
    };
}

int time_of_day_period() {
    const std::time_t now = std::time(nullptr);
    std::tm local{};
    localtime_r(&now, &local);
    const int hour = local.tm_hour;
    if (hour >= 20 || hour < 6) {
        return 0; // night
    }
    if (hour >= 6 && hour < 8) {
        return 1; // dawn
    }
    if (hour >= 8 && hour < 18) {
        return 2; // day
    }
    return 3; // dusk
}

float hash_float(int seed) {
    std::uint32_t value = static_cast<std::uint32_t>(seed) * 2654435761u;
    value ^= value >> 13;
    value *= 1274126177u;
    value ^= value >> 16;
    return static_cast<float>(value & 0xFFFF) / 65535.0f;
}

void draw_sky(const Canvas& canvas, int gx0, int gy0, int gx1, int gy1,
              int period, double seconds, std::string_view icon_kind,
              bool weather_valid) {
    Rgb top{};
    Rgb bottom{};
    switch (period) {
        case 0: top = {10, 16, 38}; bottom = {28, 36, 70}; break;
        case 1: top = {52, 38, 74}; bottom = {224, 136, 92}; break;
        case 2: top = {52, 136, 214}; bottom = {168, 216, 240}; break;
        default: top = {56, 34, 70}; bottom = {216, 106, 75}; break;
    }
    const auto icon = std::string(icon_kind);
    const bool storm = weather_valid && icon == "storm";
    const bool rain = weather_valid && icon == "rain";
    const bool snow = weather_valid && icon == "snow";
    const bool fog = weather_valid && icon == "fog";
    const bool cloud = weather_valid &&
                       (icon == "cloud" || icon == "partly" || icon == "wind" ||
                        storm || rain || snow) ||
                       icon == "wind";
    if (weather_valid) {
        if (storm || rain) {
            top = blend(top, {38, 42, 52}, 0.65f);
            bottom = blend(bottom, {78, 84, 94}, 0.50f);
        }
        else if (cloud) {
            top = blend(top, {96, 104, 118}, 0.35f);
            bottom = blend(bottom, {152, 158, 168}, 0.25f);
        }
        else if (fog) {
            top = blend(top, {168, 174, 182}, 0.65f);
            bottom = blend(bottom, {198, 202, 208}, 0.70f);
        }
    }

    const int height = gy1 - gy0;
    for (int y = gy0; y < gy1; ++y) {
        const float t = static_cast<float>(y - gy0) / std::max(1, height - 1);
        const auto color = blend(top, bottom, t);
        for (int x = gx0; x < gx1; ++x) {
            canvas.pixel(x, y, color.r, color.g, color.b);
        }
    }

    if (period == 0 || period == 1 || period == 3) {
        for (int index = 0; index < 28; ++index) {
            const int x = gx0 + static_cast<int>(hash_float(index * 3 + 1) * (gx1 - gx0));
            const int y = gy0 + static_cast<int>(hash_float(index * 3 + 2) * (height * 0.70f));
            const float twinkle = 0.55f + 0.45f *
                std::sin(static_cast<float>(seconds) * 1.7f + static_cast<float>(index));
            const auto brightness = static_cast<std::uint8_t>(
                std::clamp(180.0f * twinkle, 40.0f, 255.0f));
            canvas.pixel(x, y, brightness, brightness, brightness);
        }
    }

    if (period == 2) {
        const int sx = gx1 - 28;
        const int sy = gy0 + 20;
        canvas.circle_clipped(sx, sy, 9, gx0, gy0, gx1, gy1, 255, 226, 128);
        for (int angle = 0; angle < 360; angle += 45) {
            const double rad = angle * 3.14159265 / 180.0;
            const int x1 = sx + static_cast<int>(std::cos(rad) * 12.0);
            const int y1 = sy + static_cast<int>(std::sin(rad) * 12.0);
            const int x2 = sx + static_cast<int>(std::cos(rad) * 15.0);
            const int y2 = sy + static_cast<int>(std::sin(rad) * 15.0);
            if (x1 >= gx0 && y1 >= gy0 && x1 < gx1 && y1 < gy1) {
                canvas.line(x1, y1, std::clamp(x2, gx0, gx1 - 1),
                            std::clamp(y2, gy0, gy1 - 1), 255, 226, 128);
            }
        }
    }
    else if (period == 0) {
        canvas.circle_clipped(gx1 - 28, gy0 + 20, 8, gx0, gy0, gx1, gy1, 236, 232, 210);
        canvas.circle_clipped(gx1 - 24, gy0 + 17, 7, gx0, gy0, gx1, gy1, top.r, top.g, top.b);
    }
    else {
        const int sx = gx0 + 48;
        const int sy = gy1 - 16;
        canvas.circle_clipped(sx, sy, 10, gx0, gy0, gx1, gy1, 255, 172, 92);
    }

    if (cloud) {
        const float speed = icon == "wind" ? 10.0f : 2.8f;
        const int cloud_margin = 34;
        const int cloud_span = gx1 - gx0 + cloud_margin * 2;
        for (int index = 0; index < 3; ++index) {
            const float base = hash_float(index * 11 + 5) * 120.0f;
            const int cx = gx0 - cloud_margin +
                           static_cast<int>(std::fmod(base + static_cast<float>(seconds) * speed,
                                                      static_cast<float>(cloud_span)));
            const int cy = gy0 + 13 + index * 9;
            const auto shade = storm || rain ? Rgb{78, 82, 92} : Rgb{182, 190, 202};
            canvas.circle_clipped(cx, cy, 9, gx0, gy0, gx1, gy1, shade.r, shade.g, shade.b);
            canvas.circle_clipped(cx + 10, cy + 2, 8, gx0, gy0, gx1, gy1, shade.r, shade.g, shade.b);
            canvas.circle_clipped(cx - 10, cy + 3, 7, gx0, gy0, gx1, gy1, shade.r, shade.g, shade.b);
            canvas.ellipse(cx, cy + 6, 18, 5, shade.r, shade.g, shade.b);
        }
    }

    // Hills along the bottom of the window glass.
    const auto hill_color = period == 2 ? Rgb{48, 108, 66}
                                        : (rain || storm || snow || fog ? Rgb{54, 66, 78}
                                                                        : Rgb{28, 54, 58});
    for (int x = gx0; x < gx1; ++x) {
        const double phase = static_cast<double>(x - gx0) * 0.055;
        const int hill = gy1 - 12 - static_cast<int>(6.0 * std::sin(phase));
        for (int y = std::max(gy0, hill); y < gy1; ++y) {
            canvas.pixel(x, y, hill_color.r, hill_color.g, hill_color.b);
        }
    }
    if (snow) {
        for (int x = gx0; x < gx1; ++x) {
            const double phase = static_cast<double>(x - gx0) * 0.055;
            const int hill = gy1 - 12 - static_cast<int>(6.0 * std::sin(phase));
            for (int y = std::max(gy0, hill); y < std::min(gy1, hill + 4); ++y) {
                canvas.pixel(x, y, 225, 230, 236);
            }
        }
    }

    if (rain || storm) {
        const int drops = storm ? 28 : 18;
        for (int index = 0; index < drops; ++index) {
            const int x0 = gx0 + static_cast<int>(hash_float(index * 5 + 17) * (gx1 - gx0));
            const float phase = std::fmod(static_cast<float>(seconds) * 1.6f +
                                              hash_float(index * 7 + 3),
                                          1.0f);
            const int y0 = gy0 + static_cast<int>(phase * (gy1 - gy0));
            for (int offset = 0; offset < 4; ++offset) {
                canvas.pixel(x0 - offset / 2, y0 + offset, 186, 206, 230);
            }
        }
        if (storm) {
            const float flash = std::fmod(static_cast<float>(seconds), 7.0f);
            if (flash < 0.12f) {
                canvas.rect(gx0, gy0, gx1, gy1, 200, 212, 236);
            }
        }
    }
    if (snow) {
        for (int index = 0; index < 22; ++index) {
            const int base_x = gx0 + static_cast<int>(hash_float(index * 9 + 23) * (gx1 - gx0));
            const int base_y = gy0 + static_cast<int>(hash_float(index * 9 + 24) * (gy1 - gy0));
            const int x = base_x + static_cast<int>(std::sin(static_cast<float>(seconds) + index) * 2.0f);
            const int y = gy0 + static_cast<int>(std::fmod(
                                static_cast<float>(base_y - gy0) + static_cast<float>(seconds) * 6.0f,
                                static_cast<float>(gy1 - gy0)));
            canvas.pixel(x, y, 236, 240, 244);
            canvas.pixel(x + 1, y, 236, 240, 244);
        }
    }
    if (fog) {
        for (int band = 0; band < 3; ++band) {
            const int cy = gy0 + 18 + band * 14;
            const int drift = static_cast<int>(
                std::fmod(static_cast<float>(seconds) * (3.0f + band), 80.0f)) - 20;
            for (int x = gx0; x < gx1; ++x) {
                const float wave = std::sin(static_cast<float>(x + drift) * 0.09f + band);
                const int height = 4 + static_cast<int>(std::max(0.0f, wave) * 3.0f);
                for (int y = cy; y < std::min(gy1, cy + height); ++y) {
                    const auto color = blend(Rgb{206, 210, 218}, Rgb{170, 178, 188}, 0.45f);
                    canvas.pixel(x, y, color.r, color.g, color.b);
                }
            }
        }
    }
}

void draw_mote(const Canvas& canvas, double seconds, std::string_view mood,
               bool talking, bool blink) {
    const auto color = mood_rgb(mood);
    const double bob = std::sin(seconds * 1.8) * 2.0;
    const int base_y = 103;
    const int center_x = 272;
    const int center_y = static_cast<int>(78 + bob);

    // Desk shadow.
    canvas.ellipse(center_x, base_y + 3, 28, 5, 18, 15, 14);

    // Antenna.
    const int pulse = static_cast<int>(std::clamp(120.0 + 80.0 *
                                                       (0.5 + 0.5 * std::sin(seconds * 2.4)),
                                                   0.0, 255.0));
    canvas.line(center_x, center_y - 22, center_x, center_y - 36, 112, 101, 94);
    canvas.circle(center_x, center_y - 38, 4,
                  static_cast<std::uint8_t>(pulse),
                  static_cast<std::uint8_t>(pulse),
                  static_cast<std::uint8_t>(pulse));

    // Pebble body with a subtle outline/shading.
    canvas.ellipse(center_x, center_y + 2, 29, 24, 66, 57, 52);
    canvas.ellipse(center_x, center_y + 1, 27, 22, 142, 128, 118);
    canvas.ellipse(center_x - 6, center_y - 7, 16, 11, 158, 144, 133);

    // Visor.
    canvas.ellipse(center_x, center_y - 1, 23, 11, 18, 18, 22);
    canvas.rect(center_x - 20, center_y - 4, center_x + 20, center_y + 4, 18, 18, 22);

    // Eyes.
    if (blink) {
        canvas.rect(center_x - 13, center_y - 2, center_x - 6, center_y - 1,
                    color.r, color.g, color.b);
        canvas.rect(center_x + 6, center_y - 2, center_x + 13, center_y - 1,
                    color.r, color.g, color.b);
    }
    else {
        canvas.circle(center_x - 10, center_y - 2, 3, color.r, color.g, color.b);
        canvas.circle(center_x + 10, center_y - 2, 3, color.r, color.g, color.b);
    }

    // Mouth.
    const int mouth_width = talking ? 10 + static_cast<int>(
                                          (0.5 + 0.5 * std::sin(seconds * 13.0)) * 5.0)
                                    : 9;
    const int mouth_height = talking ? 2 + static_cast<int>(
                                          (0.5 + 0.5 * std::sin(seconds * 11.0)) * 3.0)
                                    : 2;
    canvas.rect(center_x - mouth_width / 2, center_y + 5,
                center_x + mouth_width / 2 + 1, center_y + 5 + mouth_height,
                color.r, color.g, color.b);
}

void draw_room(const Canvas& canvas, int width, int height) {
    // Wall gradient-ish bands.
    for (int y = 0; y < height; ++y) {
        const float t = static_cast<float>(y) / static_cast<float>(height);
        const auto color = blend(Rgb{28, 25, 27}, Rgb{42, 35, 32}, t);
        for (int x = 0; x < width; ++x) {
            canvas.pixel(x, y, color.r, color.g, color.b);
        }
    }
    // Floor / desk.
    canvas.rect(0, 103, width, height, 33, 26, 23);
    canvas.rect(0, 103, width, 108, 74, 53, 40);
    canvas.rect(0, 108, width, 110, 48, 35, 29);
    // Small shelf on the far left.
    canvas.rect(0, 76, 8, 79, 74, 53, 40);
}

constexpr int kSceneWindowFx0 = 8;
constexpr int kSceneWindowFx1 = 222;
constexpr int kSceneWindowFy0 = 6;
constexpr int kSceneWindowFy1 = 76;
constexpr int kSceneGlassX0 = 14;
constexpr int kSceneGlassY0 = 12;
constexpr int kSceneGlassX1 = 216;
constexpr int kSceneGlassY1 = 70;

void draw_window_frame(const Canvas& canvas) {
    const int fx0 = kSceneWindowFx0;
    const int fy0 = kSceneWindowFy0;
    const int fx1 = kSceneWindowFx1;
    const int fy1 = kSceneWindowFy1;
    const int glass_x0 = kSceneGlassX0;
    const int glass_y0 = kSceneGlassY0;
    const int glass_x1 = kSceneGlassX1;
    const int glass_y1 = kSceneGlassY1;
    // Frame border around the glass (keep the sky visible inside).
    canvas.rect(fx0, fy0, glass_x0, fy1, 73, 52, 40);
    canvas.rect(glass_x1, fy0, fx1, fy1, 73, 52, 40);
    canvas.rect(fx0, fy0, fx1, glass_y0, 73, 52, 40);
    canvas.rect(fx0, glass_y1, fx1, fy1, 73, 52, 40);
    // Sill.
    canvas.rect(fx0 - 4, fy1 - 2, fx1 + 4, fy1 + 3, 88, 62, 44);
    // Frame highlight.
    canvas.rect(fx0, fy0, fx1, fy0 + 2, 102, 74, 56);
    canvas.rect(fx0, fy0, fx0 + 2, fy1, 96, 70, 52);
}

void draw_mullions(const Canvas& canvas) {
    const int left = kSceneGlassX0;
    const int right = kSceneGlassX1;
    const int top = kSceneGlassY0;
    const int bottom = kSceneGlassY1;
    canvas.rect((left + right) / 2 - 1, top, (left + right) / 2 + 1, bottom, 73, 52, 40);
    canvas.rect(left, (top + bottom) / 2 - 1, right, (top + bottom) / 2 + 1, 73, 52, 40);
}

} // namespace

std::uint32_t autobot_mood_color(std::string_view mood) {
    if (mood == "curious") {
        return 0x7EE0D0;
    }
    if (mood == "wistful") {
        return 0xB8A1FF;
    }
    if (mood == "amused") {
        return 0xF2C97D;
    }
    if (mood == "uneasy") {
        return 0xFF9A7A;
    }
    if (mood == "excited") {
        return 0xFFD166;
    }
    if (mood == "sad" || mood == "cry" || mood == "crying") {
        return 0x86A8E8;
    }
    if (mood == "calm") {
        return 0x9FD8A8;
    }
    return 0x9FD8A8;
}

void render_autobot_scene(std::uint8_t* buffer,
                          int width,
                          int height,
                          double seconds,
                          std::string_view mood,
                          bool talking,
                          bool blink,
                          std::string_view icon_kind,
                          bool weather_valid) {
    if (!buffer || width <= 0 || height <= 0) {
        return;
    }
    Canvas canvas{buffer, width, height};
    draw_room(canvas, width, height);

    draw_sky(canvas, kSceneGlassX0, kSceneGlassY0, kSceneGlassX1, kSceneGlassY1,
             time_of_day_period(), seconds, icon_kind, weather_valid);
    draw_window_frame(canvas);
    draw_mullions(canvas);

    // Speech bubble tail pointing toward Mote.
    for (int y = 94; y <= 112; ++y) {
        const int width = 8 - std::abs(y - 103);
        for (int x = 221; x < 221 + std::max(0, width); ++x) {
            canvas.pixel(x, y, 245, 234, 210);
        }
    }

    draw_mote(canvas, seconds, mood, talking, blink);
}

} // namespace view
