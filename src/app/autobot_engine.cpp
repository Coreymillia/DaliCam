/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#include "autobot_engine.h"

#include "autobot_brain.h"
#include "autobot_content.h"
#include "autobot_groq_quota.h"
#include "autobot_quota.h"
#include "autobot_trivia.h"
#include "chat_client.h"
#include "groq_client.h"
#include "autobot_config.h"
#include "pixeljoy_client.h"
#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <ctime>
#include <filesystem>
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

struct GroqRequestOutcome {
    GroqCompletionResult groq;
    bool cancelled{false};
    bool budget_exhausted{false};
    bool all_models_exhausted{false};
    std::string error;
    std::uint32_t day_count{0};
};

void sync_quota_to_memory(platform::autobot::Memory& memory,
                          const autobot_groq_quota::State& quota,
                          std::time_t now) {
    memory.day_count = autobot_groq_quota::total_used(quota);
    if (now > 0) {
        memory.day_key = autobot_quota::utc_day_key(now);
        memory.quota_epoch = static_cast<std::uint32_t>(now);
    }
}

void seed_quota_from_memory(const std::filesystem::path& autobot_root,
                            const platform::autobot::Memory& memory,
                            autobot_groq_quota::State& quota,
                            std::time_t now,
                            bool& changed) {
    std::error_code fs_error;
    if (std::filesystem::exists(autobot_groq_quota::quota_file(autobot_root), fs_error) ||
        fs_error || now <= 0 || memory.day_count == 0) {
        return;
    }
    if (memory.day_key != autobot_quota::utc_day_key(now)) {
        return;
    }
    auto& model0 = quota.models[0];
    model0.used = static_cast<std::uint16_t>(
        std::min<std::uint32_t>(memory.day_count, model0.limit));
    model0.day_key = autobot_quota::utc_day_key(now);
    changed = true;
}

std::uint16_t clamped_soft_limit(const Settings& settings) {
    return static_cast<std::uint16_t>(std::clamp<std::uint32_t>(
        settings.autobot_groq_soft_limit,
        kAutoBotMinGroqSoftLimit,
        kAutoBotMaxGroqSoftLimit));
}

