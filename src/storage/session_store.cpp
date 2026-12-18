/*
 * Claude Zero
 *
 * SPDX-License-Identifier: MIT
 */

#include "session_store.h"

#include "provider_store.h"
#include "logger.h"

#include <json-c/json.h>

#include <algorithm>
#include <chrono>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <utility>

namespace storage {
namespace {

constexpr std::size_t kMaxTitleBytes = 42;
constexpr std::size_t kMaxPreviewBytes = 72;

long long now_ms() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(
               std::chrono::system_clock::now().time_since_epoch())
        .count();
}

std::string role_to_string(model::ChatRole role) {
    switch (role) {
        case model::ChatRole::User:
            return "user";
        case model::ChatRole::Assistant:
            return "assistant";
        case model::ChatRole::Tool:
            return "tool";
        case model::ChatRole::Error:
        default:
            return "error";
    }
}

model::ChatRole role_from_string(const std::string& role) {
    if (role == "user") {
        return model::ChatRole::User;
    }
    if (role == "assistant") {
        return model::ChatRole::Assistant;
    }
    if (role == "tool") {
        return model::ChatRole::Tool;
    }
    return model::ChatRole::Error;
}

std::string json_string(json_object* obj, const char* key, const std::string& fallback = "") {
    json_object* field = nullptr;
    if (!obj || !json_object_object_get_ex(obj, key, &field)) {
        return fallback;
    }
    const char* value = json_object_get_string(field);
    return value ? std::string(value) : fallback;
}

bool json_bool(json_object* obj, const char* key, bool fallback) {
    json_object* field = nullptr;
    if (!obj || !json_object_object_get_ex(obj, key, &field)) {
        return fallback;
    }
    return json_object_get_boolean(field) != 0;
}

long long json_int64(json_object* obj, const char* key, long long fallback) {
    json_object* field = nullptr;
    if (!obj || !json_object_object_get_ex(obj, key, &field)) {
        return fallback;
    }
    return json_object_get_int64(field);
}

bool valid_session_id(const std::string& id) {
    if (id.empty() || id.size() > 64) {
        return false;
    }
    return std::all_of(id.begin(), id.end(), [](unsigned char c) {
        return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
               (c >= '0' && c <= '9') || c == '_' || c == '-';
    });
}

json_object* parse_line(const std::string& line) {
    if (line.empty()) {
        return nullptr;
    }
    json_tokener* tokener = json_tokener_new();
    json_object* root =
        json_tokener_parse_ex(tokener, line.c_str(), static_cast<int>(line.size()));
    const auto error = json_tokener_get_error(tokener);
    json_tokener_free(tokener);
    if (!root || error != json_tokener_success || !json_object_is_type(root, json_type_object)) {
        if (root) {
            json_object_put(root);
        }
        return nullptr;
    }
    return root;
}

model::ChatLine line_from_json(json_object* obj) {
    model::ChatLine line;
    line.role = role_from_string(json_string(obj, "role", "assistant"));
    line.text = json_string(obj, "text");
    line.thinking = json_string(obj, "thinking");
    line.tool_name = json_string(obj, "tool_name");
    line.tool_done = json_bool(obj, "tool_done", true);
    line.tool_denied = json_bool(obj, "tool_denied", false);
    return line;
}

struct ScannedSession {
    model::SessionSummary summary;
    long long last_ts{0};
};

ScannedSession scan_session_file(const std::filesystem::path& path) {
    ScannedSession result;
    result.summary.id = path.stem().string();

    std::ifstream in(path, std::ios::binary);
    if (!in) {
        return result;
    }

    std::string first_user;
    std::string last_preview;
    std::string title;
    std::string line;
    while (std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        json_object* obj = parse_line(line);
        if (!obj) {
            continue;
        }
        const auto role = role_from_string(json_string(obj, "role", "assistant"));
        const auto text = json_string(obj, "text");
        const auto thinking = json_string(obj, "thinking");
        const auto ts = json_int64(obj, "ts", 0);
        if (role == model::ChatRole::User && first_user.empty() && !text.empty()) {
            first_user = text;
        }
        if (role == model::ChatRole::Assistant && title.empty() && !text.empty()) {
            title = text;
        }
        if (!text.empty()) {
            last_preview = text;
        }
        else if (!thinking.empty()) {
            last_preview = "思考：" + thinking;
        }
        if (ts > result.last_ts) {
            result.last_ts = ts;
        }
        json_object_put(obj);
    }

    result.summary.title =
        !first_user.empty()
            ? truncate_utf8(single_line_utf8(first_user), kMaxTitleBytes)
            : (!title.empty() ? truncate_utf8(single_line_utf8(title), kMaxTitleBytes)
                              : "新的会话");
    result.summary.preview =
        last_preview.empty() ? "还没有消息"
                             : truncate_utf8(single_line_utf8(last_preview), kMaxPreviewBytes);
    result.summary.time =
        result.last_ts > 0
            ? format_relative_time(result.last_ts)
            : format_relative_time(static_cast<long long>(std::time(nullptr)) * 1000LL);
    return result;
}

} // namespace

