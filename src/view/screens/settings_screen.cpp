/*
 * Claude Zero
 *
 * SPDX-License-Identifier: MIT
 */

#include "settings_screen.h"

#include "asset_manager.h"
#include "claude_style.h"
#include "logger.h"
#include "provider_store.h"

#include <algorithm>
#include <array>
#include <string>

namespace screen {

namespace claude = view::claude;
namespace {

const lv_font_t* load_font(app::AssetManager& assets, uint32_t size, bool bold = false) {
    auto* font = assets.load_standard_font(
        size, bold ? app::StandardFontWeight::Bold : app::StandardFontWeight::Regular);
    return font ? font : claude::fallback_font(size);
}

constexpr std::array<int, 4> kTimeoutOptions{30, 60, 120, 300};
constexpr std::array<int, 4> kMaxTokenOptions{1024, 2048, 4096, 8192};
const std::array<std::string, 4> kLogLevelOptions{"debug", "info", "warn", "error"};

template <typename T, std::size_t N>
int cycle_index(const std::array<T, N>& options, const T& value, int delta) {
    int index = 0;
    for (std::size_t i = 0; i < N; ++i) {
        if (options[i] == value) {
            index = static_cast<int>(i);
            break;
        }
    }
    index = (index + delta + static_cast<int>(N)) % static_cast<int>(N);
    return index;
}

} // namespace

SettingsScreen::SettingsScreen(viewmodel::BaseViewModel& view_model, app::AssetManager& assets)
    : BaseScreen(view_model, assets) {
    init();
}

void SettingsScreen::build_content(lv_obj_t* content) {
    view_model().set_title("设置");
    view_model().refresh_status();
    view_model().set_hint("Enter 打开或切换");
    view_model().set_hints("Fn+Z/C 调整   Esc 返回");

    list_ = lv_obj_create(content);
    claude::strip(list_);
    lv_obj_set_size(list_, LV_PCT(100), LV_PCT(100));
    lv_obj_set_style_pad_hor(list_, 8, 0);
    lv_obj_set_style_pad_ver(list_, 6, 0);
    lv_obj_set_flex_flow(list_, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(list_, 2, 0);
    lv_obj_set_scroll_dir(list_, LV_DIR_VER);
    lv_obj_add_flag(list_, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_scrollbar_mode(list_, LV_SCROLLBAR_MODE_OFF);

    rebuild_rows();
}

void SettingsScreen::rebuild_rows() {
    lv_obj_clean(list_);
    for (int i = 0; i < kRowCount; ++i) {
        rows_[i] = nullptr;
        values_[i] = nullptr;
    }

    const auto& settings = view_model().model().settings();
    const auto* active = view_model().model().active_provider();
    const auto& bridge = view_model().model().bridge_config();
    const auto& claude_code = view_model().model().claude_code_config();
    const bool local_claude =
        view_model().model().chat_backend() == model::ChatBackend::LocalClaudeCode;
    const std::string bridge_value =
        !bridge.enabled ? "未开启  >" : (bridge.url.empty() ? "未配置  >" : "已开启  >");
    const std::string claude_value =
        local_claude ? "使用中  >"
                     : ((claude_code.base_url.empty() && claude_code.auth_token.empty())
                            ? "未配置  >"
                            : "已配置  >");
    const auto& skills = view_model().model().skills();
    const auto& mcp_servers = view_model().model().mcp_servers();
    const auto enabled_skills =
        std::count_if(skills.begin(), skills.end(), [](const auto& item) { return item.enabled; });
    const auto enabled_mcp = std::count_if(
        mcp_servers.begin(), mcp_servers.end(), [](const auto& item) { return item.enabled; });
    const std::string skill_value =
        skills.empty() ? "未配置  >"
                       : (std::to_string(enabled_skills) + "/" + std::to_string(skills.size()) +
                          " 启用  >");
    const std::string mcp_value =
        mcp_servers.empty() ? "未配置  >"
                            : (std::to_string(enabled_mcp) + "/" +
                               std::to_string(mcp_servers.size()) + " 启用  >");
    const std::string values[kRowCount] = {
        "进入  >",
        active ? active->name : "未配置",
        local_claude ? "本机 Claude Code" : "直连模型",
        claude_value,
        skill_value,
        mcp_value,
        std::to_string(settings.request_timeout_seconds) + " 秒",
        std::to_string(settings.max_output_tokens),
        settings.log_level,
        "打开  >",
        bridge_value,
        "v0.1.8",
    };
    const char* labels[kRowCount] = {"供应商管理",
                                     "当前供应商",
                                     "对话模式",
                                     "本机 Claude Code",
                                     "技能管理",
                                     "MCP 服务",
                                     "请求超时",
                                     "最大输出长度",
                                     "日志级别",
                                     "局域网配置",
                                     "电脑桥接",
                                     "关于 Claude Zero"};

    for (int i = 0; i < kRowCount; ++i) {
        auto* row = lv_obj_create(list_);
        rows_[i] = row;
        claude::strip(row);
        lv_obj_set_size(row, LV_PCT(100), 20);
        lv_obj_set_style_radius(row, 4, 0);
        lv_obj_set_style_pad_hor(row, 6, 0);
        lv_obj_set_style_border_side(row, LV_BORDER_SIDE_LEFT, 0);
        lv_obj_set_style_border_width(row, 2, 0);
        lv_obj_set_style_border_color(row, claude::color(claude::kBackground), 0);
        lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(row, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER,
                              LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_column(row, 4, 0);

        auto* label = lv_label_create(row);
        lv_label_set_text(label, labels[i]);
        lv_obj_set_style_text_font(label, load_font(assets(), 10), 0);
        lv_obj_set_style_text_color(label, claude::color(claude::kTextPrimary), 0);
        lv_obj_set_flex_grow(label, 1);

        auto* value = lv_label_create(row);
        lv_label_set_text(value, values[i].c_str());
        lv_obj_set_style_text_font(value, load_font(assets(), 9), 0);
        lv_obj_set_style_text_color(
            value,
            claude::color((i <= 5 || i == 9 || i == 10) ? claude::kAccent
                                                         : claude::kTextSecondary),
            0);
        lv_obj_set_width(value, 110);
        lv_obj_set_style_text_align(value, LV_TEXT_ALIGN_RIGHT, 0);
        lv_label_set_long_mode(value, LV_LABEL_LONG_DOT);
        lv_obj_set_height(value, load_font(assets(), 9)->line_height);
        values_[i] = value;
    }

    refresh_selection();
}

void SettingsScreen::refresh_selection() {
    for (int i = 0; i < kRowCount; ++i) {
        const bool active = i == focus_;
        lv_obj_set_style_bg_opa(rows_[i], active ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
        lv_obj_set_style_bg_color(rows_[i], claude::color(claude::kSelected), 0);
        lv_obj_set_style_border_color(
            rows_[i], claude::color(active ? claude::kAccent : claude::kBackground), 0);
    }
}

void SettingsScreen::adjust(int delta) {
    auto& model = view_model().model();
    auto& settings = model.settings();
    if (focus_ == 2) {
        const auto next = model.chat_backend() == model::ChatBackend::LocalClaudeCode
                              ? model::ChatBackend::DirectApi
                              : model::ChatBackend::LocalClaudeCode;
        model.set_chat_backend(next);
        view_model().refresh_status();
    }
    else if (focus_ == 6) {
        const int index = cycle_index(kTimeoutOptions, settings.request_timeout_seconds, delta);
        settings.request_timeout_seconds = kTimeoutOptions[static_cast<std::size_t>(index)];
    }
    else if (focus_ == 7) {
        const int index = cycle_index(kMaxTokenOptions, settings.max_output_tokens, delta);
        settings.max_output_tokens = kMaxTokenOptions[static_cast<std::size_t>(index)];
    }
    else if (focus_ == 8) {
        const int index = cycle_index(kLogLevelOptions, settings.log_level, delta);
        settings.log_level = kLogLevelOptions[static_cast<std::size_t>(index)];
        apply_log_level();
    }
    else {
        return;
    }
    persist();
    rebuild_rows();
}

void SettingsScreen::persist() {
    std::string error;
    if (!storage::save_providers(view_model().model(), error)) {
        view_model().set_hint("设置保存失败");
    }
}

void SettingsScreen::apply_log_level() {
    const auto& level = view_model().model().settings().log_level;
    if (level == "debug") {
        logger::Logger::set_level(logger::LogLevel::DEBUG);
    }
    else if (level == "warn") {
        logger::Logger::set_level(logger::LogLevel::WARN);
    }
    else if (level == "error") {
        logger::Logger::set_level(logger::LogLevel::ERROR);
    }
    else {
        logger::Logger::set_level(logger::LogLevel::INFO);
    }
}

bool SettingsScreen::handle_key(uint32_t key, bool long_pressed) {
    if (long_pressed) {
        return false;
    }

    switch (key) {
        case LV_KEY_UP:
            focus_ = (focus_ + kRowCount - 1) % kRowCount;
            refresh_selection();
            if (rows_[focus_]) {
                lv_obj_scroll_to_view(rows_[focus_], LV_ANIM_OFF);
            }
            return true;
        case LV_KEY_DOWN:
            focus_ = (focus_ + 1) % kRowCount;
            refresh_selection();
            if (rows_[focus_]) {
                lv_obj_scroll_to_view(rows_[focus_], LV_ANIM_OFF);
            }
            return true;
        case LV_KEY_LEFT:
            adjust(-1);
            return true;
        case LV_KEY_RIGHT:
            adjust(1);
            return true;
        case LV_KEY_ENTER:
            if (focus_ == 0 || focus_ == 1) {
                view_model().show_providers();
            }
            else if (focus_ == 2) {
                adjust(1);
            }
            else if (focus_ == 3) {
                view_model().show_claude_code();
            }
            else if (focus_ == 4) {
                view_model().show_skills();
            }
            else if (focus_ == 5) {
                view_model().show_mcp_servers();
            }
            else if (focus_ >= 6 && focus_ <= 8) {
                adjust(1);
            }
            else if (focus_ == 9) {
                view_model().show_pairing();
            }
            else if (focus_ == 10) {
                view_model().show_bridge();
            }
            return true;
        default:
            return false;
    }
}

} // namespace screen
