/*
 * Claude Zero
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include "base_screen.h"

#include <atomic>
#include <mutex>
#include <string>
#include <thread>

namespace screen {

class ClaudeCodeScreen : public BaseScreen {
public:
    ClaudeCodeScreen(viewmodel::BaseViewModel& view_model, app::AssetManager& assets);
    ~ClaudeCodeScreen() override;

    bool handle_key(uint32_t key, bool long_pressed) override;

protected:
    void build_content(lv_obj_t* content) override;

private:
    static constexpr int kRowCount = 7;

    void rebuild_form();
    void commit_active();
    void move_focus(int delta);
    void save();
    void start_test();
    void stop_test();
    static void test_timer_cb(lv_timer_t* timer);

    int focus_{0};
    bool dirty_{false};
    bool test_running_{false};
    bool test_done_{false};
    bool test_ok_{false};
    std::string test_status_{"按 Enter 检测"};
    model::ClaudeCodeConfig working_;
    lv_obj_t* form_{nullptr};
    lv_obj_t* input_{nullptr};
    lv_obj_t* note_{nullptr};
    lv_timer_t* test_timer_{nullptr};
    std::thread test_thread_;
    std::mutex test_mutex_;
    std::atomic<bool> test_cancel_{false};
};

} // namespace screen
