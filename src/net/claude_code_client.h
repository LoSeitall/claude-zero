/*
 * Claude Zero
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include "base_model.h"

#include <atomic>
#include <functional>
#include <string>

namespace net {

struct ClaudeCodeProbe {
    bool ok{false};
    std::string executable;
    std::string version;
    std::string error;
};

// Locates the Claude Code executable and runs `claude --version`.
ClaudeCodeProbe probe_claude_code(const std::string& executable_override = "");

struct ClaudeCodeCallbacks {
    std::function<void(const std::string&)> on_text_delta;
    std::function<void(const std::string&)> on_reasoning_delta;
    // Called on the worker thread when Claude Code asks permission to use a
    // tool. The callback blocks until the UI answers or cancel becomes true.
    // Returning true allows the call, false denies it. allow_session asks the
    // caller to remember the tool for the rest of the session.
    std::function<bool(const std::string& request_id,
                       const std::string& tool_name,
                       const std::string& input_json,
                       bool& allow_session)>
        on_permission_request;
    std::function<void(const std::string& session_id)> on_session_id;
    std::function<void(const std::string&)> on_error;
    std::function<void()> on_done;
};

struct ClaudeCodeRunResult {
    bool ok{false};
    std::string session_id;
    std::string error;
};

// Runs one Claude Code turn in headless streaming mode on the device.
// The call blocks until the turn finishes, fails, times out, or is cancelled.
ClaudeCodeRunResult run_claude_code(const model::ClaudeCodeConfig& config,
                                    const std::string& prompt,
                                    const std::string& resume_session_id,
                                    const std::atomic<bool>& cancel,
                                    ClaudeCodeCallbacks callbacks,
                                    int timeout_seconds = 600);

} // namespace net
