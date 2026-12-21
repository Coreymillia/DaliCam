/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace platform::chat {

struct Personality {
    std::string id;
    std::string name;
    std::string prompt;
};

struct Message {
    std::string role;
    std::string content;
    std::string created_at;
    std::string image_file;
    std::string image_prompt;
    std::string image_error;
};

struct Session {
    std::string id;
    std::string title;
    std::string preset_id;
    std::string created_at;
    std::string updated_at;
    std::string source_image;
    std::vector<Message> messages;
};

struct SessionSummary {
    std::string id;
    std::string title;
    std::string preset_id;
    std::string created_at;
    std::string updated_at;
    std::size_t message_count{0};
};

struct State {
    std::string selected_personality_id;
    std::string selected_session_id;
    std::string selected_game_session_id;
};

inline constexpr std::size_t kMaxSessions = 10;
inline constexpr std::uintmax_t kMaxHistoryBytes = 1024ull * 1024ull * 1024ull;

inline std::uintmax_t history_limit_bytes(std::uint32_t limit_mb) {
    return limit_mb == 0 ? 0ull : static_cast<std::uintmax_t>(limit_mb) * 1024ull * 1024ull;
}

std::filesystem::path root_from_settings_path(const std::filesystem::path& settings_path);
std::filesystem::path sessions_dir(const std::filesystem::path& root);
bool ensure_directories(const std::filesystem::path& root, std::string& error);

std::vector<Personality> load_personalities(const std::filesystem::path& root, std::string& error);
bool save_personalities(const std::filesystem::path& root,
                        const std::vector<Personality>& personalities,
                        std::string& error);

State load_state(const std::filesystem::path& root, std::string& error);
bool save_state(const std::filesystem::path& root, const State& state, std::string& error);

std::string make_session_id();
std::string make_message_timestamp();
std::string make_session_title(std::string_view text);

std::vector<SessionSummary> list_sessions(const std::filesystem::path& root, std::string& error);
std::optional<Session> load_session(const std::filesystem::path& root,
                                    std::string_view id,
                                    std::string& error);
bool save_session(const std::filesystem::path& root,
                  const Session& session,
                  std::string& error,
                  std::uintmax_t max_history_bytes = kMaxHistoryBytes);
bool prune_sessions(const std::filesystem::path& root,
                    std::string_view keep_id,
                    std::uintmax_t max_history_bytes,
                    std::string& error);
bool delete_session(const std::filesystem::path& root, std::string_view id, std::string& error);

} // namespace platform::chat
