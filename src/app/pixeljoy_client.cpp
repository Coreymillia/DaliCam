/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#include "pixeljoy_client.h"

#include "autobot_config.h"
#include "paths.h"
#include "autobot_store.h"
#include "settings.h"

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <fcntl.h>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <string>
#include <system_error>
#include <sys/wait.h>
#include <thread>
#include <unistd.h>

#ifndef APP_PIXELJOY_SCRIPT_PATH
#define APP_PIXELJOY_SCRIPT_PATH "/usr/share/dalicam/scripts/pixeljoy_send.py"
#endif

namespace app {
namespace {

std::string shell_quote(std::string_view value) {
    std::string quoted;
    quoted.reserve(value.size() + 2);
    quoted.push_back('\'');
    for (const char ch : value) {
        if (ch == '\'') {
            quoted.append("'\\''");
        }
        else {
            quoted.push_back(ch);
        }
    }
    quoted.push_back('\'');
    return quoted;
}

std::atomic<std::uint64_t> next_job_id{0};

std::mutex& last_pixeljoy_text_mutex() {
    static std::mutex mutex;
    return mutex;
}

std::string& last_pixeljoy_text() {
    static std::string text;
    return text;
}

std::mutex& stream_mutex() {
    static std::mutex mutex;
    return mutex;
}

pid_t& stream_pid() {
    static pid_t pid = -1;
    return pid;
}

bool process_running(pid_t pid) {
    if (pid <= 0) {
        return false;
    }
    int status = 0;
    const pid_t result = waitpid(pid, &status, WNOHANG);
    if (result == 0) {
        return true;
    }
    if (result == pid || errno == ECHILD) {
        return false;
    }
    return false;
}

void stop_child_locked() {
    pid_t& pid = stream_pid();
    if (pid > 0 && process_running(pid)) {
        kill(pid, SIGTERM);
        for (int i = 0; i < 20; ++i) {
            if (!process_running(pid)) {
                break;
            }
            usleep(50000);
        }
        if (process_running(pid)) {
            kill(pid, SIGKILL);
            (void) waitpid(pid, nullptr, 0);
        }
    }
    pid = -1;
}

std::string json_escape(std::string_view value) {
    std::string escaped;
    escaped.reserve(value.size() + 8);
    for (const char ch : value) {
        switch (ch) {
            case '\\':
                escaped += "\\\\";
                break;
            case '"':
                escaped += "\\\"";
                break;
            case '\n':
                escaped += "\\n";
                break;
            case '\r':
                escaped += "\\r";
                break;
            case '\t':
                escaped += "\\t";
                break;
            default:
                escaped.push_back(ch);
                break;
        }
    }
    return escaped;
}

std::filesystem::path live_state_path(const Paths& paths) {
    return paths.temp_dir() / "pixeljoy_live.json";
}

bool write_live_state_file(const Settings& settings,
                           const Paths& paths,
                           std::string_view message) {
    std::error_code fs_error;
    std::filesystem::create_directories(paths.temp_dir(), fs_error);
    const auto path = live_state_path(paths);
    const auto temp_path = path.string() + ".tmp";
    std::ofstream output(temp_path, std::ios::trunc);
    if (!output) {
        return false;
    }
    output << "{\"enabled\":" << (settings.pixeljoy_enabled ? "true" : "false")
           << ",\"address\":\"" << json_escape(settings.pixeljoy_address) << "\""
           << ",\"model\":\"" << json_escape(autoBotPixelJoyModelId(settings.pixeljoy_model)) << "\""
           << ",\"text\":\"" << json_escape(message) << "\""
           << ",\"color\":\"" << json_escape(autoBotPixelJoyColorId(settings.pixeljoy_color)) << "\""
           << ",\"font_height\":" << autoBotPixelJoyFontHeight(settings.pixeljoy_font_size)
           << ",\"speed\":" << autoBotPixelJoySpeedValue(settings.pixeljoy_speed)
           << ",\"flip\":" << (settings.pixeljoy_flip ? "true" : "false")
           << "}\n";
    output.close();
    if (!output) {
        return false;
    }
    std::error_code rename_error;
    std::filesystem::rename(temp_path, path, rename_error);
    if (rename_error) {
        std::filesystem::remove(path, rename_error);
        std::filesystem::rename(temp_path, path, rename_error);
    }
    return !rename_error;
}

pid_t spawn_stream_process(const Paths& paths) {
    const auto state_path = live_state_path(paths);
    const auto log_path = paths.logs_dir() / "pixeljoy.log";
    std::error_code fs_error;
    std::filesystem::create_directories(log_path.parent_path(), fs_error);
    const std::string parent_pid = std::to_string(static_cast<long long>(getpid()));
    const pid_t pid = fork();
    if (pid < 0) {
        return -1;
    }
    if (pid == 0) {
        const int fd = open(log_path.c_str(), O_WRONLY | O_CREAT | O_APPEND, 0644);
        if (fd >= 0) {
            dup2(fd, STDOUT_FILENO);
            dup2(fd, STDERR_FILENO);
            if (fd > STDERR_FILENO) {
                close(fd);
            }
        }
        execlp("python3",
               "python3",
               APP_PIXELJOY_SCRIPT_PATH,
               "--live-file",
               state_path.c_str(),
               "--parent-pid",
               parent_pid.c_str(),
               static_cast<char*>(nullptr));
        _exit(127);
    }
    return pid;
}

void ensure_stream_locked(const Paths& paths) {
    pid_t& pid = stream_pid();
    if (pid > 0 && process_running(pid)) {
        return;
    }
    pid = spawn_stream_process(paths);
}

std::string make_text_file(const std::filesystem::path& temp_dir,
                           std::string_view text) {
    std::error_code fs_error;
    std::filesystem::create_directories(temp_dir, fs_error);
    const auto stamp = std::chrono::duration_cast<std::chrono::milliseconds>(
                           std::chrono::steady_clock::now().time_since_epoch())
                           .count();
    const auto job_id = next_job_id.fetch_add(1);
    const auto path = temp_dir /
                      ("pixeljoy-" + std::to_string(stamp) + "-" +
                       std::to_string(job_id) + ".txt");
    std::ofstream output(path, std::ios::trunc);
    if (!output) {
        return {};
    }
    output << text;
    return path.string();
}

PixelJoyCommandResult run_capture(const std::string& command) {
    PixelJoyCommandResult result;
    FILE* pipe = popen(command.c_str(), "r");
    if (!pipe) {
        result.exit_code = -1;
        result.output = "could not start command";
        return result;
    }
    std::string output;
    char buffer[512];
    while (fgets(buffer, sizeof(buffer), pipe) != nullptr) {
        output.append(buffer);
        if (output.size() > 16384) {
            output.resize(16384);
            break;
        }
    }
    const int status = pclose(pipe);
    result.exit_code = (status >= 0 && WIFEXITED(status)) ? WEXITSTATUS(status) : status;
    result.ok = result.exit_code == 0;
    while (!output.empty() && (output.back() == '\n' || output.back() == '\r')) {
        output.pop_back();
    }
    result.output = std::move(output);
    return result;
}

} // namespace

void send_pixeljoy_text_async(const Settings& settings,
                              const Paths& paths,
                              std::string_view text) {
    if (!settings.pixeljoy_enabled || text.empty()) {
        return;
    }
    std::string message(text);
    while (!message.empty() &&
           (message.back() == '\n' || message.back() == '\r' || message.back() == ' ')) {
        message.pop_back();
    }
    if (message.empty()) {
        return;
    }
    {
        std::lock_guard<std::mutex> lock(last_pixeljoy_text_mutex());
        last_pixeljoy_text() = message;
    }
    std::lock_guard<std::mutex> lock(stream_mutex());
    if (!write_live_state_file(settings, paths, message)) {
        return;
    }
    ensure_stream_locked(paths);
}

void resend_pixeljoy_text_async(const Settings& settings,
                                const Paths& paths) {
    if (!settings.pixeljoy_enabled) {
        return;
    }
    std::string text;
    {
        std::lock_guard<std::mutex> lock(last_pixeljoy_text_mutex());
        text = last_pixeljoy_text();
    }
    if (text.empty()) {
        text = "PIXELJOY READY";
    }
    send_pixeljoy_text_async(settings, paths, text);
}

void send_pixeljoy_current_preview_async(const Settings& settings,
                                         const Paths& paths) {
    if (!settings.pixeljoy_enabled) {
        return;
    }
    const auto root = paths.autobot_dir();
    std::string error;
    std::string latest;
    long long latest_timestamp = -1;
    if (autoBotPixelJoySendsHistory(settings.pixeljoy_source)) {
        std::vector<platform::autobot::HistoryEntry> history;
        (void) platform::autobot::load_history(root, history, error);
        if (!history.empty() && !history.front().text.empty()) {
            latest = history.front().text;
            latest_timestamp = static_cast<long long>(history.front().epoch);
        }
    }
    if (autoBotPixelJoySendsReplies(settings.pixeljoy_source)) {
        platform::autobot::ChatState chat;
        (void) platform::autobot::load_chat(root, chat, error);
        for (auto it = chat.messages.rbegin(); it != chat.messages.rend(); ++it) {
            if (it->role == "assistant" && !it->content.empty()) {
                const long long timestamp = static_cast<long long>(chat.thread_at);
                if (latest.empty() || timestamp >= latest_timestamp) {
                    latest = it->content;
                }
                break;
            }
        }
    }
    if (latest.empty()) {
        latest = "PIXELJOY READY";
    }
    send_pixeljoy_text_async(settings, paths, latest);
}

void stop_pixeljoy_stream() {
    std::lock_guard<std::mutex> lock(stream_mutex());
    stop_child_locked();
}

PixelJoyCommandResult scan_pixeljoy_panels(const Paths& paths,
                                           int timeout_seconds) {
    bool was_running = false;
    {
        std::lock_guard<std::mutex> lock(stream_mutex());
        was_running = process_running(stream_pid());
        if (was_running) {
            stop_child_locked();
        }
    }
    const int timeout = std::max(3, std::min(timeout_seconds, 20));
    std::string command = "python3 ";
    command += shell_quote(APP_PIXELJOY_SCRIPT_PATH);
    command += " --scan --timeout " + std::to_string(timeout);
    command += " 2>&1";
    auto result = run_capture(command);
    if (was_running) {
        std::lock_guard<std::mutex> lock(stream_mutex());
        std::error_code fs_error;
        if (std::filesystem::exists(live_state_path(paths), fs_error)) {
            ensure_stream_locked(paths);
        }
    }
    return result;
}

PixelJoyCommandResult test_pixeljoy_text(const Settings& settings,
                                         const Paths& paths,
                                         std::string_view text) {
    bool was_running = false;
    {
        std::lock_guard<std::mutex> lock(stream_mutex());
        was_running = process_running(stream_pid());
        if (was_running) {
            stop_child_locked();
        }
    }
    struct StreamResume {
        const Paths& paths;
        bool was_running;
        ~StreamResume() {
            if (!was_running) {
                return;
            }
            std::lock_guard<std::mutex> lock(stream_mutex());
            std::error_code fs_error;
            if (std::filesystem::exists(live_state_path(paths), fs_error)) {
                ensure_stream_locked(paths);
            }
        }
    } resume{paths, was_running};
    std::string message(text);
    const std::string text_path = make_text_file(paths.temp_dir(), message);
    if (text_path.empty()) {
        PixelJoyCommandResult result;
        result.exit_code = -1;
        result.output = "could not write temporary text file";
        return result;
    }
    const std::string color = autoBotPixelJoyColorId(settings.pixeljoy_color);
    const int font_height = autoBotPixelJoyFontHeight(settings.pixeljoy_font_size);
    const int speed = autoBotPixelJoySpeedValue(settings.pixeljoy_speed);
    std::string command = "python3 ";
    command += shell_quote(APP_PIXELJOY_SCRIPT_PATH);
    command += " --text-file " + shell_quote(text_path);
    command += " --color " + shell_quote(color);
    command += " --font-height " + std::to_string(font_height);
    command += " --speed " + std::to_string(speed);
    if (settings.pixeljoy_flip) {
        command += " --flip";
    }
    command += " --timeout 15";
    if (!settings.pixeljoy_address.empty()) {
        command += " --address " + shell_quote(settings.pixeljoy_address);
    }
    if (!settings.pixeljoy_model.empty()) {
        command += " --model " + shell_quote(settings.pixeljoy_model);
    }
    command += " 2>&1";
    auto result = run_capture(command);
    std::error_code fs_error;
    std::filesystem::remove(text_path, fs_error);
    return result;
}

} // namespace app
