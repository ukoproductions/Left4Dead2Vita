// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

#include "dmx.h"

#include <cstdlib>
#include <cstring>

namespace dmx {

namespace {

struct Reader {
    const std::vector<uint8_t>& b;
    size_t p = 0;
    bool bad = false;
    bool need(size_t n) {
        if (bad || p + n > b.size()) bad = true;
        return !bad;
    }
    int32_t i32() {
        if (!need(4)) return 0;
        int32_t v;
        std::memcpy(&v, b.data() + p, 4);
        p += 4;
        return v;
    }
    int16_t i16() {
        if (!need(2)) return 0;
        int16_t v;
        std::memcpy(&v, b.data() + p, 2);
        p += 2;
        return v;
    }
    float f32() {
        if (!need(4)) return 0;
        float v;
        std::memcpy(&v, b.data() + p, 4);
        p += 4;
        return v;
    }
    uint8_t u8() {
        if (!need(1)) return 0;
        return b[p++];
    }
    std::string cstr() {
        if (bad) return {};
        const void* z = std::memchr(b.data() + p, 0, b.size() - p);
        if (!z) {
            bad = true;
            return {};
        }
        const size_t e = static_cast<const uint8_t*>(z) - b.data();
        std::string s(reinterpret_cast<const char*>(b.data() + p), e - p);
        p = e + 1;
        return s;
    }
};

}  // namespace

bool parse(const std::vector<uint8_t>& bytes, Document* out, std::string* err) {
    auto fail = [&](const std::string& why) {
        if (err) *err = why;
        return false;
    };
    *out = Document();
    Reader r{bytes};
    const std::string header = r.cstr();
    const size_t bp = header.find("encoding binary ");
    if (r.bad || bp == std::string::npos) return fail("not a binary DMX file");
    const int ver = std::atoi(header.c_str() + bp + 16);
    if (ver < 2 || ver > 5) return fail("unsupported binary DMX version " + std::to_string(ver));
    const size_t fp = header.find("format ");
    if (fp != std::string::npos) {
        size_t e = header.find(' ', fp + 7);
        out->format = header.substr(fp + 7, e == std::string::npos ? std::string::npos : e - fp - 7);
    }
    out->version = ver;
    const int nstr = ver >= 4 ? r.i32() : r.i16();
    if (nstr < 0 || nstr > 1000000) return fail("bad string count");
    std::vector<std::string> dict(static_cast<size_t>(nstr));
    for (auto& s : dict) s = r.cstr();
    auto sidx = [&]() -> std::string {
        const int i = ver >= 5 ? r.i32() : r.i16();
        if (i < 0 || i >= nstr) {
            r.bad = true;
            return {};
        }
        return dict[static_cast<size_t>(i)];
    };
    const int nel = r.i32();
    if (r.bad || nel < 0 || nel > 1000000) return fail("bad element count");
    out->elements.resize(static_cast<size_t>(nel));
    for (Element& e : out->elements) {
        e.type = sidx();
        e.name = ver >= 4 ? sidx() : r.cstr();
        if (!r.need(16)) break;
        r.p += 16;  // id
    }
    if (r.bad) return fail("truncated element headers");
    auto scalar = [&](uint8_t t, Value& v) {
        switch (t) {
            case AT_ELEMENT: v.elements.push_back(r.i32()); break;
            case AT_INT: case AT_TIME: v.num.push_back(static_cast<float>(r.i32())); break;
            case AT_FLOAT: v.num.push_back(r.f32()); break;
            case AT_BOOL: v.num.push_back(r.u8() ? 1.f : 0.f); break;
            case AT_STRING: v.str.push_back(ver >= 4 ? sidx() : r.cstr()); break;
            case AT_VOID: {
                const int n = r.i32();
                if (n < 0 || !r.need(static_cast<size_t>(n))) return false;
                r.p += static_cast<size_t>(n);
                break;
            }
            case AT_COLOR:
                for (int k = 0; k < 4; ++k) v.num.push_back(static_cast<float>(r.u8()));
                break;
            case AT_VECTOR2: case AT_VECTOR3: case AT_VECTOR4: case AT_QANGLE: case AT_QUATERNION: case AT_VMATRIX: {
                const int n = t == AT_VECTOR2 ? 2 : t == AT_VECTOR3 || t == AT_QANGLE ? 3 : t == AT_VMATRIX ? 16 : 4;
                for (int k = 0; k < n; ++k) v.num.push_back(r.f32());
                break;
            }
            default: return false;
        }
        return !r.bad;
    };
    for (Element& e : out->elements) {
        const int na = r.i32();
        if (na < 0 || na > 100000) return fail("bad attribute count");
        for (int a = 0; a < na; ++a) {
            const std::string name = sidx();
            const uint8_t t = r.u8();
            Value v;
            if (t > kArrayBase) {
                v.array = true;
                v.type = static_cast<uint8_t>(t - kArrayBase);
                const int n = r.i32();
                if (n < 0 || n > 1000000) return fail("bad array size");
                for (int k = 0; k < n; ++k) {
                    // [SDK] string arrays are stored inline, not through the dictionary.
                    if (v.type == AT_STRING) v.str.push_back(r.cstr());
                    else if (!scalar(v.type, v)) return fail("bad array value in " + e.name + "." + name);
                }
            } else {
                v.type = t;
                if (!scalar(t, v)) return fail("bad value type " + std::to_string(t) + " in " + e.name + "." + name);
            }
            e.attr[name] = std::move(v);
        }
        if (r.bad) return fail("truncated attributes");
    }
    return true;
}

}  // namespace dmx
