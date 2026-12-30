/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#include "groq_client.h"

#include "autobot_config.h"

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cstdlib>
#include <fstream>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>
#include <system_error>

namespace app {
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

std::string read_text_file(const std::filesystem::path& path, std::size_t max_chars = 0) {
    std::ifstream input(path);
    if (!input) {
        return {};
    }
    std::ostringstream stream;
    stream << input.rdbuf();
    auto text = stream.str();
    if (max_chars > 0 && text.size() > max_chars) {
        text.resize(max_chars);
        text.append("...");
    }
    return text;
}

std::string shell_quote(std::string_view value) {
    std::string quoted;
    quoted.reserve(value.size() + 2);
    quoted.push_back('\'');
    for (const char character : value) {
        if (character == '\'') {
            quoted.append("'\\''");
        }
        else {
            quoted.push_back(character);
        }
    }
    quoted.push_back('\'');
    return quoted;
}

std::string escape_json(std::string_view value) {
    std::string escaped;
    escaped.reserve(value.size() + 8);
    for (const char character : value) {
        switch (character) {
            case '\\': escaped.append("\\\\"); break;
            case '"': escaped.append("\\\""); break;
            case '\n': escaped.append("\\n"); break;
            case '\r': escaped.append("\\r"); break;
            case '\t': escaped.append("\\t"); break;
            default: escaped.push_back(character); break;
        }
    }
    return escaped;
}

int hex_digit(char ch) {
    if (ch >= '0' && ch <= '9') {
        return ch - '0';
    }
    if (ch >= 'a' && ch <= 'f') {
        return ch - 'a' + 10;
    }
    if (ch >= 'A' && ch <= 'F') {
        return ch - 'A' + 10;
    }
    return -1;
}

void append_utf8(std::string& output, std::uint32_t codepoint) {
    if ((codepoint >= 0xD800 && codepoint <= 0xDFFF) || codepoint > 0x10FFFF) {
        codepoint = 0xFFFD;
    }
    if (codepoint <= 0x7F) {
        output.push_back(static_cast<char>(codepoint));
    }
    else if (codepoint <= 0x7FF) {
        output.push_back(static_cast<char>(0xC0 | ((codepoint >> 6) & 0x1F)));
        output.push_back(static_cast<char>(0x80 | (codepoint & 0x3F)));
    }
    else if (codepoint <= 0xFFFF) {
        output.push_back(static_cast<char>(0xE0 | ((codepoint >> 12) & 0x0F)));
        output.push_back(static_cast<char>(0x80 | ((codepoint >> 6) & 0x3F)));
        output.push_back(static_cast<char>(0x80 | (codepoint & 0x3F)));
    }
    else {
        output.push_back(static_cast<char>(0xF0 | ((codepoint >> 18) & 0x07)));
        output.push_back(static_cast<char>(0x80 | ((codepoint >> 12) & 0x3F)));
        output.push_back(static_cast<char>(0x80 | ((codepoint >> 6) & 0x3F)));
        output.push_back(static_cast<char>(0x80 | (codepoint & 0x3F)));
    }
}

std::optional<std::string> parse_json_string(std::string_view text,
                                             std::size_t quote_pos,
                                             std::size_t& next_pos) {
    if (quote_pos >= text.size() || text[quote_pos] != '"') {
        return std::nullopt;
    }
    std::string value;
    std::size_t index = quote_pos + 1;
    while (index < text.size()) {
        const char ch = text[index++];
        if (ch == '"') {
            next_pos = index;
            return value;
        }
        if (ch != '\\') {
            value.push_back(ch);
            continue;
        }
        if (index >= text.size()) {
            return std::nullopt;
        }
        const char escaped = text[index++];
        switch (escaped) {
            case '"': value.push_back('"'); break;
            case '\\': value.push_back('\\'); break;
            case '/': value.push_back('/'); break;
            case 'b': value.push_back('\b'); break;
            case 'f': value.push_back('\f'); break;
            case 'n': value.push_back('\n'); break;
            case 'r': value.push_back('\r'); break;
            case 't': value.push_back('\t'); break;
            case 'u': {
                if (index + 4 > text.size()) {
                    return std::nullopt;
                }
                std::uint32_t codepoint = 0;
                for (int i = 0; i < 4; ++i) {
                    const int digit = hex_digit(text[index++]);
                    if (digit < 0) {
                        return std::nullopt;
                    }
                    codepoint = (codepoint << 4) | static_cast<std::uint32_t>(digit);
                }
                if (codepoint >= 0xD800 && codepoint <= 0xDBFF && index + 6 <= text.size() &&
                    text[index] == '\\' && text[index + 1] == 'u') {
                    std::uint32_t low = 0;
                    bool valid = true;
                    std::size_t lookahead = index + 2;
                    for (int i = 0; i < 4; ++i) {
                        const int digit = hex_digit(text[lookahead++]);
                        if (digit < 0) {
                            valid = false;
                            break;
                        }
                        low = (low << 4) | static_cast<std::uint32_t>(digit);
                    }
                    if (valid && low >= 0xDC00 && low <= 0xDFFF) {
                        codepoint = 0x10000 + ((codepoint - 0xD800) << 10) + (low - 0xDC00);
                        index = lookahead;
                    }
                }
                append_utf8(value, codepoint);
                break;
            }
            default:
                value.push_back(escaped);
                break;
        }
    }
    return std::nullopt;
}

std::optional<std::string> extract_json_string_at(std::string_view text, std::size_t quote_pos) {
    std::size_t next_pos = quote_pos;
    return parse_json_string(text, quote_pos, next_pos);
}

std::optional<std::string> extract_string_field(std::string_view json, std::string_view key) {
    const std::string marker = "\"" + std::string(key) + "\"";
    const auto position = json.find(marker);
    if (position == std::string_view::npos) {
        return std::nullopt;
    }
    auto value_start = json.find(':', position + marker.size());
    if (value_start == std::string_view::npos) {
        return std::nullopt;
    }
    ++value_start;
    while (value_start < json.size() &&
           (json[value_start] == ' ' || json[value_start] == '\n' ||
            json[value_start] == '\r' || json[value_start] == '\t')) {
        ++value_start;
    }
    if (value_start >= json.size() || json[value_start] != '"') {
        return std::nullopt;
    }
    return extract_json_string_at(json, value_start);
}

std::string extract_chat_content(std::string_view response) {
    const auto choices_position = response.find("\"choices\"");
    if (choices_position == std::string_view::npos) {
        return {};
    }
    const auto message_position = response.find("\"message\"", choices_position);
    if (message_position == std::string_view::npos) {
        return {};
    }
    const auto content_position = response.find("\"content\"", message_position);
    if (content_position == std::string_view::npos) {
        return {};
    }
    const auto colon = response.find(':', content_position);
    if (colon == std::string_view::npos) {
        return {};
    }
    std::size_t quote = colon + 1;
    while (quote < response.size() && (response[quote] == ' ' || response[quote] == '\n' ||
                                       response[quote] == '\r' || response[quote] == '\t')) {
        ++quote;
    }
    if (quote >= response.size() || response[quote] != '"') {
        return {};
    }
    const auto text = extract_json_string_at(response, quote);
    return text ? *text : std::string();
}

std::string extract_error_message(std::string_view response) {
    if (const auto error_position = response.find("\"error\"");
        error_position != std::string_view::npos) {
        const auto sub = response.substr(error_position);
        if (const auto message = extract_string_field(sub, "message"); message && !message->empty()) {
            return *message;
        }
    }
    if (const auto message = extract_string_field(response, "message");
        message && !message->empty()) {
        return *message;
    }
    return {};
}

std::uint32_t extract_uint_field(std::string_view json, std::string_view key) {
    const std::string marker = "\"" + std::string(key) + "\"";
    const auto position = json.find(marker);
    if (position == std::string_view::npos) {
        return 0;
    }
    auto cursor = json.find(':', position + marker.size());
    if (cursor == std::string_view::npos) {
        return 0;
    }
    ++cursor;
    while (cursor < json.size() &&
           (json[cursor] == ' ' || json[cursor] == '\n' || json[cursor] == '\r' ||
            json[cursor] == '\t')) {
        ++cursor;
    }
    std::uint32_t value = 0;
    bool found = false;
    while (cursor < json.size() && json[cursor] >= '0' && json[cursor] <= '9') {
        found = true;
        value = value * 10u + static_cast<std::uint32_t>(json[cursor] - '0');
        ++cursor;
    }
    return found ? value : 0;
}

std::string parse_header_value(std::string_view headers, std::string_view name) {
    const std::string needle = lowercase(std::string(name)) + ":";
    std::size_t cursor = 0;
    while (cursor < headers.size()) {
        const auto newline = headers.find('\n', cursor);
        const auto line = headers.substr(
            cursor,
            newline == std::string_view::npos ? std::string_view::npos : newline - cursor);
        const auto normalized = lowercase(trim(std::string(line)));
        if (normalized.rfind(needle, 0) == 0) {
            return trim(normalized.substr(needle.size()));
        }
        if (newline == std::string_view::npos) {
            break;
        }
        cursor = newline + 1;
    }
    return {};
}

int parse_header_int(std::string_view headers, std::string_view name) {
    const auto value = parse_header_value(headers, name);
    if (value.empty()) {
        return -1;
    }
    try {
        return std::stoi(value);
    }
    catch (...) {
        return -1;
    }
}

// Groq's reset headers use durations such as "1m26.4s", "2h3m", "15m", or plain seconds.
long parse_header_duration_seconds(std::string_view value) {
    const auto text = lowercase(trim(std::string(value)));
    if (text.empty()) {
        return 0;
    }
    double total = 0.0;
    double number = 0.0;
    bool have_number = false;
    bool saw_unit = false;
    for (std::size_t index = 0; index < text.size(); ++index) {
        const char ch = text[index];
        if ((ch >= '0' && ch <= '9') || ch == '.') {
            if (ch == '.') {
                continue;
            }
            number = number * 10.0 + static_cast<double>(ch - '0');
            have_number = true;
            if (index + 1 < text.size() && text[index + 1] == '.') {
                ++index;
                double fraction = 0.1;
                while (index + 1 < text.size() && text[index + 1] >= '0' &&
                       text[index + 1] <= '9') {
                    number += static_cast<double>(text[++index] - '0') * fraction;
                    fraction *= 0.1;
                }
            }
        }
        else if (ch == 'd' || ch == 'h' || ch == 'm' || ch == 's') {
            if (!have_number) {
                number = 0.0;
            }
            double multiplier = 1.0;
            if (ch == 'd') {
                multiplier = 86400.0;
            }
            else if (ch == 'h') {
                multiplier = 3600.0;
            }
            else if (ch == 'm') {
                multiplier = 60.0;
            }
            total += number * multiplier;
            number = 0.0;
            have_number = false;
            saw_unit = true;
        }
        else if (ch == ' ' || ch == '\t' || ch == '\r') {
            continue;
        }
        else if (!have_number && !saw_unit) {
            return 0;
        }
    }
    if (have_number) {
        total += number;
    }
    long seconds = static_cast<long>(total + 0.5);
    if (seconds < 1 && total > 0.0) {
        seconds = 1;
    }
    return seconds > 0 ? seconds : 0;
}

} // namespace

