/*
 * Claude Zero
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include "base_model.h"

#include <string>

namespace storage {

// Directory used as HOME when resolving Claude Code config files. Defaults to
// the process HOME; CLAUDE_ZERO_CLAUDE_HOME overrides it for isolated testing.
std::string claude_home_directory();

// ~/.claude/settings.json
std::string claude_settings_path();

// ~/.claude.json
std::string claude_main_config_path();

// Default workspace directory for Claude Code when the user leaves it empty.
std::string default_claude_workspace();

// Writes the managed Claude Code configuration so that a third-party gateway
// token can be used without interactive login. Merges into existing files and
// keeps file permissions at 0600. The token is never logged.
bool write_claude_config(const model::ClaudeCodeConfig& config, std::string& error);

// Maps a device session id to the Claude Code session id used for --resume.
bool load_claude_session_id(const std::string& device_session_id, std::string& claude_session_id);
bool save_claude_session_id(const std::string& device_session_id,
                            const std::string& claude_session_id,
                            std::string& error);

} // namespace storage
