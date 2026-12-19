/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#include "volume_osd.h"

#include "asset_manager.h"

#include <algorithm>
#include <cstdio>

namespace view::widgets {
namespace {

constexpr int32_t kBarWidth = 126;

} // namespace

VolumeOsd::VolumeOsd(lv_obj_t* parent, app::AssetManager& assets)
    : BaseWidgets(parent), assets_(assets) {}

VolumeOsd::~VolumeOsd() {
    if (hide_timer_) {
        lv_timer_delete(hide_timer_);
        hide_timer_ = nullptr;
    }
}

void VolumeOsd::build() {
    if (core_obj_ || !parent_) {
        return;
    }

    core_obj_ = lv_obj_create(parent_);
    lv_obj_remove_style_all(core_obj_);
    lv_obj_set_size(core_obj_, 150, 42);
    lv_obj_align(core_obj_, LV_ALIGN_BOTTOM_MID, 0, -14);
    lv_obj_set_style_radius(core_obj_, 10, 0);
    lv_obj_set_style_bg_color(core_obj_, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(core_obj_, LV_OPA_80, 0);
    lv_obj_set_style_border_width(core_obj_, 1, 0);
    lv_obj_set_style_border_color(core_obj_, lv_color_white(), 0);
    lv_obj_set_style_border_opa(core_obj_, LV_OPA_30, 0);
    lv_obj_set_style_shadow_width(core_obj_, 8, 0);
    lv_obj_set_style_shadow_opa(core_obj_, LV_OPA_20, 0);
    lv_obj_set_style_shadow_color(core_obj_, lv_color_black(), 0);
    lv_obj_clear_flag(core_obj_, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_clear_flag(core_obj_, LV_OBJ_FLAG_CLICKABLE);

    label_ = lv_label_create(core_obj_);
    lv_label_set_text(label_, "Volume 0%");
    lv_obj_set_width(label_, LV_PCT(100));
    lv_obj_set_style_text_align(label_, LV_TEXT_ALIGN_CENTER, 0);
    auto* label_font = assets_.load_standard_font(11, app::StandardFontWeight::Bold);
    lv_obj_set_style_text_font(label_, label_font ? label_font : &lv_font_montserrat_12, 0);
    lv_obj_set_style_text_color(label_, lv_color_white(), 0);
    lv_obj_align(label_, LV_ALIGN_TOP_MID, 0, 5);

    track_ = lv_obj_create(core_obj_);
    lv_obj_remove_style_all(track_);
    lv_obj_set_size(track_, kBarWidth, 8);
    lv_obj_align(track_, LV_ALIGN_BOTTOM_MID, 0, -7);
    lv_obj_set_style_radius(track_, 4, 0);
    lv_obj_set_style_bg_color(track_, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(track_, LV_OPA_20, 0);
    lv_obj_clear_flag(track_, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_clear_flag(track_, LV_OBJ_FLAG_CLICKABLE);

    fill_ = lv_obj_create(track_);
    lv_obj_remove_style_all(fill_);
    lv_obj_set_size(fill_, 0, 8);
    lv_obj_align(fill_, LV_ALIGN_LEFT_MID, 0, 0);
    lv_obj_set_style_radius(fill_, 4, 0);
    lv_obj_set_style_bg_color(fill_, lv_color_hex(0x4DA3FF), 0);
    lv_obj_set_style_bg_opa(fill_, LV_OPA_COVER, 0);
    lv_obj_clear_flag(fill_, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_clear_flag(fill_, LV_OBJ_FLAG_CLICKABLE);

    hide_timer_ = lv_timer_create(hide_timer_cb, 1, this);
    if (hide_timer_) {
        lv_timer_set_auto_delete(hide_timer_, false);
        lv_timer_pause(hide_timer_);
    }
    lv_obj_add_flag(core_obj_, LV_OBJ_FLAG_HIDDEN);
}

void VolumeOsd::show(int percent, bool muted, uint32_t safety_hide_ms) {
    if (!core_obj_) {
        build();
    }
    if (!core_obj_ || !label_ || !fill_) {
        return;
    }

    percent = std::clamp(percent, 0, 100);
    char text[40]{};
    if (muted) {
        std::snprintf(text, sizeof(text), "Muted • %d%%", percent);
    }
    else {
        std::snprintf(text, sizeof(text), "Volume %d%%", percent);
    }
    lv_label_set_text(label_, text);

    const int32_t fill_width = (kBarWidth * percent) / 100;
    lv_obj_set_width(fill_, fill_width);
    lv_obj_set_style_bg_color(fill_, muted ? lv_color_hex(0x888888) : lv_color_hex(0x4DA3FF), 0);

    lv_obj_move_foreground(core_obj_);
    lv_obj_remove_flag(core_obj_, LV_OBJ_FLAG_HIDDEN);
    arm_hide_timer(safety_hide_ms);
}

void VolumeOsd::schedule_hide(uint32_t delay_ms) {
    if (!core_obj_ || !visible()) {
        return;
    }
    arm_hide_timer(delay_ms);
}

void VolumeOsd::hide() {
    if (hide_timer_) {
        lv_timer_pause(hide_timer_);
    }
    if (core_obj_ && lv_obj_is_valid(core_obj_)) {
        lv_obj_add_flag(core_obj_, LV_OBJ_FLAG_HIDDEN);
    }
}

bool VolumeOsd::visible() const {
    return core_obj_ && lv_obj_is_valid(core_obj_) &&
           !lv_obj_has_flag(core_obj_, LV_OBJ_FLAG_HIDDEN);
}

void VolumeOsd::arm_hide_timer(uint32_t delay_ms) {
    if (!hide_timer_) {
        return;
    }
    lv_timer_pause(hide_timer_);
    if (delay_ms == 0) {
        hide();
        return;
    }
    lv_timer_set_period(hide_timer_, delay_ms);
    lv_timer_set_repeat_count(hide_timer_, 1);
    lv_timer_resume(hide_timer_);
    lv_timer_reset(hide_timer_);
}

void VolumeOsd::hide_timer_cb(lv_timer_t* timer) {
    auto* osd = static_cast<VolumeOsd*>(lv_timer_get_user_data(timer));
    if (osd) {
        osd->hide();
    }
}

} // namespace view::widgets
