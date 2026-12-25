// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

#include "packing.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <queue>

namespace packing {

uint32_t crc32(const uint8_t* data, size_t n, uint32_t crc) {
    static uint32_t table[256];
    if (!table[1])
        for (uint32_t i = 0; i < 256; ++i) {
            uint32_t c = i;
            for (int k = 0; k < 8; ++k) c = (c & 1) ? 0xEDB88320u ^ (c >> 1) : c >> 1;
            table[i] = c;
        }
    crc = ~crc;
    for (size_t i = 0; i < n; ++i) crc = table[(crc ^ data[i]) & 0xFF] ^ (crc >> 8);
    return ~crc;
}

// ---- deflate (RFC 1951) ----

namespace {

struct Bits {
    std::vector<uint8_t> out;
    uint64_t acc = 0;
    int n = 0;
    void put(uint32_t v, int count) {
        acc |= static_cast<uint64_t>(v) << n;
        n += count;
        while (n >= 8) {
            out.push_back(static_cast<uint8_t>(acc));
            acc >>= 8;
            n -= 8;
        }
    }
    void end() {
        if (n > 0) out.push_back(static_cast<uint8_t>(acc));
        acc = 0;
        n = 0;
    }
};

// Huffman code lengths for these counts, none above `most`.
std::vector<uint8_t> lengths(std::vector<uint32_t> count, int most) {
    std::vector<uint8_t> len(count.size(), 0);
    int used = 0, last = 0;
    for (size_t i = 0; i < count.size(); ++i)
        if (count[i]) ++used, last = static_cast<int>(i);
    if (used == 0) return len;
    if (used == 1) {
        len[static_cast<size_t>(last)] = 1;
        return len;
    }
    for (;;) {
        struct Node {
            uint64_t n;
            int id;
            bool operator<(const Node& o) const { return n != o.n ? n > o.n : id > o.id; }
        };
        std::priority_queue<Node> q;
        std::vector<int> up(count.size(), -1);
        for (size_t i = 0; i < count.size(); ++i)
            if (count[i]) q.push({count[i], static_cast<int>(i)});
        while (q.size() > 1) {
            const Node a = q.top();
            q.pop();
            const Node b = q.top();
            q.pop();
            const int id = static_cast<int>(up.size());
            up.push_back(-1);
            up[static_cast<size_t>(a.id)] = up[static_cast<size_t>(b.id)] = id;
            q.push({a.n + b.n, id});
        }
        int deepest = 0;
        for (size_t i = 0; i < count.size(); ++i) {
            if (!count[i]) continue;
            int d = 0;
            for (int k = static_cast<int>(i); up[static_cast<size_t>(k)] >= 0; k = up[static_cast<size_t>(k)]) ++d;
            len[i] = static_cast<uint8_t>(d);
            deepest = std::max(deepest, d);
        }
        if (deepest <= most) return len;
        for (uint32_t& c : count)
            if (c) c = (c + 1) / 2;  // flatter, and again
    }
}

// The codes that go with the lengths, their bits turned round for writing.
std::vector<uint16_t> codes(const std::vector<uint8_t>& len) {
    uint32_t next[17] = {}, have[17] = {};
    for (uint8_t l : len) ++have[l];
    have[0] = 0;
    uint32_t c = 0;
    for (int b = 1; b <= 15; ++b) next[b] = c = (c + have[b - 1]) << 1;
    std::vector<uint16_t> out(len.size(), 0);
    for (size_t i = 0; i < len.size(); ++i) {
        if (!len[i]) continue;
        uint32_t v = next[len[i]]++, r = 0;
        for (int k = 0; k < len[i]; ++k) r = r << 1 | ((v >> k) & 1);
        out[i] = static_cast<uint16_t>(r);
    }
    return out;
}

constexpr uint16_t kLenBase[29] = {3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258};
constexpr uint8_t kLenExtra[29] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0};
constexpr uint16_t kDistBase[30] = {1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193, 257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577};
constexpr uint8_t kDistExtra[30] = {0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13};

int place_in(const uint16_t* base, int n, int v) { return static_cast<int>(std::upper_bound(base, base + n, static_cast<uint16_t>(v)) - base) - 1; }

struct Token {
    uint16_t len, dist;  // dist 0: the byte `len`
};

void write_block(Bits& b, const std::vector<Token>& tokens, bool last) {
    std::vector<uint32_t> lit(286, 0), dis(30, 0);
    for (const Token& t : tokens) {
        if (!t.dist) {
            ++lit[t.len];
            continue;
        }
        ++lit[static_cast<size_t>(257 + place_in(kLenBase, 29, t.len))];
        ++dis[static_cast<size_t>(place_in(kDistBase, 30, t.dist))];
    }
    lit[256] = 1;
    bool any = false;
    for (uint32_t d : dis) any |= d != 0;
    if (!any) dis[0] = 1;  // one distance code must be there
    const std::vector<uint8_t> ll = lengths(lit, 15), dl = lengths(dis, 15);
    const std::vector<uint16_t> lc = codes(ll), dc = codes(dl);
    int nl = 286, nd = 30;
    while (nl > 257 && !ll[static_cast<size_t>(nl - 1)]) --nl;
    while (nd > 1 && !dl[static_cast<size_t>(nd - 1)]) --nd;
    // The lengths themselves, runs shortened.
    std::vector<uint8_t> all(ll.begin(), ll.begin() + nl);
    all.insert(all.end(), dl.begin(), dl.begin() + nd);
    struct Run {
        uint8_t sym, extra, bits;
    };
    std::vector<Run> runs;
    for (size_t i = 0; i < all.size();) {
        size_t n = 1;
        while (i + n < all.size() && all[i + n] == all[i]) ++n;
        const uint8_t v = all[i];
        i += n;
        if (v == 0) {
            while (n >= 11) {
                const size_t k = std::min<size_t>(n, 138);
                runs.push_back({18, static_cast<uint8_t>(k - 11), 7});
                n -= k;
            }
            if (n >= 3) {
                runs.push_back({17, static_cast<uint8_t>(n - 3), 3});
                n = 0;
            }
        } else {
            runs.push_back({v, 0, 0});
            --n;
            while (n >= 3) {
                const size_t k = std::min<size_t>(n, 6);
                runs.push_back({16, static_cast<uint8_t>(k - 3), 2});
                n -= k;
            }
        }
        for (; n > 0; --n) runs.push_back({v, 0, 0});
    }
    std::vector<uint32_t> cn(19, 0);
    for (const Run& r : runs) ++cn[r.sym];
    const std::vector<uint8_t> cl = lengths(cn, 7);
    const std::vector<uint16_t> cc = codes(cl);
    constexpr uint8_t kOrder[19] = {16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15};
    int nc = 19;
    while (nc > 4 && !cl[kOrder[nc - 1]]) --nc;
    b.put(last ? 1 : 0, 1);
    b.put(2, 2);
    b.put(static_cast<uint32_t>(nl - 257), 5);
    b.put(static_cast<uint32_t>(nd - 1), 5);
    b.put(static_cast<uint32_t>(nc - 4), 4);
    for (int i = 0; i < nc; ++i) b.put(cl[kOrder[i]], 3);
    for (const Run& r : runs) {
        b.put(cc[r.sym], cl[r.sym]);
        if (r.bits) b.put(r.extra, r.bits);
    }
    for (const Token& t : tokens) {
        if (!t.dist) {
            b.put(lc[t.len], ll[t.len]);
            continue;
        }
        const int l = place_in(kLenBase, 29, t.len), d = place_in(kDistBase, 30, t.dist);
        b.put(lc[static_cast<size_t>(257 + l)], ll[static_cast<size_t>(257 + l)]);
        b.put(static_cast<uint32_t>(t.len - kLenBase[l]), kLenExtra[l]);
        b.put(dc[static_cast<size_t>(d)], dl[static_cast<size_t>(d)]);
        b.put(static_cast<uint32_t>(t.dist - kDistBase[d]), kDistExtra[d]);
    }
    b.put(lc[256], ll[256]);
}

}  // namespace

