/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 *
 * Audio output monitor and analysis adapted from OTRZero's AudioReactor.
 */

#pragma once

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <mutex>
#include <thread>

namespace app {

constexpr std::size_t kAudioBandCount = 16;
constexpr std::size_t kAudioWaveformPoints = 128;

struct AudioSpectrum {
    bool active = false;
    float level = 0.0f;
    float peak = 0.0f;
    float left = 0.0f;
    float right = 0.0f;
    float brightness = 0.0f;
    float flux = 0.0f;
    float pitch = 0.0f;
    std::array<float, kAudioBandCount> bands{};
    std::array<float, kAudioWaveformPoints> waveform{};
};

// Captures the default PipeWire/PulseAudio output monitor with `parec` and
// exposes smoothed level / band / waveform data plus tone hints (brightness,
// onset flux, and normalized pitch) for reactive screensavers.
class AudioReactor {
public:
    AudioReactor();
    ~AudioReactor();

    AudioReactor(const AudioReactor&) = delete;
    AudioReactor& operator=(const AudioReactor&) = delete;

    bool start();
    void stop();
    bool running() const noexcept;

    AudioSpectrum snapshot() const;

private:
    mutable std::mutex snapshot_mutex_;
    AudioSpectrum snapshot_{};

    std::atomic<bool> stop_requested_{false};
    std::atomic<bool> running_{false};
    std::thread worker_;
    int child_pid_ = -1;
    int pipe_fd_ = -1;

    bool spawn_parec();
    void worker_loop();
    void decay_tick();
};

} // namespace app
