/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include "chat_client.h"

#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace app {

class Paths;

inline constexpr std::string_view kFalconModelFilename =
    "Falcon-H1-Tiny-90M-Instruct-Q4_K_M.gguf";
inline constexpr std::uint64_t kFalconModelBytes = 58600064ULL;
inline constexpr std::string_view kFalconModelUrl =
    "https://huggingface.co/tiiuae/Falcon-H1-Tiny-90M-Instruct-GGUF/resolve/main/"
    "Falcon-H1-Tiny-90M-Instruct-Q4_K_M.gguf";

struct FalconDownloadStatus {
    enum class State {
        Idle,
        Downloading,
        Installed,
        Failed,
    };

    State state{State::Idle};
    std::uint64_t bytes_done{0};
    std::uint64_t bytes_total{kFalconModelBytes};
    std::string error;
};

struct FalconCompletionResult {
    bool ok{false};
    std::string message;
    std::string reply;
};

std::filesystem::path falcon_model_path(const Paths& paths);
bool falcon_model_installed(const Paths& paths);
std::uint64_t falcon_available_memory_mb();
FalconDownloadStatus falcon_download_status(const Paths& paths);
bool falcon_start_download(const Paths& paths, std::string& error);
bool falcon_remove_model(const Paths& paths, std::string& error);

using FalconTextCallback = std::function<void(std::string_view)>;

FalconCompletionResult send_falcon_chat_request(const std::vector<ChatTurn>& history,
                                                const Paths& paths,
                                                const FalconTextCallback& on_partial = {},
                                                const FalconTextCallback& on_status = {},
                                                const std::function<bool()>& cancelled = {});
void falcon_stop_server();

} // namespace app
