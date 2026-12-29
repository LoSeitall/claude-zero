/*
 * Claude Zero
 *
 * SPDX-License-Identifier: MIT
 */

#include "mcp_edit_screen.h"

#include "asset_manager.h"
#include "claude_style.h"
#include "mcp_store.h"
#include "theme.h"

#include <cctype>
#include <string>

namespace screen {

namespace claude = view::claude;
namespace {

const lv_font_t* load_font(app::AssetManager& assets, uint32_t size, bool bold = false) {
    auto* font = assets.load_standard_font(
        size, bold ? app::StandardFontWeight::Bold : app::StandardFontWeight::Regular);
    return font ? font : claude::fallback_font(size);
}

bool valid_http_url(const std::string& url) {
    if (url.rfind("http://", 0) == 0) {
        return url.size() > 7;
    }
    if (url.rfind("https://", 0) == 0) {
        return url.size() > 8;
    }
    return false;
}

bool command_has_space(const std::string& command) {
    for (unsigned char ch : command) {
        if (std::isspace(ch) != 0) {
            return true;
        }
    }
    return false;
}

} // namespace

McpEditScreen::McpEditScreen(viewmodel::BaseViewModel& view_model, app::AssetManager& assets)
    : BaseScreen(view_model, assets) {
    init();
}

McpEditScreen::~McpEditScreen() = default;

void McpEditScreen::build_content(lv_obj_t* content) {
    const bool is_new = view_model().mcp_edit_new();
    view_model().set_title(is_new ? "新建 MCP" : "编辑 MCP");
    view_model().refresh_status();
    view_model().set_hint("HTTP 或本地 STDIO 服务");
    view_model().set_hints("Enter 下一项   末项保存   Esc 返回");

    if (const auto* server = view_model().model().selected_mcp_server()) {
        original_ = *server;
        has_original_ = true;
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

void McpEditScreen::rebuild_form() {
    lv_obj_clean(form_);
    input_ = nullptr;
    note_ = nullptr;

    auto* server = view_model().model().selected_mcp_server();
    if (!server) {
        return;
    }
    const bool is_http = server->transport != "stdio";

    lv_obj_t* focus_row = nullptr;
    const char* labels[kRowCount] = {"名称", "类型", "地址或命令", "参数", "令牌", "保存"};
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
        lv_obj_set_width(label, 56);

        const bool editable = i == 0 || i == 2 || (i == 3 && !is_http) || (i == 4 && is_http);
        if (i == focus_ && editable) {
            auto* value = lv_textarea_create(row);
            lv_textarea_set_one_line(value, true);
            if (i == 0) {
                lv_textarea_set_placeholder_text(value, "服务名称");
            }
            else if (i == 2) {
                lv_textarea_set_placeholder_text(
                    value, is_http ? "https://example.com/mcp" : "命令，例如 npx");
            }
            else if (i == 3) {
                lv_textarea_set_placeholder_text(value, "参数，以空格分隔，可留空");
            }
            else {
                lv_textarea_set_password_mode(value, true);
                lv_textarea_set_placeholder_text(value, "Bearer 令牌，可留空");
            }
            lv_obj_set_height(value, 15);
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
            const std::string current = i == 0   ? server->name
                                        : i == 2 ? server->endpoint
                                        : i == 3 ? server->args
                                                 : server->token;
            lv_textarea_set_text(value, current.c_str());
            lv_group_add_obj(group(), value);
            lv_group_focus_obj(value);
            input_ = value;
        }
        else {
            auto* value = lv_obj_create(row);
            claude::strip(value);
            lv_obj_set_height(value, 14);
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
            lv_obj_set_style_pad_column(value, 4, 0);

            auto* text = lv_label_create(value);
            uint32_t color = claude::kTextPrimary;
            if (i == 0) {
                lv_label_set_text(text, server->name.empty() ? "未填写" : server->name.c_str());
                if (server->name.empty()) {
                    color = claude::kWarning;
                }
            }
            else if (i == 1) {
                lv_label_set_text(text, is_http ? "HTTP（远程地址）" : "STDIO（本地命令）");
                color = claude::kAccent;
            }
            else if (i == 2) {
                lv_label_set_text(text,
                                  server->endpoint.empty() ? "未填写" : server->endpoint.c_str());
                if (server->endpoint.empty()) {
                    color = claude::kWarning;
                }
            }
            else if (i == 3) {
                if (is_http) {
                    lv_label_set_text(text, "仅 STDIO 使用");
                    color = claude::kTextDim;
                }
                else {
                    lv_label_set_text(text, server->args.empty() ? "未填写" : server->args.c_str());
                    color = server->args.empty() ? claude::kTextDim : claude::kTextPrimary;
                }
            }
            else if (i == 4) {
                if (!is_http) {
                    lv_label_set_text(text, "仅 HTTP 使用");
                    color = claude::kTextDim;
                }
                else {
                    const bool empty = server->token.empty();
                    lv_label_set_text(text, empty ? "未配置" : "已保存");
                    color = empty ? claude::kTextSecondary : claude::kTextPrimary;
                }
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

            if (i == 1) {
                auto* arrow = lv_label_create(value);
                lv_label_set_text(arrow, "切换");
                lv_obj_set_style_text_font(arrow, value_font, 0);
                lv_obj_set_style_text_color(arrow, claude::color(claude::kTextDim), 0);
            }
        }
    }

    auto* note = lv_label_create(form_);
    note_ = note;
    lv_label_set_text(note,
                      "保存后同步为 Claude Code 的 MCP 配置；令牌只存 0600 文件，不写入日志");
    lv_obj_set_width(note, LV_PCT(100));
    lv_label_set_long_mode(note, LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_font(note, load_font(assets(), 7), 0);
    lv_obj_set_style_text_color(note, claude::color(claude::kTextDim), 0);
    lv_obj_set_style_pad_top(note, 2, 0);

    if (focus_row) {
        lv_obj_update_layout(form_);
        if (focus_ == kRowCount - 1 && note_) {
            lv_obj_scroll_to_view(note_, LV_ANIM_OFF);
        }
        else {
            lv_obj_scroll_to_view(focus_row, LV_ANIM_OFF);
        }
    }
}

void McpEditScreen::commit_active() {
    if (!input_) {
        return;
    }
    auto* server = view_model().model().selected_mcp_server();
    if (!server) {
        return;
    }
    const bool is_http = server->transport != "stdio";
    const char* raw = lv_textarea_get_text(input_);
    const std::string next = raw ? raw : "";
    if (focus_ == 0 && server->name != next) {
        server->name = next;
        dirty_ = true;
    }
    else if (focus_ == 2 && server->endpoint != next) {
        server->endpoint = next;
        dirty_ = true;
    }
    else if (focus_ == 3 && !is_http && server->args != next) {
        server->args = next;
        dirty_ = true;
    }
    else if (focus_ == 4 && is_http && server->token != next) {
        server->token = next;
        dirty_ = true;
    }
}

void McpEditScreen::move_focus(int delta) {
    commit_active();
    const int next = focus_ + delta;
    if (next < 0 || next >= kRowCount) {
        return;
    }
    focus_ = next;
    rebuild_form();
}

void McpEditScreen::toggle_transport() {
    commit_active();
    auto* server = view_model().model().selected_mcp_server();
    if (!server) {
        return;
    }
    server->transport = server->transport == "stdio" ? "http" : "stdio";
    dirty_ = true;
    rebuild_form();
}

bool McpEditScreen::save() {
    commit_active();
    auto* server = view_model().model().selected_mcp_server();
    if (!server) {
        return false;
    }
    if (server->name.empty()) {
        focus_ = 0;
        rebuild_form();
        view_model().set_hint("MCP 名称不能为空");
        return false;
    }
    if (server->endpoint.empty()) {
        focus_ = 2;
        rebuild_form();
        view_model().set_hint("地址或命令不能为空");
        return false;
    }
    if (server->transport != "stdio") {
        if (!valid_http_url(server->endpoint)) {
            focus_ = 2;
            rebuild_form();
            view_model().set_hint("HTTP 地址需以 http:// 或 https:// 开头");
            return false;
        }
    }
    else if (command_has_space(server->endpoint)) {
        focus_ = 2;
        rebuild_form();
        view_model().set_hint("命令不要含空格，参数请填到参数行");
        return false;
    }
    std::string error;
    if (!storage::save_mcp_servers(view_model().model().mcp_servers(), error)) {
        view_model().set_hint(error.c_str());
        return false;
    }
    dirty_ = false;
    view_model().set_mcp_edit_new(false);
    view_model().set_hint("MCP 配置已保存");
    view_model().back();
    return true;
}

void McpEditScreen::open_discard_confirm() {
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
    lv_obj_set_flex_align(card, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_START,
                          LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_row(card, 4, 0);

    auto* text = lv_label_create(card);
    lv_label_set_text(text, "有未保存的修改，放弃修改？");
    lv_obj_set_style_text_font(text, load_font(assets(), 10, true), 0);
    lv_obj_set_style_text_color(text, claude::color(claude::kTextPrimary), 0);

    auto* hint = lv_label_create(card);
    lv_label_set_text(hint, "Enter 放弃    Esc 继续编辑");
    lv_obj_set_style_text_font(hint, load_font(assets(), 8), 0);
    lv_obj_set_style_text_color(hint, claude::color(claude::kTextDim), 0);

    lv_obj_move_foreground(discard_confirm_);
}

void McpEditScreen::close_discard_confirm() {
    if (discard_confirm_ && lv_obj_is_valid(discard_confirm_)) {
        lv_obj_delete(discard_confirm_);
    }
    discard_confirm_ = nullptr;
}

void McpEditScreen::discard_changes() {
    close_discard_confirm();
    const bool was_new = view_model().mcp_edit_new();
    const int index = view_model().model().selected_mcp_index();
    if (has_original_) {
        if (auto* server = view_model().model().selected_mcp_server()) {
            *server = original_;
        }
    }
    if (was_new) {
        view_model().model().remove_mcp_server(index);
        view_model().set_mcp_edit_new(false);
    }
    dirty_ = false;
    view_model().back();
}

bool McpEditScreen::handle_key(uint32_t key, bool long_pressed) {
    if (discard_confirm_) {
        if (key == LV_KEY_ENTER || key == 'y' || key == 'Y') {
            discard_changes();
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
            if (view_model().mcp_edit_new()) {
                const int index = view_model().model().selected_mcp_index();
                view_model().model().remove_mcp_server(index);
                view_model().set_mcp_edit_new(false);
                view_model().back();
                return true;
            }
            return false;
        case LV_KEY_UP:
            move_focus(-1);
            return true;
        case LV_KEY_DOWN:
            move_focus(1);
            return true;
        case LV_KEY_LEFT:
        case LV_KEY_RIGHT:
            if (focus_ == 1) {
                toggle_transport();
                return true;
            }
            return false;
        case LV_KEY_ENTER:
            if (focus_ == 1) {
                toggle_transport();
                return true;
            }
            if (focus_ == kRowCount - 1) {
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
