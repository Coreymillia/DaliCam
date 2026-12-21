/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#include "chat_client.h"

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>
#include <sys/wait.h>

namespace app {
namespace {

constexpr int kMaxOutputTokens = 4096;
constexpr std::string_view kGeminiEndpointPrefix =
    "https://generativelanguage.googleapis.com/v1beta/models/";
constexpr std::string_view kGeminiEndpointSuffix = ":generateContent?key=";
constexpr std::string_view kOpenAIResponsesEndpoint = "https://api.openai.com/v1/responses";
constexpr std::string_view kMetaChatCompletionsEndpoint = "https://api.meta.ai/v1/chat/completions";
constexpr std::string_view kDeepSeekChatCompletionsEndpoint = "https://api.deepseek.com/chat/completions";
constexpr int kDeepSeekMaxTokens = 8192;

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
            case '\\':
                escaped.append("\\\\");
                break;
            case '"':
                escaped.append("\\\"");
                break;
            case '\n':
                escaped.append("\\n");
                break;
            case '\r':
                escaped.append("\\r");
                break;
            case '\t':
                escaped.append("\\t");
                break;
            default:
                escaped.push_back(character);
                break;
        }
    }
    return escaped;
}

std::string read_text_file(const std::filesystem::path& path) {
    std::ifstream input(path);
    if (!input) {
        return {};
    }
    std::ostringstream stream;
    stream << input.rdbuf();
    return stream.str();
}

std::string read_file_preview(const std::filesystem::path& path, std::size_t max_chars) {
    auto text = read_text_file(path);
    if (text.size() > max_chars) {
        text.resize(max_chars);
        text.append("...");
    }
    return text;
}

bool write_text_file(const std::filesystem::path& path,
                     const std::string& content,
                     std::string& error) {
    error.clear();
    const auto parent = path.parent_path();
    if (!parent.empty()) {
        std::error_code filesystem_error;
        std::filesystem::create_directories(parent, filesystem_error);
        if (filesystem_error) {
            error = "could not create directory: " + filesystem_error.message();
            return false;
        }
    }
    std::ofstream output(path, std::ios::trunc);
    if (!output) {
        error = "could not open file for writing";
        return false;
    }
    output << content;
    if (!output) {
        error = "failed while writing file";
        return false;
    }
    return true;
}

