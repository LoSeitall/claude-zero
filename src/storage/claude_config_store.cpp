/*
 * Claude Zero
 *
 * SPDX-License-Identifier: MIT
 */

#include "claude_config_store.h"

#include "logger.h"
#include "provider_store.h"

#include <json-c/json.h>

#include <cerrno>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <sys/stat.h>

namespace storage {
namespace {

std::string env_or_empty(const char* name) {
    const char* value = std::getenv(name);
    return value ? std::string(value) : std::string();
}

bool write_private_file(const std::filesystem::path& path,
                        const std::string& content,
                        mode_t mode,
                        std::string& error) {
    std::error_code ec;
    if (!path.parent_path().empty()) {
        std::filesystem::create_directories(path.parent_path(), ec);
        if (ec) {
            error = "无法创建配置目录：" + path.parent_path().string();
            return false;
        }
    }
    const auto tmp = path.string() + ".tmp";
    {
        std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
        if (!out) {
            error = "无法写入配置文件：" + path.string();
            return false;
        }
        out << content;
        if (!out) {
            error = "写入配置文件失败：" + path.string();
            return false;
        }
    }
    ::chmod(tmp.c_str(), mode);
    if (::rename(tmp.c_str(), path.c_str()) != 0) {
        std::filesystem::remove(tmp, ec);
        error = "替换配置文件失败：" + path.string();
        return false;
    }
    return true;
}

json_object* parse_or_backup(const std::filesystem::path& path, const char* label) {
    std::ifstream input(path, std::ios::binary);
    if (!input) {
        return json_object_new_object();
    }
    std::ostringstream buffer;
    buffer << input.rdbuf();
    const std::string text = buffer.str();
    if (text.empty()) {
        return json_object_new_object();
    }

    json_tokener* tokener = json_tokener_new();
    json_object* root =
        json_tokener_parse_ex(tokener, text.c_str(), static_cast<int>(text.size()));
    const auto parse_error = json_tokener_get_error(tokener);
    json_tokener_free(tokener);
    if (!root || parse_error != json_tokener_success || !json_object_is_type(root, json_type_object)) {
        if (root) {
            json_object_put(root);
        }
        std::error_code ec;
        const auto backup = path.string() + ".bak";
        std::filesystem::remove(backup, ec);
        std::filesystem::rename(path, backup, ec);
        LOG_WARN("invalid {} backed up to {}: {}", label, backup, ec ? ec.message() : "ok");
        return json_object_new_object();
    }
    return root;
}

json_object* ensure_object(json_object* parent, const char* key) {
    json_object* child = nullptr;
    if (json_object_object_get_ex(parent, key, &child) &&
        json_object_is_type(child, json_type_object)) {
        return child;
    }
    child = json_object_new_object();
    json_object_object_add(parent, key, child);
    return child;
}

void set_or_remove_string(json_object* parent, const char* key, const std::string& value) {
    if (value.empty()) {
        json_object_object_del(parent, key);
        return;
    }
    json_object_object_add(parent, key, json_object_new_string(value.c_str()));
}

std::string resolved_workspace(const model::ClaudeCodeConfig& config) {
    const std::string workspace =
        config.workspace.empty() ? default_claude_workspace() : config.workspace;
    std::error_code ec;
    auto absolute = std::filesystem::absolute(workspace, ec);
    if (ec) {
        return workspace;
    }
    return absolute.lexically_normal().string();
}

} // namespace

std::string claude_home_directory() {
    const auto override_home = env_or_empty("CLAUDE_ZERO_CLAUDE_HOME");
    if (!override_home.empty()) {
        return override_home;
    }
    const auto home = env_or_empty("HOME");
    return home.empty() ? std::string(".") : home;
}

std::string claude_settings_path() {
    return (std::filesystem::path(claude_home_directory()) / ".claude" / "settings.json").string();
}

std::string claude_main_config_path() {
    return (std::filesystem::path(claude_home_directory()) / ".claude.json").string();
}

std::string default_claude_workspace() {
    return (std::filesystem::path(config_directory()) / "workspace").string();
}

bool write_claude_config(const model::ClaudeCodeConfig& config, std::string& error) {
    error.clear();
    const auto workspace = resolved_workspace(config);
    std::error_code ec;
    std::filesystem::create_directories(workspace, ec);
    if (ec) {
        error = "无法创建工作区目录：" + workspace;
        return false;
    }

    const auto home = std::filesystem::path(claude_home_directory());
    std::filesystem::create_directories(home / ".claude", ec);
    if (ec) {
        error = "无法创建 Claude 配置目录";
        return false;
    }
    ::chmod((home / ".claude").c_str(), 0700);

    // settings.json: environment overrides for gateway address and token.
    {
        const auto path = std::filesystem::path(claude_settings_path());
        json_object* root = parse_or_backup(path, "Claude settings.json");
        json_object* env = ensure_object(root, "env");
        set_or_remove_string(env, "ANTHROPIC_BASE_URL", config.base_url);
        set_or_remove_string(env, "ANTHROPIC_AUTH_TOKEN", config.auth_token);
        set_or_remove_string(env, "ANTHROPIC_MODEL", config.model);
        json_object_object_add(env,
                               "CLAUDE_CODE_DISABLE_NONESSENTIAL_TRAFFIC",
                               json_object_new_string("1"));
        json_object_object_add(env, "DISABLE_AUTOUPDATER", json_object_new_string("1"));

        const char* text = json_object_to_json_string_ext(root, JSON_C_TO_STRING_PRETTY);
        const bool ok = write_private_file(path, std::string(text ? text : "{}") + "\n", 0600, error);
        json_object_put(root);
        if (!ok) {
            return false;
        }
    }

    // .claude.json: skip onboarding/login prompts and trust the workspace.
    {
        const auto path = std::filesystem::path(claude_main_config_path());
        json_object* root = parse_or_backup(path, "Claude .claude.json");
        json_object_object_add(root, "hasCompletedOnboarding", json_object_new_boolean(1));
        json_object* projects = ensure_object(root, "projects");
        json_object* project = ensure_object(projects, workspace.c_str());
        json_object_object_add(project, "hasTrustDialogAccepted", json_object_new_boolean(1));
        json_object_object_add(project,
                               "hasCompletedProjectOnboarding",
                               json_object_new_boolean(1));

        const char* text = json_object_to_json_string_ext(root, JSON_C_TO_STRING_PRETTY);
        const bool ok = write_private_file(path, std::string(text ? text : "{}") + "\n", 0600, error);
        json_object_put(root);
        if (!ok) {
            return false;
        }
    }

    LOG_INFO("wrote Claude Code config: workspace={} base_url={} token={}",
             workspace,
             config.base_url.empty() ? "default" : "custom",
             config.auth_token.empty() ? "empty" : "set");
    return true;
}

bool load_claude_session_id(const std::string& device_session_id, std::string& claude_session_id) {
    claude_session_id.clear();
    if (device_session_id.empty()) {
        return false;
    }
    const auto path =
        std::filesystem::path(config_directory()) / "claude_sessions.json";
    std::ifstream input(path, std::ios::binary);
    if (!input) {
        return false;
    }
    std::ostringstream buffer;
    buffer << input.rdbuf();
    const std::string text = buffer.str();
    if (text.empty()) {
        return false;
    }
    json_tokener* tokener = json_tokener_new();
    json_object* root =
        json_tokener_parse_ex(tokener, text.c_str(), static_cast<int>(text.size()));
    json_tokener_free(tokener);
    if (!root || !json_object_is_type(root, json_type_object)) {
        if (root) {
            json_object_put(root);
        }
        return false;
    }
    json_object* field = nullptr;
    bool found = false;
    if (json_object_object_get_ex(root, device_session_id.c_str(), &field)) {
        const char* value = json_object_get_string(field);
        if (value && value[0] != '\0') {
            claude_session_id = value;
            found = true;
        }
    }
    json_object_put(root);
    return found;
}

bool save_claude_session_id(const std::string& device_session_id,
                            const std::string& claude_session_id,
                            std::string& error) {
    error.clear();
    if (device_session_id.empty() || claude_session_id.empty()) {
        return true;
    }
    const auto path =
        std::filesystem::path(config_directory()) / "claude_sessions.json";
    json_object* root = nullptr;
    {
        std::ifstream input(path, std::ios::binary);
        if (input) {
            std::ostringstream buffer;
            buffer << input.rdbuf();
            const std::string text = buffer.str();
            if (!text.empty()) {
                json_tokener* tokener = json_tokener_new();
                root = json_tokener_parse_ex(tokener, text.c_str(), static_cast<int>(text.size()));
                json_tokener_free(tokener);
                if (root && !json_object_is_type(root, json_type_object)) {
                    json_object_put(root);
                    root = nullptr;
                }
            }
        }
    }
    if (!root) {
        root = json_object_new_object();
    }
    json_object_object_add(root,
                           device_session_id.c_str(),
                           json_object_new_string(claude_session_id.c_str()));
    const char* text = json_object_to_json_string_ext(root, JSON_C_TO_STRING_PRETTY);
    const bool ok = write_private_file(path, std::string(text ? text : "{}") + "\n", 0600, error);
    json_object_put(root);
    return ok;
}

} // namespace storage
