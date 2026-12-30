/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#include "autobot_screen.h"

#include "asset_manager.h"
#include "autobot_groq_quota.h"
#include "autobot_quota.h"
#include "autobot_scene.h"
#include "autobot_trivia.h"
#include "bindings.h"
#include "linux_input.h"
#include "logger.h"
#include "paths.h"
#include "pixeljoy_client.h"
#include "settings.h"
#include "theme.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <mutex>
#include <thread>
#include <utility>

namespace screen {
namespace {

constexpr std::array<std::string_view, 3> kAutoBotModes = {{"calm", "scene", "trivia"}};
constexpr int kSceneWidth = view::kAutoBotSceneWidth;
constexpr int kSceneHeight = view::kAutoBotSceneHeight;
constexpr std::size_t kSceneBubbleChunkChars = 105;

std::string trim_copy(std::string value) {
    const auto not_space = [](unsigned char ch) { return !std::isspace(ch); };
    value.erase(value.begin(), std::find_if(value.begin(), value.end(), not_space));
    value.erase(std::find_if(value.rbegin(), value.rend(), not_space).base(), value.end());
    return value;
}

} // namespace

AutoBotScreen::AutoBotScreen(viewmodel::BaseViewModel& view_model_ref,
                             app::AssetManager& assets,
                             app::Settings& settings,
                             const app::Paths& paths)
    : BaseScreen(view_model_ref, assets),
      settings_(settings),
      paths_(paths),
      worker_state_(std::make_shared<WorkerState>()) {
    mode_index_ = settings_.autobot_mode == "scene"
                      ? 1U
                      : (settings_.autobot_mode == "trivia" ? 2U : 0U);

    auto engine = std::make_unique<app::AutoBotEngine>(paths_, settings_);
    const auto snapshot = engine->snapshot();
    weather_ = snapshot.weather;
    trivia_ = snapshot.trivia;
    autobot_chat_ = snapshot.chat;
    quota_used_ = snapshot.memory.day_count;
    trivia_chooser_active_ = !trivia_.have_question;
    trivia_selected_category_ = std::min<std::size_t>(trivia_.session_category, 4);
    worker_state_->suspend_thoughts.store(is_trivia_mode(mode_index_));
    playback_entries_ = snapshot.history;
    playback_index_ = 0;
    if (!playback_entries_.empty()) {
        current_thought_ = playback_entries_.front().text;
        current_mood_ = playback_entries_.front().mood;
    }
    else {
        current_thought_ = "I am here. The room is quiet outside the window.";
        current_mood_ = "calm";
    }

    init();
    next_due_ = std::time(nullptr) + 3;
    refresh_header_status();
    start_typing(current_thought_, current_mood_);
    refresh_mode_ui();
    refresh_trivia_ui();
    send_pixeljoy_latest_thought();
    timer_ = lv_timer_create(timer_cb, 40, this);
    start_worker(std::move(engine));
}

AutoBotScreen::~AutoBotScreen() {
    if (timer_) {
        lv_timer_delete(timer_);
        timer_ = nullptr;
    }
    stop_worker();
}

void AutoBotScreen::build_content(lv_obj_t* content) {
    auto* panel = lv_obj_create(content);
    lv_obj_remove_style_all(panel);
    lv_obj_set_size(panel, LV_PCT(100), LV_PCT(100));
    lv_obj_clear_flag(panel, LV_OBJ_FLAG_SCROLLABLE);
    reactive::bind_theme(panel, view_model().dark_mode_subject(), reactive::ThemeRole::Surface);

    // Mode 1 — Calm words.
    calm_view_ = lv_obj_create(panel);
    lv_obj_remove_style_all(calm_view_);
    lv_obj_set_size(calm_view_, LV_PCT(100), LV_PCT(100));
    lv_obj_clear_flag(calm_view_, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_bg_color(calm_view_, lv_color_hex(0x0a0a0e), 0);
    lv_obj_set_style_bg_opa(calm_view_, LV_OPA_COVER, 0);

    calm_panel_ = lv_obj_create(calm_view_);
    lv_obj_remove_style_all(calm_panel_);
    lv_obj_set_size(calm_panel_, 310, 108);
    lv_obj_align(calm_panel_, LV_ALIGN_TOP_MID, 0, 30);
    lv_obj_set_style_pad_left(calm_panel_, 2, 0);
    lv_obj_set_style_pad_right(calm_panel_, 2, 0);
    lv_obj_set_style_pad_top(calm_panel_, 2, 0);
    lv_obj_set_style_pad_bottom(calm_panel_, 2, 0);
    lv_obj_add_flag(calm_panel_, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_scroll_dir(calm_panel_, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(calm_panel_, LV_SCROLLBAR_MODE_AUTO);

    calm_label_ = lv_label_create(calm_panel_);
    lv_obj_set_width(calm_label_, 302);
    lv_label_set_long_mode(calm_label_, LV_LABEL_LONG_WRAP);
    const lv_font_t* calm_font = assets().load_standard_font(14, app::StandardFontWeight::Regular);
    lv_obj_set_style_text_font(calm_label_, calm_font ? calm_font : &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(calm_label_, lv_color_hex(0x9fd8a8), 0);
    lv_obj_align(calm_label_, LV_ALIGN_TOP_LEFT, 0, 0);

    // Mode 6 — Window scene.
    scene_view_ = lv_obj_create(panel);
    lv_obj_remove_style_all(scene_view_);
    lv_obj_set_size(scene_view_, LV_PCT(100), LV_PCT(100));
    lv_obj_clear_flag(scene_view_, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(scene_view_, LV_OBJ_FLAG_HIDDEN);

    scene_buffer_.assign(static_cast<std::size_t>(kSceneWidth) *
                             static_cast<std::size_t>(kSceneHeight) * 4U,
                         0);
    scene_canvas_ = lv_canvas_create(scene_view_);
    lv_obj_set_size(scene_canvas_, kSceneWidth, kSceneHeight);
    lv_obj_align(scene_canvas_, LV_ALIGN_TOP_LEFT, 0, 0);
    lv_canvas_set_buffer(scene_canvas_,
                         scene_buffer_.data(),
                         kSceneWidth,
                         kSceneHeight,
                         LV_COLOR_FORMAT_ARGB8888);
    lv_obj_clear_flag(scene_canvas_, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_clear_flag(scene_canvas_, LV_OBJ_FLAG_CLICKABLE);

    bubble_panel_ = lv_obj_create(scene_view_);
    lv_obj_remove_style_all(bubble_panel_);
    lv_obj_set_size(bubble_panel_, 214, 55);
    lv_obj_align(bubble_panel_, LV_ALIGN_TOP_LEFT, 8, 79);
    lv_obj_clear_flag(bubble_panel_, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_radius(bubble_panel_, 8, 0);
    lv_obj_set_style_bg_color(bubble_panel_, lv_color_hex(0xf5ead2), 0);
    lv_obj_set_style_bg_opa(bubble_panel_, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(bubble_panel_, 1, 0);
    lv_obj_set_style_border_color(bubble_panel_, lv_color_hex(0x4a3426), 0);
    lv_obj_set_style_pad_left(bubble_panel_, 5, 0);
    lv_obj_set_style_pad_right(bubble_panel_, 5, 0);
    lv_obj_set_style_pad_top(bubble_panel_, 4, 0);
    lv_obj_set_style_pad_bottom(bubble_panel_, 3, 0);
    lv_obj_set_style_pad_column(bubble_panel_, 0, 0);

    bubble_label_ = lv_label_create(bubble_panel_);
    lv_obj_set_width(bubble_label_, LV_PCT(100));
    lv_label_set_long_mode(bubble_label_, LV_LABEL_LONG_WRAP);
    const lv_font_t* bubble_font = assets().load_standard_font(11, app::StandardFontWeight::Regular);
    lv_obj_set_style_text_font(bubble_label_, bubble_font ? bubble_font : &lv_font_montserrat_12, 0);
    lv_obj_set_style_text_color(bubble_label_, lv_color_hex(0x352a22), 0);
    lv_obj_align(bubble_label_, LV_ALIGN_TOP_LEFT, 0, 0);

    next_label_ = lv_label_create(scene_view_);
    lv_obj_set_width(next_label_, 94);
    lv_label_set_long_mode(next_label_, LV_LABEL_LONG_CLIP);
    lv_obj_set_style_text_align(next_label_, LV_TEXT_ALIGN_RIGHT, 0);
    const lv_font_t* next_font = assets().load_standard_font(7, app::StandardFontWeight::Bold);
    lv_obj_set_style_text_font(next_label_, next_font ? next_font : &lv_font_montserrat_10, 0);
    lv_obj_set_style_text_color(next_label_, lv_color_hex(0xf2c97d), 0);
    lv_obj_align(next_label_, LV_ALIGN_TOP_LEFT, 222, 122);
    lv_label_set_text(next_label_, "WAITING");

    // Trivia mode.
    trivia_view_ = lv_obj_create(panel);
    lv_obj_remove_style_all(trivia_view_);
    lv_obj_set_size(trivia_view_, LV_PCT(100), LV_PCT(100));
    lv_obj_clear_flag(trivia_view_, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_bg_color(trivia_view_, lv_color_hex(0x0e1014), 0);
    lv_obj_set_style_bg_opa(trivia_view_, LV_OPA_COVER, 0);
    lv_obj_add_flag(trivia_view_, LV_OBJ_FLAG_HIDDEN);

    trivia_title_label_ = lv_label_create(trivia_view_);
    lv_label_set_text(trivia_title_label_, "TRIVIA");
    lv_obj_set_width(trivia_title_label_, 150);
    lv_label_set_long_mode(trivia_title_label_, LV_LABEL_LONG_CLIP);
    const lv_font_t* trivia_title_font = assets().load_standard_font(10, app::StandardFontWeight::Bold);
    lv_obj_set_style_text_font(trivia_title_label_, trivia_title_font ? trivia_title_font : &lv_font_montserrat_10, 0);
    lv_obj_set_style_text_color(trivia_title_label_, lv_color_hex(0x8fe0c8), 0);
    lv_obj_align(trivia_title_label_, LV_ALIGN_TOP_LEFT, 6, 2);

    trivia_score_label_ = lv_label_create(trivia_view_);
    lv_label_set_text(trivia_score_label_, "Score 0/0  Best 0");
    lv_obj_set_width(trivia_score_label_, 160);
    lv_label_set_long_mode(trivia_score_label_, LV_LABEL_LONG_CLIP);
    lv_obj_set_style_text_align(trivia_score_label_, LV_TEXT_ALIGN_RIGHT, 0);
    const lv_font_t* trivia_score_font = assets().load_standard_font(8, app::StandardFontWeight::Regular);
    lv_obj_set_style_text_font(trivia_score_label_, trivia_score_font ? trivia_score_font : &lv_font_montserrat_10, 0);
    lv_obj_set_style_text_color(trivia_score_label_, lv_color_hex(0xc8c8c8), 0);
    lv_obj_align(trivia_score_label_, LV_ALIGN_TOP_RIGHT, -6, 3);

    trivia_chooser_panel_ = lv_obj_create(trivia_view_);
    lv_obj_remove_style_all(trivia_chooser_panel_);
    lv_obj_set_size(trivia_chooser_panel_, LV_PCT(100), LV_PCT(100));
    lv_obj_clear_flag(trivia_chooser_panel_, LV_OBJ_FLAG_SCROLLABLE);
    for (std::size_t index = 0; index < trivia_category_rows_.size(); ++index) {
        auto* row = lv_obj_create(trivia_chooser_panel_);
        lv_obj_remove_style_all(row);
        lv_obj_set_size(row, 304, 19);
        lv_obj_align(row, LV_ALIGN_TOP_LEFT, 8, 20 + static_cast<int>(index) * 20);
        lv_obj_clear_flag(row, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_style_radius(row, 4, 0);
        lv_obj_set_style_bg_color(row, lv_color_hex(0x1b1e26), 0);
        lv_obj_set_style_bg_opa(row, LV_OPA_COVER, 0);
        lv_obj_set_style_border_width(row, 1, 0);
        lv_obj_set_style_border_color(row, lv_color_hex(0x3d4250), 0);
        lv_obj_set_style_pad_left(row, 6, 0);
        auto* label = lv_label_create(row);
        lv_label_set_text(label, std::string(app::kAutoBotTriviaCategoryNames[index]).c_str());
        const lv_font_t* row_font = assets().load_standard_font(9, app::StandardFontWeight::Bold);
        lv_obj_set_style_text_font(label, row_font ? row_font : &lv_font_montserrat_10, 0);
        lv_obj_set_style_text_color(label, lv_color_hex(0xeeeeee), 0);
        lv_obj_align(label, LV_ALIGN_LEFT_MID, 0, 0);
        trivia_category_rows_[index] = row;
    }
    trivia_hint_label_ = lv_label_create(trivia_chooser_panel_);
    lv_label_set_text(trivia_hint_label_, "Up/Down choose   Enter start   Esc back");
    lv_obj_set_width(trivia_hint_label_, 308);
    lv_obj_set_style_text_align(trivia_hint_label_, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(trivia_hint_label_, LV_ALIGN_TOP_MID, 0, 124);
    const lv_font_t* hint_font = assets().load_standard_font(7, app::StandardFontWeight::Regular);
    lv_obj_set_style_text_font(trivia_hint_label_, hint_font ? hint_font : &lv_font_montserrat_10, 0);
    lv_obj_set_style_text_color(trivia_hint_label_, lv_color_hex(0x9aa0aa), 0);

    trivia_question_panel_ = lv_obj_create(trivia_view_);
    lv_obj_remove_style_all(trivia_question_panel_);
    lv_obj_set_size(trivia_question_panel_, LV_PCT(100), LV_PCT(100));
    lv_obj_clear_flag(trivia_question_panel_, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(trivia_question_panel_, LV_OBJ_FLAG_HIDDEN);

    trivia_question_label_ = lv_label_create(trivia_question_panel_);
    lv_obj_set_size(trivia_question_label_, 308, 36);
    lv_label_set_long_mode(trivia_question_label_, LV_LABEL_LONG_WRAP);
    const lv_font_t* question_font = assets().load_standard_font(10, app::StandardFontWeight::Bold);
    lv_obj_set_style_text_font(trivia_question_label_, question_font ? question_font : &lv_font_montserrat_10, 0);
    lv_obj_set_style_text_color(trivia_question_label_, lv_color_hex(0xf0f0f0), 0);
    lv_obj_align(trivia_question_label_, LV_ALIGN_TOP_LEFT, 6, 18);

    const auto make_option_button = [&](std::size_t index, int x, int y) {
        auto* button = lv_obj_create(trivia_question_panel_);
        lv_obj_remove_style_all(button);
        lv_obj_set_size(button, 150, 24);
        lv_obj_align(button, LV_ALIGN_TOP_LEFT, x, y);
        lv_obj_clear_flag(button, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_style_radius(button, 4, 0);
        lv_obj_set_style_bg_color(button, lv_color_hex(0x1b1e26), 0);
        lv_obj_set_style_bg_opa(button, LV_OPA_COVER, 0);
        lv_obj_set_style_border_width(button, 1, 0);
        lv_obj_set_style_border_color(button, lv_color_hex(0x3d4250), 0);
        lv_obj_set_style_pad_left(button, 4, 0);
        lv_obj_set_style_pad_right(button, 4, 0);
        auto* label = lv_label_create(button);
        lv_obj_set_width(label, 140);
        lv_label_set_long_mode(label, LV_LABEL_LONG_CLIP);
        const lv_font_t* option_font = assets().load_standard_font(8, app::StandardFontWeight::Regular);
        lv_obj_set_style_text_font(label, option_font ? option_font : &lv_font_montserrat_10, 0);
        lv_obj_set_style_text_color(label, lv_color_hex(0xe8e8e8), 0);
        lv_obj_align(label, LV_ALIGN_LEFT_MID, 0, 0);
        trivia_option_buttons_[index] = button;
        trivia_option_labels_[index] = label;
    };
    make_option_button(0, 6, 56);
    make_option_button(1, 164, 56);
    make_option_button(2, 6, 83);
    make_option_button(3, 164, 83);

    trivia_result_label_ = lv_label_create(trivia_question_panel_);
    lv_obj_set_size(trivia_result_label_, 308, 29);
    lv_label_set_long_mode(trivia_result_label_, LV_LABEL_LONG_WRAP);
    const lv_font_t* result_font = assets().load_standard_font(8, app::StandardFontWeight::Regular);
    lv_obj_set_style_text_font(trivia_result_label_, result_font ? result_font : &lv_font_montserrat_10, 0);
    lv_obj_set_style_text_color(trivia_result_label_, lv_color_hex(0xc8c8c8), 0);
    lv_obj_align(trivia_result_label_, LV_ALIGN_TOP_LEFT, 6, 109);

    // AutoBot chat overlay.
    chat_view_ = lv_obj_create(panel);
    lv_obj_remove_style_all(chat_view_);
    lv_obj_set_size(chat_view_, LV_PCT(100), LV_PCT(100));
    lv_obj_clear_flag(chat_view_, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_bg_color(chat_view_, lv_color_hex(0x0e1014), 0);
    lv_obj_set_style_bg_opa(chat_view_, LV_OPA_COVER, 0);
    lv_obj_add_flag(chat_view_, LV_OBJ_FLAG_HIDDEN);

    chat_title_label_ = lv_label_create(chat_view_);
    lv_label_set_text(chat_title_label_, "AutoBot Chat");
    lv_obj_set_width(chat_title_label_, 120);
    lv_label_set_long_mode(chat_title_label_, LV_LABEL_LONG_DOT);
    const lv_font_t* chat_title_font = assets().load_standard_font(9, app::StandardFontWeight::Bold);
    lv_obj_set_style_text_font(chat_title_label_, chat_title_font ? chat_title_font : &lv_font_montserrat_10, 0);
    lv_obj_set_style_text_color(chat_title_label_, lv_color_hex(0x8fe0c8), 0);
    lv_obj_align(chat_title_label_, LV_ALIGN_TOP_LEFT, 6, 3);

    chat_provider_label_ = lv_label_create(chat_view_);
    lv_label_set_text(chat_provider_label_, "");
    lv_obj_set_width(chat_provider_label_, 180);
    lv_label_set_long_mode(chat_provider_label_, LV_LABEL_LONG_DOT);
    lv_obj_set_style_text_align(chat_provider_label_, LV_TEXT_ALIGN_RIGHT, 0);
    const lv_font_t* chat_provider_font = assets().load_standard_font(7, app::StandardFontWeight::Regular);
    lv_obj_set_style_text_font(chat_provider_label_, chat_provider_font ? chat_provider_font : &lv_font_montserrat_10, 0);
    lv_obj_set_style_text_color(chat_provider_label_, lv_color_hex(0x9aa0aa), 0);
    lv_obj_align(chat_provider_label_, LV_ALIGN_TOP_RIGHT, -5, 4);

    chat_messages_panel_ = lv_obj_create(chat_view_);
    lv_obj_remove_style_all(chat_messages_panel_);
    lv_obj_set_size(chat_messages_panel_, 312, 82);
    lv_obj_align(chat_messages_panel_, LV_ALIGN_TOP_MID, 0, 18);
    lv_obj_set_style_radius(chat_messages_panel_, 5, 0);
    lv_obj_set_style_bg_color(chat_messages_panel_, lv_color_hex(0x11141a), 0);
    lv_obj_set_style_bg_opa(chat_messages_panel_, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(chat_messages_panel_, 1, 0);
    lv_obj_set_style_border_color(chat_messages_panel_, lv_color_hex(0x3d4250), 0);
    lv_obj_set_style_pad_all(chat_messages_panel_, 3, 0);
    lv_obj_set_style_pad_row(chat_messages_panel_, 3, 0);
    lv_obj_add_flag(chat_messages_panel_, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_scroll_dir(chat_messages_panel_, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(chat_messages_panel_, LV_SCROLLBAR_MODE_AUTO);
    lv_obj_set_flex_flow(chat_messages_panel_, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(chat_messages_panel_,
                          LV_FLEX_ALIGN_START,
                          LV_FLEX_ALIGN_START,
                          LV_FLEX_ALIGN_START);

    chat_status_label_ = lv_label_create(chat_view_);
    lv_label_set_text(chat_status_label_, "Enter send   Esc close");
    lv_obj_set_width(chat_status_label_, 312);
    lv_label_set_long_mode(chat_status_label_, LV_LABEL_LONG_DOT);
    lv_obj_set_style_text_align(chat_status_label_, LV_TEXT_ALIGN_CENTER, 0);
    const lv_font_t* chat_status_font = assets().load_standard_font(7, app::StandardFontWeight::Regular);
    lv_obj_set_style_text_font(chat_status_label_, chat_status_font ? chat_status_font : &lv_font_montserrat_10, 0);
    lv_obj_set_style_text_color(chat_status_label_, lv_color_hex(0x9aa0aa), 0);
    lv_obj_align(chat_status_label_, LV_ALIGN_TOP_MID, 0, 101);

    chat_input_textarea_ = lv_textarea_create(chat_view_);
    lv_obj_set_size(chat_input_textarea_, 250, 22);
    lv_obj_align(chat_input_textarea_, LV_ALIGN_BOTTOM_LEFT, 4, -3);
    lv_textarea_set_one_line(chat_input_textarea_, true);
    lv_textarea_set_max_length(chat_input_textarea_, 400);
    lv_textarea_set_placeholder_text(chat_input_textarea_, "Message AutoBot...");
    const lv_font_t* chat_input_font = assets().load_standard_font(10, app::StandardFontWeight::Regular);
    lv_obj_set_style_text_font(chat_input_textarea_, chat_input_font ? chat_input_font : &lv_font_montserrat_10, 0);
    lv_obj_set_style_bg_color(chat_input_textarea_, lv_color_hex(0x181c24), 0);
    lv_obj_set_style_text_color(chat_input_textarea_, lv_color_hex(0xf0f0f0), 0);
    lv_obj_set_style_radius(chat_input_textarea_, 5, 0);
    lv_obj_set_style_border_width(chat_input_textarea_, 2, 0);
    lv_obj_set_style_border_color(chat_input_textarea_, lv_color_hex(0x63e2b7), 0);
    lv_obj_set_style_pad_left(chat_input_textarea_, 5, 0);
    lv_obj_set_style_pad_right(chat_input_textarea_, 5, 0);
    lv_obj_set_style_pad_top(chat_input_textarea_, 1, 0);
    lv_obj_set_style_pad_bottom(chat_input_textarea_, 1, 0);

    chat_send_button_ = lv_button_create(chat_view_);
    lv_obj_remove_style_all(chat_send_button_);
    lv_obj_set_size(chat_send_button_, 58, 22);
    lv_obj_align(chat_send_button_, LV_ALIGN_BOTTOM_RIGHT, -4, -3);
    lv_obj_set_style_radius(chat_send_button_, 5, 0);
    lv_obj_set_style_bg_color(chat_send_button_, lv_color_hex(0x63e2b7), 0);
    lv_obj_set_style_bg_opa(chat_send_button_, LV_OPA_COVER, 0);
    chat_send_label_ = lv_label_create(chat_send_button_);
    lv_label_set_text(chat_send_label_, "Send");
    const lv_font_t* chat_send_font = assets().load_standard_font(9, app::StandardFontWeight::Bold);
    lv_obj_set_style_text_font(chat_send_label_, chat_send_font ? chat_send_font : &lv_font_montserrat_10, 0);
    lv_obj_set_style_text_color(chat_send_label_, lv_color_hex(0x0e1014), 0);
    lv_obj_center(chat_send_label_);

    quota_label_ = lv_label_create(panel);
    lv_obj_set_width(quota_label_, 102);
    lv_label_set_long_mode(quota_label_, LV_LABEL_LONG_CLIP);
    lv_obj_set_style_text_align(quota_label_, LV_TEXT_ALIGN_RIGHT, 0);
    const lv_font_t* quota_font = assets().load_standard_font(7, app::StandardFontWeight::Bold);
    lv_obj_set_style_text_font(quota_label_, quota_font ? quota_font : &lv_font_montserrat_10, 0);
    lv_obj_set_style_text_color(quota_label_, lv_color_hex(0xf2c97d), 0);
    lv_obj_align(quota_label_, LV_ALIGN_TOP_RIGHT, -2, 2);
    lv_label_set_text(quota_label_, "20B --/--\n120B --/--\nQwen --/--");
    lv_obj_add_flag(quota_label_, LV_OBJ_FLAG_HIDDEN);
}

void AutoBotScreen::start_worker(std::unique_ptr<app::AutoBotEngine> engine) {
    auto state = worker_state_;
    std::thread([state, engine = std::move(engine)]() mutable {
        std::time_t next_due = std::time(nullptr) + 3;
        bool was_suspended = false;
        {
            std::lock_guard<std::mutex> lock(state->mutex);
            state->next_due = next_due;
        }
        while (!state->cancelled.load()) {
            bool do_trivia = false;
            bool do_chat = false;
            bool do_thought = false;
            std::uint8_t trivia_category = 0;
            std::uint64_t trivia_sequence = 0;
            std::string chat_text;
            std::uint64_t chat_sequence = 0;
            {
                std::unique_lock<std::mutex> lock(state->mutex);
                while (!state->cancelled.load()) {
                    if (state->trivia_request_pending) {
                        do_trivia = true;
                        trivia_category = state->trivia_request_category;
                        trivia_sequence = state->trivia_request_sequence;
                        break;
                    }
                    if (state->chat_request_pending) {
                        do_chat = true;
                        chat_text = state->chat_request_text;
                        chat_sequence = state->chat_request_sequence;
                        break;
                    }
                    if (state->suspend_thoughts.load()) {
                        was_suspended = true;
                        state->cv.wait_for(lock,
                                           std::chrono::milliseconds(250),
                                           [&state]() {
                                               return state->cancelled.load() ||
                                                      state->trivia_request_pending ||
                                                      state->chat_request_pending ||
                                                      !state->suspend_thoughts.load();
                                           });
                        continue;
                    }
                    const std::time_t now = std::time(nullptr);
                    if (was_suspended) {
                        was_suspended = false;
                        if (next_due <= now) {
                            next_due = now + 3;
                        }
                    }
                    if (now >= next_due) {
                        do_thought = true;
                        break;
                    }
                    state->cv.wait_for(lock,
                                       std::chrono::milliseconds(250),
                                       [&state]() {
                                           return state->cancelled.load() ||
                                                  state->trivia_request_pending ||
                                                  state->chat_request_pending ||
                                                  state->suspend_thoughts.load();
                                       });
                }
            }
            if (state->cancelled.load()) {
                break;
            }
            if (do_trivia) {
                auto result = engine->generate_trivia(trivia_category, state->cancelled);
                {
                    std::lock_guard<std::mutex> lock(state->mutex);
                    state->trivia_result = result;
                    state->trivia_completed_sequence = trivia_sequence;
                    state->trivia_request_pending = false;
                }
                continue;
            }
            if (do_chat) {
                auto result = engine->generate_chat(chat_text, state->cancelled);
                {
                    std::lock_guard<std::mutex> lock(state->mutex);
                    state->chat_result = result;
                    state->chat_completed_sequence = chat_sequence;
                    state->chat_request_pending = false;
                }
                continue;
            }
            if (!do_thought) {
                continue;
            }
            auto result = engine->generate_thought(state->cancelled);
            const std::time_t now = std::time(nullptr);
            const auto delay = engine->next_delay_seconds(now, result);
            next_due = now + static_cast<std::time_t>(delay);
            {
                std::lock_guard<std::mutex> lock(state->mutex);
                state->result = result;
                state->weather = result.weather;
                state->next_due = next_due;
                state->has_result = true;
                ++state->generation;
            }
            if (result.status == app::AutoBotGenerationResult::Status::Cancelled) {
                break;
            }
        }
    }).detach();
}

void AutoBotScreen::stop_worker() {
    if (!worker_state_) {
        return;
    }
    worker_state_->cancelled.store(true);
    worker_state_->cv.notify_all();
}

void AutoBotScreen::send_pixeljoy_latest_thought() {
    if (!settings_.pixeljoy_enabled ||
        !app::autoBotPixelJoySendsHistory(settings_.pixeljoy_source)) {
        return;
    }
    if (!playback_entries_.empty() && !playback_entries_.front().text.empty()) {
        app::send_pixeljoy_text_async(settings_, paths_, playback_entries_.front().text);
    }
    else if (!current_thought_.empty()) {
        app::send_pixeljoy_text_async(settings_, paths_, current_thought_);
    }
}

void AutoBotScreen::apply_generation_result(const app::AutoBotGenerationResult& result) {
    last_status_ = result.status;
    has_status_result_ = true;
    if (result.status == app::AutoBotGenerationResult::Status::Ok ||
        result.status == app::AutoBotGenerationResult::Status::SkippedQuota ||
        result.status == app::AutoBotGenerationResult::Status::Failed) {
        quota_used_ = result.day_count;
    }
    if (result.weather.valid) {
        weather_ = result.weather;
    }
    switch (result.status) {
        case app::AutoBotGenerationResult::Status::Ok: {
            const auto now = std::time(nullptr);
            platform::autobot::HistoryEntry entry{
                now > 0 ? static_cast<std::uint32_t>(now) : 0,
                result.mood,
                result.thought};
            playback_entries_.insert(playback_entries_.begin(), std::move(entry));
            if (playback_entries_.size() > platform::autobot::kHistoryLimit) {
                playback_entries_.resize(platform::autobot::kHistoryLimit);
            }
            playback_index_ = 0;
            current_thought_ = result.thought;
            current_mood_ = result.mood;
            LOG_INFO("autobot: thought ({}) via {}: {}",
                     result.mood,
                     result.content_source,
                     result.thought);
            start_typing(current_thought_, current_mood_);
            send_pixeljoy_latest_thought();
            break;
        }
        case app::AutoBotGenerationResult::Status::SkippedPaused:
            LOG_INFO("autobot: Groq paused");
            break;
        case app::AutoBotGenerationResult::Status::SkippedNoKey:
            LOG_INFO("autobot: Groq key not set");
            break;
        case app::AutoBotGenerationResult::Status::SkippedQuota:
            LOG_INFO("autobot: daily limit reached ({})", result.day_count);
            break;
        case app::AutoBotGenerationResult::Status::Failed:
            LOG_WARN("autobot: request failed (http {}): {}",
                     result.http_code,
                     result.error);
            break;
        case app::AutoBotGenerationResult::Status::Cancelled:
            break;
    }
    refresh_countdown();
    refresh_header_status();
}

std::vector<std::string> AutoBotScreen::split_chunks(const std::string& text,
                                                     std::size_t max_chars) {
    std::vector<std::string> chunks;
    const std::string cleaned = trim_copy(text);
    if (cleaned.empty() || max_chars == 0 || cleaned.size() <= max_chars) {
        chunks.push_back(cleaned.empty() ? text : cleaned);
        return chunks;
    }
    // Prefer sentence boundaries so a bubble shows complete thoughts, then pack
    // whole sentences up to the visible bubble capacity.
    std::vector<std::string> sentences;
    std::size_t sentence_start = 0;
    for (std::size_t i = 0; i < cleaned.size(); ++i) {
        const char ch = cleaned[i];
        if (ch == '.' || ch == '!' || ch == '?') {
            std::size_t end = i + 1;
            while (end < cleaned.size() &&
                   (cleaned[end] == '"' || cleaned[end] == '\'' || cleaned[end] == ')')) {
                ++end;
            }
            if (end < cleaned.size() && cleaned[end] == ' ') {
                auto sentence = trim_copy(cleaned.substr(sentence_start, end - sentence_start));
                if (!sentence.empty()) {
                    sentences.push_back(std::move(sentence));
                }
                sentence_start = end;
                while (sentence_start < cleaned.size() && cleaned[sentence_start] == ' ') {
                    ++sentence_start;
                }
                i = sentence_start - 1;
            }
        }
    }
    if (sentence_start < cleaned.size()) {
        auto tail = trim_copy(cleaned.substr(sentence_start));
        if (!tail.empty()) {
            sentences.push_back(std::move(tail));
        }
    }
    if (sentences.empty()) {
        sentences.push_back(cleaned);
    }

    const auto split_long_sentence = [&](const std::string& sentence) {
        std::vector<std::string> pieces;
        std::size_t start = 0;
        while (start < sentence.size()) {
            std::size_t end = std::min(sentence.size(), start + max_chars);
            if (end < sentence.size()) {
                const auto space = sentence.rfind(' ', end);
                if (space != std::string::npos && space > start + max_chars / 3) {
                    end = space;
                }
            }
            auto piece = trim_copy(sentence.substr(start, end - start));
            if (!piece.empty()) {
                pieces.push_back(std::move(piece));
            }
            start = end;
            while (start < sentence.size() && sentence[start] == ' ') {
                ++start;
            }
        }
        return pieces;
    };

    std::string current;
    const auto flush_current = [&]() {
        if (!current.empty()) {
            chunks.push_back(current);
            current.clear();
        }
    };
    for (const auto& sentence : sentences) {
        if (sentence.size() > max_chars) {
            flush_current();
            for (auto& piece : split_long_sentence(sentence)) {
                chunks.push_back(std::move(piece));
            }
            continue;
        }
        // Leave a small margin below the hard limit so words never clip at the bubble edge.
        const std::size_t packed_size = current.empty() ? sentence.size()
                                                        : current.size() + 1 + sentence.size();
        if (packed_size > max_chars && !current.empty()) {
            flush_current();
        }
        if (!current.empty()) {
            current.push_back(' ');
        }
        current += sentence;
    }
    flush_current();
    if (chunks.empty()) {
        chunks.push_back(cleaned);
    }
    return chunks;
}

void AutoBotScreen::start_typing(const std::string& text, const std::string& mood) {
    current_thought_ = text;
    current_mood_ = mood;
    if (is_trivia_mode(mode_index_)) {
        return;
    }
    chunks_ = is_scene_mode(mode_index_)
                  ? split_chunks(text, kSceneBubbleChunkChars)
                  : std::vector<std::string>{text};
    chunk_index_ = 0;
    visible_chars_ = 0;
    typing_ = true;
    typing_complete_ = false;
    next_char_ms_ = lv_tick_get() + 120;
    hold_until_ms_ = 0;

    replay_enabled_ = is_scene_mode(mode_index_) ||
                      playback_entries_.size() > 1 ||
                      text.size() > 320;
    if (calm_label_) {
        lv_obj_set_style_text_color(calm_label_,
                                    lv_color_hex(view::autobot_mood_color(current_mood_)),
                                    0);
    }
    refresh_typewriter_display();
    refresh_scene_frame();
}

void AutoBotScreen::tick_typewriter() {
    if (chunks_.empty() || is_trivia_mode(mode_index_)) {
        return;
    }
    const std::uint32_t now = lv_tick_get();
    if (typing_) {
        if (static_cast<std::int32_t>(now - next_char_ms_) < 0) {
            return;
        }
        const auto& chunk = chunks_[std::min(chunk_index_, chunks_.size() - 1)];
        if (visible_chars_ < chunk.size()) {
            const char ch = chunk[visible_chars_++];
            std::uint32_t delay = 40;
            if (ch == '.' || ch == '!' || ch == '?') {
                delay = 200;
            }
            else if (ch == ',' || ch == ';' || ch == ':') {
                delay = 100;
            }
            else if (ch == ' ') {
                delay = 30;
            }
            next_char_ms_ = now + delay;
            refresh_typewriter_display();
            if (visible_chars_ >= chunk.size()) {
                typing_ = false;
                typing_complete_ = true;
                const bool more_chunks = chunk_index_ + 1 < chunks_.size();
                hold_until_ms_ = now + (more_chunks
                                            ? 1050u + static_cast<std::uint32_t>(
                                                           std::min<std::size_t>(chunk.size() * 8U, 650U))
                                            : 3000u);
            }
        }
        else {
            typing_ = false;
            typing_complete_ = true;
            hold_until_ms_ = now + 1600u;
        }
        return;
    }
    if (!typing_complete_ || static_cast<std::int32_t>(now - hold_until_ms_) < 0) {
        return;
    }
    if (chunk_index_ + 1 < chunks_.size()) {
        ++chunk_index_;
        visible_chars_ = 0;
        typing_ = true;
        typing_complete_ = false;
        next_char_ms_ = now;
        refresh_typewriter_display();
    }
    else if (replay_enabled_) {
        if (!transient_active_ && playback_entries_.size() > 1) {
            playback_index_ = (playback_index_ + 1) % playback_entries_.size();
            const auto& entry = playback_entries_[playback_index_];
            current_thought_ = entry.text;
            current_mood_ = entry.mood.empty() ? current_mood_ : entry.mood;
            start_typing(current_thought_, current_mood_);
            next_char_ms_ = now + 450;
            return;
        }
        chunk_index_ = 0;
        visible_chars_ = 0;
        typing_ = true;
        typing_complete_ = false;
        next_char_ms_ = now + 450;
        refresh_typewriter_display();
    }
    else {
        typing_complete_ = false;
        refresh_typewriter_display();
    }
}

void AutoBotScreen::refresh_typewriter_display() {
    if (chunks_.empty()) {
        return;
    }
    const auto& chunk = chunks_[std::min(chunk_index_, chunks_.size() - 1)];
    std::string visible = chunk.substr(0, std::min(visible_chars_, chunk.size()));
    if (!is_scene_mode(mode_index_)) {
        const bool cursor_on = ((lv_tick_get() / 400U) % 2U) == 0U;
        if (typing_ && cursor_on) {
            visible.push_back('_');
        }
        if (calm_label_) {
            lv_label_set_text(calm_label_, visible.c_str());
            lv_obj_set_style_text_color(
                calm_label_, lv_color_hex(view::autobot_mood_color(current_mood_)), 0);
            lv_obj_update_layout(calm_panel_);
            if (typing_ && calm_label_) {
                const int32_t label_height = lv_obj_get_height(calm_label_);
                const int32_t panel_height = calm_panel_ ? lv_obj_get_height(calm_panel_) : 0;
                if (label_height > panel_height) {
                    lv_obj_scroll_to_y(calm_panel_, LV_COORD_MAX, LV_ANIM_OFF);
                }
                else if (visible_chars_ == 0) {
                    lv_obj_scroll_to_y(calm_panel_, 0, LV_ANIM_OFF);
                }
            }
        }
    }
    else if (bubble_label_) {
        lv_label_set_text(bubble_label_, visible.c_str());
    }
}

void AutoBotScreen::refresh_scene_frame() {
    if (!is_scene_mode(mode_index_) || !scene_canvas_) {
        return;
    }
    const double seconds = static_cast<double>(lv_tick_get()) / 1000.0;
    const bool blink = std::fmod(seconds, 4.6) < 0.16;
    const bool talking = typing_ && !typing_complete_;
    view::render_autobot_scene(scene_buffer_.data(),
                               kSceneWidth,
                               kSceneHeight,
                               seconds,
                               current_mood_,
                               talking,
                               blink,
                               weather_.valid ? std::string_view(weather_.icon_kind)
                                              : std::string_view{},
                               weather_.valid);
    lv_obj_invalidate(scene_canvas_);
}

void AutoBotScreen::refresh_countdown() {
    if (!next_label_) {
        return;
    }
    std::string text;
    if (has_status_result_) {
        switch (last_status_) {
            case app::AutoBotGenerationResult::Status::SkippedPaused:
                text = "GROQ PAUSED";
                break;
            case app::AutoBotGenerationResult::Status::SkippedNoKey:
                text = "NO GROQ KEY";
                break;
            case app::AutoBotGenerationResult::Status::SkippedQuota:
                text = "DAILY LIMIT";
                break;
            default:
                break;
        }
    }
    if (text.empty()) {
        const auto now = std::time(nullptr);
        const auto left = next_due_ > now ? static_cast<long long>(next_due_ - now) : 0;
        if (left < 60) {
            text = "NEXT <1 MIN";
        }
        else {
            const auto minutes = std::min<long long>(left / 60, 999);
            text = "NEXT " + std::to_string(minutes) + " MIN";
        }
    }
    lv_label_set_text(next_label_, text.c_str());
}

void AutoBotScreen::refresh_header_status() {
    const char* text = chat_open_ ? "CHAT" : mode_status_label(mode_index_);
    view_model().set_header_status(text);
}

void AutoBotScreen::refresh_quota_display() {
    if (!quota_label_) {
        return;
    }
    app::autobot_groq_quota::State quota;
    std::string error;
    const auto root = paths_.autobot_dir();
    (void) app::autobot_groq_quota::load(root, quota, error);
    const auto now = std::time(nullptr);
    if (app::autobot_groq_quota::tick(quota, now)) {
        (void) app::autobot_groq_quota::save(root, quota, error);
    }
    const char* labels[3] = {"20B", "120B", "Qwen"};
    std::string text;
    for (std::size_t index = 0; index < 3; ++index) {
        if (index > 0) {
            text.push_back('\n');
        }
        text += labels[index];
        text += " ";
        text += std::to_string(app::autobot_groq_quota::used(quota, index));
        text += "/";
        text += std::to_string(app::autobot_groq_quota::limit(quota, index));
    }
    lv_label_set_text(quota_label_, text.c_str());
}

void AutoBotScreen::update_worker_suspend() {
    if (!worker_state_) {
        return;
    }
    worker_state_->suspend_thoughts.store(is_trivia_mode(mode_index_) || chat_open_);
    worker_state_->cv.notify_all();
}

void AutoBotScreen::refresh_mode_ui() {
    if (!calm_view_ || !scene_view_) {
        return;
    }
    if (chat_open_ && chat_view_) {
        if (quota_label_) {
            lv_obj_add_flag(quota_label_, LV_OBJ_FLAG_HIDDEN);
        }
        lv_obj_remove_flag(chat_view_, LV_OBJ_FLAG_HIDDEN);
        lv_obj_move_foreground(chat_view_);
        refresh_header_status();
        refresh_chat_ui();
        return;
    }
    if (chat_view_) {
        lv_obj_add_flag(chat_view_, LV_OBJ_FLAG_HIDDEN);
    }
    if (is_scene_mode(mode_index_)) {
        lv_obj_add_flag(calm_view_, LV_OBJ_FLAG_HIDDEN);
        if (trivia_view_) {
            lv_obj_add_flag(trivia_view_, LV_OBJ_FLAG_HIDDEN);
        }
        lv_obj_remove_flag(scene_view_, LV_OBJ_FLAG_HIDDEN);
        if (bubble_panel_) {
            lv_obj_move_foreground(bubble_panel_);
        }
        if (next_label_) {
            lv_obj_move_foreground(next_label_);
        }
        if (quota_label_) {
            lv_obj_remove_flag(quota_label_, LV_OBJ_FLAG_HIDDEN);
            lv_obj_move_foreground(quota_label_);
        }
        refresh_scene_frame();
    }
    else if (is_trivia_mode(mode_index_)) {
        lv_obj_add_flag(calm_view_, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(scene_view_, LV_OBJ_FLAG_HIDDEN);
        if (quota_label_) {
            lv_obj_add_flag(quota_label_, LV_OBJ_FLAG_HIDDEN);
        }
        if (trivia_view_) {
            lv_obj_remove_flag(trivia_view_, LV_OBJ_FLAG_HIDDEN);
        }
        refresh_trivia_ui();
    }
    else {
        lv_obj_add_flag(scene_view_, LV_OBJ_FLAG_HIDDEN);
        if (trivia_view_) {
            lv_obj_add_flag(trivia_view_, LV_OBJ_FLAG_HIDDEN);
        }
        lv_obj_remove_flag(calm_view_, LV_OBJ_FLAG_HIDDEN);
        if (quota_label_) {
            lv_obj_remove_flag(quota_label_, LV_OBJ_FLAG_HIDDEN);
            lv_obj_move_foreground(quota_label_);
        }
        refresh_typewriter_display();
    }
    refresh_header_status();
    refresh_quota_display();
    refresh_countdown();
}

void AutoBotScreen::set_mode_index(std::size_t index, bool persist) {
    if (index >= kAutoBotModes.size()) {
        return;
    }
    mode_index_ = index;
    if (persist) {
        settings_.autobot_mode = std::string(mode_id_at(mode_index_));
        std::string error;
        if (!settings_.save(paths_.settings_file(), error)) {
            LOG_WARN("autobot: failed to save mode: {}", error);
        }
    }
    update_worker_suspend();
    refresh_mode_ui();
    if (is_trivia_mode(mode_index_)) {
        refresh_trivia_ui();
    }
    else {
        start_typing(current_thought_, current_mood_);
    }
}

void AutoBotScreen::cycle_mode(int direction) {
    const auto total = kAutoBotModes.size();
    const auto next = (mode_index_ + total +
                       (direction >= 0 ? 1 : total - 1)) % total;
    set_mode_index(next, true);
}

std::string AutoBotScreen::mode_id_at(std::size_t index) {
    return std::string(kAutoBotModes[std::min(index, kAutoBotModes.size() - 1)]);
}

const char* AutoBotScreen::mode_status_label(std::size_t index) {
    if (is_trivia_mode(index)) {
        return "TRIVIA";
    }
    return is_scene_mode(index) ? "SCENE" : "CALM";
}

bool AutoBotScreen::is_scene_mode(std::size_t index) {
    return kAutoBotModes[std::min(index, kAutoBotModes.size() - 1)] == "scene";
}

bool AutoBotScreen::is_trivia_mode(std::size_t index) {
    return kAutoBotModes[std::min(index, kAutoBotModes.size() - 1)] == "trivia";
}

void AutoBotScreen::save_trivia_state() {
    std::string error;
    if (!platform::autobot::save_trivia(paths_.autobot_dir(), trivia_, error)) {
        LOG_WARN("autobot: failed to save trivia: {}", error);
    }
}

void AutoBotScreen::refresh_trivia_ui() {
    if (!trivia_view_) {
        return;
    }
    const bool chooser = trivia_chooser_active_;
    if (trivia_chooser_panel_) {
        if (chooser) {
            lv_obj_remove_flag(trivia_chooser_panel_, LV_OBJ_FLAG_HIDDEN);
        }
        else {
            lv_obj_add_flag(trivia_chooser_panel_, LV_OBJ_FLAG_HIDDEN);
        }
    }
    if (trivia_question_panel_) {
        if (chooser) {
            lv_obj_add_flag(trivia_question_panel_, LV_OBJ_FLAG_HIDDEN);
        }
        else {
            lv_obj_remove_flag(trivia_question_panel_, LV_OBJ_FLAG_HIDDEN);
        }
    }

    if (chooser) {
        if (trivia_title_label_) {
            lv_label_set_text(trivia_title_label_, "TRIVIA");
        }
        if (trivia_score_label_) {
            const std::string score = "Score " + std::to_string(trivia_.correct) + "/" +
                                      std::to_string(trivia_.asked) + "  Best " +
                                      std::to_string(trivia_.best_streak);
            lv_label_set_text(trivia_score_label_, score.c_str());
        }
        for (std::size_t index = 0; index < trivia_category_rows_.size(); ++index) {
            auto* row = trivia_category_rows_[index];
            if (!row) {
                continue;
            }
            const bool selected = index == trivia_selected_category_;
            lv_obj_set_style_border_width(row, selected ? 2 : 1, 0);
            lv_obj_set_style_border_color(row, lv_color_hex(selected ? 0x63e2b7 : 0x3d4250), 0);
            lv_obj_set_style_bg_color(row, lv_color_hex(selected ? 0x17453a : 0x1b1e26), 0);
        }
        if (trivia_hint_label_) {
            const std::string hint = trivia_status_.empty()
                                         ? "Up/Down choose   Enter start   Esc back"
                                         : trivia_status_;
            lv_label_set_text(trivia_hint_label_, hint.c_str());
            lv_obj_set_style_text_color(trivia_hint_label_,
                                        lv_color_hex(trivia_status_.empty() ? 0x9aa0aa : 0xff9a7a),
                                        0);
        }
        return;
    }

    if (trivia_title_label_) {
        lv_label_set_text(trivia_title_label_,
                          app::autobot_trivia_category_name(trivia_.category));
    }
    if (trivia_score_label_) {
        const std::string score = std::to_string(trivia_.correct) + "/" +
                                  std::to_string(trivia_.asked) + "  S" +
                                  std::to_string(trivia_.streak) + "  B" +
                                  std::to_string(trivia_.best_streak);
        lv_label_set_text(trivia_score_label_, score.c_str());
    }
    if (trivia_question_label_) {
        std::string question;
        if (trivia_.have_question) {
            question = trivia_.question;
        }
        else if (trivia_request_in_flight_) {
            question = "Loading question...";
        }
        else {
            question = "No question loaded.";
        }
        lv_label_set_text(trivia_question_label_, question.c_str());
    }

    const char letters[4] = {'A', 'B', 'C', 'D'};
    for (std::size_t index = 0; index < 4; ++index) {
        auto* button = trivia_option_buttons_[index];
        auto* label = trivia_option_labels_[index];
        if (label) {
            std::string text;
            if (trivia_.have_question) {
                text = std::string(1, letters[index]) + ". " + trivia_.options[index];
            }
            else {
                text = std::string(1, letters[index]) + ". --";
            }
            lv_label_set_text(label, text.c_str());
        }
        if (button) {
            std::uint32_t border_color = 0x3d4250;
            std::uint32_t bg_color = 0x1b1e26;
            int border_width = 1;
            if (trivia_.have_question && trivia_.answered) {
                if (static_cast<int>(index) == trivia_.answer) {
                    border_color = 0x63e2b7;
                    bg_color = 0x17372f;
                    border_width = 2;
                }
                else if (static_cast<int>(index) == trivia_.selected) {
                    border_color = 0xe88080;
                    bg_color = 0x3a1d20;
                    border_width = 2;
                }
            }
            lv_obj_set_style_border_width(button, border_width, 0);
            lv_obj_set_style_border_color(button, lv_color_hex(border_color), 0);
            lv_obj_set_style_bg_color(button, lv_color_hex(bg_color), 0);
        }
    }

    if (trivia_result_label_) {
        std::string text;
        std::uint32_t color = 0xc8c8c8;
        if (trivia_request_in_flight_) {
            text = "Thinking...";
        }
        else if (!trivia_status_.empty()) {
            text = trivia_status_;
            color = 0xff9a7a;
        }
        else if (!trivia_.have_question) {
            text = "Enter retry   G new game";
        }
        else if (!trivia_.answered) {
            text = "A-D / 1-4 answer   G new game";
        }
        else {
            const bool right = trivia_.selected == trivia_.answer;
            text = right ? "Correct! "
                         : (std::string("Wrong - answer ") +
                            std::string(1, letters[static_cast<std::size_t>(trivia_.answer)]) + ". ");
            if (!trivia_.why.empty()) {
                text += trivia_.why;
            }
            text += "\nEnter next   G new game";
            color = right ? 0x63e2b7 : 0xff9a7a;
        }
        lv_label_set_text(trivia_result_label_, text.c_str());
        lv_obj_set_style_text_color(trivia_result_label_, lv_color_hex(color), 0);
    }
}

void AutoBotScreen::start_trivia_game(std::size_t category) {
    if (category >= app::kAutoBotTriviaCategoryNames.size()) {
        return;
    }
    trivia_ = platform::autobot::TriviaState{};
    trivia_.session_category = static_cast<std::uint8_t>(category);
    trivia_.last_category = static_cast<std::uint8_t>(category);
    trivia_selected_category_ = category;
    trivia_chooser_active_ = false;
    trivia_status_.clear();
    save_trivia_state();
    request_trivia_question();
}

void AutoBotScreen::request_trivia_question() {
    if (trivia_request_in_flight_) {
        return;
    }
    if (settings_.groq_api_key.empty()) {
        trivia_status_ = "Groq key not set";
        refresh_trivia_ui();
        return;
    }
    if (settings_.autobot_pause_groq) {
        trivia_status_ = "Groq is paused";
        refresh_trivia_ui();
        return;
    }
    if (!worker_state_) {
        return;
    }
    trivia_status_.clear();
    trivia_request_in_flight_ = true;
    ++trivia_request_sequence_;
    {
        std::lock_guard<std::mutex> lock(worker_state_->mutex);
        worker_state_->trivia_request_pending = true;
        worker_state_->trivia_request_category = trivia_.session_category;
        worker_state_->trivia_request_sequence = trivia_request_sequence_;
        worker_state_->suspend_thoughts.store(true);
    }
    worker_state_->cv.notify_all();
    refresh_trivia_ui();
}

void AutoBotScreen::answer_trivia(int index) {
    if (!trivia_.have_question || trivia_.answered || index < 0 || index > 3) {
        return;
    }
    trivia_.selected = static_cast<std::int8_t>(index);
    trivia_.answered = true;
    ++trivia_.asked;
    const bool right = index == trivia_.answer;
    if (right) {
        ++trivia_.correct;
        ++trivia_.streak;
        if (trivia_.streak > trivia_.best_streak) {
            trivia_.best_streak = trivia_.streak;
        }
    }
    else {
        trivia_.streak = 0;
    }
    trivia_status_.clear();
    save_trivia_state();
    refresh_trivia_ui();
}

void AutoBotScreen::new_trivia_game() {
    if (trivia_request_in_flight_) {
        return;
    }
    const auto previous = trivia_.session_category;
    trivia_ = platform::autobot::TriviaState{};
    trivia_selected_category_ = std::min<std::size_t>(previous, 4);
    trivia_chooser_active_ = true;
    trivia_status_.clear();
    save_trivia_state();
    refresh_trivia_ui();
}

void AutoBotScreen::handle_trivia_key(uint32_t key) {
    if (trivia_request_in_flight_) {
        return;
    }
    if (trivia_chooser_active_) {
        if (key == LV_KEY_UP || key == 'f' || key == 'F') {
            trivia_selected_category_ =
                (trivia_selected_category_ + 4U) % app::kAutoBotTriviaCategoryNames.size();
            refresh_trivia_ui();
            return;
        }
        if (key == LV_KEY_DOWN || key == 'x' || key == 'X') {
            trivia_selected_category_ =
                (trivia_selected_category_ + 1U) % app::kAutoBotTriviaCategoryNames.size();
            refresh_trivia_ui();
            return;
        }
        if (key >= '1' && key <= '5') {
            trivia_selected_category_ = static_cast<std::size_t>(key - '1');
            refresh_trivia_ui();
            return;
        }
        if (key == LV_KEY_ENTER || key == '\r' || key == '\n' || key == ' ') {
            start_trivia_game(trivia_selected_category_);
            return;
        }
        return;
    }
    if (!trivia_.have_question) {
        if (key == LV_KEY_ENTER || key == '\r' || key == '\n' || key == 'r' || key == 'R') {
            request_trivia_question();
        }
        else if (key == 'g' || key == 'G') {
            new_trivia_game();
        }
        return;
    }
    if (!trivia_.answered) {
        int index = -1;
        if (key == 'a' || key == 'A' || key == '1') {
            index = 0;
        }
        else if (key == 'b' || key == 'B' || key == '2') {
            index = 1;
        }
        else if (key == 'c' || key == 'C' || key == '3') {
            index = 2;
        }
        else if (key == 'd' || key == 'D' || key == '4') {
            index = 3;
        }
        if (index >= 0) {
            answer_trivia(index);
        }
        else if (key == 'g' || key == 'G') {
            new_trivia_game();
        }
        return;
    }
    if (key == LV_KEY_ENTER || key == '\r' || key == '\n' || key == 'n' || key == 'N') {
        request_trivia_question();
    }
    else if (key == 'g' || key == 'G') {
        new_trivia_game();
    }
}

void AutoBotScreen::refresh_chat_input() {
    if (!chat_input_textarea_) {
        return;
    }
    lv_textarea_set_text(chat_input_textarea_, chat_input_buffer_.c_str());
    lv_textarea_set_cursor_pos(chat_input_textarea_, LV_TEXTAREA_CURSOR_LAST);
}

void AutoBotScreen::refresh_chat_ui() {
    if (!chat_view_) {
        return;
    }
    if (chat_messages_panel_) {
        lv_obj_clean(chat_messages_panel_);
        if (autobot_chat_.messages.empty()) {
            auto* hint = lv_label_create(chat_messages_panel_);
            lv_label_set_text(hint, "Say hello to Mote.\nAutoBot chat uses its own chat provider/model.");
            lv_obj_set_width(hint, LV_PCT(100));
            lv_label_set_long_mode(hint, LV_LABEL_LONG_WRAP);
            lv_obj_set_style_text_align(hint, LV_TEXT_ALIGN_CENTER, 0);
            const lv_font_t* hint_font = assets().load_standard_font(8, app::StandardFontWeight::Regular);
            lv_obj_set_style_text_font(hint, hint_font ? hint_font : &lv_font_montserrat_10, 0);
            lv_obj_set_style_text_color(hint, lv_color_hex(0x9aa0aa), 0);
        }
        else {
            for (const auto& message : autobot_chat_.messages) {
                const bool assistant = message.role == "assistant";
                auto* card = lv_obj_create(chat_messages_panel_);
                lv_obj_remove_style_all(card);
                lv_obj_set_width(card, LV_PCT(100));
                lv_obj_set_height(card, LV_SIZE_CONTENT);
                lv_obj_clear_flag(card, LV_OBJ_FLAG_SCROLLABLE);
                lv_obj_set_style_radius(card, 4, 0);
                lv_obj_set_style_bg_color(card, lv_color_hex(assistant ? 0x1d2b22 : 0x1d3b66), 0);
                lv_obj_set_style_bg_opa(card, LV_OPA_COVER, 0);
                lv_obj_set_style_border_width(card, 1, 0);
                lv_obj_set_style_border_color(card, lv_color_hex(assistant ? 0x34533f : 0x2f5a94), 0);
                lv_obj_set_style_pad_all(card, 3, 0);
                auto* label = lv_label_create(card);
                lv_obj_set_width(label, LV_PCT(100));
                lv_label_set_long_mode(label, LV_LABEL_LONG_WRAP);
                const lv_font_t* font = assets().load_standard_font(9, app::StandardFontWeight::Regular);
                lv_obj_set_style_text_font(label, font ? font : &lv_font_montserrat_10, 0);
                lv_obj_set_style_text_color(label, lv_color_hex(0xf0f0f0), 0);
                const std::string text = (assistant ? "Mote: " : "You: ") + message.content;
                lv_label_set_text(label, text.c_str());
            }
            lv_obj_update_layout(chat_messages_panel_);
            lv_obj_scroll_to_y(chat_messages_panel_, LV_COORD_MAX, LV_ANIM_OFF);
        }
    }
    if (chat_provider_label_) {
        const auto provider = settings_.autobot_chat_provider.empty()
                                  ? std::string("groq")
                                  : settings_.autobot_chat_provider;
        std::string provider_name = "Groq";
        if (provider != "groq") {
            const auto enum_provider = provider == "openai"
                                           ? app::ChatProvider::OpenAI
                                           : (provider == "meta"
                                                  ? app::ChatProvider::Meta
                                                  : (provider == "deepseek"
                                                         ? app::ChatProvider::DeepSeek
                                                         : app::ChatProvider::Gemini));
            provider_name = std::string(app::chat_provider_label(enum_provider));
        }
        std::string model = provider == "groq"
                                ? settings_.autobot_groq_model
                                : settings_.autobot_chat_model;
        if (model.size() > 24) {
            model.resize(21);
            model += "...";
        }
        const std::string text = provider_name + " • " + model;
        lv_label_set_text(chat_provider_label_, text.c_str());
    }
    if (chat_status_label_) {
        std::string text = "Enter send   Esc close";
        std::uint32_t color = 0x9aa0aa;
        if (chat_request_in_flight_) {
            text = "Thinking...";
            color = 0xf2c97d;
        }
        else if (!chat_status_.empty()) {
            text = chat_status_;
            color = 0xff9a7a;
        }
        lv_label_set_text(chat_status_label_, text.c_str());
        lv_obj_set_style_text_color(chat_status_label_, lv_color_hex(color), 0);
    }
    if (chat_send_label_) {
        lv_label_set_text(chat_send_label_, chat_request_in_flight_ ? "..." : "Send");
    }
    refresh_chat_input();
}

void AutoBotScreen::open_autobot_chat() {
    if (chat_open_ || !chat_view_) {
        return;
    }
    chat_open_ = true;
    chat_input_buffer_.clear();
    chat_status_.clear();
    refresh_chat_ui();
    update_worker_suspend();
    refresh_mode_ui();
}

void AutoBotScreen::close_autobot_chat() {
    if (!chat_open_ || chat_request_in_flight_) {
        return;
    }
    chat_open_ = false;
    chat_input_buffer_.clear();
    chat_status_.clear();
    refresh_mode_ui();
    update_worker_suspend();
}

void AutoBotScreen::send_autobot_chat() {
    if (!chat_open_ || chat_request_in_flight_ || !worker_state_) {
        return;
    }
    const auto message = trim_copy(chat_input_buffer_);
    if (message.empty()) {
        chat_status_ = "Type a message first";
        refresh_chat_ui();
        return;
    }
    pending_chat_text_ = message;
    chat_input_buffer_.clear();
    chat_status_.clear();
    chat_request_in_flight_ = true;
    ++chat_request_sequence_;
    {
        std::lock_guard<std::mutex> lock(worker_state_->mutex);
        worker_state_->chat_request_pending = true;
        worker_state_->chat_request_text = message;
        worker_state_->chat_request_sequence = chat_request_sequence_;
        worker_state_->suspend_thoughts.store(true);
    }
    worker_state_->cv.notify_all();
    refresh_chat_ui();
}

bool AutoBotScreen::handle_key(uint32_t key, bool long_pressed) {
    if (key == platform::kKeyPrintScreen) {
        return false;
    }
    if (long_pressed) {
        return false;
    }
    if (chat_open_) {
        if (key == LV_KEY_ESC || key == '\t') {
            close_autobot_chat();
            return true;
        }
        if (chat_request_in_flight_) {
            return true;
        }
        if (key == LV_KEY_ENTER || key == '\r' || key == '\n') {
            send_autobot_chat();
            return true;
        }
        if (key == LV_KEY_BACKSPACE || key == LV_KEY_DEL || key == 8u) {
            if (!chat_input_buffer_.empty()) {
                chat_input_buffer_.pop_back();
                refresh_chat_input();
            }
            return true;
        }
        if (key >= 32 && key <= 126) {
            if (chat_input_buffer_.size() < 400) {
                chat_input_buffer_.push_back(static_cast<char>(key));
                refresh_chat_input();
            }
            return true;
        }
        return true;
    }
    if (key == '\t') {
        open_autobot_chat();
        return true;
    }
    if (key == LV_KEY_ESC) {
        view_model().show_apple_page();
        return true;
    }
    if (key == LV_KEY_LEFT || key == 'z' || key == 'Z') {
        cycle_mode(-1);
        return true;
    }
    if (key == LV_KEY_RIGHT || key == 'c' || key == 'C') {
        cycle_mode(1);
        return true;
    }
    if (is_trivia_mode(mode_index_)) {
        handle_trivia_key(key);
        return true;
    }
    if (key == LV_KEY_ENTER || key == '\r' || key == '\n') {
        open_autobot_chat();
        return true;
    }
    if (key == 'r' || key == 'R') {
        start_typing(current_thought_, current_mood_);
        return true;
    }
    if (!is_scene_mode(mode_index_) && calm_panel_) {
        if (key == LV_KEY_UP || key == 'f' || key == 'F') {
            lv_obj_scroll_by_bounded(calm_panel_, 0, 28, LV_ANIM_OFF);
            return true;
        }
        if (key == LV_KEY_DOWN || key == 'x' || key == 'X') {
            lv_obj_scroll_by_bounded(calm_panel_, 0, -28, LV_ANIM_OFF);
            return true;
        }
        if (key == platform::kKeyPageUp) {
            lv_obj_scroll_by_bounded(calm_panel_, 0, 90, LV_ANIM_OFF);
            return true;
        }
        if (key == platform::kKeyPageDown) {
            lv_obj_scroll_by_bounded(calm_panel_, 0, -90, LV_ANIM_OFF);
            return true;
        }
    }
    return false;
}

void AutoBotScreen::timer_cb(lv_timer_t* timer) {
    auto* screen = static_cast<AutoBotScreen*>(lv_timer_get_user_data(timer));
    if (!screen) {
        return;
    }
    if (screen->worker_state_) {
        bool has_result = false;
        std::uint64_t generation = 0;
        app::AutoBotGenerationResult result;
        platform::autobot::WeatherCache weather;
        std::time_t next_due = 0;
        {
            std::lock_guard<std::mutex> lock(screen->worker_state_->mutex);
            has_result = screen->worker_state_->has_result;
            generation = screen->worker_state_->generation;
            if (has_result) {
                result = screen->worker_state_->result;
                weather = screen->worker_state_->weather;
                next_due = screen->worker_state_->next_due;
            }
        }
        if (has_result) {
            screen->next_due_ = next_due;
            if (generation != screen->last_generation_seen_) {
                screen->last_generation_seen_ = generation;
                if (weather.valid) {
                    screen->weather_ = weather;
                }
                screen->apply_generation_result(result);
            }
        }
        if (screen->trivia_request_in_flight_) {
            bool completed = false;
            app::AutoBotTriviaResult trivia_result;
            {
                std::lock_guard<std::mutex> lock(screen->worker_state_->mutex);
                if (screen->worker_state_->trivia_completed_sequence ==
                    screen->trivia_request_sequence_) {
                    trivia_result = screen->worker_state_->trivia_result;
                    completed = true;
                }
            }
            if (completed) {
                screen->trivia_request_in_flight_ = false;
                if (trivia_result.status == app::AutoBotTriviaResult::Status::Ok) {
                    screen->trivia_ = trivia_result.trivia;
                    screen->trivia_chooser_active_ = false;
                    screen->trivia_status_.clear();
                }
                else {
                    switch (trivia_result.status) {
                        case app::AutoBotTriviaResult::Status::SkippedPaused:
                            screen->trivia_status_ = "Groq is paused";
                            break;
                        case app::AutoBotTriviaResult::Status::SkippedNoKey:
                            screen->trivia_status_ = "Groq key not set";
                            break;
                        case app::AutoBotTriviaResult::Status::SkippedQuota:
                            screen->trivia_status_ = "Daily limit reached";
                            break;
                        case app::AutoBotTriviaResult::Status::Cancelled:
                            screen->trivia_status_ = "Cancelled";
                            break;
                        default:
                            screen->trivia_status_ = trivia_result.error.empty()
                                                         ? "Trivia failed"
                                                         : trivia_result.error;
                            break;
                    }
                }
                if (trivia_result.status == app::AutoBotTriviaResult::Status::Ok ||
                    trivia_result.status == app::AutoBotTriviaResult::Status::SkippedQuota ||
                    trivia_result.status == app::AutoBotTriviaResult::Status::Failed) {
                    screen->quota_used_ = trivia_result.day_count;
                }
                screen->refresh_header_status();
                screen->refresh_trivia_ui();
            }
        }
        if (screen->chat_request_in_flight_) {
            bool completed = false;
            app::AutoBotChatResult chat_result;
            {
                std::lock_guard<std::mutex> lock(screen->worker_state_->mutex);
                if (screen->worker_state_->chat_completed_sequence ==
                    screen->chat_request_sequence_) {
                    chat_result = screen->worker_state_->chat_result;
                    completed = true;
                }
            }
            if (completed) {
                screen->chat_request_in_flight_ = false;
                if (chat_result.status == app::AutoBotChatResult::Status::Ok ||
                    chat_result.status == app::AutoBotChatResult::Status::SkippedQuota ||
                    chat_result.status == app::AutoBotChatResult::Status::Failed) {
                    screen->quota_used_ = chat_result.day_count;
                }
                screen->refresh_header_status();
                if (chat_result.status == app::AutoBotChatResult::Status::Ok) {
                    screen->autobot_chat_ = chat_result.chat;
                    screen->pending_chat_text_.clear();
                    screen->chat_status_.clear();
                    if (AutoBotScreen::is_trivia_mode(screen->mode_index_)) {
                        screen->refresh_chat_ui();
                    }
                    else {
                        screen->transient_active_ = true;
                        screen->transient_previous_thought_ = screen->current_thought_;
                        screen->transient_previous_mood_ = screen->current_mood_;
                        screen->transient_until_ms_ = lv_tick_get() + 6000;
                        screen->current_thought_ = chat_result.reply;
                        if (screen->current_mood_.empty()) {
                            screen->current_mood_ = "curious";
                        }
                        screen->chat_open_ = false;
                        screen->update_worker_suspend();
                        screen->refresh_mode_ui();
                        screen->start_typing(screen->current_thought_,
                                             screen->current_mood_);
                    }
                }
                else {
                    switch (chat_result.status) {
                        case app::AutoBotChatResult::Status::SkippedPaused:
                            screen->chat_status_ = "Groq is paused";
                            break;
                        case app::AutoBotChatResult::Status::SkippedNoKey:
                            screen->chat_status_ = "Groq key not set";
                            break;
                        case app::AutoBotChatResult::Status::SkippedQuota:
                            screen->chat_status_ = "Daily limit reached";
                            break;
                        case app::AutoBotChatResult::Status::Cancelled:
                            screen->chat_status_ = "Cancelled";
                            break;
                        default:
                            screen->chat_status_ = chat_result.error.empty()
                                                       ? "Chat failed"
                                                       : chat_result.error;
                            break;
                    }
                    screen->chat_input_buffer_ = screen->pending_chat_text_;
                    screen->pending_chat_text_.clear();
                    screen->refresh_chat_ui();
                }
            }
        }
    }
    const std::uint32_t now = lv_tick_get();
    if (screen->transient_active_ &&
        static_cast<std::int32_t>(now - screen->transient_until_ms_) >= 0) {
        screen->transient_active_ = false;
        screen->current_thought_ = screen->transient_previous_thought_;
        screen->current_mood_ = screen->transient_previous_mood_;
        if (!screen->chat_open_ &&
            !AutoBotScreen::is_trivia_mode(screen->mode_index_)) {
            screen->start_typing(screen->current_thought_, screen->current_mood_);
        }
    }
    screen->tick_typewriter();
    if (AutoBotScreen::is_scene_mode(screen->mode_index_) &&
        static_cast<std::int32_t>(now - screen->last_scene_ms_) >= 90) {
        screen->last_scene_ms_ = now;
        screen->refresh_scene_frame();
    }
    if (static_cast<std::int32_t>(now - screen->last_countdown_ms_) >= 500) {
        screen->last_countdown_ms_ = now;
        screen->refresh_countdown();
    }
    if (static_cast<std::int32_t>(now - screen->last_quota_ms_) >= 2000) {
        screen->last_quota_ms_ = now;
        screen->refresh_quota_display();
    }
}

} // namespace screen
