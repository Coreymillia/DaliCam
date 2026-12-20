/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include "base_screen.h"

#include <cstdint>
#include <functional>
#include <memory>

namespace app {
class Settings;
}

namespace screen {

class TetrisScreen : public BaseScreen {
public:
    TetrisScreen(viewmodel::BaseViewModel& view_model,
                 app::AssetManager& assets,
                 app::Settings& settings,
                 std::function<void()> on_exit);
    ~TetrisScreen() override;

    bool handle_key(uint32_t key, bool long_pressed) override;

private:
    struct Runtime;

    void build_content(lv_obj_t* content) override;
    void start_game();
    void finish_game(bool human_won);
    void exit_screen();
    void refresh_overlay();
    void refresh_menu_labels();
    void render_canvas();
    void update_game(float dt);
    bool handle_action(uint32_t key);
    static void timer_cb(lv_timer_t* timer);
    static bool repeat_cb(uint32_t key, void* user_data);
    bool handle_repeat_key(uint32_t key);

    app::Settings& settings_;
    std::function<void()> on_exit_;
    std::unique_ptr<Runtime> runtime_;
    lv_obj_t* canvas_{nullptr};
    lv_obj_t* menu_overlay_{nullptr};
    lv_obj_t* menu_title_{nullptr};
    lv_obj_t* menu_level_label_{nullptr};
    lv_obj_t* menu_speed_label_{nullptr};
    lv_obj_t* game_over_overlay_{nullptr};
    lv_obj_t* game_over_title_{nullptr};
    lv_obj_t* game_over_result_{nullptr};
    lv_obj_t* game_over_lines_{nullptr};
    lv_timer_t* timer_{nullptr};
};

} // namespace screen
