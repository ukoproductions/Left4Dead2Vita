// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// Valve VPK (v1 and v2) archive reader: directory tree in "<name>_dir.vpk", file data
// either inline after the tree (archive index 0x7FFF) or in "<name>_NNN.vpk".
// Read-only; files are read on demand.
#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace vpk {

// Lower-case, forward slashes, no leading "./" or "/", no duplicate slashes.
std::string normalize_path(std::string_view p);

struct Entry {
    uint32_t crc = 0;
    uint16_t archive = 0;          // 0x7FFF = data stored in the _dir.vpk after the tree
    uint32_t offset = 0;
    uint32_t length = 0;           // bytes stored in the archive (after the preload bytes)
    uint32_t preload_offset = 0;   // into the directory tree buffer
    uint16_t preload_length = 0;
};

class Archive {
public:
    // `dir_path` is the path of the "..._dir.vpk" file.
    bool open(const std::string& dir_path, std::string* error);

    const Entry* find(std::string_view path) const;  // path is normalized internally
    bool read(const Entry& e, std::vector<uint8_t>& out, std::string* error) const;
    bool read(std::string_view path, std::vector<uint8_t>& out, std::string* error) const;

    size_t size() const { return entries_.size(); }
    int version() const { return version_; }
    const std::string& dir_path() const { return dir_path_; }
    template <class F> void for_each(F f) const { for (const auto& kv : entries_) f(kv.first, kv.second); }

private:
    std::string dir_path_;
    std::string base_;  // dir_path without the "_dir.vpk" suffix
    int version_ = 0;
    uint32_t data_offset_ = 0;  // start of inline data in the dir file
    std::vector<uint8_t> tree_;
    std::unordered_map<std::string, Entry> entries_;
};

}  // namespace vpk
