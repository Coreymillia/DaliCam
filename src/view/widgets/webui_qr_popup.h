/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include "base_widget.h"
#include "base_viewmodel.h"

#include <filesystem>

namespace app {
class AssetManager;
}

namespace view::widgets {

class WebUiQrPopup : public BaseWidgets {
public:
    WebUiQrPopup(lv_obj_t* parent,
                 viewmodel::BaseViewModel& view_model,
                 app::AssetManager& assets,
                 std::filesystem::path settings_file);

    void build() override;
    void show();
    void hide();
    bool visible() const;

private:
    void apply_theme();
    static void backdrop_clicked_cb(lv_event_t* event);
    static void theme_observer_cb(lv_observer_t* observer, lv_subject_t* subject);

    viewmodel::BaseViewModel& view_model_;
    app::AssetManager& assets_;
    std::filesystem::path settings_file_;
    lv_obj_t* panel_{nullptr};
    lv_obj_t* title_label_{nullptr};
    lv_obj_t* close_label_{nullptr};
    lv_obj_t* qr_{nullptr};
    lv_obj_t* url_label_{nullptr};
    lv_obj_t* password_label_{nullptr};
    lv_obj_t* hint_label_{nullptr};
};

} // namespace view::widgets
