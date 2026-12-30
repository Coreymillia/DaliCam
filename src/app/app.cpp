/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#include "app.h"

#include "application_config.h"
#include "asset_manager.h"
#include "falcon_client.h"
#include "help_popup.h"
#include "logger.h"
#include "linux_input.h"
#include "paths.h"
#include "pixeljoy_client.h"
#include "prompt_presets.h"
#include "screenshot_service.h"
#include "screen_manager.h"
#include "screensaver.h"
#include "settings.h"
#include "storage.h"
#include "webui_server.h"
#include "base_viewmodel.h"
#include "theme.h"
#include "toast.h"
#include "voice_client.h"
#include "volume_osd.h"
#include "webui_qr_popup.h"

#include <cstdlib>
#include <filesystem>
#include <memory>
#include <string>

#if !USE_DESKTOP
#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <sys/file.h>
#include <unistd.h>
#endif

#if USE_DESKTOP
#include "desktop_simulator_frame.h"
#endif

#if !USE_DESKTOP
#if APP_USE_DRM
#include "src/drivers/display/drm/lv_linux_drm.h"
#else
#include "src/drivers/display/fb/lv_linux_fbdev.h"
#endif
#endif

#ifndef APP_FRAMEBUFFER_DEVICE
#define APP_FRAMEBUFFER_DEVICE "/dev/fb0"
#endif

#ifndef APP_DRM_DEVICE
#define APP_DRM_DEVICE "/dev/dri/card0"
#endif

#ifndef APP_DRM_CONNECTOR_ID
#define APP_DRM_CONNECTOR_ID -1
#endif

#ifndef APP_CONFIG_FILE
#define APP_CONFIG_FILE "dalicam.conf"
#endif

namespace app {
namespace {

#if !USE_DESKTOP
class SingleInstanceLock {
public:
    ~SingleInstanceLock() {
        if (fd_ >= 0) {
            close(fd_);
        }
    }

    bool acquire(const std::string& path, std::string& error) {
        error.clear();
        fd_ = open(path.c_str(), O_CREAT | O_RDWR | O_CLOEXEC, 0666);
        if (fd_ < 0) {
            error = std::strerror(errno);
            return false;
        }
        if (flock(fd_, LOCK_EX | LOCK_NB) != 0) {
            error = errno == EWOULDBLOCK ? "already running" : std::strerror(errno);
            close(fd_);
            fd_ = -1;
            return false;
        }
        return true;
    }

private:
    int fd_{-1};
};
#endif

void quit_requested_observer(lv_observer_t* observer, lv_subject_t* subject) {
    auto* running = static_cast<bool*>(lv_observer_get_user_data(observer));
    if (running && lv_subject_get_int(subject)) {
        *running = false;
    }
}

struct DarkModePersistence {
    std::string config_path;
    bool last_dark_mode;
};

std::string writable_config_path() {
#if USE_DESKTOP
    return APP_CONFIG_FILE;
#else
    if (const char* xdg_config_home = std::getenv("XDG_CONFIG_HOME")) {
        const std::filesystem::path root(xdg_config_home);
        if (!root.empty() && root.is_absolute()) {
            return (root / "dalicam" / "dalicam.conf").string();
        }
    }
    if (const char* home = std::getenv("HOME")) {
        const std::filesystem::path root(home);
        if (!root.empty() && root.is_absolute()) {
            return (root / ".config" / "dalicam" / "dalicam.conf").string();
        }
    }
    return APP_CONFIG_FILE;
#endif
}

void persist_dark_mode_observer(lv_observer_t* observer, lv_subject_t* subject) {
    auto* persistence = static_cast<DarkModePersistence*>(lv_observer_get_user_data(observer));
    if (!persistence) {
        return;
    }
    const bool dark_mode = lv_subject_get_int(subject) != 0;
    if (dark_mode == persistence->last_dark_mode) {
        return;
    }
    persistence->last_dark_mode = dark_mode;

    ApplicationConfig config;
    config.dark_mode = dark_mode;
    std::string error;
    if (save_application_config(persistence->config_path, config, error)) {
        LOG_INFO("saved config: {} (dark_mode={})",
                 persistence->config_path,
                 config.dark_mode ? "yes" : "no");
    } else {
        LOG_WARN("failed to save config {}: {}", persistence->config_path, error);
    }
}

class ShortcutController {
public:
    ShortcutController(viewmodel::BaseViewModel& view_model,
                      ScreenManager& screen_manager,
                      AssetManager& assets,
                      Screensaver& screensaver,
                      Settings& settings,
                      const std::filesystem::path& settings_file)
        : view_model_(view_model),
          screen_manager_(screen_manager),
          screensaver_(screensaver),
          settings_(settings),
          settings_file_(settings_file),
          toast_(std::make_unique<view::widgets::Toast>(lv_layer_top(), view_model, assets)),
          help_popup_(std::make_unique<view::widgets::HelpPopup>(lv_layer_top(), view_model, assets)),
          webui_qr_popup_(std::make_unique<view::widgets::WebUiQrPopup>(
              lv_layer_top(), view_model, assets, settings_file)),
          volume_osd_(std::make_unique<view::widgets::VolumeOsd>(lv_layer_top(), assets)) {
        toast_->build();
        help_popup_->build();
        webui_qr_popup_->build();
        volume_osd_->build();
        platform::set_global_key_listener(global_key_listener, this);
        platform::set_key_release_listener(key_release_listener, this);
    }

