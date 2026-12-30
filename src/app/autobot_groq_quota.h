/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include "autobot_config.h"

#include <array>
#include <cstdint>
#include <ctime>
#include <filesystem>
#include <string>

namespace app::autobot_groq_quota {

struct ModelQuota {
    std::uint16_t used{0};
    std::uint16_t limit{kAutoBotGroqDailyLimit};
    std::uint32_t reset_at{0};
    std::uint32_t day_key{0};
};

struct State {
    std::array<ModelQuota, kAutoBotGroqModelCount> models{};
};

std::filesystem::path quota_file(const std::filesystem::path& autobot_root);

void reset(State& state, std::time_t now);
bool load(const std::filesystem::path& autobot_root, State& state, std::string& error);
bool save(const std::filesystem::path& autobot_root, const State& state, std::string& error);

// Resets models whose server reset timer elapsed (or falls back to UTC day key
// only when no reset timer has ever been observed). Returns true if changed.
bool tick(State& state, std::time_t now);

std::uint16_t used(const State& state, std::size_t model_index);
std::uint16_t limit(const State& state, std::size_t model_index);
std::uint32_t reset_at(const State& state, std::size_t model_index);
std::uint16_t total_used(const State& state);
std::uint16_t total_capacity(const State& state, std::uint16_t soft_limit);
std::uint16_t effective_limit(const State& state,
                              std::size_t model_index,
                              std::uint16_t soft_limit);
bool has_capacity(const State& state,
                  std::size_t model_index,
                  std::uint16_t soft_limit);
bool any_capacity(const State& state, std::uint16_t soft_limit);
std::uint32_t next_reset_epoch(const State& state,
                               std::time_t now,
                               std::uint16_t soft_limit);

// Applies Groq x-ratelimit headers / local attempt counting to one model.
bool apply_response(State& state,
                    std::size_t model_index,
                    int http_code,
                    int limit_header,
                    int remaining_header,
                    int used_header,
                    long reset_seconds,
                    long retry_seconds,
                    std::time_t now);

// Marks a model full after HTTP 400/404 so the next request hops to another model.
bool mark_model_full(State& state,
                     std::size_t model_index,
                     std::time_t now,
                     std::uint32_t reset_seconds);

} // namespace app::autobot_groq_quota
