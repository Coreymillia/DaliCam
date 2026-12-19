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
#include "voice_client.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <filesystem>
#include <mutex>
#include <thread>

namespace screen {
namespace {

constexpr std::size_t kMaxInputLength = 1024;
constexpr std::size_t kDisplayMessageLimit = 20;
std::atomic<std::uint64_t> next_speak_generation{0};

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
}

void ChatScreen::build_content(lv_obj_t* content) {
    auto* panel = lv_obj_create(content);
    lv_obj_remove_style_all(panel);
    lv_obj_set_size(panel, LV_PCT(100), LV_PCT(100));
    lv_obj_clear_flag(panel, LV_OBJ_FLAG_SCROLLABLE);
    reactive::bind_theme(panel, view_model().dark_mode_subject(), reactive::ThemeRole::Surface);

    const auto colors = view::palette(view_model().is_dark_mode());

    const auto make_top_button = [&](const char* text, int x, lv_obj_t** label_out) {
        auto* button = lv_button_create(panel);
        lv_obj_remove_style_all(button);
        lv_obj_set_size(button, 44, 18);
        lv_obj_align(button, LV_ALIGN_TOP_LEFT, x, 2);
        lv_obj_set_style_radius(button, 9, 0);
        lv_obj_set_style_bg_color(button, colors.button, 0);
        lv_obj_set_style_bg_opa(button, LV_OPA_COVER, 0);
        lv_obj_set_style_border_width(button, 1, 0);
        lv_obj_set_style_border_color(button, colors.border, 0);
        lv_obj_set_style_pad_hor(button, 2, 0);
        lv_obj_set_style_pad_ver(button, 1, 0);
        auto* label = lv_label_create(button);
        lv_label_set_text(label, text);
        auto* font = assets().load_standard_font(9, app::StandardFontWeight::Bold);
        lv_obj_set_style_text_font(label, font ? font : &lv_font_montserrat_10, 0);
        lv_obj_set_style_text_color(label, colors.text, 0);
        lv_obj_center(label);
        if (label_out) {
            *label_out = label;
        }
        return button;
    };

    back_button_ = make_top_button("Image", 4, nullptr);
    lv_obj_add_event_cb(back_button_, back_button_cb, LV_EVENT_CLICKED, this);
    talk_button_ = make_top_button("Talk", 50, &talk_label_);
    lv_obj_add_event_cb(talk_button_, talk_button_cb, LV_EVENT_CLICKED, this);
    mute_button_ = make_top_button("Mute", 96, &mute_label_);
    lv_obj_add_event_cb(mute_button_, mute_button_cb, LV_EVENT_CLICKED, this);

    header_label_ = lv_label_create(panel);
    lv_label_set_text(header_label_, "Chat");
    lv_obj_set_size(header_label_, 172, 18);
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
    has_gemini_key_ = !settings_.gemini_api_key.empty();
    voice_enabled_ = settings_.voice_mode_enabled;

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
    if (recording_) {
        text = "Recording... Fn+P to stop";
    }
    else if (transcribing_) {
        text = "Transcribing...";
    }
    else if (busy_) {
        text = "Thinking...";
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
    if (talk_label_) {
        lv_label_set_text(talk_label_, recording_ ? "Stop" : "Talk");
        lv_obj_set_style_text_color(talk_label_,
                                    voice_ready() ? colors.text : colors.text_disabled,
                                    0);
    }
    if (mute_label_) {
        lv_label_set_text(mute_label_, muted_->load() ? "Unmute" : "Mute");
        lv_obj_set_style_text_color(mute_label_,
                                    voice_ready() ? colors.text : colors.text_disabled,
                                    0);
    }
    const auto style_button = [&](lv_obj_t* button, bool focused) {
        if (!button) {
            return;
        }
        lv_obj_set_style_border_width(button, focused ? 2 : 1, 0);
        lv_obj_set_style_border_color(button, focused ? colors.primary : colors.border, 0);
    };
    style_button(back_button_, focus_control_ == FocusControl::Image);
    style_button(talk_button_, focus_control_ == FocusControl::Talk);
    style_button(mute_button_, focus_control_ == FocusControl::Mute);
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
    if (key == LV_KEY_ESC) {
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
            return true;
        }
        if (key == LV_KEY_HOME || key == LV_KEY_END) {
            lv_obj_scroll_to_y(messages_panel_,
                               key == LV_KEY_HOME ? 0 : LV_COORD_MAX,
                               LV_ANIM_OFF);
            return true;
        }
    }

    if (focus_control_ != FocusControl::Input) {
        if (key == LV_KEY_ENTER || key == '\r' || key == '\n' || key == ' ') {
            activate_focused_control();
            return true;
        }
        if (key == '\t') {
            switch (focus_control_) {
                case FocusControl::Image: focus_control_ = FocusControl::Talk; break;
                case FocusControl::Talk: focus_control_ = FocusControl::Mute; break;
                case FocusControl::Mute: focus_control_ = FocusControl::Input; break;
                default: focus_control_ = FocusControl::Input; break;
            }
            refresh_focus();
            return true;
        }
        if (key == LV_KEY_DOWN || key == LV_KEY_RIGHT || key == LV_KEY_LEFT) {
            focus_control_ = FocusControl::Input;
            refresh_focus();
            return true;
        }
        return true;
    }

    if (key == '\t') {
        focus_control_ = FocusControl::Image;
        refresh_focus();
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

    if (recording_) {
        if (key == LV_KEY_ENTER || key == '\r' || key == '\n') {
            stop_recording_and_transcribe();
            return true;
        }
        return true;
    }

    if (busy_ || transcribing_) {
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

void ChatScreen::activate_focused_control() {
    switch (focus_control_) {
        case FocusControl::Image:
            view_model().show_apple_page();
            break;
        case FocusControl::Talk:
            if (recording_) {
                stop_recording_and_transcribe();
            }
            else {
                begin_recording();
            }
            break;
        case FocusControl::Mute:
            toggle_mute();
            break;
        case FocusControl::Input:
            break;
    }
}

void ChatScreen::begin_recording() {
    if (recording_ || busy_ || transcribing_) {
        return;
    }
    if (!voice_enabled_) {
        set_status("Enable Voice mode in Settings");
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
        status_text_ = "Set Gemini API key in Settings";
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
    if (!voice_ready() || muted_->load() || reply.empty()) {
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
        for (std::size_t index = 0; index < chunks.size(); ++index) {
            if (state->cancelled.load() || muted->load()) {
                break;
            }
            const auto output_path = temp_dir /
                ("chat-voice-reply-" + std::to_string(generation) + "-" +
                 std::to_string(index) + ".wav");
            auto result = app::synthesize_voice_speech(
                api_key,
                chunks[index],
                voice,
                output_path,
                temp_dir,
                index == 0 ? app::kTtsLeadingSilenceMs : 0);
            if (!result.ok) {
                if (!state->cancelled.load() && !muted->load()) {
                    std::lock_guard<std::mutex> lock(state->mutex);
                    state->synthesis_failed = true;
                    state->error = result.message.empty() ? "Voice synthesis failed." : result.message;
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

void ChatScreen::toggle_mute() {
    const bool next = !muted_->load();
    muted_->store(next);
    if (next) {
        cancel_speaking();
    }
    refresh_buttons();
    refresh_header();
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
    const bool saved = platform::chat::save_session(
        chat_root,
        *session,
        store_error,
        platform::chat::history_limit_bytes(settings_.chat_history_limit_mb));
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
    if (saved) {
        start_speaking(result.reply);
    }
}

void ChatScreen::worker_timer_cb(lv_timer_t* timer) {
    auto* screen = static_cast<ChatScreen*>(lv_timer_get_user_data(timer));
    if (!screen) {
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
                screen->status_text_.clear();
                screen->refresh_input();
                screen->refresh_header();
                if (!screen->busy_) {
                    screen->begin_send();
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

void ChatScreen::talk_button_cb(lv_event_t* event) {
    auto* screen = static_cast<ChatScreen*>(lv_event_get_user_data(event));
    if (!screen) {
        return;
    }
    if (screen->recording_) {
        screen->stop_recording_and_transcribe();
    }
    else {
        screen->begin_recording();
    }
}

void ChatScreen::mute_button_cb(lv_event_t* event) {
    auto* screen = static_cast<ChatScreen*>(lv_event_get_user_data(event));
    if (screen) {
        screen->toggle_mute();
    }
}

void ChatScreen::send_button_cb(lv_event_t* event) {
    auto* screen = static_cast<ChatScreen*>(lv_event_get_user_data(event));
    if (screen) {
        screen->begin_send();
    }
}

} // namespace screen
