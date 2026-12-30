/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include "subjects.h"
#include "base_model.h"

#include "lvgl.h"

namespace viewmodel {

class BaseViewModel {
public:
    BaseViewModel();
    ~BaseViewModel();

    BaseViewModel(const BaseViewModel&) = delete;
    BaseViewModel& operator=(const BaseViewModel&) = delete;

    lv_subject_t* title_subject();
    lv_subject_t* greeting_subject();
    lv_subject_t* dark_mode_subject();
    lv_subject_t* current_page_subject();
    lv_subject_t* header_status_subject();
    lv_subject_t* counter_subject();
    lv_subject_t* bold_text_subject();
    lv_subject_t* info_visible_subject();
    lv_subject_t* quit_requested_subject();
    lv_subject_t* read_mode_subject();
    lv_subject_t* chat_font_size_subject();
    lv_subject_t* chat_color_theme_subject();

    bool is_dark_mode() const;
    bool is_read_mode() const;
    void set_read_mode(bool enabled);
    void toggle_read_mode();
    int chat_font_size() const;
    void set_chat_font_size(int index);
    int chat_color_theme() const;
    void set_chat_color_theme(int index);
    void set_dark_mode(bool enabled);
    void toggle_dark_mode();
    void set_header_status(const char* text);

    model::AppPage current_page() const;
    bool camera_capture_active() const;
    void set_camera_capture_active(bool active);
    void show_apple_page();
    void show_butter_page();
    void show_chat_page();
    void show_game_page();
    void show_word_game_page();
    void show_falcon_page();
    void show_autobot_page();
    void show_page(model::AppPage page);
    void toggle_page();
    void increment_counter();
    void decrement_counter();
    void toggle_bold_text();
    void toggle_info();
    void request_quit();

private:
    void publish_all();

    model::BaseModel model_;
    reactive::StringSubject<32> title_subject_;
    reactive::StringSubject<32> greeting_subject_;
    reactive::BoolSubject dark_mode_subject_;
    reactive::IntSubject current_page_subject_;
    reactive::StringSubject<48> header_status_subject_;
    reactive::IntSubject counter_subject_;
    reactive::BoolSubject bold_text_subject_;
    reactive::BoolSubject info_visible_subject_;
    reactive::BoolSubject quit_requested_subject_;
    reactive::BoolSubject read_mode_subject_;
    reactive::IntSubject chat_font_size_subject_;
    reactive::IntSubject chat_color_theme_subject_;
};

} // namespace viewmodel
