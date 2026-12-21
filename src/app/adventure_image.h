/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include "model_catalog.h"

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>

namespace app {

class Paths;
class Settings;

struct AdventureImageConfig {
    GenerationProvider provider{GenerationProvider::Gemini};
    std::string provider_id;
    std::string provider_name;
    std::string model;
    std::string api_key;
};

struct AdventureImageResult {
    bool ok{false};
    std::string message;
    std::string filename;
};

AdventureImageConfig adventure_image_config(const Settings& settings);
std::string adventure_image_cost_note(GenerationProvider provider);
bool adventure_image_available(const Settings& settings, std::string& reason);
std::string make_adventure_source_ref(std::string_view source, std::string_view filename);
bool parse_adventure_source_ref(std::string_view ref,
                                std::string& source,
                                std::string& filename);
std::optional<std::filesystem::path> resolve_adventure_source_path(
    const Paths& paths,
    std::string_view ref);
AdventureImageResult generate_adventure_image(
    const Settings& settings,
    const Paths& paths,
    std::string_view prompt,
    std::string_view session_id,
    std::string_view preset_id,
    std::string_view preset_label,
    const std::optional<std::filesystem::path>& source_image_path = std::nullopt);

} // namespace app