int system_exit_code(const std::string& command) {
    const int status = std::system(command.c_str());
    if (status == -1) {
        return -1;
    }
#if defined(_WIN32)
    return status;
#else
    if (WIFEXITED(status)) {
        return WEXITSTATUS(status);
    }
    if (WIFSIGNALED(status)) {
        return 128 + WTERMSIG(status);
    }
    return status;
#endif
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
    else if (codepoint <= 0x10FFFF) {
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

std::string extract_error_message(std::string_view response) {
    if (const auto error_position = response.find("\"error\"");
        error_position != std::string_view::npos) {
        const auto sub = response.substr(error_position);
        if (const auto message = extract_string_field(sub, "message"); message && !message->empty()) {
            return *message;
        }
    }
    if (const auto message = extract_string_field(response, "message"); message && !message->empty()) {
        return *message;
    }
    return {};
}

std::string extract_meta_chat_content(std::string_view response) {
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

std::string extract_gemini_candidate_text(std::string_view response) {
    const auto candidates_position = response.find("\"candidates\"");
    const auto start = candidates_position == std::string_view::npos ? 0 : candidates_position;
    std::string combined;
    std::size_t position = start;
    constexpr std::string_view marker = "\"text\"";
    while ((position = response.find(marker, position)) != std::string_view::npos) {
        const auto colon = response.find(':', position + marker.size());
        if (colon == std::string_view::npos) {
            break;
        }
        std::size_t quote = colon + 1;
        while (quote < response.size() && (response[quote] == ' ' || response[quote] == '\n' ||
                                           response[quote] == '\r' || response[quote] == '\t')) {
            ++quote;
        }
        if (quote >= response.size() || response[quote] != '"') {
            position += marker.size();
            continue;
        }
        const auto text = extract_json_string_at(response, quote);
        if (!text) {
            break;
        }
        const auto object_start = response.rfind('{', position);
        const auto object_end = response.find('}', quote);
        if (object_start != std::string_view::npos && object_end != std::string_view::npos) {
            const auto part = response.substr(object_start, object_end - object_start);
            if (part.find("\"thought\"") != std::string_view::npos &&
                (part.find(": true") != std::string_view::npos ||
                 part.find(":true") != std::string_view::npos)) {
                position = object_end + 1;
                continue;
            }
        }
        if (!text->empty()) {
            if (!combined.empty()) {
                combined.push_back('\n');
            }
            combined += *text;
        }
        position = quote + 1;
    }
    return combined;
}

std::string extract_openai_output_text(std::string_view response) {
    std::string combined;
    std::size_t search = 0;
    constexpr std::string_view marker = "\"output_text\"";
    while (true) {
        const auto position = response.find(marker, search);
        if (position == std::string_view::npos) {
            break;
        }
        const auto object_start = response.rfind('{', position);
        const auto object_end = response.find('}', position);
        if (object_start != std::string_view::npos && object_end != std::string_view::npos) {
            const auto segment = response.substr(object_start, object_end - object_start);
            if (const auto text = extract_string_field(segment, "text"); text && !text->empty()) {
                if (!combined.empty()) {
                    combined.push_back('\n');
                }
                combined += *text;
            }
        }
        search = position + marker.size();
    }
    return combined;
}

std::string build_gemini_request(std::string_view system_prompt,
                                 const std::vector<ChatTurn>& history) {
    std::string body;
    body.append("{\n");
    if (!system_prompt.empty()) {
        body.append("  \"systemInstruction\": {\"parts\": [{\"text\": \"");
        body.append(escape_json(system_prompt));
        body.append("\"}]},\n");
    }
    body.append("  \"contents\": [\n");
    for (std::size_t index = 0; index < history.size(); ++index) {
        if (index > 0) {
            body.append(",\n");
        }
        const auto& turn = history[index];
        body.append("    {\"role\": \"");
        body.append(turn.role == "assistant" ? "model" : "user");
        body.append("\", \"parts\": [{\"text\": \"");
        body.append(escape_json(turn.content));
        body.append("\"}]}");
    }
    body.append("\n  ],\n");
    body.append("  \"generationConfig\": {\n");
    body.append("    \"temperature\": 0.7,\n");
    body.append("    \"maxOutputTokens\": ");
    body.append(std::to_string(kMaxOutputTokens));
    body.append("\n  }\n}\n");
    return body;
}

std::string build_openai_request(std::string_view model,
                                 std::string_view system_prompt,
                                 const std::vector<ChatTurn>& history) {
    std::string body;
    body.append("{\n");
    body.append("  \"model\": \"");
    body.append(escape_json(model));
    body.append("\",\n");
    if (!system_prompt.empty()) {
        body.append("  \"instructions\": \"");
        body.append(escape_json(system_prompt));
        body.append("\",\n");
    }
    body.append("  \"input\": [\n");
    for (std::size_t index = 0; index < history.size(); ++index) {
        if (index > 0) {
            body.append(",\n");
        }
        const auto& turn = history[index];
        const bool assistant = turn.role == "assistant";
        body.append("    {\"role\": \"");
        body.append(assistant ? "assistant" : "user");
        body.append("\", \"content\": [{\"type\": \"");
        body.append(assistant ? "output_text" : "input_text");
        body.append("\", \"text\": \"");
        body.append(escape_json(turn.content));
        body.append("\"}]}");
    }
    body.append("\n  ],\n");
    body.append("  \"max_output_tokens\": ");
    body.append(std::to_string(kMaxOutputTokens));
    body.append("\n}\n");
    return body;
}

std::string build_meta_request(std::string_view model,
                               std::string_view system_prompt,
                               const std::vector<ChatTurn>& history) {
    std::string body;
    body.append("{\n");
    body.append("  \"model\": \"");
    body.append(escape_json(model));
    body.append("\",\n");
    body.append("  \"messages\": [\n");
    bool first = true;
    if (!system_prompt.empty()) {
        body.append("    {\"role\": \"system\", \"content\": \"");
        body.append(escape_json(system_prompt));
        body.append("\"}");
        first = false;
    }
    for (const auto& turn : history) {
        if (!first) {
            body.append(",\n");
        }
        first = false;
        body.append("    {\"role\": \"");
        body.append(turn.role == "assistant" ? "assistant" : "user");
        body.append("\", \"content\": \"");
        body.append(escape_json(turn.content));
        body.append("\"}");
    }
    body.append("\n  ],\n");
    body.append("  \"max_tokens\": ");
    body.append(std::to_string(kMaxOutputTokens));
    body.append("\n}\n");
    return body;
}

std::string build_deepseek_request(std::string_view model,
                                   std::string_view system_prompt,
                                   const std::vector<ChatTurn>& history,
                                   std::string_view thinking) {
    std::string body;
    body.append("{\n");
    body.append("  \"model\": \"");
    body.append(escape_json(model));
    body.append("\",\n");
    body.append("  \"messages\": [\n");
    bool first = true;
    if (!system_prompt.empty()) {
        body.append("    {\"role\": \"system\", \"content\": \"");
        body.append(escape_json(system_prompt));
        body.append("\"}");
        first = false;
    }
    for (const auto& turn : history) {
        if (!first) {
            body.append(",\n");
        }
        first = false;
        body.append("    {\"role\": \"");
        body.append(turn.role == "assistant" ? "assistant" : "user");
        body.append("\", \"content\": \"");
        body.append(escape_json(turn.content));
        body.append("\"}");
    }
    body.append("\n  ],\n");
    body.append("  \"max_tokens\": ");
    body.append(std::to_string(kDeepSeekMaxTokens));
    if (thinking.empty() || thinking == "off" || thinking == "disabled") {
        body.append(",\n  \"thinking\": {\"type\": \"disabled\"}");
    }
    else {
        body.append(",\n  \"thinking\": {\"type\": \"enabled\"}");
        const auto effort = thinking == "max" ? "max" : (thinking == "high" ? "high" : "low");
        body.append(",\n  \"reasoning_effort\": \"");
        body.append(effort);
        body.append("\"");
    }
    body.append("\n}\n");
    return body;
}

bool run_curl(std::string_view provider_name,
              const std::string& command,
              const std::filesystem::path& response_path,
              const std::filesystem::path& error_path,
              std::string& response,
              std::string& message) {
    const int exit_code = system_exit_code(command);
    response = read_text_file(response_path);
    if (exit_code == 0) {
        return true;
    }
    std::string provider(provider_name);
    message = provider + " chat request failed";
    const auto stderr_text = read_file_preview(error_path, 320);
    const auto response_preview = read_file_preview(response_path, 480);
    if (!stderr_text.empty()) {
        message.append(": ").append(stderr_text);
    }
    else if (!response_preview.empty()) {
        message.append(": ").append(response_preview);
    }
    else {
        message.append(" (curl exit code ").append(std::to_string(exit_code)).append(")");
    }
    return false;
}

} // namespace

ChatCompletionResult send_chat_request(ChatProvider provider,
                                       std::string_view api_key,
                                       std::string_view model,
                                       std::string_view system_prompt,
                                       const std::vector<ChatTurn>& history,
                                       const std::filesystem::path& temp_dir,
                                       std::string_view deepseek_thinking) {
    ChatCompletionResult result;
    const std::string provider_name(chat_provider_label(provider));
    if (api_key.empty()) {
        result.message = provider_name + " API key is empty.";
        return result;
    }
    if (model.empty()) {
        result.message = provider_name + " chat model is empty.";
        return result;
    }
    if (history.empty()) {
        result.message = "Chat message is empty.";
        return result;
    }

    std::error_code filesystem_error;
    std::filesystem::create_directories(temp_dir, filesystem_error);
    if (filesystem_error) {
        result.message = "could not create temp directory: " + filesystem_error.message();
        return result;
    }

    const auto request_path = temp_dir / "chat-request.json";
    const auto response_path = temp_dir / "chat-response.json";
    const auto error_path = temp_dir / "chat-error.txt";

    std::string request_body;
    std::string command;
    if (provider == ChatProvider::Gemini) {
        request_body = build_gemini_request(system_prompt, history);
        const auto url = std::string(kGeminiEndpointPrefix) + std::string(model) +
                         std::string(kGeminiEndpointSuffix) + std::string(api_key);
        command = "curl --silent --show-error --max-time 180 ";
        command += "--header " + shell_quote("Content-Type: application/json");
        command += " --data-binary @" + shell_quote(request_path.string());
        command += " --output " + shell_quote(response_path.string());
        command += " " + shell_quote(url);
        command += " 2> " + shell_quote(error_path.string());
    }
    else if (provider == ChatProvider::OpenAI) {
        request_body = build_openai_request(model, system_prompt, history);
        command = "curl --silent --show-error --max-time 180 ";
        command += "--header " + shell_quote("Content-Type: application/json");
        command += " --header " + shell_quote(std::string("Authorization: Bearer ") + std::string(api_key));
        command += " --data-binary @" + shell_quote(request_path.string());
        command += " --output " + shell_quote(response_path.string());
        command += " " + shell_quote(std::string(kOpenAIResponsesEndpoint));
        command += " 2> " + shell_quote(error_path.string());
    }
    else if (provider == ChatProvider::Meta) {
        request_body = build_meta_request(model, system_prompt, history);
        command = "curl --silent --show-error --max-time 180 ";
        command += "--header " + shell_quote("Content-Type: application/json");
        command += " --header " + shell_quote(std::string("Authorization: Bearer ") + std::string(api_key));
        command += " --data-binary @" + shell_quote(request_path.string());
        command += " --output " + shell_quote(response_path.string());
        command += " " + shell_quote(std::string(kMetaChatCompletionsEndpoint));
        command += " 2> " + shell_quote(error_path.string());
    }
    else {
        request_body = build_deepseek_request(model, system_prompt, history, deepseek_thinking);
        command = "curl --silent --show-error --max-time 180 ";
        command += "--header " + shell_quote("Content-Type: application/json");
        command += " --header " + shell_quote(std::string("Authorization: Bearer ") + std::string(api_key));
        command += " --data-binary @" + shell_quote(request_path.string());
        command += " --output " + shell_quote(response_path.string());
        command += " " + shell_quote(std::string(kDeepSeekChatCompletionsEndpoint));
        command += " 2> " + shell_quote(error_path.string());
    }

    std::error_code remove_error;
    std::filesystem::remove(response_path, remove_error);
    std::filesystem::remove(error_path, remove_error);

    std::string write_error;
    if (!write_text_file(request_path, request_body, write_error)) {
        result.message = write_error;
        return result;
    }

    std::string response;
    std::string error_message;
    if (!run_curl(provider_name,
                  command,
                  response_path,
                  error_path,
                  response,
                  error_message)) {
        result.message = error_message;
        return result;
    }

    std::string reply;
    if (provider == ChatProvider::Gemini) {
        reply = extract_gemini_candidate_text(response);
    }
    else if (provider == ChatProvider::OpenAI) {
        reply = extract_openai_output_text(response);
    }
    else {
        reply = extract_meta_chat_content(response);
    }

    if (reply.empty()) {
        const auto api_error = extract_error_message(response);
        result.message = provider_name + " chat response did not contain reply text";
        if (!api_error.empty()) {
            result.message.append(": ").append(api_error);
        }
        else {
            result.message.append(". ");
            result.message.append(read_file_preview(response_path, 320));
        }
        return result;
    }

    result.ok = true;
    result.message = provider_name + " chat reply received.";
    result.reply = std::move(reply);
    return result;
}

} // namespace app
