/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include "model_catalog.h"
#include "autobot_config.h"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>

namespace app {

class Settings {
public:
    std::string generation_provider = std::string(kDefaultGenerationProvider);
    std::string chat_provider;
    std::string chat_font_size = "small";
    std::string chat_color_theme = "default";
    bool chat_reading_view = false;
    std::string chat_reading_scroll_mode = "auto";
    std::string chat_reading_scroll_speed = "normal";
    std::string gemini_api_key;
    std::string gemini_model = std::string(kDefaultGeminiModel);
    std::string openai_api_key;
    std::string openai_model = std::string(kDefaultOpenAIModel);
    std::string meta_api_key;
    std::string meta_model = std::string(kDefaultMetaModel);
    std::string gemini_chat_model = std::string(kDefaultGeminiChatModel);
    std::string openai_chat_model = std::string(kDefaultOpenAIChatModel);
    std::string meta_chat_model = std::string(kDefaultMetaChatModel);
    std::string deepseek_api_key;
    std::string deepseek_chat_model = std::string(kDefaultDeepSeekChatModel);
    std::string deepseek_thinking = std::string(kDefaultDeepSeekThinking);
    std::string groq_api_key;
    std::string autobot_groq_model = std::string(kAutoBotGroqModel);
    std::uint32_t autobot_groq_soft_limit = kAutoBotDefaultGroqSoftLimit;
    std::uint32_t autobot_budget_rev = 0;
    bool pixeljoy_enabled = false;
    std::string pixeljoy_address;
    std::string pixeljoy_model;
    std::string pixeljoy_color = "red";
    std::string pixeljoy_font_size = "small";
    std::string pixeljoy_speed = "normal";
    std::string pixeljoy_source = "both";
    bool pixeljoy_flip = false;
    std::string autobot_mode = "calm";
    std::string autobot_content_source = "chatbot";
    std::uint32_t autobot_requests_per_day = kAutoBotDefaultRequestsPerDay;
    std::uint32_t autobot_nws_mix_per_day = kAutoBotDefaultNwsMixPerDay;
    bool autobot_mix_chatbot = true;
    bool autobot_mix_wiki = true;
    bool autobot_mix_jokes = false;
    bool autobot_mix_quotes = true;
    bool autobot_mix_nws = true;
    std::string autobot_latitude;
    std::string autobot_longitude;
    bool autobot_pause_groq = false;
    std::string autobot_chat_provider = "groq";
    std::string autobot_chat_model = std::string(kAutoBotGroqModel);
    std::string default_personality = "dali-dream";
    std::string custom_personality_prompt;
    std::uint32_t preview_refresh_interval_ms = 2000;
    std::string camera_filter = "original";
    std::string screensaver_mode = "off";
    std::uint32_t screensaver_idle_seconds = 60;
    bool allow_text_only_generation = true;
    bool save_source_images = true;
    bool save_generated_images = true;
    std::uint32_t chat_history_limit_mb = 1024;
    std::uint32_t generated_storage_warning_mb = 1024;
    bool voice_mode_enabled = false;
    bool read_mode_enabled = false;
    std::string voice_name = "auto";
    std::uint32_t tetris_start_level = 1;
    std::string tetris_speed = "normal";
    std::string tetris_key_left = "a";
    std::string tetris_key_right = "d";
    std::string tetris_key_soft_drop = "s";
    std::string tetris_key_hard_drop = "space";
    std::string tetris_key_rotate_cw = "w";
    std::string tetris_key_rotate_ccw = "q";
    std::string tetris_key_hold = "c";
    std::string word_game_preset = "brutal-survival";

    static constexpr std::size_t kChatFontSizeCount = 3;
    static std::string_view chat_font_size_id(std::size_t index);
    static std::size_t chat_font_size_index(std::string_view value);
    static constexpr std::size_t kChatColorThemeCount = 4;
    static std::string_view chat_color_theme_id(std::size_t index);
    static std::size_t chat_color_theme_index(std::string_view value);
    static constexpr std::size_t kChatReadingScrollModeCount = 3;
    static std::string_view chat_reading_scroll_mode_id(std::size_t index);
    static std::size_t chat_reading_scroll_mode_index(std::string_view value);
    static constexpr std::size_t kChatReadingScrollSpeedCount = 3;
    static std::string_view chat_reading_scroll_speed_id(std::size_t index);
    static std::size_t chat_reading_scroll_speed_index(std::string_view value);

    static constexpr std::uint32_t kDefaultChatHistoryLimitMb = 1024;
    static constexpr std::uint32_t kMinChatHistoryLimitMb = 1;
    static constexpr std::uint32_t kMaxChatHistoryLimitMb = 16384;
    static constexpr std::uint32_t kDefaultGeneratedStorageWarningMb = 1024;
    static constexpr std::uint32_t kMaxGeneratedStorageWarningMb = 102400;
    static constexpr std::uint32_t kTetrisMaxLevel = 15;
    static constexpr std::uint32_t kTetrisLinesPerLevel = 10;

    static bool is_supported_gemini_model(std::string_view model);
    static bool is_supported_openai_model(std::string_view model);
    static bool is_supported_meta_model(std::string_view model);
    static bool is_supported_gemini_chat_model(std::string_view model);
    static bool is_supported_openai_chat_model(std::string_view model);
    static bool is_supported_meta_chat_model(std::string_view model);
    static bool is_supported_deepseek_chat_model(std::string_view model);
    static bool is_supported_deepseek_thinking(std::string_view mode);
    static bool is_supported_autobot_mode(std::string_view mode);
    static bool is_supported_autobot_content_source(std::string_view source);
    static bool is_supported_autobot_chat_provider(std::string_view provider);
    static bool is_supported_autobot_groq_model(std::string_view model);
    static std::string normalize_autobot_groq_model(std::string_view model);
    static std::string normalize_autobot_chat_model(std::string_view provider, std::string_view model);
    static bool is_supported_voice(std::string_view voice);
    static GenerationProvider provider_from_setting(std::string_view provider);
    static std::string_view provider_to_setting(GenerationProvider provider);
    static bool is_custom_personality(std::string_view personality);
    static std::string normalize_game_key(std::string_view key);
    static bool is_supported_game_key(std::string_view key);

    bool load(const std::filesystem::path& path, std::string& error);
    bool save(const std::filesystem::path& path, std::string& error) const;
};

} // namespace app
