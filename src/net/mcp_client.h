/*
 * Claude Zero
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include "base_model.h"

#include <string>
#include <vector>

namespace net {

struct McpToolDefinition {
    std::string name;
    std::string description;
    std::string input_schema_json;
};

struct McpToolCallResult {
    bool ok{false};
    std::string output;
};

// Connects to an MCP server over Streamable HTTP or stdio, performs the
// initialize handshake, and lists its tools. Blocking with a bounded timeout.
std::vector<McpToolDefinition> list_mcp_tools(const model::McpServerConfig& server,
                                              std::string& error);

// Connects to an MCP server and calls one tool. Blocking with a bounded timeout.
McpToolCallResult call_mcp_tool(const model::McpServerConfig& server,
                                const std::string& tool_name,
                                const std::string& arguments_json);

} // namespace net
