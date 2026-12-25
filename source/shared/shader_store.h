// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v0.66.0 the compiled shaders kept between runs (render/shader_cache.cpp): the file's layout and
// the lookup, without any graphics calls so that the host tests can run it. [Ours]
//
// Our shaders are Cg text that the console's own compiler turns into programs while the game
// starts; that took 14 s for the world's and 4 s for the characters' (hardware log of 0.64.0).
// The compiler gives the same program for the same text, so it is kept: an entry is found by the
// text it was compiled from, and any change to a shader makes a new entry.
//
//   Header { magic "VSHC", version, stamp, count, bytes, sum }
//   count x { key (2 x u32), size, 0 }   then the programs' bytes, each padded to 4
//
// `stamp` names the vitaGL that wrote the programs' wrapping (vglGetShaderBinary): another one
// means the file is not read. `sum` covers everything after the header: a file cut short by a
// power loss, or damaged, is not read either (a bad program can hang the graphics processor).
#pragma once

#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include <vector>

namespace shaderstore {

constexpr uint32_t kMagic = 0x43485356u;  // "VSHC"
constexpr uint32_t kVersion = 1;
constexpr uint32_t kMaxEntries = 1024;
constexpr uint32_t kMaxProgram = 256 * 1024;

struct Header {
    uint32_t magic, version, stamp, count, bytes, sum;
};
struct Slot {
    uint32_t key_lo, key_hi, size, zero;
};
static_assert(sizeof(Header) == 24 && sizeof(Slot) == 16, "file layout");

// FNV-1a, 64 bits.
inline uint64_t hash(const void* p, size_t n, uint64_t h = 14695981039346656037ull) {
    const uint8_t* b = static_cast<const uint8_t*>(p);
    for (size_t i = 0; i < n; ++i) {
        h ^= b[i];
        h *= 1099511628211ull;
    }
    return h;
}

// The entry of a shader: its stage and its whole text (with its length).
inline uint64_t key(uint32_t stage, const char* text) {
    const uint32_t head[2] = {stage, static_cast<uint32_t>(strlen(text))};
    return hash(text, head[1], hash(head, sizeof head));
}

struct Entry {
    uint64_t key = 0;
    std::vector<uint8_t> bytes;
    bool used = false;  // asked for in this run
};

class Store {
  public:
    // The program compiled from the text of `k`, or null.
    const Entry* find(uint64_t k) {
        for (Entry& e : entries_)
            if (e.key == k) {
                e.used = true;
                return &e;
            }
        return nullptr;
    }
    void add(uint64_t k, const void* p, size_t n) {
        if (!n || n > kMaxProgram) return;
        Entry* e = nullptr;
        for (Entry& x : entries_)
            if (x.key == k) e = &x;
        if (!e) {
            if (entries_.size() >= kMaxEntries) return;
            entries_.emplace_back();
            e = &entries_.back();
            e->key = k;
        }
        e->bytes.assign(static_cast<const uint8_t*>(p), static_cast<const uint8_t*>(p) + n);
        e->used = true;
        changed_ = true;
    }
    // A program that would not load: compiled again, and replaced.
    void drop(uint64_t k) {
        for (size_t i = 0; i < entries_.size(); ++i)
            if (entries_[i].key == k) {
                entries_.erase(entries_.begin() + static_cast<long>(i));
                changed_ = true;
                return;
            }
    }
    size_t size() const { return entries_.size(); }
    bool changed() const { return changed_; }
    void saved() { changed_ = false; }

    // The file's entries. False (and nothing taken) unless all of it is in order.
    bool parse(const uint8_t* p, size_t n, uint32_t stamp) {
        Header h;
        if (!p || n < sizeof h) return false;
        memcpy(&h, p, sizeof h);
        if (h.magic != kMagic || h.version != kVersion || h.stamp != stamp || h.count > kMaxEntries) return false;
        if (h.bytes != n - sizeof h || h.bytes < h.count * sizeof(Slot)) return false;
        const uint64_t s = hash(p + sizeof h, h.bytes);
        if (h.sum != static_cast<uint32_t>(s ^ (s >> 32))) return false;
        std::vector<Entry> in(h.count);
        size_t at = sizeof h + h.count * sizeof(Slot);
        for (uint32_t i = 0; i < h.count; ++i) {
            Slot sl;
            memcpy(&sl, p + sizeof h + i * sizeof sl, sizeof sl);
            const size_t padded = (size_t(sl.size) + 3) & ~size_t(3);
            if (!sl.size || sl.size > kMaxProgram || padded > n - at) return false;
            in[i].key = uint64_t(sl.key_hi) << 32 | sl.key_lo;
            in[i].bytes.assign(p + at, p + at + sl.size);
            at += padded;
        }
        if (at != n) return false;
        entries_.swap(in);
        changed_ = false;
        return true;
    }
    // The file: the entries asked for in this run (`all`: every one). A shader whose text has
    // changed since is left out, so the file does not grow with every version of the game.
    std::vector<uint8_t> pack(uint32_t stamp, bool all = false) const {
        uint32_t count = 0;
        size_t bytes = 0;
        for (const Entry& e : entries_)
            if (all || e.used) {
                ++count;
                bytes += sizeof(Slot) + ((e.bytes.size() + 3) & ~size_t(3));
            }
        std::vector<uint8_t> out(sizeof(Header) + bytes, 0);
        size_t slot = sizeof(Header), at = sizeof(Header) + count * sizeof(Slot);
        for (const Entry& e : entries_) {
            if (!all && !e.used) continue;
            const Slot sl = {static_cast<uint32_t>(e.key), static_cast<uint32_t>(e.key >> 32), static_cast<uint32_t>(e.bytes.size()), 0};
            memcpy(out.data() + slot, &sl, sizeof sl);
            slot += sizeof sl;
            memcpy(out.data() + at, e.bytes.data(), e.bytes.size());
            at += (e.bytes.size() + 3) & ~size_t(3);
        }
        const uint64_t s = hash(out.data() + sizeof(Header), bytes);
        const Header h = {kMagic, kVersion, stamp, count, static_cast<uint32_t>(bytes), static_cast<uint32_t>(s ^ (s >> 32))};
        memcpy(out.data(), &h, sizeof h);
        return out;
    }

  private:
    std::vector<Entry> entries_;
    bool changed_ = false;
};

}  // namespace shaderstore
