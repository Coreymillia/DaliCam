/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#include "base_viewmodel.h"

namespace viewmodel {
namespace {

int page_to_int(model::AppPage page) {
    return static_cast<int>(page);
}

} // namespace

BaseViewModel::BaseViewModel()
    : title_subject_(model_.app_title()),
      greeting_subject_(model_.greeting()),
      dark_mode_subject_(model_.dark_mode()),
      current_page_subject_(page_to_int(model_.current_page())),
      header_status_subject_(""),
      counter_subject_(0),
      bold_text_subject_(false),
      info_visible_subject_(false),
      quit_requested_subject_(false),
      read_mode_subject_(false),
      chat_font_size_subject_(0),
      chat_color_theme_subject_(0) {}

BaseViewModel::~BaseViewModel() = default;

lv_subject_t* BaseViewModel::title_subject() {
    return title_subject_.native();
}

lv_subject_t* BaseViewModel::greeting_subject() {
    return greeting_subject_.native();
}

lv_subject_t* BaseViewModel::dark_mode_subject() {
    return dark_mode_subject_.native();
}

lv_subject_t* BaseViewModel::current_page_subject() {
    return current_page_subject_.native();
}

lv_subject_t* BaseViewModel::header_status_subject() {
    return header_status_subject_.native();
}

lv_subject_t* BaseViewModel::counter_subject() {
    return counter_subject_.native();
}

lv_subject_t* BaseViewModel::bold_text_subject() {
    return bold_text_subject_.native();
}

lv_subject_t* BaseViewModel::info_visible_subject() {
    return info_visible_subject_.native();
}

lv_subject_t* BaseViewModel::quit_requested_subject() {
    return quit_requested_subject_.native();
}

lv_subject_t* BaseViewModel::read_mode_subject() {
    return read_mode_subject_.native();
}

lv_subject_t* BaseViewModel::chat_font_size_subject() {
    return chat_font_size_subject_.native();
}

lv_subject_t* BaseViewModel::chat_color_theme_subject() {
    return chat_color_theme_subject_.native();
}

bool BaseViewModel::is_dark_mode() const {
    return model_.dark_mode();
}

bool BaseViewModel::is_read_mode() const {
    return read_mode_subject_.value();
}

void BaseViewModel::set_read_mode(bool enabled) {
    read_mode_subject_.set(enabled);
}

void BaseViewModel::toggle_read_mode() {
    read_mode_subject_.toggle();
}

int BaseViewModel::chat_font_size() const {
    return chat_font_size_subject_.value();
}

void BaseViewModel::set_chat_font_size(int index) {
    const int clamped = index < 0 ? 0 : (index > 2 ? 2 : index);
    chat_font_size_subject_.set(clamped);
}

int BaseViewModel::chat_color_theme() const {
    return chat_color_theme_subject_.value();
}

void BaseViewModel::set_chat_color_theme(int index) {
    const int clamped = index < 0 ? 0 : (index > 3 ? 3 : index);
    chat_color_theme_subject_.set(clamped);
}

void BaseViewModel::set_dark_mode(bool enabled) {
    model_.set_dark_mode(enabled);
    publish_all();
}

void BaseViewModel::toggle_dark_mode() {
    model_.toggle_dark_mode();
    publish_all();
}

void BaseViewModel::set_header_status(const char* text) {
    header_status_subject_.set(text ? text : "");
}

model::AppPage BaseViewModel::current_page() const {
    return model_.current_page();
}

bool BaseViewModel::camera_capture_active() const {
    return model_.camera_capture_active();
}

void BaseViewModel::set_camera_capture_active(bool active) {
    model_.set_camera_capture_active(active);
}

void BaseViewModel::show_apple_page() {
    model_.set_current_page(model::AppPage::Apple);
    publish_all();
}

void BaseViewModel::show_butter_page() {
    model_.set_current_page(model::AppPage::Butter);
    publish_all();
}

void BaseViewModel::show_chat_page() {
    model_.set_current_page(model::AppPage::Chat);
    publish_all();
}

void BaseViewModel::show_game_page() {
    model_.set_current_page(model::AppPage::Game);
    publish_all();
}

void BaseViewModel::show_word_game_page() {
    model_.set_current_page(model::AppPage::WordGame);
    publish_all();
}

void BaseViewModel::show_falcon_page() {
    model_.set_current_page(model::AppPage::Falcon);
    publish_all();
}

void BaseViewModel::show_autobot_page() {
    model_.set_current_page(model::AppPage::AutoBot);
    publish_all();
}

void BaseViewModel::show_page(model::AppPage page) {
    model_.set_current_page(page);
    publish_all();
}

void BaseViewModel::toggle_page() {
    model_.toggle_page();
    publish_all();
}

void BaseViewModel::increment_counter() {
    counter_subject_.set(counter_subject_.value() + 1);
}

void BaseViewModel::decrement_counter() {
    const auto next = counter_subject_.value() - 1;
    counter_subject_.set(next < 0 ? 0 : next);
}

void BaseViewModel::toggle_bold_text() {
    bold_text_subject_.toggle();
}

void BaseViewModel::toggle_info() {
    info_visible_subject_.toggle();
}

void BaseViewModel::request_quit() {
    quit_requested_subject_.set(true);
}

void BaseViewModel::publish_all() {
    title_subject_.set(model_.app_title());
    greeting_subject_.set(model_.greeting());
    dark_mode_subject_.set(model_.dark_mode());
    current_page_subject_.set(page_to_int(model_.current_page()));
}

} // namespace viewmodel
