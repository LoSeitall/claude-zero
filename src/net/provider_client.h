/*
 * Claude Zero
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include "agent_tools.h"
#include "base_model.h"

#include <atomic>
#include <functional>
#include <string>
#include <vector>

namespace net {

struct ToolCall {
    std::string id;
    std::string name;
    std::string arguments; // JSON string as produced by the model
};

struct ChatMessage {
    std::string role; // "user", "assistant", or "tool"
    std::string content;
    std::vector<ToolCall> tool_calls; // assistant tool calls
    std::string tool_call_id;         // tool message result link
    std::string tool_name;            // optional tool result name
};

struct StreamCallbacks {
    std::function<void(const std::string&)> on_text_delta;
    std::function<void(const std::string&)> on_reasoning_delta;
    // Tool call streaming events. Index is stable within a single response.
    std::function<void(int index, const std::string& id, const std::string& name)>
        on_tool_call_start;
    std::function<void(int index, const std::string& arguments_delta)> on_tool_call_delta;
    std::function<void(int index,
                       const std::string& id,
                       const std::string& name,
                       const std::string& arguments)>
        on_tool_call_end;
    std::function<void(const std::string&)> on_error;
    std::function<void()> on_done;
};

struct ConnectionTest {
    bool ok{false};
    // 0 = DNS, 1 = TLS/connect, 2 = authentication, 3 = model availability
    int failed_step{-1};
    std::string message;
    long http_code{0};
    double total_ms{0.0};
    double dns_ms{0.0};
    double tls_ms{0.0};
};

// Resolves the endpoint URL for a provider, applying protocol defaults unless
// base_url already points directly at the endpoint.
std::string resolve_request_url(const model::ProviderProfile& provider);

// Sends a minimal non-streaming request to validate connectivity and credentials.
ConnectionTest test_connection(const model::ProviderProfile& provider,
                               const std::atomic<bool>* cancel = nullptr,
                               int timeout_seconds = 30);

// Streams a chat completion. Callbacks are invoked on the calling thread.
// The call blocks until completion, error, or cancellation.
void stream_chat(const model::ProviderProfile& provider,
                 const std::vector<ChatMessage>& messages,
                 const std::atomic<bool>& cancel,
                 StreamCallbacks callbacks,
                 int timeout_seconds = 120,
                 bool enable_tools = false,
                 const std::vector<ToolDefinition>& tools = {});

} // namespace net
