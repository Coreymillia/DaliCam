/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <filesystem>
#include <string>

namespace platform::image_metadata {

struct ImageMetadata {
    bool present{false};
    std::string prompt;
    std::string full_prompt;
    std::string provider;
    std::string model;
    std::string preset_id;
    std::string preset_label;
    std::string source;
    std::string source_filename;
    std::string created_at;
};

std::filesystem::path metadata_path(const std::filesystem::path& image_path);
bool save(const std::filesystem::path& image_path,
          const ImageMetadata& metadata,
          std::string& error);
ImageMetadata load(const std::filesystem::path& image_path);
bool remove(const std::filesystem::path& image_path);
std::string current_utc_timestamp();

} // namespace platform::image_metadata
