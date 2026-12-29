/*
 * Claude Zero
 *
 * SPDX-License-Identifier: MIT
 */

#include "claude_code_client.h"

#include "claude_config_store.h"
#include "logger.h"
#include "mcp_store.h"

#include <json-c/json.h>

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <csignal>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <filesystem>
#include <poll.h>
#include <sstream>
#include <string>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <thread>
#include <unistd.h>
#include <unordered_set>
#include <vector>

extern char** environ;

namespace net {
namespace {

using Clock = std::chrono::steady_clock;

std::string env_value(const char* name) {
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

bool json_bool_value(json_object* obj, const char* key, bool fallback = false) {
    json_object* field = nullptr;
    if (!obj || !json_object_object_get_ex(obj, key, &field)) {
        return fallback;
    }
    return json_object_get_boolean(field) != 0;
}

json_object* parse_json_object(const std::string& text) {
    if (text.empty()) {
        return nullptr;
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
        return nullptr;
    }
    return root;
}

bool is_executable_file(const std::filesystem::path& path) {
    return !path.empty() && ::access(path.c_str(), X_OK) == 0 &&
           std::filesystem::is_regular_file(path);
}

std::string resolve_executable(const std::string& override_path) {
    if (!override_path.empty()) {
        const std::filesystem::path candidate(override_path);
        if (candidate.has_parent_path()) {
            return is_executable_file(candidate) ? candidate.string() : std::string();
        }
        // Bare command name: fall through to PATH lookup below.
    }

    const auto search = [](const std::string& command, const std::string& path_value) {
        std::stringstream stream(path_value);
        std::string dir;
        while (std::getline(stream, dir, ':')) {
            if (dir.empty()) {
                continue;
            }
            const auto candidate = std::filesystem::path(dir) / command;
            if (is_executable_file(candidate)) {
                return candidate.string();
            }
        }
        return std::string();
    };

    const std::string command = override_path.empty() ? "claude" : override_path;
    if (const auto found = search(command, env_value("PATH")); !found.empty()) {
        return found;
    }

    const auto home = std::filesystem::path(storage::claude_home_directory());
    const std::vector<std::filesystem::path> fallbacks = {
        home / ".local" / "bin" / "claude",
        std::filesystem::path("/usr/local/bin/claude"),
        std::filesystem::path("/usr/bin/claude"),
        std::filesystem::path("/bin/claude"),
    };
    for (const auto& candidate : fallbacks) {
        if (is_executable_file(candidate)) {
            return candidate.string();
        }
    }
    return {};
}

std::vector<std::string> build_child_env(const model::ClaudeCodeConfig& config) {
    const std::string home = storage::claude_home_directory();
    static const std::vector<std::string> managed = {
        "HOME",
        "PATH",
        "CLAUDE_CONFIG_DIR",
        "ANTHROPIC_BASE_URL",
        "ANTHROPIC_AUTH_TOKEN",
        "ANTHROPIC_API_KEY",
        "ANTHROPIC_MODEL",
        "CLAUDE_CODE_DISABLE_NONESSENTIAL_TRAFFIC",
        "DISABLE_AUTOUPDATER",
    };

    std::vector<std::string> env;
    std::string inherited_path;
    for (char** item = environ; item && *item; ++item) {
        const std::string entry(*item);
        const auto eq = entry.find('=');
        if (eq == std::string::npos) {
            continue;
        }
        const auto key = entry.substr(0, eq);
        if (std::find(managed.begin(), managed.end(), key) != managed.end()) {
            if (key == "PATH") {
                inherited_path = entry.substr(eq + 1);
            }
            continue;
        }
        env.push_back(entry);
    }

    std::string path = home + "/.local/bin";
    if (!inherited_path.empty()) {
        path += ":" + inherited_path;
    }
    if (path.find("/usr/local/bin") == std::string::npos) {
        path += ":/usr/local/bin";
    }
    if (path.find("/usr/bin") == std::string::npos) {
        path += ":/usr/bin:/bin";
    }
    env.push_back("HOME=" + home);
    env.push_back("PATH=" + path);
    if (!config.base_url.empty()) {
        env.push_back("ANTHROPIC_BASE_URL=" + config.base_url);
    }
    if (!config.auth_token.empty()) {
        env.push_back("ANTHROPIC_AUTH_TOKEN=" + config.auth_token);
    }
    if (!config.model.empty()) {
        env.push_back("ANTHROPIC_MODEL=" + config.model);
    }
    env.push_back("CLAUDE_CODE_DISABLE_NONESSENTIAL_TRAFFIC=1");
    env.push_back("DISABLE_AUTOUPDATER=1");
    return env;
}

std::vector<char*> to_c_argv(const std::vector<std::string>& values) {
    std::vector<char*> result;
    result.reserve(values.size() + 1);
    for (const auto& value : values) {
        result.push_back(const_cast<char*>(value.c_str()));
    }
    result.push_back(nullptr);
    return result;
}

struct SpawnedProcess {
    pid_t pid{-1};
    int stdin_fd{-1};
    int stdout_fd{-1};
    int stderr_fd{-1};
};

void close_fd(int& fd) {
    if (fd >= 0) {
        ::close(fd);
        fd = -1;
    }
}

bool write_all(int fd, const std::string& data) {
    if (fd < 0) {
        return false;
    }
    std::size_t offset = 0;
    while (offset < data.size()) {
        const auto written = ::write(fd, data.data() + offset, data.size() - offset);
        if (written < 0) {
            if (errno == EINTR) {
                continue;
            }
            return false;
        }
        offset += static_cast<std::size_t>(written);
    }
    return true;
}

void terminate_process(SpawnedProcess& process) {
    close_fd(process.stdin_fd);
    if (process.pid > 0) {
        ::kill(-process.pid, SIGTERM);
        bool exited = false;
        for (int i = 0; i < 20; ++i) {
            int status = 0;
            const auto waited = ::waitpid(process.pid, &status, WNOHANG);
            if (waited == process.pid || waited < 0) {
                exited = true;
                break;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(25));
        }
        if (!exited) {
            ::kill(-process.pid, SIGKILL);
            int status = 0;
            ::waitpid(process.pid, &status, 0);
        }
    }
    close_fd(process.stdout_fd);
    close_fd(process.stderr_fd);
    process.pid = -1;
}

bool spawn_process(const std::string& executable,
                   const std::vector<std::string>& args,
                   const std::vector<std::string>& env_strings,
                   const std::string& working_directory,
                   SpawnedProcess& process,
                   std::string& error) {
    int in_pipe[2] = {-1, -1};
    int out_pipe[2] = {-1, -1};
    int err_pipe[2] = {-1, -1};
    if (::pipe(in_pipe) != 0 || ::pipe(out_pipe) != 0 || ::pipe(err_pipe) != 0) {
        error = "无法创建管道";
        close_fd(in_pipe[0]);
        close_fd(in_pipe[1]);
        close_fd(out_pipe[0]);
        close_fd(out_pipe[1]);
        close_fd(err_pipe[0]);
        close_fd(err_pipe[1]);
        return false;
    }

    std::vector<std::string> argv_strings;
    argv_strings.push_back(executable);
    argv_strings.insert(argv_strings.end(), args.begin(), args.end());
    auto argv = to_c_argv(argv_strings);
    auto envp = to_c_argv(env_strings);

    const pid_t pid = ::fork();
    if (pid < 0) {
        error = "无法启动 Claude Code 进程";
        close_fd(in_pipe[0]);
        close_fd(in_pipe[1]);
        close_fd(out_pipe[0]);
        close_fd(out_pipe[1]);
        close_fd(err_pipe[0]);
        close_fd(err_pipe[1]);
        return false;
    }
    if (pid == 0) {
        ::setpgid(0, 0);
        ::dup2(in_pipe[0], STDIN_FILENO);
        ::dup2(out_pipe[1], STDOUT_FILENO);
        ::dup2(err_pipe[1], STDERR_FILENO);
        ::close(in_pipe[0]);
        ::close(in_pipe[1]);
        ::close(out_pipe[0]);
        ::close(out_pipe[1]);
        ::close(err_pipe[0]);
        ::close(err_pipe[1]);
        if (!working_directory.empty()) {
            if (::chdir(working_directory.c_str()) != 0) {
                _exit(126);
            }
        }
        ::execve(executable.c_str(), argv.data(), envp.data());
        _exit(127);
    }

    ::close(in_pipe[0]);
    ::close(out_pipe[1]);
    ::close(err_pipe[1]);
    process.pid = pid;
    process.stdin_fd = in_pipe[1];
    process.stdout_fd = out_pipe[0];
    process.stderr_fd = err_pipe[0];
    return true;
}

std::string read_some(int fd) {
    char buffer[4096];
    const auto count = ::read(fd, buffer, sizeof(buffer));
    if (count <= 0) {
        return {};
    }
    return std::string(buffer, static_cast<std::size_t>(count));
}

void ignore_sigpipe_once() {
    static const bool done = []() {
        ::signal(SIGPIPE, SIG_IGN);
        return true;
    }();
    (void)done;
}

void emit_error(ClaudeCodeCallbacks& callbacks, const std::string& message) {
    if (callbacks.on_error) {
        callbacks.on_error(message);
    }
}

std::string control_response_json(const std::string& request_id,
                                  bool allowed,
                                  json_object* input) {
    json_object* root = json_object_new_object();
    json_object_object_add(root, "type", json_object_new_string("control_response"));
    json_object* response = json_object_new_object();
    json_object_object_add(response, "subtype", json_object_new_string("success"));
    json_object_object_add(response, "request_id", json_object_new_string(request_id.c_str()));
    json_object* body = json_object_new_object();
    if (allowed) {
        json_object_object_add(body, "behavior", json_object_new_string("allow"));
        json_object* updated = input ? json_object_get(input) : json_object_new_object();
        json_object_object_add(body, "updatedInput", updated);
    }
    else {
        json_object_object_add(body, "behavior", json_object_new_string("deny"));
        json_object_object_add(body, "message", json_object_new_string("用户拒绝了该工具调用"));
    }
    json_object_object_add(response, "response", body);
    json_object_object_add(root, "response", response);
    const char* text = json_object_to_json_string_ext(root, JSON_C_TO_STRING_PLAIN);
    std::string result = std::string(text ? text : "{}") + "\n";
    json_object_put(root);
    return result;
}

std::string user_message_json(const std::string& prompt) {
    json_object* root = json_object_new_object();
    json_object_object_add(root, "type", json_object_new_string("user"));
    json_object* message = json_object_new_object();
    json_object_object_add(message, "role", json_object_new_string("user"));
    json_object_object_add(message, "content", json_object_new_string(prompt.c_str()));
    json_object_object_add(root, "message", message);
    json_object_object_add(root, "parent_tool_use_id", json_object_new_null());
    json_object_object_add(root, "session_id", json_object_new_string(""));
    const char* text = json_object_to_json_string_ext(root, JSON_C_TO_STRING_PLAIN);
    std::string result = std::string(text ? text : "{}") + "\n";
    json_object_put(root);
    return result;
}

} // namespace

ClaudeCodeProbe probe_claude_code(const std::string& executable_override) {
    ignore_sigpipe_once();
    ClaudeCodeProbe probe;
    probe.executable = resolve_executable(executable_override);
    if (probe.executable.empty()) {
        probe.error = "未找到 claude 命令，请先按官方 apt 源安装 claude-code";
        return probe;
    }

    model::ClaudeCodeConfig empty_config;
    auto env_strings = build_child_env(empty_config);
    SpawnedProcess process;
    std::string spawn_error;
    if (!spawn_process(probe.executable,
                       {"--version"},
                       env_strings,
                       "",
                       process,
                       spawn_error)) {
        probe.error = spawn_error;
        return probe;
    }
    close_fd(process.stdin_fd);

    std::string output;
    std::string err_output;
    bool timed_out = false;
    const auto deadline = Clock::now() + std::chrono::seconds(5);
    while (process.stdout_fd >= 0 || process.stderr_fd >= 0) {
        if (Clock::now() >= deadline) {
            timed_out = true;
            break;
        }
        struct pollfd fds[2];
        int count = 0;
        if (process.stdout_fd >= 0) {
            fds[count].fd = process.stdout_fd;
            fds[count].events = POLLIN;
            fds[count].revents = 0;
            ++count;
        }
        if (process.stderr_fd >= 0) {
            fds[count].fd = process.stderr_fd;
            fds[count].events = POLLIN;
            fds[count].revents = 0;
            ++count;
        }
        const int ready = ::poll(fds, count, 100);
        if (ready < 0 && errno != EINTR) {
            break;
        }
        if (ready > 0) {
            for (int i = 0; i < count; ++i) {
                if ((fds[i].revents & (POLLIN | POLLHUP | POLLERR)) == 0) {
                    continue;
                }
                const std::string chunk = read_some(fds[i].fd);
                if (chunk.empty()) {
                    if (fds[i].fd == process.stdout_fd) {
                        close_fd(process.stdout_fd);
                    }
                    else {
                        close_fd(process.stderr_fd);
                    }
                    continue;
                }
                if (fds[i].fd == process.stdout_fd && output.size() < 512) {
                    output += chunk;
                }
                else if (fds[i].fd == process.stderr_fd && err_output.size() < 512) {
                    err_output += chunk;
                }
            }
        }
    }

    int status = 0;
    if (timed_out) {
        ::kill(-process.pid, SIGKILL);
        ::waitpid(process.pid, &status, 0);
    }
    else {
        ::waitpid(process.pid, &status, 0);
    }
    close_fd(process.stdout_fd);
    close_fd(process.stderr_fd);
    process.pid = -1;

    std::string line = output;
    const auto newline = line.find('\n');
    if (newline != std::string::npos) {
        line = line.substr(0, newline);
    }
    if (timed_out) {
        probe.error = "检测 Claude Code 超时";
        return probe;
    }
    if (!WIFEXITED(status) || WEXITSTATUS(status) != 0 || line.empty()) {
        probe.error = err_output.empty() ? "claude --version 执行失败" : err_output;
        return probe;
    }
    probe.ok = true;
    probe.version = line;
    return probe;
}

ClaudeCodeRunResult run_claude_code(const model::ClaudeCodeConfig& config,
                                    const std::string& prompt,
                                    const std::string& resume_session_id,
                                    const std::atomic<bool>& cancel,
                                    ClaudeCodeCallbacks callbacks,
                                    int timeout_seconds) {
    ignore_sigpipe_once();
    ClaudeCodeRunResult result;

    const std::string executable = resolve_executable(config.executable);
    if (executable.empty()) {
        result.error = "未找到 claude 命令，请先按官方 apt 源安装 claude-code";
        emit_error(callbacks, result.error);
        if (callbacks.on_done) {
            callbacks.on_done();
        }
        return result;
    }

    std::string workspace =
        config.workspace.empty() ? storage::default_claude_workspace() : config.workspace;
    std::error_code ec;
    std::filesystem::create_directories(workspace, ec);
    if (ec) {
        result.error = "无法访问工作区目录：" + workspace;
        emit_error(callbacks, result.error);
        if (callbacks.on_done) {
            callbacks.on_done();
        }
        return result;
    }

    std::vector<std::string> args = {
        "--print",
        "--input-format",
        "stream-json",
        "--output-format",
        "stream-json",
        "--verbose",
        "--include-partial-messages",
        "--permission-prompt-tool",
        "stdio",
    };
    if (!resume_session_id.empty()) {
        args.push_back("--resume");
        args.push_back(resume_session_id);
    }
    if (!config.model.empty()) {
        args.push_back("--model");
        args.push_back(config.model);
    }
    const auto mcp_servers = storage::load_mcp_servers();
    const bool has_enabled_mcp =
        std::any_of(mcp_servers.begin(), mcp_servers.end(), [](const auto& server) {
            return server.enabled && !server.endpoint.empty();
        });
    if (has_enabled_mcp) {
        args.push_back("--mcp-config");
        args.push_back(storage::claude_mcp_config_path());
    }

    auto env_strings = build_child_env(config);
    SpawnedProcess process;
    std::string spawn_error;
    if (!spawn_process(executable, args, env_strings, workspace, process, spawn_error)) {
        result.error = spawn_error;
        emit_error(callbacks, result.error);
        if (callbacks.on_done) {
            callbacks.on_done();
        }
        return result;
    }

    if (!write_all(process.stdin_fd, user_message_json(prompt))) {
        terminate_process(process);
        result.error = "无法向 Claude Code 发送消息";
        emit_error(callbacks, result.error);
        if (callbacks.on_done) {
            callbacks.on_done();
        }
        return result;
    }

    const auto deadline = Clock::now() + std::chrono::seconds(std::max(10, timeout_seconds));
    std::string stdout_buffer;
    std::string stderr_tail;
    std::string session_id;
    std::unordered_set<std::string> streamed_message_ids;
    bool saw_text = false;
    bool result_received = false;
    bool result_error = false;
    std::string result_error_text;
    bool cancelled = false;
    bool timed_out = false;

    const auto handle_line = [&](const std::string& raw_line) {
        std::string line = raw_line;
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        if (line.empty()) {
            return;
        }
        json_object* root = parse_json_object(line);
        if (!root) {
            return;
        }
        const auto type = json_string(root, "type");
        if (type == "system") {
            if (json_string(root, "subtype") == "init") {
                const auto init_session = json_string(root, "session_id");
                if (!init_session.empty()) {
                    session_id = init_session;
                }
            }
        }
        else if (type == "stream_event") {
            json_object* event = nullptr;
            if (json_object_object_get_ex(root, "event", &event) &&
                json_object_is_type(event, json_type_object)) {
                const auto event_type = json_string(event, "type");
                if (event_type == "message_start") {
                    json_object* message = nullptr;
                    if (json_object_object_get_ex(event, "message", &message)) {
                        const auto id = json_string(message, "id");
                        if (!id.empty()) {
                            streamed_message_ids.insert(id);
                        }
                    }
                }
                else if (event_type == "content_block_delta") {
                    json_object* delta = nullptr;
                    if (json_object_object_get_ex(event, "delta", &delta)) {
                        const auto delta_type = json_string(delta, "type");
                        if (delta_type == "text_delta") {
                            const auto text = json_string(delta, "text");
                            if (!text.empty()) {
                                saw_text = true;
                                if (callbacks.on_text_delta) {
                                    callbacks.on_text_delta(text);
                                }
                            }
                        }
                        else if (delta_type == "thinking_delta") {
                            const auto thinking = json_string(delta, "thinking");
                            if (!thinking.empty() && callbacks.on_reasoning_delta) {
                                callbacks.on_reasoning_delta(thinking);
                            }
                        }
                    }
                }
            }
        }
        else if (type == "assistant") {
            json_object* message = nullptr;
            if (json_object_object_get_ex(root, "message", &message) &&
                json_object_is_type(message, json_type_object)) {
                const auto id = json_string(message, "id");
                if (!id.empty() && streamed_message_ids.count(id) == 0) {
                    json_object* content = nullptr;
                    if (json_object_object_get_ex(message, "content", &content) &&
                        json_object_is_type(content, json_type_array)) {
                        const auto count = json_object_array_length(content);
                        for (std::size_t i = 0; i < count; ++i) {
                            json_object* block = json_object_array_get_idx(content, i);
                            const auto block_type = json_string(block, "type");
                            if (block_type == "text") {
                                const auto text = json_string(block, "text");
                                if (!text.empty()) {
                                    saw_text = true;
                                    if (callbacks.on_text_delta) {
                                        callbacks.on_text_delta(text);
                                    }
                                }
                            }
                            else if (block_type == "thinking") {
                                const auto thinking = json_string(block, "thinking");
                                if (!thinking.empty() && callbacks.on_reasoning_delta) {
                                    callbacks.on_reasoning_delta(thinking);
                                }
                            }
                        }
                    }
                }
            }
        }
        else if (type == "control_request") {
            json_object* request = nullptr;
            if (json_object_object_get_ex(root, "request", &request) &&
                json_object_is_type(request, json_type_object)) {
                const auto subtype = json_string(request, "subtype");
                if (subtype == "can_use_tool") {
                    const auto request_id = json_string(root, "request_id");
                    const auto tool_name = json_string(request, "tool_name");
                    json_object* input = nullptr;
                    if (!json_object_object_get_ex(request, "input", &input)) {
                        input = nullptr;
                    }
                    const char* input_text = input
                                                 ? json_object_to_json_string_ext(
                                                       input, JSON_C_TO_STRING_PLAIN)
                                                 : "{}";
                    const std::string input_json = input_text ? input_text : "{}";
                    bool allowed = false;
                    bool allow_session = false;
                    if (callbacks.on_permission_request) {
                        allowed = callbacks.on_permission_request(
                            request_id, tool_name, input_json, allow_session);
                    }
                    if (!cancel.load()) {
                        write_all(process.stdin_fd,
                                  control_response_json(request_id, allowed, input));
                    }
                    LOG_INFO("claude tool permission: tool={} allowed={}", tool_name, allowed);
                }
            }
        }
        else if (type == "result") {
            result_received = true;
            result_error = json_bool_value(root, "is_error", false);
            const auto event_session = json_string(root, "session_id");
            if (!event_session.empty()) {
                session_id = event_session;
            }
            const auto result_text = json_string(root, "result");
            if (result_error) {
                result_error_text =
                    result_text.empty() ? "Claude Code 返回错误" : result_text;
            }
            else if (!saw_text && !result_text.empty()) {
                saw_text = true;
                if (callbacks.on_text_delta) {
                    callbacks.on_text_delta(result_text);
                }
            }
        }
        json_object_put(root);
    };

    while (true) {
        if (cancel.load()) {
            cancelled = true;
            break;
        }
        if (Clock::now() >= deadline) {
            timed_out = true;
            break;
        }
        struct pollfd fds[2];
        int count = 0;
        if (process.stdout_fd >= 0) {
            fds[count].fd = process.stdout_fd;
            fds[count].events = POLLIN;
            fds[count].revents = 0;
            ++count;
        }
        if (process.stderr_fd >= 0) {
            fds[count].fd = process.stderr_fd;
            fds[count].events = POLLIN;
            fds[count].revents = 0;
            ++count;
        }
        if (count == 0) {
            break;
        }
        const int ready = ::poll(fds, count, 100);
        if (ready < 0 && errno != EINTR) {
            break;
        }
        if (ready <= 0) {
            continue;
        }
        for (int i = 0; i < count; ++i) {
            if ((fds[i].revents & (POLLIN | POLLHUP | POLLERR)) == 0) {
                continue;
            }
            const std::string chunk = read_some(fds[i].fd);
            if (chunk.empty()) {
                if (fds[i].fd == process.stdout_fd) {
                    close_fd(process.stdout_fd);
                }
                else {
                    close_fd(process.stderr_fd);
                }
                continue;
            }
            if (fds[i].fd == process.stderr_fd) {
                if (stderr_tail.size() < 4096) {
                    stderr_tail += chunk;
                }
                continue;
            }
            stdout_buffer += chunk;
            std::size_t newline = 0;
            while ((newline = stdout_buffer.find('\n')) != std::string::npos) {
                const std::string line = stdout_buffer.substr(0, newline);
                stdout_buffer.erase(0, newline + 1);
                handle_line(line);
                if (result_received) {
                    break;
                }
            }
            if (result_received) {
                break;
            }
        }
        if (result_received) {
            break;
        }
        if (process.stdout_fd < 0 && process.stderr_fd < 0) {
            break;
        }
    }

    if (!stdout_buffer.empty() && !result_received) {
        handle_line(stdout_buffer);
        stdout_buffer.clear();
    }

    terminate_process(process);

    if (cancelled) {
        result.error = "已中断";
    }
    else if (timed_out) {
        result.error = "Claude Code 运行超时";
    }
    else if (result_error) {
        result.error = result_error_text;
    }
    else if (!result_received) {
        std::string detail = stderr_tail;
        while (!detail.empty() && (detail.back() == '\n' || detail.back() == '\r')) {
            detail.pop_back();
        }
        result.error = detail.empty() ? "Claude Code 未返回结果" : ("Claude Code 运行失败：" + detail);
    }

    if (!result.error.empty()) {
        emit_error(callbacks, result.error);
    }
    else {
        result.ok = true;
        result.session_id = session_id;
        if (callbacks.on_session_id && !session_id.empty()) {
            callbacks.on_session_id(session_id);
        }
    }
    if (callbacks.on_done) {
        callbacks.on_done();
    }
    return result;
}

} // namespace net
