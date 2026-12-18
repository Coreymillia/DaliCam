/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstdint>
#include <filesystem>
#include <string>

namespace platform::webui {

std::string access_url(std::uint16_t port = 8080);
std::string access_host(std::uint16_t port = 8080);
bool using_default_password(const std::filesystem::path& settings_path);
std::string password_hint(const std::filesystem::path& settings_path);

} // namespace platform::webui
