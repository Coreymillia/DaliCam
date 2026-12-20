/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#include "tetriminos_screensaver.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <string_view>

namespace app {
namespace {

constexpr int kWidth = 320;
constexpr int kHeight = 170;

constexpr std::uint16_t kBackground = 0x0841; // very dark blue
constexpr std::uint16_t kBoardBackground = 0x0820;
constexpr std::uint16_t kGridLine = 0x10C3;
constexpr std::uint16_t kFrameColor = 0x3B7F;
constexpr std::uint16_t kPanelColor = 0x18E5;
constexpr std::uint16_t kTextColor = 0xEF7D;
constexpr std::uint16_t kLabelColor = 0x7C9F;
constexpr std::uint16_t kClearFlashColor = 0xFFFF;
constexpr std::array<std::uint16_t, 7> kPieceColors{{
    0x07FF, // I - cyan
    0xFFE0, // O - yellow
    0xA81F, // T - purple
    0x07E0, // S - green
    0xF800, // Z - red
    0x21BF, // J - blue
    0xFD20, // L - orange
}};

void put_pixel(std::uint16_t* pixels, int x, int y, std::uint16_t color) {
    if (static_cast<unsigned int>(x) < static_cast<unsigned int>(kWidth) &&
        static_cast<unsigned int>(y) < static_cast<unsigned int>(kHeight)) {
        pixels[y * kWidth + x] = color;
    }
}

void fill_rect(std::uint16_t* pixels, int x, int y, int w, int h, std::uint16_t color) {
    const int x0 = std::max(0, x);
    const int y0 = std::max(0, y);
    const int x1 = std::min(kWidth, x + w);
    const int y1 = std::min(kHeight, y + h);
    for (int yy = y0; yy < y1; ++yy) {
        for (int xx = x0; xx < x1; ++xx) {
            pixels[yy * kWidth + xx] = color;
        }
    }
}

void draw_rect_outline(std::uint16_t* pixels,
                       int x,
                       int y,
                       int w,
                       int h,
                       std::uint16_t color) {
    fill_rect(pixels, x, y, w, 1, color);
    fill_rect(pixels, x, y + h - 1, w, 1, color);
    fill_rect(pixels, x, y, 1, h, color);
    fill_rect(pixels, x + w - 1, y, 1, h, color);
}

std::uint16_t shade_color(std::uint16_t color, float factor) {
    const int r = (color >> 11) & 0x1F;
    const int g = (color >> 5) & 0x3F;
    const int b = color & 0x1F;
    const auto scale = [factor](int value, int max_value) {
        return std::clamp(static_cast<int>(std::lround(static_cast<float>(value) * factor)),
                          0,
                          max_value);
    };
    return static_cast<std::uint16_t>((scale(r, 31) << 11) |
                                      (scale(g, 63) << 5) |
                                      scale(b, 31));
}

void draw_block(std::uint16_t* pixels, int x, int y, int size, std::uint16_t color) {
    if (size < 3) {
        fill_rect(pixels, x, y, size, size, color);
        return;
    }
    const auto dark = shade_color(color, 0.42f);
    const auto light = shade_color(color, 1.42f);
    const auto shadow = shade_color(color, 0.68f);
    fill_rect(pixels, x, y, size, size, dark);
    fill_rect(pixels, x + 1, y + 1, size - 2, size - 2, color);
    fill_rect(pixels, x + 1, y + 1, size - 2, 1, light);
    fill_rect(pixels, x + 1, y + 1, 1, size - 2, light);
    fill_rect(pixels, x + 1, y + size - 2, size - 2, 1, shadow);
    fill_rect(pixels, x + size - 2, y + 1, 1, size - 2, shadow);
}

const std::array<std::uint8_t, 5>* glyph_for(char ch) {
    static constexpr std::array<std::uint8_t, 5> kT{{7, 2, 2, 2, 2}};
    static constexpr std::array<std::uint8_t, 5> kE{{7, 4, 6, 4, 7}};
    static constexpr std::array<std::uint8_t, 5> kR{{6, 5, 6, 5, 5}};
    static constexpr std::array<std::uint8_t, 5> kI{{7, 2, 2, 2, 7}};
    static constexpr std::array<std::uint8_t, 5> kS{{7, 4, 7, 1, 7}};
    static constexpr std::array<std::uint8_t, 5> kN{{5, 7, 7, 7, 5}};
    static constexpr std::array<std::uint8_t, 5> kX{{5, 5, 2, 5, 5}};
    static constexpr std::array<std::uint8_t, 5> kL{{4, 4, 4, 4, 7}};
    static constexpr std::array<std::uint8_t, 5> k0{{7, 5, 5, 5, 7}};
    static constexpr std::array<std::uint8_t, 5> k1{{2, 6, 2, 2, 7}};
    static constexpr std::array<std::uint8_t, 5> k2{{7, 1, 7, 4, 7}};
    static constexpr std::array<std::uint8_t, 5> k3{{7, 1, 7, 1, 7}};
    static constexpr std::array<std::uint8_t, 5> k4{{5, 5, 7, 1, 1}};
    static constexpr std::array<std::uint8_t, 5> k5{{7, 4, 7, 1, 7}};
    static constexpr std::array<std::uint8_t, 5> k6{{7, 4, 7, 5, 7}};
    static constexpr std::array<std::uint8_t, 5> k7{{7, 1, 1, 1, 1}};
    static constexpr std::array<std::uint8_t, 5> k8{{7, 5, 7, 5, 7}};
    static constexpr std::array<std::uint8_t, 5> k9{{7, 5, 7, 1, 7}};
    switch (ch) {
        case 'T': return &kT;
        case 'E': return &kE;
        case 'R': return &kR;
        case 'I': return &kI;
        case 'S': return &kS;
        case 'N': return &kN;
        case 'X': return &kX;
        case 'L': return &kL;
        case '0': return &k0;
        case '1': return &k1;
        case '2': return &k2;
        case '3': return &k3;
        case '4': return &k4;
        case '5': return &k5;
        case '6': return &k6;
        case '7': return &k7;
        case '8': return &k8;
        case '9': return &k9;
        default: return nullptr;
    }
}

void draw_text(std::uint16_t* pixels,
               std::string_view text,
               int x,
               int y,
               int scale,
               std::uint16_t color) {
    int cursor_x = x;
    for (const char ch : text) {
        if (ch == ' ') {
            cursor_x += 2 * scale;
            continue;
        }
        const auto* glyph = glyph_for(ch);
        if (!glyph) {
            cursor_x += 4 * scale;
            continue;
        }
        for (int row = 0; row < 5; ++row) {
            for (int col = 0; col < 3; ++col) {
                if (((*glyph)[static_cast<std::size_t>(row)] >> (2 - col)) & 1u) {
                    fill_rect(pixels,
                              cursor_x + col * scale,
                              y + row * scale,
                              scale,
                              scale,
                              color);
                }
            }
        }
        cursor_x += 4 * scale;
    }
}

} // namespace

std::uint32_t TetriminosScreensaver::next_random() {
    rng_ ^= rng_ << 13;
    rng_ ^= rng_ >> 17;
    rng_ ^= rng_ << 5;
    return rng_;
}

int TetriminosScreensaver::random_type() {
    return static_cast<int>(next_random() % kBasePieces.size());
}

TetriminosScreensaver::Cell TetriminosScreensaver::rotate_cell(Cell cell, int rotation) {
    for (int i = 0; i < rotation; ++i) {
        const int nx = 3 - cell.y;
        const int ny = cell.x;
        cell.x = nx;
        cell.y = ny;
    }
    return cell;
}

bool TetriminosScreensaver::piece_fits(int type, int rotation, int x, int y) const {
    if (type < 0 || type >= static_cast<int>(kBasePieces.size())) {
        return false;
    }
    for (const auto& base : kBasePieces[static_cast<std::size_t>(type)]) {
        const auto cell = rotate_cell(base, rotation);
        const int column = x + cell.x;
        const int row = y + cell.y;
        if (column < 0 || column >= kColumns || row >= kRows) {
            return false;
        }
        if (row >= 0 && board_[static_cast<std::size_t>(row * kColumns + column)] != 0) {
            return false;
        }
    }
    return true;
}

int TetriminosScreensaver::landing_y_for(int type, int rotation, int x) const {
    int y = -4;
    while (piece_fits(type, rotation, x, y + 1)) {
        ++y;
    }
    for (const auto& base : kBasePieces[static_cast<std::size_t>(type)]) {
        const auto cell = rotate_cell(base, rotation);
        if (y + cell.y < 0) {
            return -1;
        }
    }
    return y;
}

long long TetriminosScreensaver::evaluate_placement(int type, int rotation, int x, int y) const {
    auto trial = board_;
    for (const auto& base : kBasePieces[static_cast<std::size_t>(type)]) {
        const auto cell = rotate_cell(base, rotation);
        const int column = x + cell.x;
        const int row = y + cell.y;
        if (column < 0 || column >= kColumns || row < 0 || row >= kRows) {
            return -1000000000LL;
        }
        trial[static_cast<std::size_t>(row * kColumns + column)] =
            static_cast<std::uint8_t>(type + 1);
    }

    int lines = 0;
    for (int row = kRows - 1; row >= 0; --row) {
        bool full = true;
        for (int col = 0; col < kColumns; ++col) {
            if (trial[static_cast<std::size_t>(row * kColumns + col)] == 0) {
                full = false;
                break;
            }
        }
        if (full) {
            ++lines;
            for (int r = row; r > 0; --r) {
                for (int col = 0; col < kColumns; ++col) {
                    trial[static_cast<std::size_t>(r * kColumns + col)] =
                        trial[static_cast<std::size_t>((r - 1) * kColumns + col)];
                }
            }
            for (int col = 0; col < kColumns; ++col) {
                trial[static_cast<std::size_t>(col)] = 0;
            }
            ++row;
        }
    }

    int aggregate_height = 0;
    int holes = 0;
    int max_height = 0;
    std::array<int, kColumns> heights{};
    for (int col = 0; col < kColumns; ++col) {
        int height = 0;
        bool block_seen = false;
        for (int row = 0; row < kRows; ++row) {
            const auto value = trial[static_cast<std::size_t>(row * kColumns + col)];
            if (value != 0) {
                if (!block_seen) {
                    block_seen = true;
                    height = kRows - row;
                }
            }
            else if (block_seen) {
                ++holes;
            }
        }
        heights[static_cast<std::size_t>(col)] = height;
        aggregate_height += height;
        max_height = std::max(max_height, height);
    }
    int bumpiness = 0;
    for (int col = 0; col + 1 < kColumns; ++col) {
        bumpiness += std::abs(heights[static_cast<std::size_t>(col)] -
                              heights[static_cast<std::size_t>(col + 1)]);
    }
    return static_cast<long long>(lines) * 100000LL -
           static_cast<long long>(holes) * 3200LL -
           static_cast<long long>(bumpiness) * 450LL -
           static_cast<long long>(aggregate_height) * 120LL -
           static_cast<long long>(max_height) * 90LL;
}

void TetriminosScreensaver::choose_ai_target() {
    int best_x = current_.x;
    int best_rotation = current_.rotation;
    long long best_score = -1000000001LL;
    bool found = false;
    for (int rotation = 0; rotation < 4; ++rotation) {
        for (int x = -3; x < kColumns; ++x) {
            const int landing_y = landing_y_for(current_.type, rotation, x);
            if (landing_y < 0) {
                continue;
            }
            const auto score = evaluate_placement(current_.type, rotation, x, landing_y);
            if (score > best_score ||
                (score == best_score && (next_random() & 1u))) {
                best_score = score;
                best_x = x;
                best_rotation = rotation;
                found = true;
            }
        }
    }
    if (found) {
        target_x_ = best_x;
        target_rotation_ = best_rotation;
    }
    else {
        target_x_ = current_.x;
        target_rotation_ = current_.rotation;
    }
}

void TetriminosScreensaver::spawn_piece() {
    if (!piece_fits(next_type_, 0, 3, 0)) {
        board_.fill(0);
        lines_cleared_ = 0;
        clearing_count_ = 0;
        clearing_rows_.fill(-1);
    }
    current_.type = next_type_;
    current_.x = 3;
    current_.y = 0;
    current_.rotation = 0;
    next_type_ = random_type();
    fall_accumulator_ = 0.0f;
    ai_accumulator_ = 0.0f;
    piece_active_ = true;
    choose_ai_target();
}

bool TetriminosScreensaver::try_move(int dx, int dy) {
    if (!piece_active_) {
        return false;
    }
    if (!piece_fits(current_.type, current_.rotation, current_.x + dx, current_.y + dy)) {
        return false;
    }
    current_.x += dx;
    current_.y += dy;
    return true;
}

bool TetriminosScreensaver::try_rotate(int direction) {
    if (!piece_active_) {
        return false;
    }
    const int next_rotation = (current_.rotation + (direction >= 0 ? 1 : 3)) % 4;
    if (!piece_fits(current_.type, next_rotation, current_.x, current_.y)) {
        return false;
    }
    current_.rotation = next_rotation;
    return true;
}

void TetriminosScreensaver::lock_piece() {
    if (!piece_active_) {
        return;
    }
    for (const auto& base : kBasePieces[static_cast<std::size_t>(current_.type)]) {
        const auto cell = rotate_cell(base, current_.rotation);
        const int column = current_.x + cell.x;
        const int row = current_.y + cell.y;
        if (column >= 0 && column < kColumns && row >= 0 && row < kRows) {
            board_[static_cast<std::size_t>(row * kColumns + column)] =
                static_cast<std::uint8_t>(current_.type + 1);
        }
    }
    piece_active_ = false;
    clearing_count_ = 0;
    clearing_rows_.fill(-1);
    for (int row = 0; row < kRows; ++row) {
        bool full = true;
        for (int col = 0; col < kColumns; ++col) {
            if (board_[static_cast<std::size_t>(row * kColumns + col)] == 0) {
                full = false;
                break;
            }
        }
        if (full && clearing_count_ < static_cast<int>(clearing_rows_.size())) {
            clearing_rows_[static_cast<std::size_t>(clearing_count_++)] = row;
        }
    }
    if (clearing_count_ > 0) {
        clear_timer_ = 0.26f;
    }
    else {
        spawn_piece();
    }
}

void TetriminosScreensaver::finish_line_clear() {
    std::array<bool, kRows> clear_map{};
    for (int index = 0; index < clearing_count_; ++index) {
        const int row = clearing_rows_[static_cast<std::size_t>(index)];
        if (row >= 0 && row < kRows) {
            clear_map[static_cast<std::size_t>(row)] = true;
        }
    }
    std::array<std::uint8_t, kColumns * kRows> next_board{};
    int write_row = kRows - 1;
    for (int row = kRows - 1; row >= 0; --row) {
        if (clear_map[static_cast<std::size_t>(row)]) {
            continue;
        }
        for (int col = 0; col < kColumns; ++col) {
            next_board[static_cast<std::size_t>(write_row * kColumns + col)] =
                board_[static_cast<std::size_t>(row * kColumns + col)];
        }
        --write_row;
    }
    board_ = next_board;
    lines_cleared_ += clearing_count_;
    clearing_count_ = 0;
    clearing_rows_.fill(-1);
    spawn_piece();
}

void TetriminosScreensaver::step_ai(float dt) {
    if (!piece_active_) {
        return;
    }
    ai_accumulator_ += dt;
    constexpr float kAiStep = 0.045f;
    while (ai_accumulator_ >= kAiStep && piece_active_) {
        ai_accumulator_ -= kAiStep;
        if (current_.rotation != target_rotation_) {
            const int diff = (target_rotation_ - current_.rotation + 4) % 4;
            const int direction = diff == 3 ? -1 : 1;
            if (!try_rotate(direction) && !try_rotate(-direction)) {
                break;
            }
            continue;
        }
        if (current_.x < target_x_) {
            if (!try_move(1, 0)) {
                break;
            }
            continue;
        }
        if (current_.x > target_x_) {
            if (!try_move(-1, 0)) {
                break;
            }
            continue;
        }
        break;
    }
}

void TetriminosScreensaver::reset() {
    board_.fill(0);
    lines_cleared_ = 0;
    clearing_count_ = 0;
    clearing_rows_.fill(-1);
    clear_timer_ = 0.0f;
    fall_accumulator_ = 0.0f;
    ai_accumulator_ = 0.0f;
    piece_active_ = false;
    last_seconds_ = -1.0f;
    rng_ = static_cast<std::uint32_t>(
        std::chrono::steady_clock::now().time_since_epoch().count()) | 1u;
    current_ = {};
    next_type_ = random_type();
    spawn_piece();
    initialized_ = true;
}

void TetriminosScreensaver::render(std::vector<std::uint16_t>& pixels, float seconds) {
    if (!initialized_ || seconds < last_seconds_ - 0.05f) {
        reset();
    }
    const float dt = last_seconds_ < 0.0f ? 0.0f : std::clamp(seconds - last_seconds_, 0.0f, 0.25f);
    last_seconds_ = seconds;

    if (clearing_count_ > 0) {
        clear_timer_ -= dt;
        if (clear_timer_ <= 0.0f) {
            finish_line_clear();
        }
    }
    else if (piece_active_) {
        step_ai(dt);
        fall_accumulator_ += dt;
        const float fall_interval = std::max(0.24f, 0.58f - static_cast<float>(lines_cleared_) * 0.004f);
        while (fall_accumulator_ >= fall_interval && piece_active_) {
            fall_accumulator_ -= fall_interval;
            if (!try_move(0, 1)) {
                lock_piece();
                break;
            }
        }
    }

    if (pixels.size() < static_cast<std::size_t>(kWidth) * static_cast<std::size_t>(kHeight)) {
        return;
    }
    std::uint16_t* screen = pixels.data();
    fill_rect(screen, 0, 0, kWidth, kHeight, kBackground);

    // Side panel backgrounds and frames.
    draw_rect_outline(screen, 16, 8, 92, 154, kPanelColor);
    draw_rect_outline(screen, 212, 8, 92, 154, kPanelColor);
    draw_rect_outline(screen, kBoardX - 3, kBoardY - 3, kColumns * kCell + 6, kRows * kCell + 6, kFrameColor);
    fill_rect(screen, kBoardX, kBoardY, kColumns * kCell, kRows * kCell, kBoardBackground);

    // Grid.
    for (int col = 1; col < kColumns; ++col) {
        fill_rect(screen, kBoardX + col * kCell, kBoardY, 1, kRows * kCell, kGridLine);
    }
    for (int row = 1; row < kRows; ++row) {
        fill_rect(screen, kBoardX, kBoardY + row * kCell, kColumns * kCell, 1, kGridLine);
    }

    // Locked blocks.
    for (int row = 0; row < kRows; ++row) {
        for (int col = 0; col < kColumns; ++col) {
            const auto value = board_[static_cast<std::size_t>(row * kColumns + col)];
            if (value == 0) {
                continue;
            }
            const auto color = kPieceColors[static_cast<std::size_t>((value - 1) % kPieceColors.size())];
            draw_block(screen,
                       kBoardX + col * kCell,
                       kBoardY + row * kCell,
                       kCell,
                       color);
        }
    }

    // Pending completed rows flash.
    if (clearing_count_ > 0 && (static_cast<int>(seconds * 20.0f) % 2 == 0)) {
        for (int index = 0; index < clearing_count_; ++index) {
            const int row = clearing_rows_[static_cast<std::size_t>(index)];
            if (row >= 0 && row < kRows) {
                fill_rect(screen,
                          kBoardX + 1,
                          kBoardY + row * kCell + 1,
                          kColumns * kCell - 2,
                          kCell - 2,
                          kClearFlashColor);
            }
        }
    }

    // Current falling piece.
    if (piece_active_) {
        const auto color = kPieceColors[static_cast<std::size_t>(current_.type % kPieceColors.size())];
        for (const auto& base : kBasePieces[static_cast<std::size_t>(current_.type)]) {
            const auto cell = rotate_cell(base, current_.rotation);
            const int col = current_.x + cell.x;
            const int row = current_.y + cell.y;
            if (col >= 0 && col < kColumns && row >= 0 && row < kRows) {
                draw_block(screen,
                           kBoardX + col * kCell,
                           kBoardY + row * kCell,
                           kCell,
                           color);
            }
        }
    }

    // Left panel: title and next piece preview.
    draw_text(screen, "TETRIS", 38, 18, 2, kTextColor);
    draw_text(screen, "NEXT", 50, 48, 2, kLabelColor);
    draw_rect_outline(screen, 28, 64, 68, 54, kFrameColor);
    if (next_type_ >= 0 && next_type_ < static_cast<int>(kBasePieces.size())) {
        int min_x = 4;
        int max_x = -1;
        int min_y = 4;
        int max_y = -1;
        for (const auto& base : kBasePieces[static_cast<std::size_t>(next_type_)]) {
            min_x = std::min(min_x, base.x);
            max_x = std::max(max_x, base.x);
            min_y = std::min(min_y, base.y);
            max_y = std::max(max_y, base.y);
        }
        const int width = (max_x - min_x + 1) * kCell;
        const int height = (max_y - min_y + 1) * kCell;
        const int origin_x = 28 + (68 - width) / 2 - min_x * kCell;
        const int origin_y = 64 + (54 - height) / 2 - min_y * kCell;
        const auto color = kPieceColors[static_cast<std::size_t>(next_type_ % kPieceColors.size())];
        for (const auto& cell : kBasePieces[static_cast<std::size_t>(next_type_)]) {
            draw_block(screen, origin_x + cell.x * kCell, origin_y + cell.y * kCell, kCell, color);
        }
    }

    // Right panel: lines cleared count.
    draw_text(screen, "LINES", 228, 48, 2, kLabelColor);
    const std::string line_text = std::to_string(lines_cleared_);
    const int line_scale = 3;
    const int line_width = static_cast<int>(line_text.size()) * 4 * line_scale - line_scale;
    draw_text(screen,
              line_text,
              212 + (92 - line_width) / 2,
              82,
              line_scale,
              kTextColor);
    draw_text(screen, "TETRIS", 212 + (92 - 6 * 4) / 2, 138, 1, kPanelColor);
}

} // namespace app
