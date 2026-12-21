/*
 * Claude Zero
 *
 * SPDX-License-Identifier: MIT
 */

#include "provider_store.h"

#include "claude_config_store.h"
#include "logger.h"

#include <json-c/json.h>

#include <algorithm>
#include <cerrno>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <sys/stat.h>
#include <vector>

namespace storage {
namespace {

std::string env_or_empty(const char* name) {
    const char* value = std::getenv(name);
    return value ? std::string(value) : std::string();
}

std::string json_string(json_object* obj, const char* key, const std::string& fallback = "") {
    json_object* field = nullptr;
    if (!obj || !json_object_object_get_ex(obj, key, &field)) {
        return fallback;
    }
    const char* value = json_object_get_string(field);
    return value ? std::string(value) : fallback;
}

int json_int(json_object* obj, const char* key, int fallback) {
    json_object* field = nullptr;
    if (!obj || !json_object_object_get_ex(obj, key, &field)) {
        return fallback;
    }
    return json_object_get_int(field);
}

bool json_bool(json_object* obj, const char* key, bool fallback) {
    json_object* field = nullptr;
    if (!obj || !json_object_object_get_ex(obj, key, &field)) {
        return fallback;
    }
    return json_object_get_boolean(field) != 0;
}

bool write_file(const std::filesystem::path& path, const std::string& content, mode_t mode) {
    std::error_code ec;
    std::filesystem::create_directories(path.parent_path(), ec);
    if (ec) {
        LOG_WARN("failed to create config directory {}: {}", path.parent_path().string(), ec.message());
        return false;
    }

    const auto tmp = path.string() + ".tmp";
    {
        std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
        if (!out) {
            return false;
        }
        out << content;
        if (!out) {
            return false;
        }
    }
    if (::chmod(tmp.c_str(), mode) != 0) {
        LOG_WARN("chmod {} failed: errno={}", tmp, errno);
    }
    if (::rename(tmp.c_str(), path.c_str()) != 0) {
        std::filesystem::remove(tmp, ec);
        return false;
    }
    return true;
}

std::string read_file(const std::filesystem::path& path, bool& ok) {
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        ok = false;
        return {};
    }
    std::ostringstream buffer;
    buffer << in.rdbuf();
    ok = true;
    return buffer.str();
}

} // namespace

std::string config_directory() {
    if (const auto override_dir = env_or_empty("CLAUDE_ZERO_CONFIG_DIR"); !override_dir.empty()) {
        return override_dir;
    }
    if (const auto xdg = env_or_empty("XDG_CONFIG_HOME"); !xdg.empty()) {
        return (std::filesystem::path(xdg) / "claude-zero").string();
    }
    const auto home = env_or_empty("HOME");
    if (!home.empty()) {
        return (std::filesystem::path(home) / ".config" / "claude-zero").string();
    }
    return ".config/claude-zero";
}

