/*
 * Claude Zero
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include "lvgl.h"

#include <cstdint>

namespace view::claude {

constexpr uint32_t kBackground      = 0x0D1015;
constexpr uint32_t kStatusBar       = 0x13171F;
constexpr uint32_t kSelected        = 0x1A1F2A;
constexpr uint32_t kPanel           = 0x171C25;
constexpr uint32_t kPanelDark       = 0x0D1117;
constexpr uint32_t kBorder          = 0x242A36;
constexpr uint32_t kHintBar         = 0x090B0F;
constexpr uint32_t kTextPrimary     = 0xE8ECF3;
constexpr uint32_t kTextSecondary   = 0xA6B0C2;
constexpr uint32_t kTextDim         = 0x7E889A;
constexpr uint32_t kAccent          = 0xE07A4F;
constexpr uint32_t kAccentSoft      = 0x3A241C;
constexpr uint32_t kSuccess         = 0x4CC38A;
constexpr uint32_t kWarning         = 0xE2B93B;
constexpr uint32_t kDanger          = 0xE5534B;
constexpr uint32_t kTool            = 0x7FB3FF;
constexpr uint32_t kBlueSoft        = 0x1C2340;

constexpr int kStatusBarHeight = 20;
constexpr int kHintBarHeight   = 16;

inline lv_color_t color(uint32_t value) {
    return lv_color_hex(value);
}

inline void strip(lv_obj_t* object) {
    lv_obj_remove_style_all(object);
    lv_obj_clear_flag(object, LV_OBJ_FLAG_SCROLLABLE);
}

// LVGL's default theme draws a primary-color outline around focused textareas.
// Our screens use their own border colors, so disable that outline on the
// keyboard focus and edited states.
inline void strip_textarea_outline(lv_obj_t* object) {
    lv_obj_set_style_outline_width(object, 0, LV_STATE_FOCUS_KEY);
    lv_obj_set_style_outline_width(object, 0, LV_STATE_EDITED);
}

inline const lv_font_t* fallback_font(uint32_t size) {
    if (size <= 10) {
        return &lv_font_montserrat_10;
    }
    if (size <= 12) {
        return &lv_font_montserrat_12;
    }
    if (size <= 14) {
        return &lv_font_montserrat_14;
    }
    if (size <= 16) {
        return &lv_font_montserrat_16;
    }
    return &lv_font_montserrat_20;
}

} // namespace view::claude