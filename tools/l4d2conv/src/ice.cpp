// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v0.52: the ICE block cipher, thin variant (ice.h). Written from the published description
// of the algorithm: S-boxes built from Galois-field exponentiation (x^7 mod a per-box
// polynomial), a 32-bit permutation, and a 20-bit "keyed permutation" in the round function.
#include "ice.h"

#include <cstring>

namespace ice {

const uint8_t kNucKey[8] = {'S', 'D', 'h', 'f', 'i', '8', '7', '8'};

namespace {

// The S-boxes' moduli and XOR offsets (rows 0-3 of each of the four boxes).
const int kSMod[4][4] = {{333, 313, 505, 369}, {379, 375, 319, 391}, {361, 445, 451, 397}, {397, 425, 395, 505}};
const int kSXor[4][4] = {{0x83, 0x85, 0x9b, 0xcd}, {0xcc, 0xa7, 0xad, 0x41}, {0x4b, 0x2e, 0xd4, 0x33}, {0xea, 0xcb, 0x2e, 0x04}};
// Where each of the 32 bits goes in the permutation.
const uint32_t kPBox[32] = {0x00000001, 0x00000080, 0x00000400, 0x00002000, 0x00080000, 0x00200000, 0x01000000, 0x40000000,
                            0x00000008, 0x00000020, 0x00000100, 0x00004000, 0x00010000, 0x00800000, 0x04000000, 0x20000000,
                            0x00000004, 0x00000010, 0x00000200, 0x00008000, 0x00020000, 0x00400000, 0x08000000, 0x10000000,
                            0x00000002, 0x00000040, 0x00000800, 0x00001000, 0x00040000, 0x00100000, 0x02000000, 0x80000000};
const int kKeyRot[8] = {0, 1, 2, 3, 2, 1, 3, 0};

uint32_t gf_mul(uint32_t a, uint32_t b, uint32_t m) {
    uint32_t r = 0;
    while (b) {
        if (b & 1) r ^= a;
        a <<= 1;
        b >>= 1;
        if (a >= 256) a ^= m;
    }
    return r;
}

uint32_t gf_exp7(uint32_t b, uint32_t m) {
    if (b == 0) return 0;
    uint32_t x = gf_mul(b, b, m);
    x = gf_mul(b, x, m);
    x = gf_mul(x, x, m);
    return gf_mul(b, x, m);
}

uint32_t perm32(uint32_t x) {
    uint32_t r = 0;
    for (int i = 0; x; ++i, x >>= 1)
        if (x & 1) r |= kPBox[i];
    return r;
}

struct Tables {
    uint32_t sbox[4][1024];
    Tables() {
        for (int i = 0; i < 1024; ++i) {
            const int col = (i >> 1) & 0xff, row = (i & 1) | ((i & 0x200) >> 8);
            for (int s = 0; s < 4; ++s)
                sbox[s][i] = perm32(gf_exp7(static_cast<uint32_t>(col ^ kSXor[s][row]), static_cast<uint32_t>(kSMod[s][row])) << (24 - 8 * s));
        }
    }
};

const Tables& tables() {
    static const Tables t;
    return t;
}

uint32_t round_f(uint32_t p, const uint32_t k[3]) {
    const Tables& t = tables();
    const uint32_t tl = ((p >> 16) & 0x3ff) | (((p >> 14) | (p << 18)) & 0xffc00);
    const uint32_t tr = (p & 0x3ff) | ((p << 2) & 0xffc00);
    uint32_t al = k[2] & (tl ^ tr);
    uint32_t ar = al ^ tr;
    al ^= tl;
    al ^= k[0];
    ar ^= k[1];
    return t.sbox[0][al >> 10] | t.sbox[1][al & 0x3ff] | t.sbox[2][ar >> 10] | t.sbox[3][ar & 0x3ff];
}

// The 8 round keys of the thin variant, from the 64-bit key.
void schedule(const uint8_t key[8], uint32_t ks[8][3]) {
    uint32_t kb[4];
    for (int i = 0; i < 4; ++i) kb[3 - i] = (static_cast<uint32_t>(key[i * 2]) << 8) | key[i * 2 + 1];
    for (int i = 0; i < 8; ++i) {
        const int kr = kKeyRot[i];
        uint32_t v[3] = {0, 0, 0};
        for (int j = 0; j < 15; ++j)
            for (int k = 0; k < 4; ++k) {
                const int c = (kr + k) & 3;
                const uint32_t bit = kb[c] & 1;
                v[j % 3] = (v[j % 3] << 1) | bit;
                kb[c] = (kb[c] >> 1) | ((bit ^ 1) << 15);
            }
        for (int j = 0; j < 3; ++j) ks[i][j] = v[j];
    }
}

}  // namespace

void decrypt_thin(std::vector<uint8_t>& data, const uint8_t key[8]) {
    uint32_t ks[8][3];
    schedule(key, ks);
    const size_t n = data.size() / 8 * 8;
    for (size_t o = 0; o < n; o += 8) {
        uint8_t* b = data.data() + o;
        uint32_t l = (uint32_t(b[0]) << 24) | (uint32_t(b[1]) << 16) | (uint32_t(b[2]) << 8) | b[3];
        uint32_t r = (uint32_t(b[4]) << 24) | (uint32_t(b[5]) << 16) | (uint32_t(b[6]) << 8) | b[7];
        for (int i = 7; i > 0; i -= 2) {
            l ^= round_f(r, ks[i]);
            r ^= round_f(l, ks[i - 1]);
        }
        const uint32_t out[2] = {r, l};
        for (int w = 0; w < 2; ++w)
            for (int k = 0; k < 4; ++k) b[w * 4 + k] = static_cast<uint8_t>(out[w] >> (24 - 8 * k));
    }
}

}  // namespace ice
