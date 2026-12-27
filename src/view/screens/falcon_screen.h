/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include "base_screen.h"
#include "falcon_client.h"

#include <atomic>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace app {
class Paths;
}

namespace screen {

class FalconScreen : public BaseScreen {
public:
    FalconScreen(viewmodel::BaseViewModel& view_model_ref,
                 app::AssetManager& assets,
                 const app::Paths& paths);
    ~FalconScreen() override;

    bool handle_key(uint32_t key, bool long_pressed) override;

private:
    struct WorkerState;

    void build_content(lv_obj_t* content) override;
    void refresh_header();
    void refresh_messages();
    void refresh_input();
    void refresh_buttons();
    void begin_send();
    void finish_send(const app::FalconCompletionResult& result);
    void clear_chat();
    void set_status(std::string status);
    static bool is_printable_key(uint32_t key);
    static void back_button_cb(lv_event_t* event);
    static void clear_button_cb(lv_event_t* event);
    static void send_button_cb(lv_event_t* event);
    static void worker_timer_cb(lv_timer_t* timer);

    const app::Paths& paths_;
    std::string input_buffer_;
    std::string status_text_;
    std::string pending_message_;
    std::string rendered_partial_;
    std::vector<app::ChatTurn> messages_;
    bool busy_{false};
    std::shared_ptr<WorkerState> worker_state_;
    std::shared_ptr<std::atomic_bool> cancelled_;
    lv_obj_t* back_button_{nullptr};
    lv_obj_t* clear_button_{nullptr};
    lv_obj_t* header_label_{nullptr};
    lv_obj_t* messages_panel_{nullptr};
    lv_obj_t* input_textarea_{nullptr};
    lv_obj_t* send_button_{nullptr};
    lv_obj_t* send_label_{nullptr};
    lv_timer_t* worker_timer_{nullptr};
};

} // namespace screen