bool load_providers(model::BaseModel& model, std::string& error) {
    const auto dir = std::filesystem::path(config_directory());
    const auto config_path = dir / "config.json";
    bool ok = false;
    const auto text = read_file(config_path, ok);
    if (!ok) {
        error = "config not found";
        return false;
    }

    json_tokener* tokener = json_tokener_new();
    json_object* root = json_tokener_parse_ex(tokener, text.c_str(), static_cast<int>(text.size()));
    const auto parse_error = json_tokener_get_error(tokener);
    json_tokener_free(tokener);
    if (!root || parse_error != json_tokener_success || !json_object_is_type(root, json_type_object)) {
        if (root) {
            json_object_put(root);
            root = nullptr;
        }
        std::error_code ec;
        const auto backup = dir / "config.json.bak";
        std::filesystem::remove(backup, ec);
        std::filesystem::rename(config_path, backup, ec);
        if (ec) {
            LOG_WARN("failed to back up corrupt config {}: {}", config_path.string(), ec.message());
            error = "invalid config.json";
        }
        else {
            LOG_WARN("corrupt config.json backed up to {}", backup.string());
            error = "invalid config.json (已备份为 config.json.bak)";
        }
        return false;
    }

    std::vector<model::ProviderProfile> profiles;
    json_object* profiles_obj = nullptr;
    if (json_object_object_get_ex(root, "profiles", &profiles_obj) &&
        json_object_is_type(profiles_obj, json_type_array)) {
        const auto count = json_object_array_length(profiles_obj);
        for (std::size_t i = 0; i < count; ++i) {
            json_object* item = json_object_array_get_idx(profiles_obj, i);
            if (!json_object_is_type(item, json_type_object)) {
                continue;
            }
            model::ProviderProfile profile;
            profile.id = json_string(item, "id", "provider-" + std::to_string(i + 1));
            profile.name = json_string(item, "name");
            profile.protocol = json_string(item, "protocol", "anthropic_messages");
            profile.base_url = json_string(item, "base_url");
            profile.model = json_string(item, "model");
            profile.auth_type = json_string(
                item,
                "auth_type",
                profile.protocol == "openai_chat" ? "bearer" : "x-api-key");
            profile.status = json_string(item, "status", "待测试");
            profile.max_tokens = json_int(item, "max_tokens", 4096);
            profile.context_window = json_int(item, "context_window", 128000);
            profile.supports_tools = json_bool(item, "supports_tools", true);
            profile.supports_reasoning = json_bool(item, "supports_reasoning", true);
            profile.available = json_bool(item, "available", false);
            profiles.push_back(std::move(profile));
        }
    }

    const auto active_id = json_string(root, "active_profile");
    json_object* agent_obj = nullptr;
    if (json_object_object_get_ex(root, "agent", &agent_obj) &&
        json_object_is_type(agent_obj, json_type_object)) {
        auto& settings = model.settings();
        settings.request_timeout_seconds =
            std::clamp(json_int(agent_obj, "timeout_seconds", settings.request_timeout_seconds),
                       5,
                       600);
        settings.max_output_tokens =
            std::clamp(json_int(agent_obj, "max_output_tokens", settings.max_output_tokens),
                       256,
                       32768);
        settings.max_tool_rounds =
            std::clamp(json_int(agent_obj, "max_tool_rounds", settings.max_tool_rounds),
                       1,
                       20);
        const auto log_level = json_string(agent_obj, "log_level", settings.log_level);
        if (!log_level.empty()) {
            settings.log_level = log_level;
        }
    }

    json_object* bridge_obj = nullptr;
    if (json_object_object_get_ex(root, "bridge", &bridge_obj) &&
        json_object_is_type(bridge_obj, json_type_object)) {
        auto& bridge = model.bridge_config();
        bridge.enabled = json_bool(bridge_obj, "enabled", false);
        bridge.url = json_string(bridge_obj, "url", "");
    }

    const auto backend = json_string(root, "chat_backend", "direct");
    model.set_chat_backend(backend == "claude_code" ? model::ChatBackend::LocalClaudeCode
                                                    : model::ChatBackend::DirectApi);
    json_object* claude_obj = nullptr;
    if (json_object_object_get_ex(root, "claude_code", &claude_obj) &&
        json_object_is_type(claude_obj, json_type_object)) {
        auto& claude = model.claude_code_config();
        claude.executable = json_string(claude_obj, "executable", "");
        claude.workspace = json_string(claude_obj, "workspace", "");
        claude.base_url = json_string(claude_obj, "base_url", "");
        claude.model = json_string(claude_obj, "model", "");
    }
    if (model.claude_code_config().workspace.empty()) {
        model.claude_code_config().workspace = default_claude_workspace();
    }
    json_object_put(root);

    if (!profiles.empty()) {
        model.set_providers(std::move(profiles), active_id);
    }

    // Secrets are optional; missing secrets.json just means keys are not configured yet.
    bool secrets_ok = false;
    const auto secrets_text = read_file(dir / "secrets.json", secrets_ok);
    if (secrets_ok && !secrets_text.empty()) {
        json_tokener* secrets_tokener = json_tokener_new();
        json_object* secrets = json_tokener_parse_ex(
            secrets_tokener, secrets_text.c_str(), static_cast<int>(secrets_text.size()));
        json_tokener_free(secrets_tokener);
        if (secrets && json_object_is_type(secrets, json_type_object)) {
            for (auto& profile : model.providers()) {
                json_object* key_obj = nullptr;
                if (json_object_object_get_ex(secrets, profile.id.c_str(), &key_obj)) {
                    const char* key = json_object_get_string(key_obj);
                    if (key) {
                        profile.api_key = key;
                    }
                }
            }
            json_object* bridge_token = nullptr;
            if (json_object_object_get_ex(secrets, "bridge_token", &bridge_token)) {
                const char* token = json_object_get_string(bridge_token);
                if (token) {
                    model.bridge_config().token = token;
                }
            }
            json_object* claude_token = nullptr;
            if (json_object_object_get_ex(secrets, "claude_code_token", &claude_token)) {
                const char* token = json_object_get_string(claude_token);
                if (token) {
                    model.claude_code_config().auth_token = token;
                }
            }
        }
        if (secrets) {
            json_object_put(secrets);
        }
    }

    return true;
}

