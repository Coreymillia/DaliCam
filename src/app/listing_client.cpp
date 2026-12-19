/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#include "listing_client.h"

#include <array>
#include <cerrno>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>
#include <sys/wait.h>
#include <vector>

namespace app {
namespace {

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

std::string encode_base64(const std::vector<std::uint8_t>& data) {
    static constexpr char kAlphabet[] =
        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

    std::string output;
    output.reserve(((data.size() + 2) / 3) * 4);

    std::size_t index = 0;
    while (index + 3 <= data.size()) {
        const std::uint32_t value = (static_cast<std::uint32_t>(data[index]) << 16) |
                                    (static_cast<std::uint32_t>(data[index + 1]) << 8) |
                                    static_cast<std::uint32_t>(data[index + 2]);
        output.push_back(kAlphabet[(value >> 18) & 0x3F]);
        output.push_back(kAlphabet[(value >> 12) & 0x3F]);
        output.push_back(kAlphabet[(value >> 6) & 0x3F]);
        output.push_back(kAlphabet[value & 0x3F]);
        index += 3;
    }

    const std::size_t remaining = data.size() - index;
    if (remaining == 1) {
        const std::uint32_t value = static_cast<std::uint32_t>(data[index]) << 16;
        output.push_back(kAlphabet[(value >> 18) & 0x3F]);
        output.push_back(kAlphabet[(value >> 12) & 0x3F]);
        output.push_back('=');
        output.push_back('=');
    }
    else if (remaining == 2) {
        const std::uint32_t value = (static_cast<std::uint32_t>(data[index]) << 16) |
                                    (static_cast<std::uint32_t>(data[index + 1]) << 8);
        output.push_back(kAlphabet[(value >> 18) & 0x3F]);
        output.push_back(kAlphabet[(value >> 12) & 0x3F]);
        output.push_back(kAlphabet[(value >> 6) & 0x3F]);
        output.push_back('=');
    }

    return output;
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

std::vector<std::uint8_t> read_binary_file(const std::filesystem::path& path) {
    std::ifstream input(path, std::ios::binary);
    if (!input) {
        return {};
    }
    return std::vector<std::uint8_t>(std::istreambuf_iterator<char>(input), {});
}

std::string read_file_preview(const std::filesystem::path& path, std::size_t max_chars) {
    auto text = read_text_file(path);
    if (text.size() > max_chars) {
        text.resize(max_chars);
        text.append("...");
    }
    return text;
}

bool write_text_file(const std::filesystem::path& path, const std::string& content, std::string& error) {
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

std::string infer_mime_type(const std::filesystem::path& path) {
    const auto extension = path.extension().string();
    if (extension == ".png") {
        return "image/png";
    }
    if (extension == ".jpg" || extension == ".jpeg") {
        return "image/jpeg";
    }
    return "image/jpeg";
}

void append_utf8(std::string& output, std::uint32_t codepoint) {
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

std::optional<std::string> parse_json_string(std::string_view text, std::size_t quote_pos, std::size_t& next_pos) {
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
            case '"':
                value.push_back('"');
                break;
            case '\\':
                value.push_back('\\');
                break;
            case '/':
                value.push_back('/');
                break;
            case 'b':
                value.push_back('\b');
                break;
            case 'f':
                value.push_back('\f');
                break;
            case 'n':
                value.push_back('\n');
                break;
            case 'r':
                value.push_back('\r');
                break;
            case 't':
                value.push_back('\t');
                break;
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
                    bool valid_low = true;
                    std::size_t lookahead = index + 2;
                    for (int i = 0; i < 4; ++i) {
                        const int digit = hex_digit(text[lookahead++]);
                        if (digit < 0) {
                            valid_low = false;
                            break;
                        }
                        low = (low << 4) | static_cast<std::uint32_t>(digit);
                    }
                    if (valid_low && low >= 0xDC00 && low <= 0xDFFF) {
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

std::string extract_text_fields(std::string_view response) {
    std::string combined;
    std::size_t position = 0;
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
        std::size_t next_pos = quote;
        const auto text = parse_json_string(response, quote, next_pos);
        if (!text) {
            break;
        }
        if (!text->empty()) {
            if (!combined.empty()) {
                combined.push_back('\n');
            }
            combined += *text;
        }
        position = next_pos;
    }
    return combined;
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
    std::size_t next_pos = quote;
    const auto text = parse_json_string(response, quote, next_pos);
    return text ? *text : std::string();
}

ListingGenerationResult execute_curl_request(std::string_view provider_name,
                                             std::string_view command,
                                             const std::filesystem::path& response_path,
                                             const std::filesystem::path& error_path,
                                             bool meta_chat_response = false) {
    ListingGenerationResult result;
    result.response_path = response_path;
    result.error_path = error_path;

    const int exit_code = system_exit_code(std::string(command));
    if (exit_code != 0) {
        auto stderr_text = read_file_preview(error_path, 480);
        auto response_text = read_file_preview(response_path, 480);
        std::string message = provider_name.empty() ? std::string("Request failed") : std::string(provider_name) + " request failed";
        if (!stderr_text.empty()) {
            message.append(": ").append(stderr_text);
        }
        if (!response_text.empty()) {
            message.append(" | ").append(response_text);
        }
        result.message = std::move(message);
        return result;
    }

    std::error_code size_error;
    const auto response_size = std::filesystem::file_size(response_path, size_error);
    if (size_error || response_size == 0) {
        result.message = std::string(provider_name) + " returned an empty response.";
        return result;
    }

    const auto response_text = read_text_file(response_path);
    if (response_text.empty()) {
        result.message = std::string(provider_name) + " response was empty.";
        return result;
    }

    const auto listing_text = meta_chat_response ? extract_meta_chat_content(response_text)
                                                 : extract_text_fields(response_text);
    if (listing_text.empty()) {
        result.message = std::string(provider_name) + " response did not contain listing text. " +
                         read_file_preview(response_path, 320);
        return result;
    }

    result.ok = true;
    result.listing_text = listing_text;
    result.message = std::string(provider_name) + " listing generated.";
    return result;
}

std::string build_gemini_request_body(std::string_view prompt,
                                      std::string_view image_base64,
                                      std::string_view image_mime_type) {
    std::string body;
    body.reserve(2048 + image_base64.size());
    body.append("{\n");
    body.append("  \"contents\": [\n");
    body.append("    {\n");
    body.append("      \"role\": \"user\",\n");
    body.append("      \"parts\": [\n");
    body.append("        {\n");
    body.append("          \"text\": \"");
    body.append(escape_json(prompt));
    body.append("\"\n");
    body.append("        }");
    if (!image_base64.empty()) {
        body.append(",\n");
        body.append("        {\n");
        body.append("          \"inlineData\": {\n");
        body.append("            \"mimeType\": \"");
        body.append(escape_json(image_mime_type.empty() ? "image/jpeg" : image_mime_type));
        body.append("\",\n");
        body.append("            \"data\": \"");
        body.append(escape_json(image_base64));
        body.append("\"\n");
        body.append("          }\n");
        body.append("        }");
    }
    body.append("\n      ]\n");
    body.append("    }\n");
    body.append("  ],\n");
    body.append("  \"generationConfig\": {\n");
    body.append("    \"temperature\": 0.7,\n");
    body.append("    \"maxOutputTokens\": 2048\n");
    body.append("  }\n");
    body.append("}\n");
    return body;
}

std::string build_meta_request_body(std::string_view model,
                                    std::string_view prompt,
                                    std::string_view image_base64,
                                    std::string_view image_mime_type) {
    std::string body;
    body.reserve(2048 + image_base64.size());
    body.append("{\n");
    body.append("  \"model\": \"");
    body.append(escape_json(model));
    body.append("\",\n");
    body.append("  \"messages\": [\n");
    body.append("    {\n");
    body.append("      \"role\": \"user\",\n");
    body.append("      \"content\": [\n");
    body.append("        {\n");
    body.append("          \"type\": \"text\",\n");
    body.append("          \"text\": \"");
    body.append(escape_json(prompt));
    body.append("\"\n");
    body.append("        }");
    if (!image_base64.empty()) {
        body.append(",\n");
        body.append("        {\n");
        body.append("          \"type\": \"image_url\",\n");
        body.append("          \"image_url\": {\n");
        body.append("            \"url\": \"data:");
        body.append(escape_json(image_mime_type.empty() ? "image/jpeg" : image_mime_type));
        body.append(";base64,");
        body.append(escape_json(image_base64));
        body.append("\"\n");
        body.append("          }\n");
        body.append("        }");
    }
    body.append("\n      ]\n");
    body.append("    }\n");
    body.append("  ]\n");
    body.append("}\n");
    return body;
}

std::string build_deepseek_listing_request_body(std::string_view model,
                                                std::string_view prompt,
                                                std::string_view image_base64,
                                                std::string_view image_mime_type,
                                                std::string_view thinking) {
    std::string body;
    body.reserve(2048 + image_base64.size());
    body.append("{\n");
    body.append("  \"model\": \"");
    body.append(escape_json(model));
    body.append("\",\n");
    body.append("  \"messages\": [\n");
    body.append("    {\n");
    body.append("      \"role\": \"user\",\n");
    body.append("      \"content\": [\n");
    body.append("        {\n");
    body.append("          \"type\": \"text\",\n");
    body.append("          \"text\": \"");
    body.append(escape_json(prompt));
    body.append("\"\n");
    body.append("        },\n");
    body.append("        {\n");
    body.append("          \"type\": \"image_url\",\n");
    body.append("          \"image_url\": {\n");
    body.append("            \"url\": \"data:");
    body.append(escape_json(image_mime_type.empty() ? "image/jpeg" : image_mime_type));
    body.append(";base64,");
    body.append(escape_json(image_base64));
    body.append("\"\n");
    body.append("          }\n");
    body.append("        }\n");
    body.append("      ]\n");
    body.append("    }\n");
    body.append("  ],\n");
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

std::string build_openai_request_body(std::string_view model,
                                      std::string_view prompt,
                                      std::string_view image_base64,
                                      std::string_view image_mime_type) {
    std::string body;
    body.reserve(2048 + image_base64.size());
    body.append("{\n");
    body.append("  \"model\": \"");
    body.append(escape_json(model));
    body.append("\",\n");
    body.append("  \"input\": [\n");
    body.append("    {\n");
    body.append("      \"role\": \"user\",\n");
    body.append("      \"content\": [\n");
    body.append("        {\n");
    body.append("          \"type\": \"input_text\",\n");
    body.append("          \"text\": \"");
    body.append(escape_json(prompt));
    body.append("\"\n");
    body.append("        }");
    if (!image_base64.empty()) {
        body.append(",\n");
        body.append("        {\n");
        body.append("          \"type\": \"input_image\",\n");
        body.append("          \"image_url\": \"data:");
        body.append(escape_json(image_mime_type.empty() ? "image/jpeg" : image_mime_type));
        body.append(";base64,");
        body.append(escape_json(image_base64));
        body.append("\",\n");
        body.append("          \"detail\": \"auto\"\n");
        body.append("        }");
    }
    body.append("\n      ]\n");
    body.append("    }\n");
    body.append("  ],\n");
    body.append("  \"max_output_tokens\": 2048\n");
    body.append("}\n");
    return body;
}

} // namespace

ListingGenerationResult generate_listing_request(GenerationProvider provider,
                                                 std::string_view api_key,
                                                 std::string_view model,
                                                 std::string_view prompt,
                                                 const std::filesystem::path& source_image_path,
                                                 const std::filesystem::path& temp_dir) {
    ListingGenerationResult result;
    const auto provider_name = std::string(provider_label(provider));

    if (api_key.empty()) {
        result.message = provider_name + " API key is empty.";
        return result;
    }
    if (prompt.empty()) {
        result.message = "Listing prompt is empty.";
        return result;
    }

    std::error_code filesystem_error;
    std::filesystem::create_directories(temp_dir, filesystem_error);
    if (filesystem_error) {
        result.message = "could not create temp directory: " + filesystem_error.message();
        return result;
    }

    const auto image_bytes = read_binary_file(source_image_path);
    if (image_bytes.empty()) {
        result.message = "could not read the uploaded item image.";
        return result;
    }
    const auto image_base64 = encode_base64(image_bytes);
    const auto image_mime_type = infer_mime_type(source_image_path);

    const auto request_path = temp_dir / "listing-request.json";
    const auto response_path = temp_dir / "listing-response.json";
    const auto error_path = temp_dir / "listing-error.txt";
    result.response_path = response_path;
    result.error_path = error_path;

    std::error_code remove_error;
    std::filesystem::remove(response_path, remove_error);
    std::filesystem::remove(error_path, remove_error);

    std::string request_body;
    std::string command;
    if (provider == GenerationProvider::OpenAI) {
        request_body = build_openai_request_body(model, prompt, image_base64, image_mime_type);
        command = "curl --silent --show-error --fail --max-time 120 ";
        command += "--header " + shell_quote(std::string("Authorization: Bearer ") + std::string(api_key));
        command += " --header " + shell_quote("Content-Type: application/json");
        command += " --data-binary @" + shell_quote(request_path.string());
        command += " --output " + shell_quote(response_path.string());
        command += " " + shell_quote(std::string(kOpenAIResponsesEndpoint));
        command += " 2> " + shell_quote(error_path.string());
    }
    else if (provider == GenerationProvider::Meta) {
        request_body = build_meta_request_body(kMetaListingModel,
                                               prompt,
                                               image_base64,
                                               image_mime_type);
        command = "curl --silent --show-error --fail --max-time 120 ";
        command += "--header " + shell_quote(std::string("Authorization: Bearer ") + std::string(api_key));
        command += " --header " + shell_quote("Content-Type: application/json");
        command += " --data-binary @" + shell_quote(request_path.string());
        command += " --output " + shell_quote(response_path.string());
        command += " " + shell_quote(std::string(kMetaChatCompletionsEndpoint));
        command += " 2> " + shell_quote(error_path.string());
    }
    else {
        request_body = build_gemini_request_body(prompt, image_base64, image_mime_type);
        const auto url = std::string(kGeminiEndpointPrefix) + std::string(model) +
                         std::string(kGeminiEndpointSuffix) + std::string(api_key);
        command = "curl --silent --show-error --fail --max-time 120 ";
        command += "--header " + shell_quote("Content-Type: application/json");
        command += " --data-binary @" + shell_quote(request_path.string());
        command += " --output " + shell_quote(response_path.string());
        command += " " + shell_quote(url);
        command += " 2> " + shell_quote(error_path.string());
    }

    std::string write_error;
    if (!write_text_file(request_path, request_body, write_error)) {
        result.message = write_error;
        return result;
    }

    return execute_curl_request(provider_name,
                                command,
                                response_path,
                                error_path,
                                provider == GenerationProvider::Meta);
}

ListingGenerationResult generate_deepseek_listing_request(
    std::string_view api_key,
    std::string_view model,
    std::string_view prompt,
    const std::filesystem::path& source_image_path,
    const std::filesystem::path& temp_dir,
    std::string_view thinking) {
    ListingGenerationResult result;
    constexpr std::string_view provider_name = "DeepSeek";

    if (api_key.empty()) {
        result.message = "DeepSeek API key is empty.";
        return result;
    }
    if (model.empty()) {
        result.message = "DeepSeek chat model is empty.";
        return result;
    }
    if (prompt.empty()) {
        result.message = "Listing prompt is empty.";
        return result;
    }

    std::error_code filesystem_error;
    std::filesystem::create_directories(temp_dir, filesystem_error);
    if (filesystem_error) {
        result.message = "could not create temp directory: " + filesystem_error.message();
        return result;
    }

    const auto image_bytes = read_binary_file(source_image_path);
    if (image_bytes.empty()) {
        result.message = "could not read the uploaded item image.";
        return result;
    }
    const auto image_base64 = encode_base64(image_bytes);
    const auto image_mime_type = infer_mime_type(source_image_path);

    const auto request_path = temp_dir / "listing-request.json";
    const auto response_path = temp_dir / "listing-response.json";
    const auto error_path = temp_dir / "listing-error.txt";
    result.response_path = response_path;
    result.error_path = error_path;

    std::error_code remove_error;
    std::filesystem::remove(response_path, remove_error);
    std::filesystem::remove(error_path, remove_error);

    const auto request_body = build_deepseek_listing_request_body(
        model, prompt, image_base64, image_mime_type, thinking);
    std::string command = "curl --silent --show-error --fail --max-time 180 ";
    command += "--header " + shell_quote(std::string("Authorization: Bearer ") + std::string(api_key));
    command += " --header " + shell_quote("Content-Type: application/json");
    command += " --data-binary @" + shell_quote(request_path.string());
    command += " --output " + shell_quote(response_path.string());
    command += " " + shell_quote(std::string(kDeepSeekChatCompletionsEndpoint));
    command += " 2> " + shell_quote(error_path.string());

    std::string write_error;
    if (!write_text_file(request_path, request_body, write_error)) {
        result.message = write_error;
        return result;
    }

    return execute_curl_request(provider_name, command, response_path, error_path, true);
}

} // namespace app
