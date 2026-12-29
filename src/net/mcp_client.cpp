/*
 * Claude Zero
 *
 * SPDX-License-Identifier: MIT
 */

#include "mcp_client.h"

#include <curl/curl.h>
#include <json-c/json.h>

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <chrono>
#include <csignal>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <mutex>
#include <poll.h>
#include <sstream>
#include <string>
#include <sys/types.h>
#include <sys/wait.h>
#include <thread>
#include <unistd.h>
#include <vector>

namespace net {
namespace {

using Clock = std::chrono::steady_clock;

constexpr int kTimeoutSeconds = 15;

std::string trim(std::string value) {
    auto not_space = [](unsigned char ch) { return !std::isspace(ch); };
    value.erase(value.begin(), std::find_if(value.begin(), value.end(), not_space));
    value.erase(std::find_if(value.rbegin(), value.rend(), not_space).base(), value.end());
    return value;
}

std::string to_lower(std::string value) {
    for (char& ch : value) {
        ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    }
    return value;
}

std::string json_dump(json_object* obj, bool pretty = false) {
    if (!obj) {
        return "{}";
    }
    const char* text = json_object_to_json_string_ext(
        obj, pretty ? JSON_C_TO_STRING_PRETTY : JSON_C_TO_STRING_PLAIN);
    return text ? std::string(text) : std::string("{}");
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

std::string json_string(json_object* obj, const char* key, const std::string& fallback = "") {
    json_object* field = nullptr;
    if (!obj || !json_object_object_get_ex(obj, key, &field)) {
        return fallback;
    }
    const char* value = json_object_get_string(field);
    return value ? std::string(value) : fallback;
}

std::string request_body(int id, const std::string& method, json_object* params) {
    json_object* root = json_object_new_object();
    json_object_object_add(root, "jsonrpc", json_object_new_string("2.0"));
    json_object_object_add(root, "id", json_object_new_int(id));
    json_object_object_add(root, "method", json_object_new_string(method.c_str()));
    if (params) {
        json_object_object_add(root, "params", params);
    }
    const std::string body = json_dump(root);
    json_object_put(root);
    return body;
}

std::string notification_body(const std::string& method) {
    json_object* root = json_object_new_object();
    json_object_object_add(root, "jsonrpc", json_object_new_string("2.0"));
    json_object_object_add(root, "method", json_object_new_string(method.c_str()));
    const std::string body = json_dump(root);
    json_object_put(root);
    return body;
}

json_object* initialize_params() {
    json_object* params = json_object_new_object();
    json_object_object_add(params, "protocolVersion", json_object_new_string("2025-03-26"));
    json_object_object_add(params, "capabilities", json_object_new_object());
    json_object* client = json_object_new_object();
    json_object_object_add(client, "name", json_object_new_string("Claude Zero"));
    json_object_object_add(client, "version", json_object_new_string("0.1.7"));
    json_object_object_add(params, "clientInfo", client);
    return params;
}

bool extract_rpc_message(json_object* message, json_object*& result, std::string& error) {
    result = nullptr;
    error.clear();
    if (!message || !json_object_is_type(message, json_type_object)) {
        return false;
    }
    json_object* error_obj = nullptr;
    if (json_object_object_get_ex(message, "error", &error_obj)) {
        if (json_object_is_type(error_obj, json_type_object)) {
            const auto code = json_string(error_obj, "code");
            const auto text = json_string(error_obj, "message");
            error = "MCP 错误";
            if (!code.empty()) {
                error += " " + code;
            }
            if (!text.empty()) {
                error += "：" + text;
            }
        }
        else {
            const char* text = json_object_get_string(error_obj);
            error = std::string("MCP 错误：") + (text ? text : "未知错误");
        }
        return false;
    }
    json_object* result_obj = nullptr;
    if (json_object_object_get_ex(message, "result", &result_obj)) {
        result = json_object_get(result_obj);
        return true;
    }
    return false;
}

// Returns 1 on success, -1 on RPC error, 0 when more events are needed.
int try_sse_data(std::string& data, json_object*& result, std::string& error) {
    if (data.empty()) {
        return 0;
    }
    json_object* message = parse_json(data);
    data.clear();
    if (!message) {
        return 0;
    }
    json_object* candidate = nullptr;
    std::string local_error;
    const bool ok = extract_rpc_message(message, candidate, local_error);
    json_object_put(message);
    if (ok) {
        result = candidate;
        return 1;
    }
    if (!local_error.empty()) {
        error = local_error;
        return -1;
    }
    return 0;
}

bool parse_sse_rpc(const std::string& body, json_object*& result, std::string& error) {
    std::istringstream stream(body);
    std::string line;
    std::string data;
    while (std::getline(stream, line)) {
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        if (line.empty()) {
            const int state = try_sse_data(data, result, error);
            if (state != 0) {
                return state > 0;
            }
            continue;
        }
        const auto lower = to_lower(line);
        if (lower.rfind("data:", 0) == 0) {
            std::string value = trim(line.substr(5));
            if (!data.empty()) {
                data.push_back('\n');
            }
            data += value;
        }
    }
    return try_sse_data(data, result, error) > 0;
}

bool parse_rpc_response(const std::string& body, json_object*& result, std::string& error) {
    result = nullptr;
    error.clear();
    const auto start = body.find_first_not_of(" \t\r\n");
    if (start == std::string::npos) {
        error = "MCP 服务器返回空响应";
        return false;
    }
    if (body[start] == '{') {
        json_object* message = parse_json(body.substr(start));
        if (!message) {
            error = "MCP 响应不是有效 JSON";
            return false;
        }
        json_object* candidate = nullptr;
        std::string local_error;
        const bool ok = extract_rpc_message(message, candidate, local_error);
        json_object_put(message);
        if (ok) {
            result = candidate;
            return true;
        }
        if (!local_error.empty()) {
            error = local_error;
            return false;
        }
        error = "MCP 响应缺少结果";
        return false;
    }
    if (parse_sse_rpc(body.substr(start), result, error)) {
        return true;
    }
    if (error.empty()) {
        error = "MCP 响应格式无法识别";
    }
    return false;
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

// ---------------------------------------------------------------------------
// Streamable HTTP transport
// ---------------------------------------------------------------------------

struct HttpResponse {
    long code{0};
    std::string body;
    std::string session_id;
};

size_t http_write_cb(char* data, size_t size, size_t count, void* user_data) {
    auto* response = static_cast<HttpResponse*>(user_data);
    if (response) {
        response->body.append(data, size * count);
    }
    return size * count;
}

size_t http_header_cb(char* data, size_t size, size_t count, void* user_data) {
    auto* response = static_cast<HttpResponse*>(user_data);
    if (!response) {
        return size * count;
    }
    const std::string line(data, size * count);
    const auto colon = line.find(':');
    if (colon != std::string::npos) {
        const auto key = to_lower(trim(line.substr(0, colon)));
        if (key == "mcp-session-id") {
            response->session_id = trim(line.substr(colon + 1));
        }
    }
    return size * count;
}

bool http_post(const model::McpServerConfig& server,
               const std::string& session_id,
               const std::string& body,
               HttpResponse& response,
               std::string& error) {
    static std::once_flag curl_once;
    std::call_once(curl_once, []() { curl_global_init(CURL_GLOBAL_DEFAULT); });

    CURL* curl = curl_easy_init();
    if (!curl) {
        error = "无法初始化网络客户端";
        return false;
    }
    struct curl_slist* headers = nullptr;
    headers = curl_slist_append(headers, "Content-Type: application/json");
    headers = curl_slist_append(headers, "Accept: application/json, text/event-stream");
    if (!session_id.empty()) {
        headers = curl_slist_append(headers, ("Mcp-Session-Id: " + session_id).c_str());
    }
    if (!server.token.empty()) {
        const std::string value =
            server.token.rfind("Bearer ", 0) == 0 ? server.token : "Bearer " + server.token;
        headers = curl_slist_append(headers, ("Authorization: " + value).c_str());
    }

    response = HttpResponse{};
    curl_easy_setopt(curl, CURLOPT_URL, server.endpoint.c_str());
    curl_easy_setopt(curl, CURLOPT_POST, 1L);
    curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headers);
    curl_easy_setopt(curl, CURLOPT_POSTFIELDS, body.c_str());
    curl_easy_setopt(curl, CURLOPT_POSTFIELDSIZE, static_cast<long>(body.size()));
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, http_write_cb);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &response);
    curl_easy_setopt(curl, CURLOPT_HEADERFUNCTION, http_header_cb);
    curl_easy_setopt(curl, CURLOPT_HEADERDATA, &response);
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 5L);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, static_cast<long>(kTimeoutSeconds));
    curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);

    const CURLcode code = curl_easy_perform(curl);
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &response.code);
    curl_easy_cleanup(curl);
    curl_slist_free_all(headers);

    if (code != CURLE_OK) {
        error = std::string("连接 MCP 服务失败：") + curl_easy_strerror(code);
        return false;
    }
    if (response.code < 200 || response.code >= 300) {
        error = "MCP 服务返回 HTTP " + std::to_string(response.code);
        const auto snippet = trim(response.body.substr(0, 160));
        if (!snippet.empty()) {
            error += "：" + snippet;
        }
        return false;
    }
    return true;
}

