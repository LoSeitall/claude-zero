/*
 * Claude Zero
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include "base_screen.h"

#include <vector>

namespace screen {

class SkillListScreen : public BaseScreen {
public:
    SkillListScreen(viewmodel::BaseViewModel& view_model, app::AssetManager& assets);

    bool handle_key(uint32_t key, bool long_pressed) override;

protected:
    void build_content(lv_obj_t* content) override;

private:
    struct Row {
        int index{0};
        lv_obj_t* root{nullptr};
    };

    void reload_skills(const std::string& select_id);
    void rebuild_rows();
    void add_skill();
    void toggle_selected();
    void open_delete_confirm();
    void close_delete_confirm();
    void confirm_delete();

    lv_obj_t* list_{nullptr};
    lv_obj_t* delete_confirm_{nullptr};
    std::vector<Row> rows_;
};

} // namespace screen
