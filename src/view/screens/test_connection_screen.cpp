/*
 * Claude Zero
 *
 * SPDX-License-Identifier: MIT
 */

#include "test_connection_screen.h"

#include "asset_manager.h"
#include "claude_style.h"
#include "logger.h"
#include "provider_store.h"
#include <cstdio>

namespace screen {

namespace claude = view::claude;
namespace {

const lv_font_t* load_font(app::AssetManager& assets, uint32_t size, bool bold = false) {
    auto* font = assets.load_standard_font(
        size, bold ? app::StandardFontWeight::Bold : app::StandardFontWeight::Regular);
    return font ? font : claude::fallback_font(size);
}

const char* const kStepNames[4] = {"DNS 解析", "TLS 握手", "密钥鉴权", "模型可用性"};
const char* const kStepValues[4] = {"12 ms", "86 ms", "通过", "可用 · 支持工具"};

void set_hidden(lv_obj_t* obj, bool hidden) {
    if (!obj) {
        return;
    }
    if (hidden) {
        lv_obj_add_flag(obj, LV_OBJ_FLAG_HIDDEN);
    }
    else {
        lv_obj_remove_flag(obj, LV_OBJ_FLAG_HIDDEN);
    }
}

} // namespace

TestConnectionScreen::TestConnectionScreen(viewmodel::BaseViewModel& view_model,
                                           app::AssetManager& assets)
    : BaseScreen(view_model, assets) {
    init();
}

TestConnectionScreen::~TestConnectionScreen() {
    cancel_.store(true);
    if (timer_) {
        lv_timer_delete(timer_);
        timer_ = nullptr;
    }
    if (worker_.joinable()) {
        worker_.join();
    }
}

void TestConnectionScreen::build_content(lv_obj_t* content) {
    view_model().set_title("测试连接");
    const auto* provider = view_model().model().selected_provider();
    if (provider) {
        view_model().set_status(provider->name.c_str());
    }
    view_model().set_hint("正在检测连接");
    view_model().set_hints("Esc 返回");

    auto* card = lv_obj_create(content);
    claude::strip(card);
    lv_obj_set_size(card, 304, 122);
    lv_obj_align(card, LV_ALIGN_TOP_MID, 0, 6);
    lv_obj_set_style_bg_color(card, claude::color(claude::kPanel), 0);
    lv_obj_set_style_bg_opa(card, LV_OPA_COVER, 0);
    lv_obj_set_style_border_color(card, claude::color(claude::kBorder), 0);
    lv_obj_set_style_border_width(card, 1, 0);
    lv_obj_set_style_radius(card, 5, 0);
    lv_obj_set_style_pad_all(card, 5, 0);
    lv_obj_set_style_pad_hor(card, 7, 0);
    lv_obj_set_flex_flow(card, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(card, 3, 0);

    auto* header = lv_obj_create(card);
    claude::strip(header);
    lv_obj_set_size(header, LV_PCT(100), 24);
    lv_obj_set_flex_flow(header, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(header, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER,
                          LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(header, 7, 0);

    auto* ring = lv_obj_create(header);
    claude::strip(ring);
    lv_obj_set_size(ring, 22, 22);
    lv_obj_set_style_radius(ring, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(ring, claude::color(0x173126), 0);
    lv_obj_set_style_bg_opa(ring, LV_OPA_COVER, 0);
    lv_obj_set_style_border_color(ring, claude::color(0x2B6A49), 0);
    lv_obj_set_style_border_width(ring, 1, 0);
    auto* ring_label = lv_label_create(ring);
    lv_label_set_text(ring_label, "…");
    lv_obj_set_style_text_font(ring_label, load_font(assets(), 10, true), 0);
    lv_obj_set_style_text_color(ring_label, claude::color(claude::kTool), 0);
    lv_obj_center(ring_label);

    auto* heading = lv_obj_create(header);
    claude::strip(heading);
    lv_obj_set_size(heading, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(heading, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(heading, 1, 0);

    title_ = lv_label_create(heading);
    lv_label_set_text(title_, "检测中");
    lv_obj_set_style_text_font(title_, load_font(assets(), 11, true), 0);
    lv_obj_set_style_text_color(title_, claude::color(claude::kTextPrimary), 0);

    subtitle_ = lv_label_create(heading);
    lv_label_set_text(subtitle_, provider ? provider->base_url.c_str() : "未选择供应商");
    lv_obj_set_style_text_font(subtitle_, load_font(assets(), 7), 0);
    lv_obj_set_style_text_color(subtitle_, claude::color(claude::kTextSecondary), 0);

    latency_ = lv_label_create(header);
    lv_label_set_text(latency_, "");
    lv_obj_set_style_text_font(latency_, load_font(assets(), 8), 0);
    lv_obj_set_style_text_color(latency_, claude::color(claude::kSuccess), 0);
    lv_obj_set_flex_grow(latency_, 1);
    lv_obj_set_style_text_align(latency_, LV_TEXT_ALIGN_RIGHT, 0);

    for (int i = 0; i < 4; ++i) {
        auto* row = lv_obj_create(card);
        claude::strip(row);
        lv_obj_set_size(row, LV_PCT(100), 12);
        lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(row, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER,
                              LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_column(row, 4, 0);

        auto* icon = lv_label_create(row);
        lv_label_set_text(icon, "");
        lv_obj_set_style_text_font(icon, load_font(assets(), 8), 0);
        lv_obj_set_style_text_color(icon, claude::color(claude::kTextDim), 0);
        lv_obj_set_width(icon, 10);

        auto* label = lv_label_create(row);
        lv_label_set_text(label, kStepNames[i]);
        lv_obj_set_style_text_font(label, load_font(assets(), 8), 0);
        lv_obj_set_style_text_color(label, claude::color(claude::kTextSecondary), 0);
        lv_obj_set_flex_grow(label, 1);

        auto* value = lv_label_create(row);
        lv_label_set_text(value, "");
        lv_obj_set_style_text_font(value, load_font(assets(), 7), 0);
        lv_obj_set_style_text_color(value, claude::color(claude::kTextSecondary), 0);
        lv_obj_set_width(value, 80);
        lv_obj_set_style_text_align(value, LV_TEXT_ALIGN_RIGHT, 0);

        rows_[i] = {row, icon, label, value};
    }

    actions_ = lv_obj_create(card);
    claude::strip(actions_);
    lv_obj_set_size(actions_, LV_PCT(100), 18);
    lv_obj_set_flex_flow(actions_, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(actions_, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER,
                          LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(actions_, 4, 0);

    auto* apply = lv_obj_create(actions_);
    claude::strip(apply);
    lv_obj_set_height(apply, 17);
    lv_obj_set_flex_grow(apply, 1);
    lv_obj_set_style_bg_color(apply, claude::color(claude::kAccent), 0);
    lv_obj_set_style_bg_opa(apply, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(apply, 3, 0);
    auto* apply_label = lv_label_create(apply);
    lv_label_set_text(apply_label, "设为当前供应商  Enter");
    lv_obj_set_style_text_font(apply_label, load_font(assets(), 7, true), 0);
    lv_obj_set_style_text_color(apply_label, claude::color(0x1A0F0A), 0);
    lv_obj_center(apply_label);

    auto* edit = lv_obj_create(actions_);
    claude::strip(edit);
    lv_obj_set_size(edit, 58, 17);
    lv_obj_set_style_bg_color(edit, claude::color(claude::kPanelDark), 0);
    lv_obj_set_style_bg_opa(edit, LV_OPA_COVER, 0);
    lv_obj_set_style_border_color(edit, claude::color(0x303848), 0);
    lv_obj_set_style_border_width(edit, 1, 0);
    lv_obj_set_style_radius(edit, 3, 0);
    auto* edit_label = lv_label_create(edit);
    lv_label_set_text(edit_label, "编辑  E");
    lv_obj_set_style_text_font(edit_label, load_font(assets(), 7), 0);
    lv_obj_set_style_text_color(edit_label, claude::color(claude::kTextSecondary), 0);
    lv_obj_center(edit_label);
    set_hidden(actions_, true);

    error_ = lv_label_create(card);
    lv_label_set_text(error_, "");
    lv_obj_set_width(error_, LV_PCT(100));
    lv_obj_set_style_text_font(error_, load_font(assets(), 8), 0);
    lv_obj_set_style_text_color(error_, claude::color(claude::kDanger), 0);
    lv_label_set_long_mode(error_, LV_LABEL_LONG_WRAP);
    set_hidden(error_, true);

    start_test();
}

void TestConnectionScreen::start_test() {
    if (timer_) {
        lv_timer_delete(timer_);
        timer_ = nullptr;
    }
    cancel_.store(false);
    worker_done_.store(false);
    done_ = false;
    failed_ = false;
    step_ = 0;
    probe_step_ = 0;
    ticks_ = 0;

    const auto* provider_ptr = view_model().model().selected_provider();
    if (!provider_ptr) {
        failed_ = true;
        view_model().finish_connection_test(false, "未选择供应商");
        finish();
        return;
    }
    model::ProviderProfile provider = *provider_ptr;
    if (worker_.joinable()) {
        worker_.join();
    }
    const int timeout = view_model().model().settings().request_timeout_seconds;
    worker_ = std::thread([this, provider, timeout]() {
        result_ = net::test_connection(provider, &cancel_, timeout);
        worker_done_.store(true);
    });

    refresh();
    timer_ = lv_timer_create(timer_cb, 80, this);
}

void TestConnectionScreen::refresh() {
    for (int i = 0; i < 4; ++i) {
        auto& row = rows_[i];
        if (failed_ && i >= step_) {
            lv_label_set_text(row.icon, i == step_ ? "×" : "");
            lv_obj_set_style_text_color(
                row.icon, claude::color(i == step_ ? claude::kDanger : claude::kTextDim), 0);
            continue;
        }
        if (i < step_) {
            lv_label_set_text(row.icon, "√");
            lv_obj_set_style_text_color(row.icon, claude::color(claude::kSuccess), 0);
            lv_label_set_text(row.value, "");
            lv_obj_set_style_text_color(row.value, claude::color(0x9DD8B6), 0);
            lv_obj_set_style_text_color(row.label, claude::color(claude::kTextSecondary), 0);
        }
        else if (i == step_) {
            lv_label_set_text(row.icon, "…");
            lv_obj_set_style_text_color(row.icon, claude::color(claude::kTool), 0);
            lv_label_set_text(row.value, "检测中");
            lv_obj_set_style_text_color(row.value, claude::color(claude::kTextSecondary), 0);
            lv_obj_set_style_text_color(row.label, claude::color(claude::kTextPrimary), 0);
        }
        else {
            lv_label_set_text(row.icon, "");
            lv_label_set_text(row.value, "");
            lv_obj_set_style_text_color(row.label, claude::color(claude::kTextDim), 0);
        }
    }
}

void TestConnectionScreen::finish() {
    if (timer_) {
        lv_timer_delete(timer_);
        timer_ = nullptr;
    }
    if (worker_.joinable()) {
        worker_.join();
    }

    char dns_text[32]{};
    char tls_text[32]{};
    char total_text[32]{};
    std::snprintf(dns_text, sizeof(dns_text), "%.0f ms", result_.dns_ms);
    std::snprintf(tls_text, sizeof(tls_text), "%.0f ms", result_.tls_ms);
    std::snprintf(total_text, sizeof(total_text), "%.0f ms", result_.total_ms);

    if (done_) {
        lv_obj_set_style_text_color(title_, claude::color(claude::kTextPrimary), 0);
        lv_label_set_text(title_, "连接成功");
        lv_label_set_text(latency_, total_text);
        lv_obj_set_style_text_color(latency_, claude::color(claude::kSuccess), 0);
        set_hidden(actions_, false);
        set_hidden(error_, true);
        view_model().set_hint("已校验协议与模型能力");
        view_model().set_hints("Enter 设为当前   E 编辑");
        refresh();
        const char* values[4] = {dns_text, tls_text, "通过", "可用 · 支持工具"};
        for (int i = 0; i < 4; ++i) {
            lv_label_set_text(rows_[i].icon, "√");
            lv_obj_set_style_text_color(rows_[i].icon, claude::color(claude::kSuccess), 0);
            lv_label_set_text(rows_[i].value, values[i]);
            lv_obj_set_style_text_color(rows_[i].value, claude::color(0x9DD8B6), 0);
            lv_obj_set_style_text_color(rows_[i].label, claude::color(claude::kTextSecondary), 0);
        }
        // Reflect the tested provider in the model.
        if (auto* provider = view_model().model().selected_provider()) {
            provider->status = "可用";
            provider->available = true;
        }
        {
            std::string save_error;
            storage::save_providers(view_model().model(), save_error);
        }
    }
    else {
        lv_obj_set_style_text_color(title_, claude::color(claude::kDanger), 0);
        lv_label_set_text(title_, "连接失败");
        lv_label_set_text(latency_, "");
        lv_label_set_text(error_, view_model().model().test_error().c_str());
        set_hidden(error_, false);
        set_hidden(actions_, true);
        view_model().set_hint("请检查配置后重试");
        view_model().set_hints("R 重新测试   E 编辑");
        refresh();
        for (int i = 0; i < 4; ++i) {
            if (i < step_) {
                lv_label_set_text(rows_[i].icon, "√");
                lv_obj_set_style_text_color(rows_[i].icon, claude::color(claude::kSuccess), 0);
                lv_label_set_text(rows_[i].value, i == 0 ? dns_text : (i == 1 ? tls_text : "通过"));
                lv_obj_set_style_text_color(rows_[i].value, claude::color(0x9DD8B6), 0);
            }
            else if (i == step_) {
                lv_label_set_text(rows_[i].icon, "×");
                lv_obj_set_style_text_color(rows_[i].icon, claude::color(claude::kDanger), 0);
                lv_label_set_text(rows_[i].value, "失败");
                lv_obj_set_style_text_color(rows_[i].value, claude::color(claude::kDanger), 0);
            }
        }
        if (auto* provider = view_model().model().selected_provider()) {
            provider->status = "失败：" + view_model().model().test_error();
            provider->available = false;
            std::string save_error;
            storage::save_providers(view_model().model(), save_error);
        }
    }
}

void TestConnectionScreen::timer_cb(lv_timer_t* timer) {
    auto* screen = static_cast<TestConnectionScreen*>(lv_timer_get_user_data(timer));
    if (!screen) {
        return;
    }
    if (!screen->worker_done_.load()) {
        ++screen->ticks_;
        if (screen->ticks_ % 3 == 0 && screen->probe_step_ < 3) {
            ++screen->probe_step_;
            screen->step_ = screen->probe_step_;
            screen->refresh();
        }
        return;
    }

    if (screen->result_.ok) {
        screen->done_ = true;
        screen->step_ = 4;
        screen->view_model().finish_connection_test(true, "");
    }
    else {
        screen->failed_ = true;
        screen->step_ = screen->result_.failed_step >= 0 ? screen->result_.failed_step : 0;
        screen->view_model().finish_connection_test(false, screen->result_.message);
        LOG_WARN("connection test failed at step {}: {}",
                 screen->step_,
                 screen->result_.message);
    }
    screen->finish();
}

bool TestConnectionScreen::handle_key(uint32_t key, bool long_pressed) {
    if (long_pressed) {
        return false;
    }

    if (key == LV_KEY_ENTER && done_) {
        view_model().set_selected_provider_active();
        std::string error;
        storage::save_providers(view_model().model(), error);
        view_model().show_providers();
        return true;
    }
    if ((key == 'e' || key == 'E') && (done_ || failed_)) {
        view_model().edit_selected_provider();
        return true;
    }
    if ((key == 'r' || key == 'R') && (done_ || failed_)) {
        set_hidden(actions_, true);
        set_hidden(error_, true);
        lv_obj_set_style_text_color(title_, claude::color(claude::kTextPrimary), 0);
        lv_label_set_text(title_, "检测中");
        lv_label_set_text(latency_, "");
        lv_label_set_text(error_, "");
        view_model().set_hint("正在检测连接");
        view_model().set_hints("Esc 返回");
        start_test();
        return true;
    }
    return false;
}

} // namespace screen