bool http_rpc(const model::McpServerConfig& server,
              const std::string& session_id,
              const std::string& body,
              json_object*& result,
              std::string& out_session,
              std::string& error) {
    HttpResponse response;
    if (!http_post(server, session_id, body, response, error)) {
        return false;
    }
    out_session = response.session_id.empty() ? session_id : response.session_id;
    return parse_rpc_response(response.body, result, error);
}

bool http_initialize(const model::McpServerConfig& server,
                     std::string& session_id,
                     std::string& error) {
    session_id.clear();
    json_object* result = nullptr;
    std::string next_session;
    if (!http_rpc(server,
                  session_id,
                  request_body(1, "initialize", initialize_params()),
                  result,
                  next_session,
                  error)) {
        return false;
    }
    if (result) {
        json_object_put(result);
    }
    session_id = next_session;

    HttpResponse response;
    if (!http_post(server,
                   session_id,
                   notification_body("notifications/initialized"),
                   response,
                   error)) {
        return false;
    }
    if (!response.session_id.empty()) {
        session_id = response.session_id;
    }
    return true;
}

bool http_request(const model::McpServerConfig& server,
                  const std::string& session_id,
                  const std::string& method,
                  json_object* params,
                  json_object*& result,
                  std::string& error) {
    std::string next_session;
    return http_rpc(server,
                    session_id,
                    request_body(2, method, params),
                    result,
                    next_session,
                    error);
}

