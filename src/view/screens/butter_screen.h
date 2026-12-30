/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include "base_screen.h"
#include "../../app/autobot_config.h"
#include "../../app/model_catalog.h"
#include "../../app/pixeljoy_client.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>

namespace app {
class Paths;
class Settings;
}

namespace screen {

class ButterScreen : public BaseScreen {
public:
    ButterScreen(viewmodel::BaseViewModel& view_model,
                 app::AssetManager& assets,
                 app::Settings& settings,
                 const app::Paths& paths);
    ~ButterScreen() override;

    bool handle_key(uint32_t key, bool long_pressed) override;

private:
    enum class FocusField {
        ApiGroup,
        Provider,
        ApiKey,
        Model,
        ChatGroup,
        ChatProvider,
        ChatModel,
        DeepSeekKey,
        ChatPersonality,
        ChatFont,
        ChatTheme,
        ChatReadingView,
        ChatReadingScroll,
        ChatReadingSpeed,
        VoiceMode,
        Voice,
        WordGameGroup,
        WordGamePreset,
        WordGamePlay,
        Personality,
        CameraFilter,
        Screensaver,
        ScreensaverTimeout,
        WebUiQr,
        QrCodes,
        Games,
        Falcon,
        AutoBotGroup,
        AutoBotGroqKey,
        AutoBotGroqModel,
        AutoBotGroqSwitch,
        AutoBotChatProvider,
        AutoBotChatModel,
        AutoBotMode,
        AutoBotContentSource,
        AutoBotRequests,
        AutoBotNwsMix,
        AutoBotLatitude,
        AutoBotLongitude,
        AutoBotPauseGroq,
        AutoBotPixelJoy,
        AutoBotPixelJoyAddress,
        AutoBotPixelJoyColor,
        AutoBotPixelJoyFont,
        AutoBotPixelJoySpeed,
        AutoBotPixelJoyFlip,
        AutoBotPixelJoySource,
    };

    void build_content(lv_obj_t* content) override;

