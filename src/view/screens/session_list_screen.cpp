/*
 * Claude Zero
 *
 * SPDX-License-Identifier: MIT
 */

#include "session_list_screen.h"

#include "asset_manager.h"
#include "claude_style.h"
#include "linux_input.h"
#include "session_store.h"
#include "theme.h"

#include <algorithm>
#include <vector>

namespace screen {

namespace claude = view::claude;
namespace {

const lv_font_t* load_font(app::AssetManager& assets, uint32_t size, bool bold = false) {
    auto* font = assets.load_standard_font(
        size, bold ? app::StandardFontWeight::Bold : app::StandardFontWeight::Regular);
    return font ? font : claude::fallback_font(size);
}

} // namespace

SessionListScreen::SessionListScreen(viewmodel::BaseViewModel& view_model, app::AssetManager& assets)
    : BaseScreen(view_model, assets) {
    init();
}

void SessionListScreen::build_content(lv_obj_t* content) {
    view_model().set_title("会话");
    view_model().refresh_status();
    view_model().set_hint("选择会话");
    view_model().set_hints("N 新建   D 删除   P 供应商   S 设置");

    list_ = lv_obj_create(content);
    claude::strip(list_);
    lv_obj_set_size(list_, LV_PCT(100), LV_PCT(100));
    lv_obj_set_style_pad_hor(list_, 8, 0);
    lv_obj_set_style_pad_ver(list_, 4, 0);
    lv_obj_set_flex_flow(list_, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(list_, 1, 0);

    rebuild_rows(content);
}

void SessionListScreen::rebuild_rows(lv_obj_t* content) {
    LV_UNUSED(content);
    rows_.clear();
    lv_obj_clean(list_);

    const auto& sessions = view_model().model().sessions();
    const int selected = view_model().model().selected_session_index();

    const auto* title_font = load_font(assets(), 10, true);
    const auto* preview_font = load_font(assets(), 9);
    const auto* time_font = load_font(assets(), 9);

    if (sessions.empty()) {
        auto* empty = lv_label_create(list_);
        lv_label_set_text(empty, "还没有会话\n按 N 新建会话");
        lv_obj_set_width(empty, LV_PCT(100));
        lv_obj_set_style_text_align(empty, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_set_style_text_font(empty, title_font, 0);
        lv_obj_set_style_text_color(empty, claude::color(claude::kTextSecondary), 0);
        lv_obj_set_style_pad_top(empty, 30, 0);
        return;
    }

    const int count = static_cast<int>(sessions.size());
    const int max_rows = 4;
    const int start = std::clamp(selected - 1, 0, std::max(0, count - max_rows));

    for (int row_slot = 0; row_slot < max_rows && start + row_slot < count; ++row_slot) {
        const int i = start + row_slot;
        const auto& session = sessions[static_cast<std::size_t>(i)];
        Row row;
        row.index = i;
        row.root = lv_obj_create(list_);
        claude::strip(row.root);
        lv_obj_set_size(row.root, LV_PCT(100), 30);
        lv_obj_set_style_radius(row.root, 4, 0);
        lv_obj_set_style_pad_hor(row.root, 6, 0);
        lv_obj_set_style_border_side(row.root, LV_BORDER_SIDE_LEFT, 0);
        lv_obj_set_style_border_width(row.root, 2, 0);
        lv_obj_set_style_border_color(row.root, claude::color(claude::kBackground), 0);
        lv_obj_set_flex_flow(row.root, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(row.root, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER,
                              LV_FLEX_ALIGN_CENTER);

        auto* body = lv_obj_create(row.root);
        claude::strip(body);
        lv_obj_set_size(body, LV_PCT(100), LV_PCT(100));
        lv_obj_set_flex_grow(body, 1);
        lv_obj_set_flex_flow(body, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_flex_align(body, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_START,
                              LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_row(body, 1, 0);

        row.title = lv_label_create(body);
        lv_label_set_text(row.title, session.title.c_str());
        lv_obj_set_style_text_font(row.title, title_font, 0);
        lv_obj_set_style_text_color(row.title, claude::color(claude::kTextPrimary), 0);
        lv_label_set_long_mode(row.title, LV_LABEL_LONG_DOT);
        lv_obj_set_width(row.title, 220);
        lv_obj_set_height(row.title, title_font->line_height);

        row.preview = lv_label_create(body);
        lv_label_set_text(row.preview, session.preview.c_str());
        lv_obj_set_style_text_font(row.preview, preview_font, 0);
        lv_obj_set_style_text_color(row.preview, claude::color(claude::kTextSecondary), 0);
        lv_label_set_long_mode(row.preview, LV_LABEL_LONG_DOT);
        lv_obj_set_width(row.preview, 220);
        lv_obj_set_height(row.preview, preview_font->line_height);

        row.time = lv_label_create(row.root);
        lv_label_set_text(row.time, session.time.c_str());
        lv_obj_set_style_text_font(row.time, time_font, 0);
        lv_obj_set_style_text_color(row.time, claude::color(claude::kTextDim), 0);
        lv_obj_set_width(row.time, 52);
        lv_obj_set_style_text_align(row.time, LV_TEXT_ALIGN_RIGHT, 0);

        if (i == selected) {
            lv_obj_set_style_bg_color(row.root, claude::color(claude::kSelected), 0);
            lv_obj_set_style_bg_opa(row.root, LV_OPA_COVER, 0);
            lv_obj_set_style_border_color(row.root, claude::color(claude::kAccent), 0);
        }

        rows_.push_back(row);
    }
}

void SessionListScreen::refresh_selection() {
    const int selected = view_model().model().selected_session_index();
    for (auto& row : rows_) {
        const bool active = row.index == selected;
        lv_obj_set_style_bg_opa(row.root, active ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
        lv_obj_set_style_bg_color(row.root, claude::color(claude::kSelected), 0);
        lv_obj_set_style_border_color(
            row.root, claude::color(active ? claude::kAccent : claude::kBackground), 0);
        if (active) {
            lv_obj_scroll_to_view(row.root, LV_ANIM_OFF);
        }
    }
}

void SessionListScreen::open_delete_confirm() {
    const auto* session = view_model().model().selected_session();
    if (!session || delete_confirm_) {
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
    lv_obj_set_size(card, 260, 78);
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
    lv_label_set_text(title, ("删除会话「" + session->title + "」？").c_str());
    lv_obj_set_style_text_font(title, load_font(assets(), 10, true), 0);
    lv_obj_set_style_text_color(title, claude::color(claude::kDanger), 0);

    auto* detail = lv_label_create(card);
    lv_label_set_text(detail, "会话记录会从设备中移除，无法撤销。");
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

void SessionListScreen::close_delete_confirm() {
    if (delete_confirm_ && lv_obj_is_valid(delete_confirm_)) {
        lv_obj_delete(delete_confirm_);
    }
    delete_confirm_ = nullptr;
}

void SessionListScreen::confirm_delete() {
    const int index = view_model().model().selected_session_index();
    const auto* session = view_model().model().selected_session();
    const std::string id = session ? session->id : std::string();
    close_delete_confirm();
    if (id.empty()) {
        return;
    }
    std::string error;
    if (!storage::delete_session_file(id, error)) {
        view_model().set_hint("删除会话失败");
        return;
    }
    view_model().model().remove_session(index);
    view_model().set_hint("已删除会话");
    rebuild_rows(nullptr);
}

bool SessionListScreen::handle_key(uint32_t key, bool long_pressed) {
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
            view_model().select_previous_session();
            rebuild_rows(nullptr);
            return true;
        case LV_KEY_DOWN:
            view_model().select_next_session();
            rebuild_rows(nullptr);
            return true;
        case LV_KEY_ENTER: {
            auto* summary = view_model().model().selected_session();
            if (!summary) {
                view_model().new_session();
                return true;
            }
            std::vector<model::ChatLine> lines;
            std::string error;
            storage::load_session_lines(summary->id, lines, error);
            auto& model = view_model().model();
            model.chat_lines() = std::move(lines);
            model.set_current_session_id(summary->id);
            model.set_generating(false);
            view_model().open_selected_session();
            return true;
        }
        case 'n':
        case 'N':
            view_model().new_session();
            return true;
        case 'd':
        case 'D':
            open_delete_confirm();
            return true;
        case 'p':
        case 'P':
            view_model().show_providers();
            return true;
        case 's':
        case 'S':
            view_model().show_settings();
            return true;
        default:
            return false;
    }
}

} // namespace screen