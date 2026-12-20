/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#include "voice_client.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cctype>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <initializer_list>
#include <iterator>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

#if !defined(_WIN32)
#include <cerrno>
#include <csignal>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

namespace app {
namespace {

constexpr std::string_view kInteractionsEndpoint =
    "https://generativelanguage.googleapis.com/v1beta/interactions?key=";
constexpr std::string_view kTranscribeModel = "gemini-transcribe-1";
constexpr std::string_view kTtsModel = "gemini-3.8-flash-lite-tts";

std::atomic<pid_t> recording_pid{-1};
std::atomic<pid_t> playback_pid{-1};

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

struct ScopedFileRemover {
    explicit ScopedFileRemover(std::initializer_list<std::filesystem::path> files)
        : paths(files) {}
    ~ScopedFileRemover() {
        for (const auto& path : paths) {
            std::error_code remove_error;
            std::filesystem::remove(path, remove_error);
        }
    }
    std::vector<std::filesystem::path> paths;
};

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
        error = "could not open audio file for writing";
        return false;
    }
    output.write(reinterpret_cast<const char*>(data.data()),
                 static_cast<std::streamsize>(data.size()));
    if (!output) {
        error = "failed while writing audio file";
        return false;
    }
    return true;
}

std::uint16_t read_le16(const std::vector<std::uint8_t>& data, std::size_t offset) {
    return static_cast<std::uint16_t>(data[offset]) |
           static_cast<std::uint16_t>(static_cast<std::uint16_t>(data[offset + 1]) << 8);
}

std::uint32_t read_le32(const std::vector<std::uint8_t>& data, std::size_t offset) {
    return static_cast<std::uint32_t>(data[offset]) |
           (static_cast<std::uint32_t>(data[offset + 1]) << 8) |
           (static_cast<std::uint32_t>(data[offset + 2]) << 16) |
           (static_cast<std::uint32_t>(data[offset + 3]) << 24);
}

void write_le32(std::vector<std::uint8_t>& data, std::size_t offset, std::uint32_t value) {
    data[offset] = static_cast<std::uint8_t>(value & 0xFF);
    data[offset + 1] = static_cast<std::uint8_t>((value >> 8) & 0xFF);
    data[offset + 2] = static_cast<std::uint8_t>((value >> 16) & 0xFF);
    data[offset + 3] = static_cast<std::uint8_t>((value >> 24) & 0xFF);
}

