// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// The wire codec: a writer and a reader over fixed buffers, little-endian, byte-aligned. [Ours]
//
// The reader is the security boundary for everything that comes off the network
// (docs/PLAN_multiplayer.md): every read is bounds-checked, and a read past the end or a value
// outside its allowed range fails the reader for good. A failed reader hands back zeros, and the
// caller drops the whole packet. Nothing here allocates, and no size read from the network
// sizes a buffer.
#pragma once

#include <stddef.h>
#include <stdint.h>
#include <string.h>

namespace net {

// The largest datagram we send or accept. Below the usual 1280-byte IPv6 minimum MTU, and well
// inside one Wi-Fi frame, so nothing is fragmented on the way.
constexpr size_t kMaxPacket = 1200;

class Writer {
public:
    Writer(uint8_t* buf, size_t cap) : b_(buf), cap_(cap) {}
    bool ok() const { return ok_; }
    size_t size() const { return n_; }
    size_t left() const { return cap_ - n_; }
    const uint8_t* data() const { return b_; }

    void u8(uint8_t v) { put(&v, 1); }
    void u16(uint16_t v) {
        const uint8_t t[2] = {static_cast<uint8_t>(v), static_cast<uint8_t>(v >> 8)};
        put(t, 2);
    }
    void u32(uint32_t v) {
        const uint8_t t[4] = {static_cast<uint8_t>(v), static_cast<uint8_t>(v >> 8), static_cast<uint8_t>(v >> 16),
                              static_cast<uint8_t>(v >> 24)};
        put(t, 4);
    }
    void i16(int16_t v) { u16(static_cast<uint16_t>(v)); }
    void i32(int32_t v) { u32(static_cast<uint32_t>(v)); }
    void f32(float v) {
        uint32_t u;
        memcpy(&u, &v, 4);
        u32(u);
    }
    void bytes(const void* p, size_t n) { put(p, n); }
    void zeros(size_t n) {
        if (!room(n)) return;
        memset(b_ + n_, 0, n);
        n_ += n;
    }
    // A string: a length byte, then up to `max_len` bytes (longer ones are cut, on a UTF-8
    // character boundary).
    void str(const char* s, size_t max_len) {
        size_t n = s ? strlen(s) : 0;
        if (max_len > 255) max_len = 255;
        if (n > max_len) {
            n = max_len;
            while (n > 0 && (static_cast<uint8_t>(s[n]) & 0xC0) == 0x80) --n;  // don't split a character
        }
        u8(static_cast<uint8_t>(n));
        put(s, n);
    }
    // A value in [lo, hi] as 16 bits (clamped).
    void unorm16(float v, float lo, float hi) {
        float t = (v - lo) / (hi - lo);
        if (!(t >= 0.f)) t = 0.f;  // also NaN
        if (t > 1.f) t = 1.f;
        u16(static_cast<uint16_t>(t * 65535.f + 0.5f));
    }
    // An angle in degrees, any range, as 16 bits.
    void angle16(float deg) {
        float t = deg / 360.f;
        t -= static_cast<float>(static_cast<int>(t));
        if (t < 0) t += 1.f;
        if (!(t >= 0.f && t < 1.f)) t = 0.f;
        u16(static_cast<uint16_t>(static_cast<uint32_t>(t * 65536.f + 0.5f) & 0xFFFFu));
    }
    // Writing at a known offset (a length filled in afterwards).
    void patch_u16(size_t at, uint16_t v) {
        if (at + 2 > n_) {
            ok_ = false;
            return;
        }
        b_[at] = static_cast<uint8_t>(v);
        b_[at + 1] = static_cast<uint8_t>(v >> 8);
    }

private:
    bool room(size_t n) {
        if (!ok_ || n > cap_ - n_) {
            ok_ = false;
            return false;
        }
        return true;
    }
    void put(const void* p, size_t n) {
        if (!room(n)) return;
        if (n) memcpy(b_ + n_, p, n);
        n_ += n;
    }
    uint8_t* b_;
    size_t cap_, n_ = 0;
    bool ok_ = true;
};

class Reader {
public:
    Reader(const uint8_t* buf, size_t n) : b_(buf), n_(n) {}
    bool ok() const { return ok_; }
    void fail() { ok_ = false; }
    size_t left() const { return ok_ ? n_ - pos_ : 0; }
    bool at_end() const { return ok_ && pos_ == n_; }
    size_t pos() const { return pos_; }