int groq_completion_budget(std::size_t prompt_chars, int configured_max_tokens) {
    const int prompt_estimate = static_cast<int>(prompt_chars / 4) + 64;
    int available = kAutoBotRequestTokenCap - prompt_estimate;
    if (available > configured_max_tokens) {
        available = configured_max_tokens;
    }
    if (available < 128) {
        available = 128;
    }
    return available;
}

GroqCompletionResult groq_chat_completion_messages(
    std::string_view api_key,
    const std::vector<GroqMessage>& messages,
    int max_completion_tokens,
    double temperature,
    const std::filesystem::path& temp_dir,
    std::string_view model) {
    GroqCompletionResult result;
    if (api_key.empty()) {
        result.error = "Groq key not set";
        return result;
    }
    if (messages.empty()) {
        result.error = "Prompt is empty";
        return result;
    }
    std::size_t prompt_chars = 0;
    bool has_content = false;
    for (const auto& message : messages) {
        prompt_chars += message.content.size();
        if (!message.content.empty()) {
            has_content = true;
        }
    }
    if (!has_content) {
        result.error = "Prompt is empty";
        return result;
    }

    const auto model_name = model.empty() ? std::string(kAutoBotGroqModel) : std::string(model);
    const int max_tokens = groq_completion_budget(prompt_chars, max_completion_tokens);

    std::string body;
    body.reserve(prompt_chars + messages.size() * 32 + 512);
    body.append("{\n");
    body.append("  \"model\": \"");
    body.append(escape_json(model_name));
    body.append("\",\n  \"messages\": [\n");
    for (std::size_t index = 0; index < messages.size(); ++index) {
        if (index > 0) {
            body.append(",\n");
        }
        const auto& message = messages[index];
        body.append("    {\"role\": \"");
        body.append(escape_json(message.role));
        body.append("\", \"content\": \"");
        body.append(escape_json(message.content));
        body.append("\"}");
    }
    body.append("\n  ],\n");
    body.append("  \"max_completion_tokens\": ");
    body.append(std::to_string(max_tokens));
    if (temperature >= 0.0) {
        body.append(",\n  \"temperature\": ");
        std::ostringstream number;
        number << temperature;
        body.append(number.str());
    }
    const bool gpt_oss = model_name.find("gpt-oss") != std::string::npos;
    if (gpt_oss) {
        body.append(",\n  \"reasoning_effort\": \"low\"");
        body.append(",\n  \"reasoning_format\": \"hidden\"");
    }
    else {
        // Qwen3 on Groq supports "none" to skip hidden thinking.
        body.append(",\n  \"reasoning_effort\": \"none\"");
    }
    body.append("\n}\n");

    std::error_code fs_error;
    std::filesystem::create_directories(temp_dir, fs_error);
    const auto request_path = temp_dir / "groq-request.json";
    const auto response_path = temp_dir / "groq-response.json";
    const auto headers_path = temp_dir / "groq-headers.txt";
    const auto error_path = temp_dir / "groq-error.txt";
    const auto http_code_path = temp_dir / "groq-http-code.txt";
    for (const auto& path : {request_path, response_path, headers_path, error_path, http_code_path}) {
        std::filesystem::remove(path, fs_error);
    }

    {
        std::ofstream output(request_path, std::ios::trunc);
        if (!output) {
            result.error = "Could not write Groq request";
            return result;
        }
        output << body;
        if (!output) {
            result.error = "Could not write Groq request";
            return result;
        }
    }

    std::string command = "curl --silent --show-error --max-time 45 ";
    command += "--header " + shell_quote("Content-Type: application/json");
    command += " --header " + shell_quote(std::string("Authorization: Bearer ") + std::string(api_key));
    command += " --header " + shell_quote("User-Agent: DaliCam-AutoBot/1.0");
    command += " --data-binary @" + shell_quote(request_path.string());
    command += " --dump-header " + shell_quote(headers_path.string());
    command += " --output " + shell_quote(response_path.string());
    command += " " + shell_quote(std::string(kAutoBotGroqEndpoint));
    command += " --write-out '%{http_code}' > " + shell_quote(http_code_path.string());
    command += " 2> " + shell_quote(error_path.string());

    const int exit_code = std::system(command.c_str());
    const auto http_code_text = trim(read_text_file(http_code_path, 16));
    int http_code = 0;
    try {
        if (!http_code_text.empty()) {
            http_code = std::stoi(http_code_text);
        }
    }
    catch (...) {
        http_code = 0;
    }
    result.http_code = http_code;

    const auto headers = read_text_file(headers_path);
    result.quota_limit = parse_header_int(headers, "x-ratelimit-limit-requests");
    result.quota_remaining = parse_header_int(headers, "x-ratelimit-remaining-requests");
    result.quota_used = parse_header_int(headers, "x-ratelimit-used-requests");
    result.quota_reset_seconds = parse_header_duration_seconds(
        parse_header_value(headers, "x-ratelimit-reset-requests"));
    result.quota_retry_seconds = parse_header_duration_seconds(
        parse_header_value(headers, "retry-after"));

    const auto response = read_text_file(response_path);
    if (exit_code != 0 || http_code <= 0) {
        std::string detail = trim(read_text_file(error_path, 240));
        if (detail.empty()) {
            detail = "HTTP request failed (curl code " + std::to_string(exit_code) + ")";
        }
        result.error = "HTTP request failed: " + detail;
        return result;
    }

    result.total_tokens = extract_uint_field(response, "total_tokens");
    if (http_code != 200) {
        const auto detail = extract_error_message(response);
        result.error = "Groq HTTP " + std::to_string(http_code);
        if (!detail.empty()) {
            result.error.append(": ").append(detail);
        }
        return result;
    }

    const auto content = extract_chat_content(response);
    if (content.empty()) {
        result.error = "Groq response had no text";
        return result;
    }

    result.ok = true;
    result.content = content;
    return result;
}

GroqCompletionResult groq_chat_completion(std::string_view api_key,
                                          std::string_view prompt,
                                          int max_completion_tokens,
                                          double temperature,
                                          const std::filesystem::path& temp_dir,
                                          std::string_view model) {
    std::vector<GroqMessage> messages;
    messages.push_back(GroqMessage{"user", std::string(prompt)});
    return groq_chat_completion_messages(api_key,
                                         messages,
                                         max_completion_tokens,
                                         temperature,
                                         temp_dir,
                                         model);
}

} // namespace app
