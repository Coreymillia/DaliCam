/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include "../platform/autobot_store.h"

#include <array>
#include <cstdint>
#include <string>
#include <string_view>

namespace app {

inline constexpr std::array<std::string_view, 5> kAutoBotTriviaCategoryNames = {{
    "SCIENCE",
    "HISTORY",
    "GEOGRAPHY",
    "MATH",
    "WORDS",
}};

const char* autobot_trivia_category_name(std::uint8_t category);

std::string build_autobot_trivia_prompt(const platform::autobot::TriviaState& trivia,
                                        std::uint8_t category);

struct AutoBotTriviaParseResult {
    bool ok{false};
    std::string error;
    std::uint8_t category{0};
    std::int8_t answer{-1};
    std::string question;
    std::array<std::string, 4> options;
    std::string why;
};

AutoBotTriviaParseResult parse_autobot_trivia_reply(std::string_view content,
                                                    std::uint8_t expected_category);

} // namespace app
