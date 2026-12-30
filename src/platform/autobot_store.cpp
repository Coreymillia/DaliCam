/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#include "autobot_store.h"

#include <algorithm>
#include <cctype>
#include <fstream>
#include <limits>
#include <sstream>
#include <string>
#include <unordered_map>

namespace platform::autobot {
namespace {

std::string trim(std::string value) {
    const auto not_space = [](unsigned char ch) { return !std::isspace(ch); };
    value.erase(value.begin(), std::find_if(value.begin(), value.end(), not_space));
    value.erase(std::find_if(value.rbegin(), value.rend(), not_space).base(), value.end());
    return value;
}

std::string lowercase(std::string value) {
    std::transform(value.begin(), value.end(), value.begin(), [](unsigned char ch) {
        return static_cast<char>(std::tolower(ch));
    });
    return value;
}

std::string escape_value(std::string value) {
    std::string escaped;
    escaped.reserve(value.size());
    for (const char ch : value) {
        switch (ch) {
            case '\\': escaped += "\\\\"; break;
            case '\n': escaped += "\\n"; break;
            case '\r': break;
            case '\t': escaped += "\\t"; break;
            default: escaped.push_back(ch); break;
        }
    }
    return escaped;
}

std::string unescape_value(std::string value) {
    std::string output;
    output.reserve(value.size());
    for (std::size_t index = 0; index < value.size(); ++index) {
        if (value[index] != '\\' || index + 1 >= value.size()) {
            output.push_back(value[index]);
            continue;
        }
        const char escaped = value[++index];
        switch (escaped) {
            case '\\': output.push_back('\\'); break;
            case 'n': output.push_back('\n'); break;
            case 't': output.push_back('\t'); break;
            default:
                output.push_back('\\');
                output.push_back(escaped);
                break;
        }
    }
    return output;
}

bool parse_u32(const std::string& value, std::uint32_t& result) {
    if (value.empty()) {
        result = 0;
        return true;
    }
    try {
        std::size_t consumed = 0;
        const unsigned long parsed = std::stoul(value, &consumed, 10);
        if (consumed != value.size() || parsed > std::numeric_limits<std::uint32_t>::max()) {
            return false;
        }
        result = static_cast<std::uint32_t>(parsed);
        return true;
    }
    catch (...) {
        return false;
    }
}

bool parse_bool(const std::string& value, bool& result) {
    const auto normalized = lowercase(trim(value));
    if (normalized == "yes" || normalized == "on" || normalized == "1" || normalized == "true") {
        result = true;
        return true;
    }
    if (normalized == "no" || normalized == "off" || normalized == "0" ||
        normalized == "false" || normalized.empty()) {
        result = false;
        return true;
    }
    return false;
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
    std::size_t line_number = 0;
    while (std::getline(input, line)) {
        ++line_number;
        line = trim(line);
        if (line.empty() || line.front() == '#' || line.front() == ';' ||
            line.front() == '[') {
            continue;
        }
        const auto separator = line.find('=');
        if (separator == std::string::npos) {
            continue;
        }
        const auto key = lowercase(trim(line.substr(0, separator)));
        const auto value = unescape_value(trim(line.substr(separator + 1)));
        values[key] = value;
    }
    if (!input.eof()) {
        error = "could not read " + path.string() + " (line " +
                std::to_string(line_number) + ")";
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
        std::error_code filesystem_error;
        std::filesystem::create_directories(parent, filesystem_error);
        if (filesystem_error) {
            error = "could not create autobot directory: " + filesystem_error.message();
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
    std::error_code filesystem_error;
    std::filesystem::rename(temporary, path, filesystem_error);
    if (filesystem_error) {
        std::filesystem::remove(path, filesystem_error);
        filesystem_error.clear();
        std::filesystem::rename(temporary, path, filesystem_error);
        if (filesystem_error) {
            std::filesystem::remove(temporary, filesystem_error);
            error = "could not replace " + path.string() + ": " + filesystem_error.message();
            return false;
        }
    }
    return true;
}

template <typename T>
auto get_or(const std::unordered_map<std::string, std::string>& values,
            const std::string& key,
            T fallback) -> T {
    const auto it = values.find(key);
    if (it == values.end()) {
        return fallback;
    }
    return it->second;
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

bool get_bool(const std::unordered_map<std::string, std::string>& values,
              const std::string& key,
              bool fallback) {
    const auto it = values.find(key);
    if (it == values.end() || it->second.empty()) {
        return fallback;
    }
    bool parsed = false;
    return parse_bool(it->second, parsed) ? parsed : fallback;
}

std::string get_string(const std::unordered_map<std::string, std::string>& values,
                       const std::string& key,
                       std::string fallback = {}) {
    const auto it = values.find(key);
    return it == values.end() ? fallback : it->second;
}

} // namespace

std::filesystem::path root_from_settings_path(const std::filesystem::path& settings_path) {
    const auto parent = settings_path.parent_path();
    return (parent.empty() ? std::filesystem::current_path() : parent) / "autobot";
}

std::filesystem::path memory_file(const std::filesystem::path& root) {
    return root / "memory.ini";
}

std::filesystem::path history_file(const std::filesystem::path& root) {
    return root / "history.ini";
}

std::filesystem::path chat_file(const std::filesystem::path& root) {
    return root / "chat.ini";
}

std::filesystem::path trivia_file(const std::filesystem::path& root) {
    return root / "trivia.ini";
}

std::filesystem::path weather_file(const std::filesystem::path& root) {
    return root / "weather.ini";
}

bool ensure_directories(const std::filesystem::path& root, std::string& error) {
    error.clear();
    std::error_code filesystem_error;
    std::filesystem::create_directories(root, filesystem_error);
    if (filesystem_error) {
        error = "could not create autobot directory: " + filesystem_error.message();
        return false;
    }
    return true;
}

bool load_memory(const std::filesystem::path& root, Memory& memory, std::string& error) {
    memory = Memory{};
    std::unordered_map<std::string, std::string> values;
    if (!load_file(memory_file(root), values, error)) {
        return false;
    }
    memory.birth_epoch = get_u32(values, "birth_epoch", 0);
    memory.boot_count = get_u32(values, "boot_count", 0);
    memory.last_thought_epoch = get_u32(values, "last_thought_epoch", 0);
    memory.total_thoughts = get_u32(values, "total_thoughts", 0);
    memory.mood = get_string(values, "mood");
    memory.last_category = get_string(values, "last_category");
    memory.day_key = get_u32(values, "day_key", 0);
    memory.day_count = get_u32(values, "day_count", 0);
    memory.quota_epoch = get_u32(values, "quota_epoch", 0);
    memory.pending_touches = get_u32(values, "pending_touches", 0);

    const auto thought_count = std::min<std::size_t>(
        get_u32(values, "thought_count", 0), kRecentThoughtLimit);
    for (std::size_t index = 0; index < thought_count; ++index) {
        memory.recent_thoughts.push_back(
            get_string(values, "thought" + std::to_string(index)));
    }
    const auto wonder_count = std::min<std::size_t>(
        get_u32(values, "wonder_count", 0), kMaxWonders);
    for (std::size_t index = 0; index < wonder_count; ++index) {
        memory.wonders.push_back(get_string(values, "wonder" + std::to_string(index)));
        memory.wonder_added_at.push_back(
            get_u32(values, "wonder_at" + std::to_string(index), 0));
    }
    return true;
}

bool save_memory(const std::filesystem::path& root, const Memory& memory, std::string& error) {
    std::ostringstream output;
    output << "[memory]\n";
    output << "birth_epoch=" << memory.birth_epoch << '\n';
    output << "boot_count=" << memory.boot_count << '\n';
    output << "last_thought_epoch=" << memory.last_thought_epoch << '\n';
    output << "total_thoughts=" << memory.total_thoughts << '\n';
    output << "mood=" << escape_value(memory.mood) << '\n';
    output << "last_category=" << escape_value(memory.last_category) << '\n';
    output << "day_key=" << memory.day_key << '\n';
    output << "day_count=" << memory.day_count << '\n';
    output << "quota_epoch=" << memory.quota_epoch << '\n';
    output << "pending_touches=" << memory.pending_touches << '\n';
    const auto thought_count = std::min(memory.recent_thoughts.size(), kRecentThoughtLimit);
    output << "thought_count=" << thought_count << '\n';
    for (std::size_t index = 0; index < thought_count; ++index) {
        output << "thought" << index << '=' << escape_value(memory.recent_thoughts[index]) << '\n';
    }
    const auto wonder_count = std::min({memory.wonders.size(),
                                        memory.wonder_added_at.size(),
                                        kMaxWonders});
    output << "wonder_count=" << wonder_count << '\n';
    for (std::size_t index = 0; index < wonder_count; ++index) {
        output << "wonder" << index << '=' << escape_value(memory.wonders[index]) << '\n';
        output << "wonder_at" << index << '=' << memory.wonder_added_at[index] << '\n';
    }
    return write_file(memory_file(root), output.str(), error);
}

bool load_history(const std::filesystem::path& root,
                  std::vector<HistoryEntry>& history,
                  std::string& error) {
    history.clear();
    std::unordered_map<std::string, std::string> values;
    if (!load_file(history_file(root), values, error)) {
        return false;
    }
    const auto count = std::min<std::size_t>(get_u32(values, "count", 0), kHistoryLimit);
    for (std::size_t index = 0; index < count; ++index) {
        HistoryEntry entry;
        const auto prefix = "entry" + std::to_string(index) + "_";
        entry.epoch = get_u32(values, prefix + "epoch", 0);
        entry.mood = get_string(values, prefix + "mood");
        entry.text = get_string(values, prefix + "text");
        history.push_back(std::move(entry));
    }
    return true;
}

bool save_history(const std::filesystem::path& root,
                  const std::vector<HistoryEntry>& history,
                  std::string& error) {
    std::ostringstream output;
    output << "[history]\n";
    const auto count = std::min(history.size(), kHistoryLimit);
    output << "count=" << count << '\n';
    for (std::size_t index = 0; index < count; ++index) {
        const auto prefix = "entry" + std::to_string(index) + "_";
        output << prefix << "epoch=" << history[index].epoch << '\n';
        output << prefix << "mood=" << escape_value(history[index].mood) << '\n';
        output << prefix << "text=" << escape_value(history[index].text) << '\n';
    }
    return write_file(history_file(root), output.str(), error);
}

bool load_chat(const std::filesystem::path& root, ChatState& chat, std::string& error) {
    chat = ChatState{};
    std::unordered_map<std::string, std::string> values;
    if (!load_file(chat_file(root), values, error)) {
        return false;
    }
    chat.thread_open = get_bool(values, "thread_open", false);
    chat.thread_waiting = get_bool(values, "thread_waiting", false);
    chat.thread_topic = get_string(values, "thread_topic");
    chat.thread_at = get_u32(values, "thread_at", 0);
    const auto count = std::min<std::size_t>(
        get_u32(values, "message_count", 0), kChatHistoryLimit);
    for (std::size_t index = 0; index < count; ++index) {
        ChatMessage message;
        const auto prefix = "message" + std::to_string(index) + "_";
        message.role = get_string(values, prefix + "role");
        message.content = get_string(values, prefix + "content");
        if (!message.role.empty() && !message.content.empty()) {
            chat.messages.push_back(std::move(message));
        }
    }
    return true;
}

bool save_chat(const std::filesystem::path& root, const ChatState& chat, std::string& error) {
    std::ostringstream output;
    output << "[chat]\n";
    output << "thread_open=" << (chat.thread_open ? "yes" : "no") << '\n';
    output << "thread_waiting=" << (chat.thread_waiting ? "yes" : "no") << '\n';
    output << "thread_topic=" << escape_value(chat.thread_topic) << '\n';
    output << "thread_at=" << chat.thread_at << '\n';
    std::vector<ChatMessage> trimmed;
    const auto begin = chat.messages.size() > kChatHistoryLimit
                           ? chat.messages.size() - kChatHistoryLimit
                           : 0;
    for (std::size_t index = begin; index < chat.messages.size(); ++index) {
        trimmed.push_back(chat.messages[index]);
    }
    output << "message_count=" << trimmed.size() << '\n';
    for (std::size_t index = 0; index < trimmed.size(); ++index) {
        const auto prefix = "message" + std::to_string(index) + "_";
        output << prefix << "role=" << escape_value(trimmed[index].role) << '\n';
        output << prefix << "content=" << escape_value(trimmed[index].content) << '\n';
    }
    return write_file(chat_file(root), output.str(), error);
}

bool load_trivia(const std::filesystem::path& root, TriviaState& trivia, std::string& error) {
    trivia = TriviaState{};
    std::unordered_map<std::string, std::string> values;
    if (!load_file(trivia_file(root), values, error)) {
        return false;
    }
    trivia.have_question = get_bool(values, "have_question", false);
    trivia.answered = get_bool(values, "answered", false);
    trivia.category = static_cast<std::uint8_t>(
        std::min<std::uint32_t>(get_u32(values, "category", 0), kTriviaCategoryCount - 1));
    const auto answer = get_u32(values, "answer", 0xFFFFFFFFu);
    trivia.answer = static_cast<std::int8_t>(answer <= 3 ? static_cast<int>(answer) : -1);
    const auto selected = get_u32(values, "selected", 0xFFFFFFFFu);
    trivia.selected = static_cast<std::int8_t>(selected <= 3 ? static_cast<int>(selected) : -1);
    trivia.question = get_string(values, "question");
    for (std::size_t index = 0; index < 4; ++index) {
        trivia.options[index] = get_string(values, "option" + std::to_string(index));
    }
    trivia.why = get_string(values, "why");
    trivia.asked = static_cast<std::uint16_t>(std::min<std::uint32_t>(
        get_u32(values, "asked", 0), std::numeric_limits<std::uint16_t>::max()));
    trivia.correct = static_cast<std::uint16_t>(std::min<std::uint32_t>(
        get_u32(values, "correct", 0), std::numeric_limits<std::uint16_t>::max()));
    trivia.streak = static_cast<std::uint16_t>(std::min<std::uint32_t>(
        get_u32(values, "streak", 0), std::numeric_limits<std::uint16_t>::max()));
    trivia.best_streak = static_cast<std::uint16_t>(std::min<std::uint32_t>(
        get_u32(values, "best_streak", 0), std::numeric_limits<std::uint16_t>::max()));
    trivia.last_category = static_cast<std::uint8_t>(std::min<std::uint32_t>(
        get_u32(values, "last_category", 255), 255));
    trivia.session_category = static_cast<std::uint8_t>(std::min<std::uint32_t>(
        get_u32(values, "session_category", 0), kTriviaCategoryCount - 1));
    if (!trivia.have_question || trivia.question.empty() || trivia.answer < 0) {
        trivia.have_question = false;
        trivia.answered = false;
        trivia.selected = -1;
    }
    return true;
}

bool save_trivia(const std::filesystem::path& root,
                 const TriviaState& trivia,
                 std::string& error) {
    std::ostringstream output;
    output << "[trivia]\n";
    output << "have_question=" << (trivia.have_question ? "yes" : "no") << '\n';
    output << "answered=" << (trivia.answered ? "yes" : "no") << '\n';
    output << "category=" << static_cast<int>(trivia.category) << '\n';
    output << "answer=" << static_cast<int>(trivia.answer) << '\n';
    output << "selected=" << static_cast<int>(trivia.selected) << '\n';
    output << "question=" << escape_value(trivia.question) << '\n';
    for (std::size_t index = 0; index < 4; ++index) {
        output << "option" << index << '=' << escape_value(trivia.options[index]) << '\n';
    }
    output << "why=" << escape_value(trivia.why) << '\n';
    output << "asked=" << trivia.asked << '\n';
    output << "correct=" << trivia.correct << '\n';
    output << "streak=" << trivia.streak << '\n';
    output << "best_streak=" << trivia.best_streak << '\n';
    output << "last_category=" << static_cast<int>(trivia.last_category) << '\n';
    output << "session_category=" << static_cast<int>(trivia.session_category) << '\n';
    return write_file(trivia_file(root), output.str(), error);
}

bool load_weather(const std::filesystem::path& root,
                  WeatherCache& weather,
                  std::string& error) {
    weather = WeatherCache{};
    std::unordered_map<std::string, std::string> values;
    if (!load_file(weather_file(root), values, error)) {
        return false;
    }
    weather.valid = get_bool(values, "valid", false);
    weather.has_alerts = get_bool(values, "has_alerts", false);
    weather.alert_summary = get_string(values, "alert_summary");
    weather.period_name = get_string(values, "period_name");
    weather.short_forecast = get_string(values, "short_forecast");
    weather.temperature = get_string(values, "temperature");
    weather.wind = get_string(values, "wind");
    weather.icon_kind = get_string(values, "icon_kind");
    weather.next_name = get_string(values, "next_name");
    weather.next_short = get_string(values, "next_short");
    weather.next_temperature = get_string(values, "next_temperature");
    weather.forecast_url = get_string(values, "forecast_url");
    weather.latitude = get_string(values, "latitude");
    weather.longitude = get_string(values, "longitude");
    weather.fetched_epoch = get_u32(values, "fetched_epoch", 0);
    return true;
}

bool save_weather(const std::filesystem::path& root,
                  const WeatherCache& weather,
                  std::string& error) {
    std::ostringstream output;
    output << "[weather]\n";
    output << "valid=" << (weather.valid ? "yes" : "no") << '\n';
    output << "has_alerts=" << (weather.has_alerts ? "yes" : "no") << '\n';
    output << "alert_summary=" << escape_value(weather.alert_summary) << '\n';
    output << "period_name=" << escape_value(weather.period_name) << '\n';
    output << "short_forecast=" << escape_value(weather.short_forecast) << '\n';
    output << "temperature=" << escape_value(weather.temperature) << '\n';
    output << "wind=" << escape_value(weather.wind) << '\n';
    output << "icon_kind=" << escape_value(weather.icon_kind) << '\n';
    output << "next_name=" << escape_value(weather.next_name) << '\n';
    output << "next_short=" << escape_value(weather.next_short) << '\n';
    output << "next_temperature=" << escape_value(weather.next_temperature) << '\n';
    output << "forecast_url=" << escape_value(weather.forecast_url) << '\n';
    output << "latitude=" << escape_value(weather.latitude) << '\n';
    output << "longitude=" << escape_value(weather.longitude) << '\n';
    output << "fetched_epoch=" << weather.fetched_epoch << '\n';
    return write_file(weather_file(root), output.str(), error);
}

void clear_quota(Memory& memory) {
    memory.day_key = 0;
    memory.day_count = 0;
    memory.quota_epoch = 0;
}

void clear_chat(ChatState& chat) {
    chat = ChatState{};
}

void reset_trivia(TriviaState& trivia) {
    trivia = TriviaState{};
}

} // namespace platform::autobot
