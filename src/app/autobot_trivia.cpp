/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#include "autobot_trivia.h"

#include <algorithm>
#include <cctype>
#include <string>
#include <string_view>

namespace app {
namespace {

constexpr std::array<const char*, 5> kCategoryGuides = {{
    "biology, chemistry, physics, astronomy, earth science",
    "world history, U.S. history, ancient civilizations, famous historical events and figures",
    "countries, capitals, rivers, mountains, oceans, continents, landmarks",
    "simple arithmetic, percentages, fractions, or short word problems with one exact numeric answer",
    "vocabulary, definitions, spelling, grammar, and word meanings",
}};

std::string trim_copy(std::string value) {
    const auto not_space = [](unsigned char ch) { return !std::isspace(ch); };
    value.erase(value.begin(), std::find_if(value.begin(), value.end(), not_space));
    value.erase(std::find_if(value.rbegin(), value.rend(), not_space).base(), value.end());
    return value;
}

std::string upper_copy(std::string value) {
    std::transform(value.begin(), value.end(), value.begin(), [](unsigned char ch) {
        return static_cast<char>(std::toupper(ch));
    });
    return value;
}

std::string clean_trivia_text(std::string_view raw, std::size_t max_chars) {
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
        if (ch == '`' || ch == '#') {
            continue;
        }
        output.push_back(ch);
        last_space = false;
    }
    output = trim_copy(std::move(output));
    while (output.size() > 1) {
        const char first = output.front();
        const char last = output.back();
        if ((first == '"' && last == '"') || (first == '\'' && last == '\'')) {
            output = trim_copy(output.substr(1, output.size() - 2));
        }
        else {
            break;
        }
    }
    if (max_chars > 0 && output.size() > max_chars) {
        output = trim_copy(output.substr(0, max_chars));
    }
    return output;
}

std::string strip_markers(std::string value) {
    while (!value.empty() &&
           (value.front() == '*' || value.front() == '`' || value.front() == '#' ||
            value.front() == '"' || value.front() == '\'' || value.front() == ' ' ||
            value.front() == '-')) {
        value.erase(value.begin());
    }
    while (!value.empty() &&
           (value.back() == '*' || value.back() == '`' || value.back() == '"' ||
            value.back() == '\'' || value.back() == ' ')) {
        value.pop_back();
    }
    return value;
}

} // namespace

const char* autobot_trivia_category_name(std::uint8_t category) {
    return kAutoBotTriviaCategoryNames[std::min<std::size_t>(
        category, kAutoBotTriviaCategoryNames.size() - 1)].data();
}

std::string build_autobot_trivia_prompt(const platform::autobot::TriviaState& trivia,
                                        std::uint8_t category) {
    const auto index = std::min<std::size_t>(category, kAutoBotTriviaCategoryNames.size() - 1);
    const auto name = std::string(kAutoBotTriviaCategoryNames[index]);
    std::string prompt;
    prompt.reserve(1500);
    prompt += "You are writing ONE multiple-choice trivia question for a small-screen game.\n";
    prompt += "Category: " + name + " (" + kCategoryGuides[index] + ").\n";
    prompt += "Rules:\n";
    prompt += "- Use a well-established, unambiguous fact. For math, make sure there is exactly one exact numeric answer. Write math operators explicitly in ASCII (+ - * / =); never omit an operator or use Unicode symbols like x or /.\n";
    prompt += "- Do not use pop music, TV, movies, celebrities, sports, or current events.\n";
    prompt += "- Plain ASCII only, no markdown, no emojis.\n";
    prompt += "- Question: 15 words or fewer (max 65 characters).\n";
    prompt += "- Provide exactly four options A-D, each max 20 characters, with only one correct.\n";
    prompt += "- WHY: one short explanation, max 120 characters.\n";
    if (trivia.have_question && !trivia.question.empty()) {
        prompt += "- Do not repeat this previous question: \"";
        prompt += trivia.question.substr(0, 100);
        prompt += "\"\n";
    }
    prompt += "Output exactly these eight lines, with nothing before or after:\n";
    prompt += "CATEGORY: " + name + "\n";
    prompt += "Q: <question>\n";
    prompt += "A: <option>\n";
    prompt += "B: <option>\n";
    prompt += "C: <option>\n";
    prompt += "D: <option>\n";
    prompt += "ANSWER: <A-D>\n";
    prompt += "WHY: <explanation>\n";
    return prompt;
}

AutoBotTriviaParseResult parse_autobot_trivia_reply(std::string_view content,
                                                    std::uint8_t expected_category) {
    AutoBotTriviaParseResult result;
    result.category = std::min<std::uint8_t>(
        expected_category,
        static_cast<std::uint8_t>(kAutoBotTriviaCategoryNames.size() - 1));

    std::string question;
    std::array<std::string, 4> options;
    std::string why;
    int answer = -1;

    std::string text(content);
    std::size_t pos = 0;
    while (pos < text.size()) {
        const auto newline = text.find('\n', pos);
        std::string line = newline == std::string::npos
                               ? text.substr(pos)
                               : text.substr(pos, newline - pos);
        line = trim_copy(std::move(line));
        while (!line.empty() &&
               (line.front() == '*' || line.front() == '#' ||
                line.front() == '-' || line.front() == '`')) {
            line.erase(line.begin());
        }
        line = trim_copy(std::move(line));
        const auto upper = upper_copy(line);
        const auto value_after = [&](std::string_view marker) {
            return strip_markers(trim_copy(line.substr(marker.size())));
        };
        if (upper.rfind("Q:", 0) == 0) {
            question = value_after("Q:");
        }
        else if (upper.rfind("A:", 0) == 0) {
            options[0] = value_after("A:");
        }
        else if (upper.rfind("B:", 0) == 0) {
            options[1] = value_after("B:");
        }
        else if (upper.rfind("C:", 0) == 0) {
            options[2] = value_after("C:");
        }
        else if (upper.rfind("D:", 0) == 0) {
            options[3] = value_after("D:");
        }
        else if (upper.rfind("ANSWER:", 0) == 0) {
            auto answer_text = upper_copy(value_after("ANSWER:"));
            if (!answer_text.empty() && answer_text.front() >= 'A' &&
                answer_text.front() <= 'D') {
                answer = answer_text.front() - 'A';
            }
        }
        else if (upper.rfind("WHY:", 0) == 0) {
            why = value_after("WHY:");
        }
        if (newline == std::string::npos) {
            break;
        }
        pos = newline + 1;
    }

    result.question = clean_trivia_text(question, 110);
    for (std::size_t index = 0; index < options.size(); ++index) {
        result.options[index] = clean_trivia_text(options[index], 22);
    }
    result.why = clean_trivia_text(why, 140);
    result.answer = static_cast<std::int8_t>(answer);
    const bool valid = !result.question.empty() &&
                       !result.options[0].empty() && !result.options[1].empty() &&
                       !result.options[2].empty() && !result.options[3].empty() &&
                       answer >= 0 && answer <= 3;
    if (!valid) {
        result.ok = false;
        result.error = "Trivia format error";
        return result;
    }
    result.ok = true;
    return result;
}

} // namespace app
