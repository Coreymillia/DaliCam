/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#include "webui_info.h"

#include <algorithm>
#include <cctype>
#include <cstring>
#include <fstream>
#include <string>
#include <string_view>

#if defined(__linux__) || defined(__APPLE__)
#include <arpa/inet.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <sys/socket.h>
#endif

namespace platform::webui {
namespace {

std::string trim(std::string value) {
    const auto not_space = [](unsigned char ch) { return !std::isspace(ch); };
    value.erase(value.begin(), std::find_if(value.begin(), value.end(), not_space));
    value.erase(std::find_if(value.rbegin(), value.rend(), not_space).base(), value.end());
    return value;
}

std::string lowercase(std::string value) {
    std::transform(value.begin(), value.end(), value.begin(), [](unsigned char ch) {
        return static_cast<char>(std::tolower(ch));
    });
    return value;
}

std::string detect_ipv4_address() {
#if defined(__linux__) || defined(__APPLE__)
    ifaddrs* interfaces = nullptr;
    if (::getifaddrs(&interfaces) != 0) {
        return {};
    }
    std::string preferred;
    std::string fallback;
    for (auto* entry = interfaces; entry; entry = entry->ifa_next) {
        if (!entry->ifa_addr || entry->ifa_addr->sa_family != AF_INET) {
            continue;
        }
        if ((entry->ifa_flags & IFF_UP) == 0 || (entry->ifa_flags & IFF_LOOPBACK) != 0) {
            continue;
        }
        const auto* address = reinterpret_cast<const sockaddr_in*>(entry->ifa_addr);
        char text[INET_ADDRSTRLEN]{};
        if (!::inet_ntop(AF_INET, &address->sin_addr, text, sizeof(text))) {
            continue;
        }
        const std::string ip(text);
        if (ip.rfind("169.254.", 0) == 0) {
            continue;
        }
        const std::string name = entry->ifa_name ? entry->ifa_name : "";
        if (name.rfind("wlan", 0) == 0 || name.rfind("wlp", 0) == 0 ||
            name.rfind("eth", 0) == 0 || name.rfind("en", 0) == 0) {
            if (preferred.empty()) {
                preferred = ip;
            }
        }
        else if (fallback.empty()) {
            fallback = ip;
        }
    }
    ::freeifaddrs(interfaces);
    if (!preferred.empty()) {
        return preferred;
    }
    if (!fallback.empty()) {
        return fallback;
    }
#endif
    return {};
}

} // namespace

std::string access_host(std::uint16_t port) {
    const auto ip = detect_ipv4_address();
    const auto host = ip.empty() ? std::string("127.0.0.1") : ip;
    return host + ":" + std::to_string(port);
}

std::string access_url(std::uint16_t port) {
    return "http://" + access_host(port);
}

bool using_default_password(const std::filesystem::path& settings_path) {
    const auto auth_path = settings_path.parent_path() / "webui-auth.ini";
    std::ifstream input(auth_path);
    if (!input) {
        return true;
    }
    std::string line;
    while (std::getline(input, line)) {
        line = trim(line);
        if (line.empty() || line.front() == '#' || line.front() == ';') {
            continue;
        }
        const auto separator = line.find('=');
        if (separator == std::string::npos) {
            continue;
        }
        const auto key = lowercase(trim(line.substr(0, separator)));
        const auto value = trim(line.substr(separator + 1));
        if (key == "password_hash" && !value.empty()) {
            return false;
        }
    }
    return true;
}

std::string password_hint(const std::filesystem::path& settings_path) {
    return using_default_password(settings_path) ? "Default password: dali"
                                                 : "Use your WebUI password";
}

} // namespace platform::webui
