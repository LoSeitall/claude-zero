/*
 * Claude Zero
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include "base_model.h"
#include "subjects.h"

#include "lvgl.h"

#include <string>

namespace viewmodel {

class BaseViewModel {
public:
    BaseViewModel();
    ~BaseViewModel();

    BaseViewModel(const BaseViewModel&) = delete;
    BaseViewModel& operator=(const BaseViewModel&) = delete;

    model::BaseModel& model();
    const model::BaseModel& model() const;

    lv_subject_t* title_subject();
    lv_subject_t* status_subject();
    lv_subject_t* hint_subject();
    lv_subject_t* hints_subject();
    lv_subject_t* dark_mode_subject();
    lv_subject_t* current_page_subject();
    lv_subject_t* quit_requested_subject();

    bool is_dark_mode() const;
    void set_dark_mode(bool enabled);
    void toggle_dark_mode();

    model::AppPage current_page() const;
    void show_page(model::AppPage page);
    void back();
    void request_quit();

    void set_title(const char* title);
    void set_status(const char* status);
    void set_hint(const char* hint);
    void set_hints(const char* hints);
    void refresh_status();

    void show_sessions();
    void open_selected_session();
    void new_session();
    void show_providers();
    void edit_selected_provider();
    void set_provider_edit_new(bool is_new);
    bool provider_edit_new() const;
    void test_selected_provider();
    void show_settings();
    void show_pairing();
    void show_bridge();
    void show_claude_code();
    void show_skills();
    void edit_selected_skill();
    void set_skill_edit_new(bool is_new);
    bool skill_edit_new() const;
    void show_mcp_servers();
    void edit_selected_mcp_server();
    void set_mcp_edit_new(bool is_new);
    bool mcp_edit_new() const;

    void select_next_provider();
    void select_previous_provider();
    bool set_selected_provider_active();
    void select_next_session();
    void select_previous_session();

    void append_user_message(const std::string& text);
    void append_assistant_message(const std::string& text);
    void append_assistant_delta(const std::string& text);
    void append_error_message(const std::string& text);
    void finish_assistant_message();

    void start_connection_test();
    void finish_connection_test(bool success, const std::string& error);

private:
    void publish_page();
    model::AppPage page_parent(model::AppPage page) const;

    model::BaseModel model_;
    reactive::StringSubject<64> title_subject_;
    reactive::StringSubject<64> status_subject_;
    reactive::StringSubject<128> hint_subject_;
    reactive::StringSubject<160> hints_subject_;
    reactive::BoolSubject dark_mode_subject_;
    reactive::IntSubject current_page_subject_;
    reactive::BoolSubject quit_requested_subject_;
    bool provider_edit_new_{false};
    bool skill_edit_new_{false};
    bool mcp_edit_new_{false};
};

} // namespace viewmodel