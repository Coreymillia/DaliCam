/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#include "text_clipboard.h"

namespace app {
namespace {

std::string g_clipboard_text;

} // namespace

void set_clipboard_text(std::string_view text) {
    g_clipboard_text.assign(text.data(), text.size());
}

const std::string& clipboard_text() {
    return g_clipboard_text;
}

void clear_clipboard_text() {
    g_clipboard_text.clear();
}

} // namespace app