// ---------------------------------------------------------------------------
// stdio transport
// ---------------------------------------------------------------------------

struct StdioProcess {
    pid_t pid{-1};
    int in_fd{-1};
    int out_fd{-1};
    std::string buffer;

    ~StdioProcess() {
        stop();
    }

    bool start(const model::McpServerConfig& server, std::string& error) {
        int in_pipe[2] = {-1, -1};
        int out_pipe[2] = {-1, -1};
        if (::pipe(in_pipe) != 0 || ::pipe(out_pipe) != 0) {
            error = "无法创建 MCP 管道";
            if (in_pipe[0] >= 0) {
                ::close(in_pipe[0]);
                ::close(in_pipe[1]);
            }
            if (out_pipe[0] >= 0) {
                ::close(out_pipe[0]);
                ::close(out_pipe[1]);
            }
            return false;
        }

        std::vector<std::string> argv_strings;
        argv_strings.push_back(server.endpoint);
        for (const auto& arg : split_args(server.args)) {
            argv_strings.push_back(arg);
        }
        std::vector<char*> argv;
        argv.reserve(argv_strings.size() + 1);
        for (auto& value : argv_strings) {
            argv.push_back(const_cast<char*>(value.c_str()));
        }
        argv.push_back(nullptr);

        const pid_t child = ::fork();
        if (child < 0) {
            error = "无法启动 MCP 进程";
            ::close(in_pipe[0]);
            ::close(in_pipe[1]);
            ::close(out_pipe[0]);
            ::close(out_pipe[1]);
            return false;
        }
        if (child == 0) {
            ::setpgid(0, 0);
            ::dup2(in_pipe[0], STDIN_FILENO);
            ::dup2(out_pipe[1], STDOUT_FILENO);
            const int devnull = ::open("/dev/null", O_WRONLY);
            if (devnull >= 0) {
                ::dup2(devnull, STDERR_FILENO);
                ::close(devnull);
            }
            ::close(in_pipe[0]);
            ::close(in_pipe[1]);
            ::close(out_pipe[0]);
            ::close(out_pipe[1]);
            ::execvp(server.endpoint.c_str(), argv.data());
            _exit(127);
        }

        ::close(in_pipe[0]);
        ::close(out_pipe[1]);
        pid = child;
        in_fd = in_pipe[1];
        out_fd = out_pipe[0];
        return true;
    }

