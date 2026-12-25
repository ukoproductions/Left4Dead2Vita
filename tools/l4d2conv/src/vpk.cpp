// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

#include "vpk.h"

#include <cctype>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>

namespace vpk {

std::string normalize_path(std::string_view p) {
    std::string r;
    r.reserve(p.size());
    for (char c : p) {
        char d = c == '\\' ? '/' : static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        if (d == '/' && (r.empty() || r.back() == '/')) continue;
        r.push_back(d);
    }
    while (r.size() >= 2 && r[0] == '.' && r[1] == '/') r.erase(0, 2);
    return r;
}

namespace {

uint32_t rd32(const uint8_t* p) { return p[0] | (p[1] << 8) | (p[2] << 16) | (static_cast<uint32_t>(p[3]) << 24); }
uint16_t rd16(const uint8_t* p) { return static_cast<uint16_t>(p[0] | (p[1] << 8)); }

bool read_file_range(const std::string& path, uint64_t offset, uint32_t len, std::vector<uint8_t>& out, std::string* err) {
    std::ifstream f(std::filesystem::u8path(path), std::ios::binary);  // v0.52: UTF-8 names (gamefs.cpp)
    if (!f) { if (err) *err = "cannot open " + path; return false; }
    f.seekg(static_cast<std::streamoff>(offset));
    const size_t old = out.size();
    out.resize(old + len);
    if (len && !f.read(reinterpret_cast<char*>(out.data() + old), len)) {
        if (err) *err = "short read in " + path;
        out.resize(old);
        return false;
    }
    return true;
}

}  // namespace

bool Archive::open(const std::string& dir_path, std::string* error) {
    dir_path_ = dir_path;
    // A multi-part set is opened by its "<base>_dir.vpk"; data lives in "<base>_NNN.vpk". A
    // single-file VPK (how add-ons ship, e.g. addons/workshop/<id>.vpk) holds everything after
    // its tree (archive index 0x7FFF); it has no numbered archives, so base_ stays empty.
    auto ends_with = [&](const std::string& s) {
        return dir_path.size() >= s.size() && dir_path.compare(dir_path.size() - s.size(), s.size(), s) == 0;
    };
    if (ends_with("_dir.vpk")) {
        base_ = dir_path.substr(0, dir_path.size() - 8);
    } else if (ends_with(".vpk")) {
        base_.clear();
    } else {
        if (error) *error = "not a .vpk path: " + dir_path;
        return false;
    }

    std::ifstream f(std::filesystem::u8path(dir_path), std::ios::binary);
    if (!f) { if (error) *error = "cannot open " + dir_path; return false; }
    uint8_t hdr[28];
    if (!f.read(reinterpret_cast<char*>(hdr), 12)) { if (error) *error = "truncated header"; return false; }
    if (rd32(hdr) != 0x55AA1234u) { if (error) *error = "bad VPK signature in " + dir_path; return false; }
    version_ = static_cast<int>(rd32(hdr + 4));
    const uint32_t tree_size = rd32(hdr + 8);
    uint32_t header_size = 12;
    if (version_ == 2) {
        if (!f.read(reinterpret_cast<char*>(hdr + 12), 16)) { if (error) *error = "truncated v2 header"; return false; }
        header_size = 28;
    } else if (version_ != 1) {
        if (error) *error = "unsupported VPK version " + std::to_string(version_);
        return false;
    }
    tree_.resize(tree_size);
    if (!f.read(reinterpret_cast<char*>(tree_.data()), tree_size)) { if (error) *error = "truncated tree"; return false; }
    data_offset_ = header_size + tree_size;

    size_t p = 0;
    auto cstr = [&](std::string& s) -> bool {
        const size_t start = p;
        while (p < tree_.size() && tree_[p] != 0) ++p;
        if (p >= tree_.size()) return false;
        s.assign(reinterpret_cast<const char*>(&tree_[start]), p - start);
        ++p;
        return true;
    };
    std::string ext, dir, name;
    for (;;) {
        if (!cstr(ext)) goto bad;
        if (ext.empty()) break;
        for (;;) {
            if (!cstr(dir)) goto bad;
            if (dir.empty()) break;
            for (;;) {
                if (!cstr(name)) goto bad;
                if (name.empty()) break;
                if (p + 18 > tree_.size()) goto bad;
                Entry e;
                e.crc = rd32(&tree_[p]);
                e.preload_length = rd16(&tree_[p + 4]);
                e.archive = rd16(&tree_[p + 6]);
                e.offset = rd32(&tree_[p + 8]);
                e.length = rd32(&tree_[p + 12]);
                const uint16_t term = rd16(&tree_[p + 16]);
                p += 18;
                if (term != 0xFFFF) goto bad;
                e.preload_offset = static_cast<uint32_t>(p);
                p += e.preload_length;
                if (p > tree_.size()) goto bad;
                std::string full;
                if (dir != " ") { full = dir; full += '/'; }
                full += name;
                if (ext != " ") { full += '.'; full += ext; }
                entries_[normalize_path(full)] = e;
            }
        }
    }
    return true;
bad:
    if (error) *error = "corrupt VPK directory tree in " + dir_path;
    entries_.clear();
    return false;
}

const Entry* Archive::find(std::string_view path) const {
    auto it = entries_.find(normalize_path(path));
    return it == entries_.end() ? nullptr : &it->second;
}

bool Archive::read(const Entry& e, std::vector<uint8_t>& out, std::string* error) const {
    out.clear();
    out.insert(out.end(), tree_.begin() + e.preload_offset, tree_.begin() + e.preload_offset + e.preload_length);
    if (e.length == 0) return true;
    if (e.archive == 0x7FFF) return read_file_range(dir_path_, uint64_t(data_offset_) + e.offset, e.length, out, error);
    if (base_.empty()) {
        if (error) *error = "single-file VPK entry points at archive " + std::to_string(e.archive) + ": " + dir_path_;
        return false;
    }
    char num[16];
    std::snprintf(num, sizeof num, "_%03u.vpk", static_cast<unsigned>(e.archive));
    return read_file_range(base_ + num, e.offset, e.length, out, error);
}

bool Archive::read(std::string_view path, std::vector<uint8_t>& out, std::string* error) const {
    const Entry* e = find(path);
    if (!e) { if (error) *error = "not found: " + std::string(path); return false; }
    return read(*e, out, error);
}

}  // namespace vpk
