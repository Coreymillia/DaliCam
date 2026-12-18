/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include "base_screen.h"
#include "chat_store.h"

#include <atomic>
#include <memory>
#include <string>
#include <vector>

namespace app {
class Paths;
class Settings;
struct ChatCompletionResult;
struct VoiceTranscriptionResult;
struct VoiceSynthesisResult;
}

namespace screen {

class ChatScreen : public BaseScreen {
public:
    ChatScreen(viewmodel::BaseViewModel& view_model,
               app::AssetManager& assets,
               app::Settings& settings,
               const app::Paths& paths);
    ~ChatScreen() override;

    bool handle_key(uint32_t key, bool long_pressed) override;

private:
    struct WorkerState;
    struct TranscribeState;
    struct SpeakState;
    enum class FocusControl {
        Input,
        Image,
        Talk,
        Mute,
    };

    void build_content(lv_obj_t* content) override;
    void load_chat_context();
    void refresh_header();
    void refresh_messages();
    void refresh_input();
    void refresh_buttons();
    void refresh_focus();
    void begin_send();
    void finish_send(const app::ChatCompletionResult& result);
    void begin_recording();
    void stop_recording_and_transcribe();
    void start_speaking(const std::string& reply);
    void toggle_mute();
    void set_status(std::string status);
    bool voice_ready() const;
    void activate_focused_control();
    static bool is_printable_key(uint32_t key);
    static void worker_timer_cb(lv_timer_t* timer);
    static void back_button_cb(lv_event_t* event);
    static void talk_button_cb(lv_event_t* event);
    static void mute_button_cb(lv_event_t* event);
    static void send_button_cb(lv_event_t* event);

    app::Settings& settings_;
    const app::Paths& paths_;
    std::string input_buffer_;
    std::string status_text_;
    std::string session_id_;
    std::string session_title_;
    std::string personality_id_;
    std::string personality_name_;
    std::string personality_prompt_;
    std::string provider_name_;
    std::string chat_model_;
    std::vector<platform::chat::Message> messages_;
    bool has_api_key_{false};
    bool has_gemini_key_{false};
    bool voice_enabled_{false};
    bool busy_{false};
    bool recording_{false};
    bool transcribing_{false};
    bool speaking_{false};
    std::shared_ptr<std::atomic_bool> muted_{std::make_shared<std::atomic_bool>(false)};
    FocusControl focus_control_{FocusControl::Input};
    std::string pending_message_;
    std::string pending_session_id_;
    std::string pending_audio_path_;
    std::string pending_tts_path_;
    lv_obj_t* back_button_{nullptr};
    lv_obj_t* talk_button_{nullptr};
    lv_obj_t* talk_label_{nullptr};
    lv_obj_t* mute_button_{nullptr};
    lv_obj_t* mute_label_{nullptr};
    lv_obj_t* header_label_{nullptr};
    lv_obj_t* messages_panel_{nullptr};
    lv_obj_t* input_textarea_{nullptr};
    lv_obj_t* send_button_{nullptr};
    lv_obj_t* send_label_{nullptr};
    lv_timer_t* worker_timer_{nullptr};
    std::shared_ptr<WorkerState> worker_state_;
    std::shared_ptr<TranscribeState> transcribe_state_;
    std::shared_ptr<SpeakState> speak_state_;
};

} // namespace screen
