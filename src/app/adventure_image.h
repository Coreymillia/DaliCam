/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include "model_catalog.h"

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
AdventureImageResult generate_adventure_image(const Settings& settings,
                                              const Paths& paths,
                                              std::string_view prompt,
                                              std::string_view session_id,
                                              std::string_view preset_id,
                                              std::string_view preset_label);

} // namespace app
