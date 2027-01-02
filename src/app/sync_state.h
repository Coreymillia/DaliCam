/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include "paths.h"

#include <algorithm>
#include <chrono>
#include <cctype>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>
#include <utility>

namespace app {

struct SyncState {
    std::string mode;
    std::string latest_source;
    std::string latest_filename;
    std::string selected_source;
    std::string selected_filename;
    bool selection_cleared{false};
    std::int64_t updated_at_ms{0};
};

inline std::int64_t current_unix_time_ms() {
    using namespace std::chrono;
    return duration_cast<milliseconds>(system_clock::now().time_since_epoch()).count();
}

inline std::string source_key_for_path(const Paths& paths, const std::filesystem::path& path) {
    const auto parent = path.parent_path();
    if (parent == paths.camera_dir()) {
        return "camera";
    }
    if (parent == paths.generated_dir()) {
        return "generated";
    }
    if (parent == paths.uploads_dir()) {
        return "uploads";
    }
    return {};
}

inline std::optional<std::filesystem::path> resolve_sync_image_path(std::string_view source,
                                                                    std::string_view filename,
                                                                    const Paths& paths) {
    if (source.empty() || filename.empty()) {
        return std::nullopt;
    }

    const std::filesystem::path base = [&]() {
        if (source == "camera") {
            return paths.camera_dir();
        }
        if (source == "generated") {
            return paths.generated_dir();
        }
        if (source == "uploads") {
            return paths.uploads_dir();
        }
        return std::filesystem::path{};
    }();

    if (base.empty()) {
        return std::nullopt;
    }

    return base / filename;
}

namespace detail {

inline std::string trim(std::string value) {
    auto not_space = [](unsigned char ch) {
        return !std::isspace(ch);
    };

    value.erase(value.begin(), std::find_if(value.begin(), value.end(), not_space));
    value.erase(std::find_if(value.rbegin(), value.rend(), not_space).base(), value.end());
    return value;
}

inline std::optional<std::pair<std::string, std::string>> parse_line(std::string_view line) {
    const auto equals = line.find('=');
    if (equals == std::string_view::npos) {
        return std::nullopt;
    }

    auto key = trim(std::string(line.substr(0, equals)));
    auto value = trim(std::string(line.substr(equals + 1)));
    if (key.empty()) {
        return std::nullopt;
    }
    return std::make_pair(std::move(key), std::move(value));
}

} // namespace detail

inline bool load_sync_state(const std::filesystem::path& path, SyncState& state, std::string& error) {
    error.clear();
    state = SyncState{};

    std::error_code filesystem_error;
    if (!std::filesystem::exists(path, filesystem_error) || filesystem_error) {
        return false;
    }

    std::ifstream input(path);
    if (!input) {
        error = "could not open sync state file for reading";
        return false;
    }

    std::string line;
    while (std::getline(input, line)) {
        if (line.empty() || line.front() == '#') {
            continue;
        }

        const auto parsed = detail::parse_line(line);
        if (!parsed) {
            continue;
        }

        const auto& [key, value] = *parsed;
        if (key == "mode") {
            state.mode = value;
        }
        else if (key == "latest_source") {
            state.latest_source = value;
        }
        else if (key == "latest_filename") {
            state.latest_filename = value;
        }
        else if (key == "selected_source") {
            state.selected_source = value;
        }
        else if (key == "selected_filename") {
            state.selected_filename = value;
        }
        else if (key == "selection_cleared") {
            state.selection_cleared = value == "yes" || value == "true" || value == "1";
        }
        else if (key == "updated_at_ms") {
            try {
                state.updated_at_ms = std::stoll(value);
            }
            catch (...) {
                state.updated_at_ms = 0;
            }
        }
    }

    return true;
}

inline bool save_sync_state(const std::filesystem::path& path, const SyncState& state, std::string& error) {
    error.clear();

    const auto parent = path.parent_path();
    if (!parent.empty()) {
        std::error_code filesystem_error;
        std::filesystem::create_directories(parent, filesystem_error);
        if (filesystem_error) {
            error = "could not create sync state directory: " + filesystem_error.message();
            return false;
        }
    }

    std::ofstream output(path, std::ios::trunc);
    if (!output) {
        error = "could not open sync state file for writing";
        return false;
    }

    output << "mode=" << state.mode << '\n'
           << "latest_source=" << state.latest_source << '\n'
           << "latest_filename=" << state.latest_filename << '\n'
           << "selected_source=" << state.selected_source << '\n'
           << "selected_filename=" << state.selected_filename << '\n'
           << "selection_cleared=" << (state.selection_cleared ? "yes" : "no") << '\n'
           << "updated_at_ms=" << state.updated_at_ms << '\n';

    if (!output) {
        error = "failed while writing sync state file";
        return false;
    }

    return true;
}

} // namespace app
