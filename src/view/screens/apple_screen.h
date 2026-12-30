/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include "base_screen.h"

#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace app {
class Paths;
class Settings;
}

namespace platform::camera {
class PreviewSession;
}

namespace screen {

class AppleScreen : public BaseScreen {
public:
    AppleScreen(viewmodel::BaseViewModel& view_model,
                app::AssetManager& assets,
                app::Settings& settings,
                const app::Paths& paths,
                std::function<void(const std::filesystem::path&)> game_capture_confirm_callback = {},
                std::function<void()> game_capture_cancel_callback = {});
    ~AppleScreen() override;

    bool handle_key(uint32_t key, bool long_pressed) override;
    void start_game_capture();

private:
    struct TranscribeState;

    enum class FocusTarget {
        Prompt,
        Galleries,
        Settings,
        Capture,
        Chat,
        AutoBot,
        Falcon,
    };

    enum class ScreenMode {
        Prompt,
        Preview,
        CaptureConfirm,
        Gallery,
    };

    enum class GalleryKind {
        Ai,
        Media,
    };

    enum class ConfirmAction {
        None,
        Capture,
        GenerateFromSelection,
        DeleteGalleryImage,
        GameStartPhoto,
    };

    struct GalleryItem {
        std::filesystem::path path;
        std::string source;
        std::filesystem::file_time_type modified_at{};
    };

    void build_content(lv_obj_t* content) override;
    void refresh_prompt_display();
    void refresh_filter_label();
    void cycle_camera_filter(int direction);
    void refresh_status_display();
    void refresh_focus_display();
    void show_prompt_mode();
    void clear_prompt();
    void toggle_prompt_dictation();
    void begin_prompt_dictation();
    void stop_prompt_dictation_and_transcribe();
    bool voice_ready() const;
    void show_preview_mode();
    void show_capture_confirm_mode();
    void show_gallery_mode(GalleryKind kind);
    void show_generating_overlay(const char* text);
    void hide_generating_overlay();
    void close_gallery_mode();
    void refresh_latest_preview_from_storage(bool force = false);
    void reload_settings_from_disk();
    void update_preview_refresh_timer_period();
    void publish_sync_state();
    void refresh_gallery_display();
    void refresh_gallery_preview();
    void refresh_gallery_status();
    void refresh_gallery_buttons();
    void show_gallery_overlays();
    void hide_gallery_overlays();
    bool generate_image(const std::optional<std::filesystem::path>& source_image_path = std::nullopt);
    bool capture_photo();
    bool capture_live_preview_frame();
    bool save_preview_frame_to_gallery();
    void set_preview_image(const std::filesystem::path& image_path);
    void set_live_preview_frame(const std::vector<uint16_t>& frame, int width, int height);
    void set_gallery_preview_image(const std::filesystem::path& image_path);
    void open_settings();
    void open_gallery(GalleryKind kind);
    void open_galleries_menu();
    void close_galleries_menu();
    void refresh_galleries_menu();
    void activate_gallery_menu_selection();
    void select_gallery_item(std::size_t index);
    void step_gallery_selection(int step);
    void step_gallery_day(int direction);
    std::string compact_model_label() const;
    std::string compact_personality_label() const;
    std::string gallery_title() const;
    static void settings_button_cb(lv_event_t* event);
    static void capture_button_cb(lv_event_t* event);
    static void galleries_button_cb(lv_event_t* event);
    static void chat_button_cb(lv_event_t* event);
    static void autobot_button_cb(lv_event_t* event);
    static void falcon_button_cb(lv_event_t* event);
    static void gallery_menu_ai_cb(lv_event_t* event);
    static void gallery_menu_photos_cb(lv_event_t* event);
    static void gallery_close_button_cb(lv_event_t* event);
    static void gallery_item_cb(lv_event_t* event);
    static void gallery_overlay_activity_cb(lv_event_t* event);
    static void gallery_overlay_timer_cb(lv_timer_t* timer);
    static void preview_refresh_timer_cb(lv_timer_t* timer);
    static void voice_timer_cb(lv_timer_t* timer);
    static std::string to_lvgl_path(const std::filesystem::path& path);
    static bool is_printable_key(uint32_t key);

