/*
 * Claude Zero
 *
 * SPDX-License-Identifier: MIT
 */

#include "agent_tools.h"

#include "mcp_client.h"
#include "mcp_store.h"
#include "skill_store.h"

#include <json-c/json.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <ctime>
#include <filesystem>
#include <sstream>
#include <system_error>

namespace net {
namespace {

std::string json_string(json_object* obj, const char* key) {
    json_object* field = nullptr;
    if (!obj || !json_object_object_get_ex(obj, key, &field)) {
        return {};
    }
    const char* value = json_object_get_string(field);
    return value ? std::string(value) : std::string();
}

int json_int(json_object* obj, const char* key, int fallback) {
    json_object* field = nullptr;
    if (!obj || !json_object_object_get_ex(obj, key, &field)) {
        return fallback;
    }
    return json_object_get_int(field);
}

bool json_bool_value(json_object* obj, const char* key, bool fallback) {
    json_object* field = nullptr;
    if (!obj || !json_object_object_get_ex(obj, key, &field)) {
        return fallback;
    }
    return json_object_get_boolean(field) != 0;
}

json_object* parse_json(const std::string& text) {
    if (text.empty()) {
        return nullptr;
    }
    json_tokener* tokener = json_tokener_new();
    json_object* root =
        json_tokener_parse_ex(tokener, text.c_str(), static_cast<int>(text.size()));
    const auto error = json_tokener_get_error(tokener);
    json_tokener_free(tokener);
    if (!root || error != json_tokener_success) {
        if (root) {
            json_object_put(root);
        }
        return nullptr;
    }
    return root;
}

std::string truncate_utf8(const std::string& text, std::size_t max_bytes) {
    if (text.size() <= max_bytes) {
        return text;
    }
    std::size_t cut = max_bytes;
    while (cut > 0 && (static_cast<unsigned char>(text[cut]) & 0xC0U) == 0x80U) {
        --cut;
    }
    return text.substr(0, cut) + "…";
}

std::string single_line(std::string text) {
    for (char& ch : text) {
        if (ch == '\n' || ch == '\r' || ch == '\t') {
            ch = ' ';
        }
    }
    return text;
}

// Minimal recursive-descent arithmetic evaluator: + - * / % and parentheses.
class ExprParser {
public:
    explicit ExprParser(const std::string& text) : text_(text) {}

    bool parse(double& value) {
        skip_spaces();
        if (!parse_expr(value)) {
            return false;
        }
        skip_spaces();
        return pos_ == text_.size() && std::isfinite(value);
    }

private:
    void skip_spaces() {
        while (pos_ < text_.size() &&
               std::isspace(static_cast<unsigned char>(text_[pos_])) != 0) {
            ++pos_;
        }
    }

    bool parse_expr(double& value) {
        if (!parse_term(value)) {
            return false;
        }
        while (true) {
            skip_spaces();
            if (pos_ >= text_.size()) {
                return true;
            }
            const char op = text_[pos_];
            if (op != '+' && op != '-') {
                return true;
            }
            ++pos_;
            double rhs = 0.0;
            if (!parse_term(rhs)) {
                return false;
            }
            value = op == '+' ? value + rhs : value - rhs;
        }
    }

    bool parse_term(double& value) {
        if (!parse_unary(value)) {
            return false;
        }
        while (true) {
            skip_spaces();
            if (pos_ >= text_.size()) {
                return true;
            }
            const char op = text_[pos_];
            if (op != '*' && op != '/' && op != '%') {
                return true;
            }
            ++pos_;
            double rhs = 0.0;
            if (!parse_unary(rhs)) {
                return false;
            }
            if ((op == '/' || op == '%') && rhs == 0.0) {
                return false;
            }
            if (op == '*') {
                value *= rhs;
            }
            else if (op == '/') {
                value /= rhs;
            }
            else {
                value = std::fmod(value, rhs);
            }
            if (!std::isfinite(value)) {
                return false;
            }
        }
    }

