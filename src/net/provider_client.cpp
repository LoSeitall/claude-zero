/*
 * Claude Zero
 *
 * SPDX-License-Identifier: MIT
 */

#include "provider_client.h"

#include "agent_tools.h"
#include "logger.h"

#include <curl/curl.h>
#include <json-c/json.h>

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdio>
#include <map>
#include <mutex>
#include <sstream>
#include <thread>

namespace net {
namespace {

json_object* parse_json(const std::string& text);

bool is_anthropic(const model::ProviderProfile& provider) {
    return provider.protocol == "anthropic_messages";
}

std::string trim(std::string value) {
    auto not_space = [](unsigned char ch) { return !std::isspace(ch); };
    value.erase(value.begin(),
                std::find_if(value.begin(), value.end(), not_space));
    value.erase(std::find_if(value.rbegin(), value.rend(), not_space).base(), value.end());
    return value;
}

bool ends_with(const std::string& text, const std::string& suffix) {
    return text.size() >= suffix.size() &&
           text.compare(text.size() - suffix.size(), suffix.size(), suffix) == 0;
}

void ensure_curl_initialized() {
    static std::once_flag once;
    std::call_once(once, []() { curl_global_init(CURL_GLOBAL_DEFAULT); });
}

std::string build_anthropic_body(const model::ProviderProfile& provider,
                                 const std::vector<ChatMessage>& messages,
                                 bool stream,
                                 int max_tokens,
                                 bool enable_tools = false,
                                 const std::vector<ToolDefinition>& tools = {}) {
    json_object* root = json_object_new_object();
    json_object_object_add(root, "model", json_object_new_string(provider.model.c_str()));
    json_object_object_add(root, "max_tokens", json_object_new_int(max_tokens));
    json_object_object_add(root, "stream", json_object_new_boolean(stream));

    json_object* array = json_object_new_array();
    for (std::size_t i = 0; i < messages.size(); ++i) {
        const auto& message = messages[i];
        if (message.role == "tool") {
            // Merge consecutive tool results into a single user message with content blocks.
            json_object* item = json_object_new_object();
            json_object_object_add(item, "role", json_object_new_string("user"));
            json_object* content = json_object_new_array();
            std::size_t j = i;
            for (; j < messages.size() && messages[j].role == "tool"; ++j) {
                json_object* block = json_object_new_object();
                json_object_object_add(block, "type", json_object_new_string("tool_result"));
                json_object_object_add(block,
                                       "tool_use_id",
                                       json_object_new_string(messages[j].tool_call_id.c_str()));
                json_object_object_add(block,
                                       "content",
                                       json_object_new_string(messages[j].content.c_str()));
                json_object_array_add(content, block);
            }
            i = j - 1;
            json_object_object_add(item, "content", content);
            json_object_array_add(array, item);
            continue;
        }

        json_object* item = json_object_new_object();
        json_object_object_add(item, "role", json_object_new_string(message.role.c_str()));
        if (message.role == "assistant" && !message.tool_calls.empty()) {
            json_object* content = json_object_new_array();
            if (!message.content.empty()) {
                json_object* text = json_object_new_object();
                json_object_object_add(text, "type", json_object_new_string("text"));
                json_object_object_add(text,
                                       "text",
                                       json_object_new_string(message.content.c_str()));
                json_object_array_add(content, text);
            }
            for (const auto& call : message.tool_calls) {
                json_object* block = json_object_new_object();
                json_object_object_add(block, "type", json_object_new_string("tool_use"));
                json_object_object_add(block, "id", json_object_new_string(call.id.c_str()));
                json_object_object_add(block, "name", json_object_new_string(call.name.c_str()));
                json_object* input = parse_json(call.arguments);
                if (!input || !json_object_is_type(input, json_type_object)) {
                    if (input) {
                        json_object_put(input);
                    }
                    input = json_object_new_object();
                }
                json_object_object_add(block, "input", input);
                json_object_array_add(content, block);
            }
            json_object_object_add(item, "content", content);
        }
        else {
            json_object_object_add(item, "content", json_object_new_string(message.content.c_str()));
        }
        json_object_array_add(array, item);
    }
    json_object_object_add(root, "messages", array);

    if (enable_tools && provider.supports_tools) {
        const auto& active_tools = tools.empty() ? default_tools() : tools;
        json_object* tools_json = parse_json(anthropic_tools_json(active_tools));
        if (tools_json) {
            json_object_object_add(root, "tools", tools_json);
        }
    }

    const char* text = json_object_to_json_string_ext(root, JSON_C_TO_STRING_PLAIN);
    std::string body = text ? text : "{}";
    json_object_put(root);
    return body;
}

std::string build_openai_body(const model::ProviderProfile& provider,
                              const std::vector<ChatMessage>& messages,
                              bool stream,
                              int max_tokens,
                              bool enable_tools = false,
                              const std::vector<ToolDefinition>& tools = {}) {
    json_object* root = json_object_new_object();
    json_object_object_add(root, "model", json_object_new_string(provider.model.c_str()));
    json_object_object_add(root, "max_tokens", json_object_new_int(max_tokens));
    json_object_object_add(root, "stream", json_object_new_boolean(stream));

    json_object* array = json_object_new_array();
    for (const auto& message : messages) {
        json_object* item = json_object_new_object();
        if (message.role == "tool") {
            json_object_object_add(item, "role", json_object_new_string("tool"));
            json_object_object_add(item,
                                   "tool_call_id",
                                   json_object_new_string(message.tool_call_id.c_str()));
            json_object_object_add(item,
                                   "content",
                                   json_object_new_string(message.content.c_str()));
        }
        else if (message.role == "assistant" && !message.tool_calls.empty()) {
            json_object_object_add(item, "role", json_object_new_string("assistant"));
            json_object_object_add(item, "content", json_object_new_string(message.content.c_str()));
            json_object* calls = json_object_new_array();
            for (const auto& call : message.tool_calls) {
                json_object* call_obj = json_object_new_object();
                json_object_object_add(call_obj, "id", json_object_new_string(call.id.c_str()));
                json_object_object_add(call_obj, "type", json_object_new_string("function"));
                json_object* function = json_object_new_object();
                json_object_object_add(function, "name", json_object_new_string(call.name.c_str()));
                json_object_object_add(function,
                                       "arguments",
                                       json_object_new_string(call.arguments.c_str()));
                json_object_object_add(call_obj, "function", function);
                json_object_array_add(calls, call_obj);
            }
            json_object_object_add(item, "tool_calls", calls);
        }
        else {
            json_object_object_add(item, "role", json_object_new_string(message.role.c_str()));
            json_object_object_add(item, "content", json_object_new_string(message.content.c_str()));
        }
        json_object_array_add(array, item);
    }
    json_object_object_add(root, "messages", array);

    if (enable_tools && provider.supports_tools) {
        const auto& active_tools = tools.empty() ? default_tools() : tools;
        json_object* tools_json = parse_json(openai_tools_json(active_tools));
        if (tools_json) {
            json_object_object_add(root, "tools", tools_json);
        }
    }

    const char* text = json_object_to_json_string_ext(root, JSON_C_TO_STRING_PLAIN);
    std::string body = text ? text : "{}";
    json_object_put(root);
    return body;
}

struct curl_slist* build_headers(const model::ProviderProfile& provider, bool stream = true) {
    struct curl_slist* headers = nullptr;
    headers = curl_slist_append(headers, "Content-Type: application/json");
    headers = curl_slist_append(headers,
                                stream ? "Accept: text/event-stream" : "Accept: application/json");

