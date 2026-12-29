/*
 * Claude Zero
 *
 * SPDX-License-Identifier: MIT
 */

#include "skill_store.h"

#include "claude_config_store.h"
#include "logger.h"

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <sys/stat.h>

namespace storage {
namespace {

std::string trim(std::string value) {
    auto not_space = [](unsigned char ch) { return !std::isspace(ch); };
    value.erase(value.begin(), std::find_if(value.begin(), value.end(), not_space));
    value.erase(std::find_if(value.rbegin(), value.rend(), not_space).base(), value.end());
    return value;
}

bool safe_component(const std::string& value) {
    if (value.empty() || value == "." || value == "..") {
        return false;
    }
    for (char ch : value) {
        if (ch == '/' || ch == '\\' || ch == '\0') {
            return false;
        }
    }
    return true;
}

std::string slugify(const std::string& text) {
    std::string slug;
    bool last_dash = false;
    for (unsigned char ch : text) {
        if (std::isalnum(ch) != 0) {
            slug.push_back(static_cast<char>(std::tolower(ch)));
            last_dash = false;
        }
        else if (ch == '-' || ch == '_' || std::isspace(ch) != 0) {
            if (!slug.empty() && !last_dash) {
                slug.push_back('-');
                last_dash = true;
            }
        }
    }
    while (!slug.empty() && slug.back() == '-') {
        slug.pop_back();
    }
    return slug;
}

std::string generate_id(const std::string& name) {
    std::string base = slugify(name);
    if (base.empty()) {
        base = "skill";
    }
    const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                        std::chrono::system_clock::now().time_since_epoch())
                        .count();
    return base + "-" + std::to_string(ms);
}

std::string yaml_value(const std::string& value) {
    bool needs_quote = value.empty() || value.front() == ' ' || value.back() == ' ' ||
                       value.find(':') != std::string::npos ||
                       value.find('#') != std::string::npos ||
                       value.find('"') != std::string::npos ||
                       value.find('\n') != std::string::npos;
    if (!needs_quote) {
        return value;
    }
    std::string quoted = "\"";
    for (char ch : value) {
        if (ch == '\\' || ch == '"') {
            quoted.push_back('\\');
            quoted.push_back(ch);
        }
        else if (ch == '\n') {
            quoted += "\\n";
        }
        else if (ch != '\r') {
            quoted.push_back(ch);
        }
    }
    quoted.push_back('"');
    return quoted;
}

std::string unquote_yaml(std::string value) {
    value = trim(value);
    if (value.size() >= 2 && value.front() == '"' && value.back() == '"') {
        std::string out;
        for (std::size_t i = 1; i + 1 < value.size(); ++i) {
            if (value[i] == '\\' && i + 2 < value.size()) {
                const char next = value[++i];
                if (next == 'n') {
                    out.push_back('\n');
                }
                else {
                    out.push_back(next);
                }
            }
            else {
                out.push_back(value[i]);
            }
        }
        return out;
    }
    if (value.size() >= 2 && value.front() == '\'' && value.back() == '\'') {
        return value.substr(1, value.size() - 2);
    }
    return value;
}

bool write_private_file(const std::filesystem::path& path,
                        const std::string& content,
                        std::string& error) {
    std::error_code ec;
    std::filesystem::create_directories(path.parent_path(), ec);
    if (ec) {
        error = "无法创建技能目录：" + path.parent_path().string();
        return false;
    }
    const auto tmp = path.string() + ".tmp";
    {
        std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
        if (!out) {
            error = "无法写入技能文件：" + path.string();
            return false;
        }
        out << content;
        if (!out) {
            error = "写入技能文件失败：" + path.string();
            return false;
        }
    }
    ::chmod(tmp.c_str(), 0600);
    if (::rename(tmp.c_str(), path.c_str()) != 0) {
        std::filesystem::remove(tmp, ec);
        error = "替换技能文件失败：" + path.string();
        return false;
    }
    return true;
}

bool parse_skill_file(const std::filesystem::path& path,
                      const std::string& id,
                      bool enabled,
                      model::SkillConfig& skill) {
    std::ifstream input(path, std::ios::binary);
    if (!input) {
        return false;
    }
    std::ostringstream buffer;
    buffer << input.rdbuf();
    const std::string text = buffer.str();
    if (text.empty()) {
        return false;
    }

    skill = model::SkillConfig{};
    skill.id = id;
    skill.name = id;
    skill.enabled = enabled;

    std::size_t body_start = 0;
    std::size_t pos = 0;
    auto read_line = [&](std::string& line) -> bool {
        if (pos >= text.size()) {
            return false;
        }
        const auto end = text.find('\n', pos);
        if (end == std::string::npos) {
            line = text.substr(pos);
            pos = text.size();
        }
        else {
            line = text.substr(pos, end - pos);
            pos = end + 1;
        }
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        return true;
    };

    std::string first;
    if (!read_line(first) || trim(first) != "---") {
        skill.prompt = trim(text);
        return true;
    }

    std::string extra;
    std::string pending_key;
    std::string pending_block;
    const auto flush_block = [&]() {
        if (pending_key.empty()) {
            return;
        }
        const std::string joined = trim(pending_block);
        if (pending_key == "name") {
            skill.name = unquote_yaml(joined);
        }
        else if (pending_key == "description") {
            skill.description = unquote_yaml(joined);
        }
        else {
            extra += pending_key + ": " + pending_block + "\n";
        }
        pending_key.clear();
        pending_block.clear();
    };

    std::string line;
    bool closed = false;
    while (read_line(line)) {
        if (trim(line) == "---") {
            flush_block();
            closed = true;
            body_start = pos;
            break;
        }
        const bool indented = !line.empty() && (line.front() == ' ' || line.front() == '\t');
        if (indented && !pending_key.empty()) {
            if (!pending_block.empty()) {
                pending_block.push_back('\n');
            }
            pending_block += trim(line);
            continue;
        }
        flush_block();
        const auto colon = line.find(':');
        if (colon == std::string::npos) {
            continue;
        }
        const std::string key = trim(line.substr(0, colon));
        const std::string value = trim(line.substr(colon + 1));
        if (value == ">" || value == "|" || value == ">-" || value == "|-") {
            pending_key = key;
            pending_block.clear();
            continue;
        }
        if (key == "name") {
            skill.name = unquote_yaml(value);
        }
        else if (key == "description") {
            skill.description = unquote_yaml(value);
        }
        else if (!key.empty()) {
            extra += key + ": " + value + "\n";
        }
    }
    if (!closed) {
        skill.prompt = trim(text);
        return true;
    }
    skill.extra_frontmatter = trim(extra);
    std::size_t start = body_start;
    while (start < text.size() && (text[start] == '\n' || text[start] == '\r')) {
        ++start;
    }
    skill.prompt = trim(text.substr(start));
    if (skill.name.empty()) {
        skill.name = id;
    }
    return true;
}

void scan_directory(const std::filesystem::path& root,
                    bool enabled,
                    std::vector<model::SkillConfig>& skills) {
    std::error_code ec;
    if (!std::filesystem::is_directory(root, ec)) {
        return;
    }
    std::vector<std::filesystem::directory_entry> entries;
    for (const auto& entry : std::filesystem::directory_iterator(root, ec)) {
        if (ec) {
            break;
        }
        if (!entry.is_directory(ec)) {
            continue;
        }
        const auto id = entry.path().filename().string();
        if (!safe_component(id) || id.front() == '.') {
            continue;
        }
        if (!std::filesystem::is_regular_file(entry.path() / "SKILL.md", ec)) {
            continue;
        }
        entries.push_back(entry);
    }
    std::sort(entries.begin(), entries.end(), [](const auto& a, const auto& b) {
        return a.path().filename().string() < b.path().filename().string();
    });
    for (const auto& entry : entries) {
        const auto id = entry.path().filename().string();
        model::SkillConfig skill;
        if (parse_skill_file(entry.path() / "SKILL.md", id, enabled, skill)) {
            skills.push_back(std::move(skill));
        }
    }
}

bool write_skill_file(const model::SkillConfig& skill, std::string& error) {
    if (!safe_component(skill.id)) {
        error = "技能标识不合法";
        return false;
    }
    const auto root = std::filesystem::path(skill.enabled ? claude_skills_directory()
                                                          : claude_disabled_skills_directory());
    const auto dir = root / skill.id;
    std::string content = "---\n";
    content += "name: " + yaml_value(skill.name) + "\n";
    content += "description: " + yaml_value(skill.description) + "\n";
    if (!skill.extra_frontmatter.empty()) {
        content += skill.extra_frontmatter;
        if (skill.extra_frontmatter.back() != '\n') {
            content += "\n";
        }
    }
    content += "---\n\n";
    content += skill.prompt;
    if (content.empty() || content.back() != '\n') {
        content += "\n";
    }
    return write_private_file(dir / "SKILL.md", content, error);
}

void remove_skill_dir(const std::filesystem::path& root, const std::string& id) {
    if (!safe_component(id)) {
        return;
    }
    std::error_code ec;
    const auto dir = root / id;
    if (std::filesystem::is_directory(dir, ec)) {
        std::filesystem::remove_all(dir, ec);
        if (ec) {
            LOG_WARN("failed to remove skill directory {}: {}", dir.string(), ec.message());
        }
    }
}

} // namespace