    bool parse_unary(double& value) {
        skip_spaces();
        if (pos_ < text_.size() && (text_[pos_] == '+' || text_[pos_] == '-')) {
            const char sign = text_[pos_++];
            if (!parse_unary(value)) {
                return false;
            }
            if (sign == '-') {
                value = -value;
            }
            return true;
        }
        return parse_primary(value);
    }

    bool parse_primary(double& value) {
        skip_spaces();
        if (pos_ >= text_.size()) {
            return false;
        }
        if (text_[pos_] == '(') {
            ++pos_;
            if (!parse_expr(value)) {
                return false;
            }
            skip_spaces();
            if (pos_ >= text_.size() || text_[pos_] != ')') {
                return false;
            }
            ++pos_;
            return true;
        }
        const std::size_t start = pos_;
        bool seen_dot = false;
        while (pos_ < text_.size()) {
            const char ch = text_[pos_];
            if (std::isdigit(static_cast<unsigned char>(ch)) != 0) {
                ++pos_;
            }
            else if (ch == '.' && !seen_dot) {
                seen_dot = true;
                ++pos_;
            }
            else {
                break;
            }
        }
        if (pos_ == start) {
            return false;
        }
        try {
            std::size_t consumed = 0;
            const auto token = text_.substr(start, pos_ - start);
            value = std::stod(token, &consumed);
            return consumed == token.size() && std::isfinite(value);
        }
        catch (...) {
            return false;
        }
    }

