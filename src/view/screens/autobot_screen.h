/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include "base_screen.h"
#include "../../app/autobot_engine.h"

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <ctime>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace app {
class Paths;
class Settings;
}

namespace screen {

class AutoBotScreen : public BaseScreen {
public:
    AutoBotScreen(viewmodel::BaseViewModel& view_model_ref,
                  app::AssetManager& assets,
                  app::Settings& settings,
                  const app::Paths& paths);
    ~AutoBotScreen() override;

    bool handle_key(uint32_t key, bool long_pressed) override;

private:
    struct WorkerState {
        std::mutex mutex;
        std::condition_variable cv;
        std::atomic_bool cancelled{false};
        bool has_result{false};
        std::uint64_t generation{0};
        std::time_t next_due{0};
        app::AutoBotGenerationResult result;
        platform::autobot::WeatherCache weather;
    };

    void build_content(lv_obj_t* content) override;
    void start_worker(std::unique_ptr<app::AutoBotEngine> engine);
    void stop_worker();
    void apply_generation_result(const app::AutoBotGenerationResult& result);
    void cycle_mode(int direction);
    void set_mode_index(std::size_t index, bool persist);
    void start_typing(const std::string& text, const std::string& mood);
    void tick_typewriter();
    void refresh_typewriter_display();
    void refresh_scene_frame();
    void refresh_countdown();
    void refresh_mode_ui();
    static std::vector<std::string> split_chunks(const std::string& text, std::size_t max_chars);
    static std::string mode_id_at(std::size_t index);
    static const char* mode_status_label(std::size_t index);
    static bool is_scene_mode(std::size_t index);
    static void timer_cb(lv_timer_t* timer);

    app::Settings& settings_;
    const app::Paths& paths_;
    std::shared_ptr<WorkerState> worker_state_;
    std::size_t mode_index_{0};

    std::string current_thought_;
    std::string current_mood_;
    platform::autobot::WeatherCache weather_;

    std::vector<std::string> chunks_;
    std::size_t chunk_index_{0};
    std::size_t visible_chars_{0};
    bool typing_{false};
    bool typing_complete_{false};
    bool replay_enabled_{false};
    std::uint32_t next_char_ms_{0};
    std::uint32_t hold_until_ms_{0};
    std::uint32_t last_scene_ms_{0};
    std::uint32_t last_countdown_ms_{0};

    std::uint64_t last_generation_seen_{0};
    std::time_t next_due_{0};
    bool has_status_result_{false};
    app::AutoBotGenerationResult::Status last_status_{
        app::AutoBotGenerationResult::Status::SkippedNoKey};

    lv_obj_t* calm_view_{nullptr};
    lv_obj_t* calm_panel_{nullptr};
    lv_obj_t* calm_label_{nullptr};
    lv_obj_t* scene_view_{nullptr};
    lv_obj_t* scene_canvas_{nullptr};
    lv_obj_t* bubble_panel_{nullptr};
    lv_obj_t* bubble_label_{nullptr};
    lv_obj_t* next_label_{nullptr};
    std::vector<std::uint8_t> scene_buffer_;
    lv_timer_t* timer_{nullptr};
};

} // namespace screen
