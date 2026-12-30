/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#include "autobot_quota.h"

#include <algorithm>
#include <random>

namespace app::autobot_quota {
namespace {

std::mt19937& rng() {
    static std::mt19937 engine([] {
        std::random_device device;
        const auto seed = (static_cast<std::uint64_t>(device()) << 32) ^
                          static_cast<std::uint64_t>(std::time(nullptr));
        return static_cast<std::mt19937::result_type>(seed);
    }());
    return engine;
}

} // namespace

std::uint32_t utc_day_key(std::time_t now) {
    if (now <= 0) {
        return 0;
    }
    return static_cast<std::uint32_t>(now / 86400);
}

std::time_t next_utc_midnight(std::time_t now) {
    if (now <= 0) {
        now = std::time(nullptr);
    }
    const std::time_t day_start = (now / 86400) * 86400;
    return day_start + 86400;
}

bool roll_day(platform::autobot::Memory& memory, std::time_t now) {
    if (now <= 0) {
        return false;
    }
    const auto key = utc_day_key(now);
    bool reset = false;
    if (memory.day_key != key) {
        memory.day_key = key;
        memory.day_count = 0;
        reset = true;
    }
    memory.quota_epoch = static_cast<std::uint32_t>(now);
    return reset;
}

bool reserve(platform::autobot::Memory& memory,
             std::uint32_t request_limit,
             std::time_t now) {
    if (now <= 0 || request_limit == 0) {
        return false;
    }
    roll_day(memory, now);
    if (memory.day_count >= request_limit) {
        return false;
    }
    ++memory.day_count;
    memory.quota_epoch = static_cast<std::uint32_t>(now);
    return true;
}

std::uint32_t remaining_requests(const platform::autobot::Memory& memory,
                                 std::uint32_t request_limit) {
    return memory.day_count >= request_limit ? 0 : request_limit - memory.day_count;
}

std::uint32_t next_interval_seconds(std::time_t now,
                                    std::uint32_t request_limit,
                                    std::uint32_t used) {
    if (now <= 0) {
        now = std::time(nullptr);
    }
    const std::time_t midnight = next_utc_midnight(now);
    const std::int64_t seconds_left = std::max<std::int64_t>(0, midnight - now);
    if (request_limit <= used) {
        return static_cast<std::uint32_t>(std::max<std::int64_t>(60, seconds_left + 2));
    }
    const std::uint32_t remaining = request_limit - used;
    double interval = static_cast<double>(seconds_left) / static_cast<double>(remaining);
    std::uniform_real_distribution<double> jitter(-0.08, 0.08);
    interval *= 1.0 + jitter(rng());
    if (interval < 60.0) {
        interval = 60.0;
    }
    return static_cast<std::uint32_t>(interval);
}

std::uint32_t backoff_seconds_for_http(int http_code) {
    if (http_code == 429) {
        return 30u * 60u;
    }
    if (http_code == 401 || http_code == 403) {
        return 60u * 60u;
    }
    return 5u * 60u;
}

} // namespace app::autobot_quota
