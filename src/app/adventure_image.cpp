/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#include "adventure_image.h"

#include "gemini_client.h"
#include "image_metadata.h"
#include "meta_client.h"
#include "openai_client.h"
#include "paths.h"
#include "settings.h"

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <system_error>

namespace app {
namespace {

std::string trim_copy(std::string_view value) {
    std::size_t begin = 0;
    while (begin < value.size() && std::isspace(static_cast<unsigned char>(value[begin]))) {
        ++begin;
    }
    std::size_t end = value.size();
    while (end > begin && std::isspace(static_cast<unsigned char>(value[end - 1]))) {
        --end;
    }
    return std::string(value.substr(begin, end - begin));
}

} // namespace

AdventureImageConfig adventure_image_config(const Settings& settings) {
    AdventureImageConfig config;
    config.provider = Settings::provider_from_setting(settings.generation_provider);
    config.provider_id = std::string(provider_to_string(config.provider));
    config.provider_name = std::string(provider_label(config.provider));
    if (config.provider == GenerationProvider::OpenAI) {
        config.model = settings.openai_model;
        config.api_key = settings.openai_api_key;
    }
    else if (config.provider == GenerationProvider::Meta) {
        config.model = settings.meta_model;
        config.api_key = settings.meta_api_key;
    }
    else {
        config.model = settings.gemini_model;
        config.api_key = settings.gemini_api_key;
    }
    return config;
}

std::string adventure_image_cost_note(GenerationProvider provider) {
    switch (provider) {
    case GenerationProvider::Meta:
        return "~$0.01/image approximate";
    case GenerationProvider::Gemini:
        return "~$0.02-$0.04/image approximate";
    case GenerationProvider::OpenAI:
        return "~$0.04+/image approximate";
    }
    return "check provider pricing";
}

bool adventure_image_available(const Settings& settings, std::string& reason) {
    reason.clear();
    if (!settings.allow_text_only_generation) {
        reason = "Enable Allow text-only generation in Settings.";
        return false;
    }
    const auto config = adventure_image_config(settings);
    if (config.api_key.empty()) {
        reason = "Set the " + config.provider_name + " API key in Settings.";
        return false;
    }
    return true;
}

AdventureImageResult generate_adventure_image(const Settings& settings,
                                              const Paths& paths,
                                              std::string_view prompt,
                                              std::string_view session_id,
                                              std::string_view preset_id,
                                              std::string_view preset_label) {
    AdventureImageResult output;
    std::string reason;
    if (!adventure_image_available(settings, reason)) {
        output.message = reason;
        return output;
    }

    std::error_code filesystem_error;
    std::filesystem::create_directories(paths.adventures_dir(), filesystem_error);
    if (filesystem_error) {
        output.message = "Could not create adventure image folder: " + filesystem_error.message();
        return output;
    }
    std::filesystem::create_directories(paths.temp_dir(), filesystem_error);
    if (filesystem_error) {
        output.message = "Could not create temporary folder: " + filesystem_error.message();
        return output;
    }

    const auto config = adventure_image_config(settings);
    std::string full_prompt = trim_copy(prompt);
    if (full_prompt.empty()) {
        full_prompt = "An illustrated choose-your-own-adventure scene";
    }
    const auto output_path = paths.build_adventure_path("adventure", ".jpg");
    const ImageGenerationResult result =
        config.provider == GenerationProvider::OpenAI
            ? generate_openai_image_request(config.api_key,
                                            config.model,
                                            full_prompt,
                                            output_path,
                                            paths.temp_dir())
            : (config.provider == GenerationProvider::Meta
                   ? generate_meta_image_request(config.api_key,
                                                 config.model,
                                                 full_prompt,
                                                 output_path,
                                                 paths.temp_dir())
                   : generate_gemini_image_request(config.api_key,
                                                   config.model,
                                                   full_prompt,
                                                   output_path,
                                                   paths.temp_dir()));
    if (!result.ok) {
        output.message = result.message.empty() ? "Image generation failed." : result.message;
        return output;
    }

    platform::image_metadata::ImageMetadata metadata;
    metadata.prompt = full_prompt;
    metadata.full_prompt = full_prompt;
    metadata.provider = config.provider_id;
    metadata.model = config.model;
    metadata.preset_id = std::string(preset_id);
    metadata.preset_label = std::string(preset_label);
    metadata.source = "adventure";
    metadata.source_filename = std::string(session_id);
    metadata.created_at = platform::image_metadata::current_utc_timestamp();
    std::string metadata_error;
    (void) platform::image_metadata::save(result.image_path, metadata, metadata_error);

    output.ok = true;
    output.filename = result.image_path.filename().string();
    return output;
}

} // namespace app
