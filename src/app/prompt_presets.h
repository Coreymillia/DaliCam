/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <array>
#include <cstddef>
#include <string>
#include <string_view>

namespace app {

class Settings;

struct PromptPreset {
    std::string_view id;
    std::string_view label;
    std::string_view style_prompt;
    std::string_view fallback_prompt;
    std::string_view shared_rules{};
};

inline constexpr std::size_t kPromptPresetCount = 29;

const std::array<PromptPreset, kPromptPresetCount>& prompt_presets();
const PromptPreset* find_prompt_preset(std::string_view id);
const PromptPreset& default_prompt_preset();
std::string build_prompt(const PromptPreset& preset, std::string_view user_prompt);
std::string build_prompt_for_settings(const Settings& settings, std::string_view user_prompt);

} // namespace app
