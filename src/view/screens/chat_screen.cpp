/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#include "chat_screen.h"

#include "adventure_image.h"
#include "asset_manager.h"
#include "bindings.h"
#include "chat_client.h"
#include "image_preview.h"
#include "linux_input.h"
#include "paths.h"
#include "settings.h"
#include "text_clipboard.h"
#include "theme.h"
#include "ui_const.h"
#include "voice_client.h"
#include "word_games.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <filesystem>
#include <mutex>
#include <optional>
#include <thread>

namespace screen {
namespace {

constexpr std::size_t kMaxInputLength = 1024;
constexpr std::size_t kDisplayMessageLimit = 20;
constexpr int kChatImageWidth = 300;
constexpr int kChatImageHeight = 84;
constexpr std::size_t kMaxRenderedChatImages = 6;
std::atomic<std::uint64_t> next_speak_generation{0};

std::string trim(std::string value) {
    const auto not_space = [](unsigned char ch) {
        return !std::isspace(ch);
    };
    value.erase(value.begin(), std::find_if(value.begin(), value.end(), not_space));
    value.erase(std::find_if(value.rbegin(), value.rend(), not_space).base(), value.end());
    return value;
}

struct ChatColorPalette {
    uint32_t user_bg;
    uint32_t user_border;
    uint32_t assistant_bg;
    uint32_t assistant_border;
    uint32_t text;
    uint32_t error_text;
};

ChatColorPalette chat_color_palette(int theme_index) {
    switch (theme_index) {
        case 1: // Sepia
            return {0x4a3a28, 0x8a6a45, 0x333026, 0x6f6247, 0xf5e8d3, 0xffb38a};
        case 2: // Slate
            return {0x33465c, 0x5c7fa3, 0x2b3a40, 0x537078, 0xe8f0f4, 0xffa3a3};
        case 3: // Sage
            return {0x3c4b36, 0x70855f, 0x2d3a31, 0x56705d, 0xeef2e6, 0xffaaaa};
        default: // Default
            return {0x1d3b66, 0x2f5a94, 0x1d2b22, 0x34533f, 0xf0f0f0, 0xff9a9a};
    }
}

} // namespace

struct ChatScreen::WorkerState {
    std::mutex mutex;
    bool done{false};
    app::ChatCompletionResult result;
};

struct ChatScreen::TranscribeState {
    std::mutex mutex;
    bool done{false};
    app::VoiceTranscriptionResult result;
};

struct ChatScreen::SpeakState {
    std::mutex mutex;
    std::condition_variable cv;
    std::deque<std::string> ready_paths;
    bool synthesis_finished{false};
    bool synthesis_failed{false};
    std::string error;
    bool done{false};
    app::VoiceSynthesisResult result;
    std::atomic_bool cancelled{false};
};

struct ChatScreen::ImageState {
    std::mutex mutex;
    bool done{false};
    bool ok{false};
    std::string message;
    std::string session_id;
};

ChatScreen::ChatScreen(viewmodel::BaseViewModel& view_model_ref,
                       app::AssetManager& assets_ref,
                       app::Settings& settings,
                       const app::Paths& paths,
                       std::string word_game_preset_id,
                       std::string initial_source_image,
                       std::function<void()> request_capture_callback,
                       bool allow_auto_capture)
    : BaseScreen(view_model_ref, assets_ref),
      settings_(settings),
      paths_(paths),
      requested_word_game_preset_id_(std::move(word_game_preset_id)),
      initial_source_image_(std::move(initial_source_image)),
      request_capture_callback_(std::move(request_capture_callback)),
      allow_auto_capture_(allow_auto_capture) {
    init();
    worker_timer_ = lv_timer_create(worker_timer_cb, 120, this);
    reading_timer_ = lv_timer_create(reading_timer_cb, 33, this);
    read_mode_observer_ = reactive::observe_target(view_model().read_mode_subject(),
                                                   read_mode_changed_cb,
                                                   this,
                                                   this);
    chat_font_size_observer_ = reactive::observe_target(view_model().chat_font_size_subject(),
                                                        chat_font_size_changed_cb,
                                                        this,
                                                        this);
    chat_color_theme_observer_ = reactive::observe_target(view_model().chat_color_theme_subject(),
                                                          chat_color_theme_changed_cb,
                                                          this,
                                                          this);
    load_chat_context();
    const auto* initial_preset = active_word_game_preset();
    const bool should_auto_start = auto_start_word_game_;
    auto_start_word_game_ = false;
    if (initial_preset && initial_preset->requires_start_image &&
        !initial_source_image_.empty()) {
        create_photo_adventure_session(initial_source_image_);
        initial_source_image_.clear();
    }
    else if (initial_preset && initial_preset->requires_start_image &&
             source_image_.empty()) {
        if (allow_auto_capture_ && request_capture_callback_) {
            request_capture_after_load_ = true;
        }
    }
    else if (initial_preset && initial_preset->setup_message != nullptr) {
        ensure_adventure_setup_message();
    }
    view_model().set_header_status(active_word_game_preset() ? "GAME BOT" : "CHAT");
    refresh_header();
    refresh_messages();
    refresh_input();
    refresh_buttons();
    refresh_focus();
    const bool needs_initial_image =
        initial_preset && initial_preset->requires_start_image && source_image_.empty();
    if (should_auto_start && !(initial_preset && initial_preset->setup_message != nullptr) &&
        !needs_initial_image && !request_capture_after_load_) {
        start_word_game_starter();
    }
}

ChatScreen::~ChatScreen() {
    if (read_mode_observer_) {
        lv_observer_remove(read_mode_observer_);
        read_mode_observer_ = nullptr;
    }
    if (chat_font_size_observer_) {
        lv_observer_remove(chat_font_size_observer_);
        chat_font_size_observer_ = nullptr;
    }
    if (chat_color_theme_observer_) {
        lv_observer_remove(chat_color_theme_observer_);
        chat_color_theme_observer_ = nullptr;
    }
    cancel_speaking();
    if (recording_) {
        std::string stop_error;
        app::stop_voice_recording(stop_error);
        recording_ = false;
    }
    if (worker_timer_) {
        lv_timer_delete(worker_timer_);
        worker_timer_ = nullptr;
    }
    if (reading_timer_) {
        lv_timer_delete(reading_timer_);
        reading_timer_ = nullptr;
    }
}

void ChatScreen::build_content(lv_obj_t* content) {
    auto* panel = lv_obj_create(content);
    lv_obj_remove_style_all(panel);
    lv_obj_set_size(panel, LV_PCT(100), LV_PCT(100));
    lv_obj_clear_flag(panel, LV_OBJ_FLAG_SCROLLABLE);
    reactive::bind_theme(panel, view_model().dark_mode_subject(), reactive::ThemeRole::Surface);

    const auto colors = view::palette(view_model().is_dark_mode());

    const lv_font_t* icon_font = assets().load_font("Phosphor-Fill.ttf", 14);
    if (!icon_font) {
        icon_font = &lv_font_montserrat_12;
    }
    const lv_font_t* caption_font = assets().load_standard_font(7, app::StandardFontWeight::Regular);
    if (!caption_font) {
        caption_font = &lv_font_montserrat_10;
    }
    const auto make_icon_button = [&](const char* icon,
                                      const char* caption,
                                      int x,
                                      lv_event_cb_t callback,
                                      lv_obj_t** caption_out = nullptr) {
        auto* button = lv_button_create(panel);
        lv_obj_remove_style_all(button);
        lv_obj_set_size(button, 27, 28);
        lv_obj_align(button, LV_ALIGN_TOP_LEFT, x, 2);
        lv_obj_set_style_radius(button, 6, 0);
        lv_obj_set_style_bg_color(button, colors.button, 0);
        lv_obj_set_style_bg_opa(button, LV_OPA_COVER, 0);
        lv_obj_set_style_border_width(button, 1, 0);
        lv_obj_set_style_border_color(button, colors.border, 0);
        lv_obj_set_style_pad_all(button, 0, 0);
        lv_obj_add_event_cb(button, callback, LV_EVENT_CLICKED, this);
        auto* label = lv_label_create(button);
        lv_label_set_text(label, icon);
        lv_obj_set_style_text_font(label, icon_font, 0);
        lv_obj_set_style_text_color(label, colors.text, 0);
        lv_obj_align(label, LV_ALIGN_TOP_MID, 0, 1);
        auto* caption_label = lv_label_create(button);
        lv_label_set_text(caption_label, caption);
        lv_obj_set_style_text_font(caption_label, caption_font, 0);
        lv_obj_set_style_text_color(caption_label, colors.text, 0);
        lv_obj_align(caption_label, LV_ALIGN_BOTTOM_MID, 0, -1);
        if (caption_out) {
            *caption_out = caption_label;
        }
        return button;
    };

    back_button_ = make_icon_button(view::ICON_IMAGE, "IMG", 4, back_button_cb);
    mode_button_ = make_icon_button(view::ICON_SQUARE_ARROW_RIGHT,
                                    "GAME",
                                    33,
                                    mode_button_cb,
                                    &mode_caption_label_);
    new_chat_button_ = make_icon_button(view::ICON_PLUS_CIRCLE, "NEW", 62, new_chat_button_cb);
    history_button_ = make_icon_button(view::ICON_HISTORY, "PREV", 91, history_button_cb);
    clear_chat_button_ = make_icon_button(view::ICON_TRASH, "CLEAR", 120, clear_chat_button_cb);
    voice_button_ = make_icon_button(view::ICON_MICROPHONE_SLASH, "VOICE", 149, voice_button_cb);
    voice_label_ = lv_obj_get_child(voice_button_, 0);
    read_button_ = make_icon_button(view::ICON_BOOK_OPEN, "READ", 178, read_button_cb);
    reading_button_ = make_icon_button(view::ICON_TEXT_BOLD, "FOCUS", 207, reading_view_button_cb);

    header_label_ = lv_label_create(panel);
    lv_label_set_text(header_label_, "Chat");
    lv_obj_set_size(header_label_, 78, 18);
    lv_label_set_long_mode(header_label_, LV_LABEL_LONG_DOT);
    lv_obj_set_style_text_align(header_label_, LV_TEXT_ALIGN_RIGHT, 0);
    lv_obj_align(header_label_, LV_ALIGN_TOP_RIGHT, -4, 3);
    auto* header_font = assets().load_standard_font(9, app::StandardFontWeight::Bold);
    lv_obj_set_style_text_font(header_label_, header_font ? header_font : &lv_font_montserrat_10, 0);
    reactive::bind_theme(header_label_, view_model().dark_mode_subject(), reactive::ThemeRole::Text);

    messages_panel_ = lv_obj_create(panel);
    lv_obj_remove_style_all(messages_panel_);
    lv_obj_set_size(messages_panel_, 312, 76);
    lv_obj_align(messages_panel_, LV_ALIGN_TOP_MID, 0, 32);
    lv_obj_set_style_radius(messages_panel_, 6, 0);
    lv_obj_set_style_bg_color(messages_panel_, colors.surface, 0);
    lv_obj_set_style_bg_opa(messages_panel_, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(messages_panel_, 1, 0);
    lv_obj_set_style_border_color(messages_panel_, colors.border, 0);
    lv_obj_set_style_pad_all(messages_panel_, 4, 0);
    lv_obj_set_style_pad_row(messages_panel_, 4, 0);
    lv_obj_add_flag(messages_panel_, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_scroll_dir(messages_panel_, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(messages_panel_, LV_SCROLLBAR_MODE_AUTO);
    lv_obj_set_flex_flow(messages_panel_, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(messages_panel_,
                          LV_FLEX_ALIGN_START,
                          LV_FLEX_ALIGN_START,
                          LV_FLEX_ALIGN_START);

    reading_bubble_ = lv_obj_create(panel);
    lv_obj_remove_style_all(reading_bubble_);
    lv_obj_set_size(reading_bubble_, 312, 104);
    lv_obj_align(reading_bubble_, LV_ALIGN_TOP_MID, 0, 2);
    lv_obj_set_style_radius(reading_bubble_, 10, 0);
    lv_obj_set_style_bg_color(reading_bubble_, colors.surface, 0);
    lv_obj_set_style_bg_opa(reading_bubble_, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(reading_bubble_, 1, 0);
    lv_obj_set_style_border_color(reading_bubble_, colors.border, 0);
    lv_obj_set_style_pad_left(reading_bubble_, 10, 0);
    lv_obj_set_style_pad_right(reading_bubble_, 10, 0);
    lv_obj_set_style_pad_top(reading_bubble_, 8, 0);
    lv_obj_set_style_pad_bottom(reading_bubble_, 8, 0);
    lv_obj_add_flag(reading_bubble_, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_scroll_dir(reading_bubble_, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(reading_bubble_, LV_SCROLLBAR_MODE_OFF);
    lv_obj_add_flag(reading_bubble_, LV_OBJ_FLAG_HIDDEN);

    reading_label_ = lv_label_create(reading_bubble_);
    lv_obj_set_width(reading_label_, LV_PCT(100));
    lv_label_set_long_mode(reading_label_, LV_LABEL_LONG_WRAP);
    const lv_font_t* reading_font = assets().load_standard_font(14, app::StandardFontWeight::Regular);
    lv_obj_set_style_text_font(reading_label_,
                               reading_font ? reading_font : &lv_font_montserrat_14,
                               0);
    lv_obj_set_style_text_color(reading_label_, colors.text, 0);
    lv_label_set_text(reading_label_, "No reply yet.");
    lv_obj_align(reading_label_, LV_ALIGN_TOP_LEFT, 0, 0);

    input_textarea_ = lv_textarea_create(panel);
    lv_obj_set_size(input_textarea_, 252, 24);
    lv_obj_align(input_textarea_, LV_ALIGN_BOTTOM_LEFT, 4, -4);
    lv_textarea_set_one_line(input_textarea_, true);
    lv_textarea_set_max_length(input_textarea_, kMaxInputLength);
    lv_textarea_set_placeholder_text(input_textarea_, "Type a message...");
    auto* input_font = assets().load_standard_font(13, app::StandardFontWeight::Regular);
    lv_obj_set_style_text_font(input_textarea_, input_font ? input_font : &lv_font_montserrat_10, 0);
    lv_obj_set_style_bg_color(input_textarea_, colors.background, 0);
    lv_obj_set_style_text_color(input_textarea_, colors.text, 0);
    lv_obj_set_style_radius(input_textarea_, 6, 0);
    lv_obj_set_style_border_width(input_textarea_, 1, 0);
    lv_obj_set_style_border_color(input_textarea_, colors.border, 0);
    lv_obj_set_style_pad_left(input_textarea_, 6, 0);
    lv_obj_set_style_pad_right(input_textarea_, 6, 0);
    lv_obj_set_style_pad_top(input_textarea_, 1, 0);
    lv_obj_set_style_pad_bottom(input_textarea_, 1, 0);

    send_button_ = lv_button_create(panel);
    lv_obj_remove_style_all(send_button_);
    lv_obj_set_size(send_button_, 52, 24);
    lv_obj_align(send_button_, LV_ALIGN_BOTTOM_RIGHT, -4, -4);
    lv_obj_add_event_cb(send_button_, send_button_cb, LV_EVENT_CLICKED, this);
    lv_obj_set_style_radius(send_button_, 6, 0);
    lv_obj_set_style_bg_color(send_button_, colors.primary, 0);
    lv_obj_set_style_bg_opa(send_button_, LV_OPA_COVER, 0);
    lv_obj_set_style_pad_hor(send_button_, 4, 0);
    lv_obj_set_style_pad_ver(send_button_, 2, 0);
    send_label_ = lv_label_create(send_button_);
    lv_label_set_text(send_label_, "Send");
    auto* send_font = assets().load_standard_font(9, app::StandardFontWeight::Bold);
    lv_obj_set_style_text_font(send_label_, send_font ? send_font : &lv_font_montserrat_10, 0);
    lv_obj_set_style_text_color(send_label_, colors.background, 0);
    lv_obj_center(send_label_);

    history_popup_ = lv_obj_create(panel);
    lv_obj_remove_style_all(history_popup_);
    lv_obj_set_size(history_popup_, 312, 104);
    lv_obj_align(history_popup_, LV_ALIGN_TOP_MID, 0, 32);
    lv_obj_set_style_radius(history_popup_, 6, 0);
    lv_obj_set_style_bg_color(history_popup_, colors.surface, 0);
    lv_obj_set_style_bg_opa(history_popup_, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(history_popup_, 1, 0);
    lv_obj_set_style_border_color(history_popup_, colors.border, 0);
    lv_obj_set_style_shadow_width(history_popup_, 10, 0);
    lv_obj_set_style_shadow_opa(history_popup_, LV_OPA_20, 0);
    lv_obj_set_style_shadow_color(history_popup_, lv_color_black(), 0);
    lv_obj_set_style_pad_all(history_popup_, 4, 0);
    lv_obj_clear_flag(history_popup_, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(history_popup_, LV_OBJ_FLAG_HIDDEN);

    history_title_label_ = lv_label_create(history_popup_);
    lv_label_set_text(history_title_label_, "Previous chats");
    lv_obj_set_width(history_title_label_, LV_PCT(100));
    lv_label_set_long_mode(history_title_label_, LV_LABEL_LONG_DOT);
    auto* history_title_font = assets().load_standard_font(9, app::StandardFontWeight::Bold);
    lv_obj_set_style_text_font(history_title_label_,
                               history_title_font ? history_title_font : &lv_font_montserrat_10,
                               0);
    lv_obj_set_style_text_color(history_title_label_, colors.text, 0);
    lv_obj_align(history_title_label_, LV_ALIGN_TOP_LEFT, 0, 0);

    history_list_ = lv_obj_create(history_popup_);
    lv_obj_remove_style_all(history_list_);
    lv_obj_set_width(history_list_, LV_PCT(100));
    lv_obj_set_height(history_list_, 76);
    lv_obj_align(history_list_, LV_ALIGN_TOP_MID, 0, 16);
    lv_obj_set_style_pad_row(history_list_, 2, 0);
    lv_obj_clear_flag(history_list_, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(history_list_, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_scroll_dir(history_list_, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(history_list_, LV_SCROLLBAR_MODE_AUTO);
    lv_obj_set_flex_flow(history_list_, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(history_list_, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);

    new_game_overlay_ = lv_obj_create(panel);
    lv_obj_remove_style_all(new_game_overlay_);
    lv_obj_set_size(new_game_overlay_, LV_PCT(100), LV_PCT(100));
    lv_obj_align(new_game_overlay_, LV_ALIGN_TOP_LEFT, 0, 0);
    lv_obj_set_style_bg_color(new_game_overlay_, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(new_game_overlay_, LV_OPA_50, 0);
    lv_obj_clear_flag(new_game_overlay_, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(new_game_overlay_, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(new_game_overlay_, LV_OBJ_FLAG_HIDDEN);

    auto* new_game_panel = lv_obj_create(new_game_overlay_);
    lv_obj_remove_style_all(new_game_panel);
    lv_obj_set_size(new_game_panel, 286, 122);
    lv_obj_center(new_game_panel);
    lv_obj_set_style_radius(new_game_panel, 6, 0);
    lv_obj_set_style_bg_color(new_game_panel, colors.surface, 0);
    lv_obj_set_style_bg_opa(new_game_panel, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(new_game_panel, 1, 0);
    lv_obj_set_style_border_color(new_game_panel, colors.border, 0);
    lv_obj_clear_flag(new_game_panel, LV_OBJ_FLAG_SCROLLABLE);

    new_game_title_label_ = lv_label_create(new_game_panel);
    lv_label_set_text(new_game_title_label_, "New Game");
    lv_obj_set_width(new_game_title_label_, 140);
    lv_label_set_long_mode(new_game_title_label_, LV_LABEL_LONG_DOT);
    auto* new_game_title_font = assets().load_standard_font(10, app::StandardFontWeight::Bold);
    lv_obj_set_style_text_font(new_game_title_label_,
                               new_game_title_font ? new_game_title_font : &lv_font_montserrat_10,
                               0);
    lv_obj_set_style_text_color(new_game_title_label_, colors.text, 0);
    lv_obj_align(new_game_title_label_, LV_ALIGN_TOP_LEFT, 8, 5);

    new_game_hint_label_ = lv_label_create(new_game_panel);
    lv_label_set_text(new_game_hint_label_, "Enter start  Esc cancel");
    lv_obj_set_width(new_game_hint_label_, 130);
    lv_label_set_long_mode(new_game_hint_label_, LV_LABEL_LONG_DOT);
    lv_obj_set_style_text_align(new_game_hint_label_, LV_TEXT_ALIGN_RIGHT, 0);
    auto* new_game_hint_font = assets().load_standard_font(8, app::StandardFontWeight::Regular);
    lv_obj_set_style_text_font(new_game_hint_label_,
                               new_game_hint_font ? new_game_hint_font : &lv_font_montserrat_10,
                               0);
    lv_obj_set_style_text_color(new_game_hint_label_, colors.text_disabled, 0);
    lv_obj_align(new_game_hint_label_, LV_ALIGN_TOP_RIGHT, -8, 6);

    new_game_list_ = lv_obj_create(new_game_panel);
    lv_obj_remove_style_all(new_game_list_);
    lv_obj_set_size(new_game_list_, 270, 94);
    lv_obj_align(new_game_list_, LV_ALIGN_TOP_MID, 0, 20);
    lv_obj_set_style_pad_row(new_game_list_, 1, 0);
    lv_obj_clear_flag(new_game_list_, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(new_game_list_, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_scroll_dir(new_game_list_, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(new_game_list_, LV_SCROLLBAR_MODE_AUTO);
    lv_obj_set_flex_flow(new_game_list_, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(new_game_list_, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);

    clear_confirm_overlay_ = lv_obj_create(panel);
    lv_obj_remove_style_all(clear_confirm_overlay_);
    lv_obj_set_size(clear_confirm_overlay_, LV_PCT(100), LV_PCT(100));
    lv_obj_align(clear_confirm_overlay_, LV_ALIGN_TOP_LEFT, 0, 0);
    lv_obj_set_style_bg_color(clear_confirm_overlay_, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(clear_confirm_overlay_, LV_OPA_50, 0);
    lv_obj_clear_flag(clear_confirm_overlay_, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(clear_confirm_overlay_, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(clear_confirm_overlay_, LV_OBJ_FLAG_HIDDEN);

    auto* confirm_panel = lv_obj_create(clear_confirm_overlay_);
    lv_obj_remove_style_all(confirm_panel);
    lv_obj_set_size(confirm_panel, 220, 52);
    lv_obj_center(confirm_panel);
    lv_obj_set_style_radius(confirm_panel, 6, 0);
    lv_obj_set_style_bg_color(confirm_panel, colors.surface, 0);
    lv_obj_set_style_bg_opa(confirm_panel, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(confirm_panel, 1, 0);
    lv_obj_set_style_border_color(confirm_panel, colors.border, 0);
    lv_obj_clear_flag(confirm_panel, LV_OBJ_FLAG_SCROLLABLE);

    auto* confirm_title = lv_label_create(confirm_panel);
    lv_label_set_text(confirm_title, "Clear this chat?");
    lv_obj_set_width(confirm_title, LV_PCT(100));
    lv_obj_set_style_text_align(confirm_title, LV_TEXT_ALIGN_CENTER, 0);
    auto* confirm_title_font = assets().load_standard_font(10, app::StandardFontWeight::Bold);
    lv_obj_set_style_text_font(confirm_title,
                               confirm_title_font ? confirm_title_font : &lv_font_montserrat_10,
                               0);
    lv_obj_set_style_text_color(confirm_title, colors.text, 0);
    lv_obj_align(confirm_title, LV_ALIGN_TOP_MID, 0, 7);

    auto* confirm_hint = lv_label_create(confirm_panel);
    lv_label_set_text(confirm_hint, "Enter = clear   Esc = cancel");
    lv_obj_set_width(confirm_hint, LV_PCT(100));
    lv_obj_set_style_text_align(confirm_hint, LV_TEXT_ALIGN_CENTER, 0);
    auto* confirm_hint_font = assets().load_standard_font(8, app::StandardFontWeight::Regular);
    lv_obj_set_style_text_font(confirm_hint,
                               confirm_hint_font ? confirm_hint_font : &lv_font_montserrat_10,
                               0);
    lv_obj_set_style_text_color(confirm_hint, colors.text_disabled, 0);
    lv_obj_align(confirm_hint, LV_ALIGN_BOTTOM_MID, 0, -8);

    adventure_confirm_overlay_ = lv_obj_create(panel);
    lv_obj_remove_style_all(adventure_confirm_overlay_);
    lv_obj_set_size(adventure_confirm_overlay_, LV_PCT(100), LV_PCT(100));
    lv_obj_align(adventure_confirm_overlay_, LV_ALIGN_TOP_LEFT, 0, 0);
    lv_obj_set_style_bg_color(adventure_confirm_overlay_, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(adventure_confirm_overlay_, LV_OPA_50, 0);
    lv_obj_clear_flag(adventure_confirm_overlay_, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(adventure_confirm_overlay_, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(adventure_confirm_overlay_, LV_OBJ_FLAG_HIDDEN);

    auto* adventure_panel = lv_obj_create(adventure_confirm_overlay_);
    lv_obj_remove_style_all(adventure_panel);
    lv_obj_set_size(adventure_panel, 260, 66);
    lv_obj_center(adventure_panel);
    lv_obj_set_style_radius(adventure_panel, 6, 0);
    lv_obj_set_style_bg_color(adventure_panel, colors.surface, 0);
    lv_obj_set_style_bg_opa(adventure_panel, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(adventure_panel, 1, 0);
    lv_obj_set_style_border_color(adventure_panel, colors.border, 0);
    lv_obj_clear_flag(adventure_panel, LV_OBJ_FLAG_SCROLLABLE);

    auto* adventure_title = lv_label_create(adventure_panel);
    lv_label_set_text(adventure_title, "Illustrated Adventure");
    lv_obj_set_width(adventure_title, LV_PCT(100));
    lv_obj_set_style_text_align(adventure_title, LV_TEXT_ALIGN_CENTER, 0);
    auto* adventure_title_font = assets().load_standard_font(10, app::StandardFontWeight::Bold);
    lv_obj_set_style_text_font(adventure_title,
                               adventure_title_font ? adventure_title_font : &lv_font_montserrat_10,
                               0);
    lv_obj_set_style_text_color(adventure_title, colors.text, 0);
    lv_obj_align(adventure_title, LV_ALIGN_TOP_MID, 0, 7);

    adventure_confirm_hint_ = lv_label_create(adventure_panel);
    lv_label_set_text(adventure_confirm_hint_, "1 paid image per turn");
    lv_obj_set_width(adventure_confirm_hint_, LV_PCT(100));
    lv_label_set_long_mode(adventure_confirm_hint_, LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_align(adventure_confirm_hint_, LV_TEXT_ALIGN_CENTER, 0);
    auto* adventure_hint_font = assets().load_standard_font(8, app::StandardFontWeight::Regular);
    lv_obj_set_style_text_font(adventure_confirm_hint_,
                               adventure_hint_font ? adventure_hint_font : &lv_font_montserrat_10,
                               0);
    lv_obj_set_style_text_color(adventure_confirm_hint_, colors.text_disabled, 0);
    lv_obj_align(adventure_confirm_hint_, LV_ALIGN_CENTER, 0, 2);

    auto* adventure_footer = lv_label_create(adventure_panel);
    lv_label_set_text(adventure_footer, "Enter = continue   Esc = cancel");
    lv_obj_set_width(adventure_footer, LV_PCT(100));
    lv_obj_set_style_text_align(adventure_footer, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_font(adventure_footer,
                               adventure_hint_font ? adventure_hint_font : &lv_font_montserrat_10,
                               0);
    lv_obj_set_style_text_color(adventure_footer, colors.text_disabled, 0);
    lv_obj_align(adventure_footer, LV_ALIGN_BOTTOM_MID, 0, -5);

    image_viewer_overlay_ = lv_obj_create(panel);
    lv_obj_remove_style_all(image_viewer_overlay_);
    lv_obj_set_size(image_viewer_overlay_, LV_PCT(100), LV_PCT(100));
    lv_obj_align(image_viewer_overlay_, LV_ALIGN_TOP_LEFT, 0, 0);
    lv_obj_set_style_bg_color(image_viewer_overlay_, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(image_viewer_overlay_, LV_OPA_COVER, 0);
    lv_obj_clear_flag(image_viewer_overlay_, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(image_viewer_overlay_, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(image_viewer_overlay_, image_viewer_close_cb, LV_EVENT_CLICKED, this);
    lv_obj_add_flag(image_viewer_overlay_, LV_OBJ_FLAG_HIDDEN);

    image_viewer_buffer_.assign(320U * 140U * 4U, 0);
    image_viewer_canvas_ = lv_canvas_create(image_viewer_overlay_);
    lv_obj_set_size(image_viewer_canvas_, 320, 140);
    lv_obj_align(image_viewer_canvas_, LV_ALIGN_TOP_LEFT, 0, 0);
    lv_canvas_set_buffer(image_viewer_canvas_,
                         image_viewer_buffer_.data(),
                         320,
                         140,
                         LV_COLOR_FORMAT_ARGB8888);
    lv_canvas_fill_bg(image_viewer_canvas_, lv_color_black(), LV_OPA_COVER);
    lv_obj_add_flag(image_viewer_canvas_, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(image_viewer_canvas_, image_viewer_close_cb, LV_EVENT_CLICKED, this);

    image_viewer_caption_ = lv_label_create(image_viewer_overlay_);
    lv_label_set_text(image_viewer_caption_, "");
    lv_obj_set_width(image_viewer_caption_, LV_PCT(100));
    lv_label_set_long_mode(image_viewer_caption_, LV_LABEL_LONG_CLIP);
    lv_obj_set_style_text_align(image_viewer_caption_, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_bg_color(image_viewer_caption_, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(image_viewer_caption_, LV_OPA_60, 0);
    lv_obj_set_style_text_color(image_viewer_caption_, lv_color_white(), 0);
    auto* viewer_font = assets().load_standard_font(8, app::StandardFontWeight::Regular);
    lv_obj_set_style_text_font(image_viewer_caption_,
                               viewer_font ? viewer_font : &lv_font_montserrat_10,
                               0);
    lv_obj_set_style_pad_hor(image_viewer_caption_, 4, 0);
    lv_obj_set_style_pad_ver(image_viewer_caption_, 1, 0);
    lv_obj_align(image_viewer_caption_, LV_ALIGN_BOTTOM_MID, 0, 0);
}

void ChatScreen::load_chat_context() {
    const auto provider = app::effective_chat_provider(
        settings_.chat_provider,
        app::Settings::provider_from_setting(settings_.generation_provider));
    provider_name_ = std::string(app::chat_provider_label(provider));
    const auto& api_key = provider == app::ChatProvider::OpenAI
                              ? settings_.openai_api_key
                              : (provider == app::ChatProvider::Meta
                                     ? settings_.meta_api_key
                                     : (provider == app::ChatProvider::DeepSeek
                                            ? settings_.deepseek_api_key
                                            : settings_.gemini_api_key));
    chat_model_ = provider == app::ChatProvider::OpenAI
                      ? settings_.openai_chat_model
                      : (provider == app::ChatProvider::Meta
                             ? settings_.meta_chat_model
                             : (provider == app::ChatProvider::DeepSeek
                                    ? settings_.deepseek_chat_model
                                    : settings_.gemini_chat_model));
    has_api_key_ = !api_key.empty();
    has_gemini_key_ = !settings_.gemini_api_key.empty();
    voice_enabled_ = settings_.voice_mode_enabled;
    muted_->store(!voice_enabled_);
    refresh_adventure_image_config();
    adventure_confirmed_ = false;

    const auto chat_root = platform::chat::root_from_settings_path(paths_.settings_file());
    std::string store_error;
    (void) platform::chat::ensure_directories(chat_root, store_error);
    const auto personalities = platform::chat::load_personalities(chat_root, store_error);
    auto state = platform::chat::load_state(chat_root, store_error);

    const auto personality_it = std::find_if(personalities.begin(), personalities.end(),
                                             [&](const auto& personality) {
                                                 return personality.id == state.selected_personality_id;
                                             });
    const auto selected_personality = personality_it != personalities.end()
                                          ? personality_it
                                          : personalities.begin();
    if (selected_personality != personalities.end()) {
        personality_id_ = selected_personality->id;
        personality_name_ = selected_personality->name;
        personality_prompt_ = selected_personality->prompt;
    }
    else {
        personality_id_ = "neutral";
        personality_name_ = "Neutral";
        personality_prompt_ = "You are a concise and practical assistant.";
    }

    const auto* requested_preset = app::find_word_game_preset(requested_word_game_preset_id_);
    active_word_game_id_ = requested_preset ? std::string(requested_preset->id) : std::string();
    auto sessions = platform::chat::list_sessions(chat_root, store_error);
    const auto previous_session_id = state.selected_session_id;
    const auto previous_game_session_id = state.selected_game_session_id;
    session_id_.clear();
    session_title_ = "New Chat";
    messages_.clear();
    source_image_.clear();
    auto_start_word_game_ = false;

    if (requested_preset) {
        std::string chosen;
        for (const auto& summary : sessions) {
            if (summary.id == previous_game_session_id &&
                summary.preset_id == active_word_game_id_) {
                chosen = summary.id;
                break;
            }
        }
        if (chosen.empty() && previous_session_id != previous_game_session_id) {
            for (const auto& summary : sessions) {
                if (summary.id == previous_session_id &&
                    summary.preset_id == active_word_game_id_) {
                    chosen = summary.id;
                    break;
                }
            }
        }
        if (chosen.empty()) {
            for (const auto& summary : sessions) {
                if (summary.preset_id == active_word_game_id_) {
                    chosen = summary.id;
                    break;
                }
            }
        }
        if (chosen.empty()) {
            platform::chat::Session fresh;
            fresh.id = platform::chat::make_session_id();
            fresh.title = requested_preset->name;
            fresh.preset_id = active_word_game_id_;
            fresh.created_at = platform::chat::make_message_timestamp();
            fresh.updated_at = fresh.created_at;
            if (platform::chat::save_session(
                    chat_root,
                    fresh,
                    store_error,
                    platform::chat::history_limit_bytes(settings_.chat_history_limit_mb))) {
                chosen = fresh.id;
                session_id_ = chosen;
                session_title_ = fresh.title;
                auto_start_word_game_ = true;
            }
            else {
                status_text_ = store_error.empty() ? "Could not start word game"
                                                   : "Word game failed: " + store_error;
            }
        }
        else {
            session_id_ = chosen;
        }
        if (!session_id_.empty()) {
            const auto session = platform::chat::load_session(chat_root, session_id_, store_error);
            if (session) {
                session_title_ = session->title;
                messages_ = session->messages;
                source_image_ = session->source_image;
                if (messages_.empty()) {
                    auto_start_word_game_ = true;
                }
            }
            else {
                session_id_.clear();
            }
        }
    }
    else {
        std::string chosen;
        for (const auto& summary : sessions) {
            if (summary.id == previous_session_id && summary.preset_id.empty()) {
                chosen = summary.id;
                break;
            }
        }
        if (chosen.empty()) {
            for (const auto& summary : sessions) {
                if (summary.preset_id.empty()) {
                    chosen = summary.id;
                    break;
                }
            }
        }
        session_id_ = chosen;
        if (!session_id_.empty()) {
            const auto session = platform::chat::load_session(chat_root, session_id_, store_error);
            if (session) {
                session_title_ = session->title;
                messages_ = session->messages;
                source_image_ = session->source_image;
            }
            else {
                session_id_.clear();
            }
        }
    }

    bool state_changed = false;
    if (requested_preset) {
        if (!session_id_.empty() && state.selected_game_session_id != session_id_) {
            state.selected_game_session_id = session_id_;
            state_changed = true;
        }
        if (!session_id_.empty() && state.selected_session_id == session_id_) {
            state.selected_session_id.clear();
            state_changed = true;
        }
    }
    else if (state.selected_session_id != session_id_) {
        state.selected_session_id = session_id_;
        state_changed = true;
    }
    if (state_changed) {
        (void) platform::chat::save_state(chat_root, state, store_error);
    }
}

bool ChatScreen::switch_to_mode(bool game_mode, bool auto_start_new_game) {
    const bool current_game_mode = !active_word_game_id_.empty();
    if (current_game_mode == game_mode) {
        return true;
    }
    if (recording_) {
        std::string stop_error;
        app::stop_voice_recording(stop_error);
        recording_ = false;
        std::error_code remove_error;
        std::filesystem::remove(pending_audio_path_, remove_error);
    }
    worker_state_.reset();
    busy_ = false;
    transcribe_state_.reset();
    transcribing_ = false;
    image_state_.reset();
    cancel_speaking();
    close_history();
    close_image_viewer();
    hide_clear_confirm();
    hide_adventure_confirm();
    hide_new_game_picker();
    input_buffer_.clear();
    status_text_.clear();
    pending_message_.clear();
    pending_session_id_.clear();
    if (game_mode) {
        requested_word_game_preset_id_ =
            app::normalize_word_game_preset_id(settings_.word_game_preset);
    }
    else {
        requested_word_game_preset_id_.clear();
    }
    load_chat_context();
    const bool should_auto_start = auto_start_new_game && auto_start_word_game_;
    auto_start_word_game_ = false;
    const auto* mode_preset = active_word_game_preset();
    if (mode_preset && mode_preset->requires_start_image && source_image_.empty()) {
        if (allow_auto_capture_ && request_capture_callback_) {
            request_capture_after_load_ = true;
        }
    }
    else if (mode_preset && mode_preset->setup_message != nullptr) {
        ensure_adventure_setup_message();
    }
    view_model().set_header_status(active_word_game_preset() ? "GAME BOT" : "CHAT");
    focus_control_ = FocusControl::Input;
    refresh_header();
    refresh_messages();
    refresh_input();
    refresh_buttons();
    refresh_focus();
    if (should_auto_start) {
        start_word_game_starter();
    }
    return true;
}

void ChatScreen::toggle_mode() {
    if (active_word_game_id_.empty()) {
        view_model().show_word_game_page();
    }
    else {
        view_model().show_chat_page();
    }
}

const app::WordGamePreset* ChatScreen::active_word_game_preset() const {
    return app::find_word_game_preset(active_word_game_id_);
}

std::string ChatScreen::current_system_prompt() const {
    if (const auto* preset = active_word_game_preset()) {
        return preset->system_prompt;
    }
    return personality_prompt_;
}

void ChatScreen::refresh_adventure_image_config() {
    const auto config = app::adventure_image_config(settings_);
    image_provider_name_ = config.provider_name;
    image_model_ = config.model;
    image_cost_note_ = app::adventure_image_cost_note(config.provider);
}

void ChatScreen::ensure_adventure_setup_message() {
    const auto* preset = active_word_game_preset();
    if (!preset || preset->setup_message == nullptr || !messages_.empty() || session_id_.empty()) {
        return;
    }
    if (preset->requires_start_image && source_image_.empty()) {
        return;
    }
    platform::chat::Message setup;
    setup.role = "assistant";
    setup.content = preset->setup_message;
    setup.created_at = platform::chat::make_message_timestamp();
    messages_.push_back(setup);

    const auto chat_root = platform::chat::root_from_settings_path(paths_.settings_file());
    std::string store_error;
    auto session = platform::chat::load_session(chat_root, session_id_, store_error);
    if (!session) {
        platform::chat::Session fresh;
        fresh.id = session_id_;
        fresh.title = preset->name;
        fresh.preset_id = preset->id;
        fresh.created_at = setup.created_at;
        fresh.updated_at = setup.created_at;
        session = std::move(fresh);
    }
    session->messages = messages_;
    session->updated_at = setup.created_at;
    (void) platform::chat::save_session(
        chat_root,
        *session,
        store_error,
        platform::chat::history_limit_bytes(settings_.chat_history_limit_mb));
}

void ChatScreen::create_photo_adventure_session(const std::string& source_ref) {
    const auto* preset = active_word_game_preset();
    if (!preset) {
        return;
    }
    const auto chat_root = platform::chat::root_from_settings_path(paths_.settings_file());
    std::string store_error;
    (void) platform::chat::ensure_directories(chat_root, store_error);
    platform::chat::Session fresh;
    fresh.id = platform::chat::make_session_id();
    fresh.title = preset->name;
    fresh.preset_id = preset->id;
    fresh.created_at = platform::chat::make_message_timestamp();
    fresh.updated_at = fresh.created_at;
    fresh.source_image = source_ref;
    if (!platform::chat::save_session(
            chat_root,
            fresh,
            store_error,
            platform::chat::history_limit_bytes(settings_.chat_history_limit_mb))) {
        const std::string preset_name = preset->name ? preset->name : "adventure";
        set_status(store_error.empty() ? "Could not start " + preset_name
                                       : preset_name + " failed: " + store_error);
        return;
    }
    session_id_ = fresh.id;
    session_title_ = fresh.title;
    source_image_ = source_ref;
    messages_.clear();
    save_selected_session_state(session_id_);
    ensure_adventure_setup_message();
}

void ChatScreen::request_adventure_capture() {
    if (!request_capture_callback_) {
        set_status("Camera capture is unavailable");
        return;
    }
    request_capture_after_load_ = false;
    request_capture_callback_();
}

void ChatScreen::show_adventure_confirm() {
    if (!adventure_confirm_overlay_) {
        return;
    }
    if (adventure_confirm_hint_) {
        std::string hint = std::string("1 paid image per turn via ") +
                           image_provider_name_ + " " + image_model_ + ".";
        if (const auto* preset = active_word_game_preset();
            preset && preset->requires_start_image) {
            const std::string source_noun =
                preset->source_image_noun && preset->source_image_noun[0] != '\0'
                    ? preset->source_image_noun
                    : "photo";
            hint += " Uses your starting " + source_noun + " as reference.";
        }
        hint += " Provider charges may apply.";
        lv_label_set_text(adventure_confirm_hint_, hint.c_str());
    }
    hide_clear_confirm();
    adventure_confirm_open_ = true;
    lv_obj_move_foreground(adventure_confirm_overlay_);
    lv_obj_remove_flag(adventure_confirm_overlay_, LV_OBJ_FLAG_HIDDEN);
}

void ChatScreen::hide_adventure_confirm() {
    adventure_confirm_open_ = false;
    if (adventure_confirm_overlay_ && lv_obj_is_valid(adventure_confirm_overlay_)) {
        lv_obj_add_flag(adventure_confirm_overlay_, LV_OBJ_FLAG_HIDDEN);
    }
}

void ChatScreen::start_adventure_image(const std::string& prompt, int message_index) {
    const auto* preset = active_word_game_preset();
    if (!preset || !preset->image_per_turn || session_id_.empty()) {
        return;
    }
    auto state = std::make_shared<ImageState>();
    const auto session_id = session_id_;
    state->session_id = session_id;
    image_state_ = state;

    const app::Settings settings_copy = settings_;
    const app::Paths paths_copy(paths_.root());
    const auto chat_root = platform::chat::root_from_settings_path(paths_copy.settings_file());
    const auto preset_id = std::string(preset->id);
    const auto preset_label = std::string(preset->name);
    const auto source_ref = source_image_;
    const bool requires_source = preset->requires_start_image;
    const std::string source_noun =
        preset->source_image_noun && preset->source_image_noun[0] != '\0'
            ? preset->source_image_noun
            : "photo";
    std::thread([state,
                 settings_copy,
                 paths_copy,
                 chat_root,
                 session_id,
                 preset_id,
                 preset_label,
                 source_ref,
                 source_noun,
                 requires_source,
                 prompt,
                 message_index]() {
        app::AdventureImageResult result;
        if (requires_source) {
            const auto source_path = app::resolve_adventure_source_path(paths_copy, source_ref);
            if (!source_path) {
                result.message = "Starting " + source_noun + " is missing.";
            }
            else {
                result = app::generate_adventure_image(settings_copy,
                                                       paths_copy,
                                                       prompt,
                                                       session_id,
                                                       preset_id,
                                                       preset_label,
                                                       source_path);
            }
        }
        else {
            result = app::generate_adventure_image(settings_copy,
                                                   paths_copy,
                                                   prompt,
                                                   session_id,
                                                   preset_id,
                                                   preset_label);
        }
        std::string store_error;
        auto session = platform::chat::load_session(chat_root, session_id, store_error);
        if (session && message_index >= 0 &&
            static_cast<std::size_t>(message_index) < session->messages.size()) {
            auto& message = session->messages[static_cast<std::size_t>(message_index)];
            if (result.ok) {
                message.image_file = result.filename;
                message.image_error.clear();
            }
            else {
                message.image_error = result.message.empty()
                                          ? std::string("Image generation failed.")
                                          : result.message;
            }
            session->updated_at = platform::chat::make_message_timestamp();
            (void) platform::chat::save_session(
                chat_root,
                *session,
                store_error,
                platform::chat::history_limit_bytes(settings_copy.chat_history_limit_mb));
        }
        std::lock_guard<std::mutex> lock(state->mutex);
        state->done = true;
        state->ok = result.ok;
        state->message = result.message;
        state->session_id = session_id;
    }).detach();
}

void ChatScreen::update_selected_chat_image_from_scroll() {
    if (chat_image_cards_.empty() || !messages_panel_ || !lv_obj_is_valid(messages_panel_)) {
        selected_chat_image_index_ = -1;
        return;
    }
    lv_area_t panel_area{};
    lv_obj_get_coords(messages_panel_, &panel_area);
    const int center_y = (panel_area.y1 + panel_area.y2) / 2;
    int best_index = -1;
    int best_distance = 100000000;
    for (const auto& entry : chat_image_cards_) {
        if (!entry.card || !lv_obj_is_valid(entry.card)) {
            continue;
        }
        lv_area_t card_area{};
        lv_obj_get_coords(entry.card, &card_area);
        const int card_center = (card_area.y1 + card_area.y2) / 2;
        const int distance = card_center >= center_y ? card_center - center_y
                                                     : center_y - card_center;
        if (distance < best_distance) {
            best_distance = distance;
            best_index = static_cast<int>(entry.message_index);
        }
    }
    selected_chat_image_index_ = best_index;
}

void ChatScreen::refresh_chat_image_selection() {
    const auto colors = view::palette(view_model().is_dark_mode());
    for (const auto& entry : chat_image_cards_) {
        if (!entry.card || !lv_obj_is_valid(entry.card)) {
            continue;
        }
        const bool selected =
            selected_chat_image_index_ >= 0 &&
            static_cast<std::size_t>(selected_chat_image_index_) == entry.message_index;
        lv_obj_set_style_border_color(entry.card, colors.primary, 0);
        lv_obj_set_style_border_opa(entry.card, selected ? LV_OPA_COVER : LV_OPA_0, 0);
    }
}

void ChatScreen::open_image_viewer(int message_index) {
    viewer_image_message_indices_.clear();
    for (std::size_t index = 0; index < messages_.size(); ++index) {
        const auto& message = messages_[index];
        if (message.role != "assistant" || message.image_file.empty()) {
            continue;
        }
        const auto path = paths_.adventures_dir() / message.image_file;
        std::error_code exists_error;
        if (std::filesystem::is_regular_file(path, exists_error) && !exists_error) {
            viewer_image_message_indices_.push_back(index);
        }
    }
    if (viewer_image_message_indices_.empty() || !image_viewer_overlay_) {
        return;
    }
    viewer_image_index_ = static_cast<int>(viewer_image_message_indices_.size()) - 1;
    for (std::size_t i = 0; i < viewer_image_message_indices_.size(); ++i) {
        if (message_index >= 0 &&
            static_cast<std::size_t>(message_index) == viewer_image_message_indices_[i]) {
            viewer_image_index_ = static_cast<int>(i);
            break;
        }
    }
    show_viewer_image();
    image_viewer_open_ = true;
    lv_obj_move_foreground(image_viewer_overlay_);
    lv_obj_remove_flag(image_viewer_overlay_, LV_OBJ_FLAG_HIDDEN);
}

void ChatScreen::close_image_viewer() {
    image_viewer_open_ = false;
    if (image_viewer_overlay_ && lv_obj_is_valid(image_viewer_overlay_)) {
        lv_obj_add_flag(image_viewer_overlay_, LV_OBJ_FLAG_HIDDEN);
    }
}

void ChatScreen::show_viewer_image() {
    if (viewer_image_message_indices_.empty()) {
        close_image_viewer();
        return;
    }
    const int count = static_cast<int>(viewer_image_message_indices_.size());
    viewer_image_index_ %= count;
    if (viewer_image_index_ < 0) {
        viewer_image_index_ += count;
    }
    const auto message_index = viewer_image_message_indices_[static_cast<std::size_t>(viewer_image_index_)];
    const auto& message = messages_[message_index];
    const auto image_path = paths_.adventures_dir() / message.image_file;
    std::string render_error;
    if (app::render_letterboxed_preview(image_path, 320, 140, image_viewer_buffer_, render_error) &&
        image_viewer_canvas_) {
        lv_canvas_set_buffer(image_viewer_canvas_,
                             image_viewer_buffer_.data(),
                             320,
                             140,
                             LV_COLOR_FORMAT_ARGB8888);
        lv_obj_invalidate(image_viewer_canvas_);
    }
    if (image_viewer_caption_) {
        const std::string caption = std::to_string(viewer_image_index_ + 1) + "/" +
                                    std::to_string(count) +
                                    "  Fn+Z/C prev/next  Esc close";
        lv_label_set_text(image_viewer_caption_, caption.c_str());
    }
}

void ChatScreen::step_viewer_image(int delta) {
    if (viewer_image_message_indices_.empty()) {
        return;
    }
    viewer_image_index_ += delta;
    show_viewer_image();
}

void ChatScreen::refresh_header() {
    if (!header_label_) {
        return;
    }
    std::string text;
    if (recording_) {
        text = "Recording... Fn+P to stop";
    }
    else if (transcribing_) {
        text = "Transcribing...";
    }
    else if (busy_) {
        text = "Thinking...";
    }
    else if (image_state_) {
        text = "Generating image...";
    }
    else if (speaking_ && !muted_->load()) {
        text = "Speaking...";
    }
    else if (!has_api_key_ && !has_gemini_key_) {
        text = "Set API key in Settings";
    }
    else if (!has_api_key_) {
        text = "Set " + provider_name_ + " API key in Settings";
    }
    else if (!status_text_.empty()) {
        text = status_text_;
    }
    else if (const auto* preset = active_word_game_preset()) {
        text = std::string(preset->name) + " • " + chat_model_;
    }
    else {
        text = personality_name_ + " • " + chat_model_;
    }
    lv_label_set_text(header_label_, text.c_str());
}

bool ChatScreen::reading_view_active() const {
    return settings_.chat_reading_view && active_word_game_id_.empty();
}

void ChatScreen::reset_reading_scroll() {
    reading_scroll_accum_ = 0.0;
    reading_end_paused_ = false;
    reading_end_pause_until_ = 0;
    if (reading_bubble_ && lv_obj_is_valid(reading_bubble_)) {
        lv_obj_scroll_to_y(reading_bubble_, 0, LV_ANIM_OFF);
    }
}

void ChatScreen::refresh_reading_layout() {
    if (!messages_panel_ || !reading_bubble_) {
        return;
    }
    const bool reading = reading_view_active();
    const auto set_hidden = [](lv_obj_t* obj, bool hidden) {
        if (!obj) {
            return;
        }
        if (hidden) {
            lv_obj_add_flag(obj, LV_OBJ_FLAG_HIDDEN);
        }
        else {
            lv_obj_remove_flag(obj, LV_OBJ_FLAG_HIDDEN);
        }
    };
    for (lv_obj_t* button : {back_button_,
                             mode_button_,
                             new_chat_button_,
                             clear_chat_button_,
                             history_button_,
                             voice_button_,
                             read_button_}) {
        set_hidden(button, reading);
    }
    set_hidden(reading_button_, reading || !active_word_game_id_.empty());
    set_hidden(header_label_, reading);
    set_hidden(messages_panel_, reading);
    set_hidden(reading_bubble_, !reading);
    if (reading) {
        const auto chat_palette = chat_color_palette(view_model().chat_color_theme());
        lv_obj_set_style_bg_color(reading_bubble_, lv_color_hex(chat_palette.assistant_bg), 0);
        lv_obj_set_style_border_color(reading_bubble_, lv_color_hex(chat_palette.assistant_border), 0);
        lv_obj_move_foreground(reading_bubble_);
    }
}

void ChatScreen::refresh_reading_view() {
    if (!reading_label_ || !reading_bubble_ || !lv_obj_is_valid(reading_label_)) {
        return;
    }
    std::string reply;
    if (busy_) {
        reply = "Thinking...";
    }
    else {
        for (auto it = messages_.rbegin(); it != messages_.rend(); ++it) {
            if (it->role == "assistant") {
                reply = it->content;
                break;
            }
        }
        if (reply.empty()) {
            reply = "No reply yet.";
        }
    }
    const auto chat_palette = chat_color_palette(view_model().chat_color_theme());
    lv_obj_set_style_text_color(reading_label_, lv_color_hex(chat_palette.text), 0);
    lv_label_set_text(reading_label_, reply.c_str());
    lv_obj_update_layout(reading_bubble_);
}

void ChatScreen::refresh_messages() {
    if (!messages_panel_ || !lv_obj_is_valid(messages_panel_)) {
        return;
    }
    refresh_reading_layout();
    if (reading_view_active()) {
        reset_reading_scroll();
        refresh_reading_view();
        return;
    }
    lv_obj_clean(messages_panel_);
    const auto colors = view::palette(view_model().is_dark_mode());
    if (messages_.empty()) {
        auto* empty = lv_label_create(messages_panel_);
        if (const auto* preset = active_word_game_preset()) {
            std::string hint = std::string("Game Bot: ") + preset->name;
            if (preset->requires_start_image && source_image_.empty()) {
                const std::string source_noun =
                    preset->source_image_noun && preset->source_image_noun[0] != '\0'
                        ? preset->source_image_noun
                        : "photo";
                hint += "\nPress NEW to take a starting " + source_noun + ".";
            }
            else {
                hint += "\nPress NEW to start a new game, or type a move.";
            }
            lv_label_set_text(empty, hint.c_str());
        }
        else {
            lv_label_set_text(empty, "Start chatting on the device.\nType a message and press Enter.");
        }
        lv_obj_set_width(empty, LV_PCT(100));
        lv_label_set_long_mode(empty, LV_LABEL_LONG_WRAP);
        lv_obj_set_style_text_align(empty, LV_TEXT_ALIGN_CENTER, 0);
        auto* font = assets().load_standard_font(10, app::StandardFontWeight::Regular);
        lv_obj_set_style_text_font(empty, font ? font : &lv_font_montserrat_10, 0);
        lv_obj_set_style_text_color(empty, colors.text_disabled, 0);
        return;
    }

    const auto start = messages_.size() > kDisplayMessageLimit
                           ? messages_.size() - kDisplayMessageLimit
                           : 0;
    const auto chat_palette = chat_color_palette(view_model().chat_color_theme());
    const int chat_font_index = view_model().chat_font_size();
    const uint32_t chat_font_size =
        chat_font_index >= 2 ? 14U : (chat_font_index == 1 ? 12U : 10U);
    auto* body_font = assets().load_standard_font(chat_font_size, app::StandardFontWeight::Regular);
    const lv_font_t* body_font_fallback =
        chat_font_index >= 2 ? &lv_font_montserrat_14
                             : (chat_font_index == 1 ? &lv_font_montserrat_12
                                                     : &lv_font_montserrat_10);
    auto* error_font = assets().load_standard_font(8, app::StandardFontWeight::Regular);
    chat_image_cards_.clear();
    selected_chat_image_index_ = -1;
    message_image_buffers_.clear();
    message_image_buffers_.reserve(messages_.size());
    std::size_t image_count = 0;
    for (std::size_t index = start; index < messages_.size(); ++index) {
        const auto& message = messages_[index];
        if (message.role == "assistant" &&
            (!message.image_file.empty() || !message.image_error.empty())) {
            ++image_count;
        }
    }
    std::size_t images_to_skip =
        image_count > kMaxRenderedChatImages ? image_count - kMaxRenderedChatImages : 0;
    lv_obj_t* newest_assistant_card = nullptr;
    for (std::size_t index = start; index < messages_.size(); ++index) {
        const auto& message = messages_[index];
        const bool assistant = message.role == "assistant";
        auto* card = lv_obj_create(messages_panel_);
        lv_obj_remove_style_all(card);
        lv_obj_set_width(card, LV_PCT(100));
        lv_obj_set_height(card, LV_SIZE_CONTENT);
        lv_obj_clear_flag(card, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_style_radius(card, 5, 0);
        lv_obj_set_style_bg_color(card,
                                  lv_color_hex(assistant ? chat_palette.assistant_bg
                                                         : chat_palette.user_bg),
                                  0);
        lv_obj_set_style_bg_opa(card, LV_OPA_COVER, 0);
        lv_obj_set_style_border_width(card, 1, 0);
        lv_obj_set_style_border_color(card,
                                      lv_color_hex(assistant ? chat_palette.assistant_border
                                                             : chat_palette.user_border),
                                      0);
        lv_obj_set_style_pad_all(card, 4, 0);
        if (assistant) {
            newest_assistant_card = card;
        }

        auto* label = lv_label_create(card);
        lv_obj_set_width(label, LV_PCT(100));
        lv_label_set_long_mode(label, LV_LABEL_LONG_WRAP);
        lv_obj_set_style_text_font(label, body_font ? body_font : body_font_fallback, 0);
        lv_obj_set_style_text_color(label, lv_color_hex(chat_palette.text), 0);
        const std::string text = std::string(assistant ? "Bot: " : "You: ") + message.content;
        lv_label_set_text(label, text.c_str());

        if (assistant && (!message.image_file.empty() || !message.image_error.empty())) {
            if (images_to_skip > 0) {
                --images_to_skip;
                continue;
            }
            if (!message.image_file.empty()) {
                const auto image_path = paths_.adventures_dir() / message.image_file;
                std::error_code exists_error;
                if (std::filesystem::is_regular_file(image_path, exists_error) && !exists_error) {
                    message_image_buffers_.emplace_back();
                    std::string image_error;
                    if (app::render_letterboxed_preview(image_path,
                                                        kChatImageWidth,
                                                        kChatImageHeight,
                                                        message_image_buffers_.back(),
                                                        image_error)) {
                        auto* image_card = lv_obj_create(messages_panel_);
                        lv_obj_remove_style_all(image_card);
                        lv_obj_set_size(image_card, LV_PCT(100), LV_SIZE_CONTENT);
                        lv_obj_clear_flag(image_card, LV_OBJ_FLAG_SCROLLABLE);
                        lv_obj_add_flag(image_card, LV_OBJ_FLAG_CLICKABLE);
                        lv_obj_set_style_radius(image_card, 5, 0);
                        lv_obj_set_style_bg_color(image_card, lv_color_black(), 0);
                        lv_obj_set_style_bg_opa(image_card, LV_OPA_COVER, 0);
                        lv_obj_set_style_pad_all(image_card, 2, 0);
                        lv_obj_set_style_border_width(image_card, 2, 0);
                        lv_obj_set_style_border_color(image_card, colors.primary, 0);
                        lv_obj_set_style_border_opa(image_card, LV_OPA_0, 0);
                        lv_obj_add_event_cb(image_card, chat_image_card_cb, LV_EVENT_CLICKED, this);
                        lv_obj_set_user_data(
                            image_card,
                            reinterpret_cast<void*>(static_cast<std::uintptr_t>(index + 1)));
                        auto* canvas = lv_canvas_create(image_card);
                        lv_obj_set_size(canvas, kChatImageWidth, kChatImageHeight);
                        lv_canvas_set_buffer(canvas,
                                             message_image_buffers_.back().data(),
                                             kChatImageWidth,
                                             kChatImageHeight,
                                             LV_COLOR_FORMAT_ARGB8888);
                        lv_obj_center(canvas);
                        auto* view_badge = lv_label_create(image_card);
                        lv_label_set_text(view_badge, "VIEW");
                        lv_obj_set_style_bg_color(view_badge, lv_color_black(), 0);
                        lv_obj_set_style_bg_opa(view_badge, LV_OPA_60, 0);
                        lv_obj_set_style_text_color(view_badge, lv_color_white(), 0);
                        lv_obj_set_style_text_font(view_badge,
                                                   error_font ? error_font : &lv_font_montserrat_10,
                                                   0);
                        lv_obj_set_style_pad_hor(view_badge, 3, 0);
                        lv_obj_align(view_badge, LV_ALIGN_BOTTOM_RIGHT, -2, -2);
                        chat_image_cards_.push_back(
                            ChatImageCard{image_card, index, message.image_file});
                    }
                    else {
                        message_image_buffers_.pop_back();
                        auto* error_label = lv_label_create(messages_panel_);
                        lv_obj_set_width(error_label, LV_PCT(100));
                        lv_label_set_long_mode(error_label, LV_LABEL_LONG_DOT);
                        lv_obj_set_style_text_font(error_label,
                                                   error_font ? error_font : &lv_font_montserrat_10,
                                                   0);
                        lv_obj_set_style_text_color(error_label, colors.text_disabled, 0);
                        lv_label_set_text(error_label, "Illustration unavailable");
                    }
                }
            }
            if (!message.image_error.empty()) {
                auto* error_label = lv_label_create(messages_panel_);
                lv_obj_set_width(error_label, LV_PCT(100));
                lv_label_set_long_mode(error_label, LV_LABEL_LONG_WRAP);
                lv_obj_set_style_text_font(error_label,
                                           error_font ? error_font : &lv_font_montserrat_10,
                                           0);
                lv_obj_set_style_text_color(error_label, lv_color_hex(chat_palette.error_text), 0);
                const std::string error_text = "Image failed: " + message.image_error;
                lv_label_set_text(error_label, error_text.c_str());
            }
        }
    }
    lv_obj_update_layout(messages_panel_);
    if (view_model().is_read_mode()) {
        if (newest_assistant_card && lv_obj_is_valid(newest_assistant_card)) {
            const int32_t viewport_h = lv_obj_get_height(messages_panel_);
            const int32_t anchor_h = lv_obj_get_height(newest_assistant_card);
            const int32_t spacer_h = std::max<int32_t>(0, viewport_h - anchor_h);
            if (spacer_h > 0) {
                auto* spacer = lv_obj_create(messages_panel_);
                lv_obj_remove_style_all(spacer);
                lv_obj_set_size(spacer, 1, spacer_h);
                lv_obj_clear_flag(spacer, LV_OBJ_FLAG_SCROLLABLE);
                lv_obj_clear_flag(spacer, LV_OBJ_FLAG_CLICKABLE);
            }
            lv_obj_update_layout(messages_panel_);
            lv_obj_scroll_to_y(messages_panel_,
                               lv_obj_get_y(newest_assistant_card),
                               LV_ANIM_OFF);
        }
        else {
            lv_obj_scroll_to_y(messages_panel_, 0, LV_ANIM_OFF);
        }
    }
    else {
        lv_obj_scroll_to_y(messages_panel_, LV_COORD_MAX, LV_ANIM_OFF);
    }
    update_selected_chat_image_from_scroll();
    refresh_chat_image_selection();
}

void ChatScreen::refresh_input() {
    if (!input_textarea_) {
        return;
    }
    lv_textarea_set_text(input_textarea_, input_buffer_.c_str());
    lv_textarea_set_cursor_pos(input_textarea_, LV_TEXTAREA_CURSOR_LAST);
    const bool focused = focus_control_ == FocusControl::Input;
    lv_obj_set_style_border_width(input_textarea_, focused ? 2 : 1, 0);
    const auto colors = view::palette(view_model().is_dark_mode());
    lv_obj_set_style_border_color(input_textarea_,
                                  focused ? colors.primary : colors.border,
                                  0);
}

void ChatScreen::refresh_buttons() {
    const auto colors = view::palette(view_model().is_dark_mode());
    if (send_label_) {
        lv_label_set_text(send_label_, busy_ ? "..." : "Send");
    }
    const bool locked = conversation_actions_locked();
    const auto style_button = [&](lv_obj_t* button,
                                  bool focused,
                                  bool enabled,
                                  std::optional<lv_color_t> icon_color = std::nullopt) {
        if (!button) {
            return;
        }
        lv_obj_set_style_border_width(button, focused ? 2 : 1, 0);
        lv_obj_set_style_border_color(button, focused ? colors.primary : colors.border, 0);
        const auto child_count = lv_obj_get_child_count(button);
        for (uint32_t child_index = 0; child_index < child_count; ++child_index) {
            auto* label = lv_obj_get_child(button, child_index);
            if (label) {
                lv_obj_set_style_text_color(
                    label,
                    icon_color.has_value()
                        ? *icon_color
                        : (enabled ? colors.text : colors.text_disabled),
                    0);
            }
        }
    };
    if (mode_caption_label_) {
        lv_label_set_text(mode_caption_label_, active_word_game_id_.empty() ? "GAME" : "CHAT");
    }
    style_button(back_button_, focus_control_ == FocusControl::Image, true);
    style_button(mode_button_, focus_control_ == FocusControl::ModeToggle, !locked);
    style_button(new_chat_button_, focus_control_ == FocusControl::NewChat, !locked);
    style_button(clear_chat_button_, focus_control_ == FocusControl::ClearChat, !locked);
    style_button(history_button_, focus_control_ == FocusControl::History, !locked);
    const bool voice_available = has_gemini_key_;
    const bool voice_on = voice_enabled_ && voice_available;
    if (voice_label_) {
        lv_label_set_text(voice_label_, voice_on ? view::ICON_MICROPHONE
                                                : view::ICON_MICROPHONE_SLASH);
    }
    style_button(voice_button_,
                 focus_control_ == FocusControl::VoiceToggle,
                 voice_available,
                 voice_on ? colors.primary : colors.text_disabled);
    style_button(read_button_,
                 focus_control_ == FocusControl::ReadToggle,
                 true,
                 view_model().is_read_mode() ? colors.primary : colors.text);
    if (reading_button_) {
        const bool available = active_word_game_id_.empty();
        if (available && !reading_view_active()) {
            lv_obj_remove_flag(reading_button_, LV_OBJ_FLAG_HIDDEN);
        }
        else {
            lv_obj_add_flag(reading_button_, LV_OBJ_FLAG_HIDDEN);
        }
        style_button(reading_button_,
                     focus_control_ == FocusControl::ReadingView,
                     available,
                     reading_view_active() ? colors.primary : colors.text);
    }
}

bool ChatScreen::conversation_actions_locked() const {
    return busy_ || recording_ || transcribing_ || image_state_ != nullptr;
}

bool ChatScreen::voice_ready() const {
    return voice_enabled_ && has_gemini_key_;
}

void ChatScreen::refresh_focus() {
    refresh_input();
    refresh_buttons();
}

void ChatScreen::set_status(std::string status) {
    status_text_ = std::move(status);
    refresh_header();
}

bool ChatScreen::is_printable_key(uint32_t key) {
    return key >= 32 && key <= 126;
}

bool ChatScreen::handle_key(uint32_t key, bool long_pressed) {
    if (key == platform::kKeyPrintScreen) {
        return false;
    }
    if (long_pressed) {
        return false;
    }

    if (new_game_picker_open_) {
        if (key == LV_KEY_ESC) {
            hide_new_game_picker();
            return true;
        }
        if (key == LV_KEY_UP) {
            select_new_game_index(-1);
            return true;
        }
        if (key == LV_KEY_DOWN) {
            select_new_game_index(1);
            return true;
        }
        if (key == platform::kKeyPageUp) {
            select_new_game_index(-4);
            return true;
        }
        if (key == platform::kKeyPageDown) {
            select_new_game_index(4);
            return true;
        }
        if (key == LV_KEY_ENTER || key == '\r' || key == '\n' || key == ' ') {
            start_selected_new_game();
            return true;
        }
        return true;
    }

    if (image_viewer_open_) {
        if (key == LV_KEY_ESC || key == LV_KEY_ENTER || key == '\r' || key == '\n' || key == ' ') {
            close_image_viewer();
            return true;
        }
        if (key == LV_KEY_LEFT || key == LV_KEY_UP || key == platform::kKeyPageUp) {
            step_viewer_image(-1);
            return true;
        }
        if (key == LV_KEY_RIGHT || key == LV_KEY_DOWN || key == platform::kKeyPageDown) {
            step_viewer_image(1);
            return true;
        }
        return true;
    }

    if (key == platform::kKeyCopy) {
        std::string reply;
        for (auto it = messages_.rbegin(); it != messages_.rend(); ++it) {
            if (it->role == "assistant" && !it->content.empty()) {
                reply = trim(it->content);
                break;
            }
        }
        if (reply.empty()) {
            set_status("No reply to copy");
        }
        else {
            app::set_clipboard_text(reply);
            set_status("Last reply copied");
        }
        return true;
    }
    if (key == platform::kKeyPaste) {
        if (history_open_ || clear_confirm_open_) {
            return true;
        }
        const auto& clip = app::clipboard_text();
        if (clip.empty()) {
            set_status("Clipboard is empty");
            return true;
        }
        if (input_buffer_.size() < kMaxInputLength) {
            if (!input_buffer_.empty() && input_buffer_.back() != ' ') {
                input_buffer_.push_back(' ');
            }
            if (input_buffer_.size() < kMaxInputLength) {
                const auto remaining = kMaxInputLength - input_buffer_.size();
                input_buffer_.append(clip, 0, std::min(remaining, clip.size()));
            }
        }
        focus_control_ = FocusControl::Input;
        status_text_.clear();
        refresh_input();
        refresh_buttons();
        refresh_header();
        return true;
    }

    if (history_open_) {
        if (key == LV_KEY_ESC) {
            close_history();
            return true;
        }
        if (key == LV_KEY_UP) {
            select_history_index(-1);
            return true;
        }
        if (key == LV_KEY_DOWN) {
            select_history_index(1);
            return true;
        }
        if (key == platform::kKeyPageUp) {
            select_history_index(-4);
            return true;
        }
        if (key == platform::kKeyPageDown) {
            select_history_index(4);
            return true;
        }
        if (key == LV_KEY_ENTER || key == '\r' || key == '\n' || key == ' ') {
            load_selected_history();
            return true;
        }
        return true;
    }

    if (adventure_confirm_open_) {
        if (key == LV_KEY_ESC || key == 'n' || key == 'N') {
            hide_adventure_confirm();
            return true;
        }
        if (key == LV_KEY_ENTER || key == '\r' || key == '\n' || key == 'y' || key == 'Y') {
            hide_adventure_confirm();
            adventure_confirmed_ = true;
            begin_send();
            return true;
        }
        return true;
    }

    if (clear_confirm_open_) {
        if (key == LV_KEY_ESC || key == 'n' || key == 'N') {
            hide_clear_confirm();
            return true;
        }
        if (key == LV_KEY_ENTER || key == '\r' || key == '\n' || key == 'y' || key == 'Y') {
            hide_clear_confirm();
            clear_chat();
            return true;
        }
        return true;
    }

    if (reading_view_active()) {
        const auto manual_scroll = [&](int32_t step) {
            if (reading_bubble_ && lv_obj_is_valid(reading_bubble_)) {
                lv_obj_scroll_by_bounded(reading_bubble_, 0, step, LV_ANIM_OFF);
            }
            reading_scroll_accum_ = 0.0;
            reading_end_paused_ = false;
            reading_end_pause_until_ = 0;
        };
        if (key == LV_KEY_ESC) {
            toggle_reading_view();
            return true;
        }
        if (key == platform::kKeyPageUp) {
            manual_scroll(64);
            return true;
        }
        if (key == platform::kKeyPageDown) {
            manual_scroll(-64);
            return true;
        }
        if (key == LV_KEY_UP) {
            manual_scroll(28);
            return true;
        }
        if (key == LV_KEY_DOWN) {
            manual_scroll(-28);
            return true;
        }
        if (key == LV_KEY_HOME) {
            if (reading_bubble_ && lv_obj_is_valid(reading_bubble_)) {
                lv_obj_scroll_to_y(reading_bubble_, 0, LV_ANIM_OFF);
            }
            reading_scroll_accum_ = 0.0;
            reading_end_paused_ = false;
            reading_end_pause_until_ = 0;
            return true;
        }
        if (key == LV_KEY_END) {
            if (reading_bubble_ && lv_obj_is_valid(reading_bubble_)) {
                lv_obj_scroll_to_y(reading_bubble_, LV_COORD_MAX, LV_ANIM_OFF);
            }
            reading_scroll_accum_ = 0.0;
            reading_end_paused_ = false;
            reading_end_pause_until_ = 0;
            return true;
        }
        focus_control_ = FocusControl::Input;
    }

    if (!reading_view_active() && key == LV_KEY_ESC) {
        if (recording_) {
            std::string stop_error;
            app::stop_voice_recording(stop_error);
            recording_ = false;
            refresh_buttons();
            refresh_header();
        }
        cancel_speaking();
        view_model().show_apple_page();
        return true;
    }

    if (key == platform::kKeyMic) {
        if (recording_) {
            stop_recording_and_transcribe();
        }
        else {
            begin_recording();
        }
        return true;
    }

    if (messages_panel_) {
        if (key == platform::kKeyPageUp || key == platform::kKeyPageDown) {
            const int32_t step = 64;
            lv_obj_scroll_by_bounded(messages_panel_,
                                     0,
                                     key == platform::kKeyPageUp ? step : -step,
                                     LV_ANIM_OFF);
            update_selected_chat_image_from_scroll();
            refresh_chat_image_selection();
            return true;
        }
        if (key == LV_KEY_HOME || key == LV_KEY_END) {
            lv_obj_scroll_to_y(messages_panel_,
                               key == LV_KEY_HOME ? 0 : LV_COORD_MAX,
                               LV_ANIM_OFF);
            update_selected_chat_image_from_scroll();
            refresh_chat_image_selection();
            return true;
        }
    }

    if (!reading_view_active() && focus_control_ != FocusControl::Input) {
        if (key == LV_KEY_ENTER || key == '\r' || key == '\n' || key == ' ') {
            activate_focused_control();
            return true;
        }
        if (key == '\t' ||
            key == LV_KEY_LEFT ||
            key == LV_KEY_RIGHT) {
            static constexpr std::array<FocusControl, 8> kControls = {
                FocusControl::Image,
                FocusControl::ModeToggle,
                FocusControl::NewChat,
                FocusControl::History,
                FocusControl::ClearChat,
                FocusControl::VoiceToggle,
                FocusControl::ReadToggle,
                FocusControl::ReadingView,
            };
            const auto current = std::find(kControls.begin(), kControls.end(), focus_control_);
            std::size_t index = current == kControls.end()
                                    ? 0
                                    : static_cast<std::size_t>(std::distance(kControls.begin(), current));
            if (key == '\t' || key == LV_KEY_RIGHT) {
                index = (index + 1) % kControls.size();
            }
            else {
                index = (index + kControls.size() - 1) % kControls.size();
            }
            focus_control_ = kControls[index];
            refresh_focus();
            return true;
        }
        if (key == LV_KEY_UP || key == LV_KEY_DOWN) {
            focus_control_ = FocusControl::Input;
            refresh_focus();
            return true;
        }
        if (is_printable_key(key)) {
            focus_control_ = FocusControl::Input;
            refresh_focus();
            return handle_key(key, false);
        }
        return true;
    }

    if (!reading_view_active() && key == '\t') {
        focus_control_ = FocusControl::Image;
        refresh_focus();
        return true;
    }

    if (!reading_view_active() && key == LV_KEY_LEFT) {
        focus_control_ = FocusControl::ReadToggle;
        refresh_focus();
        return true;
    }
    if (!reading_view_active() && key == LV_KEY_RIGHT) {
        focus_control_ = FocusControl::Image;
        refresh_focus();
        return true;
    }

    if (!reading_view_active() && (key == LV_KEY_UP || key == LV_KEY_DOWN)) {
        if (messages_panel_) {
            lv_obj_scroll_by_bounded(messages_panel_,
                                     0,
                                     key == LV_KEY_UP ? 28 : -28,
                                     LV_ANIM_OFF);
            update_selected_chat_image_from_scroll();
            refresh_chat_image_selection();
        }
        return true;
    }

    if (recording_) {
        if (key == LV_KEY_ENTER || key == '\r' || key == '\n') {
            stop_recording_and_transcribe();
            return true;
        }
        return true;
    }

    if (busy_ || transcribing_ || image_state_) {
        return true;
    }

    if (key == LV_KEY_ENTER || key == '\r' || key == '\n') {
        if (trim(input_buffer_).empty() && selected_chat_image_index_ >= 0 &&
            !chat_image_cards_.empty()) {
            open_image_viewer(selected_chat_image_index_);
            return true;
        }
        begin_send();
        return true;
    }

    if (key == LV_KEY_BACKSPACE || key == LV_KEY_DEL || key == 8u) {
        if (!input_buffer_.empty()) {
            input_buffer_.pop_back();
            refresh_input();
        }
        return true;
    }

    if (is_printable_key(key)) {
        if (input_buffer_.size() < kMaxInputLength) {
            input_buffer_.push_back(static_cast<char>(key));
            refresh_input();
        }
        return true;
    }

    return false;
}

void ChatScreen::activate_focused_control() {
    switch (focus_control_) {
        case FocusControl::Image:
            cancel_speaking();
            view_model().show_apple_page();
            break;
        case FocusControl::ModeToggle:
            toggle_mode();
            break;
        case FocusControl::NewChat:
            new_chat();
            break;
        case FocusControl::ClearChat:
            show_clear_confirm();
            break;
        case FocusControl::History:
            open_history();
            break;
        case FocusControl::VoiceToggle:
            toggle_voice_mode();
            break;
        case FocusControl::ReadToggle:
            toggle_read_mode();
            break;
        case FocusControl::ReadingView:
            toggle_reading_view();
            break;
        case FocusControl::Input:
            break;
    }
}

void ChatScreen::toggle_reading_view() {
    if (!active_word_game_id_.empty()) {
        return;
    }
    settings_.chat_reading_view = !settings_.chat_reading_view;
    focus_control_ = FocusControl::Input;
    status_text_.clear();
    std::string save_error;
    if (!settings_.save(paths_.settings_file(), save_error)) {
        status_text_ = "Could not save reading view setting";
    }
    refresh_reading_layout();
    refresh_messages();
    refresh_input();
    refresh_buttons();
    refresh_header();
}

void ChatScreen::reading_view_button_cb(lv_event_t* event) {
    auto* screen = static_cast<ChatScreen*>(lv_event_get_user_data(event));
    if (screen) {
        screen->toggle_reading_view();
    }
}

void ChatScreen::reading_timer_cb(lv_timer_t* timer) {
    auto* screen = static_cast<ChatScreen*>(lv_timer_get_user_data(timer));
    if (!screen || !screen->reading_view_active() || !screen->reading_bubble_ ||
        !lv_obj_is_valid(screen->reading_bubble_)) {
        return;
    }
    const std::string& mode = screen->settings_.chat_reading_scroll_mode;
    if (mode == "manual") {
        return;
    }
    const int32_t remaining = lv_obj_get_scroll_bottom(screen->reading_bubble_);
    if (remaining <= 0) {
        if (mode == "restart") {
            const std::uint32_t now = lv_tick_get();
            if (!screen->reading_end_paused_) {
                screen->reading_end_paused_ = true;
                screen->reading_end_pause_until_ = now + 2600u;
            }
            else if (static_cast<std::int32_t>(now - screen->reading_end_pause_until_) >= 0) {
                screen->reading_end_paused_ = false;
                if (lv_obj_get_scroll_y(screen->reading_bubble_) > 0) {
                    lv_obj_scroll_to_y(screen->reading_bubble_, 0, LV_ANIM_OFF);
                    screen->reading_scroll_accum_ = 0.0;
                }
            }
        }
        return;
    }
    screen->reading_end_paused_ = false;
    double speed = 10.0;
    const std::string& speed_id = screen->settings_.chat_reading_scroll_speed;
    if (speed_id == "slow") {
        speed = 5.0;
    }
    else if (speed_id == "fast") {
        speed = 18.0;
    }
    screen->reading_scroll_accum_ += speed * 0.033;
    const int32_t step = static_cast<int32_t>(screen->reading_scroll_accum_);
    if (step <= 0) {
        return;
    }
    screen->reading_scroll_accum_ -= static_cast<double>(step);
    lv_obj_scroll_by_bounded(screen->reading_bubble_, 0, -step, LV_ANIM_OFF);
}

void ChatScreen::begin_recording() {
    if (recording_ || busy_ || transcribing_) {
        return;
    }
    if (!voice_enabled_) {
        set_status("Voice chat is off");
        return;
    }
    if (!has_gemini_key_) {
        set_status("Set Gemini API key in Settings");
        return;
    }
    cancel_speaking();
    pending_audio_path_ = (paths_.temp_dir() / "chat-voice-input.wav").string();
    std::string error;
    if (!app::start_voice_recording(pending_audio_path_, error)) {
        set_status(error.empty() ? "Recorder failed to start" : error);
        return;
    }
    recording_ = true;
    status_text_.clear();
    refresh_header();
    refresh_buttons();
}

void ChatScreen::stop_recording_and_transcribe() {
    if (!recording_) {
        return;
    }
    std::string stop_error;
    app::stop_voice_recording(stop_error);
    recording_ = false;
    if (!stop_error.empty()) {
        status_text_ = stop_error;
        refresh_header();
        refresh_buttons();
        return;
    }
    std::error_code filesystem_error;
    const auto size = std::filesystem::file_size(pending_audio_path_, filesystem_error);
    if (filesystem_error || size < 44) {
        status_text_ = "No speech recorded";
        refresh_header();
        refresh_buttons();
        return;
    }
    if (!voice_ready()) {
        status_text_ = voice_enabled_ ? "Set Gemini API key in Settings"
                                      : "Voice chat is off";
        refresh_header();
        refresh_buttons();
        return;
    }

    transcribing_ = true;
    status_text_.clear();
    refresh_header();
    refresh_buttons();

    auto state = std::make_shared<TranscribeState>();
    transcribe_state_ = state;
    const auto api_key = settings_.gemini_api_key;
    const auto path = pending_audio_path_;
    const auto temp_dir = paths_.temp_dir();
    std::thread([state, api_key, path, temp_dir]() {
        auto result = app::transcribe_voice_audio(api_key, path, temp_dir);
        std::lock_guard<std::mutex> lock(state->mutex);
        state->result = std::move(result);
        state->done = true;
    }).detach();
}

void ChatScreen::cancel_speaking() {
    if (speak_state_) {
        speak_state_->cancelled.store(true);
        speak_state_->cv.notify_all();
        speak_state_.reset();
    }
    speaking_ = false;
    app::stop_voice_playback();
}

void ChatScreen::start_speaking(const std::string& reply) {
    cancel_speaking();
    if (view_model().is_read_mode() || !voice_ready() || muted_->load() || reply.empty()) {
        return;
    }
    auto chunks = app::split_voice_reply_chunks(reply);
    if (chunks.empty()) {
        return;
    }

    const auto voice = std::string(app::effective_voice_name(settings_.voice_name, personality_id_));
    auto state = std::make_shared<SpeakState>();
    speak_state_ = state;
    const auto api_key = settings_.gemini_api_key;
    const auto temp_dir = paths_.temp_dir();
    const auto muted = muted_;
    const auto generation = ++next_speak_generation;
    speaking_ = true;
    refresh_header();

    std::thread([state,
                 api_key,
                 chunks = std::move(chunks),
                 voice,
                 temp_dir,
                 muted,
                 generation]() {
        constexpr int kMaxRateLimitRetries = 3;
        for (std::size_t index = 0; index < chunks.size(); ++index) {
            if (state->cancelled.load() || muted->load()) {
                break;
            }
            if (index > 0) {
                std::unique_lock<std::mutex> lock(state->mutex);
                state->cv.wait(lock, [&]() {
                    return state->cancelled.load() || muted->load() ||
                           state->ready_paths.empty();
                });
                if (state->cancelled.load() || muted->load()) {
                    break;
                }
            }

            const auto output_path = temp_dir /
                ("chat-voice-reply-" + std::to_string(generation) + "-" +
                 std::to_string(index) + ".wav");
            app::VoiceSynthesisResult result;
            bool aborted = false;
            for (int attempt = 0; attempt <= kMaxRateLimitRetries; ++attempt) {
                if (state->cancelled.load() || muted->load()) {
                    aborted = true;
                    break;
                }
                result = app::synthesize_voice_speech(
                    api_key,
                    chunks[index],
                    voice,
                    output_path,
                    temp_dir,
                    index == 0 ? app::kTtsLeadingSilenceMs : 0);
                if (result.ok) {
                    break;
                }
                constexpr int kMaxAutomaticRetryDelayMs = 120000;
                const bool long_rate_limit =
                    result.http_status == 429 &&
                    result.retry_delay_ms > kMaxAutomaticRetryDelayMs;
                if (result.http_status == 429 && attempt < kMaxRateLimitRetries &&
                    !long_rate_limit) {
                    const int fallback_delay_ms = (attempt + 1) * 8000;
                    const int delay_ms = result.retry_delay_ms > 0
                                             ? result.retry_delay_ms
                                             : fallback_delay_ms;
                    const auto deadline = std::chrono::steady_clock::now() +
                                          std::chrono::milliseconds(delay_ms);
                    while (std::chrono::steady_clock::now() < deadline) {
                        if (state->cancelled.load() || muted->load()) {
                            aborted = true;
                            break;
                        }
                        std::this_thread::sleep_for(std::chrono::milliseconds(100));
                    }
                    if (aborted) {
                        break;
                    }
                    continue;
                }
                break;
            }
            if (aborted) {
                break;
            }
            if (!result.ok) {
                if (!state->cancelled.load() && !muted->load()) {
                    std::lock_guard<std::mutex> lock(state->mutex);
                    state->synthesis_failed = true;
                    if (result.http_status == 429) {
                        if (result.retry_delay_ms > 120000) {
                            state->error = "Gemini TTS daily limit reached. Try again later.";
                        }
                        else {
                            state->error = "Gemini TTS rate-limited. Try again shortly.";
                        }
                    }
                    else {
                        state->error = result.message.empty() ? "Voice synthesis failed." : result.message;
                    }
                }
                break;
            }
            if (state->cancelled.load() || muted->load()) {
                std::error_code remove_error;
                std::filesystem::remove(output_path, remove_error);
                break;
            }
            {
                std::lock_guard<std::mutex> lock(state->mutex);
                state->ready_paths.push_back(output_path.string());
            }
            state->cv.notify_one();
        }
        {
            std::lock_guard<std::mutex> lock(state->mutex);
            state->synthesis_finished = true;
        }
        state->cv.notify_all();
    }).detach();

    std::thread([state, muted]() {
        bool playback_failed = false;
        std::string playback_error;
        while (true) {
            std::string path;
            {
                std::unique_lock<std::mutex> lock(state->mutex);
                state->cv.wait(lock, [&]() {
                    return state->cancelled.load() ||
                           !state->ready_paths.empty() ||
                           state->synthesis_finished;
                });
                if (state->cancelled.load() || muted->load()) {
                    break;
                }
                if (state->ready_paths.empty()) {
                    if (state->synthesis_finished) {
                        break;
                    }
                    continue;
                }
                path = std::move(state->ready_paths.front());
                state->ready_paths.pop_front();
            }
            state->cv.notify_all();
            if (state->cancelled.load() || muted->load()) {
                std::error_code remove_error;
                std::filesystem::remove(path, remove_error);
                break;
            }
            std::string play_error;
            if (!app::play_voice_audio(path, play_error)) {
                playback_failed = true;
                playback_error = play_error.empty() ? "Voice playback failed." : play_error;
                state->cancelled.store(true);
                state->cv.notify_all();
                std::error_code remove_error;
                std::filesystem::remove(path, remove_error);
                break;
            }
            std::error_code remove_error;
            std::filesystem::remove(path, remove_error);
        }

        {
            std::lock_guard<std::mutex> lock(state->mutex);
            for (const auto& leftover : state->ready_paths) {
                std::error_code remove_error;
                std::filesystem::remove(leftover, remove_error);
            }
            state->ready_paths.clear();
            app::VoiceSynthesisResult result;
            if (playback_failed) {
                result.ok = false;
                result.message = playback_error;
                state->synthesis_failed = true;
                if (state->error.empty()) {
                    state->error = playback_error;
                }
            }
            else if (state->synthesis_failed) {
                result.ok = false;
                result.message = state->error.empty()
                                     ? std::string("Voice synthesis failed.")
                                     : state->error;
            }
            else if (state->cancelled.load()) {
                result.ok = false;
                result.message = "Speech stopped.";
            }
            else {
                result.ok = true;
                result.message = "Speech saved.";
            }
            state->result = std::move(result);
            state->done = true;
        }
    }).detach();
}

void ChatScreen::chat_font_size_changed_cb(lv_observer_t* observer, lv_subject_t*) {
    auto* screen = static_cast<ChatScreen*>(lv_observer_get_target(observer));
    if (!screen) {
        return;
    }
    screen->refresh_messages();
}

void ChatScreen::chat_color_theme_changed_cb(lv_observer_t* observer, lv_subject_t*) {
    auto* screen = static_cast<ChatScreen*>(lv_observer_get_target(observer));
    if (!screen) {
        return;
    }
    screen->refresh_messages();
}

void ChatScreen::toggle_read_mode() {
    const bool next = !view_model().is_read_mode();
    view_model().set_read_mode(next);
    settings_.read_mode_enabled = next;
    status_text_.clear();
    std::string save_error;
    if (!settings_.save(paths_.settings_file(), save_error)) {
        status_text_ = "Could not save READ setting";
    }
    refresh_header();
    refresh_buttons();
}

void ChatScreen::read_mode_changed_cb(lv_observer_t* observer, lv_subject_t*) {
    auto* screen = static_cast<ChatScreen*>(lv_observer_get_target(observer));
    if (!screen) {
        return;
    }
    if (screen->view_model().is_read_mode()) {
        screen->cancel_speaking();
    }
    screen->refresh_messages();
    screen->refresh_buttons();
}

void ChatScreen::toggle_voice_mode() {
    const bool next = !voice_enabled_;
    if (next && !has_gemini_key_) {
        set_status("Set Gemini API key in Settings");
        return;
    }
    if (!next) {
        if (recording_) {
            std::string stop_error;
            app::stop_voice_recording(stop_error);
            recording_ = false;
            std::error_code remove_error;
            std::filesystem::remove(pending_audio_path_, remove_error);
        }
        cancel_speaking();
    }
    voice_enabled_ = next;
    muted_->store(!next);
    settings_.voice_mode_enabled = next;
    status_text_.clear();
    std::string save_error;
    if (!settings_.save(paths_.settings_file(), save_error)) {
        status_text_ = "Could not save voice setting";
    }
    refresh_buttons();
    refresh_header();
}

void ChatScreen::save_selected_session_state(std::string_view session_id) {
    const auto chat_root = platform::chat::root_from_settings_path(paths_.settings_file());
    std::string store_error;
    auto state = platform::chat::load_state(chat_root, store_error);
    if (active_word_game_id_.empty()) {
        state.selected_session_id = std::string(session_id);
    }
    else {
        state.selected_game_session_id = std::string(session_id);
    }
    (void) platform::chat::save_state(chat_root, state, store_error);
}

bool ChatScreen::create_new_session(std::string& error) {
    error.clear();
    const auto chat_root = platform::chat::root_from_settings_path(paths_.settings_file());
    if (!platform::chat::ensure_directories(chat_root, error)) {
        return false;
    }
    const auto* preset = active_word_game_preset();
    platform::chat::Session session;
    session.id = platform::chat::make_session_id();
    session.title = preset ? preset->name : "New Chat";
    session.preset_id = preset ? preset->id : std::string();
    session.created_at = platform::chat::make_message_timestamp();
    session.updated_at = session.created_at;
    if (!platform::chat::save_session(
            chat_root,
            session,
            error,
            platform::chat::history_limit_bytes(settings_.chat_history_limit_mb))) {
        return false;
    }
    session_id_ = session.id;
    session_title_ = session.title;
    messages_.clear();
    source_image_.clear();
    save_selected_session_state(session_id_);
    return true;
}

void ChatScreen::new_chat() {
    if (conversation_actions_locked()) {
        return;
    }
    if (!active_word_game_id_.empty()) {
        show_new_game_picker();
        return;
    }
    cancel_speaking();
    close_history();
    close_image_viewer();
    hide_clear_confirm();
    hide_adventure_confirm();
    hide_new_game_picker();
    adventure_confirmed_ = false;
    std::string error;
    if (!create_new_session(error)) {
        set_status(error.empty() ? "Could not start a new chat" : "New chat failed: " + error);
        return;
    }
    input_buffer_.clear();
    status_text_.clear();
    focus_control_ = FocusControl::Input;
    refresh_header();
    refresh_messages();
    refresh_input();
    refresh_buttons();
    refresh_focus();
}

void ChatScreen::clear_chat() {
    if (conversation_actions_locked()) {
        return;
    }
    cancel_speaking();
    close_history();
    close_image_viewer();
    hide_clear_confirm();
    hide_adventure_confirm();
    hide_new_game_picker();
    adventure_confirmed_ = false;
    const auto chat_root = platform::chat::root_from_settings_path(paths_.settings_file());
    if (!session_id_.empty()) {
        std::error_code exists_error;
        const auto path = platform::chat::sessions_dir(chat_root) / (session_id_ + ".ini");
        if (std::filesystem::exists(path, exists_error) && !exists_error) {
            std::string delete_error;
            if (!platform::chat::delete_session(chat_root, session_id_, delete_error)) {
                set_status("Clear failed: " + delete_error);
                return;
            }
        }
    }
    if (const auto* preset = active_word_game_preset();
        preset && preset->requires_start_image && request_capture_callback_) {
        session_id_.clear();
        session_title_ = "New Chat";
        messages_.clear();
        source_image_.clear();
        save_selected_session_state({});
        input_buffer_.clear();
        status_text_.clear();
        refresh_header();
        refresh_messages();
        refresh_input();
        refresh_buttons();
        refresh_focus();
        request_adventure_capture();
        return;
    }
    std::string error;
    const bool created = create_new_session(error);
    if (!created) {
        session_id_.clear();
        session_title_ = "New Chat";
        messages_.clear();
        save_selected_session_state({});
    }
    input_buffer_.clear();
    status_text_ = created ? std::string("Chat cleared")
                           : (error.empty() ? std::string("Chat cleared")
                                            : "Chat cleared, but new session failed: " + error);
    focus_control_ = FocusControl::Input;
    refresh_header();
    refresh_messages();
    refresh_input();
    refresh_buttons();
    refresh_focus();
    if (!active_word_game_id_.empty()) {
        start_word_game_starter();
    }
}

void ChatScreen::open_history() {
    if (conversation_actions_locked() || !history_popup_) {
        return;
    }
    const auto chat_root = platform::chat::root_from_settings_path(paths_.settings_file());
    std::string error;
    history_sessions_ = platform::chat::list_sessions(chat_root, error);
    if (active_word_game_id_.empty()) {
        history_sessions_.erase(
            std::remove_if(history_sessions_.begin(),
                           history_sessions_.end(),
                           [](const auto& session) { return !session.preset_id.empty(); }),
            history_sessions_.end());
    }
    else {
        history_sessions_.erase(
            std::remove_if(history_sessions_.begin(),
                           history_sessions_.end(),
                           [](const auto& session) { return session.preset_id.empty(); }),
            history_sessions_.end());
    }
    history_selected_index_ = 0;
    if (!session_id_.empty()) {
        for (std::size_t index = 0; index < history_sessions_.size(); ++index) {
            if (history_sessions_[index].id == session_id_) {
                history_selected_index_ = index;
                break;
            }
        }
    }
    history_open_ = true;
    refresh_history_popup();
    lv_obj_move_foreground(history_popup_);
    lv_obj_remove_flag(history_popup_, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(history_popup_);
}

void ChatScreen::close_history() {
    history_open_ = false;
    if (history_popup_ && lv_obj_is_valid(history_popup_)) {
        lv_obj_add_flag(history_popup_, LV_OBJ_FLAG_HIDDEN);
    }
    focus_control_ = FocusControl::Input;
    refresh_focus();
}

void ChatScreen::refresh_history_popup() {
    if (!history_list_ || !history_title_label_) {
        return;
    }
    const auto colors = view::palette(view_model().is_dark_mode());
    lv_obj_clean(history_list_);
    history_rows_.clear();
    const bool word_game_history = !active_word_game_id_.empty();
    if (history_sessions_.empty()) {
        lv_label_set_text(history_title_label_, word_game_history ? "Previous games" : "Previous chats");
        auto* empty = lv_label_create(history_list_);
        lv_label_set_text(empty, word_game_history ? "No saved games" : "No saved chats");
        lv_obj_set_width(empty, LV_PCT(100));
        lv_obj_set_style_text_align(empty, LV_TEXT_ALIGN_CENTER, 0);
        auto* font = assets().load_standard_font(10, app::StandardFontWeight::Regular);
        lv_obj_set_style_text_font(empty, font ? font : &lv_font_montserrat_10, 0);
        lv_obj_set_style_text_color(empty, colors.text_disabled, 0);
        lv_obj_set_style_pad_top(empty, 26, 0);
        return;
    }

    const std::string history_title =
        std::string(word_game_history ? "Previous games (" : "Previous chats (") +
        std::to_string(history_sessions_.size()) + ")";
    lv_label_set_text(history_title_label_, history_title.c_str());
    auto* title_font = assets().load_standard_font(9, app::StandardFontWeight::Bold);
    auto* meta_font = assets().load_standard_font(8, app::StandardFontWeight::Regular);
    for (std::size_t index = 0; index < history_sessions_.size(); ++index) {
        const auto& session = history_sessions_[index];
        const bool selected = index == history_selected_index_;
        auto* row = lv_obj_create(history_list_);
        lv_obj_remove_style_all(row);
        lv_obj_set_width(row, LV_PCT(100));
        lv_obj_set_height(row, 19);
        lv_obj_set_style_radius(row, 4, 0);
        lv_obj_set_style_bg_color(row, selected ? colors.primary : colors.button, 0);
        lv_obj_set_style_bg_opa(row, selected ? LV_OPA_30 : LV_OPA_COVER, 0);
        lv_obj_set_style_border_width(row, selected ? 1 : 0, 0);
        lv_obj_set_style_border_color(row, colors.primary, 0);
        lv_obj_set_style_pad_left(row, 4, 0);
        lv_obj_set_style_pad_right(row, 4, 0);
        lv_obj_set_style_pad_top(row, 0, 0);
        lv_obj_set_style_pad_bottom(row, 0, 0);
        lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(row, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_clear_flag(row, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_add_flag(row, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(row, history_row_clicked_cb, LV_EVENT_CLICKED, this);
        lv_obj_set_user_data(row, reinterpret_cast<void*>(static_cast<std::uintptr_t>(index + 1)));

        std::string row_title;
        if (word_game_history) {
            if (const auto* preset = app::find_word_game_preset(session.preset_id)) {
                row_title = preset->name ? preset->name : session.title;
            }
            else {
                row_title = session.title.empty() ? "Game" : session.title;
            }
        }
        else {
            row_title = session.title.empty() ? "New Chat" : session.title;
        }
        auto* title = lv_label_create(row);
        lv_label_set_text(title, row_title.c_str());
        lv_obj_set_width(title, 210);
        lv_label_set_long_mode(title, LV_LABEL_LONG_DOT);
        lv_obj_set_style_text_font(title, title_font ? title_font : &lv_font_montserrat_10, 0);
        lv_obj_set_style_text_color(title, colors.text, 0);

        std::string timestamp = session.updated_at.empty() ? session.created_at : session.updated_at;
        if (timestamp.size() >= 16 && timestamp[10] == 'T') {
            timestamp = timestamp.substr(5, 5) + " " + timestamp.substr(11, 5);
        }
        auto* meta = lv_label_create(row);
        lv_label_set_text(meta, timestamp.c_str());
        lv_obj_set_width(meta, 72);
        lv_label_set_long_mode(meta, LV_LABEL_LONG_DOT);
        lv_obj_set_style_text_align(meta, LV_TEXT_ALIGN_RIGHT, 0);
        lv_obj_set_style_text_font(meta, meta_font ? meta_font : &lv_font_montserrat_10, 0);
        lv_obj_set_style_text_color(meta, colors.text_disabled, 0);
        history_rows_.push_back(row);
    }
    if (history_selected_index_ < history_rows_.size()) {
        lv_obj_scroll_to_view_recursive(history_rows_[history_selected_index_], LV_ANIM_OFF);
    }
}

void ChatScreen::select_history_index(int delta) {
    if (history_sessions_.empty()) {
        return;
    }
    const int count = static_cast<int>(history_sessions_.size());
    int index = static_cast<int>(history_selected_index_) + delta;
    index %= count;
    if (index < 0) {
        index += count;
    }
    history_selected_index_ = static_cast<std::size_t>(index);
    refresh_history_popup();
}

void ChatScreen::load_selected_history() {
    if (history_selected_index_ >= history_sessions_.size()) {
        close_history();
        return;
    }
    const auto id = history_sessions_[history_selected_index_].id;
    const auto chat_root = platform::chat::root_from_settings_path(paths_.settings_file());
    std::string error;
    auto session = platform::chat::load_session(chat_root, id, error);
    if (!session) {
        close_history();
        set_status(error.empty() ? "Could not load chat" : "Load failed: " + error);
        return;
    }
    cancel_speaking();
    close_image_viewer();
    session_id_ = session->id;
    session_title_ = session->title;
    messages_ = session->messages;
    source_image_ = session->source_image;
    bool preset_save_failed = false;
    if (const auto* preset = app::find_word_game_preset(session->preset_id)) {
        active_word_game_id_ = preset->id;
        requested_word_game_preset_id_ = preset->id;
        if (settings_.word_game_preset != preset->id) {
            settings_.word_game_preset = preset->id;
            std::string save_error;
            if (!settings_.save(paths_.settings_file(), save_error)) {
                preset_save_failed = true;
            }
        }
    }
    else {
        active_word_game_id_.clear();
        requested_word_game_preset_id_.clear();
    }
    input_buffer_.clear();
    status_text_.clear();
    if (preset_save_failed) {
        status_text_ = "Game preset not saved";
    }
    adventure_confirmed_ = false;
    if (const auto* preset = active_word_game_preset();
        preset && preset->setup_message != nullptr) {
        ensure_adventure_setup_message();
    }
    save_selected_session_state(session_id_);
    view_model().set_header_status(active_word_game_preset() ? "GAME BOT" : "CHAT");
    close_history();
    focus_control_ = FocusControl::Input;
    refresh_header();
    refresh_messages();
    refresh_input();
    refresh_buttons();
    refresh_focus();
}

void ChatScreen::show_clear_confirm() {
    if (conversation_actions_locked() || !clear_confirm_overlay_) {
        return;
    }
    hide_adventure_confirm();
    clear_confirm_open_ = true;
    lv_obj_move_foreground(clear_confirm_overlay_);
    lv_obj_remove_flag(clear_confirm_overlay_, LV_OBJ_FLAG_HIDDEN);
}

void ChatScreen::hide_clear_confirm() {
    clear_confirm_open_ = false;
    if (clear_confirm_overlay_ && lv_obj_is_valid(clear_confirm_overlay_)) {
        lv_obj_add_flag(clear_confirm_overlay_, LV_OBJ_FLAG_HIDDEN);
    }
}

void ChatScreen::show_new_game_picker() {
    if (!new_game_overlay_) {
        return;
    }
    cancel_speaking();
    close_history();
    close_image_viewer();
    hide_clear_confirm();
    hide_adventure_confirm();
    const auto& presets = app::word_game_presets();
    new_game_selected_index_ = 0;
    const std::string preferred =
        active_word_game_id_.empty()
            ? app::normalize_word_game_preset_id(settings_.word_game_preset)
            : active_word_game_id_;
    for (std::size_t index = 0; index < presets.size(); ++index) {
        if (preferred == presets[index].id) {
            new_game_selected_index_ = index;
            break;
        }
    }
    new_game_picker_open_ = true;
    refresh_new_game_picker();
    lv_obj_move_foreground(new_game_overlay_);
    lv_obj_remove_flag(new_game_overlay_, LV_OBJ_FLAG_HIDDEN);
}

void ChatScreen::hide_new_game_picker() {
    new_game_picker_open_ = false;
    if (new_game_overlay_ && lv_obj_is_valid(new_game_overlay_)) {
        lv_obj_add_flag(new_game_overlay_, LV_OBJ_FLAG_HIDDEN);
    }
    focus_control_ = FocusControl::Input;
    refresh_focus();
}

void ChatScreen::refresh_new_game_picker() {
    if (!new_game_list_) {
        return;
    }
    const auto colors = view::palette(view_model().is_dark_mode());
    lv_obj_clean(new_game_list_);
    new_game_rows_.clear();
    const auto& presets = app::word_game_presets();
    auto* title_font = assets().load_standard_font(9, app::StandardFontWeight::Bold);
    for (std::size_t index = 0; index < presets.size(); ++index) {
        const bool selected = index == new_game_selected_index_;
        auto* row = lv_obj_create(new_game_list_);
        lv_obj_remove_style_all(row);
        lv_obj_set_width(row, LV_PCT(100));
        lv_obj_set_height(row, 18);
        lv_obj_set_style_radius(row, 4, 0);
        lv_obj_set_style_bg_color(row, selected ? colors.primary : colors.button, 0);
        lv_obj_set_style_bg_opa(row, selected ? LV_OPA_30 : LV_OPA_COVER, 0);
        lv_obj_set_style_border_width(row, selected ? 1 : 0, 0);
        lv_obj_set_style_border_color(row, colors.primary, 0);
        lv_obj_set_style_pad_left(row, 5, 0);
        lv_obj_set_style_pad_right(row, 5, 0);
        lv_obj_set_style_pad_top(row, 0, 0);
        lv_obj_set_style_pad_bottom(row, 0, 0);
        lv_obj_clear_flag(row, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_add_flag(row, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(row, new_game_row_clicked_cb, LV_EVENT_CLICKED, this);
        lv_obj_set_user_data(row, reinterpret_cast<void*>(static_cast<std::uintptr_t>(index + 1)));

        auto* label = lv_label_create(row);
        lv_label_set_text(label, presets[index].name ? presets[index].name : presets[index].id);
        lv_obj_set_width(label, LV_PCT(100));
        lv_label_set_long_mode(label, LV_LABEL_LONG_DOT);
        lv_obj_set_style_text_font(label, title_font ? title_font : &lv_font_montserrat_10, 0);
        lv_obj_set_style_text_color(label, colors.text, 0);
        lv_obj_align(label, LV_ALIGN_LEFT_MID, 0, 0);
        new_game_rows_.push_back(row);
    }
    if (new_game_selected_index_ < new_game_rows_.size()) {
        lv_obj_scroll_to_view_recursive(new_game_rows_[new_game_selected_index_], LV_ANIM_OFF);
    }
}

void ChatScreen::select_new_game_index(int delta) {
    const auto& presets = app::word_game_presets();
    if (presets.empty()) {
        return;
    }
    const int count = static_cast<int>(presets.size());
    int index = static_cast<int>(new_game_selected_index_) + delta;
    index %= count;
    if (index < 0) {
        index += count;
    }
    new_game_selected_index_ = static_cast<std::size_t>(index);
    refresh_new_game_picker();
}

void ChatScreen::start_selected_new_game() {
    const auto& presets = app::word_game_presets();
    if (new_game_selected_index_ >= presets.size()) {
        hide_new_game_picker();
        return;
    }
    start_new_game_with_preset(presets[new_game_selected_index_]);
}

void ChatScreen::start_new_game_with_preset(const app::WordGamePreset& preset) {
    if (conversation_actions_locked()) {
        hide_new_game_picker();
        return;
    }
    hide_new_game_picker();
    cancel_speaking();
    close_history();
    close_image_viewer();
    hide_clear_confirm();
    hide_adventure_confirm();
    adventure_confirmed_ = false;
    active_word_game_id_ = preset.id ? preset.id : "";
    requested_word_game_preset_id_ = active_word_game_id_;
    settings_.word_game_preset = active_word_game_id_;
    std::string preset_error;
    const bool preset_saved = settings_.save(paths_.settings_file(), preset_error);
    input_buffer_.clear();
    status_text_.clear();
    if (preset.requires_start_image && request_capture_callback_) {
        request_adventure_capture();
        return;
    }
    std::string error;
    if (!create_new_session(error)) {
        set_status(error.empty() ? "Could not start a new game" : "New game failed: " + error);
        return;
    }
    if (!preset_saved) {
        status_text_ = "Game preset not saved";
    }
    focus_control_ = FocusControl::Input;
    view_model().set_header_status("GAME BOT");
    refresh_header();
    refresh_messages();
    refresh_input();
    refresh_buttons();
    refresh_focus();
    start_word_game_starter();
}

void ChatScreen::start_word_game_starter() {
    if (active_word_game_id_.empty() || busy_ || transcribing_ || image_state_) {
        return;
    }
    const auto* preset = active_word_game_preset();
    if (!preset) {
        return;
    }
    if (preset->requires_start_image && source_image_.empty()) {
        if (request_capture_callback_) {
            request_adventure_capture();
        }
        else {
            const std::string source_noun =
                preset->source_image_noun && preset->source_image_noun[0] != '\0'
                    ? preset->source_image_noun
                    : "photo";
            set_status("Press NEW to take a starting " + source_noun);
        }
        return;
    }
    if (preset->setup_message != nullptr) {
        ensure_adventure_setup_message();
        refresh_header();
        refresh_messages();
        refresh_input();
        refresh_buttons();
        return;
    }
    input_buffer_ = preset->starter_prompt;
    refresh_input();
    begin_send();
}

void ChatScreen::begin_send() {
    const auto message_text = trim(input_buffer_);
    if (message_text.empty()) {
        set_status("Type a message first");
        return;
    }
    if (!has_api_key_) {
        set_status("Set " + provider_name_ + " API key in Settings");
        return;
    }
    if (busy_ || image_state_) {
        return;
    }
    const auto* active_preset = active_word_game_preset();
    if (active_preset && active_preset->image_per_turn) {
        refresh_adventure_image_config();
        std::string reason;
        if (!app::adventure_image_available(settings_, reason)) {
            set_status(reason);
            return;
        }
        if (active_preset->requires_start_image &&
            (!app::resolve_adventure_source_path(paths_, source_image_))) {
            const std::string source_noun =
                active_preset->source_image_noun && active_preset->source_image_noun[0] != '\0'
                    ? active_preset->source_image_noun
                    : "photo";
            set_status("Starting " + source_noun + " missing; press NEW to take one");
            return;
        }
        if (!adventure_confirmed_) {
            show_adventure_confirm();
            return;
        }
    }
    cancel_speaking();

    const auto chat_root = platform::chat::root_from_settings_path(paths_.settings_file());
    std::string store_error;
    if (session_id_.empty()) {
        session_id_ = platform::chat::make_session_id();
        session_title_ = "New Chat";
        messages_.clear();
    }
    pending_session_id_ = session_id_;
    pending_message_ = message_text;

    const bool illustrated_history =
        active_preset && active_preset->image_per_turn;
    std::vector<app::ChatTurn> history;
    std::size_t total_chars = 0;
    for (auto it = messages_.rbegin(); it != messages_.rend() && history.size() < 30; ++it) {
        std::string history_content = it->content;
        if (illustrated_history && it->role == "assistant" && !it->image_prompt.empty()) {
            history_content += "\n<scene_image>";
            history_content += it->image_prompt;
            history_content += "</scene_image>";
        }
        if (!history.empty() && total_chars + history_content.size() > 24000) {
            break;
        }
        total_chars += history_content.size();
        history.push_back(app::ChatTurn{it->role, std::move(history_content)});
    }
    std::reverse(history.begin(), history.end());
    history.push_back(app::ChatTurn{"user", message_text});

    const auto provider = app::effective_chat_provider(
        settings_.chat_provider,
        app::Settings::provider_from_setting(settings_.generation_provider));
    const auto api_key = provider == app::ChatProvider::OpenAI
                             ? settings_.openai_api_key
                             : (provider == app::ChatProvider::Meta
                                    ? settings_.meta_api_key
                                    : (provider == app::ChatProvider::DeepSeek
                                           ? settings_.deepseek_api_key
                                           : settings_.gemini_api_key));
    const auto model = provider == app::ChatProvider::OpenAI
                           ? settings_.openai_chat_model
                           : (provider == app::ChatProvider::Meta
                                  ? settings_.meta_chat_model
                                  : (provider == app::ChatProvider::DeepSeek
                                         ? settings_.deepseek_chat_model
                                         : settings_.gemini_chat_model));

    auto state = std::make_shared<WorkerState>();
    worker_state_ = state;
    const auto system_prompt = current_system_prompt();
    const auto temp_dir = paths_.temp_dir();
    const auto thinking = settings_.deepseek_thinking;
    std::thread([state,
                 provider,
                 api_key = std::string(api_key),
                 model = std::string(model),
                 system_prompt,
                 history = std::move(history),
                 temp_dir,
                 thinking]() {
        auto result = app::send_chat_request(provider,
                                             api_key,
                                             model,
                                             system_prompt,
                                             history,
                                             temp_dir,
                                             thinking);
        std::lock_guard<std::mutex> lock(state->mutex);
        state->result = std::move(result);
        state->done = true;
    }).detach();

    input_buffer_.clear();
    status_text_.clear();
    busy_ = true;
    refresh_input();
    refresh_header();
    refresh_buttons();
    if (reading_view_active()) {
        reset_reading_scroll();
        refresh_reading_view();
    }
}

void ChatScreen::finish_send(const app::ChatCompletionResult& result) {
    if (!result.ok) {
        busy_ = false;
        input_buffer_ = pending_message_;
        status_text_ = result.message.empty() ? "Chat request failed." : result.message;
        refresh_header();
        refresh_input();
        refresh_buttons();
        if (reading_view_active()) {
            refresh_reading_view();
        }
        return;
    }

    const auto chat_root = platform::chat::root_from_settings_path(paths_.settings_file());
    std::string store_error;
    (void) platform::chat::ensure_directories(chat_root, store_error);
    auto session = platform::chat::load_session(chat_root, pending_session_id_, store_error);
    if (!session) {
        platform::chat::Session fresh;
        fresh.id = pending_session_id_;
        const auto* preset = active_word_game_preset();
        fresh.title = preset ? preset->name : "New Chat";
        fresh.preset_id = preset ? preset->id : std::string();
        fresh.created_at = platform::chat::make_message_timestamp();
        fresh.updated_at = fresh.created_at;
        session = std::move(fresh);
    }
    if (!active_word_game_id_.empty()) {
        session->preset_id = active_word_game_id_;
    }
    const auto* finish_preset = active_word_game_preset();
    const bool generates_image = finish_preset && finish_preset->image_per_turn;
    std::string visible_reply = result.reply;
    std::string scene_image_prompt;
    if (generates_image) {
        auto parts = app::split_illustrated_reply(result.reply);
        visible_reply = std::move(parts.visible_text);
        scene_image_prompt = std::move(parts.image_prompt);
    }
    const auto now = platform::chat::make_message_timestamp();
    session->messages.push_back(platform::chat::Message{"user", pending_message_, now});
    const int assistant_message_index = static_cast<int>(session->messages.size());
    platform::chat::Message assistant_message;
    assistant_message.role = "assistant";
    assistant_message.content = visible_reply;
    assistant_message.created_at = now;
    if (generates_image) {
        assistant_message.image_prompt = scene_image_prompt;
    }
    session->messages.push_back(std::move(assistant_message));
    if (session->title.empty() || session->title == "New Chat") {
        session->title = finish_preset ? std::string(finish_preset->name)
                                       : platform::chat::make_session_title(pending_message_);
    }
    if (session->created_at.empty()) {
        session->created_at = now;
    }
    session->updated_at = now;
    const bool saved = platform::chat::save_session(
        chat_root,
        *session,
        store_error,
        platform::chat::history_limit_bytes(settings_.chat_history_limit_mb));
    auto state = platform::chat::load_state(chat_root, store_error);
    if (active_word_game_id_.empty()) {
        state.selected_session_id = session->id;
    }
    else {
        state.selected_game_session_id = session->id;
    }
    (void) platform::chat::save_state(chat_root, state, store_error);

    session_id_ = session->id;
    session_title_ = session->title;
    messages_ = session->messages;
    busy_ = false;
    status_text_ = saved ? std::string() : std::string("Reply shown, but save failed");
    if (saved && generates_image) {
        start_adventure_image(scene_image_prompt, assistant_message_index);
    }
    refresh_header();
    refresh_messages();
    refresh_input();
    refresh_buttons();
    if (saved) {
        start_speaking(visible_reply);
    }
}

void ChatScreen::worker_timer_cb(lv_timer_t* timer) {
    auto* screen = static_cast<ChatScreen*>(lv_timer_get_user_data(timer));
    if (!screen) {
        return;
    }

    if (screen->request_capture_after_load_) {
        screen->request_capture_after_load_ = false;
        screen->request_adventure_capture();
        return;
    }

    if (screen->transcribe_state_) {
        app::VoiceTranscriptionResult transcription;
        bool done = false;
        {
            std::lock_guard<std::mutex> lock(screen->transcribe_state_->mutex);
            done = screen->transcribe_state_->done;
            if (done) {
                transcription = screen->transcribe_state_->result;
            }
        }
        if (done) {
            screen->transcribe_state_.reset();
            screen->transcribing_ = false;
            if (!transcription.ok) {
                screen->status_text_ = transcription.message.empty()
                                           ? std::string("Transcription failed.")
                                           : transcription.message;
                screen->refresh_header();
                screen->refresh_buttons();
            }
            else {
                screen->input_buffer_ = transcription.text;
                if (!screen->voice_enabled_) {
                    screen->status_text_ = "Voice chat is off";
                    screen->refresh_input();
                    screen->refresh_header();
                    screen->refresh_buttons();
                }
                else {
                    screen->status_text_.clear();
                    screen->refresh_input();
                    screen->refresh_header();
                    if (!screen->busy_) {
                        screen->begin_send();
                    }
                }
            }
        }
    }

    if (screen->speak_state_) {
        app::VoiceSynthesisResult synthesis;
        bool done = false;
        {
            std::lock_guard<std::mutex> lock(screen->speak_state_->mutex);
            done = screen->speak_state_->done;
            if (done) {
                synthesis = screen->speak_state_->result;
            }
        }
        if (done) {
            screen->speak_state_.reset();
            screen->speaking_ = false;
            if (!synthesis.ok && !screen->muted_->load()) {
                screen->status_text_ = synthesis.message.empty()
                                           ? std::string("Voice playback failed.")
                                           : synthesis.message;
            }
            screen->refresh_header();
            screen->refresh_buttons();
        }
    }

    if (screen->image_state_) {
        bool done = false;
        bool ok = false;
        std::string message;
        std::string session_id;
        {
            std::lock_guard<std::mutex> lock(screen->image_state_->mutex);
            done = screen->image_state_->done;
            if (done) {
                ok = screen->image_state_->ok;
                message = screen->image_state_->message;
                session_id = screen->image_state_->session_id;
            }
        }
        if (done) {
            screen->image_state_.reset();
            if (!screen->session_id_.empty() && screen->session_id_ == session_id) {
                const auto chat_root = platform::chat::root_from_settings_path(
                    screen->paths_.settings_file());
                std::string store_error;
                auto session = platform::chat::load_session(chat_root, session_id, store_error);
                if (session) {
                    screen->messages_ = session->messages;
                }
                if (!ok) {
                    screen->status_text_ = message.empty()
                                               ? std::string("Image failed.")
                                               : "Image failed: " + message;
                }
                else {
                    screen->status_text_.clear();
                }
                screen->refresh_messages();
                screen->refresh_input();
            }
            else if (!ok) {
                screen->status_text_ = message.empty() ? std::string("Image failed.")
                                                       : "Image failed: " + message;
            }
            screen->refresh_header();
            screen->refresh_buttons();
        }
    }

    if (!screen->worker_state_) {
        return;
    }
    app::ChatCompletionResult result;
    bool done = false;
    {
        std::lock_guard<std::mutex> lock(screen->worker_state_->mutex);
        done = screen->worker_state_->done;
        if (done) {
            result = screen->worker_state_->result;
        }
    }
    if (!done) {
        return;
    }
    screen->worker_state_.reset();
    screen->finish_send(result);
}

void ChatScreen::back_button_cb(lv_event_t* event) {
    auto* screen = static_cast<ChatScreen*>(lv_event_get_user_data(event));
    if (screen) {
        screen->cancel_speaking();
        screen->view_model().show_apple_page();
    }
}

void ChatScreen::mode_button_cb(lv_event_t* event) {
    auto* screen = static_cast<ChatScreen*>(lv_event_get_user_data(event));
    if (!screen) {
        return;
    }
    screen->toggle_mode();
}

void ChatScreen::chat_image_card_cb(lv_event_t* event) {
    auto* screen = static_cast<ChatScreen*>(lv_event_get_user_data(event));
    if (!screen) {
        return;
    }
    auto* target = static_cast<lv_obj_t*>(lv_event_get_target(event));
    if (!target) {
        return;
    }
    const auto encoded = reinterpret_cast<std::uintptr_t>(lv_obj_get_user_data(target));
    if (encoded == 0) {
        return;
    }
    screen->open_image_viewer(static_cast<int>(encoded - 1));
}

void ChatScreen::image_viewer_close_cb(lv_event_t* event) {
    auto* screen = static_cast<ChatScreen*>(lv_event_get_user_data(event));
    if (screen) {
        screen->close_image_viewer();
    }
}

void ChatScreen::new_chat_button_cb(lv_event_t* event) {
    auto* screen = static_cast<ChatScreen*>(lv_event_get_user_data(event));
    if (screen) {
        screen->new_chat();
    }
}

void ChatScreen::clear_chat_button_cb(lv_event_t* event) {
    auto* screen = static_cast<ChatScreen*>(lv_event_get_user_data(event));
    if (screen) {
        screen->show_clear_confirm();
    }
}

void ChatScreen::history_button_cb(lv_event_t* event) {
    auto* screen = static_cast<ChatScreen*>(lv_event_get_user_data(event));
    if (screen) {
        screen->open_history();
    }
}

void ChatScreen::voice_button_cb(lv_event_t* event) {
    auto* screen = static_cast<ChatScreen*>(lv_event_get_user_data(event));
    if (screen) {
        screen->toggle_voice_mode();
    }
}

void ChatScreen::read_button_cb(lv_event_t* event) {
    auto* screen = static_cast<ChatScreen*>(lv_event_get_user_data(event));
    if (screen) {
        screen->toggle_read_mode();
    }
}

void ChatScreen::history_row_clicked_cb(lv_event_t* event) {
    auto* screen = static_cast<ChatScreen*>(lv_event_get_user_data(event));
    if (!screen) {
        return;
    }
    auto* target = static_cast<lv_obj_t*>(lv_event_get_target(event));
    if (!target) {
        return;
    }
    const auto encoded = reinterpret_cast<std::uintptr_t>(lv_obj_get_user_data(target));
    if (encoded == 0) {
        return;
    }
    screen->history_selected_index_ = static_cast<std::size_t>(encoded - 1);
    screen->load_selected_history();
}

void ChatScreen::new_game_row_clicked_cb(lv_event_t* event) {
    auto* screen = static_cast<ChatScreen*>(lv_event_get_user_data(event));
    if (!screen) {
        return;
    }
    auto* target = static_cast<lv_obj_t*>(lv_event_get_target(event));
    if (!target) {
        return;
    }
    const auto encoded = reinterpret_cast<std::uintptr_t>(lv_obj_get_user_data(target));
    if (encoded == 0) {
        return;
    }
    screen->new_game_selected_index_ = static_cast<std::size_t>(encoded - 1);
    screen->start_selected_new_game();
}

void ChatScreen::send_button_cb(lv_event_t* event) {
    auto* screen = static_cast<ChatScreen*>(lv_event_get_user_data(event));
    if (screen) {
        screen->begin_send();
    }
}

} // namespace screen
