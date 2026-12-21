/*
 * Claude Zero
 *
 * SPDX-License-Identifier: MIT
 */

#include "pinyin_ime.h"

#include "logger.h"

#include <zlib.h>

#include <algorithm>
#include <cstdlib>

namespace ime {
namespace {

std::string read_gzip(const std::filesystem::path& path) {
    gzFile file = gzopen(path.string().c_str(), "rb");
    if (!file) {
        return {};
    }
    std::string data;
    char buffer[16384];
    int length = 0;
    while ((length = gzread(file, buffer, sizeof(buffer))) > 0) {
        data.append(buffer, static_cast<std::size_t>(length));
    }
    gzclose(file);
    return data;
}

} // namespace

bool PinyinIme::load(const std::filesystem::path& dictionary_path) {
    table_.clear();
    max_key_length_ = 0;
    loaded_ = false;

    const std::string data = read_gzip(dictionary_path);
    if (data.empty()) {
        LOG_WARN("failed to read pinyin dictionary: {}", dictionary_path.string());
        return false;
    }

    struct Entry {
        std::string key;
        std::string word;
        int weight;
    };
    std::vector<Entry> entries;
    std::size_t start = 0;
    while (start < data.size()) {
        const std::size_t end = data.find('\n', start);
        const std::size_t line_end = end == std::string::npos ? data.size() : end;
        if (line_end > start) {
            std::string line = data.substr(start, line_end - start);
            if (!line.empty() && line.back() == '\r') {
                line.pop_back();
            }
            const auto tab1 = line.find('\t');
            const auto tab2 = tab1 == std::string::npos ? std::string::npos : line.find('\t', tab1 + 1);
            if (tab1 != std::string::npos && tab2 != std::string::npos && tab1 > 0 && tab2 > tab1 + 1) {
                Entry entry;
                entry.key = line.substr(0, tab1);
                entry.word = line.substr(tab1 + 1, tab2 - tab1 - 1);
                entry.weight = std::atoi(line.c_str() + tab2 + 1);
                if (!entry.key.empty() && !entry.word.empty()) {
                    max_key_length_ = std::max(max_key_length_, entry.key.size());
                    entries.push_back(std::move(entry));
                }
            }
        }
        if (end == std::string::npos) {
            break;
        }
        start = end + 1;
    }

    std::sort(entries.begin(), entries.end(), [](const Entry& left, const Entry& right) {
        if (left.weight != right.weight) {
            return left.weight > right.weight;
        }
        if (left.key != right.key) {
            return left.key < right.key;
        }
        return left.word < right.word;
    });

    for (auto& entry : entries) {
        auto& bucket = table_[entry.key];
        if (std::find(bucket.begin(), bucket.end(), entry.word) == bucket.end()) {
            bucket.push_back(std::move(entry.word));
        }
    }

    loaded_ = !table_.empty();
    LOG_INFO("loaded pinyin dictionary: {} entries from {}", entries.size(), dictionary_path.string());
    return loaded_;
}

bool PinyinIme::loaded() const {
    return loaded_;
}

std::vector<std::string> PinyinIme::candidates(const std::string& buffer,
                                               std::size_t max_candidates,
                                               std::size_t& matched_length) const {
    matched_length = 0;
    if (!loaded_ || buffer.empty() || max_candidates == 0) {
        return {};
    }

    const std::size_t max_length = std::min(buffer.size(), max_key_length_);
    for (std::size_t length = max_length; length > 0; --length) {
        const auto it = table_.find(buffer.substr(0, length));
        if (it != table_.end() && !it->second.empty()) {
            matched_length = length;
            std::vector<std::string> result;
            const std::size_t count = std::min(max_candidates, it->second.size());
            result.assign(it->second.begin(), it->second.begin() + static_cast<std::ptrdiff_t>(count));
            return result;
        }
    }
    return {};
}

} // namespace ime
