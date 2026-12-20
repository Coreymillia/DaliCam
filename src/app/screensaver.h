/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include "lvgl.h"
#include "audio_reactor.h"
#include "fractal_screensaver.h"
#include "screensaver_animations.h"
#include "tetriminos_screensaver.h"

#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

namespace viewmodel {
class BaseViewModel;
}

namespace platform::camera {
class PreviewSession;
}

namespace app {

class AssetManager;
class Paths;
class Settings;

class Screensaver {
public:
    Screensaver(viewmodel::BaseViewModel& view_model,
                AssetManager& assets,
                const Settings& settings,
                const Paths& paths);
    ~Screensaver();

    Screensaver(const Screensaver&) = delete;
    Screensaver& operator=(const Screensaver&) = delete;

    void notify_activity();
    bool active() const;
    void wake();

private:
    void build_overlay();
    void activate();
    bool chatbot_screen_active() const;
    std::string effective_mode() const;
    std::uint32_t effective_timeout_ms() const;
    void collect_slides();
    bool show_slide_at(std::size_t start_index);
    void show_placeholder(const std::string& mode, bool no_images);
    void advance_slide();
    bool start_camera_session();
    void stop_camera_session();
    void show_camera_canvas();
    bool render_camera_frame();
    static void timer_cb(lv_timer_t* timer);
    static void animation_timer_cb(lv_timer_t* timer);
    static void camera_timer_cb(lv_timer_t* timer);
    static void overlay_clicked_cb(lv_event_t* event);
    static std::string lowercase(std::string value);

    viewmodel::BaseViewModel& view_model_;
    AssetManager& assets_;
    const Settings& settings_;
    const Paths& paths_;
    lv_obj_t* overlay_{nullptr};
    lv_obj_t* image_canvas_{nullptr};
    lv_obj_t* animation_canvas_{nullptr};
    lv_obj_t* title_label_{nullptr};
    lv_obj_t* hint_label_{nullptr};
    std::vector<uint8_t> canvas_buffer_;
    std::vector<std::uint16_t> animation_buffer_;
    std::vector<std::filesystem::path> slide_paths_;
    std::size_t slide_index_{0};
    std::uint32_t next_slide_ms_{0};
    std::unique_ptr<platform::camera::PreviewSession> camera_session_;
    std::vector<std::uint16_t> camera_frame_buffer_;
    lv_timer_t* timer_{nullptr};
    lv_timer_t* animation_timer_{nullptr};
    lv_timer_t* camera_timer_{nullptr};
    std::string active_mode_;
    std::uint32_t animation_start_ms_{0};
    std::uint32_t mixed_phase_ms_{0};
    std::uint32_t camera_filter_seed_{0};
    ScreensaverAnimation animation_{ScreensaverAnimation::None};
    TetriminosScreensaver tetriminos_;
    FractalScreensaver fractal_;
    AudioReactor audio_reactor_;
    bool audio_reactor_warned_{false};
    bool active_chat_scope_{false};
    std::uint32_t last_activity_ms_{0};
    bool active_{false};
    bool mixed_showing_camera_{false};
    bool mixed_has_shown_slide_{false};
};

} // namespace app