    void refresh_provider_display();
    void refresh_active_api_key_display();
    void refresh_active_model_display();
    void refresh_active_chat_model_display();
    void refresh_chat_provider_display();
    void refresh_deepseek_api_key_display();
    void refresh_personality_display();
    void refresh_chat_personality_display();
    void refresh_chat_font_display();
    void refresh_chat_theme_display();
    void refresh_chat_reading_view_display();
    void refresh_chat_reading_scroll_display();
    void refresh_chat_reading_speed_display();
    void refresh_voice_mode_display();
    void refresh_voice_display();
    void refresh_word_game_group_display();
    void refresh_word_game_preset_display();
    void refresh_camera_filter_display();
    void refresh_screensaver_mode_display();
    void refresh_screensaver_timeout_display();
    void refresh_falcon_display();
    void activate_falcon_row();
    void refresh_autobot_group_display();
    void refresh_autobot_display();
    void refresh_autobot_key_display();
    void refresh_autobot_coords_display();
    void refresh_autobot_chat_provider_display();
    void refresh_autobot_chat_model_display();
    void refresh_autobot_groq_model_display();
    void refresh_autobot_groq_switch_display();
    void refresh_autobot_quota_display();
    void refresh_autobot_mode_display();
    void refresh_autobot_source_display();
    void refresh_autobot_pause_display();
    void refresh_autobot_pixeljoy_display();
    void refresh_autobot_pixeljoy_address_display();
    void refresh_autobot_pixeljoy_color_display();
    void refresh_autobot_pixeljoy_font_display();
    void refresh_autobot_pixeljoy_speed_display();
    void refresh_autobot_pixeljoy_flip_display();
    void refresh_autobot_pixeljoy_source_display();
    void refresh_autobot_numeric_display();
    void toggle_autobot_group();
    void start_pixeljoy_scan();
    void close_pixeljoy_scan_overlay();
    void refresh_pixeljoy_scan_overlay();
    bool pixeljoy_scan_overlay_visible() const;
    void select_pixeljoy_scan_index(int delta);
    void apply_pixeljoy_scan_selection();
    void send_pixeljoy_current_preview();
    void refresh_status_display();
    void refresh_focus_display();
    void refresh_group_display();
    void apply_group_visibility();
    void toggle_api_group();
    void toggle_chat_group();
    void toggle_word_game_group();
    bool field_visible(FocusField field) const;
    void open_qr_overlay();
    void close_qr_overlay();
    bool qr_overlay_visible() const;
    void set_focus(FocusField field);
    void focus_previous();
    void focus_next();
    void select_previous_provider();
    void select_next_provider();
    void select_provider_by_index(std::size_t index);
    void select_previous_model();
    void select_next_model();
    void select_model_by_index(std::size_t index);
    void select_previous_chat_provider();
    void select_next_chat_provider();
    void select_chat_provider_by_index(std::size_t index);
    void select_previous_chat_model();
    void select_next_chat_model();
    void select_chat_model_by_index(std::size_t index);
    void select_previous_chat_personality();
    void select_next_chat_personality();
    void select_chat_personality_by_index(std::size_t index);
    void select_previous_chat_font_size();
    void select_next_chat_font_size();
    void select_chat_font_size_by_index(std::size_t index);
    void select_previous_chat_theme();
    void select_next_chat_theme();
    void select_chat_theme_by_index(std::size_t index);
    void select_previous_chat_reading_view();
    void select_next_chat_reading_view();
    void select_chat_reading_view_by_index(std::size_t index);
    void select_previous_chat_reading_scroll();
    void select_next_chat_reading_scroll();
    void select_chat_reading_scroll_by_index(std::size_t index);
    void select_previous_chat_reading_speed();
    void select_next_chat_reading_speed();
    void select_chat_reading_speed_by_index(std::size_t index);
    void select_previous_voice();
    void select_next_voice();
    void select_voice_by_index(std::size_t index);
    void select_previous_word_game_preset();
    void select_next_word_game_preset();
    void select_word_game_preset_by_index(std::size_t index);
    void select_previous_personality();
    void select_next_personality();
    void select_personality_by_index(std::size_t index);
    void select_previous_camera_filter();
    void select_next_camera_filter();
    void select_camera_filter_by_index(std::size_t index);
    void select_previous_screensaver_mode();
    void select_next_screensaver_mode();
    void select_screensaver_mode_by_index(std::size_t index);
    void select_previous_screensaver_timeout();
    void select_next_screensaver_timeout();
    void select_screensaver_timeout_by_index(std::size_t index);
    void select_previous_autobot_chat_provider();
    void select_next_autobot_chat_provider();
    void select_autobot_chat_provider_by_index(std::size_t index);
    void select_previous_autobot_groq_model();
    void select_next_autobot_groq_model();
    void select_autobot_groq_model_by_index(std::size_t index);
    void adjust_autobot_groq_soft_limit(int delta);
    void select_previous_autobot_chat_model();
    void select_next_autobot_chat_model();
    void select_autobot_chat_model_by_index(std::size_t index);
    void select_previous_autobot_mode();
    void select_next_autobot_mode();
    void select_autobot_mode_by_index(std::size_t index);
    void select_previous_autobot_source();
    void select_next_autobot_source();
    void select_autobot_source_by_index(std::size_t index);
    void select_previous_autobot_pixeljoy();
    void select_next_autobot_pixeljoy();
    void select_autobot_pixeljoy_by_index(std::size_t index);
    void select_previous_autobot_pixeljoy_color();
    void select_next_autobot_pixeljoy_color();
    void select_autobot_pixeljoy_color_by_index(std::size_t index);
    void select_previous_autobot_pixeljoy_font();
    void select_next_autobot_pixeljoy_font();
    void select_autobot_pixeljoy_font_by_index(std::size_t index);
    void select_previous_autobot_pixeljoy_speed();
    void select_next_autobot_pixeljoy_speed();
    void select_autobot_pixeljoy_speed_by_index(std::size_t index);
    void select_previous_autobot_pixeljoy_source();
    void select_next_autobot_pixeljoy_source();
    void select_autobot_pixeljoy_source_by_index(std::size_t index);
    void adjust_autobot_requests(int delta);
    void adjust_autobot_nws_mix(int delta);
    std::string_view selected_autobot_chat_provider() const;
    std::string_view selected_autobot_chat_model() const;
    std::string_view selected_autobot_mode() const;
    std::string_view selected_autobot_content_source() const;
    static std::size_t autobot_chat_provider_index_for(std::string_view provider);
    static std::size_t autobot_chat_model_index_for(std::string_view provider,
                                                    std::string_view model);
    static std::size_t autobot_chat_model_count(std::string_view provider);
    static std::string_view autobot_chat_model_id_at(std::string_view provider,
                                                     std::size_t index);
    static std::string_view autobot_chat_model_label_at(std::string_view provider,
                                                        std::size_t index);
    static std::size_t autobot_mode_index_for(std::string_view mode);
    static std::size_t autobot_content_source_index_for(std::string_view source);
    std::string_view selected_screensaver_mode_id() const;
    std::uint32_t selected_screensaver_idle_seconds() const;
    static std::size_t screensaver_mode_index_for(std::string_view mode);
    static std::size_t screensaver_timeout_index_for(std::uint32_t seconds);
    bool save_settings();
    std::string& active_api_key_buffer();
    const std::string& active_api_key_buffer() const;
    static std::size_t gemini_model_index_for(std::string_view model);
    static std::size_t openai_model_index_for(std::string_view model);
    static std::size_t meta_model_index_for(std::string_view model);
    static std::size_t gemini_chat_model_index_for(std::string_view model);
    static std::size_t openai_chat_model_index_for(std::string_view model);
    static std::size_t meta_chat_model_index_for(std::string_view model);
    static std::size_t deepseek_chat_model_index_for(std::string_view model);
    static std::size_t voice_index_for(std::string_view voice);
    static std::size_t word_game_preset_index_for(std::string_view preset_id);
    static std::size_t personality_index_for(std::string_view personality_id);
    std::string_view selected_gemini_model() const;
    std::string_view selected_openai_model() const;
    std::string_view selected_meta_model() const;
    std::string_view selected_gemini_chat_model() const;
    std::string_view selected_openai_chat_model() const;
    std::string_view selected_meta_chat_model() const;
    std::string_view selected_deepseek_chat_model() const;
    std::string_view selected_voice_name() const;
    app::ChatProvider selected_chat_provider() const;
    std::string_view selected_personality_id() const;
    app::GenerationProvider selected_provider() const;
    static void provider_dropdown_changed_cb(lv_event_t* event);
    static void model_dropdown_changed_cb(lv_event_t* event);
    static void chat_provider_dropdown_changed_cb(lv_event_t* event);
    static void chat_model_dropdown_changed_cb(lv_event_t* event);
    static void personality_dropdown_changed_cb(lv_event_t* event);
    static void chat_personality_dropdown_changed_cb(lv_event_t* event);
    static void chat_font_dropdown_changed_cb(lv_event_t* event);
    static void chat_theme_dropdown_changed_cb(lv_event_t* event);
    static void chat_reading_view_dropdown_changed_cb(lv_event_t* event);
    static void chat_reading_scroll_dropdown_changed_cb(lv_event_t* event);
    static void chat_reading_speed_dropdown_changed_cb(lv_event_t* event);
    static void voice_mode_dropdown_changed_cb(lv_event_t* event);
    static void voice_dropdown_changed_cb(lv_event_t* event);
    static void word_game_preset_dropdown_changed_cb(lv_event_t* event);
    static void word_game_play_row_clicked_cb(lv_event_t* event);
    static void camera_filter_dropdown_changed_cb(lv_event_t* event);
    static void screensaver_mode_dropdown_changed_cb(lv_event_t* event);
    static void screensaver_timeout_dropdown_changed_cb(lv_event_t* event);
    static void webui_qr_row_clicked_cb(lv_event_t* event);
    static void qr_row_clicked_cb(lv_event_t* event);
    static void games_row_clicked_cb(lv_event_t* event);
    static void falcon_row_clicked_cb(lv_event_t* event);
    static void falcon_timer_cb(lv_timer_t* timer);
    static void autobot_chat_provider_dropdown_changed_cb(lv_event_t* event);
    static void autobot_chat_model_dropdown_changed_cb(lv_event_t* event);
    static void autobot_groq_model_dropdown_changed_cb(lv_event_t* event);
    static void autobot_mode_dropdown_changed_cb(lv_event_t* event);
    static void autobot_source_dropdown_changed_cb(lv_event_t* event);
    static void autobot_pause_dropdown_changed_cb(lv_event_t* event);
    static void autobot_pixeljoy_dropdown_changed_cb(lv_event_t* event);
    static void autobot_pixeljoy_color_dropdown_changed_cb(lv_event_t* event);
    static void autobot_pixeljoy_font_dropdown_changed_cb(lv_event_t* event);
    static void autobot_pixeljoy_speed_dropdown_changed_cb(lv_event_t* event);
    static void autobot_pixeljoy_flip_dropdown_changed_cb(lv_event_t* event);
    static void autobot_pixeljoy_source_dropdown_changed_cb(lv_event_t* event);
    static void pixeljoy_scan_row_clicked_cb(lv_event_t* event);
    static void pixeljoy_timer_cb(lv_timer_t* timer);
    static void qr_overlay_clicked_cb(lv_event_t* event);

