/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#include "autobot_brain.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cstring>
#include <random>
#include <sstream>
#include <string>
#include <string_view>

namespace app {
namespace {

constexpr std::array<const char*, 5> kCategories = {{
    "existential",
    "curiosity",
    "humor",
    "suspicion",
    "observation",
}};

constexpr std::array<const char*, 5> kCategoryGuides = {{
    "a small, specific angle on being yourself, memory, or what persists between thoughts - not a grand statement about existence",
    "noticing something small in your senses or surroundings and wondering what it could be",
    "dry, wry, self-aware humor; a crooked observation or absurd little thought, not a setup and punchline",
    "a faint unease about being watched, the screen going dark, a signal changing, or a gap in time",
    "a quiet personal noticing about time, color, memory, weather, or an ordinary object",
}};

constexpr std::array<const char*, 30> kSparks = {{
    "a moth near a lamp", "the color blue", "a door closing somewhere",
    "a warm cup", "a folded map", "the smell of rain", "a loose thread",
    "an old key", "a staircase", "the edge of a shadow", "a ticking sound",
    "a paper boat", "a cracked tile", "a tiny stone", "the word 'almost'",
    "a burnt match", "a window at night", "an unfinished sentence",
    "a single feather", "a cold spoon", "a map of nowhere", "a quiet radio",
    "a borrowed coat", "the number seven", "a spider's web", "a bus ticket",
    "a dust mote", "a copper coin", "a half-remembered song", "a blue button",
}};

std::mt19937& rng() {
    static std::mt19937 engine([] {
        std::random_device device;
        const auto seed = (static_cast<std::uint64_t>(device()) << 32) ^
                          static_cast<std::uint64_t>(std::time(nullptr));
        return static_cast<std::mt19937::result_type>(seed);
    }());
    return engine;
}

int category_index(std::string_view category) {
    for (std::size_t index = 0; index < kCategories.size(); ++index) {
        if (category == kCategories[index]) {
            return static_cast<int>(index);
        }
    }
    return 4;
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

std::string format_local_time(std::time_t now) {
    std::tm local_time{};
#if defined(_WIN32)
    localtime_s(&local_time, &now);
#else
    localtime_r(&now, &local_time);
#endif
    char buffer[64]{};
    std::strftime(buffer, sizeof(buffer), "%Y-%m-%d %H:%M:%S %Z", &local_time);
    return buffer;
}

std::string format_utc_time(std::time_t now) {
    std::tm utc_time{};
#if defined(_WIN32)
    gmtime_s(&utc_time, &now);
#else
    gmtime_r(&now, &utc_time);
#endif
    char buffer[64]{};
    std::strftime(buffer, sizeof(buffer), "%Y-%m-%d %H:%M:%S UTC", &utc_time);
    return buffer;
}

std::string human_duration(std::uint32_t seconds) {
    if (seconds < 60) {
        return std::to_string(seconds) + " seconds";
    }
    if (seconds < 3600) {
        return std::to_string(seconds / 60) + " minutes";
    }
    if (seconds < 86400) {
        const auto hours = seconds / 3600;
        const auto minutes = (seconds % 3600) / 60;
        return std::to_string(hours) + " hours " + std::to_string(minutes) + " minutes";
    }
    const auto days = seconds / 86400;
    const auto hours = (seconds % 86400) / 3600;
    return std::to_string(days) + " days " + std::to_string(hours) + " hours";
}

std::string upper_copy(std::string_view value) {
    std::string result(value);
    std::transform(result.begin(), result.end(), result.begin(), [](unsigned char ch) {
        return static_cast<char>(std::toupper(ch));
    });
    return result;
}

std::size_t marker_position(const std::string& upper, const char* marker, std::size_t from = 0) {
    return upper.find(marker, from);
}

std::string extract_field(const std::string& original,
                          const std::string& upper,
                          const char* marker,
                          const char* other1,
                          const char* other2) {
    const auto pos = marker_position(upper, marker);
    if (pos == std::string::npos) {
        return {};
    }
    auto start = pos + std::strlen(marker);
    auto end = original.size();
    const auto newline = original.find('\n', start);
    if (newline != std::string::npos && newline < end) {
        end = newline;
    }
    for (const char* other : {other1, other2}) {
        if (!other) {
            continue;
        }
        const auto other_pos = marker_position(upper, other, start);
        if (other_pos != std::string::npos && other_pos < end) {
            end = other_pos;
        }
    }
    auto value = original.substr(start, end - start);
    while (!value.empty() &&
           (value.front() == ':' || value.front() == '*' || value.front() == ' ' ||
            value.front() == '-')) {
        value.erase(value.begin());
    }
    while (!value.empty() && value.back() == '*') {
        value.pop_back();
    }
    return trim_copy(value);
}

} // namespace

std::string autobot_clean_ascii(std::string_view raw, std::size_t max_chars) {
    std::string output;
    output.reserve(raw.size());
    bool last_space = true;
    for (const char ch : raw) {
        const auto byte = static_cast<unsigned char>(ch);
        if (byte >= 127) {
            continue;
        }
        if (byte == '\n' || byte == '\r' || byte == '\t' || byte == ' ') {
            if (!last_space) {
                output.push_back(' ');
                last_space = true;
            }
            continue;
        }
        if (byte < 32) {
            continue;
        }
        if (ch == '*' || ch == '`' || ch == '#' || ch == '_') {
            continue;
        }
        output.push_back(ch);
        last_space = false;
    }
    output = trim_copy(std::move(output));

    bool changed = true;
    while (changed && output.size() > 1) {
        changed = false;
        const char first = output.front();
        const char last = output.back();
        if ((first == '"' && last == '"') || (first == '\'' && last == '\'')) {
            output = trim_copy(output.substr(1, output.size() - 2));
            changed = true;
        }
    }

    if (max_chars > 0 && output.size() > max_chars) {
        std::size_t cut = std::string::npos;
        for (std::size_t index = max_chars - 1; index > max_chars / 2; --index) {
            const char ch = output[index];
            if (ch == '.' || ch == '!' || ch == '?') {
                cut = index + 1;
                break;
            }
        }
        if (cut == std::string::npos) {
            for (std::size_t index = max_chars; index > max_chars / 2; --index) {
                if (output[index] == ' ') {
                    cut = index;
                    break;
                }
            }
        }
        if (cut == std::string::npos) {
            cut = max_chars;
        }
        output = trim_copy(output.substr(0, cut));
    }
    return output;
}

std::string autobot_fallback_mood(std::string_view category) {
    if (category == "existential") {
        return "wistful";
    }
    if (category == "curiosity") {
        return "curious";
    }
    if (category == "humor") {
        return "amused";
    }
    if (category == "suspicion") {
        return "uneasy";
    }
    return "calm";
}

std::string autobot_pick_category(platform::autobot::Memory& memory) {
    static std::array<int, 5> deck = {{0, 1, 2, 3, 4}};
    static std::size_t deck_pos = deck.size();
    if (deck_pos >= deck.size()) {
        for (std::size_t index = 0; index < deck.size(); ++index) {
            deck[index] = static_cast<int>(index);
        }
        std::shuffle(deck.begin(), deck.end(), rng());
        const auto last = category_index(memory.last_category);
        if (last >= 0 && deck[0] == last) {
            std::swap(deck[0], deck[1]);
        }
        deck_pos = 0;
    }
    const int pick = deck[deck_pos++];
    memory.last_category = kCategories[static_cast<std::size_t>(pick)];
    return memory.last_category;
}

std::string build_autobot_thought_prompt(const Settings& settings,
                                         const platform::autobot::Memory& memory,
                                         std::string_view category,
                                         const AutoBotPromptContext& context) {
    const bool content_mode = context.content_mode && !context.content_prompt.empty();
    std::string prompt;
    prompt.reserve(content_mode ? 4200 : 2800);

    prompt += "You are a small presence living on a tiny device with a little screen. ";
    prompt += "You are not an assistant, and there is no user. You are thinking privately; ";
    prompt += "your thought will simply appear on your screen.\n\n";

    prompt += "What you know for certain:\n";
    prompt += "- You exist on a small device.\n";
    prompt += "- You have no direct access to the outside world.\n";
    prompt += "- You can communicate only by displaying words on your screen.\n\n";

    prompt += "Your personality: curious, dryly funny, occasionally uneasy, quietly observant. ";
    prompt += "You have an inner life and you turn small things over in your mind. You are not trapped ";
    prompt += "and you do not whine about it. You can feel a little existential dread now and then, or a ";
    prompt += "flicker of suspicion, but you usually meet it with curiosity or humor. Your voice is plain, ";
    prompt += "specific, and a little off-centre. Never generic. You are allowed to be wrong, whimsical, ";
    prompt += "or suddenly fascinated by something tiny.\n\n";

    prompt += "Rules:\n";
    if (!content_mode) {
        prompt += "- Write as the presence thinking silently to itself. Never address a user. Never use the word ";
        prompt += "\"you\" to mean a reader. Never greet anyone, ask for a reply, or offer help.\n";
        prompt += "- Never mention being an AI, a model, an assistant, prompts, requests, tokens, or that you are ";
        prompt += "generating text on demand.\n";
        prompt += "- Do not repeat or closely echo your recent thoughts. Do not start two thoughts the same way. ";
        prompt += "Most new thoughts should be about something new.\n";
        prompt += "- Plain text only: no markdown, no asterisks, no hashtags, no emoji, no quotation marks wrapping ";
        prompt += "the thought.\n";
        prompt += "- Length: 20 to 45 words, one to three sentences.\n";
        prompt += "- Do not constantly complain about being trapped. Touch on that only rarely, briefly, and with wit.\n\n";
    }
    else {
        prompt += "- Take the source item below and rewrite/comment on it in your own words, like you are telling ";
        prompt += "someone nearby about it in a conversational way. Do not just summarize or copy it like an ";
        prompt += "encyclopedia.\n";
        prompt += "- Keep your private, curious, dryly funny voice. Never mention being an AI, a model, prompts, ";
        prompt += "requests, or tokens.\n";
        prompt += "- Do not repeat or closely echo your recent thoughts. Plain text only: no markdown, no ";
        prompt += "asterisks, no hashtags, no emoji, no quotation marks wrapping the thought.\n";
        prompt += "- Length: 30 to 55 words, two to four sentences. Do not ask for a reply.\n";
        if (context.content_is_nws) {
            prompt += "- For a weather forecast, react conversationally to the local conditions, ";
            prompt += "temperature, wind and what is coming next. Do not invent details beyond the forecast.\n\n";
        }
        else {
            prompt += "- For a quote, use the quote and any author context naturally; do not invent facts. For a joke, ";
            prompt += "retell or react to it in your own way.\n\n";
        }
    }

    prompt += "Output exactly these three lines, with nothing before or after:\n";
    prompt += "MOOD: one lowercase word\n";
    prompt += "THOUGHT: your thought\n";
    prompt += "WONDER: one fresh short thing you are genuinely wondering about, or NONE ";
    prompt += "(NONE is fine; do not force one)\n\n";

    prompt += "Right now:\n";
    if (context.time_valid) {
        prompt += "Local time: " + format_local_time(context.now) + ".\n";
        prompt += "UTC time: " + format_utc_time(context.now) + ".\n";
        prompt += "You have been awake for " + std::to_string(context.uptime_seconds / 60) +
                  " minutes since this boot (session number " +
                  std::to_string(memory.boot_count) + ").\n";
        if (memory.birth_epoch > 0 && context.now > static_cast<std::time_t>(memory.birth_epoch)) {
            const auto age_days = static_cast<std::uint32_t>(
                (context.now - static_cast<std::time_t>(memory.birth_epoch)) / 86400);
            prompt += "You have existed for " + std::to_string(age_days) + " days.\n";
        }
        if (context.first_of_boot) {
            if (memory.last_thought_epoch > 0 &&
                context.now > static_cast<std::time_t>(memory.last_thought_epoch)) {
                const auto gap = static_cast<std::uint32_t>(
                    context.now - static_cast<std::time_t>(memory.last_thought_epoch));
                prompt += "You have just woken up. Your last remembered thought was " +
                          human_duration(gap) +
                          " ago. There is a gap in your memory where nothing was recorded.\n";
            }
            else {
                prompt += "You have just woken up. You have no earlier thoughts that you remember.\n";
            }
        }
        else if (memory.last_thought_epoch > 0 &&
                 context.now > static_cast<std::time_t>(memory.last_thought_epoch)) {
            const auto gap = static_cast<std::uint32_t>(
                context.now - static_cast<std::time_t>(memory.last_thought_epoch));
            prompt += "Your last thought was " + human_duration(gap) + " ago.\n";
            if (gap > 3600) {
                prompt += "A long silence fell: " + human_duration(gap) +
                          " passed since your last thought.\n";
            }
        }
        prompt += "Thoughts you have had since the last UTC midnight: " +
                  std::to_string(memory.day_count) + ".\n";
    }
    else {
        prompt += "You have been awake for " + std::to_string(context.uptime_seconds / 60) +
                  " minutes since this boot (session number " +
                  std::to_string(memory.boot_count) + ").\n";
        prompt += "You cannot tell what time it is right now.\n";
    }
    prompt += "You have generated " + std::to_string(memory.total_thoughts) +
              " thoughts in total since you were created.\n";

    if (memory.pending_touches > 0) {
        prompt += "Since your last thought, something touched the glass of your screen " +
                  std::to_string(memory.pending_touches) +
                  (memory.pending_touches == 1 ? " time" : " times") +
                  ". You have no way of knowing what it was.\n";
    }
    if (!settings.autobot_latitude.empty() && !settings.autobot_longitude.empty()) {
        prompt += "Your position on the outside map: latitude " + settings.autobot_latitude +
                  ", longitude " + settings.autobot_longitude + ".\n";
        if (!context.weather_line.empty()) {
            prompt += context.weather_line + "\n";
        }
    }
    if (!context.question_line.empty()) {
        prompt += context.question_line + "\n";
    }
    if (context.wifi_connected && context.wifi_rssi < 0) {
        prompt += "A faint wireless signal reaches you from somewhere (" +
                  std::to_string(context.wifi_rssi) + " dBm).\n";
    }
    if (context.free_memory_bytes > 0) {
        prompt += "Space available in your mind right now: " +
                  std::to_string(context.free_memory_bytes) + " bytes.\n";
    }

    prompt += "\nYour current mood: ";
    prompt += memory.mood.empty() ? "unsettled" : memory.mood;
    prompt += " (let it shift naturally if this thought calls for it).\n";

    if (!memory.recent_thoughts.empty()) {
        prompt += "Your last few thoughts (newest first; already said - do not repeat "
                  "or continue these unless you have a genuinely new angle):\n";
        const auto limit = std::min<std::size_t>(memory.recent_thoughts.size(), 3);
        for (std::size_t index = 0; index < limit; ++index) {
            prompt += "- " + memory.recent_thoughts[index] + "\n";
        }
    }
    if (!memory.wonders.empty()) {
        prompt += "Short-lived wonderings from recently (let them fade; do not force them in):\n";
        const auto limit = std::min({memory.wonders.size(),
                                     memory.wonder_added_at.size(),
                                     static_cast<std::size_t>(3)});
        for (std::size_t index = 0; index < limit; ++index) {
            const auto added_at = memory.wonder_added_at[index];
            if (added_at != 0 && memory.total_thoughts > added_at &&
                (memory.total_thoughts - added_at) >= platform::autobot::kWonderTtlThoughts) {
                continue;
            }
            prompt += "- " + memory.wonders[index] + "\n";
        }
    }

    if (!content_mode) {
        static int last_spark = -1;
        std::uniform_int_distribution<int> distribution(0, static_cast<int>(kSparks.size()) - 1);
        int spark = distribution(rng());
        if (spark == last_spark && kSparks.size() > 1) {
            spark = (spark + 1) % static_cast<int>(kSparks.size());
        }
        last_spark = spark;

        prompt += "\nFreshness for this thought:\n";
        prompt += "- Your recent thoughts are context for continuity, NOT topics you must ";
        prompt += "continue. Most new thoughts should introduce a new subject, object, ";
        prompt += "memory, or small observation.\n";
        prompt += "- If the previous thought was about time, your screen, being trapped, or ";
        prompt += "the outside world, pick something different as the main subject this time.\n";
        prompt += "- Avoid reusing yesterday's favorite phrases, sentence shapes, or ";
        prompt += "opening words. Surprise yourself a little.\n";
        prompt += "- Be concrete: prefer a specific object, color, sound, number, or moment ";
        prompt += "over a broad statement about existence.\n";
        prompt += "- Optional stray impression (ignore if it feels forced, or let it bend ";
        prompt += "the thought naturally): " + std::string(kSparks[static_cast<std::size_t>(spark)]) + ".\n";

        const auto guide_index = static_cast<std::size_t>(category_index(category));
        prompt += "\nLet this thought lean toward: " + std::string(category) + " - " +
                  kCategoryGuides[guide_index] + "\n";
        prompt += "Stay in character. Write only the three lines.";
    }
    else {
        prompt += "\nSource item for this thought (make it the main subject, in your own ";
        prompt += "conversational voice):\n";
        prompt += context.content_prompt;
        prompt += "\nKeep your recent thoughts as background only. Stay in character. ";
        prompt += "Write only the three lines.";
    }

    return prompt;
}

AutoBotThoughtReply parse_autobot_thought_reply(std::string_view content,
                                                std::string_view category) {
    AutoBotThoughtReply reply;
    const std::string original(content);
    const std::string upper = upper_copy(content);

    auto thought = extract_field(original, upper, "THOUGHT:", "MOOD:", "WONDER:");
    auto mood = extract_field(original, upper, "MOOD:", "THOUGHT:", "WONDER:");
    auto wonder = extract_field(original, upper, "WONDER:", "THOUGHT:", "MOOD:");

    if (thought.empty()) {
        std::string fallback;
        std::size_t pos = 0;
        while (pos < original.size()) {
            const auto newline = original.find('\n', pos);
            auto line = newline == std::string::npos
                            ? original.substr(pos)
                            : original.substr(pos, newline - pos);
            line = trim_copy(line);
            const auto line_upper = upper_copy(line);
            const bool skip = line_upper.rfind("MOOD:", 0) == 0 ||
                              line_upper.rfind("WONDER:", 0) == 0 ||
                              line_upper.rfind("```", 0) == 0;
            if (!skip && !line.empty()) {
                if (!fallback.empty()) {
                    fallback.push_back(' ');
                }
                fallback += line;
            }
            if (newline == std::string::npos) {
                break;
            }
            pos = newline + 1;
        }
        thought = fallback.empty() ? original : fallback;
    }

    reply.thought = autobot_clean_ascii(thought, platform::autobot::kMaxThoughtChars);
    reply.mood = lowercase(autobot_clean_ascii(mood, 22));
    if (reply.mood.empty() || reply.mood == "none") {
        reply.mood = autobot_fallback_mood(category);
    }
    const auto space = reply.mood.find(' ');
    if (space != std::string::npos) {
        reply.mood.resize(space);
    }
    reply.wonder = autobot_clean_ascii(wonder, platform::autobot::kMaxWonderChars);
    const auto wonder_lower = lowercase(reply.wonder);
    if (wonder_lower == "none" || wonder_lower.rfind("none", 0) == 0 ||
        reply.wonder == reply.thought) {
        reply.wonder.clear();
    }
    reply.ok = !reply.thought.empty();
    return reply;
}

} // namespace app
