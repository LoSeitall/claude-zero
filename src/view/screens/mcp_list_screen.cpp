/*
 * Claude Zero
 *
 * SPDX-License-Identifier: MIT
 */

#include "mcp_list_screen.h"

#include "asset_manager.h"
#include "claude_style.h"
#include "mcp_store.h"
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

const char* transport_text(const std::string& transport) {
    return transport == "stdio" ? "STDIO" : "HTTP";
}

} // namespace

McpListScreen::McpListScreen(viewmodel::BaseViewModel& view_model, app::AssetManager& assets)
    : BaseScreen(view_model, assets) {
    init();
}

void McpListScreen::build_content(lv_obj_t* content) {
    view_model().set_title("MCP 服务");
    view_model().refresh_status();
    view_model().set_hint("技能与 MCP 由两种模式共用");
    view_model().set_hints("E 编辑   N 新建   D 删除   T 启停");

    list_ = lv_obj_create(content);
    claude::strip(list_);
    lv_obj_set_size(list_, LV_PCT(100), LV_PCT(100));
    lv_obj_set_style_pad_hor(list_, 8, 0);
    lv_obj_set_style_pad_ver(list_, 4, 0);
    lv_obj_set_flex_flow(list_, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(list_, 1, 0);

    const auto* selected = view_model().model().selected_mcp_server();
    reload_servers(selected ? selected->id : "");
    rebuild_rows();
}

void McpListScreen::reload_servers(const std::string& select_id) {
    auto loaded = storage::load_mcp_servers();
    auto& model = view_model().model();
    model.mcp_servers() = std::move(loaded);
    int index = 0;
    if (!select_id.empty()) {
        for (std::size_t i = 0; i < model.mcp_servers().size(); ++i) {
            if (model.mcp_servers()[i].id == select_id) {
                index = static_cast<int>(i);
                break;
            }
        }
    }
    else {
        index = model.selected_mcp_index();
    }
    model.select_mcp(index);
}

void McpListScreen::rebuild_rows() {
    rows_.clear();
    lv_obj_clean(list_);

    const auto& servers = view_model().model().mcp_servers();
    const int selected = view_model().model().selected_mcp_index();

    const auto* name_font = load_font(assets(), 10, true);
    const auto* line_font = load_font(assets(), 8);
    const auto* tag_font = load_font(assets(), 7);

    if (servers.empty()) {
        auto* empty = lv_label_create(list_);
        lv_label_set_text(empty, "还没有 MCP 服务\n按 N 新建 MCP 服务");
        lv_obj_set_width(empty, LV_PCT(100));
        lv_obj_set_style_text_align(empty, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_set_style_text_font(empty, name_font, 0);
        lv_obj_set_style_text_color(empty, claude::color(claude::kTextSecondary), 0);
        lv_obj_set_style_pad_top(empty, 30, 0);
        return;
    }

    const int count = static_cast<int>(servers.size());
    const int max_rows = 4;
    const int start = std::clamp(selected - 1, 0, std::max(0, count - max_rows));

    for (int row_slot = 0; row_slot < max_rows && start + row_slot < count; ++row_slot) {
        const int i = start + row_slot;
        const auto& server = servers[static_cast<std::size_t>(i)];
        Row row;
        row.index = i;
        row.root = lv_obj_create(list_);
        claude::strip(row.root);
        lv_obj_set_size(row.root, LV_PCT(100), 30);
        lv_obj_set_style_radius(row.root, 4, 0);
        lv_obj_set_style_pad_hor(row.root, 5, 0);
        lv_obj_set_style_border_side(row.root, LV_BORDER_SIDE_LEFT, 0);
        lv_obj_set_style_border_width(row.root, 2, 0);
        lv_obj_set_style_border_color(row.root, claude::color(claude::kBackground), 0);
        lv_obj_set_flex_flow(row.root, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(row.root, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER,
                              LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_column(row.root, 6, 0);

        auto* dot = lv_obj_create(row.root);
        claude::strip(dot);
        lv_obj_set_size(dot, 5, 5);
        lv_obj_set_style_radius(dot, LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_bg_opa(dot, LV_OPA_COVER, 0);
        lv_obj_set_style_bg_color(
            dot, claude::color(server.enabled ? claude::kSuccess : claude::kTextDim), 0);

        auto* info = lv_obj_create(row.root);
        claude::strip(info);
        lv_obj_set_size(info, LV_PCT(100), LV_PCT(100));
        lv_obj_set_flex_grow(info, 1);
        lv_obj_set_flex_flow(info, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_flex_align(info, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_START,
                              LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_row(info, 1, 0);

        auto* title_row = lv_obj_create(info);
        claude::strip(title_row);
        lv_obj_set_size(title_row, LV_PCT(100), 14);
        lv_obj_set_flex_flow(title_row, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(title_row, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER,
                              LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_column(title_row, 4, 0);

        auto* name = lv_label_create(title_row);
        lv_label_set_text(name, server.name.c_str());
        lv_obj_set_style_text_font(name, name_font, 0);
        lv_obj_set_style_text_color(name, claude::color(claude::kTextPrimary), 0);
        lv_label_set_long_mode(name, LV_LABEL_LONG_DOT);
        lv_obj_set_width(name, 110);
        lv_obj_set_height(name, name_font->line_height);

        auto* tag = lv_label_create(title_row);
        lv_label_set_text(tag, transport_text(server.transport));
        lv_obj_set_style_text_font(tag, tag_font, 0);
        lv_obj_set_style_text_color(tag, claude::color(claude::kTool), 0);
        lv_obj_set_style_bg_color(tag, claude::color(claude::kBlueSoft), 0);
        lv_obj_set_style_bg_opa(tag, LV_OPA_COVER, 0);
        lv_obj_set_style_border_color(tag, claude::color(0x2E3A63), 0);
        lv_obj_set_style_border_width(tag, 1, 0);
        lv_obj_set_style_radius(tag, 2, 0);
        lv_obj_set_style_pad_hor(tag, 3, 0);

        auto* state = lv_label_create(title_row);
        lv_label_set_text(state, server.enabled ? "启用" : "停用");
        lv_obj_set_style_text_font(state, tag_font, 0);
        lv_obj_set_style_text_color(
            state, claude::color(server.enabled ? claude::kSuccess : claude::kTextDim), 0);

        auto* detail = lv_label_create(info);
        std::string detail_text = server.endpoint;
        if (server.transport == "stdio" && !server.args.empty()) {
            detail_text += " " + server.args;
        }
        lv_label_set_text(detail, detail_text.c_str());
        lv_obj_set_style_text_font(detail, line_font, 0);
        lv_obj_set_style_text_color(detail, claude::color(claude::kTextSecondary), 0);
        lv_obj_set_width(detail, 250);
        lv_label_set_long_mode(detail, LV_LABEL_LONG_DOT);
        lv_obj_set_height(detail, line_font->line_height);

        if (i == selected) {
            lv_obj_set_style_bg_color(row.root, claude::color(claude::kSelected), 0);
            lv_obj_set_style_bg_opa(row.root, LV_OPA_COVER, 0);
            lv_obj_set_style_border_color(row.root, claude::color(claude::kAccent), 0);
        }
        rows_.push_back(row);
    }
}

void McpListScreen::add_server() {
    model::McpServerConfig server;
    server.name = "新 MCP";
    server.transport = "http";
    server.endpoint = "https://";
    server.enabled = true;
    view_model().model().add_mcp_server(server);
    rebuild_rows();
    view_model().edit_selected_mcp_server();
    view_model().set_mcp_edit_new(true);
}

void McpListScreen::toggle_selected() {
    auto* server = view_model().model().selected_mcp_server();
    if (!server) {
        return;
    }
    const bool next = !server->enabled;
    server->enabled = next;
    std::string error;
    if (!storage::save_mcp_servers(view_model().model().mcp_servers(), error)) {
        server->enabled = !next;
        view_model().set_hint(error.c_str());
        return;
    }
    view_model().set_hint(next ? "MCP 服务已启用" : "MCP 服务已停用");
    rebuild_rows();
}

void McpListScreen::open_delete_confirm() {
    const auto* server = view_model().model().selected_mcp_server();
    if (!server || delete_confirm_) {
        return;
    }
    delete_confirm_ = lv_obj_create(root());
    claude::strip(delete_confirm_);
    lv_obj_set_size(delete_confirm_, view::kScreenWidth, view::kScreenHeight);
    lv_obj_align(delete_confirm_, LV_ALIGN_CENTER, 0, 0);
    lv_obj_set_style_bg_color(delete_confirm_, claude::color(0x07090D), 0);
    lv_obj_set_style_bg_opa(delete_confirm_, LV_OPA_50, 0);
    lv_obj_add_flag(delete_confirm_, LV_OBJ_FLAG_CLICKABLE);

    auto* card = lv_obj_create(delete_confirm_);
    claude::strip(card);
    lv_obj_set_size(card, 260, 82);
    lv_obj_align(card, LV_ALIGN_CENTER, 0, 0);
    lv_obj_set_style_bg_color(card, claude::color(claude::kPanel), 0);
    lv_obj_set_style_bg_opa(card, LV_OPA_COVER, 0);
    lv_obj_set_style_border_color(card, claude::color(claude::kDanger), 0);
    lv_obj_set_style_border_width(card, 1, 0);
    lv_obj_set_style_border_side(card, LV_BORDER_SIDE_FULL, 0);
    lv_obj_set_style_radius(card, 6, 0);
    lv_obj_set_style_pad_all(card, 8, 0);
    lv_obj_set_flex_flow(card, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(card, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_START,
                          LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_row(card, 4, 0);

    auto* title = lv_label_create(card);
    lv_label_set_text(title, ("删除 MCP「" + server->name + "」？").c_str());
    lv_obj_set_style_text_font(title, load_font(assets(), 10, true), 0);
    lv_obj_set_style_text_color(title, claude::color(claude::kDanger), 0);

    auto* detail = lv_label_create(card);
    lv_label_set_text(detail, "将同时移除该服务的令牌配置，无法撤销。");
    lv_obj_set_width(detail, 240);
    lv_label_set_long_mode(detail, LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_font(detail, load_font(assets(), 9), 0);
    lv_obj_set_style_text_color(detail, claude::color(claude::kTextSecondary), 0);

    auto* action = lv_label_create(card);
    lv_label_set_text(action, "Enter 确认删除    Esc 取消");
    lv_obj_set_style_text_font(action, load_font(assets(), 8), 0);
    lv_obj_set_style_text_color(action, claude::color(claude::kTextDim), 0);

    lv_obj_move_foreground(delete_confirm_);
}

void McpListScreen::close_delete_confirm() {
    if (delete_confirm_ && lv_obj_is_valid(delete_confirm_)) {
        lv_obj_delete(delete_confirm_);
    }
    delete_confirm_ = nullptr;
}

void McpListScreen::confirm_delete() {
    const int index = view_model().model().selected_mcp_index();
    close_delete_confirm();
    auto backup = view_model().model().mcp_servers();
    view_model().model().remove_mcp_server(index);
    std::string error;
    if (!storage::save_mcp_servers(view_model().model().mcp_servers(), error)) {
        view_model().model().mcp_servers() = std::move(backup);
        view_model().model().select_mcp(index);
        view_model().set_hint(error.c_str());
        return;
    }
    view_model().set_hint("已删除 MCP 服务");
    rebuild_rows();
}

bool McpListScreen::handle_key(uint32_t key, bool long_pressed) {
    if (delete_confirm_) {
        if (key == LV_KEY_ENTER || key == 'y' || key == 'Y') {
            confirm_delete();
        }
        else if (key == LV_KEY_ESC || key == 'n' || key == 'N') {
            close_delete_confirm();
        }
        return true;
    }

    if (long_pressed) {
        return false;
    }

    switch (key) {
        case LV_KEY_UP:
            view_model().model().move_mcp_selection(-1);
            rebuild_rows();
            return true;
        case LV_KEY_DOWN:
            view_model().model().move_mcp_selection(1);
            rebuild_rows();
            return true;
        case LV_KEY_ENTER:
        case 'e':
        case 'E':
            view_model().edit_selected_mcp_server();
            return true;
        case 'n':
        case 'N':
            add_server();
            return true;
        case 't':
        case 'T':
            toggle_selected();
            return true;
        case 'd':
        case 'D':
            open_delete_confirm();
            return true;
        default:
            return false;
    }
}

} // namespace screen