    uint8_t u8() {
        uint8_t v = 0;
        get(&v, 1);
        return v;
    }
    uint16_t u16() {
        uint8_t t[2] = {};
        get(t, 2);
        return static_cast<uint16_t>(t[0] | (t[1] << 8));
    }
    uint32_t u32() {
        uint8_t t[4] = {};
        get(t, 4);
        return static_cast<uint32_t>(t[0]) | (static_cast<uint32_t>(t[1]) << 8) | (static_cast<uint32_t>(t[2]) << 16) |
               (static_cast<uint32_t>(t[3]) << 24);
    }
    int16_t i16() { return static_cast<int16_t>(u16()); }
    int32_t i32() { return static_cast<int32_t>(u32()); }
    // A float; NaN and infinity fail the reader.
    float f32() {
        const uint32_t u = u32();
        float v;
        memcpy(&v, &u, 4);
        if ((u & 0x7F800000u) == 0x7F800000u) {
            fail();
            return 0.f;
        }
        return ok_ ? v : 0.f;
    }
    // A value that must be at most `max`.
    uint8_t u8_max(uint8_t max) {
        const uint8_t v = u8();
        if (v > max) fail();
        return ok_ ? v : 0;
    }
    uint16_t u16_max(uint16_t max) {
        const uint16_t v = u16();
        if (v > max) fail();
        return ok_ ? v : 0;
    }
    bool boolean() { return u8_max(1) != 0; }
    void bytes(void* out, size_t n) { get(out, n); }
    void skip(size_t n) {
        if (!ok_ || n > n_ - pos_) {
            fail();
            return;
        }
        pos_ += n;
    }
    // The next `n` bytes in place (valid while the packet buffer is), or null and a failed
    // reader when fewer are left.
    const uint8_t* take(size_t n) {
        if (!ok_ || n > n_ - pos_) {
            fail();
            return nullptr;
        }
        const uint8_t* p = b_ + pos_;
        pos_ += n;
        return p;
    }
    // A sub-reader over the next `n` bytes (a message body); this reader moves past them.
    Reader sub(size_t n) {
        if (!ok_ || n > n_ - pos_) {
            fail();
            return Reader(nullptr, 0, false);
        }
        Reader r(b_ + pos_, n);
        pos_ += n;
        return r;
    }
    // A string into `out` (capacity `cap`, NUL-terminated). It fails the reader when it is
    // longer than cap - 1 or than `max_len`, or holds anything but printable UTF-8: no control
    // characters, no NULs, well-formed sequences only.
    void str(char* out, size_t cap, size_t max_len) {
        if (cap) out[0] = 0;
        const size_t n = u8();
        if (!ok_ || n > max_len || n + 1 > cap || n > n_ - pos_) {
            fail();
            if (cap) out[0] = 0;
            return;
        }
        const uint8_t* s = b_ + pos_;
        if (!printable_utf8(s, n)) {
            fail();
            return;
        }
        memcpy(out, s, n);
        out[n] = 0;
        pos_ += n;
    }
    float unorm16(float lo, float hi) { return lo + (hi - lo) * (static_cast<float>(u16()) / 65535.f); }
    float angle16() { return static_cast<float>(u16()) * (360.f / 65536.f); }

    static bool printable_utf8(const uint8_t* s, size_t n) {
        for (size_t i = 0; i < n;) {
            const uint8_t c = s[i];
            if (c < 0x80) {
                if (c < 0x20 || c == 0x7F) return false;
                ++i;
                continue;
            }
            size_t len;
            uint32_t cp;
            if ((c & 0xE0) == 0xC0) {
                len = 2;
                cp = c & 0x1Fu;
            } else if ((c & 0xF0) == 0xE0) {
                len = 3;
                cp = c & 0x0Fu;
            } else if ((c & 0xF8) == 0xF0) {
                len = 4;
                cp = c & 0x07u;
            } else {
                return false;
            }
            if (len > n - i) return false;
            for (size_t k = 1; k < len; ++k) {
                if ((s[i + k] & 0xC0) != 0x80) return false;
                cp = (cp << 6) | (s[i + k] & 0x3Fu);
            }
            // Overlong forms, surrogates, past U+10FFFF and the C1 controls are refused.
            static const uint32_t kMin[5] = {0, 0, 0x80, 0x800, 0x10000};
            if (cp < kMin[len] || cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF) || (cp >= 0x80 && cp < 0xA0)) return false;
            i += len;
        }
        return true;
    }

private:
    Reader(const uint8_t* buf, size_t n, bool ok) : b_(buf), n_(n), ok_(ok) {}
    void get(void* out, size_t n) {
        if (!ok_ || n > n_ - pos_) {
            ok_ = false;
            memset(out, 0, n);
            return;
        }
        memcpy(out, b_ + pos_, n);
        pos_ += n;
    }
    const uint8_t* b_;
    size_t n_, pos_ = 0;
    bool ok_ = true;
};

}  // namespace net
