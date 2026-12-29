/*
 * Claude Zero
 *
 * SPDX-License-Identifier: MIT
 */

#include "base_viewmodel.h"

#include <utility>

namespace viewmodel {
namespace {

int page_to_int(model::AppPage page) {
    return static_cast<int>(page);
}

} // namespace

BaseViewModel::BaseViewModel()
    : title_subject_(model_.app_title()),
      status_subject_("DeepSeek"),
      hint_subject_(""),
      hints_subject_(""),
      dark_mode_subject_(model_.dark_mode()),
      current_page_subject_(page_to_int(model_.current_page())),
      quit_requested_subject_(false) {
    refresh_status();
}

BaseViewModel::~BaseViewModel() = default;

model::BaseModel& BaseViewModel::model() {
    return model_;
}

const model::BaseModel& BaseViewModel::model() const {
    return model_;
}

lv_subject_t* BaseViewModel::title_subject() {
    return title_subject_.native();
}

lv_subject_t* BaseViewModel::status_subject() {
    return status_subject_.native();
}

lv_subject_t* BaseViewModel::hint_subject() {
    return hint_subject_.native();
}

lv_subject_t* BaseViewModel::hints_subject() {
    return hints_subject_.native();
}

lv_subject_t* BaseViewModel::dark_mode_subject() {
    return dark_mode_subject_.native();
}

lv_subject_t* BaseViewModel::current_page_subject() {
    return current_page_subject_.native();
}

lv_subject_t* BaseViewModel::quit_requested_subject() {
    return quit_requested_subject_.native();
}

bool BaseViewModel::is_dark_mode() const {
    return model_.dark_mode();
}

void BaseViewModel::set_dark_mode(bool enabled) {
    model_.set_dark_mode(enabled);
    dark_mode_subject_.set(enabled);
}

void BaseViewModel::toggle_dark_mode() {
    set_dark_mode(!is_dark_mode());
}

model::AppPage BaseViewModel::current_page() const {
    return model_.current_page();
}

void BaseViewModel::show_page(model::AppPage page) {
    model_.set_current_page(page);
    publish_page();
    refresh_status();
}

void BaseViewModel::back() {
    const auto current = current_page();
    show_page(page_parent(current));
}

model::AppPage BaseViewModel::page_parent(model::AppPage page) const {
    switch (page) {
        case model::AppPage::Chat:
            return model::AppPage::Sessions;
        case model::AppPage::Providers:
            return model::AppPage::Sessions;
        case model::AppPage::ProviderEdit:
        case model::AppPage::TestConnection:
            return model::AppPage::Providers;
        case model::AppPage::Pairing:
        case model::AppPage::Bridge:
        case model::AppPage::ClaudeCode:
        case model::AppPage::Skills:
        case model::AppPage::McpServers:
            return model::AppPage::Settings;
        case model::AppPage::SkillEdit:
            return model::AppPage::Skills;
        case model::AppPage::McpEdit:
            return model::AppPage::McpServers;
        case model::AppPage::Settings:
        case model::AppPage::Sessions:
        default:
            return model::AppPage::Sessions;
    }
}

void BaseViewModel::request_quit() {
    quit_requested_subject_.set(true);
}

void BaseViewModel::set_title(const char* title) {
    title_subject_.set(title);
}

void BaseViewModel::set_status(const char* status) {
    status_subject_.set(status);
}

void BaseViewModel::set_hint(const char* hint) {
    hint_subject_.set(hint);
}

void BaseViewModel::set_hints(const char* hints) {
    hints_subject_.set(hints);
}

void BaseViewModel::refresh_status() {
    if (model_.chat_backend() == model::ChatBackend::LocalClaudeCode) {
        status_subject_.set("Claude Code");
        return;
    }
    const auto* provider = model_.active_provider();
    status_subject_.set(provider ? provider->name.c_str() : "未配置");
}

void BaseViewModel::show_sessions() {
    show_page(model::AppPage::Sessions);
}

void BaseViewModel::open_selected_session() {
    show_page(model::AppPage::Chat);
}

void BaseViewModel::new_session() {
    model_.new_session();
    show_page(model::AppPage::Chat);
}

void BaseViewModel::show_providers() {
    show_page(model::AppPage::Providers);
}

void BaseViewModel::edit_selected_provider() {
    if (model_.selected_provider()) {
        provider_edit_new_ = false;
        show_page(model::AppPage::ProviderEdit);
    }
}

void BaseViewModel::set_provider_edit_new(bool is_new) {
    provider_edit_new_ = is_new;
}

bool BaseViewModel::provider_edit_new() const {
    return provider_edit_new_;
}

void BaseViewModel::test_selected_provider() {
    if (model_.selected_provider()) {
        start_connection_test();
        show_page(model::AppPage::TestConnection);
    }
}

void BaseViewModel::show_settings() {
    show_page(model::AppPage::Settings);
}

void BaseViewModel::show_pairing() {
    show_page(model::AppPage::Pairing);
}

void BaseViewModel::show_bridge() {
    show_page(model::AppPage::Bridge);
}

void BaseViewModel::show_claude_code() {
    show_page(model::AppPage::ClaudeCode);
}

void BaseViewModel::show_skills() {
    show_page(model::AppPage::Skills);
}

void BaseViewModel::edit_selected_skill() {
    if (model_.selected_skill()) {
        skill_edit_new_ = false;
        show_page(model::AppPage::SkillEdit);
    }
}

void BaseViewModel::set_skill_edit_new(bool is_new) {
    skill_edit_new_ = is_new;
}

bool BaseViewModel::skill_edit_new() const {
    return skill_edit_new_;
}

void BaseViewModel::show_mcp_servers() {
    show_page(model::AppPage::McpServers);
}

void BaseViewModel::edit_selected_mcp_server() {
    if (model_.selected_mcp_server()) {
        mcp_edit_new_ = false;
        show_page(model::AppPage::McpEdit);
    }
}

void BaseViewModel::set_mcp_edit_new(bool is_new) {
    mcp_edit_new_ = is_new;
}

bool BaseViewModel::mcp_edit_new() const {
    return mcp_edit_new_;
}

void BaseViewModel::select_next_provider() {
    model_.move_provider_selection(1);
}

void BaseViewModel::select_previous_provider() {
    model_.move_provider_selection(-1);
}

bool BaseViewModel::set_selected_provider_active() {
    const bool changed = model_.set_active_provider(model_.selected_provider_index());
    if (changed) {
        refresh_status();
    }
    return changed;
}

void BaseViewModel::select_next_session() {
    model_.move_session_selection(1);
}

void BaseViewModel::select_previous_session() {
    model_.move_session_selection(-1);
}

void BaseViewModel::append_user_message(const std::string& text) {
    model_.chat_lines().push_back({model::ChatRole::User, text, "", "", true});
}

void BaseViewModel::append_assistant_message(const std::string& text) {
    model_.chat_lines().push_back({model::ChatRole::Assistant, text, "", "", true});
}

void BaseViewModel::append_assistant_delta(const std::string& text) {
    auto& lines = model_.chat_lines();
    if (lines.empty() || lines.back().role != model::ChatRole::Assistant) {
        return;
    }
    lines.back().text += text;
}

void BaseViewModel::append_error_message(const std::string& text) {
    model_.chat_lines().push_back({model::ChatRole::Error, text, "", "", true});
}

void BaseViewModel::finish_assistant_message() {
    model_.set_generating(false);
}

void BaseViewModel::start_connection_test() {
    model_.set_test_step(0);
    model_.set_test_success(false);
    model_.set_test_error("");
}

void BaseViewModel::finish_connection_test(bool success, const std::string& error) {
    model_.set_test_success(success);
    model_.set_test_error(error);
}

void BaseViewModel::publish_page() {
    current_page_subject_.set(page_to_int(model_.current_page()));
}

} // namespace viewmodel