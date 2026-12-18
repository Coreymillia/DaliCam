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
#include <vector>

namespace app {

struct ChatTurn {
    std::string role;
    std::string content;
};

struct ChatCompletionResult {
    bool ok{false};
    std::string message;
    std::string reply;
};

ChatCompletionResult send_chat_request(GenerationProvider provider,
                                       std::string_view api_key,
                                       std::string_view model,
                                       std::string_view system_prompt,
                                       const std::vector<ChatTurn>& history,
                                       const std::filesystem::path& temp_dir);

} // namespace app
