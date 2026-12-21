/*
 * Claude Zero
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include "base_screen.h"
#include "pinyin_ime.h"
#include "provider_client.h"

#include <array>
#include <atomic>
#include <condition_variable>
#include <cstddef>
#include <map>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#include <vector>

namespace screen {

class ChatScreen : public BaseScreen {
public:
    ChatScreen(viewmodel::BaseViewModel& view_model, app::AssetManager& assets);
    ~ChatScreen() override;

    bool handle_key(uint32_t key, bool long_pressed) override;

protected:
    void build_content(lv_obj_t* content) override;

private:
    struct StreamEvent {
        enum class Kind {
            Text,
            Reasoning,
            ToolStart,
            ToolDelta,
            ToolEnd,
            ClaudeApproval,
            SessionId,
            Error,
            Done
        };
        Kind kind{Kind::Text};
        std::string data;
        std::string tool_id;
        std::string tool_name;
        int tool_index{-1};
    };

    void rebuild_messages();
    void scroll_to_latest();
    void append_message_block(const model::ChatLine& line, bool last);
    void send_message();
    void retry_last();
    void start_stream();
    void begin_round();
    void begin_claude_round();
    void respond_claude_approval(bool approved, bool allow_session);
    void reset_claude_approval();
    void stop_stream(bool user_cancelled);
    void drain_events();
    void push_event(StreamEvent event);
    void handle_stream_done();
    void finish_tool_phase();
    void process_next_approval();
    void resolve_current_tool(bool approved, bool allow_session);
    void show_approval();
    void rebuild_approval_card();
    void close_approval();
    bool bridge_ready();
    void start_bridge_tool(const net::ToolCall& call);
    void cancel_tool_execution();
    static void tool_timer_cb(lv_timer_t* timer);
    void update_streaming_label();
    void update_thinking_label();
    bool handle_ime_key(uint32_t key);
    bool ensure_ime_loaded();
    void toggle_ime_mode();
    void update_ime_prompt();
    void begin_ime_composition();
    void update_ime_bar();
    void apply_ime_text(const std::string& text);
    void commit_ime_selection(int index);
    void finish_ime_raw();
    void cancel_ime_composition();
    void end_ime_composition();
    void reset_ime_state();
    void persist_line(const model::ChatLine& line);
    void update_session_summary(const model::ChatLine& line, long long timestamp_ms);
    void persist_pending_assistant();
    static void stream_timer_cb(lv_timer_t* timer);
    static void approval_timer_cb(lv_timer_t* timer);
    static void screen_loaded_cb(lv_event_t* event);

    lv_obj_t* messages_{nullptr};
    lv_obj_t* composer_{nullptr};
    lv_obj_t* input_{nullptr};
    lv_obj_t* prompt_{nullptr};
    lv_obj_t* ime_bar_{nullptr};
    lv_obj_t* ime_preedit_{nullptr};
    std::array<lv_obj_t*, 5> ime_candidate_labels_{};
    ime::PinyinIme ime_input_;
    bool ime_load_attempted_{false};
    bool ime_chinese_{false};
    bool ime_composing_{false};
    bool ime_bar_visible_{false};
    std::string ime_buffer_;
    std::string ime_base_text_;
    std::vector<std::string> ime_candidates_;
    std::size_t ime_matched_length_{0};
    int ime_candidate_index_{0};
    std::string ime_saved_hint_;
    std::string ime_saved_hints_;
    lv_obj_t* last_text_label_{nullptr};
    lv_obj_t* last_thinking_label_{nullptr};
    lv_obj_t* approval_overlay_{nullptr};
    lv_obj_t* approval_card_{nullptr};
    lv_timer_t* stream_timer_{nullptr};
    lv_timer_t* approval_timer_{nullptr};
    lv_timer_t* tool_timer_{nullptr};
    std::thread worker_;
    std::thread tool_thread_;
    std::mutex tool_mutex_;
    bool tool_result_done_{false};
    bool tool_running_{false};
    net::ToolResult tool_result_;
    std::atomic<bool> cancel_{false};
    bool claude_round_{false};
    std::mutex claude_approval_mutex_;
    std::condition_variable claude_approval_cv_;
    bool claude_approval_pending_{false};
    bool claude_approval_decision_{false};
    bool claude_approval_allow_session_{false};
    std::mutex queue_mutex_;
    std::vector<StreamEvent> events_;
    std::vector<net::ChatMessage> conversation_;
    std::map<int, net::ToolCall> stream_tools_;
    std::vector<net::ToolCall> pending_tools_;
    std::vector<int> pending_tool_line_indexes_;
    std::set<std::string> session_allowed_tools_;
    std::size_t approval_index_{0};
    int tool_round_{0};
    int approval_focus_{0};
    int approval_seconds_{0};
    bool approval_detail_{false};
    bool stream_finished_{false};
    bool assistant_persisted_{false};
    bool thinking_expanded_{false};
    bool context_trimmed_{false};
    bool retry_available_{false};
    bool auto_scroll_{true};
};

} // namespace screen
