/*
 * Claude Zero
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstddef>
#include <string>
#include <vector>

namespace net {

struct ToolDefinition {
    std::string name;
    std::string description;
    // JSON Schema object serialized as a string.
    std::string parameters_json;
};

struct ToolResult {
    bool ok{false};
    std::string output;
};

// Read-only local tools available in direct mode.
std::vector<ToolDefinition> default_tools();

// Tools executed by the computer-side bridge service.
std::vector<ToolDefinition> bridge_tools();

// Returns the tool list advertised to the model. Bridge mode replaces the
// device-local file listing with workspace tools from the computer bridge.
std::vector<ToolDefinition> tools_for_request(bool bridge_enabled);

bool is_bridge_tool(const std::string& name);

// Tool declarations serialized for each provider protocol.
std::string anthropic_tools_json(const std::vector<ToolDefinition>& tools);
std::string openai_tools_json(const std::vector<ToolDefinition>& tools);

// Executes a tool with raw JSON arguments. Never accesses the network or writes files.
ToolResult execute_tool(const std::string& name, const std::string& arguments_json);

enum class ToolRisk {
    Low,
    Medium,
    High,
};

// Human-readable summaries for the approval dialog and tool chips.
std::string summarize_tool_arguments(const std::string& name,
                                     const std::string& arguments_json,
                                     std::size_t max_bytes = 60);
ToolRisk tool_risk_level(const std::string& name);
std::string tool_risk_label(const std::string& name);
std::string tool_impact_text(const std::string& name);

} // namespace net
