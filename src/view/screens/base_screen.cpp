/*
 * Claude Zero
 *
 * SPDX-License-Identifier: MIT
 */

#include "base_screen.h"

#include "asset_manager.h"
#include "bindings.h"
#include "claude_style.h"
#include "theme.h"

namespace screen {

namespace claude = view::claude;

namespace {

void assign_keypad_group(lv_group_t* group) {
    for (auto* indev = lv_indev_get_next(nullptr); indev; indev = lv_indev_get_next(indev)) {
        if (lv_indev_get_type(indev) == LV_INDEV_TYPE_KEYPAD) {
            lv_indev_set_group(indev, group);
        }
    }
}

void release_keypad_group(lv_group_t* group) {
    for (auto* indev = lv_indev_get_next(nullptr); indev; indev = lv_indev_get_next(indev)) {
        if (lv_indev_get_type(indev) == LV_INDEV_TYPE_KEYPAD &&
            lv_indev_get_group(indev) == group) {
            lv_indev_set_group(indev, nullptr);
        }
    }
}

} // namespace

BaseScreen::BaseScreen(viewmodel::BaseViewModel& view_model, app::AssetManager& assets)
    : view_model_(view_model), assets_(assets) {}

BaseScreen::~BaseScreen() {
    status_bar_.reset();
    hint_bar_.reset();

    if (root_ && lv_obj_is_valid(root_)) {
        lv_obj_delete(root_);
    }

    if (group_) {
        if (lv_group_get_default() == group_) {
            lv_group_set_default(nullptr);
        }
        release_keypad_group(group_);
        lv_group_delete(group_);
        group_ = nullptr;
    }
}

void BaseScreen::init() {
    if (root_) {
        return;
    }

    root_ = lv_obj_create(nullptr);
    lv_obj_remove_style_all(root_);
    lv_obj_clear_flag(root_, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_size(root_, view::kScreenWidth, view::kScreenHeight);
    lv_obj_set_style_bg_color(root_, claude::color(claude::kBackground), 0);
    lv_obj_set_style_bg_opa(root_, LV_OPA_COVER, 0);

    group_ = lv_group_create();
    lv_group_set_default(group_);
    assign_keypad_group(group_);

    status_bar_ = std::make_unique<view::widgets::StatusBar>(root_, view_model_, assets_);
    status_bar_->build();

    hint_bar_ = std::make_unique<view::widgets::HintBar>(root_, view_model_, assets_);
    hint_bar_->build();

    content_ = lv_obj_create(root_);
    lv_obj_remove_style_all(content_);
    lv_obj_set_size(content_, LV_PCT(100),
                    view::kScreenHeight - view::kTitleBarHeight - view::kNavBarHeight);
    lv_obj_align(content_, LV_ALIGN_TOP_MID, 0, view::kTitleBarHeight);
    lv_obj_clear_flag(content_, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_bg_color(content_, claude::color(claude::kBackground), 0);
    lv_obj_set_style_bg_opa(content_, LV_OPA_COVER, 0);

    build_content(content_);
}

lv_obj_t* BaseScreen::root() const {
    return root_;
}

bool BaseScreen::handle_key(uint32_t key, bool long_pressed) {
    (void)key;
    (void)long_pressed;
    return false;
}

viewmodel::BaseViewModel& BaseScreen::view_model() {
    return view_model_;
}

app::AssetManager& BaseScreen::assets() {
    return assets_;
}

lv_group_t* BaseScreen::group() {
    return group_;
}

} // namespace screen