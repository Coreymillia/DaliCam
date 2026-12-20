/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <array>
#include <cstdint>
#include <vector>

namespace app {

class TetriminosScreensaver {
public:
    void reset();
    void render(std::vector<std::uint16_t>& pixels, float seconds);

private:
    static constexpr int kColumns = 10;
    static constexpr int kRows = 20;
    static constexpr int kCell = 8;
    static constexpr int kBoardX = 120;
    static constexpr int kBoardY = 5;

    struct Cell {
        int x{0};
        int y{0};
    };

    struct Piece {
        int type{0};
        int x{3};
        int y{0};
        int rotation{0};
    };

    static constexpr std::array<std::array<Cell, 4>, 7> kBasePieces{{
        {{{0, 1}, {1, 1}, {2, 1}, {3, 1}}}, // I
        {{{1, 0}, {2, 0}, {1, 1}, {2, 1}}}, // O
        {{{1, 0}, {0, 1}, {1, 1}, {2, 1}}}, // T
        {{{1, 0}, {2, 0}, {0, 1}, {1, 1}}}, // S
        {{{0, 0}, {1, 0}, {1, 1}, {2, 1}}}, // Z
        {{{0, 0}, {0, 1}, {1, 1}, {2, 1}}}, // J
        {{{2, 0}, {0, 1}, {1, 1}, {2, 1}}}, // L
    }};

    bool initialized_{false};
    std::array<std::uint8_t, kColumns * kRows> board_{};
    Piece current_{};
    int next_type_{0};
    int target_x_{3};
    int target_rotation_{0};
    int lines_cleared_{0};
    std::array<int, 4> clearing_rows_{{-1, -1, -1, -1}};
    int clearing_count_{0};
    float clear_timer_{0.0f};
    float fall_accumulator_{0.0f};
    float ai_accumulator_{0.0f};
    float last_seconds_{-1.0f};
    std::uint32_t rng_{0x2F6E2B1u};
    bool piece_active_{false};

    std::uint32_t next_random();
    int random_type();
    static Cell rotate_cell(Cell cell, int rotation);
    bool piece_fits(int type, int rotation, int x, int y) const;
    bool try_move(int dx, int dy);
    bool try_rotate(int direction);
    void spawn_piece();
    void lock_piece();
    void finish_line_clear();
    void choose_ai_target();
    int landing_y_for(int type, int rotation, int x) const;
    long long evaluate_placement(int type, int rotation, int x, int y) const;
    void step_ai(float dt);
};

} // namespace app
