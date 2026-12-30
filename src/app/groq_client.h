/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace app {

struct GroqCompletionResult {
    bool ok{false};
    int http_code{0};
    std::string content;
    std::string error;
    int quota_limit{-1};
    int quota_remaining{-1};
    int quota_used{-1};
    long quota_reset_seconds{0};
    long quota_retry_seconds{0};
    std::uint32_t total_tokens{0};
};

struct GroqMessage {
    std::string role;
    std::string content;
};

int groq_completion_budget(std::size_t prompt_chars, int configured_max_tokens);

GroqCompletionResult groq_chat_completion_messages(
    std::string_view api_key,
    const std::vector<GroqMessage>& messages,
    int max_completion_tokens,
    double temperature,
    const std::filesystem::path& temp_dir,
    std::string_view model = {});

GroqCompletionResult groq_chat_completion(std::string_view api_key,
                                          std::string_view prompt,
                                          int max_completion_tokens,
                                          double temperature,
                                          const std::filesystem::path& temp_dir,
                                          std::string_view model = {});

} // namespace app
