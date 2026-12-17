/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#include "meta_video_client.h"

#include "model_catalog.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cctype>
#include <cerrno>
#include <cstdint>
#include <cstdlib>
#include <cstring>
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

constexpr std::string_view kMetaVideosEndpoint = "https://api.meta.ai/v1/videos";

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
    return temp_dir / ("meta-video-" + std::string(tag) + "-" +
                       std::to_string(sequence.fetch_add(1, std::memory_order_relaxed)) +
                       std::string(extension));
}

std::string infer_mime_type(const std::filesystem::path& path) {
    std::string extension = path.extension().string();
    std::transform(extension.begin(), extension.end(), extension.begin(), [](unsigned char ch) {
        return static_cast<char>(std::tolower(ch));
    });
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

int extract_int_field(std::string_view json, std::string_view key, int fallback = 0) {
    const std::string marker = "\"" + std::string(key) + "\"";
    const auto position = json.find(marker);
    if (position == std::string_view::npos) {
        return fallback;
    }
    auto value_start = json.find(':', position + marker.size());
    if (value_start == std::string_view::npos) {
        return fallback;
    }
    ++value_start;
    while (value_start < json.size() &&
           (json[value_start] == ' ' || json[value_start] == '\n' ||
            json[value_start] == '\r' || json[value_start] == '\t')) {
        ++value_start;
    }
    std::size_t end = value_start;
    while (end < json.size() && (std::isdigit(static_cast<unsigned char>(json[end])) ||
                                  json[end] == '-')) {
        ++end;
    }
    if (end == value_start) {
        return fallback;
    }
    try {
        return std::stoi(std::string(json.substr(value_start, end - value_start)));
    }
    catch (...) {
        return fallback;
    }
}

void extract_error(std::string_view response, MetaVideoJobInfo& info) {
    const auto error_position = response.find("\"error\"");
    if (error_position == std::string_view::npos) {
        return;
    }
    const auto sub = response.substr(error_position);
    info.error_code = extract_string_field(sub, "code");
    info.error_message = extract_string_field(sub, "message");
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
        message = "Meta video request failed";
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

MetaVideoJobInfo parse_job_response(std::string_view response,
                                    std::string_view fallback_message) {
    MetaVideoJobInfo info;
    info.id = extract_string_field(response, "id");
    info.status = extract_string_field(response, "status");
    info.progress = extract_int_field(response, "progress", 0);
    if (info.status.empty()) {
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
    if (info.status == "failed") {
        info.message = info.error_message.empty() ? "Meta video generation failed." : info.error_message;
        if (!info.error_code.empty()) {
            info.message.append(" (").append(info.error_code).append(")");
        }
        return info;
    }
    info.ok = true;
    return info;
}

std::string build_create_request(std::string_view prompt,
                                 int duration,
                                 std::string_view ratio,
                                 std::string_view image_base64,
                                 std::string_view image_mime_type) {
    std::string body;
    body.reserve(2048 + image_base64.size());
    body.append("{\n");
    body.append("  \"model\": \"");
    body.append(escape_json(kMetaVideoModel));
    body.append("\",\n");
    body.append("  \"prompt\": \"");
    body.append(escape_json(prompt));
    body.append("\",\n");
    body.append("  \"duration\": ");
    body.append(std::to_string(duration));
    body.append(",\n");
    body.append("  \"ratio\": \"");
    body.append(escape_json(ratio));
    body.append("\"");
    if (!image_base64.empty()) {
        body.append(",\n  \"reference_images\": [\n    {\n      \"image_url\": \"data:");
        body.append(escape_json(image_mime_type.empty() ? "image/jpeg" : image_mime_type));
        body.append(";base64,");
        body.append(escape_json(image_base64));
        body.append("\"\n    }\n  ]\n");
    }
    else {
        body.append("\n");
    }
    body.append("}\n");
    return body;
}

} // namespace

MetaVideoJobInfo create_meta_video_job(
    std::string_view api_key,
    std::string_view prompt,
    int duration,
    std::string_view ratio,
    const std::optional<std::filesystem::path>& reference_image_path,
    const std::filesystem::path& temp_dir) {
    MetaVideoJobInfo info;
    if (api_key.empty()) {
        info.message = "Meta API key is empty.";
        return info;
    }
    if (prompt.empty()) {
        info.message = "Video prompt is empty.";
        return info;
    }
    if (duration < 4 || duration > 30) {
        info.message = "Video duration must be between 4 and 30 seconds.";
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

    const auto request_path = temp_file(temp_dir, "request", ".json");
    const auto response_path = temp_file(temp_dir, "response", ".json");
    const auto error_path = temp_file(temp_dir, "error", ".txt");
    const auto http_code_path = temp_file(temp_dir, "http", ".txt");

    std::string write_error;
    if (!write_text_file(request_path,
                         build_create_request(prompt, duration, ratio, image_base64, image_mime_type),
                         write_error)) {
        info.message = write_error;
        return info;
    }

    std::string command = "curl --silent --show-error --max-time 60 ";
    command += "--header " + shell_quote(std::string("Authorization: Bearer ") + std::string(api_key));
    command += " --header " + shell_quote("Content-Type: application/json");
    command += " --output " + shell_quote(response_path.string());
    command += " --write-out " + shell_quote("%{http_code}");
    command += " --data-binary @" + shell_quote(request_path.string());
    command += " " + shell_quote(std::string(kMetaVideosEndpoint));
    command += " > " + shell_quote(http_code_path.string());
    command += " 2> " + shell_quote(error_path.string());

    std::string response;
    std::string error_message;
    const bool ok = run_curl(command, response_path, error_path, http_code_path, response, error_message);
    if (!ok) {
        info.message = error_message;
        return info;
    }
    info = parse_job_response(response, "Meta video create failed");
    if (info.ok && info.id.empty()) {
        info.ok = false;
        info.message = "Meta video response did not include a job id. " +
                       std::string(response.substr(0, std::min<std::size_t>(response.size(), 320)));
    }
    return info;
}

MetaVideoJobInfo poll_meta_video_job(std::string_view api_key,
                                     std::string_view video_id,
                                     const std::filesystem::path& temp_dir) {
    MetaVideoJobInfo info;
    if (api_key.empty()) {
        info.message = "Meta API key is empty.";
        return info;
    }
    if (video_id.empty()) {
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
    const auto url = std::string(kMetaVideosEndpoint) + "/" + std::string(video_id);

    std::string command = "curl --silent --show-error --max-time 30 ";
    command += "--header " + shell_quote(std::string("Authorization: Bearer ") + std::string(api_key));
    command += " --output " + shell_quote(response_path.string());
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
    info = parse_job_response(response, "Meta video poll failed");
    if (info.ok && info.id.empty()) {
        info.id = std::string(video_id);
    }
    return info;
}

bool download_meta_video(std::string_view api_key,
                         std::string_view video_id,
                         const std::filesystem::path& output_path,
                         const std::filesystem::path& temp_dir,
                         std::string& error) {
    error.clear();
    if (api_key.empty()) {
        error = "Meta API key is empty.";
        return false;
    }
    if (video_id.empty()) {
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
    const auto part_path = output_path.string() + ".part";
    std::error_code remove_error;
    std::filesystem::remove(part_path, remove_error);
    const auto http_code_path = temp_file(temp_dir, "download-http", ".txt");
    const auto curl_error_path = temp_file(temp_dir, "download-error", ".txt");
    const auto url = std::string(kMetaVideosEndpoint) + "/" + std::string(video_id) + "/content";

    std::string command = "curl --silent --show-error --max-time 300 ";
    command += "--header " + shell_quote(std::string("Authorization: Bearer ") + std::string(api_key));
    command += " --output " + shell_quote(part_path);
    command += " --write-out " + shell_quote("%{http_code}");
    command += " " + shell_quote(url);
    command += " > " + shell_quote(http_code_path.string());
    command += " 2> " + shell_quote(curl_error_path.string());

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
    if (exit_code != 0 || http_code < 200 || http_code >= 300) {
        error = "Meta video download failed";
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
    const auto size = std::filesystem::file_size(part_path, filesystem_error);
    if (filesystem_error || size == 0) {
        error = "Meta video download produced an empty file.";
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
