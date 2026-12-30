/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#include "screensaver.h"

#include "asset_manager.h"
#include "base_viewmodel.h"
#include "camera_preview_session.h"
#include "image_filters.h"
#include "image_preview.h"
#include "logger.h"
#include "paths.h"
#include "settings.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>
#include <string>
#include <system_error>
#include <utility>

namespace app {
namespace {

constexpr std::uint32_t kTimerPeriodMs = 250u;
constexpr std::uint32_t kDefaultTimeoutSeconds = 60u;
constexpr std::uint32_t kMinTimeoutSeconds = 10u;
constexpr std::uint32_t kMaxTimeoutSeconds = 180u;
constexpr std::uint32_t kSlideIntervalMs = 30000u;
constexpr std::uint32_t kMixedPhaseMs = 15000u;
constexpr std::uint32_t kCameraRefreshMs = 100u;
constexpr int kSlideCanvasWidth = 320;
constexpr int kSlideCanvasHeight = 170;
constexpr std::size_t kSlideCanvasBufferSize =
    static_cast<std::size_t>(kSlideCanvasWidth) * static_cast<std::size_t>(kSlideCanvasHeight) * 4U;

std::uint32_t configured_timeout_ms(const Settings& settings) {
    std::uint32_t seconds = settings.screensaver_idle_seconds;
    if (seconds < kMinTimeoutSeconds || seconds > kMaxTimeoutSeconds) {
        seconds = kDefaultTimeoutSeconds;
    }
    return seconds * 1000u;
}

std::string lowercase_extension(const std::filesystem::path& path) {
    std::string extension = path.extension().string();
    std::transform(extension.begin(), extension.end(), extension.begin(), [](unsigned char ch) {
        return static_cast<char>(std::tolower(ch));
    });
    return extension;
}

bool is_supported_image(const std::filesystem::path& path) {
    const auto extension = lowercase_extension(path);
    return extension == ".jpg" || extension == ".jpeg" || extension == ".png";
}

} // namespace

Screensaver::Screensaver(viewmodel::BaseViewModel& view_model,
                         AssetManager& assets,
                         const Settings& settings,
                         const Paths& paths)
    : view_model_(view_model),
      assets_(assets),
      settings_(settings),
      paths_(paths) {
    last_activity_ms_ = lv_tick_get();
    timer_ = lv_timer_create(timer_cb, kTimerPeriodMs, this);
    animation_timer_ = lv_timer_create(animation_timer_cb, 33, this);
    if (animation_timer_) {
        lv_timer_pause(animation_timer_);
    }
    camera_timer_ = lv_timer_create(camera_timer_cb, kCameraRefreshMs, this);
    if (camera_timer_) {
        lv_timer_pause(camera_timer_);
    }
}

Screensaver::~Screensaver() {
    audio_reactor_.stop();
    stop_camera_session();
    if (timer_) {
        lv_timer_delete(timer_);
        timer_ = nullptr;
    }
    if (camera_timer_) {
        lv_timer_delete(camera_timer_);
        camera_timer_ = nullptr;
    }
    if (animation_timer_) {
        lv_timer_delete(animation_timer_);
        animation_timer_ = nullptr;
    }
    if (overlay_ && lv_obj_is_valid(overlay_)) {
        lv_obj_delete(overlay_);
        overlay_ = nullptr;
    }
}

void Screensaver::notify_activity() {
    last_activity_ms_ = lv_tick_get();
}

bool Screensaver::active() const {
    return active_;
}

bool Screensaver::enabled() const {
    const std::string mode = effective_mode();
    return !mode.empty() && mode != "off";
}

bool Screensaver::start() {
    if (active_) {
        return true;
    }
    if (!enabled()) {
        return false;
    }
    activate();
    return active_;
}

void Screensaver::wake() {
    if (!active_) {
        last_activity_ms_ = lv_tick_get();
        return;
    }
    active_ = false;
    active_mode_.clear();
    mixed_showing_camera_ = false;
    mixed_has_shown_slide_ = false;
    audio_reactor_.stop();
    stop_camera_session();
    if (animation_timer_) {
        lv_timer_pause(animation_timer_);
    }
    if (camera_timer_) {
        lv_timer_pause(camera_timer_);
    }
    animation_ = ScreensaverAnimation::None;
    if (overlay_ && lv_obj_is_valid(overlay_)) {
        lv_obj_add_flag(overlay_, LV_OBJ_FLAG_HIDDEN);
    }
    last_activity_ms_ = lv_tick_get();
    next_slide_ms_ = 0;
    LOG_INFO("screensaver woken");
}

void Screensaver::build_overlay() {
    if (overlay_ && lv_obj_is_valid(overlay_)) {
        return;
    }

    overlay_ = lv_obj_create(lv_layer_top());
    lv_obj_remove_style_all(overlay_);
    lv_obj_set_size(overlay_, LV_PCT(100), LV_PCT(100));
    lv_obj_clear_flag(overlay_, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(overlay_, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(overlay_, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(overlay_, LV_OPA_COVER, 0);
    lv_obj_add_event_cb(overlay_, overlay_clicked_cb, LV_EVENT_CLICKED, this);

    canvas_buffer_.assign(kSlideCanvasBufferSize, 0);
    image_canvas_ = lv_canvas_create(overlay_);
    lv_obj_set_size(image_canvas_, kSlideCanvasWidth, kSlideCanvasHeight);
    lv_obj_align(image_canvas_, LV_ALIGN_TOP_LEFT, 0, 0);
    lv_canvas_set_buffer(image_canvas_,
                         canvas_buffer_.data(),
                         kSlideCanvasWidth,
                         kSlideCanvasHeight,
                         LV_COLOR_FORMAT_ARGB8888);
    lv_canvas_fill_bg(image_canvas_, lv_color_black(), LV_OPA_COVER);
    lv_obj_add_flag(image_canvas_, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(image_canvas_, overlay_clicked_cb, LV_EVENT_CLICKED, this);
    lv_obj_add_flag(image_canvas_, LV_OBJ_FLAG_HIDDEN);

    animation_buffer_.assign(
        static_cast<std::size_t>(kScreensaverAnimationWidth) *
            static_cast<std::size_t>(kScreensaverAnimationHeight),
        0);
    animation_canvas_ = lv_canvas_create(overlay_);
    lv_obj_remove_style_all(animation_canvas_);
    lv_obj_set_size(animation_canvas_, kScreensaverAnimationWidth, kScreensaverAnimationHeight);
    lv_obj_align(animation_canvas_, LV_ALIGN_TOP_LEFT, 0, 0);
    lv_obj_clear_flag(animation_canvas_, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(animation_canvas_, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(animation_canvas_, overlay_clicked_cb, LV_EVENT_CLICKED, this);
    lv_canvas_set_buffer(animation_canvas_,
                         animation_buffer_.data(),
                         kScreensaverAnimationWidth,
                         kScreensaverAnimationHeight,
                         LV_COLOR_FORMAT_RGB565);
    lv_obj_add_flag(animation_canvas_, LV_OBJ_FLAG_HIDDEN);

    title_label_ = lv_label_create(overlay_);
    lv_label_set_text(title_label_, "Screensaver");
    auto* title_font = assets_.load_standard_font(16, StandardFontWeight::Bold);
    lv_obj_set_style_text_font(title_label_, title_font ? title_font : &lv_font_montserrat_18, 0);
    lv_obj_set_style_text_color(title_label_, lv_color_white(), 0);
    lv_obj_align(title_label_, LV_ALIGN_CENTER, 0, -10);

    hint_label_ = lv_label_create(overlay_);
    lv_label_set_text(hint_label_, "Press any key to wake");
    auto* hint_font = assets_.load_standard_font(10, StandardFontWeight::Regular);
    lv_obj_set_style_text_font(hint_label_, hint_font ? hint_font : &lv_font_montserrat_10, 0);
    lv_obj_set_style_text_color(hint_label_, lv_color_hex(0xB0B0B0), 0);
    lv_obj_align(hint_label_, LV_ALIGN_CENTER, 0, 18);

    lv_obj_add_flag(overlay_, LV_OBJ_FLAG_HIDDEN);
}

void Screensaver::collect_slides() {
    slide_paths_.clear();

    std::error_code directory_error;
    const auto directory = paths_.generated_dir();
    if (!std::filesystem::exists(directory, directory_error) || directory_error) {
        return;
    }

    struct SlideCandidate {
        std::filesystem::path path;
        std::filesystem::file_time_type modified_at{};
    };
    std::vector<SlideCandidate> candidates;

    for (const auto& entry : std::filesystem::directory_iterator(directory, directory_error)) {
        if (directory_error) {
            break;
        }
        std::error_code entry_error;
        if (!entry.is_regular_file(entry_error) || entry_error) {
            continue;
        }
        if (!is_supported_image(entry.path())) {
            continue;
        }
        SlideCandidate candidate;
        candidate.path = entry.path();
        candidate.modified_at = entry.last_write_time(entry_error);
        if (entry_error) {
            candidate.modified_at = {};
        }
        candidates.push_back(std::move(candidate));
    }

    std::sort(candidates.begin(), candidates.end(), [](const auto& a, const auto& b) {
        if (a.modified_at != b.modified_at) {
            return a.modified_at > b.modified_at;
        }
        return a.path.filename().string() < b.path.filename().string();
    });

    slide_paths_.reserve(candidates.size());
    for (auto& candidate : candidates) {
        slide_paths_.push_back(std::move(candidate.path));
    }
}

bool Screensaver::show_slide_at(std::size_t start_index) {
    if (slide_paths_.empty() || !image_canvas_) {
        next_slide_ms_ = lv_tick_get();
        return false;
    }

    for (std::size_t attempt = 0; attempt < slide_paths_.size(); ++attempt) {
        const std::size_t index = (start_index + attempt) % slide_paths_.size();
        std::vector<uint8_t> rendered;
        std::string error;
        if (!render_letterboxed_preview(slide_paths_[index],
                                        kSlideCanvasWidth,
                                        kSlideCanvasHeight,
                                        rendered,
                                        error)) {
            LOG_WARN("screensaver failed to render {}: {}",
                     slide_paths_[index].string(),
                     error);
            continue;
        }

        if (canvas_buffer_.size() != rendered.size()) {
            canvas_buffer_.assign(rendered.size(), 0);
            lv_canvas_set_buffer(image_canvas_,
                                 canvas_buffer_.data(),
                                 kSlideCanvasWidth,
                                 kSlideCanvasHeight,
                                 LV_COLOR_FORMAT_ARGB8888);
        }
        std::copy(rendered.begin(), rendered.end(), canvas_buffer_.begin());
        slide_index_ = index;
        next_slide_ms_ = lv_tick_get();

        if (animation_canvas_) {
            lv_obj_add_flag(animation_canvas_, LV_OBJ_FLAG_HIDDEN);
        }
        if (title_label_) {
            lv_obj_add_flag(title_label_, LV_OBJ_FLAG_HIDDEN);
        }
        if (hint_label_) {
            lv_obj_add_flag(hint_label_, LV_OBJ_FLAG_HIDDEN);
        }
        lv_obj_remove_flag(image_canvas_, LV_OBJ_FLAG_HIDDEN);
        lv_obj_invalidate(image_canvas_);
        lv_obj_move_foreground(image_canvas_);
        LOG_INFO("screensaver showing AI image {}/{}: {}",
                 index + 1,
                 slide_paths_.size(),
                 slide_paths_[index].filename().string());
        return true;
    }

    next_slide_ms_ = lv_tick_get();
    return false;
}

bool Screensaver::start_camera_session() {
    if (!camera_session_) {
        camera_session_ = std::make_unique<platform::camera::PreviewSession>();
    }
    std::string error;
    if (!camera_session_->running() && !camera_session_->start(error)) {
        LOG_WARN("screensaver camera start failed: {}", error);
        return false;
    }
    return true;
}

void Screensaver::stop_camera_session() {
    if (camera_session_) {
        camera_session_->stop();
    }
    if (camera_timer_) {
        lv_timer_pause(camera_timer_);
    }
}

void Screensaver::show_camera_canvas() {
    if (!animation_canvas_) {
        return;
    }
    if (image_canvas_) {
        lv_obj_add_flag(image_canvas_, LV_OBJ_FLAG_HIDDEN);
    }
    if (title_label_) {
        lv_obj_add_flag(title_label_, LV_OBJ_FLAG_HIDDEN);
    }
    if (hint_label_) {
        lv_obj_add_flag(hint_label_, LV_OBJ_FLAG_HIDDEN);
    }
    lv_obj_remove_flag(animation_canvas_, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(animation_canvas_);
}

bool Screensaver::render_camera_frame() {
    if (!camera_session_ || !camera_session_->running() || !animation_canvas_) {
        return false;
    }
    camera_frame_buffer_.clear();
    int width = 0;
    int height = 0;
    if (!camera_session_->copy_frame_rgb565(camera_frame_buffer_, width, height) ||
        width <= 0 || height <= 0 ||
        camera_frame_buffer_.size() < static_cast<std::size_t>(width) * static_cast<std::size_t>(height)) {
        return false;
    }
    const auto filter = image_filter_from_id(settings_.camera_filter);
    if (filter != ImageFilter::Original) {
        apply_image_filter_rgb565(camera_frame_buffer_, width, height, filter, ++camera_filter_seed_);
    }
    constexpr std::size_t kCanvasPixels =
        static_cast<std::size_t>(kScreensaverAnimationWidth) * static_cast<std::size_t>(kScreensaverAnimationHeight);
    if (animation_buffer_.size() != kCanvasPixels) {
        animation_buffer_.assign(kCanvasPixels, 0);
        lv_canvas_set_buffer(animation_canvas_,
                             animation_buffer_.data(),
                             kScreensaverAnimationWidth,
                             kScreensaverAnimationHeight,
                             LV_COLOR_FORMAT_RGB565);
    }
    if (width == kScreensaverAnimationWidth && height == kScreensaverAnimationHeight) {
        std::copy(camera_frame_buffer_.begin(),
                  camera_frame_buffer_.begin() + static_cast<std::ptrdiff_t>(kCanvasPixels),
                  animation_buffer_.begin());
    }
    else {
        std::fill(animation_buffer_.begin(), animation_buffer_.end(), 0);
        const double scale = std::min(static_cast<double>(kScreensaverAnimationWidth) / width,
                                     static_cast<double>(kScreensaverAnimationHeight) / height);
        const int dst_width = std::max(1, static_cast<int>(std::lround(static_cast<double>(width) * scale)));
        const int dst_height = std::max(1, static_cast<int>(std::lround(static_cast<double>(height) * scale)));
        const int dst_x = (kScreensaverAnimationWidth - dst_width) / 2;
        const int dst_y = (kScreensaverAnimationHeight - dst_height) / 2;
        for (int y = 0; y < dst_height; ++y) {
            const int source_y = std::min(height - 1, (y * height) / dst_height);
            for (int x = 0; x < dst_width; ++x) {
                const int source_x = std::min(width - 1, (x * width) / dst_width);
                animation_buffer_[static_cast<std::size_t>(dst_y + y) * kScreensaverAnimationWidth +
                                  static_cast<std::size_t>(dst_x + x)] =
                    camera_frame_buffer_[static_cast<std::size_t>(source_y) * static_cast<std::size_t>(width) +
                                         static_cast<std::size_t>(source_x)];
            }
        }
    }
    lv_obj_invalidate(animation_canvas_);
    return true;
}

void Screensaver::show_placeholder(const std::string& mode, bool no_images) {
    if (image_canvas_) {
        lv_obj_add_flag(image_canvas_, LV_OBJ_FLAG_HIDDEN);
    }
    if (animation_canvas_) {
        lv_obj_add_flag(animation_canvas_, LV_OBJ_FLAG_HIDDEN);
    }
    if (title_label_) {
        if (no_images && mode == "ai") {
            lv_label_set_text(title_label_, "No AI images yet");
        }
        else if (mode == "ai") {
            lv_label_set_text(title_label_, "AI Screensaver");
        }
        else if (mode == "camera") {
            lv_label_set_text(title_label_, "Camera Screensaver");
        }
        else if (mode == "mixed") {
            lv_label_set_text(title_label_, "Mixed Screensaver");
        }
        else {
            lv_label_set_text(title_label_, "Screensaver");
        }
        lv_obj_remove_flag(title_label_, LV_OBJ_FLAG_HIDDEN);
    }
    if (hint_label_) {
        lv_label_set_text(hint_label_, "Press any key to wake");
        lv_obj_remove_flag(hint_label_, LV_OBJ_FLAG_HIDDEN);
    }
    lv_obj_move_foreground(title_label_);
    lv_obj_move_foreground(hint_label_);
}

void Screensaver::advance_slide() {
    if (slide_paths_.size() <= 1) {
        next_slide_ms_ = lv_tick_get();
        return;
    }
    const std::size_t next_index = (slide_index_ + 1) % slide_paths_.size();
    if (!show_slide_at(next_index)) {
        show_placeholder("ai", true);
    }
}

std::string Screensaver::effective_mode() const {
    if (view_model_.current_page() == model::AppPage::AutoBot) {
        return "off";
    }
    if (view_model_.is_read_mode()) {
        return "off";
    }
    const std::string configured = lowercase(settings_.screensaver_mode);
    if (configured.empty() || configured == "off") {
        return "off";
    }
    return configured;
}

std::uint32_t Screensaver::effective_timeout_ms() const {
    return configured_timeout_ms(settings_);
}

void Screensaver::activate() {
    if (active_ || view_model_.camera_capture_active()) {
        return;
    }

    const std::string mode = effective_mode();
    if (mode.empty() || mode == "off") {
        return;
    }
    build_overlay();
    next_slide_ms_ = lv_tick_get();
    if (animation_timer_) {
        lv_timer_pause(animation_timer_);
    }
    animation_ = ScreensaverAnimation::None;

    if (is_procedural_screensaver_mode(mode)) {
        slide_paths_.clear();
        animation_ = screensaver_animation_from_mode(mode);
        animation_start_ms_ = lv_tick_get();
        if (animation_ == ScreensaverAnimation::Tetriminos) {
            tetriminos_.reset();
        }
        else if (animation_ == ScreensaverAnimation::Fractal) {
            fractal_.reset();
        }
        else if (animation_ == ScreensaverAnimation::Scope ||
                 animation_ == ScreensaverAnimation::MatrixGreen ||
                 animation_ == ScreensaverAnimation::JitterBot ||
                 animation_ == ScreensaverAnimation::StoryBot) {
            if (!audio_reactor_.start() && !audio_reactor_warned_) {
                audio_reactor_warned_ = true;
                LOG_WARN("audio reactor unavailable; audio-reactive screensaver will use fallback animation");
            }
        }
        if (image_canvas_) {
            lv_obj_add_flag(image_canvas_, LV_OBJ_FLAG_HIDDEN);
        }
        if (title_label_) {
            lv_obj_add_flag(title_label_, LV_OBJ_FLAG_HIDDEN);
        }
        if (hint_label_) {
            lv_obj_add_flag(hint_label_, LV_OBJ_FLAG_HIDDEN);
        }
        if (animation_canvas_) {
            if (animation_ == ScreensaverAnimation::Tetriminos) {
                tetriminos_.render(animation_buffer_, 0.0f);
            }
            else if (animation_ == ScreensaverAnimation::Fractal) {
                (void) fractal_.render(animation_buffer_, 0.0f);
            }
            else if (animation_ == ScreensaverAnimation::Scope ||
                     animation_ == ScreensaverAnimation::MatrixGreen ||
                     animation_ == ScreensaverAnimation::JitterBot ||
                     animation_ == ScreensaverAnimation::StoryBot) {
                const AudioSpectrum audio = audio_reactor_.snapshot();
                render_screensaver_animation(animation_,
                                             animation_buffer_,
                                             0.0f,
                                             &audio);
            }
            else {
                render_screensaver_animation(animation_, animation_buffer_, 0.0f);
            }
            lv_obj_invalidate(animation_canvas_);
            lv_obj_remove_flag(animation_canvas_, LV_OBJ_FLAG_HIDDEN);
            lv_obj_move_foreground(animation_canvas_);
        }
    }
    else if (mode == "ai") {
        collect_slides();
        slide_index_ = 0;
        if (show_slide_at(0)) {
            // Image layer is visible and labels are hidden.
        }
        else {
            show_placeholder(mode, true);
        }
    }
    else if (mode == "camera") {
        active_mode_ = "camera";
        mixed_showing_camera_ = false;
        if (start_camera_session()) {
            show_camera_canvas();
            (void) render_camera_frame();
            if (camera_timer_) {
                lv_timer_resume(camera_timer_);
            }
        }
        else {
            show_placeholder("camera", false);
            if (title_label_) {
                lv_label_set_text(title_label_, "Camera unavailable");
            }
        }
    }
    else if (mode == "mixed") {
        active_mode_ = "mixed";
        collect_slides();
        slide_index_ = 0;
        mixed_has_shown_slide_ = false;
        if (start_camera_session()) {
            mixed_showing_camera_ = true;
            mixed_phase_ms_ = lv_tick_get();
            show_camera_canvas();
            (void) render_camera_frame();
            if (camera_timer_) {
                lv_timer_resume(camera_timer_);
            }
        }
        else {
            active_mode_ = "ai";
            if (!slide_paths_.empty() && show_slide_at(0)) {
                // AI slides are now the fallback.
            }
            else {
                show_placeholder("mixed", false);
            }
        }
    }
    else {
        show_placeholder(mode, false);
    }

    if (overlay_ && lv_obj_is_valid(overlay_)) {
        lv_obj_move_foreground(overlay_);
        lv_obj_remove_flag(overlay_, LV_OBJ_FLAG_HIDDEN);
    }
    active_ = true;
    if (animation_ != ScreensaverAnimation::None && animation_timer_) {
        lv_timer_resume(animation_timer_);
    }
    LOG_INFO("screensaver activated mode={} slides={}", mode, slide_paths_.size());
}

void Screensaver::timer_cb(lv_timer_t* timer) {
    auto* screensaver = static_cast<Screensaver*>(lv_timer_get_user_data(timer));
    if (!screensaver) {
        return;
    }

    if (screensaver->view_model_.camera_capture_active()) {
        if (screensaver->active_) {
            screensaver->wake();
        }
        screensaver->last_activity_ms_ = lv_tick_get();
        return;
    }

    if (screensaver->active_) {
        if (screensaver->active_mode_ == "mixed") {
            if (lv_tick_elaps(screensaver->mixed_phase_ms_) >= kMixedPhaseMs) {
                screensaver->mixed_phase_ms_ = lv_tick_get();
                if (screensaver->mixed_showing_camera_) {
                    if (!screensaver->slide_paths_.empty()) {
                        const std::size_t next_index =
                            screensaver->mixed_has_shown_slide_
                                ? (screensaver->slide_index_ + 1) % screensaver->slide_paths_.size()
                                : 0;
                        if (screensaver->show_slide_at(next_index)) {
                            screensaver->mixed_showing_camera_ = false;
                            screensaver->mixed_has_shown_slide_ = true;
                        }
                    }
                }
                else if (screensaver->camera_session_ && screensaver->camera_session_->running()) {
                    screensaver->mixed_showing_camera_ = true;
                    screensaver->show_camera_canvas();
                    (void) screensaver->render_camera_frame();
                    if (screensaver->camera_timer_) {
                        lv_timer_resume(screensaver->camera_timer_);
                    }
                }
                else if (!screensaver->slide_paths_.empty()) {
                    screensaver->advance_slide();
                }
            }
            return;
        }
        if (screensaver->active_mode_ == "camera") {
            return;
        }
        if (!screensaver->slide_paths_.empty() &&
            lv_tick_elaps(screensaver->next_slide_ms_) >= kSlideIntervalMs) {
            screensaver->advance_slide();
        }
        return;
    }

    const std::string mode = screensaver->effective_mode();
    if (mode.empty() || mode == "off") {
        screensaver->last_activity_ms_ = lv_tick_get();
        return;
    }

    if (lv_tick_elaps(screensaver->last_activity_ms_) >= screensaver->effective_timeout_ms()) {
        screensaver->activate();
    }
}

void Screensaver::animation_timer_cb(lv_timer_t* timer) {
    auto* screensaver = static_cast<Screensaver*>(lv_timer_get_user_data(timer));
    if (!screensaver || !screensaver->active_ ||
        screensaver->animation_ == ScreensaverAnimation::None) {
        if (timer) {
            lv_timer_pause(timer);
        }
        return;
    }

    const float seconds =
        static_cast<float>(lv_tick_elaps(screensaver->animation_start_ms_)) / 1000.0f;
    bool changed = true;
    if (screensaver->animation_ == ScreensaverAnimation::Tetriminos) {
        screensaver->tetriminos_.render(screensaver->animation_buffer_, seconds);
    }
    else if (screensaver->animation_ == ScreensaverAnimation::Fractal) {
        changed = screensaver->fractal_.render(screensaver->animation_buffer_, seconds);
    }
    else if (screensaver->animation_ == ScreensaverAnimation::Scope ||
             screensaver->animation_ == ScreensaverAnimation::MatrixGreen ||
             screensaver->animation_ == ScreensaverAnimation::JitterBot ||
             screensaver->animation_ == ScreensaverAnimation::StoryBot) {
        const AudioSpectrum audio = screensaver->audio_reactor_.snapshot();
        render_screensaver_animation(screensaver->animation_,
                                     screensaver->animation_buffer_,
                                     seconds,
                                     &audio);
    }
    else {
        render_screensaver_animation(screensaver->animation_, screensaver->animation_buffer_, seconds);
    }
    if (changed && screensaver->animation_canvas_) {
        lv_obj_invalidate(screensaver->animation_canvas_);
    }
}

void Screensaver::camera_timer_cb(lv_timer_t* timer) {
    auto* screensaver = static_cast<Screensaver*>(lv_timer_get_user_data(timer));
    if (!screensaver) {
        return;
    }
    if (!screensaver->active_ ||
        (screensaver->active_mode_ != "camera" &&
         !(screensaver->active_mode_ == "mixed" && screensaver->mixed_showing_camera_))) {
        if (timer) {
            lv_timer_pause(timer);
        }
        return;
    }
    (void) screensaver->render_camera_frame();
}

void Screensaver::overlay_clicked_cb(lv_event_t* event) {
    auto* screensaver = static_cast<Screensaver*>(lv_event_get_user_data(event));
    if (screensaver && screensaver->active_) {
        screensaver->wake();
    }
}

std::string Screensaver::lowercase(std::string value) {
    std::transform(value.begin(), value.end(), value.begin(), [](unsigned char character) {
        return static_cast<char>(std::tolower(character));
    });
    return value;
}

} // namespace app
