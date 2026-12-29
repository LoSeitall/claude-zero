/*
 * Claude Zero
 *
 * SPDX-License-Identifier: MIT
 */

#include "base_model.h"

#include <algorithm>
#include <chrono>
#include <utility>

namespace model {
namespace {

ProviderProfile make_provider(std::string id,
                              std::string name,
                              std::string protocol,
                              std::string base_url,
                              std::string model,
                              bool available,
                              std::string status) {
    ProviderProfile profile;
    profile.id = std::move(id);
    profile.name = std::move(name);
    profile.protocol = std::move(protocol);
    profile.base_url = std::move(base_url);
    profile.model = std::move(model);
    profile.available = available;
    profile.status = std::move(status);
    return profile;
}

} // namespace

BaseModel::BaseModel() {
    providers_ = {
        make_provider("deepseek",
                      "DeepSeek",
                      "anthropic_messages",
                      "https://api.deepseek.com/anthropic",
                      "deepseek-chat",
                      true,
                      "可用"),
        make_provider("kimi",
                      "Kimi",
                      "anthropic_messages",
                      "https://api.moonshot.cn/anthropic",
                      "kimi-k2",
                      true,
                      "可用"),
        make_provider("gateway",
                      "公司网关",
                      "openai_chat",
                      "http://10.20.8.14:8000",
                      "qwen-max",
                      true,
                      "待测试"),
        make_provider("ollama",
                      "Ollama 本地",
                      "openai_chat",
                      "http://127.0.0.1:11434",
                      "qwen2.5-coder",
                      false,
                      "未启用"),
    };

    clear_chat();
}

const char* BaseModel::app_title() const {
    return "Claude Zero";
}

bool BaseModel::dark_mode() const {
    return dark_mode_;
}

void BaseModel::set_dark_mode(bool enabled) {
    dark_mode_ = enabled;
}

void BaseModel::toggle_dark_mode() {
    dark_mode_ = !dark_mode_;
}

AppPage BaseModel::current_page() const {
    return current_page_;
}

void BaseModel::set_current_page(AppPage page) {
    if (page != current_page_) {
        previous_page_ = current_page_;
        current_page_ = page;
    }
}

AppPage BaseModel::previous_page() const {
    return previous_page_;
}

std::vector<ProviderProfile>& BaseModel::providers() {
    return providers_;
}

const std::vector<ProviderProfile>& BaseModel::providers() const {
    return providers_;
}

ProviderProfile* BaseModel::active_provider() {
    return active_provider_ >= 0 && active_provider_ < static_cast<int>(providers_.size())
               ? &providers_[static_cast<std::size_t>(active_provider_)]
               : nullptr;
}

const ProviderProfile* BaseModel::active_provider() const {
    return active_provider_ >= 0 && active_provider_ < static_cast<int>(providers_.size())
               ? &providers_[static_cast<std::size_t>(active_provider_)]
               : nullptr;
}

ProviderProfile* BaseModel::selected_provider() {
    return selected_provider_ >= 0 && selected_provider_ < static_cast<int>(providers_.size())
               ? &providers_[static_cast<std::size_t>(selected_provider_)]
               : nullptr;
}

const ProviderProfile* BaseModel::selected_provider() const {
    return selected_provider_ >= 0 && selected_provider_ < static_cast<int>(providers_.size())
               ? &providers_[static_cast<std::size_t>(selected_provider_)]
               : nullptr;
}

int BaseModel::active_provider_index() const {
    return active_provider_;
}

int BaseModel::selected_provider_index() const {
    return selected_provider_;
}

void BaseModel::select_provider(int index) {
    if (providers_.empty()) {
        selected_provider_ = 0;
        return;
    }
    selected_provider_ = std::clamp(index, 0, static_cast<int>(providers_.size()) - 1);
}

void BaseModel::move_provider_selection(int delta) {
    if (providers_.empty()) {
        return;
    }
    const int count = static_cast<int>(providers_.size());
    selected_provider_ = (selected_provider_ + delta + count) % count;
}

bool BaseModel::set_active_provider(int index) {
    if (index < 0 || index >= static_cast<int>(providers_.size())) {
        return false;
    }
    active_provider_ = index;
    return true;
}

void BaseModel::add_provider(const ProviderProfile& profile) {
    providers_.push_back(profile);
    selected_provider_ = static_cast<int>(providers_.size()) - 1;
}

void BaseModel::set_providers(std::vector<ProviderProfile> profiles, const std::string& active_id) {
    providers_ = std::move(profiles);
    selected_provider_ = 0;
    active_provider_ = 0;
    for (std::size_t i = 0; i < providers_.size(); ++i) {
        if (providers_[i].id == active_id) {
            active_provider_ = static_cast<int>(i);
            selected_provider_ = static_cast<int>(i);
            break;
        }
    }
}

void BaseModel::remove_provider(int index) {
    if (index < 0 || index >= static_cast<int>(providers_.size())) {
        return;
    }
    const bool removed_before_active = index < active_provider_;
    const bool removed_active = index == active_provider_;
    providers_.erase(providers_.begin() + index);
    if (providers_.empty()) {
        selected_provider_ = 0;
        active_provider_ = 0;
        return;
    }
    const int count = static_cast<int>(providers_.size());
    selected_provider_ = std::clamp(index, 0, count - 1);
    if (removed_active) {
        active_provider_ = std::min(index, count - 1);
    }
    else if (removed_before_active) {
        active_provider_ = std::max(0, active_provider_ - 1);
    }
    else {
        active_provider_ = std::clamp(active_provider_, 0, count - 1);
    }
}

std::vector<SessionSummary>& BaseModel::sessions() {
    return sessions_;
}

const std::vector<SessionSummary>& BaseModel::sessions() const {
    return sessions_;
}

SessionSummary* BaseModel::selected_session() {
    return selected_session_ >= 0 && selected_session_ < static_cast<int>(sessions_.size())
               ? &sessions_[static_cast<std::size_t>(selected_session_)]
               : nullptr;
}

const SessionSummary* BaseModel::selected_session() const {
    return selected_session_ >= 0 && selected_session_ < static_cast<int>(sessions_.size())
               ? &sessions_[static_cast<std::size_t>(selected_session_)]
               : nullptr;
}

int BaseModel::selected_session_index() const {
    return selected_session_;
}

void BaseModel::select_session(int index) {
    if (sessions_.empty()) {
        selected_session_ = 0;
        return;
    }
    selected_session_ = std::clamp(index, 0, static_cast<int>(sessions_.size()) - 1);
}

void BaseModel::move_session_selection(int delta) {
    if (sessions_.empty()) {
        return;
    }
    const int count = static_cast<int>(sessions_.size());
    selected_session_ = (selected_session_ + delta + count) % count;
}

void BaseModel::remove_session(int index) {
    if (index < 0 || index >= static_cast<int>(sessions_.size())) {
        return;
    }
    const bool removing_current =
        index == selected_session_ &&
        sessions_[static_cast<std::size_t>(index)].id == current_session_id_;
    sessions_.erase(sessions_.begin() + index);
    if (removing_current) {
        current_session_id_.clear();
        clear_chat();
    }
    if (sessions_.empty()) {
        selected_session_ = 0;
    }
    else {
        selected_session_ = std::clamp(index, 0, static_cast<int>(sessions_.size()) - 1);
    }
}

void BaseModel::new_session() {
    const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                        std::chrono::system_clock::now().time_since_epoch())
                        .count();
    SessionSummary session;
    session.id = "s" + std::to_string(ms);
    session.title = "新的会话";
    session.preview = "开始输入…";
    session.time = "刚刚";
    sessions_.insert(sessions_.begin(), std::move(session));
    selected_session_ = 0;
    current_session_id_ = sessions_.front().id;
    clear_chat();
}