    ~ShortcutController() {
        platform::clear_key_release_listener(key_release_listener, this);
        platform::clear_global_key_listener(global_key_listener, this);
    }

private:
    void adjust_chat_font(int delta) {
        toast_->hide();
        if (help_popup_->visible()) {
            help_popup_->hide();
        }
        if (webui_qr_popup_->visible()) {
            webui_qr_popup_->hide();
        }
        const int current = view_model_.chat_font_size();
        int next = current + delta;
        if (next < 0) {
            next = 0;
        }
        else if (next >= static_cast<int>(Settings::kChatFontSizeCount)) {
            next = static_cast<int>(Settings::kChatFontSizeCount) - 1;
        }
        const auto label_for = [](int index) -> const char* {
            switch (index) {
                case 1: return "Medium";
                case 2: return "Large";
                default: return "Small";
            }
        };
        if (next == current) {
            toast_->show(std::string("Chat text: ") + label_for(current) +
                             (delta < 0 ? " (min)" : " (max)"),
                         view::widgets::ToastTone::Default,
                         1600);
            return;
        }
        view_model_.set_chat_font_size(next);
        settings_.chat_font_size = std::string(
            Settings::chat_font_size_id(static_cast<std::size_t>(next)));
        std::string save_error;
        if (!settings_.save(settings_file_, save_error)) {
            toast_->show("Chat font save failed",
                         view::widgets::ToastTone::Warning,
                         2600);
            return;
        }
        toast_->show(std::string("Chat text: ") + label_for(next),
                     view::widgets::ToastTone::Default,
                     1600);
    }

    void toggle_read_mode() {
        toast_->hide();
        if (help_popup_->visible()) {
            help_popup_->hide();
        }
        if (webui_qr_popup_->visible()) {
            webui_qr_popup_->hide();
        }
        const bool next = !view_model_.is_read_mode();
        view_model_.set_read_mode(next);
        settings_.read_mode_enabled = next;
        if (next) {
            screensaver_.wake();
        }
        std::string save_error;
        if (!settings_.save(settings_file_, save_error)) {
            toast_->show("READ mode save failed",
                         view::widgets::ToastTone::Warning,
                         2600);
            return;
        }
        toast_->show(next ? "READ mode on" : "READ mode off",
                     next ? view::widgets::ToastTone::Success : view::widgets::ToastTone::Default,
                     1800);
    }

