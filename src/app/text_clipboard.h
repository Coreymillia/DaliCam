/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <string>
#include <string_view>

namespace app {

void set_clipboard_text(std::string_view text);
const std::string& clipboard_text();
void clear_clipboard_text();

} // namespace app