std::vector<uint8_t> deflate(const std::vector<uint8_t>& in) {
    constexpr int kHash = 1 << 15, kWindow = 32768, kProbes = 96, kMost = 258;
    std::vector<int> head(kHash, -1), prev(in.size(), -1);
    const int n = static_cast<int>(in.size());
    auto hash = [&](int i) {
        const uint32_t v = in[static_cast<size_t>(i)] | in[static_cast<size_t>(i + 1)] << 8 | in[static_cast<size_t>(i + 2)] << 16;
        return static_cast<size_t>((v * 2654435761u) >> 17);
    };
    auto note = [&](int i) {
        if (i + 2 >= n) return;
        const size_t h = hash(i);
        prev[static_cast<size_t>(i)] = head[h];
        head[h] = i;
    };
    auto best_at = [&](int i, int* dist) {
        int best = 0;
        if (i + 2 >= n) return 0;
        const int most = std::min(kMost, n - i);
        int left = kProbes;
        for (int p = head[hash(i)]; p >= 0 && i - p <= kWindow && left-- > 0; p = prev[static_cast<size_t>(p)]) {
            if (best && in[static_cast<size_t>(p + best)] != in[static_cast<size_t>(i + best)]) continue;
            int k = 0;
            while (k < most && in[static_cast<size_t>(p + k)] == in[static_cast<size_t>(i + k)]) ++k;
            if (k > best) {
                best = k;
                *dist = i - p;
                if (k == most) break;
            }
        }
        return best;
    };
    Bits b;
    std::vector<Token> tokens;
    int i = 0;
    while (i < n) {
        int d = 0, l = best_at(i, &d);
        note(i);
        if (l >= 3 && i + 1 < n) {  // a longer one right after it is the better
            int d2 = 0;
            if (best_at(i + 1, &d2) > l) l = 0;
        }
        if (l >= 3) {
            tokens.push_back({static_cast<uint16_t>(l), static_cast<uint16_t>(d)});
            for (int k = 1; k < l; ++k) note(i + k);
            i += l;
        } else {
            tokens.push_back({in[static_cast<size_t>(i)], 0});
            ++i;
        }
        if (tokens.size() >= 60000) {
            write_block(b, tokens, i >= n);
            tokens.clear();
            if (i >= n) {
                b.end();
                return b.out;
            }
        }
    }
    write_block(b, tokens, true);
    b.end();
    return b.out;
}

