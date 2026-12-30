/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include "base_screen.h"
#include "chat_store.h"

#include <atomic>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace app {
class Paths;
class Settings;
struct ChatCompletionResult;
struct VoiceTranscriptionResult;
struct VoiceSynthesisResult;
struct WordGamePreset;
}

namespace screen {

class ChatScreen : public BaseScreen {
public:
    ChatScreen(viewmodel::BaseViewModel& view_model,
               app::AssetManager& assets,
               app::Settings& settings,
               const app::Paths& paths,
               std::string word_game_preset_id = {},
               std::string initial_source_image = {},
               std::function<void()> request_capture_callback = {},
               bool allow_auto_capture = true);
    ~ChatScreen() override;

    bool handle_key(uint32_t key, bool long_pressed) override;
    bool switch_to_mode(bool game_mode, bool auto_start_new_game = false);

private:
    struct WorkerState;
    struct TranscribeState;
    struct SpeakState;
    struct ImageState;
    enum class FocusControl {
        Input,
        Image,
        ModeToggle,
        NewChat,
        ClearChat,
        History,
        VoiceToggle,
        ReadToggle,
        ReadingView,
    };

    void build_content(lv_obj_t* content) override;
    void load_chat_context();
    void refresh_header();
    void refresh_messages();
    void refresh_reading_view();
    void refresh_reading_layout();
    void refresh_input();
    void refresh_buttons();
    void refresh_focus();
    void begin_send();
    void finish_send(const app::ChatCompletionResult& result);
    void start_word_game_starter();
    void ensure_adventure_setup_message();
    void create_photo_adventure_session(const std::string& source_ref);
    void request_adventure_capture();
    void refresh_adventure_image_config();
    void show_adventure_confirm();
    void hide_adventure_confirm();
    void start_adventure_image(const std::string& prompt,int message_index);
    void update_selected_chat_image_from_scroll();
    void refresh_chat_image_selection();
    void open_image_viewer(int message_index);
    void close_image_viewer();
    void show_viewer_image();
    void step_viewer_image(int delta);
    const app::WordGamePreset* active_word_game_preset() const;
    std::string current_system_prompt() const;
    void begin_recording();
    void stop_recording_and_transcribe();
    void start_speaking(const std::string& reply);
    void cancel_speaking();
    void toggle_voice_mode();
    void toggle_read_mode();
    void toggle_reading_view();
    void reset_reading_scroll();
    bool reading_view_active() const;
    void new_chat();
    void clear_chat();
    void toggle_mode();
    void open_history();
    void close_history();
    void refresh_history_popup();
    void select_history_index(int delta);
    void load_selected_history();
    void show_clear_confirm();
    void hide_clear_confirm();
    void show_new_game_picker();
    void hide_new_game_picker();
    void refresh_new_game_picker();
    void select_new_game_index(int delta);
    void start_selected_new_game();
    void start_new_game_with_preset(const app::WordGamePreset& preset);
    bool create_new_session(std::string& error);
    void save_selected_session_state(std::string_view session_id);
    bool conversation_actions_locked() const;
    void set_status(std::string status);
    bool voice_ready() const;
    void activate_focused_control();
    static bool is_printable_key(uint32_t key);
    static void worker_timer_cb(lv_timer_t* timer);
    static void back_button_cb(lv_event_t* event);
    static void mode_button_cb(lv_event_t* event);
    static void new_chat_button_cb(lv_event_t* event);
    static void clear_chat_button_cb(lv_event_t* event);
    static void history_button_cb(lv_event_t* event);
    static void voice_button_cb(lv_event_t* event);
    static void read_button_cb(lv_event_t* event);
    static void read_mode_changed_cb(lv_observer_t* observer, lv_subject_t* subject);
    static void reading_view_button_cb(lv_event_t* event);
    static void reading_timer_cb(lv_timer_t* timer);
    static void chat_font_size_changed_cb(lv_observer_t* observer, lv_subject_t* subject);
    static void chat_color_theme_changed_cb(lv_observer_t* observer, lv_subject_t* subject);
    static void history_row_clicked_cb(lv_event_t* event);
    static void new_game_row_clicked_cb(lv_event_t* event);
    static void chat_image_card_cb(lv_event_t* event);
    static void image_viewer_close_cb(lv_event_t* event);
    static void send_button_cb(lv_event_t* event);