std::string claude_skills_directory() {
    return (std::filesystem::path(claude_home_directory()) / ".claude" / "skills").string();
}

std::string claude_disabled_skills_directory() {
    return (std::filesystem::path(claude_home_directory()) / ".claude" / "skills-disabled").string();
}

std::vector<model::SkillConfig> load_skills() {
    std::vector<model::SkillConfig> skills;
    scan_directory(claude_skills_directory(), true, skills);
    scan_directory(claude_disabled_skills_directory(), false, skills);
    std::sort(skills.begin(), skills.end(), [](const auto& a, const auto& b) {
        if (a.enabled != b.enabled) {
            return a.enabled > b.enabled;
        }
        return a.name < b.name;
    });
    return skills;
}

bool save_skill(model::SkillConfig& skill, std::string& error) {
    error.clear();
    if (trim(skill.name).empty()) {
        error = "技能名称不能为空";
        return false;
    }
    skill.name = trim(skill.name);
    skill.description = trim(skill.description);
    if (skill.id.empty()) {
        skill.id = generate_id(skill.name);
    }
    if (!safe_component(skill.id)) {
        error = "技能标识不合法";
        return false;
    }
    const auto enabled_root = std::filesystem::path(claude_skills_directory());
    const auto disabled_root = std::filesystem::path(claude_disabled_skills_directory());
    const auto target_root = skill.enabled ? enabled_root : disabled_root;
    const auto other_root = skill.enabled ? disabled_root : enabled_root;

    std::error_code ec;
    std::filesystem::create_directories(target_root, ec);
    if (ec) {
        error = "无法创建技能目录：" + target_root.string();
        return false;
    }
    if (!write_skill_file(skill, error)) {
        return false;
    }
    remove_skill_dir(other_root, skill.id);
    LOG_INFO("saved skill id={} enabled={} prompt_bytes={}",
             skill.id,
             skill.enabled ? "yes" : "no",
             skill.prompt.size());
    return true;
}

