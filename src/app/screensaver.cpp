/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#include "screensaver.h"

#include "asset_manager.h"
#include "logger.h"
#include "paths.h"
#include "settings.h"

#include <algorithm>
#include <cctype>
#include <string>

namespace app {
namespace {

constexpr std::uint32_t kTimerPeriodMs = 250u;
constexpr std::uint32_t kDefaultTimeoutSeconds = 60u;
constexpr std::uint32_t kMinTimeoutSeconds = 30u;
constexpr std::uint32_t kMaxTimeoutSeconds = 180u;

std::uint32_t configured_timeout_ms(const Settings& settings) {
    std::uint32_t seconds = settings.screensaver_idle_seconds;
    if (seconds < kMinTimeoutSeconds || seconds > kMaxTimeoutSeconds) {
        seconds = kDefaultTimeoutSeconds;
    }
    return seconds * 1000u;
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
}

Screensaver::~Screensaver() {
    if (timer_) {
        lv_timer_delete(timer_);
        timer_ = nullptr;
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

void Screensaver::wake() {
    if (!active_) {
        last_activity_ms_ = lv_tick_get();
        return;
    }
    active_ = false;
    if (overlay_ && lv_obj_is_valid(overlay_)) {
        lv_obj_add_flag(overlay_, LV_OBJ_FLAG_HIDDEN);
    }
    last_activity_ms_ = lv_tick_get();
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

void Screensaver::update_overlay_text(const std::string& mode) {
    if (!title_label_ || !hint_label_) {
        return;
    }
    if (mode == "ai") {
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
    lv_label_set_text(hint_label_, "Press any key to wake");
}

void Screensaver::activate() {
    if (active_) {
        return;
    }

    const std::string mode = lowercase(settings_.screensaver_mode);
    if (mode.empty() || mode == "off") {
        return;
    }

    build_overlay();
    update_overlay_text(mode);
    if (overlay_ && lv_obj_is_valid(overlay_)) {
        lv_obj_move_foreground(overlay_);
        lv_obj_remove_flag(overlay_, LV_OBJ_FLAG_HIDDEN);
    }
    active_ = true;
    LOG_INFO("screensaver activated mode={}", mode);
}

void Screensaver::timer_cb(lv_timer_t* timer) {
    auto* screensaver = static_cast<Screensaver*>(lv_timer_get_user_data(timer));
    if (!screensaver || screensaver->active_) {
        return;
    }

    const std::string mode = lowercase(screensaver->settings_.screensaver_mode);
    if (mode.empty() || mode == "off") {
        screensaver->last_activity_ms_ = lv_tick_get();
        return;
    }

    if (lv_tick_elaps(screensaver->last_activity_ms_) >= configured_timeout_ms(screensaver->settings_)) {
        screensaver->activate();
    }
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
