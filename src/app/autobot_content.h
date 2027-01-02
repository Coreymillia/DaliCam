/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include "../platform/autobot_store.h"
#include "autobot_config.h"

#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>

namespace app {

struct AutoBotContentItem {
    std::string kind;
    std::string title;
    std::string text;
    std::string author;
    std::string author_info;
    std::string url;
};

struct AutoBotMixOptions {
    bool chatbot{true};
    bool wiki{true};
    bool jokes{true};
    bool quotes{true};
    bool nws{true};
};

// Resolves MIX into one of the fetchable/chatbot/NWS sources using the same
// daily budget/NWS-per-day pacing model as CYD-Existence.
std::string resolve_autobot_content_source(std::string_view configured,
                                           std::uint32_t requests_per_day,
                                           std::uint32_t nws_mix_per_day,
                                           AutoBotMixOptions options = {});

// Fetches a free external content item for wiki/jokes/quotes.
bool fetch_autobot_content(std::string_view source,
                           const std::filesystem::path& temp_dir,
                           AutoBotContentItem& item,
                           std::string& error);

std::string autobot_content_prompt_block(const AutoBotContentItem& item);
std::string autobot_weather_prompt_block(const platform::autobot::WeatherCache& weather);

// Free NWS API helpers (no API key; US coordinates only).
bool fetch_autobot_nws_forecast(std::string_view latitude,
                                std::string_view longitude,
                                const std::filesystem::path& temp_dir,
                                platform::autobot::WeatherCache& cache,
                                std::string& error);
bool fetch_autobot_nws_alerts(std::string_view latitude,
                              std::string_view longitude,
                              const std::filesystem::path& temp_dir,
                              platform::autobot::WeatherCache& cache,
                              std::string& error);
bool refresh_autobot_weather(std::string_view latitude,
                             std::string_view longitude,
                             const std::filesystem::path& temp_dir,
                             platform::autobot::WeatherCache& cache,
                             std::string& error);

} // namespace app
