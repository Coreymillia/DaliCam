/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <string>
#include <string_view>

namespace app {

inline constexpr std::string_view kAutoBotGroqEndpoint =
    "https://api.groq.com/openai/v1/chat/completions";
inline constexpr std::string_view kAutoBotGroqModel = "openai/gpt-oss-20b";
inline constexpr std::string_view kAutoBotGroqProvider = "groq";

struct AutoBotGroqModelInfo {
    std::string_view id;
    std::string_view name;
    std::string_view label;
    bool gpt_oss;
};

// Groq free tier provides separate request quotas per model (observed 100/day
// per model). AutoBot prefers the selected model, then fails over through the
// remaining models when a model reaches its switch cap or returns HTTP 429.
inline constexpr std::array<AutoBotGroqModelInfo, 3> kAutoBotGroqModels = {{
    {"openai/gpt-oss-20b", "gpt-oss-20b", "GPT-OSS 20B", true},
    {"openai/gpt-oss-120b", "gpt-oss-120b", "GPT-OSS 120B", true},
    {"qwen/qwen3.8-27b", "qwen3.8-27b", "QWEN3.8 27B", false},
}};
inline constexpr std::size_t kAutoBotGroqModelCount = kAutoBotGroqModels.size();
inline constexpr std::uint16_t kAutoBotGroqDailyLimit = 100;
inline constexpr std::uint16_t kAutoBotDefaultGroqSoftLimit = 90;
inline constexpr std::uint16_t kAutoBotMinGroqSoftLimit = 10;
inline constexpr std::uint16_t kAutoBotMaxGroqSoftLimit = 100;
inline constexpr std::uint32_t kAutoBotDefaultRequestsPerDay = 300;
inline constexpr std::uint32_t kAutoBotFreeRequestsPerDay = 300;
inline constexpr std::uint32_t kAutoBotLegacyFreeRequestsPerDay = 100;
inline constexpr std::uint32_t kAutoBotMaxRequestsPerDay = 100000;
inline constexpr std::uint32_t kAutoBotDefaultNwsMixPerDay = 2;
inline constexpr std::uint32_t kAutoBotMaxNwsMixPerDay = 1000;
inline constexpr int kAutoBotRequestTokenCap = 2000;
inline constexpr int kAutoBotThoughtMaxCompletionTokens = 512;
inline constexpr int kAutoBotChatMaxCompletionTokens = 320;
inline constexpr int kAutoBotTriviaMaxCompletionTokens = 360;

inline constexpr std::array<std::string_view, 3> kAutoBotModeIds = {{
    "calm",
    "scene",
    "trivia",
}};
inline constexpr std::array<std::string_view, 3> kAutoBotModeLabels = {{
    "Calm",
    "Scene",
    "Trivia",
}};
inline constexpr std::array<std::string_view, 6> kAutoBotContentSourceIds = {{
    "chatbot",
    "wiki",
    "jokes",
    "quotes",
    "mix",
    "nws",
}};
inline constexpr std::array<std::string_view, 6> kAutoBotContentSourceLabels = {{
    "Chatbot",
    "Wiki",
    "Jokes",
    "Quotes",
    "Mix",
    "NWS",
}};
inline constexpr std::array<std::string_view, 5> kAutoBotChatProviderIds = {{
    "groq",
    "gemini",
    "openai",
    "meta",
    "deepseek",
}};
inline constexpr std::array<std::string_view, 5> kAutoBotChatProviderLabels = {{
    "Groq",
    "Gemini",
    "OpenAI",
    "Meta",
    "DeepSeek",
}};

inline std::string autoBotTrim(std::string value) {
    const auto not_space = [](unsigned char ch) { return !std::isspace(ch); };
    value.erase(value.begin(), std::find_if(value.begin(), value.end(), not_space));
    value.erase(std::find_if(value.rbegin(), value.rend(), not_space).base(), value.end());
    return value;
}

inline std::size_t autoBotGroqModelIndex(std::string_view id) {
    const auto normalized = autoBotTrim(std::string(id));
    for (std::size_t index = 0; index < kAutoBotGroqModels.size(); ++index) {
        if (kAutoBotGroqModels[index].id == normalized) {
            return index;
        }
    }
    return 0;
}

inline std::string autoBotNormalizeGroqModel(std::string_view id) {
    const auto normalized = autoBotTrim(std::string(id));
    for (const auto& model : kAutoBotGroqModels) {
        if (model.id == normalized) {
            return std::string(model.id);
        }
    }
    return std::string(kAutoBotGroqModel);
}

inline bool parseAutoBotCoordinate(std::string_view value,
                                  float minimum,
                                  float maximum,
                                  std::string& normalized) {
    normalized = autoBotTrim(std::string(value));
    if (normalized.empty()) {
        return true;
    }
    char* end = nullptr;
    const float parsed = std::strtof(normalized.c_str(), &end);
    if (end == normalized.c_str() || *end != '\0' || !std::isfinite(parsed) ||
        parsed < minimum || parsed > maximum) {
        return false;
    }
    return true;
}

} // namespace app
