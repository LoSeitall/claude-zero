/*
 * Claude Zero
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include "base_widget.h"
#include "base_viewmodel.h"

namespace app {
class AssetManager;
}

namespace view::widgets {

class StatusBar : public BaseWidgets {
public:
    StatusBar(lv_obj_t* parent, viewmodel::BaseViewModel& view_model, app::AssetManager& assets);
    ~StatusBar() override;

    void build() override;

private:
    void refresh_time();
    static void refresh_time_cb(lv_timer_t* timer);

    viewmodel::BaseViewModel& view_model_;
    app::AssetManager& assets_;
    lv_obj_t* time_label_{nullptr};
    lv_timer_t* timer_{nullptr};
};

} // namespace view::widgets