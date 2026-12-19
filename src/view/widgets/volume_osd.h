/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include "base_widget.h"

#include <cstdint>

namespace app {
class AssetManager;
}

namespace view::widgets {

class VolumeOsd : public BaseWidgets {
public:
    VolumeOsd(lv_obj_t* parent, app::AssetManager& assets);
    ~VolumeOsd() override;

    void build() override;
    void show(int percent, bool muted, uint32_t safety_hide_ms = 3000);
    void schedule_hide(uint32_t delay_ms = 500);
    void hide();
    bool visible() const;

private:
    void arm_hide_timer(uint32_t delay_ms);
    static void hide_timer_cb(lv_timer_t* timer);

    app::AssetManager& assets_;
    lv_obj_t* label_{nullptr};
    lv_obj_t* track_{nullptr};
    lv_obj_t* fill_{nullptr};
    lv_timer_t* hide_timer_{nullptr};
};

} // namespace view::widgets
