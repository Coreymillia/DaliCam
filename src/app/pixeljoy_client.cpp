/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#include "pixeljoy_client.h"

#include "paths.h"
#include "settings.h"

#include <atomic>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <string>
#include <system_error>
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
    const std::string address = settings.pixeljoy_address;
    const std::string color = settings.pixeljoy_color.empty()
                                  ? std::string("ff0000")
                                  : settings.pixeljoy_color;
    const auto temp_dir = paths.temp_dir();
    const auto logs_dir = paths.logs_dir();

    std::thread([message = std::move(message), address, color, temp_dir, logs_dir]() mutable {
        static std::mutex pixeljoy_mutex;
        std::lock_guard<std::mutex> lock(pixeljoy_mutex);

        std::error_code fs_error;
        std::filesystem::create_directories(temp_dir, fs_error);
        std::filesystem::create_directories(logs_dir, fs_error);
        const auto stamp = std::chrono::duration_cast<std::chrono::milliseconds>(
                               std::chrono::steady_clock::now().time_since_epoch())
                               .count();
        const auto job_id = next_job_id.fetch_add(1);
        const auto text_path = temp_dir /
                               ("pixeljoy-" + std::to_string(stamp) + "-" +
                                std::to_string(job_id) + ".txt");
        {
            std::ofstream output(text_path, std::ios::trunc);
            if (!output) {
                return;
            }
            output << message;
        }

        std::string command = "python3 ";
        command += shell_quote(APP_PIXELJOY_SCRIPT_PATH);
        command += " --text-file " + shell_quote(text_path.string());
        command += " --color " + shell_quote(color);
        if (!address.empty()) {
            command += " --address " + shell_quote(address);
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

} // namespace app