std::string sessions_directory() {
    return (std::filesystem::path(config_directory()) / "sessions").string();
}

bool load_sessions(model::BaseModel& model, std::string& error) {
    const auto dir = std::filesystem::path(sessions_directory());
    std::error_code ec;
    if (!std::filesystem::is_directory(dir, ec)) {
        model.sessions().clear();
        model.select_session(0);
        error = "sessions directory not found";
        return false;
    }

    std::vector<ScannedSession> scanned;
    for (const auto& entry : std::filesystem::directory_iterator(dir, ec)) {
        if (ec) {
            break;
        }
        if (!entry.is_regular_file()) {
            continue;
        }
        if (entry.path().extension() != ".jsonl") {
            continue;
        }
        auto item = scan_session_file(entry.path());
        if (item.summary.id.empty()) {
            continue;
        }
        scanned.push_back(std::move(item));
    }
    if (ec) {
        LOG_WARN("failed to scan sessions directory {}: {}", dir.string(), ec.message());
    }

    std::sort(scanned.begin(), scanned.end(), [](const ScannedSession& a, const ScannedSession& b) {
        if (a.last_ts != b.last_ts) {
            return a.last_ts > b.last_ts;
        }
        return a.summary.id > b.summary.id;
    });

    auto& sessions = model.sessions();
    sessions.clear();
    for (auto& item : scanned) {
        sessions.push_back(std::move(item.summary));
    }
    model.select_session(0);
    if (sessions.empty()) {
        error = "no sessions";
        return false;
    }
    return true;
}

bool load_session_lines(const std::string& session_id,
                        std::vector<model::ChatLine>& lines,
                        std::string& error) {
    lines.clear();
    if (!valid_session_id(session_id)) {
        error = "invalid session id";
        return false;
    }
    const auto path =
        std::filesystem::path(sessions_directory()) / (session_id + ".jsonl");
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        error = "session file not found";
        return false;
    }

    std::string line;
    while (std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        json_object* obj = parse_line(line);
        if (!obj) {
            continue;
        }
        lines.push_back(line_from_json(obj));
        json_object_put(obj);
    }
    return true;
}

bool append_session_line(const std::string& session_id,
                         const model::ChatLine& line,
                         long long timestamp_ms,
                         std::string& error) {
    if (!valid_session_id(session_id)) {
        error = "invalid session id";
        return false;
    }

    const auto dir = std::filesystem::path(sessions_directory());
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    if (ec) {
        error = "failed to create sessions directory";
        return false;
    }

    json_object* obj = json_object_new_object();
    json_object_object_add(obj, "type", json_object_new_string("message"));
    json_object_object_add(obj, "role", json_object_new_string(role_to_string(line.role).c_str()));
    json_object_object_add(obj, "text", json_object_new_string(line.text.c_str()));
    if (!line.thinking.empty()) {
        json_object_object_add(obj, "thinking", json_object_new_string(line.thinking.c_str()));
    }
    if (!line.tool_name.empty()) {
        json_object_object_add(obj, "tool_name", json_object_new_string(line.tool_name.c_str()));
        json_object_object_add(obj, "tool_done", json_object_new_boolean(line.tool_done));
        if (line.tool_denied) {
            json_object_object_add(obj, "tool_denied", json_object_new_boolean(true));
        }
    }
    json_object_object_add(obj, "ts",
                           json_object_new_int64(timestamp_ms > 0 ? timestamp_ms : now_ms()));

    const char* raw = json_object_to_json_string_ext(obj, JSON_C_TO_STRING_PLAIN);
    std::string serialized = raw ? raw : "{}";
    json_object_put(obj);

    const auto path = dir / (session_id + ".jsonl");
    std::ofstream out(path, std::ios::binary | std::ios::app);
    if (!out) {
        error = "failed to open session file";
        return false;
    }
    out << serialized << '\n';
    out.flush();
    if (!out) {
        error = "failed to append session line";
        return false;
    }
    return true;
}

