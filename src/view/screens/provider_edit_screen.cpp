/*
 * Claude Zero
 *
 * SPDX-License-Identifier: MIT
 */

#include "provider_edit_screen.h"

#include "asset_manager.h"
#include "claude_style.h"
#include "provider_store.h"
#include "theme.h"

namespace screen {

namespace claude = view::claude;
namespace {

const lv_font_t* load_font(app::AssetManager& assets, uint32_t size, bool bold = false) {
    auto* font = assets.load_standard_font(
        size, bold ? app::StandardFontWeight::Bold : app::StandardFontWeight::Regular);
    return font ? font : claude::fallback_font(size);
}

const char* protocol_text(const std::string& protocol) {
    return protocol == "anthropic_messages" ? "Anthropic Messages" : "OpenAI Chat";
}

} // namespace

ProviderEditScreen::ProviderEditScreen(viewmodel::BaseViewModel& view_model,
                                       app::AssetManager& assets)
    : BaseScreen(view_model, assets) {
    init();
}

ProviderEditScreen::~ProviderEditScreen() = default;

void ProviderEditScreen::build_content(lv_obj_t* content) {
    view_model().set_title("编辑供应商");
    const auto* provider = view_model().model().selected_provider();
    if (provider) {
        original_ = *provider;
        has_original_ = true;
        view_model().set_status(provider->name.c_str());
    }
    view_model().set_hint("地址与模型可直接输入");
    view_model().set_hints("Enter 下一项   末项保存");

    form_ = lv_obj_create(content);
    claude::strip(form_);
    lv_obj_set_size(form_, LV_PCT(100), LV_PCT(100));
    lv_obj_set_style_pad_hor(form_, 8, 0);
    lv_obj_set_style_pad_ver(form_, 6, 0);
    lv_obj_set_flex_flow(form_, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(form_, 2, 0);

    rebuild_form();
}

void ProviderEditScreen::rebuild_form() {
    lv_obj_clean(form_);
    input_ = nullptr;

    auto* provider = view_model().model().selected_provider();
    if (!provider) {
        return;
    }

    const char* labels[] = {"名称", "协议", "地址", "模型", "密钥"};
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
        lv_obj_set_width(label, 42);

        if (i == focus_ && (i == 0 || i == 2 || i == 3 || i == 4)) {
            auto* value = lv_textarea_create(row);
            lv_textarea_set_one_line(value, true);
            if (i == 4) {
                lv_textarea_set_password_mode(value, true);
                lv_textarea_set_placeholder_text(value, "输入 API Key");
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
            const char* current = i == 0 ? provider->name.c_str()
                                         : (i == 2 ? provider->base_url.c_str()
                                                   : (i == 3 ? provider->model.c_str()
                                                             : provider->api_key.c_str()));
            lv_textarea_set_text(value, current);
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
            bool empty = false;
            if (i == 1) {
                lv_label_set_text(text, protocol_text(provider->protocol));
            }
            else if (i == 4) {
                empty = provider->api_key.empty();
                lv_label_set_text(text, empty ? "未配置" : "********    已保存");
            }
            else {
                const std::string& field =
                    i == 0 ? provider->name : (i == 2 ? provider->base_url : provider->model);
                empty = field.empty();
                lv_label_set_text(text, empty ? "未配置" : field.c_str());
            }
            lv_obj_set_style_text_font(text, value_font, 0);
            lv_obj_set_style_text_color(
                text, claude::color(empty ? claude::kWarning : claude::kTextPrimary), 0);
            lv_obj_set_flex_grow(text, 1);
            lv_label_set_long_mode(text, LV_LABEL_LONG_DOT);
            lv_obj_set_width(text, 170);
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
    lv_label_set_text(note, "路径自动补全，可覆盖请求头");
    lv_obj_set_style_text_font(note, load_font(assets(), 8), 0);
    lv_obj_set_style_text_color(note, claude::color(claude::kTextDim), 0);
    lv_obj_set_style_pad_top(note, 2, 0);
}

void ProviderEditScreen::commit_active() {
    if (!input_) {
        return;
    }
    auto* provider = view_model().model().selected_provider();
    if (!provider) {
        return;
    }
    const char* value = lv_textarea_get_text(input_);
    const std::string next = value ? value : "";
    bool changed = false;
    if (focus_ == 0 && provider->name != next) {
        provider->name = next;
        changed = true;
    }
    else if (focus_ == 2 && provider->base_url != next) {
        provider->base_url = next;
        changed = true;
    }
    else if (focus_ == 3 && provider->model != next) {
        provider->model = next;
        changed = true;
    }
    else if (focus_ == 4 && provider->api_key != next) {
        provider->api_key = next;
        changed = true;
    }
    if (changed) {
        dirty_ = true;
    }
}

void ProviderEditScreen::move_focus(int delta) {
    commit_active();
    const int next = focus_ + delta;
    if (next < 0 || next > 4) {
        return;
    }
    focus_ = next;
    rebuild_form();
}

bool ProviderEditScreen::save() {
    commit_active();
    auto* provider = view_model().model().selected_provider();
    if (!provider) {
        return false;
    }
    if (provider->name.empty()) {
        focus_ = 0;
        rebuild_form();
        view_model().set_hint("名称不能为空");
        return false;
    }
    const bool url_valid =
        (provider->base_url.rfind("http://", 0) == 0 && provider->base_url.size() > 7) ||
        (provider->base_url.rfind("https://", 0) == 0 && provider->base_url.size() > 8);
    if (!url_valid) {
        focus_ = 2;
        rebuild_form();
        view_model().set_hint("地址需以 http:// 或 https:// 开头");
        return false;
    }
    if (provider->model.empty()) {
        focus_ = 3;
        rebuild_form();
        view_model().set_hint("模型不能为空");
        return false;
    }
    if (provider->api_key.empty()) {
        focus_ = 4;
        rebuild_form();
        view_model().set_hint("API Key 不能为空");
        return false;
    }
    provider->status = "待测试";
    provider->available = false;
    std::string error;
    if (!storage::save_providers(view_model().model(), error)) {
        view_model().set_hint("配置保存失败");
        return false;
    }
    dirty_ = false;
    view_model().set_provider_edit_new(false);
    view_model().set_hint("已保存，建议测试连接");
    view_model().show_providers();
    return true;
}

void ProviderEditScreen::open_discard_confirm() {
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

void ProviderEditScreen::close_discard_confirm() {
    if (discard_confirm_ && lv_obj_is_valid(discard_confirm_)) {
        lv_obj_delete(discard_confirm_);
    }
    discard_confirm_ = nullptr;
}

bool ProviderEditScreen::handle_key(uint32_t key, bool long_pressed) {
    if (discard_confirm_) {
        if (key == LV_KEY_ENTER || key == 'y' || key == 'Y') {
            close_discard_confirm();
            const bool was_new = view_model().provider_edit_new();
            if (has_original_) {
                if (auto* provider = view_model().model().selected_provider()) {
                    *provider = original_;
                }
            }
            if (was_new) {
                const int index = view_model().model().selected_provider_index();
                if (index >= 0) {
                    view_model().model().remove_provider(index);
                }
                view_model().set_provider_edit_new(false);
            }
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
            if (view_model().provider_edit_new()) {
                const int index = view_model().model().selected_provider_index();
                if (index >= 0) {
                    view_model().model().remove_provider(index);
                }
                view_model().set_provider_edit_new(false);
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
        case LV_KEY_ENTER:
            if (focus_ == 1) {
                commit_active();
                auto* provider = view_model().model().selected_provider();
                if (provider) {
                    provider->protocol = provider->protocol == "anthropic_messages"
                                             ? "openai_chat"
                                             : "anthropic_messages";
                    provider->auth_type = provider->protocol == "openai_chat"
                                              ? "bearer"
                                              : "x-api-key";
                    dirty_ = true;
                }
                rebuild_form();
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