    bool write_all(const std::string& data, std::string& error) {
        std::size_t offset = 0;
        while (offset < data.size()) {
            const auto written = ::write(in_fd, data.data() + offset, data.size() - offset);
            if (written < 0) {
                if (errno == EINTR) {
                    continue;
                }
                error = "写入 MCP 进程失败";
                return false;
            }
            offset += static_cast<std::size_t>(written);
        }
        return true;
    }

    bool send_message(const std::string& body, std::string& error) {
        if (in_fd < 0) {
            error = "MCP 进程未启动";
            return false;
        }
        return write_all(body + "\n", error);
    }

    bool read_line(Clock::time_point deadline, std::string& line, std::string& error) {
        while (true) {
            const auto newline = buffer.find('\n');
            if (newline != std::string::npos) {
                line = buffer.substr(0, newline);
                buffer.erase(0, newline + 1);
                if (!line.empty() && line.back() == '\r') {
                    line.pop_back();
                }
                return true;
            }
            const auto now = Clock::now();
            if (now >= deadline) {
                error = "MCP 请求超时";
                return false;
            }
            const auto remaining =
                std::chrono::duration_cast<std::chrono::milliseconds>(deadline - now).count();
            struct pollfd pfd {};
            pfd.fd = out_fd;
            pfd.events = POLLIN;
            const int ready = ::poll(&pfd, 1, static_cast<int>(std::max<long long>(1, remaining)));
            if (ready < 0) {
                if (errno == EINTR) {
                    continue;
                }
                error = "读取 MCP 进程失败";
                return false;
            }
            if (ready == 0) {
                error = "MCP 请求超时";
                return false;
            }
            char chunk[4096];
            const auto count = ::read(out_fd, chunk, sizeof(chunk));
            if (count <= 0) {
                error = "MCP 进程已退出";
                return false;
            }
            buffer.append(chunk, static_cast<std::size_t>(count));
            if (buffer.size() > 4 * 1024 * 1024) {
                error = "MCP 响应过大";
                return false;
            }
        }
    }

