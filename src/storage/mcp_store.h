/*
 * Claude Zero
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include "base_model.h"

#include <string>
#include <vector>

namespace storage {

// App-managed MCP server list. Contains tokens, stored with mode 0600.
std::string mcp_config_path();

// Claude Code compatible --mcp-config file generated from enabled servers.
std::string claude_mcp_config_path();

std::vector<model::McpServerConfig> load_mcp_servers();

// Assigns ids where empty, updates servers in place, and writes both the app
// config and the Claude Code compatible config. Tokens are never logged.
bool save_mcp_servers(std::vector<model::McpServerConfig>& servers, std::string& error);

} // namespace storage
