/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#include "tetris_screen.h"

#include "asset_manager.h"
#include "linux_input.h"
#include "settings.h"
#include "theme.h"
#include "base_viewmodel.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <string>
#include <string_view>
#include <vector>

namespace {

constexpr int kWidth = 320;
constexpr int kHeight = 140;
constexpr int kCols = 10;
constexpr int kRows = 20;
constexpr int kCell = 6;
constexpr int kBoardWidth = kCols * kCell;
constexpr int kBoardHeight = kRows * kCell;
constexpr int kBoardY = 10;
constexpr int kHumanBoardX = 76;
constexpr int kCpuBoardX = 160;
constexpr int kLeftPanelX = 4;
constexpr int kLeftPanelY = 4;
constexpr int kLeftPanelW = 64;
constexpr int kLeftPanelH = 132;
constexpr int kRightPanelX = 228;
constexpr int kRightPanelY = 4;
constexpr int kRightPanelW = 88;
constexpr int kRightPanelH = 132;

constexpr uint16_t kBackground = 0x0841;
constexpr uint16_t kPanelFill = 0x1082;
constexpr uint16_t kPanelBorder = 0x4A69;
constexpr uint16_t kBoardFill = 0x0861;
constexpr uint16_t kGrid = 0x18E4;
constexpr uint16_t kText = 0xE73C;
constexpr uint16_t kTitle = 0x4E7F;
constexpr uint16_t kPieceColors[7] = {
    0x2E9B, 0xFE60, 0xF4C0, 0x2C9F, 0xFC1B, 0x34DF, 0xB81F,
};

struct Cell {
    int x;
    int y;
};

constexpr std::array<std::array<Cell, 4>, 7> kBasePieces = {{
    {{{0, 0}, {1, 0}, {2, 0}, {3, 0}}}, // I
    {{{1, 0}, {2, 0}, {1, 1}, {2, 1}}}, // O
    {{{1, 0}, {0, 1}, {1, 1}, {2, 1}}}, // T
    {{{0, 0}, {0, 1}, {1, 1}, {2, 1}}}, // L
    {{{2, 0}, {0, 1}, {1, 1}, {2, 1}}}, // J
    {{{1, 0}, {2, 0}, {0, 1}, {1, 1}}}, // S
    {{{0, 0}, {1, 0}, {1, 1}, {2, 1}}}, // Z
}};

struct Piece {
    int type{-1};
    int x{3};
    int y{0};
    int rotation{0};
};

struct Player {
    bool cpu{false};
    std::array<uint8_t, kCols * kRows> board{};
    Piece current;
    int next_type{-1};
    int hold_type{-1};
    bool hold_used{false};
    std::array<int, 7> bag{};
    int bag_index{7};
    uint32_t rng{1};
    int lines{0};
    int level{1};
    int start_level{1};
    bool game_over{false};
    bool last_action_rotation{false};
    float fall_accum{0.0f};
    float lock_timer{0.0f};
    float ai_accum{0.0f};
    int target_x{3};
    int target_rot{0};
    float tspin_flash{0.0f};
};

Cell rotate_cell(Cell cell, int rotation) {
    for (int i = 0; i < (rotation & 3); ++i) {
        const int nx = 3 - cell.y;
        const int ny = cell.x;
        cell.x = nx;
        cell.y = ny;
    }
    return cell;
}

Cell piece_cell(int type, int rotation, int index) {
    return rotate_cell(kBasePieces[static_cast<std::size_t>(type)]
                                   [static_cast<std::size_t>(index)],
                       rotation);
}

bool fits(const Player& player, int type, int rotation, int x, int y) {
    if (type < 0 || type >= 7) {
        return false;
    }
    for (int i = 0; i < 4; ++i) {
        const auto cell = piece_cell(type, rotation, i);
        const int bx = x + cell.x;
        const int by = y + cell.y;
        if (bx < 0 || bx >= kCols || by >= kRows) {
            return false;
        }
        if (by >= 0 &&
            player.board[static_cast<std::size_t>(by * kCols + bx)] != 0) {
            return false;
        }
    }
    return true;
}

int ghost_y(const Player& player) {
    int y = player.current.y;
    while (fits(player, player.current.type, player.current.rotation,
                player.current.x, y + 1)) {
        ++y;
    }
    return y;
}

uint32_t next_random(uint32_t& state) {
    if (state == 0) {
        state = 1;
    }
    state ^= state << 13;
    state ^= state >> 17;
    state ^= state << 5;
    return state;
}

int take_bag(Player& player) {
    if (player.bag_index >= 7) {
        for (int i = 0; i < 7; ++i) {
            player.bag[static_cast<std::size_t>(i)] = i;
        }
        for (int i = 6; i > 0; --i) {
            const int j = static_cast<int>(next_random(player.rng) %
                                           static_cast<uint32_t>(i + 1));
            std::swap(player.bag[static_cast<std::size_t>(i)],
                      player.bag[static_cast<std::size_t>(j)]);
        }
        player.bag_index = 0;
    }
    return player.bag[static_cast<std::size_t>(player.bag_index++)];
}

int landing_y(const Player& player, int type, int rotation, int x) {
    int y = 0;
    while (fits(player, type, rotation, x, y + 1)) {
        ++y;
    }
    return y;
}

float evaluate_placement(const Player& player, int type, int rotation, int x,
                         int y) {
    auto board = player.board;
    for (int i = 0; i < 4; ++i) {
        const auto cell = piece_cell(type, rotation, i);
        const int bx = x + cell.x;
        const int by = y + cell.y;
        if (bx >= 0 && bx < kCols && by >= 0 && by < kRows) {
            board[static_cast<std::size_t>(by * kCols + bx)] = 1;
        }
    }

    std::array<int, kCols> heights{};
    int holes = 0;
    for (int col = 0; col < kCols; ++col) {
        bool found = false;
        int height = 0;
        for (int row = 0; row < kRows; ++row) {
            if (board[static_cast<std::size_t>(row * kCols + col)] != 0) {
                if (!found) {
                    height = kRows - row;
                    found = true;
                }
            } else if (found) {
                ++holes;
            }
        }
        heights[static_cast<std::size_t>(col)] = height;
    }

    int aggregate = 0;
    int bumpiness = 0;
    int max_height = 0;
    for (int col = 0; col < kCols; ++col) {
        aggregate += heights[static_cast<std::size_t>(col)];
        max_height = std::max(max_height, heights[static_cast<std::size_t>(col)]);
        if (col > 0) {
            bumpiness += std::abs(heights[static_cast<std::size_t>(col)] -
                                  heights[static_cast<std::size_t>(col - 1)]);
        }
    }

    int completed = 0;
    for (int row = 0; row < kRows; ++row) {
        bool full = true;
        for (int col = 0; col < kCols; ++col) {
            if (board[static_cast<std::size_t>(row * kCols + col)] == 0) {
                full = false;
                break;
            }
        }
        if (full) {
            ++completed;
        }
    }

    return static_cast<float>(completed) * 760.0f -
           static_cast<float>(aggregate) * 5.0f -
           static_cast<float>(holes) * 34.0f -
           static_cast<float>(bumpiness) * 8.0f -
           static_cast<float>(max_height) * 4.0f;
}

void choose_ai_target(Player& player) {
    if (player.current.type < 0) {
        return;
    }
    const int type = player.current.type;
    float best_score = -1.0e9f;
    int best_x = player.current.x;
    int best_rot = player.current.rotation;
    for (int rot = 0; rot < 4; ++rot) {
        for (int x = -3; x < kCols; ++x) {
            bool any_in_bounds = false;
            bool initial_fits = fits(player, type, rot, x, 0);
            if (!initial_fits) {
                continue;
            }
            for (int i = 0; i < 4; ++i) {
                const auto cell = piece_cell(type, rot, i);
                if (x + cell.x >= 0 && x + cell.x < kCols) {
                    any_in_bounds = true;
                }
            }
            if (!any_in_bounds) {
                continue;
            }
            const int y = landing_y(player, type, rot, x);
            const float score = evaluate_placement(player, type, rot, x, y);
            if (score > best_score) {
                best_score = score;
                best_x = x;
                best_rot = rot;
            }
        }
    }
    player.target_x = best_x;
    player.target_rot = best_rot;
}

void spawn_next(Player& player) {
    if (player.next_type < 0) {
        player.next_type = take_bag(player);
    }
    player.current = Piece{player.next_type, 3, 0, 0};
    player.next_type = take_bag(player);
    player.hold_used = false;
    player.fall_accum = 0.0f;
    player.lock_timer = 0.0f;
    player.ai_accum = 0.0f;
    player.last_action_rotation = false;
    if (!fits(player, player.current.type, 0, 3, 0)) {
        player.game_over = true;
        player.current.type = -1;
        return;
    }
    if (player.cpu) {
        choose_ai_target(player);
    }
}

void reset_player(Player& player, bool cpu, int start_level, uint32_t seed) {
    player = Player{};
    player.cpu = cpu;
    player.start_level = std::clamp(start_level, 1,
                                    static_cast<int>(app::Settings::kTetrisMaxLevel));
    player.level = player.start_level;
    player.rng = seed == 0 ? 1 : seed;
    player.bag_index = 7;
    player.hold_type = -1;
    player.next_type = -1;
    spawn_next(player);
}

bool move_piece(Player& player, int dx, int dy, bool clear_rotation) {
    if (player.current.type < 0 ||
        !fits(player, player.current.type, player.current.rotation,
              player.current.x + dx, player.current.y + dy)) {
        return false;
    }
    player.current.x += dx;
    player.current.y += dy;
    if (dx != 0 || clear_rotation) {
        player.last_action_rotation = false;
    }
    if (player.lock_timer > 0.0f) {
        player.lock_timer = 0.0f;
    }
    return true;
}

bool rotate_piece(Player& player, int direction) {
    if (player.current.type < 0) {
        return false;
    }
    if (player.current.type == 1) {
        player.last_action_rotation = false;
        return true;
    }
    static constexpr std::array<Cell, 11> kicks = {{
        {0, 0}, {-1, 0}, {1, 0}, {0, -1}, {-1, -1},
        {1, -1}, {-2, 0}, {2, 0}, {0, -2}, {-2, -1},
        {2, -1},
    }};
    const int new_rot = (player.current.rotation + (direction > 0 ? 1 : 3)) & 3;
    for (const auto& kick : kicks) {
        if (fits(player, player.current.type, new_rot,
                 player.current.x + kick.x, player.current.y + kick.y)) {
            player.current.x += kick.x;
            player.current.y += kick.y;
            player.current.rotation = new_rot;
            player.last_action_rotation = true;
            if (player.lock_timer > 0.0f) {
                player.lock_timer = 0.0f;
            }
            return true;
        }
    }
    return false;
}

void lock_piece(Player& player) {
    if (player.current.type < 0) {
        return;
    }

    bool t_spin = false;
    if (player.current.type == 2 && player.last_action_rotation) {
        Cell center{0, 0};
        bool found_center = false;
        for (int i = 0; i < 4 && !found_center; ++i) {
            const auto cell = piece_cell(player.current.type,
                                         player.current.rotation, i);
            int neighbors = 0;
            for (int j = 0; j < 4; ++j) {
                if (i == j) {
                    continue;
                }
                const auto other = piece_cell(player.current.type,
                                              player.current.rotation, j);
                if (std::abs(cell.x - other.x) + std::abs(cell.y - other.y) == 1) {
                    ++neighbors;
                }
            }
            if (neighbors == 3) {
                center = cell;
                found_center = true;
            }
        }
        if (found_center) {
            const int cx = player.current.x + center.x;
            const int cy = player.current.y + center.y;
            int corners = 0;
            const int offsets[4][2] = {{-1, -1}, {1, -1}, {-1, 1}, {1, 1}};
            for (const auto& offset : offsets) {
                const int bx = cx + offset[0];
                const int by = cy + offset[1];
                if (bx < 0 || bx >= kCols || by >= kRows ||
                    (by >= 0 &&
                     player.board[static_cast<std::size_t>(by * kCols + bx)] != 0)) {
                    ++corners;
                }
            }
            t_spin = corners >= 3;
        }
    }

    for (int i = 0; i < 4; ++i) {
        const auto cell = piece_cell(player.current.type, player.current.rotation, i);
        const int bx = player.current.x + cell.x;
        const int by = player.current.y + cell.y;
        if (bx >= 0 && bx < kCols && by >= 0 && by < kRows) {
            player.board[static_cast<std::size_t>(by * kCols + bx)] = 1;
        }
    }

    int cleared = 0;
    for (int row = kRows - 1; row >= 0;) {
        bool full = true;
        for (int col = 0; col < kCols; ++col) {
            if (player.board[static_cast<std::size_t>(row * kCols + col)] == 0) {
                full = false;
                break;
            }
        }
        if (full) {
            for (int r = row; r > 0; --r) {
                for (int col = 0; col < kCols; ++col) {
                    player.board[static_cast<std::size_t>(r * kCols + col)] =
                        player.board[static_cast<std::size_t>((r - 1) * kCols + col)];
                }
            }
            for (int col = 0; col < kCols; ++col) {
                player.board[static_cast<std::size_t>(col)] = 0;
            }
            ++cleared;
        } else {
            --row;
        }
    }

    if (t_spin) {
        player.tspin_flash = 1.4f;
    }
    player.lines += cleared;
    player.level = std::min(
        static_cast<int>(app::Settings::kTetrisMaxLevel),
        player.start_level +
            player.lines / static_cast<int>(app::Settings::kTetrisLinesPerLevel));
    player.current.type = -1;
    player.last_action_rotation = false;
    spawn_next(player);
}

bool hold_piece(Player& player) {
    if (player.game_over || player.current.type < 0 || player.hold_used) {
        return false;
    }
    if (player.hold_type < 0) {
        player.hold_type = player.current.type;
        spawn_next(player);
        player.hold_used = true;
        return true;
    }
    const int swap_type = player.hold_type;
    player.hold_type = player.current.type;
    player.current = Piece{swap_type, 3, 0, 0};
    player.hold_used = true;
    player.fall_accum = 0.0f;
    player.lock_timer = 0.0f;
    player.last_action_rotation = false;
    if (!fits(player, player.current.type, 0, 3, 0)) {
        player.game_over = true;
        player.current.type = -1;
    }
    return true;
}

void hard_drop(Player& player) {
    if (player.current.type < 0) {
        return;
    }
    while (fits(player, player.current.type, player.current.rotation,
                player.current.x, player.current.y + 1)) {
        ++player.current.y;
    }
    player.fall_accum = 0.0f;
    player.lock_timer = 0.0f;
    lock_piece(player);
}

bool soft_drop(Player& player) {
    if (move_piece(player, 0, 1, true)) {
        player.fall_accum = 0.0f;
        return true;
    }
    return false;
}

float fall_interval_for(int level, const std::string& speed) {
    const double base = 0.72 * std::pow(0.90, std::max(0, level - 1));
    double multiplier = 1.0;
    if (speed == "slow") {
        multiplier = 1.25;
    } else if (speed == "fast") {
        multiplier = 0.80;
    }
    return static_cast<float>(std::max(0.12, base * multiplier));
}

void update_player(Player& player, float dt, const std::string& speed) {
    if (player.game_over || player.current.type < 0) {
        return;
    }
    if (player.tspin_flash > 0.0f) {
        player.tspin_flash = std::max(0.0f, player.tspin_flash - dt);
    }

    if (player.cpu) {
        player.ai_accum += dt;
        while (player.ai_accum >= 0.045f && player.current.type >= 0 &&
               !player.game_over) {
            player.ai_accum -= 0.045f;
            if (player.current.rotation != player.target_rot) {
                const int diff = (player.target_rot - player.current.rotation + 4) & 3;
                if (!rotate_piece(player, diff == 3 ? -1 : 1)) {
                    break;
                }
            } else if (player.current.x < player.target_x) {
                if (!move_piece(player, 1, 0, true)) {
                    break;
                }
            } else if (player.current.x > player.target_x) {
                if (!move_piece(player, -1, 0, true)) {
                    break;
                }
            } else {
                player.ai_accum = 0.0f;
                break;
            }
        }
    }

    const float interval = fall_interval_for(player.level, speed);
    const float gravity_interval =
        player.cpu ? std::max(0.07f, interval * 0.24f) : interval;
    if (fits(player, player.current.type, player.current.rotation,
             player.current.x, player.current.y + 1)) {
        player.lock_timer = 0.0f;
        player.fall_accum += dt;
        if (player.fall_accum >= gravity_interval) {
            player.fall_accum = std::fmod(player.fall_accum, gravity_interval);
            ++player.current.y;
        }
    } else {
        player.fall_accum = 0.0f;
        player.lock_timer += dt;
        if (player.lock_timer >= (player.cpu ? 0.12f : 0.40f)) {
            lock_piece(player);
        }
    }
}

std::string key_token(uint32_t key) {
    if (key == LV_KEY_LEFT) {
        return "left";
    }
    if (key == LV_KEY_RIGHT) {
        return "right";
    }
    if (key == LV_KEY_UP) {
        return "up";
    }
    if (key == LV_KEY_DOWN) {
        return "down";
    }
    if (key == LV_KEY_ENTER || key == '\r' || key == '\n') {
        return "enter";
    }
    if (key == '\t') {
        return "tab";
    }
    if (key == ' ') {
        return "space";
    }
    if (key >= 'A' && key <= 'Z') {
        return std::string(1, static_cast<char>(key - 'A' + 'a'));
    }
    if ((key >= 'a' && key <= 'z') || (key >= '0' && key <= '9')) {
        return std::string(1, static_cast<char>(key));
    }
    return {};
}

bool is_confirm_key(uint32_t key) {
    const auto token = key_token(key);
    return token == "enter" || token == "space";
}

// --- minimal 3x5 pixel font -------------------------------------------------

const char* glyph_rows(char ch) {
    switch (ch) {
        case 'T': return "111101010010010";
        case 'E': return "111100110100111";
        case 'R': return "110101110101101";
        case 'I': return "111010010010111";
        case 'S': return "111100111001111";
        case 'N': return "101111101101101";
        case 'X': return "101101010101101";
        case 'L': return "100100100100111";
        case 'H': return "101101111101101";
        case 'O': return "111101101101111";
        case 'D': return "110101101101110";
        case 'V': return "101101101101010";
        case 'Y': return "101101010010010";
        case 'U': return "101101101101111";
        case 'C': return "111100100100111";
        case 'P': return "111101111100100";
        case '-': return "000000111000000";
        case '0': return "111101101101111";
        case '1': return "010110010010111";
        case '2': return "111001111100111";
        case '3': return "111001111001111";
        case '4': return "101101111001001";
        case '5': return "111100111001111";
        case '6': return "111100111101111";
        case '7': return "111001010010010";
        case '8': return "111101111101111";
        case '9': return "111101111001111";
        default: return "000000000000000";
    }
}

void fill_rect(std::vector<uint16_t>& pixels, int x, int y, int w, int h,
               uint16_t color) {
    if (w <= 0 || h <= 0) {
        return;
    }
    const int x0 = std::max(0, x);
    const int y0 = std::max(0, y);
    const int x1 = std::min(kWidth, x + w);
    const int y1 = std::min(kHeight, y + h);
    for (int py = y0; py < y1; ++py) {
        for (int px = x0; px < x1; ++px) {
            pixels[static_cast<std::size_t>(py * kWidth + px)] = color;
        }
    }
}

void draw_outline(std::vector<uint16_t>& pixels, int x, int y, int w, int h,
                  uint16_t color) {
    fill_rect(pixels, x, y, w, 1, color);
    fill_rect(pixels, x, y + h - 1, w, 1, color);
    fill_rect(pixels, x, y, 1, h, color);
    fill_rect(pixels, x + w - 1, y, 1, h, color);
}

void draw_text(std::vector<uint16_t>& pixels, const std::string& text, int x, int y,
               int scale, uint16_t color) {
    int cursor = x;
    for (char ch : text) {
        const char* rows = glyph_rows(ch);
        for (int row = 0; row < 5; ++row) {
            for (int col = 0; col < 3; ++col) {
                if (rows[row * 3 + col] == '1') {
                    fill_rect(pixels, cursor + col * scale, y + row * scale,
                              scale, scale, color);
                }
            }
        }
        cursor += 4 * scale;
    }
}

int text_width(const std::string& text, int scale) {
    return static_cast<int>(text.size()) * 4 * scale - scale;
}

uint16_t shade(uint16_t color, float factor) {
    const int r = (color >> 11) & 0x1F;
    const int g = (color >> 5) & 0x3F;
    const int b = color & 0x1F;
    const int nr = std::clamp(static_cast<int>(r * factor), 0, 31);
    const int ng = std::clamp(static_cast<int>(g * factor), 0, 63);
    const int nb = std::clamp(static_cast<int>(b * factor), 0, 31);
    return static_cast<uint16_t>((nr << 11) | (ng << 5) | nb);
}

void draw_block(std::vector<uint16_t>& pixels, int x, int y, int size,
                uint16_t color, bool dim = false) {
    const uint16_t fill = dim ? shade(color, 0.55f) : color;
    fill_rect(pixels, x, y, size, size, fill);
    if (size >= 4) {
        const uint16_t light = shade(fill, 1.3f);
        const uint16_t dark = shade(fill, 0.55f);
        fill_rect(pixels, x, y, size, 1, light);
        fill_rect(pixels, x, y, 1, size, light);
        fill_rect(pixels, x, y + size - 1, size, 1, dark);
        fill_rect(pixels, x + size - 1, y, 1, size, dark);
    }
}

void draw_ghost_block(std::vector<uint16_t>& pixels, int x, int y, int size,
                      uint16_t color) {
    fill_rect(pixels, x, y, size, size, shade(color, 0.28f));
    draw_outline(pixels, x, y, size, size, shade(color, 0.75f));
}

void draw_piece_preview(std::vector<uint16_t>& pixels, int type, int box_x,
                        int box_y, int box_w, int box_h, int cell,
                        bool dim) {
    if (type < 0 || type >= 7) {
        return;
    }
    int min_x = 4, max_x = -1, min_y = 4, max_y = -1;
    for (int i = 0; i < 4; ++i) {
        const auto cell_pos = piece_cell(type, 0, i);
        min_x = std::min(min_x, cell_pos.x);
        max_x = std::max(max_x, cell_pos.x);
        min_y = std::min(min_y, cell_pos.y);
        max_y = std::max(max_y, cell_pos.y);
    }
    const int piece_w = (max_x - min_x + 1) * cell;
    const int piece_h = (max_y - min_y + 1) * cell;
    const int offset_x = box_x + (box_w - piece_w) / 2;
    const int offset_y = box_y + (box_h - piece_h) / 2;
    const uint16_t color = kPieceColors[static_cast<std::size_t>(type)];
    for (int i = 0; i < 4; ++i) {
        const auto cell_pos = piece_cell(type, 0, i);
        draw_block(pixels,
                   offset_x + (cell_pos.x - min_x) * cell,
                   offset_y + (cell_pos.y - min_y) * cell,
                   cell, color, dim);
    }
}

void draw_board(std::vector<uint16_t>& pixels, const Player& player, int board_x,
                bool show_ghost) {
    draw_outline(pixels, board_x - 3, kBoardY - 3, kBoardWidth + 6,
                 kBoardHeight + 6, kPanelBorder);
    fill_rect(pixels, board_x, kBoardY, kBoardWidth, kBoardHeight, kBoardFill);
    for (int col = 1; col < kCols; ++col) {
        fill_rect(pixels, board_x + col * kCell, kBoardY, 1, kBoardHeight, kGrid);
    }
    for (int row = 1; row < kRows; ++row) {
        fill_rect(pixels, board_x, kBoardY + row * kCell, kBoardWidth, 1, kGrid);
    }

    for (int row = 0; row < kRows; ++row) {
        for (int col = 0; col < kCols; ++col) {
            if (player.board[static_cast<std::size_t>(row * kCols + col)] != 0) {
                draw_block(pixels, board_x + col * kCell,
                           kBoardY + row * kCell, kCell, 0x7BEF);
            }
        }
    }

    if (show_ghost && player.current.type >= 0 && !player.game_over) {
        const int gy = ghost_y(player);
        const uint16_t color =
            kPieceColors[static_cast<std::size_t>(player.current.type)];
        for (int i = 0; i < 4; ++i) {
            const auto cell_pos = piece_cell(player.current.type,
                                             player.current.rotation, i);
            const int bx = player.current.x + cell_pos.x;
            const int by = gy + cell_pos.y;
            if (bx >= 0 && bx < kCols && by >= 0 && by < kRows) {
                // Do not paint over the active piece when it is already grounded.
                const int cy = player.current.y + cell_pos.y;
                if (by == cy) {
                    continue;
                }
                draw_ghost_block(pixels, board_x + bx * kCell,
                                 kBoardY + by * kCell, kCell, color);
            }
        }
    }

    if (player.current.type >= 0 && !player.game_over) {
        const uint16_t color =
            kPieceColors[static_cast<std::size_t>(player.current.type)];
        for (int i = 0; i < 4; ++i) {
            const auto cell_pos = piece_cell(player.current.type,
                                             player.current.rotation, i);
            const int bx = player.current.x + cell_pos.x;
            const int by = player.current.y + cell_pos.y;
            if (bx >= 0 && bx < kCols && by >= 0 && by < kRows) {
                draw_block(pixels, board_x + bx * kCell,
                           kBoardY + by * kCell, kCell, color);
            }
        }
    }
}

void draw_number(std::vector<uint16_t>& pixels, int value, int x, int y) {
    draw_text(pixels, std::to_string(value), x, y, 2, kTitle);
}

} // namespace

