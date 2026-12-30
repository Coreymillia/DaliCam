/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#include "screen_manager.h"

#include "adventure_image.h"
#include "apple_screen.h"
#include "butter_screen.h"
#include "autobot_screen.h"
#include "chat_screen.h"
#include "falcon_screen.h"
#include "linux_input.h"
#include "tetris_screen.h"

namespace app {
namespace {

void flush_requested_page_async(void* user_data) {
    auto* manager = static_cast<ScreenManager*>(user_data);
    if (manager) {
        manager->flush_requested_page();
    }
}

void current_page_observer(lv_observer_t* observer, lv_subject_t* subject) {
    auto* manager = static_cast<ScreenManager*>(lv_observer_get_target(observer));
    if (!manager) {
        return;
    }

    manager->request_page(static_cast<model::AppPage>(lv_subject_get_int(subject)));
}

} // namespace

ScreenManager::ScreenManager(viewmodel::BaseViewModel& view_model,
                             AssetManager& assets,
                             Settings& settings,
                             Paths& paths)
    : view_model_(view_model), assets_(assets), settings_(settings), paths_(paths) {}

ScreenManager::~ScreenManager() {
    lv_async_call_cancel(flush_requested_page_async, this);

    if (page_observer_) {
        lv_observer_remove(page_observer_);
        page_observer_ = nullptr;
    }
}

void ScreenManager::start() {
    if (page_observer_) {
        return;
    }

    page_observer_ = lv_subject_add_observer_with_target(view_model_.current_page_subject(),
                                                         current_page_observer,
                                                         this,
                                                         nullptr);
}

void ScreenManager::show_apple_screen() {
    auto apple = std::make_unique<screen::AppleScreen>(
        view_model_,
        assets_,
        settings_,
        paths_,
        [this](const std::filesystem::path& path) {
            pending_game_capture_ = false;
            skip_auto_game_capture_ = false;
            pending_game_capture_source_ =
                app::make_adventure_source_ref("camera", path.filename().string());
            view_model_.show_word_game_page();
        },
        [this]() {
            pending_game_capture_ = false;
            skip_auto_game_capture_ = true;
            pending_game_capture_source_.clear();
            view_model_.show_word_game_page();
        });
    if (pending_game_capture_) {
        apple->start_game_capture();
    }
    load_screen(std::move(apple));
    loaded_page_ = model::AppPage::Apple;
    has_loaded_page_ = true;
}

void ScreenManager::show_butter_screen() {
    load_screen(std::make_unique<screen::ButterScreen>(view_model_, assets_, settings_, paths_));
    loaded_page_ = model::AppPage::Butter;
    has_loaded_page_ = true;
}

void ScreenManager::show_chat_screen() {
    load_screen(std::make_unique<screen::ChatScreen>(view_model_, assets_, settings_, paths_));
    loaded_page_ = model::AppPage::Chat;
    has_loaded_page_ = true;
}

void ScreenManager::show_word_game_screen() {
    std::string initial_source;
    if (!pending_game_capture_source_.empty()) {
        initial_source = std::move(pending_game_capture_source_);
        pending_game_capture_source_.clear();
    }
    const bool allow_auto_capture = !skip_auto_game_capture_;
    skip_auto_game_capture_ = false;
    load_screen(std::make_unique<screen::ChatScreen>(
        view_model_,
        assets_,
        settings_,
        paths_,
        settings_.word_game_preset,
        std::move(initial_source),
        [this]() { request_game_capture(); },
        allow_auto_capture));
    loaded_page_ = model::AppPage::WordGame;
    has_loaded_page_ = true;
}

void ScreenManager::show_falcon_screen() {
    load_screen(std::make_unique<screen::FalconScreen>(view_model_, assets_, paths_));
    loaded_page_ = model::AppPage::Falcon;
    has_loaded_page_ = true;
}

void ScreenManager::show_autobot_screen() {
    load_screen(std::make_unique<screen::AutoBotScreen>(view_model_, assets_, settings_, paths_));
    loaded_page_ = model::AppPage::AutoBot;
    has_loaded_page_ = true;
}

void ScreenManager::show_game_screen() {
    const auto return_page = game_return_page_;
    load_screen(std::make_unique<screen::TetrisScreen>(
        view_model_, assets_, settings_,
        [this, return_page]() { view_model_.show_page(return_page); }));
    loaded_page_ = model::AppPage::Game;
    has_loaded_page_ = true;
}

void ScreenManager::request_page(model::AppPage page) {
    if (page == model::AppPage::Game &&
        (!has_loaded_page_ || loaded_page_ != model::AppPage::Game)) {
        game_return_page_ = has_loaded_page_ ? loaded_page_ : model::AppPage::Apple;
    }
    requested_page_ = page;

    if (page_switch_scheduled_) {
        return;
    }

    page_switch_scheduled_ = lv_async_call(flush_requested_page_async, this) == LV_RESULT_OK;
}

void ScreenManager::request_game_capture() {
    pending_game_capture_ = true;
    pending_game_capture_source_.clear();
    view_model_.show_apple_page();
}

void ScreenManager::request_capture() {
    pending_capture_ = true;
    pending_gallery_ = false;
    if (has_loaded_page_ && loaded_page_ == model::AppPage::Apple && current_screen_) {
        pending_capture_ = false;
        current_screen_->handle_key(platform::kKeyCapture, false);
        return;
    }
    view_model_.show_apple_page();
    request_page(model::AppPage::Apple);
}

void ScreenManager::request_gallery(bool ai_gallery) {
    pending_gallery_ = true;
    pending_gallery_ai_ = ai_gallery;
    pending_capture_ = false;
    if (has_loaded_page_ && loaded_page_ == model::AppPage::Apple && current_screen_) {
        pending_gallery_ = false;
        current_screen_->handle_key(ai_gallery ? platform::kKeyAiGallery
                                               : platform::kKeyCaptureGallery,
                                    false);
        return;
    }
    view_model_.show_apple_page();
    request_page(model::AppPage::Apple);
}

void ScreenManager::flush_requested_page() {
    page_switch_scheduled_ = false;

    const bool requested_chat_page =
        requested_page_ == model::AppPage::Chat || requested_page_ == model::AppPage::WordGame;
    const bool loaded_chat_page =
        has_loaded_page_ &&
        (loaded_page_ == model::AppPage::Chat || loaded_page_ == model::AppPage::WordGame);
    if (requested_chat_page && loaded_chat_page && current_screen_) {
        const bool game_mode = requested_page_ == model::AppPage::WordGame;
        const bool mode_changed = loaded_page_ != requested_page_;
        pending_capture_ = false;
        pending_gallery_ = false;
        if (mode_changed) {
            auto* chat_screen = static_cast<screen::ChatScreen*>(current_screen_.get());
            if (!chat_screen || !chat_screen->switch_to_mode(game_mode, false)) {
                return;
            }
        }
        loaded_page_ = requested_page_;
        return;
    }

    if (has_loaded_page_ && requested_page_ == loaded_page_) {
        if (loaded_page_ == model::AppPage::Apple && current_screen_) {
            if (pending_gallery_) {
                pending_gallery_ = false;
                current_screen_->handle_key(pending_gallery_ai_ ? platform::kKeyAiGallery
                                                                : platform::kKeyCaptureGallery,
                                            false);
            }
            else if (pending_capture_) {
                pending_capture_ = false;
                current_screen_->handle_key(platform::kKeyCapture, false);
            }
        }
        return;
    }

    if (requested_page_ == model::AppPage::Butter) {
        show_butter_screen();
        pending_capture_ = false;
        pending_gallery_ = false;
        return;
    }
    if (requested_page_ == model::AppPage::Chat) {
        show_chat_screen();
        pending_capture_ = false;
        pending_gallery_ = false;
        return;
    }
    if (requested_page_ == model::AppPage::Game) {
        show_game_screen();
        pending_capture_ = false;
        pending_gallery_ = false;
        return;
    }
    if (requested_page_ == model::AppPage::WordGame) {
        show_word_game_screen();
        pending_capture_ = false;
        pending_gallery_ = false;
        return;
    }
    if (requested_page_ == model::AppPage::Falcon) {
        show_falcon_screen();
        pending_capture_ = false;
        pending_gallery_ = false;
        return;
    }
    if (requested_page_ == model::AppPage::AutoBot) {
        show_autobot_screen();
        pending_capture_ = false;
        pending_gallery_ = false;
        return;
    }

    show_apple_screen();
    if (pending_gallery_ && current_screen_) {
        const bool ai_gallery = pending_gallery_ai_;
        pending_gallery_ = false;
        current_screen_->handle_key(ai_gallery ? platform::kKeyAiGallery
                                               : platform::kKeyCaptureGallery,
                                    false);
    }
    else if (pending_capture_ && current_screen_) {
        pending_capture_ = false;
        current_screen_->handle_key(platform::kKeyCapture, false);
    }
}

bool ScreenManager::handle_key(uint32_t key, bool long_pressed) {
    return current_screen_ ? current_screen_->handle_key(key, long_pressed) : false;
}

lv_obj_t* ScreenManager::current_screen() const {
    return current_screen_ ? current_screen_->root() : nullptr;
}

void ScreenManager::load_screen(std::unique_ptr<screen::BaseScreen> next_screen) {
    if (!next_screen || !next_screen->root()) {
        return;
    }

    lv_screen_load(next_screen->root());
    current_screen_ = std::move(next_screen);
}

} // namespace app
