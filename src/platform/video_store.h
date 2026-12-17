/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace platform::videos {

struct Job {
    std::string id;
    std::string provider{"meta"};
    std::string local_file;
    std::string prompt;
    std::string status;
    int progress{0};
    int duration{10};
    std::string ratio{"16:9"};
    std::string resolution;
    std::string created_at;
    std::string updated_at;
    std::int64_t last_polled_at{0};
    std::string error;
};

std::filesystem::path root_from_generated_dir(const std::filesystem::path& generated_dir);
bool ensure_directories(const std::filesystem::path& root, std::string& error);
std::vector<Job> load_jobs(const std::filesystem::path& root, std::string& error);
bool save_jobs(const std::filesystem::path& root,
               const std::vector<Job>& jobs,
               std::string& error);

} // namespace platform::videos