// ---- pictures ----

Picture::Picture(int w_, int h_, uint32_t rgba) : w(w_), h(h_), px(static_cast<size_t>(w_) * h_ * 4) {
    for (size_t i = 0; i < px.size(); i += 4)
        for (int c = 0; c < 4; ++c) px[i + static_cast<size_t>(c)] = static_cast<uint8_t>(rgba >> (24 - 8 * c));
}

Picture scaled(const Picture& p, float x0, float y0, float x1, float y1, int w, int h) {
    // One direction after the other: a triangle filter, as wide as a new pixel when shrinking.
    struct Weights {
        int first;
        std::vector<float> f;
    };
    auto weigh = [](float a, float b, int n, int size) {
        std::vector<Weights> out(static_cast<size_t>(n));
        const float step = (b - a) / static_cast<float>(n), reach = std::max(step, 1.f);
        for (int i = 0; i < n; ++i) {
            const float mid = a + (static_cast<float>(i) + 0.5f) * step - 0.5f;
            const int lo = static_cast<int>(std::ceil(mid - reach)), hi = static_cast<int>(std::floor(mid + reach));
            Weights& k = out[static_cast<size_t>(i)];
            k.first = lo;
            float sum = 0;
            for (int s = lo; s <= hi; ++s) {
                const float v = std::max(0.f, 1.f - std::fabs(static_cast<float>(s) - mid) / reach);
                k.f.push_back(v);
                sum += v;
            }
            for (float& v : k.f) v /= sum;
        }
        (void)size;
        return out;
    };
    const std::vector<Weights> wx = weigh(x0, x1, w, p.w), wy = weigh(y0, y1, h, p.h);
    std::vector<float> mid(static_cast<size_t>(w) * p.h * 4);
    for (int y = 0; y < p.h; ++y)
        for (int x = 0; x < w; ++x) {
            float s[4] = {0, 0, 0, 0};
            const Weights& k = wx[static_cast<size_t>(x)];
            for (size_t i = 0; i < k.f.size(); ++i) {
                const uint8_t* c = p.at(std::clamp(k.first + static_cast<int>(i), 0, p.w - 1), y);
                const float a = static_cast<float>(c[3]) / 255.f * k.f[i];
                for (int q = 0; q < 3; ++q) s[q] += static_cast<float>(c[q]) * a;  // see-through pixels have no colour
                s[3] += a;
            }
            memcpy(&mid[(static_cast<size_t>(y) * w + x) * 4], s, sizeof s);
        }
    Picture out(w, h);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            float s[4] = {0, 0, 0, 0};
            const Weights& k = wy[static_cast<size_t>(y)];
            for (size_t i = 0; i < k.f.size(); ++i) {
                const float* c = &mid[(static_cast<size_t>(std::clamp(k.first + static_cast<int>(i), 0, p.h - 1)) * w + x) * 4];
                for (int q = 0; q < 4; ++q) s[q] += c[q] * k.f[i];
            }
            uint8_t* o = out.at(x, y);
            for (int q = 0; q < 3; ++q) o[q] = s[3] > 0 ? static_cast<uint8_t>(std::clamp(s[q] / s[3] + 0.5f, 0.f, 255.f)) : 0;
            o[3] = static_cast<uint8_t>(std::clamp(s[3] * 255.f + 0.5f, 0.f, 255.f));
        }
    return out;
}

