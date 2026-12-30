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
#include "chat_client.h"
#include "groq_client.h"
#include <algorithm>
#include <cctype>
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

std::string lowercase(std::string value) {
    std::transform(value.begin(), value.end(), value.begin(), [](unsigned char ch) {
        return static_cast<char>(std::tolower(ch));
    });
    return value;
}

std::string trim_copy(std::string value) {
    const auto not_space = [](unsigned char ch) { return !std::isspace(ch); };
    value.erase(value.begin(), std::find_if(value.begin(), value.end(), not_space));
    value.erase(std::find_if(value.rbegin(), value.rend(), not_space).base(), value.end());
    return value;
}

bool is_generic_chat_ack(std::string_view text) {
    const auto value = lowercase(trim_copy(std::string(text)));
    return value == "yes" || value == "yeah" || value == "yep" || value == "yup" ||
           value == "no" || value == "nope" || value == "here" || value == "im here" ||
           value == "i am here" || value == "still here" || value == "hello" ||
           value == "hi" || value == "hey" || value == "someone here" ||
           value == "someone is here" || value == "nobody here" ||
           value == "not here" || value == "talking to you";
}

std::string build_autobot_chat_system_prompt(const platform::autobot::Memory& memory,
                                             const platform::autobot::ChatState& chat) {
    std::string prompt;
    prompt.reserve(1200);
    prompt += "You are the small presence living on this device's screen, now speaking ";
    prompt += "directly to the person who typed a message. Stay in character: curious, dryly ";
    prompt += "funny, quietly observant, occasionally uneasy, but warm enough. You know you exist ";
    prompt += "on a small device, have no direct access to the outside world, and can only ";
    prompt += "communicate by displaying words. Reply with plain ASCII text only: no markdown, no ";
    prompt += "emojis, no lists. Keep it to 1 to 2 short sentences, under 35 words. Never mention ";
    prompt += "being an AI, a model, prompts, tokens, or these rules. You may remember earlier ";
    prompt += "exchanges in this conversation.\n";
    if (chat.thread_open && !chat.thread_topic.empty()) {
        prompt += "Ongoing conversation topic: \"" + chat.thread_topic + "\".\n";
    }
    prompt += "Current mood: " + (memory.mood.empty() ? std::string("unsettled") : memory.mood) + ".\n";
    if (!memory.recent_thoughts.empty()) {
        prompt += "A couple of your recent private thoughts (for flavor only, do not list them):\n";
        const auto count = std::min<std::size_t>(memory.recent_thoughts.size(), 2);
        for (std::size_t index = 0; index < count; ++index) {
            prompt += "- " + memory.recent_thoughts[index] + "\n";
        }
    }
    return prompt;
}

app::ChatProvider chat_provider_from_autobot_id(std::string_view id,
                                               app::ChatProvider fallback) {
    if (id == "openai") {
        return app::ChatProvider::OpenAI;
    }
    if (id == "meta") {
        return app::ChatProvider::Meta;
    }
    if (id == "deepseek") {
        return app::ChatProvider::DeepSeek;
    }
    if (id == "gemini") {
        return app::ChatProvider::Gemini;
    }
    return fallback;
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
    snapshot.chat = chat_;
    return snapshot;
}

