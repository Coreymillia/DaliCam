/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#include "falcon_screen.h"

#include "asset_manager.h"
#include "bindings.h"
#include "linux_input.h"
#include "paths.h"
#include "text_clipboard.h"
#include "theme.h"

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <mutex>
#include <thread>
#include <utility>

namespace screen {
namespace {

constexpr std::size_t kMaxInputLength = 512;
constexpr std::size_t kDisplayMessageLimit = 20;

std::string trim_copy(std::string value) {
    const auto not_space = [](unsigned char ch) {
        return !std::isspace(ch);
    };
    value.erase(value.begin(), std::find_if(value.begin(), value.end(), not_space));
    value.erase(std::find_if(value.rbegin(), value.rend(), not_space).base(), value.end());
    return value;
}

} // namespace

struct FalconScreen::WorkerState {
    std::mutex mutex;
    bool done{false};
    std::string phase;
    std::string partial_reply;
    app::FalconCompletionResult result;
};

FalconScreen::FalconScreen(viewmodel::BaseViewModel& view_model_ref,
                           app::AssetManager& assets,
                           const app::Paths& paths)
    : BaseScreen(view_model_ref, assets), paths_(paths) {
    cancelled_ = std::make_shared<std::atomic_bool>(false);
    init();
    worker_timer_ = lv_timer_create(worker_timer_cb, 150, this);
    view_model().set_header_status("FALCON");
    refresh_header();
    refresh_messages();
    refresh_input();
    refresh_buttons();
}

FalconScreen::~FalconScreen() {
    if (cancelled_) {
        cancelled_->store(true);
    }
    if (worker_timer_) {
        lv_timer_delete(worker_timer_);
        worker_timer_ = nullptr;
    }
    app::falcon_stop_server();
}

void FalconScreen::build_content(lv_obj_t* content) {
    auto* panel = lv_obj_create(content);
    lv_obj_remove_style_all(panel);
    lv_obj_set_size(panel, LV_PCT(100), LV_PCT(100));
    lv_obj_clear_flag(panel, LV_OBJ_FLAG_SCROLLABLE);
    reactive::bind_theme(panel, view_model().dark_mode_subject(), reactive::ThemeRole::Surface);

    const auto colors = view::palette(view_model().is_dark_mode());
    const lv_font_t* button_font = assets().load_standard_font(9, app::StandardFontWeight::Bold);
    if (!button_font) {
        button_font = &lv_font_montserrat_10;
    }
    const lv_font_t* header_font = assets().load_standard_font(9, app::StandardFontWeight::Bold);
    if (!header_font) {
        header_font = &lv_font_montserrat_10;
    }

    const auto make_top_button = [&](const char* text,
                                     int width,
                                     lv_align_t align,
                                     int dx,
                                     lv_event_cb_t callback) {
        auto* button = lv_button_create(panel);
        lv_obj_remove_style_all(button);
        lv_obj_set_size(button, width, 20);
        lv_obj_align(button, align, dx, 2);
        lv_obj_set_style_radius(button, 5, 0);
        lv_obj_set_style_bg_color(button, colors.button, 0);
        lv_obj_set_style_bg_opa(button, LV_OPA_COVER, 0);
        lv_obj_set_style_border_width(button, 1, 0);
        lv_obj_set_style_border_color(button, colors.border, 0);
        lv_obj_set_style_pad_hor(button, 4, 0);
        lv_obj_add_event_cb(button, callback, LV_EVENT_CLICKED, this);
        auto* label = lv_label_create(button);
        lv_label_set_text(label, text);
        lv_obj_set_style_text_font(label, button_font, 0);
        lv_obj_set_style_text_color(label, colors.text, 0);
        lv_obj_center(label);
        return button;
    };

    back_button_ = make_top_button("Back", 42, LV_ALIGN_TOP_LEFT, 4, back_button_cb);
    clear_button_ = make_top_button("Clear", 42, LV_ALIGN_TOP_RIGHT, -4, clear_button_cb);

    header_label_ = lv_label_create(panel);
    lv_label_set_text(header_label_, "Falcon 90M");
    lv_obj_set_width(header_label_, 180);
    lv_label_set_long_mode(header_label_, LV_LABEL_LONG_DOT);
    lv_obj_set_style_text_align(header_label_, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_font(header_label_, header_font, 0);
    lv_obj_set_style_text_color(header_label_, colors.text, 0);
    lv_obj_align(header_label_, LV_ALIGN_TOP_MID, 0, 5);

    messages_panel_ = lv_obj_create(panel);
    lv_obj_remove_style_all(messages_panel_);
    lv_obj_set_size(messages_panel_, 312, 82);
    lv_obj_align(messages_panel_, LV_ALIGN_TOP_MID, 0, 25);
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

    input_textarea_ = lv_textarea_create(panel);
    lv_obj_set_size(input_textarea_, 252, 24);
    lv_obj_align(input_textarea_, LV_ALIGN_BOTTOM_LEFT, 4, -4);
    lv_textarea_set_one_line(input_textarea_, true);
    lv_textarea_set_max_length(input_textarea_, kMaxInputLength);
    lv_textarea_set_placeholder_text(input_textarea_, "Ask Falcon...");
    const lv_font_t* input_font = assets().load_standard_font(12, app::StandardFontWeight::Regular);
    lv_obj_set_style_text_font(input_textarea_, input_font ? input_font : &lv_font_montserrat_12, 0);
    lv_obj_set_style_bg_color(input_textarea_, colors.background, 0);
    lv_obj_set_style_text_color(input_textarea_, colors.text, 0);
    lv_obj_set_style_radius(input_textarea_, 6, 0);
    lv_obj_set_style_border_width(input_textarea_, 2, 0);
    lv_obj_set_style_border_color(input_textarea_, colors.primary, 0);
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
    lv_obj_set_style_text_font(send_label_, button_font, 0);
    lv_obj_set_style_text_color(send_label_, colors.background, 0);
    lv_obj_center(send_label_);
}

void FalconScreen::refresh_header() {
    if (header_label_) {
        const char* text = "Falcon 90M";
        if (busy_ && !status_text_.empty()) {
            text = status_text_.c_str();
        }
        else if (!busy_ && !status_text_.empty()) {
            text = status_text_.c_str();
        }
        lv_label_set_text(header_label_, text);
    }
    view_model().set_header_status("FALCON");
}

void FalconScreen::refresh_messages() {
    if (!messages_panel_ || !lv_obj_is_valid(messages_panel_)) {
        return;
    }
    lv_obj_clean(messages_panel_);
    const auto colors = view::palette(view_model().is_dark_mode());
    if (messages_.empty()) {
        auto* empty = lv_label_create(messages_panel_);
        lv_label_set_text(empty,
                          "Offline chat with Falcon 90M.\nType a message and press Enter.");
        lv_obj_set_width(empty, LV_PCT(100));
        lv_label_set_long_mode(empty, LV_LABEL_LONG_WRAP);
        lv_obj_set_style_text_align(empty, LV_TEXT_ALIGN_CENTER, 0);
        const lv_font_t* font = assets().load_standard_font(10, app::StandardFontWeight::Regular);
        lv_obj_set_style_text_font(empty, font ? font : &lv_font_montserrat_10, 0);
        lv_obj_set_style_text_color(empty, colors.text_disabled, 0);
        return;
    }

    const auto start = messages_.size() > kDisplayMessageLimit
                           ? messages_.size() - kDisplayMessageLimit
                           : 0;
    const int font_index = view_model().chat_font_size();
    const uint32_t font_size = font_index >= 2 ? 14U : (font_index == 1 ? 12U : 10U);
    const lv_font_t* body_font =
        assets().load_standard_font(font_size, app::StandardFontWeight::Regular);
    const lv_font_t* fallback_font =
        font_index >= 2 ? &lv_font_montserrat_14
                        : (font_index == 1 ? &lv_font_montserrat_12
                                           : &lv_font_montserrat_10);
    for (std::size_t index = start; index < messages_.size(); ++index) {
        const auto& message = messages_[index];
        const bool assistant = message.role == "assistant";
        auto* card = lv_obj_create(messages_panel_);
        lv_obj_remove_style_all(card);
        lv_obj_set_width(card, LV_PCT(100));
        lv_obj_set_height(card, LV_SIZE_CONTENT);
        lv_obj_clear_flag(card, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_style_radius(card, 5, 0);
        lv_obj_set_style_bg_color(card, assistant ? colors.button : colors.background, 0);
        lv_obj_set_style_bg_opa(card, LV_OPA_COVER, 0);
        lv_obj_set_style_border_width(card, 1, 0);
        lv_obj_set_style_border_color(card, assistant ? colors.border : colors.primary, 0);
        lv_obj_set_style_pad_all(card, 4, 0);

        auto* label = lv_label_create(card);
        lv_obj_set_width(label, LV_PCT(100));
        lv_label_set_long_mode(label, LV_LABEL_LONG_WRAP);
        lv_obj_set_style_text_font(label, body_font ? body_font : fallback_font, 0);
        lv_obj_set_style_text_color(label, colors.text, 0);
        const std::string text = std::string(assistant ? "Falcon: " : "You: ") + message.content;
        lv_label_set_text(label, text.c_str());
    }
    lv_obj_update_layout(messages_panel_);
    lv_obj_scroll_to_y(messages_panel_, LV_COORD_MAX, LV_ANIM_OFF);
}

void FalconScreen::refresh_input() {
    if (!input_textarea_) {
        return;
    }
    lv_textarea_set_text(input_textarea_, input_buffer_.c_str());
    lv_textarea_set_cursor_pos(input_textarea_, LV_TEXTAREA_CURSOR_LAST);
}

void FalconScreen::refresh_buttons() {
    if (send_label_) {
        lv_label_set_text(send_label_, busy_ ? "..." : "Send");
    }
}

void FalconScreen::set_status(std::string status) {
    status_text_ = std::move(status);
    refresh_header();
}

void FalconScreen::begin_send() {
    const auto message_text = trim_copy(input_buffer_);
    if (message_text.empty()) {
        set_status("Type a message first");
        return;
    }
    if (busy_) {
        return;
    }
    if (!app::falcon_model_installed(paths_)) {
        set_status("Falcon model missing");
        return;
    }
    pending_message_ = message_text;
    rendered_partial_.clear();
    messages_.push_back(app::ChatTurn{"user", message_text});
    input_buffer_.clear();
    status_text_ = "Loading model...";
    busy_ = true;
    refresh_messages();
    refresh_input();
    refresh_header();
    refresh_buttons();

    auto state = std::make_shared<WorkerState>();
    worker_state_ = state;
    cancelled_ = std::make_shared<std::atomic_bool>(false);
    const auto history = messages_;
    const auto paths = paths_;
    const auto cancelled = cancelled_;
    std::thread([state, history, paths, cancelled]() {
        const auto on_partial = [state](std::string_view text) {
            std::lock_guard<std::mutex> lock(state->mutex);
            state->partial_reply.assign(text.data(), text.size());
        };
        const auto on_status = [state](std::string_view text) {
            std::lock_guard<std::mutex> lock(state->mutex);
            state->phase.assign(text.data(), text.size());
        };
        auto result = app::send_falcon_chat_request(
            history,
            paths,
            on_partial,
            on_status,
            [cancelled]() { return cancelled->load(); });
        std::lock_guard<std::mutex> lock(state->mutex);
        state->result = std::move(result);
        state->done = true;
    }).detach();
}

void FalconScreen::finish_send(const app::FalconCompletionResult& result) {
    busy_ = false;
    if (!result.ok) {
        if (!messages_.empty() && messages_.back().role == "assistant") {
            messages_.pop_back();
        }
        if (!messages_.empty() && messages_.back().role == "user" &&
            messages_.back().content == pending_message_) {
            messages_.pop_back();
        }
        input_buffer_ = pending_message_;
        status_text_ = result.message.empty() ? "Falcon request failed." : result.message;
    }
    else {
        if (!messages_.empty() && messages_.back().role == "assistant") {
            messages_.back().content = result.reply;
        }
        else {
            messages_.push_back(app::ChatTurn{"assistant", result.reply});
        }
        status_text_.clear();
    }
    pending_message_.clear();
    rendered_partial_.clear();
    refresh_messages();
    refresh_input();
    refresh_header();
    refresh_buttons();
}

void FalconScreen::clear_chat() {
    if (busy_) {
        set_status("Wait for reply");
        return;
    }
    messages_.clear();
    rendered_partial_.clear();
    status_text_.clear();
    refresh_messages();
    refresh_header();
}

bool FalconScreen::is_printable_key(uint32_t key) {
    return key >= 32 && key <= 126;
}

bool FalconScreen::handle_key(uint32_t key, bool long_pressed) {
    if (key == platform::kKeyPrintScreen) {
        return false;
    }
    if (long_pressed) {
        return false;
    }
    if (key == LV_KEY_ESC) {
        view_model().show_apple_page();
        return true;
    }
    if (key == platform::kKeyCopy) {
        std::string reply;
        for (auto it = messages_.rbegin(); it != messages_.rend(); ++it) {
            if (it->role == "assistant" && !it->content.empty()) {
                reply = trim_copy(it->content);
                break;
            }
        }
        if (!reply.empty()) {
            app::set_clipboard_text(reply);
            set_status("Last reply copied");
        }
        return true;
    }
    if (key == platform::kKeyPaste) {
        const auto& clip = app::clipboard_text();
        if (clip.empty()) {
            set_status("Clipboard is empty");
            return true;
        }
        if (input_buffer_.size() < kMaxInputLength) {
            if (!input_buffer_.empty() && input_buffer_.back() != ' ') {
                input_buffer_.push_back(' ');
            }
            const auto remaining = kMaxInputLength - input_buffer_.size();
            input_buffer_.append(clip, 0, std::min(remaining, clip.size()));
        }
        status_text_.clear();
        refresh_input();
        refresh_header();
        return true;
    }
    if (key == platform::kKeyPageUp || key == platform::kKeyPageDown) {
        if (messages_panel_) {
            lv_obj_scroll_by_bounded(messages_panel_,
                                     0,
                                     key == platform::kKeyPageUp ? 64 : -64,
                                     LV_ANIM_OFF);
        }
        return true;
    }
    if (key == LV_KEY_UP || key == LV_KEY_DOWN) {
        if (messages_panel_) {
            lv_obj_scroll_by_bounded(messages_panel_,
                                     0,
                                     key == LV_KEY_UP ? 28 : -28,
                                     LV_ANIM_OFF);
        }
        return true;
    }
    if (busy_) {
        return true;
    }
    if (key == LV_KEY_ENTER || key == '\r' || key == '\n') {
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

void FalconScreen::worker_timer_cb(lv_timer_t* timer) {
    auto* screen = static_cast<FalconScreen*>(lv_timer_get_user_data(timer));
    if (!screen || !screen->worker_state_) {
        return;
    }
    app::FalconCompletionResult result;
    std::string phase;
    std::string partial;
    bool done = false;
    {
        std::lock_guard<std::mutex> lock(screen->worker_state_->mutex);
        done = screen->worker_state_->done;
        phase = screen->worker_state_->phase;
        partial = screen->worker_state_->partial_reply;
        if (done) {
            result = screen->worker_state_->result;
        }
    }
    if (!done) {
        if (!phase.empty() && phase != screen->status_text_) {
            screen->status_text_ = phase;
            screen->refresh_header();
        }
        if (!partial.empty() && partial != screen->rendered_partial_) {
            screen->rendered_partial_ = partial;
            if (!screen->messages_.empty() &&
                screen->messages_.back().role == "assistant") {
                screen->messages_.back().content = partial;
            }
            else {
                screen->messages_.push_back(app::ChatTurn{"assistant", partial});
            }
            screen->refresh_messages();
        }
        return;
    }
    screen->worker_state_.reset();
    screen->finish_send(result);
}

void FalconScreen::back_button_cb(lv_event_t* event) {
    auto* screen = static_cast<FalconScreen*>(lv_event_get_user_data(event));
    if (screen) {
        screen->view_model().show_apple_page();
    }
}

void FalconScreen::clear_button_cb(lv_event_t* event) {
    auto* screen = static_cast<FalconScreen*>(lv_event_get_user_data(event));
    if (screen) {
        screen->clear_chat();
    }
}

void FalconScreen::send_button_cb(lv_event_t* event) {
    auto* screen = static_cast<FalconScreen*>(lv_event_get_user_data(event));
    if (screen) {
        screen->begin_send();
    }
}

} // namespace screen
