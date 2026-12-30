/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#include "autobot_groq_quota.h"

#include "autobot_quota.h"

#include <algorithm>
#include <cctype>
#include <fstream>
#include <sstream>
#include <string>
#include <unordered_map>

namespace app::autobot_groq_quota {
namespace {

std::string trim(std::string value) {
    const auto not_space = [](unsigned char ch) { return !std::isspace(ch); };
    value.erase(value.begin(), std::find_if(value.begin(), value.end(), not_space));
    value.erase(std::find_if(value.rbegin(), value.rend(), not_space).base(), value.end());
    return value;
}

bool parse_u32(const std::string& value, std::uint32_t& result) {
    if (value.empty()) {
        result = 0;
        return true;
    }
    try {
        std::size_t consumed = 0;
        const unsigned long parsed = std::stoul(value, &consumed, 10);
        if (consumed != value.size()) {
            return false;
        }
        result = static_cast<std::uint32_t>(parsed);
        return true;
    }
    catch (...) {
        return false;
    }
}

bool load_file(const std::filesystem::path& path,
               std::unordered_map<std::string, std::string>& values,
               std::string& error) {
    values.clear();
    error.clear();
    std::ifstream input(path);
    if (!input) {
        return true;
    }
    std::string line;
    while (std::getline(input, line)) {
        line = trim(line);
        if (line.empty() || line.front() == '#' || line.front() == ';' ||
            line.front() == '[') {
            continue;
        }
        const auto separator = line.find('=');
        if (separator == std::string::npos) {
            continue;
        }
        const auto key = trim(line.substr(0, separator));
        const auto value = trim(line.substr(separator + 1));
        values[key] = value;
    }
    if (!input.eof()) {
        error = "could not read " + path.string();
        return false;
    }
    return true;
}

bool write_file(const std::filesystem::path& path,
                const std::string& content,
                std::string& error) {
    error.clear();
    const auto parent = path.parent_path();
    if (!parent.empty()) {
        std::error_code fs_error;
        std::filesystem::create_directories(parent, fs_error);
        if (fs_error) {
            error = "could not create autobot directory: " + fs_error.message();
            return false;
        }
    }
    const auto temporary = path.string() + ".tmp";
    {
        std::ofstream output(temporary, std::ios::trunc);
        if (!output) {
            error = "could not open " + path.string() + " for writing";
            return false;
        }
        output << content;
        if (!output) {
            error = "failed while writing " + path.string();
            return false;
        }
    }
    std::error_code fs_error;
    std::filesystem::rename(temporary, path, fs_error);
    if (fs_error) {
        std::filesystem::remove(path, fs_error);
        fs_error.clear();
        std::filesystem::rename(temporary, path, fs_error);
        if (fs_error) {
            std::filesystem::remove(temporary, fs_error);
            error = "could not replace " + path.string() + ": " + fs_error.message();
            return false;
        }
    }
    return true;
}

std::uint16_t clamp_limit(int value) {
    if (value < 1) {
        return kAutoBotGroqDailyLimit;
    }
    if (value > 65535) {
        return 65535;
    }
    return static_cast<std::uint16_t>(value);
}

std::uint16_t clamp_used(int value) {
    if (value <= 0) {
        return 0;
    }
    if (value > 65535) {
        return 65535;
    }
    return static_cast<std::uint16_t>(value);
}

std::uint32_t get_u32(const std::unordered_map<std::string, std::string>& values,
                      const std::string& key,
                      std::uint32_t fallback) {
    const auto it = values.find(key);
    if (it == values.end() || it->second.empty()) {
        return fallback;
    }
    std::uint32_t parsed = 0;
    return parse_u32(it->second, parsed) ? parsed : fallback;
}

std::uint32_t effective_limit_for(const ModelQuota& model, std::uint16_t soft_limit) {
    std::uint16_t cap = model.limit;
    if (soft_limit >= kAutoBotMinGroqSoftLimit && cap > soft_limit) {
        cap = soft_limit;
    }
    return cap;
}

} // namespace

std::filesystem::path quota_file(const std::filesystem::path& autobot_root) {
    return autobot_root / "quota.ini";
}

void reset(State& state, std::time_t now) {
    state = State{};
    const auto day_key = autobot_quota::utc_day_key(now);
    for (auto& model : state.models) {
        model.limit = kAutoBotGroqDailyLimit;
        model.day_key = day_key;
    }
}

bool load(const std::filesystem::path& autobot_root, State& state, std::string& error) {
    reset(state, std::time(nullptr));
    std::unordered_map<std::string, std::string> values;
    if (!load_file(quota_file(autobot_root), values, error)) {
        return false;
    }
    for (std::size_t index = 0; index < state.models.size(); ++index) {
        auto& model = state.models[index];
        const auto prefix = "model" + std::to_string(index) + "_";
        model.used = clamp_used(static_cast<int>(get_u32(values, prefix + "used", 0)));
        model.limit = clamp_limit(static_cast<int>(
            get_u32(values, prefix + "limit", kAutoBotGroqDailyLimit)));
        model.reset_at = get_u32(values, prefix + "reset_at", 0);
        model.day_key = get_u32(values, prefix + "day_key", state.models[index].day_key);
    }
    return true;
}

bool save(const std::filesystem::path& autobot_root, const State& state, std::string& error) {
    std::ostringstream output;
    output << "[quota]\n";
    for (std::size_t index = 0; index < state.models.size(); ++index) {
        const auto& model = state.models[index];
        const auto prefix = "model" + std::to_string(index) + "_";
        output << prefix << "used=" << model.used << '\n';
        output << prefix << "limit=" << model.limit << '\n';
        output << prefix << "reset_at=" << model.reset_at << '\n';
        output << prefix << "day_key=" << model.day_key << '\n';
    }
    return write_file(quota_file(autobot_root), output.str(), error);
}

bool tick(State& state, std::time_t now) {
    if (now <= 0) {
        return false;
    }
    const auto now_epoch = static_cast<std::uint32_t>(now);
    const auto day_key = autobot_quota::utc_day_key(now);
    bool changed = false;
    for (auto& model : state.models) {
        if (model.reset_at != 0 && now_epoch >= model.reset_at) {
            model.used = 0;
            model.reset_at = 0;
            model.day_key = day_key;
            changed = true;
        }
        else if (model.reset_at == 0 && model.day_key != 0 && model.day_key != day_key) {
            model.used = 0;
            model.day_key = day_key;
            changed = true;
        }
        else if (model.day_key == 0) {
            model.day_key = day_key;
            changed = true;
        }
    }
    return changed;
}

std::uint16_t used(const State& state, std::size_t model_index) {
    return model_index < state.models.size() ? state.models[model_index].used : 0;
}

std::uint16_t limit(const State& state, std::size_t model_index) {
    return model_index < state.models.size()
               ? state.models[model_index].limit
               : kAutoBotGroqDailyLimit;
}

std::uint32_t reset_at(const State& state, std::size_t model_index) {
    return model_index < state.models.size() ? state.models[model_index].reset_at : 0;
}

std::uint16_t total_used(const State& state) {
    std::uint32_t total = 0;
    for (const auto& model : state.models) {
        total += model.used;
    }
    return static_cast<std::uint16_t>(std::min<std::uint32_t>(total, 65535));
}

std::uint16_t total_capacity(const State& state, std::uint16_t soft_limit) {
    std::uint32_t total = 0;
    for (std::size_t index = 0; index < state.models.size(); ++index) {
        total += effective_limit(state, index, soft_limit);
    }
    return static_cast<std::uint16_t>(std::min<std::uint32_t>(total, 65535));
}

std::uint16_t effective_limit(const State& state,
                              std::size_t model_index,
                              std::uint16_t soft_limit) {
    if (model_index >= state.models.size()) {
        return 0;
    }
    return static_cast<std::uint16_t>(
        effective_limit_for(state.models[model_index], soft_limit));
}

bool has_capacity(const State& state,
                  std::size_t model_index,
                  std::uint16_t soft_limit) {
    if (model_index >= state.models.size()) {
        return false;
    }
    return state.models[model_index].used <
           effective_limit_for(state.models[model_index], soft_limit);
}

bool any_capacity(const State& state, std::uint16_t soft_limit) {
    for (std::size_t index = 0; index < state.models.size(); ++index) {
        if (has_capacity(state, index, soft_limit)) {
            return true;
        }
    }
    return false;
}

std::uint32_t next_reset_epoch(const State& state,
                               std::time_t now,
                               std::uint16_t soft_limit) {
    if (now <= 0) {
        return 0;
    }
    const auto now_epoch = static_cast<std::uint32_t>(now);
    std::uint32_t best = 0;
    for (std::size_t index = 0; index < state.models.size(); ++index) {
        if (has_capacity(state, index, soft_limit)) {
            continue;
        }
        const auto reset = state.models[index].reset_at;
        if (reset != 0 && reset > now_epoch && (best == 0 || reset < best)) {
            best = reset;
        }
    }
    return best;
}

bool apply_response(State& state,
                    std::size_t model_index,
                    int http_code,
                    int limit_header,
                    int remaining_header,
                    int used_header,
                    long reset_seconds,
                    long retry_seconds,
                    std::time_t now) {
    if (model_index >= state.models.size()) {
        return false;
    }
    auto& model = state.models[model_index];
    bool changed = false;
    if (limit_header > 0) {
        const auto clamped = clamp_limit(limit_header);
        if (model.limit != clamped) {
            model.limit = clamped;
            changed = true;
        }
    }
    int used_value = -1;
    if (used_header >= 0) {
        used_value = used_header;
    }
    else if (limit_header >= 0 && remaining_header >= 0) {
        used_value = limit_header - remaining_header;
    }
    if (used_value >= 0) {
        const auto clamped = clamp_used(used_value);
        if (model.used != clamped) {
            model.used = clamped;
            changed = true;
        }
    }
    if (now > 0) {
        const auto day_key = autobot_quota::utc_day_key(now);
        if (model.day_key != day_key) {
            model.day_key = day_key;
            changed = true;
        }
        long reset_sec = reset_seconds > 0 ? reset_seconds : retry_seconds;
        if (reset_sec > 0) {
            const auto reset_epoch = static_cast<std::uint32_t>(now) +
                                     static_cast<std::uint32_t>(reset_sec);
            if (model.reset_at != reset_epoch) {
                model.reset_at = reset_epoch;
                changed = true;
            }
        }
    }
    if (http_code == 429) {
        if (used_value < 0 && model.used < model.limit) {
            model.used = model.limit;
            changed = true;
        }
        if (model.reset_at == 0 && now > 0) {
            model.reset_at = static_cast<std::uint32_t>(now) + 900u;
            changed = true;
        }
    }
    else if (used_value < 0) {
        if (model.used < 65535) {
            ++model.used;
            changed = true;
        }
    }
    return changed;
}

bool mark_model_full(State& state,
                     std::size_t model_index,
                     std::time_t now,
                     std::uint32_t reset_seconds) {
    if (model_index >= state.models.size()) {
        return false;
    }
    auto& model = state.models[model_index];
    bool changed = false;
    if (model.used != model.limit) {
        model.used = model.limit;
        changed = true;
    }
    if (now > 0) {
        const auto reset_epoch = static_cast<std::uint32_t>(now) + reset_seconds;
        if (model.reset_at != reset_epoch) {
            model.reset_at = reset_epoch;
            changed = true;
        }
        const auto day_key = autobot_quota::utc_day_key(now);
        if (model.day_key != day_key) {
            model.day_key = day_key;
            changed = true;
        }
    }
    return changed;
}

} // namespace app::autobot_groq_quota
