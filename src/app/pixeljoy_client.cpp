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
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <string>
#include <system_error>
#include <sys/wait.h>
#include <thread>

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
    const std::string address = settings.pixeljoy_address;
    const std::string model = autoBotPixelJoyModelId(settings.pixeljoy_model);
    const std::string color = autoBotPixelJoyColorId(settings.pixeljoy_color);
    const int font_height = autoBotPixelJoyFontHeight(settings.pixeljoy_font_size);
    const int speed = autoBotPixelJoySpeedValue(settings.pixeljoy_speed);
    const bool flip = settings.pixeljoy_flip;
    const auto temp_dir = paths.temp_dir();
    const auto logs_dir = paths.logs_dir();

    std::thread([message = std::move(message), address, model, color, font_height, speed, flip, temp_dir, logs_dir]() mutable {
        static std::mutex pixeljoy_mutex;
        std::lock_guard<std::mutex> lock(pixeljoy_mutex);

        std::error_code fs_error;
        std::filesystem::create_directories(logs_dir, fs_error);
        const std::string text_path = make_text_file(temp_dir, message);
        if (text_path.empty()) {
            return;
        }

        std::string command = "python3 ";
        command += shell_quote(APP_PIXELJOY_SCRIPT_PATH);
        command += " --text-file " + shell_quote(text_path);
        command += " --color " + shell_quote(color);
        command += " --font-height " + std::to_string(font_height);
        command += " --speed " + std::to_string(speed);
        if (flip) {
            command += " --flip";
        }
        if (!address.empty()) {
            command += " --address " + shell_quote(address);
        }
        if (!model.empty()) {
            command += " --model " + shell_quote(model);
        }
        command += " >> " + shell_quote((logs_dir / "pixeljoy.log").string()) + " 2>&1";
        const int rc = std::system(command.c_str());
        if (rc != 0) {
            std::ofstream log(logs_dir / "pixeljoy.log", std::ios::app);
            if (log) {
                log << "pixeljoy bridge failed (rc=" << rc << ")\n";
            }
        }
        std::filesystem::remove(text_path, fs_error);
    }).detach();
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

std::string build_pixeljoy_history_playlist(
    const std::vector<platform::autobot::HistoryEntry>& entries,
    std::size_t max_chars) {
    if (max_chars == 0) {
        return {};
    }
    constexpr std::string_view separator = "   ***   ";
    std::string playlist;
    for (const auto& entry : entries) {
        if (entry.text.empty()) {
            continue;
        }
        if (playlist.empty()) {
            playlist = entry.text;
            if (playlist.size() > max_chars) {
                playlist.resize(max_chars);
            }
            if (playlist.size() >= max_chars) {
                break;
            }
            continue;
        }
        if (playlist.size() + separator.size() + entry.text.size() > max_chars) {
            break;
        }
        playlist.append(separator);
        playlist.append(entry.text);
    }
    return playlist;
}

void send_pixeljoy_current_preview_async(const Settings& settings,
                                         const Paths& paths) {
    if (!settings.pixeljoy_enabled) {
        return;
    }
    const auto root = paths.autobot_dir();
    std::string error;
    std::string preview;
    if (autoBotPixelJoySendsHistory(settings.pixeljoy_source)) {
        std::vector<platform::autobot::HistoryEntry> history;
        (void) platform::autobot::load_history(root, history, error);
        preview = build_pixeljoy_history_playlist(history);
    }
    if (preview.empty() && autoBotPixelJoySendsReplies(settings.pixeljoy_source)) {
        platform::autobot::ChatState chat;
        (void) platform::autobot::load_chat(root, chat, error);
        for (auto it = chat.messages.rbegin(); it != chat.messages.rend(); ++it) {
            if (it->role == "assistant" && !it->content.empty()) {
                preview = it->content;
                break;
            }
        }
    }
    if (preview.empty()) {
        preview = "PIXELJOY READY";
    }
    send_pixeljoy_text_async(settings, paths, preview);
}

PixelJoyCommandResult scan_pixeljoy_panels(const Paths& paths,
                                           int timeout_seconds) {
    (void) paths;
    const int timeout = std::max(3, std::min(timeout_seconds, 20));
    std::string command = "python3 ";
    command += shell_quote(APP_PIXELJOY_SCRIPT_PATH);
    command += " --scan --timeout " + std::to_string(timeout);
    command += " 2>&1";
    return run_capture(command);
}

PixelJoyCommandResult test_pixeljoy_text(const Settings& settings,
                                         const Paths& paths,
                                         std::string_view text) {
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