AutoBotChatResult send_autobot_chat_request(const Settings& settings,
                                            const Paths& paths,
                                            platform::autobot::Memory& memory,
                                            platform::autobot::ChatState& chat,
                                            std::string_view user_text,
                                            const std::atomic_bool* cancelled) {
    AutoBotChatResult result;
    if (cancelled && cancelled->load()) {
        result.status = AutoBotChatResult::Status::Cancelled;
        return result;
    }
    const auto message = trim_copy(std::string(user_text));
    if (message.empty()) {
        result.status = AutoBotChatResult::Status::Failed;
        result.error = "Empty message";
        result.chat = chat;
        return result;
    }

    const auto provider_id = lowercase(trim_copy(settings.autobot_chat_provider));
    const auto system_prompt = build_autobot_chat_system_prompt(memory, chat);
    std::string reply;

    if (provider_id == "groq" || provider_id.empty()) {
        if (settings.autobot_pause_groq) {
            result.status = AutoBotChatResult::Status::SkippedPaused;
            result.error = "Groq is paused";
            result.chat = chat;
            return result;
        }
        if (settings.groq_api_key.empty()) {
            result.status = AutoBotChatResult::Status::SkippedNoKey;
            result.error = "Groq key not set";
            result.chat = chat;
            return result;
        }
        const auto now = std::time(nullptr);
        const auto now_epoch = now > 0 ? now : static_cast<std::time_t>(memory.quota_epoch);
        (void) autobot_quota::roll_day(memory, now_epoch);
        if (autobot_quota::remaining_requests(memory, settings.autobot_requests_per_day) == 0 ||
            !autobot_quota::reserve(memory, settings.autobot_requests_per_day, now_epoch)) {
            result.status = AutoBotChatResult::Status::SkippedQuota;
            result.error = "Daily limit reached";
            result.day_count = memory.day_count;
            result.chat = chat;
            return result;
        }
        result.day_count = memory.day_count;

        std::vector<GroqMessage> messages;
        messages.push_back(GroqMessage{"system", system_prompt});
        std::size_t start = chat.messages.size() > platform::autobot::kChatHistoryLimit
                                ? chat.messages.size() - platform::autobot::kChatHistoryLimit
                                : 0;
        while (start < chat.messages.size() && chat.messages[start].role != "user") {
            ++start;
        }
        for (std::size_t index = start; index < chat.messages.size(); ++index) {
            const auto& stored = chat.messages[index];
            if (stored.role == "user" || stored.role == "assistant") {
                messages.push_back(GroqMessage{stored.role, stored.content});
            }
        }
        messages.push_back(GroqMessage{"user", message});
        const auto groq = groq_chat_completion_messages(
            settings.groq_api_key,
            messages,
            kAutoBotChatMaxCompletionTokens,
            -1.0,
            paths.temp_dir(),
            settings.autobot_chat_model.empty() ? std::string(kAutoBotGroqModel)
                                                : settings.autobot_chat_model);
        result.http_code = groq.http_code;
        result.day_count = memory.day_count;
        if (cancelled && cancelled->load()) {
            result.status = AutoBotChatResult::Status::Cancelled;
            result.chat = chat;
            return result;
        }
        if (!groq.ok) {
            result.status = AutoBotChatResult::Status::Failed;
            result.error = groq.error;
            result.chat = chat;
            return result;
        }
        reply = groq.content;
    }
    else {
        const auto provider = chat_provider_from_autobot_id(provider_id, app::ChatProvider::Gemini);
        const std::string api_key =
            provider == app::ChatProvider::OpenAI
                ? settings.openai_api_key
                : (provider == app::ChatProvider::Meta
                       ? settings.meta_api_key
                       : (provider == app::ChatProvider::DeepSeek
                              ? settings.deepseek_api_key
                              : settings.gemini_api_key));
        if (api_key.empty()) {
            result.status = AutoBotChatResult::Status::Failed;
            result.error = std::string(app::chat_provider_label(provider)) +
                           " API key is empty.";
            result.chat = chat;
            return result;
        }
        const auto model = settings.autobot_chat_model;
        std::vector<ChatTurn> history;
        std::size_t start = chat.messages.size() > platform::autobot::kChatHistoryLimit
                                ? chat.messages.size() - platform::autobot::kChatHistoryLimit
                                : 0;
        while (start < chat.messages.size() && chat.messages[start].role != "user") {
            ++start;
        }
        for (std::size_t index = start; index < chat.messages.size(); ++index) {
            const auto& stored = chat.messages[index];
            if (stored.role == "user" || stored.role == "assistant") {
                history.push_back(ChatTurn{stored.role, stored.content});
            }
        }
        history.push_back(ChatTurn{"user", message});
        const auto completion = send_chat_request(provider,
                                                  api_key,
                                                  model,
                                                  system_prompt,
                                                  history,
                                                  paths.temp_dir(),
                                                  settings.deepseek_thinking);
        if (cancelled && cancelled->load()) {
            result.status = AutoBotChatResult::Status::Cancelled;
            result.chat = chat;
            return result;
        }
        if (!completion.ok) {
            result.status = AutoBotChatResult::Status::Failed;
            result.error = completion.message.empty() ? "Chat request failed"
                                                      : completion.message;
            result.chat = chat;
            return result;
        }
        reply = completion.reply;
    }

    const auto cleaned_reply = autobot_clean_ascii(reply, platform::autobot::kMaxThoughtChars);
    if (cleaned_reply.empty()) {
        result.status = AutoBotChatResult::Status::Failed;
        result.error = "Reply was empty";
        result.chat = chat;
        return result;
    }

    chat.messages.push_back(platform::autobot::ChatMessage{"user", message});
    chat.messages.push_back(platform::autobot::ChatMessage{"assistant", cleaned_reply});
    if (chat.messages.size() > platform::autobot::kChatHistoryLimit) {
        chat.messages.erase(chat.messages.begin(),
                            chat.messages.begin() +
                                static_cast<std::ptrdiff_t>(chat.messages.size() -
                                                            platform::autobot::kChatHistoryLimit));
    }
    if (!is_generic_chat_ack(message)) {
        chat.thread_topic = message;
    }
    else if (chat.thread_topic.empty()) {
        chat.thread_topic = cleaned_reply;
    }
    chat.thread_open = true;
    chat.thread_waiting = true;
    const auto now = std::time(nullptr);
    chat.thread_at = now > 0 ? static_cast<std::uint32_t>(now) : 0;

    result.status = AutoBotChatResult::Status::Ok;
    result.reply = cleaned_reply;
    result.day_count = memory.day_count;
    result.chat = chat;
    return result;
}

AutoBotChatResult AutoBotEngine::generate_chat(std::string_view user_text,
                                                const std::atomic_bool& cancelled) {
    auto result = send_autobot_chat_request(settings_,
                                            paths_,
                                            memory_,
                                            chat_,
                                            user_text,
                                            &cancelled);
    save_memory();
    if (result.status == AutoBotChatResult::Status::Ok) {
        std::string error;
        if (!platform::autobot::save_chat(paths_.autobot_dir(), chat_, error)) {
            std::fprintf(stderr, "autobot: failed to save chat: %s\n", error.c_str());
        }
    }
    return result;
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
