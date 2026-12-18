/*
 * Claude Zero
 *
 * SPDX-License-Identifier: MIT
 */

#include "hint_bar.h"

#include "asset_manager.h"
#include "bindings.h"
#include "claude_style.h"
#include "theme.h"

namespace view::widgets {
namespace {

const lv_font_t* load_font(app::AssetManager& assets, uint32_t size, bool bold = false) {
    auto* font = assets.load_standard_font(
        size, bold ? app::StandardFontWeight::Bold : app::StandardFontWeight::Regular);
    return font ? font : claude::fallback_font(size);
}

} // namespace

HintBar::HintBar(lv_obj_t* parent, viewmodel::BaseViewModel& view_model, app::AssetManager& assets)
    : BaseWidgets(parent), view_model_(view_model), assets_(assets) {}

void HintBar::build() {
    if (core_obj_) {
        return;
    }

    core_obj_ = lv_obj_create(parent_);
    claude::strip(core_obj_);
    lv_obj_set_size(core_obj_, view::kScreenWidth, claude::kHintBarHeight);
    lv_obj_align(core_obj_, LV_ALIGN_BOTTOM_MID, 0, 0);
    lv_obj_set_style_bg_color(core_obj_, claude::color(claude::kHintBar), 0);
    lv_obj_set_style_bg_opa(core_obj_, LV_OPA_COVER, 0);
    lv_obj_set_style_border_side(core_obj_, LV_BORDER_SIDE_TOP, 0);
    lv_obj_set_style_border_width(core_obj_, 1, 0);
    lv_obj_set_style_border_color(core_obj_, claude::color(claude::kBorder), 0);
    lv_obj_set_style_pad_hor(core_obj_, 8, 0);

    auto* left = lv_label_create(core_obj_);
    lv_obj_set_style_text_font(left, load_font(assets_, 9), 0);
    lv_obj_set_style_text_color(left, claude::color(claude::kTextDim), 0);
    lv_obj_align(left, LV_ALIGN_LEFT_MID, 0, 0);
    lv_label_set_long_mode(left, LV_LABEL_LONG_DOT);
    lv_obj_set_width(left, 120);
    reactive::bind_label_text(left, view_model_.hint_subject());

    auto* right = lv_label_create(core_obj_);
    lv_obj_set_style_text_font(right, load_font(assets_, 9), 0);
    lv_obj_set_style_text_color(right, claude::color(claude::kTextDim), 0);
    lv_obj_align(right, LV_ALIGN_RIGHT_MID, 0, 0);
    lv_label_set_long_mode(right, LV_LABEL_LONG_DOT);
    lv_obj_set_width(right, 190);
    lv_obj_set_style_text_align(right, LV_TEXT_ALIGN_RIGHT, 0);
    reactive::bind_label_text(right, view_model_.hints_subject());
}

} // namespace view::widgets