    app::Settings& settings_;
    const app::Paths& paths_;
    std::string prompt_buffer_;
    lv_obj_t* prompt_card_{nullptr};
    lv_obj_t* prompt_label_{nullptr};
    lv_obj_t* prompt_textarea_{nullptr};
    lv_obj_t* preview_card_{nullptr};
    lv_obj_t* preview_hint_label_{nullptr};
    lv_obj_t* preview_image_{nullptr};
    lv_obj_t* filter_label_{nullptr};
    lv_obj_t* confirm_label_{nullptr};
    lv_obj_t* busy_overlay_{nullptr};
    lv_obj_t* busy_label_{nullptr};
    lv_obj_t* toolbar_row_{nullptr};
    lv_obj_t* settings_button_{nullptr};
    lv_obj_t* capture_button_{nullptr};
    lv_obj_t* galleries_button_{nullptr};
    lv_obj_t* chat_button_{nullptr};
    lv_obj_t* autobot_button_{nullptr};
    lv_obj_t* falcon_button_{nullptr};
    lv_obj_t* gallery_menu_overlay_{nullptr};
    lv_obj_t* gallery_menu_panel_{nullptr};
    lv_obj_t* gallery_menu_ai_row_{nullptr};
    lv_obj_t* gallery_menu_photos_row_{nullptr};
    lv_obj_t* gallery_card_{nullptr};
    lv_obj_t* gallery_header_{nullptr};
    lv_obj_t* gallery_footer_{nullptr};
    lv_obj_t* gallery_title_label_{nullptr};
    lv_obj_t* gallery_preview_card_{nullptr};
    lv_obj_t* gallery_preview_hint_label_{nullptr};
    lv_obj_t* gallery_preview_image_{nullptr};
    lv_obj_t* gallery_info_label_{nullptr};
    lv_obj_t* gallery_nav_label_{nullptr};
    lv_obj_t* gallery_close_button_{nullptr};
    std::vector<GalleryItem> gallery_items_;
    std::vector<uint8_t> gallery_canvas_buffer_;
    std::filesystem::path selected_source_path_;
    std::filesystem::path preview_path_;
    std::string preview_lvgl_path_;
    std::string gallery_preview_path_;
    std::vector<uint8_t> preview_canvas_buffer_;
    std::vector<uint16_t> live_preview_frame_;
    int live_preview_width_{0};
    int live_preview_height_{0};
    std::uint32_t filter_frame_seed_{0};
    std::unique_ptr<platform::camera::PreviewSession> preview_session_;
    std::filesystem::path pending_confirm_source_path_;
    std::filesystem::path last_saved_capture_path_;
    std::function<void(const std::filesystem::path&)> game_capture_confirm_callback_;
    std::function<void()> game_capture_cancel_callback_;
    bool game_capture_mode_{false};
    std::string action_status_;
    GalleryKind gallery_kind_{GalleryKind::Ai};
    ConfirmAction confirm_action_{ConfirmAction::None};
    FocusTarget focus_{FocusTarget::Prompt};
    FocusTarget last_toolbar_focus_{FocusTarget::Galleries};
    bool gallery_menu_open_{false};
    std::size_t gallery_menu_selection_{0};
    ScreenMode mode_{ScreenMode::Prompt};
    std::size_t gallery_selected_index_{0};
    bool live_preview_active_{false};
    bool busy_{false};
    bool voice_recording_{false};
    bool voice_transcribing_{false};
    std::string pending_voice_audio_path_;
    std::shared_ptr<TranscribeState> transcribe_state_;
    lv_timer_t* preview_refresh_timer_{nullptr};
    lv_timer_t* gallery_overlay_timer_{nullptr};
    lv_timer_t* voice_timer_{nullptr};
};

} // namespace screen
