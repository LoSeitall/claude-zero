/*
 * Claude Zero
 *
 * SPDX-License-Identifier: MIT
 */

#include "chat_screen.h"

#include "agent_tools.h"
#include "bridge_client.h"
#include "claude_code_client.h"
#include "claude_config_store.h"
#include "asset_manager.h"
#include "claude_style.h"
#include "context_window.h"
#include "linux_input.h"
#include "logger.h"
#include "provider_client.h"
#include "session_store.h"
#include "theme.h"

#include <algorithm>
#include <chrono>

namespace screen {

namespace claude = view::claude;
namespace {

const lv_font_t* load_font(app::AssetManager& assets, uint32_t size, bool bold = false) {
    auto* font = assets.load_standard_font(
        size, bold ? app::StandardFontWeight::Bold : app::StandardFontWeight::Regular);
    return font ? font : claude::fallback_font(size);
}

std::size_t utf8_step(const std::string& text, std::size_t offset) {
    if (offset >= text.size()) {
        return offset;
    }
    const auto lead = static_cast<unsigned char>(text[offset]);
    std::size_t length = 1;
    if ((lead & 0x80U) == 0) {
        length = 1;
    }
    else if ((lead & 0xE0U) == 0xC0U) {
        length = 2;
    }
    else if ((lead & 0xF0U) == 0xE0U) {
        length = 3;
    }
    else if ((lead & 0xF8U) == 0xF0U) {
        length = 4;
    }
    return std::min(text.size(), offset + length);
}

std::size_t utf8_codepoint_count(const std::string& text) {
    std::size_t count = 0;
    for (std::size_t offset = 0; offset < text.size(); offset = utf8_step(text, offset)) {
        ++count;
    }
    return count;
}

bool g_ime_chinese_mode = false;

long long now_ms() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(
               std::chrono::system_clock::now().time_since_epoch())
        .count();
}

} // namespace

ChatScreen::ChatScreen(viewmodel::BaseViewModel& view_model, app::AssetManager& assets)
    : BaseScreen(view_model, assets) {
    init();
}

ChatScreen::~ChatScreen() {
    cancel_.store(true);
    if (stream_timer_) {
        lv_timer_delete(stream_timer_);
        stream_timer_ = nullptr;
    }
    if (approval_timer_) {
        lv_timer_delete(approval_timer_);
        approval_timer_ = nullptr;
    }
    if (tool_timer_) {
        lv_timer_delete(tool_timer_);
        tool_timer_ = nullptr;
    }
    if (worker_.joinable()) {
        worker_.join();
    }
    if (tool_thread_.joinable()) {
        tool_thread_.join();
    }
    if (view_model().model().generating()) {
        persist_pending_assistant();
        view_model().model().set_generating(false);
    }
}

