/*
 * Claude Zero
 *
 * SPDX-License-Identifier: MIT
 */

#include "pairing_screen.h"

#include "asset_manager.h"
#include "claude_style.h"
#include "logger.h"

namespace screen {

namespace claude = view::claude;
namespace {

const lv_font_t* load_font(app::AssetManager& assets, uint32_t size, bool bold = false) {
    auto* font = assets.load_standard_font(
        size, bold ? app::StandardFontWeight::Bold : app::StandardFontWeight::Regular);
    return font ? font : claude::fallback_font(size);
}

} // namespace

PairingScreen::PairingScreen(viewmodel::BaseViewModel& view_model, app::AssetManager& assets)
    : BaseScreen(view_model, assets) {
    init();
}

PairingScreen::~PairingScreen() {
    server_.stop();
}

void PairingScreen::build_content(lv_obj_t* content) {
    view_model().set_title("局域网配置");
    view_model().set_status("临时服务");
    view_model().set_hint("在浏览器打开以下地址");
    view_model().set_hints("Esc 关闭服务");

    info_ = server_.start(view_model().model());
    stopped_ = false;

    auto* card = lv_obj_create(content);
    claude::strip(card);
    lv_obj_set_size(card, LV_PCT(100), LV_PCT(100));
    lv_obj_set_style_bg_color(card, claude::color(claude::kPanel), 0);
    lv_obj_set_style_bg_opa(card, LV_OPA_COVER, 0);
    lv_obj_set_style_border_color(card, claude::color(claude::kBorder), 0);
    lv_obj_set_style_border_width(card, 1, 0);
    lv_obj_set_style_border_side(card, LV_BORDER_SIDE_FULL, 0);
    lv_obj_set_style_radius(card, 6, 0);
    lv_obj_set_style_pad_all(card, 10, 0);
    lv_obj_set_style_pad_hor(card, 12, 0);
    lv_obj_set_flex_flow(card, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(card, 4, 0);

    if (!info_.ok) {
        auto* title = lv_label_create(card);
        lv_label_set_text(title, "无法启动局域网配置服务");
        lv_obj_set_style_text_font(title, load_font(assets(), 10, true), 0);
        lv_obj_set_style_text_color(title, claude::color(claude::kDanger), 0);

        auto* detail = lv_label_create(card);
        lv_label_set_text(detail, info_.error.c_str());
        lv_obj_set_width(detail, LV_PCT(100));
        lv_label_set_long_mode(detail, LV_LABEL_LONG_WRAP);
        lv_obj_set_style_text_font(detail, load_font(assets(), 8), 0);
        lv_obj_set_style_text_color(detail, claude::color(claude::kTextSecondary), 0);

        auto* note = lv_label_create(card);
        lv_label_set_text(note, "请确认设备网络可用后重新进入本页。");
        lv_obj_set_width(note, LV_PCT(100));
        lv_label_set_long_mode(note, LV_LABEL_LONG_WRAP);
        lv_obj_set_style_text_font(note, load_font(assets(), 7), 0);
        lv_obj_set_style_text_color(note, claude::color(claude::kTextDim), 0);
        return;
    }

    auto* address_title = lv_label_create(card);
    lv_label_set_text(address_title, "访问地址");
    lv_obj_set_style_text_font(address_title, load_font(assets(), 8), 0);
    lv_obj_set_style_text_color(address_title, claude::color(claude::kTextSecondary), 0);

    auto* address = lv_label_create(card);
    lv_label_set_text(address, info_.url.c_str());
    lv_obj_set_width(address, LV_PCT(100));
    lv_label_set_long_mode(address, LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_font(address, load_font(assets(), 9, true), 0);
    lv_obj_set_style_text_color(address, claude::color(claude::kAccent), 0);

    auto* code_row = lv_obj_create(card);
    claude::strip(code_row);
    lv_obj_set_size(code_row, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(code_row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(code_row, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER,
                          LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(code_row, 8, 0);

    auto* code_title = lv_label_create(code_row);
    lv_label_set_text(code_title, "配对码");
    lv_obj_set_style_text_font(code_title, load_font(assets(), 8), 0);
    lv_obj_set_style_text_color(code_title, claude::color(claude::kTextSecondary), 0);

    auto* code = lv_label_create(code_row);
    lv_label_set_text(code, info_.code.c_str());
    lv_obj_set_style_text_font(code, load_font(assets(), 14, true), 0);
    lv_obj_set_style_text_color(code, claude::color(0xFFB39B), 0);

    auto* note = lv_label_create(card);
    lv_label_set_text(note, "在同一局域网内用手机或电脑浏览器打开地址，输入配对码后可编辑供应商配置与电脑桥接。\n密钥与桥接令牌只写不回显。关闭本页后服务立即停止。");
    lv_obj_set_width(note, LV_PCT(100));
    lv_label_set_long_mode(note, LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_font(note, load_font(assets(), 7), 0);
    lv_obj_set_style_text_color(note, claude::color(claude::kTextDim), 0);

    LOG_INFO("pairing page ready on {}", info_.url);
}

bool PairingScreen::handle_key(uint32_t key, bool long_pressed) {
    if (long_pressed) {
        return false;
    }
    if (key == LV_KEY_ESC) {
        if (!stopped_) {
            stopped_ = true;
            server_.stop();
        }
        return false;
    }
    return false;
}

} // namespace screen
