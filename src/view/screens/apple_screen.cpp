/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#include "apple_screen.h"

#include "asset_manager.h"
#include "bindings.h"
#include "falcon_client.h"
#include "gemini_client.h"
#include "image_filters.h"
#include "image_metadata.h"
#include "image_preview.h"
#include "linux_input.h"
#include "logger.h"
#include "meta_client.h"
#include "openai_client.h"
#include "paths.h"
#include "sync_state.h"
#include "camera_capture.h"
#include "camera_preview_session.h"
#include "prompt_presets.h"
#include "settings.h"
#include "text_clipboard.h"
#include "theme.h"
#include "voice_client.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <string_view>
#include <system_error>
#include <sys/wait.h>
#include <thread>
#include <vector>

namespace screen {
namespace {

constexpr std::size_t kMaxPromptLength = 512;
constexpr int kToolbarButtonWidth = 55;
constexpr int kToolbarButtonWidthCompact = 49;
constexpr int kToolbarHeight = 22;
constexpr int kToolbarGap = 3;
constexpr int kToolbarWidth = kToolbarButtonWidth * 5 + kToolbarGap * 4;
constexpr int kOverlayMargin = 4;
constexpr int kOverlayHorizontalInset = 8;
constexpr int kOverlayWidth = 320 - kOverlayHorizontalInset * 2;
constexpr int kPromptHeight = 26;
constexpr int kPreviewCanvasWidth = 320;
constexpr int kPreviewCanvasHeight = 140;
constexpr int kGalleryCanvasWidth = 320;
constexpr int kGalleryCanvasHeight = 140;
constexpr std::uint32_t kGalleryOverlayHideMs = 1500u;
constexpr std::size_t kPreviewCanvasBufferSize = static_cast<std::size_t>(kPreviewCanvasWidth) *
                                                 static_cast<std::size_t>(kPreviewCanvasHeight) * 4U;
constexpr std::size_t kGalleryCanvasBufferSize = static_cast<std::size_t>(kGalleryCanvasWidth) *
                                                 static_cast<std::size_t>(kGalleryCanvasHeight) * 4U;

bool is_printable_key(uint32_t key) {
    return key >= 32 && key <= 126;
}

std::string trim_copy(std::string value) {
    const auto not_space = [](unsigned char ch) {
        return !std::isspace(ch);
    };
    value.erase(value.begin(), std::find_if(value.begin(), value.end(), not_space));
    value.erase(std::find_if(value.rbegin(), value.rend(), not_space).base(), value.end());
    return value;
}

std::tm local_tm_from_file_time(std::filesystem::file_time_type time_point) {
    using namespace std::chrono;
    const auto now_system = system_clock::now();
    const auto now_file = std::filesystem::file_time_type::clock::now();
    const auto system_time = time_point_cast<system_clock::duration>(time_point - now_file + now_system);
    const auto time_value = system_clock::to_time_t(system_time);
    std::tm local_time{};
#if defined(_WIN32)
    localtime_s(&local_time, &time_value);
#else
    localtime_r(&time_value, &local_time);
#endif
    return local_time;
}

std::string format_gallery_date(std::filesystem::file_time_type time_point) {
    const auto local_time = local_tm_from_file_time(time_point);
    char buffer[32]{};
    std::strftime(buffer, sizeof(buffer), "%b %d %H:%M", &local_time);
    return buffer;
}

std::string gallery_day_key(std::filesystem::file_time_type time_point) {
    const auto local_time = local_tm_from_file_time(time_point);
    char buffer[16]{};
    std::strftime(buffer, sizeof(buffer), "%Y-%m-%d", &local_time);
    return buffer;
}

bool is_yes_key(uint32_t key) {
    return key == 'y' || key == 'Y';
}

bool is_no_key(uint32_t key) {
    return key == 'n' || key == 'N';
}

bool is_new_image_key(uint32_t key) {
    return key == 'g' || key == 'G';
}

std::string abbreviate_words(std::string_view value) {
    std::string result;
    bool take_next = true;
    for (const char ch : value) {
        if (std::isalnum(static_cast<unsigned char>(ch))) {
            if (take_next && result.size() < 4) {
                result.push_back(static_cast<char>(std::toupper(static_cast<unsigned char>(ch))));
                take_next = false;
            }
        }
        else {
            take_next = true;
        }
    }
    if (result.empty()) {
        result.assign(value.begin(), value.end());
        if (result.size() > 4) {
            result.resize(4);
        }
    }
    return result;
}

std::string compact_filename_label(const std::filesystem::path& path, std::string_view source) {
    std::string label(source);
    label.append(" • ");
    label.append(path.filename().string());
    return label;
}

bool load_canvas_preview(const std::filesystem::path& image_path,
                         int canvas_width,
                         int canvas_height,
                         std::vector<uint8_t>& buffer,
                         lv_obj_t* canvas,
                         lv_obj_t* hint_label,
                         std::string& error) {
    if (!app::render_letterboxed_preview(image_path,
                                         canvas_width,
                                         canvas_height,
                                         buffer,
                                         error)) {
        return false;
    }

    if (canvas) {
        lv_canvas_set_buffer(canvas, buffer.data(), canvas_width, canvas_height, LV_COLOR_FORMAT_ARGB8888);
        lv_obj_remove_flag(canvas, LV_OBJ_FLAG_HIDDEN);
        lv_obj_invalidate(canvas);
    }
    if (hint_label) {
        lv_obj_add_flag(hint_label, LV_OBJ_FLAG_HIDDEN);
    }
    return true;
}

} // namespace

struct AppleScreen::TranscribeState {
    std::mutex mutex;
    bool done{false};
    app::VoiceTranscriptionResult result;
};

AppleScreen::AppleScreen(viewmodel::BaseViewModel& view_model,
                         app::AssetManager& assets,
                         app::Settings& settings,
                         const app::Paths& paths,
                         std::function<void(const std::filesystem::path&)> game_capture_confirm_callback,
                         std::function<void()> game_capture_cancel_callback)
    : BaseScreen(view_model, assets),
      settings_(settings),
      paths_(paths),
      game_capture_confirm_callback_(std::move(game_capture_confirm_callback)),
      game_capture_cancel_callback_(std::move(game_capture_cancel_callback)),
      prompt_buffer_(),
      preview_session_(std::make_unique<platform::camera::PreviewSession>()) {
    init();
    refresh_latest_preview_from_storage();
    preview_refresh_timer_ = lv_timer_create(preview_refresh_timer_cb, 50, this);
    update_preview_refresh_timer_period();
    gallery_overlay_timer_ = lv_timer_create(gallery_overlay_timer_cb, kGalleryOverlayHideMs, this);
    if (gallery_overlay_timer_) {
        lv_timer_pause(gallery_overlay_timer_);
    }
    voice_timer_ = lv_timer_create(voice_timer_cb, 120, this);
}

AppleScreen::~AppleScreen() {
    if (voice_recording_) {
        std::string stop_error;
        app::stop_voice_recording(stop_error);
        voice_recording_ = false;
    }
    if (preview_session_) {
        preview_session_->stop();
    }
    if (preview_refresh_timer_) {
        lv_timer_delete(preview_refresh_timer_);
        preview_refresh_timer_ = nullptr;
    }
    if (gallery_overlay_timer_) {
        lv_timer_delete(gallery_overlay_timer_);
        gallery_overlay_timer_ = nullptr;
    }
    if (voice_timer_) {
        lv_timer_delete(voice_timer_);
        voice_timer_ = nullptr;
    }
}

void AppleScreen::build_content(lv_obj_t* content) {
    auto* panel = lv_obj_create(content);
    lv_obj_remove_style_all(panel);
    lv_obj_set_size(panel, LV_PCT(100), LV_PCT(100));
    lv_obj_clear_flag(panel, LV_OBJ_FLAG_SCROLLABLE);
    const bool show_falcon = app::falcon_model_installed(paths_);
    const int toolbar_button_width = show_falcon ? kToolbarButtonWidthCompact : kToolbarButtonWidth;
    const int toolbar_width = show_falcon
                                  ? kToolbarButtonWidthCompact * 6 + kToolbarGap * 5
                                  : kToolbarWidth;
    toolbar_row_ = lv_obj_create(panel);
    lv_obj_remove_style_all(toolbar_row_);
    lv_obj_clear_flag(toolbar_row_, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_size(toolbar_row_, toolbar_width, kToolbarHeight);
    lv_obj_align(toolbar_row_, LV_ALIGN_TOP_MID, 0, kOverlayMargin);
    lv_obj_set_flex_flow(toolbar_row_, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(toolbar_row_, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(toolbar_row_, kToolbarGap, 0);

    const auto make_toolbar_button = [this, toolbar_button_width](const char* text, lv_event_cb_t callback) {
        auto* button = lv_button_create(toolbar_row_);
        lv_obj_remove_style_all(button);
        lv_obj_set_size(button, toolbar_button_width, kToolbarHeight);
        lv_obj_add_event_cb(button, callback, LV_EVENT_CLICKED, this);
        lv_obj_set_style_radius(button, 11, 0);
        lv_obj_set_style_bg_color(button, lv_color_black(), 0);
        lv_obj_set_style_bg_opa(button, LV_OPA_60, 0);
        lv_obj_set_style_border_width(button, 1, 0);
        lv_obj_set_style_border_color(button, lv_color_white(), 0);
        lv_obj_set_style_border_opa(button, LV_OPA_40, 0);
        lv_obj_set_style_pad_hor(button, 2, 0);
        lv_obj_set_style_pad_ver(button, 2, 0);
        auto* font = assets().load_standard_font(9, app::StandardFontWeight::Bold);
        auto* label = lv_label_create(button);
        lv_label_set_text(label, text);
        lv_obj_set_style_text_font(label, font ? font : &lv_font_montserrat_10, 0);
        lv_obj_set_style_text_color(label, lv_color_white(), 0);
        lv_obj_center(label);
        return button;
    };

    galleries_button_ = make_toolbar_button("Galleries", galleries_button_cb);
    settings_button_ = make_toolbar_button("Settings", settings_button_cb);
    capture_button_ = make_toolbar_button("Capture", capture_button_cb);
    chat_button_ = make_toolbar_button("Chat", chat_button_cb);
    autobot_button_ = make_toolbar_button("AutoBot", autobot_button_cb);
    if (show_falcon) {
        falcon_button_ = make_toolbar_button("Falcon", falcon_button_cb);
    }

    preview_card_ = lv_obj_create(panel);
    lv_obj_remove_style_all(preview_card_);
    lv_obj_set_size(preview_card_, LV_PCT(100), LV_PCT(100));
    lv_obj_align(preview_card_, LV_ALIGN_TOP_LEFT, 0, 0);
    lv_obj_clear_flag(preview_card_, LV_OBJ_FLAG_SCROLLABLE);
    reactive::bind_theme(preview_card_, view_model().dark_mode_subject(), reactive::ThemeRole::Surface);
    lv_obj_set_style_radius(preview_card_, 0, 0);
    lv_obj_set_style_pad_all(preview_card_, 0, 0);
    lv_obj_set_style_border_width(preview_card_, 0, 0);

    preview_hint_label_ = lv_label_create(preview_card_);
    lv_label_set_text(preview_hint_label_, "Live preview will appear here.");
    lv_obj_set_width(preview_hint_label_, LV_PCT(100));
    lv_label_set_long_mode(preview_hint_label_, LV_LABEL_LONG_WRAP);
    auto* hint_font = assets().load_standard_font(10, app::StandardFontWeight::Regular);
    lv_obj_set_style_text_font(preview_hint_label_, hint_font ? hint_font : &lv_font_montserrat_10, 0);
    reactive::bind_theme(preview_hint_label_, view_model().dark_mode_subject(), reactive::ThemeRole::Text);
    lv_obj_center(preview_hint_label_);

    preview_canvas_buffer_.assign(kPreviewCanvasBufferSize, 0);
    preview_image_ = lv_canvas_create(preview_card_);
    lv_obj_set_size(preview_image_, kPreviewCanvasWidth, kPreviewCanvasHeight);
    lv_canvas_set_buffer(preview_image_,
                         preview_canvas_buffer_.data(),
                         kPreviewCanvasWidth,
                         kPreviewCanvasHeight,
                         LV_COLOR_FORMAT_ARGB8888);
    lv_canvas_fill_bg(preview_image_, lv_color_black(), LV_OPA_COVER);
    lv_obj_add_flag(preview_image_, LV_OBJ_FLAG_HIDDEN);

    filter_label_ = lv_label_create(panel);
    lv_label_set_text(filter_label_, "<  ORIGINAL  >");
    lv_obj_align(filter_label_, LV_ALIGN_TOP_MID, 0, kOverlayMargin);
    lv_obj_set_style_bg_color(filter_label_, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(filter_label_, LV_OPA_60, 0);
    lv_obj_set_style_text_color(filter_label_, lv_color_white(), 0);
    lv_obj_set_style_radius(filter_label_, 8, 0);
    lv_obj_set_style_pad_hor(filter_label_, 8, 0);
    lv_obj_set_style_pad_ver(filter_label_, 3, 0);
    auto* filter_font = assets().load_standard_font(9, app::StandardFontWeight::Bold);
    lv_obj_set_style_text_font(filter_label_, filter_font ? filter_font : &lv_font_montserrat_10, 0);
    lv_obj_add_flag(filter_label_, LV_OBJ_FLAG_HIDDEN);

    prompt_card_ = lv_obj_create(panel);
    lv_obj_remove_style_all(prompt_card_);
    lv_obj_set_size(prompt_card_, kOverlayWidth, kPromptHeight);
    lv_obj_align(prompt_card_, LV_ALIGN_BOTTOM_MID, 0, -kOverlayMargin);
    lv_obj_clear_flag(prompt_card_, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_radius(prompt_card_, 8, 0);
    lv_obj_set_style_bg_color(prompt_card_, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(prompt_card_, LV_OPA_60, 0);
    lv_obj_set_style_pad_left(prompt_card_, 4, 0);
    lv_obj_set_style_pad_right(prompt_card_, 4, 0);
    lv_obj_set_style_pad_top(prompt_card_, 2, 0);
    lv_obj_set_style_pad_bottom(prompt_card_, 2, 0);
    lv_obj_set_style_border_width(prompt_card_, 1, 0);
    lv_obj_set_style_border_color(prompt_card_, lv_color_white(), 0);
    lv_obj_set_style_border_opa(prompt_card_, LV_OPA_COVER, 0);

    prompt_textarea_ = lv_textarea_create(prompt_card_);
    lv_obj_set_size(prompt_textarea_, LV_PCT(100), LV_PCT(100));
    lv_textarea_set_one_line(prompt_textarea_, true);
    lv_textarea_set_max_length(prompt_textarea_, kMaxPromptLength);
    lv_textarea_set_placeholder_text(prompt_textarea_, "Describe image...");
    lv_textarea_set_text(prompt_textarea_, prompt_buffer_.c_str());
    lv_textarea_set_cursor_pos(prompt_textarea_, LV_TEXTAREA_CURSOR_LAST);
    lv_obj_set_style_radius(prompt_textarea_, 4, 0);
    lv_obj_set_style_bg_color(prompt_textarea_, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(prompt_textarea_, LV_OPA_30, 0);
    lv_obj_set_style_border_width(prompt_textarea_, 0, 0);
    lv_obj_set_style_text_color(prompt_textarea_, lv_color_white(), 0);
    lv_obj_set_style_pad_left(prompt_textarea_, 4, 0);
    lv_obj_set_style_pad_right(prompt_textarea_, 4, 0);
    lv_obj_set_style_pad_top(prompt_textarea_, 1, 0);
    lv_obj_set_style_pad_bottom(prompt_textarea_, 1, 0);
    lv_obj_set_style_text_color(prompt_textarea_, lv_color_hex(0xB8B8B8), LV_PART_TEXTAREA_PLACEHOLDER);
    auto* prompt_font = assets().load_standard_font(13, app::StandardFontWeight::Regular);
    lv_obj_set_style_text_font(prompt_textarea_, prompt_font ? prompt_font : &lv_font_montserrat_10, 0);

    confirm_label_ = lv_label_create(panel);
    lv_label_set_text(confirm_label_, "Y = generate   N = save");
    lv_obj_set_size(confirm_label_, kOverlayWidth, kPromptHeight);
    lv_obj_align(confirm_label_, LV_ALIGN_BOTTOM_MID, 0, -kOverlayMargin);
    lv_obj_set_style_text_align(confirm_label_, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_bg_color(confirm_label_, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(confirm_label_, LV_OPA_60, 0);
    lv_obj_set_style_radius(confirm_label_, 8, 0);
    lv_obj_set_style_border_width(confirm_label_, 1, 0);
    lv_obj_set_style_border_color(confirm_label_, lv_color_white(), 0);
    lv_obj_set_style_border_opa(confirm_label_, LV_OPA_40, 0);
    lv_obj_set_style_pad_top(confirm_label_, 6, 0);
    lv_obj_set_style_pad_hor(confirm_label_, 4, 0);
    lv_obj_set_style_text_color(confirm_label_, lv_color_white(), 0);
    lv_label_set_long_mode(confirm_label_, LV_LABEL_LONG_DOT);
    auto* confirm_font = assets().load_standard_font(9, app::StandardFontWeight::Regular);
    lv_obj_set_style_text_font(confirm_label_, confirm_font ? confirm_font : &lv_font_montserrat_10, 0);
    lv_obj_add_flag(confirm_label_, LV_OBJ_FLAG_HIDDEN);

    gallery_card_ = lv_obj_create(panel);
    lv_obj_remove_style_all(gallery_card_);
    lv_obj_set_size(gallery_card_, LV_PCT(100), LV_PCT(100));
    lv_obj_align(gallery_card_, LV_ALIGN_TOP_LEFT, 0, 0);
    lv_obj_clear_flag(gallery_card_, LV_OBJ_FLAG_SCROLLABLE);
    reactive::bind_theme(gallery_card_, view_model().dark_mode_subject(), reactive::ThemeRole::Surface);
    lv_obj_set_style_radius(gallery_card_, 0, 0);
    lv_obj_set_style_pad_all(gallery_card_, 0, 0);
    lv_obj_set_style_border_width(gallery_card_, 0, 0);
    lv_obj_add_flag(gallery_card_, LV_OBJ_FLAG_HIDDEN);

    gallery_preview_card_ = lv_obj_create(gallery_card_);
    lv_obj_remove_style_all(gallery_preview_card_);
    lv_obj_set_size(gallery_preview_card_, LV_PCT(100), LV_PCT(100));
    lv_obj_align(gallery_preview_card_, LV_ALIGN_TOP_LEFT, 0, 0);
    lv_obj_clear_flag(gallery_preview_card_, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(gallery_preview_card_, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(gallery_preview_card_, gallery_overlay_activity_cb, LV_EVENT_CLICKED, this);
    reactive::bind_theme(gallery_preview_card_, view_model().dark_mode_subject(), reactive::ThemeRole::Surface);
    lv_obj_set_style_radius(gallery_preview_card_, 0, 0);
    lv_obj_set_style_pad_all(gallery_preview_card_, 0, 0);
    lv_obj_set_style_border_width(gallery_preview_card_, 0, 0);

    gallery_preview_hint_label_ = lv_label_create(gallery_preview_card_);
    lv_label_set_text(gallery_preview_hint_label_, "No image selected.");
    lv_obj_set_width(gallery_preview_hint_label_, LV_PCT(100));
    lv_label_set_long_mode(gallery_preview_hint_label_, LV_LABEL_LONG_WRAP);
    auto* gallery_hint_font = assets().load_standard_font(10, app::StandardFontWeight::Regular);
    lv_obj_set_style_text_font(gallery_preview_hint_label_, gallery_hint_font ? gallery_hint_font : &lv_font_montserrat_10, 0);
    reactive::bind_theme(gallery_preview_hint_label_, view_model().dark_mode_subject(), reactive::ThemeRole::Text);
    lv_obj_center(gallery_preview_hint_label_);

    gallery_canvas_buffer_.assign(kGalleryCanvasBufferSize, 0);
    gallery_preview_image_ = lv_canvas_create(gallery_preview_card_);
    lv_obj_set_size(gallery_preview_image_, kGalleryCanvasWidth, kGalleryCanvasHeight);
    lv_canvas_set_buffer(gallery_preview_image_,
                         gallery_canvas_buffer_.data(),
                         kGalleryCanvasWidth,
                         kGalleryCanvasHeight,
                         LV_COLOR_FORMAT_ARGB8888);
    lv_canvas_fill_bg(gallery_preview_image_, lv_color_black(), LV_OPA_COVER);
    lv_obj_add_flag(gallery_preview_image_, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(gallery_preview_image_, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(gallery_preview_image_, gallery_overlay_activity_cb, LV_EVENT_CLICKED, this);

    gallery_header_ = lv_obj_create(gallery_card_);
    auto* gallery_header = gallery_header_;
    lv_obj_remove_style_all(gallery_header);
    lv_obj_clear_flag(gallery_header, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_size(gallery_header, kOverlayWidth, 20);
    lv_obj_align(gallery_header, LV_ALIGN_TOP_MID, 0, kOverlayMargin);
    lv_obj_set_style_radius(gallery_header, 6, 0);
    lv_obj_set_style_bg_color(gallery_header, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(gallery_header, LV_OPA_60, 0);
    lv_obj_set_style_border_width(gallery_header, 1, 0);
    lv_obj_set_style_border_color(gallery_header, lv_color_white(), 0);
    lv_obj_set_style_border_opa(gallery_header, LV_OPA_40, 0);
    lv_obj_set_style_pad_left(gallery_header, 4, 0);
    lv_obj_set_style_pad_right(gallery_header, 4, 0);
    lv_obj_set_flex_flow(gallery_header, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(gallery_header, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    gallery_title_label_ = lv_label_create(gallery_header);
    lv_label_set_text(gallery_title_label_, "Gallery");
    lv_obj_set_flex_grow(gallery_title_label_, 1);
    lv_label_set_long_mode(gallery_title_label_, LV_LABEL_LONG_DOT);
    auto* gallery_title_font = assets().load_standard_font(11, app::StandardFontWeight::Bold);
    lv_obj_set_style_text_font(gallery_title_label_, gallery_title_font ? gallery_title_font : &lv_font_montserrat_12, 0);
    lv_obj_set_style_text_color(gallery_title_label_, lv_color_white(), 0);

    gallery_close_button_ = lv_button_create(gallery_header);
    lv_obj_remove_style_all(gallery_close_button_);
    lv_obj_set_size(gallery_close_button_, 48, 20);
    lv_obj_add_event_cb(gallery_close_button_, gallery_close_button_cb, LV_EVENT_CLICKED, this);
    lv_obj_set_style_radius(gallery_close_button_, 10, 0);
    lv_obj_set_style_bg_color(gallery_close_button_, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(gallery_close_button_, LV_OPA_70, 0);
    lv_obj_set_style_border_width(gallery_close_button_, 1, 0);
    lv_obj_set_style_border_color(gallery_close_button_, lv_color_white(), 0);
    lv_obj_set_style_border_opa(gallery_close_button_, LV_OPA_50, 0);
    auto* gallery_close_font = assets().load_standard_font(9, app::StandardFontWeight::Bold);
    auto* gallery_close_label = lv_label_create(gallery_close_button_);
    lv_label_set_text(gallery_close_label, "Back");
    lv_obj_set_style_text_font(gallery_close_label, gallery_close_font ? gallery_close_font : &lv_font_montserrat_10, 0);
    lv_obj_set_style_text_color(gallery_close_label, lv_color_white(), 0);
    lv_obj_center(gallery_close_label);

    gallery_footer_ = lv_obj_create(gallery_card_);
    auto* gallery_footer = gallery_footer_;
    lv_obj_remove_style_all(gallery_footer);
    lv_obj_clear_flag(gallery_footer, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_size(gallery_footer, kOverlayWidth, 30);
    lv_obj_align(gallery_footer, LV_ALIGN_BOTTOM_MID, 0, -kOverlayMargin);
    lv_obj_set_style_radius(gallery_footer, 6, 0);
    lv_obj_set_style_bg_color(gallery_footer, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(gallery_footer, LV_OPA_60, 0);
    lv_obj_set_style_border_width(gallery_footer, 1, 0);
    lv_obj_set_style_border_color(gallery_footer, lv_color_white(), 0);
    lv_obj_set_style_border_opa(gallery_footer, LV_OPA_40, 0);
    lv_obj_set_style_pad_left(gallery_footer, 4, 0);
    lv_obj_set_style_pad_right(gallery_footer, 4, 0);
    lv_obj_set_style_pad_top(gallery_footer, 2, 0);
    lv_obj_set_style_pad_bottom(gallery_footer, 2, 0);
    lv_obj_set_flex_flow(gallery_footer, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(gallery_footer, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER);

    gallery_info_label_ = lv_label_create(gallery_footer);
    lv_label_set_text(gallery_info_label_, "");
    lv_obj_set_width(gallery_info_label_, LV_PCT(100));
    lv_label_set_long_mode(gallery_info_label_, LV_LABEL_LONG_DOT);
    auto* gallery_info_font = assets().load_standard_font(9, app::StandardFontWeight::Regular);
    lv_obj_set_style_text_font(gallery_info_label_, gallery_info_font ? gallery_info_font : &lv_font_montserrat_10, 0);
    lv_obj_set_style_text_color(gallery_info_label_, lv_color_white(), 0);

    gallery_nav_label_ = lv_label_create(gallery_footer);
    lv_label_set_text(gallery_nav_label_, "F/X move  Z/C day  R remix  Enter pick  D delete  Esc back");
    lv_obj_set_width(gallery_nav_label_, LV_PCT(100));
    lv_label_set_long_mode(gallery_nav_label_, LV_LABEL_LONG_DOT);
    auto* gallery_nav_font = assets().load_standard_font(8, app::StandardFontWeight::Regular);
    lv_obj_set_style_text_font(gallery_nav_label_, gallery_nav_font ? gallery_nav_font : &lv_font_montserrat_10, 0);
    lv_obj_set_style_text_color(gallery_nav_label_, lv_color_hex(0xC8C8C8), 0);

    busy_overlay_ = lv_obj_create(panel);
    lv_obj_remove_style_all(busy_overlay_);
    lv_obj_set_size(busy_overlay_, LV_PCT(100), LV_PCT(100));
    lv_obj_align(busy_overlay_, LV_ALIGN_TOP_LEFT, 0, 0);
    lv_obj_clear_flag(busy_overlay_, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(busy_overlay_, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(busy_overlay_, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(busy_overlay_, LV_OPA_70, 0);
    busy_label_ = lv_label_create(busy_overlay_);
    lv_label_set_text(busy_label_, "");
    lv_obj_set_width(busy_label_, LV_PCT(100));
    lv_label_set_long_mode(busy_label_, LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_align(busy_label_, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_color(busy_label_, lv_color_white(), 0);
    auto* busy_font = assets().load_standard_font(13, app::StandardFontWeight::Bold);
    lv_obj_set_style_text_font(busy_label_, busy_font ? busy_font : &lv_font_montserrat_14, 0);
    lv_obj_center(busy_label_);
    lv_obj_add_flag(busy_overlay_, LV_OBJ_FLAG_HIDDEN);

    const auto menu_colors = view::palette(view_model().is_dark_mode());
    gallery_menu_overlay_ = lv_obj_create(panel);
    lv_obj_remove_style_all(gallery_menu_overlay_);
    lv_obj_set_size(gallery_menu_overlay_, LV_PCT(100), LV_PCT(100));
    lv_obj_align(gallery_menu_overlay_, LV_ALIGN_TOP_LEFT, 0, 0);
    lv_obj_clear_flag(gallery_menu_overlay_, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(gallery_menu_overlay_, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(gallery_menu_overlay_, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(gallery_menu_overlay_, LV_OPA_60, 0);
    lv_obj_add_flag(gallery_menu_overlay_, LV_OBJ_FLAG_HIDDEN);

    gallery_menu_panel_ = lv_obj_create(gallery_menu_overlay_);
    lv_obj_remove_style_all(gallery_menu_panel_);
    lv_obj_set_size(gallery_menu_panel_, 220, 96);
    lv_obj_center(gallery_menu_panel_);
    lv_obj_clear_flag(gallery_menu_panel_, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_radius(gallery_menu_panel_, 8, 0);
    lv_obj_set_style_bg_color(gallery_menu_panel_, menu_colors.surface, 0);
    lv_obj_set_style_bg_opa(gallery_menu_panel_, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(gallery_menu_panel_, 1, 0);
    lv_obj_set_style_border_color(gallery_menu_panel_, menu_colors.border, 0);
    lv_obj_set_style_pad_all(gallery_menu_panel_, 8, 0);
    lv_obj_set_flex_flow(gallery_menu_panel_, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(gallery_menu_panel_, LV_FLEX_ALIGN_START,
                          LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_row(gallery_menu_panel_, 6, 0);

    auto* menu_title = lv_label_create(gallery_menu_panel_);
    lv_label_set_text(menu_title, "Galleries");
    auto* menu_title_font = assets().load_standard_font(11, app::StandardFontWeight::Bold);
    lv_obj_set_style_text_font(menu_title, menu_title_font ? menu_title_font : &lv_font_montserrat_12, 0);
    lv_obj_set_style_text_color(menu_title, menu_colors.text, 0);

    const auto make_gallery_menu_row = [&](const char* text, lv_event_cb_t callback) {
        auto* row = lv_button_create(gallery_menu_panel_);
        lv_obj_remove_style_all(row);
        lv_obj_set_size(row, 200, 26);
        lv_obj_add_event_cb(row, callback, LV_EVENT_CLICKED, this);
        lv_obj_set_style_radius(row, 5, 0);
        lv_obj_set_style_bg_color(row, menu_colors.button, 0);
        lv_obj_set_style_bg_opa(row, LV_OPA_COVER, 0);
        lv_obj_set_style_border_width(row, 1, 0);
        lv_obj_set_style_border_color(row, menu_colors.border, 0);
        lv_obj_set_style_pad_hor(row, 8, 0);
        lv_obj_set_style_pad_ver(row, 3, 0);
        auto* label = lv_label_create(row);
        lv_label_set_text(label, text);
        auto* font = assets().load_standard_font(10, app::StandardFontWeight::Bold);
        lv_obj_set_style_text_font(label, font ? font : &lv_font_montserrat_10, 0);
        lv_obj_set_style_text_color(label, menu_colors.text, 0);
        lv_obj_center(label);
        return row;
    };
    gallery_menu_ai_row_ = make_gallery_menu_row("AI Gallery", gallery_menu_ai_cb);
    gallery_menu_photos_row_ = make_gallery_menu_row("Photo Gallery", gallery_menu_photos_cb);

    auto* menu_hint = lv_label_create(gallery_menu_panel_);
    lv_label_set_text(menu_hint, "Up/Down select   Enter open   Esc back");
    auto* menu_hint_font = assets().load_standard_font(8, app::StandardFontWeight::Regular);
    lv_obj_set_style_text_font(menu_hint, menu_hint_font ? menu_hint_font : &lv_font_montserrat_10, 0);
    lv_obj_set_style_text_color(menu_hint, menu_colors.text_disabled, 0);

    lv_obj_move_foreground(toolbar_row_);
    refresh_prompt_display();
    show_prompt_mode();
}

void AppleScreen::show_generating_overlay(const char* text) {
    if (busy_label_) {
        lv_label_set_text(busy_label_, text ? text : "Generating...");
    }
    if (busy_overlay_) {
        lv_obj_move_foreground(busy_overlay_);
        lv_obj_remove_flag(busy_overlay_, LV_OBJ_FLAG_HIDDEN);
    }
    refresh_status_display();
    if (auto* display = lv_display_get_default()) {
        lv_refr_now(display);
    }
}

void AppleScreen::hide_generating_overlay() {
    if (busy_overlay_) {
        lv_obj_add_flag(busy_overlay_, LV_OBJ_FLAG_HIDDEN);
    }
}

void AppleScreen::start_game_capture() {
    game_capture_mode_ = true;
    confirm_action_ = ConfirmAction::None;
    action_status_.clear();
    show_preview_mode();
    if (!preview_session_ || !preview_session_->running()) {
        return;
    }
    if (!capture_live_preview_frame()) {
        action_status_ = "Warming up...";
        refresh_status_display();
    }
    action_status_ = "Take photo";
    refresh_status_display();
}

bool AppleScreen::handle_key(uint32_t key, bool long_pressed) {
    if (long_pressed) {
        return false;
    }
    if (key == platform::kKeyPrintScreen) {
        return false;
    }
    if (gallery_menu_open_) {
        if (key == LV_KEY_ESC) {
            close_galleries_menu();
            return true;
        }
        if (key == LV_KEY_UP || key == LV_KEY_DOWN || key == LV_KEY_LEFT || key == LV_KEY_RIGHT) {
            gallery_menu_selection_ = gallery_menu_selection_ == 0 ? 1U : 0U;
            refresh_galleries_menu();
            return true;
        }
        if (key == LV_KEY_ENTER || key == '\r' || key == '\n' || key == ' ') {
            activate_gallery_menu_selection();
            return true;
        }
        if (key == 'a' || key == 'A') {
            close_galleries_menu();
            open_gallery(GalleryKind::Ai);
            return true;
        }
        if (key == 'p' || key == 'P') {
            close_galleries_menu();
            open_gallery(GalleryKind::Media);
            return true;
        }
        if (key == platform::kKeyAiGallery) {
            close_galleries_menu();
            open_gallery(GalleryKind::Ai);
            return true;
        }
        if (key == platform::kKeyCaptureGallery) {
            close_galleries_menu();
            open_gallery(GalleryKind::Media);
            return true;
        }
        return true;
    }

    if (key == platform::kKeyClearPrompt) {
        if (mode_ == ScreenMode::Prompt && !busy_ && !voice_recording_ && !voice_transcribing_) {
            prompt_buffer_.clear();
            focus_ = FocusTarget::Prompt;
            action_status_ = "Prompt cleared";
            refresh_prompt_display();
            refresh_focus_display();
            refresh_status_display();
        }
        return true;
    }

    if (key == platform::kKeyPaste) {
        if (mode_ == ScreenMode::Prompt && !busy_ && !voice_recording_ && !voice_transcribing_) {
            const auto& clip = app::clipboard_text();
            if (clip.empty()) {
                action_status_ = "Clipboard is empty";
            }
            else {
                if (prompt_buffer_.size() < kMaxPromptLength) {
                    if (!prompt_buffer_.empty() && prompt_buffer_.back() != ' ') {
                        prompt_buffer_.push_back(' ');
                    }
                    if (prompt_buffer_.size() < kMaxPromptLength) {
                        const auto remaining = kMaxPromptLength - prompt_buffer_.size();
                        prompt_buffer_.append(clip, 0, std::min(remaining, clip.size()));
                    }
                }
                focus_ = FocusTarget::Prompt;
                action_status_ = "Pasted from clipboard";
                refresh_prompt_display();
                refresh_focus_display();
            }
            refresh_status_display();
        }
        return true;
    }

    if (key == platform::kKeyAiGallery) {
        if (!busy_) {
            open_gallery(GalleryKind::Ai);
        }
        return true;
    }
    if (key == platform::kKeyCaptureGallery) {
        if (!busy_) {
            open_gallery(GalleryKind::Media);
        }
        return true;
    }

    if (key == platform::kKeyCapture) {
        if (mode_ == ScreenMode::Preview) {
            if (live_preview_frame_.empty() || live_preview_width_ <= 0 || live_preview_height_ <= 0) {
                action_status_ = "Warming up...";
                refresh_status_display();
            }
            else if (game_capture_mode_) {
                confirm_action_ = ConfirmAction::GameStartPhoto;
                show_capture_confirm_mode();
            }
            else if (save_preview_frame_to_gallery()) {
                action_status_ = "Photo saved";
                refresh_status_display();
                (void) capture_live_preview_frame();
            }
            else {
                action_status_ = "Save failed";
                refresh_status_display();
            }
            return true;
        }
        if (mode_ == ScreenMode::Prompt) {
            return capture_photo();
        }
        return true;
    }

    if (key == platform::kKeyMic) {
        if (mode_ == ScreenMode::Prompt) {
            toggle_prompt_dictation();
            return true;
        }
        return false;
    }

    if (voice_recording_ || voice_transcribing_) {
        if (key == LV_KEY_ESC) {
            if (voice_recording_) {
                std::string stop_error;
                app::stop_voice_recording(stop_error);
                voice_recording_ = false;
            }
            if (transcribe_state_) {
                transcribe_state_.reset();
                voice_transcribing_ = false;
            }
            action_status_.clear();
            refresh_status_display();
            return true;
        }
        return true;
    }

    if (mode_ == ScreenMode::Gallery) {
        if (key == platform::kKeyPrintScreen) {
            return false;
        }
        if (key == LV_KEY_ESC) {
            close_gallery_mode();
            return true;
        }

        show_gallery_overlays();

        if (!gallery_items_.empty()) {
            if (key == 'f' || key == 'F' || key == LV_KEY_UP) {
                step_gallery_selection(-1);
                return true;
            }

            if (key == 'x' || key == 'X' || key == LV_KEY_DOWN) {
                step_gallery_selection(1);
                return true;
            }

            if (key == 'z' || key == 'Z' || key == LV_KEY_LEFT) {
                step_gallery_day(-1);
                return true;
            }

            if (key == 'c' || key == 'C' || key == LV_KEY_RIGHT) {
                step_gallery_day(1);
                return true;
            }

            if (key == 'r' || key == 'R') {
                const auto& item = gallery_items_[gallery_selected_index_];
                const auto metadata = platform::image_metadata::load(item.path);
                if (!metadata.present) {
                    action_status_ = "No remix metadata for this image";
                    refresh_status_display();
                    return true;
                }
                select_gallery_item(gallery_selected_index_);
                prompt_buffer_ = metadata.prompt;
                refresh_prompt_display();
                close_gallery_mode();
                action_status_ = metadata.prompt.empty() ? "Remix loaded (Image Style only)" : "Remix prompt loaded";
                refresh_status_display();
                return true;
            }

            if (key == 'd' || key == 'D') {
                pending_confirm_source_path_ = gallery_items_[gallery_selected_index_].path;
                confirm_action_ = ConfirmAction::DeleteGalleryImage;
                show_capture_confirm_mode();
                return true;
            }

            if (key == LV_KEY_ENTER || key == '\r' || key == '\n') {
                select_gallery_item(gallery_selected_index_);
                action_status_ = "Selected image";
                refresh_status_display();
                close_gallery_mode();
                return true;
            }
        }

        return false;
    }

    if (mode_ == ScreenMode::CaptureConfirm) {
        if (is_new_image_key(key)) {
            if (confirm_action_ == ConfirmAction::GenerateFromSelection) {
                if (!settings_.allow_text_only_generation) {
                    action_status_ = "Text-only disabled";
                    refresh_status_display();
                    return true;
                }
                action_status_ = "Generating... please wait";
                refresh_status_display();
                return generate_image();
            }
            return true;
        }

        if (is_yes_key(key)) {
            if (confirm_action_ == ConfirmAction::GameStartPhoto) {
                if (!save_preview_frame_to_gallery()) {
                    action_status_ = "Save failed";
                    refresh_status_display();
                    show_preview_mode();
                    return true;
                }
                pending_confirm_source_path_.clear();
                confirm_action_ = ConfirmAction::None;
                game_capture_mode_ = false;
                action_status_.clear();
                const auto callback = game_capture_confirm_callback_;
                if (callback) {
                    callback(last_saved_capture_path_);
                }
                return true;
            }
            if (confirm_action_ == ConfirmAction::GenerateFromSelection) {
                if (pending_confirm_source_path_.empty()) {
                    action_status_ = "No selected photo available";
                    refresh_status_display();
                    show_prompt_mode();
                    return true;
                }
                action_status_ = "Generating... please wait";
                refresh_status_display();
                return generate_image(pending_confirm_source_path_);
            }

            if (confirm_action_ == ConfirmAction::Capture) {
                if (live_preview_frame_.empty() || live_preview_width_ <= 0 || live_preview_height_ <= 0) {
                    action_status_ = "No captured photo available";
                    refresh_status_display();
                    show_prompt_mode();
                    return true;
                }
                const auto capture_path = paths_.temp_dir() / "live-preview.jpg";
                std::string encode_error;
                if (!platform::camera::save_rgb565_jpeg(capture_path,
                                                        live_preview_frame_,
                                                        live_preview_width_,
                                                        live_preview_height_,
                                                        encode_error)) {
                    action_status_ = "Failed to prepare capture: " + encode_error;
                    refresh_status_display();
                    show_prompt_mode();
                    return true;
                }
                action_status_ = "Generating... please wait";
                refresh_status_display();
                return generate_image(capture_path);
            }

            if (confirm_action_ == ConfirmAction::DeleteGalleryImage) {
                if (pending_confirm_source_path_.empty()) {
                    action_status_ = "No image selected";
                    refresh_status_display();
                    open_gallery(gallery_kind_);
                    return true;
                }

                std::error_code delete_error;
                const bool removed = std::filesystem::remove(pending_confirm_source_path_, delete_error);
                if (removed && !delete_error) {
                    platform::image_metadata::remove(pending_confirm_source_path_);
                }
                if (!removed || delete_error) {
                    LOG_WARN("failed to delete gallery image {}: {}",
                             pending_confirm_source_path_.string(),
                             delete_error ? delete_error.message() : "file was not removed");
                }
                if (!selected_source_path_.empty() && selected_source_path_ == pending_confirm_source_path_) {
                    selected_source_path_.clear();
                }
                if (!preview_path_.empty() && preview_path_ == pending_confirm_source_path_.string()) {
                    preview_path_.clear();
                }
                pending_confirm_source_path_.clear();
                confirm_action_ = ConfirmAction::None;
                action_status_.clear();
                open_gallery(gallery_kind_);
                return true;
            }
        }

        if (key == LV_KEY_ESC) {
            const auto action = confirm_action_;
            pending_confirm_source_path_.clear();
            confirm_action_ = ConfirmAction::None;
            action_status_.clear();
            refresh_status_display();
            if (action == ConfirmAction::GameStartPhoto) {
                game_capture_mode_ = false;
                show_prompt_mode();
                const auto callback = game_capture_cancel_callback_;
                if (callback) {
                    callback();
                }
                return true;
            }
            if (action == ConfirmAction::DeleteGalleryImage) {
                open_gallery(gallery_kind_);
                return true;
            }
            show_prompt_mode();
            return true;
        }

        if (is_no_key(key)) {
            const auto action = confirm_action_;
            if (action == ConfirmAction::GameStartPhoto) {
                pending_confirm_source_path_.clear();
                confirm_action_ = ConfirmAction::None;
                game_capture_mode_ = true;
                action_status_.clear();
                show_preview_mode();
                (void) capture_live_preview_frame();
                return true;
            }
            if (action == ConfirmAction::Capture) {
                if (!save_preview_frame_to_gallery()) {
                    LOG_WARN("failed to save live preview frame to gallery");
                }
                pending_confirm_source_path_.clear();
                confirm_action_ = ConfirmAction::None;
                action_status_.clear();
                refresh_status_display();
                show_preview_mode();
                if (!capture_live_preview_frame()) {
                    LOG_WARN("live preview did not restart after saving frame");
                }
                return true;
            }

            pending_confirm_source_path_.clear();
            confirm_action_ = ConfirmAction::None;
            action_status_.clear();
            refresh_status_display();
            if (action == ConfirmAction::DeleteGalleryImage) {
                open_gallery(gallery_kind_);
                return true;
            }
            show_prompt_mode();
            return true;
        }

        return true;
    }

    if (mode_ == ScreenMode::Preview) {
        if (key == LV_KEY_LEFT || key == LV_KEY_RIGHT) {
            cycle_camera_filter(key == LV_KEY_RIGHT ? 1 : -1);
            return true;
        }

        if (key == LV_KEY_ESC) {
            const bool was_game_capture = game_capture_mode_;
            confirm_action_ = ConfirmAction::None;
            game_capture_mode_ = false;
            action_status_.clear();
            show_prompt_mode();
            if (was_game_capture) {
                const auto callback = game_capture_cancel_callback_;
                if (callback) {
                    callback();
                }
            }
            return true;
        }

        if (key == LV_KEY_ENTER || key == '\r' || key == '\n') {
            if (live_preview_frame_.empty() || live_preview_width_ <= 0 || live_preview_height_ <= 0) {
                action_status_ = "Preview not ready";
                refresh_status_display();
                return true;
            }
            confirm_action_ = game_capture_mode_ ? ConfirmAction::GameStartPhoto
                                                 : ConfirmAction::Capture;
            if (game_capture_mode_) {
                action_status_.clear();
            }
            show_capture_confirm_mode();
            return true;
        }

        if (key == LV_KEY_BACKSPACE || key == LV_KEY_DEL || key == 8u || is_printable_key(key)) {
            confirm_action_ = ConfirmAction::None;
            action_status_.clear();
            show_prompt_mode();
            if (is_printable_key(key)) {
                return handle_key(key, false);
            }
            return true;
        }

        return false;
    }

    if (focus_ == FocusTarget::Settings) {
        if (key == LV_KEY_ESC || key == LV_KEY_DOWN) {
            focus_ = FocusTarget::Prompt;
            refresh_focus_display();
            return true;
        }

        if (key == LV_KEY_LEFT) {
            focus_ = FocusTarget::Galleries;
            refresh_focus_display();
            return true;
        }

        if (key == LV_KEY_RIGHT) {
            focus_ = FocusTarget::Capture;
            refresh_focus_display();
            return true;
        }

        if (key == LV_KEY_ENTER || key == '\r' || key == '\n') {
            open_settings();
            return true;
        }

        return false;
    }

    if (focus_ == FocusTarget::Capture) {
        if (key == LV_KEY_ESC || key == LV_KEY_DOWN) {
            focus_ = FocusTarget::Prompt;
            refresh_focus_display();
            return true;
        }

        if (key == LV_KEY_LEFT) {
            focus_ = FocusTarget::Settings;
            refresh_focus_display();
            return true;
        }

        if (key == LV_KEY_RIGHT) {
            focus_ = FocusTarget::Chat;
            refresh_focus_display();
            return true;
        }

        if (key == LV_KEY_ENTER || key == '\r' || key == '\n') {
            return capture_photo();
        }

        if (is_printable_key(key)) {
            focus_ = FocusTarget::Prompt;
            refresh_focus_display();
        }
        else {
            return false;
        }
    }

    if (focus_ == FocusTarget::Galleries) {
        if (key == LV_KEY_ENTER || key == '\r' || key == '\n') {
            open_galleries_menu();
            return true;
        }
        if (key == LV_KEY_ESC || key == LV_KEY_DOWN) {
            focus_ = FocusTarget::Prompt;
            refresh_focus_display();
            return true;
        }
        if (key == LV_KEY_LEFT) {
            focus_ = falcon_button_ ? FocusTarget::Falcon : FocusTarget::AutoBot;
            refresh_focus_display();
            return true;
        }
        if (key == LV_KEY_RIGHT) {
            focus_ = FocusTarget::Settings;
            refresh_focus_display();
            return true;
        }
        return false;
    }

    if (focus_ == FocusTarget::Chat) {
        if (key == LV_KEY_ENTER || key == '\r' || key == '\n') {
            view_model().show_chat_page();
            return true;
        }
        if (key == LV_KEY_ESC || key == LV_KEY_DOWN) {
            focus_ = FocusTarget::Prompt;
            refresh_focus_display();
            return true;
        }
        if (key == LV_KEY_LEFT) {
            focus_ = FocusTarget::Capture;
            refresh_focus_display();
            return true;
        }
        if (key == LV_KEY_RIGHT) {
            focus_ = FocusTarget::AutoBot;
            refresh_focus_display();
            return true;
        }
        return false;
    }

    if (focus_ == FocusTarget::AutoBot) {
        if (key == LV_KEY_ENTER || key == '\r' || key == '\n') {
            view_model().show_autobot_page();
            return true;
        }
        if (key == LV_KEY_ESC || key == LV_KEY_DOWN) {
            focus_ = FocusTarget::Prompt;
            refresh_focus_display();
            return true;
        }
        if (key == LV_KEY_LEFT) {
            focus_ = FocusTarget::Chat;
            refresh_focus_display();
            return true;
        }
        if (key == LV_KEY_RIGHT) {
            focus_ = falcon_button_ ? FocusTarget::Falcon : FocusTarget::Galleries;
            refresh_focus_display();
            return true;
        }
        return false;
    }

    if (focus_ == FocusTarget::Falcon) {
        if (key == LV_KEY_ENTER || key == '\r' || key == '\n') {
            view_model().show_falcon_page();
            return true;
        }
        if (key == LV_KEY_ESC || key == LV_KEY_DOWN) {
            focus_ = FocusTarget::Prompt;
            refresh_focus_display();
            return true;
        }
        if (key == LV_KEY_LEFT) {
            focus_ = FocusTarget::AutoBot;
            refresh_focus_display();
            return true;
        }
        if (key == LV_KEY_RIGHT) {
            focus_ = FocusTarget::Galleries;
            refresh_focus_display();
            return true;
        }
        return false;
    }

    if (focus_ == FocusTarget::Prompt) {
        if (key == LV_KEY_UP) {
            focus_ = last_toolbar_focus_;
            refresh_focus_display();
            return true;
        }
    }

    if (key == LV_KEY_ENTER || key == '\r' || key == '\n') {
        if (selected_source_path_.empty()) {
            return generate_image();
        }
        pending_confirm_source_path_ = selected_source_path_;
        confirm_action_ = ConfirmAction::GenerateFromSelection;
        show_capture_confirm_mode();
        return true;
    }

    if (key == LV_KEY_BACKSPACE || key == LV_KEY_DEL || key == 8u) {
        if (!prompt_buffer_.empty()) {
            prompt_buffer_.pop_back();
            refresh_prompt_display();
            action_status_.clear();
            refresh_status_display();
        }
        return true;
    }

    if (!is_printable_key(key)) {
        return false;
    }

    if (focus_ != FocusTarget::Prompt) {
        focus_ = FocusTarget::Prompt;
        refresh_focus_display();
    }

    if (prompt_buffer_.size() < kMaxPromptLength) {
        prompt_buffer_.push_back(static_cast<char>(key));
        refresh_prompt_display();
        action_status_.clear();
        refresh_status_display();
    }
    return true;
}

bool AppleScreen::voice_ready() const {
    return settings_.voice_mode_enabled && !settings_.gemini_api_key.empty();
}

void AppleScreen::toggle_prompt_dictation() {
    if (voice_recording_) {
        stop_prompt_dictation_and_transcribe();
    }
    else {
        begin_prompt_dictation();
    }
}

void AppleScreen::begin_prompt_dictation() {
    if (voice_recording_ || voice_transcribing_ || busy_) {
        return;
    }
    if (mode_ != ScreenMode::Prompt) {
        return;
    }
    if (!settings_.voice_mode_enabled) {
        action_status_ = "Enable Voice mode in Settings";
        refresh_status_display();
        return;
    }
    if (settings_.gemini_api_key.empty()) {
        action_status_ = "Set Gemini API key in Settings";
        refresh_status_display();
        return;
    }

    app::stop_voice_playback();
    pending_voice_audio_path_ = (paths_.temp_dir() / "prompt-voice-input.wav").string();
    std::string error;
    if (!app::start_voice_recording(pending_voice_audio_path_, error)) {
        action_status_ = error.empty() ? "Recorder failed to start" : error;
        refresh_status_display();
        return;
    }
    voice_recording_ = true;
    action_status_ = "Recording... Fn+P to stop";
    refresh_status_display();
}

void AppleScreen::stop_prompt_dictation_and_transcribe() {
    if (!voice_recording_) {
        return;
    }
    std::string stop_error;
    app::stop_voice_recording(stop_error);
    voice_recording_ = false;
    if (!stop_error.empty()) {
        action_status_ = stop_error;
        refresh_status_display();
        return;
    }
    std::error_code filesystem_error;
    const auto size = std::filesystem::file_size(pending_voice_audio_path_, filesystem_error);
    if (filesystem_error || size < 44) {
        action_status_ = "No speech recorded";
        refresh_status_display();
        return;
    }
    if (!voice_ready()) {
        action_status_ = "Set Gemini API key in Settings";
        refresh_status_display();
        return;
    }

    voice_transcribing_ = true;
    action_status_ = "Transcribing...";
    refresh_status_display();

    auto state = std::make_shared<TranscribeState>();
    transcribe_state_ = state;
    const auto api_key = settings_.gemini_api_key;
    const auto path = pending_voice_audio_path_;
    const auto temp_dir = paths_.temp_dir();
    std::thread([state, api_key, path, temp_dir]() {
        auto result = app::transcribe_voice_audio(api_key, path, temp_dir);
        std::lock_guard<std::mutex> lock(state->mutex);
        state->result = std::move(result);
        state->done = true;
    }).detach();
}

void AppleScreen::voice_timer_cb(lv_timer_t* timer) {
    auto* screen = static_cast<AppleScreen*>(lv_timer_get_user_data(timer));
    if (!screen || !screen->transcribe_state_) {
        return;
    }

    app::VoiceTranscriptionResult transcription;
    bool done = false;
    {
        std::lock_guard<std::mutex> lock(screen->transcribe_state_->mutex);
        done = screen->transcribe_state_->done;
        if (done) {
            transcription = screen->transcribe_state_->result;
        }
    }
    if (!done) {
        return;
    }

    screen->transcribe_state_.reset();
    screen->voice_transcribing_ = false;
    if (!transcription.ok) {
        screen->action_status_ = transcription.message.empty()
                                     ? std::string("Transcription failed.")
                                     : transcription.message;
        screen->refresh_status_display();
        return;
    }

    const auto text = trim_copy(transcription.text);
    if (text.empty()) {
        screen->action_status_ = "No speech recognized";
        screen->refresh_status_display();
        return;
    }
    if (screen->mode_ != ScreenMode::Prompt) {
        return;
    }
    if (!screen->prompt_buffer_.empty()) {
        screen->prompt_buffer_.push_back(' ');
    }
    if (screen->prompt_buffer_.size() < kMaxPromptLength) {
        const auto remaining = kMaxPromptLength - screen->prompt_buffer_.size();
        screen->prompt_buffer_.append(text, 0, std::min(remaining, text.size()));
    }
    screen->focus_ = FocusTarget::Prompt;
    screen->action_status_ = "Voice input added";
    screen->refresh_prompt_display();
    screen->refresh_focus_display();
    screen->refresh_status_display();
}

void AppleScreen::refresh_prompt_display() {
    if (!prompt_textarea_) {
        return;
    }

    lv_textarea_set_text(prompt_textarea_, prompt_buffer_.c_str());
    lv_textarea_set_cursor_pos(prompt_textarea_, LV_TEXTAREA_CURSOR_LAST);
}

void AppleScreen::refresh_filter_label() {
    if (!filter_label_) {
        return;
    }

    const auto filter = app::image_filter_from_id(settings_.camera_filter);
    const std::string text = std::string("<  ") + std::string(app::image_filter_label(filter)) + "  >";
    lv_label_set_text(filter_label_, text.c_str());
}

void AppleScreen::cycle_camera_filter(int direction) {
    const auto current = app::image_filter_from_id(settings_.camera_filter);
    const auto next = app::step_image_filter(current, direction);
    settings_.camera_filter = std::string(app::image_filter_id(next));

    std::string error;
    if (!settings_.save(paths_.settings_file(), error)) {
        LOG_WARN("could not save camera filter: {}", error);
    }

    refresh_filter_label();
    if (mode_ == ScreenMode::Preview) {
        capture_live_preview_frame();
    }
}

void AppleScreen::refresh_status_display() {
    const std::string compact_meta = "M:" + compact_model_label() + " • S:" + compact_personality_label();
    if (action_status_.empty()) {
        view_model().set_header_status(compact_meta.c_str());
    }
    else {
        view_model().set_header_status(action_status_.c_str());
    }
}

void AppleScreen::refresh_focus_display() {
    if (mode_ == ScreenMode::Gallery) {
        if (prompt_textarea_) {
            lv_obj_remove_state(prompt_textarea_, LV_STATE_FOCUSED);
        }
        if (galleries_button_) {
            lv_obj_remove_state(galleries_button_, LV_STATE_FOCUSED);
        }
        if (autobot_button_) {
            lv_obj_remove_state(autobot_button_, LV_STATE_FOCUSED);
        }
        if (settings_button_) {
            lv_obj_remove_state(settings_button_, LV_STATE_FOCUSED);
        }
        if (capture_button_) {
            lv_obj_remove_state(capture_button_, LV_STATE_FOCUSED);
        }
        if (chat_button_) {
            lv_obj_remove_state(chat_button_, LV_STATE_FOCUSED);
        }
        if (falcon_button_) {
            lv_obj_remove_state(falcon_button_, LV_STATE_FOCUSED);
        }
        const auto palette = view::palette(view_model().is_dark_mode());
        if (prompt_card_) {
            lv_obj_set_style_border_width(prompt_card_, 1, 0);
            lv_obj_set_style_border_color(prompt_card_, palette.border, 0);
        }
        if (galleries_button_) {
            lv_obj_set_style_border_width(galleries_button_, 1, 0);
            lv_obj_set_style_border_color(galleries_button_, palette.border, 0);
            lv_obj_set_style_border_opa(galleries_button_, LV_OPA_40, 0);
        }
        if (autobot_button_) {
            lv_obj_set_style_border_width(autobot_button_, 1, 0);
            lv_obj_set_style_border_color(autobot_button_, palette.border, 0);
            lv_obj_set_style_border_opa(autobot_button_, LV_OPA_40, 0);
        }
        if (settings_button_) {
            lv_obj_set_style_border_width(settings_button_, 1, 0);
            lv_obj_set_style_border_color(settings_button_, palette.border, 0);
            lv_obj_set_style_border_opa(settings_button_, LV_OPA_40, 0);
        }
        if (capture_button_) {
            lv_obj_set_style_border_width(capture_button_, 1, 0);
            lv_obj_set_style_border_color(capture_button_, palette.border, 0);
            lv_obj_set_style_border_opa(capture_button_, LV_OPA_40, 0);
        }
        if (chat_button_) {
            lv_obj_set_style_border_width(chat_button_, 1, 0);
            lv_obj_set_style_border_color(chat_button_, palette.border, 0);
            lv_obj_set_style_border_opa(chat_button_, LV_OPA_40, 0);
        }
        if (falcon_button_) {
            lv_obj_set_style_border_width(falcon_button_, 1, 0);
            lv_obj_set_style_border_color(falcon_button_, palette.border, 0);
            lv_obj_set_style_border_opa(falcon_button_, LV_OPA_40, 0);
        }
        return;
    }

    if (focus_ != FocusTarget::Prompt) {
        last_toolbar_focus_ = focus_;
    }

    if (prompt_textarea_) {
        if (focus_ == FocusTarget::Prompt) {
            lv_obj_add_state(prompt_textarea_, LV_STATE_FOCUSED);
        }
        else {
            lv_obj_remove_state(prompt_textarea_, LV_STATE_FOCUSED);
        }
    }

    if (galleries_button_) {
        if (focus_ == FocusTarget::Galleries) {
            lv_obj_add_state(galleries_button_, LV_STATE_FOCUSED);
        }
        else {
            lv_obj_remove_state(galleries_button_, LV_STATE_FOCUSED);
        }
    }

    if (autobot_button_) {
        if (focus_ == FocusTarget::AutoBot) {
            lv_obj_add_state(autobot_button_, LV_STATE_FOCUSED);
        }
        else {
            lv_obj_remove_state(autobot_button_, LV_STATE_FOCUSED);
        }
    }

    if (settings_button_) {
        if (focus_ == FocusTarget::Settings) {
            lv_obj_add_state(settings_button_, LV_STATE_FOCUSED);
        }
        else {
            lv_obj_remove_state(settings_button_, LV_STATE_FOCUSED);
        }
    }

    if (capture_button_) {
        if (focus_ == FocusTarget::Capture) {
            lv_obj_add_state(capture_button_, LV_STATE_FOCUSED);
        }
        else {
            lv_obj_remove_state(capture_button_, LV_STATE_FOCUSED);
        }
    }

    if (chat_button_) {
        if (focus_ == FocusTarget::Chat) {
            lv_obj_add_state(chat_button_, LV_STATE_FOCUSED);
        }
        else {
            lv_obj_remove_state(chat_button_, LV_STATE_FOCUSED);
        }
    }

    if (falcon_button_) {
        if (focus_ == FocusTarget::Falcon) {
            lv_obj_add_state(falcon_button_, LV_STATE_FOCUSED);
        }
        else {
            lv_obj_remove_state(falcon_button_, LV_STATE_FOCUSED);
        }
    }

    const auto palette = view::palette(view_model().is_dark_mode());
    if (prompt_card_) {
        lv_obj_set_style_border_width(prompt_card_, focus_ == FocusTarget::Prompt ? 2 : 1, 0);
        lv_obj_set_style_border_color(prompt_card_, focus_ == FocusTarget::Prompt ? palette.primary : palette.border, 0);
    }
    if (galleries_button_) {
        lv_obj_set_style_border_width(galleries_button_, focus_ == FocusTarget::Galleries ? 2 : 1, 0);
        lv_obj_set_style_border_color(galleries_button_, focus_ == FocusTarget::Galleries ? palette.primary : palette.border, 0);
        lv_obj_set_style_border_opa(galleries_button_, focus_ == FocusTarget::Galleries ? LV_OPA_COVER : LV_OPA_40, 0);
    }
    if (autobot_button_) {
        lv_obj_set_style_border_width(autobot_button_, focus_ == FocusTarget::AutoBot ? 2 : 1, 0);
        lv_obj_set_style_border_color(autobot_button_, focus_ == FocusTarget::AutoBot ? palette.primary : palette.border, 0);
        lv_obj_set_style_border_opa(autobot_button_, focus_ == FocusTarget::AutoBot ? LV_OPA_COVER : LV_OPA_40, 0);
    }
    if (settings_button_) {
        lv_obj_set_style_border_width(settings_button_, focus_ == FocusTarget::Settings ? 2 : 1, 0);
        lv_obj_set_style_border_color(settings_button_, focus_ == FocusTarget::Settings ? palette.primary : palette.border, 0);
        lv_obj_set_style_border_opa(settings_button_, focus_ == FocusTarget::Settings ? LV_OPA_COVER : LV_OPA_40, 0);
    }
    if (capture_button_) {
        lv_obj_set_style_border_width(capture_button_, focus_ == FocusTarget::Capture ? 2 : 1, 0);
        lv_obj_set_style_border_color(capture_button_, focus_ == FocusTarget::Capture ? palette.primary : palette.border, 0);
        lv_obj_set_style_border_opa(capture_button_, focus_ == FocusTarget::Capture ? LV_OPA_COVER : LV_OPA_40, 0);
    }
    if (chat_button_) {
        lv_obj_set_style_border_width(chat_button_, focus_ == FocusTarget::Chat ? 2 : 1, 0);
        lv_obj_set_style_border_color(chat_button_, focus_ == FocusTarget::Chat ? palette.primary : palette.border, 0);
        lv_obj_set_style_border_opa(chat_button_, focus_ == FocusTarget::Chat ? LV_OPA_COVER : LV_OPA_40, 0);
    }
    if (falcon_button_) {
        lv_obj_set_style_border_width(falcon_button_, focus_ == FocusTarget::Falcon ? 2 : 1, 0);
        lv_obj_set_style_border_color(falcon_button_, focus_ == FocusTarget::Falcon ? palette.primary : palette.border, 0);
        lv_obj_set_style_border_opa(falcon_button_, focus_ == FocusTarget::Falcon ? LV_OPA_COVER : LV_OPA_40, 0);
    }
}

void AppleScreen::clear_prompt() {
    prompt_buffer_.clear();
    refresh_prompt_display();
    action_status_.clear();
    refresh_status_display();
}

void AppleScreen::show_prompt_mode() {
    const bool had_live_preview =
        live_preview_active_ || mode_ == ScreenMode::Preview || mode_ == ScreenMode::CaptureConfirm;
    mode_ = ScreenMode::Prompt;
    view_model().set_camera_capture_active(false);
    if (preview_session_) {
        preview_session_->stop();
    }
    live_preview_frame_.clear();
    live_preview_width_ = 0;
    live_preview_height_ = 0;
    live_preview_active_ = false;
    reload_settings_from_disk();
    update_preview_refresh_timer_period();
    refresh_latest_preview_from_storage(had_live_preview);
    hide_gallery_overlays();
    if (gallery_card_) {
        lv_obj_add_flag(gallery_card_, LV_OBJ_FLAG_HIDDEN);
    }
    if (preview_card_) {
        lv_obj_set_size(preview_card_, LV_PCT(100), LV_PCT(100));
        lv_obj_remove_flag(preview_card_, LV_OBJ_FLAG_HIDDEN);
    }
    if (preview_image_) {
        if (preview_path_.empty()) {
            lv_obj_add_flag(preview_image_, LV_OBJ_FLAG_HIDDEN);
        }
        else {
            lv_obj_remove_flag(preview_image_, LV_OBJ_FLAG_HIDDEN);
        }
    }
    if (preview_hint_label_) {
        if (preview_path_.empty()) {
            lv_obj_remove_flag(preview_hint_label_, LV_OBJ_FLAG_HIDDEN);
        }
        else {
            lv_obj_add_flag(preview_hint_label_, LV_OBJ_FLAG_HIDDEN);
        }
    }
    if (prompt_card_) {
        lv_obj_remove_flag(prompt_card_, LV_OBJ_FLAG_HIDDEN);
    }
    if (toolbar_row_) {
        lv_obj_remove_flag(toolbar_row_, LV_OBJ_FLAG_HIDDEN);
    }
    if (filter_label_) {
        lv_obj_add_flag(filter_label_, LV_OBJ_FLAG_HIDDEN);
    }
    if (confirm_label_) {
        lv_obj_add_flag(confirm_label_, LV_OBJ_FLAG_HIDDEN);
    }
    focus_ = FocusTarget::Prompt;
    refresh_focus_display();
    refresh_status_display();
    publish_sync_state();
}

void AppleScreen::show_preview_mode() {
    mode_ = ScreenMode::Preview;
    view_model().set_camera_capture_active(true);
    reload_settings_from_disk();
    update_preview_refresh_timer_period();
    if (preview_session_) {
        std::string start_error;
        if (!preview_session_->running() && !preview_session_->start(start_error)) {
            action_status_ = start_error.empty() ? "Camera preview failed" : "Camera preview failed: " + start_error;
            refresh_status_display();
            show_prompt_mode();
            return;
        }
    }
    if (preview_card_) {
        lv_obj_set_size(preview_card_, LV_PCT(100), LV_PCT(100));
        lv_obj_clear_flag(preview_card_, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_remove_flag(preview_card_, LV_OBJ_FLAG_HIDDEN);
    }
    if (preview_image_) {
        if (live_preview_frame_.empty()) {
            lv_obj_add_flag(preview_image_, LV_OBJ_FLAG_HIDDEN);
        }
        else {
            lv_obj_remove_flag(preview_image_, LV_OBJ_FLAG_HIDDEN);
        }
    }
    if (preview_hint_label_) {
        if (live_preview_frame_.empty()) {
            lv_label_set_text(preview_hint_label_, "Starting live preview...");
            lv_obj_remove_flag(preview_hint_label_, LV_OBJ_FLAG_HIDDEN);
        }
        else {
            lv_obj_add_flag(preview_hint_label_, LV_OBJ_FLAG_HIDDEN);
        }
    }
    if (prompt_card_) {
        lv_obj_add_flag(prompt_card_, LV_OBJ_FLAG_HIDDEN);
    }
    if (toolbar_row_) {
        lv_obj_add_flag(toolbar_row_, LV_OBJ_FLAG_HIDDEN);
    }
    refresh_filter_label();
    if (filter_label_) {
        lv_obj_remove_flag(filter_label_, LV_OBJ_FLAG_HIDDEN);
    }
    if (confirm_label_) {
        lv_obj_add_flag(confirm_label_, LV_OBJ_FLAG_HIDDEN);
    }
    refresh_focus_display();
    refresh_status_display();
    publish_sync_state();
}

void AppleScreen::show_capture_confirm_mode() {
    mode_ = ScreenMode::CaptureConfirm;
    view_model().set_camera_capture_active(confirm_action_ == ConfirmAction::Capture);
    if (preview_card_) {
        lv_obj_set_size(preview_card_, LV_PCT(100), LV_PCT(100));
        lv_obj_clear_flag(preview_card_, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_remove_flag(preview_card_, LV_OBJ_FLAG_HIDDEN);
    }
    if (prompt_card_) {
        lv_obj_add_flag(prompt_card_, LV_OBJ_FLAG_HIDDEN);
    }
    if (toolbar_row_) {
        lv_obj_add_flag(toolbar_row_, LV_OBJ_FLAG_HIDDEN);
    }
    if (gallery_card_) {
        lv_obj_add_flag(gallery_card_, LV_OBJ_FLAG_HIDDEN);
    }
    if (filter_label_) {
        lv_obj_add_flag(filter_label_, LV_OBJ_FLAG_HIDDEN);
    }
    if (confirm_label_) {
        const char* label_text = "Confirm? Y / N";
        if (confirm_action_ == ConfirmAction::GenerateFromSelection) {
            label_text = "Y = edit image   G = new image   N = cancel";
            action_status_ = "Edit image or new?";
        }
        else if (confirm_action_ == ConfirmAction::Capture) {
            label_text = "Y = generate   N = save";
            action_status_ = "Press Y to generate or N to save";
        }
        else if (confirm_action_ == ConfirmAction::DeleteGalleryImage) {
            label_text = "Delete selected image? Y / N";
            action_status_ = "Press Y to delete or N to cancel";
        }
        else if (confirm_action_ == ConfirmAction::GameStartPhoto) {
            label_text = "Use this photo? Y = use   N = retake   Esc = cancel";
            action_status_ = "Use this photo?";
        }
        lv_label_set_text(confirm_label_, label_text);
        lv_obj_remove_flag(confirm_label_, LV_OBJ_FLAG_HIDDEN);
    }
    focus_ = FocusTarget::Prompt;
    refresh_focus_display();
    refresh_status_display();
    publish_sync_state();
}

bool AppleScreen::generate_image(const std::optional<std::filesystem::path>& source_image_path) {
    if (busy_) {
        return false;
    }

    const auto provider = app::Settings::provider_from_setting(settings_.generation_provider);
    const auto provider_name = std::string(app::provider_label(provider));
    const auto& api_key = provider == app::GenerationProvider::OpenAI
                              ? settings_.openai_api_key
                              : (provider == app::GenerationProvider::Meta ? settings_.meta_api_key
                                                                           : settings_.gemini_api_key);
    const auto& model = provider == app::GenerationProvider::OpenAI
                            ? settings_.openai_model
                            : (provider == app::GenerationProvider::Meta ? settings_.meta_model
                                                                         : settings_.gemini_model);

    if (api_key.empty()) {
        action_status_ = "Set the " + provider_name + " API key in settings first";
        refresh_status_display();
        return false;
    }

    if (!source_image_path && !settings_.allow_text_only_generation) {
        action_status_ = "Text-only disabled";
        refresh_status_display();
        return false;
    }

    busy_ = true;
    const std::string prompt = app::build_prompt_for_settings(settings_, prompt_buffer_);

    action_status_ = "Generating... please wait";
    show_generating_overlay("Generating image...\nPlease wait");

    const auto output_prefix = provider == app::GenerationProvider::OpenAI
                                   ? "openai-image"
                                   : (provider == app::GenerationProvider::Meta ? "meta-image"
                                                                                : "gemini-image");
    const auto output_path = paths_.build_output_path(output_prefix, ".jpg");
    const auto result = provider == app::GenerationProvider::OpenAI
                            ? app::generate_openai_image_request(api_key,
                                                                 model,
                                                                 prompt,
                                                                 output_path,
                                                                 paths_.temp_dir(),
                                                                 source_image_path)
                            : (provider == app::GenerationProvider::Meta
                                   ? app::generate_meta_image_request(api_key,
                                                                     model,
                                                                     prompt,
                                                                     output_path,
                                                                     paths_.temp_dir(),
                                                                     source_image_path)
                                   : app::generate_gemini_image_request(api_key,
                                                                        model,
                                                                        prompt,
                                                                        output_path,
                                                                        paths_.temp_dir(),
                                                                        source_image_path));
    busy_ = false;
    hide_generating_overlay();
    if (!result.ok) {
        action_status_ = result.message.empty() ? (provider_name + " image request failed") : result.message;
        pending_confirm_source_path_.clear();
        confirm_action_ = ConfirmAction::None;
        refresh_status_display();
        show_prompt_mode();
        LOG_WARN("{} image generation failed for {} / {}: {}",
                 provider_name,
                 model,
                 settings_.default_personality,
                 result.message);
        return false;
    }

    platform::image_metadata::ImageMetadata metadata;
    metadata.prompt = prompt_buffer_;
    metadata.full_prompt = prompt;
    metadata.provider = std::string(app::provider_to_string(provider));
    metadata.model = model;
    metadata.preset_id = settings_.default_personality;
    if (app::Settings::is_custom_personality(settings_.default_personality)) {
        metadata.preset_label = "Custom";
    }
    else if (const auto* preset = app::find_prompt_preset(settings_.default_personality)) {
        metadata.preset_label = std::string(preset->label);
    }
    else {
        metadata.preset_label = settings_.default_personality;
    }
    if (source_image_path) {
        metadata.source_filename = source_image_path->filename().string();
        if (source_image_path->parent_path() == paths_.camera_dir()) {
            metadata.source = "camera";
        }
        else if (source_image_path->parent_path() == paths_.generated_dir()) {
            metadata.source = "generated";
        }
        else if (source_image_path->parent_path() == paths_.uploads_dir()) {
            metadata.source = "uploads";
        }
    }
    metadata.created_at = platform::image_metadata::current_utc_timestamp();
    std::string metadata_error;
    if (!platform::image_metadata::save(result.image_path, metadata, metadata_error)) {
        LOG_WARN("could not save image metadata for {}: {}", result.image_path.string(), metadata_error);
    }

    set_preview_image(result.image_path);
    action_status_ = "Saved image";
    pending_confirm_source_path_.clear();
    confirm_action_ = ConfirmAction::None;
    show_prompt_mode();
    LOG_INFO("{} image saved to {} using {} / {}",
             provider_name,
             result.image_path.string(),
             model,
             settings_.default_personality);
    return true;
}

bool AppleScreen::capture_live_preview_frame() {
    if (busy_ || !preview_session_) {
        return false;
    }

    std::vector<uint16_t> frame;
    int width = 0;
    int height = 0;
    if (!preview_session_->copy_frame_rgb565(frame, width, height)) {
        return false;
    }

    const auto filter = app::image_filter_from_id(settings_.camera_filter);
    app::apply_image_filter_rgb565(frame, width, height, filter, ++filter_frame_seed_);
    set_live_preview_frame(frame, width, height);
    return true;
}

bool AppleScreen::save_preview_frame_to_gallery() {
    if (live_preview_frame_.empty() || live_preview_width_ <= 0 || live_preview_height_ <= 0) {
        return false;
    }

    const auto saved_path = paths_.build_capture_path("CAM_", ".jpg");
    std::string encode_error;
    if (!platform::camera::save_rgb565_jpeg(saved_path,
                                            live_preview_frame_,
                                            live_preview_width_,
                                            live_preview_height_,
                                            encode_error)) {
        LOG_WARN("failed to save preview frame {}: {}", saved_path.string(), encode_error);
        return false;
    }

    last_saved_capture_path_ = saved_path;
    set_preview_image(saved_path);
    return true;
}

bool AppleScreen::capture_photo() {
    if (busy_) {
        return false;
    }

    pending_confirm_source_path_.clear();
    confirm_action_ = ConfirmAction::None;
    action_status_.clear();
    refresh_status_display();
    show_preview_mode();
    if (!preview_session_ || !preview_session_->running()) {
        return false;
    }

    if (!capture_live_preview_frame()) {
        action_status_ = "Warming up...";
        refresh_status_display();
        return true;
    }

    action_status_.clear();
    refresh_status_display();
    return true;
}

void AppleScreen::open_settings() {
    view_model().show_butter_page();
}

std::string AppleScreen::compact_model_label() const {
    const auto provider = app::Settings::provider_from_setting(settings_.generation_provider);
    const auto& model = provider == app::GenerationProvider::OpenAI
                            ? settings_.openai_model
                            : (provider == app::GenerationProvider::Meta ? settings_.meta_model
                                                                         : settings_.gemini_model);
    if (const auto* option = app::find_model_option(provider, model)) {
        return abbreviate_words(option->label);
    }
    return abbreviate_words(model);
}

std::string AppleScreen::compact_personality_label() const {
    if (app::Settings::is_custom_personality(settings_.default_personality) && !settings_.custom_personality_prompt.empty()) {
        return abbreviate_words("Custom");
    }
    const auto* preset = app::find_prompt_preset(settings_.default_personality);
    const auto label = preset ? preset->label : settings_.default_personality;
    return abbreviate_words(label);
}

std::string AppleScreen::gallery_title() const {
    return gallery_kind_ == GalleryKind::Ai ? "AI Gallery" : "Photo Gallery";
}

void AppleScreen::show_gallery_mode(GalleryKind kind) {
    open_gallery(kind);
}

void AppleScreen::open_galleries_menu() {
    if (mode_ != ScreenMode::Prompt || busy_ || !gallery_menu_overlay_) {
        return;
    }
    gallery_menu_selection_ = 0;
    gallery_menu_open_ = true;
    lv_obj_move_foreground(gallery_menu_overlay_);
    lv_obj_remove_flag(gallery_menu_overlay_, LV_OBJ_FLAG_HIDDEN);
    refresh_galleries_menu();
}

void AppleScreen::close_galleries_menu() {
    gallery_menu_open_ = false;
    if (gallery_menu_overlay_ && lv_obj_is_valid(gallery_menu_overlay_)) {
        lv_obj_add_flag(gallery_menu_overlay_, LV_OBJ_FLAG_HIDDEN);
    }
}

void AppleScreen::refresh_galleries_menu() {
    if (!gallery_menu_ai_row_ || !gallery_menu_photos_row_) {
        return;
    }
    const auto palette = view::palette(view_model().is_dark_mode());
    const auto style_row = [&](lv_obj_t* row, bool selected) {
        if (!row) {
            return;
        }
        lv_obj_set_style_border_width(row, selected ? 2 : 1, 0);
        lv_obj_set_style_border_color(row, selected ? palette.primary : palette.border, 0);
        lv_obj_set_style_border_opa(row, selected ? LV_OPA_COVER : LV_OPA_40, 0);
    };
    style_row(gallery_menu_ai_row_, gallery_menu_selection_ == 0);
    style_row(gallery_menu_photos_row_, gallery_menu_selection_ == 1);
}

void AppleScreen::activate_gallery_menu_selection() {
    const bool ai = gallery_menu_selection_ == 0;
    close_galleries_menu();
    open_gallery(ai ? GalleryKind::Ai : GalleryKind::Media);
}

void AppleScreen::open_gallery(GalleryKind kind) {
    close_galleries_menu();
    gallery_kind_ = kind;
    mode_ = ScreenMode::Gallery;
    view_model().set_camera_capture_active(false);
    if (preview_card_) {
        lv_obj_add_flag(preview_card_, LV_OBJ_FLAG_HIDDEN);
    }
    if (prompt_card_) {
        lv_obj_add_flag(prompt_card_, LV_OBJ_FLAG_HIDDEN);
    }
    if (toolbar_row_) {
        lv_obj_add_flag(toolbar_row_, LV_OBJ_FLAG_HIDDEN);
    }
    if (filter_label_) {
        lv_obj_add_flag(filter_label_, LV_OBJ_FLAG_HIDDEN);
    }
    if (confirm_label_) {
        lv_obj_add_flag(confirm_label_, LV_OBJ_FLAG_HIDDEN);
    }
    if (gallery_card_) {
        lv_obj_remove_flag(gallery_card_, LV_OBJ_FLAG_HIDDEN);
    }
    refresh_gallery_display();
    focus_ = FocusTarget::Prompt;
    refresh_focus_display();
    show_gallery_overlays();
    publish_sync_state();
}

void AppleScreen::close_gallery_mode() {
    if (mode_ != ScreenMode::Gallery) {
        return;
    }
    show_prompt_mode();
}

void AppleScreen::select_gallery_item(std::size_t index) {
    if (index >= gallery_items_.size()) {
        return;
    }

    gallery_selected_index_ = index;
    const auto& item = gallery_items_[index];
    set_preview_image(item.path);
    set_gallery_preview_image(item.path);
    refresh_gallery_status();
}

void AppleScreen::step_gallery_selection(int step) {
    if (gallery_items_.empty()) {
        return;
    }

    const auto size = static_cast<int>(gallery_items_.size());
    auto next = static_cast<int>(gallery_selected_index_) + step;
    while (next < 0) {
        next += size;
    }
    while (next >= size) {
        next -= size;
    }
    select_gallery_item(static_cast<std::size_t>(next));
}

void AppleScreen::step_gallery_day(int direction) {
    if (gallery_items_.empty() || gallery_selected_index_ >= gallery_items_.size()) {
        return;
    }
    const auto current_day = gallery_day_key(gallery_items_[gallery_selected_index_].modified_at);
    const auto count = static_cast<int>(gallery_items_.size());
    auto next = static_cast<int>(gallery_selected_index_);
    for (int step = 0; step < count; ++step) {
        next += direction;
        while (next < 0) {
            next += count;
        }
        while (next >= count) {
            next -= count;
        }
        if (gallery_day_key(gallery_items_[static_cast<std::size_t>(next)].modified_at) != current_day) {
            select_gallery_item(static_cast<std::size_t>(next));
            return;
        }
    }
}

void AppleScreen::refresh_gallery_display() {
    gallery_items_.clear();

    const auto collect = [&](const std::filesystem::path& directory, std::string_view source_label) {
        std::error_code directory_error;
        if (!std::filesystem::exists(directory, directory_error) || directory_error) {
            return;
        }

        for (const auto& entry : std::filesystem::directory_iterator(directory, directory_error)) {
            if (directory_error) {
                return;
            }

            std::error_code entry_error;
            if (!entry.is_regular_file(entry_error) || entry_error) {
                continue;
            }

            const auto extension = entry.path().extension().string();
            if (extension != ".jpg" && extension != ".jpeg" && extension != ".png") {
                continue;
            }

            GalleryItem item;
            item.path = entry.path();
            item.source = std::string(source_label);
            item.modified_at = entry.last_write_time(entry_error);
            if (entry_error) {
                item.modified_at = {};
            }
            gallery_items_.push_back(std::move(item));
        }
    };

    if (gallery_kind_ == GalleryKind::Ai) {
        collect(paths_.generated_dir(), "AI");
    }
    else {
        collect(paths_.camera_dir(), "Camera");
        collect(paths_.uploads_dir(), "Upload");
    }

    std::sort(gallery_items_.begin(), gallery_items_.end(), [](const auto& a, const auto& b) {
        return a.modified_at > b.modified_at;
    });

    if (gallery_title_label_) {
        lv_label_set_text(gallery_title_label_, gallery_title().c_str());
    }

    if (gallery_items_.empty()) {
        gallery_selected_index_ = 0;
        if (gallery_preview_hint_label_) {
            lv_label_set_text(gallery_preview_hint_label_, "No images found yet.");
            lv_obj_remove_flag(gallery_preview_hint_label_, LV_OBJ_FLAG_HIDDEN);
        }
        if (gallery_preview_image_) {
            lv_obj_add_flag(gallery_preview_image_, LV_OBJ_FLAG_HIDDEN);
        }
        if (gallery_info_label_) {
            lv_label_set_text(gallery_info_label_, "");
        }
        if (gallery_nav_label_) {
            lv_obj_remove_flag(gallery_nav_label_, LV_OBJ_FLAG_HIDDEN);
        }
        return;
    }

    std::size_t initial_index = 0;
    const std::filesystem::path preferred_path = !selected_source_path_.empty() ? selected_source_path_ : preview_path_;
    for (std::size_t i = 0; i < gallery_items_.size(); ++i) {
        if (gallery_items_[i].path == preferred_path) {
            initial_index = i;
            break;
        }
    }
    gallery_selected_index_ = initial_index;
    select_gallery_item(gallery_selected_index_);
}

void AppleScreen::refresh_gallery_preview() {
    if (gallery_items_.empty() || gallery_selected_index_ >= gallery_items_.size()) {
        return;
    }

    const auto& item = gallery_items_[gallery_selected_index_];
    set_gallery_preview_image(item.path);
    if (gallery_preview_hint_label_) {
        lv_obj_add_flag(gallery_preview_hint_label_, LV_OBJ_FLAG_HIDDEN);
    }
}

void AppleScreen::refresh_gallery_status() {
    if (!gallery_info_label_ || !gallery_nav_label_) {
        return;
    }

    if (gallery_items_.empty()) {
        lv_label_set_text(gallery_info_label_, "");
        lv_obj_remove_flag(gallery_nav_label_, LV_OBJ_FLAG_HIDDEN);
        return;
    }

    const auto index_text = std::to_string(gallery_selected_index_ + 1) + "/" + std::to_string(gallery_items_.size());
    const auto& item = gallery_items_[gallery_selected_index_];
    const std::string info = item.source + " • " + format_gallery_date(item.modified_at) + " • " + index_text;
    lv_label_set_text(gallery_info_label_, info.c_str());
    lv_obj_remove_flag(gallery_nav_label_, LV_OBJ_FLAG_HIDDEN);
}

void AppleScreen::refresh_gallery_buttons() {
    refresh_gallery_status();
}

void AppleScreen::show_gallery_overlays() {
    if (gallery_header_) {
        lv_obj_remove_flag(gallery_header_, LV_OBJ_FLAG_HIDDEN);
    }
    if (gallery_footer_) {
        lv_obj_remove_flag(gallery_footer_, LV_OBJ_FLAG_HIDDEN);
    }
    if (gallery_overlay_timer_) {
        lv_timer_reset(gallery_overlay_timer_);
        lv_timer_resume(gallery_overlay_timer_);
    }
}

void AppleScreen::hide_gallery_overlays() {
    if (gallery_header_) {
        lv_obj_add_flag(gallery_header_, LV_OBJ_FLAG_HIDDEN);
    }
    if (gallery_footer_) {
        lv_obj_add_flag(gallery_footer_, LV_OBJ_FLAG_HIDDEN);
    }
    if (gallery_overlay_timer_) {
        lv_timer_pause(gallery_overlay_timer_);
    }
}

void AppleScreen::gallery_overlay_activity_cb(lv_event_t* event) {
    auto* screen = static_cast<AppleScreen*>(lv_event_get_user_data(event));
    if (!screen || screen->mode_ != ScreenMode::Gallery) {
        return;
    }
    screen->show_gallery_overlays();
}

void AppleScreen::gallery_overlay_timer_cb(lv_timer_t* timer) {
    auto* screen = static_cast<AppleScreen*>(lv_timer_get_user_data(timer));
    if (!screen || screen->mode_ != ScreenMode::Gallery) {
        if (timer) {
            lv_timer_pause(timer);
        }
        return;
    }
    screen->hide_gallery_overlays();
}

void AppleScreen::settings_button_cb(lv_event_t* event) {
    auto* screen = static_cast<AppleScreen*>(lv_event_get_user_data(event));
    if (!screen) {
        return;
    }
    screen->open_settings();
}

void AppleScreen::capture_button_cb(lv_event_t* event) {
    auto* screen = static_cast<AppleScreen*>(lv_event_get_user_data(event));
    if (!screen) {
        return;
    }
    screen->capture_photo();
}

void AppleScreen::galleries_button_cb(lv_event_t* event) {
    auto* screen = static_cast<AppleScreen*>(lv_event_get_user_data(event));
    if (!screen) {
        return;
    }
    screen->open_galleries_menu();
}

void AppleScreen::chat_button_cb(lv_event_t* event) {
    auto* screen = static_cast<AppleScreen*>(lv_event_get_user_data(event));
    if (!screen) {
        return;
    }
    screen->view_model().show_chat_page();
}

void AppleScreen::autobot_button_cb(lv_event_t* event) {
    auto* screen = static_cast<AppleScreen*>(lv_event_get_user_data(event));
    if (!screen) {
        return;
    }
    screen->view_model().show_autobot_page();
}

void AppleScreen::falcon_button_cb(lv_event_t* event) {
    auto* screen = static_cast<AppleScreen*>(lv_event_get_user_data(event));
    if (!screen) {
        return;
    }
    screen->view_model().show_falcon_page();
}

void AppleScreen::gallery_menu_ai_cb(lv_event_t* event) {
    auto* screen = static_cast<AppleScreen*>(lv_event_get_user_data(event));
    if (!screen) {
        return;
    }
    screen->close_galleries_menu();
    screen->open_gallery(GalleryKind::Ai);
}

void AppleScreen::gallery_menu_photos_cb(lv_event_t* event) {
    auto* screen = static_cast<AppleScreen*>(lv_event_get_user_data(event));
    if (!screen) {
        return;
    }
    screen->close_galleries_menu();
    screen->open_gallery(GalleryKind::Media);
}

void AppleScreen::gallery_close_button_cb(lv_event_t* event) {
    auto* screen = static_cast<AppleScreen*>(lv_event_get_user_data(event));
    if (!screen) {
        return;
    }
    screen->close_gallery_mode();
}

void AppleScreen::gallery_item_cb(lv_event_t* event) {
    auto* screen = static_cast<AppleScreen*>(lv_event_get_user_data(event));
    if (!screen) {
        return;
    }

    if (screen->mode_ != ScreenMode::Gallery || screen->gallery_items_.empty()) {
        return;
    }

    screen->select_gallery_item(screen->gallery_selected_index_);
    screen->action_status_ = "Selected image";
    screen->refresh_status_display();
    screen->close_gallery_mode();
}

void AppleScreen::reload_settings_from_disk() {
    if (view_model().current_page() != model::AppPage::Apple) {
        return;
    }

    app::Settings updated = settings_;
    std::string error;
    if (!updated.load(paths_.settings_file(), error)) {
        return;
    }

    const auto previous_interval = settings_.preview_refresh_interval_ms;
    settings_ = std::move(updated);
    if (settings_.preview_refresh_interval_ms != previous_interval) {
        update_preview_refresh_timer_period();
    }
    refresh_status_display();
}

void AppleScreen::update_preview_refresh_timer_period() {
    if (!preview_refresh_timer_) {
        return;
    }

    constexpr std::uint32_t kLivePreviewRefreshMs = 50u;
    constexpr std::uint32_t kPromptRefreshMs       = 2000u;
    const auto interval_ms = mode_ == ScreenMode::Preview ? kLivePreviewRefreshMs : kPromptRefreshMs;
    lv_timer_set_period(preview_refresh_timer_, interval_ms);
}

void AppleScreen::preview_refresh_timer_cb(lv_timer_t* timer) {
    auto* screen = static_cast<AppleScreen*>(lv_timer_get_user_data(timer));
    if (!screen) {
        return;
    }

    if (screen->view_model().current_page() != model::AppPage::Apple) {
        return;
    }

    screen->reload_settings_from_disk();

    if (screen->mode_ == ScreenMode::Preview) {
        screen->capture_live_preview_frame();
        return;
    }

    if (screen->mode_ == ScreenMode::Prompt) {
        screen->refresh_latest_preview_from_storage();
    }
}

void AppleScreen::refresh_latest_preview_from_storage(bool force) {
    if (mode_ != ScreenMode::Prompt) {
        return;
    }

    const auto resolve = [this](std::string_view source_name, std::string_view filename) -> std::optional<std::filesystem::path> {
        if (source_name.empty() || filename.empty()) {
            return std::nullopt;
        }

        std::optional<std::filesystem::path> base;
        if (source_name == "camera") {
            base = paths_.camera_dir();
        }
        else if (source_name == "generated") {
            base = paths_.generated_dir();
        }
        else if (source_name == "uploads") {
            base = paths_.uploads_dir();
        }

        if (!base) {
            return std::nullopt;
        }

        const auto candidate = *base / filename;
        std::error_code exists_error;
        if (!std::filesystem::exists(candidate, exists_error) || exists_error) {
            return std::nullopt;
        }
        return candidate;
    };

    std::optional<std::filesystem::path> latest_path;
    std::filesystem::file_time_type latest_time{};
    bool have_latest = false;

    app::SyncState state;
    std::string state_error;
    if (app::load_sync_state(paths_.state_file(), state, state_error)) {
        if (state.selection_cleared) {
            if (!preview_path_.empty() || !selected_source_path_.empty()) {
                preview_path_.clear();
                selected_source_path_.clear();
                if (preview_image_) {
                    lv_obj_add_flag(preview_image_, LV_OBJ_FLAG_HIDDEN);
                }
                if (preview_hint_label_) {
                    lv_label_set_text(preview_hint_label_, "Latest photo will appear here.");
                    lv_obj_remove_flag(preview_hint_label_, LV_OBJ_FLAG_HIDDEN);
                }
            }
            return;
        }
        if (const auto selected = resolve(state.selected_source, state.selected_filename)) {
            if (force || preview_path_ != selected->string()) {
                set_preview_image(*selected);
            }
            return;
        }
        if (const auto latest = resolve(state.latest_source, state.latest_filename)) {
            if (force || preview_path_ != latest->string()) {
                set_preview_image(*latest);
            }
            return;
        }
    }

    const auto consider_directory = [&](const std::filesystem::path& directory) {
        std::error_code directory_error;
        if (!std::filesystem::exists(directory, directory_error) || directory_error) {
            return;
        }

        for (const auto& entry : std::filesystem::directory_iterator(directory, directory_error)) {
            if (directory_error) {
                return;
            }
            std::error_code entry_error;
            if (!entry.is_regular_file(entry_error) || entry_error) {
                continue;
            }

            const auto extension = entry.path().extension().string();
            if (extension != ".jpg" && extension != ".jpeg" && extension != ".png") {
                continue;
            }

            const auto write_time = entry.last_write_time(entry_error);
            if (entry_error) {
                continue;
            }

            if (!have_latest || write_time > latest_time) {
                latest_time = write_time;
                latest_path = entry.path();
                have_latest = true;
            }
        }
    };

    consider_directory(paths_.camera_dir());
    consider_directory(paths_.generated_dir());
    consider_directory(paths_.uploads_dir());

    if (latest_path) {
        if (force || preview_path_ != latest_path->string()) {
            set_preview_image(*latest_path);
        }
        return;
    }

    if (preview_image_ && preview_hint_label_) {
        preview_path_.clear();
        selected_source_path_.clear();
        lv_label_set_text(preview_hint_label_, "Latest photo will appear here.");
        lv_obj_add_flag(preview_image_, LV_OBJ_FLAG_HIDDEN);
        lv_obj_remove_flag(preview_hint_label_, LV_OBJ_FLAG_HIDDEN);
        publish_sync_state();
    }
}

void AppleScreen::publish_sync_state() {
    app::SyncState state;
    switch (mode_) {
    case ScreenMode::Prompt:
        state.mode = "prompt";
        break;
    case ScreenMode::Preview:
        state.mode = "preview";
        break;
    case ScreenMode::CaptureConfirm:
        state.mode = "capture_confirm";
        break;
    case ScreenMode::Gallery:
        state.mode = "gallery";
        break;
    }

    const auto current_path = !selected_source_path_.empty() ? selected_source_path_ : preview_path_;
    if (!current_path.empty()) {
        const auto source = app::source_key_for_path(paths_, current_path);
        state.latest_source = source;
        state.latest_filename = current_path.filename().string();
        state.selected_source = source;
        state.selected_filename = current_path.filename().string();
    }
    else {
        state.selection_cleared = true;
    }

    state.updated_at_ms = app::current_unix_time_ms();
    std::string error;
    if (!app::save_sync_state(paths_.state_file(), state, error)) {
        LOG_WARN("could not save sync state: {}", error);
    }
}

void AppleScreen::set_preview_image(const std::filesystem::path& image_path) {
    live_preview_active_ = false;
    preview_path_ = image_path.string();
    selected_source_path_ = image_path;

    std::string preview_error;
    if (!load_canvas_preview(image_path,
                             kPreviewCanvasWidth,
                             kPreviewCanvasHeight,
                             preview_canvas_buffer_,
                             preview_image_,
                             preview_hint_label_,
                             preview_error)) {
        LOG_WARN("preview generation failed for {}: {}", image_path.string(), preview_error);
        preview_path_.clear();
        selected_source_path_.clear();
        if (preview_image_) {
            lv_obj_add_flag(preview_image_, LV_OBJ_FLAG_HIDDEN);
        }
        if (preview_hint_label_) {
            lv_obj_remove_flag(preview_hint_label_, LV_OBJ_FLAG_HIDDEN);
        }
        publish_sync_state();
        return;
    }

    if (preview_card_) {
        lv_obj_scroll_to_view_recursive(preview_card_, LV_ANIM_OFF);
    }
    publish_sync_state();
}

void AppleScreen::set_live_preview_frame(const std::vector<uint16_t>& frame, int width, int height) {
    if (!preview_image_ || frame.empty() || width <= 0 || height <= 0) {
        return;
    }

    const std::size_t pixel_count = static_cast<std::size_t>(width) * static_cast<std::size_t>(height);
    if (frame.size() < pixel_count) {
        LOG_WARN("live preview frame size mismatch: {}x{} ({} pixels)", width, height, frame.size());
        return;
    }

    if (preview_canvas_buffer_.size() != kPreviewCanvasBufferSize) {
        preview_canvas_buffer_.assign(kPreviewCanvasBufferSize, 0);
    }

    for (std::size_t i = 0; i < static_cast<std::size_t>(kPreviewCanvasWidth) * static_cast<std::size_t>(kPreviewCanvasHeight); ++i) {
        const std::size_t offset = i * 4U;
        preview_canvas_buffer_[offset + 0] = 0;
        preview_canvas_buffer_[offset + 1] = 0;
        preview_canvas_buffer_[offset + 2] = 0;
        preview_canvas_buffer_[offset + 3] = 0xFFu;
    }

    const double scale = std::min(static_cast<double>(kPreviewCanvasWidth) / static_cast<double>(width),
                                  static_cast<double>(kPreviewCanvasHeight) / static_cast<double>(height));
    const int dst_width = std::clamp(static_cast<int>(std::lround(static_cast<double>(width) * scale)),
                                     1,
                                     kPreviewCanvasWidth);
    const int dst_height = std::clamp(static_cast<int>(std::lround(static_cast<double>(height) * scale)),
                                      1,
                                      kPreviewCanvasHeight);
    const int dst_x = (kPreviewCanvasWidth - dst_width) / 2;
    const int dst_y = (kPreviewCanvasHeight - dst_height) / 2;

    for (int dy = 0; dy < dst_height; ++dy) {
        const int src_y = std::min(height - 1, (dy * height) / dst_height);
        for (int dx = 0; dx < dst_width; ++dx) {
            const int src_x = std::min(width - 1, (dx * width) / dst_width);
            const uint16_t pixel = frame[static_cast<std::size_t>(src_y) * static_cast<std::size_t>(width) + static_cast<std::size_t>(src_x)];
            const uint8_t r = static_cast<uint8_t>(((pixel >> 11) & 0x1F) << 3);
            const uint8_t g = static_cast<uint8_t>(((pixel >> 5) & 0x3F) << 2);
            const uint8_t b = static_cast<uint8_t>((pixel & 0x1F) << 3);
            const std::size_t offset =
                (static_cast<std::size_t>(dst_y + dy) * static_cast<std::size_t>(kPreviewCanvasWidth) +
                 static_cast<std::size_t>(dst_x + dx)) *
                4U;
            preview_canvas_buffer_[offset + 0] = b;
            preview_canvas_buffer_[offset + 1] = g;
            preview_canvas_buffer_[offset + 2] = r;
            preview_canvas_buffer_[offset + 3] = 0xFFu;
        }
    }

    live_preview_frame_   = frame;
    live_preview_width_   = width;
    live_preview_height_  = height;
    live_preview_active_  = true;

    if (preview_hint_label_) {
        lv_obj_add_flag(preview_hint_label_, LV_OBJ_FLAG_HIDDEN);
    }
    if (preview_image_) {
        lv_obj_remove_flag(preview_image_, LV_OBJ_FLAG_HIDDEN);
        lv_obj_invalidate(preview_image_);
    }
    if (preview_card_) {
        lv_obj_scroll_to_view_recursive(preview_card_, LV_ANIM_OFF);
    }
}

void AppleScreen::set_gallery_preview_image(const std::filesystem::path& image_path) {
    gallery_preview_path_ = image_path.string();

    std::string preview_error;
    if (!load_canvas_preview(image_path,
                             kGalleryCanvasWidth,
                             kGalleryCanvasHeight,
                             gallery_canvas_buffer_,
                             gallery_preview_image_,
                             gallery_preview_hint_label_,
                             preview_error)) {
        LOG_WARN("gallery preview generation failed for {}: {}", image_path.string(), preview_error);
        gallery_preview_path_.clear();
        if (gallery_preview_image_) {
            lv_obj_add_flag(gallery_preview_image_, LV_OBJ_FLAG_HIDDEN);
        }
        if (gallery_preview_hint_label_) {
            lv_obj_remove_flag(gallery_preview_hint_label_, LV_OBJ_FLAG_HIDDEN);
        }
        return;
    }

    if (gallery_preview_card_) {
        lv_obj_scroll_to_view_recursive(gallery_preview_card_, LV_ANIM_OFF);
    }
}

std::string AppleScreen::to_lvgl_path(const std::filesystem::path& path) {
    return std::string("A:") + path.generic_string();
}

bool AppleScreen::is_printable_key(uint32_t key) {
    return key >= 32 && key <= 126;
}

} // namespace screen
