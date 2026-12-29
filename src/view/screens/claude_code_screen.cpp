/*
 * Claude Zero
 *
 * SPDX-License-Identifier: MIT
 */

#include "claude_code_screen.h"

#include "asset_manager.h"
#include "claude_code_client.h"
#include "claude_config_store.h"
#include "claude_style.h"
#include "logger.h"
#include "provider_store.h"
#include "theme.h"

#include <string>

namespace screen {

namespace claude = view::claude;
namespace {

const lv_font_t* load_font(app::AssetManager& assets, uint32_t size, bool bold = false) {
    auto* font = assets.load_standard_font(
        size, bold ? app::StandardFontWeight::Bold : app::StandardFontWeight::Regular);
    return font ? font : claude::fallback_font(size);
}

bool valid_base_url(const std::string& url) {
    if (url.empty()) {
        return true;
    }
    return url.rfind("http://", 0) == 0 || url.rfind("https://", 0) == 0;
}

} // namespace

ClaudeCodeScreen::ClaudeCodeScreen(viewmodel::BaseViewModel& view_model, app::AssetManager& assets)
    : BaseScreen(view_model, assets) {
    init();
}

ClaudeCodeScreen::~ClaudeCodeScreen() {
    stop_test();
}

void ClaudeCodeScreen::build_content(lv_obj_t* content) {
    view_model().set_title("本机 Claude Code");
    view_model().refresh_status();
    view_model().set_hint("在本机运行 Claude Code");
    view_model().set_hints("Enter 编辑或保存   Esc 返回");

    working_ = view_model().model().claude_code_config();
    if (working_.workspace.empty()) {
        working_.workspace = storage::default_claude_workspace();
    }

    form_ = lv_obj_create(content);
    claude::strip(form_);
    lv_obj_set_size(form_, LV_PCT(100), LV_PCT(100));
    lv_obj_set_style_pad_hor(form_, 8, 0);
    lv_obj_set_style_pad_ver(form_, 4, 0);
    lv_obj_set_style_pad_row(form_, 1, 0);
    lv_obj_set_flex_flow(form_, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_scroll_dir(form_, LV_DIR_VER);
    lv_obj_add_flag(form_, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_scrollbar_mode(form_, LV_SCROLLBAR_MODE_OFF);

    rebuild_form();
}

void ClaudeCodeScreen::rebuild_form() {
    lv_obj_clean(form_);
    input_ = nullptr;
    note_ = nullptr;

    lv_obj_t* focus_row = nullptr;
    const char* labels[kRowCount] = {
        "安装状态", "工作区目录", "接口地址", "认证令牌", "模型名称", "检测安装", "保存配置"};
    const auto* label_font = load_font(assets(), 9);
    const auto* value_font = load_font(assets(), 9);
    const auto* mono_font = load_font(assets(), 8);

    for (int i = 0; i < kRowCount; ++i) {
        auto* row = lv_obj_create(form_);
        claude::strip(row);
        if (i == focus_) {
            focus_row = row;
        }
        lv_obj_set_size(row, LV_PCT(100), 17);
        lv_obj_set_style_radius(row, 3, 0);
        lv_obj_set_style_pad_hor(row, 4, 0);
        lv_obj_set_style_border_side(row, LV_BORDER_SIDE_LEFT, 0);
        lv_obj_set_style_border_width(row, 2, 0);
        lv_obj_set_style_border_color(row, claude::color(claude::kBackground), 0);
        lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(row, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER,
                              LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_column(row, 5, 0);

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
        lv_obj_set_width(label, 54);

        const bool text_input = i >= 1 && i <= 4;
        if (i == focus_ && text_input) {
            auto* value = lv_textarea_create(row);
            lv_textarea_set_one_line(value, true);
            if (i == 3) {
                lv_textarea_set_password_mode(value, true);
                lv_textarea_set_placeholder_text(value, "输入认证令牌（不回显）");
            }
            else if (i == 1) {
                lv_textarea_set_placeholder_text(value, "工作区目录");
            }
            else if (i == 2) {
                lv_textarea_set_placeholder_text(value, "接口地址，留空使用官方地址");
            }
            else {
                lv_textarea_set_placeholder_text(value, "模型名称，可留空");
            }
            lv_obj_set_height(value, 16);
            lv_obj_set_flex_grow(value, 1);
            lv_obj_set_style_bg_color(value, claude::color(claude::kPanelDark), 0);
            lv_obj_set_style_bg_opa(value, LV_OPA_COVER, 0);
            lv_obj_set_style_border_color(value, claude::color(claude::kAccent), 0);
            lv_obj_set_style_border_width(value, 1, 0);
            lv_obj_set_style_radius(value, 3, 0);
            lv_obj_set_style_text_font(value, mono_font, 0);
            lv_obj_set_style_text_color(value, claude::color(claude::kTextPrimary), 0);
            lv_obj_set_style_pad_all(value, 1, 0);
            lv_obj_set_style_pad_left(value, 4, 0);
            lv_obj_set_scrollbar_mode(value, LV_SCROLLBAR_MODE_OFF);
            claude::strip_textarea_outline(value);
            const std::string current = i == 1   ? working_.workspace
                                        : i == 2 ? working_.base_url
                                        : i == 3 ? working_.auth_token
                                                 : working_.model;
            lv_textarea_set_text(value, current.c_str());
            lv_group_add_obj(group(), value);
            lv_group_focus_obj(value);
            input_ = value;
        }
        else {
            auto* value = lv_obj_create(row);
            claude::strip(value);
            lv_obj_set_height(value, 15);
            lv_obj_set_flex_grow(value, 1);
            lv_obj_set_style_bg_color(value, claude::color(claude::kPanelDark), 0);
            lv_obj_set_style_bg_opa(value, LV_OPA_COVER, 0);
            lv_obj_set_style_border_color(value, claude::color(claude::kBorder), 0);
            lv_obj_set_style_border_width(value, 1, 0);
            lv_obj_set_style_radius(value, 3, 0);
            lv_obj_set_style_pad_hor(value, 4, 0);
            lv_obj_set_flex_flow(value, LV_FLEX_FLOW_ROW);
            lv_obj_set_flex_align(value, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER,
                                  LV_FLEX_ALIGN_CENTER);

            auto* text = lv_label_create(value);
            uint32_t color = claude::kTextPrimary;
            if (text_input) {
                const std::string current = i == 1   ? working_.workspace
                                            : i == 2 ? working_.base_url
                                            : i == 3 ? (working_.auth_token.empty() ? "未配置" : "已保存")
                                                     : (working_.model.empty() ? "默认模型" : working_.model);
                lv_label_set_text(text, current.c_str());
                color = i == 3 ? claude::kTextSecondary : claude::kTextPrimary;
            }
            else if (i == 0 || i == 5) {
                lv_label_set_text(text, test_status_.c_str());
                color = test_ok_ ? claude::kSuccess
                                 : (test_running_ ? claude::kAccent : claude::kTextSecondary);
            }
            else {
                lv_label_set_text(text, "保存并返回  >");
                color = claude::kAccent;
            }
            lv_obj_set_style_text_font(text, value_font, 0);
            lv_obj_set_style_text_color(text, claude::color(color), 0);
            lv_obj_set_flex_grow(text, 1);
            lv_label_set_long_mode(text, LV_LABEL_LONG_DOT);
            lv_obj_set_height(text, value_font->line_height);
        }
    }

    auto* note = lv_label_create(form_);
    note_ = note;
    lv_label_set_text(note,
                      "保存时写入 ~/.claude/settings.json 与 ~/.claude.json，"
                      "令牌只存入 0600 权限文件，不写入日志");
    lv_obj_set_width(note, LV_PCT(100));
    lv_label_set_long_mode(note, LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_font(note, load_font(assets(), 7), 0);
    lv_obj_set_style_text_color(note, claude::color(claude::kTextDim), 0);
    lv_obj_set_style_pad_top(note, 2, 0);
    if (focus_row) {
        lv_obj_update_layout(form_);
        // 说明文字位于保存行下方，聚焦最后一行时滚到底部，避免说明被裁掉。
        if (focus_ == kRowCount - 1 && note_) {
            lv_obj_scroll_to_view(note_, LV_ANIM_OFF);
        }
        else {
            lv_obj_scroll_to_view(focus_row, LV_ANIM_OFF);
        }
    }
}

void ClaudeCodeScreen::commit_active() {
    if (!input_) {
        return;
    }
    const char* raw = lv_textarea_get_text(input_);
    const std::string next = raw ? raw : "";
    if (focus_ == 1 && working_.workspace != next) {
        working_.workspace = next;
        dirty_ = true;
    }
    else if (focus_ == 2 && working_.base_url != next) {
        working_.base_url = next;
        dirty_ = true;
    }
    else if (focus_ == 3 && working_.auth_token != next) {
        working_.auth_token = next;
        dirty_ = true;
    }
    else if (focus_ == 4 && working_.model != next) {
        working_.model = next;
        dirty_ = true;
    }
}

void ClaudeCodeScreen::move_focus(int delta) {
    commit_active();
    const int next = focus_ + delta;
    if (next < 0 || next >= kRowCount) {
        return;
    }
    focus_ = next;
    rebuild_form();
}

void ClaudeCodeScreen::save() {
    commit_active();
    if (working_.workspace.empty()) {
        focus_ = 1;
        rebuild_form();
        view_model().set_hint("请填写工作区目录");
        return;
    }
    if (!valid_base_url(working_.base_url)) {
        focus_ = 2;
        rebuild_form();
        view_model().set_hint("接口地址需以 http:// 或 https:// 开头");
        return;
    }

    std::string error;
    if (!storage::write_claude_config(working_, error)) {
        view_model().set_hint(error.c_str());
        return;
    }

    view_model().model().claude_code_config() = working_;
    if (!storage::save_providers(view_model().model(), error)) {
        view_model().set_hint("配置保存失败");
        return;
    }
    dirty_ = false;
    view_model().set_hint("已保存");
    view_model().show_settings();
}

void ClaudeCodeScreen::start_test() {
    commit_active();
    if (test_running_) {
        return;
    }
    test_cancel_.store(false);
    {
        std::lock_guard<std::mutex> lock(test_mutex_);
        test_done_ = false;
        test_ok_ = false;
    }
    test_running_ = true;
    test_ok_ = false;
    test_status_ = "检测中…";
    rebuild_form();
    view_model().set_hint("正在检测 Claude Code…");

    if (test_thread_.joinable()) {
        test_thread_.join();
    }
    const std::string executable = working_.executable;
    test_thread_ = std::thread([this, executable]() {
        auto probe = net::probe_claude_code(executable);
        std::lock_guard<std::mutex> lock(test_mutex_);
        test_done_ = true;
        test_ok_ = probe.ok;
        if (probe.ok) {
            test_status_ = "可用 · " + probe.version;
        }
        else {
            test_status_ = probe.error;
        }
    });
    if (test_timer_) {
        lv_timer_delete(test_timer_);
    }
    test_timer_ = lv_timer_create(test_timer_cb, 80, this);
}

void ClaudeCodeScreen::stop_test() {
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

void ClaudeCodeScreen::test_timer_cb(lv_timer_t* timer) {
    auto* screen = static_cast<ClaudeCodeScreen*>(lv_timer_get_user_data(timer));
    if (!screen) {
        return;
    }
    bool done = false;
    bool ok = false;
    std::string status;
    {
        std::lock_guard<std::mutex> lock(screen->test_mutex_);
        done = screen->test_done_;
        ok = screen->test_ok_;
        status = screen->test_status_;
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
    screen->test_status_ = status;
    screen->view_model().set_hint(
        ok ? "Claude Code 可用" : "未找到或用不了 claude 命令，请先按官方 apt 源安装");
    screen->rebuild_form();
}

bool ClaudeCodeScreen::handle_key(uint32_t key, bool long_pressed) {
    if (long_pressed) {
        return false;
    }

    switch (key) {
        case LV_KEY_ESC:
            commit_active();
            return false;
        case LV_KEY_UP:
            move_focus(-1);
            return true;
        case LV_KEY_DOWN:
            move_focus(1);
            return true;
        case LV_KEY_ENTER:
            if (focus_ == 0 || focus_ == 5) {
                start_test();
                return true;
            }
            if (focus_ == 6) {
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
