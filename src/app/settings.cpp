/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#include "settings.h"

#include "word_games.h"

#include "image_filters.h"
#include "prompt_presets.h"

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <limits>
#include <string>

namespace app {
namespace {

constexpr std::uint32_t kDefaultPreviewRefreshIntervalMs = 2000u;
constexpr std::uint32_t kDefaultScreensaverIdleSeconds = 60u;

std::string trim(std::string value) {
    const auto is_not_space = [](unsigned char character) {
        return !std::isspace(character);
    };

    value.erase(value.begin(), std::find_if(value.begin(), value.end(), is_not_space));
    value.erase(std::find_if(value.rbegin(), value.rend(), is_not_space).base(), value.end());
    return value;
}

std::string lowercase(std::string value) {
    std::transform(value.begin(), value.end(), value.begin(), [](unsigned char character) {
        return static_cast<char>(std::tolower(character));
    });
    return value;
}

std::string unquote(std::string value) {
    value = trim(std::move(value));
    if (value.size() >= 2) {
        const char first = value.front();
        const char last = value.back();
        if ((first == '"' && last == '"') || (first == '\'' && last == '\'')) {
            value = value.substr(1, value.size() - 2);
        }
    }
    return value;
}

std::string normalize_provider(std::string value) {
    value = lowercase(trim(std::move(value)));
    if (value == "openai") {
        return std::string(provider_to_string(GenerationProvider::OpenAI));
    }
    if (value == "meta") {
        return std::string(provider_to_string(GenerationProvider::Meta));
    }
    return std::string(provider_to_string(GenerationProvider::Gemini));
}

std::string normalize_personality(std::string value) {
    value = lowercase(trim(std::move(value)));
    for (char& character : value) {
        if (character == ' ' || character == '_') {
            character = '-';
        }
    }

    if (value == "custom") {
        return value;
    }
    if (value.find("dali") != std::string::npos) {
        return std::string(default_prompt_preset().id);
    }
    if (value.find("escher") != std::string::npos) {
        const auto* preset = find_prompt_preset("m-c-escher");
        if (preset) {
            return std::string(preset->id);
        }
    }
    if (value.find("vector") != std::string::npos) {
        const auto* preset = find_prompt_preset("vector-sheet");
        if (preset) {
            return std::string(preset->id);
        }
    }
    if (const auto* preset = find_prompt_preset(value); preset) {
        return std::string(preset->id);
    }
    return std::string(default_prompt_preset().id);
}

std::string escape_multiline(std::string value) {
    std::string escaped;
    escaped.reserve(value.size());
    for (const char ch : value) {
        switch (ch) {
        case '\\':
            escaped += "\\\\";
            break;
        case '\n':
            escaped += "\\n";
            break;
        case '\r':
            break;
        case '\t':
            escaped += "\\t";
            break;
        default:
            escaped.push_back(ch);
            break;
        }
    }
    return escaped;
}

std::string unescape_multiline(std::string value) {
    std::string output;
    output.reserve(value.size());
    for (std::size_t i = 0; i < value.size(); ++i) {
        if (value[i] == '\\' && i + 1 < value.size()) {
            const char next = value[++i];
            switch (next) {
            case 'n':
                output.push_back('\n');
                break;
            case 'r':
                output.push_back('\r');
                break;
            case 't':
                output.push_back('\t');
                break;
            case '\\':
                output.push_back('\\');
                break;
            default:
                output.push_back(next);
                break;
            }
            continue;
        }
        output.push_back(value[i]);
    }
    return output;
}

std::string normalize_screensaver_mode(std::string value) {
    value = lowercase(trim(std::move(value)));
    if (value == "matrix-green") {
        return "matrix";
    }
    if (value == "face" || value == "jitter" || value == "jitterbot") {
        return "jitter-bot";
    }
    if (value == "story" || value == "storybot") {
        return "story-bot";
    }
    if (value == "ai" || value == "camera" || value == "mixed" ||
        value == "scope" || value == "rain" || value == "matrix" ||
        value == "matrix-amber" || value == "jitter-bot" ||
        value == "story-bot" || value == "orbit" ||
        value == "pulse" || value == "crt" || value == "tetriminos" || value == "plasma" ||
        value == "fractal") {
        return value;
    }
    return "off";
}

std::uint32_t normalize_screensaver_idle_seconds(std::uint32_t seconds) {
    if (seconds < 10u || seconds > 180u) {
        return kDefaultScreensaverIdleSeconds;
    }
    if (seconds <= 10u) {
        return 10u;
    }
    const std::uint32_t snapped = ((seconds + 15u) / 30u) * 30u;
    return std::clamp(snapped, 30u, 180u);
}

std::string normalize_chat_font_size(std::string value) {
    value = lowercase(trim(std::move(value)));
    if (value == "medium" || value == "large") {
        return value;
    }
    return "small";
}

std::string normalize_chat_color_theme(std::string value) {
    value = lowercase(trim(std::move(value)));
    if (value == "sepia" || value == "slate" || value == "sage") {
        return value;
    }
    return "default";
}

std::string normalize_chat_reading_scroll_mode(std::string value) {
    value = lowercase(trim(std::move(value)));
    if (value == "manual" || value == "restart") {
        return value;
    }
    return "auto";
}

std::string normalize_chat_reading_scroll_speed(std::string value) {
    value = lowercase(trim(std::move(value)));
    if (value == "slow" || value == "fast") {
        return value;
    }
    return "normal";
}

std::string normalize_hex_color(std::string value) {
    value = lowercase(trim(std::move(value)));
    if (!value.empty() && value.front() == '#') {
        value.erase(value.begin());
    }
    if (value.size() != 6) {
        return "ff0000";
    }
    for (const char ch : value) {
        if (!std::isxdigit(static_cast<unsigned char>(ch))) {
            return "ff0000";
        }
    }
    return value;
}

bool parse_bool(const std::string& value, bool& result) {
    const auto normalized = lowercase(trim(value));
    if (normalized == "yes" || normalized == "true" || normalized == "1") {
        result = true;
        return true;
    }
    if (normalized == "no" || normalized == "false" || normalized == "0") {
        result = false;
        return true;
    }
    return false;
}

bool parse_uint32_raw(const std::string& value, std::uint32_t& result) {
    const auto normalized = trim(value);
    if (normalized.empty()) {
        return false;
    }

    try {
        std::size_t consumed = 0;
        const auto parsed = std::stoul(normalized, &consumed, 10);
        if (consumed != normalized.size()) {
            return false;
        }
        if (parsed > std::numeric_limits<std::uint32_t>::max()) {
            return false;
        }
        result = static_cast<std::uint32_t>(parsed);
        return true;
    }
    catch (...) {
        return false;
    }
}

bool parse_uint32(const std::string& value, std::uint32_t& result) {
    if (!parse_uint32_raw(value, result)) {
        return false;
    }
    if (result == 0) {
        result = kDefaultPreviewRefreshIntervalMs;
    }
    return true;
}

} // namespace

std::string_view Settings::chat_font_size_id(std::size_t index) {
    switch (index) {
        case 1: return "medium";
        case 2: return "large";
        default: return "small";
    }
}

std::size_t Settings::chat_font_size_index(std::string_view value) {
    const auto normalized = lowercase(trim(std::string(value)));
    if (normalized == "medium") {
        return 1;
    }
    if (normalized == "large") {
        return 2;
    }
    return 0;
}

std::string_view Settings::chat_color_theme_id(std::size_t index) {
    switch (index) {
        case 1: return "sepia";
        case 2: return "slate";
        case 3: return "sage";
        default: return "default";
    }
}

std::size_t Settings::chat_color_theme_index(std::string_view value) {
    const auto normalized = lowercase(trim(std::string(value)));
    if (normalized == "sepia") {
        return 1;
    }
    if (normalized == "slate") {
        return 2;
    }
    if (normalized == "sage") {
        return 3;
    }
    return 0;
}

std::string_view Settings::chat_reading_scroll_mode_id(std::size_t index) {
    switch (index) {
        case 1: return "restart";
        case 2: return "manual";
        default: return "auto";
    }
}

std::size_t Settings::chat_reading_scroll_mode_index(std::string_view value) {
    const auto normalized = lowercase(trim(std::string(value)));
    if (normalized == "restart") {
        return 1;
    }
    if (normalized == "manual") {
        return 2;
    }
    return 0;
}

std::string_view Settings::chat_reading_scroll_speed_id(std::size_t index) {
    switch (index) {
        case 1: return "normal";
        case 2: return "fast";
        default: return "slow";
    }
}

std::size_t Settings::chat_reading_scroll_speed_index(std::string_view value) {
    const auto normalized = lowercase(trim(std::string(value)));
    if (normalized == "normal") {
        return 1;
    }
    if (normalized == "fast") {
        return 2;
    }
    return 0;
}

bool Settings::is_supported_gemini_model(std::string_view model) {
    return std::any_of(kGeminiModelOptions.begin(), kGeminiModelOptions.end(), [&](const auto& option) {
        return option.id == model;
    });
}

bool Settings::is_supported_openai_model(std::string_view model) {
    return std::any_of(kOpenAIModelOptions.begin(), kOpenAIModelOptions.end(), [&](const auto& option) {
        return option.id == model;
    });
}

bool Settings::is_supported_meta_model(std::string_view model) {
    return std::any_of(kMetaModelOptions.begin(), kMetaModelOptions.end(), [&](const auto& option) {
        return option.id == model;
    });
}

bool Settings::is_supported_gemini_chat_model(std::string_view model) {
    return std::any_of(kGeminiChatModelOptions.begin(), kGeminiChatModelOptions.end(), [&](const auto& option) {
        return option.id == model;
    });
}

bool Settings::is_supported_openai_chat_model(std::string_view model) {
    return std::any_of(kOpenAIChatModelOptions.begin(), kOpenAIChatModelOptions.end(), [&](const auto& option) {
        return option.id == model;
    });
}

bool Settings::is_supported_meta_chat_model(std::string_view model) {
    return std::any_of(kMetaChatModelOptions.begin(), kMetaChatModelOptions.end(), [&](const auto& option) {
        return option.id == model;
    });
}

bool Settings::is_supported_deepseek_chat_model(std::string_view model) {
    return app::is_supported_deepseek_chat_model(model);
}

bool Settings::is_supported_deepseek_thinking(std::string_view mode) {
    return mode == "off" || mode == "low" || mode == "high" || mode == "max";
}

bool Settings::is_supported_autobot_mode(std::string_view mode) {
    return std::any_of(kAutoBotModeIds.begin(), kAutoBotModeIds.end(), [&](const auto id) {
        return id == mode;
    });
}

bool Settings::is_supported_autobot_content_source(std::string_view source) {
    return std::any_of(kAutoBotContentSourceIds.begin(),
                       kAutoBotContentSourceIds.end(),
                       [&](const auto id) { return id == source; });
}

bool Settings::is_supported_autobot_chat_provider(std::string_view provider) {
    return std::any_of(kAutoBotChatProviderIds.begin(),
                       kAutoBotChatProviderIds.end(),
                       [&](const auto id) { return id == provider; });
}

bool Settings::is_supported_autobot_groq_model(std::string_view model) {
    return std::any_of(kAutoBotGroqModels.begin(),
                       kAutoBotGroqModels.end(),
                       [&](const auto& entry) { return entry.id == model; });
}

std::string Settings::normalize_autobot_groq_model(std::string_view model) {
    const auto model_id = trim(std::string(model));
    if (is_supported_autobot_groq_model(model_id)) {
        return model_id;
    }
    return std::string(kAutoBotGroqModel);
}

std::string Settings::normalize_autobot_chat_model(std::string_view provider,
                                                   std::string_view model) {
    const auto provider_id = lowercase(trim(std::string(provider)));
    const auto model_id = trim(std::string(model));
    if (provider_id == "groq") {
        return normalize_autobot_groq_model(model_id);
    }
    if (provider_id == "openai") {
        return is_supported_openai_chat_model(model_id)
                   ? model_id
                   : std::string(kDefaultOpenAIChatModel);
    }
    if (provider_id == "meta") {
        return is_supported_meta_chat_model(model_id)
                   ? model_id
                   : std::string(kDefaultMetaChatModel);
    }
    if (provider_id == "deepseek") {
        return is_supported_deepseek_chat_model(model_id)
                   ? model_id
                   : std::string(kDefaultDeepSeekChatModel);
    }
    return is_supported_gemini_chat_model(model_id)
               ? model_id
               : std::string(kDefaultGeminiChatModel);
}

bool Settings::is_supported_voice(std::string_view voice) {
    return app::is_supported_voice(voice);
}

std::string Settings::normalize_game_key(std::string_view key) {
    auto normalized = lowercase(trim(std::string(key)));
    if (normalized == " ") {
        normalized = "space";
    }
    if (normalized == "space" || normalized == "left" || normalized == "right" ||
        normalized == "up" || normalized == "down" || normalized == "enter" ||
        normalized == "tab") {
        return normalized;
    }
    if (normalized.size() == 1 &&
        ((normalized[0] >= 'a' && normalized[0] <= 'z') ||
         (normalized[0] >= '0' && normalized[0] <= '9'))) {
        return normalized;
    }
    return {};
}

bool Settings::is_supported_game_key(std::string_view key) {
    return !normalize_game_key(key).empty();
}

bool Settings::is_custom_personality(std::string_view personality) {
    return lowercase(trim(std::string(personality))) == "custom";
}

GenerationProvider Settings::provider_from_setting(std::string_view provider) {
    return provider_from_string(provider);
}

std::string_view Settings::provider_to_setting(GenerationProvider provider) {
    return provider_to_string(provider);
}

bool Settings::load(const std::filesystem::path& path, std::string& error) {
    error.clear();

    std::ifstream input(path);
    if (!input) {
        error = "could not open settings file";
        return false;
    }

    std::string section;
    std::string line;
    std::size_t line_number = 0;
    bool autobot_groq_model_loaded = false;
    while (std::getline(input, line)) {
        ++line_number;
        line = trim(line);
        if (line.empty() || line.front() == '#' || line.front() == ';') {
            continue;
        }

        if (line.front() == '[' && line.back() == ']') {
            section = lowercase(trim(line.substr(1, line.size() - 2)));
            continue;
        }

        const auto separator = line.find('=');
        if (separator == std::string::npos) {
            continue;
        }

        const auto key = lowercase(trim(line.substr(0, separator)));
        const auto value = unquote(line.substr(separator + 1));

        if (section == "gemini") {
            if (key == "api_key") {
                gemini_api_key = value;
            }
            else if (key == "model") {
                gemini_model = value;
            }
            else if (key == "chat_model") {
                gemini_chat_model = value;
            }
        }
        else if (section == "openai") {
            if (key == "api_key") {
                openai_api_key = value;
            }
            else if (key == "model") {
                openai_model = value;
            }
            else if (key == "chat_model") {
                openai_chat_model = value;
            }
        }
        else if (section == "meta") {
            if (key == "api_key") {
                meta_api_key = value;
            }
            else if (key == "model") {
                meta_model = value;
            }
            else if (key == "chat_model") {
                meta_chat_model = value;
            }
        }
        else if (section == "deepseek") {
            if (key == "api_key") {
                deepseek_api_key = value;
            }
            else if (key == "chat_model") {
                deepseek_chat_model = value;
            }
            else if (key == "thinking_mode") {
                deepseek_thinking = lowercase(trim(value));
            }
        }
        else if (section == "chat") {
            if (key == "provider") {
                const auto normalized = lowercase(trim(value));
                chat_provider = (normalized.empty() || normalized == "same") ? std::string() : normalized;
            }
            else if (key == "font_size") {
                chat_font_size = normalize_chat_font_size(value);
            }
            else if (key == "color_theme") {
                chat_color_theme = normalize_chat_color_theme(value);
            }
            else if (key == "reading_view") {
                if (!parse_bool(value, chat_reading_view)) {
                    error = "invalid chat reading_view value at line " +
                            std::to_string(line_number);
                    return false;
                }
            }
            else if (key == "reading_scroll_mode") {
                chat_reading_scroll_mode = normalize_chat_reading_scroll_mode(value);
            }
            else if (key == "reading_scroll_speed") {
                chat_reading_scroll_speed = normalize_chat_reading_scroll_speed(value);
            }
        }
        else if (section == "generation") {
            if (key == "provider") {
                generation_provider = normalize_provider(value);
            }
            else if (key == "default_personality") {
                default_personality = normalize_personality(value);
            }
            else if (key == "custom_personality_prompt") {
                custom_personality_prompt = unescape_multiline(value);
            }
            else if (key == "allow_text_only_generation") {
                if (!parse_bool(value, allow_text_only_generation)) {
                    error = "invalid allow_text_only_generation value at line " +
                            std::to_string(line_number);
                    return false;
                }
            }
        }
        else if (section == "ui") {
            if (key == "preview_refresh_interval_ms") {
                if (!parse_uint32(value, preview_refresh_interval_ms)) {
                    error = "invalid preview_refresh_interval_ms value at line " +
                            std::to_string(line_number);
                    return false;
                }
            }
            else if (key == "camera_filter") {
                camera_filter = std::string(image_filter_id(image_filter_from_id(lowercase(trim(value)))));
            }
            else if (key == "screensaver_mode") {
                screensaver_mode = normalize_screensaver_mode(value);
            }
            else if (key == "screensaver_idle_seconds") {
                if (!parse_uint32_raw(value, screensaver_idle_seconds)) {
                    error = "invalid screensaver_idle_seconds value at line " +
                            std::to_string(line_number);
                    return false;
                }
            }
            else if (key == "read_mode") {
                if (!parse_bool(value, read_mode_enabled)) {
                    error = "invalid read_mode value at line " + std::to_string(line_number);
                    return false;
                }
            }
        }
        else if (section == "voice") {
            if (key == "enabled") {
                if (!parse_bool(value, voice_mode_enabled)) {
                    error = "invalid voice enabled value at line " + std::to_string(line_number);
                    return false;
                }
            }
            else if (key == "voice") {
                voice_name = trim(value);
            }
        }
        else if (section == "games") {
            if (key == "tetris_start_level") {
                if (!parse_uint32_raw(value, tetris_start_level)) {
                    error = "invalid tetris_start_level value at line " +
                            std::to_string(line_number);
                    return false;
                }
            }
            else if (key == "tetris_speed") {
                tetris_speed = lowercase(trim(value));
            }
            else if (key == "tetris_left") {
                tetris_key_left = normalize_game_key(value);
            }
            else if (key == "tetris_right") {
                tetris_key_right = normalize_game_key(value);
            }
            else if (key == "tetris_soft_drop") {
                tetris_key_soft_drop = normalize_game_key(value);
            }
            else if (key == "tetris_hard_drop") {
                tetris_key_hard_drop = normalize_game_key(value);
            }
            else if (key == "tetris_rotate_cw") {
                tetris_key_rotate_cw = normalize_game_key(value);
            }
            else if (key == "tetris_rotate_ccw") {
                tetris_key_rotate_ccw = normalize_game_key(value);
            }
            else if (key == "tetris_hold") {
                tetris_key_hold = normalize_game_key(value);
            }
            else if (key == "word_game_preset") {
                word_game_preset = trim(value);
            }
        }
        else if (section == "autobot") {
            if (key == "api_key") {
                groq_api_key = value;
            }
            else if (key == "mode") {
                autobot_mode = lowercase(trim(value));
            }
            else if (key == "content_source") {
                autobot_content_source = lowercase(trim(value));
            }
            else if (key == "requests_per_day") {
                if (!parse_uint32_raw(value, autobot_requests_per_day)) {
                    error = "invalid autobot requests_per_day value at line " +
                            std::to_string(line_number);
                    return false;
                }
            }
            else if (key == "nws_mix_per_day") {
                if (!parse_uint32_raw(value, autobot_nws_mix_per_day)) {
                    error = "invalid autobot nws_mix_per_day value at line " +
                            std::to_string(line_number);
                    return false;
                }
            }
            else if (key == "mix_chatbot") {
                if (!parse_bool(value, autobot_mix_chatbot)) {
                    error = "invalid autobot mix_chatbot value at line " +
                            std::to_string(line_number);
                    return false;
                }
            }
            else if (key == "mix_wiki") {
                if (!parse_bool(value, autobot_mix_wiki)) {
                    error = "invalid autobot mix_wiki value at line " +
                            std::to_string(line_number);
                    return false;
                }
            }
            else if (key == "mix_jokes") {
                if (!parse_bool(value, autobot_mix_jokes)) {
                    error = "invalid autobot mix_jokes value at line " +
                            std::to_string(line_number);
                    return false;
                }
            }
            else if (key == "mix_quotes") {
                if (!parse_bool(value, autobot_mix_quotes)) {
                    error = "invalid autobot mix_quotes value at line " +
                            std::to_string(line_number);
                    return false;
                }
            }
            else if (key == "mix_nws") {
                if (!parse_bool(value, autobot_mix_nws)) {
                    error = "invalid autobot mix_nws value at line " +
                            std::to_string(line_number);
                    return false;
                }
            }
            else if (key == "latitude") {
                autobot_latitude = trim(value);
            }
            else if (key == "longitude") {
                autobot_longitude = trim(value);
            }
            else if (key == "pause_groq") {
                if (!parse_bool(value, autobot_pause_groq)) {
                    error = "invalid autobot pause_groq value at line " +
                            std::to_string(line_number);
                    return false;
                }
            }
            else if (key == "chat_provider") {
                autobot_chat_provider = lowercase(trim(value));
            }
            else if (key == "chat_model") {
                autobot_chat_model = trim(value);
            }
            else if (key == "groq_model") {
                autobot_groq_model = trim(value);
                autobot_groq_model_loaded = true;
            }
            else if (key == "groq_soft_limit") {
                if (!parse_uint32_raw(value, autobot_groq_soft_limit)) {
                    error = "invalid autobot groq_soft_limit value at line " +
                            std::to_string(line_number);
                    return false;
                }
            }
            else if (key == "budget_rev") {
                if (!parse_uint32_raw(value, autobot_budget_rev)) {
                    error = "invalid autobot budget_rev value at line " +
                            std::to_string(line_number);
                    return false;
                }
            }
            else if (key == "pixeljoy_enabled") {
                if (!parse_bool(value, pixeljoy_enabled)) {
                    error = "invalid autobot pixeljoy_enabled value at line " +
                            std::to_string(line_number);
                    return false;
                }
            }
            else if (key == "pixeljoy_address") {
                pixeljoy_address = trim(value);
            }
            else if (key == "pixeljoy_model") {
                pixeljoy_model = autoBotPixelJoyModelId(value);
            }
            else if (key == "pixeljoy_color") {
                pixeljoy_color = autoBotPixelJoyColorId(value);
            }
            else if (key == "pixeljoy_font_size") {
                pixeljoy_font_size = autoBotPixelJoyFontId(value);
            }
            else if (key == "pixeljoy_speed") {
                pixeljoy_speed = autoBotPixelJoySpeedId(value);
            }
            else if (key == "pixeljoy_source") {
                pixeljoy_source = autoBotPixelJoySourceId(value);
            }
            else if (key == "pixeljoy_flip") {
                if (!parse_bool(value, pixeljoy_flip)) {
                    error = "invalid autobot pixeljoy_flip value at line " +
                            std::to_string(line_number);
                    return false;
                }
            }
        }
        else if (section == "storage") {
            if (key == "save_source_images") {
                if (!parse_bool(value, save_source_images)) {
                    error = "invalid save_source_images value at line " +
                            std::to_string(line_number);
                    return false;
                }
            }
            else if (key == "save_generated_images") {
                if (!parse_bool(value, save_generated_images)) {
                    error = "invalid save_generated_images value at line " +
                            std::to_string(line_number);
                    return false;
                }
            }
            else if (key == "chat_history_limit_mb") {
                if (!parse_uint32_raw(value, chat_history_limit_mb)) {
                    error = "invalid chat_history_limit_mb value at line " +
                            std::to_string(line_number);
                    return false;
                }
            }
            else if (key == "generated_storage_warning_mb") {
                if (!parse_uint32_raw(value, generated_storage_warning_mb)) {
                    error = "invalid generated_storage_warning_mb value at line " +
                            std::to_string(line_number);
                    return false;
                }
            }
        }
    }

    if (!is_supported_gemini_model(gemini_model)) {
        gemini_model = std::string(kDefaultGeminiModel);
    }
    if (!is_supported_openai_model(openai_model)) {
        openai_model = std::string(kDefaultOpenAIModel);
    }
    if (!is_supported_meta_model(meta_model)) {
        meta_model = std::string(kDefaultMetaModel);
    }
    if (!is_supported_gemini_chat_model(gemini_chat_model)) {
        gemini_chat_model = std::string(kDefaultGeminiChatModel);
    }
    if (!is_supported_openai_chat_model(openai_chat_model)) {
        openai_chat_model = std::string(kDefaultOpenAIChatModel);
    }
    if (!is_supported_meta_chat_model(meta_chat_model)) {
        meta_chat_model = std::string(kDefaultMetaChatModel);
    }
    if (!is_supported_deepseek_chat_model(deepseek_chat_model)) {
        deepseek_chat_model = std::string(kDefaultDeepSeekChatModel);
    }
    if (!is_supported_deepseek_thinking(deepseek_thinking)) {
        deepseek_thinking = std::string(kDefaultDeepSeekThinking);
    }
    if (!is_supported_voice(voice_name)) {
        voice_name = "auto";
    }
    if (voice_name.empty()) {
        voice_name = "auto";
    }
    if (!chat_provider.empty()) {
        const auto normalized = std::string(chat_provider_to_string(chat_provider_from_string(chat_provider)));
        // Preserve an explicit provider only when it is one of the supported values.
        const bool valid = normalized == chat_provider &&
                           (chat_provider == "gemini" || chat_provider == "openai" ||
                            chat_provider == "meta" || chat_provider == "deepseek");
        chat_provider = valid ? normalized : std::string();
    }

    generation_provider = normalize_provider(generation_provider);
    default_personality = normalize_personality(default_personality);
    chat_font_size = normalize_chat_font_size(chat_font_size);
    chat_color_theme = normalize_chat_color_theme(chat_color_theme);
    chat_reading_scroll_mode = normalize_chat_reading_scroll_mode(chat_reading_scroll_mode);
    chat_reading_scroll_speed = normalize_chat_reading_scroll_speed(chat_reading_scroll_speed);
    camera_filter = std::string(image_filter_id(image_filter_from_id(lowercase(trim(camera_filter)))));
    screensaver_mode = normalize_screensaver_mode(screensaver_mode);
    screensaver_idle_seconds = normalize_screensaver_idle_seconds(screensaver_idle_seconds);
    if (chat_history_limit_mb != 0 &&
        (chat_history_limit_mb < kMinChatHistoryLimitMb || chat_history_limit_mb > kMaxChatHistoryLimitMb)) {
        chat_history_limit_mb = kDefaultChatHistoryLimitMb;
    }
    if (generated_storage_warning_mb > kMaxGeneratedStorageWarningMb) {
        generated_storage_warning_mb = kDefaultGeneratedStorageWarningMb;
    }
    if (tetris_start_level < 1 || tetris_start_level > kTetrisMaxLevel) {
        tetris_start_level = 1;
    }
    if (tetris_speed != "slow" && tetris_speed != "normal" && tetris_speed != "fast") {
        tetris_speed = "normal";
    }
    const auto normalize_key_value = [](std::string& value, std::string_view fallback) {
        const auto normalized = normalize_game_key(value);
        value = normalized.empty() ? std::string(fallback) : normalized;
    };
    normalize_key_value(tetris_key_left, "a");
    normalize_key_value(tetris_key_right, "d");
    normalize_key_value(tetris_key_soft_drop, "s");
    normalize_key_value(tetris_key_hard_drop, "space");
    normalize_key_value(tetris_key_rotate_cw, "w");
    normalize_key_value(tetris_key_rotate_ccw, "q");
    normalize_key_value(tetris_key_hold, "c");
    word_game_preset = normalize_word_game_preset_id(word_game_preset);
    autobot_mode = lowercase(trim(autobot_mode));
    if (!is_supported_autobot_mode(autobot_mode)) {
        autobot_mode = "calm";
    }
    autobot_content_source = lowercase(trim(autobot_content_source));
    if (!is_supported_autobot_content_source(autobot_content_source)) {
        autobot_content_source = "chatbot";
    }
    if (autobot_requests_per_day < 1) {
        autobot_requests_per_day = kAutoBotDefaultRequestsPerDay;
    }
    else if (autobot_requests_per_day > kAutoBotMaxRequestsPerDay) {
        autobot_requests_per_day = kAutoBotMaxRequestsPerDay;
    }
    if (autobot_nws_mix_per_day > kAutoBotMaxNwsMixPerDay) {
        autobot_nws_mix_per_day = kAutoBotMaxNwsMixPerDay;
    }
    if (autobot_budget_rev < 1) {
        if (autobot_requests_per_day == kAutoBotLegacyFreeRequestsPerDay) {
            autobot_requests_per_day = kAutoBotDefaultRequestsPerDay;
        }
        autobot_budget_rev = 1;
    }
    if (autobot_nws_mix_per_day > autobot_requests_per_day) {
        autobot_nws_mix_per_day = autobot_requests_per_day;
    }
    autobot_groq_model = normalize_autobot_groq_model(autobot_groq_model);
    if (autobot_groq_soft_limit < kAutoBotMinGroqSoftLimit) {
        autobot_groq_soft_limit = kAutoBotMinGroqSoftLimit;
    }
    else if (autobot_groq_soft_limit > kAutoBotMaxGroqSoftLimit) {
        autobot_groq_soft_limit = kAutoBotMaxGroqSoftLimit;
    }
    autobot_chat_provider = lowercase(trim(autobot_chat_provider));
    if (!is_supported_autobot_chat_provider(autobot_chat_provider)) {
        autobot_chat_provider = std::string(kAutoBotGroqProvider);
    }
    autobot_chat_model = normalize_autobot_chat_model(autobot_chat_provider,
                                                      autobot_chat_model);
    pixeljoy_address = trim(pixeljoy_address);
    pixeljoy_model = autoBotPixelJoyModelId(pixeljoy_model);
    pixeljoy_color = autoBotPixelJoyColorId(pixeljoy_color);
    pixeljoy_font_size = autoBotPixelJoyFontId(pixeljoy_font_size);
    pixeljoy_speed = autoBotPixelJoySpeedId(pixeljoy_speed);
    pixeljoy_source = autoBotPixelJoySourceId(pixeljoy_source);
    if (autobot_chat_provider == "groq") {
        if (!autobot_groq_model_loaded &&
            is_supported_autobot_groq_model(autobot_chat_model)) {
            autobot_groq_model = autobot_chat_model;
        }
        else if (autobot_groq_model_loaded) {
            autobot_chat_model = autobot_groq_model;
        }
    }
    std::string normalized_coordinate;
    if (!parseAutoBotCoordinate(autobot_latitude, -90.0f, 90.0f, normalized_coordinate)) {
        normalized_coordinate.clear();
    }
    autobot_latitude = normalized_coordinate;
    if (!parseAutoBotCoordinate(autobot_longitude, -180.0f, 180.0f, normalized_coordinate)) {
        normalized_coordinate.clear();
    }
    autobot_longitude = normalized_coordinate;

    return true;
}

bool Settings::save(const std::filesystem::path& path, std::string& error) const {
    error.clear();

    const auto parent = path.parent_path();
    if (!parent.empty()) {
        std::error_code filesystem_error;
        std::filesystem::create_directories(parent, filesystem_error);
        if (filesystem_error) {
            error = "could not create parent directory: " + filesystem_error.message();
            return false;
        }
    }

    const std::string gemini_model_to_save = is_supported_gemini_model(gemini_model)
                                                 ? gemini_model
                                                 : std::string(kDefaultGeminiModel);
    const std::string openai_model_to_save = is_supported_openai_model(openai_model)
                                                 ? openai_model
                                                 : std::string(kDefaultOpenAIModel);
    const std::string meta_model_to_save = is_supported_meta_model(meta_model)
                                               ? meta_model
                                               : std::string(kDefaultMetaModel);
    const std::string gemini_chat_model_to_save = is_supported_gemini_chat_model(gemini_chat_model)
                                                      ? gemini_chat_model
                                                      : std::string(kDefaultGeminiChatModel);
    const std::string openai_chat_model_to_save = is_supported_openai_chat_model(openai_chat_model)
                                                      ? openai_chat_model
                                                      : std::string(kDefaultOpenAIChatModel);
    const std::string meta_chat_model_to_save = is_supported_meta_chat_model(meta_chat_model)
                                                    ? meta_chat_model
                                                    : std::string(kDefaultMetaChatModel);
    const std::string deepseek_chat_model_to_save = is_supported_deepseek_chat_model(deepseek_chat_model)
                                                        ? deepseek_chat_model
                                                        : std::string(kDefaultDeepSeekChatModel);
    const std::string deepseek_thinking_to_save = is_supported_deepseek_thinking(deepseek_thinking)
                                                      ? deepseek_thinking
                                                      : std::string(kDefaultDeepSeekThinking);

    std::ofstream output(path, std::ios::trunc);
    if (!output) {
        error = "could not open settings file for writing";
        return false;
    }

    output << "[gemini]\n";
    output << "api_key=" << gemini_api_key << '\n';
    output << "model=" << gemini_model_to_save << '\n';
    output << "chat_model=" << gemini_chat_model_to_save << "\n\n";

    output << "[openai]\n";
    output << "api_key=" << openai_api_key << '\n';
    output << "model=" << openai_model_to_save << '\n';
    output << "chat_model=" << openai_chat_model_to_save << "\n\n";

    output << "[meta]\n";
    output << "api_key=" << meta_api_key << '\n';
    output << "model=" << meta_model_to_save << '\n';
    output << "chat_model=" << meta_chat_model_to_save << "\n\n";

    output << "[deepseek]\n";
    output << "api_key=" << deepseek_api_key << '\n';
    output << "chat_model=" << deepseek_chat_model_to_save << '\n';
    output << "thinking_mode=" << deepseek_thinking_to_save << "\n\n";

    const auto autobot_mode_to_save = is_supported_autobot_mode(lowercase(trim(autobot_mode)))
                                          ? lowercase(trim(autobot_mode))
                                          : std::string("calm");
    const auto autobot_source_to_save =
        is_supported_autobot_content_source(lowercase(trim(autobot_content_source)))
            ? lowercase(trim(autobot_content_source))
            : std::string("chatbot");
    const auto autobot_provider_to_save =
        is_supported_autobot_chat_provider(lowercase(trim(autobot_chat_provider)))
            ? lowercase(trim(autobot_chat_provider))
            : std::string(kAutoBotGroqProvider);
    std::uint32_t autobot_requests_to_save = autobot_requests_per_day;
    if (autobot_requests_to_save < 1) {
        autobot_requests_to_save = kAutoBotDefaultRequestsPerDay;
    }
    else if (autobot_requests_to_save > kAutoBotMaxRequestsPerDay) {
        autobot_requests_to_save = kAutoBotMaxRequestsPerDay;
    }
    std::uint32_t autobot_nws_to_save = autobot_nws_mix_per_day;
    if (autobot_nws_to_save > kAutoBotMaxNwsMixPerDay) {
        autobot_nws_to_save = kAutoBotMaxNwsMixPerDay;
    }
    if (autobot_nws_to_save > autobot_requests_to_save) {
        autobot_nws_to_save = autobot_requests_to_save;
    }
    std::string latitude_to_save;
    std::string longitude_to_save;
    if (!parseAutoBotCoordinate(autobot_latitude, -90.0f, 90.0f, latitude_to_save)) {
        latitude_to_save.clear();
    }
    if (!parseAutoBotCoordinate(autobot_longitude, -180.0f, 180.0f, longitude_to_save)) {
        longitude_to_save.clear();
    }

    output << "[autobot]\n";
    output << "api_key=" << groq_api_key << '\n';
    output << "mode=" << autobot_mode_to_save << '\n';
    output << "content_source=" << autobot_source_to_save << '\n';
    output << "requests_per_day=" << autobot_requests_to_save << '\n';
    output << "nws_mix_per_day=" << autobot_nws_to_save << '\n';
    output << "mix_chatbot=" << (autobot_mix_chatbot ? "yes" : "no") << '\n';
    output << "mix_wiki=" << (autobot_mix_wiki ? "yes" : "no") << '\n';
    output << "mix_jokes=" << (autobot_mix_jokes ? "yes" : "no") << '\n';
    output << "mix_quotes=" << (autobot_mix_quotes ? "yes" : "no") << '\n';
    output << "mix_nws=" << (autobot_mix_nws ? "yes" : "no") << '\n';
    output << "latitude=" << latitude_to_save << '\n';
    output << "longitude=" << longitude_to_save << '\n';
    output << "pause_groq=" << (autobot_pause_groq ? "yes" : "no") << '\n';
    output << "groq_model=" << normalize_autobot_groq_model(autobot_groq_model) << '\n';
    output << "groq_soft_limit=" << std::clamp<std::uint32_t>(
        autobot_groq_soft_limit, kAutoBotMinGroqSoftLimit, kAutoBotMaxGroqSoftLimit) << '\n';
    output << "budget_rev=1\n";
    output << "pixeljoy_enabled=" << (pixeljoy_enabled ? "yes" : "no") << '\n';
    output << "pixeljoy_address=" << pixeljoy_address << '\n';
    output << "pixeljoy_model=" << autoBotPixelJoyModelId(pixeljoy_model) << '\n';
    output << "pixeljoy_color=" << autoBotPixelJoyColorId(pixeljoy_color) << '\n';
    output << "pixeljoy_font_size=" << autoBotPixelJoyFontId(pixeljoy_font_size) << '\n';
    output << "pixeljoy_speed=" << autoBotPixelJoySpeedId(pixeljoy_speed) << '\n';
    output << "pixeljoy_source=" << autoBotPixelJoySourceId(pixeljoy_source) << '\n';
    output << "pixeljoy_flip=" << (pixeljoy_flip ? "yes" : "no") << '\n';
    output << "chat_provider=" << autobot_provider_to_save << '\n';
    output << "chat_model="
           << normalize_autobot_chat_model(autobot_provider_to_save, autobot_chat_model) << "\n\n";

    output << "[chat]\n";
    output << "provider=" << chat_provider << '\n';
    output << "font_size=" << normalize_chat_font_size(chat_font_size) << '\n';
    output << "color_theme=" << normalize_chat_color_theme(chat_color_theme) << '\n';
    output << "reading_view=" << (chat_reading_view ? "yes" : "no") << '\n';
    output << "reading_scroll_mode=" << normalize_chat_reading_scroll_mode(chat_reading_scroll_mode) << '\n';
    output << "reading_scroll_speed=" << normalize_chat_reading_scroll_speed(chat_reading_scroll_speed) << "\n\n";

    output << "[generation]\n";
    output << "provider=" << normalize_provider(generation_provider) << '\n';
    output << "default_personality=" << normalize_personality(default_personality) << '\n';
    output << "custom_personality_prompt=" << escape_multiline(custom_personality_prompt) << '\n';
    output << "allow_text_only_generation=" << (allow_text_only_generation ? "yes" : "no")
           << "\n\n";

    output << "[voice]\n";
    output << "enabled=" << (voice_mode_enabled ? "yes" : "no") << '\n';
    output << "voice=" << (is_supported_voice(voice_name) ? voice_name : std::string("auto")) << "\n\n";

    output << "[ui]\n";
    output << "preview_refresh_interval_ms=" << (preview_refresh_interval_ms == 0 ? kDefaultPreviewRefreshIntervalMs
                                                                                  : preview_refresh_interval_ms)
           << "\n";
    output << "camera_filter=" << image_filter_id(image_filter_from_id(camera_filter)) << "\n";
    output << "screensaver_mode=" << normalize_screensaver_mode(screensaver_mode) << "\n";
    output << "screensaver_idle_seconds=" << normalize_screensaver_idle_seconds(screensaver_idle_seconds)
           << "\n";
    output << "read_mode=" << (read_mode_enabled ? "yes" : "no") << "\n\n";

    output << "[games]\n";
    output << "tetris_start_level=" << tetris_start_level << '\n';
    output << "tetris_speed=" << tetris_speed << '\n';
    output << "tetris_left=" << normalize_game_key(tetris_key_left) << '\n';
    output << "tetris_right=" << normalize_game_key(tetris_key_right) << '\n';
    output << "tetris_soft_drop=" << normalize_game_key(tetris_key_soft_drop) << '\n';
    output << "tetris_hard_drop=" << normalize_game_key(tetris_key_hard_drop) << '\n';
    output << "tetris_rotate_cw=" << normalize_game_key(tetris_key_rotate_cw) << '\n';
    output << "tetris_rotate_ccw=" << normalize_game_key(tetris_key_rotate_ccw) << '\n';
    output << "tetris_hold=" << normalize_game_key(tetris_key_hold) << '\n';
    output << "word_game_preset=" << normalize_word_game_preset_id(word_game_preset) << "\n\n";

    output << "[storage]\n";
    output << "save_source_images=" << (save_source_images ? "yes" : "no") << '\n';
    output << "save_generated_images=" << (save_generated_images ? "yes" : "no") << '\n';
    output << "chat_history_limit_mb=" << chat_history_limit_mb << '\n';
    output << "generated_storage_warning_mb=" << generated_storage_warning_mb << '\n';

    if (!output) {
        error = "failed while writing settings file";
        return false;
    }

    return true;
}

} // namespace app
