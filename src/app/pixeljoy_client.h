/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <string_view>

namespace app {

class Settings;
class Paths;

// Sends AutoBot text to a configured PixelJoy BLE LED panel in the background.
// No-op unless settings.pixeljoy_enabled is true and text is non-empty.
void send_pixeljoy_text_async(const Settings& settings,
                              const Paths& paths,
                              std::string_view text);

} // namespace app
