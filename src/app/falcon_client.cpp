/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#include "falcon_client.h"

#include "paths.h"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <mutex>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>
#include <thread>

#if defined(_WIN32)
#include <windows.h>
#else
#include <cstdio>
#include <fcntl.h>
#include <signal.h>
#include <sys/prctl.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

#ifndef APP_LLAMA_SERVER_PATH
#define APP_LLAMA_SERVER_PATH "/usr/lib/dalicam/llama/llama-server"
#endif

namespace app {
namespace {

constexpr std::string_view kFalconServerUrl = "http://127.0.0.1:9932";
constexpr std::string_view kFalconPort = "9932";
constexpr std::string_view kFalconSystemPrompt =
    "You are Falcon, a tiny offline assistant. Answer briefly in 1-2 short sentences.";
constexpr int kFalconMaxOutputTokens = 64;
constexpr std::size_t kFalconMaxHistoryTurns = 5;
constexpr std::size_t kFalconMaxHistoryChars = 1600;
constexpr std::uint64_t kFalconMinAvailableMemoryMb = 64;
constexpr std::string_view kFalconPortMarker = "--port";

std::mutex g_download_mutex;
bool g_download_active = false;
std::uint64_t g_download_done = 0;
std::string g_download_error;

std::mutex g_server_mutex;

#if !defined(_WIN32)
pid_t g_server_pid = -1;
#endif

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

std::string trim_copy(std::string value) {
    const auto not_space = [](unsigned char ch) {
        return !std::isspace(ch);
    };
    value.erase(value.begin(), std::find_if(value.begin(), value.end(), not_space));
    value.erase(std::find_if(value.rbegin(), value.rend(), not_space).base(), value.end());
    return value;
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

std::string extract_stream_delta_content(std::string_view response) {
    const auto choices_position = response.find("\"choices\"");
    if (choices_position == std::string_view::npos) {
        return {};
    }
    const auto delta_position = response.find("\"delta\"", choices_position);
    if (delta_position == std::string_view::npos) {
        return {};
    }
    const auto content_position = response.find("\"content\"", delta_position);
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
    if (const auto message = extract_string_field(response, "message"); message && !message->empty()) {
        return *message;
    }
    return {};
}

std::string build_falcon_request(const std::vector<ChatTurn>& history) {
    std::vector<ChatTurn> trimmed;
    std::size_t total_chars = 0;
    for (auto it = history.rbegin();
         it != history.rend() && trimmed.size() < kFalconMaxHistoryTurns; ++it) {
        if (it->content.empty()) {
            continue;
        }
        if (!trimmed.empty() && total_chars + it->content.size() > kFalconMaxHistoryChars) {
            break;
        }
        total_chars += it->content.size();
        trimmed.push_back(*it);
    }
    std::reverse(trimmed.begin(), trimmed.end());
    while (!trimmed.empty() && trimmed.front().role != "user") {
        trimmed.erase(trimmed.begin());
    }

    std::string body;
    body.append("{\n  \"messages\": [\n");
    bool first = true;
    const auto append_message = [&](std::string_view role, std::string_view content) {
        if (!first) {
            body.append(",\n");
        }
        first = false;
        body.append("    {\"role\": \"");
        body.append(role);
        body.append("\", \"content\": \"");
        body.append(escape_json(content));
        body.append("\"}");
    };
    append_message("system", kFalconSystemPrompt);
    for (const auto& turn : trimmed) {
        append_message(turn.role == "assistant" ? "assistant" : "user", turn.content);
    }
    body.append("\n  ],\n");
    body.append("  \"max_tokens\": ");
    body.append(std::to_string(kFalconMaxOutputTokens));
    body.append(",\n  \"temperature\": 0.7,\n  \"stream\": true\n}\n");
    return body;
}

std::filesystem::path find_llama_server() {
    if (const char* override_path = std::getenv("DALICAM_LLAMA_SERVER")) {
        if (*override_path != '\0') {
            return std::filesystem::path(override_path);
        }
    }
    const std::filesystem::path candidates[] = {
        std::filesystem::path(APP_LLAMA_SERVER_PATH),
        std::filesystem::path("/usr/lib/dalicam/llama/llama-server"),
        std::filesystem::path("/usr/local/lib/dalicam/llama/llama-server"),
    };
    for (const auto& candidate : candidates) {
        std::error_code error;
        if (std::filesystem::is_regular_file(candidate, error) && !error) {
            return candidate;
        }
    }
    return {};
}

#if !defined(_WIN32)
bool process_alive(pid_t pid) {
    if (pid <= 0) {
        return false;
    }
    int status = 0;
    const pid_t result = waitpid(pid, &status, WNOHANG);
    return result == 0;
}

bool server_healthy() {
    const std::string command =
        "curl --silent --show-error --max-time 1 --fail " +
        shell_quote(std::string(kFalconServerUrl) + "/health") + " >/dev/null 2>&1";
    return system_exit_code(command) == 0;
}

bool other_llama_server_running() {
    std::error_code error;
    for (const auto& entry : std::filesystem::directory_iterator("/proc", error)) {
        if (error) {
            break;
        }
        const auto name = entry.path().filename().string();
        if (name.empty() ||
            !std::all_of(name.begin(), name.end(), [](unsigned char ch) {
                return std::isdigit(ch) != 0;
            })) {
            continue;
        }
        std::ifstream cmdline(entry.path() / "cmdline");
        if (!cmdline) {
            continue;
        }
        const std::string data((std::istreambuf_iterator<char>(cmdline)),
                               std::istreambuf_iterator<char>());
        if (data.find("llama-server") == std::string::npos) {
            continue;
        }
        if (data.find(kFalconPortMarker) != std::string::npos &&
            data.find(kFalconPort) != std::string::npos) {
            continue;
        }
        return true;
    }
    return false;
}

void stop_server_locked() {
    if (g_server_pid <= 0) {
        return;
    }
    const pid_t pid = g_server_pid;
    g_server_pid = -1;
    if (kill(pid, SIGTERM) != 0) {
        (void) waitpid(pid, nullptr, WNOHANG);
        return;
    }
    for (int attempt = 0; attempt < 40; ++attempt) {
        int status = 0;
        if (waitpid(pid, &status, WNOHANG) == pid) {
            return;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }
    (void) kill(pid, SIGKILL);
    (void) waitpid(pid, nullptr, 0);
}
#endif

bool ensure_server_running(const Paths& paths, std::string& error) {
    error.clear();
#if defined(_WIN32)
    (void) paths;
    error = "Falcon offline chat is not available on Windows.";
    return false;
#else
    std::lock_guard<std::mutex> lock(g_server_mutex);
    if (!falcon_model_installed(paths)) {
        error = "Falcon model is not installed.";
        return false;
    }
    if (g_server_pid > 0 && process_alive(g_server_pid)) {
        if (server_healthy()) {
            return true;
        }
        stop_server_locked();
    }
    g_server_pid = -1;

    const auto server_path = find_llama_server();
    std::error_code fs_error;
    if (server_path.empty() ||
        !std::filesystem::is_regular_file(server_path, fs_error) || fs_error) {
        error = "Falcon runtime is missing.";
        return false;
    }

    const std::string cleanup_command =
        "pkill -f 'llama-server.*--port " + std::string(kFalconPort) + "' >/dev/null 2>&1";
    (void) std::system(cleanup_command.c_str());

    if (other_llama_server_running()) {
        error = "Another local model server is running. Close it first.";
        return false;
    }
    const std::uint64_t available_mb = falcon_available_memory_mb();
    if (available_mb > 0 && available_mb < kFalconMinAvailableMemoryMb) {
        error = "Low memory (" + std::to_string(available_mb) +
                " MB free). Close apps and retry.";
        return false;
    }

    std::filesystem::create_directories(paths.logs_dir(), fs_error);
    std::filesystem::create_directories(paths.temp_dir(), fs_error);
    const auto log_path = paths.logs_dir() / "falcon-server.log";
    const auto model_path = falcon_model_path(paths);

    std::string model_arg = model_path.string();
    std::string server_arg = server_path.string();
    std::string log_arg = log_path.string();

    const pid_t pid = fork();
    if (pid < 0) {
        error = "Could not start Falcon runtime.";
        return false;
    }
    if (pid == 0) {
        (void) prctl(PR_SET_PDEATHSIG, SIGTERM);
        if (getppid() == 1) {
            _exit(0);
        }
        (void) setsid();
        (void) setpriority(PRIO_PROCESS, 0, 5);
        const int log_fd = open(log_arg.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0644);
        if (log_fd >= 0) {
            (void) dup2(log_fd, STDOUT_FILENO);
            (void) dup2(log_fd, STDERR_FILENO);
            if (log_fd > STDERR_FILENO) {
                close(log_fd);
            }
        }
        execl(server_arg.c_str(),
              server_arg.c_str(),
              "-m", model_arg.c_str(),
              "--host", "127.0.0.1",
              "--port", "9932",
              "-c", "768",
              "-b", "128",
              "-ub", "64",
              "-t", "3",
              "-np", "1",
              "--cache-ram", "0",
              "--no-warmup",
              static_cast<char*>(nullptr));
        _exit(127);
    }

    g_server_pid = pid;
    for (int attempt = 0; attempt < 60; ++attempt) {
        if (!process_alive(pid)) {
            g_server_pid = -1;
            const auto log = read_text_file(log_path, 300);
            error = log.empty() ? "Falcon runtime failed to start."
                                : "Falcon runtime failed: " + trim_copy(log);
            return false;
        }
        if (server_healthy()) {
            return true;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(250));
    }
    stop_server_locked();
    error = "Falcon model failed to start.";
    return false;
#endif
}

} // namespace

std::filesystem::path falcon_model_path(const Paths& paths) {
    return paths.models_dir() / std::string(kFalconModelFilename);
}

bool falcon_model_installed(const Paths& paths) {
    std::error_code error;
    const auto path = falcon_model_path(paths);
    if (!std::filesystem::is_regular_file(path, error) || error) {
        return false;
    }
    const auto size = std::filesystem::file_size(path, error);
    return !error && size >= 50ULL * 1024ULL * 1024ULL;
}

std::uint64_t falcon_available_memory_mb() {
#if defined(_WIN32)
    return 0;
#else
    std::ifstream input("/proc/meminfo");
    std::string key;
    std::uint64_t value = 0;
    std::string unit;
    while (input >> key >> value >> unit) {
        if (key == "MemAvailable:") {
            return value / 1024ULL;
        }
    }
    return 0;
#endif
}

bool falcon_remove_model(const Paths& paths, std::string& error) {
    error.clear();
    {
        std::lock_guard<std::mutex> lock(g_download_mutex);
        if (g_download_active) {
            error = "Falcon download in progress.";
            return false;
        }
        g_download_error.clear();
    }
    falcon_stop_server();
    std::error_code fs_error;
    const auto model = falcon_model_path(paths);
    std::filesystem::remove(model, fs_error);
    if (fs_error) {
        error = "Could not delete Falcon model: " + fs_error.message();
        return false;
    }
    std::filesystem::remove(std::filesystem::path(model.string() + ".part"), fs_error);
    std::filesystem::remove(paths.temp_dir() / "falcon-response.json", fs_error);
    return true;
}

FalconDownloadStatus falcon_download_status(const Paths& paths) {
    FalconDownloadStatus status;
    std::lock_guard<std::mutex> lock(g_download_mutex);
    if (g_download_active) {
        status.state = FalconDownloadStatus::State::Downloading;
        status.bytes_total = kFalconModelBytes;
        const auto part = falcon_model_path(paths).string() + ".part";
        std::error_code error;
        const auto size = std::filesystem::file_size(part, error);
        if (!error) {
            g_download_done = size;
        }
        status.bytes_done = g_download_done;
        return status;
    }
    if (falcon_model_installed(paths)) {
        status.state = FalconDownloadStatus::State::Installed;
        status.bytes_done = kFalconModelBytes;
        return status;
    }
    if (!g_download_error.empty()) {
        status.state = FalconDownloadStatus::State::Failed;
        status.error = g_download_error;
        return status;
    }
    status.state = FalconDownloadStatus::State::Idle;
    return status;
}

bool falcon_start_download(const Paths& paths, std::string& error) {
    error.clear();
    {
        std::lock_guard<std::mutex> lock(g_download_mutex);
        if (g_download_active) {
            error = "Falcon download already in progress.";
            return false;
        }
        if (falcon_model_installed(paths)) {
            error = "Falcon model is already installed.";
            return false;
        }
        std::error_code fs_error;
        std::filesystem::create_directories(paths.models_dir(), fs_error);
        if (fs_error) {
            error = "Could not create models folder.";
            return false;
        }
        g_download_active = true;
        g_download_done = 0;
        g_download_error.clear();
    }

    const auto final_path = falcon_model_path(paths);
    const auto part_path = std::filesystem::path(final_path.string() + ".part");
    const auto error_path = paths.temp_dir() / "falcon-download-error.txt";
    std::error_code fs_error;
    std::filesystem::create_directories(paths.temp_dir(), fs_error);
    std::filesystem::remove(part_path, fs_error);
    std::filesystem::remove(error_path, fs_error);

    std::string command = "curl --location --silent --show-error --fail --output ";
    command += shell_quote(part_path.string());
    command += " " + shell_quote(std::string(kFalconModelUrl));
    command += " 2> " + shell_quote(error_path.string());

    std::thread([final_path, part_path, error_path, command]() {
        const int exit_code = system_exit_code(command);
        std::string failure;
        std::error_code file_error;
        if (exit_code != 0) {
            failure = read_text_file(error_path, 240);
            if (failure.empty()) {
                failure = "download failed (curl code " + std::to_string(exit_code) + ")";
            }
            else {
                failure = trim_copy(failure);
            }
        }
        else {
            const auto size = std::filesystem::file_size(part_path, file_error);
            if (file_error) {
                failure = "download did not produce a file";
            }
            else if (size != kFalconModelBytes) {
                failure = "download size mismatch";
            }
        }

        std::lock_guard<std::mutex> lock(g_download_mutex);
        if (!failure.empty()) {
            std::filesystem::remove(part_path, file_error);
            g_download_error = std::move(failure);
            g_download_active = false;
            return;
        }
        std::filesystem::rename(part_path, final_path, file_error);
        if (file_error) {
            std::filesystem::remove(part_path, file_error);
            g_download_error = "could not finalize model file";
            g_download_active = false;
            return;
        }
        g_download_done = kFalconModelBytes;
        g_download_active = false;
    }).detach();
    return true;
}

FalconCompletionResult send_falcon_chat_request(const std::vector<ChatTurn>& history,
                                                const Paths& paths,
                                                const FalconTextCallback& on_partial,
                                                const FalconTextCallback& on_status,
                                                const std::function<bool()>& cancelled) {
    FalconCompletionResult result;
    if (cancelled && cancelled()) {
        result.message = "Request cancelled.";
        return result;
    }
    if (!falcon_model_installed(paths)) {
        result.message = "Falcon model is not installed.";
        return result;
    }
    if (history.empty()) {
        result.message = "Chat message is empty.";
        return result;
    }

    if (on_status) {
        on_status("Loading model...");
    }
    std::string server_error;
    if (!ensure_server_running(paths, server_error)) {
        result.message = server_error.empty() ? "Falcon runtime unavailable." : server_error;
        return result;
    }
    if (cancelled && cancelled()) {
        result.message = "Request cancelled.";
        return result;
    }

    std::error_code fs_error;
    std::filesystem::create_directories(paths.temp_dir(), fs_error);
    const auto request_path = paths.temp_dir() / "falcon-request.json";
    const auto error_path = paths.temp_dir() / "falcon-error.txt";
    std::filesystem::remove(paths.temp_dir() / "falcon-response.json", fs_error);
    std::filesystem::remove(error_path, fs_error);

    const std::string body = build_falcon_request(history);
    {
        std::ofstream output(request_path, std::ios::trunc);
        if (!output) {
            result.message = "Could not write Falcon request.";
            return result;
        }
        output << body;
        if (!output) {
            result.message = "Could not write Falcon request.";
            return result;
        }
    }

    if (on_status) {
        on_status("Thinking...");
    }

    std::string command = "curl --silent --show-error --no-buffer --max-time 180 ";
    command += "--header " + shell_quote("Content-Type: application/json");
    command += " --data-binary @" + shell_quote(request_path.string());
    command += " " + shell_quote(std::string(kFalconServerUrl) + "/v1/chat/completions");
    command += " 2> " + shell_quote(error_path.string());

#if defined(_WIN32)
    (void) command;
    result.message = "Falcon offline chat is not available on Windows.";
    return result;
#else
    FILE* pipe = popen(command.c_str(), "r");
    if (!pipe) {
        result.message = "Could not start Falcon request.";
        return result;
    }

    std::string reply;
    std::string raw_response;
    std::string line;
    bool stopped = false;
    const auto handle_line = [&]() {
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        if (line.rfind("data: ", 0) == 0) {
            const std::string_view payload(line.data() + 6, line.size() - 6);
            if (payload != "[DONE]") {
                const auto delta = extract_stream_delta_content(payload);
                if (!delta.empty()) {
                    reply += delta;
                    if (on_partial) {
                        on_partial(reply);
                    }
                }
                else if (reply.empty() && raw_response.size() < 1000) {
                    raw_response.append(payload);
                }
            }
        }
        else if (!line.empty() && line[0] != ':') {
            if (raw_response.size() < 1000) {
                raw_response += line;
            }
        }
        line.clear();
    };

    int ch = 0;
    while ((ch = fgetc(pipe)) != EOF) {
        if (ch == '\n') {
            handle_line();
            if (cancelled && cancelled()) {
                stopped = true;
                break;
            }
        }
        else {
            line.push_back(static_cast<char>(ch));
            if (line.size() >= 4096) {
                handle_line();
            }
        }
    }
    if (!line.empty() && !stopped) {
        handle_line();
    }

    const int status = pclose(pipe);
    int exit_code = 0;
    if (status == -1) {
        exit_code = -1;
    }
    else if (WIFEXITED(status)) {
        exit_code = WEXITSTATUS(status);
    }
    else if (WIFSIGNALED(status)) {
        exit_code = 128 + WTERMSIG(status);
    }
    else {
        exit_code = status;
    }

    if (stopped) {
        result.message = "Request cancelled.";
        if (!reply.empty()) {
            result.ok = true;
            result.reply = trim_copy(reply);
        }
        return result;
    }

    if (reply.empty()) {
        std::string detail = read_text_file(error_path, 240);
        if (detail.empty()) {
            detail = raw_response.empty() ? ("curl exit code " + std::to_string(exit_code))
                                          : raw_response;
        }
        result.message = "Falcon request failed: " + trim_copy(detail);
        return result;
    }

    result.ok = true;
    result.message = "Falcon reply received.";
    result.reply = trim_copy(reply);
    return result;
#endif
}

void falcon_stop_server() {
#if defined(_WIN32)
    return;
#else
    std::lock_guard<std::mutex> lock(g_server_mutex);
    stop_server_locked();
#endif
}

} // namespace app