bool save_providers(const model::BaseModel& model, std::string& error) {
    const auto dir = std::filesystem::path(config_directory());

    json_object* root = json_object_new_object();
    const auto* active = model.active_provider();
    json_object_object_add(root,
                           "active_profile",
                           json_object_new_string(active ? active->id.c_str() : ""));

    json_object* profiles = json_object_new_array();
    json_object* secrets = json_object_new_object();
    for (const auto& profile : model.providers()) {
        json_object* item = json_object_new_object();
        json_object_object_add(item, "id", json_object_new_string(profile.id.c_str()));
        json_object_object_add(item, "name", json_object_new_string(profile.name.c_str()));
        json_object_object_add(item, "protocol", json_object_new_string(profile.protocol.c_str()));
        json_object_object_add(item, "base_url", json_object_new_string(profile.base_url.c_str()));
        json_object_object_add(item, "model", json_object_new_string(profile.model.c_str()));
        json_object_object_add(item, "auth_type", json_object_new_string(profile.auth_type.c_str()));
        json_object_object_add(item, "status", json_object_new_string(profile.status.c_str()));
        json_object_object_add(item, "max_tokens", json_object_new_int(profile.max_tokens));
        json_object_object_add(item, "context_window", json_object_new_int(profile.context_window));
        json_object_object_add(item, "supports_tools", json_object_new_boolean(profile.supports_tools));
        json_object_object_add(item,
                               "supports_reasoning",
                               json_object_new_boolean(profile.supports_reasoning));
        json_object_object_add(item, "available", json_object_new_boolean(profile.available));
        json_object_array_add(profiles, item);

        if (!profile.api_key.empty()) {
            json_object_object_add(secrets,
                                   profile.id.c_str(),
                                   json_object_new_string(profile.api_key.c_str()));
        }
    }
    json_object_object_add(root, "profiles", profiles);
    if (!model.bridge_config().token.empty()) {
        json_object_object_add(secrets,
                               "bridge_token",
                               json_object_new_string(model.bridge_config().token.c_str()));
    }
    if (!model.claude_code_config().auth_token.empty()) {
        json_object_object_add(secrets,
                               "claude_code_token",
                               json_object_new_string(model.claude_code_config().auth_token.c_str()));
    }

    json_object* agent = json_object_new_object();
    json_object_object_add(agent,
                           "timeout_seconds",
                           json_object_new_int(model.settings().request_timeout_seconds));
    json_object_object_add(agent,
                           "max_output_tokens",
                           json_object_new_int(model.settings().max_output_tokens));
    json_object_object_add(agent,
                           "log_level",
                           json_object_new_string(model.settings().log_level.c_str()));
    json_object_object_add(agent, "max_tool_rounds", json_object_new_int(model.settings().max_tool_rounds));
    json_object_object_add(agent, "approval_mode", json_object_new_string("always_ask"));
    json_object_object_add(root, "agent", agent);

    json_object* bridge = json_object_new_object();
    json_object_object_add(bridge,
                           "enabled",
                           json_object_new_boolean(model.bridge_config().enabled));
    json_object_object_add(bridge,
                           "url",
                           json_object_new_string(model.bridge_config().url.c_str()));
    json_object_object_add(root, "bridge", bridge);

    json_object_object_add(
        root,
        "chat_backend",
        json_object_new_string(model.chat_backend() == model::ChatBackend::LocalClaudeCode
                                   ? "claude_code"
                                   : "direct"));
    json_object* claude = json_object_new_object();
    json_object_object_add(claude,
                           "executable",
                           json_object_new_string(model.claude_code_config().executable.c_str()));
    json_object_object_add(claude,
                           "workspace",
                           json_object_new_string(model.claude_code_config().workspace.c_str()));
    json_object_object_add(claude,
                           "base_url",
                           json_object_new_string(model.claude_code_config().base_url.c_str()));
    json_object_object_add(claude,
                           "model",
                           json_object_new_string(model.claude_code_config().model.c_str()));
    json_object_object_add(root, "claude_code", claude);

    json_object* ui = json_object_new_object();
    json_object_object_add(ui, "language", json_object_new_string("zh-CN"));
    json_object_object_add(ui, "font_size", json_object_new_int(10));
    json_object_object_add(root, "ui", ui);

    const char* config_text = json_object_to_json_string_ext(root, JSON_C_TO_STRING_PRETTY);
    const bool config_ok = write_file(dir / "config.json", config_text ? config_text : "{}", 0644);
    json_object_put(root);

    const char* secrets_text = json_object_to_json_string_ext(secrets, JSON_C_TO_STRING_PRETTY);
    const bool secrets_ok =
        write_file(dir / "secrets.json", secrets_text ? secrets_text : "{}", 0600);
    json_object_put(secrets);

    if (!config_ok || !secrets_ok) {
        error = "failed to write provider config";
        return false;
    }
    return true;
}

} // namespace storage
