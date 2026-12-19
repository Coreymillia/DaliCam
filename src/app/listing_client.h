/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include "model_catalog.h"

#include <filesystem>
#include <string>
#include <string_view>

namespace app {

struct ListingGenerationResult {
    bool ok{false};
    std::string message;
    std::string listing_text;
    std::filesystem::path response_path;
    std::filesystem::path error_path;
};

ListingGenerationResult generate_listing_request(GenerationProvider provider,
                                                 std::string_view api_key,
                                                 std::string_view model,
                                                 std::string_view prompt,
                                                 const std::filesystem::path& source_image_path,
                                                 const std::filesystem::path& temp_dir);

ListingGenerationResult generate_deepseek_listing_request(
    std::string_view api_key,
    std::string_view model,
    std::string_view prompt,
    const std::filesystem::path& source_image_path,
    const std::filesystem::path& temp_dir,
    std::string_view thinking = "off");

} // namespace app
