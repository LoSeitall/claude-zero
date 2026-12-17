/*
 * Claude Zero
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include "base_screen.h"

#include <vector>

namespace screen {

class ProviderListScreen : public BaseScreen {
public:
    ProviderListScreen(viewmodel::BaseViewModel& view_model, app::AssetManager& assets);

    bool handle_key(uint32_t key, bool long_pressed) override;

protected:
    void build_content(lv_obj_t* content) override;

private:
    struct Row {
        lv_obj_t* root{nullptr};
        lv_obj_t* dot{nullptr};
        lv_obj_t* current{nullptr};
        int index{0};
    };

    void rebuild_rows();
    void refresh_selection();
    void add_provider();
    void open_delete_confirm();
    void close_delete_confirm();
    void confirm_delete();

    std::vector<Row> rows_;
    lv_obj_t* list_{nullptr};
    lv_obj_t* delete_confirm_{nullptr};
};

} // namespace screen