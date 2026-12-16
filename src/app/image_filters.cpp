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
#include <cstdlib>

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

std::uint32_t hash_u32(std::uint32_t x, std::uint32_t y, std::uint32_t seed) {
    std::uint32_t h = x * 374761393u + y * 668265263u + seed * 2246822519u;
    h ^= h >> 13;
    h *= 1274126177u;
    h ^= h >> 16;
    return h;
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

void apply_noir(std::vector<std::uint16_t>& pixels,
                int width,
                int height,
                std::uint32_t frame_seed) {
    for (int y = 0; y < height; ++y) {
        const int dy = height > 1 ? std::abs(2 * y - height + 1) * 256 / height : 0;
        for (int x = 0; x < width; ++x) {
            const std::size_t index = static_cast<std::size_t>(y) * static_cast<std::size_t>(width) +
                                      static_cast<std::size_t>(x);
            std::uint8_t r = 0;
            std::uint8_t g = 0;
            std::uint8_t b = 0;
            unpack_rgb565(pixels[index], r, g, b);
            const int luma = luminance(r, g, b);
            const int contrasted = (luma - 128) * 155 / 100 + 128;
            const int grain = static_cast<int>(hash_u32(static_cast<std::uint32_t>(x),
                                                        static_cast<std::uint32_t>(y),
                                                        frame_seed) &
                                               15u) -
                              7;
            const int dx = width > 1 ? std::abs(2 * x - width + 1) * 256 / width : 0;
            const int vignette = std::max(180, 256 - (dx * dx + dy * dy) / 750);
            const int gray = std::max(0, std::min(255, contrasted + grain)) * vignette / 256;
            const auto packed = clamp_u8(gray);
            pixels[index] = pack_rgb565(packed, packed, packed);
        }
    }
}

void apply_vhs(std::vector<std::uint16_t>& pixels,
               int width,
               int height,
               std::uint32_t frame_seed) {
    const auto source = pixels;
    const std::uint32_t tracking_phase = frame_seed / 3u;
    for (int y = 0; y < height; ++y) {
        const int tracking =
            ((static_cast<std::uint32_t>(y) + tracking_phase) % 37u) == 0u ? 10 : 0;
        const int wave =
            static_cast<int>(hash_u32(0u, static_cast<std::uint32_t>(y), frame_seed / 2u) % 3u) - 1;
        const int shift = tracking + wave;
        const bool scanline_dark = (y & 1) != 0;
        for (int x = 0; x < width; ++x) {
            const int sx = std::clamp(x + shift, 0, width - 1);
            const int rx = std::clamp(sx - 2, 0, width - 1);
            const int bx = std::clamp(sx + 2, 0, width - 1);
            const std::size_t row = static_cast<std::size_t>(y) * static_cast<std::size_t>(width);
            std::uint8_t cr = 0, cg = 0, cb = 0;
            std::uint8_t rr = 0, rg = 0, rb = 0;
            std::uint8_t br = 0, bg = 0, bb = 0;
            unpack_rgb565(source[row + static_cast<std::size_t>(sx)], cr, cg, cb);
            unpack_rgb565(source[row + static_cast<std::size_t>(rx)], rr, rg, rb);
            unpack_rgb565(source[row + static_cast<std::size_t>(bx)], br, bg, bb);

            int r = (static_cast<int>(cr) * 3 + static_cast<int>(rr)) / 4;
            int g = cg;
            int b = (static_cast<int>(cb) * 3 + static_cast<int>(bb)) / 4;
            r = r * 85 / 100 + 18;
            g = g * 85 / 100 + 18;
            b = b * 88 / 100 + 24;

            const int noise = static_cast<int>(hash_u32(static_cast<std::uint32_t>(x),
                                                        static_cast<std::uint32_t>(y),
                                                        frame_seed) &
                                               31u) -
                              16;
            r += noise;
            g += noise;
            b += noise;
            if (tracking > 0) {
                r += 18;
                g += 18;
                b += 22;
            }
            if (scanline_dark) {
                r = r * 80 / 100;
                g = g * 80 / 100;
                b = b * 80 / 100;
            }
            const std::size_t index = row + static_cast<std::size_t>(x);
            pixels[index] = pack_rgb565(clamp_u8(r), clamp_u8(g), clamp_u8(b));
        }
    }
}

void apply_glitch(std::vector<std::uint16_t>& pixels,
                  int width,
                  int height,
                  std::uint32_t frame_seed) {
    const auto source = pixels;
    const std::uint32_t band_phase = (frame_seed / 4u) % 97u;
    for (int y = 0; y < height; ++y) {
        const std::uint32_t band = (static_cast<std::uint32_t>(y) + band_phase) / 6u;
        int band_shift = 0;
        bool band_corrupt = false;
        if ((hash_u32(band, 3u, frame_seed / 8u) % 11u) == 0u) {
            band_shift = static_cast<int>(hash_u32(band, 7u, frame_seed) % 29u) - 14;
            band_corrupt = (hash_u32(band, 13u, frame_seed) & 1u) != 0u;
        }
        int row_shift = 0;
        if ((hash_u32(0u, static_cast<std::uint32_t>(y), frame_seed) % 29u) == 0u) {
            row_shift = static_cast<int>(hash_u32(1u, static_cast<std::uint32_t>(y), frame_seed) % 41u) - 20;
        }
        const int shift = band_shift + row_shift;
        const std::size_t row = static_cast<std::size_t>(y) * static_cast<std::size_t>(width);
        for (int x = 0; x < width; ++x) {
            const int rx = std::clamp(x + shift - 3, 0, width - 1);
            const int gx = std::clamp(x + shift, 0, width - 1);
            const int bx = std::clamp(x + shift + 3, 0, width - 1);
            std::uint8_t r0 = 0, g0 = 0, b0 = 0;
            std::uint8_t r1 = 0, g1 = 0, b1 = 0;
            std::uint8_t r2 = 0, g2 = 0, b2 = 0;
            unpack_rgb565(source[row + static_cast<std::size_t>(rx)], r0, g0, b0);
            unpack_rgb565(source[row + static_cast<std::size_t>(gx)], r1, g1, b1);
            unpack_rgb565(source[row + static_cast<std::size_t>(bx)], r2, g2, b2);
            int r = r0;
            int g = g1;
            int b = b2;
            if (band_corrupt) {
                const int kind = static_cast<int>(hash_u32(static_cast<std::uint32_t>(x / 12),
                                                           band,
                                                           frame_seed) %
                                                   3u);
                if (kind == 0) {
                    r += 90;
                    g += 10;
                    b += 80;
                }
                else if (kind == 1) {
                    r += 10;
                    g += 70;
                    b += 90;
                }
                else {
                    r = 255 - r;
                    g = 255 - g;
                    b = 255 - b;
                }
            }
            const std::size_t index = row + static_cast<std::size_t>(x);
            pixels[index] = pack_rgb565(clamp_u8(r), clamp_u8(g), clamp_u8(b));
        }
    }
}

void apply_bloom(std::vector<std::uint16_t>& pixels, int width, int height) {
    constexpr int kBlock = 2;
    const int gw = std::max(1, (width + kBlock - 1) / kBlock);
    const int gh = std::max(1, (height + kBlock - 1) / kBlock);
    std::vector<std::array<int, 3>> glow(static_cast<std::size_t>(gw) * static_cast<std::size_t>(gh));

    for (int gy = 0; gy < gh; ++gy) {
        for (int gx = 0; gx < gw; ++gx) {
            int sum_r = 0, sum_g = 0, sum_b = 0, count = 0;
            const int y0 = gy * kBlock;
            const int x0 = gx * kBlock;
            for (int y = y0; y < std::min(height, y0 + kBlock); ++y) {
                for (int x = x0; x < std::min(width, x0 + kBlock); ++x) {
                    std::uint8_t r = 0, g = 0, b = 0;
                    unpack_rgb565(pixels[static_cast<std::size_t>(y) * static_cast<std::size_t>(width) +
                                        static_cast<std::size_t>(x)],
                                  r, g, b);
                    sum_r += r;
                    sum_g += g;
                    sum_b += b;
                    ++count;
                }
            }
            const int avg_r = count > 0 ? sum_r / count : 0;
            const int avg_g = count > 0 ? sum_g / count : 0;
            const int avg_b = count > 0 ? sum_b / count : 0;
            const int luma = luminance(static_cast<std::uint8_t>(avg_r),
                                       static_cast<std::uint8_t>(avg_g),
                                       static_cast<std::uint8_t>(avg_b));
            const int weight = 35 + std::max(0, luma - 64) * 65 / 191;
            glow[static_cast<std::size_t>(gy) * static_cast<std::size_t>(gw) + static_cast<std::size_t>(gx)] = {
                std::max(0, avg_r - 48) * weight / 100,
                std::max(0, avg_g - 48) * weight / 100,
                std::max(0, avg_b - 48) * weight / 100,
            };
        }
    }

    const auto blur = [&](bool horizontal) {
        const auto source = glow;
        const int radius = 3;
        for (int gy = 0; gy < gh; ++gy) {
            for (int gx = 0; gx < gw; ++gx) {
                int sum_r = 0, sum_g = 0, sum_b = 0, count = 0;
                for (int d = -radius; d <= radius; ++d) {
                    const int sx = horizontal ? std::clamp(gx + d, 0, gw - 1) : gx;
                    const int sy = horizontal ? gy : std::clamp(gy + d, 0, gh - 1);
                    const auto& value = source[static_cast<std::size_t>(sy) * static_cast<std::size_t>(gw) +
                                               static_cast<std::size_t>(sx)];
                    sum_r += value[0];
                    sum_g += value[1];
                    sum_b += value[2];
                    ++count;
                }
                glow[static_cast<std::size_t>(gy) * static_cast<std::size_t>(gw) + static_cast<std::size_t>(gx)] = {
                    sum_r / count,
                    sum_g / count,
                    sum_b / count,
                };
            }
        }
    };
    blur(true);
    blur(false);

    for (int y = 0; y < height; ++y) {
        const int sy_num = y * gh;
        const int sy0 = sy_num / height;
        const int sy1 = std::min(gh - 1, sy0 + 1);
        const int wy = (sy_num % height) * 256 / height;
        for (int x = 0; x < width; ++x) {
            const int sx_num = x * gw;
            const int sx0 = sx_num / width;
            const int sx1 = std::min(gw - 1, sx0 + 1);
            const int wx = (sx_num % width) * 256 / width;
            const auto& c00 = glow[static_cast<std::size_t>(sy0) * static_cast<std::size_t>(gw) +
                                   static_cast<std::size_t>(sx0)];
            const auto& c10 = glow[static_cast<std::size_t>(sy0) * static_cast<std::size_t>(gw) +
                                   static_cast<std::size_t>(sx1)];
            const auto& c01 = glow[static_cast<std::size_t>(sy1) * static_cast<std::size_t>(gw) +
                                   static_cast<std::size_t>(sx0)];
            const auto& c11 = glow[static_cast<std::size_t>(sy1) * static_cast<std::size_t>(gw) +
                                   static_cast<std::size_t>(sx1)];
            const auto sample = [&](int channel) {
                const int top = c00[static_cast<std::size_t>(channel)] * (256 - wx) +
                                c10[static_cast<std::size_t>(channel)] * wx;
                const int bottom = c01[static_cast<std::size_t>(channel)] * (256 - wx) +
                                   c11[static_cast<std::size_t>(channel)] * wx;
                return (top * (256 - wy) + bottom * wy) / (256 * 256);
            };
            const std::size_t index = static_cast<std::size_t>(y) * static_cast<std::size_t>(width) +
                                      static_cast<std::size_t>(x);
            std::uint8_t r = 0, g = 0, b = 0;
            unpack_rgb565(pixels[index], r, g, b);
            const int out_r = static_cast<int>(r) * 88 / 100 + 10 + sample(0) * 95 / 100;
            const int out_g = static_cast<int>(g) * 88 / 100 + 10 + sample(1) * 95 / 100;
            const int out_b = static_cast<int>(b) * 88 / 100 + 10 + sample(2) * 95 / 100;
            pixels[index] = pack_rgb565(clamp_u8(out_r), clamp_u8(out_g), clamp_u8(out_b));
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
        case ImageFilter::Vhs:
            return "vhs";
        case ImageFilter::Glitch:
            return "glitch";
        case ImageFilter::Noir:
            return "noir";
        case ImageFilter::Bloom:
            return "bloom";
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
        case ImageFilter::Vhs:
            return "VHS";
        case ImageFilter::Glitch:
            return "GLITCH";
        case ImageFilter::Noir:
            return "NOIR";
        case ImageFilter::Bloom:
            return "BLOOM";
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
    if (id == "vhs") {
        return ImageFilter::Vhs;
    }
    if (id == "glitch") {
        return ImageFilter::Glitch;
    }
    if (id == "noir") {
        return ImageFilter::Noir;
    }
    if (id == "bloom" || id == "dream") {
        return ImageFilter::Bloom;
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
                               ImageFilter filter,
                               std::uint32_t frame_seed) {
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
        case ImageFilter::Vhs:
            apply_vhs(pixels, width, height, frame_seed);
            break;
        case ImageFilter::Glitch:
            apply_glitch(pixels, width, height, frame_seed);
            break;
        case ImageFilter::Noir:
            apply_noir(pixels, width, height, frame_seed);
            break;
        case ImageFilter::Bloom:
            apply_bloom(pixels, width, height);
            break;
        case ImageFilter::Original:
        case ImageFilter::Count:
            break;
    }
}

} // namespace app
