/*
 * Claude Zero
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstddef>
#include <string>
#include <vector>

namespace model {

enum class AppPage {
    Sessions       = 0,
    Chat           = 1,
    Providers      = 2,
    ProviderEdit   = 3,
    TestConnection = 4,
    Settings       = 5,
    Pairing        = 6,
    Bridge         = 7,
    ClaudeCode     = 8,
    Skills         = 9,
    SkillEdit      = 10,
    McpServers     = 11,
    McpEdit        = 12,
};

enum class ChatBackend {
    DirectApi = 0,
    LocalClaudeCode = 1,
};

enum class ChatRole {
    User,
    Assistant,
    Tool,
    Error,
};

struct ProviderProfile {
    std::string id;
    std::string name;
    std::string protocol;
    std::string base_url;
    std::string model;
    std::string auth_type{"x-api-key"};
    std::string api_key;
    std::string status{"可用"};
    int max_tokens{4096};
    int context_window{128000};
    bool supports_tools{true};
    bool supports_reasoning{true};
    bool available{true};
};

struct SessionSummary {
    std::string id;
    std::string title;
    std::string preview;
    std::string time;
};

struct AppSettings {
    int request_timeout_seconds{120};
    int max_output_tokens{4096};
    int max_tool_rounds{6};
    std::string log_level{"info"};
};

struct BridgeConfig {
    bool enabled{false};
    std::string url;
    std::string token;
};

struct ClaudeCodeConfig {
    std::string executable;
    std::string workspace;
    std::string base_url;
    std::string auth_token;
    std::string model;
};

struct SkillConfig {
    std::string id;
    std::string name;
    std::string description;
    std::string prompt;
    std::string extra_frontmatter;
    bool enabled{true};
};

struct McpServerConfig {
    std::string id;
    std::string name;
    std::string transport{"http"};
    std::string endpoint;
    std::string args;
    std::string token;
    bool enabled{true};
};

struct ChatLine {
    ChatRole role{ChatRole::Assistant};
    std::string text;
    std::string thinking;
    std::string tool_name;
    bool tool_done{true};
    bool tool_denied{false};
};

class BaseModel {
public:
    BaseModel();

    const char* app_title() const;

    bool dark_mode() const;
    void set_dark_mode(bool enabled);
    void toggle_dark_mode();

    AppPage current_page() const;
    void set_current_page(AppPage page);
    AppPage previous_page() const;

    std::vector<ProviderProfile>& providers();
    const std::vector<ProviderProfile>& providers() const;
    ProviderProfile* active_provider();
    const ProviderProfile* active_provider() const;
    ProviderProfile* selected_provider();
    const ProviderProfile* selected_provider() const;
    int active_provider_index() const;
    int selected_provider_index() const;
    void select_provider(int index);
    void move_provider_selection(int delta);
    bool set_active_provider(int index);
    void add_provider(const ProviderProfile& profile);
    void set_providers(std::vector<ProviderProfile> profiles, const std::string& active_id);
    void remove_provider(int index);

    std::vector<SessionSummary>& sessions();
    const std::vector<SessionSummary>& sessions() const;
    SessionSummary* selected_session();
    const SessionSummary* selected_session() const;
    int selected_session_index() const;
    void select_session(int index);
    void move_session_selection(int delta);
    void remove_session(int index);
    void new_session();

    std::vector<ChatLine>& chat_lines();
    const std::vector<ChatLine>& chat_lines() const;
    void clear_chat();
    std::string current_session_id() const;
    void set_current_session_id(const std::string& id);
    std::string chat_title() const;
    bool generating() const;
    void set_generating(bool generating);

    AppSettings& settings();
    const AppSettings& settings() const;

    BridgeConfig& bridge_config();
    const BridgeConfig& bridge_config() const;

    ChatBackend chat_backend() const;
    void set_chat_backend(ChatBackend backend);

    ClaudeCodeConfig& claude_code_config();
    const ClaudeCodeConfig& claude_code_config() const;

    std::vector<SkillConfig>& skills();
    const std::vector<SkillConfig>& skills() const;
    SkillConfig* selected_skill();
    const SkillConfig* selected_skill() const;
    int selected_skill_index() const;
    void select_skill(int index);
    void move_skill_selection(int delta);
    void add_skill(const SkillConfig& skill);
    void remove_skill(int index);

    std::vector<McpServerConfig>& mcp_servers();
    const std::vector<McpServerConfig>& mcp_servers() const;
    McpServerConfig* selected_mcp_server();
    const McpServerConfig* selected_mcp_server() const;
    int selected_mcp_index() const;
    void select_mcp(int index);
    void move_mcp_selection(int delta);
    void add_mcp_server(const McpServerConfig& server);
    void remove_mcp_server(int index);

    int test_step() const;
    void set_test_step(int step);
    bool test_success() const;
    void set_test_success(bool success);
    std::string test_error() const;
    void set_test_error(const std::string& error);

private:
    bool dark_mode_{true};
    AppPage current_page_{AppPage::Sessions};
    AppPage previous_page_{AppPage::Sessions};

    std::vector<ProviderProfile> providers_;
    int active_provider_{0};
    int selected_provider_{0};

    std::vector<SessionSummary> sessions_;
    int selected_session_{0};

    std::vector<ChatLine> chat_lines_;
    std::string current_session_id_;
    bool generating_{false};

    AppSettings settings_;
    BridgeConfig bridge_config_;
    ChatBackend chat_backend_{ChatBackend::DirectApi};
    ClaudeCodeConfig claude_code_config_;

    std::vector<SkillConfig> skills_;
    int selected_skill_{0};
    std::vector<McpServerConfig> mcp_servers_;
    int selected_mcp_{0};

    int test_step_{0};
    bool test_success_{false};
    std::string test_error_;
};

} // namespace model