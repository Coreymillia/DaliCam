/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include "asset_manager.h"
#include "base_screen.h"
#include "base_viewmodel.h"
#include "paths.h"
#include "settings.h"
#include "lvgl.h"

#include <cstdint>

#include <memory>
#include <string>

namespace app {

class ScreenManager {
public:
    ScreenManager(viewmodel::BaseViewModel& view_model,
                  AssetManager& assets,
                  Settings& settings,
                  Paths& paths);
    ~ScreenManager();

    ScreenManager(const ScreenManager&) = delete;
    ScreenManager& operator=(const ScreenManager&) = delete;

    void start();
    void show_apple_screen();
    void show_butter_screen();
    void show_chat_screen();
    void show_game_screen();
    void show_word_game_screen();
    void show_falcon_screen();
    void show_autobot_screen();
    void request_page(model::AppPage page);
    void request_capture();
    void request_game_capture();
    void request_gallery(bool ai_gallery);
    void flush_requested_page();
    bool handle_key(uint32_t key, bool long_pressed);
    lv_obj_t* current_screen() const;

private:
    void load_screen(std::unique_ptr<screen::BaseScreen> next_screen);

    viewmodel::BaseViewModel& view_model_;
    AssetManager& assets_;
    Settings& settings_;
    Paths& paths_;
    std::unique_ptr<screen::BaseScreen> current_screen_;
    lv_observer_t* page_observer_ = nullptr;
    model::AppPage requested_page_ = model::AppPage::Apple;
    model::AppPage loaded_page_ = model::AppPage::Apple;
    model::AppPage game_return_page_ = model::AppPage::Apple;
    bool has_loaded_page_ = false;
    bool page_switch_scheduled_ = false;
    bool pending_capture_ = false;
    bool pending_gallery_ = false;
    bool pending_gallery_ai_ = false;
    bool pending_game_capture_ = false;
    bool skip_auto_game_capture_ = false;
    std::string pending_game_capture_source_;
};

} // namespace app
