/*
 * Claude Zero
 *
 * SPDX-License-Identifier: MIT
 */

#include "skill_edit_screen.h"

#include "asset_manager.h"
#include "claude_style.h"
#include "skill_store.h"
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

} // namespace

SkillEditScreen::SkillEditScreen(viewmodel::BaseViewModel& view_model, app::AssetManager& assets)
    : BaseScreen(view_model, assets) {
    init();
}

SkillEditScreen::~SkillEditScreen() = default;

void SkillEditScreen::build_content(lv_obj_t* content) {
    const bool is_new = view_model().skill_edit_new();
    view_model().set_title(is_new ? "新建技能" : "编辑技能");
    view_model().refresh_status();
    view_model().set_hint("直连模型与本机 Claude Code 共用");
    view_model().set_hints("Enter 下一项   末项保存   Esc 返回");

    if (const auto* skill = view_model().model().selected_skill()) {
        original_ = *skill;
        has_original_ = true;
    }

    form_ = lv_obj_create(content);
    claude::strip(form_);
    lv_obj_set_size(form_, LV_PCT(100), LV_PCT(100));
    lv_obj_set_style_pad_hor(form_, 8, 0);
    lv_obj_set_style_pad_ver(form_, 4, 0);
    lv_obj_set_style_pad_row(form_, 2, 0);
    lv_obj_set_flex_flow(form_, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_scroll_dir(form_, LV_DIR_VER);
    lv_obj_add_flag(form_, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_scrollbar_mode(form_, LV_SCROLLBAR_MODE_OFF);

    rebuild_form();
}

void SkillEditScreen::rebuild_form() {
    lv_obj_clean(form_);
    input_ = nullptr;
    note_ = nullptr;

    auto* skill = view_model().model().selected_skill();
    if (!skill) {
        return;
    }

    lv_obj_t* focus_row = nullptr;
    const char* labels[kRowCount] = {"名称", "描述", "指令", "保存"};
    const auto* label_font = load_font(assets(), 9);
    const auto* value_font = load_font(assets(), 9);
    const auto* mono_font = load_font(assets(), 8);

    for (int i = 0; i < kRowCount; ++i) {
        auto* row = lv_obj_create(form_);
        claude::strip(row);
        if (i == focus_) {
            focus_row = row;
        }
        lv_obj_set_size(row, LV_PCT(100), 20);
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
        lv_obj_set_width(label, 36);

        const bool text_input = i >= 0 && i <= 2;
        if (i == focus_ && text_input) {
            auto* value = lv_textarea_create(row);
            lv_textarea_set_one_line(value, true);
            if (i == 0) {
                lv_textarea_set_placeholder_text(value, "技能名称");
            }
            else if (i == 1) {
                lv_textarea_set_placeholder_text(value, "一句话说明技能用途，可留空");
            }
            else {
                lv_textarea_set_placeholder_text(value, "技能指令正文");
            }
            lv_obj_set_height(value, 17);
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
            const std::string current = i == 0   ? skill->name
                                        : i == 1 ? skill->description
                                                 : skill->prompt;
            lv_textarea_set_text(value, current.c_str());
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
            lv_obj_set_style_pad_hor(value, 4, 0);
            lv_obj_set_flex_flow(value, LV_FLEX_FLOW_ROW);
            lv_obj_set_flex_align(value, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER,
                                  LV_FLEX_ALIGN_CENTER);

            auto* text = lv_label_create(value);
            uint32_t color = claude::kTextPrimary;
            if (i == 0) {
                lv_label_set_text(text, skill->name.empty() ? "未填写" : skill->name.c_str());
                if (skill->name.empty()) {
                    color = claude::kWarning;
                }
            }
            else if (i == 1) {
                lv_label_set_text(text,
                                  skill->description.empty() ? "未填写" : skill->description.c_str());
                color = skill->description.empty() ? claude::kTextDim : claude::kTextPrimary;
            }
            else if (i == 2) {
                lv_label_set_text(text, skill->prompt.empty() ? "未填写" : skill->prompt.c_str());
                if (skill->prompt.empty()) {
                    color = claude::kWarning;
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
        }
    }

    auto* note = lv_label_create(form_);
    note_ = note;
    lv_label_set_text(note,
                      "保存后写入 ~/.claude/skills/<标识>/SKILL.md，两种模式共用；"
                      "停用会移入隔离目录，不再被加载");
    lv_obj_set_width(note, LV_PCT(100));
    lv_label_set_long_mode(note, LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_font(note, load_font(assets(), 7), 0);
    lv_obj_set_style_text_color(note, claude::color(claude::kTextDim), 0);
    lv_obj_set_style_pad_top(note, 3, 0);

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

void SkillEditScreen::commit_active() {
    if (!input_) {
        return;
    }
    auto* skill = view_model().model().selected_skill();
    if (!skill) {
        return;
    }
    const char* raw = lv_textarea_get_text(input_);
    const std::string next = raw ? raw : "";
    if (focus_ == 0 && skill->name != next) {
        skill->name = next;
        dirty_ = true;
    }
    else if (focus_ == 1 && skill->description != next) {
        skill->description = next;
        dirty_ = true;
    }
    else if (focus_ == 2 && skill->prompt != next) {
        skill->prompt = next;
        dirty_ = true;
    }
}

void SkillEditScreen::move_focus(int delta) {
    commit_active();
    const int next = focus_ + delta;
    if (next < 0 || next >= kRowCount) {
        return;
    }
    focus_ = next;
    rebuild_form();
}

bool SkillEditScreen::save() {
    commit_active();
    auto* skill = view_model().model().selected_skill();
    if (!skill) {
        return false;
    }
    if (skill->name.empty()) {
        focus_ = 0;
        rebuild_form();
        view_model().set_hint("技能名称不能为空");
        return false;
    }
    if (skill->prompt.empty()) {
        focus_ = 2;
        rebuild_form();
        view_model().set_hint("技能指令不能为空");
        return false;
    }
    std::string error;
    if (!storage::save_skill(*skill, error)) {
        view_model().set_hint(error.c_str());
        return false;
    }
    const std::string saved_id = skill->id;
    auto loaded = storage::load_skills();
    auto& model = view_model().model();
    model.skills() = std::move(loaded);
    for (std::size_t i = 0; i < model.skills().size(); ++i) {
        if (model.skills()[i].id == saved_id) {
            model.select_skill(static_cast<int>(i));
            break;
        }
    }
    dirty_ = false;
    view_model().set_skill_edit_new(false);
    view_model().set_hint("技能已保存");
    view_model().back();
    return true;
}

void SkillEditScreen::open_discard_confirm() {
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

void SkillEditScreen::close_discard_confirm() {
    if (discard_confirm_ && lv_obj_is_valid(discard_confirm_)) {
        lv_obj_delete(discard_confirm_);
    }
    discard_confirm_ = nullptr;
}

void SkillEditScreen::discard_changes() {
    close_discard_confirm();
    const bool was_new = view_model().skill_edit_new();
    int index = view_model().model().selected_skill_index();
    if (has_original_) {
        if (auto* skill = view_model().model().selected_skill()) {
            *skill = original_;
        }
    }
    if (was_new) {
        view_model().model().remove_skill(index);
        view_model().set_skill_edit_new(false);
    }
    dirty_ = false;
    view_model().back();
}

bool SkillEditScreen::handle_key(uint32_t key, bool long_pressed) {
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
            if (view_model().skill_edit_new()) {
                const int index = view_model().model().selected_skill_index();
                view_model().model().remove_skill(index);
                view_model().set_skill_edit_new(false);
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