    const bool use_bearer =
        provider.auth_type == "bearer" ||
        (provider.protocol == "openai_chat" && provider.auth_type == "x-api-key");
    if (use_bearer) {
        const auto value = "Authorization: Bearer " + provider.api_key;
        headers = curl_slist_append(headers, value.c_str());
    }
    else {
        const auto key_header = "x-api-key: " + provider.api_key;
        headers = curl_slist_append(headers, key_header.c_str());
    }
    if (is_anthropic(provider)) {
        headers = curl_slist_append(headers, "anthropic-version: 2023-06-01");
    }
    return headers;
}

CURL* make_easy(const model::ProviderProfile& provider,
                const std::string& url,
                const std::string& body,
                struct curl_slist* headers,
                long timeout_seconds) {
    CURL* curl = curl_easy_init();
    if (!curl) {
        return nullptr;
    }
    curl_easy_setopt(curl, CURLOPT_URL, url.c_str());
    curl_easy_setopt(curl, CURLOPT_POST, 1L);
    curl_easy_setopt(curl, CURLOPT_POSTFIELDS, body.c_str());
    curl_easy_setopt(curl, CURLOPT_POSTFIELDSIZE, static_cast<long>(body.size()));
    curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headers);
    curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 15L);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, timeout_seconds > 0 ? timeout_seconds : 120L);
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(curl, CURLOPT_USERAGENT, "claude-zero/0.1");
    return curl;
}

