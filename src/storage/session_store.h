/*
 * Claude Zero
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include "base_model.h"

#include <cstddef>
#include <string>
#include <vector>

namespace storage {

std::string sessions_directory();

// Scans sessions/*.jsonl and replaces the model's session summaries, ordered
// by most recent activity. Returns false when the directory is missing or
// empty; the model then has no sessions.
bool load_sessions(model::BaseModel& model, std::string& error);

// Reads all message lines for one session.
bool load_session_lines(const std::string& session_id,
                        std::vector<model::ChatLine>& lines,
                        std::string& error);

// Appends one message line to sessions/<id>.jsonl. Creates the file lazily.
bool append_session_line(const std::string& session_id,
                         const model::ChatLine& line,
                         long long timestamp_ms,
                         std::string& error);

// Deletes sessions/<id>.jsonl. Returns false when the id is invalid or the
// file is missing.
bool delete_session_file(const std::string& session_id, std::string& error);

// Keeps only the first keep_count message lines in sessions/<id>.jsonl.
// Used when the user retries a turn and the trailing partial/error lines
// must be removed from both the view and the persisted history.
bool truncate_session_lines(const std::string& session_id,
                            std::size_t keep_count,
                            std::string& error);

// Generates a unique, filesystem-safe session id.
std::string make_session_id();

// Formats a millisecond timestamp as a compact Chinese relative time.
std::string format_relative_time(long long timestamp_ms);

// Truncates a UTF-8 string on a codepoint boundary, appending "…" if cut.
std::string truncate_utf8(const std::string& text, std::size_t max_bytes);

// Collapses newlines and repeated whitespace into single spaces for one-line summaries.
std::string single_line_utf8(const std::string& text);

} // namespace storage