void ChatScreen::build_content(lv_obj_t* content) {
    auto& model = view_model().model();
    if (model.current_session_id().empty()) {
        model.new_session();
    }
    view_model().set_title(model.chat_title().c_str());
    view_model().refresh_status();
    view_model().set_hint("Tab 中/英  Enter 发送");
    view_model().set_hints("Esc 停止   Fn+F/X 滚动");

    messages_ = lv_obj_create(content);
    claude::strip(messages_);
    lv_obj_set_size(messages_, LV_PCT(100), LV_PCT(100));
    lv_obj_set_style_pad_all(messages_, 6, 0);
    lv_obj_set_style_pad_bottom(messages_, 32, 0);
    lv_obj_set_flex_flow(messages_, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(messages_, 4, 0);
    lv_obj_set_scroll_dir(messages_, LV_DIR_VER);
    lv_obj_add_flag(messages_, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_scrollbar_mode(messages_, LV_SCROLLBAR_MODE_OFF);

    composer_ = lv_obj_create(content);
    claude::strip(composer_);
    lv_obj_set_size(composer_, LV_PCT(100), 28);
    lv_obj_align(composer_, LV_ALIGN_BOTTOM_MID, 0, 0);
    lv_obj_set_style_bg_color(composer_, claude::color(claude::kBackground), 0);
    lv_obj_set_style_bg_opa(composer_, LV_OPA_COVER, 0);
    lv_obj_set_style_pad_hor(composer_, 8, 0);
    lv_obj_set_style_pad_bottom(composer_, 4, 0);
    lv_obj_set_flex_flow(composer_, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(composer_, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER,
                          LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(composer_, 4, 0);

    prompt_ = lv_label_create(composer_);
    ime_chinese_ = g_ime_chinese_mode;
    lv_label_set_text(prompt_, ime_chinese_ ? "中" : ">");
    lv_obj_set_style_text_font(prompt_, load_font(assets(), 11, true), 0);
    lv_obj_set_style_text_color(prompt_, claude::color(claude::kAccent), 0);

    input_ = lv_textarea_create(composer_);
    lv_textarea_set_one_line(input_, true);
    lv_textarea_set_placeholder_text(input_, "输入消息…");
    lv_obj_set_height(input_, 22);
    lv_obj_set_flex_grow(input_, 1);
    lv_obj_set_style_bg_color(input_, claude::color(claude::kPanelDark), 0);
    lv_obj_set_style_bg_opa(input_, LV_OPA_COVER, 0);
    lv_obj_set_style_border_color(input_, claude::color(claude::kBorder), 0);
    lv_obj_set_style_border_width(input_, 1, 0);
    lv_obj_set_style_border_side(input_, LV_BORDER_SIDE_FULL, 0);
    lv_obj_set_style_radius(input_, 4, 0);
    lv_obj_set_style_text_font(input_, load_font(assets(), 10), 0);
    lv_obj_set_style_text_color(input_, claude::color(claude::kTextPrimary), 0);
    lv_obj_set_style_text_color(input_, claude::color(claude::kTextDim),
                                LV_PART_TEXTAREA_PLACEHOLDER);
    lv_obj_set_style_pad_top(input_, 2, 0);
    lv_obj_set_style_pad_bottom(input_, 2, 0);
    lv_obj_set_style_pad_left(input_, 5, 0);
    lv_obj_set_style_pad_right(input_, 3, 0);
    lv_obj_set_scrollbar_mode(input_, LV_SCROLLBAR_MODE_OFF);
    claude::strip_textarea_outline(input_);

    ime_bar_ = lv_obj_create(content);
    claude::strip(ime_bar_);
    lv_obj_set_size(ime_bar_, LV_PCT(100), 20);
    lv_obj_align(ime_bar_, LV_ALIGN_BOTTOM_MID, 0, -28);
    lv_obj_set_style_bg_color(ime_bar_, claude::color(claude::kStatusBar), 0);
    lv_obj_set_style_bg_opa(ime_bar_, LV_OPA_COVER, 0);
    lv_obj_set_style_border_color(ime_bar_, claude::color(claude::kBorder), 0);
    lv_obj_set_style_border_width(ime_bar_, 1, 0);
    lv_obj_set_style_border_side(ime_bar_, LV_BORDER_SIDE_TOP, 0);
    lv_obj_set_style_pad_hor(ime_bar_, 6, 0);
    lv_obj_set_flex_flow(ime_bar_, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(ime_bar_, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER,
                          LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(ime_bar_, 3, 0);

    ime_preedit_ = lv_label_create(ime_bar_);
    lv_obj_set_style_text_font(ime_preedit_, load_font(assets(), 9, true), 0);
    lv_obj_set_style_text_color(ime_preedit_, claude::color(claude::kAccent), 0);

    for (auto*& label : ime_candidate_labels_) {
        label = lv_label_create(ime_bar_);
        lv_obj_set_flex_grow(label, 1);
        lv_label_set_long_mode(label, LV_LABEL_LONG_DOT);
        lv_obj_set_height(label, load_font(assets(), 9)->line_height);
        lv_obj_set_style_text_font(label, load_font(assets(), 9), 0);
        lv_obj_set_style_text_color(label, claude::color(claude::kTextPrimary), 0);
        lv_obj_set_style_pad_hor(label, 2, 0);
        lv_obj_set_style_radius(label, 2, 0);
        lv_obj_add_flag(label, LV_OBJ_FLAG_HIDDEN);
    }
    lv_obj_add_flag(ime_bar_, LV_OBJ_FLAG_HIDDEN);

    lv_group_add_obj(group(), input_);
    lv_group_focus_obj(input_);
    lv_obj_add_event_cb(root(), screen_loaded_cb, LV_EVENT_SCREEN_LOADED, this);

    rebuild_messages();
}

void ChatScreen::screen_loaded_cb(lv_event_t* event) {
    auto* screen = static_cast<ChatScreen*>(lv_event_get_user_data(event));
    if (screen && screen->auto_scroll_) {
        screen->scroll_to_latest();
    }
}

void ChatScreen::rebuild_messages() {
    if (!messages_) {
        return;
    }
    lv_obj_clean(messages_);
    last_text_label_ = nullptr;
    last_thinking_label_ = nullptr;
    auto_scroll_ = true;

    const auto& lines = view_model().model().chat_lines();
    if (lines.empty()) {
        auto* empty = lv_label_create(messages_);
        const auto* provider = view_model().model().active_provider();
        const bool has_provider =
            provider && !provider->base_url.empty() && !provider->model.empty();
        lv_label_set_text(empty,
                          has_provider ? "还没有消息，输入问题开始。"
                                       : "未配置供应商\n返回后按 P 配置供应商");
        lv_obj_set_width(empty, LV_PCT(100));
        lv_obj_set_style_text_align(empty, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_set_style_text_font(empty, load_font(assets(), 10), 0);
        lv_obj_set_style_text_color(empty, claude::color(claude::kTextDim), 0);
        lv_obj_set_style_pad_top(empty, 36, 0);
        return;
    }
    if (context_trimmed_) {
        auto* notice = lv_label_create(messages_);
        lv_label_set_text(notice, "已省略较早内容");
        lv_obj_set_width(notice, LV_PCT(100));
        lv_obj_set_style_text_align(notice, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_set_style_text_font(notice, load_font(assets(), 8), 0);
        lv_obj_set_style_text_color(notice, claude::color(claude::kWarning), 0);
    }
    for (std::size_t i = 0; i < lines.size(); ++i) {
        append_message_block(lines[i], i + 1 == lines.size());
    }
    scroll_to_latest();
}

void ChatScreen::scroll_to_latest() {
    if (!messages_ || !lv_obj_is_valid(messages_)) {
        return;
    }
    lv_obj_update_layout(messages_);
    lv_obj_scroll_to_y(messages_, LV_COORD_MAX, LV_ANIM_OFF);
}

void ChatScreen::append_message_block(const model::ChatLine& line, bool last) {
    const bool generating = view_model().model().generating();
    const auto* font = load_font(assets(), 10);
    const auto* mono = load_font(assets(), 9);

    if (line.role == model::ChatRole::User) {
        auto* block = lv_obj_create(messages_);
        claude::strip(block);
        lv_obj_set_width(block, LV_PCT(100));
        lv_obj_set_height(block, LV_SIZE_CONTENT);
        lv_obj_set_style_bg_color(block, claude::color(claude::kPanel), 0);
        lv_obj_set_style_bg_opa(block, LV_OPA_COVER, 0);
        lv_obj_set_style_radius(block, 5, 0);
        lv_obj_set_style_pad_all(block, 4, 0);
        lv_obj_set_style_pad_hor(block, 6, 0);

        auto* label = lv_label_create(block);
        lv_label_set_text(label, line.text.c_str());
        lv_obj_set_width(label, LV_PCT(100));
        lv_label_set_long_mode(label, LV_LABEL_LONG_WRAP);
        lv_obj_set_style_text_font(label, font, 0);
        lv_obj_set_style_text_color(label, claude::color(claude::kTextPrimary), 0);
        return;
    }

    if (line.role == model::ChatRole::Tool) {
        auto* chip = lv_obj_create(messages_);
        claude::strip(chip);
        lv_obj_set_size(chip, LV_PCT(100), 18);
        lv_obj_set_style_bg_color(chip, claude::color(claude::kPanelDark), 0);
        lv_obj_set_style_bg_opa(chip, LV_OPA_COVER, 0);
        lv_obj_set_style_border_color(chip, claude::color(claude::kBorder), 0);
        lv_obj_set_style_border_width(chip, 1, 0);
        lv_obj_set_style_border_side(chip, LV_BORDER_SIDE_FULL, 0);
        lv_obj_set_style_radius(chip, 3, 0);
        lv_obj_set_style_pad_hor(chip, 5, 0);
        lv_obj_set_flex_flow(chip, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(chip, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER,
                              LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_column(chip, 4, 0);

        auto* tool = lv_label_create(chip);
        lv_label_set_text(tool, line.tool_name.c_str());
        lv_obj_set_style_text_font(tool, mono, 0);
        lv_obj_set_style_text_color(tool, claude::color(claude::kTool), 0);

        auto* arg = lv_label_create(chip);
        lv_label_set_text(arg, line.text.c_str());
        lv_obj_set_style_text_font(arg, mono, 0);
        lv_obj_set_style_text_color(arg, claude::color(claude::kTextSecondary), 0);
        lv_obj_set_flex_grow(arg, 1);
        lv_label_set_long_mode(arg, LV_LABEL_LONG_DOT);
        lv_obj_set_width(arg, 180);
        lv_obj_set_height(arg, mono->line_height);

        auto* status = lv_label_create(chip);
        if (line.tool_denied) {
            lv_label_set_text(status, "×");
            lv_obj_set_style_text_color(status, claude::color(claude::kDanger), 0);
        }
        else if (line.tool_done) {
            lv_label_set_text(status, "√");
            lv_obj_set_style_text_color(status, claude::color(claude::kSuccess), 0);
        }
        else {
            lv_label_set_text(status, "…");
            lv_obj_set_style_text_color(status, claude::color(claude::kTextSecondary), 0);
        }
        lv_obj_set_style_text_font(status, mono, 0);
        return;
    }

    if (line.role == model::ChatRole::Error) {
        auto* label = lv_label_create(messages_);
        lv_label_set_text(label, line.text.c_str());
        lv_obj_set_width(label, LV_PCT(100));
        lv_label_set_long_mode(label, LV_LABEL_LONG_WRAP);
        lv_obj_set_style_text_font(label, font, 0);
        lv_obj_set_style_text_color(label, claude::color(claude::kDanger), 0);
        return;
    }

    auto* card = lv_obj_create(messages_);
    claude::strip(card);
    lv_obj_set_width(card, LV_PCT(100));
    lv_obj_set_height(card, LV_SIZE_CONTENT);
    lv_obj_set_style_bg_color(card, claude::color(claude::kStatusBar), 0);
    lv_obj_set_style_bg_opa(card, LV_OPA_COVER, 0);
    lv_obj_set_style_border_color(card, claude::color(claude::kAccent), 0);
    lv_obj_set_style_border_width(card, 2, 0);
    lv_obj_set_style_border_side(card, LV_BORDER_SIDE_LEFT, 0);
    lv_obj_set_style_radius(card, 5, 0);
    lv_obj_set_style_pad_top(card, 4, 0);
    lv_obj_set_style_pad_bottom(card, 4, 0);
    lv_obj_set_style_pad_left(card, 6, 0);
    lv_obj_set_style_pad_right(card, 6, 0);
    lv_obj_set_flex_flow(card, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(card, 3, 0);

    auto* meta = lv_obj_create(card);
    claude::strip(meta);
    lv_obj_set_size(meta, LV_PCT(100), 14);
    lv_obj_set_flex_flow(meta, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(meta, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER,
                          LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(meta, 5, 0);

    auto* who = lv_label_create(meta);
    lv_label_set_text(who, "Claude");
    lv_obj_set_style_text_font(who, load_font(assets(), 10, true), 0);
    lv_obj_set_style_text_color(who, claude::color(claude::kTextPrimary), 0);

    if (!line.thinking.empty()) {
        auto* thinking = lv_label_create(meta);
        const auto count = utf8_codepoint_count(line.thinking);
        lv_label_set_text_fmt(thinking,
                              "思考 %zu 字 %s",
                              count,
                              thinking_expanded_ ? "收起" : "展开");
        lv_obj_set_style_text_font(thinking, load_font(assets(), 9), 0);
        lv_obj_set_style_text_color(thinking, claude::color(claude::kTool), 0);
        lv_obj_set_style_bg_color(thinking, claude::color(claude::kStatusBar), 0);
        lv_obj_set_style_bg_opa(thinking, LV_OPA_COVER, 0);
        lv_obj_set_style_pad_hor(thinking, 4, 0);
        lv_obj_set_style_radius(thinking, 2, 0);
        if (last) {
            last_thinking_label_ = thinking;
        }
    }

    if (last && thinking_expanded_ && !line.thinking.empty()) {
        auto* panel = lv_obj_create(card);
        claude::strip(panel);
        lv_obj_set_width(panel, LV_PCT(100));
        lv_obj_set_height(panel, LV_SIZE_CONTENT);
        lv_obj_set_style_bg_color(panel, claude::color(claude::kPanelDark), 0);
        lv_obj_set_style_bg_opa(panel, LV_OPA_COVER, 0);
        lv_obj_set_style_border_color(panel, claude::color(claude::kBorder), 0);
        lv_obj_set_style_border_width(panel, 1, 0);
        lv_obj_set_style_border_side(panel, LV_BORDER_SIDE_LEFT, 0);
        lv_obj_set_style_radius(panel, 3, 0);
        lv_obj_set_style_pad_all(panel, 4, 0);
        lv_obj_set_style_pad_hor(panel, 6, 0);

        auto* note = lv_label_create(panel);
        lv_label_set_text(note, line.thinking.c_str());
        lv_obj_set_width(note, LV_PCT(100));
        lv_label_set_long_mode(note, LV_LABEL_LONG_WRAP);
        lv_obj_set_style_text_font(note, load_font(assets(), 9), 0);
        lv_obj_set_style_text_color(note, claude::color(claude::kTextSecondary), 0);
    }

    auto* label = lv_label_create(card);
    std::string display = line.text;
    if (last && generating) {
        display += "|";
    }
    lv_label_set_text(label, display.c_str());
    lv_obj_set_width(label, LV_PCT(100));
    lv_label_set_long_mode(label, LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_font(label, font, 0);
    lv_obj_set_style_text_color(label, claude::color(claude::kTextPrimary), 0);
    if (last) {
        last_text_label_ = label;
    }
}

bool ChatScreen::ensure_ime_loaded() {
    if (ime_load_attempted_) {
        return ime_input_.loaded();
    }
    ime_load_attempted_ = true;
    const auto path = assets().resolve("ime/pinyin_dict.gz");
    if (path.empty()) {
        LOG_WARN("pinyin dictionary asset not found");
        return false;
    }
    return ime_input_.load(path);
}

void ChatScreen::update_ime_prompt() {
    if (prompt_) {
        lv_label_set_text(prompt_, ime_chinese_ ? "中" : ">");
    }
}

void ChatScreen::toggle_ime_mode() {
    if (!ime_chinese_ && !ensure_ime_loaded()) {
        view_model().set_hint("拼音词库加载失败");
        return;
    }
    ime_chinese_ = !ime_chinese_;
    g_ime_chinese_mode = ime_chinese_;
    update_ime_prompt();
}

void ChatScreen::apply_ime_text(const std::string& text) {
    if (!input_) {
        return;
    }
    lv_textarea_set_text(input_, text.c_str());
    lv_textarea_set_cursor_pos(input_, LV_TEXTAREA_CURSOR_LAST);
}

void ChatScreen::begin_ime_composition() {
    if (ime_composing_) {
        return;
    }
    ime_composing_ = true;
    ime_base_text_ = input_ ? lv_textarea_get_text(input_) : "";
    const auto* hint = lv_subject_get_string(view_model().hint_subject());
    const auto* hints = lv_subject_get_string(view_model().hints_subject());
    ime_saved_hint_ = hint ? hint : "";
    ime_saved_hints_ = hints ? hints : "";
    view_model().set_hint("空格/Enter 确认  Tab 换候选");
    view_model().set_hints("Esc 取消  1-5 选择");
}

void ChatScreen::update_ime_bar() {
    if (!ime_bar_) {
        return;
    }
    if (!ime_composing_ || ime_buffer_.empty()) {
        lv_obj_add_flag(ime_bar_, LV_OBJ_FLAG_HIDDEN);
        if (ime_bar_visible_) {
            ime_bar_visible_ = false;
            if (messages_) {
                lv_obj_set_style_pad_bottom(messages_, 32, 0);
                if (auto_scroll_) {
                    scroll_to_latest();
                }
            }
        }
        return;
    }

    ensure_ime_loaded();
    ime_candidates_.clear();
    ime_matched_length_ = 0;
    if (ime_input_.loaded()) {
        ime_candidates_ = ime_input_.candidates(ime_buffer_, ime_candidate_labels_.size(),
                                                ime_matched_length_);
    }
    if (ime_candidates_.empty()) {
        ime_candidate_index_ = 0;
    }
    else if (ime_candidate_index_ < 0 ||
             ime_candidate_index_ >= static_cast<int>(ime_candidates_.size())) {
        ime_candidate_index_ = 0;
    }

    lv_label_set_text(ime_preedit_, ime_buffer_.c_str());
    for (std::size_t i = 0; i < ime_candidate_labels_.size(); ++i) {
        auto* label = ime_candidate_labels_[i];
        if (!label) {
            continue;
        }
        if (i < ime_candidates_.size()) {
            const std::string text =
                std::to_string(i + 1) + "." + ime_candidates_[i];
            lv_label_set_text(label, text.c_str());
            const bool selected = static_cast<int>(i) == ime_candidate_index_;
            lv_obj_set_style_bg_color(label,
                                      claude::color(selected ? claude::kAccent : claude::kSelected), 0);
            lv_obj_set_style_bg_opa(label, selected ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
            lv_obj_set_style_text_color(
                label, claude::color(selected ? 0x14100C : claude::kTextPrimary), 0);
            lv_obj_remove_flag(label, LV_OBJ_FLAG_HIDDEN);
        }
        else {
            lv_label_set_text(label, "");
            lv_obj_add_flag(label, LV_OBJ_FLAG_HIDDEN);
        }
    }

    lv_obj_remove_flag(ime_bar_, LV_OBJ_FLAG_HIDDEN);
    if (!ime_bar_visible_) {
        ime_bar_visible_ = true;
        if (messages_) {
            lv_obj_set_style_pad_bottom(messages_, 52, 0);
            if (auto_scroll_) {
                scroll_to_latest();
            }
        }
    }
}

void ChatScreen::end_ime_composition() {
    ime_composing_ = false;
    ime_buffer_.clear();
    ime_candidates_.clear();
    ime_matched_length_ = 0;
    ime_candidate_index_ = 0;
    if (ime_bar_) {
        lv_obj_add_flag(ime_bar_, LV_OBJ_FLAG_HIDDEN);
    }
    if (ime_bar_visible_) {
        ime_bar_visible_ = false;
        if (messages_) {
            lv_obj_set_style_pad_bottom(messages_, 32, 0);
            if (auto_scroll_) {
                scroll_to_latest();
            }
        }
    }
    view_model().set_hint(ime_saved_hint_.c_str());
    view_model().set_hints(ime_saved_hints_.c_str());
}

void ChatScreen::commit_ime_selection(int index) {
    if (!ime_composing_) {
        return;
    }
    if (!ime_candidates_.empty() && ime_matched_length_ > 0 &&
        ime_matched_length_ <= ime_buffer_.size()) {
        if (index < 0 || index >= static_cast<int>(ime_candidates_.size())) {
            index = 0;
        }
        ime_base_text_ += ime_candidates_[static_cast<std::size_t>(index)];
        ime_buffer_ = ime_buffer_.substr(ime_matched_length_);
    }
    else {
        ime_base_text_ += ime_buffer_;
        ime_buffer_.clear();
    }

    if (ime_buffer_.empty()) {
        apply_ime_text(ime_base_text_);
        ime_base_text_.clear();
        end_ime_composition();
    }
    else {
        ime_candidate_index_ = 0;
        apply_ime_text(ime_base_text_ + ime_buffer_);
        update_ime_bar();
    }
}

void ChatScreen::finish_ime_raw() {
    if (!ime_composing_) {
        return;
    }
    if (!ime_candidates_.empty() && ime_matched_length_ > 0 &&
        ime_matched_length_ <= ime_buffer_.size()) {
        int index = ime_candidate_index_;
        if (index < 0 || index >= static_cast<int>(ime_candidates_.size())) {
            index = 0;
        }
        ime_base_text_ += ime_candidates_[static_cast<std::size_t>(index)];
        ime_buffer_ = ime_buffer_.substr(ime_matched_length_);
    }
    ime_base_text_ += ime_buffer_;
    ime_buffer_.clear();
    apply_ime_text(ime_base_text_);
    ime_base_text_.clear();
    end_ime_composition();
}

void ChatScreen::cancel_ime_composition() {
    if (!ime_composing_) {
        return;
    }
    apply_ime_text(ime_base_text_);
    ime_base_text_.clear();
    end_ime_composition();
}

void ChatScreen::reset_ime_state() {
    if (ime_composing_) {
        end_ime_composition();
    }
    ime_base_text_.clear();
    ime_buffer_.clear();
    ime_candidates_.clear();
    ime_matched_length_ = 0;
    ime_candidate_index_ = 0;
}

bool ChatScreen::handle_ime_key(uint32_t key) {
    const auto is_letter = [](uint32_t value) {
        return (value >= 'a' && value <= 'z') || (value >= 'A' && value <= 'Z');
    };

    if (!ime_composing_) {
        if (key == LV_KEY_NEXT) {
            toggle_ime_mode();
            return true;
        }
        if (ime_chinese_ && is_letter(key)) {
            if (!ensure_ime_loaded()) {
                return false;
            }
            begin_ime_composition();
            ime_buffer_.push_back(static_cast<char>(key | 0x20U));
            apply_ime_text(ime_base_text_ + ime_buffer_);
            update_ime_bar();
            return true;
        }
        return false;
    }

    if (is_letter(key)) {
        if (ime_buffer_.size() < 32) {
            ime_buffer_.push_back(static_cast<char>(key | 0x20U));
        }
        ime_candidate_index_ = 0;
        apply_ime_text(ime_base_text_ + ime_buffer_);
        update_ime_bar();
        return true;
    }
    if (key == LV_KEY_BACKSPACE) {
        if (!ime_buffer_.empty()) {
            ime_buffer_.pop_back();
        }
        if (ime_buffer_.empty()) {
            cancel_ime_composition();
        }
        else {
            ime_candidate_index_ = 0;
            apply_ime_text(ime_base_text_ + ime_buffer_);
            update_ime_bar();
        }
        return true;
    }
    if (key == LV_KEY_ESC) {
        cancel_ime_composition();
        return true;
    }
    if (key == LV_KEY_ENTER || key == ' ') {
        if (!ime_candidates_.empty()) {
            commit_ime_selection(ime_candidate_index_);
        }
        else {
            finish_ime_raw();
        }
        return true;
    }
    if (key == LV_KEY_NEXT || key == LV_KEY_PREV) {
        if (!ime_candidates_.empty()) {
            const int count = static_cast<int>(ime_candidates_.size());
            const int delta = key == LV_KEY_NEXT ? 1 : -1;
            ime_candidate_index_ = (ime_candidate_index_ + delta + count) % count;
            update_ime_bar();
        }
        return true;
    }
    if (key == LV_KEY_LEFT || key == LV_KEY_RIGHT) {
        if (!ime_candidates_.empty()) {
            const int count = static_cast<int>(ime_candidates_.size());
            const int delta = key == LV_KEY_RIGHT ? 1 : -1;
            ime_candidate_index_ = (ime_candidate_index_ + delta + count) % count;
            update_ime_bar();
        }
        return true;
    }
    if (key >= '1' && key <= '5') {
        const int index = static_cast<int>(key - '1');
        if (index < static_cast<int>(ime_candidates_.size())) {
            commit_ime_selection(index);
        }
        return true;
    }
    if (key == '\'') {
        return true;
    }
    if (key >= 32 && key <= 126) {
        finish_ime_raw();
        return false;
    }
    if (key == LV_KEY_HOME || key == LV_KEY_END || key == LV_KEY_DEL) {
        finish_ime_raw();
        return false;
    }
    return false;
}

void ChatScreen::send_message() {
    if (!input_ || view_model().model().generating()) {
        return;
    }

    const char* text = lv_textarea_get_text(input_);
    if (!text || text[0] == '\0') {
        return;
    }

    view_model().append_user_message(text);
    persist_line(view_model().model().chat_lines().back());
    lv_textarea_set_text(input_, "");
    reset_ime_state();

    if (view_model().model().chat_backend() != model::ChatBackend::LocalClaudeCode) {
        const auto* provider = view_model().model().active_provider();
        if (!provider || provider->base_url.empty() || provider->model.empty()) {
            view_model().append_error_message("未配置供应商，请返回后按 P 配置");
            rebuild_messages();
            return;
        }
        if (provider->api_key.empty()) {
            view_model().append_error_message("当前供应商缺少 API Key，请按 P 编辑");
            rebuild_messages();
            return;
        }
    }

    view_model().append_assistant_message("");
    assistant_persisted_ = false;
    retry_available_ = false;
    thinking_expanded_ = false;
    auto_scroll_ = true;
    view_model().model().set_generating(true);
    view_model().set_hint("正在生成…");
    view_model().set_hints("Esc 停止");
    rebuild_messages();
    start_stream();
}

void ChatScreen::retry_last() {
    if (view_model().model().generating()) {
        return;
    }
    auto& lines = view_model().model().chat_lines();
    int last_user = -1;
    for (int i = static_cast<int>(lines.size()) - 1; i >= 0; --i) {
        if (lines[static_cast<std::size_t>(i)].role == model::ChatRole::User) {
            last_user = i;
            break;
        }
    }
    if (last_user < 0) {
        retry_available_ = false;
        return;
    }

    const auto session_id = view_model().model().current_session_id();
    if (!session_id.empty()) {
        std::string error;
        if (!storage::truncate_session_lines(
                session_id, static_cast<std::size_t>(last_user + 1), error)) {
            LOG_WARN("failed to truncate session before retry: {}", error);
            view_model().set_hint("历史重写失败");
            return;
        }
    }
    lines.resize(static_cast<std::size_t>(last_user + 1));

    view_model().append_assistant_message("");
    assistant_persisted_ = false;
    retry_available_ = false;
    thinking_expanded_ = false;
    auto_scroll_ = true;
    view_model().model().set_generating(true);
    view_model().set_hint("正在重试…");
    view_model().set_hints("Esc 停止");
    rebuild_messages();
    start_stream();
}

void ChatScreen::start_stream() {
    const bool local_claude =
        view_model().model().chat_backend() == model::ChatBackend::LocalClaudeCode;
    const auto& settings = view_model().model().settings();

    if (local_claude) {
        conversation_.clear();
        context_trimmed_ = false;
    }
    else {
        const auto* provider_ptr = view_model().model().active_provider();
        if (!provider_ptr) {
            return;
        }
        model::ProviderProfile provider = *provider_ptr;
        if (settings.max_output_tokens > 0) {
            provider.max_tokens = settings.max_output_tokens;
        }

        std::vector<net::ChatMessage> messages;
        for (const auto& line : view_model().model().chat_lines()) {
            if (line.role == model::ChatRole::User) {
                messages.push_back({"user", line.text});
            }
            else if (line.role == model::ChatRole::Assistant && !line.text.empty()) {
                messages.push_back({"assistant", line.text});
            }
        }

        bool trimmed = false;
        messages = net::fit_messages_to_context(
            messages, provider.context_window, provider.max_tokens, &trimmed);
        if (trimmed != context_trimmed_) {
            context_trimmed_ = trimmed;
            rebuild_messages();
        }
        conversation_ = std::move(messages);
    }

    tool_round_ = 0;
    stream_tools_.clear();
    pending_tools_.clear();
    pending_tool_line_indexes_.clear();
    approval_index_ = 0;
    if (tool_timer_) {
        lv_timer_delete(tool_timer_);
        tool_timer_ = nullptr;
    }
    if (tool_thread_.joinable()) {
        tool_thread_.join();
    }
    tool_running_ = false;
    begin_round();
}

void ChatScreen::reset_claude_approval() {
    std::lock_guard<std::mutex> lock(claude_approval_mutex_);
    claude_approval_pending_ = false;
    claude_approval_decision_ = false;
    claude_approval_allow_session_ = false;
}

void ChatScreen::respond_claude_approval(bool approved, bool allow_session) {
    {
        std::lock_guard<std::mutex> lock(claude_approval_mutex_);
        claude_approval_decision_ = approved;
        claude_approval_allow_session_ = allow_session;
        claude_approval_pending_ = false;
    }
    claude_approval_cv_.notify_all();
}

void ChatScreen::begin_claude_round() {
    model::ClaudeCodeConfig config = view_model().model().claude_code_config();
    if (config.workspace.empty()) {
        config.workspace = storage::default_claude_workspace();
    }
    const int timeout_seconds =
        std::max(600, view_model().model().settings().request_timeout_seconds);

    std::string prompt;
    for (auto it = view_model().model().chat_lines().rbegin();
         it != view_model().model().chat_lines().rend();
         ++it) {
        if (it->role == model::ChatRole::User) {
            prompt = it->text;
            break;
        }
    }
    if (prompt.empty()) {
        return;
    }
    std::string resume_session_id;
    if (storage::load_claude_session_id(view_model().model().current_session_id(),
                                        resume_session_id)) {
        LOG_INFO("resuming Claude Code session: {}", resume_session_id);
    }

    cancel_.store(false);
    stream_finished_ = false;
    {
        std::lock_guard<std::mutex> lock(queue_mutex_);
        events_.clear();
    }
    reset_claude_approval();
    claude_round_ = true;
    if (worker_.joinable()) {
        worker_.join();
    }
    worker_ = std::thread([this, config, prompt, resume_session_id, timeout_seconds]() {
        net::ClaudeCodeCallbacks callbacks;
        callbacks.on_text_delta = [this](const std::string& delta) {
            push_event({StreamEvent::Kind::Text, delta});
        };
        callbacks.on_reasoning_delta = [this](const std::string& delta) {
            push_event({StreamEvent::Kind::Reasoning, delta});
        };
        callbacks.on_permission_request =
            [this](const std::string& request_id,
                   const std::string& tool_name,
                   const std::string& input_json,
                   bool& allow_session) {
                {
                    std::lock_guard<std::mutex> lock(claude_approval_mutex_);
                    claude_approval_pending_ = true;
                    claude_approval_decision_ = false;
                    claude_approval_allow_session_ = false;
                }
                StreamEvent event;
                event.kind = StreamEvent::Kind::ClaudeApproval;
                event.tool_id = request_id;
                event.tool_name = tool_name;
                event.data = input_json;
                push_event(std::move(event));

                std::unique_lock<std::mutex> lock(claude_approval_mutex_);
                while (claude_approval_pending_ && !cancel_.load()) {
                    claude_approval_cv_.wait_for(lock, std::chrono::milliseconds(100));
                }
                if (cancel_.load() || claude_approval_pending_) {
                    claude_approval_pending_ = false;
                    allow_session = false;
                    return false;
                }
                allow_session = claude_approval_allow_session_;
                return claude_approval_decision_;
            };
        callbacks.on_session_id = [this](const std::string& session_id) {
            StreamEvent event;
            event.kind = StreamEvent::Kind::SessionId;
            event.data = session_id;
            push_event(std::move(event));
        };
        callbacks.on_error = [this](const std::string& error) {
            push_event({StreamEvent::Kind::Error, error});
        };
        callbacks.on_done = [this]() {
            push_event({StreamEvent::Kind::Done, ""});
        };
        try {
            net::run_claude_code(config,
                                 prompt,
                                 resume_session_id,
                                 cancel_,
                                 std::move(callbacks),
                                 timeout_seconds);
        }
        catch (const std::exception& ex) {
            push_event({StreamEvent::Kind::Error, ex.what()});
            push_event({StreamEvent::Kind::Done, ""});
        }
    });

    if (stream_timer_) {
        lv_timer_delete(stream_timer_);
    }
    stream_timer_ = lv_timer_create(stream_timer_cb, 40, this);
    view_model().set_hint("正在运行 Claude Code…");
    view_model().set_hints("Esc 停止");
}

void ChatScreen::begin_round() {
    if (view_model().model().chat_backend() == model::ChatBackend::LocalClaudeCode) {
        begin_claude_round();
        return;
    }
    const auto* provider_ptr = view_model().model().active_provider();
    if (!provider_ptr) {
        return;
    }
    model::ProviderProfile provider = *provider_ptr;
    const auto& settings = view_model().model().settings();
    if (settings.max_output_tokens > 0) {
        provider.max_tokens = settings.max_output_tokens;
    }
    const int timeout_seconds = settings.request_timeout_seconds;
    const std::vector<net::ToolDefinition> tools =
        net::tools_for_request(bridge_ready());
    const bool enable_tools = provider.supports_tools && !tools.empty();
    const std::vector<net::ChatMessage> messages = conversation_;

    cancel_.store(false);
    stream_finished_ = false;
    {
        std::lock_guard<std::mutex> lock(queue_mutex_);
        events_.clear();
    }

    if (worker_.joinable()) {
        worker_.join();
    }
    worker_ = std::thread([this, provider, messages, timeout_seconds, enable_tools, tools]() {
        net::StreamCallbacks callbacks;
        callbacks.on_text_delta = [this](const std::string& delta) {
            push_event({StreamEvent::Kind::Text, delta});
        };
        callbacks.on_reasoning_delta = [this](const std::string& delta) {
            push_event({StreamEvent::Kind::Reasoning, delta});
        };
        callbacks.on_tool_call_start =
            [this](int index, const std::string& id, const std::string& name) {
                StreamEvent event;
                event.kind = StreamEvent::Kind::ToolStart;
                event.tool_index = index;
                event.tool_id = id;
                event.tool_name = name;
                push_event(std::move(event));
            };
        callbacks.on_tool_call_delta = [this](int index, const std::string& delta) {
            StreamEvent event;
            event.kind = StreamEvent::Kind::ToolDelta;
            event.tool_index = index;
            event.data = delta;
            push_event(std::move(event));
        };
        callbacks.on_tool_call_end = [this](int index,
                                            const std::string& id,
                                            const std::string& name,
                                            const std::string& arguments) {
            StreamEvent event;
            event.kind = StreamEvent::Kind::ToolEnd;
            event.tool_index = index;
            event.tool_id = id;
            event.tool_name = name;
            event.data = arguments;
            push_event(std::move(event));
        };
        callbacks.on_error = [this](const std::string& error) {
            push_event({StreamEvent::Kind::Error, error});
        };
        callbacks.on_done = [this]() {
            push_event({StreamEvent::Kind::Done, ""});
        };
        try {
            net::stream_chat(provider,
                             messages,
                             cancel_,
                             std::move(callbacks),
                             timeout_seconds,
                             enable_tools,
                             tools);
        }
        catch (const std::exception& ex) {
            push_event({StreamEvent::Kind::Error, ex.what()});
            push_event({StreamEvent::Kind::Done, ""});
        }
    });

    if (stream_timer_) {
        lv_timer_delete(stream_timer_);
    }
    stream_timer_ = lv_timer_create(stream_timer_cb, 40, this);
    view_model().set_hint("正在生成…");
    view_model().set_hints("Esc 停止");
}

void ChatScreen::push_event(StreamEvent event) {
    std::lock_guard<std::mutex> lock(queue_mutex_);
    events_.push_back(std::move(event));
}

void ChatScreen::stop_stream(bool user_cancelled) {
    cancel_.store(true);
    {
        std::lock_guard<std::mutex> lock(claude_approval_mutex_);
        claude_approval_pending_ = false;
    }
    claude_approval_cv_.notify_all();
    if (stream_timer_) {
        lv_timer_delete(stream_timer_);
        stream_timer_ = nullptr;
    }
    if (tool_timer_) {
        lv_timer_delete(tool_timer_);
        tool_timer_ = nullptr;
    }
    if (worker_.joinable()) {
        worker_.join();
    }
    if (tool_thread_.joinable()) {
        tool_thread_.join();
    }
    tool_running_ = false;
    claude_round_ = false;
    {
        std::lock_guard<std::mutex> lock(tool_mutex_);
        tool_result_done_ = false;
    }
    persist_pending_assistant();
    view_model().model().set_generating(false);
    retry_available_ = user_cancelled;
    view_model().set_hint(user_cancelled ? "已中断，按 R 重试" : "Enter 发送");
    view_model().set_hints(user_cancelled ? "R 重试   Enter 发送" : "Enter 发送   Esc 返回");
    update_streaming_label();
    conversation_.clear();
    stream_tools_.clear();
    pending_tools_.clear();
    pending_tool_line_indexes_.clear();
    approval_index_ = 0;
    tool_round_ = 0;
    close_approval();
}

void ChatScreen::handle_stream_done() {
    if (stream_finished_) {
        return;
    }
    stream_finished_ = true;
    retry_available_ = false;
    if (stream_timer_) {
        lv_timer_delete(stream_timer_);
        stream_timer_ = nullptr;
    }
    if (worker_.joinable()) {
        worker_.join();
    }

    std::vector<net::ToolCall> calls;
    calls.reserve(stream_tools_.size());
    for (const auto& entry : stream_tools_) {
        calls.push_back(entry.second);
    }
    stream_tools_.clear();

    if (!calls.empty()) {
        std::string round_text;
        auto& lines = view_model().model().chat_lines();
        if (!lines.empty() && lines.back().role == model::ChatRole::Assistant) {
            round_text = lines.back().text;
            if (lines.back().text.empty() && lines.back().thinking.empty()) {
                lines.pop_back();
            }
            else {
                persist_pending_assistant();
            }
        }

        net::ChatMessage assistant_msg;
        assistant_msg.role = "assistant";
        assistant_msg.content = round_text;
        assistant_msg.tool_calls = calls;
        conversation_.push_back(std::move(assistant_msg));

        const int base = static_cast<int>(lines.size());
        for (const auto& call : calls) {
            model::ChatLine chip;
            chip.role = model::ChatRole::Tool;
            chip.tool_name = call.name;
            chip.text = net::summarize_tool_arguments(call.name, call.arguments, 48);
            chip.tool_done = false;
            chip.tool_denied = false;
            lines.push_back(std::move(chip));
        }
        pending_tools_ = calls;
        pending_tool_line_indexes_.clear();
        for (std::size_t i = 0; i < calls.size(); ++i) {
            pending_tool_line_indexes_.push_back(base + static_cast<int>(i));
        }
        approval_index_ = 0;
        approval_focus_ = 0;
        approval_detail_ = false;
        assistant_persisted_ = false;
        thinking_expanded_ = false;
        rebuild_messages();
        process_next_approval();
        return;
    }

    pending_tools_.clear();
    pending_tool_line_indexes_.clear();
    approval_index_ = 0;
    close_approval();
    claude_round_ = false;
    reset_claude_approval();
    persist_pending_assistant();
    view_model().model().set_generating(false);
    view_model().set_hint("Enter 发送");
    view_model().set_hints("Esc 返回   Fn+F/X 滚动");
    update_streaming_label();
    conversation_.clear();
    tool_round_ = 0;
}

void ChatScreen::process_next_approval() {
    if (claude_round_) {
        close_approval();
        pending_tools_.clear();
        pending_tool_line_indexes_.clear();
        approval_index_ = 0;
        return;
    }
    if (tool_running_) {
        return;
    }
    while (approval_index_ < pending_tools_.size()) {
        const auto& call = pending_tools_[approval_index_];
        if (session_allowed_tools_.count(call.name) > 0) {
            resolve_current_tool(true, false);
            if (tool_running_) {
                return;
            }
            continue;
        }
        show_approval();
        return;
    }
    finish_tool_phase();
}

bool ChatScreen::bridge_ready() {
    const auto& bridge = view_model().model().bridge_config();
    return bridge.enabled && !bridge.url.empty() && !bridge.token.empty();
}

void ChatScreen::start_bridge_tool(const net::ToolCall& call) {
    const auto bridge = view_model().model().bridge_config();
    const int timeout = std::clamp(
        view_model().model().settings().request_timeout_seconds, 5, 600);
    cancel_.store(false);
    {
        std::lock_guard<std::mutex> lock(tool_mutex_);
        tool_result_done_ = false;
        tool_result_ = {};
    }
    tool_running_ = true;
    if (tool_thread_.joinable()) {
        tool_thread_.join();
    }
    if (tool_timer_) {
        lv_timer_delete(tool_timer_);
    }
    tool_timer_ = lv_timer_create(tool_timer_cb, 50, this);
    view_model().set_hint("工具执行中…");
    view_model().set_hints("Esc 停止");
    tool_thread_ = std::thread([this, bridge, call, timeout]() {
        net::ToolResult result;
        if (net::is_bridge_tool(call.name)) {
            result = net::execute_bridge_tool(bridge.url,
                                              bridge.token,
                                              call.name,
                                              call.arguments,
                                              timeout,
                                              &cancel_);
        }
        else {
            result = net::execute_tool(call.name, call.arguments);
        }
        std::lock_guard<std::mutex> lock(tool_mutex_);
        tool_result_ = std::move(result);
        tool_result_done_ = true;
    });
}

void ChatScreen::cancel_tool_execution() {
    cancel_.store(true);
    if (tool_timer_) {
        lv_timer_delete(tool_timer_);
        tool_timer_ = nullptr;
    }
    if (tool_thread_.joinable()) {
        tool_thread_.join();
    }
    tool_running_ = false;
    {
        std::lock_guard<std::mutex> lock(tool_mutex_);
        tool_result_done_ = false;
    }
}

void ChatScreen::tool_timer_cb(lv_timer_t* timer) {
    auto* screen = static_cast<ChatScreen*>(lv_timer_get_user_data(timer));
    if (!screen) {
        return;
    }
    bool done = false;
    net::ToolResult result;
    {
        std::lock_guard<std::mutex> lock(screen->tool_mutex_);
        done = screen->tool_result_done_;
        if (done) {
            result = screen->tool_result_;
            screen->tool_result_done_ = false;
        }
    }
    if (!done) {
        return;
    }
    if (screen->tool_timer_) {
        lv_timer_delete(screen->tool_timer_);
        screen->tool_timer_ = nullptr;
    }
    if (screen->tool_thread_.joinable()) {
        screen->tool_thread_.join();
    }
    screen->tool_running_ = false;

    if (screen->approval_index_ >= screen->pending_tools_.size()) {
        return;
    }
    const auto& call = screen->pending_tools_[screen->approval_index_];
    auto& lines = screen->view_model().model().chat_lines();
    if (screen->approval_index_ < screen->pending_tool_line_indexes_.size()) {
        const int line_index = screen->pending_tool_line_indexes_[screen->approval_index_];
        if (line_index >= 0 && line_index < static_cast<int>(lines.size())) {
            auto& line = lines[static_cast<std::size_t>(line_index)];
            line.tool_done = result.ok;
            line.tool_denied = !result.ok;
            screen->persist_line(line);
        }
    }
    const std::string result_text =
        result.ok ? result.output : ("工具执行失败：" + result.output);
    LOG_INFO("async tool {} executed: ok={}", call.name, result.ok);

    net::ChatMessage tool_msg;
    tool_msg.role = "tool";
    tool_msg.content = result_text;
    tool_msg.tool_call_id = call.id;
    tool_msg.tool_name = call.name;
    screen->conversation_.push_back(std::move(tool_msg));
    ++screen->approval_index_;
    screen->rebuild_messages();
    screen->process_next_approval();
}

void ChatScreen::resolve_current_tool(bool approved, bool allow_session) {
    if (approval_index_ >= pending_tools_.size()) {
        return;
    }
    const net::ToolCall call = pending_tools_[approval_index_];
    if (approved && allow_session) {
        session_allowed_tools_.insert(call.name);
    }

    auto& lines = view_model().model().chat_lines();
    if (claude_round_) {
        respond_claude_approval(approved, allow_session);
        if (approval_index_ < pending_tool_line_indexes_.size()) {
            const int line_index = pending_tool_line_indexes_[approval_index_];
            if (line_index >= 0 && line_index < static_cast<int>(lines.size())) {
                auto& line = lines[static_cast<std::size_t>(line_index)];
                line.tool_done = true;
                line.tool_denied = !approved;
                persist_line(line);
            }
        }
        ++approval_index_;
        rebuild_messages();
        return;
    }
    const auto mark_line = [&](bool done, bool denied) {
        if (approval_index_ < pending_tool_line_indexes_.size()) {
            const int line_index = pending_tool_line_indexes_[approval_index_];
            if (line_index >= 0 && line_index < static_cast<int>(lines.size())) {
                auto& line = lines[static_cast<std::size_t>(line_index)];
                line.tool_done = done;
                line.tool_denied = denied;
                persist_line(line);
            }
        }
    };

    if (!approved) {
        mark_line(true, true);
        net::ChatMessage tool_msg;
        tool_msg.role = "tool";
        tool_msg.content = "用户拒绝了该工具调用，未执行。";
        tool_msg.tool_call_id = call.id;
        tool_msg.tool_name = call.name;
        conversation_.push_back(std::move(tool_msg));
        LOG_INFO("tool {} rejected by user", call.name);
        ++approval_index_;
        rebuild_messages();
        return;
    }

    const bool is_mcp_tool = call.name == "mcp_list_tools" || call.name == "mcp_call";
    if ((bridge_ready() && net::is_bridge_tool(call.name)) || is_mcp_tool) {
        if (approval_index_ < pending_tool_line_indexes_.size()) {
            const int line_index = pending_tool_line_indexes_[approval_index_];
            if (line_index >= 0 && line_index < static_cast<int>(lines.size())) {
                auto& line = lines[static_cast<std::size_t>(line_index)];
                line.tool_done = false;
                line.tool_denied = false;
            }
        }
        LOG_INFO("tool {} dispatched async", call.name);
        start_bridge_tool(call);
        return;
    }

    const net::ToolResult result = net::execute_tool(call.name, call.arguments);
    mark_line(result.ok, !result.ok);
    const std::string result_text =
        result.ok ? result.output : ("工具执行失败：" + result.output);
    LOG_INFO("tool {} executed: ok={}", call.name, result.ok);

    net::ChatMessage tool_msg;
    tool_msg.role = "tool";
    tool_msg.content = result_text;
    tool_msg.tool_call_id = call.id;
    tool_msg.tool_name = call.name;
    conversation_.push_back(std::move(tool_msg));
    ++approval_index_;
    rebuild_messages();
}

void ChatScreen::finish_tool_phase() {
    close_approval();
    pending_tools_.clear();
    pending_tool_line_indexes_.clear();
    approval_index_ = 0;

    const int max_rounds = std::max(1, view_model().model().settings().max_tool_rounds);
    if (tool_round_ + 1 >= max_rounds) {
        view_model().append_error_message("已达到最大工具调用轮次，已停止继续调用");
        persist_line(view_model().model().chat_lines().back());
        view_model().model().set_generating(false);
        view_model().set_hint("Enter 发送");
        view_model().set_hints("Esc 返回   Fn+F/X 滚动");
        rebuild_messages();
        conversation_.clear();
        tool_round_ = 0;
        return;
    }

    ++tool_round_;
    view_model().append_assistant_message("");
    assistant_persisted_ = false;
    thinking_expanded_ = false;
    rebuild_messages();
    begin_round();
}

void ChatScreen::show_approval() {
    if (approval_index_ >= pending_tools_.size()) {
        return;
    }
    approval_focus_ = 0;
    if (!approval_overlay_ || !lv_obj_is_valid(approval_overlay_)) {
        approval_overlay_ = lv_obj_create(root());
        claude::strip(approval_overlay_);
        lv_obj_set_size(approval_overlay_, view::kScreenWidth, view::kScreenHeight);
        lv_obj_set_style_bg_color(approval_overlay_, claude::color(0x07090D), 0);
        lv_obj_set_style_bg_opa(approval_overlay_, 140, 0);
        lv_obj_move_foreground(approval_overlay_);
    }
    rebuild_approval_card();
    view_model().set_hint("等待审批");
    view_model().set_hints("Enter 允许  A 本会话  Esc 拒绝");
    if (approval_timer_) {
        lv_timer_delete(approval_timer_);
        approval_timer_ = nullptr;
    }
    approval_seconds_ = 0;
    approval_timer_ = lv_timer_create(approval_timer_cb, 1000, this);
}

void ChatScreen::rebuild_approval_card() {
    if (!approval_overlay_ || !lv_obj_is_valid(approval_overlay_)) {
        return;
    }
    lv_obj_clean(approval_overlay_);
    approval_card_ = nullptr;
    if (approval_index_ >= pending_tools_.size()) {
        return;
    }
    const auto& call = pending_tools_[approval_index_];

    approval_card_ = lv_obj_create(approval_overlay_);
    claude::strip(approval_card_);
    lv_obj_set_size(approval_card_, 288, approval_detail_ ? 152 : 128);
    lv_obj_align(approval_card_, LV_ALIGN_CENTER, 0, 0);
    lv_obj_set_style_bg_color(approval_card_, claude::color(claude::kPanel), 0);
    lv_obj_set_style_bg_opa(approval_card_, LV_OPA_COVER, 0);
    lv_obj_set_style_border_color(approval_card_, claude::color(claude::kAccent), 0);
    lv_obj_set_style_border_width(approval_card_, 1, 0);
    lv_obj_set_style_border_side(approval_card_, LV_BORDER_SIDE_FULL, 0);
    lv_obj_set_style_radius(approval_card_, 6, 0);
    lv_obj_set_style_pad_all(approval_card_, 8, 0);
    lv_obj_set_flex_flow(approval_card_, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(approval_card_, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START,
                          LV_FLEX_ALIGN_START);
    lv_obj_set_style_pad_row(approval_card_, 3, 0);

    auto* header = lv_obj_create(approval_card_);
    claude::strip(header);
    lv_obj_set_size(header, LV_PCT(100), 14);
    lv_obj_set_flex_flow(header, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(header, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER,
                          LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(header, 6, 0);

    auto* name = lv_label_create(header);
    lv_label_set_text(name, call.name.c_str());
    lv_obj_set_style_text_font(name, load_font(assets(), 9, true), 0);
    lv_obj_set_style_text_color(name, claude::color(claude::kTool), 0);
    lv_obj_set_flex_grow(name, 1);
    lv_label_set_long_mode(name, LV_LABEL_LONG_DOT);

    const auto risk = net::tool_risk_label(call.name);
    const auto risk_level = net::tool_risk_level(call.name);
    const uint32_t risk_color = risk_level == net::ToolRisk::High
                                    ? claude::kDanger
                                    : (risk_level == net::ToolRisk::Medium ? claude::kWarning
                                                                            : claude::kSuccess);
    auto* risk_label = lv_label_create(header);
    lv_label_set_text(risk_label, risk.c_str());
    lv_obj_set_style_text_font(risk_label, load_font(assets(), 7), 0);
    lv_obj_set_style_text_color(risk_label, claude::color(risk_color), 0);
    lv_obj_set_style_bg_color(risk_label, claude::color(claude::kPanelDark), 0);
    lv_obj_set_style_bg_opa(risk_label, LV_OPA_COVER, 0);
    lv_obj_set_style_pad_hor(risk_label, 4, 0);
    lv_obj_set_style_radius(risk_label, 2, 0);

    const auto summary = net::summarize_tool_arguments(call.name, call.arguments, 120);
    auto* summary_label = lv_label_create(approval_card_);
    const auto summary_text = "参数：" + summary;
    lv_label_set_text(summary_label, summary_text.c_str());
    lv_obj_set_width(summary_label, LV_PCT(100));
    lv_label_set_long_mode(summary_label, LV_LABEL_LONG_DOT);
    lv_obj_set_height(summary_label, load_font(assets(), 8)->line_height);
    lv_obj_set_style_text_font(summary_label, load_font(assets(), 8), 0);
    lv_obj_set_style_text_color(summary_label, claude::color(claude::kTextPrimary), 0);

    const auto impact = net::tool_impact_text(call.name);
    auto* impact_label = lv_label_create(approval_card_);
    lv_label_set_text(impact_label, impact.c_str());
    lv_obj_set_width(impact_label, LV_PCT(100));
    lv_label_set_long_mode(impact_label, LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_font(impact_label, load_font(assets(), 7), 0);
    lv_obj_set_style_text_color(impact_label, claude::color(claude::kTextSecondary), 0);

    if (approval_detail_) {
        auto* detail_panel = lv_obj_create(approval_card_);
        lv_obj_remove_style_all(detail_panel);
        lv_obj_set_size(detail_panel, LV_PCT(100), 44);
        lv_obj_set_style_bg_color(detail_panel, claude::color(claude::kPanelDark), 0);
        lv_obj_set_style_bg_opa(detail_panel, LV_OPA_COVER, 0);
        lv_obj_set_style_border_color(detail_panel, claude::color(claude::kBorder), 0);
        lv_obj_set_style_border_width(detail_panel, 1, 0);
        lv_obj_set_style_border_side(detail_panel, LV_BORDER_SIDE_FULL, 0);
        lv_obj_set_style_radius(detail_panel, 3, 0);
        lv_obj_set_style_pad_all(detail_panel, 4, 0);
        lv_obj_set_scroll_dir(detail_panel, LV_DIR_VER);

        auto* detail_text = lv_label_create(detail_panel);
        const auto detail_value = storage::truncate_utf8(call.arguments, 4000);
        lv_label_set_text(detail_text, detail_value.c_str());
        lv_obj_set_width(detail_text, LV_PCT(100));
        lv_label_set_long_mode(detail_text, LV_LABEL_LONG_WRAP);
        lv_obj_set_style_text_font(detail_text, load_font(assets(), 7), 0);
        lv_obj_set_style_text_color(detail_text, claude::color(claude::kTextPrimary), 0);
    }
    else {
        auto* detail_tip = lv_label_create(approval_card_);
        lv_label_set_text(detail_tip, "Fn+H 查看参数详情");
        lv_obj_set_style_text_font(detail_tip, load_font(assets(), 7), 0);
        lv_obj_set_style_text_color(detail_tip, claude::color(claude::kTextDim), 0);
    }

    auto* buttons = lv_obj_create(approval_card_);
    claude::strip(buttons);
    lv_obj_set_size(buttons, LV_PCT(100), 20);
    lv_obj_set_flex_flow(buttons, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(buttons, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER,
                          LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(buttons, 5, 0);

    const char* button_names[] = {"允许一次", "本会话允许", "拒绝"};
    for (int i = 0; i < 3; ++i) {
        const bool focused = i == approval_focus_;
        auto* button = lv_obj_create(buttons);
        claude::strip(button);
        lv_obj_set_height(button, 18);
        lv_obj_set_flex_grow(button, i == 2 ? 2 : 3);
        lv_obj_set_style_bg_color(
            button,
            claude::color(focused ? (i == 2 ? claude::kAccentSoft : claude::kAccentSoft)
                                  : claude::kPanelDark),
            0);
        lv_obj_set_style_bg_opa(button, LV_OPA_COVER, 0);
        lv_obj_set_style_border_color(
            button,
            claude::color(focused ? (i == 2 ? claude::kDanger : claude::kAccent)
                                  : claude::kBorder),
            0);
        lv_obj_set_style_border_width(button, 1, 0);
        lv_obj_set_style_border_side(button, LV_BORDER_SIDE_FULL, 0);
        lv_obj_set_style_radius(button, 3, 0);
        lv_obj_set_flex_flow(button, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(button, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER,
                              LV_FLEX_ALIGN_CENTER);

        auto* label = lv_label_create(button);
        lv_label_set_text(label, button_names[i]);
        lv_obj_set_style_text_font(label, load_font(assets(), 8), 0);
        lv_obj_set_style_text_color(
            label, claude::color(focused ? claude::kTextPrimary : claude::kTextSecondary), 0);
    }

    auto* hint = lv_label_create(approval_card_);
    lv_label_set_text(hint,
                      approval_detail_ ? "Fn+H 返回   Esc 返回" : "Tab 切换   Enter 确认   Esc 拒绝");
    lv_obj_set_width(hint, LV_PCT(100));
    lv_obj_set_style_text_align(hint, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_font(hint, load_font(assets(), 7), 0);
    lv_obj_set_style_text_color(hint, claude::color(claude::kTextDim), 0);
}

void ChatScreen::close_approval() {
    if (approval_timer_) {
        lv_timer_delete(approval_timer_);
        approval_timer_ = nullptr;
    }
    if (approval_overlay_ && lv_obj_is_valid(approval_overlay_)) {
        lv_obj_delete(approval_overlay_);
    }
    approval_overlay_ = nullptr;
    approval_card_ = nullptr;
    approval_detail_ = false;
}

void ChatScreen::approval_timer_cb(lv_timer_t* timer) {
    auto* screen = static_cast<ChatScreen*>(lv_timer_get_user_data(timer));
    if (!screen || !screen->approval_overlay_) {
        return;
    }
    ++screen->approval_seconds_;
    if (screen->approval_seconds_ < 60) {
        return;
    }
    screen->resolve_current_tool(false, false);
    screen->close_approval();
    screen->process_next_approval();
}

void ChatScreen::drain_events() {
    std::vector<StreamEvent> local;
    {
        std::lock_guard<std::mutex> lock(queue_mutex_);
        local.swap(events_);
    }

    bool changed = false;
    bool reasoning_changed = false;
    bool error_added = false;
    for (const auto& event : local) {
        if (event.kind == StreamEvent::Kind::Text) {
            view_model().append_assistant_delta(event.data);
            changed = true;
        }
        else if (event.kind == StreamEvent::Kind::Reasoning) {
            auto& lines = view_model().model().chat_lines();
            if (!lines.empty() && lines.back().role == model::ChatRole::Assistant) {
                lines.back().thinking += event.data;
                reasoning_changed = true;
            }
        }
        else if (event.kind == StreamEvent::Kind::ToolStart) {
            auto& call = stream_tools_[event.tool_index];
            if (!event.tool_id.empty()) {
                call.id = event.tool_id;
            }
            if (!event.tool_name.empty()) {
                call.name = event.tool_name;
            }
        }
        else if (event.kind == StreamEvent::Kind::ToolDelta) {
            stream_tools_[event.tool_index].arguments += event.data;
        }
        else if (event.kind == StreamEvent::Kind::ToolEnd) {
            net::ToolCall call;
            call.id = event.tool_id;
            call.name = event.tool_name;
            call.arguments = event.data;
            stream_tools_[event.tool_index] = std::move(call);
        }
        else if (event.kind == StreamEvent::Kind::ClaudeApproval) {
            auto& lines = view_model().model().chat_lines();
            const std::string arguments = event.data.empty() ? "{}" : event.data;
            const bool auto_allowed = session_allowed_tools_.count(event.tool_name) > 0;
            model::ChatLine chip;
            chip.role = model::ChatRole::Tool;
            chip.tool_name = event.tool_name;
            chip.text = net::summarize_tool_arguments(event.tool_name, arguments, 48);
            chip.tool_done = auto_allowed;
            chip.tool_denied = false;
            const int line_index = static_cast<int>(lines.size());
            lines.push_back(chip);
            persist_line(lines.back());
            if (auto_allowed) {
                respond_claude_approval(true, false);
                rebuild_messages();
                changed = true;
            }
            else {
                net::ToolCall call;
                call.id = event.tool_id;
                call.name = event.tool_name;
                call.arguments = arguments;
                pending_tools_.clear();
                pending_tools_.push_back(std::move(call));
                pending_tool_line_indexes_.clear();
                pending_tool_line_indexes_.push_back(line_index);
                approval_index_ = 0;
                approval_focus_ = 0;
                approval_detail_ = false;
                rebuild_messages();
                show_approval();
            }
        }
        else if (event.kind == StreamEvent::Kind::SessionId) {
            if (!event.data.empty()) {
                std::string save_error;
                if (!storage::save_claude_session_id(
                        view_model().model().current_session_id(), event.data, save_error)) {
                    LOG_WARN("failed to save Claude Code session id: {}", save_error);
                }
            }
        }
        else if (event.kind == StreamEvent::Kind::Error) {
            auto& lines = view_model().model().chat_lines();
            if (!lines.empty() && lines.back().role == model::ChatRole::Assistant &&
                lines.back().text.empty() && lines.back().thinking.empty()) {
                lines.pop_back();
            }
            else {
                persist_pending_assistant();
            }
            view_model().append_error_message(event.data);
            persist_line(view_model().model().chat_lines().back());
            retry_available_ = true;
            view_model().set_hint("请求失败，按 R 重试");
            view_model().set_hints("R 重试   Enter 发送");
            rebuild_messages();
            changed = false;
            error_added = true;
            conversation_.clear();
            stream_tools_.clear();
            pending_tools_.clear();
            pending_tool_line_indexes_.clear();
            approval_index_ = 0;
            tool_round_ = 0;
            LOG_WARN("chat stream error: {}", event.data);
        }
        else if (event.kind == StreamEvent::Kind::Done) {
            handle_stream_done();
            return;
        }
    }
    if (changed && !error_added) {
        update_streaming_label();
    }
    else if (reasoning_changed && !error_added) {
        update_thinking_label();
    }
}

void ChatScreen::update_streaming_label() {
    if (last_text_label_ && lv_obj_is_valid(last_text_label_)) {
        auto& lines = view_model().model().chat_lines();
        if (!lines.empty()) {
            std::string display = lines.back().text;
            if (view_model().model().generating()) {
                display += "|";
            }
            lv_label_set_text(last_text_label_, display.c_str());
        }
    }
    update_thinking_label();
    if (!messages_ || !auto_scroll_) {
        return;
    }
    scroll_to_latest();
}

void ChatScreen::update_thinking_label() {
    if (!last_thinking_label_ || !lv_obj_is_valid(last_thinking_label_)) {
        return;
    }
    auto& lines = view_model().model().chat_lines();
    if (lines.empty()) {
        return;
    }
    const auto count = utf8_codepoint_count(lines.back().thinking);
    lv_label_set_text_fmt(last_thinking_label_,
                          "思考 %zu 字 %s",
                          count,
                          thinking_expanded_ ? "收起" : "展开");
}

void ChatScreen::persist_line(const model::ChatLine& line) {
    auto& model = view_model().model();
    if (model.current_session_id().empty()) {
        return;
    }
    const auto ts = now_ms();
    std::string error;
    if (!storage::append_session_line(model.current_session_id(), line, ts, error)) {
        LOG_WARN("failed to save session line: {}", error);
        view_model().set_hint("历史未保存");
        return;
    }
    update_session_summary(line, ts);
}

void ChatScreen::update_session_summary(const model::ChatLine& line, long long timestamp_ms) {
    auto& model = view_model().model();
    const auto id = model.current_session_id();
    auto& sessions = model.sessions();
    auto it = std::find_if(sessions.begin(), sessions.end(), [&](const model::SessionSummary& s) {
        return s.id == id;
    });
    if (it == sessions.end()) {
        model::SessionSummary summary;
        summary.id = id;
        summary.title = "新的会话";
        summary.preview = "开始输入…";
        summary.time = "刚刚";
        sessions.insert(sessions.begin(), std::move(summary));
        model.select_session(0);
        it = sessions.begin();
    }
    if (line.role == model::ChatRole::User && !line.text.empty() &&
        (it->title == "新的会话" || it->title.empty())) {
        it->title = storage::truncate_utf8(storage::single_line_utf8(line.text), 42);
    }
    if (line.role == model::ChatRole::Assistant && !line.thinking.empty() && line.text.empty()) {
        it->preview =
            storage::truncate_utf8(storage::single_line_utf8("思考：" + line.thinking), 72);
    }
    else if (!line.text.empty()) {
        it->preview = storage::truncate_utf8(storage::single_line_utf8(line.text), 72);
    }
    it->time = storage::format_relative_time(timestamp_ms);
}

void ChatScreen::persist_pending_assistant() {
    if (assistant_persisted_) {
        return;
    }
    auto& lines = view_model().model().chat_lines();
    if (lines.empty() || lines.back().role != model::ChatRole::Assistant) {
        return;
    }
    auto& line = lines.back();
    if (line.text.empty() && line.thinking.empty()) {
        return;
    }
    assistant_persisted_ = true;
    persist_line(line);
}

void ChatScreen::stream_timer_cb(lv_timer_t* timer) {
    auto* screen = static_cast<ChatScreen*>(lv_timer_get_user_data(timer));
    if (screen) {
        screen->drain_events();
    }
}

bool ChatScreen::handle_key(uint32_t key, bool long_pressed) {
    if (tool_running_) {
        if (!long_pressed && key == LV_KEY_ESC) {
            cancel_tool_execution();
            auto& lines = view_model().model().chat_lines();
            if (approval_index_ < pending_tool_line_indexes_.size()) {
                const int line_index = pending_tool_line_indexes_[approval_index_];
                if (line_index >= 0 && line_index < static_cast<int>(lines.size())) {
                    auto& line = lines[static_cast<std::size_t>(line_index)];
                    line.tool_done = false;
                    line.tool_denied = true;
                    persist_line(line);
                }
            }
            stop_stream(true);
            rebuild_messages();
            return true;
        }
        return true;
    }
    if (approval_overlay_) {
        if (key == platform::kKeyHelp) {
            approval_detail_ = !approval_detail_;
            rebuild_approval_card();
            return true;
        }
        if (long_pressed) {
            return true;
        }
        if (approval_detail_) {
            if (key == LV_KEY_ESC) {
                approval_detail_ = false;
                rebuild_approval_card();
            }
            return true;
        }
        if (key == LV_KEY_NEXT || key == LV_KEY_PREV) {
            approval_focus_ = (approval_focus_ + (key == LV_KEY_NEXT ? 1 : 2)) % 3;
            rebuild_approval_card();
            return true;
        }
        if (key == LV_KEY_ENTER) {
            const bool approved = approval_focus_ != 2;
            const bool allow_session = approval_focus_ == 1;
            resolve_current_tool(approved, allow_session);
            close_approval();
            process_next_approval();
            return true;
        }
        if (key == 'a' || key == 'A') {
            resolve_current_tool(true, true);
            close_approval();
            process_next_approval();
            return true;
        }
        if (key == LV_KEY_ESC) {
            resolve_current_tool(false, false);
            close_approval();
            process_next_approval();
            return true;
        }
        return true;
    }

    if (long_pressed) {
        return false;
    }

    if (handle_ime_key(key)) {
        return true;
    }

    switch (key) {
        case LV_KEY_ESC:
            if (view_model().model().generating()) {
                stop_stream(true);
                return true;
            }
            return false;
        case LV_KEY_ENTER:
            send_message();
            return true;
        case 'r':
        case 'R': {
            if (!retry_available_) {
                return false;
            }
            if (input_) {
                const char* current = lv_textarea_get_text(input_);
                if (current && current[0] != '\0') {
                    return false;
                }
            }
            retry_last();
            return true;
        }
        case LV_KEY_UP:
            auto_scroll_ = false;
            lv_obj_scroll_by_bounded(messages_, 0, 18, LV_ANIM_OFF);
            return true;
        case LV_KEY_DOWN:
            lv_obj_scroll_by_bounded(messages_, 0, -18, LV_ANIM_OFF);
            if (messages_ && lv_obj_get_scroll_bottom(messages_) <= 1) {
                auto_scroll_ = true;
            }
            return true;
        case LV_KEY_RIGHT:
        case LV_KEY_LEFT: {
            if (input_) {
                const char* current = lv_textarea_get_text(input_);
                if (current && current[0] != '\0') {
                    return false;
                }
            }
            auto& lines = view_model().model().chat_lines();
            if (!lines.empty() && lines.back().role == model::ChatRole::Assistant &&
                !lines.back().thinking.empty()) {
                thinking_expanded_ = key == LV_KEY_RIGHT;
                rebuild_messages();
                return true;
            }
            return false;
        }
        default:
            return false;
    }
}

} // namespace screen