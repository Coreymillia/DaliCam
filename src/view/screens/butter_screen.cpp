/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#include "butter_screen.h"

#include "chat_store.h"
#include "asset_manager.h"
#include "autobot_groq_quota.h"
#include "autobot_store.h"
#include "bindings.h"
#include "falcon_client.h"
#include "image_filters.h"
#include "linux_input.h"
#include "paths.h"
#include "prompt_presets.h"
#include "settings.h"
#include "theme.h"
#include "webui_info.h"
#include "word_games.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cstdint>
#include <ctime>
#include <string>
#include <string_view>
#include <thread>

namespace screen {
namespace {

constexpr std::size_t kMaxApiKeyLength = 128;
constexpr std::string_view kEbayStoreUrl =
    "https://www.ebay.com/str/coreymillia2012?_trksid=p4429486.m168239.l149086";
constexpr std::string_view kYouTubeChannelUrl =
    "https://www.youtube.com/@coreymillia";
constexpr std::string_view kGitHubRepoUrl =
    "https://github.com/Coreymillia/DaliCam";
constexpr std::string_view kCustomPersonalityId = "custom";
constexpr std::string_view kCustomPersonalityLabel = "Custom";
constexpr std::string_view kProviderDropdownOptions = "Gemini\nOpenAI\nMeta";
constexpr std::string_view kChatProviderDropdownOptions = "Gemini\nOpenAI\nMeta\nDeepSeek";
constexpr std::string_view kVoiceModeOptions = "Off\nOn";
constexpr std::string_view kChatFontSizeOptions = "Small\nMedium\nLarge";
constexpr std::string_view kChatThemeOptions = "Default\nSepia\nSlate\nSage";
constexpr std::string_view kChatReadingViewOptions = "Standard\nReading";
constexpr std::string_view kChatReadingScrollOptions =
    "Auto scroll\nRestart after pause\nManual";
constexpr std::string_view kChatReadingSpeedOptions = "Slow\nNormal\nFast";
constexpr std::string_view kCameraFilterOptions =
    "Original\nSolarize\nNeon Edge\nThermal\nComic\nGame Boy\nVHS\nGlitch\nNoir\nBloom";
constexpr std::string_view kScreensaverModeOptions =
    "Off\nAI\nCamera\nMixed\nScope\nRain\nMatrix Green\nMatrix Amber\nJitter Bot\nStory Bot\nOrbit\nPulse\nCRT\nTetriminos\nPlasma\nFractal";
constexpr std::string_view kAutoBotModeOptions = "Calm\nScene\nTrivia";
constexpr std::string_view kAutoBotSourceOptions =
    "Chatbot\nWiki\nJokes\nQuotes\nMix\nNWS";
constexpr std::string_view kAutoBotChatProviderOptions =
    "Groq\nGemini\nOpenAI\nMeta\nDeepSeek";
constexpr std::string_view kAutoBotPauseOptions = "Off\nOn";

struct ScreensaverTimeoutOption {
    const char* label;
    std::uint32_t seconds;
};

constexpr std::array<std::string_view, 16> kScreensaverModeIds = {{
    "off",
    "ai",
    "camera",
    "mixed",
    "scope",
    "rain",
    "matrix",
    "matrix-amber",
    "jitter-bot",
    "story-bot",
    "orbit",
    "pulse",
    "crt",
    "tetriminos",
    "plasma",
    "fractal",
}};

constexpr std::array<ScreensaverTimeoutOption, 7> kScreensaverTimeoutOptions = {{
    {"10 s", 10},
    {"30 s", 30},
    {"1 min", 60},
    {"1 min 30 s", 90},
    {"2 min", 120},
    {"2 min 30 s", 150},
    {"3 min", 180},
}};

std::string normalize_screensaver_mode_id(std::string_view mode) {
    std::string value(mode);
    std::transform(value.begin(), value.end(), value.begin(), [](unsigned char ch) {
        return static_cast<char>(std::tolower(ch));
    });
    return value;
}

template <std::size_t N>
std::string model_dropdown_options(const std::array<app::ModelOption, N>& models) {
    std::string options;
    for (std::size_t index = 0; index < models.size(); ++index) {
        if (index > 0) {
            options.push_back('\n');
        }
        options.append(models[index].label);
    }
    return options;
}

std::string personality_dropdown_options() {
    std::string options;
    const auto& presets = app::prompt_presets();
    for (std::size_t index = 0; index < presets.size(); ++index) {
        if (index > 0) {
            options.push_back('\n');
        }
        options.append(presets[index].label);
    }
    if (!options.empty()) {
        options.push_back('\n');
    }
    options.append(kCustomPersonalityLabel);
    return options;
}

std::string voice_dropdown_options() {
    std::string options = "Auto";
    for (const auto& voice : app::kVoiceOptions) {
        options.push_back('\n');
        options.append(voice.id);
        if (!voice.tone.empty()) {
            options.append(" — ");
            options.append(voice.tone);
        }
    }
    return options;
}

std::string word_game_dropdown_options() {
    std::string options;
    const auto& presets = app::word_game_presets();
    for (std::size_t index = 0; index < presets.size(); ++index) {
        if (index > 0) {
            options.push_back('\n');
        }
        options.append(presets[index].name);
    }
    return options;
}

std::string screensaver_timeout_dropdown_options() {
    std::string options;
    for (std::size_t index = 0; index < kScreensaverTimeoutOptions.size(); ++index) {
        if (index > 0) {
            options.push_back('\n');
        }
        options.append(kScreensaverTimeoutOptions[index].label);
    }
    return options;
}

bool is_printable_key(uint32_t key) {
    return key >= 32 && key <= 126;
}

std::string lowercase_copy(std::string_view value) {
    std::string result(value);
    std::transform(result.begin(), result.end(), result.begin(), [](unsigned char ch) {
        return static_cast<char>(std::tolower(ch));
    });
    return result;
}

} // namespace

ButterScreen::ButterScreen(viewmodel::BaseViewModel& view_model,
                           app::AssetManager& assets,
                           app::Settings& settings,
                           const app::Paths& paths)
    : BaseScreen(view_model, assets),
      settings_(settings),
      paths_(paths),
      gemini_api_key_buffer_(settings.gemini_api_key),
      openai_api_key_buffer_(settings.openai_api_key),
      meta_api_key_buffer_(settings.meta_api_key),
      deepseek_api_key_buffer_(settings.deepseek_api_key),
      groq_api_key_buffer_(settings.groq_api_key),
      autobot_latitude_buffer_(settings.autobot_latitude),
      autobot_longitude_buffer_(settings.autobot_longitude),
      autobot_pixeljoy_address_buffer_(settings.pixeljoy_address),
      autobot_pixeljoy_model_buffer_(app::autoBotPixelJoyModelId(settings.pixeljoy_model)),
      autobot_pixeljoy_color_buffer_(app::autoBotPixelJoyColorId(settings.pixeljoy_color)),
      selected_provider_index_(app::provider_from_string(settings.generation_provider) == app::GenerationProvider::OpenAI
                                   ? 1U
                                   : (app::provider_from_string(settings.generation_provider) == app::GenerationProvider::Meta ? 2U : 0U)),
      selected_gemini_model_index_(gemini_model_index_for(settings.gemini_model)),
      selected_openai_model_index_(openai_model_index_for(settings.openai_model)),
      selected_meta_model_index_(meta_model_index_for(settings.meta_model)),
      selected_gemini_chat_model_index_(gemini_chat_model_index_for(settings.gemini_chat_model)),
      selected_openai_chat_model_index_(openai_chat_model_index_for(settings.openai_chat_model)),
      selected_chat_provider_index_(static_cast<std::size_t>(app::effective_chat_provider(
          settings.chat_provider, app::Settings::provider_from_setting(settings.generation_provider)))),
      selected_meta_chat_model_index_(meta_chat_model_index_for(settings.meta_chat_model)),
      selected_deepseek_chat_model_index_(deepseek_chat_model_index_for(settings.deepseek_chat_model)),
      selected_personality_index_(personality_index_for(settings.default_personality)),
      selected_chat_font_size_index_(app::Settings::chat_font_size_index(settings.chat_font_size)),
      selected_chat_theme_index_(app::Settings::chat_color_theme_index(settings.chat_color_theme)),
      selected_chat_reading_view_index_(settings.chat_reading_view ? 1U : 0U),
      selected_chat_reading_scroll_index_(
          app::Settings::chat_reading_scroll_mode_index(settings.chat_reading_scroll_mode)),
      selected_chat_reading_speed_index_(
          app::Settings::chat_reading_scroll_speed_index(settings.chat_reading_scroll_speed)),
      selected_voice_mode_index_(settings.voice_mode_enabled ? 1U : 0U),
      selected_voice_index_(voice_index_for(settings.voice_name)),
      selected_word_game_index_(word_game_preset_index_for(settings.word_game_preset)),
      selected_camera_filter_index_(app::image_filter_index(app::image_filter_from_id(settings.camera_filter))),
      selected_screensaver_mode_index_(screensaver_mode_index_for(settings.screensaver_mode)),
      selected_screensaver_timeout_index_(screensaver_timeout_index_for(settings.screensaver_idle_seconds)),
      selected_autobot_chat_provider_index_(autobot_chat_provider_index_for(settings.autobot_chat_provider)),
      selected_autobot_chat_model_index_(autobot_chat_model_index_for(settings.autobot_chat_provider,
                                                                     settings.autobot_chat_model)),
      selected_autobot_groq_model_index_(app::autoBotGroqModelIndex(settings.autobot_groq_model)),
      selected_autobot_mode_index_(autobot_mode_index_for(settings.autobot_mode)),
      selected_autobot_source_index_(autobot_content_source_index_for(settings.autobot_content_source)),
      autobot_requests_per_day_(std::clamp(settings.autobot_requests_per_day,
                                           1u,
                                           app::kAutoBotMaxRequestsPerDay)),
      autobot_nws_mix_per_day_(std::clamp(settings.autobot_nws_mix_per_day,
                                          0u,
                                          app::kAutoBotMaxNwsMixPerDay)),
      autobot_groq_soft_limit_(std::clamp<std::uint32_t>(
          settings.autobot_groq_soft_limit,
          app::kAutoBotMinGroqSoftLimit,
          app::kAutoBotMaxGroqSoftLimit)),
      selected_autobot_pixeljoy_index_(settings.pixeljoy_enabled ? 1U : 0U),
      selected_autobot_pixeljoy_color_index_(
          app::autoBotPixelJoyColorIndex(settings.pixeljoy_color)),
      selected_autobot_pixeljoy_font_index_(
          app::autoBotPixelJoyFontIndex(settings.pixeljoy_font_size)),
      selected_autobot_pixeljoy_speed_index_(
          app::autoBotPixelJoySpeedIndex(settings.pixeljoy_speed)),
      selected_autobot_pixeljoy_source_index_(
          app::autoBotPixelJoySourceIndex(settings.pixeljoy_source)),
      autobot_pixeljoy_flip_(settings.pixeljoy_flip),
      autobot_pause_groq_(settings.autobot_pause_groq),
      chat_provider_explicit_(!settings.chat_provider.empty()) {
    {
        std::string chat_error;
        const auto chat_root = platform::chat::root_from_settings_path(paths_.settings_file());
        const auto personalities = platform::chat::load_personalities(chat_root, chat_error);
        for (const auto& personality : personalities) {
            chat_personality_ids_.push_back(personality.id);
            chat_personality_names_.push_back(personality.name);
        }
        const auto chat_state = platform::chat::load_state(chat_root, chat_error);
        selected_chat_personality_id_ = chat_state.selected_personality_id;
        if (!chat_personality_ids_.empty()) {
            const auto it = std::find(chat_personality_ids_.begin(),
                                      chat_personality_ids_.end(),
                                      selected_chat_personality_id_);
            if (it != chat_personality_ids_.end()) {
                selected_chat_personality_index_ = static_cast<std::size_t>(
                    std::distance(chat_personality_ids_.begin(), it));
            }
            else {
                selected_chat_personality_index_ = 0;
                selected_chat_personality_id_ = chat_personality_ids_.front();
            }
        }
    }
    settings_.generation_provider = std::string(app::provider_to_string(selected_provider()));
    if (chat_provider_explicit_) {
        settings_.chat_provider = std::string(app::chat_provider_to_string(selected_chat_provider()));
    }
    settings_.gemini_model = std::string(selected_gemini_model());
    settings_.openai_model = std::string(selected_openai_model());
    settings_.meta_model = std::string(selected_meta_model());
    settings_.gemini_chat_model = std::string(selected_gemini_chat_model());
    settings_.openai_chat_model = std::string(selected_openai_chat_model());
    settings_.meta_chat_model = std::string(selected_meta_chat_model());
    settings_.deepseek_api_key = deepseek_api_key_buffer_;
    settings_.deepseek_chat_model = std::string(selected_deepseek_chat_model());
    settings_.default_personality = std::string(selected_personality_id());
    settings_.camera_filter = std::string(app::image_filter_id(app::image_filter_from_index(selected_camera_filter_index_)));
    settings_.screensaver_mode = std::string(selected_screensaver_mode_id());
    settings_.screensaver_idle_seconds = selected_screensaver_idle_seconds();
    settings_.chat_font_size = std::string(
        app::Settings::chat_font_size_id(selected_chat_font_size_index_));
    settings_.chat_color_theme = std::string(
        app::Settings::chat_color_theme_id(selected_chat_theme_index_));
    settings_.chat_reading_view = selected_chat_reading_view_index_ != 0;
    settings_.chat_reading_scroll_mode = std::string(
        app::Settings::chat_reading_scroll_mode_id(selected_chat_reading_scroll_index_));
    settings_.chat_reading_scroll_speed = std::string(
        app::Settings::chat_reading_scroll_speed_id(selected_chat_reading_speed_index_));
    settings_.voice_mode_enabled = selected_voice_mode_index_ != 0;
    settings_.voice_name = std::string(selected_voice_name());
    settings_.groq_api_key = groq_api_key_buffer_;
    settings_.autobot_groq_model = std::string(
        app::kAutoBotGroqModels[std::min<std::size_t>(
            selected_autobot_groq_model_index_, app::kAutoBotGroqModelCount - 1)].id);
    settings_.autobot_groq_soft_limit = autobot_groq_soft_limit_;
    settings_.autobot_mode = std::string(selected_autobot_mode());
    settings_.autobot_content_source = std::string(selected_autobot_content_source());
    settings_.autobot_requests_per_day = autobot_requests_per_day_;
    settings_.autobot_nws_mix_per_day = autobot_nws_mix_per_day_;
    settings_.autobot_latitude = autobot_latitude_buffer_;
    settings_.autobot_longitude = autobot_longitude_buffer_;
    settings_.pixeljoy_enabled = selected_autobot_pixeljoy_index_ != 0;
    settings_.pixeljoy_address = autobot_pixeljoy_address_buffer_;
    settings_.pixeljoy_model = app::autoBotPixelJoyModelId(autobot_pixeljoy_model_buffer_);
    settings_.pixeljoy_color = app::autoBotPixelJoyColorId(autobot_pixeljoy_color_buffer_);
    settings_.pixeljoy_font_size = std::string(app::kAutoBotPixelJoyFontIds[
        std::min(selected_autobot_pixeljoy_font_index_, app::kAutoBotPixelJoyFontIds.size() - 1)]);
    settings_.pixeljoy_speed = std::string(app::kAutoBotPixelJoySpeedIds[
        std::min(selected_autobot_pixeljoy_speed_index_, app::kAutoBotPixelJoySpeedIds.size() - 1)]);
    settings_.pixeljoy_flip = autobot_pixeljoy_flip_;
    settings_.pixeljoy_source = std::string(app::kAutoBotPixelJoySourceIds[
        std::min(selected_autobot_pixeljoy_source_index_, app::kAutoBotPixelJoySourceIds.size() - 1)]);
    settings_.autobot_pause_groq = autobot_pause_groq_;
    settings_.autobot_chat_provider = std::string(selected_autobot_chat_provider());
    settings_.autobot_chat_model = std::string(selected_autobot_chat_model());
    init();
    falcon_timer_ = lv_timer_create(falcon_timer_cb, 300, this);
    pixeljoy_timer_ = lv_timer_create(pixeljoy_timer_cb, 200, this);
}

ButterScreen::~ButterScreen() {
    if (falcon_timer_) {
        lv_timer_delete(falcon_timer_);
        falcon_timer_ = nullptr;
    }
    if (pixeljoy_timer_) {
        lv_timer_delete(pixeljoy_timer_);
        pixeljoy_timer_ = nullptr;
    }
}

void ButterScreen::build_content(lv_obj_t* content) {
    root_panel_ = lv_obj_create(content);
    lv_obj_remove_style_all(root_panel_);
    lv_obj_set_size(root_panel_, LV_PCT(100), LV_PCT(100));
    lv_obj_set_flex_flow(root_panel_, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(root_panel_, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_left(root_panel_, 6, 0);
    lv_obj_set_style_pad_right(root_panel_, 6, 0);
    lv_obj_set_style_pad_top(root_panel_, 4, 0);
    lv_obj_set_style_pad_bottom(root_panel_, 4, 0);
    lv_obj_set_style_pad_row(root_panel_, 3, 0);
    lv_obj_clear_flag(root_panel_, LV_OBJ_FLAG_SCROLLABLE);

    header_row_ = lv_obj_create(root_panel_);
    lv_obj_remove_style_all(header_row_);
    lv_obj_set_width(header_row_, LV_PCT(100));
    lv_obj_set_height(header_row_, 18);
    lv_obj_clear_flag(header_row_, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_flex_flow(header_row_, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(header_row_, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    title_label_ = lv_label_create(header_row_);
    lv_label_set_text(title_label_, "Settings");
    auto* title_font = assets().load_standard_font(11, app::StandardFontWeight::Bold);
    lv_obj_set_style_text_font(title_label_, title_font ? title_font : &lv_font_montserrat_12, 0);
    reactive::bind_theme(title_label_, view_model().dark_mode_subject(), reactive::ThemeRole::Text);

    status_label_ = lv_label_create(header_row_);
    lv_label_set_text(status_label_, "Ready");
    lv_obj_set_width(status_label_, 196);
    lv_label_set_long_mode(status_label_, LV_LABEL_LONG_DOT);
    lv_obj_set_style_text_align(status_label_, LV_TEXT_ALIGN_RIGHT, 0);
    auto* status_font = assets().load_standard_font(9, app::StandardFontWeight::Regular);
    lv_obj_set_style_text_font(status_label_, status_font ? status_font : &lv_font_montserrat_10, 0);
    reactive::bind_theme(status_label_, view_model().dark_mode_subject(), reactive::ThemeRole::Text);

    list_panel_ = lv_obj_create(root_panel_);
    lv_obj_remove_style_all(list_panel_);
    lv_obj_set_width(list_panel_, LV_PCT(100));
    lv_obj_set_flex_grow(list_panel_, 1);
    lv_obj_clear_flag(list_panel_, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(list_panel_, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_scroll_dir(list_panel_, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(list_panel_, LV_SCROLLBAR_MODE_AUTO);
    lv_obj_set_flex_flow(list_panel_, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(list_panel_, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_row(list_panel_, 2, 0);

    const auto make_row = [&](const char* label_text) {
        auto* row = lv_obj_create(list_panel_);
        lv_obj_remove_style_all(row);
        lv_obj_set_size(row, LV_PCT(100), 25);
        lv_obj_clear_flag(row, LV_OBJ_FLAG_SCROLLABLE);
        reactive::bind_theme(row, view_model().dark_mode_subject(), reactive::ThemeRole::Button);
        lv_obj_set_style_radius(row, 6, 0);
        lv_obj_set_style_pad_left(row, 6, 0);
        lv_obj_set_style_pad_right(row, 4, 0);
        lv_obj_set_style_pad_top(row, 0, 0);
        lv_obj_set_style_pad_bottom(row, 0, 0);
        lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(row, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_column(row, 4, 0);

        auto* label = lv_label_create(row);
        lv_label_set_text(label, label_text);
        lv_obj_set_width(label, 78);
        lv_label_set_long_mode(label, LV_LABEL_LONG_DOT);
        auto* label_font = assets().load_standard_font(10, app::StandardFontWeight::Bold);
        lv_obj_set_style_text_font(label, label_font ? label_font : &lv_font_montserrat_10, 0);
        reactive::bind_theme(label, view_model().dark_mode_subject(), reactive::ThemeRole::Text);
        return row;
    };

    const auto style_control = [&](lv_obj_t* control) {
        reactive::bind_theme(control, view_model().dark_mode_subject(), reactive::ThemeRole::Button);
        lv_obj_set_size(control, 210, 21);
        auto* control_font = assets().load_standard_font(9, app::StandardFontWeight::Regular);
        lv_obj_set_style_text_font(control, control_font ? control_font : &lv_font_montserrat_10, 0);
        lv_obj_set_style_pad_left(control, 6, 0);
        lv_obj_set_style_pad_right(control, 6, 0);
        lv_obj_set_style_pad_top(control, 2, 0);
        lv_obj_set_style_pad_bottom(control, 2, 0);
    };

    api_group_row_ = make_row("> API Keys");
    api_group_label_ = lv_obj_get_child(api_group_row_, 0);
    if (api_group_label_) {
        lv_obj_set_width(api_group_label_, 90);
    }
    api_group_hint_ = lv_label_create(api_group_row_);
    lv_obj_set_width(api_group_hint_, 188);
    lv_label_set_long_mode(api_group_hint_, LV_LABEL_LONG_CLIP);
    lv_obj_set_style_text_align(api_group_hint_, LV_TEXT_ALIGN_RIGHT, 0);
    auto* group_hint_font = assets().load_standard_font(9, app::StandardFontWeight::Regular);
    lv_obj_set_style_text_font(api_group_hint_, group_hint_font ? group_hint_font : &lv_font_montserrat_10, 0);
    reactive::bind_theme(api_group_hint_, view_model().dark_mode_subject(), reactive::ThemeRole::Text);

    provider_row_ = make_row("Provider");
    provider_dropdown_ = lv_dropdown_create(provider_row_);
    style_control(provider_dropdown_);
    lv_dropdown_set_options(provider_dropdown_, kProviderDropdownOptions.data());
    lv_obj_add_event_cb(provider_dropdown_, provider_dropdown_changed_cb, LV_EVENT_VALUE_CHANGED, this);

    api_key_row_ = make_row("API key");
    api_key_textarea_ = lv_textarea_create(api_key_row_);
    style_control(api_key_textarea_);
    lv_textarea_set_one_line(api_key_textarea_, true);
    lv_textarea_set_max_length(api_key_textarea_, kMaxApiKeyLength);
    lv_textarea_set_cursor_pos(api_key_textarea_, LV_TEXTAREA_CURSOR_LAST);

    model_row_ = make_row("Model");
    model_dropdown_ = lv_dropdown_create(model_row_);
    style_control(model_dropdown_);
    lv_obj_add_event_cb(model_dropdown_, model_dropdown_changed_cb, LV_EVENT_VALUE_CHANGED, this);

    chat_group_row_ = make_row("> Chat & Voice");
    chat_group_label_ = lv_obj_get_child(chat_group_row_, 0);
    if (chat_group_label_) {
        lv_obj_set_width(chat_group_label_, 108);
    }
    chat_group_hint_ = lv_label_create(chat_group_row_);
    lv_obj_set_width(chat_group_hint_, 170);
    lv_label_set_long_mode(chat_group_hint_, LV_LABEL_LONG_CLIP);
    lv_obj_set_style_text_align(chat_group_hint_, LV_TEXT_ALIGN_RIGHT, 0);
    auto* chat_group_hint_font = assets().load_standard_font(9, app::StandardFontWeight::Regular);
    lv_obj_set_style_text_font(chat_group_hint_, chat_group_hint_font ? chat_group_hint_font : &lv_font_montserrat_10, 0);
    reactive::bind_theme(chat_group_hint_, view_model().dark_mode_subject(), reactive::ThemeRole::Text);

    chat_provider_row_ = make_row("Chat provider");
    chat_provider_dropdown_ = lv_dropdown_create(chat_provider_row_);
    style_control(chat_provider_dropdown_);
    lv_dropdown_set_options(chat_provider_dropdown_, kChatProviderDropdownOptions.data());
    lv_obj_add_event_cb(chat_provider_dropdown_, chat_provider_dropdown_changed_cb, LV_EVENT_VALUE_CHANGED, this);

    chat_model_row_ = make_row("Chat model");
    chat_model_dropdown_ = lv_dropdown_create(chat_model_row_);
    style_control(chat_model_dropdown_);
    lv_obj_add_event_cb(chat_model_dropdown_, chat_model_dropdown_changed_cb, LV_EVENT_VALUE_CHANGED, this);

    deepseek_key_row_ = make_row("DeepSeek key");
    deepseek_key_textarea_ = lv_textarea_create(deepseek_key_row_);
    style_control(deepseek_key_textarea_);
    lv_textarea_set_one_line(deepseek_key_textarea_, true);
    lv_textarea_set_max_length(deepseek_key_textarea_, kMaxApiKeyLength);
    lv_textarea_set_placeholder_text(deepseek_key_textarea_, "Paste DeepSeek key (chat only)");
    lv_textarea_set_cursor_pos(deepseek_key_textarea_, LV_TEXTAREA_CURSOR_LAST);

    chat_personality_row_ = make_row("Chat Persona");
    chat_personality_dropdown_ = lv_dropdown_create(chat_personality_row_);
    style_control(chat_personality_dropdown_);
    lv_obj_add_event_cb(chat_personality_dropdown_, chat_personality_dropdown_changed_cb, LV_EVENT_VALUE_CHANGED, this);

    chat_font_row_ = make_row("Chat font");
    chat_font_dropdown_ = lv_dropdown_create(chat_font_row_);
    style_control(chat_font_dropdown_);
    lv_dropdown_set_options(chat_font_dropdown_, kChatFontSizeOptions.data());
    lv_obj_add_event_cb(chat_font_dropdown_, chat_font_dropdown_changed_cb, LV_EVENT_VALUE_CHANGED, this);

    chat_theme_row_ = make_row("Chat theme");
    chat_theme_dropdown_ = lv_dropdown_create(chat_theme_row_);
    style_control(chat_theme_dropdown_);
    lv_dropdown_set_options(chat_theme_dropdown_, kChatThemeOptions.data());
    lv_obj_add_event_cb(chat_theme_dropdown_, chat_theme_dropdown_changed_cb, LV_EVENT_VALUE_CHANGED, this);

    chat_reading_view_row_ = make_row("Reading view");
    chat_reading_view_dropdown_ = lv_dropdown_create(chat_reading_view_row_);
    style_control(chat_reading_view_dropdown_);
    lv_dropdown_set_options(chat_reading_view_dropdown_, kChatReadingViewOptions.data());
    lv_obj_add_event_cb(chat_reading_view_dropdown_,
                        chat_reading_view_dropdown_changed_cb,
                        LV_EVENT_VALUE_CHANGED,
                        this);

    chat_reading_scroll_row_ = make_row("Read scroll");
    chat_reading_scroll_dropdown_ = lv_dropdown_create(chat_reading_scroll_row_);
    style_control(chat_reading_scroll_dropdown_);
    lv_dropdown_set_options(chat_reading_scroll_dropdown_,
                            kChatReadingScrollOptions.data());
    lv_obj_add_event_cb(chat_reading_scroll_dropdown_,
                        chat_reading_scroll_dropdown_changed_cb,
                        LV_EVENT_VALUE_CHANGED,
                        this);

    chat_reading_speed_row_ = make_row("Scroll speed");
    chat_reading_speed_dropdown_ = lv_dropdown_create(chat_reading_speed_row_);
    style_control(chat_reading_speed_dropdown_);
    lv_dropdown_set_options(chat_reading_speed_dropdown_,
                            kChatReadingSpeedOptions.data());
    lv_obj_add_event_cb(chat_reading_speed_dropdown_,
                        chat_reading_speed_dropdown_changed_cb,
                        LV_EVENT_VALUE_CHANGED,
                        this);

    voice_mode_row_ = make_row("Voice mode");
    voice_mode_dropdown_ = lv_dropdown_create(voice_mode_row_);
    style_control(voice_mode_dropdown_);
    lv_dropdown_set_options(voice_mode_dropdown_, kVoiceModeOptions.data());
    lv_obj_add_event_cb(voice_mode_dropdown_, voice_mode_dropdown_changed_cb, LV_EVENT_VALUE_CHANGED, this);

    voice_row_ = make_row("Voice");
    voice_dropdown_ = lv_dropdown_create(voice_row_);
    style_control(voice_dropdown_);
    const auto voice_options = voice_dropdown_options();
    lv_dropdown_set_options(voice_dropdown_, voice_options.c_str());
    lv_obj_add_event_cb(voice_dropdown_, voice_dropdown_changed_cb, LV_EVENT_VALUE_CHANGED, this);

    personality_row_ = make_row("Image Style");
    personality_dropdown_ = lv_dropdown_create(personality_row_);
    style_control(personality_dropdown_);
    const auto personality_options = personality_dropdown_options();
    lv_dropdown_set_options(personality_dropdown_, personality_options.c_str());
    lv_obj_add_event_cb(personality_dropdown_, personality_dropdown_changed_cb, LV_EVENT_VALUE_CHANGED, this);

    word_game_group_row_ = make_row("> Word Games");
    word_game_group_label_ = lv_obj_get_child(word_game_group_row_, 0);
    if (word_game_group_label_) {
        lv_obj_set_width(word_game_group_label_, 108);
    }
    word_game_group_hint_ = lv_label_create(word_game_group_row_);
    lv_obj_set_width(word_game_group_hint_, 170);
    lv_label_set_long_mode(word_game_group_hint_, LV_LABEL_LONG_CLIP);
    lv_obj_set_style_text_align(word_game_group_hint_, LV_TEXT_ALIGN_RIGHT, 0);
    auto* word_game_hint_font = assets().load_standard_font(9, app::StandardFontWeight::Regular);
    lv_obj_set_style_text_font(word_game_group_hint_, word_game_hint_font ? word_game_hint_font : &lv_font_montserrat_10, 0);
    reactive::bind_theme(word_game_group_hint_, view_model().dark_mode_subject(), reactive::ThemeRole::Text);

    word_game_preset_row_ = make_row("Game");
    word_game_preset_dropdown_ = lv_dropdown_create(word_game_preset_row_);
    style_control(word_game_preset_dropdown_);
    const auto word_game_options = word_game_dropdown_options();
    lv_dropdown_set_options(word_game_preset_dropdown_, word_game_options.c_str());
    lv_obj_add_event_cb(word_game_preset_dropdown_, word_game_preset_dropdown_changed_cb, LV_EVENT_VALUE_CHANGED, this);

    word_game_play_row_ = make_row("Play");
    lv_obj_add_flag(word_game_play_row_, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(word_game_play_row_, word_game_play_row_clicked_cb, LV_EVENT_CLICKED, this);
    word_game_play_hint_ = lv_label_create(word_game_play_row_);
    lv_label_set_text(word_game_play_hint_, "Fn+I / Enter");
    lv_obj_set_width(word_game_play_hint_, 210);
    lv_label_set_long_mode(word_game_play_hint_, LV_LABEL_LONG_CLIP);
    lv_obj_set_style_text_align(word_game_play_hint_, LV_TEXT_ALIGN_RIGHT, 0);
    auto* word_game_play_font = assets().load_standard_font(9, app::StandardFontWeight::Regular);
    lv_obj_set_style_text_font(word_game_play_hint_, word_game_play_font ? word_game_play_font : &lv_font_montserrat_10, 0);
    reactive::bind_theme(word_game_play_hint_, view_model().dark_mode_subject(), reactive::ThemeRole::Text);

    camera_filter_row_ = make_row("FX Filter");
    camera_filter_dropdown_ = lv_dropdown_create(camera_filter_row_);
    style_control(camera_filter_dropdown_);
    lv_dropdown_set_options(camera_filter_dropdown_, kCameraFilterOptions.data());
    lv_obj_add_event_cb(camera_filter_dropdown_, camera_filter_dropdown_changed_cb, LV_EVENT_VALUE_CHANGED, this);

    screensaver_row_ = make_row("Screensaver");
    screensaver_mode_dropdown_ = lv_dropdown_create(screensaver_row_);
    style_control(screensaver_mode_dropdown_);
    lv_dropdown_set_options(screensaver_mode_dropdown_, kScreensaverModeOptions.data());
    lv_obj_add_event_cb(screensaver_mode_dropdown_, screensaver_mode_dropdown_changed_cb, LV_EVENT_VALUE_CHANGED, this);

    screensaver_timeout_row_ = make_row("Timeout");
    screensaver_timeout_dropdown_ = lv_dropdown_create(screensaver_timeout_row_);
    style_control(screensaver_timeout_dropdown_);
    const auto screensaver_timeout_options = screensaver_timeout_dropdown_options();
    lv_dropdown_set_options(screensaver_timeout_dropdown_, screensaver_timeout_options.c_str());
    lv_obj_add_event_cb(screensaver_timeout_dropdown_, screensaver_timeout_dropdown_changed_cb, LV_EVENT_VALUE_CHANGED, this);

    webui_qr_row_ = make_row("WebUI QR");
    lv_obj_add_flag(webui_qr_row_, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(webui_qr_row_, webui_qr_row_clicked_cb, LV_EVENT_CLICKED, this);
    webui_qr_hint_label_ = lv_label_create(webui_qr_row_);
    lv_label_set_text(webui_qr_hint_label_, "");
    lv_obj_set_width(webui_qr_hint_label_, 210);
    lv_label_set_long_mode(webui_qr_hint_label_, LV_LABEL_LONG_CLIP);
    lv_obj_set_style_text_align(webui_qr_hint_label_, LV_TEXT_ALIGN_RIGHT, 0);
    auto* webui_qr_hint_font = assets().load_standard_font(9, app::StandardFontWeight::Regular);
    lv_obj_set_style_text_font(webui_qr_hint_label_, webui_qr_hint_font ? webui_qr_hint_font : &lv_font_montserrat_10, 0);
    reactive::bind_theme(webui_qr_hint_label_, view_model().dark_mode_subject(), reactive::ThemeRole::Text);

    qr_row_ = make_row("QR Codes");
    lv_obj_add_flag(qr_row_, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(qr_row_, qr_row_clicked_cb, LV_EVENT_CLICKED, this);
    qr_hint_label_ = lv_label_create(qr_row_);
    lv_label_set_text(qr_hint_label_, "WebUI / eBay / YouTube / GitHub");
    lv_obj_set_width(qr_hint_label_, 210);
    lv_label_set_long_mode(qr_hint_label_, LV_LABEL_LONG_CLIP);
    lv_obj_set_style_text_align(qr_hint_label_, LV_TEXT_ALIGN_RIGHT, 0);
    auto* qr_hint_font = assets().load_standard_font(9, app::StandardFontWeight::Regular);
    lv_obj_set_style_text_font(qr_hint_label_, qr_hint_font ? qr_hint_font : &lv_font_montserrat_10, 0);
    reactive::bind_theme(qr_hint_label_, view_model().dark_mode_subject(), reactive::ThemeRole::Text);

    games_row_ = make_row("Games");
    lv_obj_add_flag(games_row_, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(games_row_, games_row_clicked_cb, LV_EVENT_CLICKED, this);
    games_hint_label_ = lv_label_create(games_row_);
    lv_label_set_text(games_hint_label_, "Tetris vs CPU");
    lv_obj_set_width(games_hint_label_, 210);
    lv_label_set_long_mode(games_hint_label_, LV_LABEL_LONG_CLIP);
    lv_obj_set_style_text_align(games_hint_label_, LV_TEXT_ALIGN_RIGHT, 0);
    auto* games_hint_font = assets().load_standard_font(9, app::StandardFontWeight::Regular);
    lv_obj_set_style_text_font(games_hint_label_, games_hint_font ? games_hint_font : &lv_font_montserrat_10, 0);
    reactive::bind_theme(games_hint_label_, view_model().dark_mode_subject(), reactive::ThemeRole::Text);

    falcon_row_ = make_row("Falcon");
    lv_obj_add_flag(falcon_row_, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(falcon_row_, falcon_row_clicked_cb, LV_EVENT_CLICKED, this);
    falcon_hint_label_ = lv_label_create(falcon_row_);
    lv_label_set_text(falcon_hint_label_, "Download 56 MB");
    lv_obj_set_width(falcon_hint_label_, 210);
    lv_label_set_long_mode(falcon_hint_label_, LV_LABEL_LONG_CLIP);
    lv_obj_set_style_text_align(falcon_hint_label_, LV_TEXT_ALIGN_RIGHT, 0);
    auto* falcon_hint_font = assets().load_standard_font(9, app::StandardFontWeight::Regular);
    lv_obj_set_style_text_font(falcon_hint_label_, falcon_hint_font ? falcon_hint_font : &lv_font_montserrat_10, 0);
    reactive::bind_theme(falcon_hint_label_, view_model().dark_mode_subject(), reactive::ThemeRole::Text);

    autobot_group_row_ = make_row("> AutoBot");
    autobot_group_label_ = lv_obj_get_child(autobot_group_row_, 0);
    if (autobot_group_label_) {
        lv_obj_set_width(autobot_group_label_, 108);
    }
    autobot_group_hint_ = lv_label_create(autobot_group_row_);
    lv_obj_set_width(autobot_group_hint_, 170);
    lv_label_set_long_mode(autobot_group_hint_, LV_LABEL_LONG_CLIP);
    lv_obj_set_style_text_align(autobot_group_hint_, LV_TEXT_ALIGN_RIGHT, 0);
    auto* autobot_group_hint_font = assets().load_standard_font(9, app::StandardFontWeight::Regular);
    lv_obj_set_style_text_font(autobot_group_hint_, autobot_group_hint_font ? autobot_group_hint_font : &lv_font_montserrat_10, 0);
    reactive::bind_theme(autobot_group_hint_, view_model().dark_mode_subject(), reactive::ThemeRole::Text);

    autobot_groq_key_row_ = make_row("Groq key");
    autobot_groq_key_textarea_ = lv_textarea_create(autobot_groq_key_row_);
    style_control(autobot_groq_key_textarea_);
    lv_textarea_set_one_line(autobot_groq_key_textarea_, true);
    lv_textarea_set_max_length(autobot_groq_key_textarea_, kMaxApiKeyLength);
    lv_textarea_set_placeholder_text(autobot_groq_key_textarea_, "Paste Groq key (AutoBot only)");
    lv_textarea_set_cursor_pos(autobot_groq_key_textarea_, LV_TEXTAREA_CURSOR_LAST);

    autobot_groq_switch_row_ = make_row("Switch at");
    autobot_groq_switch_label_ = lv_label_create(autobot_groq_switch_row_);
    lv_obj_set_width(autobot_groq_switch_label_, 210);
    lv_label_set_long_mode(autobot_groq_switch_label_, LV_LABEL_LONG_CLIP);
    lv_obj_set_style_text_align(autobot_groq_switch_label_, LV_TEXT_ALIGN_RIGHT, 0);
    const lv_font_t* groq_switch_font = assets().load_standard_font(9, app::StandardFontWeight::Regular);
    lv_obj_set_style_text_font(autobot_groq_switch_label_,
                               groq_switch_font ? groq_switch_font : &lv_font_montserrat_10,
                               0);
    reactive::bind_theme(autobot_groq_switch_label_,
                         view_model().dark_mode_subject(),
                         reactive::ThemeRole::Text);

    autobot_chat_provider_row_ = make_row("Bot chat");
    autobot_chat_provider_dropdown_ = lv_dropdown_create(autobot_chat_provider_row_);
    style_control(autobot_chat_provider_dropdown_);
    lv_dropdown_set_options(autobot_chat_provider_dropdown_, kAutoBotChatProviderOptions.data());
    lv_obj_add_event_cb(autobot_chat_provider_dropdown_,
                        autobot_chat_provider_dropdown_changed_cb,
                        LV_EVENT_VALUE_CHANGED,
                        this);

    autobot_chat_model_row_ = make_row("Bot model");
    autobot_chat_model_dropdown_ = lv_dropdown_create(autobot_chat_model_row_);
    style_control(autobot_chat_model_dropdown_);
    lv_obj_add_event_cb(autobot_chat_model_dropdown_,
                        autobot_chat_model_dropdown_changed_cb,
                        LV_EVENT_VALUE_CHANGED,
                        this);

    autobot_mode_row_ = make_row("Mode");
    autobot_mode_dropdown_ = lv_dropdown_create(autobot_mode_row_);
    style_control(autobot_mode_dropdown_);
    lv_dropdown_set_options(autobot_mode_dropdown_, kAutoBotModeOptions.data());
    lv_obj_add_event_cb(autobot_mode_dropdown_,
                        autobot_mode_dropdown_changed_cb,
                        LV_EVENT_VALUE_CHANGED,
                        this);

    autobot_source_row_ = make_row("Source");
    autobot_source_dropdown_ = lv_dropdown_create(autobot_source_row_);
    style_control(autobot_source_dropdown_);
    lv_dropdown_set_options(autobot_source_dropdown_, kAutoBotSourceOptions.data());
    lv_obj_add_event_cb(autobot_source_dropdown_,
                        autobot_source_dropdown_changed_cb,
                        LV_EVENT_VALUE_CHANGED,
                        this);

    const auto make_autobot_value_label = [&](lv_obj_t* row, lv_obj_t*& label_out) {
        label_out = lv_label_create(row);
        lv_obj_set_width(label_out, 210);
        lv_label_set_long_mode(label_out, LV_LABEL_LONG_CLIP);
        lv_obj_set_style_text_align(label_out, LV_TEXT_ALIGN_RIGHT, 0);
        auto* font = assets().load_standard_font(9, app::StandardFontWeight::Regular);
        lv_obj_set_style_text_font(label_out, font ? font : &lv_font_montserrat_10, 0);
        reactive::bind_theme(label_out, view_model().dark_mode_subject(), reactive::ThemeRole::Text);
    };

    autobot_requests_row_ = make_row("Req/day");
    make_autobot_value_label(autobot_requests_row_, autobot_requests_label_);
    autobot_nws_mix_row_ = make_row("NWS/day");
    make_autobot_value_label(autobot_nws_mix_row_, autobot_nws_mix_label_);
    autobot_quota_row_ = make_row("Q 20B");
    make_autobot_value_label(autobot_quota_row_, autobot_quota_label_);
    autobot_quota_120b_row_ = make_row("Q 120B");
    make_autobot_value_label(autobot_quota_120b_row_, autobot_quota_120b_label_);
    autobot_quota_qwen_row_ = make_row("Q Qwen");
    make_autobot_value_label(autobot_quota_qwen_row_, autobot_quota_qwen_label_);

    const auto make_coordinate_row = [&](lv_obj_t*& row, lv_obj_t*& textarea, const char* placeholder) {
        row = make_row("Latitude");
        textarea = lv_textarea_create(row);
        style_control(textarea);
        lv_textarea_set_one_line(textarea, true);
        lv_textarea_set_max_length(textarea, 16);
        lv_textarea_set_placeholder_text(textarea, placeholder);
        lv_textarea_set_cursor_pos(textarea, LV_TEXTAREA_CURSOR_LAST);
    };
    make_coordinate_row(autobot_latitude_row_, autobot_latitude_textarea_, "e.g. 40.7128");
    make_coordinate_row(autobot_longitude_row_, autobot_longitude_textarea_, "e.g. -74.0060");
    // The shared helper starts with a "Latitude" label; correct the longitude row label.
    if (autobot_longitude_row_) {
        auto* longitude_label = lv_obj_get_child(autobot_longitude_row_, 0);
        if (longitude_label) {
            lv_label_set_text(longitude_label, "Longitude");
        }
    }

    autobot_pause_row_ = make_row("Pause Groq");
    autobot_pause_dropdown_ = lv_dropdown_create(autobot_pause_row_);
    style_control(autobot_pause_dropdown_);
    lv_dropdown_set_options(autobot_pause_dropdown_, kAutoBotPauseOptions.data());
    lv_obj_add_event_cb(autobot_pause_dropdown_,
                        autobot_pause_dropdown_changed_cb,
                        LV_EVENT_VALUE_CHANGED,
                        this);

    autobot_pixeljoy_row_ = make_row("PJ replies");
    autobot_pixeljoy_dropdown_ = lv_dropdown_create(autobot_pixeljoy_row_);
    style_control(autobot_pixeljoy_dropdown_);
    lv_dropdown_set_options(autobot_pixeljoy_dropdown_, kAutoBotPauseOptions.data());
    lv_obj_add_event_cb(autobot_pixeljoy_dropdown_,
                        autobot_pixeljoy_dropdown_changed_cb,
                        LV_EVENT_VALUE_CHANGED,
                        this);

    autobot_pixeljoy_address_row_ = make_row("Scan PixelJoy");
    lv_obj_add_flag(autobot_pixeljoy_address_row_, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(autobot_pixeljoy_address_row_,
                        pixeljoy_scan_row_clicked_cb,
                        LV_EVENT_CLICKED,
                        this);
    autobot_pixeljoy_address_label_ = lv_label_create(autobot_pixeljoy_address_row_);
    lv_obj_set_width(autobot_pixeljoy_address_label_, 190);
    lv_label_set_long_mode(autobot_pixeljoy_address_label_, LV_LABEL_LONG_CLIP);
    lv_obj_set_style_text_align(autobot_pixeljoy_address_label_, LV_TEXT_ALIGN_RIGHT, 0);
    const lv_font_t* pixeljoy_address_font = assets().load_standard_font(9, app::StandardFontWeight::Regular);
    lv_obj_set_style_text_font(autobot_pixeljoy_address_label_,
                               pixeljoy_address_font ? pixeljoy_address_font : &lv_font_montserrat_10,
                               0);
    reactive::bind_theme(autobot_pixeljoy_address_label_,
                         view_model().dark_mode_subject(),
                         reactive::ThemeRole::Text);

    autobot_pixeljoy_color_row_ = make_row("PJ color");
    autobot_pixeljoy_color_dropdown_ = lv_dropdown_create(autobot_pixeljoy_color_row_);
    style_control(autobot_pixeljoy_color_dropdown_);
    std::string pixeljoy_color_options;
    for (std::size_t index = 0; index < app::kAutoBotPixelJoyColors.size(); ++index) {
        if (index > 0) {
            pixeljoy_color_options.push_back('\n');
        }
        pixeljoy_color_options.append(app::kAutoBotPixelJoyColors[index].label);
    }
    lv_dropdown_set_options(autobot_pixeljoy_color_dropdown_,
                            pixeljoy_color_options.c_str());
    lv_obj_add_event_cb(autobot_pixeljoy_color_dropdown_,
                        autobot_pixeljoy_color_dropdown_changed_cb,
                        LV_EVENT_VALUE_CHANGED,
                        this);

    autobot_pixeljoy_font_row_ = make_row("PJ font");
    autobot_pixeljoy_font_dropdown_ = lv_dropdown_create(autobot_pixeljoy_font_row_);
    style_control(autobot_pixeljoy_font_dropdown_);
    std::string pixeljoy_font_options;
    for (std::size_t index = 0; index < app::kAutoBotPixelJoyFontLabels.size(); ++index) {
        if (index > 0) {
            pixeljoy_font_options.push_back('\n');
        }
        pixeljoy_font_options.append(app::kAutoBotPixelJoyFontLabels[index]);
    }
    lv_dropdown_set_options(autobot_pixeljoy_font_dropdown_,
                            pixeljoy_font_options.c_str());
    lv_obj_add_event_cb(autobot_pixeljoy_font_dropdown_,
                        autobot_pixeljoy_font_dropdown_changed_cb,
                        LV_EVENT_VALUE_CHANGED,
                        this);

    autobot_pixeljoy_speed_row_ = make_row("PJ speed");
    autobot_pixeljoy_speed_dropdown_ = lv_dropdown_create(autobot_pixeljoy_speed_row_);
    style_control(autobot_pixeljoy_speed_dropdown_);
    std::string pixeljoy_speed_options;
    for (std::size_t index = 0; index < app::kAutoBotPixelJoySpeedLabels.size(); ++index) {
        if (index > 0) {
            pixeljoy_speed_options.push_back('\n');
        }
        pixeljoy_speed_options.append(app::kAutoBotPixelJoySpeedLabels[index]);
    }
    lv_dropdown_set_options(autobot_pixeljoy_speed_dropdown_,
                            pixeljoy_speed_options.c_str());
    lv_obj_add_event_cb(autobot_pixeljoy_speed_dropdown_,
                        autobot_pixeljoy_speed_dropdown_changed_cb,
                        LV_EVENT_VALUE_CHANGED,
                        this);

    autobot_pixeljoy_flip_row_ = make_row("PJ flip");
    autobot_pixeljoy_flip_dropdown_ = lv_dropdown_create(autobot_pixeljoy_flip_row_);
    style_control(autobot_pixeljoy_flip_dropdown_);
    lv_dropdown_set_options(autobot_pixeljoy_flip_dropdown_, kAutoBotPauseOptions.data());
    lv_obj_add_event_cb(autobot_pixeljoy_flip_dropdown_,
                        autobot_pixeljoy_flip_dropdown_changed_cb,
                        LV_EVENT_VALUE_CHANGED,
                        this);

    autobot_pixeljoy_source_row_ = make_row("PJ source");
    autobot_pixeljoy_source_dropdown_ = lv_dropdown_create(autobot_pixeljoy_source_row_);
    style_control(autobot_pixeljoy_source_dropdown_);
    std::string pixeljoy_source_options;
    for (std::size_t index = 0; index < app::kAutoBotPixelJoySourceLabels.size(); ++index) {
        if (index > 0) {
            pixeljoy_source_options.push_back('\n');
        }
        pixeljoy_source_options.append(app::kAutoBotPixelJoySourceLabels[index]);
    }
    lv_dropdown_set_options(autobot_pixeljoy_source_dropdown_,
                            pixeljoy_source_options.c_str());
    lv_obj_add_event_cb(autobot_pixeljoy_source_dropdown_,
                        autobot_pixeljoy_source_dropdown_changed_cb,
                        LV_EVENT_VALUE_CHANGED,
                        this);

    refresh_provider_display();
    refresh_active_api_key_display();
    refresh_active_model_display();
    refresh_chat_provider_display();
    refresh_active_chat_model_display();
    refresh_deepseek_api_key_display();
    refresh_personality_display();
    refresh_chat_personality_display();
    refresh_chat_font_display();
    refresh_chat_theme_display();
    refresh_chat_reading_view_display();
    refresh_chat_reading_scroll_display();
    refresh_chat_reading_speed_display();
    refresh_voice_mode_display();
    refresh_voice_display();
    refresh_word_game_group_display();
    refresh_word_game_preset_display();
    refresh_camera_filter_display();
    refresh_screensaver_mode_display();
    refresh_screensaver_timeout_display();
    refresh_falcon_display();
    refresh_autobot_display();
    apply_group_visibility();
    refresh_focus_display();
    refresh_status_display();

    qr_overlay_ = lv_obj_create(root());
    lv_obj_remove_style_all(qr_overlay_);
    lv_obj_set_size(qr_overlay_, view::kScreenWidth, view::kScreenHeight);
    lv_obj_set_pos(qr_overlay_, 0, 0);
    reactive::bind_theme(qr_overlay_, view_model().dark_mode_subject(), reactive::ThemeRole::Screen);
    lv_obj_clear_flag(qr_overlay_, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(qr_overlay_, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(qr_overlay_, qr_overlay_clicked_cb, LV_EVENT_CLICKED, this);

    auto* qr_title = lv_label_create(qr_overlay_);
    lv_label_set_text(qr_title, "Scan to visit");
    auto* qr_title_font = assets().load_standard_font(12, app::StandardFontWeight::Bold);
    lv_obj_set_style_text_font(qr_title, qr_title_font ? qr_title_font : &lv_font_montserrat_12, 0);
    lv_obj_align(qr_title, LV_ALIGN_TOP_LEFT, 8, 4);
    reactive::bind_theme(qr_title, view_model().dark_mode_subject(), reactive::ThemeRole::Text);

    auto* qr_close_hint = lv_label_create(qr_overlay_);
    lv_label_set_text(qr_close_hint, "ESC / Back: Close");
    auto* qr_close_font = assets().load_standard_font(9, app::StandardFontWeight::Regular);
    lv_obj_set_style_text_font(qr_close_hint, qr_close_font ? qr_close_font : &lv_font_montserrat_10, 0);
    lv_obj_align(qr_close_hint, LV_ALIGN_TOP_RIGHT, -8, 5);
    reactive::bind_theme(qr_close_hint, view_model().dark_mode_subject(), reactive::ThemeRole::Text);

    const auto make_qr_panel = [&](const char* label_text,
                                   std::string_view url,
                                   lv_obj_t** qr_out = nullptr) {
        auto* panel = lv_obj_create(qr_overlay_);
        lv_obj_remove_style_all(panel);
        reactive::bind_theme(panel, view_model().dark_mode_subject(), reactive::ThemeRole::Button);
        lv_obj_set_size(panel, 74, 122);
        lv_obj_set_style_radius(panel, 5, 0);
        lv_obj_set_style_pad_all(panel, 0, 0);
        lv_obj_clear_flag(panel, LV_OBJ_FLAG_SCROLLABLE);

        auto* qr = lv_qrcode_create(panel);
        lv_obj_set_style_border_width(qr, 0, 0);
        lv_obj_set_style_pad_all(qr, 0, 0);
        lv_qrcode_set_size(qr, 64);
        lv_qrcode_set_dark_color(qr, lv_color_black());
        lv_qrcode_set_light_color(qr, lv_color_white());
        lv_qrcode_set_quiet_zone(qr, true);
        lv_obj_align(qr, LV_ALIGN_TOP_MID, 0, 7);
        (void) lv_qrcode_update(qr, url.data(), static_cast<uint32_t>(url.size()));

        auto* label = lv_label_create(panel);
        lv_label_set_text(label, label_text);
        auto* label_font = assets().load_standard_font(8, app::StandardFontWeight::Bold);
        lv_obj_set_style_text_font(label, label_font ? label_font : &lv_font_montserrat_10, 0);
        lv_obj_align(label, LV_ALIGN_BOTTOM_MID, 0, -4);
        reactive::bind_theme(label, view_model().dark_mode_subject(), reactive::ThemeRole::Text);
        if (qr_out) {
            *qr_out = qr;
        }
        return panel;
    };

    const auto webui_url = platform::webui::access_url();
    auto* webui_panel = make_qr_panel("WebUI", webui_url, &qr_webui_qr_);
    lv_obj_align(webui_panel, LV_ALIGN_TOP_LEFT, 4, 24);
    auto* ebay_panel = make_qr_panel("eBay", kEbayStoreUrl);
    lv_obj_align(ebay_panel, LV_ALIGN_TOP_LEFT, 83, 24);
    auto* youtube_panel = make_qr_panel("YouTube", kYouTubeChannelUrl);
    lv_obj_align(youtube_panel, LV_ALIGN_TOP_LEFT, 162, 24);
    auto* github_panel = make_qr_panel("GitHub", kGitHubRepoUrl);
    lv_obj_align(github_panel, LV_ALIGN_TOP_LEFT, 241, 24);

    qr_webui_hint_ = lv_label_create(qr_overlay_);
    lv_label_set_text(qr_webui_hint_, "");
    lv_obj_set_width(qr_webui_hint_, 310);
    lv_label_set_long_mode(qr_webui_hint_, LV_LABEL_LONG_CLIP);
    lv_obj_set_style_text_align(qr_webui_hint_, LV_TEXT_ALIGN_CENTER, 0);
    auto* webui_qr_overlay_font = assets().load_standard_font(8, app::StandardFontWeight::Regular);
    lv_obj_set_style_text_font(qr_webui_hint_, webui_qr_overlay_font ? webui_qr_overlay_font : &lv_font_montserrat_10, 0);
    lv_obj_align(qr_webui_hint_, LV_ALIGN_BOTTOM_MID, 0, -3);
    reactive::bind_theme(qr_webui_hint_, view_model().dark_mode_subject(), reactive::ThemeRole::Text);

    lv_obj_add_flag(qr_overlay_, LV_OBJ_FLAG_HIDDEN);

    pixeljoy_overlay_ = lv_obj_create(root());
    lv_obj_remove_style_all(pixeljoy_overlay_);
    lv_obj_set_size(pixeljoy_overlay_, view::kScreenWidth, view::kScreenHeight);
    lv_obj_set_pos(pixeljoy_overlay_, 0, 0);
    reactive::bind_theme(pixeljoy_overlay_, view_model().dark_mode_subject(), reactive::ThemeRole::Screen);
    lv_obj_clear_flag(pixeljoy_overlay_, LV_OBJ_FLAG_SCROLLABLE);

    pixeljoy_title_label_ = lv_label_create(pixeljoy_overlay_);
    lv_label_set_text(pixeljoy_title_label_, "PixelJoy Scanner");
    auto* pixeljoy_title_font = assets().load_standard_font(12, app::StandardFontWeight::Bold);
    lv_obj_set_style_text_font(pixeljoy_title_label_,
                               pixeljoy_title_font ? pixeljoy_title_font : &lv_font_montserrat_12,
                               0);
    lv_obj_align(pixeljoy_title_label_, LV_ALIGN_TOP_LEFT, 8, 4);
    reactive::bind_theme(pixeljoy_title_label_, view_model().dark_mode_subject(), reactive::ThemeRole::Text);

    pixeljoy_status_label_ = lv_label_create(pixeljoy_overlay_);
    lv_label_set_text(pixeljoy_status_label_, "Press Enter to scan");
    lv_obj_set_width(pixeljoy_status_label_, 300);
    lv_label_set_long_mode(pixeljoy_status_label_, LV_LABEL_LONG_DOT);
    auto* pixeljoy_status_font = assets().load_standard_font(9, app::StandardFontWeight::Regular);
    lv_obj_set_style_text_font(pixeljoy_status_label_,
                               pixeljoy_status_font ? pixeljoy_status_font : &lv_font_montserrat_10,
                               0);
    lv_obj_align(pixeljoy_status_label_, LV_ALIGN_TOP_LEFT, 8, 22);
    reactive::bind_theme(pixeljoy_status_label_, view_model().dark_mode_subject(), reactive::ThemeRole::Text);

    pixeljoy_list_ = lv_obj_create(pixeljoy_overlay_);
    lv_obj_remove_style_all(pixeljoy_list_);
    lv_obj_set_size(pixeljoy_list_, 304, 102);
    lv_obj_align(pixeljoy_list_, LV_ALIGN_TOP_MID, 0, 38);
    lv_obj_set_flex_flow(pixeljoy_list_, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(pixeljoy_list_, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
    lv_obj_set_style_pad_row(pixeljoy_list_, 2, 0);
    lv_obj_add_flag(pixeljoy_list_, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_scroll_dir(pixeljoy_list_, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(pixeljoy_list_, LV_SCROLLBAR_MODE_AUTO);

    auto* pixeljoy_hint = lv_label_create(pixeljoy_overlay_);
    lv_label_set_text(pixeljoy_hint, "Up/Down select  Enter save  Esc close");
    lv_obj_set_width(pixeljoy_hint, 310);
    lv_label_set_long_mode(pixeljoy_hint, LV_LABEL_LONG_CLIP);
    lv_obj_set_style_text_align(pixeljoy_hint, LV_TEXT_ALIGN_CENTER, 0);
    auto* pixeljoy_hint_font = assets().load_standard_font(8, app::StandardFontWeight::Regular);
    lv_obj_set_style_text_font(pixeljoy_hint,
                               pixeljoy_hint_font ? pixeljoy_hint_font : &lv_font_montserrat_10,
                               0);
    lv_obj_align(pixeljoy_hint, LV_ALIGN_BOTTOM_MID, 0, -4);
    reactive::bind_theme(pixeljoy_hint, view_model().dark_mode_subject(), reactive::ThemeRole::Text);

    lv_obj_add_flag(pixeljoy_overlay_, LV_OBJ_FLAG_HIDDEN);
}

bool ButterScreen::handle_key(uint32_t key, bool long_pressed) {
    if (key == platform::kKeyPrintScreen) {
        return false;
    }

    if (pixeljoy_scan_overlay_visible()) {
        if (key == platform::kKeyHelp) {
            return false;
        }
        if (key == LV_KEY_ESC) {
            close_pixeljoy_scan_overlay();
            return true;
        }
        if (key == LV_KEY_UP) {
            select_pixeljoy_scan_index(-1);
            return true;
        }
        if (key == LV_KEY_DOWN) {
            select_pixeljoy_scan_index(1);
            return true;
        }
        if (key == LV_KEY_ENTER || key == '\r' || key == '\n' || key == ' ') {
            apply_pixeljoy_scan_selection();
            return true;
        }
        return true;
    }

    if (qr_overlay_visible()) {
        if (key == platform::kKeyHelp) {
            return false;
        }
        close_qr_overlay();
        return true;
    }

    if (key == LV_KEY_ESC) {
        view_model().show_apple_page();
        return true;
    }

    if (long_pressed) {
        return false;
    }

    if (key == LV_KEY_UP) {
        focus_previous();
        return true;
    }

    if (key == LV_KEY_DOWN) {
        focus_next();
        return true;
    }

    if (key == LV_KEY_LEFT) {
        switch (focus_) {
            case FocusField::Provider:
                select_previous_provider();
                return true;
            case FocusField::ApiKey:
                return false;
            case FocusField::Model:
                select_previous_model();
                return true;
            case FocusField::ChatProvider:
                select_previous_chat_provider();
                return true;
            case FocusField::ChatModel:
                select_previous_chat_model();
                return true;
            case FocusField::DeepSeekKey:
                return false;
            case FocusField::Personality:
                select_previous_personality();
                return true;
            case FocusField::ChatPersonality:
                select_previous_chat_personality();
                return true;
            case FocusField::ChatFont:
                select_previous_chat_font_size();
                return true;
            case FocusField::ChatTheme:
                select_previous_chat_theme();
                return true;
            case FocusField::ChatReadingView:
                select_previous_chat_reading_view();
                return true;
            case FocusField::ChatReadingScroll:
                select_previous_chat_reading_scroll();
                return true;
            case FocusField::ChatReadingSpeed:
                select_previous_chat_reading_speed();
                return true;
            case FocusField::VoiceMode:
                selected_voice_mode_index_ = selected_voice_mode_index_ == 0 ? 1U : 0U;
                settings_.voice_mode_enabled = selected_voice_mode_index_ != 0;
                dirty_ = true;
                action_status_.clear();
                refresh_voice_mode_display();
                refresh_status_display();
                return true;
            case FocusField::Voice:
                select_previous_voice();
                return true;
            case FocusField::WordGameGroup:
                if (word_game_group_expanded_) {
                    toggle_word_game_group();
                }
                return true;
            case FocusField::WordGamePreset:
                select_previous_word_game_preset();
                return true;
            case FocusField::WordGamePlay:
                return true;
            case FocusField::CameraFilter:
                select_previous_camera_filter();
                return true;
            case FocusField::Screensaver:
                select_previous_screensaver_mode();
                return true;
            case FocusField::ScreensaverTimeout:
                select_previous_screensaver_timeout();
                return true;
            case FocusField::ApiGroup:
                if (api_group_expanded_) {
                    toggle_api_group();
                }
                return true;
            case FocusField::ChatGroup:
                if (chat_group_expanded_) {
                    toggle_chat_group();
                }
                return true;
            case FocusField::WebUiQr:
                return true;
            case FocusField::QrCodes:
                return true;
            case FocusField::Games:
                return true;
            case FocusField::Falcon:
                return true;
            case FocusField::AutoBotGroup:
                if (autobot_group_expanded_) {
                    toggle_autobot_group();
                }
                return true;
            case FocusField::AutoBotGroqKey:
            case FocusField::AutoBotLatitude:
            case FocusField::AutoBotLongitude:
                return false;
            case FocusField::AutoBotGroqModel:
                select_previous_autobot_groq_model();
                return true;
            case FocusField::AutoBotGroqSwitch:
                adjust_autobot_groq_soft_limit(-5);
                return true;
            case FocusField::AutoBotChatProvider:
                select_previous_autobot_chat_provider();
                return true;
            case FocusField::AutoBotChatModel:
                select_previous_autobot_chat_model();
                return true;
            case FocusField::AutoBotMode:
                select_previous_autobot_mode();
                return true;
            case FocusField::AutoBotContentSource:
                select_previous_autobot_source();
                return true;
            case FocusField::AutoBotRequests:
                return false;
            case FocusField::AutoBotNwsMix:
                adjust_autobot_nws_mix(-1);
                return true;
            case FocusField::AutoBotPauseGroq:
                autobot_pause_groq_ = !autobot_pause_groq_;
                dirty_ = true;
                action_status_.clear();
                refresh_autobot_display();
                refresh_status_display();
                return true;
            case FocusField::AutoBotPixelJoy:
                select_previous_autobot_pixeljoy();
                return true;
            case FocusField::AutoBotPixelJoyAddress:
                start_pixeljoy_scan();
                return true;
            case FocusField::AutoBotPixelJoyColor:
                select_previous_autobot_pixeljoy_color();
                return true;
            case FocusField::AutoBotPixelJoyFont:
                select_previous_autobot_pixeljoy_font();
                return true;
            case FocusField::AutoBotPixelJoySpeed:
                select_previous_autobot_pixeljoy_speed();
                return true;
            case FocusField::AutoBotPixelJoyFlip:
                autobot_pixeljoy_flip_ = !autobot_pixeljoy_flip_;
                settings_.pixeljoy_flip = autobot_pixeljoy_flip_;
                dirty_ = true;
                action_status_.clear();
                refresh_autobot_pixeljoy_flip_display();
                refresh_status_display();
                return true;
            case FocusField::AutoBotPixelJoySource:
                select_previous_autobot_pixeljoy_source();
                return true;
        }
    }

    if (key == LV_KEY_RIGHT) {
        switch (focus_) {
            case FocusField::Provider:
                select_next_provider();
                return true;
            case FocusField::ApiKey:
                return false;
            case FocusField::Model:
                select_next_model();
                return true;
            case FocusField::ChatProvider:
                select_next_chat_provider();
                return true;
            case FocusField::ChatModel:
                select_next_chat_model();
                return true;
            case FocusField::DeepSeekKey:
                return false;
            case FocusField::Personality:
                select_next_personality();
                return true;
            case FocusField::ChatPersonality:
                select_next_chat_personality();
                return true;
            case FocusField::ChatFont:
                select_next_chat_font_size();
                return true;
            case FocusField::ChatTheme:
                select_next_chat_theme();
                return true;
            case FocusField::ChatReadingView:
                select_next_chat_reading_view();
                return true;
            case FocusField::ChatReadingScroll:
                select_next_chat_reading_scroll();
                return true;
            case FocusField::ChatReadingSpeed:
                select_next_chat_reading_speed();
                return true;
            case FocusField::VoiceMode:
                selected_voice_mode_index_ = selected_voice_mode_index_ == 0 ? 1U : 0U;
                settings_.voice_mode_enabled = selected_voice_mode_index_ != 0;
                dirty_ = true;
                action_status_.clear();
                refresh_voice_mode_display();
                refresh_status_display();
                return true;
            case FocusField::Voice:
                select_next_voice();
                return true;
            case FocusField::WordGameGroup:
                if (!word_game_group_expanded_) {
                    toggle_word_game_group();
                }
                return true;
            case FocusField::WordGamePreset:
                select_next_word_game_preset();
                return true;
            case FocusField::WordGamePlay:
                return true;
            case FocusField::CameraFilter:
                select_next_camera_filter();
                return true;
            case FocusField::Screensaver:
                select_next_screensaver_mode();
                return true;
            case FocusField::ScreensaverTimeout:
                select_next_screensaver_timeout();
                return true;
            case FocusField::ApiGroup:
                if (!api_group_expanded_) {
                    toggle_api_group();
                }
                return true;
            case FocusField::ChatGroup:
                if (!chat_group_expanded_) {
                    toggle_chat_group();
                }
                return true;
            case FocusField::WebUiQr:
                open_qr_overlay();
                return true;
            case FocusField::QrCodes:
                open_qr_overlay();
                return true;
            case FocusField::Games:
                return true;
            case FocusField::Falcon:
                return true;
            case FocusField::AutoBotGroup:
                if (!autobot_group_expanded_) {
                    toggle_autobot_group();
                }
                return true;
            case FocusField::AutoBotGroqKey:
            case FocusField::AutoBotLatitude:
            case FocusField::AutoBotLongitude:
                return false;
            case FocusField::AutoBotGroqModel:
                select_next_autobot_groq_model();
                return true;
            case FocusField::AutoBotGroqSwitch:
                adjust_autobot_groq_soft_limit(5);
                return true;
            case FocusField::AutoBotChatProvider:
                select_next_autobot_chat_provider();
                return true;
            case FocusField::AutoBotChatModel:
                select_next_autobot_chat_model();
                return true;
            case FocusField::AutoBotMode:
                select_next_autobot_mode();
                return true;
            case FocusField::AutoBotContentSource:
                select_next_autobot_source();
                return true;
            case FocusField::AutoBotRequests:
                return false;
            case FocusField::AutoBotNwsMix:
                adjust_autobot_nws_mix(1);
                return true;
            case FocusField::AutoBotPauseGroq:
                autobot_pause_groq_ = !autobot_pause_groq_;
                dirty_ = true;
                action_status_.clear();
                refresh_autobot_display();
                refresh_status_display();
                return true;
            case FocusField::AutoBotPixelJoy:
                select_next_autobot_pixeljoy();
                return true;
            case FocusField::AutoBotPixelJoyAddress:
                start_pixeljoy_scan();
                return true;
            case FocusField::AutoBotPixelJoyColor:
                select_next_autobot_pixeljoy_color();
                return true;
            case FocusField::AutoBotPixelJoyFont:
                select_next_autobot_pixeljoy_font();
                return true;
            case FocusField::AutoBotPixelJoySpeed:
                select_next_autobot_pixeljoy_speed();
                return true;
            case FocusField::AutoBotPixelJoyFlip:
                autobot_pixeljoy_flip_ = !autobot_pixeljoy_flip_;
                settings_.pixeljoy_flip = autobot_pixeljoy_flip_;
                dirty_ = true;
                action_status_.clear();
                refresh_autobot_pixeljoy_flip_display();
                refresh_status_display();
                return true;
            case FocusField::AutoBotPixelJoySource:
                select_next_autobot_pixeljoy_source();
                return true;
        }
    }

    if (key == LV_KEY_ENTER || key == '\r' || key == '\n') {
        if (focus_ == FocusField::ApiGroup) {
            toggle_api_group();
            return true;
        }
        if (focus_ == FocusField::ChatGroup) {
            toggle_chat_group();
            return true;
        }
        if (focus_ == FocusField::WordGameGroup) {
            toggle_word_game_group();
            return true;
        }
        if (focus_ == FocusField::AutoBotGroup) {
            toggle_autobot_group();
            return true;
        }
        if (focus_ == FocusField::WordGamePlay) {
            if (save_settings()) {
                view_model().show_word_game_page();
            }
            return true;
        }
        if (focus_ == FocusField::WebUiQr || focus_ == FocusField::QrCodes) {
            open_qr_overlay();
            return true;
        }
        if (focus_ == FocusField::Games) {
            view_model().show_game_page();
            return true;
        }
        if (focus_ == FocusField::Falcon) {
            activate_falcon_row();
            return true;
        }
        if (focus_ == FocusField::AutoBotPixelJoyAddress) {
            start_pixeljoy_scan();
            return true;
        }
        return save_settings();
    }

    if (key == LV_KEY_BACKSPACE || key == LV_KEY_DEL || key == 8u) {
        if (focus_ == FocusField::ApiKey) {
            auto& buffer = active_api_key_buffer();
            if (!buffer.empty()) {
                buffer.pop_back();
                dirty_ = true;
                action_status_.clear();
                refresh_active_api_key_display();
                refresh_status_display();
            }
        }
        else if (focus_ == FocusField::DeepSeekKey) {
            if (!deepseek_api_key_buffer_.empty()) {
                deepseek_api_key_buffer_.pop_back();
                dirty_ = true;
                action_status_.clear();
                refresh_deepseek_api_key_display();
                refresh_status_display();
            }
        }
        else if (focus_ == FocusField::AutoBotGroqKey) {
            if (!groq_api_key_buffer_.empty()) {
                groq_api_key_buffer_.pop_back();
                dirty_ = true;
                action_status_.clear();
                refresh_autobot_key_display();
                refresh_status_display();
            }
        }
        else if (focus_ == FocusField::AutoBotLatitude || focus_ == FocusField::AutoBotLongitude) {
            auto& buffer = focus_ == FocusField::AutoBotLatitude ? autobot_latitude_buffer_
                                                                 : autobot_longitude_buffer_;
            if (!buffer.empty()) {
                buffer.pop_back();
                dirty_ = true;
                action_status_.clear();
                refresh_autobot_coords_display();
                refresh_status_display();
            }
        }
        return true;
    }

    if (!is_printable_key(key)) {
        return false;
    }

    if (focus_ == FocusField::AutoBotGroqKey) {
        if (groq_api_key_buffer_.size() < kMaxApiKeyLength) {
            groq_api_key_buffer_.push_back(static_cast<char>(key));
            dirty_ = true;
            action_status_.clear();
            refresh_autobot_key_display();
            refresh_status_display();
        }
        return true;
    }
    if (focus_ == FocusField::AutoBotLatitude || focus_ == FocusField::AutoBotLongitude) {
        const bool coordinate_char = (key >= '0' && key <= '9') || key == '.' ||
                                     key == '-' || key == '+';
        if (!coordinate_char) {
            return true;
        }
        auto& buffer = focus_ == FocusField::AutoBotLatitude ? autobot_latitude_buffer_
                                                             : autobot_longitude_buffer_;
        if (buffer.size() < 15) {
            buffer.push_back(static_cast<char>(key));
            dirty_ = true;
            action_status_.clear();
            refresh_autobot_coords_display();
            refresh_status_display();
        }
        return true;
    }
    if (focus_ != FocusField::ApiKey && focus_ != FocusField::DeepSeekKey) {
        return false;
    }

    auto& buffer = focus_ == FocusField::DeepSeekKey ? deepseek_api_key_buffer_ : active_api_key_buffer();
    if (buffer.size() < kMaxApiKeyLength) {
        buffer.push_back(static_cast<char>(key));
        dirty_ = true;
        action_status_.clear();
        if (focus_ == FocusField::DeepSeekKey) {
            refresh_deepseek_api_key_display();
        }
        else {
            refresh_active_api_key_display();
        }
        refresh_status_display();
    }
    return true;
}

void ButterScreen::refresh_provider_display() {
    if (!provider_dropdown_) {
        return;
    }
    lv_dropdown_set_selected(provider_dropdown_, static_cast<uint16_t>(selected_provider_index_));
}

void ButterScreen::refresh_active_api_key_display() {
    if (!api_key_textarea_) {
        return;
    }
    const auto provider = selected_provider();
    lv_textarea_set_placeholder_text(api_key_textarea_,
                                     provider == app::GenerationProvider::OpenAI
                                         ? "Paste OpenAI key"
                                         : (provider == app::GenerationProvider::Meta
                                                ? "Paste Meta key"
                                                : "Paste Gemini key"));
    lv_textarea_set_text(api_key_textarea_, active_api_key_buffer().c_str());
    lv_textarea_set_cursor_pos(api_key_textarea_, LV_TEXTAREA_CURSOR_LAST);
}

void ButterScreen::refresh_active_model_display() {
    if (!model_dropdown_) {
        return;
    }

    const auto provider = selected_provider();
    const std::string options =
        provider == app::GenerationProvider::OpenAI
            ? model_dropdown_options(app::kOpenAIModelOptions)
            : (provider == app::GenerationProvider::Meta
                   ? model_dropdown_options(app::kMetaModelOptions)
                   : model_dropdown_options(app::kGeminiModelOptions));
    lv_dropdown_set_options(model_dropdown_, options.c_str());
    const std::size_t selected_index =
        provider == app::GenerationProvider::OpenAI
            ? selected_openai_model_index_
            : (provider == app::GenerationProvider::Meta ? selected_meta_model_index_
                                                          : selected_gemini_model_index_);
    lv_dropdown_set_selected(model_dropdown_, static_cast<uint16_t>(selected_index));
}

void ButterScreen::refresh_chat_provider_display() {
    if (!chat_provider_dropdown_) {
        return;
    }
    lv_dropdown_set_selected(chat_provider_dropdown_,
                             static_cast<uint16_t>(selected_chat_provider_index_));
}

void ButterScreen::refresh_deepseek_api_key_display() {
    if (!deepseek_key_textarea_) {
        return;
    }
    lv_textarea_set_text(deepseek_key_textarea_, deepseek_api_key_buffer_.c_str());
    lv_textarea_set_cursor_pos(deepseek_key_textarea_, LV_TEXTAREA_CURSOR_LAST);
}

void ButterScreen::refresh_active_chat_model_display() {
    if (!chat_model_dropdown_) {
        return;
    }
    const auto provider = selected_chat_provider();
    const std::string options =
        provider == app::ChatProvider::OpenAI
            ? model_dropdown_options(app::kOpenAIChatModelOptions)
            : (provider == app::ChatProvider::Meta
                   ? model_dropdown_options(app::kMetaChatModelOptions)
                   : (provider == app::ChatProvider::DeepSeek
                          ? model_dropdown_options(app::kDeepSeekChatModelOptions)
                          : model_dropdown_options(app::kGeminiChatModelOptions)));
    lv_dropdown_set_options(chat_model_dropdown_, options.c_str());
    const std::size_t selected_index =
        provider == app::ChatProvider::OpenAI
            ? selected_openai_chat_model_index_
            : (provider == app::ChatProvider::Meta
                   ? selected_meta_chat_model_index_
                   : (provider == app::ChatProvider::DeepSeek
                          ? selected_deepseek_chat_model_index_
                          : selected_gemini_chat_model_index_));
    lv_dropdown_set_selected(chat_model_dropdown_, static_cast<uint16_t>(selected_index));
}

void ButterScreen::refresh_personality_display() {
    if (!personality_dropdown_) {
        return;
    }
    lv_dropdown_set_selected(personality_dropdown_, static_cast<uint16_t>(selected_personality_index_));
}

void ButterScreen::refresh_chat_personality_display() {
    if (!chat_personality_dropdown_) {
        return;
    }
    std::string options;
    for (std::size_t index = 0; index < chat_personality_names_.size(); ++index) {
        if (index > 0) {
            options.push_back('\n');
        }
        options.append(chat_personality_names_[index]);
    }
    if (options.empty()) {
        options = "Neutral";
    }
    lv_dropdown_set_options(chat_personality_dropdown_, options.c_str());
    lv_dropdown_set_selected(chat_personality_dropdown_,
                             static_cast<uint16_t>(selected_chat_personality_index_));
}

void ButterScreen::refresh_chat_font_display() {
    if (chat_font_dropdown_) {
        lv_dropdown_set_selected(chat_font_dropdown_,
                                 static_cast<uint16_t>(selected_chat_font_size_index_));
    }
}

void ButterScreen::refresh_chat_theme_display() {
    if (chat_theme_dropdown_) {
        lv_dropdown_set_selected(chat_theme_dropdown_,
                                 static_cast<uint16_t>(selected_chat_theme_index_));
    }
}

void ButterScreen::refresh_chat_reading_view_display() {
    if (chat_reading_view_dropdown_) {
        lv_dropdown_set_selected(chat_reading_view_dropdown_,
                                 static_cast<uint16_t>(selected_chat_reading_view_index_));
    }
}

void ButterScreen::refresh_chat_reading_scroll_display() {
    if (chat_reading_scroll_dropdown_) {
        lv_dropdown_set_selected(chat_reading_scroll_dropdown_,
                                 static_cast<uint16_t>(selected_chat_reading_scroll_index_));
    }
}

void ButterScreen::refresh_chat_reading_speed_display() {
    if (chat_reading_speed_dropdown_) {
        lv_dropdown_set_selected(chat_reading_speed_dropdown_,
                                 static_cast<uint16_t>(selected_chat_reading_speed_index_));
    }
}

void ButterScreen::refresh_voice_mode_display() {
    if (voice_mode_dropdown_) {
        lv_dropdown_set_selected(voice_mode_dropdown_,
                                 static_cast<uint16_t>(selected_voice_mode_index_));
    }
}

void ButterScreen::refresh_voice_display() {
    if (voice_dropdown_) {
        lv_dropdown_set_selected(voice_dropdown_, static_cast<uint16_t>(selected_voice_index_));
    }
}

void ButterScreen::refresh_word_game_group_display() {
    if (!word_game_group_label_) {
        return;
    }
    lv_label_set_text(word_game_group_label_,
                      word_game_group_expanded_ ? "v Word Games" : "> Word Games");
    if (word_game_group_hint_) {
        const auto& presets = app::word_game_presets();
        const auto index = std::min(selected_word_game_index_, presets.size() - 1);
        lv_label_set_text(word_game_group_hint_, presets[index].name);
    }
}

void ButterScreen::refresh_word_game_preset_display() {
    if (word_game_preset_dropdown_) {
        lv_dropdown_set_selected(word_game_preset_dropdown_,
                                 static_cast<uint16_t>(selected_word_game_index_));
    }
}

void ButterScreen::refresh_camera_filter_display() {
    if (!camera_filter_dropdown_) {
        return;
    }
    lv_dropdown_set_selected(camera_filter_dropdown_, static_cast<uint16_t>(selected_camera_filter_index_));
}

void ButterScreen::refresh_screensaver_mode_display() {
    if (!screensaver_mode_dropdown_) {
        return;
    }
    lv_dropdown_set_selected(screensaver_mode_dropdown_,
                             static_cast<uint16_t>(selected_screensaver_mode_index_));
}

void ButterScreen::refresh_screensaver_timeout_display() {
    if (!screensaver_timeout_dropdown_) {
        return;
    }
    lv_dropdown_set_selected(screensaver_timeout_dropdown_,
                             static_cast<uint16_t>(selected_screensaver_timeout_index_));
}

void ButterScreen::refresh_falcon_display() {
    if (!falcon_hint_label_) {
        return;
    }
    const auto status = app::falcon_download_status(paths_);
    std::string hint;
    switch (status.state) {
        case app::FalconDownloadStatus::State::Installed:
            hint = falcon_delete_armed_ ? "Enter to confirm delete" : "Installed - Enter delete";
            break;
        case app::FalconDownloadStatus::State::Downloading: {
            const int percent = status.bytes_total > 0
                                    ? static_cast<int>((status.bytes_done * 100ULL) / status.bytes_total)
                                    : 0;
            hint = "Downloading " + std::to_string(percent) + "%";
            break;
        }
        case app::FalconDownloadStatus::State::Failed:
            hint = "Failed - Enter retry";
            break;
        default:
            hint = "Download 56 MB";
            break;
    }
    lv_label_set_text(falcon_hint_label_, hint.c_str());
}

void ButterScreen::activate_falcon_row() {
    const auto status = app::falcon_download_status(paths_);
    if (status.state == app::FalconDownloadStatus::State::Installed) {
        if (!falcon_delete_armed_) {
            falcon_delete_armed_ = true;
            action_status_ = "Press Enter again to delete Falcon";
        }
        else {
            std::string error;
            if (app::falcon_remove_model(paths_, error)) {
                falcon_delete_armed_ = false;
                action_status_ = "Falcon model deleted";
            }
            else {
                action_status_ = error.empty() ? "Falcon delete failed" : error;
            }
        }
        refresh_falcon_display();
        refresh_status_display();
        return;
    }
    falcon_delete_armed_ = false;
    if (status.state == app::FalconDownloadStatus::State::Downloading) {
        return;
    }
    std::string error;
    if (app::falcon_start_download(paths_, error)) {
        action_status_ = "Downloading Falcon...";
        last_falcon_state_ = static_cast<int>(app::FalconDownloadStatus::State::Downloading);
    }
    else {
        action_status_ = error.empty() ? "Falcon download failed" : error;
    }
    refresh_falcon_display();
    refresh_status_display();
}

void ButterScreen::refresh_autobot_group_display() {
    if (!autobot_group_label_) {
        return;
    }
    lv_label_set_text(autobot_group_label_,
                      autobot_group_expanded_ ? "v AutoBot" : "> AutoBot");
    if (!autobot_group_hint_) {
        return;
    }
    const auto mode_index = std::min(selected_autobot_mode_index_,
                                     app::kAutoBotModeLabels.size() - 1);
    const auto source_index = std::min(selected_autobot_source_index_,
                                       app::kAutoBotContentSourceLabels.size() - 1);
    const auto provider_index = std::min(selected_autobot_chat_provider_index_,
                                         app::kAutoBotChatProviderLabels.size() - 1);
    const std::string hint = std::string(app::kAutoBotModeLabels[mode_index]) + " • " +
                             std::string(app::kAutoBotContentSourceLabels[source_index]) + " • " +
                             std::string(app::kAutoBotChatProviderLabels[provider_index]);
    lv_label_set_text(autobot_group_hint_, hint.c_str());
}

void ButterScreen::refresh_autobot_display() {
    refresh_autobot_key_display();
    refresh_autobot_coords_display();
    refresh_autobot_chat_provider_display();
    refresh_autobot_chat_model_display();
    refresh_autobot_groq_model_display();
    refresh_autobot_groq_switch_display();
    refresh_autobot_quota_display();
    refresh_autobot_mode_display();
    refresh_autobot_source_display();
    refresh_autobot_pause_display();
    refresh_autobot_pixeljoy_display();
    refresh_autobot_pixeljoy_address_display();
    refresh_autobot_pixeljoy_color_display();
    refresh_autobot_pixeljoy_font_display();
    refresh_autobot_pixeljoy_speed_display();
    refresh_autobot_pixeljoy_flip_display();
    refresh_autobot_pixeljoy_source_display();
    refresh_autobot_numeric_display();
    refresh_autobot_group_display();
}

void ButterScreen::refresh_autobot_key_display() {
    if (!autobot_groq_key_textarea_) {
        return;
    }
    lv_textarea_set_text(autobot_groq_key_textarea_, groq_api_key_buffer_.c_str());
    lv_textarea_set_cursor_pos(autobot_groq_key_textarea_, LV_TEXTAREA_CURSOR_LAST);
}

void ButterScreen::refresh_autobot_coords_display() {
    if (autobot_latitude_textarea_) {
        lv_textarea_set_text(autobot_latitude_textarea_, autobot_latitude_buffer_.c_str());
        lv_textarea_set_cursor_pos(autobot_latitude_textarea_, LV_TEXTAREA_CURSOR_LAST);
    }
    if (autobot_longitude_textarea_) {
        lv_textarea_set_text(autobot_longitude_textarea_, autobot_longitude_buffer_.c_str());
        lv_textarea_set_cursor_pos(autobot_longitude_textarea_, LV_TEXTAREA_CURSOR_LAST);
    }
}

void ButterScreen::refresh_autobot_chat_provider_display() {
    if (!autobot_chat_provider_dropdown_) {
        return;
    }
    lv_dropdown_set_selected(autobot_chat_provider_dropdown_,
                             static_cast<uint16_t>(selected_autobot_chat_provider_index_));
}

void ButterScreen::refresh_autobot_chat_model_display() {
    if (!autobot_chat_model_dropdown_) {
        return;
    }
    const auto provider = selected_autobot_chat_provider();
    const auto count = autobot_chat_model_count(provider);
    if (selected_autobot_chat_model_index_ >= count) {
        selected_autobot_chat_model_index_ = 0;
    }
    std::string options;
    for (std::size_t index = 0; index < count; ++index) {
        if (index > 0) {
            options.push_back('\n');
        }
        options.append(autobot_chat_model_label_at(provider, index));
    }
    lv_dropdown_set_options(autobot_chat_model_dropdown_, options.c_str());
    lv_dropdown_set_selected(autobot_chat_model_dropdown_,
                             static_cast<uint16_t>(selected_autobot_chat_model_index_));
}

void ButterScreen::refresh_autobot_groq_model_display() {
    if (autobot_groq_model_dropdown_) {
        lv_dropdown_set_selected(
            autobot_groq_model_dropdown_,
            static_cast<uint16_t>(std::min<std::size_t>(
                selected_autobot_groq_model_index_, app::kAutoBotGroqModelCount - 1)));
    }
}

void ButterScreen::refresh_autobot_groq_switch_display() {
    if (autobot_groq_switch_label_) {
        const std::string text = std::to_string(autobot_groq_soft_limit_);
        lv_label_set_text(autobot_groq_switch_label_, text.c_str());
    }
}

void ButterScreen::refresh_autobot_quota_display() {
    app::autobot_groq_quota::State quota;
    std::string error;
    (void) app::autobot_groq_quota::load(paths_.autobot_dir(), quota, error);
    const auto now = std::time(nullptr);
    if (app::autobot_groq_quota::tick(quota, now)) {
        (void) app::autobot_groq_quota::save(paths_.autobot_dir(), quota, error);
    }
    lv_obj_t* labels[3] = {autobot_quota_label_,
                           autobot_quota_120b_label_,
                           autobot_quota_qwen_label_};
    for (std::size_t index = 0; index < 3; ++index) {
        if (!labels[index]) {
            continue;
        }
        const std::string text =
            std::to_string(app::autobot_groq_quota::used(quota, index)) + "/" +
            std::to_string(app::autobot_groq_quota::limit(quota, index));
        lv_label_set_text(labels[index], text.c_str());
    }
}

void ButterScreen::refresh_autobot_mode_display() {
    if (autobot_mode_dropdown_) {
        lv_dropdown_set_selected(autobot_mode_dropdown_,
                                 static_cast<uint16_t>(selected_autobot_mode_index_));
    }
}

void ButterScreen::refresh_autobot_source_display() {
    if (autobot_source_dropdown_) {
        lv_dropdown_set_selected(autobot_source_dropdown_,
                                 static_cast<uint16_t>(selected_autobot_source_index_));
    }
}

void ButterScreen::refresh_autobot_pause_display() {
    if (autobot_pause_dropdown_) {
        lv_dropdown_set_selected(autobot_pause_dropdown_,
                                 autobot_pause_groq_ ? 1U : 0U);
    }
}

void ButterScreen::refresh_autobot_pixeljoy_display() {
    if (autobot_pixeljoy_dropdown_) {
        lv_dropdown_set_selected(autobot_pixeljoy_dropdown_,
                                 static_cast<uint16_t>(selected_autobot_pixeljoy_index_ ? 1U : 0U));
    }
}

void ButterScreen::refresh_autobot_pixeljoy_address_display() {
    if (autobot_pixeljoy_address_label_) {
        const std::string text = autobot_pixeljoy_address_buffer_.empty()
                                     ? std::string("Auto (scan)")
                                     : autobot_pixeljoy_address_buffer_;
        lv_label_set_text(autobot_pixeljoy_address_label_, text.c_str());
    }
}

void ButterScreen::refresh_autobot_pixeljoy_color_display() {
    if (autobot_pixeljoy_color_dropdown_) {
        const auto index = app::autoBotPixelJoyColorIndex(autobot_pixeljoy_color_buffer_);
        selected_autobot_pixeljoy_color_index_ = index;
        lv_dropdown_set_selected(autobot_pixeljoy_color_dropdown_,
                                 static_cast<uint16_t>(index));
    }
}

void ButterScreen::refresh_autobot_pixeljoy_font_display() {
    if (autobot_pixeljoy_font_dropdown_) {
        const auto index = std::min(selected_autobot_pixeljoy_font_index_,
                                    app::kAutoBotPixelJoyFontIds.size() - 1);
        lv_dropdown_set_selected(autobot_pixeljoy_font_dropdown_,
                                 static_cast<uint16_t>(index));
    }
}

void ButterScreen::refresh_autobot_pixeljoy_speed_display() {
    if (autobot_pixeljoy_speed_dropdown_) {
        const auto index = std::min(selected_autobot_pixeljoy_speed_index_,
                                    app::kAutoBotPixelJoySpeedIds.size() - 1);
        lv_dropdown_set_selected(autobot_pixeljoy_speed_dropdown_,
                                 static_cast<uint16_t>(index));
    }
}

void ButterScreen::refresh_autobot_pixeljoy_flip_display() {
    if (autobot_pixeljoy_flip_dropdown_) {
        lv_dropdown_set_selected(autobot_pixeljoy_flip_dropdown_,
                                 autobot_pixeljoy_flip_ ? 1U : 0U);
    }
}

void ButterScreen::refresh_autobot_pixeljoy_source_display() {
    if (autobot_pixeljoy_source_dropdown_) {
        const auto index = std::min(selected_autobot_pixeljoy_source_index_,
                                    app::kAutoBotPixelJoySourceIds.size() - 1);
        lv_dropdown_set_selected(autobot_pixeljoy_source_dropdown_,
                                 static_cast<uint16_t>(index));
    }
}

void ButterScreen::refresh_autobot_numeric_display() {
    if (autobot_nws_mix_label_) {
        lv_label_set_text(autobot_nws_mix_label_,
                          std::to_string(autobot_nws_mix_per_day_).c_str());
    }
    refresh_autobot_groq_switch_display();
    refresh_autobot_quota_display();
}

void ButterScreen::refresh_status_display() {
    const std::string status = action_status_.empty() ? (dirty_ ? "Unsaved changes" : "Ready")
                                                      : action_status_;
    if (status_label_) {
        lv_label_set_text(status_label_, status.c_str());
    }
    view_model().set_header_status(status.c_str());
    refresh_group_display();
}

void ButterScreen::refresh_group_display() {
    if (api_group_label_) {
        lv_label_set_text(api_group_label_, api_group_expanded_ ? "v API Keys" : "> API Keys");
    }
    if (api_group_hint_) {
        const auto provider_name = std::string(app::provider_label(selected_provider()));
        const auto hint = provider_name + (active_api_key_buffer().empty() ? " • no key" : " • key set");
        lv_label_set_text(api_group_hint_, hint.c_str());
    }
    if (chat_group_label_) {
        lv_label_set_text(chat_group_label_, chat_group_expanded_ ? "v Chat & Voice" : "> Chat & Voice");
    }
    if (chat_group_hint_) {
        const auto provider_name = std::string(app::chat_provider_label(selected_chat_provider()));
        const auto hint = provider_name + " • Voice " + (selected_voice_mode_index_ != 0 ? "On" : "Off");
        lv_label_set_text(chat_group_hint_, hint.c_str());
    }
    refresh_word_game_group_display();
    refresh_autobot_group_display();
    if (webui_qr_hint_label_) {
        const auto hint = platform::webui::access_host() +
                          (platform::webui::using_default_password(paths_.settings_file())
                               ? " • dali"
                               : " • password set");
        lv_label_set_text(webui_qr_hint_label_, hint.c_str());
    }
}

void ButterScreen::apply_group_visibility() {
    const auto set_hidden = [](lv_obj_t* row, bool hidden) {
        if (!row) {
            return;
        }
        if (hidden) {
            lv_obj_add_flag(row, LV_OBJ_FLAG_HIDDEN);
        }
        else {
            lv_obj_remove_flag(row, LV_OBJ_FLAG_HIDDEN);
        }
    };
    set_hidden(provider_row_, !api_group_expanded_);
    set_hidden(api_key_row_, !api_group_expanded_);
    set_hidden(model_row_, !api_group_expanded_);
    set_hidden(chat_provider_row_, !chat_group_expanded_);
    set_hidden(chat_model_row_, !chat_group_expanded_);
    set_hidden(deepseek_key_row_, !chat_group_expanded_);
    set_hidden(chat_personality_row_, !chat_group_expanded_);
    set_hidden(chat_font_row_, !chat_group_expanded_);
    set_hidden(chat_theme_row_, !chat_group_expanded_);
    set_hidden(chat_reading_view_row_, !chat_group_expanded_);
    set_hidden(chat_reading_scroll_row_, !chat_group_expanded_);
    set_hidden(chat_reading_speed_row_, !chat_group_expanded_);
    set_hidden(voice_mode_row_, !chat_group_expanded_);
    set_hidden(voice_row_, !chat_group_expanded_);
    set_hidden(word_game_preset_row_, !word_game_group_expanded_);
    set_hidden(word_game_play_row_, !word_game_group_expanded_);
    const bool autobot_hidden = !autobot_group_expanded_;
    set_hidden(autobot_groq_key_row_, autobot_hidden);
    set_hidden(autobot_groq_model_row_, true);
    set_hidden(autobot_groq_switch_row_, autobot_hidden);
    set_hidden(autobot_quota_row_, autobot_hidden);
    set_hidden(autobot_quota_120b_row_, autobot_hidden);
    set_hidden(autobot_quota_qwen_row_, autobot_hidden);
    set_hidden(autobot_chat_provider_row_, autobot_hidden);
    set_hidden(autobot_chat_model_row_, autobot_hidden);
    set_hidden(autobot_mode_row_, autobot_hidden);
    set_hidden(autobot_source_row_, autobot_hidden);
    set_hidden(autobot_requests_row_, true);
    set_hidden(autobot_nws_mix_row_, autobot_hidden);
    set_hidden(autobot_latitude_row_, autobot_hidden);
    set_hidden(autobot_longitude_row_, autobot_hidden);
    set_hidden(autobot_pause_row_, autobot_hidden);
    set_hidden(autobot_pixeljoy_row_, autobot_hidden);
    set_hidden(autobot_pixeljoy_address_row_, autobot_hidden);
    set_hidden(autobot_pixeljoy_color_row_, autobot_hidden);
    set_hidden(autobot_pixeljoy_font_row_, autobot_hidden);
    set_hidden(autobot_pixeljoy_speed_row_, autobot_hidden);
    set_hidden(autobot_pixeljoy_flip_row_, autobot_hidden);
    set_hidden(autobot_pixeljoy_source_row_, autobot_hidden);
}

void ButterScreen::toggle_api_group() {
    api_group_expanded_ = !api_group_expanded_;
    apply_group_visibility();
    refresh_group_display();
    refresh_focus_display();
}

void ButterScreen::toggle_chat_group() {
    chat_group_expanded_ = !chat_group_expanded_;
    apply_group_visibility();
    refresh_group_display();
    refresh_focus_display();
}

void ButterScreen::toggle_word_game_group() {
    word_game_group_expanded_ = !word_game_group_expanded_;
    apply_group_visibility();
    refresh_word_game_group_display();
    refresh_focus_display();
}

void ButterScreen::toggle_autobot_group() {
    autobot_group_expanded_ = !autobot_group_expanded_;
    apply_group_visibility();
    refresh_autobot_group_display();
    refresh_focus_display();
}

bool ButterScreen::field_visible(FocusField field) const {
    switch (field) {
        case FocusField::Provider:
        case FocusField::ApiKey:
        case FocusField::Model:
            return api_group_expanded_;
        case FocusField::ChatProvider:
        case FocusField::ChatModel:
        case FocusField::DeepSeekKey:
        case FocusField::ChatPersonality:
        case FocusField::ChatFont:
        case FocusField::ChatTheme:
        case FocusField::ChatReadingView:
        case FocusField::ChatReadingScroll:
        case FocusField::ChatReadingSpeed:
        case FocusField::VoiceMode:
        case FocusField::Voice:
            return chat_group_expanded_;
        case FocusField::WordGamePreset:
        case FocusField::WordGamePlay:
            return word_game_group_expanded_;
        case FocusField::AutoBotGroqKey:
        case FocusField::AutoBotGroqSwitch:
        case FocusField::AutoBotChatProvider:
        case FocusField::AutoBotChatModel:
        case FocusField::AutoBotMode:
        case FocusField::AutoBotContentSource:
        case FocusField::AutoBotNwsMix:
        case FocusField::AutoBotLatitude:
        case FocusField::AutoBotLongitude:
        case FocusField::AutoBotPauseGroq:
        case FocusField::AutoBotPixelJoy:
        case FocusField::AutoBotPixelJoyAddress:
        case FocusField::AutoBotPixelJoyColor:
        case FocusField::AutoBotPixelJoyFont:
        case FocusField::AutoBotPixelJoySpeed:
        case FocusField::AutoBotPixelJoyFlip:
        case FocusField::AutoBotPixelJoySource:
            return autobot_group_expanded_;
        default:
            return true;
    }
}

void ButterScreen::refresh_focus_display() {
    const auto colors = view::palette(view_model().is_dark_mode());

    const auto set_row_style = [&](lv_obj_t* row, bool active) {
        if (!row) {
            return;
        }
        lv_obj_set_style_border_width(row, active ? 2 : 1, 0);
        lv_obj_set_style_border_color(row, active ? colors.primary : colors.border, 0);
    };

    set_row_style(api_group_row_, focus_ == FocusField::ApiGroup);
    set_row_style(provider_row_, focus_ == FocusField::Provider);
    set_row_style(api_key_row_, focus_ == FocusField::ApiKey);
    set_row_style(model_row_, focus_ == FocusField::Model);
    set_row_style(chat_group_row_, focus_ == FocusField::ChatGroup);
    set_row_style(chat_provider_row_, focus_ == FocusField::ChatProvider);
    set_row_style(chat_model_row_, focus_ == FocusField::ChatModel);
    set_row_style(deepseek_key_row_, focus_ == FocusField::DeepSeekKey);
    set_row_style(personality_row_, focus_ == FocusField::Personality);
    set_row_style(chat_personality_row_, focus_ == FocusField::ChatPersonality);
    set_row_style(chat_font_row_, focus_ == FocusField::ChatFont);
    set_row_style(chat_theme_row_, focus_ == FocusField::ChatTheme);
    set_row_style(chat_reading_view_row_, focus_ == FocusField::ChatReadingView);
    set_row_style(chat_reading_scroll_row_, focus_ == FocusField::ChatReadingScroll);
    set_row_style(chat_reading_speed_row_, focus_ == FocusField::ChatReadingSpeed);
    set_row_style(voice_mode_row_, focus_ == FocusField::VoiceMode);
    set_row_style(voice_row_, focus_ == FocusField::Voice);
    set_row_style(word_game_group_row_, focus_ == FocusField::WordGameGroup);
    set_row_style(word_game_preset_row_, focus_ == FocusField::WordGamePreset);
    set_row_style(word_game_play_row_, focus_ == FocusField::WordGamePlay);
    set_row_style(camera_filter_row_, focus_ == FocusField::CameraFilter);
    set_row_style(screensaver_row_, focus_ == FocusField::Screensaver);
    set_row_style(screensaver_timeout_row_, focus_ == FocusField::ScreensaverTimeout);
    set_row_style(webui_qr_row_, focus_ == FocusField::WebUiQr);
    set_row_style(qr_row_, focus_ == FocusField::QrCodes);
    set_row_style(games_row_, focus_ == FocusField::Games);
    set_row_style(falcon_row_, focus_ == FocusField::Falcon);
    set_row_style(autobot_group_row_, focus_ == FocusField::AutoBotGroup);
    set_row_style(autobot_groq_key_row_, focus_ == FocusField::AutoBotGroqKey);
    set_row_style(autobot_groq_model_row_, focus_ == FocusField::AutoBotGroqModel);
    set_row_style(autobot_groq_switch_row_, focus_ == FocusField::AutoBotGroqSwitch);
    set_row_style(autobot_quota_row_, false);
    set_row_style(autobot_quota_120b_row_, false);
    set_row_style(autobot_quota_qwen_row_, false);
    set_row_style(autobot_chat_provider_row_, focus_ == FocusField::AutoBotChatProvider);
    set_row_style(autobot_chat_model_row_, focus_ == FocusField::AutoBotChatModel);
    set_row_style(autobot_mode_row_, focus_ == FocusField::AutoBotMode);
    set_row_style(autobot_source_row_, focus_ == FocusField::AutoBotContentSource);
    set_row_style(autobot_requests_row_, false);
    set_row_style(autobot_nws_mix_row_, focus_ == FocusField::AutoBotNwsMix);
    set_row_style(autobot_latitude_row_, focus_ == FocusField::AutoBotLatitude);
    set_row_style(autobot_longitude_row_, focus_ == FocusField::AutoBotLongitude);
    set_row_style(autobot_pause_row_, focus_ == FocusField::AutoBotPauseGroq);
    set_row_style(autobot_pixeljoy_row_, focus_ == FocusField::AutoBotPixelJoy);
    set_row_style(autobot_pixeljoy_address_row_, focus_ == FocusField::AutoBotPixelJoyAddress);
    set_row_style(autobot_pixeljoy_color_row_, focus_ == FocusField::AutoBotPixelJoyColor);
    set_row_style(autobot_pixeljoy_font_row_, focus_ == FocusField::AutoBotPixelJoyFont);
    set_row_style(autobot_pixeljoy_speed_row_, focus_ == FocusField::AutoBotPixelJoySpeed);
    set_row_style(autobot_pixeljoy_flip_row_, focus_ == FocusField::AutoBotPixelJoyFlip);
    set_row_style(autobot_pixeljoy_source_row_, focus_ == FocusField::AutoBotPixelJoySource);

    lv_obj_t* focus_row = nullptr;
    lv_obj_t* focus_widget = nullptr;
    switch (focus_) {
        case FocusField::ApiGroup:
            focus_row = api_group_row_;
            break;
        case FocusField::ChatGroup:
            focus_row = chat_group_row_;
            break;
        case FocusField::WebUiQr:
            focus_row = webui_qr_row_;
            break;
        case FocusField::Provider:
            focus_row = provider_row_;
            focus_widget = provider_dropdown_;
            break;
        case FocusField::ApiKey:
            focus_row = api_key_row_;
            focus_widget = api_key_textarea_;
            break;
        case FocusField::Model:
            focus_row = model_row_;
            focus_widget = model_dropdown_;
            break;
        case FocusField::ChatProvider:
            focus_row = chat_provider_row_;
            focus_widget = chat_provider_dropdown_;
            break;
        case FocusField::ChatModel:
            focus_row = chat_model_row_;
            focus_widget = chat_model_dropdown_;
            break;
        case FocusField::DeepSeekKey:
            focus_row = deepseek_key_row_;
            focus_widget = deepseek_key_textarea_;
            break;
        case FocusField::Personality:
            focus_row = personality_row_;
            focus_widget = personality_dropdown_;
            break;
        case FocusField::ChatPersonality:
            focus_row = chat_personality_row_;
            focus_widget = chat_personality_dropdown_;
            break;
        case FocusField::ChatFont:
            focus_row = chat_font_row_;
            focus_widget = chat_font_dropdown_;
            break;
        case FocusField::ChatTheme:
            focus_row = chat_theme_row_;
            focus_widget = chat_theme_dropdown_;
            break;
        case FocusField::ChatReadingView:
            focus_row = chat_reading_view_row_;
            focus_widget = chat_reading_view_dropdown_;
            break;
        case FocusField::ChatReadingScroll:
            focus_row = chat_reading_scroll_row_;
            focus_widget = chat_reading_scroll_dropdown_;
            break;
        case FocusField::ChatReadingSpeed:
            focus_row = chat_reading_speed_row_;
            focus_widget = chat_reading_speed_dropdown_;
            break;
        case FocusField::VoiceMode:
            focus_row = voice_mode_row_;
            focus_widget = voice_mode_dropdown_;
            break;
        case FocusField::Voice:
            focus_row = voice_row_;
            focus_widget = voice_dropdown_;
            break;
        case FocusField::WordGameGroup:
            focus_row = word_game_group_row_;
            break;
        case FocusField::WordGamePreset:
            focus_row = word_game_preset_row_;
            focus_widget = word_game_preset_dropdown_;
            break;
        case FocusField::WordGamePlay:
            focus_row = word_game_play_row_;
            break;
        case FocusField::CameraFilter:
            focus_row = camera_filter_row_;
            focus_widget = camera_filter_dropdown_;
            break;
        case FocusField::Screensaver:
            focus_row = screensaver_row_;
            focus_widget = screensaver_mode_dropdown_;
            break;
        case FocusField::ScreensaverTimeout:
            focus_row = screensaver_timeout_row_;
            focus_widget = screensaver_timeout_dropdown_;
            break;
        case FocusField::QrCodes:
            focus_row = qr_row_;
            break;
        case FocusField::Games:
            focus_row = games_row_;
            break;
        case FocusField::Falcon:
            focus_row = falcon_row_;
            break;
        case FocusField::AutoBotGroup:
            focus_row = autobot_group_row_;
            break;
        case FocusField::AutoBotGroqKey:
            focus_row = autobot_groq_key_row_;
            focus_widget = autobot_groq_key_textarea_;
            break;
        case FocusField::AutoBotGroqModel:
            focus_row = autobot_groq_model_row_;
            focus_widget = autobot_groq_model_dropdown_;
            break;
        case FocusField::AutoBotGroqSwitch:
            focus_row = autobot_groq_switch_row_;
            break;
        case FocusField::AutoBotChatProvider:
            focus_row = autobot_chat_provider_row_;
            focus_widget = autobot_chat_provider_dropdown_;
            break;
        case FocusField::AutoBotChatModel:
            focus_row = autobot_chat_model_row_;
            focus_widget = autobot_chat_model_dropdown_;
            break;
        case FocusField::AutoBotMode:
            focus_row = autobot_mode_row_;
            focus_widget = autobot_mode_dropdown_;
            break;
        case FocusField::AutoBotContentSource:
            focus_row = autobot_source_row_;
            focus_widget = autobot_source_dropdown_;
            break;
        case FocusField::AutoBotRequests:
            focus_row = autobot_requests_row_;
            break;
        case FocusField::AutoBotNwsMix:
            focus_row = autobot_nws_mix_row_;
            break;
        case FocusField::AutoBotLatitude:
            focus_row = autobot_latitude_row_;
            focus_widget = autobot_latitude_textarea_;
            break;
        case FocusField::AutoBotLongitude:
            focus_row = autobot_longitude_row_;
            focus_widget = autobot_longitude_textarea_;
            break;
        case FocusField::AutoBotPauseGroq:
            focus_row = autobot_pause_row_;
            focus_widget = autobot_pause_dropdown_;
            break;
        case FocusField::AutoBotPixelJoy:
            focus_row = autobot_pixeljoy_row_;
            focus_widget = autobot_pixeljoy_dropdown_;
            break;
        case FocusField::AutoBotPixelJoyAddress:
            focus_row = autobot_pixeljoy_address_row_;
            break;
        case FocusField::AutoBotPixelJoyColor:
            focus_row = autobot_pixeljoy_color_row_;
            focus_widget = autobot_pixeljoy_color_dropdown_;
            break;
        case FocusField::AutoBotPixelJoyFont:
            focus_row = autobot_pixeljoy_font_row_;
            focus_widget = autobot_pixeljoy_font_dropdown_;
            break;
        case FocusField::AutoBotPixelJoySpeed:
            focus_row = autobot_pixeljoy_speed_row_;
            focus_widget = autobot_pixeljoy_speed_dropdown_;
            break;
        case FocusField::AutoBotPixelJoyFlip:
            focus_row = autobot_pixeljoy_flip_row_;
            focus_widget = autobot_pixeljoy_flip_dropdown_;
            break;
        case FocusField::AutoBotPixelJoySource:
            focus_row = autobot_pixeljoy_source_row_;
            focus_widget = autobot_pixeljoy_source_dropdown_;
            break;
    }

    const std::array<lv_obj_t*, 34> widgets = {
        provider_dropdown_,
        api_key_textarea_,
        model_dropdown_,
        chat_provider_dropdown_,
        chat_model_dropdown_,
        deepseek_key_textarea_,
        personality_dropdown_,
        chat_personality_dropdown_,
        chat_font_dropdown_,
        chat_theme_dropdown_,
        chat_reading_view_dropdown_,
        chat_reading_scroll_dropdown_,
        chat_reading_speed_dropdown_,
        voice_mode_dropdown_,
        voice_dropdown_,
        word_game_preset_dropdown_,
        camera_filter_dropdown_,
        screensaver_mode_dropdown_,
        screensaver_timeout_dropdown_,
        autobot_groq_key_textarea_,
        autobot_groq_model_dropdown_,
        autobot_chat_provider_dropdown_,
        autobot_chat_model_dropdown_,
        autobot_mode_dropdown_,
        autobot_source_dropdown_,
        autobot_latitude_textarea_,
        autobot_longitude_textarea_,
        autobot_pause_dropdown_,
        autobot_pixeljoy_dropdown_,
        autobot_pixeljoy_color_dropdown_,
        autobot_pixeljoy_font_dropdown_,
        autobot_pixeljoy_speed_dropdown_,
        autobot_pixeljoy_flip_dropdown_,
        autobot_pixeljoy_source_dropdown_,
    };
    for (auto* widget : widgets) {
        if (widget) {
            lv_obj_clear_state(widget, LV_STATE_FOCUSED);
        }
    }
    if (focus_widget) {
        lv_obj_add_state(focus_widget, LV_STATE_FOCUSED);
    }
    if (focus_row) {
        lv_obj_scroll_to_view_recursive(focus_row, LV_ANIM_OFF);
    }
}

void ButterScreen::set_focus(FocusField field) {
    if (field != FocusField::Falcon) {
        falcon_delete_armed_ = false;
    }
    focus_ = field;
    refresh_focus_display();
    refresh_status_display();
}

void ButterScreen::focus_previous() {
    static constexpr std::array<FocusField, 45> kOrder = {
        FocusField::ApiGroup,
        FocusField::Provider,
        FocusField::ApiKey,
        FocusField::Model,
        FocusField::ChatGroup,
        FocusField::ChatProvider,
        FocusField::ChatModel,
        FocusField::DeepSeekKey,
        FocusField::ChatPersonality,
        FocusField::ChatFont,
        FocusField::ChatTheme,
        FocusField::ChatReadingView,
        FocusField::ChatReadingScroll,
        FocusField::ChatReadingSpeed,
        FocusField::VoiceMode,
        FocusField::Voice,
        FocusField::Personality,
        FocusField::WordGameGroup,
        FocusField::WordGamePreset,
        FocusField::WordGamePlay,
        FocusField::CameraFilter,
        FocusField::Screensaver,
        FocusField::ScreensaverTimeout,
        FocusField::WebUiQr,
        FocusField::QrCodes,
        FocusField::Games,
        FocusField::Falcon,
        FocusField::AutoBotGroup,
        FocusField::AutoBotGroqKey,
        FocusField::AutoBotGroqSwitch,
        FocusField::AutoBotChatProvider,
        FocusField::AutoBotChatModel,
        FocusField::AutoBotMode,
        FocusField::AutoBotContentSource,
        FocusField::AutoBotNwsMix,
        FocusField::AutoBotLatitude,
        FocusField::AutoBotLongitude,
        FocusField::AutoBotPauseGroq,
        FocusField::AutoBotPixelJoy,
        FocusField::AutoBotPixelJoyAddress,
        FocusField::AutoBotPixelJoyColor,
        FocusField::AutoBotPixelJoyFont,
        FocusField::AutoBotPixelJoySpeed,
        FocusField::AutoBotPixelJoyFlip,
        FocusField::AutoBotPixelJoySource,
    };
    const auto current = std::find(kOrder.begin(), kOrder.end(), focus_);
    const auto start_index = current == kOrder.end()
                                 ? 0
                                 : static_cast<std::size_t>(std::distance(kOrder.begin(), current));
    for (std::size_t step = 1; step <= kOrder.size(); ++step) {
        const auto index = (start_index + kOrder.size() - step) % kOrder.size();
        if (field_visible(kOrder[index])) {
            set_focus(kOrder[index]);
            return;
        }
    }
}

void ButterScreen::focus_next() {
    static constexpr std::array<FocusField, 45> kOrder = {
        FocusField::ApiGroup,
        FocusField::Provider,
        FocusField::ApiKey,
        FocusField::Model,
        FocusField::ChatGroup,
        FocusField::ChatProvider,
        FocusField::ChatModel,
        FocusField::DeepSeekKey,
        FocusField::ChatPersonality,
        FocusField::ChatFont,
        FocusField::ChatTheme,
        FocusField::ChatReadingView,
        FocusField::ChatReadingScroll,
        FocusField::ChatReadingSpeed,
        FocusField::VoiceMode,
        FocusField::Voice,
        FocusField::Personality,
        FocusField::WordGameGroup,
        FocusField::WordGamePreset,
        FocusField::WordGamePlay,
        FocusField::CameraFilter,
        FocusField::Screensaver,
        FocusField::ScreensaverTimeout,
        FocusField::WebUiQr,
        FocusField::QrCodes,
        FocusField::Games,
        FocusField::Falcon,
        FocusField::AutoBotGroup,
        FocusField::AutoBotGroqKey,
        FocusField::AutoBotGroqSwitch,
        FocusField::AutoBotChatProvider,
        FocusField::AutoBotChatModel,
        FocusField::AutoBotMode,
        FocusField::AutoBotContentSource,
        FocusField::AutoBotNwsMix,
        FocusField::AutoBotLatitude,
        FocusField::AutoBotLongitude,
        FocusField::AutoBotPauseGroq,
        FocusField::AutoBotPixelJoy,
        FocusField::AutoBotPixelJoyAddress,
        FocusField::AutoBotPixelJoyColor,
        FocusField::AutoBotPixelJoyFont,
        FocusField::AutoBotPixelJoySpeed,
        FocusField::AutoBotPixelJoyFlip,
        FocusField::AutoBotPixelJoySource,
    };
    const auto current = std::find(kOrder.begin(), kOrder.end(), focus_);
    const auto start_index = current == kOrder.end()
                                 ? kOrder.size() - 1
                                 : static_cast<std::size_t>(std::distance(kOrder.begin(), current));
    for (std::size_t step = 1; step <= kOrder.size(); ++step) {
        const auto index = (start_index + step) % kOrder.size();
        if (field_visible(kOrder[index])) {
            set_focus(kOrder[index]);
            return;
        }
    }
}

void ButterScreen::select_previous_provider() {
    select_provider_by_index((selected_provider_index_ + 2U) % 3U);
}

void ButterScreen::select_next_provider() {
    select_provider_by_index((selected_provider_index_ + 1U) % 3U);
}

void ButterScreen::select_provider_by_index(std::size_t index) {
    if (index > 2) {
        return;
    }

    selected_provider_index_ = index;
    settings_.generation_provider = std::string(app::provider_to_string(selected_provider()));
    if (!chat_provider_explicit_) {
        selected_chat_provider_index_ = static_cast<std::size_t>(
            app::chat_provider_from_generation(selected_provider()));
        refresh_chat_provider_display();
        refresh_active_chat_model_display();
    }
    dirty_ = true;
    action_status_.clear();
    refresh_provider_display();
    refresh_active_api_key_display();
    refresh_active_model_display();
    refresh_active_chat_model_display();
    refresh_status_display();
}

void ButterScreen::select_previous_model() {
    const auto provider = selected_provider();
    if (provider == app::GenerationProvider::OpenAI) {
        selected_openai_model_index_ = (selected_openai_model_index_ + app::kOpenAIModelOptions.size() - 1U) %
                                       app::kOpenAIModelOptions.size();
        settings_.openai_model = std::string(selected_openai_model());
    }
    else if (provider == app::GenerationProvider::Meta) {
        selected_meta_model_index_ = (selected_meta_model_index_ + app::kMetaModelOptions.size() - 1U) %
                                     app::kMetaModelOptions.size();
        settings_.meta_model = std::string(selected_meta_model());
    }
    else {
        selected_gemini_model_index_ = (selected_gemini_model_index_ + app::kGeminiModelOptions.size() - 1U) %
                                       app::kGeminiModelOptions.size();
        settings_.gemini_model = std::string(selected_gemini_model());
    }
    dirty_ = true;
    action_status_.clear();
    refresh_active_model_display();
    refresh_status_display();
}

void ButterScreen::select_next_model() {
    const auto provider = selected_provider();
    if (provider == app::GenerationProvider::OpenAI) {
        selected_openai_model_index_ = (selected_openai_model_index_ + 1U) % app::kOpenAIModelOptions.size();
        settings_.openai_model = std::string(selected_openai_model());
    }
    else if (provider == app::GenerationProvider::Meta) {
        selected_meta_model_index_ = (selected_meta_model_index_ + 1U) % app::kMetaModelOptions.size();
        settings_.meta_model = std::string(selected_meta_model());
    }
    else {
        selected_gemini_model_index_ = (selected_gemini_model_index_ + 1U) % app::kGeminiModelOptions.size();
        settings_.gemini_model = std::string(selected_gemini_model());
    }
    dirty_ = true;
    action_status_.clear();
    refresh_active_model_display();
    refresh_status_display();
}

void ButterScreen::select_model_by_index(std::size_t index) {
    const auto provider = selected_provider();
    if (provider == app::GenerationProvider::OpenAI) {
        if (index >= app::kOpenAIModelOptions.size()) {
            return;
        }
        selected_openai_model_index_ = index;
        settings_.openai_model = std::string(selected_openai_model());
    }
    else if (provider == app::GenerationProvider::Meta) {
        if (index >= app::kMetaModelOptions.size()) {
            return;
        }
        selected_meta_model_index_ = index;
        settings_.meta_model = std::string(selected_meta_model());
    }
    else {
        if (index >= app::kGeminiModelOptions.size()) {
            return;
        }
        selected_gemini_model_index_ = index;
        settings_.gemini_model = std::string(selected_gemini_model());
    }
    dirty_ = true;
    action_status_.clear();
    refresh_active_model_display();
    refresh_status_display();
}

void ButterScreen::select_previous_chat_provider() {
    selected_chat_provider_index_ = (selected_chat_provider_index_ + 3U) % 4U;
    chat_provider_explicit_ = true;
    settings_.chat_provider = std::string(app::chat_provider_to_string(selected_chat_provider()));
    dirty_ = true;
    action_status_.clear();
    refresh_chat_provider_display();
    refresh_active_chat_model_display();
    refresh_status_display();
}

void ButterScreen::select_next_chat_provider() {
    selected_chat_provider_index_ = (selected_chat_provider_index_ + 1U) % 4U;
    chat_provider_explicit_ = true;
    settings_.chat_provider = std::string(app::chat_provider_to_string(selected_chat_provider()));
    dirty_ = true;
    action_status_.clear();
    refresh_chat_provider_display();
    refresh_active_chat_model_display();
    refresh_status_display();
}

void ButterScreen::select_chat_provider_by_index(std::size_t index) {
    if (index >= 4) {
        return;
    }
    selected_chat_provider_index_ = index;
    chat_provider_explicit_ = true;
    settings_.chat_provider = std::string(app::chat_provider_to_string(selected_chat_provider()));
    dirty_ = true;
    action_status_.clear();
    refresh_chat_provider_display();
    refresh_active_chat_model_display();
    refresh_status_display();
}

void ButterScreen::select_previous_chat_model() {
    const auto provider = selected_chat_provider();
    if (provider == app::ChatProvider::OpenAI) {
        selected_openai_chat_model_index_ = (selected_openai_chat_model_index_ + app::kOpenAIChatModelOptions.size() - 1U) %
                                            app::kOpenAIChatModelOptions.size();
        settings_.openai_chat_model = std::string(selected_openai_chat_model());
    }
    else if (provider == app::ChatProvider::Meta) {
        selected_meta_chat_model_index_ = (selected_meta_chat_model_index_ + app::kMetaChatModelOptions.size() - 1U) %
                                          app::kMetaChatModelOptions.size();
        settings_.meta_chat_model = std::string(selected_meta_chat_model());
    }
    else if (provider == app::ChatProvider::DeepSeek) {
        selected_deepseek_chat_model_index_ = (selected_deepseek_chat_model_index_ + app::kDeepSeekChatModelOptions.size() - 1U) %
                                              app::kDeepSeekChatModelOptions.size();
        settings_.deepseek_chat_model = std::string(selected_deepseek_chat_model());
    }
    else {
        selected_gemini_chat_model_index_ = (selected_gemini_chat_model_index_ + app::kGeminiChatModelOptions.size() - 1U) %
                                            app::kGeminiChatModelOptions.size();
        settings_.gemini_chat_model = std::string(selected_gemini_chat_model());
    }
    dirty_ = true;
    action_status_.clear();
    refresh_active_chat_model_display();
    refresh_status_display();
}

void ButterScreen::select_next_chat_model() {
    const auto provider = selected_chat_provider();
    if (provider == app::ChatProvider::OpenAI) {
        selected_openai_chat_model_index_ = (selected_openai_chat_model_index_ + 1U) % app::kOpenAIChatModelOptions.size();
        settings_.openai_chat_model = std::string(selected_openai_chat_model());
    }
    else if (provider == app::ChatProvider::Meta) {
        selected_meta_chat_model_index_ = (selected_meta_chat_model_index_ + 1U) % app::kMetaChatModelOptions.size();
        settings_.meta_chat_model = std::string(selected_meta_chat_model());
    }
    else if (provider == app::ChatProvider::DeepSeek) {
        selected_deepseek_chat_model_index_ = (selected_deepseek_chat_model_index_ + 1U) % app::kDeepSeekChatModelOptions.size();
        settings_.deepseek_chat_model = std::string(selected_deepseek_chat_model());
    }
    else {
        selected_gemini_chat_model_index_ = (selected_gemini_chat_model_index_ + 1U) % app::kGeminiChatModelOptions.size();
        settings_.gemini_chat_model = std::string(selected_gemini_chat_model());
    }
    dirty_ = true;
    action_status_.clear();
    refresh_active_chat_model_display();
    refresh_status_display();
}

void ButterScreen::select_chat_model_by_index(std::size_t index) {
    const auto provider = selected_chat_provider();
    if (provider == app::ChatProvider::OpenAI) {
        if (index >= app::kOpenAIChatModelOptions.size()) {
            return;
        }
        selected_openai_chat_model_index_ = index;
        settings_.openai_chat_model = std::string(selected_openai_chat_model());
    }
    else if (provider == app::ChatProvider::Meta) {
        if (index >= app::kMetaChatModelOptions.size()) {
            return;
        }
        selected_meta_chat_model_index_ = index;
        settings_.meta_chat_model = std::string(selected_meta_chat_model());
    }
    else if (provider == app::ChatProvider::DeepSeek) {
        if (index >= app::kDeepSeekChatModelOptions.size()) {
            return;
        }
        selected_deepseek_chat_model_index_ = index;
        settings_.deepseek_chat_model = std::string(selected_deepseek_chat_model());
    }
    else {
        if (index >= app::kGeminiChatModelOptions.size()) {
            return;
        }
        selected_gemini_chat_model_index_ = index;
        settings_.gemini_chat_model = std::string(selected_gemini_chat_model());
    }
    dirty_ = true;
    action_status_.clear();
    refresh_active_chat_model_display();
    refresh_status_display();
}

void ButterScreen::select_previous_chat_personality() {
    if (chat_personality_ids_.empty()) {
        return;
    }
    const std::size_t total = chat_personality_ids_.size();
    selected_chat_personality_index_ = (selected_chat_personality_index_ + total - 1U) % total;
    selected_chat_personality_id_ = chat_personality_ids_[selected_chat_personality_index_];
    dirty_ = true;
    action_status_.clear();
    refresh_chat_personality_display();
    refresh_status_display();
}

void ButterScreen::select_next_chat_personality() {
    if (chat_personality_ids_.empty()) {
        return;
    }
    selected_chat_personality_index_ = (selected_chat_personality_index_ + 1U) % chat_personality_ids_.size();
    selected_chat_personality_id_ = chat_personality_ids_[selected_chat_personality_index_];
    dirty_ = true;
    action_status_.clear();
    refresh_chat_personality_display();
    refresh_status_display();
}

void ButterScreen::select_chat_personality_by_index(std::size_t index) {
    if (index >= chat_personality_ids_.size()) {
        return;
    }
    selected_chat_personality_index_ = index;
    selected_chat_personality_id_ = chat_personality_ids_[index];
    dirty_ = true;
    action_status_.clear();
    refresh_chat_personality_display();
    refresh_status_display();
}

void ButterScreen::select_previous_chat_font_size() {
    const std::size_t total = app::Settings::kChatFontSizeCount;
    select_chat_font_size_by_index((selected_chat_font_size_index_ + total - 1U) % total);
}

void ButterScreen::select_next_chat_font_size() {
    const std::size_t total = app::Settings::kChatFontSizeCount;
    select_chat_font_size_by_index((selected_chat_font_size_index_ + 1U) % total);
}

void ButterScreen::select_chat_font_size_by_index(std::size_t index) {
    if (index >= app::Settings::kChatFontSizeCount) {
        return;
    }
    selected_chat_font_size_index_ = index;
    settings_.chat_font_size = std::string(app::Settings::chat_font_size_id(index));
    view_model().set_chat_font_size(static_cast<int>(index));
    dirty_ = true;
    action_status_.clear();
    refresh_chat_font_display();
    refresh_status_display();
}

void ButterScreen::select_previous_chat_theme() {
    const std::size_t total = app::Settings::kChatColorThemeCount;
    select_chat_theme_by_index((selected_chat_theme_index_ + total - 1U) % total);
}

void ButterScreen::select_next_chat_theme() {
    const std::size_t total = app::Settings::kChatColorThemeCount;
    select_chat_theme_by_index((selected_chat_theme_index_ + 1U) % total);
}

void ButterScreen::select_chat_theme_by_index(std::size_t index) {
    if (index >= app::Settings::kChatColorThemeCount) {
        return;
    }
    selected_chat_theme_index_ = index;
    settings_.chat_color_theme = std::string(app::Settings::chat_color_theme_id(index));
    view_model().set_chat_color_theme(static_cast<int>(index));
    dirty_ = true;
    action_status_.clear();
    refresh_chat_theme_display();
    refresh_status_display();
}

void ButterScreen::select_previous_chat_reading_view() {
    select_chat_reading_view_by_index((selected_chat_reading_view_index_ + 1U) % 2U);
}

void ButterScreen::select_next_chat_reading_view() {
    select_chat_reading_view_by_index((selected_chat_reading_view_index_ + 1U) % 2U);
}

void ButterScreen::select_chat_reading_view_by_index(std::size_t index) {
    selected_chat_reading_view_index_ = index >= 1U ? 1U : 0U;
    settings_.chat_reading_view = selected_chat_reading_view_index_ != 0;
    dirty_ = true;
    action_status_.clear();
    refresh_chat_reading_view_display();
    refresh_status_display();
}

void ButterScreen::select_previous_chat_reading_scroll() {
    const std::size_t total = app::Settings::kChatReadingScrollModeCount;
    select_chat_reading_scroll_by_index(
        (selected_chat_reading_scroll_index_ + total - 1U) % total);
}

void ButterScreen::select_next_chat_reading_scroll() {
    const std::size_t total = app::Settings::kChatReadingScrollModeCount;
    select_chat_reading_scroll_by_index(
        (selected_chat_reading_scroll_index_ + 1U) % total);
}

void ButterScreen::select_chat_reading_scroll_by_index(std::size_t index) {
    if (index >= app::Settings::kChatReadingScrollModeCount) {
        return;
    }
    selected_chat_reading_scroll_index_ = index;
    settings_.chat_reading_scroll_mode =
        std::string(app::Settings::chat_reading_scroll_mode_id(index));
    dirty_ = true;
    action_status_.clear();
    refresh_chat_reading_scroll_display();
    refresh_status_display();
}

void ButterScreen::select_previous_chat_reading_speed() {
    const std::size_t total = app::Settings::kChatReadingScrollSpeedCount;
    select_chat_reading_speed_by_index(
        (selected_chat_reading_speed_index_ + total - 1U) % total);
}

void ButterScreen::select_next_chat_reading_speed() {
    const std::size_t total = app::Settings::kChatReadingScrollSpeedCount;
    select_chat_reading_speed_by_index(
        (selected_chat_reading_speed_index_ + 1U) % total);
}

void ButterScreen::select_chat_reading_speed_by_index(std::size_t index) {
    if (index >= app::Settings::kChatReadingScrollSpeedCount) {
        return;
    }
    selected_chat_reading_speed_index_ = index;
    settings_.chat_reading_scroll_speed =
        std::string(app::Settings::chat_reading_scroll_speed_id(index));
    dirty_ = true;
    action_status_.clear();
    refresh_chat_reading_speed_display();
    refresh_status_display();
}

void ButterScreen::select_previous_voice() {
    constexpr std::size_t total = app::kVoiceOptions.size() + 1;
    selected_voice_index_ = (selected_voice_index_ + total - 1U) % total;
    settings_.voice_name = std::string(selected_voice_name());
    dirty_ = true;
    action_status_.clear();
    refresh_voice_display();
    refresh_status_display();
}

void ButterScreen::select_next_voice() {
    constexpr std::size_t total = app::kVoiceOptions.size() + 1;
    selected_voice_index_ = (selected_voice_index_ + 1U) % total;
    settings_.voice_name = std::string(selected_voice_name());
    dirty_ = true;
    action_status_.clear();
    refresh_voice_display();
    refresh_status_display();
}

void ButterScreen::select_voice_by_index(std::size_t index) {
    constexpr std::size_t total = app::kVoiceOptions.size() + 1;
    if (index >= total) {
        return;
    }
    selected_voice_index_ = index;
    settings_.voice_name = std::string(selected_voice_name());
    dirty_ = true;
    action_status_.clear();
    refresh_voice_display();
    refresh_status_display();
}

std::size_t ButterScreen::word_game_preset_index_for(std::string_view preset_id) {
    const auto& presets = app::word_game_presets();
    for (std::size_t index = 0; index < presets.size(); ++index) {
        if (preset_id == presets[index].id) {
            return index;
        }
    }
    return 0;
}

void ButterScreen::select_previous_word_game_preset() {
    const auto total = app::word_game_presets().size();
    if (total == 0) {
        return;
    }
    select_word_game_preset_by_index((selected_word_game_index_ + total - 1) % total);
}

void ButterScreen::select_next_word_game_preset() {
    const auto total = app::word_game_presets().size();
    if (total == 0) {
        return;
    }
    select_word_game_preset_by_index((selected_word_game_index_ + 1) % total);
}

void ButterScreen::select_word_game_preset_by_index(std::size_t index) {
    const auto& presets = app::word_game_presets();
    if (index >= presets.size()) {
        return;
    }
    selected_word_game_index_ = index;
    settings_.word_game_preset = presets[index].id;
    dirty_ = true;
    action_status_.clear();
    refresh_word_game_group_display();
    refresh_word_game_preset_display();
    refresh_status_display();
}

void ButterScreen::select_previous_personality() {
    const auto& presets = app::prompt_presets();
    const std::size_t total = presets.size() + 1;
    if (total == 0) {
        return;
    }
    if (selected_personality_index_ == 0) {
        selected_personality_index_ = total - 1;
    }
    else {
        --selected_personality_index_;
    }
    settings_.default_personality = std::string(selected_personality_id());
    dirty_ = true;
    action_status_.clear();
    refresh_personality_display();
    refresh_status_display();
}

void ButterScreen::select_next_personality() {
    const auto& presets = app::prompt_presets();
    const std::size_t total = presets.size() + 1;
    if (total == 0) {
        return;
    }
    selected_personality_index_ = (selected_personality_index_ + 1) % total;
    settings_.default_personality = std::string(selected_personality_id());
    dirty_ = true;
    action_status_.clear();
    refresh_personality_display();
    refresh_status_display();
}

void ButterScreen::select_personality_by_index(std::size_t index) {
    const auto& presets = app::prompt_presets();
    const std::size_t total = presets.size() + 1;
    if (index >= total) {
        return;
    }

    selected_personality_index_ = index;
    settings_.default_personality = std::string(selected_personality_id());
    dirty_ = true;
    action_status_.clear();
    refresh_personality_display();
    refresh_status_display();
}

void ButterScreen::select_previous_camera_filter() {
    selected_camera_filter_index_ =
        (selected_camera_filter_index_ + app::kImageFilterCount - 1) % app::kImageFilterCount;
    settings_.camera_filter = std::string(app::image_filter_id(
        app::image_filter_from_index(selected_camera_filter_index_)));
    dirty_ = true;
    action_status_.clear();
    refresh_camera_filter_display();
    refresh_status_display();
}

void ButterScreen::select_next_camera_filter() {
    selected_camera_filter_index_ = (selected_camera_filter_index_ + 1) % app::kImageFilterCount;
    settings_.camera_filter = std::string(app::image_filter_id(
        app::image_filter_from_index(selected_camera_filter_index_)));
    dirty_ = true;
    action_status_.clear();
    refresh_camera_filter_display();
    refresh_status_display();
}

void ButterScreen::select_camera_filter_by_index(std::size_t index) {
    if (index >= app::kImageFilterCount) {
        return;
    }
    selected_camera_filter_index_ = index;
    settings_.camera_filter = std::string(app::image_filter_id(
        app::image_filter_from_index(selected_camera_filter_index_)));
    dirty_ = true;
    action_status_.clear();
    refresh_camera_filter_display();
    refresh_status_display();
}

void ButterScreen::select_previous_screensaver_mode() {
    const std::size_t total = kScreensaverModeIds.size();
    selected_screensaver_mode_index_ = (selected_screensaver_mode_index_ + total - 1) % total;
    settings_.screensaver_mode = std::string(selected_screensaver_mode_id());
    dirty_ = true;
    action_status_.clear();
    refresh_screensaver_mode_display();
    refresh_status_display();
}

void ButterScreen::select_next_screensaver_mode() {
    selected_screensaver_mode_index_ = (selected_screensaver_mode_index_ + 1) % kScreensaverModeIds.size();
    settings_.screensaver_mode = std::string(selected_screensaver_mode_id());
    dirty_ = true;
    action_status_.clear();
    refresh_screensaver_mode_display();
    refresh_status_display();
}

void ButterScreen::select_screensaver_mode_by_index(std::size_t index) {
    if (index >= kScreensaverModeIds.size()) {
        return;
    }
    selected_screensaver_mode_index_ = index;
    settings_.screensaver_mode = std::string(selected_screensaver_mode_id());
    dirty_ = true;
    action_status_.clear();
    refresh_screensaver_mode_display();
    refresh_status_display();
}

void ButterScreen::select_previous_screensaver_timeout() {
    const std::size_t total = kScreensaverTimeoutOptions.size();
    selected_screensaver_timeout_index_ = (selected_screensaver_timeout_index_ + total - 1) % total;
    settings_.screensaver_idle_seconds = selected_screensaver_idle_seconds();
    dirty_ = true;
    action_status_.clear();
    refresh_screensaver_timeout_display();
    refresh_status_display();
}

void ButterScreen::select_next_screensaver_timeout() {
    selected_screensaver_timeout_index_ = (selected_screensaver_timeout_index_ + 1) % kScreensaverTimeoutOptions.size();
    settings_.screensaver_idle_seconds = selected_screensaver_idle_seconds();
    dirty_ = true;
    action_status_.clear();
    refresh_screensaver_timeout_display();
    refresh_status_display();
}

void ButterScreen::select_screensaver_timeout_by_index(std::size_t index) {
    if (index >= kScreensaverTimeoutOptions.size()) {
        return;
    }
    selected_screensaver_timeout_index_ = index;
    settings_.screensaver_idle_seconds = selected_screensaver_idle_seconds();
    dirty_ = true;
    action_status_.clear();
    refresh_screensaver_timeout_display();
    refresh_status_display();
}

std::size_t ButterScreen::autobot_chat_provider_index_for(std::string_view provider) {
    const auto normalized = lowercase_copy(provider);
    for (std::size_t index = 0; index < app::kAutoBotChatProviderIds.size(); ++index) {
        if (app::kAutoBotChatProviderIds[index] == normalized) {
            return index;
        }
    }
    return 0;
}

std::size_t ButterScreen::autobot_chat_model_count(std::string_view provider) {
    if (provider == "groq") {
        return app::kAutoBotGroqModelCount;
    }
    if (provider == "gemini") {
        return app::kGeminiChatModelOptions.size();
    }
    if (provider == "openai") {
        return app::kOpenAIChatModelOptions.size();
    }
    if (provider == "meta") {
        return app::kMetaChatModelOptions.size();
    }
    return app::kDeepSeekChatModelOptions.size();
}

std::string_view ButterScreen::autobot_chat_model_id_at(std::string_view provider,
                                                        std::size_t index) {
    if (provider == "groq") {
        return index < app::kAutoBotGroqModels.size()
                   ? app::kAutoBotGroqModels[index].id
                   : std::string_view{};
    }
    if (provider == "gemini") {
        return index < app::kGeminiChatModelOptions.size()
                   ? app::kGeminiChatModelOptions[index].id
                   : std::string_view{};
    }
    if (provider == "openai") {
        return index < app::kOpenAIChatModelOptions.size()
                   ? app::kOpenAIChatModelOptions[index].id
                   : std::string_view{};
    }
    if (provider == "meta") {
        return index < app::kMetaChatModelOptions.size()
                   ? app::kMetaChatModelOptions[index].id
                   : std::string_view{};
    }
    return index < app::kDeepSeekChatModelOptions.size()
               ? app::kDeepSeekChatModelOptions[index].id
               : std::string_view{};
}

std::string_view ButterScreen::autobot_chat_model_label_at(std::string_view provider,
                                                           std::size_t index) {
    if (provider == "groq") {
        return index < app::kAutoBotGroqModels.size()
                   ? app::kAutoBotGroqModels[index].label
                   : std::string_view{};
    }
    if (provider == "gemini") {
        return index < app::kGeminiChatModelOptions.size()
                   ? app::kGeminiChatModelOptions[index].label
                   : std::string_view{};
    }
    if (provider == "openai") {
        return index < app::kOpenAIChatModelOptions.size()
                   ? app::kOpenAIChatModelOptions[index].label
                   : std::string_view{};
    }
    if (provider == "meta") {
        return index < app::kMetaChatModelOptions.size()
                   ? app::kMetaChatModelOptions[index].label
                   : std::string_view{};
    }
    return index < app::kDeepSeekChatModelOptions.size()
               ? app::kDeepSeekChatModelOptions[index].label
               : std::string_view{};
}

std::size_t ButterScreen::autobot_chat_model_index_for(std::string_view provider,
                                                       std::string_view model) {
    const auto provider_id = lowercase_copy(provider);
    const auto count = autobot_chat_model_count(provider_id);
    for (std::size_t index = 0; index < count; ++index) {
        if (autobot_chat_model_id_at(provider_id, index) == model) {
            return index;
        }
    }
    return 0;
}

std::size_t ButterScreen::autobot_mode_index_for(std::string_view mode) {
    const auto normalized = lowercase_copy(mode);
    for (std::size_t index = 0; index < app::kAutoBotModeIds.size(); ++index) {
        if (app::kAutoBotModeIds[index] == normalized) {
            return index;
        }
    }
    return 0;
}

std::size_t ButterScreen::autobot_content_source_index_for(std::string_view source) {
    const auto normalized = lowercase_copy(source);
    for (std::size_t index = 0; index < app::kAutoBotContentSourceIds.size(); ++index) {
        if (app::kAutoBotContentSourceIds[index] == normalized) {
            return index;
        }
    }
    return 0;
}

std::string_view ButterScreen::selected_autobot_chat_provider() const {
    const auto index = std::min(selected_autobot_chat_provider_index_,
                                app::kAutoBotChatProviderIds.size() - 1);
    return app::kAutoBotChatProviderIds[index];
}

std::string_view ButterScreen::selected_autobot_chat_model() const {
    const auto provider = selected_autobot_chat_provider();
    const auto count = autobot_chat_model_count(provider);
    const auto index = std::min(selected_autobot_chat_model_index_, count - 1);
    return autobot_chat_model_id_at(provider, index);
}

std::string_view ButterScreen::selected_autobot_mode() const {
    const auto index = std::min(selected_autobot_mode_index_,
                                app::kAutoBotModeIds.size() - 1);
    return app::kAutoBotModeIds[index];
}

std::string_view ButterScreen::selected_autobot_content_source() const {
    const auto index = std::min(selected_autobot_source_index_,
                                app::kAutoBotContentSourceIds.size() - 1);
    return app::kAutoBotContentSourceIds[index];
}

void ButterScreen::select_previous_autobot_chat_provider() {
    const auto total = app::kAutoBotChatProviderIds.size();
    select_autobot_chat_provider_by_index(
        (selected_autobot_chat_provider_index_ + total - 1) % total);
}

void ButterScreen::select_next_autobot_chat_provider() {
    const auto total = app::kAutoBotChatProviderIds.size();
    select_autobot_chat_provider_by_index(
        (selected_autobot_chat_provider_index_ + 1) % total);
}

void ButterScreen::select_autobot_chat_provider_by_index(std::size_t index) {
    if (index >= app::kAutoBotChatProviderIds.size()) {
        return;
    }
    selected_autobot_chat_provider_index_ = index;
    selected_autobot_chat_model_index_ =
        selected_autobot_chat_provider() == "groq" ? selected_autobot_groq_model_index_ : 0;
    dirty_ = true;
    action_status_.clear();
    refresh_autobot_display();
    refresh_status_display();
}

void ButterScreen::select_previous_autobot_groq_model() {
    const auto total = app::kAutoBotGroqModelCount;
    select_autobot_groq_model_by_index(
        (selected_autobot_groq_model_index_ + total - 1U) % total);
}

void ButterScreen::select_next_autobot_groq_model() {
    const auto total = app::kAutoBotGroqModelCount;
    select_autobot_groq_model_by_index(
        (selected_autobot_groq_model_index_ + 1U) % total);
}

void ButterScreen::select_autobot_groq_model_by_index(std::size_t index) {
    if (index >= app::kAutoBotGroqModelCount) {
        return;
    }
    selected_autobot_groq_model_index_ = index;
    if (selected_autobot_chat_provider() == "groq") {
        selected_autobot_chat_model_index_ = index;
    }
    dirty_ = true;
    action_status_.clear();
    refresh_autobot_display();
    refresh_status_display();
}

void ButterScreen::adjust_autobot_groq_soft_limit(int delta) {
    const long next = static_cast<long>(autobot_groq_soft_limit_) + delta;
    const auto clamped = static_cast<std::uint32_t>(std::clamp<long>(
        next,
        static_cast<long>(app::kAutoBotMinGroqSoftLimit),
        static_cast<long>(app::kAutoBotMaxGroqSoftLimit)));
    if (clamped == autobot_groq_soft_limit_) {
        return;
    }
    autobot_groq_soft_limit_ = clamped;
    dirty_ = true;
    action_status_.clear();
    refresh_autobot_groq_switch_display();
    refresh_status_display();
}

void ButterScreen::select_previous_autobot_chat_model() {
    const auto provider = selected_autobot_chat_provider();
    const auto count = autobot_chat_model_count(provider);
    select_autobot_chat_model_by_index(
        (selected_autobot_chat_model_index_ + count - 1) % count);
}

void ButterScreen::select_next_autobot_chat_model() {
    const auto provider = selected_autobot_chat_provider();
    const auto count = autobot_chat_model_count(provider);
    select_autobot_chat_model_by_index(
        (selected_autobot_chat_model_index_ + 1) % count);
}

void ButterScreen::select_autobot_chat_model_by_index(std::size_t index) {
    const auto provider = selected_autobot_chat_provider();
    if (index >= autobot_chat_model_count(provider)) {
        return;
    }
    selected_autobot_chat_model_index_ = index;
    if (provider == "groq") {
        selected_autobot_groq_model_index_ = index;
    }
    dirty_ = true;
    action_status_.clear();
    refresh_autobot_display();
    refresh_status_display();
}

void ButterScreen::select_previous_autobot_mode() {
    const auto total = app::kAutoBotModeIds.size();
    select_autobot_mode_by_index((selected_autobot_mode_index_ + total - 1) % total);
}

void ButterScreen::select_next_autobot_mode() {
    const auto total = app::kAutoBotModeIds.size();
    select_autobot_mode_by_index((selected_autobot_mode_index_ + 1) % total);
}

void ButterScreen::select_autobot_mode_by_index(std::size_t index) {
    if (index >= app::kAutoBotModeIds.size()) {
        return;
    }
    selected_autobot_mode_index_ = index;
    dirty_ = true;
    action_status_.clear();
    refresh_autobot_display();
    refresh_status_display();
}

void ButterScreen::select_previous_autobot_source() {
    const auto total = app::kAutoBotContentSourceIds.size();
    select_autobot_source_by_index((selected_autobot_source_index_ + total - 1) % total);
}

void ButterScreen::select_next_autobot_source() {
    const auto total = app::kAutoBotContentSourceIds.size();
    select_autobot_source_by_index((selected_autobot_source_index_ + 1) % total);
}

void ButterScreen::select_autobot_source_by_index(std::size_t index) {
    if (index >= app::kAutoBotContentSourceIds.size()) {
        return;
    }
    selected_autobot_source_index_ = index;
    dirty_ = true;
    action_status_.clear();
    refresh_autobot_display();
    refresh_status_display();
}

void ButterScreen::select_previous_autobot_pixeljoy() {
    select_autobot_pixeljoy_by_index((selected_autobot_pixeljoy_index_ + 1U) % 2U);
}

void ButterScreen::select_next_autobot_pixeljoy() {
    select_autobot_pixeljoy_by_index((selected_autobot_pixeljoy_index_ + 1U) % 2U);
}

void ButterScreen::select_autobot_pixeljoy_by_index(std::size_t index) {
    selected_autobot_pixeljoy_index_ = index >= 1U ? 1U : 0U;
    dirty_ = true;
    action_status_.clear();
    refresh_autobot_display();
    refresh_status_display();
}

void ButterScreen::select_previous_autobot_pixeljoy_color() {
    const auto total = app::kAutoBotPixelJoyColors.size();
    select_autobot_pixeljoy_color_by_index(
        (selected_autobot_pixeljoy_color_index_ + total - 1) % total);
}

void ButterScreen::select_next_autobot_pixeljoy_color() {
    const auto total = app::kAutoBotPixelJoyColors.size();
    select_autobot_pixeljoy_color_by_index(
        (selected_autobot_pixeljoy_color_index_ + 1) % total);
}

void ButterScreen::select_autobot_pixeljoy_color_by_index(std::size_t index) {
    if (index >= app::kAutoBotPixelJoyColors.size()) {
        return;
    }
    selected_autobot_pixeljoy_color_index_ = index;
    autobot_pixeljoy_color_buffer_ = std::string(app::kAutoBotPixelJoyColors[index].id);
    dirty_ = true;
    action_status_.clear();
    refresh_autobot_pixeljoy_color_display();
    refresh_status_display();
}

void ButterScreen::select_previous_autobot_pixeljoy_font() {
    const auto total = app::kAutoBotPixelJoyFontIds.size();
    select_autobot_pixeljoy_font_by_index(
        (selected_autobot_pixeljoy_font_index_ + total - 1) % total);
}

void ButterScreen::select_next_autobot_pixeljoy_font() {
    const auto total = app::kAutoBotPixelJoyFontIds.size();
    select_autobot_pixeljoy_font_by_index(
        (selected_autobot_pixeljoy_font_index_ + 1) % total);
}

void ButterScreen::select_autobot_pixeljoy_font_by_index(std::size_t index) {
    if (index >= app::kAutoBotPixelJoyFontIds.size()) {
        return;
    }
    selected_autobot_pixeljoy_font_index_ = index;
    settings_.pixeljoy_font_size = std::string(app::kAutoBotPixelJoyFontIds[index]);
    dirty_ = true;
    action_status_.clear();
    refresh_autobot_pixeljoy_font_display();
    refresh_status_display();
}

void ButterScreen::select_previous_autobot_pixeljoy_speed() {
    const auto total = app::kAutoBotPixelJoySpeedIds.size();
    select_autobot_pixeljoy_speed_by_index(
        (selected_autobot_pixeljoy_speed_index_ + total - 1) % total);
}

void ButterScreen::select_next_autobot_pixeljoy_speed() {
    const auto total = app::kAutoBotPixelJoySpeedIds.size();
    select_autobot_pixeljoy_speed_by_index(
        (selected_autobot_pixeljoy_speed_index_ + 1) % total);
}

void ButterScreen::select_autobot_pixeljoy_speed_by_index(std::size_t index) {
    if (index >= app::kAutoBotPixelJoySpeedIds.size()) {
        return;
    }
    selected_autobot_pixeljoy_speed_index_ = index;
    settings_.pixeljoy_speed = std::string(app::kAutoBotPixelJoySpeedIds[index]);
    dirty_ = true;
    action_status_.clear();
    refresh_autobot_pixeljoy_speed_display();
    refresh_status_display();
}

void ButterScreen::select_previous_autobot_pixeljoy_source() {
    const auto total = app::kAutoBotPixelJoySourceIds.size();
    select_autobot_pixeljoy_source_by_index(
        (selected_autobot_pixeljoy_source_index_ + total - 1) % total);
}

void ButterScreen::select_next_autobot_pixeljoy_source() {
    const auto total = app::kAutoBotPixelJoySourceIds.size();
    select_autobot_pixeljoy_source_by_index(
        (selected_autobot_pixeljoy_source_index_ + 1) % total);
}

void ButterScreen::select_autobot_pixeljoy_source_by_index(std::size_t index) {
    if (index >= app::kAutoBotPixelJoySourceIds.size()) {
        return;
    }
    selected_autobot_pixeljoy_source_index_ = index;
    settings_.pixeljoy_source = std::string(app::kAutoBotPixelJoySourceIds[index]);
    dirty_ = true;
    action_status_.clear();
    refresh_autobot_pixeljoy_source_display();
    refresh_status_display();
}

void ButterScreen::adjust_autobot_requests(int delta) {
    const long next = static_cast<long>(autobot_requests_per_day_) + delta;
    const auto clamped = static_cast<std::uint32_t>(std::clamp<long>(
        next, 1, static_cast<long>(app::kAutoBotMaxRequestsPerDay)));
    if (clamped == autobot_requests_per_day_) {
        return;
    }
    autobot_requests_per_day_ = clamped;
    if (autobot_nws_mix_per_day_ > autobot_requests_per_day_) {
        autobot_nws_mix_per_day_ = autobot_requests_per_day_;
    }
    dirty_ = true;
    action_status_.clear();
    refresh_autobot_display();
    refresh_status_display();
}

void ButterScreen::adjust_autobot_nws_mix(int delta) {
    const long next = static_cast<long>(autobot_nws_mix_per_day_) + delta;
    const auto clamped = static_cast<std::uint32_t>(std::clamp<long>(
        next, 0, static_cast<long>(app::kAutoBotMaxNwsMixPerDay)));
    if (clamped == autobot_nws_mix_per_day_) {
        return;
    }
    autobot_nws_mix_per_day_ = clamped;
    dirty_ = true;
    action_status_.clear();
    refresh_autobot_display();
    refresh_status_display();
}

std::string_view ButterScreen::selected_screensaver_mode_id() const {
    if (selected_screensaver_mode_index_ >= kScreensaverModeIds.size()) {
        return kScreensaverModeIds[0];
    }
    return kScreensaverModeIds[selected_screensaver_mode_index_];
}

std::uint32_t ButterScreen::selected_screensaver_idle_seconds() const {
    if (selected_screensaver_timeout_index_ >= kScreensaverTimeoutOptions.size()) {
        return 60;
    }
    return kScreensaverTimeoutOptions[selected_screensaver_timeout_index_].seconds;
}

std::size_t ButterScreen::screensaver_mode_index_for(std::string_view mode) {
    const auto normalized = normalize_screensaver_mode_id(mode);
    for (std::size_t index = 0; index < kScreensaverModeIds.size(); ++index) {
        if (kScreensaverModeIds[index] == normalized) {
            return index;
        }
    }
    return 0;
}

std::size_t ButterScreen::screensaver_timeout_index_for(std::uint32_t seconds) {
    for (std::size_t index = 0; index < kScreensaverTimeoutOptions.size(); ++index) {
        if (kScreensaverTimeoutOptions[index].seconds == seconds) {
            return index;
        }
    }
    for (std::size_t index = 0; index < kScreensaverTimeoutOptions.size(); ++index) {
        if (kScreensaverTimeoutOptions[index].seconds == 60) {
            return index;
        }
    }
    return 0;
}

void ButterScreen::open_qr_overlay() {
    if (!qr_overlay_ || !lv_obj_is_valid(qr_overlay_)) {
        return;
    }
    const auto url = platform::webui::access_url();
    if (qr_webui_qr_) {
        (void) lv_qrcode_update(qr_webui_qr_, url.c_str(), static_cast<uint32_t>(url.size()));
    }
    if (qr_webui_hint_) {
        const auto hint = std::string("WebUI: ") + platform::webui::access_host() + "  •  " +
                          platform::webui::password_hint(paths_.settings_file());
        lv_label_set_text(qr_webui_hint_, hint.c_str());
    }
    refresh_group_display();
    lv_obj_move_foreground(qr_overlay_);
    lv_obj_remove_flag(qr_overlay_, LV_OBJ_FLAG_HIDDEN);
}

void ButterScreen::close_qr_overlay() {
    if (qr_overlay_ && lv_obj_is_valid(qr_overlay_)) {
        lv_obj_add_flag(qr_overlay_, LV_OBJ_FLAG_HIDDEN);
    }
}

bool ButterScreen::qr_overlay_visible() const {
    return qr_overlay_ && lv_obj_is_valid(qr_overlay_) &&
           !lv_obj_has_flag(qr_overlay_, LV_OBJ_FLAG_HIDDEN);
}

bool ButterScreen::save_settings() {
    const std::string old_pixeljoy_color = settings_.pixeljoy_color;
    const std::string old_pixeljoy_font_size = settings_.pixeljoy_font_size;
    const std::string old_pixeljoy_speed = settings_.pixeljoy_speed;
    const std::string old_pixeljoy_source = settings_.pixeljoy_source;
    const bool old_pixeljoy_enabled = settings_.pixeljoy_enabled;
    const bool old_pixeljoy_flip = settings_.pixeljoy_flip;
    std::string normalized_latitude;
    std::string normalized_longitude;
    if (!app::parseAutoBotCoordinate(autobot_latitude_buffer_, -90.0f, 90.0f,
                                     normalized_latitude)) {
        action_status_ = "Latitude must be -90 to 90";
        refresh_status_display();
        return false;
    }
    if (!app::parseAutoBotCoordinate(autobot_longitude_buffer_, -180.0f, 180.0f,
                                     normalized_longitude)) {
        action_status_ = "Longitude must be -180 to 180";
        refresh_status_display();
        return false;
    }
    autobot_latitude_buffer_ = normalized_latitude;
    autobot_longitude_buffer_ = normalized_longitude;
    settings_.generation_provider = std::string(app::provider_to_string(selected_provider()));
    settings_.chat_provider = chat_provider_explicit_
                                  ? std::string(app::chat_provider_to_string(selected_chat_provider()))
                                  : std::string();
    settings_.gemini_api_key = gemini_api_key_buffer_;
    settings_.gemini_model = std::string(selected_gemini_model());
    settings_.openai_api_key = openai_api_key_buffer_;
    settings_.openai_model = std::string(selected_openai_model());
    settings_.meta_api_key = meta_api_key_buffer_;
    settings_.meta_model = std::string(selected_meta_model());
    settings_.gemini_chat_model = std::string(selected_gemini_chat_model());
    settings_.openai_chat_model = std::string(selected_openai_chat_model());
    settings_.meta_chat_model = std::string(selected_meta_chat_model());
    settings_.deepseek_api_key = deepseek_api_key_buffer_;
    settings_.deepseek_chat_model = std::string(selected_deepseek_chat_model());
    settings_.default_personality = std::string(selected_personality_id());
    settings_.camera_filter = std::string(app::image_filter_id(
        app::image_filter_from_index(selected_camera_filter_index_)));
    settings_.screensaver_mode = std::string(selected_screensaver_mode_id());
    settings_.screensaver_idle_seconds = selected_screensaver_idle_seconds();
    settings_.chat_font_size = std::string(
        app::Settings::chat_font_size_id(selected_chat_font_size_index_));
    settings_.chat_color_theme = std::string(
        app::Settings::chat_color_theme_id(selected_chat_theme_index_));
    settings_.chat_reading_view = selected_chat_reading_view_index_ != 0;
    settings_.chat_reading_scroll_mode = std::string(
        app::Settings::chat_reading_scroll_mode_id(selected_chat_reading_scroll_index_));
    settings_.chat_reading_scroll_speed = std::string(
        app::Settings::chat_reading_scroll_speed_id(selected_chat_reading_speed_index_));
    settings_.voice_mode_enabled = selected_voice_mode_index_ != 0;
    settings_.voice_name = std::string(selected_voice_name());
    settings_.groq_api_key = groq_api_key_buffer_;
    settings_.autobot_groq_model = std::string(
        app::kAutoBotGroqModels[std::min<std::size_t>(
            selected_autobot_groq_model_index_, app::kAutoBotGroqModelCount - 1)].id);
    settings_.autobot_groq_soft_limit = autobot_groq_soft_limit_;
    settings_.autobot_mode = std::string(selected_autobot_mode());
    settings_.autobot_content_source = std::string(selected_autobot_content_source());
    settings_.autobot_requests_per_day = autobot_requests_per_day_;
    settings_.autobot_nws_mix_per_day = autobot_nws_mix_per_day_;
    settings_.autobot_latitude = autobot_latitude_buffer_;
    settings_.autobot_longitude = autobot_longitude_buffer_;
    settings_.pixeljoy_enabled = selected_autobot_pixeljoy_index_ != 0;
    settings_.pixeljoy_address = autobot_pixeljoy_address_buffer_;
    settings_.pixeljoy_model = app::autoBotPixelJoyModelId(autobot_pixeljoy_model_buffer_);
    settings_.pixeljoy_color = app::autoBotPixelJoyColorId(autobot_pixeljoy_color_buffer_);
    settings_.pixeljoy_font_size = std::string(app::kAutoBotPixelJoyFontIds[
        std::min(selected_autobot_pixeljoy_font_index_, app::kAutoBotPixelJoyFontIds.size() - 1)]);
    settings_.pixeljoy_speed = std::string(app::kAutoBotPixelJoySpeedIds[
        std::min(selected_autobot_pixeljoy_speed_index_, app::kAutoBotPixelJoySpeedIds.size() - 1)]);
    settings_.pixeljoy_flip = autobot_pixeljoy_flip_;
    settings_.pixeljoy_source = std::string(app::kAutoBotPixelJoySourceIds[
        std::min(selected_autobot_pixeljoy_source_index_, app::kAutoBotPixelJoySourceIds.size() - 1)]);
    settings_.autobot_pause_groq = autobot_pause_groq_;
    settings_.autobot_chat_provider = std::string(selected_autobot_chat_provider());
    settings_.autobot_chat_model = std::string(selected_autobot_chat_model());
    if (settings_.autobot_chat_provider == "groq") {
        settings_.autobot_chat_model = settings_.autobot_groq_model;
    }
    view_model().set_chat_font_size(static_cast<int>(selected_chat_font_size_index_));
    view_model().set_chat_color_theme(static_cast<int>(selected_chat_theme_index_));

    std::string error;
    if (!settings_.save(paths_.settings_file(), error)) {
        action_status_ = "Save failed: " + error;
        refresh_status_display();
        return false;
    }

    if (!selected_chat_personality_id_.empty()) {
        const auto chat_root = platform::chat::root_from_settings_path(paths_.settings_file());
        std::string chat_error;
        auto chat_state = platform::chat::load_state(chat_root, chat_error);
        chat_state.selected_personality_id = selected_chat_personality_id_;
        if (!platform::chat::save_state(chat_root, chat_state, chat_error)) {
            action_status_ = "Save failed: " + chat_error;
            refresh_status_display();
            return false;
        }
    }

    const bool pixeljoy_enabled_changed =
        old_pixeljoy_enabled != settings_.pixeljoy_enabled;
    const bool pixeljoy_source_changed =
        app::autoBotPixelJoySourceId(old_pixeljoy_source) !=
        app::autoBotPixelJoySourceId(settings_.pixeljoy_source);
    const bool pixeljoy_style_changed =
        old_pixeljoy_color != settings_.pixeljoy_color ||
        old_pixeljoy_font_size != settings_.pixeljoy_font_size ||
        old_pixeljoy_speed != settings_.pixeljoy_speed ||
        old_pixeljoy_flip != settings_.pixeljoy_flip;
    dirty_ = false;
    action_status_ = "Settings saved";
    if (old_pixeljoy_enabled && !settings_.pixeljoy_enabled) {
        app::stop_pixeljoy_stream();
    }
    else if (!suppress_pixeljoy_resend_ && settings_.pixeljoy_enabled) {
        if (pixeljoy_enabled_changed || pixeljoy_source_changed) {
            send_pixeljoy_current_preview();
        }
        else if (pixeljoy_style_changed) {
            app::resend_pixeljoy_text_async(settings_, paths_);
        }
    }
    refresh_status_display();
    return true;
}

std::string& ButterScreen::active_api_key_buffer() {
    const auto provider = selected_provider();
    if (provider == app::GenerationProvider::OpenAI) {
        return openai_api_key_buffer_;
    }
    if (provider == app::GenerationProvider::Meta) {
        return meta_api_key_buffer_;
    }
    return gemini_api_key_buffer_;
}

const std::string& ButterScreen::active_api_key_buffer() const {
    const auto provider = selected_provider();
    if (provider == app::GenerationProvider::OpenAI) {
        return openai_api_key_buffer_;
    }
    if (provider == app::GenerationProvider::Meta) {
        return meta_api_key_buffer_;
    }
    return gemini_api_key_buffer_;
}

std::size_t ButterScreen::gemini_model_index_for(std::string_view model) {
    const auto& models = app::kGeminiModelOptions;
    const auto it = std::find_if(models.begin(), models.end(), [&](const auto& option) {
        return option.id == model;
    });
    if (it == models.end()) {
        return 0;
    }
    return static_cast<std::size_t>(std::distance(models.begin(), it));
}

std::size_t ButterScreen::openai_model_index_for(std::string_view model) {
    const auto& models = app::kOpenAIModelOptions;
    const auto it = std::find_if(models.begin(), models.end(), [&](const auto& option) {
        return option.id == model;
    });
    if (it == models.end()) {
        return 0;
    }
    return static_cast<std::size_t>(std::distance(models.begin(), it));
}

std::size_t ButterScreen::meta_model_index_for(std::string_view model) {
    const auto& models = app::kMetaModelOptions;
    const auto it = std::find_if(models.begin(), models.end(), [&](const auto& option) {
        return option.id == model;
    });
    if (it == models.end()) {
        return 0;
    }
    return static_cast<std::size_t>(std::distance(models.begin(), it));
}

std::size_t ButterScreen::gemini_chat_model_index_for(std::string_view model) {
    const auto& models = app::kGeminiChatModelOptions;
    const auto it = std::find_if(models.begin(), models.end(), [&](const auto& option) {
        return option.id == model;
    });
    if (it == models.end()) {
        return 0;
    }
    return static_cast<std::size_t>(std::distance(models.begin(), it));
}

std::size_t ButterScreen::openai_chat_model_index_for(std::string_view model) {
    const auto& models = app::kOpenAIChatModelOptions;
    const auto it = std::find_if(models.begin(), models.end(), [&](const auto& option) {
        return option.id == model;
    });
    if (it == models.end()) {
        return 0;
    }
    return static_cast<std::size_t>(std::distance(models.begin(), it));
}

std::size_t ButterScreen::meta_chat_model_index_for(std::string_view model) {
    const auto& models = app::kMetaChatModelOptions;
    const auto it = std::find_if(models.begin(), models.end(), [&](const auto& option) {
        return option.id == model;
    });
    if (it == models.end()) {
        return 0;
    }
    return static_cast<std::size_t>(std::distance(models.begin(), it));
}

std::size_t ButterScreen::deepseek_chat_model_index_for(std::string_view model) {
    const auto& models = app::kDeepSeekChatModelOptions;
    const auto it = std::find_if(models.begin(), models.end(), [&](const auto& option) {
        return option.id == model;
    });
    if (it == models.end()) {
        return 0;
    }
    return static_cast<std::size_t>(std::distance(models.begin(), it));
}

std::size_t ButterScreen::voice_index_for(std::string_view voice) {
    if (voice.empty() || voice == "auto") {
        return 0;
    }
    for (std::size_t index = 0; index < app::kVoiceOptions.size(); ++index) {
        if (app::kVoiceOptions[index].id == voice) {
            return index + 1;
        }
    }
    return 0;
}

std::size_t ButterScreen::personality_index_for(std::string_view personality_id) {
    const auto& presets = app::prompt_presets();
    if (app::Settings::is_custom_personality(personality_id)) {
        return presets.size();
    }
    const auto it = std::find_if(presets.begin(), presets.end(), [&](const auto& preset) {
        return preset.id == personality_id;
    });
    if (it == presets.end()) {
        return 0;
    }
    return static_cast<std::size_t>(std::distance(presets.begin(), it));
}

std::string_view ButterScreen::selected_gemini_model() const {
    const auto& models = app::kGeminiModelOptions;
    if (selected_gemini_model_index_ >= models.size()) {
        return app::kDefaultGeminiModel;
    }
    return models[selected_gemini_model_index_].id;
}

std::string_view ButterScreen::selected_openai_model() const {
    const auto& models = app::kOpenAIModelOptions;
    if (selected_openai_model_index_ >= models.size()) {
        return app::kDefaultOpenAIModel;
    }
    return models[selected_openai_model_index_].id;
}

std::string_view ButterScreen::selected_meta_model() const {
    const auto& models = app::kMetaModelOptions;
    if (selected_meta_model_index_ >= models.size()) {
        return app::kDefaultMetaModel;
    }
    return models[selected_meta_model_index_].id;
}

std::string_view ButterScreen::selected_gemini_chat_model() const {
    const auto& models = app::kGeminiChatModelOptions;
    if (selected_gemini_chat_model_index_ >= models.size()) {
        return app::kDefaultGeminiChatModel;
    }
    return models[selected_gemini_chat_model_index_].id;
}

std::string_view ButterScreen::selected_openai_chat_model() const {
    const auto& models = app::kOpenAIChatModelOptions;
    if (selected_openai_chat_model_index_ >= models.size()) {
        return app::kDefaultOpenAIChatModel;
    }
    return models[selected_openai_chat_model_index_].id;
}

std::string_view ButterScreen::selected_meta_chat_model() const {
    const auto& models = app::kMetaChatModelOptions;
    if (selected_meta_chat_model_index_ >= models.size()) {
        return app::kDefaultMetaChatModel;
    }
    return models[selected_meta_chat_model_index_].id;
}

std::string_view ButterScreen::selected_deepseek_chat_model() const {
    const auto& models = app::kDeepSeekChatModelOptions;
    if (selected_deepseek_chat_model_index_ >= models.size()) {
        return app::kDefaultDeepSeekChatModel;
    }
    return models[selected_deepseek_chat_model_index_].id;
}

app::ChatProvider ButterScreen::selected_chat_provider() const {
    switch (selected_chat_provider_index_) {
        case 1: return app::ChatProvider::OpenAI;
        case 2: return app::ChatProvider::Meta;
        case 3: return app::ChatProvider::DeepSeek;
        default: return app::ChatProvider::Gemini;
    }
}

std::string_view ButterScreen::selected_voice_name() const {
    if (selected_voice_index_ == 0 || selected_voice_index_ > app::kVoiceOptions.size()) {
        return "auto";
    }
    return app::kVoiceOptions[selected_voice_index_ - 1].id;
}

std::string_view ButterScreen::selected_personality_id() const {
    const auto& presets = app::prompt_presets();
    if (selected_personality_index_ >= presets.size()) {
        return kCustomPersonalityId;
    }
    return presets[selected_personality_index_].id;
}

app::GenerationProvider ButterScreen::selected_provider() const {
    if (selected_provider_index_ == 1) {
        return app::GenerationProvider::OpenAI;
    }
    if (selected_provider_index_ == 2) {
        return app::GenerationProvider::Meta;
    }
    return app::GenerationProvider::Gemini;
}

void ButterScreen::provider_dropdown_changed_cb(lv_event_t* event) {
    auto* screen = static_cast<ButterScreen*>(lv_event_get_user_data(event));
    if (!screen || !screen->provider_dropdown_) {
        return;
    }
    const auto selected = lv_dropdown_get_selected(screen->provider_dropdown_);
    screen->set_focus(FocusField::Provider);
    screen->select_provider_by_index(selected);
}

void ButterScreen::model_dropdown_changed_cb(lv_event_t* event) {
    auto* screen = static_cast<ButterScreen*>(lv_event_get_user_data(event));
    if (!screen || !screen->model_dropdown_) {
        return;
    }
    const auto selected = lv_dropdown_get_selected(screen->model_dropdown_);
    screen->set_focus(FocusField::Model);
    screen->select_model_by_index(selected);
}

void ButterScreen::chat_provider_dropdown_changed_cb(lv_event_t* event) {
    auto* screen = static_cast<ButterScreen*>(lv_event_get_user_data(event));
    if (!screen || !screen->chat_provider_dropdown_) {
        return;
    }
    const auto selected = lv_dropdown_get_selected(screen->chat_provider_dropdown_);
    screen->set_focus(FocusField::ChatProvider);
    screen->select_chat_provider_by_index(selected);
}

void ButterScreen::chat_model_dropdown_changed_cb(lv_event_t* event) {
    auto* screen = static_cast<ButterScreen*>(lv_event_get_user_data(event));
    if (!screen || !screen->chat_model_dropdown_) {
        return;
    }
    const auto selected = lv_dropdown_get_selected(screen->chat_model_dropdown_);
    screen->set_focus(FocusField::ChatModel);
    screen->select_chat_model_by_index(selected);
}

void ButterScreen::chat_personality_dropdown_changed_cb(lv_event_t* event) {
    auto* screen = static_cast<ButterScreen*>(lv_event_get_user_data(event));
    if (!screen || !screen->chat_personality_dropdown_) {
        return;
    }
    const auto selected = lv_dropdown_get_selected(screen->chat_personality_dropdown_);
    screen->set_focus(FocusField::ChatPersonality);
    screen->select_chat_personality_by_index(selected);
}

void ButterScreen::chat_font_dropdown_changed_cb(lv_event_t* event) {
    auto* screen = static_cast<ButterScreen*>(lv_event_get_user_data(event));
    if (!screen || !screen->chat_font_dropdown_) {
        return;
    }
    const auto selected = lv_dropdown_get_selected(screen->chat_font_dropdown_);
    screen->set_focus(FocusField::ChatFont);
    screen->select_chat_font_size_by_index(selected);
}

void ButterScreen::chat_theme_dropdown_changed_cb(lv_event_t* event) {
    auto* screen = static_cast<ButterScreen*>(lv_event_get_user_data(event));
    if (!screen || !screen->chat_theme_dropdown_) {
        return;
    }
    const auto selected = lv_dropdown_get_selected(screen->chat_theme_dropdown_);
    screen->set_focus(FocusField::ChatTheme);
    screen->select_chat_theme_by_index(selected);
}

void ButterScreen::chat_reading_view_dropdown_changed_cb(lv_event_t* event) {
    auto* screen = static_cast<ButterScreen*>(lv_event_get_user_data(event));
    if (!screen || !screen->chat_reading_view_dropdown_) {
        return;
    }
    const auto selected = lv_dropdown_get_selected(screen->chat_reading_view_dropdown_);
    screen->set_focus(FocusField::ChatReadingView);
    screen->select_chat_reading_view_by_index(selected);
}

void ButterScreen::chat_reading_scroll_dropdown_changed_cb(lv_event_t* event) {
    auto* screen = static_cast<ButterScreen*>(lv_event_get_user_data(event));
    if (!screen || !screen->chat_reading_scroll_dropdown_) {
        return;
    }
    const auto selected = lv_dropdown_get_selected(screen->chat_reading_scroll_dropdown_);
    screen->set_focus(FocusField::ChatReadingScroll);
    screen->select_chat_reading_scroll_by_index(selected);
}

void ButterScreen::chat_reading_speed_dropdown_changed_cb(lv_event_t* event) {
    auto* screen = static_cast<ButterScreen*>(lv_event_get_user_data(event));
    if (!screen || !screen->chat_reading_speed_dropdown_) {
        return;
    }
    const auto selected = lv_dropdown_get_selected(screen->chat_reading_speed_dropdown_);
    screen->set_focus(FocusField::ChatReadingSpeed);
    screen->select_chat_reading_speed_by_index(selected);
}

void ButterScreen::voice_mode_dropdown_changed_cb(lv_event_t* event) {
    auto* screen = static_cast<ButterScreen*>(lv_event_get_user_data(event));
    if (!screen || !screen->voice_mode_dropdown_) {
        return;
    }
    const auto selected = lv_dropdown_get_selected(screen->voice_mode_dropdown_);
    screen->set_focus(FocusField::VoiceMode);
    screen->selected_voice_mode_index_ = selected == 0 ? 0U : 1U;
    screen->settings_.voice_mode_enabled = screen->selected_voice_mode_index_ != 0;
    screen->dirty_ = true;
    screen->action_status_.clear();
    screen->refresh_voice_mode_display();
    screen->refresh_status_display();
}

void ButterScreen::voice_dropdown_changed_cb(lv_event_t* event) {
    auto* screen = static_cast<ButterScreen*>(lv_event_get_user_data(event));
    if (!screen || !screen->voice_dropdown_) {
        return;
    }
    const auto selected = lv_dropdown_get_selected(screen->voice_dropdown_);
    screen->set_focus(FocusField::Voice);
    screen->select_voice_by_index(selected);
}

void ButterScreen::word_game_preset_dropdown_changed_cb(lv_event_t* event) {
    auto* screen = static_cast<ButterScreen*>(lv_event_get_user_data(event));
    if (!screen || !screen->word_game_preset_dropdown_) {
        return;
    }
    const auto selected = lv_dropdown_get_selected(screen->word_game_preset_dropdown_);
    screen->set_focus(FocusField::WordGamePreset);
    screen->select_word_game_preset_by_index(selected);
}

void ButterScreen::word_game_play_row_clicked_cb(lv_event_t* event) {
    auto* screen = static_cast<ButterScreen*>(lv_event_get_user_data(event));
    if (!screen) {
        return;
    }
    screen->set_focus(FocusField::WordGamePlay);
    if (screen->save_settings()) {
        screen->view_model().show_word_game_page();
    }
}

void ButterScreen::personality_dropdown_changed_cb(lv_event_t* event) {
    auto* screen = static_cast<ButterScreen*>(lv_event_get_user_data(event));
    if (!screen || !screen->personality_dropdown_) {
        return;
    }
    const auto selected = lv_dropdown_get_selected(screen->personality_dropdown_);
    screen->set_focus(FocusField::Personality);
    screen->select_personality_by_index(selected);
}

void ButterScreen::camera_filter_dropdown_changed_cb(lv_event_t* event) {
    auto* screen = static_cast<ButterScreen*>(lv_event_get_user_data(event));
    if (!screen || !screen->camera_filter_dropdown_) {
        return;
    }
    const auto selected = lv_dropdown_get_selected(screen->camera_filter_dropdown_);
    screen->set_focus(FocusField::CameraFilter);
    screen->select_camera_filter_by_index(selected);
}

void ButterScreen::screensaver_mode_dropdown_changed_cb(lv_event_t* event) {
    auto* screen = static_cast<ButterScreen*>(lv_event_get_user_data(event));
    if (!screen || !screen->screensaver_mode_dropdown_) {
        return;
    }
    const auto selected = lv_dropdown_get_selected(screen->screensaver_mode_dropdown_);
    screen->set_focus(FocusField::Screensaver);
    screen->select_screensaver_mode_by_index(selected);
}

void ButterScreen::screensaver_timeout_dropdown_changed_cb(lv_event_t* event) {
    auto* screen = static_cast<ButterScreen*>(lv_event_get_user_data(event));
    if (!screen || !screen->screensaver_timeout_dropdown_) {
        return;
    }
    const auto selected = lv_dropdown_get_selected(screen->screensaver_timeout_dropdown_);
    screen->set_focus(FocusField::ScreensaverTimeout);
    screen->select_screensaver_timeout_by_index(selected);
}

void ButterScreen::webui_qr_row_clicked_cb(lv_event_t* event) {
    auto* screen = static_cast<ButterScreen*>(lv_event_get_user_data(event));
    if (!screen) {
        return;
    }
    screen->set_focus(FocusField::WebUiQr);
    screen->open_qr_overlay();
}

void ButterScreen::qr_row_clicked_cb(lv_event_t* event) {
    auto* screen = static_cast<ButterScreen*>(lv_event_get_user_data(event));
    if (!screen) {
        return;
    }
    screen->set_focus(FocusField::QrCodes);
    screen->open_qr_overlay();
}

void ButterScreen::games_row_clicked_cb(lv_event_t* event) {
    auto* screen = static_cast<ButterScreen*>(lv_event_get_user_data(event));
    if (!screen) {
        return;
    }
    screen->set_focus(FocusField::Games);
    screen->view_model().show_game_page();
}

void ButterScreen::falcon_row_clicked_cb(lv_event_t* event) {
    auto* screen = static_cast<ButterScreen*>(lv_event_get_user_data(event));
    if (!screen) {
        return;
    }
    screen->set_focus(FocusField::Falcon);
    screen->activate_falcon_row();
}

void ButterScreen::autobot_chat_provider_dropdown_changed_cb(lv_event_t* event) {
    auto* screen = static_cast<ButterScreen*>(lv_event_get_user_data(event));
    if (!screen || !screen->autobot_chat_provider_dropdown_) {
        return;
    }
    const auto selected = lv_dropdown_get_selected(screen->autobot_chat_provider_dropdown_);
    screen->set_focus(FocusField::AutoBotChatProvider);
    screen->select_autobot_chat_provider_by_index(selected);
}

void ButterScreen::autobot_chat_model_dropdown_changed_cb(lv_event_t* event) {
    auto* screen = static_cast<ButterScreen*>(lv_event_get_user_data(event));
    if (!screen || !screen->autobot_chat_model_dropdown_) {
        return;
    }
    const auto selected = lv_dropdown_get_selected(screen->autobot_chat_model_dropdown_);
    screen->set_focus(FocusField::AutoBotChatModel);
    screen->select_autobot_chat_model_by_index(selected);
}

void ButterScreen::autobot_groq_model_dropdown_changed_cb(lv_event_t* event) {
    auto* screen = static_cast<ButterScreen*>(lv_event_get_user_data(event));
    if (!screen || !screen->autobot_groq_model_dropdown_) {
        return;
    }
    const auto selected = lv_dropdown_get_selected(screen->autobot_groq_model_dropdown_);
    screen->set_focus(FocusField::AutoBotGroqModel);
    screen->select_autobot_groq_model_by_index(selected);
}

void ButterScreen::autobot_mode_dropdown_changed_cb(lv_event_t* event) {
    auto* screen = static_cast<ButterScreen*>(lv_event_get_user_data(event));
    if (!screen || !screen->autobot_mode_dropdown_) {
        return;
    }
    const auto selected = lv_dropdown_get_selected(screen->autobot_mode_dropdown_);
    screen->set_focus(FocusField::AutoBotMode);
    screen->select_autobot_mode_by_index(selected);
}

void ButterScreen::autobot_source_dropdown_changed_cb(lv_event_t* event) {
    auto* screen = static_cast<ButterScreen*>(lv_event_get_user_data(event));
    if (!screen || !screen->autobot_source_dropdown_) {
        return;
    }
    const auto selected = lv_dropdown_get_selected(screen->autobot_source_dropdown_);
    screen->set_focus(FocusField::AutoBotContentSource);
    screen->select_autobot_source_by_index(selected);
}

void ButterScreen::autobot_pause_dropdown_changed_cb(lv_event_t* event) {
    auto* screen = static_cast<ButterScreen*>(lv_event_get_user_data(event));
    if (!screen || !screen->autobot_pause_dropdown_) {
        return;
    }
    const auto selected = lv_dropdown_get_selected(screen->autobot_pause_dropdown_);
    screen->set_focus(FocusField::AutoBotPauseGroq);
    screen->autobot_pause_groq_ = selected != 0;
    screen->dirty_ = true;
    screen->action_status_.clear();
    screen->refresh_autobot_display();
    screen->refresh_status_display();
}

void ButterScreen::autobot_pixeljoy_dropdown_changed_cb(lv_event_t* event) {
    auto* screen = static_cast<ButterScreen*>(lv_event_get_user_data(event));
    if (!screen || !screen->autobot_pixeljoy_dropdown_) {
        return;
    }
    const auto selected = lv_dropdown_get_selected(screen->autobot_pixeljoy_dropdown_);
    screen->set_focus(FocusField::AutoBotPixelJoy);
    screen->selected_autobot_pixeljoy_index_ = selected == 0 ? 0U : 1U;
    screen->dirty_ = true;
    screen->action_status_.clear();
    screen->refresh_autobot_display();
    screen->refresh_status_display();
}

void ButterScreen::autobot_pixeljoy_color_dropdown_changed_cb(lv_event_t* event) {
    auto* screen = static_cast<ButterScreen*>(lv_event_get_user_data(event));
    if (!screen || !screen->autobot_pixeljoy_color_dropdown_) {
        return;
    }
    const auto selected = lv_dropdown_get_selected(screen->autobot_pixeljoy_color_dropdown_);
    screen->set_focus(FocusField::AutoBotPixelJoyColor);
    screen->select_autobot_pixeljoy_color_by_index(selected);
}

void ButterScreen::autobot_pixeljoy_font_dropdown_changed_cb(lv_event_t* event) {
    auto* screen = static_cast<ButterScreen*>(lv_event_get_user_data(event));
    if (!screen || !screen->autobot_pixeljoy_font_dropdown_) {
        return;
    }
    const auto selected = lv_dropdown_get_selected(screen->autobot_pixeljoy_font_dropdown_);
    screen->set_focus(FocusField::AutoBotPixelJoyFont);
    screen->select_autobot_pixeljoy_font_by_index(selected);
}

void ButterScreen::autobot_pixeljoy_speed_dropdown_changed_cb(lv_event_t* event) {
    auto* screen = static_cast<ButterScreen*>(lv_event_get_user_data(event));
    if (!screen || !screen->autobot_pixeljoy_speed_dropdown_) {
        return;
    }
    const auto selected = lv_dropdown_get_selected(screen->autobot_pixeljoy_speed_dropdown_);
    screen->set_focus(FocusField::AutoBotPixelJoySpeed);
    screen->select_autobot_pixeljoy_speed_by_index(selected);
}

void ButterScreen::autobot_pixeljoy_flip_dropdown_changed_cb(lv_event_t* event) {
    auto* screen = static_cast<ButterScreen*>(lv_event_get_user_data(event));
    if (!screen || !screen->autobot_pixeljoy_flip_dropdown_) {
        return;
    }
    const auto selected = lv_dropdown_get_selected(screen->autobot_pixeljoy_flip_dropdown_);
    screen->set_focus(FocusField::AutoBotPixelJoyFlip);
    screen->autobot_pixeljoy_flip_ = selected != 0;
    screen->settings_.pixeljoy_flip = screen->autobot_pixeljoy_flip_;
    screen->dirty_ = true;
    screen->action_status_.clear();
    screen->refresh_autobot_pixeljoy_flip_display();
    screen->refresh_status_display();
}

void ButterScreen::autobot_pixeljoy_source_dropdown_changed_cb(lv_event_t* event) {
    auto* screen = static_cast<ButterScreen*>(lv_event_get_user_data(event));
    if (!screen || !screen->autobot_pixeljoy_source_dropdown_) {
        return;
    }
    const auto selected = lv_dropdown_get_selected(screen->autobot_pixeljoy_source_dropdown_);
    screen->set_focus(FocusField::AutoBotPixelJoySource);
    screen->select_autobot_pixeljoy_source_by_index(selected);
}

bool ButterScreen::pixeljoy_scan_overlay_visible() const {
    return pixeljoy_scan_overlay_open_ && pixeljoy_overlay_ &&
           lv_obj_is_valid(pixeljoy_overlay_) &&
           !lv_obj_has_flag(pixeljoy_overlay_, LV_OBJ_FLAG_HIDDEN);
}

void ButterScreen::start_pixeljoy_scan() {
    if (!pixeljoy_overlay_) {
        return;
    }
    auto state = std::make_shared<PixelJoyScanState>();
    pixeljoy_scan_state_ = state;
    pixeljoy_scan_overlay_open_ = true;
    pixeljoy_scan_addresses_.clear();
    pixeljoy_scan_models_.clear();
    pixeljoy_scan_labels_.clear();
    pixeljoy_scan_selected_ = 0;
    if (pixeljoy_status_label_) {
        lv_label_set_text(pixeljoy_status_label_, "Scanning nearby PixelJoy panels...");
    }
    if (pixeljoy_list_) {
        lv_obj_clean(pixeljoy_list_);
    }
    pixeljoy_rows_.clear();
    lv_obj_move_foreground(pixeljoy_overlay_);
    lv_obj_remove_flag(pixeljoy_overlay_, LV_OBJ_FLAG_HIDDEN);

    app::Paths paths_copy(paths_.root());
    std::thread([state, paths_copy]() {
        auto result = app::scan_pixeljoy_panels(paths_copy, 12);
        std::lock_guard<std::mutex> lock(state->mutex);
        state->result = std::move(result);
        state->done = true;
    }).detach();
}

void ButterScreen::close_pixeljoy_scan_overlay() {
    pixeljoy_scan_overlay_open_ = false;
    pixeljoy_scan_state_.reset();
    if (pixeljoy_overlay_ && lv_obj_is_valid(pixeljoy_overlay_)) {
        lv_obj_add_flag(pixeljoy_overlay_, LV_OBJ_FLAG_HIDDEN);
    }
    refresh_autobot_pixeljoy_address_display();
}

void ButterScreen::refresh_pixeljoy_scan_overlay() {
    if (!pixeljoy_list_) {
        return;
    }
    lv_obj_clean(pixeljoy_list_);
    pixeljoy_rows_.clear();
    const auto colors = view::palette(view_model().is_dark_mode());
    for (std::size_t index = 0; index < pixeljoy_scan_labels_.size(); ++index) {
        auto* row = lv_obj_create(pixeljoy_list_);
        lv_obj_remove_style_all(row);
        lv_obj_set_size(row, 300, 20);
        lv_obj_clear_flag(row, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_style_radius(row, 4, 0);
        lv_obj_set_style_bg_color(row, colors.button, 0);
        lv_obj_set_style_bg_opa(row, LV_OPA_COVER, 0);
        const bool selected = index == pixeljoy_scan_selected_;
        lv_obj_set_style_border_width(row, selected ? 2 : 1, 0);
        lv_obj_set_style_border_color(row, selected ? colors.primary : colors.border, 0);
        lv_obj_set_style_pad_left(row, 6, 0);
        lv_obj_set_style_pad_right(row, 4, 0);

        auto* label = lv_label_create(row);
        lv_label_set_text(label, pixeljoy_scan_labels_[index].c_str());
        lv_obj_set_width(label, 284);
        lv_label_set_long_mode(label, LV_LABEL_LONG_CLIP);
        auto* font = assets().load_standard_font(9, app::StandardFontWeight::Regular);
        lv_obj_set_style_text_font(label, font ? font : &lv_font_montserrat_10, 0);
        lv_obj_set_style_text_color(label, selected ? colors.primary : colors.text, 0);
        lv_obj_align(label, LV_ALIGN_LEFT_MID, 0, 0);
        pixeljoy_rows_.push_back(row);
    }
    if (!pixeljoy_rows_.empty()) {
        const auto index = std::min(pixeljoy_scan_selected_, pixeljoy_rows_.size() - 1);
        lv_obj_scroll_to_view_recursive(pixeljoy_rows_[index], LV_ANIM_OFF);
    }
}

void ButterScreen::select_pixeljoy_scan_index(int delta) {
    if (pixeljoy_scan_labels_.size() <= 1) {
        return;
    }
    const auto total = pixeljoy_scan_labels_.size();
    pixeljoy_scan_selected_ =
        (pixeljoy_scan_selected_ + total + (delta >= 0 ? 1 : total - 1)) % total;
    refresh_pixeljoy_scan_overlay();
}

void ButterScreen::apply_pixeljoy_scan_selection() {
    if (pixeljoy_scan_selected_ >= pixeljoy_scan_addresses_.size()) {
        return;
    }
    autobot_pixeljoy_address_buffer_ = pixeljoy_scan_addresses_[pixeljoy_scan_selected_];
    autobot_pixeljoy_model_buffer_ =
        pixeljoy_scan_selected_ < pixeljoy_scan_models_.size()
            ? pixeljoy_scan_models_[pixeljoy_scan_selected_]
            : std::string();
    dirty_ = true;
    action_status_.clear();
    refresh_autobot_pixeljoy_address_display();
    suppress_pixeljoy_resend_ = true;
    const bool saved = save_settings();
    suppress_pixeljoy_resend_ = false;
    if (saved) {
        close_pixeljoy_scan_overlay();
        send_pixeljoy_current_preview();
    }
    else {
        refresh_status_display();
    }
}

void ButterScreen::send_pixeljoy_current_preview() {
    app::send_pixeljoy_current_preview_async(settings_, paths_);
}

void ButterScreen::pixeljoy_scan_row_clicked_cb(lv_event_t* event) {
    auto* screen = static_cast<ButterScreen*>(lv_event_get_user_data(event));
    if (screen) {
        screen->start_pixeljoy_scan();
    }
}

void ButterScreen::pixeljoy_timer_cb(lv_timer_t* timer) {
    auto* screen = static_cast<ButterScreen*>(lv_timer_get_user_data(timer));
    if (!screen || !screen->pixeljoy_scan_overlay_open_ || !screen->pixeljoy_scan_state_) {
        return;
    }
    bool done = false;
    app::PixelJoyCommandResult result;
    {
        std::lock_guard<std::mutex> lock(screen->pixeljoy_scan_state_->mutex);
        done = screen->pixeljoy_scan_state_->done;
        if (done) {
            result = screen->pixeljoy_scan_state_->result;
        }
    }
    if (!done) {
        return;
    }
    screen->pixeljoy_scan_state_.reset();
    screen->pixeljoy_scan_addresses_.clear();
    screen->pixeljoy_scan_models_.clear();
    screen->pixeljoy_scan_labels_.clear();
    screen->pixeljoy_scan_selected_ = 0;
    screen->pixeljoy_scan_addresses_.push_back("");
    screen->pixeljoy_scan_models_.push_back("");
    screen->pixeljoy_scan_labels_.push_back("Auto (first PixelJoy found)");
    std::string output = result.output;
    std::size_t start = 0;
    while (start < output.size()) {
        auto end = output.find('\n', start);
        if (end == std::string::npos) {
            end = output.size();
        }
        std::string line = output.substr(start, end - start);
        while (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        if (!line.empty()) {
            const auto tab1 = line.find('\t');
            if (tab1 != std::string::npos) {
                const auto tab2 = line.find('\t', tab1 + 1);
                const auto tab3 = tab2 == std::string::npos
                                      ? std::string::npos
                                      : line.find('\t', tab2 + 1);
                const std::string name = line.substr(0, tab1);
                const std::string address = tab2 == std::string::npos
                                                ? line.substr(tab1 + 1)
                                                : line.substr(tab1 + 1, tab2 - tab1 - 1);
                const std::string model_spec =
                    tab2 == std::string::npos
                        ? std::string()
                        : line.substr(tab2 + 1,
                                      (tab3 == std::string::npos ? line.size() : tab3) -
                                          (tab2 + 1));
                if (!address.empty()) {
                    std::string label = name + "  " + address;
                    const auto rssi = line.find("rssi=");
                    if (rssi != std::string::npos) {
                        label += "  " + line.substr(rssi);
                    }
                    screen->pixeljoy_scan_addresses_.push_back(address);
                    screen->pixeljoy_scan_models_.push_back(
                        app::autoBotPixelJoyModelId(model_spec));
                    screen->pixeljoy_scan_labels_.push_back(std::move(label));
                }
            }
        }
        start = end + 1;
    }
    if (screen->pixeljoy_status_label_) {
        if (screen->pixeljoy_scan_addresses_.size() <= 1) {
            const std::string text = result.output.empty()
                                         ? std::string("No PixelJoy panels found")
                                         : result.output.substr(0, 90);
            lv_label_set_text(screen->pixeljoy_status_label_, text.c_str());
        }
        else {
            const std::string text = "Found " +
                                     std::to_string(screen->pixeljoy_scan_addresses_.size() - 1) +
                                     " panel(s) - select one and press Enter";
            lv_label_set_text(screen->pixeljoy_status_label_, text.c_str());
        }
    }
    if (!screen->autobot_pixeljoy_address_buffer_.empty()) {
        for (std::size_t index = 1; index < screen->pixeljoy_scan_addresses_.size(); ++index) {
            if (screen->pixeljoy_scan_addresses_[index] ==
                screen->autobot_pixeljoy_address_buffer_) {
                screen->pixeljoy_scan_selected_ = index;
                break;
            }
        }
    }
    screen->refresh_pixeljoy_scan_overlay();
}

void ButterScreen::falcon_timer_cb(lv_timer_t* timer) {
    auto* screen = static_cast<ButterScreen*>(lv_timer_get_user_data(timer));
    if (!screen) {
        return;
    }
    const auto status = app::falcon_download_status(screen->paths_);
    const int state = static_cast<int>(status.state);
    screen->refresh_falcon_display();
    if (state == screen->last_falcon_state_) {
        return;
    }
    const bool was_downloading = screen->last_falcon_state_ ==
                                 static_cast<int>(app::FalconDownloadStatus::State::Downloading);
    screen->last_falcon_state_ = state;
    if (was_downloading && status.state == app::FalconDownloadStatus::State::Installed) {
        screen->action_status_ = "Falcon installed - open from Home";
        screen->refresh_status_display();
    }
    else if (was_downloading && status.state == app::FalconDownloadStatus::State::Failed) {
        screen->action_status_ = status.error.empty() ? "Falcon download failed" : status.error;
        screen->refresh_status_display();
    }
}

void ButterScreen::qr_overlay_clicked_cb(lv_event_t* event) {
    auto* screen = static_cast<ButterScreen*>(lv_event_get_user_data(event));
    if (!screen || lv_event_get_target(event) != screen->qr_overlay_) {
        return;
    }
    screen->close_qr_overlay();
}

} // namespace screen
