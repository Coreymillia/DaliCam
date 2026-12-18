/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#include "chat_screen.h"

#include "asset_manager.h"
#include "bindings.h"
#include "chat_client.h"
#include "linux_input.h"
#include "paths.h"
#include "settings.h"
#include "theme.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <mutex>
#include <thread>

namespace screen {
namespace {

constexpr std::size_t kMaxInputLength = 1024;
constexpr std::size_t kDisplayMessageLimit = 20;

std::string trim(std::string value) {
    const auto not_space = [](unsigned char ch) {
        return !std::isspace(ch);
    };
    value.erase(value.begin(), std::find_if(value.begin(), value.end(), not_space));
    value.erase(std::find_if(value.rbegin(), value.rend(), not_space).base(), value.end());
    return value;
}

} // namespace

struct ChatScreen::WorkerState {
    std::mutex mutex;
    bool done{false};
    app::ChatCompletionResult result;
};

ChatScreen::ChatScreen(viewmodel::BaseViewModel& view_model,
                       app::AssetManager& assets,
                       app::Settings& settings,
                       const app::Paths& paths)
    : BaseScreen(view_model, assets),
      settings_(settings),
      paths_(paths) {
    init();
    worker_timer_ = lv_timer_create(worker_timer_cb, 120, this);
    load_chat_context();
    refresh_header();
    refresh_messages();
    refresh_input();
    refresh_buttons();
    refresh_focus();
}

ChatScreen::~ChatScreen() {
    if (worker_timer_) {
        lv_timer_delete(worker_timer_);
        worker_timer_ = nullptr;
    }
}

void ChatScreen::build_content(lv_obj_t* content) {
    auto* panel = lv_obj_create(content);
    lv_obj_remove_style_all(panel);
    lv_obj_set_size(panel, LV_PCT(100), LV_PCT(100));
    lv_obj_clear_flag(panel, LV_OBJ_FLAG_SCROLLABLE);
    reactive::bind_theme(panel, view_model().dark_mode_subject(), reactive::ThemeRole::Surface);

    const auto colors = view::palette(view_model().is_dark_mode());

    back_button_ = lv_button_create(panel);
    lv_obj_remove_style_all(back_button_);
    lv_obj_set_size(back_button_, 48, 18);
    lv_obj_align(back_button_, LV_ALIGN_TOP_LEFT, 4, 2);
    lv_obj_add_event_cb(back_button_, back_button_cb, LV_EVENT_CLICKED, this);
    lv_obj_set_style_radius(back_button_, 9, 0);
    lv_obj_set_style_bg_color(back_button_, colors.button, 0);
    lv_obj_set_style_bg_opa(back_button_, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(back_button_, 1, 0);
    lv_obj_set_style_border_color(back_button_, colors.border, 0);
    lv_obj_set_style_pad_hor(back_button_, 4, 0);
    lv_obj_set_style_pad_ver(back_button_, 1, 0);
    auto* back_label = lv_label_create(back_button_);
    lv_label_set_text(back_label, "Image");
    auto* back_font = assets().load_standard_font(9, app::StandardFontWeight::Bold);
    lv_obj_set_style_text_font(back_label, back_font ? back_font : &lv_font_montserrat_10, 0);
    lv_obj_set_style_text_color(back_label, colors.text, 0);
    lv_obj_center(back_label);

    header_label_ = lv_label_create(panel);
    lv_label_set_text(header_label_, "Chat");
    lv_obj_set_size(header_label_, 252, 18);
    lv_label_set_long_mode(header_label_, LV_LABEL_LONG_DOT);
    lv_obj_set_style_text_align(header_label_, LV_TEXT_ALIGN_RIGHT, 0);
    lv_obj_align(header_label_, LV_ALIGN_TOP_RIGHT, -4, 2);
    auto* header_font = assets().load_standard_font(9, app::StandardFontWeight::Bold);
    lv_obj_set_style_text_font(header_label_, header_font ? header_font : &lv_font_montserrat_10, 0);
    reactive::bind_theme(header_label_, view_model().dark_mode_subject(), reactive::ThemeRole::Text);

    messages_panel_ = lv_obj_create(panel);
    lv_obj_remove_style_all(messages_panel_);
    lv_obj_set_size(messages_panel_, 312, 86);
    lv_obj_align(messages_panel_, LV_ALIGN_TOP_MID, 0, 22);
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
    lv_textarea_set_placeholder_text(input_textarea_, "Type a message...");
    auto* input_font = assets().load_standard_font(10, app::StandardFontWeight::Regular);
    lv_obj_set_style_text_font(input_textarea_, input_font ? input_font : &lv_font_montserrat_10, 0);
    lv_obj_set_style_bg_color(input_textarea_, colors.background, 0);
    lv_obj_set_style_text_color(input_textarea_, colors.text, 0);
    lv_obj_set_style_radius(input_textarea_, 6, 0);
    lv_obj_set_style_border_width(input_textarea_, 1, 0);
    lv_obj_set_style_border_color(input_textarea_, colors.border, 0);
    lv_obj_set_style_pad_left(input_textarea_, 6, 0);
    lv_obj_set_style_pad_right(input_textarea_, 6, 0);
    lv_obj_set_style_pad_top(input_textarea_, 2, 0);
    lv_obj_set_style_pad_bottom(input_textarea_, 2, 0);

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

    session_id_ = state.selected_session_id;
    if (session_id_.empty()) {
        const auto sessions = platform::chat::list_sessions(chat_root, store_error);
        if (!sessions.empty()) {
            session_id_ = sessions.front().id;
        }
    }
    messages_.clear();
    session_title_ = "New Chat";
    if (!session_id_.empty()) {
        const auto session = platform::chat::load_session(chat_root, session_id_, store_error);
        if (session) {
            session_title_ = session->title;
            messages_ = session->messages;
        }
        else {
            session_id_.clear();
        }
    }
}

void ChatScreen::refresh_header() {
    if (!header_label_) {
        return;
    }
    std::string text;
    if (busy_) {
        text = "Thinking...";
    }
    else if (!has_api_key_) {
        text = "Set " + provider_name_ + " API key in Settings";
    }
    else if (!status_text_.empty()) {
        text = status_text_;
    }
    else {
        text = personality_name_ + " • " + chat_model_;
    }
    lv_label_set_text(header_label_, text.c_str());
}

void ChatScreen::refresh_messages() {
    if (!messages_panel_ || !lv_obj_is_valid(messages_panel_)) {
        return;
    }
    lv_obj_clean(messages_panel_);
    const auto colors = view::palette(view_model().is_dark_mode());
    if (messages_.empty()) {
        auto* empty = lv_label_create(messages_panel_);
        lv_label_set_text(empty, "Start chatting on the device.\nType a message and press Enter.");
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
    auto* body_font = assets().load_standard_font(10, app::StandardFontWeight::Regular);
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
                                  assistant ? lv_color_hex(0x1d2b22) : lv_color_hex(0x1d3b66),
                                  0);
        lv_obj_set_style_bg_opa(card, LV_OPA_COVER, 0);
        lv_obj_set_style_pad_all(card, 4, 0);

        auto* label = lv_label_create(card);
        lv_obj_set_width(label, LV_PCT(100));
        lv_label_set_long_mode(label, LV_LABEL_LONG_WRAP);
        lv_obj_set_style_text_font(label, body_font ? body_font : &lv_font_montserrat_10, 0);
        lv_obj_set_style_text_color(label, lv_color_hex(0xf0f0f0), 0);
        const std::string text = std::string(assistant ? "Bot: " : "You: ") + message.content;
        lv_label_set_text(label, text.c_str());
    }
    lv_obj_update_layout(messages_panel_);
    lv_obj_scroll_to_y(messages_panel_, LV_COORD_MAX, LV_ANIM_OFF);
}

void ChatScreen::refresh_input() {
    if (!input_textarea_) {
        return;
    }
    lv_textarea_set_text(input_textarea_, input_buffer_.c_str());
    lv_textarea_set_cursor_pos(input_textarea_, LV_TEXTAREA_CURSOR_LAST);
    lv_obj_set_style_border_width(input_textarea_, focus_back_button_ ? 1 : 2, 0);
    const auto colors = view::palette(view_model().is_dark_mode());
    lv_obj_set_style_border_color(input_textarea_,
                                  focus_back_button_ ? colors.border : colors.primary,
                                  0);
}

void ChatScreen::refresh_buttons() {
    if (send_label_) {
        lv_label_set_text(send_label_, busy_ ? "..." : "Send");
    }
    if (back_button_) {
        const auto colors = view::palette(view_model().is_dark_mode());
        lv_obj_set_style_border_width(back_button_, focus_back_button_ ? 2 : 1, 0);
        lv_obj_set_style_border_color(back_button_,
                                      focus_back_button_ ? colors.primary : colors.border,
                                      0);
    }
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
    if (key == LV_KEY_ESC) {
        view_model().show_apple_page();
        return true;
    }

    if (focus_back_button_) {
        if (key == LV_KEY_ENTER || key == '\r' || key == '\n' || key == ' ') {
            view_model().show_apple_page();
            return true;
        }
        if (key == LV_KEY_DOWN || key == LV_KEY_RIGHT) {
            focus_back_button_ = false;
            refresh_focus();
            return true;
        }
        return true;
    }

    if (key == '\t') {
        focus_back_button_ = true;
        refresh_focus();
        return true;
    }

    if (key == LV_KEY_UP && input_buffer_.empty()) {
        focus_back_button_ = true;
        refresh_focus();
        return true;
    }

    if (key == LV_KEY_UP || key == LV_KEY_DOWN) {
        if (messages_panel_) {
            lv_obj_scroll_by(messages_panel_, 0, key == LV_KEY_UP ? 28 : -28, LV_ANIM_OFF);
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
    if (busy_) {
        return;
    }

    const auto chat_root = platform::chat::root_from_settings_path(paths_.settings_file());
    std::string store_error;
    if (session_id_.empty()) {
        session_id_ = platform::chat::make_session_id();
        session_title_ = "New Chat";
        messages_.clear();
    }
    pending_session_id_ = session_id_;
    pending_message_ = message_text;

    std::vector<app::ChatTurn> history;
    std::size_t total_chars = 0;
    for (auto it = messages_.rbegin(); it != messages_.rend() && history.size() < 30; ++it) {
        if (!history.empty() && total_chars + it->content.size() > 24000) {
            break;
        }
        history.push_back(app::ChatTurn{it->role, it->content});
        total_chars += it->content.size();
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
    const auto system_prompt = personality_prompt_;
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
}

void ChatScreen::finish_send(const app::ChatCompletionResult& result) {
    if (!result.ok) {
        busy_ = false;
        input_buffer_ = pending_message_;
        status_text_ = result.message.empty() ? "Chat request failed." : result.message;
        refresh_header();
        refresh_input();
        refresh_buttons();
        return;
    }

    const auto chat_root = platform::chat::root_from_settings_path(paths_.settings_file());
    std::string store_error;
    (void) platform::chat::ensure_directories(chat_root, store_error);
    auto session = platform::chat::load_session(chat_root, pending_session_id_, store_error);
    if (!session) {
        platform::chat::Session fresh;
        fresh.id = pending_session_id_;
        fresh.title = "New Chat";
        fresh.created_at = platform::chat::make_message_timestamp();
        fresh.updated_at = fresh.created_at;
        session = std::move(fresh);
    }
    const auto now = platform::chat::make_message_timestamp();
    session->messages.push_back(platform::chat::Message{"user", pending_message_, now});
    session->messages.push_back(platform::chat::Message{"assistant", result.reply, now});
    if (session->title.empty() || session->title == "New Chat") {
        session->title = platform::chat::make_session_title(pending_message_);
    }
    if (session->created_at.empty()) {
        session->created_at = now;
    }
    session->updated_at = now;
    const bool saved = platform::chat::save_session(chat_root, *session, store_error);
    auto state = platform::chat::load_state(chat_root, store_error);
    state.selected_session_id = session->id;
    (void) platform::chat::save_state(chat_root, state, store_error);

    session_id_ = session->id;
    session_title_ = session->title;
    messages_ = session->messages;
    busy_ = false;
    status_text_ = saved ? std::string() : std::string("Reply shown, but save failed");
    refresh_header();
    refresh_messages();
    refresh_input();
    refresh_buttons();
}

void ChatScreen::worker_timer_cb(lv_timer_t* timer) {
    auto* screen = static_cast<ChatScreen*>(lv_timer_get_user_data(timer));
    if (!screen || !screen->worker_state_) {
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
        screen->view_model().show_apple_page();
    }
}

void ChatScreen::send_button_cb(lv_event_t* event) {
    auto* screen = static_cast<ChatScreen*>(lv_event_get_user_data(event));
    if (screen) {
        screen->begin_send();
    }
}

} // namespace screen