GroqRequestOutcome run_autobot_groq_request(
    const Settings& settings,
    const Paths& paths,
    platform::autobot::Memory& memory,
    const std::vector<GroqMessage>& messages,
    int max_completion_tokens,
    double temperature,
    const std::atomic_bool* cancelled) {
    GroqRequestOutcome outcome;
    if (cancelled && cancelled->load()) {
        outcome.cancelled = true;
        outcome.error = "Cancelled";
        return outcome;
    }
    const auto now = std::time(nullptr);
    const auto now_epoch = now > 0 ? now : static_cast<std::time_t>(memory.quota_epoch);
    const auto root = paths.autobot_dir();
    autobot_groq_quota::State quota;
    std::string quota_error;
    (void) autobot_groq_quota::load(root, quota, quota_error);
    bool changed = false;
    seed_quota_from_memory(root, memory, quota, now_epoch, changed);
    changed = autobot_groq_quota::tick(quota, now_epoch) || changed;
    if (changed) {
        (void) autobot_groq_quota::save(root, quota, quota_error);
    }
    sync_quota_to_memory(memory, quota, now_epoch);
    outcome.day_count = memory.day_count;

    const auto soft_limit = clamped_soft_limit(settings);
    if (!autobot_groq_quota::any_capacity(quota, soft_limit)) {
        outcome.all_models_exhausted = true;
        outcome.groq.http_code = 429;
        outcome.error = "All Groq models at daily limit";
        return outcome;
    }

    const auto preferred = static_cast<std::size_t>(
        autoBotGroqModelIndex(settings.autobot_groq_model)) % kAutoBotGroqModelCount;
    bool attempted = false;
    bool any429 = false;
    bool only_limit_failures = true;
    int last_code = 0;
    std::string last_error;
    for (std::size_t offset = 0; offset < kAutoBotGroqModelCount; ++offset) {
        const auto index = (preferred + offset) % kAutoBotGroqModelCount;
        if (!autobot_groq_quota::has_capacity(quota, index, soft_limit)) {
            continue;
        }
        attempted = true;
        const auto& model = kAutoBotGroqModels[index];
        auto groq = groq_chat_completion_messages(settings.groq_api_key,
                                                  messages,
                                                  max_completion_tokens,
                                                  temperature,
                                                  paths.temp_dir(),
                                                  model.id);
        changed = autobot_groq_quota::apply_response(quota,
                                                     index,
                                                     groq.http_code,
                                                     groq.quota_limit,
                                                     groq.quota_remaining,
                                                     groq.quota_used,
                                                     groq.quota_reset_seconds,
                                                     groq.quota_retry_seconds,
                                                     now_epoch);
        if (groq.http_code == 400 || groq.http_code == 404) {
            changed = autobot_groq_quota::mark_model_full(quota, index, now_epoch, 3600) ||
                      changed;
        }
        if (changed) {
            (void) autobot_groq_quota::save(root, quota, quota_error);
        }
        sync_quota_to_memory(memory, quota, now_epoch);
        outcome.day_count = memory.day_count;
        if (cancelled && cancelled->load()) {
            outcome.cancelled = true;
            outcome.error = "Cancelled";
            return outcome;
        }
        if (groq.ok && !groq.content.empty()) {
            outcome.groq = std::move(groq);
            return outcome;
        }
        outcome.groq = groq;
        last_code = groq.http_code;
        last_error = groq.error.empty() ? std::string("Groq request failed") : groq.error;
        if (groq.http_code == 429) {
            any429 = true;
            continue;
        }
        if (groq.http_code == 400 || groq.http_code == 404) {
            continue;
        }
        if (groq.http_code == 200) {
            only_limit_failures = false;
            continue;
        }
        outcome.error = last_error;
        outcome.groq.http_code = groq.http_code;
        return outcome;
    }

    outcome.error = last_error.empty() ? std::string("All Groq models at daily limit")
                                       : last_error;
    outcome.groq.http_code = any429 ? 429 : last_code;
    if (!attempted || any429 || only_limit_failures) {
        outcome.all_models_exhausted = true;
        if (outcome.error.empty()) {
            outcome.error = "All Groq models at daily limit";
        }
    }
    return outcome;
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
    }
    autobot_groq_quota::State quota;
    std::string quota_error;
    (void) autobot_groq_quota::load(root, quota, quota_error);
    bool quota_changed = false;
    seed_quota_from_memory(root, memory_, quota, now, quota_changed);
    if (now > 0) {
        quota_changed = autobot_groq_quota::tick(quota, now) || quota_changed;
    }
    if (quota_changed) {
        (void) autobot_groq_quota::save(root, quota, quota_error);
    }
    sync_quota_to_memory(memory_, quota, now);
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
    result.day_count = memory.day_count;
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
        const auto outcome = run_autobot_groq_request(settings,
                                                      paths,
                                                      memory,
                                                      messages,
                                                      kAutoBotChatMaxCompletionTokens,
                                                      -1.0,
                                                      cancelled);
        result.http_code = outcome.groq.http_code;
        result.day_count = outcome.day_count;
        if (outcome.cancelled || (cancelled && cancelled->load())) {
            result.status = AutoBotChatResult::Status::Cancelled;
            result.chat = chat;
            return result;
        }
        if (outcome.budget_exhausted || outcome.all_models_exhausted) {
            result.status = AutoBotChatResult::Status::SkippedQuota;
            result.error = outcome.error.empty() ? std::string("Daily limit reached")
                                                 : outcome.error;
            result.chat = chat;
            return result;
        }
        if (!outcome.groq.ok) {
            result.status = AutoBotChatResult::Status::Failed;
            result.error = outcome.error.empty() ? outcome.groq.error : outcome.error;
            result.chat = chat;
            return result;
        }
        reply = outcome.groq.content;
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
    if (settings.pixeljoy_enabled &&
        autoBotPixelJoySendsReplies(settings.pixeljoy_source)) {
        send_pixeljoy_text_async(settings, paths, cleaned_reply);
    }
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
    result.day_count = memory_.day_count;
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

    const auto prompt = build_autobot_trivia_prompt(trivia_, category);
    std::vector<GroqMessage> messages;
    messages.push_back(GroqMessage{"user", prompt});
    const auto outcome = run_autobot_groq_request(settings_,
                                                  paths_,
                                                  memory_,
                                                  messages,
                                                  kAutoBotTriviaMaxCompletionTokens,
                                                  0.4,
                                                  &cancelled);
    save_memory();
    result.http_code = outcome.groq.http_code;
    result.day_count = outcome.day_count;
    if (outcome.cancelled || cancelled.load()) {
        result.status = AutoBotTriviaResult::Status::Cancelled;
        result.trivia = trivia_;
        return result;
    }
    if (outcome.budget_exhausted || outcome.all_models_exhausted) {
        result.status = AutoBotTriviaResult::Status::SkippedQuota;
        result.error = outcome.error.empty() ? std::string("Daily limit reached")
                                             : outcome.error;
        result.trivia = trivia_;
        return result;
    }
    if (!outcome.groq.ok) {
        result.status = AutoBotTriviaResult::Status::Failed;
        result.error = outcome.error.empty() ? outcome.groq.error : outcome.error;
        result.trivia = trivia_;
        return result;
    }

    const auto parsed = parse_autobot_trivia_reply(outcome.groq.content, category);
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
    result.day_count = memory_.day_count;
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
    maybe_refresh_weather(now_epoch);
    result.weather = weather_;

    const auto category = autobot_pick_category(memory_);
    std::string content_prompt;
    bool content_mode = false;
    bool content_is_nws = false;
    autobot_groq_quota::State capacity_quota;
    std::string capacity_error;
    (void) autobot_groq_quota::load(paths_.autobot_dir(), capacity_quota, capacity_error);
    (void) autobot_groq_quota::tick(capacity_quota, now_epoch);
    const auto server_capacity = std::max<std::uint32_t>(
        1U, autobot_groq_quota::total_capacity(capacity_quota, clamped_soft_limit(settings_)));
    AutoBotMixOptions mix_options;
    mix_options.chatbot = settings_.autobot_mix_chatbot;
    mix_options.wiki = settings_.autobot_mix_wiki;
    mix_options.jokes = settings_.autobot_mix_jokes;
    mix_options.quotes = settings_.autobot_mix_quotes;
    mix_options.nws = settings_.autobot_mix_nws;
    result.content_source = resolve_autobot_content_source(settings_.autobot_content_source,
                                                           server_capacity,
                                                           settings_.autobot_nws_mix_per_day,
                                                           mix_options);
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

    std::vector<GroqMessage> messages;
    messages.push_back(GroqMessage{"user", prompt});
    const auto outcome = run_autobot_groq_request(settings_,
                                                  paths_,
                                                  memory_,
                                                  messages,
                                                  kAutoBotThoughtMaxCompletionTokens,
                                                  -1.0,
                                                  &cancelled);
    save_memory();
    result.http_code = outcome.groq.http_code;
    result.day_count = outcome.day_count;
    result.weather = weather_;
    if (outcome.cancelled || cancelled.load()) {
        result.status = AutoBotGenerationResult::Status::Cancelled;
        return result;
    }
    if (outcome.budget_exhausted || outcome.all_models_exhausted) {
        result.status = AutoBotGenerationResult::Status::SkippedQuota;
        result.error = outcome.error.empty() ? std::string("Daily limit reached")
                                             : outcome.error;
        return result;
    }
    if (!outcome.groq.ok) {
        result.status = AutoBotGenerationResult::Status::Failed;
        result.error = outcome.error.empty() ? outcome.groq.error : outcome.error;
        return result;
    }

    const auto parsed = parse_autobot_thought_reply(outcome.groq.content, category);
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
        case AutoBotGenerationResult::Status::Ok: {
            autobot_groq_quota::State quota;
            std::string error;
            (void) autobot_groq_quota::load(paths_.autobot_dir(), quota, error);
            (void) autobot_groq_quota::tick(quota, now);
            const auto capacity = std::max<std::uint32_t>(
                1U, autobot_groq_quota::total_capacity(quota, clamped_soft_limit(settings_)));
            return autobot_quota::next_interval_seconds(now,
                                                        capacity,
                                                        autobot_groq_quota::total_used(quota));
        }
        case AutoBotGenerationResult::Status::SkippedQuota: {
            const auto midnight = autobot_quota::next_utc_midnight(now);
            autobot_groq_quota::State quota;
            std::string error;
            (void) autobot_groq_quota::load(paths_.autobot_dir(), quota, error);
            (void) autobot_groq_quota::tick(quota, now);
            const auto reset = autobot_groq_quota::next_reset_epoch(
                quota, now, clamped_soft_limit(settings_));
            if (reset > 0 && static_cast<std::time_t>(reset) > now) {
                return std::max<std::uint32_t>(
                    60u,
                    static_cast<std::uint32_t>(static_cast<std::time_t>(reset) - now) + 2u);
            }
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
