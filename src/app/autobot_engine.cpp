/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#include "autobot_engine.h"

#include "autobot_brain.h"
#include "autobot_content.h"
#include "autobot_quota.h"
#include "autobot_trivia.h"
#include "groq_client.h"
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <ctime>
#include <fstream>
#include <sstream>
#include <string>

namespace app {
namespace {

std::uint32_t read_available_memory_bytes() {
    std::ifstream input("/proc/meminfo");
    std::string key;
    std::uint64_t value = 0;
    std::string unit;
    while (input >> key >> value >> unit) {
        if (key == "MemAvailable:") {
            return static_cast<std::uint32_t>(std::min<std::uint64_t>(
                value * 1024ULL, 0xFFFFFFFFULL));
        }
    }
    return 0;
}

bool same_coordinates(const platform::autobot::WeatherCache& weather,
                      const Settings& settings) {
    return weather.latitude == settings.autobot_latitude &&
           weather.longitude == settings.autobot_longitude &&
           !settings.autobot_latitude.empty() &&
           !settings.autobot_longitude.empty();
}

} // namespace

AutoBotEngine::AutoBotEngine(const Paths& paths, const Settings& settings)
    : paths_(paths), settings_(settings) {
    load_state();
}

void AutoBotEngine::load_state() {
    const auto root = paths_.autobot_dir();
    std::string error;
    (void) platform::autobot::ensure_directories(root, error);
    (void) platform::autobot::load_memory(root, memory_, error);
    (void) platform::autobot::load_history(root, history_, error);
    (void) platform::autobot::load_chat(root, chat_, error);
    (void) platform::autobot::load_trivia(root, trivia_, error);
    (void) platform::autobot::load_weather(root, weather_, error);

    const auto now = std::time(nullptr);
    session_start_ = now > 0 ? now : 0;
    if (memory_.birth_epoch == 0 && now > 0) {
        memory_.birth_epoch = static_cast<std::uint32_t>(now);
    }
    if (now > 0) {
        ++memory_.boot_count;
        autobot_quota::roll_day(memory_, now);
    }
    first_of_boot_ = true;
    save_memory();
}

void AutoBotEngine::save_memory() {
    std::string error;
    if (!platform::autobot::save_memory(paths_.autobot_dir(), memory_, error)) {
        std::fprintf(stderr, "autobot: failed to save memory: %s\n", error.c_str());
    }
}

void AutoBotEngine::save_history() {
    std::string error;
    if (!platform::autobot::save_history(paths_.autobot_dir(), history_, error)) {
        std::fprintf(stderr, "autobot: failed to save history: %s\n", error.c_str());
    }
}

void AutoBotEngine::save_weather() {
    std::string error;
    if (!platform::autobot::save_weather(paths_.autobot_dir(), weather_, error)) {
        std::fprintf(stderr, "autobot: failed to save weather: %s\n", error.c_str());
    }
}

AutoBotSnapshot AutoBotEngine::snapshot() const {
    AutoBotSnapshot snapshot;
    snapshot.memory = memory_;
    snapshot.history = history_;
    snapshot.weather = weather_;
    snapshot.trivia = trivia_;
    return snapshot;
}

AutoBotTriviaResult AutoBotEngine::generate_trivia(std::uint8_t category,
                                                    const std::atomic_bool& cancelled) {
    AutoBotTriviaResult result;
    if (cancelled.load()) {
        result.status = AutoBotTriviaResult::Status::Cancelled;
        return result;
    }
    if (settings_.autobot_pause_groq) {
        result.status = AutoBotTriviaResult::Status::SkippedPaused;
        result.error = "Groq is paused";
        result.trivia = trivia_;
        return result;
    }
    if (settings_.groq_api_key.empty()) {
        result.status = AutoBotTriviaResult::Status::SkippedNoKey;
        result.error = "Groq key not set";
        result.trivia = trivia_;
        return result;
    }

    // Reload trivia state saved by local answering/new-game actions so score,
    // streak, and the previous-question guard stay in sync.
    std::string load_error;
    (void) platform::autobot::load_trivia(paths_.autobot_dir(), trivia_, load_error);

    const auto now = std::time(nullptr);
    const auto now_epoch = now > 0 ? now : session_start_;
    const bool rolled = autobot_quota::roll_day(memory_, now_epoch);
    if (rolled) {
        save_memory();
    }
    if (autobot_quota::remaining_requests(memory_,
                                          settings_.autobot_requests_per_day) == 0) {
        result.status = AutoBotTriviaResult::Status::SkippedQuota;
        result.error = "Daily limit reached";
        result.day_count = memory_.day_count;
        result.trivia = trivia_;
        return result;
    }
    if (!autobot_quota::reserve(memory_, settings_.autobot_requests_per_day, now_epoch)) {
        result.status = AutoBotTriviaResult::Status::SkippedQuota;
        result.error = "Daily limit reached";
        result.day_count = memory_.day_count;
        result.trivia = trivia_;
        return result;
    }
    save_memory();
    result.day_count = memory_.day_count;

    const auto prompt = build_autobot_trivia_prompt(trivia_, category);
    const auto groq = groq_chat_completion(settings_.groq_api_key,
                                           prompt,
                                           kAutoBotTriviaMaxCompletionTokens,
                                           0.4,
                                           paths_.temp_dir());
    result.http_code = groq.http_code;
    result.day_count = memory_.day_count;
    if (cancelled.load()) {
        result.status = AutoBotTriviaResult::Status::Cancelled;
        result.trivia = trivia_;
        return result;
    }
    if (!groq.ok) {
        result.status = AutoBotTriviaResult::Status::Failed;
        result.error = groq.error;
        result.trivia = trivia_;
        return result;
    }

    const auto parsed = parse_autobot_trivia_reply(groq.content, category);
    if (!parsed.ok) {
        result.status = AutoBotTriviaResult::Status::Failed;
        result.error = parsed.error.empty() ? "Trivia format error" : parsed.error;
        result.trivia = trivia_;
        return result;
    }

    trivia_.have_question = true;
    trivia_.answered = false;
    trivia_.selected = -1;
    trivia_.category = parsed.category;
    trivia_.answer = parsed.answer;
    trivia_.last_category = parsed.category;
    trivia_.session_category = parsed.category;
    trivia_.question = parsed.question;
    for (std::size_t index = 0; index < parsed.options.size(); ++index) {
        trivia_.options[index] = parsed.options[index];
    }
    trivia_.why = parsed.why;
    std::string save_error;
    if (!platform::autobot::save_trivia(paths_.autobot_dir(), trivia_, save_error)) {
        std::fprintf(stderr, "autobot: failed to save trivia: %s\n", save_error.c_str());
    }

    result.status = AutoBotTriviaResult::Status::Ok;
    result.trivia = trivia_;
    return result;
}

void AutoBotEngine::maybe_refresh_weather(std::time_t now) {
    if (settings_.autobot_latitude.empty() || settings_.autobot_longitude.empty()) {
        return;
    }
    const auto now_epoch = static_cast<std::uint32_t>(now > 0 ? now : std::time(nullptr));
    if (weather_.valid && same_coordinates(weather_, settings_) &&
        weather_.fetched_epoch != 0 && now_epoch >= weather_.fetched_epoch &&
        now_epoch - weather_.fetched_epoch < 20u * 60u) {
        return;
    }
    if (weather_last_attempt_epoch_ != 0 && now_epoch >= weather_last_attempt_epoch_ &&
        now_epoch - weather_last_attempt_epoch_ < 5u * 60u) {
        return;
    }
    weather_last_attempt_epoch_ = now_epoch;
    platform::autobot::WeatherCache updated = weather_;
    std::string error;
    if (refresh_autobot_weather(settings_.autobot_latitude,
                                settings_.autobot_longitude,
                                paths_.temp_dir(),
                                updated,
                                error)) {
        weather_ = std::move(updated);
        save_weather();
    }
    else {
        std::fprintf(stderr, "autobot: NWS refresh failed: %s\n", error.c_str());
    }
}

AutoBotGenerationResult AutoBotEngine::generate_thought(const std::atomic_bool& cancelled) {
    AutoBotGenerationResult result;
    if (cancelled.load()) {
        result.status = AutoBotGenerationResult::Status::Cancelled;
        return result;
    }
    const auto now = std::time(nullptr);
    const auto now_epoch = now > 0 ? now : session_start_;
    if (settings_.autobot_pause_groq) {
        maybe_refresh_weather(now_epoch);
        result.status = AutoBotGenerationResult::Status::SkippedPaused;
        result.error = "Groq paused";
        result.weather = weather_;
        return result;
    }
    if (settings_.groq_api_key.empty()) {
        maybe_refresh_weather(now_epoch);
        result.status = AutoBotGenerationResult::Status::SkippedNoKey;
        result.error = "Groq key not set";
        result.weather = weather_;
        return result;
    }
    const bool rolled = autobot_quota::roll_day(memory_, now_epoch);
    if (rolled) {
        save_memory();
    }
    if (autobot_quota::remaining_requests(memory_,
                                          settings_.autobot_requests_per_day) == 0) {
        result.status = AutoBotGenerationResult::Status::SkippedQuota;
        result.error = "Daily limit reached";
        result.day_count = memory_.day_count;
        result.weather = weather_;
        maybe_refresh_weather(now_epoch);
        result.weather = weather_;
        return result;
    }

    maybe_refresh_weather(now_epoch);
    result.weather = weather_;

    const auto category = autobot_pick_category(memory_);
    std::string content_prompt;
    bool content_mode = false;
    bool content_is_nws = false;
    result.content_source = resolve_autobot_content_source(settings_.autobot_content_source,
                                                           settings_.autobot_requests_per_day,
                                                           settings_.autobot_nws_mix_per_day);
    if (result.content_source == "nws") {
        if (weather_.valid && !weather_.period_name.empty()) {
            content_prompt = autobot_weather_prompt_block(weather_);
            content_mode = true;
            content_is_nws = true;
        }
        else {
            result.content_source = "chatbot";
        }
    }
    else if (result.content_source != "chatbot" && result.content_source != "mix") {
        AutoBotContentItem item;
        std::string fetch_error;
        if (fetch_autobot_content(result.content_source,
                                  paths_.temp_dir(),
                                  item,
                                  fetch_error)) {
            content_prompt = autobot_content_prompt_block(item);
            content_mode = true;
            result.content_source = item.kind;
        }
        else {
            std::fprintf(stderr,
                         "autobot: content fetch %s failed: %s; using chatbot\n",
                         result.content_source.c_str(),
                         fetch_error.c_str());
            result.content_source = "chatbot";
        }
    }

    AutoBotPromptContext context;
    context.now = now_epoch;
    context.time_valid = now_epoch > 1700000000;
    context.uptime_seconds = now_epoch > session_start_ && session_start_ > 0
                                 ? static_cast<std::uint32_t>(now_epoch - session_start_)
                                 : 0;
    context.first_of_boot = first_of_boot_;
    context.wifi_connected = false;
    context.wifi_rssi = 0;
    context.free_memory_bytes = read_available_memory_bytes();
    if (weather_.valid && same_coordinates(weather_, settings_)) {
        if (weather_.has_alerts && !weather_.alert_summary.empty()) {
            context.weather_line = "Active weather alerts nearby: " + weather_.alert_summary + ".";
        }
        else {
            context.weather_line = "No active weather alerts nearby.";
        }
    }
    context.content_prompt = content_prompt;
    context.content_mode = content_mode;
    context.content_is_nws = content_is_nws;

    const auto prompt = build_autobot_thought_prompt(settings_, memory_, category, context);

    if (!autobot_quota::reserve(memory_, settings_.autobot_requests_per_day, now_epoch)) {
        result.status = AutoBotGenerationResult::Status::SkippedQuota;
        result.error = "Daily limit reached";
        result.day_count = memory_.day_count;
        result.weather = weather_;
        return result;
    }
    save_memory();
    result.day_count = memory_.day_count;
    result.weather = weather_;

    const auto groq = groq_chat_completion(settings_.groq_api_key,
                                           prompt,
                                           kAutoBotThoughtMaxCompletionTokens,
                                           -1.0,
                                           paths_.temp_dir());
    result.http_code = groq.http_code;
    if (cancelled.load()) {
        result.status = AutoBotGenerationResult::Status::Cancelled;
        return result;
    }
    if (!groq.ok) {
        result.status = AutoBotGenerationResult::Status::Failed;
        result.error = groq.error;
        result.day_count = memory_.day_count;
        result.weather = weather_;
        return result;
    }

    const auto parsed = parse_autobot_thought_reply(groq.content, category);
    if (!parsed.ok) {
        result.status = AutoBotGenerationResult::Status::Failed;
        result.error = "Groq reply contained no usable thought";
        result.day_count = memory_.day_count;
        result.weather = weather_;
        return result;
    }

    ++memory_.total_thoughts;
    memory_.mood = parsed.mood;
    memory_.last_thought_epoch = now_epoch > 0 ? static_cast<std::uint32_t>(now_epoch) : 0;
    memory_.pending_touches = 0;
    memory_.recent_thoughts.insert(memory_.recent_thoughts.begin(), parsed.thought);
    if (memory_.recent_thoughts.size() > platform::autobot::kRecentThoughtLimit) {
        memory_.recent_thoughts.resize(platform::autobot::kRecentThoughtLimit);
    }
    if (!parsed.wonder.empty()) {
        memory_.wonders.insert(memory_.wonders.begin(), parsed.wonder);
        memory_.wonder_added_at.insert(memory_.wonder_added_at.begin(),
                                       memory_.total_thoughts);
        if (memory_.wonders.size() > platform::autobot::kMaxWonders) {
            memory_.wonders.resize(platform::autobot::kMaxWonders);
        }
        if (memory_.wonder_added_at.size() > platform::autobot::kMaxWonders) {
            memory_.wonder_added_at.resize(platform::autobot::kMaxWonders);
        }
    }
    history_.insert(history_.begin(),
                    platform::autobot::HistoryEntry{
                        now_epoch > 0 ? static_cast<std::uint32_t>(now_epoch) : 0,
                        parsed.mood,
                        parsed.thought});
    if (history_.size() > platform::autobot::kHistoryLimit) {
        history_.resize(platform::autobot::kHistoryLimit);
    }
    first_of_boot_ = false;
    save_memory();
    save_history();

    result.status = AutoBotGenerationResult::Status::Ok;
    result.thought = parsed.thought;
    result.mood = parsed.mood;
    result.wonder = parsed.wonder;
    result.day_count = memory_.day_count;
    result.weather = weather_;
    return result;
}

std::uint32_t AutoBotEngine::next_delay_seconds(std::time_t now,
                                                const AutoBotGenerationResult& result) const {
    switch (result.status) {
        case AutoBotGenerationResult::Status::Ok:
            return autobot_quota::next_interval_seconds(now,
                                                        settings_.autobot_requests_per_day,
                                                        memory_.day_count);
        case AutoBotGenerationResult::Status::SkippedQuota: {
            const auto midnight = autobot_quota::next_utc_midnight(now);
            const auto left = midnight > now ? static_cast<std::uint32_t>(midnight - now) : 0u;
            return std::max<std::uint32_t>(60u, left + 2u);
        }
        case AutoBotGenerationResult::Status::SkippedPaused:
        case AutoBotGenerationResult::Status::SkippedNoKey:
            return 30u;
        case AutoBotGenerationResult::Status::Failed:
            return autobot_quota::backoff_seconds_for_http(result.http_code);
        case AutoBotGenerationResult::Status::Cancelled:
            return 5u;
    }
    return 60u;
}

} // namespace app