    bool read_rpc(Clock::time_point deadline, json_object*& result, std::string& error) {
        result = nullptr;
        while (Clock::now() < deadline) {
            std::string line;
            if (!read_line(deadline, line, error)) {
                return false;
            }
            if (trim(line).empty()) {
                continue;
            }
            json_object* message = parse_json(line);
            if (!message) {
                continue;
            }
            json_object* candidate = nullptr;
            std::string local_error;
            const bool ok = extract_rpc_message(message, candidate, local_error);
            const bool has_result = ok;
            const bool has_error = !local_error.empty();
            json_object_put(message);
            if (has_result) {
                result = candidate;
                return true;
            }
            if (has_error) {
                error = local_error;
                return false;
            }
        }
        error = "MCP 请求超时";
        return false;
    }

    bool initialize(std::string& error) {
        json_object* result = nullptr;
        if (!send_message(request_body(1, "initialize", initialize_params()), error)) {
            return false;
        }
        const auto deadline = Clock::now() + std::chrono::seconds(kTimeoutSeconds);
        if (!read_rpc(deadline, result, error)) {
            return false;
        }
        if (result) {
            json_object_put(result);
        }
        if (!send_message(notification_body("notifications/initialized"), error)) {
            return false;
        }
        return true;
    }

    bool request(const std::string& method,
                 json_object* params,
                 json_object*& result,
                 std::string& error) {
        if (!send_message(request_body(2, method, params), error)) {
            return false;
        }
        const auto deadline = Clock::now() + std::chrono::seconds(kTimeoutSeconds);
        return read_rpc(deadline, result, error);
    }

    void stop() {
        if (in_fd >= 0) {
            ::close(in_fd);
            in_fd = -1;
        }
        if (pid > 0) {
            ::kill(-pid, SIGTERM);
            bool exited = false;
            for (int i = 0; i < 20; ++i) {
                int status = 0;
                const auto waited = ::waitpid(pid, &status, WNOHANG);
                if (waited == pid || waited < 0) {
                    exited = true;
                    break;
                }
                std::this_thread::sleep_for(std::chrono::milliseconds(20));
            }
            if (!exited) {
                ::kill(-pid, SIGKILL);
                int status = 0;
                ::waitpid(pid, &status, 0);
            }
            pid = -1;
        }
        if (out_fd >= 0) {
            ::close(out_fd);
            out_fd = -1;
        }
        buffer.clear();
    }
};

// ---------------------------------------------------------------------------
// Shared result handling
// ---------------------------------------------------------------------------

bool parse_tools_result(json_object* result,
                        std::vector<McpToolDefinition>& tools,
                        std::string& error) {
    tools.clear();
    if (!result || !json_object_is_type(result, json_type_object)) {
        error = "MCP 工具列表响应无效";
        return false;
    }
    json_object* array = nullptr;
    if (!json_object_object_get_ex(result, "tools", &array) ||
        !json_object_is_type(array, json_type_array)) {
        return true;
    }
    const auto count = json_object_array_length(array);
    for (std::size_t i = 0; i < count; ++i) {
        json_object* item = json_object_array_get_idx(array, i);
        if (!json_object_is_type(item, json_type_object)) {
            continue;
        }
        McpToolDefinition tool;
        tool.name = json_string(item, "name");
        if (tool.name.empty()) {
            continue;
        }
        tool.description = json_string(item, "description");
        json_object* schema = nullptr;
        if (json_object_object_get_ex(item, "inputSchema", &schema)) {
            tool.input_schema_json = json_dump(schema);
        }
        else {
            tool.input_schema_json = R"({"type":"object","properties":{}})";
        }
        tools.push_back(std::move(tool));
    }
    return true;
}

