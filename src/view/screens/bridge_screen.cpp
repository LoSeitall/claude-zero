/*
 * Claude Zero
 *
 * SPDX-License-Identifier: MIT
 */

#include "bridge_screen.h"

#include "asset_manager.h"
#include "bridge_client.h"
#include "claude_style.h"
#include "provider_store.h"
#include "theme.h"

#include <algorithm>
#include <string>

namespace screen {

namespace claude = view::claude;
namespace {

const lv_font_t* load_font(app::AssetManager& assets, uint32_t size, bool bold = false) {
    auto* font = assets.load_standard_font(
        size, bold ? app::StandardFontWeight::Bold : app::StandardFontWeight::Regular);
    return font ? font : claude::fallback_font(size);
}

bool valid_bridge_url(const std::string& url) {
    return url.rfind("ws://", 0) == 0 && url.size() > 5;
}

} // namespace

BridgeScreen::BridgeScreen(viewmodel::BaseViewModel& view_model, app::AssetManager& assets)
    : BaseScreen(view_model, assets) {
    init();
}

BridgeScreen::~BridgeScreen() {
    stop_test();
}

void BridgeScreen::build_content(lv_obj_t* content) {
    view_model().set_title("电脑桥接");
    view_model().refresh_status();
    view_model().set_hint("工作区与命令由电脑端执行");
    view_model().set_hints("Esc 返回");

    working_ = view_model().model().bridge_config();

    form_ = lv_obj_create(content);
    claude::strip(form_);
    lv_obj_set_size(form_, LV_PCT(100), LV_PCT(100));
    lv_obj_set_style_pad_hor(form_, 8, 0);
    lv_obj_set_style_pad_ver(form_, 6, 0);
    lv_obj_set_flex_flow(form_, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(form_, 2, 0);

    rebuild_form();
}

void BridgeScreen::rebuild_form() {
    lv_obj_clean(form_);
    input_ = nullptr;

    const char* labels[] = {"启用桥接", "地址", "令牌", "连接测试", "保存配置"};
    const auto* label_font = load_font(assets(), 9);
    const auto* value_font = load_font(assets(), 10);
    const auto* mono_font = load_font(assets(), 9);

    for (int i = 0; i < 5; ++i) {
        auto* row = lv_obj_create(form_);
        claude::strip(row);
        lv_obj_set_size(row, LV_PCT(100), 20);
        lv_obj_set_style_radius(row, 3, 0);
        lv_obj_set_style_pad_hor(row, 4, 0);
        lv_obj_set_style_border_side(row, LV_BORDER_SIDE_LEFT, 0);
        lv_obj_set_style_border_width(row, 2, 0);
        lv_obj_set_style_border_color(row, claude::color(claude::kBackground), 0);
        lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(row, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER,
                              LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_column(row, 6, 0);

        if (i == focus_) {
            lv_obj_set_style_bg_color(row, claude::color(claude::kSelected), 0);
            lv_obj_set_style_bg_opa(row, LV_OPA_COVER, 0);
            lv_obj_set_style_border_color(row, claude::color(claude::kAccent), 0);
        }

        auto* label = lv_label_create(row);
        lv_label_set_text(label, labels[i]);
        lv_obj_set_style_text_font(label, label_font, 0);
        lv_obj_set_style_text_color(
            label, claude::color(i == focus_ ? claude::kAccent : claude::kTextSecondary), 0);
        lv_obj_set_width(label, 48);

        if (i == focus_ && (i == 1 || i == 2)) {
            auto* value = lv_textarea_create(row);
            lv_textarea_set_one_line(value, true);
            if (i == 2) {
                lv_textarea_set_password_mode(value, true);
                lv_textarea_set_placeholder_text(value, "输入桥接令牌（不回显）");
            }
            else {
                lv_textarea_set_placeholder_text(value, "ws://电脑IP:8765/ws");
            }
            lv_obj_set_height(value, 18);
            lv_obj_set_flex_grow(value, 1);
            lv_obj_set_style_bg_color(value, claude::color(claude::kPanelDark), 0);
            lv_obj_set_style_bg_opa(value, LV_OPA_COVER, 0);
            lv_obj_set_style_border_color(value, claude::color(claude::kAccent), 0);
            lv_obj_set_style_border_width(value, 1, 0);
            lv_obj_set_style_radius(value, 3, 0);
            lv_obj_set_style_text_font(value, mono_font, 0);
            lv_obj_set_style_text_color(value, claude::color(claude::kTextPrimary), 0);
            lv_obj_set_style_pad_all(value, 2, 0);
            lv_obj_set_style_pad_left(value, 5, 0);
            lv_obj_set_scrollbar_mode(value, LV_SCROLLBAR_MODE_OFF);
            claude::strip_textarea_outline(value);
            lv_textarea_set_text(value, i == 1 ? working_.url.c_str() : working_.token.c_str());
            lv_group_add_obj(group(), value);
            lv_group_focus_obj(value);
            input_ = value;
        }
        else {
            auto* value = lv_obj_create(row);
            claude::strip(value);
            lv_obj_set_height(value, 16);
            lv_obj_set_flex_grow(value, 1);
            lv_obj_set_style_bg_color(value, claude::color(claude::kPanelDark), 0);
            lv_obj_set_style_bg_opa(value, LV_OPA_COVER, 0);
            lv_obj_set_style_border_color(value, claude::color(claude::kBorder), 0);
            lv_obj_set_style_border_width(value, 1, 0);
            lv_obj_set_style_radius(value, 3, 0);
            lv_obj_set_style_pad_hor(value, 5, 0);
            lv_obj_set_flex_flow(value, LV_FLEX_FLOW_ROW);
            lv_obj_set_flex_align(value, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER,
                                  LV_FLEX_ALIGN_CENTER);
            lv_obj_set_style_pad_column(value, 4, 0);

            auto* text = lv_label_create(value);
            uint32_t color = claude::kTextPrimary;
            if (i == 0) {
                lv_label_set_text(text, working_.enabled ? "已开启" : "已关闭");
                color = working_.enabled ? claude::kSuccess : claude::kTextSecondary;
            }
            else if (i == 3) {
                lv_label_set_text(text, test_status_.c_str());
                color = test_ok_ ? claude::kSuccess
                                 : (test_running_ ? claude::kAccent : claude::kTextSecondary);
            }
            else {
                lv_label_set_text(text, "保存并返回  >");
                color = claude::kAccent;
            }
            lv_obj_set_style_text_font(text, i == 0 ? value_font : load_font(assets(), 8), 0);
            lv_obj_set_style_text_color(text, claude::color(color), 0);
            lv_obj_set_flex_grow(text, 1);
            lv_label_set_long_mode(text, LV_LABEL_LONG_DOT);
            lv_obj_set_width(text, 190);
            lv_obj_set_height(text, value_font->line_height);

            if (i == 0) {
                auto* arrow = lv_label_create(value);
                lv_label_set_text(arrow, "切换");
                lv_obj_set_style_text_font(arrow, value_font, 0);
                lv_obj_set_style_text_color(arrow, claude::color(claude::kTextDim), 0);
            }
        }
    }

    auto* note = lv_label_create(form_);
    lv_label_set_text(note, "令牌只写入 0600 权限的 secrets.json，不写入日志");
    lv_obj_set_style_text_font(note, load_font(assets(), 8), 0);
    lv_obj_set_style_text_color(note, claude::color(claude::kTextDim), 0);
    lv_obj_set_style_pad_top(note, 2, 0);
}

void BridgeScreen::commit_active() {
    if (!input_) {
        return;
    }
    const char* raw = lv_textarea_get_text(input_);
    const std::string next = raw ? raw : "";
    if (focus_ == 1 && working_.url != next) {
        working_.url = next;
        dirty_ = true;
    }
    else if (focus_ == 2 && working_.token != next) {
        working_.token = next;
        dirty_ = true;
    }
}

void BridgeScreen::move_focus(int delta) {
    commit_active();
    const int next = focus_ + delta;
    if (next < 0 || next > 4) {
        return;
    }
    focus_ = next;
    rebuild_form();
}

void BridgeScreen::save() {
    commit_active();
    if (working_.enabled) {
        if (!valid_bridge_url(working_.url)) {
            focus_ = 1;
            rebuild_form();
            view_model().set_hint("地址需以 ws:// 开头");
            return;
        }
        if (working_.token.empty()) {
            focus_ = 2;
            rebuild_form();
            view_model().set_hint("启用桥接前需填写令牌");
            return;
        }
    }
    view_model().model().bridge_config() = working_;
    std::string error;
    if (!storage::save_providers(view_model().model(), error)) {
        view_model().set_hint("桥接配置保存失败");
        return;
    }
    dirty_ = false;
    view_model().show_settings();
}

void BridgeScreen::start_test() {
    commit_active();
    if (test_running_) {
        return;
    }
    if (!valid_bridge_url(working_.url)) {
        test_ok_ = false;
        test_status_ = "地址无效";
        focus_ = 1;
        rebuild_form();
        view_model().set_hint("地址需以 ws:// 开头");
        return;
    }
    if (working_.token.empty()) {
        test_ok_ = false;
        test_status_ = "缺少令牌";
        focus_ = 2;
        rebuild_form();
        view_model().set_hint("测试前需填写令牌");
        return;
    }

    test_cancel_.store(false);
    {
        std::lock_guard<std::mutex> lock(test_mutex_);
        test_done_ = false;
        test_ok_ = false;
        test_detail_.clear();
    }
    test_running_ = true;
    test_ok_ = false;
    test_status_ = "检测中…";
    rebuild_form();
    view_model().set_hint("正在测试桥接连接…");

    if (test_thread_.joinable()) {
        test_thread_.join();
    }
    const std::string url = working_.url;
    const std::string token = working_.token;
    test_thread_ = std::thread([this, url, token]() {
        auto result = net::ping_bridge(url, token, 5, &test_cancel_);
        std::lock_guard<std::mutex> lock(test_mutex_);
        test_done_ = true;
        test_ok_ = result.ok;
        test_detail_ = result.ok ? ("已连接 · " + result.workspace) : result.error;
    });
    if (test_timer_) {
        lv_timer_delete(test_timer_);
    }
    test_timer_ = lv_timer_create(test_timer_cb, 80, this);
}

void BridgeScreen::stop_test() {
    if (test_timer_) {
        lv_timer_delete(test_timer_);
        test_timer_ = nullptr;
    }
    test_cancel_.store(true);
    if (test_thread_.joinable()) {
        test_thread_.join();
    }
    test_cancel_.store(false);
    test_running_ = false;
}

void BridgeScreen::test_timer_cb(lv_timer_t* timer) {
    auto* screen = static_cast<BridgeScreen*>(lv_timer_get_user_data(timer));
    if (!screen) {
        return;
    }
    bool done = false;
    bool ok = false;
    std::string detail;
    {
        std::lock_guard<std::mutex> lock(screen->test_mutex_);
        done = screen->test_done_;
        ok = screen->test_ok_;
        detail = screen->test_detail_;
    }
    if (!done) {
        return;
    }
    if (screen->test_timer_) {
        lv_timer_delete(screen->test_timer_);
        screen->test_timer_ = nullptr;
    }
    if (screen->test_thread_.joinable()) {
        screen->test_thread_.join();
    }
    screen->test_running_ = false;
    screen->test_ok_ = ok;
    screen->test_status_ = ok ? "连接正常" : "连接失败";
    if (!detail.empty()) {
        screen->view_model().set_hint(detail.c_str());
    }
    screen->rebuild_form();
}

void BridgeScreen::open_discard_confirm() {
    if (discard_confirm_) {
        return;
    }
    discard_confirm_ = lv_obj_create(root());
    claude::strip(discard_confirm_);
    lv_obj_set_size(discard_confirm_, view::kScreenWidth, view::kScreenHeight);
    lv_obj_set_style_bg_color(discard_confirm_, claude::color(0x07090D), 0);
    lv_obj_set_style_bg_opa(discard_confirm_, LV_OPA_50, 0);

    auto* card = lv_obj_create(discard_confirm_);
    claude::strip(card);
    lv_obj_set_size(card, 240, 64);
    lv_obj_align(card, LV_ALIGN_CENTER, 0, 0);
    lv_obj_set_style_bg_color(card, claude::color(claude::kPanel), 0);
    lv_obj_set_style_bg_opa(card, LV_OPA_COVER, 0);
    lv_obj_set_style_border_color(card, claude::color(claude::kWarning), 0);
    lv_obj_set_style_border_width(card, 1, 0);
    lv_obj_set_style_border_side(card, LV_BORDER_SIDE_FULL, 0);
    lv_obj_set_style_radius(card, 6, 0);
    lv_obj_set_style_pad_all(card, 8, 0);
    lv_obj_set_flex_flow(card, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(card, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_row(card, 4, 0);

    auto* text = lv_label_create(card);
    lv_label_set_text(text, "有未保存的桥接修改，放弃修改？");
    lv_obj_set_style_text_font(text, load_font(assets(), 10, true), 0);
    lv_obj_set_style_text_color(text, claude::color(claude::kTextPrimary), 0);

    auto* hint = lv_label_create(card);
    lv_label_set_text(hint, "Enter 放弃    Esc 继续编辑");
    lv_obj_set_style_text_font(hint, load_font(assets(), 8), 0);
    lv_obj_set_style_text_color(hint, claude::color(claude::kTextDim), 0);

    lv_obj_move_foreground(discard_confirm_);
}

void BridgeScreen::close_discard_confirm() {
    if (discard_confirm_ && lv_obj_is_valid(discard_confirm_)) {
        lv_obj_delete(discard_confirm_);
    }
    discard_confirm_ = nullptr;
}

bool BridgeScreen::handle_key(uint32_t key, bool long_pressed) {
    if (discard_confirm_) {
        if (key == LV_KEY_ENTER || key == 'y' || key == 'Y') {
            close_discard_confirm();
            dirty_ = false;
            view_model().back();
        }
        else if (key == LV_KEY_ESC || key == 'n' || key == 'N') {
            close_discard_confirm();
        }
        return true;
    }

    if (long_pressed) {
        return false;
    }

    switch (key) {
        case LV_KEY_ESC:
            commit_active();
            if (dirty_) {
                open_discard_confirm();
                return true;
            }
            return false;
        case LV_KEY_UP:
            move_focus(-1);
            return true;
        case LV_KEY_DOWN:
            move_focus(1);
            return true;
        case LV_KEY_ENTER:
            if (focus_ == 0) {
                commit_active();
                working_.enabled = !working_.enabled;
                dirty_ = true;
                rebuild_form();
                return true;
            }
            if (focus_ == 3) {
                start_test();
                return true;
            }
            if (focus_ == 4) {
                save();
                return true;
            }
            move_focus(1);
            return true;
        default:
            return false;
    }
}

} // namespace screen
