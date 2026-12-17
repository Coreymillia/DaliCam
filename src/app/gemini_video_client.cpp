/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#include "gemini_video_client.h"

#include "model_catalog.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cctype>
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

constexpr std::string_view kGeminiInteractionsEndpoint =
    "https://generativelanguage.googleapis.com/v1beta/interactions";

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

std::string lowercase(std::string value) {
    std::transform(value.begin(), value.end(), value.begin(), [](unsigned char character) {
        return static_cast<char>(std::tolower(character));
    });
    return value;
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

bool decode_base64(std::string_view encoded, std::vector<std::uint8_t>& output, std::string& error) {
    error.clear();
    output.clear();
    output.reserve(encoded.size() * 3 / 4);

    std::array<int, 256> decode_table{};
    decode_table.fill(-1);
    for (char c = 'A'; c <= 'Z'; ++c) {
        decode_table[static_cast<unsigned char>(c)] = c - 'A';
    }
    for (char c = 'a'; c <= 'z'; ++c) {
        decode_table[static_cast<unsigned char>(c)] = c - 'a' + 26;
    }
    for (char c = '0'; c <= '9'; ++c) {
        decode_table[static_cast<unsigned char>(c)] = c - '0' + 52;
    }
    decode_table[static_cast<unsigned char>('+')] = 62;
    decode_table[static_cast<unsigned char>('/')] = 63;

    int value = 0;
    int bits = -8;
    for (unsigned char character : encoded) {
        if (std::isspace(character)) {
            continue;
        }
        if (character == '=') {
            break;
        }
        const int decoded = decode_table[character];
        if (decoded < 0) {
            error = "invalid base64 data in Gemini video response";
            output.clear();
            return false;
        }
        value = (value << 6) | decoded;
        bits += 6;
        if (bits >= 0) {
            output.push_back(static_cast<std::uint8_t>((value >> bits) & 0xFF));
            bits -= 8;
        }
    }
    return !output.empty();
}

std::vector<std::uint8_t> read_binary_file(const std::filesystem::path& path) {
    std::ifstream input(path, std::ios::binary);
    if (!input) {
        return {};
    }
    return std::vector<std::uint8_t>(std::istreambuf_iterator<char>(input), {});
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

bool write_binary_file(const std::filesystem::path& path,
                       const std::vector<std::uint8_t>& content,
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
    std::ofstream output(path, std::ios::binary | std::ios::trunc);
    if (!output) {
        error = "could not open video file for writing";
        return false;
    }
    output.write(reinterpret_cast<const char*>(content.data()),
                 static_cast<std::streamsize>(content.size()));
    if (!output) {
        error = "failed while writing video file";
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

std::filesystem::path temp_file(const std::filesystem::path& temp_dir,
                                std::string_view tag,
                                std::string_view extension) {
    static std::atomic<std::uint64_t> sequence{0};
    return temp_dir / ("gemini-video-" + std::string(tag) + "-" +
                       std::to_string(sequence.fetch_add(1, std::memory_order_relaxed)) +
                       std::string(extension));
}

std::string infer_mime_type(const std::filesystem::path& path) {
    std::string extension = path.extension().string();
    extension = lowercase(std::move(extension));
    if (extension == ".png") {
        return "image/png";
    }
    if (extension == ".webp") {
        return "image/webp";
    }
    if (extension == ".gif") {
        return "image/gif";
    }
    return "image/jpeg";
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

std::string extract_string_field(std::string_view json, std::string_view key) {
    const std::string marker = "\"" + std::string(key) + "\"";
    const auto position = json.find(marker);
    if (position == std::string_view::npos) {
        return {};
    }
    auto value_start = json.find(':', position + marker.size());
    if (value_start == std::string_view::npos) {
        return {};
    }
    ++value_start;
    while (value_start < json.size() &&
           (json[value_start] == ' ' || json[value_start] == '\n' ||
            json[value_start] == '\r' || json[value_start] == '\t')) {
        ++value_start;
    }
    if (value_start >= json.size() || json[value_start] != '"') {
        return {};
    }
    std::size_t next_pos = value_start;
    const auto text = parse_json_string(json, value_start, next_pos);
    return text ? *text : std::string();
}

void extract_error(std::string_view response, GeminiVideoJobInfo& info) {
    if (const auto error_position = response.find("\"error\"");
        error_position != std::string_view::npos) {
        const auto sub = response.substr(error_position);
        info.error_code = extract_string_field(sub, "code");
        info.error_message = extract_string_field(sub, "message");
    }
    if (info.error_message.empty()) {
        if (const auto errors_position = response.find("\"errors\"");
            errors_position != std::string_view::npos) {
            const auto sub = response.substr(errors_position);
            info.error_message = extract_string_field(sub, "message");
            if (info.error_code.empty()) {
                info.error_code = extract_string_field(sub, "code");
            }
        }
    }
}

bool run_curl(const std::string& command,
              const std::filesystem::path& response_path,
              const std::filesystem::path& error_path,
              const std::filesystem::path& http_code_path,
              std::string& response,
              std::string& message) {
    const int exit_code = system_exit_code(command);
    const auto http_code_text = read_file_preview(http_code_path, 32);
    int http_code = 0;
    if (!http_code_text.empty()) {
        try {
            http_code = std::stoi(http_code_text);
        }
        catch (...) {
            http_code = 0;
        }
    }
    response = read_text_file(response_path);
    if (exit_code != 0 || http_code < 200 || http_code >= 300) {
        message = "Gemini video request failed";
        if (http_code > 0) {
            message.append(" (HTTP ").append(std::to_string(http_code)).append(")");
        }
        const auto stderr_text = read_file_preview(error_path, 240);
        const auto response_preview = read_file_preview(response_path, 400);
        if (!stderr_text.empty()) {
            message.append(": ").append(stderr_text);
        }
        if (!response_preview.empty()) {
            message.append(" | ").append(response_preview);
        }
        return false;
    }
    return true;
}

GeminiVideoJobInfo parse_job_response(std::string_view response,
                                      std::string_view fallback_message) {
    GeminiVideoJobInfo info;
    info.id = extract_string_field(response, "id");
    info.status = extract_string_field(response, "status");
    if (info.status.empty()) {
        if (!info.id.empty()) {
            info.status = "in_progress";
            info.ok = true;
            return info;
        }
        extract_error(response, info);
        info.message = std::string(fallback_message);
        if (!info.error_message.empty()) {
            info.message.append(": ").append(info.error_message);
        }
        else {
            info.message.append(": unexpected response");
        }
        return info;
    }
    extract_error(response, info);
    if (info.status == "failed" || info.status == "cancelled" || info.status == "incomplete") {
        info.ok = false;
        info.message = info.error_message.empty()
                           ? "Gemini video generation failed."
                           : info.error_message;
        if (!info.error_code.empty()) {
            info.message.append(" (").append(info.error_code).append(")");
        }
        info.status = "failed";
        return info;
    }
    info.ok = true;
    return info;
}

std::string build_create_request(std::string_view prompt,
                                 int duration,
                                 std::string_view ratio,
                                 std::string_view resolution,
                                 std::string_view image_base64,
                                 std::string_view image_mime_type,
                                 bool background) {
    std::string body;
    body.reserve(2048 + image_base64.size());
    body.append("{\n");
    body.append("  \"model\": \"");
    body.append(escape_json(kGeminiVideoModel));
    body.append("\",\n");
    if (background) {
        body.append("  \"background\": true,\n");
    }
    body.append("  \"input\": ");
    if (image_base64.empty()) {
        body.append("\"");
        body.append(escape_json(prompt));
        body.append("\"");
    }
    else {
        body.append("[\n");
        body.append("    {\"type\": \"image\", \"data\": \"");
        body.append(escape_json(image_base64));
        body.append("\", \"mime_type\": \"");
        body.append(escape_json(image_mime_type.empty() ? "image/jpeg" : image_mime_type));
        body.append("\"},\n");
        body.append("    {\"type\": \"text\", \"text\": \"");
        body.append(escape_json(prompt));
        body.append("\"}\n");
        body.append("  ]");
    }
    body.append(",\n");
    body.append("  \"response_format\": {\n");
    body.append("    \"type\": \"video\",\n");
    body.append("    \"aspect_ratio\": \"");
    body.append(escape_json(ratio));
    body.append("\",\n");
    body.append("    \"duration\": \"");
    body.append(std::to_string(duration));
    body.append("s\",\n");
    body.append("    \"resolution\": \"");
    body.append(escape_json(resolution));
    body.append("\",\n");
    body.append("    \"delivery\": \"uri\"\n");
    body.append("  }\n");
    body.append("}\n");
    return body;
}

struct VideoPayload {
    std::string data;
    std::string uri;
};

bool extract_video_payload(std::string_view response, VideoPayload& payload) {
    std::size_t search = 0;
    while (true) {
        const auto mime_position = response.find("\"video/mp4\"", search);
        if (mime_position == std::string_view::npos) {
            break;
        }
        auto object_start = response.rfind('{', mime_position);
        if (object_start == std::string_view::npos) {
            object_start = search;
        }
        auto object_end = response.find('}', mime_position);
        if (object_end == std::string_view::npos) {
            object_end = response.size();
        }
        const auto segment = response.substr(object_start, object_end - object_start);
        payload.data = extract_string_field(segment, "data");
        payload.uri = extract_string_field(segment, "uri");
        if (!payload.data.empty() || !payload.uri.empty()) {
            return true;
        }
        search = mime_position + 1;
    }
    return false;
}

std::string file_id_from_uri(std::string_view uri) {
    auto position = uri.find("/files/");
    if (position == std::string_view::npos) {
        position = uri.find("files/");
        if (position == std::string_view::npos) {
            return {};
        }
        position += std::string_view("files/").size();
    }
    else {
        position += std::string_view("/files/").size();
    }
    const auto end = uri.find_first_of(":?/", position);
    return std::string(uri.substr(position, end == std::string_view::npos ? end : end - position));
}

std::string build_interaction_url(std::string_view api_key) {
    return std::string(kGeminiInteractionsEndpoint) + "?key=" + std::string(api_key);
}

} // namespace

GeminiVideoJobInfo create_gemini_video_job(
    std::string_view api_key,
    std::string_view prompt,
    int duration,
    std::string_view ratio,
    std::string_view resolution,
    const std::optional<std::filesystem::path>& reference_image_path,
    const std::filesystem::path& temp_dir) {
    GeminiVideoJobInfo info;
    if (api_key.empty()) {
        info.message = "Gemini API key is empty.";
        return info;
    }
    if (prompt.empty()) {
        info.message = "Video prompt is empty.";
        return info;
    }
    if (duration < 3 || duration > 15) {
        info.message = "Gemini video duration must be between 3 and 15 seconds.";
        return info;
    }
    if (ratio != "16:9" && ratio != "9:16") {
        info.message = "Gemini Omni supports 16:9 or 9:16 aspect ratio.";
        return info;
    }
    if (resolution != "360p" && resolution != "720p" &&
        resolution != "1080p" && resolution != "4k") {
        info.message = "Unsupported Gemini video resolution.";
        return info;
    }

    std::error_code filesystem_error;
    std::filesystem::create_directories(temp_dir, filesystem_error);
    if (filesystem_error) {
        info.message = "could not create temp directory: " + filesystem_error.message();
        return info;
    }

    std::string image_base64;
    std::string image_mime_type;
    if (reference_image_path && !reference_image_path->empty()) {
        const auto bytes = read_binary_file(*reference_image_path);
        if (bytes.empty()) {
            info.message = "could not read reference image.";
            return info;
        }
        image_base64 = encode_base64(bytes);
        image_mime_type = infer_mime_type(*reference_image_path);
    }

    const auto temp = temp_dir;
    const auto keyword_url = build_interaction_url(api_key);

    auto attempt_create = [&](bool background) -> GeminiVideoJobInfo {
        GeminiVideoJobInfo attempt_info;
        const auto request_path = temp_file(temp, background ? "request-bg" : "request", ".json");
        const auto response_path = temp_file(temp, background ? "response-bg" : "response", ".json");
        const auto error_path = temp_file(temp, "error", ".txt");
        const auto http_code_path = temp_file(temp, "http", ".txt");

        std::string write_error;
        if (!write_text_file(request_path,
                             build_create_request(prompt,
                                                  duration,
                                                  ratio,
                                                  resolution,
                                                  image_base64,
                                                  image_mime_type,
                                                  background),
                             write_error)) {
            attempt_info.message = write_error;
            return attempt_info;
        }

        std::string command = "curl --silent --show-error --max-time 180 ";
        command += "--header " + shell_quote("Content-Type: application/json");
        command += " --output " + shell_quote(response_path.string());
        command += " --write-out " + shell_quote("%{http_code}");
        command += " --data-binary @" + shell_quote(request_path.string());
        command += " " + shell_quote(keyword_url);
        command += " > " + shell_quote(http_code_path.string());
        command += " 2> " + shell_quote(error_path.string());

        std::string response;
        std::string error_message;
        if (!run_curl(command, response_path, error_path, http_code_path, response, error_message)) {
            attempt_info.message = error_message;
            return attempt_info;
        }
        return parse_job_response(response, "Gemini video create failed");
    };

    info = attempt_create(true);
    if (!info.ok && lowercase(info.message).find("background") != std::string::npos) {
        info = attempt_create(false);
    }
    if (info.ok && info.id.empty()) {
        info.ok = false;
        info.message = "Gemini video response did not include an interaction id.";
    }
    return info;
}

GeminiVideoJobInfo poll_gemini_video_job(std::string_view api_key,
                                         std::string_view interaction_id,
                                         const std::filesystem::path& temp_dir) {
    GeminiVideoJobInfo info;
    if (api_key.empty()) {
        info.message = "Gemini API key is empty.";
        return info;
    }
    if (interaction_id.empty()) {
        info.message = "Video id is empty.";
        return info;
    }
    std::error_code filesystem_error;
    std::filesystem::create_directories(temp_dir, filesystem_error);
    if (filesystem_error) {
        info.message = "could not create temp directory: " + filesystem_error.message();
        return info;
    }
    const auto response_path = temp_file(temp_dir, "poll", ".json");
    const auto error_path = temp_file(temp_dir, "poll-error", ".txt");
    const auto http_code_path = temp_file(temp_dir, "poll-http", ".txt");
    const auto url = std::string(kGeminiInteractionsEndpoint) + "/" +
                     std::string(interaction_id) + "?key=" + std::string(api_key);

    std::string command = "curl --silent --show-error --max-time 60 ";
    command += "--output " + shell_quote(response_path.string());
    command += " --write-out " + shell_quote("%{http_code}");
    command += " " + shell_quote(url);
    command += " > " + shell_quote(http_code_path.string());
    command += " 2> " + shell_quote(error_path.string());

    std::string response;
    std::string error_message;
    if (!run_curl(command, response_path, error_path, http_code_path, response, error_message)) {
        info.message = error_message;
        return info;
    }
    info = parse_job_response(response, "Gemini video poll failed");
    if (info.ok && info.id.empty()) {
        info.id = std::string(interaction_id);
    }
    return info;
}

bool download_gemini_video(std::string_view api_key,
                           std::string_view interaction_id,
                           const std::filesystem::path& output_path,
                           const std::filesystem::path& temp_dir,
                           std::string& error) {
    error.clear();
    if (api_key.empty()) {
        error = "Gemini API key is empty.";
        return false;
    }
    if (interaction_id.empty()) {
        error = "Video id is empty.";
        return false;
    }
    std::error_code filesystem_error;
    std::filesystem::create_directories(temp_dir, filesystem_error);
    if (filesystem_error) {
        error = "could not create temp directory: " + filesystem_error.message();
        return false;
    }
    const auto parent = output_path.parent_path();
    if (!parent.empty()) {
        std::filesystem::create_directories(parent, filesystem_error);
        if (filesystem_error) {
            error = "could not create videos directory: " + filesystem_error.message();
            return false;
        }
    }

    const auto response_path = temp_file(temp_dir, "download-interaction", ".json");
    const auto curl_error_path = temp_file(temp_dir, "download-interaction-error", ".txt");
    const auto http_code_path = temp_file(temp_dir, "download-interaction-http", ".txt");
    const auto url = std::string(kGeminiInteractionsEndpoint) + "/" +
                     std::string(interaction_id) + "?key=" + std::string(api_key);

    std::string command = "curl --silent --show-error --max-time 180 ";
    command += "--output " + shell_quote(response_path.string());
    command += " --write-out " + shell_quote("%{http_code}");
    command += " " + shell_quote(url);
    command += " > " + shell_quote(http_code_path.string());
    command += " 2> " + shell_quote(curl_error_path.string());

    std::string response;
    std::string error_message;
    if (!run_curl(command, response_path, curl_error_path, http_code_path, response, error_message)) {
        error = error_message;
        return false;
    }

    const auto status = extract_string_field(response, "status");
    if (status != "completed") {
        error = "Gemini video is not ready yet";
        if (!status.empty()) {
            error.append(" (status: ").append(status).append(")");
        }
        error.append(".");
        return false;
    }

    VideoPayload payload;
    if (!extract_video_payload(response, payload)) {
        error = "Gemini interaction did not contain video output.";
        return false;
    }

    const auto part_path = output_path.string() + ".part";
    std::error_code remove_error;
    std::filesystem::remove(part_path, remove_error);

    if (!payload.data.empty()) {
        std::vector<std::uint8_t> decoded;
        std::string decode_error;
        if (!decode_base64(payload.data, decoded, decode_error)) {
            error = decode_error.empty() ? "failed to decode Gemini video data" : decode_error;
            return false;
        }
        if (!write_binary_file(part_path, decoded, error)) {
            return false;
        }
    }
    else {
        std::string download_url;
        const auto file_id = file_id_from_uri(payload.uri);
        if (!file_id.empty()) {
            download_url = "https://generativelanguage.googleapis.com/v1beta/files/" +
                           file_id + ":download?alt=media&key=" + std::string(api_key);
        }
        else {
            download_url = payload.uri;
        }

        std::string download_command = "curl --silent --show-error --location --max-time 300 ";
        if (!payload.uri.empty() && file_id.empty()) {
            download_command += "--header " +
                                shell_quote(std::string("x-goog-api-key: ") + std::string(api_key));
        }
        download_command += " --output " + shell_quote(part_path);
        download_command += " --write-out " + shell_quote("%{http_code}");
        download_command += " " + shell_quote(download_url);
        download_command += " > " + shell_quote(http_code_path.string());
        download_command += " 2> " + shell_quote(curl_error_path.string());

        const int exit_code = system_exit_code(download_command);
        const auto http_code_text = read_file_preview(http_code_path, 32);
        int http_code = 0;
        if (!http_code_text.empty()) {
            try {
                http_code = std::stoi(http_code_text);
            }
            catch (...) {
                http_code = 0;
            }
        }
        if (exit_code != 0 || http_code < 200 || http_code >= 300) {
            error = "Gemini video download failed";
            if (http_code > 0) {
                error.append(" (HTTP ").append(std::to_string(http_code)).append(")");
            }
            const auto stderr_text = read_file_preview(curl_error_path, 240);
            if (!stderr_text.empty()) {
                error.append(": ").append(stderr_text);
            }
            std::filesystem::remove(part_path, remove_error);
            return false;
        }
    }

    const auto size = std::filesystem::file_size(part_path, filesystem_error);
    if (filesystem_error || size == 0) {
        error = "Gemini video download produced an empty file.";
        std::filesystem::remove(part_path, remove_error);
        return false;
    }
    std::filesystem::rename(part_path, output_path, filesystem_error);
    if (filesystem_error) {
        error = "could not move downloaded video into place: " + filesystem_error.message();
        std::filesystem::remove(part_path, remove_error);
        return false;
    }
    return true;
}

} // namespace app
