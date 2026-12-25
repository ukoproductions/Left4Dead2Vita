// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

#include "ttf.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace ttf {

bool decode_vfont(const std::vector<uint8_t>& in, std::vector<uint8_t>* out) {
    static const char kMagic[] = "VFONT1";
    const size_t ml = 6;
    if (in.size() < ml + 1 + 4 || std::memcmp(in.data() + in.size() - ml, kMagic, ml) != 0) return false;
    const size_t salt = in[in.size() - ml - 1];
    if (in.size() < ml + salt + 4) return false;
    const size_t n = in.size() - ml - salt;  // the salt (its length byte last) precedes the magic
    out->resize(n);
    uint8_t key = in[0];  // decodes the first byte to 0x00
    for (size_t i = 0; i < n; ++i) {
        const uint8_t p = static_cast<uint8_t>(in[i] ^ key);
        (*out)[i] = p;
        key = static_cast<uint8_t>(in[i] + 0xA7);
    }
    return n >= 12 && (*out)[0] == 0 && (*out)[1] == 1 && (*out)[2] == 0 && (*out)[3] == 0;
}

uint16_t Font::u16(size_t o) const { return o + 2 <= d_.size() ? static_cast<uint16_t>((d_[o] << 8) | d_[o + 1]) : 0; }
uint32_t Font::u32(size_t o) const { return o + 4 <= d_.size() ? (uint32_t(u16(o)) << 16) | u16(o + 2) : 0; }

bool Font::load(const std::vector<uint8_t>& ttf, std::string* err) {
    d_ = ttf;
    auto fail = [&](const char* m) {
        if (err) *err = m;
        return false;
    };
    if (d_.size() < 12) return fail("too small");
    const int ntab = u16(4);
    size_t head = 0, hhea = 0, maxp = 0, os2 = 0;
    uint32_t loca_len = 0;
    for (int i = 0; i < ntab; ++i) {
        const size_t r = 12 + static_cast<size_t>(i) * 16;
        if (r + 16 > d_.size()) return fail("bad table directory");
        const std::string tag(reinterpret_cast<const char*>(&d_[r]), 4);
        const uint32_t ofs = u32(r + 8), len = u32(r + 12);
        if (static_cast<size_t>(ofs) + len > d_.size()) return fail("table out of range");
        if (tag == "head") head = ofs;
        else if (tag == "hhea") hhea = ofs;
        else if (tag == "maxp") maxp = ofs;
        else if (tag == "hmtx") hmtx_ = ofs;
        else if (tag == "cmap") cmap_ = ofs;
        else if (tag == "loca") { loca_ = ofs; loca_len = len; }
        else if (tag == "glyf") { glyf_ = ofs; glyf_len_ = len; }
        else if (tag == "kern") { kern_ = ofs; kern_len_ = len; }
        else if (tag == "name") name_ = ofs;
        else if (tag == "OS/2" && len >= 78) os2 = ofs;
    }
    if (!head || !hhea || !maxp || !hmtx_ || !cmap_ || !loca_ || !glyf_) return fail("missing a required table");
    units_per_em_ = u16(head + 18);
    loca_long_ = s16(head + 50);
    num_glyphs_ = u16(maxp + 4);
    ascender_ = s16(hhea + 4);
    descender_ = s16(hhea + 6);
    num_hmetrics_ = u16(hhea + 34);
    // [SDK] Windows fonts (vgui's Win32 font: CreateFont with the scheme's "tall") take the
    // height as the cell, usWinAscent + usWinDescent, the baseline usWinAscent below its top.
    if (os2) {
        win_ascent_ = u16(os2 + 74);
        win_descent_ = u16(os2 + 76);
    }
    if (units_per_em_ <= 0 || num_glyphs_ <= 0 || num_hmetrics_ <= 0) return fail("bad header values");
    if (loca_len < static_cast<uint32_t>(num_glyphs_ + 1) * (loca_long_ ? 4u : 2u)) return fail("short loca");
    return true;
}

float Font::scale_for_cell(float px) const {
    const int cell = win_ascent_ + win_descent_ > 0 ? win_ascent_ + win_descent_ : ascender_ - descender_;
    return cell > 0 ? px / static_cast<float>(cell) : px / static_cast<float>(units_per_em_);
}