std::string format_call_result(json_object* result, bool& ok) {
    ok = true;
    if (!result) {
        return "MCP 工具未返回结果";
    }
    if (json_object_is_type(result, json_type_string)) {
        const char* text = json_object_get_string(result);
        return text ? std::string(text) : std::string();
    }
    if (!json_object_is_type(result, json_type_object)) {
        return json_dump(result, true);
    }
    json_object* is_error = nullptr;
    if (json_object_object_get_ex(result, "isError", &is_error) &&
        json_object_get_boolean(is_error) != 0) {
        ok = false;
    }

    std::string output;
    json_object* content = nullptr;
    if (json_object_object_get_ex(result, "content", &content) &&
        json_object_is_type(content, json_type_array)) {
        const auto count = json_object_array_length(content);
        for (std::size_t i = 0; i < count; ++i) {
            json_object* item = json_object_array_get_idx(content, i);
            if (!json_object_is_type(item, json_type_object)) {
                continue;
            }
            const auto type = json_string(item, "type");
            std::string piece;
            if (type == "text") {
                piece = json_string(item, "text");
            }
            else if (type == "resource") {
                json_object* resource = nullptr;
                if (json_object_object_get_ex(item, "resource", &resource)) {
                    piece = json_string(resource, "text");
                    if (piece.empty()) {
                        piece = json_string(resource, "uri");
                    }
                }
            }
            else if (type == "image" || type == "audio") {
                piece = "[" + type + " 内容]";
            }
            else {
                piece = json_dump(item);
            }
            if (!piece.empty()) {
                if (!output.empty()) {
                    output.push_back('\n');
                }
                output += piece;
            }
        }
    }
    json_object* structured = nullptr;
    if (output.empty() && json_object_object_get_ex(result, "structuredContent", &structured)) {
        output = json_dump(structured, true);
    }
    if (output.empty()) {
        output = json_dump(result, true);
    }
    return output;
}

} // namespace

std::vector<McpToolDefinition> list_mcp_tools(const model::McpServerConfig& server,
                                              std::string& error) {
    error.clear();
    std::vector<McpToolDefinition> tools;
    if (server.endpoint.empty()) {
        error = "MCP 地址或命令为空";
        return tools;
    }

    json_object* result = nullptr;
    if (server.transport == "stdio") {
        StdioProcess process;
        if (!process.start(server, error)) {
            return tools;
        }
        if (!process.initialize(error)) {
            return tools;
        }
        json_object* params = json_object_new_object();
        if (!process.request("tools/list", params, result, error)) {
            return tools;
        }
    }
    else {
        std::string session_id;
        if (!http_initialize(server, session_id, error)) {
            return tools;
        }
        json_object* params = json_object_new_object();
        if (!http_request(server, session_id, "tools/list", params, result, error)) {
            return tools;
        }
    }

    parse_tools_result(result, tools, error);
    if (result) {
        json_object_put(result);
    }
    return tools;
}

McpToolCallResult call_mcp_tool(const model::McpServerConfig& server,
                                const std::string& tool_name,
                                const std::string& arguments_json) {
    McpToolCallResult outcome;
    if (server.endpoint.empty()) {
        outcome.output = "MCP 地址或命令为空";
        return outcome;
    }
    json_object* arguments = parse_json(arguments_json.empty() ? "{}" : arguments_json);
    if (!arguments || !json_object_is_type(arguments, json_type_object)) {
        if (arguments) {
            json_object_put(arguments);
        }
        arguments = json_object_new_object();
    }
    json_object* params = json_object_new_object();
    json_object_object_add(params, "name", json_object_new_string(tool_name.c_str()));
    json_object_object_add(params, "arguments", arguments);

    std::string error;
    json_object* result = nullptr;
    if (server.transport == "stdio") {
        StdioProcess process;
        if (!process.start(server, error)) {
            outcome.output = error;
            return outcome;
        }
        if (!process.initialize(error)) {
            outcome.output = error;
            return outcome;
        }
        if (!process.request("tools/call", params, result, error)) {
            outcome.output = error;
            return outcome;
        }
    }
    else {
        std::string session_id;
        if (!http_initialize(server, session_id, error)) {
            outcome.output = error;
            return outcome;
        }
        if (!http_request(server, session_id, "tools/call", params, result, error)) {
            outcome.output = error;
            return outcome;
        }
    }

    outcome.output = format_call_result(result, outcome.ok);
    if (result) {
        json_object_put(result);
    }
    return outcome;
}

} // namespace net
