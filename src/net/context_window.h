/*
 * Claude Zero
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include "provider_client.h"

#include <string>
#include <vector>

namespace net {

// Rough token estimate used for context budgeting. English averages about
// four bytes per token while CJK characters are roughly one token per three
// bytes, so bytes / 3 is a conservative estimate for mixed text.
int estimate_tokens(const std::string& text);

// Keeps the newest complete turns that fit in context_window - max_output_tokens.
// The most recent turn is always kept even if it alone exceeds the budget.
// Sets trimmed to true when at least one older message was dropped.
std::vector<ChatMessage> fit_messages_to_context(const std::vector<ChatMessage>& messages,
                                                 int context_window,
                                                 int max_output_tokens,
                                                 bool* trimmed = nullptr);

} // namespace net
