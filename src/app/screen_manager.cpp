/*
 * Claude Zero
 *
 * SPDX-License-Identifier: MIT
 */

#include "screen_manager.h"

#include "bridge_screen.h"
#include "chat_screen.h"
#include "claude_code_screen.h"
#include "mcp_edit_screen.h"
#include "mcp_list_screen.h"
#include "pairing_screen.h"
#include "provider_edit_screen.h"
#include "provider_list_screen.h"
#include "session_list_screen.h"
#include "settings_screen.h"
#include "skill_edit_screen.h"
#include "skill_list_screen.h"
#include "test_connection_screen.h"

namespace app {
namespace {

void flush_requested_page_async(void* user_data) {
    auto* manager = static_cast<ScreenManager*>(user_data);
    if (manager) {
        manager->flush_requested_page();
    }
}

void current_page_observer(lv_observer_t* observer, lv_subject_t* subject) {
    auto* manager = static_cast<ScreenManager*>(lv_observer_get_target(observer));
    if (!manager) {
        return;
    }

    manager->request_page(static_cast<model::AppPage>(lv_subject_get_int(subject)));
}

} // namespace

ScreenManager::ScreenManager(viewmodel::BaseViewModel& view_model, AssetManager& assets)
    : view_model_(view_model), assets_(assets) {}

ScreenManager::~ScreenManager() {
    lv_async_call_cancel(flush_requested_page_async, this);

    if (page_observer_) {
        lv_observer_remove(page_observer_);
        page_observer_ = nullptr;
    }
}

void ScreenManager::start() {
    if (page_observer_) {
        return;
    }

    page_observer_ = lv_subject_add_observer_with_target(view_model_.current_page_subject(),
                                                         current_page_observer,
                                                         this,
                                                         nullptr);
}

void ScreenManager::request_page(model::AppPage page) {
    requested_page_ = page;

    if (page_switch_scheduled_) {
        return;
    }

    page_switch_scheduled_ = lv_async_call(flush_requested_page_async, this) == LV_RESULT_OK;
}

void ScreenManager::flush_requested_page() {
    page_switch_scheduled_ = false;

    if (has_loaded_page_ && requested_page_ == loaded_page_) {
        return;
    }

    show_page(requested_page_);
}

void ScreenManager::show_page(model::AppPage page) {
    switch (page) {
        case model::AppPage::Chat:
            load_screen(std::make_unique<screen::ChatScreen>(view_model_, assets_));
            break;
        case model::AppPage::Providers:
            load_screen(std::make_unique<screen::ProviderListScreen>(view_model_, assets_));
            break;
        case model::AppPage::ProviderEdit:
            load_screen(std::make_unique<screen::ProviderEditScreen>(view_model_, assets_));
            break;
        case model::AppPage::TestConnection:
            load_screen(std::make_unique<screen::TestConnectionScreen>(view_model_, assets_));
            break;
        case model::AppPage::Settings:
            load_screen(std::make_unique<screen::SettingsScreen>(view_model_, assets_));
            break;
        case model::AppPage::Pairing:
            load_screen(std::make_unique<screen::PairingScreen>(view_model_, assets_));
            break;
        case model::AppPage::Bridge:
            load_screen(std::make_unique<screen::BridgeScreen>(view_model_, assets_));
            break;
        case model::AppPage::ClaudeCode:
            load_screen(std::make_unique<screen::ClaudeCodeScreen>(view_model_, assets_));
            break;
        case model::AppPage::Skills:
            load_screen(std::make_unique<screen::SkillListScreen>(view_model_, assets_));
            break;
        case model::AppPage::SkillEdit:
            load_screen(std::make_unique<screen::SkillEditScreen>(view_model_, assets_));
            break;
        case model::AppPage::McpServers:
            load_screen(std::make_unique<screen::McpListScreen>(view_model_, assets_));
            break;
        case model::AppPage::McpEdit:
            load_screen(std::make_unique<screen::McpEditScreen>(view_model_, assets_));
            break;
        case model::AppPage::Sessions:
        default:
            load_screen(std::make_unique<screen::SessionListScreen>(view_model_, assets_));
            break;
    }
    loaded_page_ = page;
    has_loaded_page_ = true;
}

bool ScreenManager::handle_key(uint32_t key, bool long_pressed) {
    return current_screen_ && current_screen_->handle_key(key, long_pressed);
}

lv_obj_t* ScreenManager::current_screen() const {
    return current_screen_ ? current_screen_->root() : nullptr;
}

void ScreenManager::load_screen(std::unique_ptr<screen::BaseScreen> next_screen) {
    if (!next_screen || !next_screen->root()) {
        return;
    }

    lv_screen_load(next_screen->root());
    current_screen_ = std::move(next_screen);
}

} // namespace app