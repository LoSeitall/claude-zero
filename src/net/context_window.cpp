/*
 * Claude Zero
 *
 * SPDX-License-Identifier: MIT
 */

#include "context_window.h"

#include <algorithm>

namespace net {
namespace {

constexpr int kDefaultContextWindow = 128000;
constexpr int kPerMessageOverheadTokens = 6;
constexpr int kMinimumPromptTokens = 256;

int message_tokens(const ChatMessage& message) {
    int tokens = estimate_tokens(message.content) + kPerMessageOverheadTokens;
    for (const auto& call : message.tool_calls) {
        tokens += estimate_tokens(call.name) + estimate_tokens(call.arguments);
    }
    return tokens;
}

struct Turn {
    std::vector<ChatMessage> messages;
    int tokens{0};
};

} // namespace

int estimate_tokens(const std::string& text) {
    if (text.empty()) {
        return 0;
    }
    // bytes / 3 rounded up; conservative for English and close for CJK.
    return static_cast<int>((text.size() + 2) / 3);
}

std::vector<ChatMessage> fit_messages_to_context(const std::vector<ChatMessage>& messages,
                                                 int context_window,
                                                 int max_output_tokens,
                                                 bool* trimmed) {
    if (trimmed) {
        *trimmed = false;
    }
    if (messages.empty()) {
        return {};
    }

    const int window = context_window > 0 ? context_window : kDefaultContextWindow;
    const int reserve = std::max(0, max_output_tokens);
    const int budget = std::max(kMinimumPromptTokens, window - reserve);

    // Group messages into turns starting at each user message so an assistant
    // reply is never kept without the user message it answers.
    std::vector<Turn> turns;
    for (const auto& message : messages) {
        if (message.role == "user" || turns.empty()) {
            turns.push_back(Turn{});
        }
        turns.back().messages.push_back(message);
        turns.back().tokens += message_tokens(message);
    }

    std::vector<Turn> kept;
    int used = 0;
    for (auto it = turns.rbegin(); it != turns.rend(); ++it) {
        const bool newest = kept.empty();
        if (!newest && used + it->tokens > budget) {
            if (trimmed) {
                *trimmed = true;
            }
            break;
        }
        kept.push_back(*it);
        used += it->tokens;
    }

    std::vector<ChatMessage> result;
    int total = 0;
    for (const auto& turn : kept) {
        total += static_cast<int>(turn.messages.size());
    }
    result.reserve(static_cast<std::size_t>(total));
    for (auto it = kept.rbegin(); it != kept.rend(); ++it) {
        for (const auto& message : it->messages) {
            result.push_back(message);
        }
    }
    return result;
}

} // namespace net