json_object* parse_json(const std::string& text) {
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

std::string json_string(json_object* obj, const char* key) {
    json_object* field = nullptr;
    if (!obj || !json_object_object_get_ex(obj, key, &field)) {
        return {};
    }
    const char* value = json_object_get_string(field);
    return value ? std::string(value) : std::string();
}

struct StreamContext {
    const model::ProviderProfile* provider{nullptr};
    StreamCallbacks callbacks;
    const std::atomic<bool>* cancel{nullptr};
    std::string buffer;
    bool seen_done{false};
    bool failed{false};
    bool emitted{false};
    std::string error_message;
    std::map<int, ToolCall> tool_calls;
    std::map<int, bool> tool_started;
    std::map<int, bool> tool_ended;
};

int json_int(json_object* obj, const char* key, int fallback) {
    json_object* field = nullptr;
    if (!obj || !json_object_object_get_ex(obj, key, &field)) {
        return fallback;
    }
    return json_object_get_int(field);
}

void start_tool_call(StreamContext& ctx, int index, const ToolCall& call) {
    if (ctx.tool_started[index]) {
        return;
    }
    ctx.tool_started[index] = true;
    ctx.emitted = true;
    if (ctx.callbacks.on_tool_call_start) {
        ctx.callbacks.on_tool_call_start(index, call.id, call.name);
    }
}

void end_tool_call(StreamContext& ctx, int index) {
    if (ctx.tool_ended[index]) {
        return;
    }
    auto it = ctx.tool_calls.find(index);
    if (it == ctx.tool_calls.end()) {
        return;
    }
    ctx.tool_ended[index] = true;
    start_tool_call(ctx, index, it->second);
    if (it->second.arguments.empty()) {
        it->second.arguments = "{}";
    }
    if (ctx.callbacks.on_tool_call_end) {
        ctx.callbacks.on_tool_call_end(index,
                                       it->second.id,
                                       it->second.name,
                                       it->second.arguments);
    }
}

void flush_tool_calls(StreamContext& ctx) {
    for (const auto& entry : ctx.tool_calls) {
        end_tool_call(ctx, entry.first);
    }
}

void dispatch_anthropic_event(StreamContext& ctx, const std::string& data) {
    json_object* root = parse_json(data);
    if (!root) {
        return;
    }
    const auto type = json_string(root, "type");
    if (type == "content_block_start") {
        json_object* block = nullptr;
        if (json_object_object_get_ex(root, "content_block", &block)) {
            if (json_string(block, "type") == "tool_use") {
                const int index = json_int(root, "index", 0);
                ToolCall call;
                call.id = json_string(block, "id");
                call.name = json_string(block, "name");
                ctx.tool_calls[index] = call;
                start_tool_call(ctx, index, call);
            }
        }
    }
    else if (type == "content_block_delta") {
        json_object* delta = nullptr;
        if (json_object_object_get_ex(root, "delta", &delta)) {
            const auto delta_type = json_string(delta, "type");
            if (delta_type == "text_delta") {
                const auto text = json_string(delta, "text");
                if (!text.empty() && ctx.callbacks.on_text_delta) {
                    ctx.emitted = true;
                    ctx.callbacks.on_text_delta(text);
                }
            }
            else if (delta_type == "thinking_delta") {
                const auto thinking = json_string(delta, "thinking");
                if (!thinking.empty() && ctx.callbacks.on_reasoning_delta) {
                    ctx.emitted = true;
                    ctx.callbacks.on_reasoning_delta(thinking);
                }
            }
            else if (delta_type == "input_json_delta") {
                const int index = json_int(root, "index", 0);
                const auto partial = json_string(delta, "partial_json");
                if (!partial.empty()) {
                    auto& call = ctx.tool_calls[index];
                    call.arguments += partial;
                    start_tool_call(ctx, index, call);
                    if (ctx.callbacks.on_tool_call_delta) {
                        ctx.callbacks.on_tool_call_delta(index, partial);
                    }
                }
            }
        }
    }
    else if (type == "content_block_stop") {
        const int index = json_int(root, "index", 0);
        if (ctx.tool_calls.find(index) != ctx.tool_calls.end()) {
            end_tool_call(ctx, index);
        }
    }
    else if (type == "message_stop") {
        flush_tool_calls(ctx);
        ctx.seen_done = true;
    }
    else if (type == "error") {
        json_object* error = nullptr;
        std::string message = "供应商返回错误";
        if (json_object_object_get_ex(root, "error", &error)) {
            const auto detail = json_string(error, "message");
            if (!detail.empty()) {
                message = detail;
            }
        }
        ctx.failed = true;
        ctx.error_message = message;
    }
    json_object_put(root);
}

void dispatch_openai_event(StreamContext& ctx, const std::string& data) {
    if (data == "[DONE]") {
        flush_tool_calls(ctx);
        ctx.seen_done = true;
        return;
    }
    json_object* root = parse_json(data);
    if (!root) {
        return;
    }
    json_object* error = nullptr;
    if (json_object_object_get_ex(root, "error", &error) &&
        json_object_is_type(error, json_type_object)) {
        const auto message = json_string(error, "message");
        ctx.failed = true;
        ctx.error_message = message.empty() ? "供应商返回错误" : message;
        json_object_put(root);
        return;
    }

    json_object* choices = nullptr;
    if (json_object_object_get_ex(root, "choices", &choices) &&
        json_object_is_type(choices, json_type_array) && json_object_array_length(choices) > 0) {
        json_object* choice = json_object_array_get_idx(choices, 0);
        json_object* delta = nullptr;
        if (json_object_object_get_ex(choice, "delta", &delta)) {
            const auto content = json_string(delta, "content");
            if (!content.empty() && ctx.callbacks.on_text_delta) {
                ctx.emitted = true;
                ctx.callbacks.on_text_delta(content);
            }
            const auto reasoning = json_string(delta, "reasoning_content");
            if (!reasoning.empty() && ctx.callbacks.on_reasoning_delta) {
                ctx.emitted = true;
                ctx.callbacks.on_reasoning_delta(reasoning);
            }

            json_object* tool_calls = nullptr;
            if (json_object_object_get_ex(delta, "tool_calls", &tool_calls) &&
                json_object_is_type(tool_calls, json_type_array)) {
                const auto count = json_object_array_length(tool_calls);
                for (std::size_t i = 0; i < count; ++i) {
                    json_object* item = json_object_array_get_idx(tool_calls, i);
                    const int index = json_int(item, "index", static_cast<int>(i));
                    auto& call = ctx.tool_calls[index];
                    const auto id = json_string(item, "id");
                    if (!id.empty()) {
                        call.id = id;
                    }
                    json_object* function = nullptr;
                    if (json_object_object_get_ex(item, "function", &function)) {
                        const auto name = json_string(function, "name");
                        if (!name.empty()) {
                            call.name = name;
                        }
                        const auto arguments = json_string(function, "arguments");
                        if (!arguments.empty()) {
                            call.arguments += arguments;
                            start_tool_call(ctx, index, call);
                            if (ctx.callbacks.on_tool_call_delta) {
                                ctx.callbacks.on_tool_call_delta(index, arguments);
                            }
                        }
                    }
                    start_tool_call(ctx, index, call);
                }
            }
        }
        const auto finish_reason = json_string(choice, "finish_reason");
        if (!finish_reason.empty()) {
            flush_tool_calls(ctx);
            // Some compatible servers omit [DONE]; treat finish_reason as a soft end marker.
            ctx.seen_done = true;
        }
    }
    json_object_put(root);
}

void process_sse_line(StreamContext& ctx, std::string line) {
    if (!line.empty() && line.back() == '\r') {
        line.pop_back();
    }
    if (line.empty()) {
        return;
    }
    if (line.rfind("data:", 0) != 0) {
        // Ignore event:, id:, retry:, comments.
        return;
    }
    std::string data = line.substr(5);
    if (!data.empty() && data.front() == ' ') {
        data.erase(data.begin());
    }
    if (data.empty()) {
        return;
    }
    if (is_anthropic(*ctx.provider)) {
        dispatch_anthropic_event(ctx, data);
    }
    else {
        dispatch_openai_event(ctx, data);
    }
}

size_t stream_write_cb(char* ptr, size_t size, size_t nmemb, void* userdata) {
    auto* ctx = static_cast<StreamContext*>(userdata);
    const auto total = size * nmemb;
    ctx->buffer.append(ptr, total);
    std::size_t pos = 0;
    while (true) {
        const auto newline = ctx->buffer.find('\n', pos);
        if (newline == std::string::npos) {
            break;
        }
        process_sse_line(*ctx, ctx->buffer.substr(pos, newline - pos));
        pos = newline + 1;
    }
    if (pos > 0) {
        ctx->buffer.erase(0, pos);
    }
    if (ctx->failed) {
        return 0; // abort transfer
    }
    return total;
}

int progress_cb(void* userdata, curl_off_t, curl_off_t, curl_off_t, curl_off_t) {
    auto* ctx = static_cast<StreamContext*>(userdata);
    return (ctx && ctx->cancel && ctx->cancel->load()) ? 1 : 0;
}

int cancel_progress_cb(void* userdata, curl_off_t, curl_off_t, curl_off_t, curl_off_t) {
    auto* cancel = static_cast<const std::atomic<bool>*>(userdata);
    return (cancel && cancel->load()) ? 1 : 0;
}

std::string error_for_code(CURLcode code) {
    switch (code) {
        case CURLE_COULDNT_RESOLVE_HOST:
        case CURLE_COULDNT_RESOLVE_PROXY:
            return "DNS 解析失败";
        case CURLE_SSL_CONNECT_ERROR:
        case CURLE_PEER_FAILED_VERIFICATION:
        case CURLE_SSL_CERTPROBLEM:
            return "TLS 握手失败";
        case CURLE_COULDNT_CONNECT:
            return "无法连接服务器";
        case CURLE_OPERATION_TIMEDOUT:
            return "请求超时";
        default:
            return curl_easy_strerror(code);
    }
}

size_t collect_write_cb(char* ptr, size_t size, size_t nmemb, void* userdata) {
    auto* body = static_cast<std::string*>(userdata);
    if (body->size() > 64 * 1024) {
        return 0;
    }
    body->append(ptr, size * nmemb);
    return size * nmemb;
}

std::string snippet(const std::string& text, std::size_t limit = 80) {
    std::string out;
    for (char ch : text) {
        if (ch == '\n' || ch == '\r' || ch == '\t') {
            out.push_back(' ');
        }
        else {
            out.push_back(ch);
        }
        if (out.size() >= limit) {
            out += "...";
            break;
        }
    }
    return trim(out);
}

bool is_retryable_http(long http_code) {
    return http_code == 429 || (http_code >= 500 && http_code <= 599);
}

bool sleep_with_cancel(int milliseconds, const std::atomic<bool>& cancel) {
    constexpr int kSliceMs = 50;
    int remaining = milliseconds;
    while (remaining > 0) {
        if (cancel.load()) {
            return false;
        }
        const int slice = std::min(kSliceMs, remaining);
        std::this_thread::sleep_for(std::chrono::milliseconds(slice));
        remaining -= slice;
    }
    return !cancel.load();
}

std::string response_error_message(json_object* root, const std::string& fallback) {
    if (!root) {
        return fallback;
    }
    json_object* error = nullptr;
    if (json_object_object_get_ex(root, "error", &error)) {
        if (json_object_is_type(error, json_type_object)) {
            const auto message = json_string(error, "message");
            if (!message.empty()) {
                return message;
            }
        }
        else if (const char* text = json_object_get_string(error)) {
            if (text[0] != '\0') {
                return text;
            }
        }
    }
    const auto message = json_string(root, "message");
    return message.empty() ? fallback : message;
}

void request_non_stream(const model::ProviderProfile& provider,
                        const std::vector<ChatMessage>& messages,
                        const std::atomic<bool>& cancel,
                        const StreamCallbacks& callbacks,
                        int timeout_seconds,
                        bool enable_tools,
                        const std::vector<ToolDefinition>& tools) {
    const auto url = resolve_request_url(provider);
    const auto body = is_anthropic(provider)
                          ? build_anthropic_body(provider,
                                                 messages,
                                                 false,
                                                 provider.max_tokens,
                                                 enable_tools,
                                                 tools)
                          : build_openai_body(provider,
                                              messages,
                                              false,
                                              provider.max_tokens,
                                              enable_tools,
                                              tools);
    struct curl_slist* headers = build_headers(provider, false);
    CURL* curl = make_easy(provider,
                           url,
                           body,
                           headers,
                           timeout_seconds > 0 ? timeout_seconds : 120);
    if (!curl) {
        curl_slist_free_all(headers);
        if (callbacks.on_error) {
            callbacks.on_error("无法初始化网络客户端");
        }
        return;
    }

    std::string response;
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, collect_write_cb);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &response);
    curl_easy_setopt(curl, CURLOPT_XFERINFOFUNCTION, cancel_progress_cb);
    curl_easy_setopt(curl, CURLOPT_XFERINFODATA, const_cast<std::atomic<bool>*>(&cancel));
    curl_easy_setopt(curl, CURLOPT_NOPROGRESS, 0L);

    const CURLcode code = curl_easy_perform(curl);
    long http_code = 0;
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &http_code);
    curl_easy_cleanup(curl);
    curl_slist_free_all(headers);

    if (code == CURLE_ABORTED_BY_CALLBACK && cancel.load()) {
        return;
    }
    if (code != CURLE_OK) {
        if (callbacks.on_error) {
            callbacks.on_error(error_for_code(code));
        }
        return;
    }

    json_object* root = parse_json(response);
    if (http_code < 200 || http_code >= 300) {
        auto message = response_error_message(root, snippet(response));
        if (message.empty()) {
            message = "请求失败 (HTTP " + std::to_string(http_code) + ")";
        }
        if (callbacks.on_error) {
            callbacks.on_error(message);
        }
        if (root) {
            json_object_put(root);
        }
        return;
    }
    if (!root) {
        if (callbacks.on_error) {
            callbacks.on_error("响应不是有效 JSON");
        }
        return;
    }

    if (is_anthropic(provider)) {
        json_object* content = nullptr;
        int tool_index = 0;
        if (json_object_object_get_ex(root, "content", &content) &&
            json_object_is_type(content, json_type_array)) {
            const auto count = json_object_array_length(content);
            for (std::size_t i = 0; i < count; ++i) {
                json_object* block = json_object_array_get_idx(content, i);
                const auto type = json_string(block, "type");
                if (type == "text") {
                    const auto text = json_string(block, "text");
                    if (!text.empty() && callbacks.on_text_delta) {
                        callbacks.on_text_delta(text);
                    }
                }
                else if (type == "thinking") {
                    const auto thinking = json_string(block, "thinking");
                    if (!thinking.empty() && callbacks.on_reasoning_delta) {
                        callbacks.on_reasoning_delta(thinking);
                    }
                }
                else if (type == "tool_use") {
                    ToolCall call;
                    call.id = json_string(block, "id");
                    call.name = json_string(block, "name");
                    json_object* input = nullptr;
                    if (json_object_object_get_ex(block, "input", &input)) {
                        const char* text =
                            json_object_to_json_string_ext(input, JSON_C_TO_STRING_PLAIN);
                        call.arguments = text ? text : "{}";
                    }
                    if (call.arguments.empty()) {
                        call.arguments = "{}";
                    }
                    if (callbacks.on_tool_call_start) {
                        callbacks.on_tool_call_start(tool_index, call.id, call.name);
                    }
                    if (callbacks.on_tool_call_delta) {
                        callbacks.on_tool_call_delta(tool_index, call.arguments);
                    }
                    if (callbacks.on_tool_call_end) {
                        callbacks.on_tool_call_end(
                            tool_index, call.id, call.name, call.arguments);
                    }
                    ++tool_index;
                }
            }
        }
    }
    else {
        json_object* choices = nullptr;
        if (json_object_object_get_ex(root, "choices", &choices) &&
            json_object_is_type(choices, json_type_array) &&
            json_object_array_length(choices) > 0) {
            json_object* choice = json_object_array_get_idx(choices, 0);
            json_object* message = nullptr;
            if (json_object_object_get_ex(choice, "message", &message)) {
                const auto text = json_string(message, "content");
                if (!text.empty() && callbacks.on_text_delta) {
                    callbacks.on_text_delta(text);
                }
                const auto reasoning = json_string(message, "reasoning_content");
                if (!reasoning.empty() && callbacks.on_reasoning_delta) {
                    callbacks.on_reasoning_delta(reasoning);
                }
                json_object* tool_calls = nullptr;
                if (json_object_object_get_ex(message, "tool_calls", &tool_calls) &&
                    json_object_is_type(tool_calls, json_type_array)) {
                    const auto count = json_object_array_length(tool_calls);
                    for (std::size_t i = 0; i < count; ++i) {
                        json_object* item = json_object_array_get_idx(tool_calls, i);
                        ToolCall call;
                        call.id = json_string(item, "id");
                        json_object* function = nullptr;
                        if (json_object_object_get_ex(item, "function", &function)) {
                            call.name = json_string(function, "name");
                            call.arguments = json_string(function, "arguments");
                        }
                        if (call.arguments.empty()) {
                            call.arguments = "{}";
                        }
                        const int index = static_cast<int>(i);
                        if (callbacks.on_tool_call_start) {
                            callbacks.on_tool_call_start(index, call.id, call.name);
                        }
                        if (callbacks.on_tool_call_delta) {
                            callbacks.on_tool_call_delta(index, call.arguments);
                        }
                        if (callbacks.on_tool_call_end) {
                            callbacks.on_tool_call_end(
                                index, call.id, call.name, call.arguments);
                        }
                    }
                }
            }
        }
    }
    json_object_put(root);
}

} // namespace