    bool handle_key(uint32_t key, bool long_pressed) {
        if (key == platform::kKeyVolumeUp || key == platform::kKeyVolumeDown) {
            if (!long_pressed) {
                (void) adjust_system_volume(key == platform::kKeyVolumeUp ? 1 : -1);
                int percent = 0;
                bool muted = false;
                if (get_system_volume(percent, muted)) {
                    volume_osd_->show(percent, muted, 3000);
                }
            }
            return true;
        }

        if (key == platform::kKeyReadMode) {
            if (!long_pressed) {
                toggle_read_mode();
            }
            return true;
        }

        if (key == platform::kKeyChatFontSmaller || key == platform::kKeyChatFontLarger) {
            if (screensaver_.active()) {
                screensaver_.wake();
            }
            if (!long_pressed) {
                adjust_chat_font(key == platform::kKeyChatFontLarger ? 1 : -1);
            }
            return true;
        }

        if (screensaver_.active()) {
            if (key == platform::kKeyScreensaver && long_pressed) {
                return true;
            }
            screensaver_.wake();
            return true;
        }
        screensaver_.notify_activity();

        if (key == platform::kKeyScreensaver) {
            if (!long_pressed) {
                toast_->hide();
                if (help_popup_->visible()) {
                    help_popup_->hide();
                }
                if (webui_qr_popup_->visible()) {
                    webui_qr_popup_->hide();
                }
                if (view_model_.is_read_mode()) {
                    toast_->show("Screensaver off in READ mode",
                                 view::widgets::ToastTone::Warning,
                                 2200);
                }
                else if (!screensaver_.enabled()) {
                    toast_->show("Screensaver is off",
                                 view::widgets::ToastTone::Warning,
                                 2200);
                }
                else if (!screensaver_.start()) {
                    toast_->show("Screensaver unavailable",
                                 view::widgets::ToastTone::Warning,
                                 2200);
                }
            }
            return true;
        }

        if (key == platform::kKeyChatbot || key == platform::kKeySettings ||
            key == platform::kKeyAiGallery || key == platform::kKeyCaptureGallery ||
            key == platform::kKeyGames || key == platform::kKeyWordGames ||
            key == platform::kKeyAutoBot) {
            if (!long_pressed) {
                toast_->hide();
                if (help_popup_->visible()) {
                    help_popup_->hide();
                }
                if (webui_qr_popup_->visible()) {
                    webui_qr_popup_->hide();
                }
                if (key == platform::kKeyChatbot) {
                    view_model_.show_chat_page();
                }
                else if (key == platform::kKeyAutoBot) {
                    view_model_.show_autobot_page();
                }
                else if (key == platform::kKeySettings) {
                    view_model_.show_butter_page();
                }
                else if (key == platform::kKeyGames) {
                    if (view_model_.current_page() != model::AppPage::Game) {
                        view_model_.show_game_page();
                    }
                }
                else if (key == platform::kKeyWordGames) {
                    if (view_model_.current_page() != model::AppPage::WordGame) {
                        view_model_.show_word_game_page();
                    }
                }
                else {
                    view_model_.show_apple_page();
                    screen_manager_.request_gallery(key == platform::kKeyAiGallery);
                }
            }
            return true;
        }

        if (key == platform::kKeyWebUiQr) {
            if (!long_pressed) {
                toast_->hide();
                if (help_popup_->visible()) {
                    help_popup_->hide();
                }
                if (webui_qr_popup_->visible()) {
                    webui_qr_popup_->hide();
                }
                else {
                    webui_qr_popup_->show();
                }
            }
            return true;
        }

        if (webui_qr_popup_->visible()) {
            if ((key == LV_KEY_ESC || key == platform::kKeyWebUiQr) && !long_pressed) {
                webui_qr_popup_->hide();
            }
            return true;
        }

        if (key == platform::kKeyCapture) {
            if (!long_pressed) {
                toast_->hide();
                if (help_popup_->visible()) {
                    help_popup_->hide();
                }
                if (webui_qr_popup_->visible()) {
                    webui_qr_popup_->hide();
                }
                screen_manager_.request_capture();
            }
            return true;
        }

        if (key == platform::kKeyHelp) {
            if (!long_pressed) {
                toast_->hide();
                if (help_popup_->visible()) {
                    help_popup_->hide();
                }
                else {
                    help_popup_->show(view_model_.current_page());
                }
            }
            return true;
        }

        if (help_popup_->visible()) {
            if (key == LV_KEY_ESC && !long_pressed) {
                help_popup_->hide();
            }
            else if (!long_pressed) {
                help_popup_->handle_key(key);
            }
            return true;
        }

        if (screen_manager_.handle_key(key, long_pressed)) {
            return true;
        }

        if (key == platform::kKeyPrintScreen) {
            if (!long_pressed) {
                const auto result = platform::screenshot::capture_active_screen();
                if (result.success) {
                    LOG_INFO("screenshot saved: {}", result.path);
                    toast_->show_highlighted("Saved to ",
                                             result.path,
                                             "",
                                             view::widgets::ToastTone::Success,
                                             5200,
                                             true);
                }
                else {
                    LOG_WARN("screenshot failed: {}", result.error);
                    toast_->show("Screenshot failed: " + result.error,
                                 view::widgets::ToastTone::Error,
                                 3200);
                }
            }
            return true;
        }

        const bool is_escape = key == LV_KEY_ESC;
        const bool is_home_exit_key =
            key == '4' &&
            ((!long_pressed && view_model_.current_page() == model::AppPage::Apple) ||
             (long_pressed && exit_key_pressed_ == key));
        if (!is_escape && !is_home_exit_key) {
            return false;
        }

        if (long_pressed) {
            if (exit_key_pressed_ == key && exit_armed_) {
                toast_->hide();
                view_model_.request_quit();
            }
        }
        else {
            exit_key_pressed_ = key;
            exit_armed_ = view_model_.current_page() == model::AppPage::Apple;
            if (exit_armed_) {
                toast_->show_persistent_highlighted("Hold ",
                                                    "ESC",
                                                    " to exit",
                                                    view::widgets::ToastTone::Warning);
            }
        }
        return true;
    }

