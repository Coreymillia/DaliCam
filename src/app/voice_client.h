/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <filesystem>
#include <string>
#include <string_view>

namespace app {

struct VoiceTranscriptionResult {
    bool ok{false};
    std::string message;
    std::string text;
};

struct VoiceSynthesisResult {
    bool ok{false};
    std::string message;
    std::filesystem::path audio_path;
};

bool start_voice_recording(const std::filesystem::path& output_path, std::string& error);
bool stop_voice_recording(std::string& error);
bool voice_is_recording();

bool play_voice_audio(const std::filesystem::path& audio_path, std::string& error);
void stop_voice_playback();
bool adjust_system_volume(int direction);

VoiceTranscriptionResult transcribe_voice_audio(std::string_view api_key,
                                                const std::filesystem::path& audio_path,
                                                const std::filesystem::path& temp_dir);

VoiceSynthesisResult synthesize_voice_speech(std::string_view api_key,
                                             std::string_view text,
                                             std::string_view voice_name,
                                             const std::filesystem::path& output_path,
                                             const std::filesystem::path& temp_dir);

} // namespace app
