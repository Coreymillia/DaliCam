/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>

namespace app {

struct GeminiVideoJobInfo {
    bool ok{false};
    std::string message;
    std::string id;
    std::string status;
    int progress{0};
    std::string error_code;
    std::string error_message;
};

GeminiVideoJobInfo create_gemini_video_job(std::string_view api_key,
                                           std::string_view prompt,
                                           int duration,
                                           std::string_view ratio,
                                           std::string_view resolution,
                                           const std::optional<std::filesystem::path>& reference_image_path,
                                           const std::filesystem::path& temp_dir);

GeminiVideoJobInfo poll_gemini_video_job(std::string_view api_key,
                                         std::string_view interaction_id,
                                         const std::filesystem::path& temp_dir);

bool download_gemini_video(std::string_view api_key,
                           std::string_view interaction_id,
                           const std::filesystem::path& output_path,
                           const std::filesystem::path& temp_dir,
                           std::string& error);

} // namespace app
