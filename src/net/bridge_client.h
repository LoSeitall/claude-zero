/*
 * Claude Zero
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include "agent_tools.h"

#include <atomic>
#include <string>

namespace net {

struct BridgePingResult {
    bool ok{false};
    std::string workspace;
    std::string error;
};

// Connects to the computer-side bridge over WebSocket, verifies the token and
// returns the workspace path reported by the service.
BridgePingResult ping_bridge(const std::string& url,
                             const std::string& token,
                             int timeout_seconds = 5,
                             const std::atomic<bool>* cancel = nullptr);

// Executes one bridge tool call on the computer and waits for its response.
// The token is sent only in the WebSocket upgrade Authorization header and is
// never written to logs.
ToolResult execute_bridge_tool(const std::string& url,
                               const std::string& token,
                               const std::string& name,
                               const std::string& arguments_json,
                               int timeout_seconds = 30,
                               const std::atomic<bool>* cancel = nullptr);

} // namespace net
