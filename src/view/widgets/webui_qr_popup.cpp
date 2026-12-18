/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#include "webui_qr_popup.h"

#include "asset_manager.h"
#include "theme.h"
#include "webui_info.h"

namespace view::widgets {

WebUiQrPopup::WebUiQrPopup(lv_obj_t* parent,
                           viewmodel::BaseViewModel& view_model,
                           app::AssetManager& assets,
                           std::filesystem::path settings_file)
    : BaseWidgets(parent),
      view_model_(view_model),
      assets_(assets),
      settings_file_(std::move(settings_file)) {}

void WebUiQrPopup::build() {
    if (core_obj_ || !parent_) {
        return;
    }

    core_obj_ = lv_obj_create(parent_);
    lv_obj_remove_style_all(core_obj_);
    lv_obj_set_size(core_obj_, LV_PCT(100), LV_PCT(100));
    lv_obj_set_style_bg_color(core_obj_, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(core_obj_, LV_OPA_50, 0);
    lv_obj_add_flag(core_obj_, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(core_obj_, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_event_cb(core_obj_, backdrop_clicked_cb, LV_EVENT_CLICKED, this);

    panel_ = lv_obj_create(core_obj_);
    lv_obj_remove_style_all(panel_);
    lv_obj_set_size(panel_, 300, 152);
    lv_obj_center(panel_);
    lv_obj_set_style_radius(panel_, 6, 0);
    lv_obj_set_style_bg_opa(panel_, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(panel_, 1, 0);
    lv_obj_set_style_shadow_width(panel_, 14, 0);
    lv_obj_set_style_shadow_opa(panel_, LV_OPA_20, 0);
    lv_obj_set_style_pad_all(panel_, 0, 0);
    lv_obj_clear_flag(panel_, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(panel_, LV_OBJ_FLAG_CLICKABLE);

    title_label_ = lv_label_create(panel_);
    lv_label_set_text(title_label_, "DaliCam WebUI");
    auto* title_font = assets_.load_standard_font(13);
    lv_obj_set_style_text_font(title_label_, title_font ? title_font : &lv_font_montserrat_14, 0);
    lv_obj_align(title_label_, LV_ALIGN_TOP_LEFT, 10, 7);

    close_label_ = lv_label_create(panel_);
    lv_label_set_text(close_label_, "ESC / tap: close");
    auto* close_font = assets_.load_standard_font(8, app::StandardFontWeight::Regular);
    lv_obj_set_style_text_font(close_label_, close_font ? close_font : &lv_font_montserrat_10, 0);
    lv_obj_align(close_label_, LV_ALIGN_TOP_RIGHT, -8, 9);

    qr_ = lv_qrcode_create(panel_);
    lv_obj_set_style_border_width(qr_, 0, 0);
    lv_obj_set_style_pad_all(qr_, 0, 0);
    lv_qrcode_set_size(qr_, 106);
    lv_qrcode_set_dark_color(qr_, lv_color_black());
    lv_qrcode_set_light_color(qr_, lv_color_white());
    lv_qrcode_set_quiet_zone(qr_, true);
    lv_obj_align(qr_, LV_ALIGN_LEFT_MID, 8, 4);

    url_label_ = lv_label_create(panel_);
    lv_label_set_text(url_label_, "http://127.0.0.1:8080");
    lv_obj_set_width(url_label_, 164);
    lv_label_set_long_mode(url_label_, LV_LABEL_LONG_WRAP);
    auto* url_font = assets_.load_standard_font(10, app::StandardFontWeight::Bold);
    lv_obj_set_style_text_font(url_label_, url_font ? url_font : &lv_font_montserrat_10, 0);
    lv_obj_align(url_label_, LV_ALIGN_TOP_RIGHT, -8, 30);

    password_label_ = lv_label_create(panel_);
    lv_label_set_text(password_label_, "Default password: dali");
    lv_obj_set_width(password_label_, 164);
    lv_label_set_long_mode(password_label_, LV_LABEL_LONG_WRAP);
    auto* password_font = assets_.load_standard_font(11, app::StandardFontWeight::Bold);
    lv_obj_set_style_text_font(password_label_, password_font ? password_font : &lv_font_montserrat_12, 0);
    lv_obj_align(password_label_, LV_ALIGN_TOP_RIGHT, -8, 60);

    hint_label_ = lv_label_create(panel_);
    lv_label_set_text(hint_label_, "Open this URL in a browser on the same network.");
    lv_obj_set_width(hint_label_, 164);
    lv_label_set_long_mode(hint_label_, LV_LABEL_LONG_WRAP);
    auto* hint_font = assets_.load_standard_font(8, app::StandardFontWeight::Regular);
    lv_obj_set_style_text_font(hint_label_, hint_font ? hint_font : &lv_font_montserrat_10, 0);
    lv_obj_align(hint_label_, LV_ALIGN_TOP_RIGHT, -8, 92);

    lv_subject_add_observer_obj(view_model_.dark_mode_subject(),
                                theme_observer_cb,
                                core_obj_,
                                this);
    apply_theme();
    hide();
}

void WebUiQrPopup::show() {
    if (!core_obj_) {
        build();
    }
    if (!core_obj_ || !qr_) {
        return;
    }

    const auto url = platform::webui::access_url();
    (void) lv_qrcode_update(qr_, url.c_str(), static_cast<uint32_t>(url.size()));
    lv_label_set_text(url_label_, url.c_str());

    const bool default_password = platform::webui::using_default_password(settings_file_);
    if (default_password) {
        lv_label_set_text(password_label_, "Default password: dali");
        lv_label_set_text(hint_label_, "Change the password in the WebUI after logging in.");
    }
    else {
        lv_label_set_text(password_label_, "WebUI password is set");
        lv_label_set_text(hint_label_, "Use your changed WebUI password to log in.");
    }

    apply_theme();
    lv_obj_move_foreground(core_obj_);
    lv_obj_remove_flag(core_obj_, LV_OBJ_FLAG_HIDDEN);
}

void WebUiQrPopup::hide() {
    if (core_obj_ && lv_obj_is_valid(core_obj_)) {
        lv_obj_add_flag(core_obj_, LV_OBJ_FLAG_HIDDEN);
    }
}

bool WebUiQrPopup::visible() const {
    return core_obj_ && lv_obj_is_valid(core_obj_) &&
           !lv_obj_has_flag(core_obj_, LV_OBJ_FLAG_HIDDEN);
}

void WebUiQrPopup::apply_theme() {
    if (!panel_) {
        return;
    }
    const auto colors = view::palette(view_model_.is_dark_mode());
    lv_obj_set_style_bg_color(panel_, colors.surface, 0);
    lv_obj_set_style_border_color(panel_, colors.border, 0);
    lv_obj_set_style_shadow_color(panel_, lv_color_black(), 0);
    lv_obj_set_style_text_color(title_label_, colors.text, 0);
    lv_obj_set_style_text_color(close_label_, colors.text_disabled, 0);
    lv_obj_set_style_text_color(url_label_, colors.text, 0);
    lv_obj_set_style_text_color(password_label_,
                                platform::webui::using_default_password(settings_file_)
                                    ? colors.warning
                                    : colors.success,
                                0);
    lv_obj_set_style_text_color(hint_label_, colors.text_disabled, 0);
}

void WebUiQrPopup::backdrop_clicked_cb(lv_event_t* event) {
    auto* popup = static_cast<WebUiQrPopup*>(lv_event_get_user_data(event));
    if (popup && lv_event_get_target(event) == popup->core_obj_) {
        popup->hide();
    }
}

void WebUiQrPopup::theme_observer_cb(lv_observer_t* observer, lv_subject_t*) {
    auto* popup = static_cast<WebUiQrPopup*>(lv_observer_get_user_data(observer));
    if (popup) {
        popup->apply_theme();
    }
}

} // namespace view::widgets