std::string resolve_request_url(const model::ProviderProfile& provider) {
    auto base = trim(provider.base_url);
    while (!base.empty() && base.back() == '/') {
        base.pop_back();
    }
    if (is_anthropic(provider)) {
        if (ends_with(base, "/messages")) {
            return base;
        }
        if (ends_with(base, "/v1")) {
            return base + "/messages";
        }
        return base + "/v1/messages";
    }
    if (ends_with(base, "/chat/completions")) {
        return base;
    }
    if (ends_with(base, "/v1")) {
        return base + "/chat/completions";
    }
    return base + "/v1/chat/completions";
}

ConnectionTest test_connection(const model::ProviderProfile& provider,
                               const std::atomic<bool>* cancel,
                               int timeout_seconds) {
    ensure_curl_initialized();

    ConnectionTest result;
    if (provider.base_url.empty()) {
        result.failed_step = 0;
        result.message = "地址为空";
        return result;
    }
    if (provider.model.empty()) {
        result.failed_step = 3;
        result.message = "模型名为空";
        return result;
    }
    if (provider.api_key.empty()) {
        result.failed_step = 2;
        result.message = "API Key 未配置";
        return result;
    }

    std::vector<ChatMessage> messages{{"user", "ping"}};
    const auto url = resolve_request_url(provider);
    const auto body = is_anthropic(provider) ? build_anthropic_body(provider, messages, false, 1)
                                             : build_openai_body(provider, messages, false, 1);
    struct curl_slist* headers = build_headers(provider, false);
    CURL* curl = make_easy(provider, url, body, headers, timeout_seconds > 0 ? timeout_seconds : 30);
    if (!curl) {
        curl_slist_free_all(headers);
        result.failed_step = 1;
        result.message = "无法初始化网络客户端";
        return result;
    }

    std::string response;
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, collect_write_cb);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &response);
    if (cancel) {
        curl_easy_setopt(curl, CURLOPT_XFERINFOFUNCTION, cancel_progress_cb);
        curl_easy_setopt(curl, CURLOPT_XFERINFODATA, cancel);
        curl_easy_setopt(curl, CURLOPT_NOPROGRESS, 0L);
    }

    const auto started = std::chrono::steady_clock::now();
    const CURLcode code = curl_easy_perform(curl);
    const auto elapsed = std::chrono::duration<double, std::milli>(
                             std::chrono::steady_clock::now() - started)
                             .count();
    result.total_ms = elapsed;

    double dns_seconds = 0.0;
    double connect_seconds = 0.0;
    double appconnect_seconds = 0.0;
    curl_easy_getinfo(curl, CURLINFO_NAMELOOKUP_TIME, &dns_seconds);
    curl_easy_getinfo(curl, CURLINFO_CONNECT_TIME, &connect_seconds);
    curl_easy_getinfo(curl, CURLINFO_APPCONNECT_TIME, &appconnect_seconds);
    result.dns_ms = dns_seconds * 1000.0;
    result.tls_ms = appconnect_seconds > 0.0 ? appconnect_seconds * 1000.0 : connect_seconds * 1000.0;

    if (code != CURLE_OK) {
        if (code == CURLE_ABORTED_BY_CALLBACK && cancel && cancel->load()) {
            result.failed_step = 1;
            result.message = "已取消";
        }
        else if (code == CURLE_COULDNT_RESOLVE_HOST || code == CURLE_COULDNT_RESOLVE_PROXY) {
            result.failed_step = 0;
            result.message = error_for_code(code);
        }
        else if (code == CURLE_SSL_CONNECT_ERROR || code == CURLE_PEER_FAILED_VERIFICATION ||
                 code == CURLE_SSL_CACERT || code == CURLE_SSL_CERTPROBLEM) {
            result.failed_step = 1;
            result.message = error_for_code(code);
        }
        else {
            result.failed_step = 1;
            result.message = error_for_code(code);
        }
        LOG_WARN("provider test failed: {} ({})", result.message, curl_easy_strerror(code));
        curl_easy_cleanup(curl);
        curl_slist_free_all(headers);
        return result;
    }

    long http_code = 0;
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &http_code);
    result.http_code = http_code;

    if (http_code >= 200 && http_code < 300) {
        result.ok = true;
        result.failed_step = -1;
        result.message = "连接成功";
    }
    else if (http_code == 401 || http_code == 403) {
        result.failed_step = 2;
        result.message = "密钥鉴权失败 (HTTP " + std::to_string(http_code) + ")";
    }
    else if (http_code == 429) {
        result.failed_step = 3;
        result.message = "请求被限流 (HTTP 429)";
    }
    else if (http_code >= 500) {
        result.failed_step = 3;
        result.message = "服务端错误 (HTTP " + std::to_string(http_code) + ")";
    }
    else {
        const auto detail = snippet(response);
        const bool model_error = response.find("model") != std::string::npos ||
                                 response.find("Model") != std::string::npos;
        result.failed_step = 3;
        result.message = model_error ? "模型不存在或不可用 (HTTP " + std::to_string(http_code) + ")"
                                     : "请求被拒绝 (HTTP " + std::to_string(http_code) + "): " + detail;
    }

    curl_easy_cleanup(curl);
    curl_slist_free_all(headers);
    return result;
}

