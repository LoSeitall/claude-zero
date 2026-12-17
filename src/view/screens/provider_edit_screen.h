/*
 * Claude Zero
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include "base_screen.h"

namespace screen {

class ProviderEditScreen : public BaseScreen {
public:
    ProviderEditScreen(viewmodel::BaseViewModel& view_model, app::AssetManager& assets);
    ~ProviderEditScreen() override;

    bool handle_key(uint32_t key, bool long_pressed) override;

protected:
    void build_content(lv_obj_t* content) override;

private:
    void rebuild_form();
    void commit_active();
    void move_focus(int delta);
    bool save();
    void open_discard_confirm();
    void close_discard_confirm();

    int focus_{0};
    bool dirty_{false};
    bool has_original_{false};
    model::ProviderProfile original_;
    lv_obj_t* form_{nullptr};
    lv_obj_t* input_{nullptr};
    lv_obj_t* discard_confirm_{nullptr};
};

} // namespace screen