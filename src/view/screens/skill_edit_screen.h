/*
 * Claude Zero
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include "base_screen.h"

namespace screen {

class SkillEditScreen : public BaseScreen {
public:
    SkillEditScreen(viewmodel::BaseViewModel& view_model, app::AssetManager& assets);
    ~SkillEditScreen() override;

    bool handle_key(uint32_t key, bool long_pressed) override;

protected:
    void build_content(lv_obj_t* content) override;

private:
    static constexpr int kRowCount = 4;

    void rebuild_form();
    void commit_active();
    void move_focus(int delta);
    bool save();
    void open_discard_confirm();
    void close_discard_confirm();
    void discard_changes();

    int focus_{0};
    bool dirty_{false};
    bool has_original_{false};
    model::SkillConfig original_;
    lv_obj_t* form_{nullptr};
    lv_obj_t* input_{nullptr};
    lv_obj_t* note_{nullptr};
    lv_obj_t* discard_confirm_{nullptr};
};

} // namespace screen
