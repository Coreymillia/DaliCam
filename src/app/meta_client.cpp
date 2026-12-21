/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#include "meta_client.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cerrno>
#include <cstdint>
#include <cstdio>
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

constexpr std::string_view kMetaImagesGenerationsEndpoint =
    "https://api.meta.ai/v1/images/generations";
constexpr std::string_view kMetaImagesEditsEndpoint =
    "https://api.meta.ai/v1/images/edits";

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
    escaped.reserve(value.size() + 16);
    const auto append_unicode_escape = [&](std::uint32_t codepoint) {
        char buffer[8]{};
        if (codepoint >= 0xD800 && codepoint <= 0xDFFF || codepoint > 0x10FFFF) {
            codepoint = 0xFFFD;
        }
        if (codepoint <= 0xFFFF) {
            std::snprintf(buffer, sizeof(buffer), "\\u%04X", codepoint);
            escaped.append(buffer);
            return;
        }
        codepoint -= 0x10000;
        const std::uint32_t high = 0xD800 + ((codepoint >> 10) & 0x3FF);
        const std::uint32_t low = 0xDC00 + (codepoint & 0x3FF);
        std::snprintf(buffer, sizeof(buffer), "\\u%04X", high);
        escaped.append(buffer);
        std::snprintf(buffer, sizeof(buffer), "\\u%04X", low);
        escaped.append(buffer);
    };
    for (std::size_t index = 0; index < value.size();) {
        const unsigned char first = static_cast<unsigned char>(value[index]);
        if (first < 0x80) {
            const char character = static_cast<char>(first);
            switch (character) {
                case '\\': escaped.append("\\\\"); break;
                case '"': escaped.append("\\\""); break;
                case '\b': escaped.append("\\b"); break;
                case '\f': escaped.append("\\f"); break;
                case '\n': escaped.append("\\n"); break;
                case '\r': escaped.append("\\r"); break;
                case '\t': escaped.append("\\t"); break;
                default:
                    if (first < 0x20 || first == 0x7F) {
                        append_unicode_escape(first);
                    }
                    else {
                        escaped.push_back(character);
                    }
                    break;
            }
            ++index;
            continue;
        }
        std::size_t length = 0;
        std::uint32_t codepoint = 0;
        if (first >= 0xC2 && first <= 0xDF) {
            length = 2;
            codepoint = first & 0x1F;
        }
        else if (first >= 0xE0 && first <= 0xEF) {
            length = 3;
            codepoint = first & 0x0F;
        }
        else if (first >= 0xF0 && first <= 0xF4) {
            length = 4;
            codepoint = first & 0x07;
        }
        bool valid = length != 0 && index + length <= value.size();
        if (valid) {
            for (std::size_t i = 1; i < length; ++i) {
                const unsigned char next = static_cast<unsigned char>(value[index + i]);
                if ((next & 0xC0) != 0x80) {
                    valid = false;
                    break;
                }
                codepoint = (codepoint << 6) | (next & 0x3F);
            }
        }
        if (valid) {
            if ((length == 2 && codepoint < 0x80) ||
                (length == 3 && (codepoint < 0x800 ||
                                 (codepoint >= 0xD800 && codepoint <= 0xDFFF))) ||
                (length == 4 && (codepoint < 0x10000 || codepoint > 0x10FFFF))) {
                valid = false;
            }
        }
        if (!valid) {
            append_unicode_escape(0xFFFD);
            ++index;
            continue;
        }
        append_unicode_escape(codepoint);
        index += length;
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

bool decode_base64(std::string_view encoded,
                   std::vector<std::uint8_t>& output,
                   std::string& error) {
    output.clear();
    error.clear();
    static const std::array<int, 256> decode_table = [] {
        std::array<int, 256> table{};
        table.fill(-1);
        for (int i = 0; i < 26; ++i) {
            table[static_cast<unsigned char>('A' + i)] = i;
            table[static_cast<unsigned char>('a' + i)] = 26 + i;
        }
        for (int i = 0; i < 10; ++i) {
            table[static_cast<unsigned char>('0' + i)] = 52 + i;
        }
        table[static_cast<unsigned char>('+')] = 62;
        table[static_cast<unsigned char>('/')] = 63;
        return table;
    }();

    output.reserve((encoded.size() * 3U) / 4U);
    int value = 0;
    int bits = -8;
    for (const unsigned char character : encoded) {
        if (std::isspace(character)) {
            continue;
        }
        if (character == '=') {
            break;
        }
        const int decoded = decode_table[character];
        if (decoded < 0) {
            error = "invalid base64 data in Meta response";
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
                       const std::vector<std::uint8_t>& data,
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
        error = "could not open image file for writing";
        return false;
    }
    output.write(reinterpret_cast<const char*>(data.data()),
                 static_cast<std::streamsize>(data.size()));
    if (!output) {
        error = "failed while writing image file";
        return false;
    }
    return true;
}

std::string read_file_preview(const std::filesystem::path& path, std::size_t max_chars) {
    auto text = read_text_file(path);
    if (text.size() > max_chars) {
        text.resize(max_chars);
        text.append("...");
    }
    return text;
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

std::optional<std::string> extract_b64_json(std::string_view response) {
    const auto key_position = response.find("\"b64_json\"");
    if (key_position == std::string_view::npos) {
        return std::nullopt;
    }
    const auto colon = response.find(':', key_position);
    if (colon == std::string_view::npos) {
        return std::nullopt;
    }
    auto quote = response.find('"', colon + 1);
    if (quote == std::string_view::npos) {
        return std::nullopt;
    }
    ++quote;
    const auto end = response.find('"', quote);
    if (end == std::string_view::npos || end <= quote) {
        return std::nullopt;
    }
    return std::string(response.substr(quote, end - quote));
}

std::string build_request_body(std::string_view model,
                               std::string_view prompt,
                               std::string_view image_base64,
                               std::string_view image_mime_type) {
    std::string body;
    body.reserve(2048 + image_base64.size());
    body.append("{\n");
    body.append("  \"model\": \"");
    body.append(escape_json(model));
    body.append("\",\n");
    body.append("  \"prompt\": \"");
    body.append(escape_json(prompt));
    body.append("\",\n");
    body.append("  \"n\": 1,\n");
    body.append("  \"output_format\": \"jpeg\",\n");
    body.append("  \"response_format\": \"b64_json\"");
    if (image_base64.empty()) {
        body.append(",\n  \"size\": \"1024x1024\"\n");
    }
    else {
        body.append(",\n  \"images\": [\n    {\n      \"image_url\": \"data:");
        body.append(escape_json(image_mime_type.empty() ? "image/jpeg" : image_mime_type));
        body.append(";base64,");
        body.append(escape_json(image_base64));
        body.append("\"\n    }\n  ]\n");
    }
    body.append("}\n");
    return body;
}

} // namespace

ImageGenerationResult generate_meta_image_request(
    std::string_view api_key,
    std::string_view model,
    std::string_view prompt,
    const std::filesystem::path& output_path,
    const std::filesystem::path& temp_dir,
    const std::optional<std::filesystem::path>& source_image_path) {
    ImageGenerationResult result;
    result.image_path = output_path;
    result.response_path = temp_dir / "meta-response.json";
    result.error_path = temp_dir / "meta-error.txt";

    if (api_key.empty()) {
        result.message = "Meta API key is empty.";
        return result;
    }
    if (prompt.empty()) {
        result.message = "Meta prompt is empty.";
        return result;
    }

    std::error_code filesystem_error;
    std::filesystem::create_directories(temp_dir, filesystem_error);
    if (filesystem_error) {
        result.message = "could not create temp directory: " + filesystem_error.message();
        return result;
    }
    const auto output_parent = output_path.parent_path();
    if (!output_parent.empty()) {
        std::filesystem::create_directories(output_parent, filesystem_error);
        if (filesystem_error) {
            result.message = "could not create output directory: " + filesystem_error.message();
            return result;
        }
    }

    std::string image_base64;
    std::string image_mime_type;
    if (source_image_path && !source_image_path->empty()) {
        const auto image_bytes = read_binary_file(*source_image_path);
        if (image_bytes.empty()) {
            result.message = "could not read source image for Meta request";
            return result;
        }
        image_base64 = encode_base64(image_bytes);
        image_mime_type = infer_mime_type(*source_image_path);
    }

    const auto request_path = temp_dir / "meta-request.json";
    const auto http_code_path = temp_dir / "meta-http-code.txt";
    std::error_code remove_error;
    std::filesystem::remove(result.response_path, remove_error);
    std::filesystem::remove(result.error_path, remove_error);
    std::filesystem::remove(result.image_path, remove_error);
    std::filesystem::remove(http_code_path, remove_error);

    const auto request_body =
        build_request_body(model, prompt, image_base64, image_mime_type);
    std::string write_error;
    if (!write_text_file(request_path, request_body, write_error)) {
        result.message = write_error;
        return result;
    }

    const bool has_source = !image_base64.empty();
    std::string command = "curl --silent --show-error --max-time 180 ";
    command += "--header " + shell_quote(std::string("Authorization: Bearer ") + std::string(api_key));
    command += " --header " + shell_quote("Content-Type: application/json");
    command += " --output " + shell_quote(result.response_path.string());
    command += " --write-out " + shell_quote("%{http_code}");
    command += " --data-binary @" + shell_quote(request_path.string());
    command += " " +
               shell_quote(std::string(has_source ? kMetaImagesEditsEndpoint
                                                  : kMetaImagesGenerationsEndpoint));
    command += " > " + shell_quote(http_code_path.string());
    command += " 2> " + shell_quote(result.error_path.string());

    const int exit_code = system_exit_code(command);
    const auto http_code = read_file_preview(http_code_path, 32);
    if (exit_code != 0 || (!http_code.empty() && http_code.front() != '2')) {
        std::string message = "Meta request failed";
        if (!http_code.empty()) {
            message.append(" (HTTP ").append(http_code).append(")");
        }
        const auto stderr_text = read_file_preview(result.error_path, 240);
        const auto response_text = read_file_preview(result.response_path, 400);
        if (!stderr_text.empty()) {
            message.append(": ").append(stderr_text);
        }
        if (!response_text.empty()) {
            message.append(" | ").append(response_text);
        }
        result.message = std::move(message);
        return result;
    }

    const auto response_text = read_text_file(result.response_path);
    if (response_text.empty()) {
        result.message = "Meta request returned an empty response.";
        return result;
    }
    const auto image_data = extract_b64_json(response_text);
    if (!image_data) {
        result.message = "Meta response did not contain image data. " +
                         read_file_preview(result.response_path, 320);
        return result;
    }

    std::vector<std::uint8_t> decoded_image;
    std::string decode_error;
    if (!decode_base64(*image_data, decoded_image, decode_error)) {
        result.message = decode_error.empty() ? "failed to decode Meta image data" : decode_error;
        return result;
    }

    if (!write_binary_file(output_path, decoded_image, write_error)) {
        result.message = write_error;
        return result;
    }

    result.ok = true;
    result.message = "Meta image saved.";
    return result;
}

} // namespace app