bool set_skill_enabled(const model::SkillConfig& skill, bool enabled, std::string& error) {
    error.clear();
    if (skill.enabled == enabled) {
        return true;
    }
    if (!safe_component(skill.id)) {
        error = "技能标识不合法";
        return false;
    }
    const auto enabled_root = std::filesystem::path(claude_skills_directory());
    const auto disabled_root = std::filesystem::path(claude_disabled_skills_directory());
    const auto source = (skill.enabled ? enabled_root : disabled_root) / skill.id;
    const auto target_root = enabled ? enabled_root : disabled_root;
    const auto target = target_root / skill.id;

    std::error_code ec;
    if (!std::filesystem::is_directory(source, ec)) {
        auto copy = skill;
        copy.enabled = enabled;
        return save_skill(copy, error);
    }
    std::filesystem::create_directories(target_root, ec);
    if (ec) {
        error = "无法创建技能目录：" + target_root.string();
        return false;
    }
    if (std::filesystem::is_directory(target, ec)) {
        std::filesystem::remove_all(target, ec);
    }
    std::filesystem::rename(source, target, ec);
    if (ec) {
        error = "切换技能状态失败：" + ec.message();
        return false;
    }
    return true;
}

bool delete_skill(const model::SkillConfig& skill, std::string& error) {
    error.clear();
    if (!safe_component(skill.id)) {
        error = "技能标识不合法";
        return false;
    }
    const auto enabled_root = std::filesystem::path(claude_skills_directory());
    const auto disabled_root = std::filesystem::path(claude_disabled_skills_directory());
    std::error_code ec;
    for (const auto& root : {enabled_root, disabled_root}) {
        const auto dir = root / skill.id;
        if (std::filesystem::is_directory(dir, ec)) {
            std::filesystem::remove_all(dir, ec);
            if (ec) {
                error = "删除技能失败：" + ec.message();
                return false;
            }
        }
    }
    LOG_INFO("deleted skill id={}", skill.id);
    return true;
}

} // namespace storage