void lay_over(Picture* on, const Picture& p, int x0, int y0) {
    for (int y = 0; y < p.h; ++y)
        for (int x = 0; x < p.w; ++x) {
            if (x + x0 < 0 || y + y0 < 0 || x + x0 >= on->w || y + y0 >= on->h) continue;
            const uint8_t* s = p.at(x, y);
            uint8_t* d = on->at(x + x0, y + y0);
            const float a = static_cast<float>(s[3]) / 255.f, b = static_cast<float>(d[3]) / 255.f * (1.f - a), t = a + b;
            for (int c = 0; c < 3; ++c) d[c] = t > 0 ? static_cast<uint8_t>((static_cast<float>(s[c]) * a + static_cast<float>(d[c]) * b) / t + 0.5f) : 0;
            d[3] = static_cast<uint8_t>(t * 255.f + 0.5f);
        }
}

std::vector<uint8_t> png8(const Picture& p, bool dither) {
    const size_t n = static_cast<size_t>(p.w) * p.h;
    // The colours: the box of colours with the widest spread is cut in two at its middle pixel until there are 256.
    std::vector<uint32_t> all(n);
    for (size_t i = 0; i < n; ++i) {
        const uint8_t* c = &p.px[i * 4];
        all[i] = c[3] == 0 ? 0u : static_cast<uint32_t>(c[0]) | c[1] << 8 | c[2] << 16 | static_cast<uint32_t>(c[3]) << 24;
    }
    std::vector<uint32_t> sorted = all;
    struct Box {
        size_t from, to;
        int axis, spread;
    };
    auto look = [&](size_t from, size_t to) {
        int lo[4] = {255, 255, 255, 255}, hi[4] = {0, 0, 0, 0};
        for (size_t i = from; i < to; ++i)
            for (int c = 0; c < 4; ++c) {
                const int v = static_cast<int>(sorted[i] >> (8 * c) & 255);
                lo[c] = std::min(lo[c], v);
                hi[c] = std::max(hi[c], v);
            }
        Box b = {from, to, 0, -1};
        for (int c = 0; c < 4; ++c)
            if (hi[c] - lo[c] > b.spread) b.axis = c, b.spread = hi[c] - lo[c];
        return b;
    };
    std::vector<Box> boxes = {look(0, n)};
    while (boxes.size() < 256) {
        size_t best = boxes.size();
        double most = 0;
        for (size_t i = 0; i < boxes.size(); ++i) {
            const double v = boxes[i].spread * std::sqrt(static_cast<double>(boxes[i].to - boxes[i].from));
            if (boxes[i].spread > 0 && v > most) most = v, best = i;
        }
        if (best == boxes.size()) break;
        const Box b = boxes[best];
        const int sh = 8 * b.axis;
        const size_t mid = b.from + (b.to - b.from) / 2;
        const auto it = sorted.begin();
        std::nth_element(it + static_cast<std::ptrdiff_t>(b.from), it + static_cast<std::ptrdiff_t>(mid), it + static_cast<std::ptrdiff_t>(b.to),
                         [sh](uint32_t x, uint32_t y) { return (x >> sh & 255) < (y >> sh & 255); });
        // Equal ones stay together: cut where the value changes.
        const uint32_t at = sorted[mid] >> sh & 255;
        auto cut = std::partition(it + static_cast<std::ptrdiff_t>(b.from), it + static_cast<std::ptrdiff_t>(b.to), [sh, at](uint32_t x) { return (x >> sh & 255) < at; });
        if (cut == it + static_cast<std::ptrdiff_t>(b.from))
            cut = std::partition(it + static_cast<std::ptrdiff_t>(b.from), it + static_cast<std::ptrdiff_t>(b.to), [sh, at](uint32_t x) { return (x >> sh & 255) <= at; });
        const size_t c = static_cast<size_t>(cut - it);
        boxes[best] = look(b.from, c);
        boxes.push_back(look(c, b.to));
    }
    std::vector<std::array<int, 4>> pal;
    for (const Box& b : boxes) {
        uint64_t s[4] = {0, 0, 0, 0};
        for (size_t i = b.from; i < b.to; ++i)
            for (int c = 0; c < 4; ++c) s[c] += sorted[i] >> (8 * c) & 255;
        std::array<int, 4> v;
        for (int c = 0; c < 4; ++c) v[static_cast<size_t>(c)] = static_cast<int>((s[c] + (b.to - b.from) / 2) / (b.to - b.from));
        pal.push_back(v);
    }
    // See-through ones first: the PNG lists the opacity of those alone.
    std::stable_sort(pal.begin(), pal.end(), [](const std::array<int, 4>& a, const std::array<int, 4>& b) { return a[3] < b[3]; });
    // Every pixel's nearest colour; what it misses goes to the pixels not yet done (Floyd and Steinberg's shares).
    std::vector<uint8_t> raw;
    raw.reserve(n + static_cast<size_t>(p.h));
    std::vector<int> near(1u << 20, -1);
    std::vector<float> now(static_cast<size_t>(p.w + 2) * 3, 0.f), next(now.size(), 0.f);
    for (int y = 0; y < p.h; ++y) {
        raw.push_back(0);
        std::fill(next.begin(), next.end(), 0.f);
        for (int x = 0; x < p.w; ++x) {
            const uint8_t* c = p.at(x, y);
            int v[4] = {c[0], c[1], c[2], c[3]};
            if (c[3] == 0) v[0] = v[1] = v[2] = 0;
            float* e = &now[static_cast<size_t>(x + 1) * 3];
            if (dither)
                for (int k = 0; k < 3; ++k) v[k] = std::clamp(static_cast<int>(std::lround(static_cast<float>(v[k]) + e[k])), 0, 255);
            // Remembered to 5 bits a channel: finer than the palette is.
            const size_t key = static_cast<size_t>(v[0] >> 3) << 15 | static_cast<size_t>(v[1] >> 3) << 10 | static_cast<size_t>(v[2] >> 3) << 5 | static_cast<size_t>(v[3] >> 3);
            int& hit = near[key];
            if (hit < 0) {
                int64_t least = INT64_MAX;
                for (size_t i = 0; i < pal.size(); ++i) {
                    int64_t d = 0;
                    for (int k = 0; k < 4; ++k) {
                        const int64_t q = pal[i][static_cast<size_t>(k)] - v[k];
                        d += q * q * (k == 3 ? 3 : 1);
                    }
                    if (d < least) least = d, hit = static_cast<int>(i);
                }
            }
            raw.push_back(static_cast<uint8_t>(hit));
            if (!dither) continue;
            float* f = &next[static_cast<size_t>(x + 1) * 3];
            for (int k = 0; k < 3; ++k) {
                const float miss = static_cast<float>(v[k] - pal[static_cast<size_t>(hit)][static_cast<size_t>(k)]);
                e[3 + k] += miss * 7.f / 16.f;
                f[k - 3] += miss * 3.f / 16.f;
                f[k] += miss * 5.f / 16.f;
                f[k + 3] += miss * 1.f / 16.f;
            }
        }
        std::swap(now, next);
    }
    // The file (PNG specification): IHDR, PLTE, tRNS, IDAT, IEND.
    std::vector<uint8_t> out = {0x89, 'P', 'N', 'G', '\r', '\n', 0x1A, '\n'};
    auto be32 = [](std::vector<uint8_t>& o, uint32_t v) {
        for (int k = 24; k >= 0; k -= 8) o.push_back(static_cast<uint8_t>(v >> k));
    };
    auto chunk = [&](const char* type, const std::vector<uint8_t>& d) {
        be32(out, static_cast<uint32_t>(d.size()));
        std::vector<uint8_t> t(type, type + 4);
        t.insert(t.end(), d.begin(), d.end());
        out.insert(out.end(), t.begin(), t.end());
        be32(out, crc32(t.data(), t.size()));
    };
    std::vector<uint8_t> d;
    be32(d, static_cast<uint32_t>(p.w));
    be32(d, static_cast<uint32_t>(p.h));
    d.insert(d.end(), {8, 3, 0, 0, 0});  // 8 bits, palette
    chunk("IHDR", d);
    d.clear();
    std::vector<uint8_t> trns;
    for (const std::array<int, 4>& c : pal) {
        for (int k = 0; k < 3; ++k) d.push_back(static_cast<uint8_t>(c[static_cast<size_t>(k)]));
        if (c[3] < 255) trns.push_back(static_cast<uint8_t>(c[3]));
    }
    chunk("PLTE", d);
    if (!trns.empty()) chunk("tRNS", trns);
    d = {0x78, 0xDA};  // RFC 1950
    const std::vector<uint8_t> packed = deflate(raw);
    d.insert(d.end(), packed.begin(), packed.end());
    uint32_t a = 1, b = 0;
    for (uint8_t v : raw) {
        a = (a + v) % 65521;
        b = (b + a) % 65521;
    }
    be32(d, b << 16 | a);
    chunk("IDAT", d);
    chunk("IEND", {});
    return out;
}

