/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace platform::listings {

struct Personality {
    std::string id;
    std::string name;
    std::string prompt;
};

struct State {
    std::string selected_personality_id;
    std::string custom_instructions;
    std::string active_image_filename;
    std::string active_image_original_name;
    std::string active_image_mime_type;
    std::string active_image_created_at;
    std::string last_draft;
    std::string last_draft_at;
    std::string last_draft_personality_id;
    std::string last_draft_seller_notes;
    bool deepseek_enabled{false};
    std::string deepseek_thinking{"off"};
    std::string daily_upload_date;
    std::uint64_t daily_upload_count{0};
};

std::filesystem::path root_from_settings_path(const std::filesystem::path& settings_path);
std::filesystem::path uploads_dir(const std::filesystem::path& root);

bool ensure_directories(const std::filesystem::path& root, std::string& error);
std::vector<Personality> load_personalities(const std::filesystem::path& root, std::string& error);
bool save_personalities(const std::filesystem::path& root,
                        const std::vector<Personality>& personalities,
                        std::string& error);
State load_state(const std::filesystem::path& root, std::string& error);
bool save_state(const std::filesystem::path& root, const State& state, std::string& error);

} // namespace platform::listings
