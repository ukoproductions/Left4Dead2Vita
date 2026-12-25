// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// The converter's packing.h: what it packs is unpacked here again by a small reader of our own (RFC 1951).
#include "packing.h"

#include <cstdlib>
#include <cstring>

#include "test.h"

namespace {

struct Unpack {
    const std::vector<uint8_t>& in;
    size_t at = 0;
    int bit = 0;
    bool ok = true;
    uint32_t get(int n) {
        uint32_t v = 0;
        for (int i = 0; i < n; ++i) {
            if (at >= in.size()) return ok = false, 0;
            v |= static_cast<uint32_t>(in[at] >> bit & 1) << i;
            if (++bit == 8) bit = 0, ++at;
        }
        return v;
    }
    struct Code {
        uint16_t count[16] = {}, symbol[320] = {};
        void set(const uint8_t* len, int n) {
            memset(count, 0, sizeof count);
            for (int i = 0; i < n; ++i) ++count[len[i]];
            count[0] = 0;
            uint16_t from[17] = {};
            for (int l = 1; l < 16; ++l) from[l + 1] = static_cast<uint16_t>(from[l] + count[l]);
            for (int i = 0; i < n; ++i)
                if (len[i]) symbol[from[len[i]]++] = static_cast<uint16_t>(i);
        }
    };
    int next(const Code& c) {
        int code = 0, first = 0, index = 0;
        for (int l = 1; l < 16; ++l) {
            code |= static_cast<int>(get(1));
            if (code - c.count[l] < first) return c.symbol[index + code - first];
            index += c.count[l];
            first = (first + c.count[l]) << 1;
            code <<= 1;
        }
        ok = false;
        return 0;
    }
    std::vector<uint8_t> all() {
        std::vector<uint8_t> out;
        for (bool last = false; ok && !last;) {
            last = get(1) != 0;
            if (get(2) != 2) return ok = false, out;  // ours are always blocks with their own codes
            const int nl = static_cast<int>(get(5)) + 257, nd = static_cast<int>(get(5)) + 1, nc = static_cast<int>(get(4)) + 4;
            static const uint8_t order[19] = {16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15};
            uint8_t len[320] = {}, cl[19] = {};
            for (int i = 0; i < nc; ++i) cl[order[i]] = static_cast<uint8_t>(get(3));
            Code c, lit, dis;
            c.set(cl, 19);
            for (int i = 0; ok && i < nl + nd;) {
                const int s = next(c);
                if (s < 16) {
                    len[i++] = static_cast<uint8_t>(s);
                    continue;
                }
                const uint8_t v = s == 16 && i > 0 ? len[i - 1] : 0;
                int n = s == 16 ? 3 + static_cast<int>(get(2)) : s == 17 ? 3 + static_cast<int>(get(3)) : 11 + static_cast<int>(get(7));
                if (i + n > nl + nd) return ok = false, out;
                while (n--) len[i++] = v;
            }
            lit.set(len, nl);
            dis.set(len + nl, nd);
            for (;;) {
                const int s = next(lit);
                if (!ok || s == 256) break;
                if (s < 256) {
                    out.push_back(static_cast<uint8_t>(s));
                    continue;
                }
                static const int lb[29] = {3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258};
                static const int db[30] = {1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193, 257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577};
                const int l = s - 257, n = lb[l] + static_cast<int>(get(l < 8 || l == 28 ? 0 : (l - 4) / 4));
                const int d = next(dis), far = db[d] + static_cast<int>(get(d < 4 ? 0 : (d - 2) / 2));
                if (!ok || static_cast<size_t>(far) > out.size()) return ok = false, out;
                for (int i = 0; i < n; ++i) out.push_back(out[out.size() - static_cast<size_t>(far)]);
            }
        }
        return out;
    }
};

bool comes_back(const std::vector<uint8_t>& in, size_t* packed = nullptr) {
    const std::vector<uint8_t> z = packing::deflate(in);
    if (packed) *packed = z.size();
    Unpack u{z};
    return u.all() == in && u.ok && u.at + (u.bit ? 1 : 0) == z.size();
}

std::vector<uint8_t> file_in(const std::vector<uint8_t>& zip, const char* name) {  // as an installer reads it: by the list at the end
    auto u32 = [&](size_t o) { return static_cast<uint32_t>(zip[o] | zip[o + 1] << 8 | zip[o + 2] << 16) | static_cast<uint32_t>(zip[o + 3]) << 24; };
    size_t at = u32(zip.size() - 6);
    while (u32(at) == 0x02014b50) {
        const size_t n = zip[at + 28] | zip[at + 29] << 8, local = u32(at + 42), size = u32(at + 20);
        if (std::string(reinterpret_cast<const char*>(&zip[at + 46]), n) == name) {
            const size_t d = local + 30 + (zip[local + 26] | zip[local + 27] << 8);
            std::vector<uint8_t> raw(zip.begin() + static_cast<std::ptrdiff_t>(d), zip.begin() + static_cast<std::ptrdiff_t>(d + size));
            if (zip[at + 10] == 8) {
                Unpack u{raw};
                raw = u.all();
            }
            return packing::crc32(raw.data(), raw.size()) == u32(at + 16) ? raw : std::vector<uint8_t>();
        }
        at += 46 + n;
    }
    return {};
}

}  // namespace