    const std::string& text_;
    std::size_t pos_{0};
};

ToolResult tool_current_time() {
    const std::time_t now = std::time(nullptr);
    std::tm local{};
    localtime_r(&now, &local);
    static const char* kWeekdays[] = {"周日", "周一", "周二", "周三", "周四", "周五", "周六"};
    char buffer[64]{};
    std::strftime(buffer, sizeof(buffer), "%Y-%m-%d %H:%M:%S", &local);
    ToolResult result;
    result.ok = true;
    result.output = std::string(buffer) + " " + kWeekdays[local.tm_wday % 7];
    return result;
}

ToolResult tool_calculate(const std::string& arguments_json) {
    ToolResult result;
    json_object* args = parse_json(arguments_json.empty() ? "{}" : arguments_json);
    const std::string expression =
        args && json_object_is_type(args, json_type_object) ? json_string(args, "expression") : "";
    if (args) {
        json_object_put(args);
    }
    if (expression.empty()) {
        result.output = "缺少表达式参数 expression";
        return result;
    }
    if (expression.size() > 200) {
        result.output = "表达式过长";
        return result;
    }
    ExprParser parser(expression);
    double value = 0.0;
    if (!parser.parse(value)) {
        result.output = "表达式无效，仅支持数字、括号和 + - * / %";
        return result;
    }
    char buffer[64]{};
    if (std::fabs(value - std::round(value)) < 1e-9 && std::fabs(value) < 1e15) {
        std::snprintf(buffer, sizeof(buffer), "%.0f", value);
    }
    else {
        std::snprintf(buffer, sizeof(buffer), "%.10g", value);
    }
    result.ok = true;
    result.output = buffer;
    return result;
}

ToolResult tool_list_files(const std::string& arguments_json) {
    ToolResult result;
    json_object* args = parse_json(arguments_json.empty() ? "{}" : arguments_json);
    std::string requested =
        args && json_object_is_type(args, json_type_object) ? json_string(args, "path") : "";
    if (args) {
        json_object_put(args);
    }

    std::error_code ec;
    auto root = std::filesystem::current_path(ec);
    if (ec) {
        result.output = "无法读取应用工作目录";
        return result;
    }
    root = std::filesystem::canonical(root, ec);
    if (ec) {
        result.output = "无法解析应用工作目录";
        return result;
    }

    auto target = requested.empty() ? root : std::filesystem::path(requested);
    if (target.is_relative()) {
        target = root / target;
    }
    target = std::filesystem::weakly_canonical(target, ec);
    if (ec) {
        result.output = "无法解析路径";
        return result;
    }
    const auto relative = target.lexically_relative(root);
    const auto relative_text = relative.generic_string();
    if (relative.empty() || relative_text.rfind("..", 0) == 0) {
        result.output = "只能查看应用工作目录内的文件";
        return result;
    }
    if (!std::filesystem::exists(target, ec) || ec) {
        result.output = "目录不存在";
        return result;
    }
    if (!std::filesystem::is_directory(target, ec) || ec) {
        result.output = "目标不是目录";
        return result;
    }

    std::vector<std::string> entries;
    for (const auto& entry : std::filesystem::directory_iterator(target, ec)) {
        if (ec) {
            break;
        }
        auto name = entry.path().filename().string();
        std::error_code type_ec;
        if (entry.is_directory(type_ec)) {
            name += "/";
        }
        entries.push_back(std::move(name));
    }
    if (ec) {
        result.output = "读取目录失败";
        return result;
    }
    std::sort(entries.begin(), entries.end());

    constexpr std::size_t kMaxEntries = 60;
    std::ostringstream out;
    out << "目录 " << (relative_text == "." ? "." : relative_text) << "：";
    if (entries.empty()) {
        out << "\n（空目录）";
    }
    else {
        const std::size_t limit = std::min(entries.size(), kMaxEntries);
        for (std::size_t i = 0; i < limit; ++i) {
            out << "\n" << entries[i];
        }
        if (entries.size() > limit) {
            out << "\n… 共 " << entries.size() << " 项，仅显示前 " << limit << " 项";
        }
    }
    result.ok = true;
    result.output = out.str();
    return result;
}

std::string lower_copy(std::string value) {
    std::transform(value.begin(), value.end(), value.begin(), [](unsigned char ch) {
        return static_cast<char>(std::tolower(ch));
    });
    return value;
}

const model::SkillConfig* find_enabled_skill(const std::string& key) {
    if (key.empty()) {
        return nullptr;
    }
    const auto skills = storage::load_skills();
    const auto lower_key = lower_copy(key);
    static thread_local model::SkillConfig found;
    for (const auto& skill : skills) {
        if (!skill.enabled) {
            continue;
        }
        if (skill.id == key || skill.name == key || lower_copy(skill.name) == lower_key ||
            lower_copy(skill.id) == lower_key) {
            found = skill;
            return &found;
        }
    }
    return nullptr;
}

const model::McpServerConfig* find_enabled_server(const std::string& key) {
    if (key.empty()) {
        return nullptr;
    }
    const auto servers = storage::load_mcp_servers();
    const auto lower_key = lower_copy(key);
    static thread_local model::McpServerConfig found;
    for (const auto& server : servers) {
        if (!server.enabled) {
            continue;
        }
        if (server.id == key || server.name == key || lower_copy(server.name) == lower_key ||
            lower_copy(server.id) == lower_key) {
            found = server;
            return &found;
        }
    }
    return nullptr;
}

std::string truncate_text(const std::string& text, std::size_t max_bytes) {
    return truncate_utf8(text, max_bytes);
}

} // namespace

std::vector<ToolDefinition> default_tools() {
    return {
        {"get_current_time",
         "获取设备当前的本地日期和时间。",
         R"({"type":"object","properties":{},"additionalProperties":false})"},
        {"calculate",
         "计算一个简单的算术表达式，支持数字、括号和 + - * / %。",
         R"({"type":"object","properties":{"expression":{"type":"string","description":"要计算的算术表达式"}},"required":["expression"],"additionalProperties":false})"},
        {"list_files",
         "列出应用工作目录内的文件和子目录，只读，不读取文件内容。",
         R"({"type":"object","properties":{"path":{"type":"string","description":"相对应用工作目录的子目录，留空表示根目录"}},"additionalProperties":false})"},
    };
}

std::vector<ToolDefinition> bridge_tools() {
    return {
        {"list_files",
         "列出电脑工作区内的文件和子目录，只读，不读取文件内容。",
         R"({"type":"object","properties":{"path":{"type":"string","description":"相对工作区根目录的子目录，留空表示根目录"}},"additionalProperties":false})"},
        {"read_file",
         "读取电脑工作区内的文本文件内容，只读，不修改文件。",
         R"({"type":"object","properties":{"path":{"type":"string","description":"相对工作区根目录的文件路径"},"start_line":{"type":"integer","description":"起始行号，默认 1"},"max_lines":{"type":"integer","description":"最多读取行数，默认 120，最大 400"}},"required":["path"],"additionalProperties":false})"},
        {"write_file",
         "在电脑工作区内创建或覆盖文件，会修改工作区内容，执行前需要用户审批。",
         R"({"type":"object","properties":{"path":{"type":"string","description":"相对工作区根目录的文件路径"},"content":{"type":"string","description":"要写入的完整文本内容"}},"required":["path","content"],"additionalProperties":false})"},
        {"search_files",
         "在电脑工作区内搜索包含指定文本的文件，只读。",
         R"({"type":"object","properties":{"query":{"type":"string","description":"要搜索的文本"},"path":{"type":"string","description":"相对工作区根目录的起始子目录，留空表示整个工作区"}},"required":["query"],"additionalProperties":false})"},
        {"git_status",
         "查看电脑工作区 Git 仓库的当前分支和改动状态，只读。",
         R"({"type":"object","properties":{},"additionalProperties":false})"},
        {"git_diff",
         "查看电脑工作区 Git 仓库的未提交差异，只读。",
         R"({"type":"object","properties":{"path":{"type":"string","description":"可选的相对文件或目录路径"},"staged":{"type":"boolean","description":"是否查看已暂存差异，默认 false"}},"additionalProperties":false})"},
        {"run_command",
         "在电脑工作区目录执行 shell 命令，可能修改文件或访问系统资源，执行前需要用户审批。",
         R"({"type":"object","properties":{"command":{"type":"string","description":"要执行的 shell 命令"},"timeout_seconds":{"type":"integer","description":"超时秒数，默认 20，最大 60"}},"required":["command"],"additionalProperties":false})"},
    };
}

std::vector<ToolDefinition> tools_for_request(bool bridge_enabled) {
    auto tools = default_tools();
    if (bridge_enabled) {
        tools.erase(std::remove_if(tools.begin(),
                                   tools.end(),
                                   [](const ToolDefinition& tool) {
                                       return tool.name == "list_files";
                                   }),
                    tools.end());
        const auto remote = bridge_tools();
        tools.insert(tools.end(), remote.begin(), remote.end());
    }

    std::string skill_names;
    for (const auto& skill : storage::load_skills()) {
        if (!skill.enabled) {
            continue;
        }
        if (!skill_names.empty()) {
            skill_names += "、";
        }
        skill_names += skill.name;
        if (!skill.id.empty() && skill.id != skill.name) {
            skill_names += "（" + skill.id + "）";
        }
    }
    if (!skill_names.empty()) {
        ToolDefinition skill_tool;
        skill_tool.name = "Skill";
        skill_tool.description =
            "加载一个已启用的技能并返回其完整使用说明，然后按说明完成任务。可用技能：" +
            truncate_text(skill_names, 400);
        skill_tool.parameters_json =
            R"({"type":"object","properties":{"skill":{"type":"string","description":"技能名称或标识"},"args":{"type":"string","description":"可选的任务参数"}},"required":["skill"],"additionalProperties":false})";
        tools.push_back(std::move(skill_tool));
    }

    std::string server_names;
    for (const auto& server : storage::load_mcp_servers()) {
        if (!server.enabled) {
            continue;
        }
        if (!server_names.empty()) {
            server_names += "、";
        }
        server_names += server.name;
        if (!server.id.empty() && server.id != server.name) {
            server_names += "（" + server.id + "）";
        }
    }
    if (!server_names.empty()) {
        ToolDefinition list_tool;
        list_tool.name = "mcp_list_tools";
        list_tool.description = "列出指定 MCP 服务提供的工具及参数结构。可用服务：" +
                                truncate_text(server_names, 300);
        list_tool.parameters_json =
            R"({"type":"object","properties":{"server":{"type":"string","description":"MCP 服务名称或标识"}},"required":["server"],"additionalProperties":false})";
        tools.push_back(std::move(list_tool));

        ToolDefinition call_tool;
        call_tool.name = "mcp_call";
        call_tool.description = "调用指定 MCP 服务上的工具并返回结果。可用服务：" +
                                truncate_text(server_names, 300);
        call_tool.parameters_json =
            R"({"type":"object","properties":{"server":{"type":"string","description":"MCP 服务名称或标识"},"tool":{"type":"string","description":"工具名称"},"arguments":{"type":"object","description":"传给 MCP 工具的参数对象"}},"required":["server","tool"],"additionalProperties":false})";
        tools.push_back(std::move(call_tool));
    }
    return tools;
}

bool is_bridge_tool(const std::string& name) {
    return name == "list_files" || name == "read_file" || name == "write_file" ||
           name == "search_files" || name == "git_status" || name == "git_diff" ||
           name == "run_command";
}

std::string anthropic_tools_json(const std::vector<ToolDefinition>& tools) {
    json_object* array = json_object_new_array();
    for (const auto& tool : tools) {
        json_object* item = json_object_new_object();
        json_object_object_add(item, "name", json_object_new_string(tool.name.c_str()));
        json_object_object_add(item, "description",
                               json_object_new_string(tool.description.c_str()));
        json_object* schema = parse_json(tool.parameters_json);
        if (!schema) {
            schema = json_object_new_object();
        }
        json_object_object_add(item, "input_schema", schema);
        json_object_array_add(array, item);
    }
    const char* text = json_object_to_json_string_ext(array, JSON_C_TO_STRING_PLAIN);
    std::string result = text ? text : "[]";
    json_object_put(array);
    return result;
}

std::string openai_tools_json(const std::vector<ToolDefinition>& tools) {
    json_object* array = json_object_new_array();
    for (const auto& tool : tools) {
        json_object* item = json_object_new_object();
        json_object_object_add(item, "type", json_object_new_string("function"));
        json_object* function = json_object_new_object();
        json_object_object_add(function, "name", json_object_new_string(tool.name.c_str()));
        json_object_object_add(function, "description",
                               json_object_new_string(tool.description.c_str()));
        json_object* schema = parse_json(tool.parameters_json);
        if (!schema) {
            schema = json_object_new_object();
        }
        json_object_object_add(function, "parameters", schema);
        json_object_object_add(item, "function", function);
        json_object_array_add(array, item);
    }
    const char* text = json_object_to_json_string_ext(array, JSON_C_TO_STRING_PLAIN);
    std::string result = text ? text : "[]";
    json_object_put(array);
    return result;
}

ToolResult execute_tool(const std::string& name, const std::string& arguments_json) {
    if (name == "get_current_time") {
        return tool_current_time();
    }
    if (name == "calculate") {
        return tool_calculate(arguments_json);
    }
    if (name == "list_files") {
        return tool_list_files(arguments_json);
    }
    ToolResult result;
    if (name == "Skill") {
        json_object* args = parse_json(arguments_json.empty() ? "{}" : arguments_json);
        const bool is_object = args && json_object_is_type(args, json_type_object);
        const std::string key = is_object ? json_string(args, "skill") : "";
        const std::string extra = is_object ? json_string(args, "args") : "";
        if (args) {
            json_object_put(args);
        }
        const auto* skill = find_enabled_skill(key);
        if (!skill) {
            result.output = key.empty() ? "缺少技能名称" : ("技能不存在或未启用：" + key);
            return result;
        }
        std::ostringstream out;
        out << "# 技能：" << skill->name << "\n";
        if (!skill->description.empty()) {
            out << "说明：" << skill->description << "\n";
        }
        if (!extra.empty()) {
            out << "调用参数：" << extra << "\n";
        }
        out << "\n" << skill->prompt;
        result.ok = true;
        result.output = truncate_text(out.str(), 24000);
        return result;
    }
    if (name == "mcp_list_tools") {
        json_object* args = parse_json(arguments_json.empty() ? "{}" : arguments_json);
        const bool is_object = args && json_object_is_type(args, json_type_object);
        const std::string key = is_object ? json_string(args, "server") : "";
        if (args) {
            json_object_put(args);
        }
        const auto* server = find_enabled_server(key);
        if (!server) {
            result.output = key.empty() ? "缺少 MCP 服务名称" : ("MCP 服务不存在或未启用：" + key);
            return result;
        }
        std::string error;
        const auto tools = list_mcp_tools(*server, error);
        if (!error.empty()) {
            result.output = error;
            return result;
        }
        std::ostringstream out;
        if (tools.empty()) {
            out << "MCP 服务 " << server->name << " 没有提供工具。";
        }
        else {
            out << "MCP 服务 " << server->name << " 的可用工具：" << tools.size() << " 个";
            for (const auto& tool : tools) {
                out << "\n- " << tool.name;
                if (!tool.description.empty()) {
                    out << "：" << tool.description;
                }
                out << "\n  参数：" << tool.input_schema_json;
            }
        }
        result.ok = true;
        result.output = truncate_text(out.str(), 20000);
        return result;
    }
    if (name == "mcp_call") {
        json_object* args = parse_json(arguments_json.empty() ? "{}" : arguments_json);
        const bool is_object = args && json_object_is_type(args, json_type_object);
        const std::string key = is_object ? json_string(args, "server") : "";
        const std::string tool_name = is_object ? json_string(args, "tool") : "";
        std::string call_arguments = "{}";
        if (is_object) {
            json_object* call_args = nullptr;
            if (json_object_object_get_ex(args, "arguments", &call_args)) {
                if (json_object_is_type(call_args, json_type_object)) {
                    const char* text = json_object_to_json_string_ext(call_args, JSON_C_TO_STRING_PLAIN);
                    if (text) {
                        call_arguments = text;
                    }
                }
                else if (json_object_is_type(call_args, json_type_string)) {
                    const char* text = json_object_get_string(call_args);
                    if (text && text[0] != '\0') {
                        call_arguments = text;
                    }
                }
            }
        }
        if (args) {
            json_object_put(args);
        }
        const auto* server = find_enabled_server(key);
        if (!server) {
            result.output = key.empty() ? "缺少 MCP 服务名称" : ("MCP 服务不存在或未启用：" + key);
            return result;
        }
        if (tool_name.empty()) {
            result.output = "缺少 MCP 工具名称";
            return result;
        }
        const auto called = call_mcp_tool(*server, tool_name, call_arguments);
        result.ok = called.ok;
        result.output = truncate_text(called.output, 20000);
        return result;
    }
    result.output = "未知工具：" + name;
    return result;
}

std::string summarize_tool_arguments(const std::string& name,
                                     const std::string& arguments_json,
                                     std::size_t max_bytes) {
    std::string summary;
    json_object* args = parse_json(arguments_json.empty() ? "{}" : arguments_json);
    const bool is_object = args && json_object_is_type(args, json_type_object);
    if (name == "calculate") {
        summary = is_object ? json_string(args, "expression") : "";
    }
    else if (name == "list_files") {
        summary = is_object ? json_string(args, "path") : "";
        if (summary.empty()) {
            summary = ".";
        }
    }
    else if (name == "read_file") {
        const auto path = is_object ? json_string(args, "path") : "";
        const int start = is_object ? std::max(1, json_int(args, "start_line", 1)) : 1;
        const int lines = is_object ? std::clamp(json_int(args, "max_lines", 120), 1, 400) : 120;
        summary = path + "（第 " + std::to_string(start) + " 行起，最多 " +
                  std::to_string(lines) + " 行）";
    }
    else if (name == "write_file") {
        const auto path = is_object ? json_string(args, "path") : "";
        const auto content = is_object ? json_string(args, "content") : "";
        summary = path + "（写入 " + std::to_string(content.size()) + " 字节）";
    }
    else if (name == "search_files") {
        const auto query = is_object ? json_string(args, "query") : "";
        const auto path = is_object ? json_string(args, "path") : "";
        summary = query;
        if (!path.empty()) {
            summary += " · 范围 " + path;
        }
    }
    else if (name == "git_status") {
        summary = "查看工作区状态";
    }
    else if (name == "git_diff") {
        const auto path = is_object ? json_string(args, "path") : "";
        const bool staged = is_object && json_bool_value(args, "staged", false);
        summary = staged ? "已暂存差异" : "未暂存差异";
        if (!path.empty()) {
            summary += " · " + path;
        }
    }
    else if (name == "run_command") {
        summary = is_object ? json_string(args, "command") : "";
    }
    else if (name == "get_current_time") {
        summary = "读取当前时间";
    }
    else if (name == "Read" || name == "NotebookRead") {
        summary = is_object ? json_string(args, "file_path") : "";
        if (summary.empty() && is_object) {
            summary = json_string(args, "notebook_path");
        }
    }
    else if (name == "Glob" || name == "Grep") {
        const auto pattern = is_object ? json_string(args, name == "Glob" ? "pattern" : "pattern")
                                       : "";
        const auto path = is_object ? json_string(args, "path") : "";
        summary = pattern;
        if (!path.empty()) {
            summary += " · " + path;
        }
    }
    else if (name == "LS") {
        summary = is_object ? json_string(args, "path") : "";
    }
    else if (name == "Edit" || name == "MultiEdit" || name == "Write" ||
             name == "NotebookEdit") {
        summary = is_object ? json_string(args, "file_path") : "";
        if (summary.empty() && is_object) {
            summary = json_string(args, "notebook_path");
        }
    }
    else if (name == "Bash") {
        summary = is_object ? json_string(args, "command") : "";
    }
    else if (name == "WebFetch") {
        summary = is_object ? json_string(args, "url") : "";
    }
    else if (name == "WebSearch") {
        summary = is_object ? json_string(args, "query") : "";
    }
    else if (name == "Task") {
        summary = is_object ? json_string(args, "description") : "";
        if (summary.empty() && is_object) {
            summary = json_string(args, "prompt");
        }
    }
    else if (name == "TodoWrite") {
        summary = "更新待办列表";
    }
    else if (name == "Skill") {
        summary = is_object ? json_string(args, "skill") : "";
        const auto extra = is_object ? json_string(args, "args") : "";
        if (!extra.empty()) {
            summary += " · " + extra;
        }
    }
    else if (name == "mcp_list_tools") {
        summary = is_object ? json_string(args, "server") : "";
    }
    else if (name == "mcp_call") {
        const auto server = is_object ? json_string(args, "server") : "";
        const auto tool = is_object ? json_string(args, "tool") : "";
        summary = server + " / " + tool;
    }
    if (args) {
        json_object_put(args);
    }
    if (summary.empty()) {
        summary = single_line(arguments_json);
        if (summary.empty() || summary == "{}") {
            summary = "（无参数）";
        }
    }
    return truncate_utf8(single_line(summary), max_bytes);
}

ToolRisk tool_risk_level(const std::string& name) {
    if (name == "write_file" || name == "Edit" || name == "MultiEdit" ||
        name == "Write" || name == "NotebookEdit" || name == "TodoWrite") {
        return ToolRisk::Medium;
    }
    if (name == "run_command" || name == "Bash" || name == "WebFetch" ||
        name == "WebSearch" || name == "Task" || name == "Skill") {
        return ToolRisk::High;
    }
    if (name == "get_current_time" || name == "calculate" ||
        name == "list_files" || name == "read_file" ||
        name == "search_files" || name == "git_status" ||
        name == "git_diff" || name == "Read" || name == "Glob" ||
        name == "Grep" || name == "LS" || name == "NotebookRead" ||
        name == "mcp_list_tools") {
        return ToolRisk::Low;
    }
    return ToolRisk::High;
}

std::string tool_risk_label(const std::string& name) {
    switch (tool_risk_level(name)) {
        case ToolRisk::Low:
            return "低风险 · 只读";
        case ToolRisk::Medium:
            return "中风险 · 写操作";
        case ToolRisk::High:
            if (name == "run_command" || name == "Bash") {
                return "高风险 · 命令执行";
            }
            if (name == "WebFetch" || name == "WebSearch") {
                return "高风险 · 网络访问";
            }
            if (name == "Task" || name == "Skill") {
                return "高风险 · 自动任务";
            }
            if (name == "mcp_call") {
                return "高风险 · 外部工具";
            }
            return "未知工具";
    }
    return "未知工具";
}

std::string tool_impact_text(const std::string& name) {
    if (name == "get_current_time") {
        return "读取设备当前本地时间，不访问网络，不修改任何数据。";
    }
    if (name == "calculate") {
        return "在设备本地计算算术表达式，不访问网络，不修改任何数据。";
    }
    if (name == "list_files") {
        return "列出工作目录内的文件名，不读取文件内容，不修改文件。";
    }
    if (name == "read_file") {
        return "读取电脑工作区内的文本文件内容，只读，不修改文件。";
    }
    if (name == "write_file") {
        return "在电脑工作区内创建或覆盖文件，可能修改现有内容。";
    }
    if (name == "search_files") {
        return "在电脑工作区内搜索文本，只读，不修改文件。";
    }
    if (name == "git_status" || name == "git_diff") {
        return "在电脑工作区执行只读 Git 查询，不修改仓库。";
    }
    if (name == "run_command") {
        return "在电脑工作区执行 shell 命令，可能修改文件或访问系统资源。";
    }
    if (name == "Read" || name == "Glob" || name == "Grep" || name == "LS" ||
        name == "NotebookRead") {
        return "读取设备工作区内的文件或目录信息，只读，不修改文件。";
    }
    if (name == "Edit" || name == "MultiEdit" || name == "Write" ||
        name == "NotebookEdit") {
        return "修改设备工作区内的文件，可能覆盖现有内容。";
    }
    if (name == "TodoWrite") {
        return "更新 Claude Code 的任务待办列表，不修改工作区文件。";
    }
    if (name == "Bash") {
        return "在设备工作区执行 shell 命令，可能修改文件或访问系统资源。";
    }
    if (name == "WebFetch" || name == "WebSearch") {
        return "访问外部网络地址或进行网络搜索。";
    }
    if (name == "Task" || name == "Skill") {
        return "加载并执行已启用的技能说明，可能继续调用其他工具。";
    }
    if (name == "mcp_list_tools") {
        return "连接指定的 MCP 服务并读取其工具列表，不执行工具。";
    }
    if (name == "mcp_call") {
        return "通过指定的 MCP 服务调用外部工具，可能访问网络或修改数据。";
    }
    return "未知工具，将拒绝执行。";
}

} // namespace net