    app::Settings& settings_;
    const app::Paths& paths_;
    std::string gemini_api_key_buffer_;
    std::string openai_api_key_buffer_;
    std::string meta_api_key_buffer_;
    std::string deepseek_api_key_buffer_;
    std::string groq_api_key_buffer_;
    struct PixelJoyScanState {
        std::mutex mutex;
        bool done{false};
        app::PixelJoyCommandResult result;
    };
    std::string autobot_latitude_buffer_;
    std::string autobot_longitude_buffer_;
    std::string autobot_pixeljoy_address_buffer_;
    std::string autobot_pixeljoy_model_buffer_;
    std::string autobot_pixeljoy_color_buffer_;
    std::size_t selected_provider_index_{0};
    std::size_t selected_gemini_model_index_{0};
    std::size_t selected_openai_model_index_{0};
    std::size_t selected_meta_model_index_{0};
    std::size_t selected_chat_provider_index_{0};
    std::size_t selected_gemini_chat_model_index_{0};
    std::size_t selected_openai_chat_model_index_{0};
    std::size_t selected_meta_chat_model_index_{0};
    std::size_t selected_deepseek_chat_model_index_{0};
    std::size_t selected_personality_index_{0};
    std::size_t selected_chat_personality_index_{0};
    std::size_t selected_chat_font_size_index_{0};
    std::size_t selected_chat_theme_index_{0};
    std::size_t selected_chat_reading_view_index_{0};
    std::size_t selected_chat_reading_scroll_index_{0};
    std::size_t selected_chat_reading_speed_index_{1};
    std::size_t selected_voice_mode_index_{0};
    std::size_t selected_voice_index_{0};
    std::size_t selected_word_game_index_{0};
    std::string selected_chat_personality_id_;
    std::vector<std::string> chat_personality_ids_;
    std::vector<std::string> chat_personality_names_;
    std::size_t selected_camera_filter_index_{0};
    std::size_t selected_screensaver_mode_index_{0};
    std::size_t selected_screensaver_timeout_index_{1};
    std::size_t selected_autobot_chat_provider_index_{0};
    std::size_t selected_autobot_chat_model_index_{0};
    std::size_t selected_autobot_groq_model_index_{0};
    std::size_t selected_autobot_mode_index_{0};
    std::size_t selected_autobot_source_index_{0};
    std::uint32_t autobot_requests_per_day_{app::kAutoBotDefaultRequestsPerDay};
    std::uint32_t autobot_nws_mix_per_day_{app::kAutoBotDefaultNwsMixPerDay};
    std::uint32_t autobot_groq_soft_limit_{app::kAutoBotDefaultGroqSoftLimit};
    std::size_t selected_autobot_pixeljoy_index_{0};
    std::size_t selected_autobot_pixeljoy_color_index_{0};
    std::size_t selected_autobot_pixeljoy_font_index_{0};
    std::size_t selected_autobot_pixeljoy_speed_index_{1};
    std::size_t selected_autobot_pixeljoy_source_index_{2};
    bool autobot_pixeljoy_flip_{false};
    bool suppress_pixeljoy_resend_{false};
    bool autobot_pause_groq_{false};
    FocusField focus_{FocusField::ApiGroup};
    lv_obj_t* root_panel_{nullptr};
    lv_obj_t* header_row_{nullptr};
    lv_obj_t* title_label_{nullptr};
    lv_obj_t* status_label_{nullptr};
    lv_obj_t* list_panel_{nullptr};
    lv_obj_t* api_group_row_{nullptr};
    lv_obj_t* api_group_label_{nullptr};
    lv_obj_t* api_group_hint_{nullptr};
    lv_obj_t* provider_row_{nullptr};
    lv_obj_t* api_key_row_{nullptr};
    lv_obj_t* model_row_{nullptr};
    lv_obj_t* chat_group_row_{nullptr};
    lv_obj_t* chat_group_label_{nullptr};
    lv_obj_t* chat_group_hint_{nullptr};
    lv_obj_t* chat_provider_row_{nullptr};
    lv_obj_t* chat_model_row_{nullptr};
    lv_obj_t* deepseek_key_row_{nullptr};
    lv_obj_t* personality_row_{nullptr};
    lv_obj_t* chat_personality_row_{nullptr};
    lv_obj_t* chat_font_row_{nullptr};
    lv_obj_t* chat_theme_row_{nullptr};
    lv_obj_t* chat_reading_view_row_{nullptr};
    lv_obj_t* chat_reading_scroll_row_{nullptr};
    lv_obj_t* chat_reading_speed_row_{nullptr};
    lv_obj_t* voice_mode_row_{nullptr};
    lv_obj_t* voice_row_{nullptr};
    lv_obj_t* word_game_group_row_{nullptr};
    lv_obj_t* word_game_group_label_{nullptr};
    lv_obj_t* word_game_group_hint_{nullptr};
    lv_obj_t* word_game_preset_row_{nullptr};
    lv_obj_t* word_game_play_row_{nullptr};
    lv_obj_t* word_game_play_hint_{nullptr};
    lv_obj_t* camera_filter_row_{nullptr};
    lv_obj_t* screensaver_row_{nullptr};
    lv_obj_t* screensaver_timeout_row_{nullptr};
    lv_obj_t* webui_qr_row_{nullptr};
    lv_obj_t* webui_qr_hint_label_{nullptr};
    lv_obj_t* qr_row_{nullptr};
    lv_obj_t* qr_hint_label_{nullptr};
    lv_obj_t* games_row_{nullptr};
    lv_obj_t* games_hint_label_{nullptr};
    lv_obj_t* falcon_row_{nullptr};
    lv_obj_t* falcon_hint_label_{nullptr};
    lv_obj_t* autobot_group_row_{nullptr};
    lv_obj_t* autobot_group_label_{nullptr};
    lv_obj_t* autobot_group_hint_{nullptr};
    lv_obj_t* autobot_groq_key_row_{nullptr};
    lv_obj_t* autobot_groq_model_row_{nullptr};
    lv_obj_t* autobot_groq_switch_row_{nullptr};
    lv_obj_t* autobot_groq_switch_label_{nullptr};
    lv_obj_t* autobot_quota_row_{nullptr};
    lv_obj_t* autobot_quota_label_{nullptr};
    lv_obj_t* autobot_quota_120b_row_{nullptr};
    lv_obj_t* autobot_quota_120b_label_{nullptr};
    lv_obj_t* autobot_quota_qwen_row_{nullptr};
    lv_obj_t* autobot_quota_qwen_label_{nullptr};
    lv_obj_t* autobot_chat_provider_row_{nullptr};
    lv_obj_t* autobot_chat_model_row_{nullptr};
    lv_obj_t* autobot_mode_row_{nullptr};
    lv_obj_t* autobot_source_row_{nullptr};
    lv_obj_t* autobot_requests_row_{nullptr};
    lv_obj_t* autobot_nws_mix_row_{nullptr};
    lv_obj_t* autobot_latitude_row_{nullptr};
    lv_obj_t* autobot_longitude_row_{nullptr};
    lv_obj_t* autobot_pause_row_{nullptr};
    lv_obj_t* autobot_pixeljoy_row_{nullptr};
    lv_obj_t* autobot_pixeljoy_address_row_{nullptr};
    lv_obj_t* autobot_pixeljoy_address_label_{nullptr};
    lv_obj_t* autobot_pixeljoy_color_row_{nullptr};
    lv_obj_t* autobot_pixeljoy_font_row_{nullptr};
    lv_obj_t* autobot_pixeljoy_speed_row_{nullptr};
    lv_obj_t* autobot_pixeljoy_flip_row_{nullptr};
    lv_obj_t* autobot_pixeljoy_source_row_{nullptr};
    lv_obj_t* autobot_requests_label_{nullptr};
    lv_obj_t* autobot_nws_mix_label_{nullptr};
    lv_timer_t* falcon_timer_{nullptr};
    lv_obj_t* qr_overlay_{nullptr};
    lv_obj_t* qr_webui_qr_{nullptr};
    lv_obj_t* qr_webui_hint_{nullptr};
    lv_obj_t* provider_dropdown_{nullptr};
    lv_obj_t* api_key_textarea_{nullptr};
    lv_obj_t* model_dropdown_{nullptr};
    lv_obj_t* chat_provider_dropdown_{nullptr};
    lv_obj_t* chat_model_dropdown_{nullptr};
    lv_obj_t* deepseek_key_textarea_{nullptr};
    lv_obj_t* personality_dropdown_{nullptr};
    lv_obj_t* chat_personality_dropdown_{nullptr};
    lv_obj_t* chat_font_dropdown_{nullptr};
    lv_obj_t* chat_theme_dropdown_{nullptr};
    lv_obj_t* chat_reading_view_dropdown_{nullptr};
    lv_obj_t* chat_reading_scroll_dropdown_{nullptr};
    lv_obj_t* chat_reading_speed_dropdown_{nullptr};
    lv_obj_t* voice_mode_dropdown_{nullptr};
    lv_obj_t* voice_dropdown_{nullptr};
    lv_obj_t* word_game_preset_dropdown_{nullptr};
    lv_obj_t* camera_filter_dropdown_{nullptr};
    lv_obj_t* screensaver_mode_dropdown_{nullptr};
    lv_obj_t* screensaver_timeout_dropdown_{nullptr};
    lv_obj_t* autobot_groq_key_textarea_{nullptr};
    lv_obj_t* autobot_groq_model_dropdown_{nullptr};
    lv_obj_t* autobot_chat_provider_dropdown_{nullptr};
    lv_obj_t* autobot_chat_model_dropdown_{nullptr};
    lv_obj_t* autobot_mode_dropdown_{nullptr};
    lv_obj_t* autobot_source_dropdown_{nullptr};
    lv_obj_t* autobot_latitude_textarea_{nullptr};
    lv_obj_t* autobot_longitude_textarea_{nullptr};
    lv_obj_t* autobot_pause_dropdown_{nullptr};
    lv_obj_t* autobot_pixeljoy_dropdown_{nullptr};
    lv_obj_t* autobot_pixeljoy_color_dropdown_{nullptr};
    lv_obj_t* autobot_pixeljoy_font_dropdown_{nullptr};
    lv_obj_t* autobot_pixeljoy_speed_dropdown_{nullptr};
    lv_obj_t* autobot_pixeljoy_flip_dropdown_{nullptr};
    lv_obj_t* autobot_pixeljoy_source_dropdown_{nullptr};
    lv_timer_t* pixeljoy_timer_{nullptr};
    std::shared_ptr<PixelJoyScanState> pixeljoy_scan_state_;
    std::vector<std::string> pixeljoy_scan_addresses_;
    std::vector<std::string> pixeljoy_scan_models_;
    std::vector<std::string> pixeljoy_scan_labels_;
    std::size_t pixeljoy_scan_selected_{0};
    bool pixeljoy_scan_overlay_open_{false};
    lv_obj_t* pixeljoy_overlay_{nullptr};
    lv_obj_t* pixeljoy_title_label_{nullptr};
    lv_obj_t* pixeljoy_status_label_{nullptr};
    lv_obj_t* pixeljoy_list_{nullptr};
    std::vector<lv_obj_t*> pixeljoy_rows_;
    std::string action_status_;
    bool dirty_{false};
    bool chat_provider_explicit_{false};
    bool api_group_expanded_{false};
    bool chat_group_expanded_{false};
    bool word_game_group_expanded_{false};
    bool autobot_group_expanded_{false};
    bool falcon_delete_armed_{false};
    int last_falcon_state_{-1};
};

} // namespace screen