std::vector<ChatLine>& BaseModel::chat_lines() {
    return chat_lines_;
}

const std::vector<ChatLine>& BaseModel::chat_lines() const {
    return chat_lines_;
}

void BaseModel::clear_chat() {
    chat_lines_.clear();
    generating_ = false;
}

std::string BaseModel::current_session_id() const {
    return current_session_id_;
}

void BaseModel::set_current_session_id(const std::string& id) {
    current_session_id_ = id;
}

AppSettings& BaseModel::settings() {
    return settings_;
}

const AppSettings& BaseModel::settings() const {
    return settings_;
}

BridgeConfig& BaseModel::bridge_config() {
    return bridge_config_;
}

const BridgeConfig& BaseModel::bridge_config() const {
    return bridge_config_;
}

ChatBackend BaseModel::chat_backend() const {
    return chat_backend_;
}

void BaseModel::set_chat_backend(ChatBackend backend) {
    chat_backend_ = backend;
}

ClaudeCodeConfig& BaseModel::claude_code_config() {
    return claude_code_config_;
}

const ClaudeCodeConfig& BaseModel::claude_code_config() const {
    return claude_code_config_;
}

std::vector<SkillConfig>& BaseModel::skills() {
    return skills_;
}

const std::vector<SkillConfig>& BaseModel::skills() const {
    return skills_;
}

