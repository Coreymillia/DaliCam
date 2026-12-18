/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#include "image_metadata.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <ctime>
#include <fstream>
#include <iomanip>
#include <sstream>
#include <string>

namespace platform::image_metadata {
namespace {

std::string trim(std::string value) {
    const auto not_space = [](unsigned char ch) { return !std::isspace(ch); };
    value.erase(value.begin(), std::find_if(value.begin(), value.end(), not_space));
    value.erase(std::find_if(value.rbegin(), value.rend(), not_space).base(), value.end());
    return value;
}

std::string escape_value(std::string_view value) {
    std::string escaped;
    escaped.reserve(value.size() + 8);
    for (const char ch : value) {
        switch (ch) {
            case '\\': escaped += "\\\\"; break;
            case '\n': escaped += "\\n"; break;
            case '\r': break;
            case '\t': escaped += "\\t"; break;
            default: escaped.push_back(ch); break;
        }
    }
    return escaped;
}

std::string unescape_value(std::string_view value) {
    std::string output;
    output.reserve(value.size());
    for (std::size_t index = 0; index < value.size(); ++index) {
        if (value[index] == '\\' && index + 1 < value.size()) {
            const char next = value[++index];
            switch (next) {
                case 'n': output.push_back('\n'); break;
                case 't': output.push_back('\t'); break;
                case '\\': output.push_back('\\'); break;
                default: output.push_back(next); break;
            }
        }
        else {
            output.push_back(value[index]);
        }
    }
    return output;
}

} // namespace

std::filesystem::path metadata_path(const std::filesystem::path& image_path) {
    return image_path.parent_path() / ".meta" / (image_path.filename().string() + ".ini");
}

bool save(const std::filesystem::path& image_path,
          const ImageMetadata& metadata,
          std::string& error) {
    error.clear();
    const auto path = metadata_path(image_path);
    std::error_code filesystem_error;
    std::filesystem::create_directories(path.parent_path(), filesystem_error);
    if (filesystem_error) {
        error = "could not create metadata directory: " + filesystem_error.message();
        return false;
    }
    std::ofstream output(path, std::ios::trunc);
    if (!output) {
        error = "could not open metadata file for writing";
        return false;
    }
    output << "[image]\n";
    output << "prompt=" << escape_value(metadata.prompt) << '\n';
    output << "full_prompt=" << escape_value(metadata.full_prompt) << '\n';
    output << "provider=" << escape_value(metadata.provider) << '\n';
    output << "model=" << escape_value(metadata.model) << '\n';
    output << "preset_id=" << escape_value(metadata.preset_id) << '\n';
    output << "preset_label=" << escape_value(metadata.preset_label) << '\n';
    output << "source=" << escape_value(metadata.source) << '\n';
    output << "source_filename=" << escape_value(metadata.source_filename) << '\n';
    output << "created_at=" << escape_value(metadata.created_at.empty() ? current_utc_timestamp() : metadata.created_at) << '\n';
    if (!output) {
        error = "failed while writing metadata file";
        return false;
    }
    return true;
}

ImageMetadata load(const std::filesystem::path& image_path) {
    ImageMetadata metadata;
    std::ifstream input(metadata_path(image_path));
    if (!input) {
        return metadata;
    }
    metadata.present = true;
    std::string line;
    while (std::getline(input, line)) {
        line = trim(line);
        if (line.empty() || line.front() == '#' || line.front() == ';' ||
            (line.front() == '[' && line.back() == ']')) {
            continue;
        }
        const auto separator = line.find('=');
        if (separator == std::string::npos) {
            continue;
        }
        const auto key = trim(line.substr(0, separator));
        const auto value = unescape_value(line.substr(separator + 1));
        if (key == "prompt") metadata.prompt = value;
        else if (key == "full_prompt") metadata.full_prompt = value;
        else if (key == "provider") metadata.provider = value;
        else if (key == "model") metadata.model = value;
        else if (key == "preset_id") metadata.preset_id = value;
        else if (key == "preset_label") metadata.preset_label = value;
        else if (key == "source") metadata.source = value;
        else if (key == "source_filename") metadata.source_filename = value;
        else if (key == "created_at") metadata.created_at = value;
    }
    return metadata;
}

bool remove(const std::filesystem::path& image_path) {
    std::error_code error;
    return std::filesystem::remove(metadata_path(image_path), error) || !error;
}

std::string current_utc_timestamp() {
    const auto now = std::chrono::system_clock::now();
    const auto time = std::chrono::system_clock::to_time_t(now);
    std::tm utc{};
#if defined(_WIN32)
    gmtime_s(&utc, &time);
#else
    gmtime_r(&time, &utc);
#endif
    char buffer[32]{};
    std::strftime(buffer, sizeof(buffer), "%Y-%m-%dT%H:%M:%SZ", &utc);
    return buffer;
}

} // namespace platform::image_metadata
