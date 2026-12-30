/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <string>
#include <string_view>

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

// WebUI helpers: scan nearby PixelJoy panels and send a synchronous test text.
PixelJoyCommandResult scan_pixeljoy_panels(const Paths& paths, int timeout_seconds = 8);
PixelJoyCommandResult test_pixeljoy_text(const Settings& settings,
                                         const Paths& paths,
                                         std::string_view text);

} // namespace app
