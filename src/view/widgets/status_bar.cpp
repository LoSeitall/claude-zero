/*
 * Claude Zero
 *
 * SPDX-License-Identifier: MIT
 */

#include "status_bar.h"

#include "asset_manager.h"
#include "bindings.h"
#include "claude_style.h"
#include "theme.h"

#include <array>
#include <ctime>

namespace view::widgets {
namespace {

const lv_font_t* load_font(app::AssetManager& assets, uint32_t size, bool bold = false) {
    auto* font = assets.load_standard_font(
        size, bold ? app::StandardFontWeight::Bold : app::StandardFontWeight::Regular);
    return font ? font : claude::fallback_font(size);
}

lv_obj_t* make_label(lv_obj_t* parent, const char* text, const lv_font_t* font, uint32_t color_value) {
    auto* label = lv_label_create(parent);
    lv_label_set_text(label, text);
    lv_obj_set_style_text_font(label, font, 0);
    lv_obj_set_style_text_color(label, claude::color(color_value), 0);
    return label;
}

} // namespace

StatusBar::StatusBar(lv_obj_t* parent, viewmodel::BaseViewModel& view_model, app::AssetManager& assets)
    : BaseWidgets(parent), view_model_(view_model), assets_(assets) {}

StatusBar::~StatusBar() {
    if (timer_) {
        lv_timer_delete(timer_);
        timer_ = nullptr;
    }
}

void StatusBar::build() {
    if (core_obj_) {
        return;
    }

    core_obj_ = lv_obj_create(parent_);
    claude::strip(core_obj_);
    lv_obj_set_size(core_obj_, view::kScreenWidth, claude::kStatusBarHeight);
    lv_obj_align(core_obj_, LV_ALIGN_TOP_MID, 0, 0);
    lv_obj_set_style_bg_color(core_obj_, claude::color(claude::kStatusBar), 0);
    lv_obj_set_style_bg_opa(core_obj_, LV_OPA_COVER, 0);
    lv_obj_set_style_border_side(core_obj_, LV_BORDER_SIDE_BOTTOM, 0);
    lv_obj_set_style_border_width(core_obj_, 1, 0);
    lv_obj_set_style_border_color(core_obj_, claude::color(claude::kBorder), 0);
    lv_obj_set_style_pad_hor(core_obj_, 8, 0);

    auto* left = lv_obj_create(core_obj_);
    claude::strip(left);
    lv_obj_set_size(left, LV_SIZE_CONTENT, LV_PCT(100));
    lv_obj_align(left, LV_ALIGN_LEFT_MID, 0, 0);
    lv_obj_set_flex_flow(left, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(left, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(left, 5, 0);

    auto* dot = lv_obj_create(left);
    claude::strip(dot);
    lv_obj_set_size(dot, 5, 5);
    lv_obj_set_style_radius(dot, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(dot, claude::color(claude::kAccent), 0);
    lv_obj_set_style_bg_opa(dot, LV_OPA_COVER, 0);

    auto* title = make_label(left, "", load_font(assets_, 11, true), claude::kTextPrimary);
    lv_label_set_long_mode(title, LV_LABEL_LONG_DOT);
    lv_obj_set_width(title, 150);
    reactive::bind_label_text(title, view_model_.title_subject());

    auto* right = lv_obj_create(core_obj_);
    claude::strip(right);
    lv_obj_set_size(right, LV_SIZE_CONTENT, LV_PCT(100));
    lv_obj_align(right, LV_ALIGN_RIGHT_MID, 0, 0);
    lv_obj_set_flex_flow(right, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(right, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(right, 4, 0);

    auto* status_dot = lv_obj_create(right);
    claude::strip(status_dot);
    lv_obj_set_size(status_dot, 5, 5);
    lv_obj_set_style_radius(status_dot, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(status_dot, claude::color(claude::kSuccess), 0);
    lv_obj_set_style_bg_opa(status_dot, LV_OPA_COVER, 0);

    auto* status = make_label(right, "", load_font(assets_, 10), claude::kTextSecondary);
    lv_label_set_long_mode(status, LV_LABEL_LONG_DOT);
    lv_obj_set_width(status, 72);
    lv_obj_set_style_text_align(status, LV_TEXT_ALIGN_RIGHT, 0);
    reactive::bind_label_text(status, view_model_.status_subject());

    time_label_ = make_label(right, "00:00", load_font(assets_, 10), claude::kTextSecondary);
    refresh_time();
    timer_ = lv_timer_create(refresh_time_cb, 30000, this);
}

void StatusBar::refresh_time() {
    if (!time_label_) {
        return;
    }
    const std::time_t now = std::time(nullptr);
    std::tm local_time{};
#if defined(_WIN32)
    localtime_s(&local_time, &now);
#else
    localtime_r(&now, &local_time);
#endif
    std::array<char, 6> text{};
    std::strftime(text.data(), text.size(), "%H:%M", &local_time);
    lv_label_set_text(time_label_, text.data());
}

void StatusBar::refresh_time_cb(lv_timer_t* timer) {
    auto* bar = static_cast<StatusBar*>(lv_timer_get_user_data(timer));
    if (bar) {
        bar->refresh_time();
    }
}

} // namespace view::widgets