// ---- ZIP ----

namespace {
void le16(std::vector<uint8_t>& o, uint32_t v) {
    o.push_back(static_cast<uint8_t>(v));
    o.push_back(static_cast<uint8_t>(v >> 8));
}
void le32(std::vector<uint8_t>& o, uint32_t v) {
    le16(o, v & 0xFFFF);
    le16(o, v >> 16);
}
}  // namespace

bool Zip::take(const std::vector<uint8_t>& z, bool (*keep)(const std::string& name), std::string* error) {
    auto fail = [&](const char* why) {
        if (error) *error = why;
        return false;
    };
    auto u16 = [&](size_t o) { return static_cast<uint32_t>(z[o] | z[o + 1] << 8); };
    auto u32 = [&](size_t o) { return u16(o) | u16(o + 2) << 16; };
    if (z.size() < 22) return fail("not a package");
    size_t end = z.size();
    for (size_t i = z.size() - 22 + 1; i-- > 0 && z.size() - i <= 22 + 65535;)
        if (u32(i) == 0x06054b50) {
            end = i;
            break;
        }
    if (end == z.size()) return fail("not a package");
    const uint32_t n = u16(end + 10);
    size_t at = u32(end + 16);
    for (uint32_t i = 0; i < n; ++i) {
        if (at + 46 > z.size() || u32(at) != 0x02014b50) return fail("its list of files is broken");
        Entry e;
        e.method = static_cast<uint16_t>(u16(at + 10));
        e.crc = u32(at + 16);
        const size_t packed = u32(at + 20), name = u16(at + 28), extra = u16(at + 30), note = u16(at + 32), local = u32(at + 42);
        e.size = u32(at + 24);
        if (at + 46 + name > z.size()) return fail("a name is cut short");
        e.name.assign(reinterpret_cast<const char*>(&z[at + 46]), name);
        at += 46 + name + extra + note;
        if (local + 30 > z.size() || u32(local) != 0x04034b50) return fail("a file is missing");
        const size_t data = local + 30 + u16(local + 26) + u16(local + 28);
        if (data > z.size() || packed > z.size() - data) return fail("a file is cut short");
        if (keep && !keep(e.name)) continue;
        e.packed.assign(z.begin() + static_cast<std::ptrdiff_t>(data), z.begin() + static_cast<std::ptrdiff_t>(data + packed));
        entries_.push_back(std::move(e));
    }
    return true;
}

