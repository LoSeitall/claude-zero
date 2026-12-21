/*
 * Claude Zero
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include "base_screen.h"

namespace screen {

class SettingsScreen : public BaseScreen {
public:
    SettingsScreen(viewmodel::BaseViewModel& view_model, app::AssetManager& assets);

    bool handle_key(uint32_t key, bool long_pressed) override;

protected:
    void build_content(lv_obj_t* content) override;

private:
    static constexpr int kRowCount = 10;

    void rebuild_rows();
    void refresh_selection();
    void adjust(int delta);
    void persist();
    void apply_log_level();

    int focus_{0};
    lv_obj_t* list_{nullptr};
    lv_obj_t* rows_[kRowCount]{};
    lv_obj_t* values_[kRowCount]{};
};

} // namespace screen
