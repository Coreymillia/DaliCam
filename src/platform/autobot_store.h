/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace platform::autobot {

inline constexpr std::size_t kRecentThoughtLimit = 3;
inline constexpr std::size_t kHistoryLimit = 12;
inline constexpr std::size_t kChatHistoryLimit = 8;
inline constexpr std::size_t kMaxThoughtChars = 360;
inline constexpr std::size_t kMaxWonderChars = 90;
inline constexpr std::size_t kMaxWonders = 3;
inline constexpr std::uint32_t kWonderTtlThoughts = 10;
inline constexpr std::size_t kTriviaCategoryCount = 5;

struct Memory {
    std::uint32_t birth_epoch{0};
    std::uint32_t boot_count{0};
    std::uint32_t last_thought_epoch{0};
    std::uint32_t total_thoughts{0};
    std::string mood;
    std::string last_category;

    // Newest first, capped at kRecentThoughtLimit.
    std::vector<std::string> recent_thoughts;
    std::vector<std::string> wonders;
    std::vector<std::uint32_t> wonder_added_at;

    // UTC-day quota state.
    std::uint32_t day_key{0};
    std::uint32_t day_count{0};
    std::uint32_t quota_epoch{0};
    std::uint32_t pending_touches{0};
};

struct HistoryEntry {
    std::uint32_t epoch{0};
    std::string mood;
    std::string text;
};

struct ChatMessage {
    std::string role;
    std::string content;
};

struct ChatState {
    std::vector<ChatMessage> messages;
    bool thread_open{false};
    bool thread_waiting{false};
    std::string thread_topic;
    std::uint32_t thread_at{0};
};

struct TriviaState {
    bool have_question{false};
    bool answered{false};
    std::uint8_t category{0};
    std::int8_t answer{-1};
    std::int8_t selected{-1};
    std::string question;
    std::string options[4];
    std::string why;
    std::uint16_t asked{0};
    std::uint16_t correct{0};
    std::uint16_t streak{0};
    std::uint16_t best_streak{0};
    std::uint8_t last_category{255};
    std::uint8_t session_category{0};
};

struct WeatherCache {
    bool valid{false};
    bool has_alerts{false};
    std::string alert_summary;
    std::string period_name;
    std::string short_forecast;
    std::string temperature;
    std::string wind;
    std::string icon_kind;
    std::string next_name;
    std::string next_short;
    std::string next_temperature;
    std::string forecast_url;
    std::string latitude;
    std::string longitude;
    std::uint32_t fetched_epoch{0};
};

std::filesystem::path root_from_settings_path(const std::filesystem::path& settings_path);
std::filesystem::path memory_file(const std::filesystem::path& root);
std::filesystem::path history_file(const std::filesystem::path& root);
std::filesystem::path chat_file(const std::filesystem::path& root);
std::filesystem::path trivia_file(const std::filesystem::path& root);
std::filesystem::path weather_file(const std::filesystem::path& root);

bool ensure_directories(const std::filesystem::path& root, std::string& error);

bool load_memory(const std::filesystem::path& root, Memory& memory, std::string& error);
bool save_memory(const std::filesystem::path& root, const Memory& memory, std::string& error);
bool load_history(const std::filesystem::path& root,
                  std::vector<HistoryEntry>& history,
                  std::string& error);
bool save_history(const std::filesystem::path& root,
                  const std::vector<HistoryEntry>& history,
                  std::string& error);
bool load_chat(const std::filesystem::path& root, ChatState& chat, std::string& error);
bool save_chat(const std::filesystem::path& root, const ChatState& chat, std::string& error);
bool load_trivia(const std::filesystem::path& root, TriviaState& trivia, std::string& error);
bool save_trivia(const std::filesystem::path& root,
                 const TriviaState& trivia,
                 std::string& error);
bool load_weather(const std::filesystem::path& root,
                  WeatherCache& weather,
                  std::string& error);
bool save_weather(const std::filesystem::path& root,
                  const WeatherCache& weather,
                  std::string& error);

void clear_quota(Memory& memory);
void clear_chat(ChatState& chat);
void reset_trivia(TriviaState& trivia);

} // namespace platform::autobot