bool prepend_wav_silence(std::vector<std::uint8_t>& wav, int silence_ms) {
    if (silence_ms <= 0 || wav.size() < 12) {
        return false;
    }
    if (std::memcmp(wav.data(), "RIFF", 4) != 0 ||
        std::memcmp(wav.data() + 8, "WAVE", 4) != 0) {
        return false;
    }

    std::size_t offset = 12;
    std::uint32_t sample_rate = 0;
    std::uint16_t block_align = 0;
    std::size_t data_offset = 0;
    std::size_t data_size = 0;
    std::size_t data_size_offset = 0;
    while (offset + 8 <= wav.size()) {
        const auto chunk_size = read_le32(wav, offset + 4);
        const auto payload = offset + 8;
        if (std::memcmp(wav.data() + offset, "fmt ", 4) == 0) {
            if (chunk_size < 16 || payload + 16 > wav.size()) {
                return false;
            }
            const auto format = read_le16(wav, payload);
            const auto channels = read_le16(wav, payload + 2);
            sample_rate = read_le32(wav, payload + 4);
            block_align = read_le16(wav, payload + 12);
            if (block_align == 0 && channels > 0) {
                const auto bits_per_sample = read_le16(wav, payload + 14);
                block_align = static_cast<std::uint16_t>(channels * (bits_per_sample / 8));
            }
            if ((format != 1 && format != 0xFFFE) || sample_rate == 0 || block_align == 0) {
                return false;
            }
        }
        else if (std::memcmp(wav.data() + offset, "data", 4) == 0) {
            data_offset = payload;
            data_size_offset = offset + 4;
            const auto remaining = wav.size() - payload;
            data_size = chunk_size == 0 || chunk_size > remaining
                            ? remaining
                            : static_cast<std::size_t>(chunk_size);
            break;
        }

        const auto next_offset =
            payload + static_cast<std::size_t>(chunk_size) + (chunk_size & 1u);
        if (next_offset <= offset || next_offset > wav.size()) {
            return false;
        }
        offset = next_offset;
    }

    if (data_offset == 0 || sample_rate == 0 || block_align == 0) {
        return false;
    }
    const auto silence_frames =
        (static_cast<std::size_t>(sample_rate) * static_cast<std::size_t>(silence_ms) + 999u) /
        1000u;
    const auto silence_bytes = silence_frames * block_align;
    if (silence_bytes == 0) {
        return false;
    }

    wav.insert(wav.begin() + static_cast<std::ptrdiff_t>(data_offset), silence_bytes, 0);
    write_le32(wav, data_size_offset,
               static_cast<std::uint32_t>(data_size + silence_bytes));
    write_le32(wav, 4, static_cast<std::uint32_t>(wav.size() - 8));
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
    std::array<int, 256> table{};
    table.fill(-1);
    for (char c = 'A'; c <= 'Z'; ++c) {
        table[static_cast<unsigned char>(c)] = c - 'A';
    }
    for (char c = 'a'; c <= 'z'; ++c) {
        table[static_cast<unsigned char>(c)] = c - 'a' + 26;
    }
    for (char c = '0'; c <= '9'; ++c) {
        table[static_cast<unsigned char>(c)] = c - '0' + 52;
    }
    table[static_cast<unsigned char>('+')] = 62;
    table[static_cast<unsigned char>('/')] = 63;
    int value = 0;
    int bits = -8;
    for (unsigned char character : encoded) {
        if (std::isspace(character)) {
            continue;
        }
        if (character == '=') {
            break;
        }
        const int decoded = table[character];
        if (decoded < 0) {
            error = "invalid base64 audio data";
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

int hex_digit(char ch) {
    if (ch >= '0' && ch <= '9') return ch - '0';
    if (ch >= 'a' && ch <= 'f') return ch - 'a' + 10;
    if (ch >= 'A' && ch <= 'F') return ch - 'A' + 10;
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
            default: value.push_back(escaped); break;
        }
    }
    return std::nullopt;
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
    std::size_t next_pos = value_start;
    return parse_json_string(json, value_start, next_pos);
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

std::string extract_interaction_text(std::string_view response) {
    // Transcription annotations repeat the transcript text (sometimes per word).
    // Record the span of every "annotations" array so only model_output content
    // text is collected below.
    std::vector<std::pair<std::size_t, std::size_t>> annotation_ranges;
    std::size_t annotation_search = 0;
    constexpr std::string_view annotations_marker = "\"annotations\"";
    while (true) {
        const auto marker_pos = response.find(annotations_marker, annotation_search);
        if (marker_pos == std::string_view::npos) {
            break;
        }
        auto colon = marker_pos + annotations_marker.size();
        while (colon < response.size() && std::isspace(static_cast<unsigned char>(response[colon]))) {
            ++colon;
        }
        const auto array_start =
            colon < response.size() && response[colon] == ':'
                ? response.find('[', colon + 1)
                : std::string_view::npos;
        if (array_start == std::string_view::npos) {
            annotation_search = marker_pos + annotations_marker.size();
            break;
        }
        int depth = 0;
        bool in_string = false;
        bool escaped = false;
        std::size_t array_end = std::string_view::npos;
        for (std::size_t index = array_start; index < response.size(); ++index) {
            const char ch = response[index];
            if (in_string) {
                if (escaped) {
                    escaped = false;
                }
                else if (ch == '\\') {
                    escaped = true;
                }
                else if (ch == '"') {
                    in_string = false;
                }
                continue;
            }
            if (ch == '"') {
                in_string = true;
            }
            else if (ch == '[') {
                ++depth;
            }
            else if (ch == ']') {
                --depth;
                if (depth == 0) {
                    array_end = index;
                    break;
                }
            }
        }
        if (array_end == std::string_view::npos) {
            break;
        }
        annotation_ranges.emplace_back(array_start, array_end);
        annotation_search = array_end + 1;
    }

    const auto in_annotation = [&](std::size_t position) {
        for (const auto& range : annotation_ranges) {
            if (position >= range.first && position <= range.second) {
                return true;
            }
        }
        return false;
    };

    std::string combined;
    std::size_t position = 0;
    constexpr std::string_view marker = "\"text\"";
    while ((position = response.find(marker, position)) != std::string_view::npos) {
        const auto marker_end = position + marker.size();
        if (in_annotation(position)) {
            position = marker_end;
            continue;
        }
        auto colon = marker_end;
        while (colon < response.size() && std::isspace(static_cast<unsigned char>(response[colon]))) {
            ++colon;
        }
        if (colon >= response.size() || response[colon] != ':') {
            position = marker_end;
            continue;
        }
        std::size_t quote = colon + 1;
        while (quote < response.size() && std::isspace(static_cast<unsigned char>(response[quote]))) {
            ++quote;
        }
        if (quote >= response.size() || response[quote] != '"') {
            position = marker_end;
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

std::string extract_audio_payload(std::string_view response) {
    std::size_t search = 0;
    while (true) {
        const auto mime_position = response.find("\"audio/", search);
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
        if (const auto data = extract_string_field(segment, "data"); data && !data->empty()) {
            return *data;
        }
        search = mime_position + 1;
    }
    return {};
}

int retry_delay_ms_from_tts_response(std::string_view response) {
    constexpr std::string_view marker = "\"retryDelay\"";
    const auto marker_pos = response.find(marker);
    if (marker_pos == std::string_view::npos) {
        return 0;
    }
    const auto colon = response.find(':', marker_pos + marker.size());
    if (colon == std::string_view::npos) {
        return 0;
    }
    auto quote = response.find('"', colon + 1);
    if (quote == std::string_view::npos) {
        return 0;
    }
    ++quote;
    const auto end_quote = response.find('"', quote);
    if (end_quote == std::string_view::npos || end_quote == quote) {
        return 0;
    }
    const auto raw = std::string(response.substr(quote, end_quote - quote));
    try {
        std::size_t consumed = 0;
        const auto seconds = std::stod(raw, &consumed);
        (void) consumed;
        if (!std::isfinite(seconds) || seconds <= 0.0) {
            return 0;
        }
        const double clamped = std::min(60.0, seconds);
        return static_cast<int>(clamped * 1000.0);
    }
    catch (...) {
        return 0;
    }
}

int retry_after_ms_from_headers(const std::filesystem::path& headers_path) {
    const auto headers = read_text_file(headers_path);
    if (headers.empty()) {
        return 0;
    }
    constexpr std::string_view marker = "retry-after:";
    const auto lowered = [&]() {
        std::string text = headers;
        std::transform(text.begin(), text.end(), text.begin(), [](unsigned char ch) {
            return static_cast<char>(std::tolower(ch));
        });
        return text;
    }();
    auto position = lowered.find(marker);
    if (position == std::string::npos) {
        return 0;
    }
    position += marker.size();
    while (position < headers.size() &&
           (headers[position] == ' ' || headers[position] == '\t')) {
        ++position;
    }
    const auto line_end = headers.find_first_of("\r\n", position);
    const auto raw = headers.substr(position,
                                    line_end == std::string::npos ? std::string::npos
                                                                  : line_end - position);
    try {
        const auto seconds = std::stoll(raw);
        if (seconds <= 0) {
            return 0;
        }
        constexpr long long kMaxSeconds = 24LL * 60LL * 60LL;
        const auto clamped = std::min(seconds, kMaxSeconds);
        return static_cast<int>(clamped * 1000LL);
    }
    catch (...) {
        return 0;
    }
}

bool run_curl(std::string_view service,
              const std::string& command,
              const std::filesystem::path& response_path,
              const std::filesystem::path& error_path,
              const std::filesystem::path& http_code_path,
              std::string& response,
              std::string& message,
              int* http_code_out = nullptr) {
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
    if (http_code_out) {
        *http_code_out = http_code;
    }
    if (exit_code == 0 && http_code >= 200 && http_code < 300) {
        return true;
    }
    message = std::string(service) + " request failed";
    if (http_code > 0) {
        message.append(" (HTTP ").append(std::to_string(http_code)).append(")");
    }
    const auto stderr_text = read_file_preview(error_path, 240);
    const auto response_preview = read_file_preview(response_path, 480);
    if (!stderr_text.empty()) {
        message.append(": ").append(stderr_text);
    }
    else if (!response_preview.empty()) {
        message.append(": ").append(response_preview);
    }
    else if (exit_code != 0) {
        message.append(" (curl exit code ").append(std::to_string(exit_code)).append(")");
    }
    return false;
}

pid_t wait_child(pid_t pid, int& status) {
#if !defined(_WIN32)
    status = 0;
    for (int i = 0; i < 50; ++i) {
        const pid_t result = waitpid(pid, &status, WNOHANG);
        if (result == pid || result < 0) {
            return result;
        }
        usleep(40000);
    }
    kill(pid, SIGTERM);
    return waitpid(pid, &status, 0);
#else
    (void)pid;
    (void)status;
    return -1;
#endif
}

} // namespace

bool start_voice_recording(const std::filesystem::path& output_path, std::string& error) {
    error.clear();
#if defined(_WIN32)
    (void)output_path;
    error = "audio recording is not supported on Windows";
    return false;
#else
    if (recording_pid.load() > 0) {
        error = "recording is already active";
        return false;
    }
    const auto parent = output_path.parent_path();
    if (!parent.empty()) {
        std::error_code filesystem_error;
        std::filesystem::create_directories(parent, filesystem_error);
        if (filesystem_error) {
            error = "could not create recording directory: " + filesystem_error.message();
            return false;
        }
    }
    std::error_code remove_error;
    std::filesystem::remove(output_path, remove_error);
    const pid_t pid = fork();
    if (pid < 0) {
        error = "could not start recorder";
        return false;
    }
    if (pid == 0) {
        const std::string path = output_path.string();
        execlp("arecord", "arecord", "-q", "-f", "S16_LE", "-r", "16000", "-c", "1",
               "-t", "wav", "-d", "60", path.c_str(), static_cast<char*>(nullptr));
        _exit(127);
    }
    recording_pid.store(pid);
    usleep(120000);
    if (kill(pid, 0) != 0) {
        int status = 0;
        waitpid(pid, &status, 0);
        recording_pid.store(-1);
        error = "microphone recorder failed to start";
        return false;
    }
    return true;
#endif
}

bool stop_voice_recording(std::string& error) {
    error.clear();
#if defined(_WIN32)
    error = "audio recording is not supported on Windows";
    return false;
#else
    const pid_t pid = recording_pid.exchange(-1);
    if (pid <= 0) {
        error = "recording is not active";
        return false;
    }
    kill(pid, SIGINT);
    int status = 0;
    wait_child(pid, status);
    return true;
#endif
}

bool voice_is_recording() {
    return recording_pid.load() > 0;
}

bool play_voice_audio(const std::filesystem::path& audio_path, std::string& error) {
    error.clear();
#if defined(_WIN32)
    (void)audio_path;
    error = "audio playback is not supported on Windows";
    return false;
#else
    std::error_code filesystem_error;
    const auto size = std::filesystem::file_size(audio_path, filesystem_error);
    if (filesystem_error || size == 0) {
        error = "audio file is empty";
        return false;
    }
    const pid_t pid = fork();
    if (pid < 0) {
        error = "could not start audio player";
        return false;
    }
    if (pid == 0) {
        const std::string path = audio_path.string();
        execlp("aplay", "aplay", "-q", path.c_str(), static_cast<char*>(nullptr));
        _exit(127);
    }
    playback_pid.store(pid);
    int status = 0;
    const pid_t waited = waitpid(pid, &status, 0);
    if (playback_pid.load() == pid) {
        playback_pid.store(-1);
    }
    if (waited < 0) {
        error = "audio playback failed";
        return false;
    }
    if (WIFEXITED(status) && WEXITSTATUS(status) != 0) {
        error = "audio player exited with code " + std::to_string(WEXITSTATUS(status));
        return false;
    }
    return true;
#endif
}

void stop_voice_playback() {
#if !defined(_WIN32)
    const pid_t pid = playback_pid.exchange(-1);
    if (pid > 0) {
        kill(pid, SIGTERM);
    }
#endif
}

bool adjust_system_volume(int direction) {
#if defined(_WIN32)
    (void)direction;
    return false;
#else
    const char* suffix = direction >= 0 ? "5%+" : "5%-";
    const std::string command = std::string("wpctl set-volume -l 1.0 @DEFAULT_AUDIO_SINK@ ") + suffix;
    return std::system(command.c_str()) == 0;
#endif
}

bool get_system_volume(int& percent, bool& muted) {
    percent = 0;
    muted = false;
#if defined(_WIN32)
    return false;
#else
    FILE* pipe = ::popen("wpctl get-volume @DEFAULT_AUDIO_SINK@ 2>/dev/null", "r");
    if (!pipe) {
        return false;
    }
    std::string output;
    char buffer[256]{};
    while (std::fgets(buffer, sizeof(buffer), pipe)) {
        output += buffer;
    }
    const int status = ::pclose(pipe);
    if (status != 0) {
        return false;
    }
    const auto position = output.find("Volume:");
    if (position == std::string::npos) {
        return false;
    }
    try {
        const double volume = std::stod(output.substr(position + 7));
        long value = static_cast<long>(volume * 100.0 + (volume >= 0.0 ? 0.5 : -0.5));
        if (value < 0) {
            value = 0;
        }
        else if (value > 100) {
            value = 100;
        }
        percent = static_cast<int>(value);
    }
    catch (...) {
        return false;
    }
    muted = output.find("[MUTED]") != std::string::npos;
    return true;
#endif
}

VoiceTranscriptionResult transcribe_voice_audio(std::string_view api_key,
                                                const std::filesystem::path& audio_path,
                                                const std::filesystem::path& temp_dir) {
    VoiceTranscriptionResult result;
    if (api_key.empty()) {
        result.message = "Gemini API key is empty.";
        return result;
    }
    const auto audio_bytes = read_binary_file(audio_path);
    if (audio_bytes.empty()) {
        result.message = "Recorded audio is empty.";
        return result;
    }
    std::error_code filesystem_error;
    std::filesystem::create_directories(temp_dir, filesystem_error);
    if (filesystem_error) {
        result.message = "could not create temp directory: " + filesystem_error.message();
        return result;
    }
    const auto request_path = temp_dir / "voice-transcribe-request.json";
    const auto response_path = temp_dir / "voice-transcribe-response.json";
    const auto error_path = temp_dir / "voice-transcribe-error.txt";
    const auto http_code_path = temp_dir / "voice-transcribe-http.txt";

    std::string body;
    body.append("{\n");
    body.append("  \"model\": \"");
    body.append(kTranscribeModel);
    body.append("\",\n");
    body.append("  \"input\": [\n");
    body.append("    {\"type\": \"audio\", \"mime_type\": \"audio/wav\", \"data\": \"");
    body.append(encode_base64(audio_bytes));
    body.append("\"}\n");
    body.append("  ],\n");
    body.append("  \"generation_config\": {\"transcription_config\": {\"language_codes\": []}}\n");
    body.append("}\n");
    std::string write_error;
    if (!write_text_file(request_path, body, write_error)) {
        result.message = write_error;
        return result;
    }

    const auto url = std::string(kInteractionsEndpoint) + std::string(api_key);
    std::string command = "curl --silent --show-error --max-time 120 ";
    command += "--header " + shell_quote("Content-Type: application/json");
    command += " --data-binary @" + shell_quote(request_path.string());
    command += " --output " + shell_quote(response_path.string());
    command += " --write-out " + shell_quote("%{http_code}");
    command += " " + shell_quote(url);
    command += " > " + shell_quote(http_code_path.string());
    command += " 2> " + shell_quote(error_path.string());

    std::string response;
    std::string error_message;
    if (!run_curl("Gemini transcription",
                  command,
                  response_path,
                  error_path,
                  http_code_path,
                  response,
                  error_message)) {
        result.message = error_message;
        return result;
    }
    result.text = extract_interaction_text(response);
    if (result.text.empty()) {
        result.message = "Gemini transcription returned no text";
        const auto api_error = extract_error_message(response);
        if (!api_error.empty()) {
            result.message.append(": ").append(api_error);
        }
        return result;
    }
    result.ok = true;
    result.message = "Transcription received.";
    return result;
}

std::vector<std::string> split_voice_reply_chunks(std::string_view text,
                                                  std::size_t first_max_chars,
                                                  std::size_t max_chars) {
    std::string normalized;
    normalized.reserve(text.size());
    bool pending_space = false;
    for (const char raw_ch : text) {
        const auto ch = static_cast<unsigned char>(raw_ch);
        if (std::isspace(ch)) {
            pending_space = !normalized.empty();
            continue;
        }
        if (pending_space) {
            normalized.push_back(' ');
            pending_space = false;
        }
        normalized.push_back(raw_ch);
    }

    std::vector<std::string> chunks;
    if (normalized.empty()) {
        return chunks;
    }
    first_max_chars = std::max<std::size_t>(1u, first_max_chars);
    max_chars = std::max<std::size_t>(1u, max_chars);

    std::size_t position = 0;
    bool first_chunk = true;
    while (position < normalized.size()) {
        while (position < normalized.size() &&
               std::isspace(static_cast<unsigned char>(normalized[position]))) {
            ++position;
        }
        if (position >= normalized.size()) {
            break;
        }

        const std::size_t remaining = normalized.size() - position;
        const std::size_t limit = first_chunk ? first_max_chars : max_chars;
        std::size_t take = std::min(limit, remaining);

        if (take < remaining) {
            std::size_t best_sentence = 0;
            std::size_t best_clause = 0;
            std::size_t best_space = 0;
            const std::size_t min_boundary = std::max<std::size_t>(1u, (limit * 3u) / 5u);
            const std::size_t window_end = position + take;
            for (std::size_t index = position; index < window_end; ++index) {
                const char ch = normalized[index];
                const std::size_t length = index - position + 1;
                if (ch == '.' || ch == '!' || ch == '?') {
                    std::size_t after = index + 1;
                    while (after < normalized.size() &&
                           (normalized[after] == '"' || normalized[after] == '\'' ||
                            normalized[after] == ')' || normalized[after] == ']')) {
                        ++after;
                    }
                    if (after <= position + limit &&
                        (after >= normalized.size() ||
                         std::isspace(static_cast<unsigned char>(normalized[after])))) {
                        best_sentence = after - position;
                    }
                }
                else if (ch == ',' || ch == ';' || ch == ':' || ch == '-') {
                    if (length >= min_boundary) {
                        best_clause = length;
                    }
                }
                else if (std::isspace(static_cast<unsigned char>(ch))) {
                    if (length >= min_boundary) {
                        best_space = length;
                    }
                }
            }

            if (best_sentence > 0) {
                take = best_sentence;
            }
            else if (best_clause > 0) {
                take = best_clause;
            }
            else if (best_space > 0) {
                take = best_space;
            }
            else {
                while (take > 1 &&
                       position + take < normalized.size() &&
                       (static_cast<unsigned char>(normalized[position + take]) & 0xC0) == 0x80) {
                    --take;
                }
            }
        }

        std::size_t chunk_end = position + take;
        while (chunk_end > position &&
               std::isspace(static_cast<unsigned char>(normalized[chunk_end - 1]))) {
            --chunk_end;
        }
        if (chunk_end > position) {
            chunks.emplace_back(normalized.substr(position, chunk_end - position));
        }
        position += take;
        first_chunk = false;
    }
    return chunks;
}

VoiceSynthesisResult synthesize_voice_speech(std::string_view api_key,
                                             std::string_view text,
                                             std::string_view voice_name,
                                             const std::filesystem::path& output_path,
                                             const std::filesystem::path& temp_dir,
                                             int leading_silence_ms) {
    VoiceSynthesisResult result;
    result.audio_path = output_path;
    if (api_key.empty()) {
        result.message = "Gemini API key is empty.";
        return result;
    }
    if (text.empty()) {
        result.message = "Speech text is empty.";
        return result;
    }
    std::error_code filesystem_error;
    std::filesystem::create_directories(temp_dir, filesystem_error);
    if (filesystem_error) {
        result.message = "could not create temp directory: " + filesystem_error.message();
        return result;
    }
    std::string temp_tag = output_path.stem().string();
    if (temp_tag.empty()) {
        temp_tag = "reply";
    }
    const auto request_path = temp_dir / ("voice-tts-" + temp_tag + "-request.json");
    const auto response_path = temp_dir / ("voice-tts-" + temp_tag + "-response.json");
    const auto error_path = temp_dir / ("voice-tts-" + temp_tag + "-error.txt");
    const auto http_code_path = temp_dir / ("voice-tts-" + temp_tag + "-http.txt");
    const auto headers_path = temp_dir / ("voice-tts-" + temp_tag + "-headers.txt");
    ScopedFileRemover temp_files{{request_path, response_path, error_path, http_code_path, headers_path}};

    std::string body;
    body.append("{\n");
    body.append("  \"model\": \"");
    body.append(kTtsModel);
    body.append("\",\n");
    body.append("  \"input\": [{\"type\": \"user_input\", \"content\": [{\"type\": \"text\", \"text\": \"");
    body.append(escape_json(text));
    body.append("\"}]}],\n");
    body.append("  \"response_format\": {\"type\": \"audio\", \"mime_type\": \"audio/wav\"},\n");
    body.append("  \"generation_config\": {\"speech_config\": [{\"voice\": \"");
    body.append(escape_json(voice_name.empty() ? std::string_view("Kore") : voice_name));
    body.append("\"}]}\n");
    body.append("}\n");
    std::string write_error;
    if (!write_text_file(request_path, body, write_error)) {
        result.message = write_error;
        return result;
    }

    const auto url = std::string(kInteractionsEndpoint) + std::string(api_key);
    std::string command = "curl --silent --show-error --max-time 180 ";
    command += "--dump-header " + shell_quote(headers_path.string());
    command += " --header " + shell_quote("Content-Type: application/json");
    command += " --data-binary @" + shell_quote(request_path.string());
    command += " --output " + shell_quote(response_path.string());
    command += " --write-out " + shell_quote("%{http_code}");
    command += " " + shell_quote(url);
    command += " > " + shell_quote(http_code_path.string());
    command += " 2> " + shell_quote(error_path.string());

    std::string response;
    std::string error_message;
    int http_status = 0;
    if (!run_curl("Gemini TTS",
                  command,
                  response_path,
                  error_path,
                  http_code_path,
                  response,
                  error_message,
                  &http_status)) {
        result.http_status = http_status;
        if (http_status == 429) {
            result.retry_delay_ms = retry_after_ms_from_headers(headers_path);
            if (result.retry_delay_ms == 0) {
                result.retry_delay_ms = retry_delay_ms_from_tts_response(response);
            }
            result.message = "Gemini TTS rate-limited (HTTP 429).";
        }
        else {
            result.message = error_message;
        }
        return result;
    }
    result.http_status = http_status;
    const auto audio_base64 = extract_audio_payload(response);
    if (audio_base64.empty()) {
        result.message = "Gemini TTS returned no audio data";
        const auto api_error = extract_error_message(response);
        if (!api_error.empty()) {
            result.message.append(": ").append(api_error);
        }
        return result;
    }
    std::vector<std::uint8_t> audio_bytes;
    std::string decode_error;
    if (!decode_base64(audio_base64, audio_bytes, decode_error)) {
        result.message = decode_error.empty() ? "failed to decode Gemini TTS audio" : decode_error;
        return result;
    }
    // The ES8389/PipeWire playback path takes a moment to wake up. Gemini TTS
    // starts speaking within a few milliseconds, so pad the first WAV chunk with
    // a short lead-in to keep the first word from being clipped.
    if (leading_silence_ms > 0) {
        (void) prepend_wav_silence(audio_bytes, leading_silence_ms);
    }
    if (!write_binary_file(output_path, audio_bytes, write_error)) {
        result.message = write_error;
        return result;
    }
    result.ok = true;
    result.message = "Speech saved.";
    return result;
}

} // namespace app