int Font::glyph_index(uint32_t cp) const {
    const int n = u16(cmap_ + 2);
    size_t best = 0;
    int best_fmt = 0;
    for (int i = 0; i < n; ++i) {
        const size_t r = cmap_ + 4 + static_cast<size_t>(i) * 8;
        const int plat = u16(r), enc = u16(r + 2);
        const size_t sub = cmap_ + u32(r + 4);
        const int fmt = u16(sub);
        if (plat == 3 && (enc == 1 || enc == 10) && (fmt == 4 || fmt == 12) && fmt >= best_fmt) { best = sub; best_fmt = fmt; }
        if (plat == 0 && (fmt == 4 || fmt == 12) && !best) { best = sub; best_fmt = fmt; }
    }
    if (!best) return 0;
    if (best_fmt == 12) {
        const uint32_t groups = u32(best + 12);
        for (uint32_t g = 0; g < groups; ++g) {
            const size_t r = best + 16 + static_cast<size_t>(g) * 12;
            const uint32_t a = u32(r), b = u32(r + 4), s = u32(r + 8);
            if (cp >= a && cp <= b) return static_cast<int>(s + cp - a);
        }
        return 0;
    }
    if (cp > 0xFFFF) return 0;
    const int segs = u16(best + 6) / 2;
    const size_t ends = best + 14, starts = ends + static_cast<size_t>(segs) * 2 + 2, deltas = starts + static_cast<size_t>(segs) * 2,
                 ranges = deltas + static_cast<size_t>(segs) * 2;
    for (int s = 0; s < segs; ++s) {
        const uint16_t end = u16(ends + static_cast<size_t>(s) * 2);
        if (cp > end) continue;
        const uint16_t start = u16(starts + static_cast<size_t>(s) * 2);
        if (cp < start) return 0;
        const uint16_t delta = u16(deltas + static_cast<size_t>(s) * 2);
        const size_t ro = ranges + static_cast<size_t>(s) * 2;
        const uint16_t range = u16(ro);
        if (!range) return static_cast<uint16_t>(cp + delta);
        const uint16_t g = u16(ro + range + (cp - start) * 2);
        return g ? static_cast<uint16_t>(g + delta) : 0;
    }
    return 0;
}

bool Font::outline(int glyph, std::vector<std::vector<Pt>>* contours, int depth) const {
    if (glyph < 0 || glyph >= num_glyphs_ || depth > 8) return false;
    const uint32_t a = loca_long_ ? u32(loca_ + static_cast<size_t>(glyph) * 4) : uint32_t(u16(loca_ + static_cast<size_t>(glyph) * 2)) * 2;
    const uint32_t b = loca_long_ ? u32(loca_ + static_cast<size_t>(glyph) * 4 + 4) : uint32_t(u16(loca_ + static_cast<size_t>(glyph) * 2 + 2)) * 2;
    if (b <= a) return true;  // empty (space)
    if (b > glyf_len_) return false;
    const size_t g = glyf_ + a;
    const int nc = s16(g);
    if (nc >= 0) {
        std::vector<int> end(static_cast<size_t>(nc));
        for (int i = 0; i < nc; ++i) end[static_cast<size_t>(i)] = u16(g + 10 + static_cast<size_t>(i) * 2);
        const int npts = nc ? end.back() + 1 : 0;
        size_t p = g + 10 + static_cast<size_t>(nc) * 2;
        p += 2 + u16(p);  // instructions
        std::vector<uint8_t> flags;
        while (static_cast<int>(flags.size()) < npts) {
            if (p >= d_.size()) return false;
            const uint8_t f = d_[p++];
            flags.push_back(f);
            if (f & 8) {
                if (p >= d_.size()) return false;
                for (int r = d_[p++]; r > 0 && static_cast<int>(flags.size()) < npts; --r) flags.push_back(f);
            }
        }
        std::vector<float> xs(static_cast<size_t>(npts)), ys(static_cast<size_t>(npts));
        int v = 0;
        for (int i = 0; i < npts; ++i) {
            const uint8_t f = flags[static_cast<size_t>(i)];
            if (f & 2) { if (p >= d_.size()) return false; v += (f & 16) ? d_[p] : -d_[p]; ++p; }
            else if (!(f & 16)) { v += s16(p); p += 2; }
            xs[static_cast<size_t>(i)] = static_cast<float>(v);
        }
        v = 0;
        for (int i = 0; i < npts; ++i) {
            const uint8_t f = flags[static_cast<size_t>(i)];
            if (f & 4) { if (p >= d_.size()) return false; v += (f & 32) ? d_[p] : -d_[p]; ++p; }
            else if (!(f & 32)) { v += s16(p); p += 2; }
            ys[static_cast<size_t>(i)] = static_cast<float>(v);
        }
        int s = 0;
        for (int c = 0; c < nc; ++c) {
            std::vector<Pt> ct;
            for (int i = s; i <= end[static_cast<size_t>(c)] && i < npts; ++i)
                ct.push_back({xs[static_cast<size_t>(i)], ys[static_cast<size_t>(i)], (flags[static_cast<size_t>(i)] & 1) != 0});
            s = end[static_cast<size_t>(c)] + 1;
            if (!ct.empty()) contours->push_back(std::move(ct));
        }
        return true;
    }
    // Compound glyph: components with offsets (and optional scale).
    size_t p = g + 10;
    for (;;) {
        const uint16_t f = u16(p), gi = u16(p + 2);
        p += 4;
        float dx, dy;
        if (f & 1) { dx = s16(p); dy = s16(p + 2); p += 4; }
        else { dx = static_cast<int8_t>(d_[p]); dy = static_cast<int8_t>(d_[p + 1]); p += 2; }
        float m[4] = {1, 0, 0, 1};
        auto f2 = [&](size_t o) { return s16(o) / 16384.f; };
        if (f & 8) { m[0] = m[3] = f2(p); p += 2; }
        else if (f & 0x40) { m[0] = f2(p); m[3] = f2(p + 2); p += 4; }
        else if (f & 0x80) { m[0] = f2(p); m[1] = f2(p + 2); m[2] = f2(p + 4); m[3] = f2(p + 6); p += 8; }
        std::vector<std::vector<Pt>> sub;
        if (!outline(gi, &sub, depth + 1)) return false;
        for (auto& ct : sub) {
            for (Pt& q : ct) {
                const float x = q.x * m[0] + q.y * m[2] + ((f & 2) ? dx : 0), y = q.x * m[1] + q.y * m[3] + ((f & 2) ? dy : 0);
                q.x = x;
                q.y = y;
            }
            contours->push_back(std::move(ct));
        }
        if (!(f & 0x20)) break;
        if (p >= d_.size()) return false;
    }
    return true;
}

