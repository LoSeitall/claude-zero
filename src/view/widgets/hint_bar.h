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

class HintBar : public BaseWidgets {
public:
    HintBar(lv_obj_t* parent, viewmodel::BaseViewModel& view_model, app::AssetManager& assets);

    void build() override;

private:
    viewmodel::BaseViewModel& view_model_;
    app::AssetManager& assets_;
};

} // namespace view::widgets