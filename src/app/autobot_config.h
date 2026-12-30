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
inline constexpr std::uint32_t kAutoBotDefaultRequestsPerDay = 100;
inline constexpr std::uint32_t kAutoBotFreeRequestsPerDay = 100;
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
