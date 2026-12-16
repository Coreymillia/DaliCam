/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 *
 * Effect set inspired by the open-source FXCam project (MIT License) and the
 * installed CyberCam look set on CardputerZero. The implementations below are
 * written for DaliCam's RGB565 preview and capture pipeline.
 */

#include "image_filters.h"

#include <algorithm>
#include <array>
#include <cstddef>

namespace app {
namespace {

std::uint8_t clamp_u8(int value) {
    return static_cast<std::uint8_t>(std::max(0, std::min(255, value)));
}

std::uint16_t pack_rgb565(std::uint8_t r, std::uint8_t g, std::uint8_t b) {
    return static_cast<std::uint16_t>(((r & 0xF8u) << 8) | ((g & 0xFCu) << 3) | (b >> 3));
}

void unpack_rgb565(std::uint16_t pixel, std::uint8_t& r, std::uint8_t& g, std::uint8_t& b) {
    r = static_cast<std::uint8_t>(((pixel >> 11) & 0x1Fu) * 255 / 31);
    g = static_cast<std::uint8_t>(((pixel >> 5) & 0x3Fu) * 255 / 63);
    b = static_cast<std::uint8_t>((pixel & 0x1Fu) * 255 / 31);
}

int luminance(std::uint8_t r, std::uint8_t g, std::uint8_t b) {
    return (77 * r + 150 * g + 29 * b) >> 8;
}

std::uint8_t gameboy_quantize_channel(int value) {
    if (value < 48) {
        return 0;
    }
    if (value < 112) {
        return 85;
    }
    if (value < 192) {
        return 170;
    }
    return 255;
}

struct FilterTables {
    std::array<std::uint8_t, 256> solarize{};
    std::array<std::uint16_t, 256> thermal{};
    std::array<std::uint16_t, 4> gameboy{};

