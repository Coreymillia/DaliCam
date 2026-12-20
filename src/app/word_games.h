/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <string>
#include <string_view>
#include <vector>

namespace app {

struct WordGamePreset {
    const char* id;
    const char* name;
    const char* tagline;
    const char* system_prompt;
    const char* starter_prompt;
};

const std::vector<WordGamePreset>& word_game_presets();
const WordGamePreset* find_word_game_preset(std::string_view id);
const WordGamePreset& default_word_game_preset();
std::string normalize_word_game_preset_id(std::string_view id);

} // namespace app