    void handle_release(uint32_t key) {
        if (key == platform::kKeyVolumeUp || key == platform::kKeyVolumeDown) {
            if (volume_osd_) {
                volume_osd_->schedule_hide(500);
            }
            return;
        }
        if (key != exit_key_pressed_) {
            return;
        }

        if (exit_armed_) {
            toast_->hide();
        } else if (key == LV_KEY_ESC &&
                   view_model_.current_page() == model::AppPage::Butter) {
            view_model_.show_apple_page();
        }
        exit_key_pressed_ = 0;
        exit_armed_ = false;
    }

    static bool global_key_listener(uint32_t key,
                                    const char*,
                                    bool long_pressed,
                                    void* user_data) {
        auto* controller = static_cast<ShortcutController*>(user_data);
        return controller && controller->handle_key(key, long_pressed);
    }

    static void key_release_listener(uint32_t key, const char*, void* user_data) {
        auto* controller = static_cast<ShortcutController*>(user_data);
        if (controller) {
            controller->handle_release(key);
        }
    }

    viewmodel::BaseViewModel& view_model_;
    ScreenManager& screen_manager_;
    Screensaver& screensaver_;
    Settings& settings_;
    std::filesystem::path settings_file_;
    std::unique_ptr<view::widgets::Toast> toast_;
    std::unique_ptr<view::widgets::HelpPopup> help_popup_;
    std::unique_ptr<view::widgets::WebUiQrPopup> webui_qr_popup_;
    std::unique_ptr<view::widgets::VolumeOsd> volume_osd_;
    uint32_t exit_key_pressed_{0};
    bool exit_armed_{false};
};

#if !USE_DESKTOP
lv_display_t* init_device_display() {
#if APP_USE_DRM
    auto* display = lv_linux_drm_create();
    if (!display) {
        return nullptr;
    }

    if (lv_linux_drm_set_file(display, APP_DRM_DEVICE, APP_DRM_CONNECTOR_ID) != LV_RESULT_OK) {
        lv_display_delete(display);
        return nullptr;
    }

    platform::init_key_input(display);
    return display;
#else
    auto* display = lv_linux_fbdev_create();
    if (!display) {
        return nullptr;
    }

    if (lv_linux_fbdev_set_file(display, APP_FRAMEBUFFER_DEVICE) != LV_RESULT_OK) {
        lv_display_delete(display);
        return nullptr;
    }

    platform::init_key_input(display);
    return display;
#endif
}
#endif

} // namespace

int Application::run() {
    logger::Logger::init();
    logger::Logger::set_tag("dalicam");

#if !USE_DESKTOP
    SingleInstanceLock instance_lock;
    std::string instance_lock_error;
    const std::string instance_lock_path =
        "/tmp/dalicam-" + std::to_string(static_cast<long long>(getuid())) + ".lock";
    if (!instance_lock.acquire(instance_lock_path, instance_lock_error)) {
        LOG_WARN("DaliCam is already running; exiting ({})", instance_lock_error);
        return 0;
    }
#endif

    lv_init();

    AssetManager assets;
    for (const auto& root : assets.roots()) {
        LOG_INFO("asset root: {}", root.string());
    }

    Paths runtime_paths;
    Storage runtime_storage(runtime_paths);
    std::string storage_error;
    if (runtime_storage.prepare(storage_error)) {
        LOG_INFO("runtime storage ready: {}", runtime_paths.root().string());
    } else {
        LOG_WARN("runtime storage not ready at {}: {}", runtime_paths.root().string(), storage_error);
    }

    Settings runtime_settings;
    std::string settings_error;
    if (runtime_settings.load(runtime_paths.settings_file(), settings_error)) {
        LOG_INFO("loaded settings: provider={}, gemini_model={}, openai_model={}, meta_model={}, preset={}, preview_refresh_ms={}, screensaver={}, saver_idle_s={}, text_only={}, save_inputs={}, save_outputs={}",
                 runtime_settings.generation_provider,
                 runtime_settings.gemini_model,
                 runtime_settings.openai_model,
                 runtime_settings.meta_model,
                 runtime_settings.default_personality,
                 runtime_settings.preview_refresh_interval_ms,
                 runtime_settings.screensaver_mode,
                 runtime_settings.screensaver_idle_seconds,
                 runtime_settings.allow_text_only_generation ? "yes" : "no",
                 runtime_settings.save_source_images ? "yes" : "no",
                 runtime_settings.save_generated_images ? "yes" : "no");
    } else {
        std::error_code settings_exists_error;
        const bool settings_exists = std::filesystem::exists(runtime_paths.settings_file(),
                                                            settings_exists_error);
        if (!settings_exists && !settings_exists_error) {
            std::string save_error;
            if (runtime_settings.save(runtime_paths.settings_file(), save_error)) {
                LOG_INFO("created default settings: {}", runtime_paths.settings_file().string());
            } else {
                LOG_WARN("failed to create default settings {}: {}",
                         runtime_paths.settings_file().string(),
                         save_error);
            }
        } else {
            LOG_WARN("failed to load settings {}: {}",
                     runtime_paths.settings_file().string(),
                     settings_error);
        }
    }

    const auto& default_preset = default_prompt_preset();
    LOG_INFO("prompt presets ready: {} available, default={}",
             prompt_presets().size(),
             default_preset.label);

    viewmodel::BaseViewModel view_model;
    view_model.set_read_mode(runtime_settings.read_mode_enabled);
    view_model.set_chat_font_size(
        static_cast<int>(Settings::chat_font_size_index(runtime_settings.chat_font_size)));
    view_model.set_chat_color_theme(
        static_cast<int>(Settings::chat_color_theme_index(runtime_settings.chat_color_theme)));
    const std::string user_config_path = writable_config_path();
    std::string loaded_config_path = APP_CONFIG_FILE;
    if (user_config_path != APP_CONFIG_FILE) {
        std::error_code filesystem_error;
        if (std::filesystem::is_regular_file(user_config_path, filesystem_error)) {
            loaded_config_path = user_config_path;
        }
    }

    ApplicationConfig config;
    std::string config_error;
    if (load_application_config(loaded_config_path, config, config_error)) {
        LOG_INFO("loaded config: {} (dark_mode={})",
                 loaded_config_path,
                 config.dark_mode ? "yes" : "no");
    } else {
        LOG_WARN("failed to load config {}: {}; using defaults", loaded_config_path, config_error);
    }
    view_model.set_dark_mode(true);

#if USE_DESKTOP
    DesktopSimulatorFrame simulator_frame(assets);
    auto* display = simulator_frame.display();
#else
    auto* display = init_device_display();
#endif
    if (!display) {
        LOG_ERROR("failed to initialize display");
        return 1;
    }

    auto* standard_font = assets.load_standard_font(14);
    view::apply_lvgl_theme(display,
                           view_model.is_dark_mode(),
                           standard_font ? standard_font : LV_FONT_DEFAULT);

#if USE_DESKTOP
    simulator_frame.bind_dark_mode(view_model.dark_mode_subject());
#endif

    ScreenManager screen_manager(view_model, assets, runtime_settings, runtime_paths);
    screen_manager.start();
    if (runtime_settings.pixeljoy_enabled) {
        app::send_pixeljoy_current_preview_async(runtime_settings, runtime_paths);
    }

    platform::webui::ImageViewerServer web_ui_server(runtime_paths.camera_dir(),
                                                     runtime_paths.generated_dir(),
                                                     runtime_paths.uploads_dir(),
                                                     runtime_paths.settings_file(),
                                                     runtime_paths.state_file());
    std::string web_ui_error;
    if (web_ui_server.start(web_ui_error)) {
        LOG_INFO("web ui available at http://0.0.0.0:{}", web_ui_server.port());
    } else {
        LOG_WARN("web ui disabled: {}", web_ui_error);
    }

    Screensaver screensaver(view_model, assets, runtime_settings, runtime_paths);
    ShortcutController shortcuts(view_model, screen_manager, assets, screensaver,
                                 runtime_settings, runtime_paths.settings_file());

    DarkModePersistence dark_mode_persistence{user_config_path, view_model.is_dark_mode()};
    auto* dark_mode_observer = lv_subject_add_observer(view_model.dark_mode_subject(),
                                                        persist_dark_mode_observer,
                                                        &dark_mode_persistence);

    bool running = true;
    auto* quit_observer = lv_subject_add_observer(view_model.quit_requested_subject(),
                                                  quit_requested_observer,
                                                  &running);

    LOG_INFO("LVGL app started at {}x{}", lv_display_get_horizontal_resolution(display),
             lv_display_get_vertical_resolution(display));
    while (running
#if USE_DESKTOP
           && simulator_frame.process_events()
#endif
    ) {
        lv_timer_handler();
        lv_delay_ms(5);
    }
    app::stop_pixeljoy_stream();

    if (quit_observer) {
        lv_observer_remove(quit_observer);
    }
    if (dark_mode_observer) {
        lv_observer_remove(dark_mode_observer);
    }
    falcon_stop_server();

    return 0;
}

} // namespace app