TEST(whatever_is_packed_comes_back) {
    CHECK_EQ(packing::crc32(reinterpret_cast<const uint8_t*>("123456789"), 9), 0xCBF43926u);  // the published check value
    CHECK(comes_back({}));
    CHECK(comes_back({7}));
    CHECK(comes_back(std::vector<uint8_t>(3, 9)));
    size_t packed = 0;
    CHECK(comes_back(std::vector<uint8_t>(300000, 0), &packed) && packed < 1000);
    srand(5);
    std::vector<uint8_t> noise(200000), text, skewed(150000);
    for (uint8_t& b : noise) b = static_cast<uint8_t>(rand() >> 4);
    CHECK(comes_back(noise));
    while (text.size() < 250000) {  // words that come again, some from far behind
        char w[32];
        snprintf(w, sizeof w, "word%d ", (rand() >> 3) % 4000);
        text.insert(text.end(), w, w + strlen(w));
    }
    CHECK(comes_back(text, &packed) && packed < text.size() / 2);
    for (uint8_t& b : skewed) {  // counts so uneven that the codes must be held to 15 bits
        int v = 0;
        while (v < 40 && (rand() >> 5) % 2) ++v;
        b = static_cast<uint8_t>(v);
    }
    CHECK(comes_back(skewed));
    for (int n = 1; n < 700; n += 13) CHECK(comes_back(std::vector<uint8_t>(text.begin(), text.begin() + n)));
}

TEST(pictures_have_at_most_256_colours_and_keep_what_is_see_through) {
    packing::Picture p(64, 40);
    for (int y = 0; y < p.h; ++y)
        for (int x = 0; x < p.w; ++x) {
            uint8_t* c = p.at(x, y);
            c[0] = static_cast<uint8_t>(x * 4), c[1] = static_cast<uint8_t>(y * 6), c[2] = static_cast<uint8_t>(x * y), c[3] = x < 8 ? 0 : 255;
        }
    const std::vector<uint8_t> png = packing::png8(p, false);
    CHECK(png.size() > 100 && !memcmp(png.data(), "\x89PNG\r\n\x1a\n", 8) && png[24] == 8 && png[25] == 3);  // 8 bits, palette
    // The chunks: their sums, the palette, the opacity, the pixels.
    std::vector<uint8_t> pal, opaque, data;
    for (size_t at = 8; at + 12 <= png.size();) {
        const size_t n = static_cast<size_t>(png[at]) << 24 | png[at + 1] << 16 | png[at + 2] << 8 | png[at + 3];
        const std::string type(reinterpret_cast<const char*>(&png[at + 4]), 4);
        const uint8_t* e = &png[at + 8 + n];
        CHECK_EQ(packing::crc32(&png[at + 4], n + 4), static_cast<uint32_t>(e[0]) << 24 | static_cast<uint32_t>(e[1]) << 16 | static_cast<uint32_t>(e[2]) << 8 | e[3]);
        std::vector<uint8_t> d(png.begin() + static_cast<std::ptrdiff_t>(at + 8), png.begin() + static_cast<std::ptrdiff_t>(at + 8 + n));
        if (type == "PLTE") pal = d;
        if (type == "tRNS") opaque = d;
        if (type == "IDAT") data = std::vector<uint8_t>(d.begin() + 2, d.end() - 4);
        at += 12 + n;
    }
    CHECK(pal.size() % 3 == 0 && pal.size() <= 768 && opaque.size() == 1 && opaque[0] == 0);
    Unpack u{data};
    const std::vector<uint8_t> raw = u.all();
    CHECK(u.ok && raw.size() == static_cast<size_t>((p.w + 1) * p.h));
    int worst = 0;
    for (int y = 0; y < p.h && u.ok; ++y)
        for (int x = 0; x < p.w; ++x) {
            const size_t i = raw[static_cast<size_t>(y) * (p.w + 1) + 1 + x];
            CHECK((x < 8) == (i < opaque.size()));
            if (x >= 8)
                for (size_t c = 0; c < 3; ++c) worst = std::max(worst, abs(pal[i * 3 + c] - p.at(x, y)[c]));
        }
    CHECK(worst < 40);
    // Half the size of an even picture is that picture; see-through pixels lend no colour to their neighbours.
    packing::Picture q(8, 8, 0xFF0000FFu);
    for (int y = 0; y < 8; ++y) memset(q.at(0, y), 0, 16);
    const packing::Picture s = packing::scaled(q, 16, 4);
    for (int x = 0; x < 16; ++x) CHECK(s.at(x, 2)[3] == 0 || (s.at(x, 2)[0] == 255 && s.at(x, 2)[1] == 0));
    CHECK(s.at(0, 0)[3] == 0 && s.at(15, 3)[3] == 255);
}

TEST(a_package_is_taken_over_and_added_to) {
    const std::vector<uint8_t> prog(5000, 42), old = {1, 2, 3}, pic = {9, 8, 7, 6};
    packing::Zip first;
    first.add("eboot.bin", prog);
    first.add("sce_sys/icon0.png", old);
    const std::vector<uint8_t> base = first.finish();
    packing::Zip z;
    std::string err;
    CHECK(z.take(base, [](const std::string& n) { return n != "sce_sys/icon0.png"; }, &err) && z.count() == 1);
    z.add("sce_sys/icon0.png", pic);
    const std::vector<uint8_t> out = z.finish();
    CHECK(file_in(out, "eboot.bin") == prog && file_in(out, "sce_sys/icon0.png") == pic);
    // Cut short or damaged: refused or taken, never read past its end.
    for (size_t n = 0; n < base.size(); n += 3) {
        packing::Zip cut;
        CHECK(!cut.take(std::vector<uint8_t>(base.begin(), base.begin() + static_cast<std::ptrdiff_t>(n)), nullptr, &err));
    }
    srand(3);
    for (int i = 0; i < 3000; ++i) {
        std::vector<uint8_t> bad = base;
        for (int k = 0; k < 3; ++k) bad[static_cast<size_t>(rand()) % bad.size()] = static_cast<uint8_t>(rand() >> 3);
        packing::Zip b;
        b.take(bad, nullptr, &err);
    }
}

TEST_MAIN()