void stream_chat(const model::ProviderProfile& provider,
                 const std::vector<ChatMessage>& messages,
                 const std::atomic<bool>& cancel,
                 StreamCallbacks callbacks,
                 int timeout_seconds,
                 bool enable_tools,
                 const std::vector<ToolDefinition>& tools) {
    ensure_curl_initialized();

    if (provider.base_url.empty()) {
        if (callbacks.on_error) {
            callbacks.on_error("供应商地址为空，请先配置供应商");
        }
        if (callbacks.on_done) {
            callbacks.on_done();
        }
        return;
    }
    if (provider.api_key.empty()) {
        if (callbacks.on_error) {
            callbacks.on_error("API Key 未配置，请先在供应商设置中填写");
        }
        if (callbacks.on_done) {
            callbacks.on_done();
        }
        return;
    }

    const auto url = resolve_request_url(provider);
    const auto body = is_anthropic(provider)
                          ? build_anthropic_body(provider, messages, true, provider.max_tokens, enable_tools, tools)
                          : build_openai_body(provider, messages, true, provider.max_tokens, enable_tools, tools);
    const int effective_timeout = timeout_seconds > 0 ? timeout_seconds : 120;

    constexpr int kMaxRetries = 3;
    bool emitted_any = false;
    bool cancelled = false;
    bool had_error = false;
    std::string last_error;
    CURLcode last_code = CURLE_OK;
    long last_http = 0;
    bool context_was_tool_failed = false;

    for (int attempt = 0; attempt <= kMaxRetries; ++attempt) {
        StreamContext ctx;
        ctx.provider = &provider;
        ctx.callbacks = callbacks;
        ctx.cancel = &cancel;

        struct curl_slist* headers = build_headers(provider, true);
        CURL* curl = make_easy(provider, url, body, headers, effective_timeout);
        if (!curl) {
            curl_slist_free_all(headers);
            if (callbacks.on_error) {
                callbacks.on_error("无法初始化网络客户端");
            }
            if (callbacks.on_done) {
                callbacks.on_done();
            }
            return;
        }

        curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, stream_write_cb);
        curl_easy_setopt(curl, CURLOPT_WRITEDATA, &ctx);
        curl_easy_setopt(curl, CURLOPT_XFERINFOFUNCTION, progress_cb);
        curl_easy_setopt(curl, CURLOPT_XFERINFODATA, &ctx);
        curl_easy_setopt(curl, CURLOPT_NOPROGRESS, 0L);

        const CURLcode code = curl_easy_perform(curl);
        long http_code = 0;
        curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &http_code);

        if (!ctx.buffer.empty()) {
            process_sse_line(ctx, ctx.buffer);
        }
        flush_tool_calls(ctx);

        curl_easy_cleanup(curl);
        curl_slist_free_all(headers);

        emitted_any = emitted_any || ctx.emitted;
        last_code = code;
        last_http = http_code;
        had_error = false;
        last_error.clear();
        context_was_tool_failed = false;

        if (ctx.failed) {
            had_error = true;
            last_error = ctx.error_message;
            context_was_tool_failed = true;
        }
        else if (code == CURLE_OK) {
            if (http_code < 200 || http_code >= 300) {
                had_error = true;
                last_error = "请求失败 (HTTP " + std::to_string(http_code) + ")";
            }
            else if (!ctx.seen_done) {
                LOG_WARN("stream ended without explicit done marker");
            }
        }
        else if (code == CURLE_ABORTED_BY_CALLBACK) {
            if (cancel.load()) {
                cancelled = true;
            }
            else {
                had_error = true;
                last_error = "请求被中断";
            }
        }
        else {
            had_error = true;
            last_error = error_for_code(code);
        }

        if (!had_error && code == CURLE_OK && http_code >= 200 && http_code < 300) {
            break;
        }
        if (cancelled) {
            break;
        }

        if (is_retryable_http(http_code) && !emitted_any && attempt < kMaxRetries) {
            const int delay_ms = 1000 * (1 << attempt);
            LOG_WARN("provider HTTP {} retry {}/{} after {} ms",
                     http_code,
                     attempt + 1,
                     kMaxRetries,
                     delay_ms);
            if (!sleep_with_cancel(delay_ms, cancel)) {
                cancelled = true;
                break;
            }
            continue;
        }

        const bool unsupported_stream_tools =
            enable_tools && !emitted_any &&
            (http_code == 400 || http_code == 415 || http_code == 422 || http_code == 501 ||
             (context_was_tool_failed &&
              (last_error.find("stream") != std::string::npos ||
               last_error.find("tool") != std::string::npos ||
               last_error.find("function") != std::string::npos)));
        if (unsupported_stream_tools) {
            LOG_WARN("streaming tool calls unsupported, falling back to non-stream request");
            request_non_stream(
                provider, messages, cancel, callbacks, effective_timeout, enable_tools, tools);
            if (callbacks.on_done) {
                callbacks.on_done();
            }
            return;
        }
        break;
    }

    if (!cancelled && had_error && callbacks.on_error) {
        callbacks.on_error(last_error);
    }
    else if (!cancelled && !had_error && last_code != CURLE_OK) {
        if (callbacks.on_error) {
            callbacks.on_error(error_for_code(last_code));
        }
    }
    else if (!cancelled && !had_error && (last_http < 200 || last_http >= 300)) {
        if (callbacks.on_error) {
            callbacks.on_error("请求失败 (HTTP " + std::to_string(last_http) + ")");
        }
    }

    if (callbacks.on_done) {
        callbacks.on_done();
    }
}

} // namespace net
