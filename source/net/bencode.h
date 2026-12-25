// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v0.67.0 "bencoding", the notation of the BitTorrent DHT's messages (BEP 3): a reader over a received packet and
// a writer into a fixed buffer. [Ours]
//
// The reader is a security boundary, as wire.h is: it only ever looks inside the packet, refuses lists and
// dictionaries nested deeper than those messages nest them, and copies and allocates nothing.
#pragma once

#include <stddef.h>
#include <stdint.h>
#include <string.h>

namespace net {
namespace ben {

constexpr int kMaxDepth = 5;

// One value, in place.
struct Item {
    enum Type : uint8_t { None, Int, Str, List, Dict } type = None;
    const uint8_t* p = nullptr;  // Str: its bytes; List and Dict: what stands between their two marks
    size_t n = 0;
    int64_t i = 0;
    bool is(const char* s) const { return type == Str && n == strlen(s) && (n == 0 || memcmp(p, s, n) == 0); }
};

// The value at `at`, which moves past it. False: that is no value, or one that is nested too deep.
inline bool read(const uint8_t*& at, const uint8_t* end, Item* out, int depth = 0) {
    *out = Item();
    if (at >= end || depth > kMaxDepth) return false;
    const uint8_t c = *at;
    if (c >= '0' && c <= '9') {
        size_t n = 0;
        for (int digits = 0; at < end && *at >= '0' && *at <= '9'; ++at) {
            if (++digits > 5) return false;
            n = n * 10 + static_cast<size_t>(*at - '0');
        }
        if (at >= end || *at != ':') return false;
        ++at;
        if (n > static_cast<size_t>(end - at)) return false;
        out->type = Item::Str;
        out->p = at;
        out->n = n;
        at += n;
        return true;
    }
    if (c == 'i') {
        ++at;
        const bool below = at < end && *at == '-';
        if (below) ++at;
        int64_t v = 0;
        int digits = 0;
        for (; at < end && *at >= '0' && *at <= '9'; ++at) {
            if (++digits > 18) return false;
            v = v * 10 + (*at - '0');
        }
        if (!digits || at >= end || *at != 'e') return false;
        ++at;
        out->type = Item::Int;
        out->i = below ? -v : v;
        return true;
    }
    if (c != 'l' && c != 'd') return false;
    ++at;
    const uint8_t* const from = at;
    Item k;
    while (at < end && *at != 'e') {
        if (c == 'd' && (*at < '0' || *at > '9')) return false;  // a key is a string
        if (!read(at, end, &k, depth + 1)) return false;
        if (c == 'd' && !read(at, end, &k, depth + 1)) return false;
    }
    if (at >= end) return false;
    out->type = c == 'l' ? Item::List : Item::Dict;
    out->p = from;
    out->n = static_cast<size_t>(at - from);
    ++at;
    return true;
}

// The value of `key` in a dictionary that `read` gave.
inline bool find(const Item& dict, const char* key, Item* out) {
    *out = Item();
    if (dict.type != Item::Dict) return false;
    const uint8_t* at = dict.p;
    const uint8_t* const end = dict.p + dict.n;
    Item k, v;
    while (at < end) {
        if (!read(at, end, &k) || !read(at, end, &v)) return false;
        if (k.is(key)) {
            *out = v;
            return true;
        }
    }
    return false;
}

// Writing. Keys of a dictionary go in their byte order (BEP 3), which is the caller's to keep.
class Out {
public:
    Out(uint8_t* buf, size_t cap) : b_(buf), cap_(cap) {}
    bool ok() const { return ok_; }
    size_t size() const { return ok_ ? n_ : 0; }
    void raw(const char* s) { put(s, strlen(s)); }  // "d", "e", "i1e", "1:q"
    void str(const void* p, size_t n) {
        char t[8];
        size_t k = sizeof t;
        t[--k] = ':';
        size_t v = n;
        do t[--k] = static_cast<char>('0' + v % 10), v /= 10;
        while (v && k);
        put(t + k, sizeof t - k);
        put(p, n);
    }
    void str(const char* s) { str(s, strlen(s)); }

private:
    void put(const void* p, size_t n) {
        if (!ok_ || n > cap_ - n_) {
            ok_ = false;
            return;
        }
        if (n) memcpy(b_ + n_, p, n);
        n_ += n;
    }
    uint8_t* b_;
    size_t cap_, n_ = 0;
    bool ok_ = true;
};

}  // namespace ben
}  // namespace net
