/*
 * Claude Zero
 *
 * SPDX-License-Identifier: MIT
 */

#include "mcp_store.h"

#include "logger.h"
#include "provider_store.h"

#include <json-c/json.h>

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <set>
#include <sstream>
#include <sys/stat.h>
#include <vector>

namespace storage {
namespace {

std::string trim(std::string value) {
    auto not_space = [](unsigned char ch) { return !std::isspace(ch); };
    value.erase(value.begin(), std::find_if(value.begin(), value.end(), not_space));
    value.erase(std::find_if(value.rbegin(), value.rend(), not_space).base(), value.end());
    return value;
}

std::string json_string(json_object* obj, const char* key, const std::string& fallback = "") {
    json_object* field = nullptr;
    if (!obj || !json_object_object_get_ex(obj, key, &field)) {
        return fallback;
    }
    const char* value = json_object_get_string(field);
    return value ? std::string(value) : fallback;
}

bool json_bool_value(json_object* obj, const char* key, bool fallback) {
    json_object* field = nullptr;
    if (!obj || !json_object_object_get_ex(obj, key, &field)) {
        return fallback;
    }
    return json_object_get_boolean(field) != 0;
}

std::string slugify(const std::string& text) {
    std::string slug;
    bool last_dash = false;
    for (unsigned char ch : text) {
        if (std::isalnum(ch) != 0) {
            slug.push_back(static_cast<char>(std::tolower(ch)));
            last_dash = false;
        }
        else if (ch == '-' || ch == '_' || std::isspace(ch) != 0) {
            if (!slug.empty() && !last_dash) {
                slug.push_back('-');
                last_dash = true;
            }
        }
    }
    while (!slug.empty() && slug.back() == '-') {
        slug.pop_back();
    }
    return slug;
}

std::string generate_id(const std::string& name) {
    std::string base = slugify(name);
    if (base.empty()) {
        base = "mcp";
    }
    const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                        std::chrono::system_clock::now().time_since_epoch())
                        .count();
    return base + "-" + std::to_string(ms);
}

std::vector<std::string> split_args(const std::string& text) {
    std::vector<std::string> result;
    std::string current;
    bool in_single = false;
    bool in_double = false;
    bool escaped = false;
    for (char ch : text) {
        if (escaped) {
            current.push_back(ch);
            escaped = false;
            continue;
        }
        if (ch == '\\' && !in_single) {
            escaped = true;
            continue;
        }
        if (ch == '\'' && !in_double) {
            in_single = !in_single;
            continue;
        }
        if (ch == '"' && !in_single) {
            in_double = !in_double;
            continue;
        }
        if (!in_single && !in_double && std::isspace(static_cast<unsigned char>(ch)) != 0) {
            if (!current.empty()) {
                result.push_back(current);
                current.clear();
            }
            continue;
        }
        current.push_back(ch);
    }
    if (!current.empty()) {
        result.push_back(current);
    }
    return result;
}

bool write_private_file(const std::filesystem::path& path,
                        const std::string& content,
                        std::string& error) {
    std::error_code ec;
    std::filesystem::create_directories(path.parent_path(), ec);
    if (ec) {
        error = "无法创建配置目录：" + path.parent_path().string();
        return false;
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
    ::chmod(tmp.c_str(), 0600);
    if (::rename(tmp.c_str(), path.c_str()) != 0) {
        std::filesystem::remove(tmp, ec);
        error = "替换配置文件失败：" + path.string();
        return false;
    }
    return true;
}

bool parse_servers(const std::string& text, std::vector<model::McpServerConfig>& servers) {
    if (text.empty()) {
        return true;
    }
    json_tokener* tokener = json_tokener_new();
    json_object* root =
        json_tokener_parse_ex(tokener, text.c_str(), static_cast<int>(text.size()));
    const auto parse_error = json_tokener_get_error(tokener);
    json_tokener_free(tokener);
    if (!root || parse_error != json_tokener_success ||
        !json_object_is_type(root, json_type_object)) {
        if (root) {
            json_object_put(root);
        }
        return false;
    }
    json_object* array = nullptr;
    if (json_object_object_get_ex(root, "servers", &array) &&
        json_object_is_type(array, json_type_array)) {
        const auto count = json_object_array_length(array);
        for (std::size_t i = 0; i < count; ++i) {
            json_object* item = json_object_array_get_idx(array, i);
            if (!json_object_is_type(item, json_type_object)) {
                continue;
            }
            model::McpServerConfig server;
            server.id = json_string(item, "id");
            server.name = json_string(item, "name");
            server.transport = json_string(item, "transport", "http");
            server.endpoint = json_string(item, "endpoint");
            server.args = json_string(item, "args");
            server.token = json_string(item, "token");
            server.enabled = json_bool_value(item, "enabled", true);
            if (server.transport != "stdio") {
                server.transport = "http";
            }
            if (server.name.empty()) {
                server.name = server.id;
            }
            servers.push_back(std::move(server));
        }
    }
    json_object_put(root);
    return true;
}

} // namespace

std::string mcp_config_path() {
    return (std::filesystem::path(config_directory()) / "mcp.json").string();
}

std::string claude_mcp_config_path() {
    return (std::filesystem::path(config_directory()) / "claude_mcp.json").string();
}

std::vector<model::McpServerConfig> load_mcp_servers() {
    std::vector<model::McpServerConfig> servers;
    std::ifstream input(mcp_config_path(), std::ios::binary);
    if (!input) {
        return servers;
    }
    std::ostringstream buffer;
    buffer << input.rdbuf();
    if (!parse_servers(buffer.str(), servers)) {
        LOG_WARN("invalid mcp.json; ignoring");
        servers.clear();
    }
    return servers;
}

bool save_mcp_servers(std::vector<model::McpServerConfig>& servers, std::string& error) {
    error.clear();
    std::set<std::string> used;
    for (auto& server : servers) {
        server.name = trim(server.name);
        server.endpoint = trim(server.endpoint);
        server.args = trim(server.args);
        server.token = trim(server.token);
        if (server.transport != "stdio") {
            server.transport = "http";
        }
        if (server.name.empty()) {
            error = "MCP 名称不能为空";
            return false;
        }
        if (server.endpoint.empty()) {
            error = "MCP 地址或命令不能为空";
            return false;
        }
        if (server.id.empty()) {
            server.id = generate_id(server.name);
        }
        std::string unique = server.id;
        int suffix = 2;
        while (used.count(unique) != 0) {
            unique = server.id + "-" + std::to_string(suffix++);
        }
        server.id = unique;
        used.insert(server.id);
    }

    json_object* root = json_object_new_object();
    json_object* array = json_object_new_array();
    for (const auto& server : servers) {
        json_object* item = json_object_new_object();
        json_object_object_add(item, "id", json_object_new_string(server.id.c_str()));
        json_object_object_add(item, "name", json_object_new_string(server.name.c_str()));
        json_object_object_add(item, "transport", json_object_new_string(server.transport.c_str()));
        json_object_object_add(item, "endpoint", json_object_new_string(server.endpoint.c_str()));
        json_object_object_add(item, "args", json_object_new_string(server.args.c_str()));
        json_object_object_add(item, "token", json_object_new_string(server.token.c_str()));
        json_object_object_add(item, "enabled", json_object_new_boolean(server.enabled ? 1 : 0));
        json_object_array_add(array, item);
    }
    json_object_object_add(root, "servers", array);
    const char* app_text = json_object_to_json_string_ext(root, JSON_C_TO_STRING_PRETTY);
    const bool app_ok =
        write_private_file(mcp_config_path(), std::string(app_text ? app_text : "{}") + "\n", error);
    json_object_put(root);
    if (!app_ok) {
        return false;
    }

    // Claude Code compatible config: {"mcpServers": {"<id>": {...}}}
    json_object* claude_root = json_object_new_object();
    json_object* claude_servers = json_object_new_object();
    for (const auto& server : servers) {
        if (!server.enabled) {
            continue;
        }
        json_object* item = json_object_new_object();
        if (server.transport == "stdio") {
            json_object_object_add(item, "type", json_object_new_string("stdio"));
            json_object_object_add(item, "command", json_object_new_string(server.endpoint.c_str()));
            json_object* args = json_object_new_array();
            for (const auto& arg : split_args(server.args)) {
                json_object_array_add(args, json_object_new_string(arg.c_str()));
            }
            json_object_object_add(item, "args", args);
        }
        else {
            json_object_object_add(item, "type", json_object_new_string("http"));
            json_object_object_add(item, "url", json_object_new_string(server.endpoint.c_str()));
            if (!server.token.empty()) {
                const std::string header_value =
                    server.token.rfind("Bearer ", 0) == 0 ? server.token : "Bearer " + server.token;
                json_object* headers = json_object_new_object();
                json_object_object_add(
                    headers, "Authorization", json_object_new_string(header_value.c_str()));
                json_object_object_add(item, "headers", headers);
            }
        }
        json_object_object_add(claude_servers, server.id.c_str(), item);
    }
    json_object_object_add(claude_root, "mcpServers", claude_servers);
    const char* claude_text =
        json_object_to_json_string_ext(claude_root, JSON_C_TO_STRING_PRETTY);
    const bool claude_ok = write_private_file(
        claude_mcp_config_path(), std::string(claude_text ? claude_text : "{}") + "\n", error);
    json_object_put(claude_root);
    if (!claude_ok) {
        return false;
    }

    LOG_INFO("saved {} MCP servers", servers.size());
    return true;
}

} // namespace storage