SkillConfig* BaseModel::selected_skill() {
    return selected_skill_ >= 0 && selected_skill_ < static_cast<int>(skills_.size())
               ? &skills_[static_cast<std::size_t>(selected_skill_)]
               : nullptr;
}

const SkillConfig* BaseModel::selected_skill() const {
    return selected_skill_ >= 0 && selected_skill_ < static_cast<int>(skills_.size())
               ? &skills_[static_cast<std::size_t>(selected_skill_)]
               : nullptr;
}

int BaseModel::selected_skill_index() const {
    return selected_skill_;
}

void BaseModel::select_skill(int index) {
    if (skills_.empty()) {
        selected_skill_ = 0;
        return;
    }
    selected_skill_ = std::clamp(index, 0, static_cast<int>(skills_.size()) - 1);
}

void BaseModel::move_skill_selection(int delta) {
    if (skills_.empty()) {
        return;
    }
    const int count = static_cast<int>(skills_.size());
    selected_skill_ = (selected_skill_ + delta + count) % count;
}

void BaseModel::add_skill(const SkillConfig& skill) {
    skills_.push_back(skill);
    selected_skill_ = static_cast<int>(skills_.size()) - 1;
}

void BaseModel::remove_skill(int index) {
    if (index < 0 || index >= static_cast<int>(skills_.size())) {
        return;
    }
    skills_.erase(skills_.begin() + index);
    if (skills_.empty()) {
        selected_skill_ = 0;
    }
    else {
        selected_skill_ = std::clamp(index, 0, static_cast<int>(skills_.size()) - 1);
    }
}

std::vector<McpServerConfig>& BaseModel::mcp_servers() {
    return mcp_servers_;
}

const std::vector<McpServerConfig>& BaseModel::mcp_servers() const {
    return mcp_servers_;
}

McpServerConfig* BaseModel::selected_mcp_server() {
    return selected_mcp_ >= 0 && selected_mcp_ < static_cast<int>(mcp_servers_.size())
               ? &mcp_servers_[static_cast<std::size_t>(selected_mcp_)]
               : nullptr;
}

const McpServerConfig* BaseModel::selected_mcp_server() const {
    return selected_mcp_ >= 0 && selected_mcp_ < static_cast<int>(mcp_servers_.size())
               ? &mcp_servers_[static_cast<std::size_t>(selected_mcp_)]
               : nullptr;
}

int BaseModel::selected_mcp_index() const {
    return selected_mcp_;
}

void BaseModel::select_mcp(int index) {
    if (mcp_servers_.empty()) {
        selected_mcp_ = 0;
        return;
    }
    selected_mcp_ = std::clamp(index, 0, static_cast<int>(mcp_servers_.size()) - 1);
}

void BaseModel::move_mcp_selection(int delta) {
    if (mcp_servers_.empty()) {
        return;
    }
    const int count = static_cast<int>(mcp_servers_.size());
    selected_mcp_ = (selected_mcp_ + delta + count) % count;
}

void BaseModel::add_mcp_server(const McpServerConfig& server) {
    mcp_servers_.push_back(server);
    selected_mcp_ = static_cast<int>(mcp_servers_.size()) - 1;
}

void BaseModel::remove_mcp_server(int index) {
    if (index < 0 || index >= static_cast<int>(mcp_servers_.size())) {
        return;
    }
    mcp_servers_.erase(mcp_servers_.begin() + index);
    if (mcp_servers_.empty()) {
        selected_mcp_ = 0;
    }
    else {
        selected_mcp_ = std::clamp(index, 0, static_cast<int>(mcp_servers_.size()) - 1);
    }
}

std::string BaseModel::chat_title() const {
    const auto* session = selected_session();
    return session ? session->title : "新的会话";
}

bool BaseModel::generating() const {
    return generating_;
}

void BaseModel::set_generating(bool generating) {
    generating_ = generating;
}

int BaseModel::test_step() const {
    return test_step_;
}

void BaseModel::set_test_step(int step) {
    test_step_ = step;
}

bool BaseModel::test_success() const {
    return test_success_;
}

void BaseModel::set_test_success(bool success) {
    test_success_ = success;
}

std::string BaseModel::test_error() const {
    return test_error_;
}

void BaseModel::set_test_error(const std::string& error) {
    test_error_ = error;
}

} // namespace model