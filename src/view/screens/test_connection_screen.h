/*
 * Claude Zero
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include "base_screen.h"
#include "provider_client.h"

#include <array>
#include <atomic>
#include <thread>

namespace screen {

class TestConnectionScreen : public BaseScreen {
public:
    TestConnectionScreen(viewmodel::BaseViewModel& view_model, app::AssetManager& assets);
    ~TestConnectionScreen() override;

    bool handle_key(uint32_t key, bool long_pressed) override;

protected:
    void build_content(lv_obj_t* content) override;

private:
    void start_test();
    void refresh();
    void finish();

    static void timer_cb(lv_timer_t* timer);

    struct CheckRow {
        lv_obj_t* root{nullptr};
        lv_obj_t* icon{nullptr};
        lv_obj_t* label{nullptr};
        lv_obj_t* value{nullptr};
    };

    std::array<CheckRow, 4> rows_{};
    lv_obj_t* title_{nullptr};
    lv_obj_t* subtitle_{nullptr};
    lv_obj_t* latency_{nullptr};
    lv_obj_t* actions_{nullptr};
    lv_obj_t* error_{nullptr};
    lv_timer_t* timer_{nullptr};
    int step_{0};
    int probe_step_{0};
    int ticks_{0};
    bool failed_{false};
    bool done_{false};
    std::thread worker_;
    std::atomic<bool> cancel_{false};
    std::atomic<bool> worker_done_{false};
    net::ConnectionTest result_;
};

} // namespace screen