std::string Font::name(int id) const {
    if (!name_) return "";
    const int n = u16(name_ + 2);
    const size_t str = name_ + u16(name_ + 4);
    std::string mac;
    for (int i = 0; i < n; ++i) {
        const size_t r = name_ + 6 + static_cast<size_t>(i) * 12;
        const int plat = u16(r), nid = u16(r + 6), len = u16(r + 8), off = u16(r + 10);
        if (nid != id) continue;
        if (plat == 3) {
            std::string s;
            for (int k = 0; k + 1 < len; k += 2) {
                const uint16_t c = u16(str + static_cast<size_t>(off + k));
                s += c < 128 ? static_cast<char>(c) : '?';
            }
            return s;
        }
        if (plat == 1 && mac.empty())
            for (int k = 0; k < len; ++k) mac += static_cast<char>(d_[str + static_cast<size_t>(off + k)]);
    }
    return mac;
}

float Font::kerning(uint32_t l, uint32_t r, float scale) const {
    if (!kern_ || kern_len_ < 4) return 0;
    const int gl = glyph_index(l), gr = glyph_index(r);
    const int ntab = u16(kern_ + 2);
    size_t t = kern_ + 4;
    for (int i = 0; i < ntab; ++i) {
        const uint16_t len = u16(t + 2), cov = u16(t + 4);
        if ((cov >> 8) == 0 && (cov & 1)) {
            const int n = u16(t + 6);
            int lo = 0, hi = n - 1;
            const uint32_t key = (uint32_t(gl) << 16) | uint32_t(gr);
            while (lo <= hi) {
                const int mid = (lo + hi) / 2;
                const size_t e = t + 14 + static_cast<size_t>(mid) * 6;
                const uint32_t k = u32(e);
                if (k == key) return s16(e + 4) * scale;
                if (k < key) lo = mid + 1;
                else hi = mid - 1;
            }
        }
        t += len;
    }
    return 0;
}

