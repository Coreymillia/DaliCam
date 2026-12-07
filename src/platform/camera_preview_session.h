/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace platform::camera {

class PreviewSession {
public:
    PreviewSession();
    ~PreviewSession();

    PreviewSession(const PreviewSession&) = delete;
    PreviewSession& operator=(const PreviewSession&) = delete;

    bool start(std::string& error);
    void stop();

    bool running() const;
    bool copy_frame_rgb565(std::vector<uint16_t>& frame, int& width, int& height) const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace platform::camera
