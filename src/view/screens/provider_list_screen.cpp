/*
 * Claude Zero
 *
 * SPDX-License-Identifier: MIT
 */

#include "provider_list_screen.h"

#include "asset_manager.h"
#include "claude_style.h"
#include "provider_store.h"
#include "theme.h"

#include <algorithm>

namespace screen {

namespace claude = view::claude;
namespace {

const lv_font_t* load_font(app::AssetManager& assets, uint32_t size, bool bold = false) {
    auto* font = assets.load_standard_font(
        size, bold ? app::StandardFontWeight::Bold : app::StandardFontWeight::Regular);
    return font ? font : claude::fallback_font(size);
}

const char* protocol_label(const std::string& protocol) {
    return protocol == "anthropic_messages" ? "Anthropic" : "OpenAI";
}

} // namespace

ProviderListScreen::ProviderListScreen(viewmodel::BaseViewModel& view_model,
                                       app::AssetManager& assets)
    : BaseScreen(view_model, assets) {
    init();
}

void ProviderListScreen::build_content(lv_obj_t* content) {
    view_model().set_title("供应商");
    view_model().refresh_status();
    view_model().set_hint("Enter 设为当前");
    view_model().set_hints("E 编辑   T 测试   N 新建   D 删除");

    list_ = lv_obj_create(content);
    claude::strip(list_);
    lv_obj_set_size(list_, LV_PCT(100), LV_PCT(100));
    lv_obj_set_style_pad_hor(list_, 8, 0);
    lv_obj_set_style_pad_ver(list_, 4, 0);
    lv_obj_set_flex_flow(list_, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(list_, 1, 0);

    rebuild_rows();
}

void ProviderListScreen::rebuild_rows() {
    rows_.clear();
    lv_obj_clean(list_);

    const auto& providers = view_model().model().providers();
    const int selected = view_model().model().selected_provider_index();
    const int active = view_model().model().active_provider_index();

    const auto* name_font = load_font(assets(), 10, true);
    const auto* line_font = load_font(assets(), 8);
    const auto* tag_font = load_font(assets(), 7);
    const auto* proto_font = load_font(assets(), 8);

    if (providers.empty()) {
        auto* empty = lv_label_create(list_);
        lv_label_set_text(empty, "还没有供应商\n按 N 新建供应商");
        lv_obj_set_width(empty, LV_PCT(100));
        lv_obj_set_style_text_align(empty, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_set_style_text_font(empty, name_font, 0);
        lv_obj_set_style_text_color(empty, claude::color(claude::kTextSecondary), 0);
        lv_obj_set_style_pad_top(empty, 30, 0);
        return;
    }

    const int count = static_cast<int>(providers.size());
    const int max_rows = 4;
    const int start = std::clamp(selected - 1, 0, std::max(0, count - max_rows));

    for (int row_slot = 0; row_slot < max_rows && start + row_slot < count; ++row_slot) {
        const int i = start + row_slot;
        const auto& provider = providers[static_cast<std::size_t>(i)];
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

        row.dot = lv_obj_create(row.root);
        claude::strip(row.dot);
        lv_obj_set_size(row.dot, 5, 5);
        lv_obj_set_style_radius(row.dot, LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_bg_opa(row.dot, LV_OPA_COVER, 0);
        uint32_t dot_color = claude::kTextDim;
        if (provider.available) {
            dot_color = provider.status == "待测试" ? claude::kWarning : claude::kSuccess;
        }
        else if (provider.status.rfind("失败", 0) == 0) {
            dot_color = claude::kWarning;
        }
        lv_obj_set_style_bg_color(row.dot, claude::color(dot_color), 0);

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
        lv_label_set_text(name, provider.name.c_str());
        lv_obj_set_style_text_font(name, name_font, 0);
        lv_obj_set_style_text_color(name, claude::color(claude::kTextPrimary), 0);
        lv_label_set_long_mode(name, LV_LABEL_LONG_DOT);
        lv_obj_set_width(name, 90);
        lv_obj_set_height(name, name_font->line_height);

        auto* tag = lv_label_create(title_row);
        lv_label_set_text(tag, protocol_label(provider.protocol));
        lv_obj_set_style_text_font(tag, tag_font, 0);
        lv_obj_set_style_text_color(tag, claude::color(claude::kTool), 0);
        lv_obj_set_style_bg_color(tag, claude::color(claude::kBlueSoft), 0);
        lv_obj_set_style_bg_opa(tag, LV_OPA_COVER, 0);
        lv_obj_set_style_border_color(tag, claude::color(0x2E3A63), 0);
        lv_obj_set_style_border_width(tag, 1, 0);
        lv_obj_set_style_radius(tag, 2, 0);
        lv_obj_set_style_pad_hor(tag, 3, 0);

        if (i == active) {
            row.current = lv_label_create(title_row);
            lv_label_set_text(row.current, "当前");
            lv_obj_set_style_text_font(row.current, tag_font, 0);
            lv_obj_set_style_text_color(row.current, claude::color(0xFFB39B), 0);
            lv_obj_set_style_bg_color(row.current, claude::color(claude::kAccentSoft), 0);
            lv_obj_set_style_bg_opa(row.current, LV_OPA_COVER, 0);
            lv_obj_set_style_border_color(row.current, claude::color(0x5F3428), 0);
            lv_obj_set_style_border_width(row.current, 1, 0);
            lv_obj_set_style_radius(row.current, 2, 0);
            lv_obj_set_style_pad_hor(row.current, 3, 0);
        }

        auto* detail = lv_label_create(info);
        std::string detail_text = provider.model + " · " + provider.base_url;
        if (provider.status.rfind("失败", 0) == 0) {
            detail_text += " · " + provider.status;
        }
        lv_label_set_text(detail, detail_text.c_str());
        lv_obj_set_style_text_font(detail, line_font, 0);
        lv_obj_set_style_text_color(detail, claude::color(claude::kTextSecondary), 0);
        lv_obj_set_width(detail, 195);
        lv_label_set_long_mode(detail, LV_LABEL_LONG_DOT);
        lv_obj_set_height(detail, line_font->line_height);

        auto* proto = lv_label_create(row.root);
        lv_label_set_text(proto, provider.supports_tools ? "工具 开启" : "工具 关闭");
        lv_obj_set_style_text_font(proto, proto_font, 0);
        lv_obj_set_style_text_color(proto, claude::color(claude::kTextDim), 0);
        lv_obj_set_width(proto, 52);
        lv_obj_set_style_text_align(proto, LV_TEXT_ALIGN_RIGHT, 0);

        if (i == selected) {
            lv_obj_set_style_bg_color(row.root, claude::color(claude::kSelected), 0);
            lv_obj_set_style_bg_opa(row.root, LV_OPA_COVER, 0);
            lv_obj_set_style_border_color(row.root, claude::color(claude::kAccent), 0);
        }

        rows_.push_back(row);
    }
}

void ProviderListScreen::refresh_selection() {
    const int selected = view_model().model().selected_provider_index();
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

void ProviderListScreen::add_provider() {
    model::ProviderProfile profile;
    profile.id = "custom-" + std::to_string(view_model().model().providers().size() + 1);
    profile.name = "新供应商";
    profile.protocol = "anthropic_messages";
    profile.base_url = "https://";
    profile.model = "";
    profile.status = "待测试";
    profile.available = false;
    view_model().model().add_provider(profile);
    rebuild_rows();
    view_model().edit_selected_provider();
    view_model().set_provider_edit_new(true);
}

void ProviderListScreen::open_delete_confirm() {
    const auto* provider = view_model().model().selected_provider();
    if (!provider || delete_confirm_) {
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
    lv_label_set_text(title, ("删除供应商「" + provider->name + "」？").c_str());
    lv_obj_set_style_text_font(title, load_font(assets(), 10, true), 0);
    lv_obj_set_style_text_color(title, claude::color(claude::kDanger), 0);

    auto* detail = lv_label_create(card);
    lv_label_set_text(detail, "将同时移除该供应商已保存的密钥，无法撤销。");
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

void ProviderListScreen::close_delete_confirm() {
    if (delete_confirm_ && lv_obj_is_valid(delete_confirm_)) {
        lv_obj_delete(delete_confirm_);
    }
    delete_confirm_ = nullptr;
}

void ProviderListScreen::confirm_delete() {
    const int index = view_model().model().selected_provider_index();
    close_delete_confirm();
    view_model().model().remove_provider(index);
    std::string error;
    if (!storage::save_providers(view_model().model(), error)) {
        view_model().set_hint("删除后保存失败");
    }
    else {
        view_model().set_hint("已删除供应商");
    }
    view_model().refresh_status();
    rebuild_rows();
}

bool ProviderListScreen::handle_key(uint32_t key, bool long_pressed) {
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
            view_model().select_previous_provider();
            rebuild_rows();
            return true;
        case LV_KEY_DOWN:
            view_model().select_next_provider();
            rebuild_rows();
            return true;
        case LV_KEY_ENTER:
            view_model().set_selected_provider_active();
            {
                std::string error;
                storage::save_providers(view_model().model(), error);
            }
            rebuild_rows();
            return true;
        case 'e':
        case 'E':
            view_model().edit_selected_provider();
            return true;
        case 't':
        case 'T':
            view_model().test_selected_provider();
            return true;
        case 'n':
        case 'N':
            add_provider();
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