/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include "../platform/autobot_store.h"

#include <cstdint>
#include <ctime>

namespace app::autobot_quota {

std::uint32_t utc_day_key(std::time_t now);
std::time_t next_utc_midnight(std::time_t now);

// Rolls the persisted UTC-day counter when needed. Returns true if the day reset.
bool roll_day(platform::autobot::Memory& memory, std::time_t now);

// Reserves one request before sending. Returns false when the daily cap is reached.
// The caller is responsible for saving memory after a successful reservation.
bool reserve(platform::autobot::Memory& memory,
             std::uint32_t request_limit,
             std::time_t now);

std::uint32_t remaining_requests(const platform::autobot::Memory& memory,
                                 std::uint32_t request_limit);

// Spreads remaining requests across the rest of the current UTC day, with jitter.
std::uint32_t next_interval_seconds(std::time_t now,
                                    std::uint32_t request_limit,
                                    std::uint32_t used);

// Backoff after a failed request, matching the CYD behavior.
std::uint32_t backoff_seconds_for_http(int http_code);

} // namespace app::autobot_quota
