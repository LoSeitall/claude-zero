/*
 * Claude Zero
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include "base_screen.h"

#include <vector>

namespace screen {

class SessionListScreen : public BaseScreen {
public:
    SessionListScreen(viewmodel::BaseViewModel& view_model, app::AssetManager& assets);

    bool handle_key(uint32_t key, bool long_pressed) override;

protected:
    void build_content(lv_obj_t* content) override;

private:
    struct Row {
        lv_obj_t* root{nullptr};
        lv_obj_t* title{nullptr};
        lv_obj_t* preview{nullptr};
        lv_obj_t* time{nullptr};
        int index{0};
    };

    void rebuild_rows(lv_obj_t* content);
    void refresh_selection();
    void open_delete_confirm();
    void close_delete_confirm();
    void confirm_delete();

    std::vector<Row> rows_;
    lv_obj_t* list_{nullptr};
    lv_obj_t* delete_confirm_{nullptr};
};

} // namespace screen