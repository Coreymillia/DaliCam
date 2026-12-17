/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#include "video_store.h"

#include <algorithm>
#include <cctype>
#include <fstream>
#include <string_view>
#include <system_error>

namespace platform::videos {
namespace {

constexpr std::string_view kJobsFilename = "jobs.ini";

std::string trim(std::string value) {
    const auto is_not_space = [](unsigned char ch) {
        return !std::isspace(ch);
    };
    value.erase(value.begin(), std::find_if(value.begin(), value.end(), is_not_space));
    value.erase(std::find_if(value.rbegin(), value.rend(), is_not_space).base(), value.end());
    return value;
}

std::string escape_value(std::string_view value) {
    std::string escaped;
    escaped.reserve(value.size() + 8);
    for (const char ch : value) {
        switch (ch) {
            case '\\':
                escaped.append("\\\\");
                break;
            case '\n':
                escaped.append("\\n");
                break;
            case '\r':
                break;
            case '\t':
                escaped.append("\\t");
                break;
            default:
                escaped.push_back(ch);
                break;
        }
    }
    return escaped;
}

std::string unescape_value(std::string_view value) {
    std::string output;
    output.reserve(value.size());
    for (std::size_t i = 0; i < value.size(); ++i) {
        if (value[i] == '\\' && i + 1 < value.size()) {
            const char next = value[++i];
            switch (next) {
                case 'n':
                    output.push_back('\n');
                    break;
                case 't':
                    output.push_back('\t');
                    break;
                case '\\':
                    output.push_back('\\');
                    break;
                default:
                    output.push_back(next);
                    break;
            }
        }
        else {
            output.push_back(value[i]);
        }
    }
    return output;
}

std::filesystem::path jobs_path(const std::filesystem::path& root) {
    return root / kJobsFilename;
}

} // namespace

std::filesystem::path root_from_generated_dir(const std::filesystem::path& generated_dir) {
    return generated_dir.parent_path() / "videos";
}

bool ensure_directories(const std::filesystem::path& root, std::string& error) {
    error.clear();
    std::error_code filesystem_error;
    std::filesystem::create_directories(root, filesystem_error);
    if (filesystem_error) {
        error = "unable to create videos directory: " + filesystem_error.message();
        return false;
    }
    return true;
}

std::vector<Job> load_jobs(const std::filesystem::path& root, std::string& error) {
    error.clear();
    std::vector<Job> jobs;
    std::ifstream input(jobs_path(root));
    if (!input) {
        return jobs;
    }

    Job current;
    bool has_current = false;
    std::string line;
    while (std::getline(input, line)) {
        line = trim(std::move(line));
        if (line.empty() || line.front() == '#' || line.front() == ';') {
            continue;
        }
        if (line.front() == '[' && line.back() == ']') {
            if (has_current && !current.id.empty()) {
                jobs.push_back(std::move(current));
                current = {};
                has_current = false;
            }
            continue;
        }
        const auto separator = line.find('=');
        if (separator == std::string::npos) {
            continue;
        }
        const auto key = trim(line.substr(0, separator));
        const auto value = unescape_value(trim(line.substr(separator + 1)));
        if (key == "id") {
            current.id = value;
            has_current = true;
        }
        else if (key == "provider") {
            current.provider = value.empty() ? "meta" : value;
            has_current = true;
        }
        else if (key == "local_file") {
            current.local_file = value;
            has_current = true;
        }
        else if (key == "prompt") {
            current.prompt = value;
            has_current = true;
        }
        else if (key == "status") {
            current.status = value;
            has_current = true;
        }
        else if (key == "progress") {
            try {
                current.progress = std::stoi(value);
            }
            catch (...) {
                current.progress = 0;
            }
            has_current = true;
        }
        else if (key == "duration") {
            try {
                current.duration = std::stoi(value);
            }
            catch (...) {
                current.duration = 10;
            }
            has_current = true;
        }
        else if (key == "ratio") {
            current.ratio = value;
            has_current = true;
        }
        else if (key == "resolution") {
            current.resolution = value;
            has_current = true;
        }
        else if (key == "created_at") {
            current.created_at = value;
            has_current = true;
        }
        else if (key == "updated_at") {
            current.updated_at = value;
            has_current = true;
        }
        else if (key == "last_polled_at") {
            try {
                current.last_polled_at = std::stoll(value);
            }
            catch (...) {
                current.last_polled_at = 0;
            }
            has_current = true;
        }
        else if (key == "error") {
            current.error = value;
            has_current = true;
        }
    }
    if (has_current && !current.id.empty()) {
        jobs.push_back(std::move(current));
    }
    return jobs;
}

bool save_jobs(const std::filesystem::path& root,
               const std::vector<Job>& jobs,
               std::string& error) {
    error.clear();
    if (!ensure_directories(root, error)) {
        return false;
    }
    std::ofstream output(jobs_path(root), std::ios::trunc);
    if (!output) {
        error = "unable to write video jobs file";
        return false;
    }
    for (const auto& job : jobs) {
        output << "[job]\n";
        output << "id=" << escape_value(job.id) << '\n';
        output << "provider=" << escape_value(job.provider.empty() ? std::string("meta") : job.provider) << '\n';
        output << "local_file=" << escape_value(job.local_file) << '\n';
        output << "prompt=" << escape_value(job.prompt) << '\n';
        output << "status=" << escape_value(job.status) << '\n';
        output << "progress=" << job.progress << '\n';
        output << "duration=" << job.duration << '\n';
        output << "ratio=" << escape_value(job.ratio) << '\n';
        output << "resolution=" << escape_value(job.resolution) << '\n';
        output << "created_at=" << escape_value(job.created_at) << '\n';
        output << "updated_at=" << escape_value(job.updated_at) << '\n';
        output << "last_polled_at=" << job.last_polled_at << '\n';
        output << "error=" << escape_value(job.error) << "\n\n";
    }
    if (!output) {
        error = "failed while writing video jobs file";
        return false;
    }
    return true;
}

} // namespace platform::videos