void Zip::add(const std::string& name, const std::vector<uint8_t>& data) {
    Entry e;
    e.name = name;
    e.crc = crc32(data.data(), data.size());
    e.size = static_cast<uint32_t>(data.size());
    e.packed = deflate(data);
    e.method = 8;
    if (e.packed.size() >= data.size()) {
        e.packed = data;
        e.method = 0;
    }
    entries_.push_back(std::move(e));
}

std::vector<uint8_t> Zip::finish() const {
    std::vector<uint8_t> out, list;
    for (const Entry& e : entries_) {
        const uint32_t at = static_cast<uint32_t>(out.size());
        auto common = [&](std::vector<uint8_t>& o) {
            le16(o, 20);  // version needed
            le16(o, 0);
            le16(o, e.method);
            le16(o, 12 << 11);                                 // 12:00
            le16(o, (2026 - 1980) << 9 | 12 << 5 | 25);        // 25 December 2026: the same package every time
            le32(o, e.crc);
            le32(o, static_cast<uint32_t>(e.packed.size()));
            le32(o, e.size);
            le16(o, static_cast<uint32_t>(e.name.size()));
            le16(o, 0);
        };
        le32(out, 0x04034b50);
        common(out);
        out.insert(out.end(), e.name.begin(), e.name.end());
        out.insert(out.end(), e.packed.begin(), e.packed.end());
        le32(list, 0x02014b50);
        le16(list, 20);
        common(list);
        le16(list, 0);
        le16(list, 0);
        le16(list, 0);
        le32(list, 0);
        le32(list, at);
        list.insert(list.end(), e.name.begin(), e.name.end());
    }
    const uint32_t from = static_cast<uint32_t>(out.size());
    out.insert(out.end(), list.begin(), list.end());
    le32(out, 0x06054b50);
    le32(out, 0);
    le16(out, static_cast<uint32_t>(entries_.size()));
    le16(out, static_cast<uint32_t>(entries_.size()));
    le32(out, static_cast<uint32_t>(list.size()));
    le32(out, from);
    le16(out, 0);
    return out;
}

}  // namespace packing
