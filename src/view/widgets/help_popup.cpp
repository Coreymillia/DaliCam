/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#include "help_popup.h"

#include "asset_manager.h"
#include "base_viewmodel.h"
#include "theme.h"

#include <array>
#include <cstddef>
#include <string>

namespace view::widgets {
namespace {

struct HelpRow {
    const char* key;
    const char* action;
};

struct HelpPage {
    const char* badge;
    std::array<HelpRow, 9> rows;
    std::size_t count;
};

constexpr HelpPage kGlobalPage = {
    "GLOBAL",
    {{
        {"Fn+H", "Open or close this help"},
        {"Fn+B / Fn+I", "Open Chatbot / Game Bot"},
        {"Fn+5 / Fn+E", "Open AutoBot / Settings"},
        {"Fn+O / Fn+P", "Camera capture / Voice input"},
        {"Fn+A / Fn+W", "AI gallery / Photo gallery"},
        {"Fn+Q / Fn+J", "WebUI QR / Screenshot"},
        {"Fn+S / Fn+D", "Volume down / up"},
        {"Fn+1/2 · 3/4", "Screensaver/READ · Chat font -/+"},
        {"Hold Esc / 4", "Exit DaliCam from Home"},
    }},
    9,
};

constexpr HelpPage kChatPage = {
    "CHAT",
    {{
        {"Fn+B", "Open regular Chatbot"},
        {"Fn+I", "Open Game Bot (separate)"},
        {"Enter", "Send message / open selected image"},
        {"Tab / Fn+Z/C", "Move through top buttons"},
        {"Up/Down / Fn+F/X", "Scroll conversation"},
        {"Fn+L / Fn+M", "Page conversation up / down"},
        {"Fn+P / Fn+2", "Voice input / READ mode"},
        {"FOCUS button", "Latest reply in large reading view"},
        {"Esc / Fn+3/4", "Back home / Chat text smaller/larger"},
    }},
    9,
};

constexpr HelpPage kGameBotPage = {
    "GAME BOT",
    {{
        {"Fn+I", "Open Game Bot"},
        {"Fn+B", "Open regular Chatbot"},
        {"GAME / CHAT", "Switch between Chatbot and Game Bot"},
        {"Enter", "Send move / view selected photo"},
        {"NEW / PREV", "Start new game / saved games"},
        {"Tab / Fn+Z/C", "Move through top buttons"},
        {"Up/Down / Fn+F/X", "Scroll story"},
        {"Fn+P / Esc", "Voice input / Back home"},
        {"CLEAR", "Clear current game session"},
    }},
    9,
};

constexpr HelpPage kAutoBotPage = {
    "AUTOBOT",
    {{
        {"Fn+5", "Open AutoBot from anywhere"},
        {"Left / Right", "Cycle Calm / Scene / Trivia"},
        {"Enter / Tab", "Open or close AutoBot chat"},
        {"R", "Replay the current thought"},
        {"A-D or 1-4", "Answer the trivia question"},
        {"Enter / N", "Load the next trivia question"},
        {"Up / Down", "Choose category or scroll thought"},
        {"G", "Start a new trivia game"},
        {"Esc", "Back to Home"},
    }},
    9,
};

constexpr HelpPage kFalconPage = {
    "FALCON",
    {{
        {"Enter", "Send message"},
        {"Esc", "Back to images"},
        {"Up/Down / Fn+F/X", "Scroll local chat"},
        {"Fn+L / Fn+M", "Page chat up / down"},
        {"Fn+copy/paste", "Copy last reply / paste text"},
        {"Clear button", "Clear local chat"},
        {"Fn+J", "Take screenshot"},
        {"Fn+H", "Toggle this help"},
        {"Fn+1 / Fn+2", "Screensaver / READ mode"},
    }},
    9,
};

constexpr std::array<const HelpPage*, 5> kHelpPages = {
    &kGlobalPage,
    &kChatPage,
    &kGameBotPage,
    &kAutoBotPage,
    &kFalconPage,
};

std::size_t topic_for_page(model::AppPage page) {
    switch (page) {
        case model::AppPage::Chat:
            return 1;
        case model::AppPage::WordGame:
            return 2;
        case model::AppPage::AutoBot:
            return 3;
        case model::AppPage::Falcon:
            return 4;
        default:
            return 0;
    }
}

} // namespace

HelpPopup::HelpPopup(lv_obj_t* parent,
                     viewmodel::BaseViewModel& view_model,
                     app::AssetManager& assets)
    : BaseWidgets(parent), view_model_(view_model), assets_(assets) {}

void HelpPopup::build() {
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
    lv_obj_set_size(panel_, 304, 160);
    lv_obj_center(panel_);
    lv_obj_set_style_radius(panel_, 6, 0);
    lv_obj_set_style_bg_opa(panel_, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(panel_, 1, 0);
    lv_obj_set_style_shadow_width(panel_, 14, 0);
    lv_obj_set_style_shadow_opa(panel_, LV_OPA_20, 0);
    lv_obj_set_style_pad_all(panel_, 0, 0);
    lv_obj_clear_flag(panel_, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(panel_, LV_OBJ_FLAG_CLICKABLE);

    title_ = lv_label_create(panel_);
    lv_label_set_text(title_, "Keyboard help");
    auto* title_font = assets_.load_standard_font(14);
    lv_obj_set_style_text_font(title_, title_font ? title_font : &lv_font_montserrat_14, 0);
    lv_obj_align(title_, LV_ALIGN_TOP_LEFT, 10, 5);

    page_badge_ = lv_label_create(panel_);
    auto* badge_font = assets_.load_standard_font(10, app::StandardFontWeight::Bold);
    lv_obj_set_style_text_font(page_badge_,
                               badge_font ? badge_font : &lv_font_montserrat_10,
                               0);
    lv_obj_set_style_radius(page_badge_, 3, 0);
    lv_obj_set_style_pad_hor(page_badge_, 6, 0);
    lv_obj_set_style_pad_ver(page_badge_, 2, 0);
    lv_obj_align(page_badge_, LV_ALIGN_TOP_RIGHT, -8, 5);

    auto* rows = lv_obj_create(panel_);
    lv_obj_remove_style_all(rows);
    lv_obj_set_size(rows, 284, 118);
    lv_obj_align(rows, LV_ALIGN_TOP_MID, 0, 27);
    lv_obj_set_flex_flow(rows, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(rows, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
    lv_obj_set_style_pad_row(rows, 0, 0);
    lv_obj_clear_flag(rows, LV_OBJ_FLAG_SCROLLABLE);

    auto* key_font = assets_.load_standard_font(10, app::StandardFontWeight::Bold);
    auto* action_font = assets_.load_standard_font(10, app::StandardFontWeight::Regular);
    for (auto& widgets : rows_) {
        widgets.row = lv_obj_create(rows);
        lv_obj_remove_style_all(widgets.row);
        lv_obj_set_size(widgets.row, LV_PCT(100), 13);
        lv_obj_clear_flag(widgets.row, LV_OBJ_FLAG_SCROLLABLE);

        widgets.key = lv_label_create(widgets.row);
        lv_obj_set_width(widgets.key, 92);
        lv_label_set_long_mode(widgets.key, LV_LABEL_LONG_CLIP);
        lv_obj_set_style_text_font(widgets.key, key_font ? key_font : &lv_font_montserrat_10, 0);
        lv_obj_set_style_text_align(widgets.key, LV_TEXT_ALIGN_LEFT, 0);
        lv_obj_align(widgets.key, LV_ALIGN_LEFT_MID, 0, 0);

        widgets.action = lv_label_create(widgets.row);
        lv_obj_set_width(widgets.action, 190);
        lv_label_set_long_mode(widgets.action, LV_LABEL_LONG_CLIP);
        lv_obj_set_style_text_font(widgets.action,
                                   action_font ? action_font : &lv_font_montserrat_10,
                                   0);
        lv_obj_align(widgets.action, LV_ALIGN_RIGHT_MID, 0, 0);
    }

    footer_ = lv_label_create(panel_);
    lv_label_set_text(footer_, "Left/Right or L/R: change topic  •  Esc/Fn+H: close");
    lv_label_set_long_mode(footer_, LV_LABEL_LONG_CLIP);
    auto* footer_font = assets_.load_standard_font(9);
    lv_obj_set_style_text_font(footer_, footer_font ? footer_font : &lv_font_montserrat_10, 0);
    lv_obj_set_style_text_align(footer_, LV_TEXT_ALIGN_LEFT, 0);
    lv_obj_set_size(footer_, 284, 12);
    lv_obj_align(footer_, LV_ALIGN_BOTTOM_LEFT, 10, -4);

    lv_subject_add_observer_obj(view_model_.dark_mode_subject(),
                                theme_observer_cb,
                                core_obj_,
                                this);
    apply_theme();
    hide();
}

void HelpPopup::show(model::AppPage page) {
    if (!core_obj_) {
        build();
    }
    if (!core_obj_) {
        return;
    }
    active_topic_ = topic_for_page(page);
    update_rows();
    apply_theme();
    lv_obj_move_foreground(core_obj_);
    lv_obj_remove_flag(core_obj_, LV_OBJ_FLAG_HIDDEN);
}

void HelpPopup::hide() {
    if (core_obj_ && lv_obj_is_valid(core_obj_)) {
        lv_obj_add_flag(core_obj_, LV_OBJ_FLAG_HIDDEN);
    }
}

bool HelpPopup::visible() const {
    return core_obj_ && lv_obj_is_valid(core_obj_) &&
           !lv_obj_has_flag(core_obj_, LV_OBJ_FLAG_HIDDEN);
}

bool HelpPopup::handle_key(uint32_t key) {
    if (!visible()) {
        return false;
    }
    if (key == LV_KEY_LEFT || key == 'l' || key == 'L') {
        active_topic_ = (active_topic_ + kHelpPages.size() - 1) % kHelpPages.size();
        update_rows();
        return true;
    }
    if (key == LV_KEY_RIGHT || key == 'r' || key == 'R') {
        active_topic_ = (active_topic_ + 1) % kHelpPages.size();
        update_rows();
        return true;
    }
    return false;
}

void HelpPopup::update_rows() {
    if (!page_badge_) {
        return;
    }
    const auto& page = *kHelpPages[active_topic_ % kHelpPages.size()];
    const std::string badge = std::to_string((active_topic_ % kHelpPages.size()) + 1) +
                              "/" + std::to_string(kHelpPages.size()) + " " + page.badge;
    lv_label_set_text(page_badge_, badge.c_str());
    for (std::size_t i = 0; i < rows_.size(); ++i) {
        if (i >= page.count) {
            lv_obj_add_flag(rows_[i].row, LV_OBJ_FLAG_HIDDEN);
            continue;
        }
        lv_obj_remove_flag(rows_[i].row, LV_OBJ_FLAG_HIDDEN);
        lv_label_set_text(rows_[i].key, page.rows[i].key);
        lv_label_set_text(rows_[i].action, page.rows[i].action);
    }
}

void HelpPopup::apply_theme() {
    if (!panel_) {
        return;
    }
    const auto colors = view::palette(view_model_.is_dark_mode());
    lv_obj_set_style_bg_color(panel_, colors.surface, 0);
    lv_obj_set_style_border_color(panel_, colors.border, 0);
    lv_obj_set_style_shadow_color(panel_, lv_color_black(), 0);
    lv_obj_set_style_text_color(title_, colors.text, 0);
    lv_obj_set_style_bg_color(page_badge_, colors.primary, 0);
    lv_obj_set_style_bg_opa(page_badge_, LV_OPA_20, 0);
    lv_obj_set_style_text_color(page_badge_, colors.primary, 0);
    lv_obj_set_style_text_color(footer_, colors.text_disabled, 0);
    for (auto& row : rows_) {
        lv_obj_set_style_text_color(row.key, colors.primary, 0);
        lv_obj_set_style_text_color(row.action, colors.text, 0);
    }
}

void HelpPopup::backdrop_clicked_cb(lv_event_t* event) {
    auto* popup = static_cast<HelpPopup*>(lv_event_get_user_data(event));
    if (popup && lv_event_get_target(event) == popup->core_obj_) {
        popup->hide();
    }
}

void HelpPopup::theme_observer_cb(lv_observer_t* observer, lv_subject_t*) {
    auto* popup = static_cast<HelpPopup*>(lv_observer_get_user_data(observer));
    if (popup) {
        popup->apply_theme();
    }
}

} // namespace view::widgets