bool truncate_session_lines(const std::string& session_id,
                            std::size_t keep_count,
                            std::string& error) {
    if (!valid_session_id(session_id)) {
        error = "invalid session id";
        return false;
    }
    const auto dir = std::filesystem::path(sessions_directory());
    const auto path = dir / (session_id + ".jsonl");
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        error = "session file not found";
        return false;
    }

    std::vector<std::string> kept;
    kept.reserve(keep_count);
    std::string line;
    while (kept.size() < keep_count && std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        if (line.empty()) {
            continue;
        }
        kept.push_back(std::move(line));
    }
    in.close();

    const auto tmp = path.string() + ".tmp";
    {
        std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
        if (!out) {
            error = "failed to open session file";
            return false;
        }
        for (const auto& item : kept) {
            out << item << '\n';
        }
        out.flush();
        if (!out) {
            error = "failed to rewrite session file";
            return false;
        }
    }
    std::error_code ec;
    std::filesystem::rename(tmp, path, ec);
    if (ec) {
        std::filesystem::remove(tmp, ec);
        error = "failed to replace session file";
        return false;
    }
    return true;
}

bool delete_session_file(const std::string& session_id, std::string& error) {
    if (!valid_session_id(session_id)) {
        error = "invalid session id";
        return false;
    }
    const auto path =
        std::filesystem::path(sessions_directory()) / (session_id + ".jsonl");
    std::error_code ec;
    if (!std::filesystem::exists(path, ec) || ec) {
        error = "session file not found";
        return false;
    }
    std::filesystem::remove(path, ec);
    if (ec) {
        error = "failed to delete session file";
        return false;
    }
    return true;
}

std::string make_session_id() {
    const auto ms = now_ms();
    return "s" + std::to_string(ms);
}

std::string format_relative_time(long long timestamp_ms) {
    const auto now = static_cast<long long>(std::time(nullptr));
    const auto ts = timestamp_ms / 1000;
    const long long diff = now - ts;
    if (diff < 60) {
        return "刚刚";
    }
    if (diff < 3600) {
        return std::to_string(diff / 60) + " 分钟前";
    }
    if (diff < 86400) {
        return std::to_string(diff / 3600) + " 小时前";
    }
    if (diff < 172800) {
        return "昨天";
    }

    std::tm local{};
    const std::time_t value = static_cast<std::time_t>(ts);
    localtime_r(&value, &local);
    char buffer[32]{};
    std::time_t now_time = static_cast<std::time_t>(now);
    std::tm now_local{};
    localtime_r(&now_time, &now_local);
    if (local.tm_year == now_local.tm_year) {
        std::strftime(buffer, sizeof(buffer), "%m-%d", &local);
    }
    else {
        std::strftime(buffer, sizeof(buffer), "%Y-%m-%d", &local);
    }
    return buffer;
}

std::string truncate_utf8(const std::string& text, std::size_t max_bytes) {
    if (text.size() <= max_bytes) {
        return text;
    }
    std::size_t cut = max_bytes;
    while (cut > 0 && (static_cast<unsigned char>(text[cut]) & 0xC0U) == 0x80U) {
        --cut;
    }
    return text.substr(0, cut) + "…";
}

std::string single_line_utf8(const std::string& text) {
    std::string result;
    result.reserve(text.size());
    bool pending_space = false;
    for (char c : text) {
        const bool is_space = c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f' ||
                              c == '\v';
        if (is_space) {
            pending_space = !result.empty();
            continue;
        }
        if (pending_space) {
            result.push_back(' ');
            pending_space = false;
        }
        result.push_back(c);
    }
    return result;
}

} // namespace storage
