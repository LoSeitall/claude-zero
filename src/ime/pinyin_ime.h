/*
 * Claude Zero
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstddef>
#include <filesystem>
#include <string>
#include <unordered_map>
#include <vector>

namespace ime {

class PinyinIme {
public:
    bool load(const std::filesystem::path& dictionary_path);
    bool loaded() const;

    // Returns up to max_candidates candidates for the leading pinyin key in
    // buffer. matched_length receives the number of consumed bytes of buffer.
    std::vector<std::string> candidates(const std::string& buffer,
                                        std::size_t max_candidates,
                                        std::size_t& matched_length) const;

private:
    std::unordered_map<std::string, std::vector<std::string>> table_;
    std::size_t max_key_length_{0};
    bool loaded_{false};
};

} // namespace ime
