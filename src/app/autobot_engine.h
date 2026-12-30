/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include "../platform/autobot_store.h"
#include "autobot_config.h"
#include "paths.h"
#include "settings.h"

#include <atomic>
#include <cstdint>
#include <ctime>
#include <string>
#include <string_view>
#include <vector>

namespace app {

struct AutoBotSnapshot {
    platform::autobot::Memory memory;
    std::vector<platform::autobot::HistoryEntry> history;
    platform::autobot::WeatherCache weather;
    platform::autobot::TriviaState trivia;
    platform::autobot::ChatState chat;
};

struct AutoBotGenerationResult {
    enum class Status {
        Ok,
        SkippedPaused,
        SkippedNoKey,
        SkippedQuota,
        Failed,
        Cancelled,
    };

    Status status{Status::Failed};
    std::string thought;
    std::string mood;
    std::string wonder;
    std::string error;
    std::string content_source;
    int http_code{0};
    std::uint32_t day_count{0};
    platform::autobot::WeatherCache weather;
};

struct AutoBotTriviaResult {
    enum class Status {
        Ok,
        SkippedPaused,
        SkippedNoKey,
        SkippedQuota,
        Failed,
        Cancelled,
    };

    Status status{Status::Failed};
    std::string error;
    int http_code{0};
    std::uint32_t day_count{0};
    platform::autobot::TriviaState trivia;
};

struct AutoBotChatResult {
    enum class Status {
        Ok,
        SkippedPaused,
        SkippedNoKey,
        SkippedQuota,
        Failed,
        Cancelled,
    };

    Status status{Status::Failed};
    std::string reply;
    std::string error;
    int http_code{0};
    std::uint32_t day_count{0};
    platform::autobot::ChatState chat;
};

AutoBotChatResult send_autobot_chat_request(const Settings& settings,
                                            const Paths& paths,
                                            platform::autobot::Memory& memory,
                                            platform::autobot::ChatState& chat,
                                            std::string_view user_text,
                                            const std::atomic_bool* cancelled = nullptr);

class AutoBotEngine {
public:
    AutoBotEngine(const Paths& paths, const Settings& settings);

    AutoBotSnapshot snapshot() const;

    AutoBotGenerationResult generate_thought(const std::atomic_bool& cancelled);
    AutoBotTriviaResult generate_trivia(std::uint8_t category,
                                        const std::atomic_bool& cancelled);
    AutoBotChatResult generate_chat(std::string_view user_text,
                                    const std::atomic_bool& cancelled);

    // Delay before the next automatic thought attempt.
    std::uint32_t next_delay_seconds(std::time_t now,
                                     const AutoBotGenerationResult& result) const;

private:
    void load_state();
    void save_memory();
    void save_history();
    void save_weather();
    void maybe_refresh_weather(std::time_t now);

    Paths paths_;
    Settings settings_;
    platform::autobot::Memory memory_;
    std::vector<platform::autobot::HistoryEntry> history_;
    platform::autobot::ChatState chat_;
    platform::autobot::TriviaState trivia_;
    platform::autobot::WeatherCache weather_;
    std::time_t session_start_{0};
    std::uint32_t weather_last_attempt_epoch_{0};
    bool first_of_boot_{true};
};

} // namespace app