struct screen::TetrisScreen::Runtime {
    enum class Mode { Menu, Playing, GameOver };

    Mode mode{Mode::Menu};
    int start_level{1};
    int speed_index{1};
    int menu_focus{0};
    bool game_over_human_won{false};
    Player human;
    Player cpu;
    std::vector<uint16_t> pixels;
    uint32_t last_tick_ms{0};
    uint32_t seed_counter{1};
};

namespace screen {
namespace {

std::string speed_name(int speed_index) {
    switch (speed_index) {
        case 0: return "slow";
        case 2: return "fast";
        default: return "normal";
    }
}

int speed_index_from_name(const std::string& speed) {
    if (speed == "slow") {
        return 0;
    }
    if (speed == "fast") {
        return 2;
    }
    return 1;
}

const char* speed_label(int speed_index) {
    switch (speed_index) {
        case 0: return "Slow";
        case 2: return "Fast";
        default: return "Normal";
    }
}

} // namespace

TetrisScreen::TetrisScreen(viewmodel::BaseViewModel& view_model_ref,
                           app::AssetManager& assets_ref,
                           app::Settings& settings,
                           std::function<void()> on_exit)
    : BaseScreen(view_model_ref, assets_ref),
      settings_(settings),
      on_exit_(std::move(on_exit)),
      runtime_(std::make_unique<Runtime>()) {
    runtime_->start_level = std::clamp(
        static_cast<int>(settings_.tetris_start_level), 1,
        static_cast<int>(app::Settings::kTetrisMaxLevel));
    runtime_->speed_index = speed_index_from_name(settings_.tetris_speed);
    runtime_->menu_focus = 0;

    init();

    view_model().set_header_status("TETRIS");
    view_model().set_camera_capture_active(true);
    platform::set_key_repeat_listener(repeat_cb, this);

    refresh_menu_labels();
    refresh_overlay();
    runtime_->last_tick_ms = lv_tick_get();
    timer_ = lv_timer_create(timer_cb, 33, this);
}

TetrisScreen::~TetrisScreen() {
    if (timer_ != nullptr) {
        lv_timer_delete(timer_);
        timer_ = nullptr;
    }
    platform::clear_key_repeat_listener(repeat_cb, this);
    view_model().set_camera_capture_active(false);
}

void TetrisScreen::build_content(lv_obj_t* content) {
    runtime_->pixels.assign(static_cast<std::size_t>(kWidth * kHeight), kBackground);

    canvas_ = lv_canvas_create(content);
    lv_obj_remove_style_all(canvas_);
    lv_obj_set_size(canvas_, kWidth, kHeight);
    lv_obj_set_pos(canvas_, 0, 0);
    lv_obj_clear_flag(canvas_, LV_OBJ_FLAG_SCROLLABLE);
    lv_canvas_set_buffer(canvas_, runtime_->pixels.data(), kWidth, kHeight,
                         LV_COLOR_FORMAT_RGB565);

    auto make_overlay = [content]() {
        lv_obj_t* overlay = lv_obj_create(content);
        lv_obj_remove_style_all(overlay);
        lv_obj_set_size(overlay, kWidth, kHeight);
        lv_obj_set_pos(overlay, 0, 0);
        lv_obj_clear_flag(overlay, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_style_bg_color(overlay, lv_color_hex(0x08101A), 0);
        lv_obj_set_style_bg_opa(overlay, LV_OPA_COVER, 0);
        return overlay;
    };

    menu_overlay_ = make_overlay();
    auto* font_title = assets().load_standard_font(16, app::StandardFontWeight::Bold);
    auto* font_bold = assets().load_standard_font(11, app::StandardFontWeight::Bold);
    auto* font_small = assets().load_standard_font(9, app::StandardFontWeight::Regular);

    menu_title_ = lv_label_create(menu_overlay_);
    lv_label_set_text(menu_title_, "TETRIS VS CPU");
    lv_obj_set_style_text_font(menu_title_, font_title ? font_title : &lv_font_montserrat_16, 0);
    lv_obj_set_style_text_color(menu_title_, lv_color_hex(0x4E7F), 0);
    lv_obj_align(menu_title_, LV_ALIGN_TOP_MID, 0, 10);

    menu_level_label_ = lv_label_create(menu_overlay_);
    lv_obj_set_style_text_font(menu_level_label_, font_bold ? font_bold : &lv_font_montserrat_14, 0);
    lv_obj_align(menu_level_label_, LV_ALIGN_TOP_MID, 0, 42);

    menu_speed_label_ = lv_label_create(menu_overlay_);
    lv_obj_set_style_text_font(menu_speed_label_, font_bold ? font_bold : &lv_font_montserrat_14, 0);
    lv_obj_align(menu_speed_label_, LV_ALIGN_TOP_MID, 0, 62);

    auto* goal_label = lv_label_create(menu_overlay_);
    lv_label_set_text(goal_label, "Level cap 15  -  10 lines per level");
    lv_obj_set_style_text_font(goal_label, font_small ? font_small : &lv_font_montserrat_12, 0);
    lv_obj_set_style_text_color(goal_label, lv_color_hex(0x9AC3D6), 0);
    lv_obj_align(goal_label, LV_ALIGN_TOP_MID, 0, 82);

    auto* menu_hint = lv_label_create(menu_overlay_);
    lv_label_set_text(menu_hint, "Up/Down: select   Left/Right: change");
    lv_obj_set_style_text_font(menu_hint, font_small ? font_small : &lv_font_montserrat_12, 0);
    lv_obj_set_style_text_color(menu_hint, lv_color_hex(0xC8D6DF), 0);
    lv_obj_align(menu_hint, LV_ALIGN_TOP_MID, 0, 97);

    auto* start_hint = lv_label_create(menu_overlay_);
    lv_label_set_text(start_hint, "Enter: start   Esc: exit");
    lv_obj_set_style_text_font(start_hint, font_small ? font_small : &lv_font_montserrat_12, 0);
    lv_obj_set_style_text_color(start_hint, lv_color_hex(0xE73C), 0);
    lv_obj_align(start_hint, LV_ALIGN_TOP_MID, 0, 111);

    auto* remap_hint = lv_label_create(menu_overlay_);
    lv_label_set_text(remap_hint, "Remap controls in WebUI Games");
    lv_obj_set_style_text_font(remap_hint, font_small ? font_small : &lv_font_montserrat_12, 0);
    lv_obj_set_style_text_color(remap_hint, lv_color_hex(0x7E8C96), 0);
    lv_obj_align(remap_hint, LV_ALIGN_TOP_MID, 0, 124);

    game_over_overlay_ = make_overlay();
    lv_obj_add_flag(game_over_overlay_, LV_OBJ_FLAG_HIDDEN);

    game_over_title_ = lv_label_create(game_over_overlay_);
    lv_obj_set_style_text_font(game_over_title_, font_title ? font_title : &lv_font_montserrat_16, 0);
    lv_obj_set_style_text_color(game_over_title_, lv_color_hex(0x4E7F), 0);
    lv_obj_align(game_over_title_, LV_ALIGN_TOP_MID, 0, 24);

    game_over_result_ = lv_label_create(game_over_overlay_);
    lv_obj_set_style_text_font(game_over_result_, font_bold ? font_bold : &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(game_over_result_, lv_color_hex(0xE73C), 0);
    lv_obj_align(game_over_result_, LV_ALIGN_TOP_MID, 0, 50);

    game_over_lines_ = lv_label_create(game_over_overlay_);
    lv_obj_set_style_text_font(game_over_lines_, font_small ? font_small : &lv_font_montserrat_12, 0);
    lv_obj_set_style_text_color(game_over_lines_, lv_color_hex(0xC8D6DF), 0);
    lv_obj_align(game_over_lines_, LV_ALIGN_TOP_MID, 0, 74);

    auto* over_hint = lv_label_create(game_over_overlay_);
    lv_label_set_text(over_hint, "Enter: play again   Esc: exit");
    lv_obj_set_style_text_font(over_hint, font_small ? font_small : &lv_font_montserrat_12, 0);
    lv_obj_set_style_text_color(over_hint, lv_color_hex(0x9AC3D6), 0);
    lv_obj_align(over_hint, LV_ALIGN_TOP_MID, 0, 102);
}

void TetrisScreen::refresh_menu_labels() {
    if (runtime_ == nullptr || menu_level_label_ == nullptr) {
        return;
    }
    const std::string level_text =
        "Start level: " + std::to_string(runtime_->start_level);
    const std::string speed_text =
        std::string("Speed: ") + speed_label(runtime_->speed_index);
    lv_label_set_text(menu_level_label_, level_text.c_str());
    lv_label_set_text(menu_speed_label_, speed_text.c_str());
    lv_obj_set_style_text_color(
        menu_level_label_,
        runtime_->menu_focus == 0 ? lv_color_hex(0xFFD166) : lv_color_hex(0xC8D6DF),
        0);
    lv_obj_set_style_text_color(
        menu_speed_label_,
        runtime_->menu_focus == 1 ? lv_color_hex(0xFFD166) : lv_color_hex(0xC8D6DF),
        0);
}

void TetrisScreen::refresh_overlay() {
    if (runtime_ == nullptr || menu_overlay_ == nullptr ||
        game_over_overlay_ == nullptr) {
        return;
    }
    const auto mode = runtime_->mode;
    const bool show_menu = mode == Runtime::Mode::Menu;
    const bool show_game_over = mode == Runtime::Mode::GameOver;
    if (show_menu) {
        lv_obj_clear_flag(menu_overlay_, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_add_flag(menu_overlay_, LV_OBJ_FLAG_HIDDEN);
    }
    if (show_game_over) {
        lv_obj_clear_flag(game_over_overlay_, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_add_flag(game_over_overlay_, LV_OBJ_FLAG_HIDDEN);
    }
    if (show_menu) {
        refresh_menu_labels();
    }
    if (show_game_over) {
        lv_label_set_text(game_over_title_,
                          runtime_->game_over_human_won ? "YOU WIN!" : "GAME OVER");
        lv_label_set_text(game_over_result_,
                          runtime_->game_over_human_won ? "CPU topped out"
                                                        : "You topped out");
        const std::string lines =
            "You: " + std::to_string(runtime_->human.lines) +
            " lines   CPU: " + std::to_string(runtime_->cpu.lines) + " lines";
        lv_label_set_text(game_over_lines_, lines.c_str());
    }
}

void TetrisScreen::start_game() {
    const std::string speed = speed_name(runtime_->speed_index);
    (void)speed;
    const uint32_t base_seed =
        static_cast<uint32_t>(std::chrono::steady_clock::now().time_since_epoch().count()) +
        runtime_->seed_counter++ * 2654435761u;
    reset_player(runtime_->human, false, runtime_->start_level, base_seed);
    reset_player(runtime_->cpu, true, runtime_->start_level, base_seed ^ 0x9E3779B9u);
    runtime_->mode = Runtime::Mode::Playing;
    runtime_->last_tick_ms = lv_tick_get();
    refresh_overlay();
    render_canvas();
}

void TetrisScreen::finish_game(bool human_won) {
    runtime_->mode = Runtime::Mode::GameOver;
    runtime_->game_over_human_won = human_won;
    refresh_overlay();
}

void TetrisScreen::exit_screen() {
    if (on_exit_) {
        auto callback = std::move(on_exit_);
        on_exit_ = nullptr;
        callback();
    }
}

void TetrisScreen::update_game(float dt) {
    const std::string speed = speed_name(runtime_->speed_index);
    update_player(runtime_->human, dt, speed);
    update_player(runtime_->cpu, dt, speed);
    if (runtime_->human.game_over || runtime_->cpu.game_over) {
        const bool human_won = runtime_->cpu.game_over && !runtime_->human.game_over;
        finish_game(human_won);
    }
}

bool TetrisScreen::handle_action(uint32_t key) {
    const std::string token = key_token(key);
    if (token.empty() || runtime_->human.game_over) {
        return false;
    }
    Player& human = runtime_->human;
    if (token == settings_.tetris_key_left) {
        move_piece(human, -1, 0, true);
        return true;
    }
    if (token == settings_.tetris_key_right) {
        move_piece(human, 1, 0, true);
        return true;
    }
    if (token == settings_.tetris_key_soft_drop) {
        soft_drop(human);
        return true;
    }
    if (token == settings_.tetris_key_hard_drop) {
        hard_drop(human);
        if (human.game_over) {
            finish_game(false);
        } else if (runtime_->cpu.game_over) {
            finish_game(true);
        } else {
            render_canvas();
        }
        return true;
    }
    if (token == settings_.tetris_key_rotate_cw) {
        rotate_piece(human, 1);
        return true;
    }
    if (token == settings_.tetris_key_rotate_ccw) {
        rotate_piece(human, -1);
        return true;
    }
    if (token == settings_.tetris_key_hold) {
        hold_piece(human);
        if (human.game_over) {
            finish_game(false);
        }
        return true;
    }
    return false;
}

bool TetrisScreen::handle_key(uint32_t key, bool long_pressed) {
    if (runtime_ == nullptr) {
        return false;
    }
    if (long_pressed) {
        return true;
    }
    const auto token = key_token(key);
    if (runtime_->mode == Runtime::Mode::Menu) {
        const bool up = token == "up" || token == "w";
        const bool down = token == "down" || token == "s";
        const bool left = token == "left" || token == "a";
        const bool right = token == "right" || token == "d";
        if (up || down) {
            runtime_->menu_focus = up ? 0 : 1;
            refresh_menu_labels();
            return true;
        }
        if (left || right) {
            const int delta = left ? -1 : 1;
            if (runtime_->menu_focus == 0) {
                runtime_->start_level = std::clamp(
                    runtime_->start_level + delta, 1,
                    static_cast<int>(app::Settings::kTetrisMaxLevel));
            } else {
                runtime_->speed_index =
                    (runtime_->speed_index + delta + 3) % 3;
            }
            refresh_menu_labels();
            return true;
        }
        if (is_confirm_key(key)) {
            start_game();
            return true;
        }
        if (key == LV_KEY_ESC) {
            exit_screen();
            return true;
        }
        return true;
    }

    if (runtime_->mode == Runtime::Mode::GameOver) {
        if (is_confirm_key(key)) {
            start_game();
            return true;
        }
        if (key == LV_KEY_ESC) {
            exit_screen();
            return true;
        }
        return true;
    }

    if (key == LV_KEY_ESC) {
        exit_screen();
        return true;
    }
    handle_action(key);
    return true;
}

void TetrisScreen::render_canvas() {
    if (runtime_ == nullptr || canvas_ == nullptr) {
        return;
    }
    auto& pixels = runtime_->pixels;
    std::fill(pixels.begin(), pixels.end(), kBackground);

    draw_board(pixels, runtime_->human, kHumanBoardX, true);
    draw_board(pixels, runtime_->cpu, kCpuBoardX, false);

    draw_outline(pixels, kLeftPanelX, kLeftPanelY, kLeftPanelW, kLeftPanelH,
                 kPanelBorder);
    fill_rect(pixels, kLeftPanelX + 1, kLeftPanelY + 1, kLeftPanelW - 2,
              kLeftPanelH - 2, kPanelFill);

    const std::string title = "TETRIS";
    draw_text(pixels, title,
              kLeftPanelX + (kLeftPanelW - text_width(title, 1)) / 2,
              kLeftPanelY + 5, 1, kTitle);
    const std::string next_label = "NEXT";
    draw_text(pixels, next_label,
              kLeftPanelX + (kLeftPanelW - text_width(next_label, 1)) / 2,
              kLeftPanelY + 19, 1, kText);
    fill_rect(pixels, 8, kLeftPanelY + 27, 56, 32, kBoardFill);
    draw_outline(pixels, 8, kLeftPanelY + 27, 56, 32, kPanelBorder);
    draw_piece_preview(pixels, runtime_->human.next_type, 8, kLeftPanelY + 27,
                       56, 32, 6, false);

    const std::string hold_label = "HOLD";
    draw_text(pixels, hold_label,
              kLeftPanelX + (kLeftPanelW - text_width(hold_label, 1)) / 2,
              kLeftPanelY + 65, 1, kText);
    fill_rect(pixels, 8, kLeftPanelY + 73, 56, 32, kBoardFill);
    draw_outline(pixels, 8, kLeftPanelY + 73, 56, 32, kPanelBorder);
    draw_piece_preview(pixels, runtime_->human.hold_type, 8, kLeftPanelY + 73,
                       56, 32, 6, runtime_->human.hold_used);

    if (runtime_->human.tspin_flash > 0.0f) {
        const std::string tspin = "T-SPIN";
        draw_text(pixels, tspin,
                  kLeftPanelX + (kLeftPanelW - text_width(tspin, 1)) / 2,
                  kLeftPanelY + 114, 1, 0xFFE0);
    }

    draw_outline(pixels, kRightPanelX, kRightPanelY, kRightPanelW, kRightPanelH,
                 kPanelBorder);
    fill_rect(pixels, kRightPanelX + 1, kRightPanelY + 1, kRightPanelW - 2,
              kRightPanelH - 2, kPanelFill);

    const int rx = kRightPanelX + 8;
    int ry = kRightPanelY + 5;
    draw_text(pixels, "YOU", rx, ry, 1, kTitle);
    ry += 10;
    draw_text(pixels, "LINES", rx, ry, 1, kText);
    ry += 7;
    draw_number(pixels, runtime_->human.lines, rx, ry);
    ry += 15;
    draw_text(pixels, "LEVEL", rx, ry, 1, kText);
    ry += 8;
    draw_number(pixels, runtime_->human.level, rx, ry);
    ry += 17;
    draw_text(pixels, "CPU", rx, ry, 1, kTitle);
    ry += 10;
    draw_text(pixels, "LINES", rx, ry, 1, kText);
    ry += 7;
    draw_number(pixels, runtime_->cpu.lines, rx, ry);
    ry += 15;
    draw_text(pixels, "LEVEL", rx, ry, 1, kText);
    ry += 8;
    draw_number(pixels, runtime_->cpu.level, rx, ry);

    lv_obj_invalidate(canvas_);
}

bool TetrisScreen::handle_repeat_key(uint32_t key) {
    if (runtime_ == nullptr || runtime_->mode != Runtime::Mode::Playing ||
        runtime_->human.game_over) {
        return false;
    }
    const std::string token = key_token(key);
    if (token.empty()) {
        return false;
    }
    Player& human = runtime_->human;
    if (token == settings_.tetris_key_left) {
        move_piece(human, -1, 0, true);
        render_canvas();
        return true;
    }
    if (token == settings_.tetris_key_right) {
        move_piece(human, 1, 0, true);
        render_canvas();
        return true;
    }
    if (token == settings_.tetris_key_soft_drop) {
        soft_drop(human);
        render_canvas();
        return true;
    }
    return false;
}

bool TetrisScreen::repeat_cb(uint32_t key, void* user_data) {
    auto* screen = static_cast<TetrisScreen*>(user_data);
    return screen != nullptr && screen->handle_repeat_key(key);
}

void TetrisScreen::timer_cb(lv_timer_t* timer) {
    auto* screen = static_cast<TetrisScreen*>(lv_timer_get_user_data(timer));
    if (screen == nullptr || screen->runtime_ == nullptr) {
        return;
    }
    if (screen->runtime_->mode != Runtime::Mode::Playing) {
        return;
    }
    const uint32_t now = lv_tick_get();
    const uint32_t elapsed_ms = lv_tick_elaps(screen->runtime_->last_tick_ms);
    screen->runtime_->last_tick_ms = now;
    const float dt =
        std::clamp(static_cast<float>(elapsed_ms) / 1000.0f, 0.0f, 0.1f);
    if (dt <= 0.0f) {
        return;
    }
    screen->update_game(dt);
    if (screen->runtime_->mode == Runtime::Mode::Playing) {
        screen->render_canvas();
    }
}

} // namespace screen
