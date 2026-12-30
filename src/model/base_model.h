/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

namespace model {

enum class AppPage {
    Apple  = 0,
    Butter = 1,
    Chat     = 2,
    Game     = 3,
    WordGame = 4,
    Falcon   = 5,
    AutoBot  = 6,
};

class BaseModel {
public:
    const char* app_title() const;
    const char* greeting() const;

    bool dark_mode() const;
    void set_dark_mode(bool enabled);
    void toggle_dark_mode();

    AppPage current_page() const;
    void set_current_page(AppPage page);
    void toggle_page();

    bool camera_capture_active() const;
    void set_camera_capture_active(bool active);

private:
    bool dark_mode_ = false;
    AppPage current_page_ = AppPage::Apple;
    bool camera_capture_active_ = false;
};

} // namespace model
