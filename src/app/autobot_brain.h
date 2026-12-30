/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include "../platform/autobot_store.h"
#include "settings.h"

#include <cstddef>
#include <cstdint>
#include <ctime>
#include <string>
#include <string_view>

namespace app {

struct AutoBotPromptContext {
    std::time_t now{0};
    bool time_valid{false};
    std::uint32_t uptime_seconds{0};
    bool first_of_boot{false};
    bool wifi_connected{false};
    int wifi_rssi{0};
    std::uint32_t free_memory_bytes{0};
    std::string weather_line;
    std::string question_line;
    std::string content_prompt;
    bool content_mode{false};
    bool content_is_nws{false};
};

struct AutoBotThoughtReply {
    bool ok{false};
    std::string thought;
    std::string mood;
    std::string wonder;
};

std::string autobot_clean_ascii(std::string_view raw, std::size_t max_chars = 0);
std::string autobot_pick_category(platform::autobot::Memory& memory);
std::string autobot_fallback_mood(std::string_view category);

std::string build_autobot_thought_prompt(const Settings& settings,
                                         const platform::autobot::Memory& memory,
                                         std::string_view category,
                                         const AutoBotPromptContext& context);

AutoBotThoughtReply parse_autobot_thought_reply(std::string_view content,
                                                std::string_view category);

} // namespace app
