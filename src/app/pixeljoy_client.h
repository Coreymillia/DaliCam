/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <string>
#include <string_view>
#include <vector>

namespace platform::autobot {
struct HistoryEntry;
}

namespace app {

class Settings;
class Paths;

struct PixelJoyCommandResult {
    bool ok{false};
    int exit_code{0};
    std::string output;
};

// Sends AutoBot text to a configured PixelJoy BLE LED panel in the background.
// No-op unless settings.pixeljoy_enabled is true and text is non-empty.
void send_pixeljoy_text_async(const Settings& settings,
                              const Paths& paths,
                              std::string_view text);

// Resends the most recently sent PixelJoy text (or PIXELJOY READY) so style
// changes (flip/font/speed/color) take effect immediately.
void resend_pixeljoy_text_async(const Settings& settings,
                                const Paths& paths);

// Sends the current history playlist or latest saved chat reply (or
// PIXELJOY READY) according to the configured PixelJoy content source.
void send_pixeljoy_current_preview_async(const Settings& settings,
                                         const Paths& paths);

// Builds a newest-first history playlist suitable for the LED marquee.
std::string build_pixeljoy_history_playlist(
    const std::vector<platform::autobot::HistoryEntry>& entries,
    std::size_t max_chars = 600);

// WebUI helpers: scan nearby PixelJoy panels and send a synchronous test text.
PixelJoyCommandResult scan_pixeljoy_panels(const Paths& paths, int timeout_seconds = 8);
PixelJoyCommandResult test_pixeljoy_text(const Settings& settings,
                                         const Paths& paths,
                                         std::string_view text);

} // namespace app
