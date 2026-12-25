// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

#include "scenes.h"

#include <cctype>
#include <cstring>

#include "preview.h"

namespace scenes {

namespace {
// The LZMA decoder, after the format's public-domain specification.
struct Range {
    const uint8_t* p;
    const uint8_t* e;
    uint32_t range = 0xFFFFFFFFu, code = 0;
    bool bad = false;
    uint8_t next() {
        if (p >= e) {
            bad = true;
            return 0;
        }
        return *p++;
    }
    void normalize() {
        if (range < (1u << 24)) {
            range <<= 8;
            code = (code << 8) | next();
        }
    }
    unsigned bit(uint16_t& pr) {
        const uint32_t bound = (range >> 11) * pr;
        unsigned s;
        if (code < bound) {
            range = bound;
            pr = static_cast<uint16_t>(pr + ((2048 - pr) >> 5));
            s = 0;
        } else {
            range -= bound;
            code -= bound;
            pr = static_cast<uint16_t>(pr - (pr >> 5));
            s = 1;
        }
        normalize();
        return s;
    }
    unsigned direct(int n) {
        unsigned r = 0;
        while (n-- > 0) {
            range >>= 1;
            code -= range;
            const uint32_t t = 0u - (code >> 31);
            code += range & t;
            normalize();
            r = (r << 1) + t + 1;
        }
        return r;
    }
    unsigned tree(uint16_t* pr, int n) {
        unsigned m = 1;
        for (int i = 0; i < n; ++i) m = (m << 1) + bit(pr[m]);
        return m - (1u << n);
    }
    unsigned rtree(uint16_t* pr, int n) {
        unsigned m = 1, s = 0;
        for (int i = 0; i < n; ++i) {
            const unsigned b = bit(pr[m]);
            m = (m << 1) + b;
            s |= b << i;
        }
        return s;
    }
};
struct Len {
    uint16_t choice, choice2, low[16][8], mid[16][8], high[256];
    unsigned get(Range& r, unsigned ps) {
        if (!r.bit(choice)) return r.tree(low[ps], 3);
        if (!r.bit(choice2)) return 8 + r.tree(mid[ps], 3);
        return 16 + r.tree(high, 8);
    }
};
}  // namespace

bool lzma(const uint8_t* props, const uint8_t* in, size_t in_size, std::vector<uint8_t>* out, size_t out_size) {
    unsigned d = props[0];
    if (d >= 225 || in_size < 5 || out_size > (64u << 20)) return false;
    const unsigned lc = d % 9;
    d /= 9;
    const unsigned pb = d / 5, lp = d % 5;
    struct Probs {
        uint16_t match[12][16], rep[12], rep0[12], rep1[12], rep2[12], rep0long[12][16];
        uint16_t slot[4][64], align[16], pos[1 + 128 - 14];
        Len len, replen;
    };
    std::vector<uint16_t> store(sizeof(Probs) / 2, 1024), lit(static_cast<size_t>(0x300) << (lc + lp), 1024);
    Probs& P = *reinterpret_cast<Probs*>(store.data());
    Range r{in + 1, in + in_size};
    for (int i = 0; i < 4; ++i) r.code = (r.code << 8) | r.next();
    out->clear();
    out->reserve(out_size);
    unsigned state = 0;
    uint32_t rep0 = 0, rep1 = 0, rep2 = 0, rep3 = 0;
    while (out->size() < out_size && !r.bad) {
        const unsigned ps = static_cast<unsigned>(out->size()) & ((1u << pb) - 1);
        if (!r.bit(P.match[state][ps])) {
            const unsigned prev = out->empty() ? 0 : out->back();
            const size_t ls = ((out->size() & ((1u << lp) - 1)) << lc) + (prev >> (8 - lc));
            uint16_t* pr = &lit[0x300 * ls];
            unsigned sym = 1;
            if (state >= 7) {
                if (rep0 >= out->size()) return false;
                unsigned mb = (*out)[out->size() - rep0 - 1];
                do {
                    const unsigned m = (mb >> 7) & 1;
                    mb <<= 1;
                    const unsigned b = r.bit(pr[((1 + m) << 8) + sym]);
                    sym = (sym << 1) | b;
                    if (m != b) break;
                } while (sym < 0x100);
            }
            while (sym < 0x100) sym = (sym << 1) | r.bit(pr[sym]);
            out->push_back(static_cast<uint8_t>(sym));
            state = state < 4 ? 0 : state < 10 ? state - 3 : state - 6;
            continue;
        }
        unsigned len;
        if (r.bit(P.rep[state])) {
            if (out->empty()) return false;
            if (!r.bit(P.rep0[state])) {
                if (!r.bit(P.rep0long[state][ps])) {
                    state = state < 7 ? 9 : 11;
                    if (rep0 >= out->size()) return false;
                    out->push_back((*out)[out->size() - rep0 - 1]);
                    continue;
                }
            } else {
                uint32_t dist;
                if (!r.bit(P.rep1[state])) dist = rep1;
                else {
                    if (!r.bit(P.rep2[state])) dist = rep2;
                    else {
                        dist = rep3;
                        rep3 = rep2;
                    }
                    rep2 = rep1;
                }
                rep1 = rep0;
                rep0 = dist;
            }
            len = P.replen.get(r, ps);
            state = state < 7 ? 8 : 11;
        } else {
            rep3 = rep2;
            rep2 = rep1;
            rep1 = rep0;
            len = P.len.get(r, ps);
            state = state < 7 ? 7 : 10;
            const unsigned slot = r.tree(P.slot[len > 3 ? 3 : len], 6);
            if (slot < 4) rep0 = slot;
            else {
                const int nd = static_cast<int>(slot >> 1) - 1;
                rep0 = (2 | (slot & 1)) << nd;
                if (slot < 14) rep0 += r.rtree(P.pos + rep0 - slot, nd);
                else {
                    rep0 += r.direct(nd - 4) << 4;
                    rep0 += r.rtree(P.align, 4);
                }
            }
            if (rep0 == 0xFFFFFFFFu) break;
        }
        len += 2;
        if (rep0 >= out->size()) return false;
        for (unsigned k = 0; k < len && out->size() < out_size; ++k) out->push_back((*out)[out->size() - rep0 - 1]);
    }
    return out->size() == out_size;
}

namespace {
struct Reader {
    const uint8_t* b;
    size_t n, i = 0;
    bool ok = true;
    template <class T>
    T get() {
        T v{};
        if (i + sizeof(T) > n) {
            ok = false;
            return v;
        }
        std::memcpy(&v, b + i, sizeof(T));
        i += sizeof(T);
        return v;
    }
    int u8() { return get<uint8_t>(); }
    int s16() { return get<int16_t>(); }
    float f32() { return get<float>(); }
};
}  // namespace

bool Image::open(std::vector<uint8_t> bytes) {
    b_.clear();
    str_.clear();
    entry_.clear();
    Reader r{bytes.data(), bytes.size()};
    if (bytes.size() < 20 || std::memcmp(bytes.data(), "VSIF", 4) != 0) return false;
    r.i = 4;
    version_ = r.get<uint32_t>();
    const uint32_t ns = r.get<uint32_t>(), nstr = r.get<uint32_t>(), at = r.get<uint32_t>();
    if (version_ != 3 || ns > 200000 || nstr > 200000) return false;
    for (uint32_t k = 0; k < nstr; ++k) str_.push_back(r.get<uint32_t>());
    r.i = at;
    for (uint32_t k = 0; k < ns && r.ok; ++k) {
        entry_[r.get<uint32_t>()] = static_cast<uint32_t>(at + k * 16);
        r.i += 12;
    }
    if (!r.ok) return false;
    b_ = std::move(bytes);
    return true;
}

std::string Image::str(int i) const {
    if (i < 0 || static_cast<size_t>(i) >= str_.size() || str_[static_cast<size_t>(i)] >= b_.size()) return std::string();
    const char* c = reinterpret_cast<const char*>(b_.data() + str_[static_cast<size_t>(i)]);
    return std::string(c, strnlen(c, b_.size() - str_[static_cast<size_t>(i)]));
}

bool Image::find(const std::string& name, Scene* out, std::string* err) const {
    err->clear();
    std::string key = name;
    for (char& c : key) c = c == '/' ? '\\' : static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    const auto it = entry_.find(preview::crc32(reinterpret_cast<const uint8_t*>(key.data()), key.size()));
    return it != entry_.end() && read(it->second, out, err);
}

bool Image::read(uint32_t entry, Scene* out, std::string* err) const {
    *out = Scene();
    Reader e{b_.data(), b_.size(), entry + 4u};
    const uint32_t off = e.get<uint32_t>(), len = e.get<uint32_t>(), sum = e.get<uint32_t>();
    auto fail = [&](const char* w) {
        *err = w;
        return false;
    };
    if (!e.ok || static_cast<size_t>(off) + len > b_.size() || static_cast<size_t>(sum) + 8 > b_.size()) return fail("bad entry");
    e.i = sum;
    out->ms = e.get<uint32_t>();
    out->last_speech_ms = e.get<uint32_t>();
    std::vector<uint8_t> raw;
    const uint8_t* d = b_.data() + off;
    size_t n = len;
    if (n > 17 && std::memcmp(d, "LZMA", 4) == 0) {  // [SDK] lzma_header_t: id, size, packed size, properties
        uint32_t size, packed;
        std::memcpy(&size, d + 4, 4);
        std::memcpy(&packed, d + 8, 4);
        if (packed > n - 17 || !lzma(d + 12, d + 17, packed, &raw, size)) return fail("bad LZMA data");
        d = raw.data();
        n = raw.size();
    }
    if (n < 9 || std::memcmp(d, "bvcd", 4) != 0) return fail("not a compiled scene");
    Reader r{d, n, 4};
    r.u8();
    r.get<uint32_t>();
    auto curve = [&](std::vector<Sample>* v) {
        for (int k = r.u8(); k > 0 && r.ok; --k) {
            Sample s;
            s.time = r.f32();
            s.value = static_cast<float>(r.u8()) / 255.f;
            v->push_back(s);
        }
    };
    auto event = [&](Event* v) {
        v->type = r.u8();
        v->name = str(r.s16());
        v->start = r.f32();
        v->end = r.f32();
        v->param = str(r.s16());
        v->param2 = str(r.s16());
        v->param3 = str(r.s16());
        curve(&v->ramp);
        r.u8();  // [SDK] IsResumeCondition, IsLockBodyFacing, IsFixedLength, GetActive
        r.f32();
        for (int pass = 0; pass < 2; ++pass)
            for (int k = r.u8(); k > 0 && r.ok; --k) {
                r.s16();
                r.u8();
            }
        for (std::vector<Tag>* tags : {&v->playback, &v->original})
            for (int k = r.u8(); k > 0 && r.ok; --k) {
                r.s16();
                Tag t;
                t.at = static_cast<float>(r.get<uint16_t>()) / 4096.f;
                tags->push_back(t);
            }
        if (v->type == GESTURE) r.f32();
        if (r.u8() == 1) {
            r.s16();
            r.s16();
        }
        for (int k = r.u8(); k > 0 && r.ok; --k) {  // flex animation tracks
            r.s16();
            const int fl = r.u8();
            r.f32();
            r.f32();
            for (int pass = 0; pass < ((fl & 2) ? 2 : 1); ++pass)
                for (int q = r.s16(); q > 0 && r.ok; --q) {
                    r.f32();
                    r.u8();
                    r.get<uint16_t>();
                }
        }
        if (v->type == LOOP) r.u8();
        if (v->type == SPEAK) {
            r.u8();
            r.s16();
            r.u8();
        }
    };
    for (int k = r.u8(); k > 0 && r.ok; --k) {
        out->events.emplace_back();
        event(&out->events.back());
    }
    for (int k = r.u8(); k > 0 && r.ok; --k) {
        Actor a;
        a.name = str(r.s16());
        for (int c = r.u8(); c > 0 && r.ok; --c) {
            r.s16();
            for (int q = r.u8(); q > 0 && r.ok; --q) {
                a.events.emplace_back();
                event(&a.events.back());
            }
            r.u8();  // active or not: see scenes.h
        }
        r.u8();
        out->actors.push_back(std::move(a));
    }
    return r.ok ? true : fail("truncated scene");
}

}  // namespace scenes