bool Font::render(uint32_t cp, float scale, Glyph* out) const {
    *out = Glyph();
    const int gi = glyph_index(cp);
    const int hm = gi < num_hmetrics_ ? gi : num_hmetrics_ - 1;
    out->advance = u16(hmtx_ + static_cast<size_t>(hm) * 4) * scale;
    std::vector<std::vector<Pt>> contours;
    if (!outline(gi, &contours, 0)) return false;
    // Flatten to line segments in pixel space (y down).
    struct Seg {
        float x0, y0, x1, y1;
    };
    std::vector<Seg> segs;
    float mnx = 1e9f, mny = 1e9f, mxx = -1e9f, mxy = -1e9f;
    for (const auto& ct : contours) {
        const size_t n = ct.size();
        if (n < 2) continue;
        // Expand implied on-curve points between consecutive off-curve points.
        std::vector<Pt> pts;
        for (size_t i = 0; i < n; ++i) {
            const Pt& a = ct[i];
            const Pt& b = ct[(i + 1) % n];
            pts.push_back(a);
            if (!a.on && !b.on) pts.push_back({(a.x + b.x) * 0.5f, (a.y + b.y) * 0.5f, true});
        }
        size_t start = 0;
        while (start < pts.size() && !pts[start].on) ++start;
        if (start == pts.size()) continue;
        std::vector<std::pair<float, float>> poly;
        auto emit = [&](float x, float y) { poly.emplace_back(x * scale, -y * scale); };
        const size_t m = pts.size();
        emit(pts[start].x, pts[start].y);
        for (size_t k = 1; k <= m; ++k) {
            const Pt& q = pts[(start + k) % m];
            if (q.on) {
                emit(q.x, q.y);
            } else {
                const Pt& p0 = pts[(start + k - 1) % m];
                const Pt& p2 = pts[(start + k + 1) % m];
                const float len = (std::fabs(q.x - p0.x) + std::fabs(q.y - p0.y) + std::fabs(p2.x - q.x) + std::fabs(p2.y - q.y)) * scale;
                const int steps = std::max(2, std::min(16, static_cast<int>(len / 2.f) + 1));
                for (int s = 1; s <= steps; ++s) {
                    const float t = static_cast<float>(s) / steps, u = 1 - t;
                    emit(u * u * p0.x + 2 * u * t * q.x + t * t * p2.x, u * u * p0.y + 2 * u * t * q.y + t * t * p2.y);
                }
                ++k;  // p2 consumed
            }
        }
        for (size_t i = 0; i + 1 < poly.size(); ++i) {
            segs.push_back({poly[i].first, poly[i].second, poly[i + 1].first, poly[i + 1].second});
            mnx = std::min({mnx, poly[i].first, poly[i + 1].first});
            mxx = std::max({mxx, poly[i].first, poly[i + 1].first});
            mny = std::min({mny, poly[i].second, poly[i + 1].second});
            mxy = std::max({mxy, poly[i].second, poly[i + 1].second});
        }
    }
    if (segs.empty()) return true;
    const int x0 = static_cast<int>(std::floor(mnx)), y0 = static_cast<int>(std::floor(mny));
    const int x1 = static_cast<int>(std::ceil(mxx)), y1 = static_cast<int>(std::ceil(mxy));
    out->w = x1 - x0 + 1;
    out->h = y1 - y0 + 1;
    out->left = x0;
    out->top = -y0;
    std::vector<float> cov(static_cast<size_t>(out->w) * static_cast<size_t>(out->h), 0.f);
    const int sub = 16;
    std::vector<std::pair<float, int>> xs;
    for (int row = 0; row < out->h; ++row) {
        for (int s = 0; s < sub; ++s) {
            const float y = y0 + row + (s + 0.5f) / sub;
            xs.clear();
            for (const Seg& g : segs) {
                if ((g.y0 <= y) == (g.y1 <= y)) continue;
                const float t = (y - g.y0) / (g.y1 - g.y0);
                xs.emplace_back(g.x0 + t * (g.x1 - g.x0), g.y1 > g.y0 ? 1 : -1);
            }
            std::sort(xs.begin(), xs.end());
            int wind = 0;
            for (size_t i = 0; i + 1 < xs.size(); ++i) {
                wind += xs[i].second;
                if (!wind) continue;
                // Covered span [xs[i], xs[i+1]): add exact coverage per pixel.
                const float a = xs[i].first - x0, b = xs[i + 1].first - x0;
                for (int px = std::max(0, static_cast<int>(std::floor(a))); px < out->w && px < b; ++px) {
                    const float l = std::max(a, static_cast<float>(px)), r = std::min(b, static_cast<float>(px + 1));
                    if (r > l) cov[static_cast<size_t>(row) * static_cast<size_t>(out->w) + static_cast<size_t>(px)] += (r - l) / sub;
                }
            }
        }
    }
    out->alpha.resize(cov.size());
    for (size_t i = 0; i < cov.size(); ++i) out->alpha[i] = static_cast<uint8_t>(std::lround(std::clamp(cov[i], 0.f, 1.f) * 255.f));
    return true;
}

}  // namespace ttf