    app::Settings& settings_;
    const app::Paths& paths_;
    std::string requested_word_game_preset_id_;
    std::string active_word_game_id_;
    std::string initial_source_image_;
    std::string source_image_;
    std::function<void()> request_capture_callback_;
    bool allow_auto_capture_{true};
    bool request_capture_after_load_{false};
    bool auto_start_word_game_{false};
    std::string input_buffer_;
    std::string status_text_;
    std::string session_id_;
    std::string session_title_;
    std::string personality_id_;
    std::string personality_name_;
    std::string personality_prompt_;
    std::string provider_name_;
    std::string chat_model_;
    std::string image_provider_name_;
    std::string image_model_;
    std::string image_cost_note_;
    std::vector<platform::chat::Message> messages_;
    bool has_api_key_{false};
    bool has_gemini_key_{false};
    bool voice_enabled_{false};
    bool busy_{false};
    bool recording_{false};
    bool transcribing_{false};
    bool speaking_{false};
    bool adventure_confirmed_{false};
    std::shared_ptr<std::atomic_bool> muted_{std::make_shared<std::atomic_bool>(false)};
    FocusControl focus_control_{FocusControl::Input};
    std::string pending_message_;
    std::string pending_session_id_;
    std::string pending_audio_path_;
    lv_obj_t* back_button_{nullptr};
    lv_obj_t* mode_button_{nullptr};
    lv_obj_t* mode_caption_label_{nullptr};
    lv_obj_t* new_chat_button_{nullptr};
    lv_obj_t* clear_chat_button_{nullptr};
    lv_obj_t* history_button_{nullptr};
    lv_obj_t* voice_button_{nullptr};
    lv_obj_t* voice_label_{nullptr};
    lv_obj_t* read_button_{nullptr};
    lv_obj_t* reading_button_{nullptr};
    lv_obj_t* reading_bubble_{nullptr};
    lv_obj_t* reading_label_{nullptr};
    lv_timer_t* reading_timer_{nullptr};
    double reading_scroll_accum_{0.0};
    bool reading_end_paused_{false};
    std::uint32_t reading_end_pause_until_{0};
    lv_observer_t* read_mode_observer_{nullptr};
    lv_observer_t* chat_font_size_observer_{nullptr};
    lv_observer_t* chat_color_theme_observer_{nullptr};
    lv_obj_t* header_label_{nullptr};
    lv_obj_t* messages_panel_{nullptr};
    lv_obj_t* history_popup_{nullptr};
    lv_obj_t* history_title_label_{nullptr};
    lv_obj_t* history_list_{nullptr};
    lv_obj_t* new_game_overlay_{nullptr};
    lv_obj_t* new_game_title_label_{nullptr};
    lv_obj_t* new_game_hint_label_{nullptr};
    lv_obj_t* new_game_list_{nullptr};
    std::vector<lv_obj_t*> new_game_rows_;
    lv_obj_t* clear_confirm_overlay_{nullptr};
    lv_obj_t* adventure_confirm_overlay_{nullptr};
    lv_obj_t* adventure_confirm_hint_{nullptr};
    lv_obj_t* image_viewer_overlay_{nullptr};
    lv_obj_t* image_viewer_canvas_{nullptr};
    lv_obj_t* image_viewer_caption_{nullptr};
    lv_obj_t* input_textarea_{nullptr};
    lv_obj_t* send_button_{nullptr};
    lv_obj_t* send_label_{nullptr};
    std::vector<platform::chat::SessionSummary> history_sessions_;
    std::vector<lv_obj_t*> history_rows_;
    std::size_t history_selected_index_{0};
    bool history_open_{false};
    bool new_game_picker_open_{false};
    std::size_t new_game_selected_index_{0};
    bool clear_confirm_open_{false};
    bool adventure_confirm_open_{false};
    bool image_viewer_open_{false};
    int selected_chat_image_index_{-1};
    int viewer_image_index_{0};
    std::vector<std::size_t> viewer_image_message_indices_;
    std::vector<std::uint8_t> image_viewer_buffer_;
    lv_timer_t* worker_timer_{nullptr};
    std::shared_ptr<WorkerState> worker_state_;
    std::shared_ptr<TranscribeState> transcribe_state_;
    std::shared_ptr<SpeakState> speak_state_;
    std::shared_ptr<ImageState> image_state_;
    struct ChatImageCard {
        lv_obj_t* card{nullptr};
        std::size_t message_index{0};
        std::string image_file;
    };
    std::vector<ChatImageCard> chat_image_cards_;
    std::vector<std::vector<uint8_t>> message_image_buffers_;
};

} // namespace screen