    FilterTables() {
        for (int i = 0; i < 256; ++i) {
            solarize[static_cast<std::size_t>(i)] =
                clamp_u8(i < 128 ? i * 2 : (255 - i) * 2);
        }

        constexpr std::array<std::array<std::uint8_t, 3>, 5> thermal_palette{{
            {{4, 0, 18}},
            {{55, 0, 150}},
            {{245, 20, 35}},
            {{255, 220, 0}},
            {{255, 255, 245}},
        }};
        for (int luma = 0; luma < 256; ++luma) {
            const int segment = std::min(3, luma / 64);
            const int amount = luma - segment * 64;
            const auto mix = [&](std::size_t channel) {
                const int from = thermal_palette[static_cast<std::size_t>(segment)][channel];
                const int to = thermal_palette[static_cast<std::size_t>(segment + 1)][channel];
                return clamp_u8(from + (to - from) * amount / 64);
            };
            thermal[static_cast<std::size_t>(luma)] = pack_rgb565(mix(0), mix(1), mix(2));
        }

        constexpr std::array<std::array<std::uint8_t, 3>, 4> gameboy_palette{{
            {{15, 56, 15}},
            {{48, 98, 48}},
            {{139, 172, 15}},
            {{155, 188, 15}},
        }};
        for (std::size_t i = 0; i < gameboy_palette.size(); ++i) {
            gameboy[i] = pack_rgb565(gameboy_palette[i][0],
                                     gameboy_palette[i][1],
                                     gameboy_palette[i][2]);
        }
    }
};

const FilterTables& filter_tables() {
    static const FilterTables tables;
    return tables;
}

int gameboy_block_size(int width, int height) {
    if (width > 400 || height > 300) {
        return std::max(1, std::max(width / 640, height / 560));
    }
    return std::max(2, std::max(width / 128, height / 112));
}

void apply_solarize(std::vector<std::uint16_t>& pixels, std::size_t pixel_count) {
    const auto& lut = filter_tables().solarize;
    for (std::size_t i = 0; i < pixel_count; ++i) {
        std::uint8_t r = 0;
        std::uint8_t g = 0;
        std::uint8_t b = 0;
        unpack_rgb565(pixels[i], r, g, b);
        pixels[i] = pack_rgb565(lut[r], lut[g], lut[b]);
    }
}

void apply_thermal(std::vector<std::uint16_t>& pixels, std::size_t pixel_count) {
    const auto& lut = filter_tables().thermal;
    for (std::size_t i = 0; i < pixel_count; ++i) {
        std::uint8_t r = 0;
        std::uint8_t g = 0;
        std::uint8_t b = 0;
        unpack_rgb565(pixels[i], r, g, b);
        const auto luma = static_cast<std::size_t>(luminance(r, g, b));
        pixels[i] = lut[luma];
    }
}

void apply_comic(std::vector<std::uint16_t>& pixels, std::size_t pixel_count) {
    for (std::size_t i = 0; i < pixel_count; ++i) {
        std::uint8_t r = 0;
        std::uint8_t g = 0;
        std::uint8_t b = 0;
        unpack_rgb565(pixels[i], r, g, b);
        const int gray = luminance(r, g, b);
        if (gray < 42) {
            pixels[i] = pack_rgb565(8, 8, 12);
            continue;
        }
        const int out_r = gameboy_quantize_channel(gray + (static_cast<int>(r) - gray) * 165 / 100);
        const int out_g = gameboy_quantize_channel(gray + (static_cast<int>(g) - gray) * 165 / 100);
        const int out_b = gameboy_quantize_channel(gray + (static_cast<int>(b) - gray) * 165 / 100);
        pixels[i] = pack_rgb565(static_cast<std::uint8_t>(out_r),
                                static_cast<std::uint8_t>(out_g),
                                static_cast<std::uint8_t>(out_b));
    }
}

void apply_gameboy(std::vector<std::uint16_t>& pixels, int width, int height) {
    constexpr int bayer4[4][4] = {
        {-30, 2, -22, 10},
        {18, -14, 26, -6},
        {-18, 14, -26, 6},
        {30, -2, 22, -10},
    };
    const auto& palette = filter_tables().gameboy;
    const int block = gameboy_block_size(width, height);
    for (int top = 0; top < height; top += block) {
        for (int left = 0; left < width; left += block) {
            const int bottom = std::min(height, top + block);
            const int right = std::min(width, left + block);
            int luma_sum = 0;
            int count = 0;
            for (int y = top; y < bottom; ++y) {
                for (int x = left; x < right; ++x) {
                    std::uint8_t r = 0;
                    std::uint8_t g = 0;
                    std::uint8_t b = 0;
                    unpack_rgb565(pixels[static_cast<std::size_t>(y * width + x)], r, g, b);
                    luma_sum += luminance(r, g, b);
                    ++count;
                }
            }
            const int luma = count > 0 ? luma_sum / count : 0;
            const int offset = bayer4[(top / block) & 3][(left / block) & 3];
            const int dithered = std::max(0, std::min(255, luma + offset));
            const std::size_t index =
                static_cast<std::size_t>(std::min(3, dithered * 4 / 256));
            const auto packed = palette[index];
            for (int y = top; y < bottom; ++y) {
                std::fill(pixels.begin() + static_cast<std::size_t>(y * width + left),
                          pixels.begin() + static_cast<std::size_t>(y * width + right),
                          packed);
            }
        }
    }
}

void apply_neon_edge(std::vector<std::uint16_t>& pixels, int width, int height, std::size_t pixel_count) {
    std::vector<std::uint8_t> luma(pixel_count, 0);
    for (std::size_t i = 0; i < pixel_count; ++i) {
        std::uint8_t r = 0;
        std::uint8_t g = 0;
        std::uint8_t b = 0;
        unpack_rgb565(pixels[i], r, g, b);
        luma[i] = clamp_u8(luminance(r, g, b));
    }

    for (int y = 0; y < height; ++y) {
        const int y0 = std::max(0, y - 1);
        const int y2 = std::min(height - 1, y + 1);
        for (int x = 0; x < width; ++x) {
            const int x0 = std::max(0, x - 1);
            const int x2 = std::min(width - 1, x + 1);
            const auto at = [&](int px, int py) -> int {
                return luma[static_cast<std::size_t>(py) * static_cast<std::size_t>(width) +
                            static_cast<std::size_t>(px)];
            };
            const int gx = -at(x0, y0) + at(x2, y0) - 2 * at(x0, y) + 2 * at(x2, y) -
                           at(x0, y2) + at(x2, y2);
            const int gy = -at(x0, y0) - 2 * at(x, y0) - at(x2, y0) +
                           at(x0, y2) + 2 * at(x, y2) + at(x2, y2);
            const int raw_magnitude = std::min(255, (std::abs(gx) + std::abs(gy)) / 4);
            const int edge = clamp_u8((raw_magnitude - 14) * 2);

            const std::size_t index = static_cast<std::size_t>(y) * static_cast<std::size_t>(width) +
                                      static_cast<std::size_t>(x);
            std::uint8_t r = 0;
            std::uint8_t g = 0;
            std::uint8_t b = 0;
            unpack_rgb565(pixels[index], r, g, b);

            const int base_r = static_cast<int>(r) * 40 / 255;
            const int base_g = static_cast<int>(g) * 45 / 255;
            const int base_b = static_cast<int>(b) * 58 / 255 + 12;
            if (edge <= 0) {
                pixels[index] = pack_rgb565(static_cast<std::uint8_t>(base_r),
                                            static_cast<std::uint8_t>(base_g),
                                            static_cast<std::uint8_t>(base_b));
                continue;
            }

            const int total = std::abs(gx) + std::abs(gy) + 1;
            const int vertical = std::abs(gx) * 255 / total;
            const int horizontal = std::abs(gy) * 255 / total;
            const int edge_r = (255 * (90 * vertical + 10 * horizontal) / 100) / 255;
            const int edge_g = (255 * (15 * vertical + 95 * horizontal) / 100) / 255;
            const int edge_b = 245;
            const int out_r = clamp_u8(base_r + edge * edge_r / 255);
            const int out_g = clamp_u8(base_g + edge * edge_g / 255);
            const int out_b = clamp_u8(base_b + edge * edge_b / 255);
            pixels[index] = pack_rgb565(static_cast<std::uint8_t>(out_r),
                                        static_cast<std::uint8_t>(out_g),
                                        static_cast<std::uint8_t>(out_b));
        }
    }
}

} // namespace

std::string_view image_filter_id(ImageFilter filter) {
    switch (filter) {
        case ImageFilter::Original:
            return "original";
        case ImageFilter::Solarize:
            return "solarize";
        case ImageFilter::NeonEdge:
            return "neon-edge";
        case ImageFilter::Thermal:
            return "thermal";
        case ImageFilter::Comic:
            return "comic";
        case ImageFilter::GameBoy:
            return "gameboy";
        case ImageFilter::Count:
            break;
    }
    return "original";
}

std::string_view image_filter_label(ImageFilter filter) {
    switch (filter) {
        case ImageFilter::Original:
            return "ORIGINAL";
        case ImageFilter::Solarize:
            return "SOLARIZE";
        case ImageFilter::NeonEdge:
            return "NEON EDGE";
        case ImageFilter::Thermal:
            return "THERMAL";
        case ImageFilter::Comic:
            return "COMIC";
        case ImageFilter::GameBoy:
            return "GAME BOY";
        case ImageFilter::Count:
            break;
    }
    return "ORIGINAL";
}

ImageFilter image_filter_from_id(std::string_view id) {
    if (id == "solarize") {
        return ImageFilter::Solarize;
    }
    if (id == "neon-edge" || id == "neon_edge" || id == "neonedge") {
        return ImageFilter::NeonEdge;
    }
    if (id == "thermal") {
        return ImageFilter::Thermal;
    }
    if (id == "comic") {
        return ImageFilter::Comic;
    }
    if (id == "gameboy" || id == "game-boy" || id == "game_boy") {
        return ImageFilter::GameBoy;
    }
    return ImageFilter::Original;
}

ImageFilter image_filter_from_index(std::size_t index) {
    if (index >= kImageFilterCount) {
        return ImageFilter::Original;
    }
    return static_cast<ImageFilter>(index);
}

std::size_t image_filter_index(ImageFilter filter) {
    const auto index = static_cast<std::size_t>(filter);
    return index < kImageFilterCount ? index : 0;
}

ImageFilter step_image_filter(ImageFilter filter, int direction) {
    const int count = static_cast<int>(kImageFilterCount);
    int value = static_cast<int>(image_filter_index(filter));
    value = (value + (direction < 0 ? -1 : 1) + count) % count;
    return static_cast<ImageFilter>(value);
}

void apply_image_filter_rgb565(std::vector<std::uint16_t>& pixels,
                               int width,
                               int height,
                               ImageFilter filter) {
    if (filter == ImageFilter::Original || filter == ImageFilter::Count || width <= 0 || height <= 0) {
        return;
    }
    const std::size_t pixel_count = static_cast<std::size_t>(width) * static_cast<std::size_t>(height);
    if (pixels.size() < pixel_count) {
        return;
    }

    switch (filter) {
        case ImageFilter::Solarize:
            apply_solarize(pixels, pixel_count);
            break;
        case ImageFilter::NeonEdge:
            apply_neon_edge(pixels, width, height, pixel_count);
            break;
        case ImageFilter::Thermal:
            apply_thermal(pixels, pixel_count);
            break;
        case ImageFilter::Comic:
            apply_comic(pixels, pixel_count);
            break;
        case ImageFilter::GameBoy:
            apply_gameboy(pixels, width, height);
            break;
        case ImageFilter::Original:
        case ImageFilter::Count:
            break;
    }
}

} // namespace app
