// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// See seal.h.
#include "seal.h"

#include <string.h>

namespace net {

namespace {

uint32_t le32(const uint8_t* p) { return p[0] | static_cast<uint32_t>(p[1]) << 8 | static_cast<uint32_t>(p[2]) << 16 | static_cast<uint32_t>(p[3]) << 24; }
void put32(uint8_t* p, uint32_t v) {
    for (int k = 0; k < 4; ++k) p[k] = static_cast<uint8_t>(v >> (8 * k));
}
uint32_t rotl(uint32_t v, int n) { return v << n | v >> (32 - n); }
uint32_t rotr(uint32_t v, int n) { return v >> n | v << (32 - n); }

// ---- [RFC 7748] numbers modulo 2^255 - 19, as eight 32-bit words, kept below 2^256 (= 38) ----

struct Fe {
    uint32_t w[8];
};

// The carry out of 2^256 comes back in as 38 times itself. After the second round nothing is left to carry.
void fold(Fe* r, uint64_t carry) {
    for (int round = 0; round < 2; ++round) {
        uint64_t c = carry * 38;
        for (uint32_t& w : r->w) {
            c += w;
            w = static_cast<uint32_t>(c);
            c >>= 32;
        }
        carry = c;
    }
    r->w[0] += static_cast<uint32_t>(carry) * 38;
}

Fe add(const Fe& a, const Fe& b) {
    Fe r;
    uint64_t c = 0;
    for (int i = 0; i < 8; ++i) {
        c += static_cast<uint64_t>(a.w[i]) + b.w[i];
        r.w[i] = static_cast<uint32_t>(c);
        c >>= 32;
    }
    fold(&r, c);
    return r;
}

Fe sub(const Fe& a, const Fe& b) {
    Fe r;
    int64_t c = 0;
    for (int i = 0; i < 8; ++i) {
        c += static_cast<int64_t>(a.w[i]) - b.w[i];
        r.w[i] = static_cast<uint32_t>(c);
        c >>= 32;  // 0 or -1
    }
    for (int round = 0; round < 2; ++round) {  // 2^256 too much was borrowed: that is 38
        c *= 38;
        for (uint32_t& w : r.w) {
            c += w;
            w = static_cast<uint32_t>(c);
            c >>= 32;
        }
    }
    r.w[0] += static_cast<uint32_t>(c * 38);
    return r;
}

Fe mul(const Fe& a, const Fe& b) {
    uint32_t t[16] = {};
    for (int i = 0; i < 8; ++i) {
        uint64_t c = 0;
        for (int k = 0; k < 8; ++k) {
            c += static_cast<uint64_t>(a.w[i]) * b.w[k] + t[i + k];  // never above 2^64 - 1
            t[i + k] = static_cast<uint32_t>(c);
            c >>= 32;
        }
        t[i + 8] = static_cast<uint32_t>(c);
    }
    Fe r;
    uint64_t c = 0;
    for (int i = 0; i < 8; ++i) {
        c += static_cast<uint64_t>(t[i + 8]) * 38 + t[i];
        r.w[i] = static_cast<uint32_t>(c);
        c >>= 32;
    }
    fold(&r, c);
    return r;
}

Fe times(const Fe& a, uint32_t k) {
    Fe r;
    uint64_t c = 0;
    for (int i = 0; i < 8; ++i) {
        c += static_cast<uint64_t>(a.w[i]) * k;
        r.w[i] = static_cast<uint32_t>(c);
        c >>= 32;
    }
    fold(&r, c);
    return r;
}

void swap_if(uint32_t yes, Fe* a, Fe* b) {
    const uint32_t m = 0u - yes;
    for (int i = 0; i < 8; ++i) {
        const uint32_t t = m & (a->w[i] ^ b->w[i]);
        a->w[i] ^= t;
        b->w[i] ^= t;
    }
}

// ---- [RFC 8439] ----

void chacha_block(const uint8_t key[32], uint32_t counter, const uint8_t nonce[12], uint8_t out[64]) {
    uint32_t s[16] = {0x61707865u, 0x3320646eu, 0x79622d32u, 0x6b206574u};
    for (int i = 0; i < 8; ++i) s[4 + i] = le32(key + 4 * i);
    s[12] = counter;
    for (int i = 0; i < 3; ++i) s[13 + i] = le32(nonce + 4 * i);
    uint32_t x[16];
    memcpy(x, s, sizeof x);
    auto quarter = [&x](int a, int b, int c, int d) {
        x[a] += x[b], x[d] = rotl(x[d] ^ x[a], 16);
        x[c] += x[d], x[b] = rotl(x[b] ^ x[c], 12);
        x[a] += x[b], x[d] = rotl(x[d] ^ x[a], 8);
        x[c] += x[d], x[b] = rotl(x[b] ^ x[c], 7);
    };
    for (int i = 0; i < 10; ++i) {
        quarter(0, 4, 8, 12), quarter(1, 5, 9, 13), quarter(2, 6, 10, 14), quarter(3, 7, 11, 15);
        quarter(0, 5, 10, 15), quarter(1, 6, 11, 12), quarter(2, 7, 8, 13), quarter(3, 4, 9, 14);
    }
    for (int i = 0; i < 16; ++i) put32(out + 4 * i, x[i] + s[i]);
}

void chacha(const uint8_t key[32], const uint8_t nonce[12], const uint8_t* in, size_t n, uint8_t* out) {
    uint8_t b[64];
    for (size_t at = 0; at < n; at += 64) {
        chacha_block(key, static_cast<uint32_t>(at / 64) + 1, nonce, b);
        for (size_t k = 0; k < 64 && at + k < n; ++k) out[at + k] = in[at + k] ^ b[k];
    }
}

// Poly1305 over whole blocks (all that the sealing needs: its parts are filled up to 16 with zeros), modulo 2^130 - 5
// in five words of 26 bits.
struct Poly {
    uint32_t r[5], h[5] = {}, s[4];
    explicit Poly(const uint8_t key[32]) {
        r[0] = le32(key) & 0x3ffffffu;
        r[1] = le32(key + 3) >> 2 & 0x3ffff03u;
        r[2] = le32(key + 6) >> 4 & 0x3ffc0ffu;
        r[3] = le32(key + 9) >> 6 & 0x3f03fffu;
        r[4] = le32(key + 12) >> 8 & 0x00fffffu;
        for (int i = 0; i < 4; ++i) s[i] = le32(key + 16 + 4 * i);
    }
    void block(const uint8_t m[16]) {
        h[0] += le32(m) & 0x3ffffffu;
        h[1] += le32(m + 3) >> 2 & 0x3ffffffu;
        h[2] += le32(m + 6) >> 4 & 0x3ffffffu;
        h[3] += le32(m + 9) >> 6;
        h[4] += le32(m + 12) >> 8 | 1u << 24;
        uint64_t d[5];
        for (int i = 0; i < 5; ++i) {
            d[i] = 0;
            for (int k = 0; k < 5; ++k) d[i] += static_cast<uint64_t>(h[k]) * (k <= i ? r[i - k] : r[i + 5 - k] * 5);
        }
        uint64_t c = 0;
        for (int i = 0; i < 5; ++i) {
            d[i] += c;
            h[i] = static_cast<uint32_t>(d[i]) & 0x3ffffffu;
            c = d[i] >> 26;
        }
        h[0] += static_cast<uint32_t>(c) * 5;
        h[1] += h[0] >> 26;
        h[0] &= 0x3ffffffu;
    }
    void padded(const uint8_t* p, size_t n) {
        uint8_t b[16];
        for (size_t at = 0; at < n; at += 16) {
            const size_t k = n - at < 16 ? n - at : 16;
            memset(b, 0, sizeof b);
            memcpy(b, p + at, k);
            block(b);
        }
    }
    void end(uint8_t tag[16]) {
        for (int round = 0; round < 2; ++round) {
            uint32_t c = 0;
            for (int i = 0; i < 5; ++i) {
                h[i] += c;
                c = h[i] >> 26;
                h[i] &= 0x3ffffffu;
            }
            h[0] += c * 5;
        }
        // h - (2^130 - 5), if that is not below zero.
        uint32_t g[5], c = 5;
        for (int i = 0; i < 5; ++i) {
            g[i] = h[i] + c;
            c = g[i] >> 26;
            g[i] &= 0x3ffffffu;
        }
        const uint32_t m = 0u - c;
        for (int i = 0; i < 5; ++i) h[i] = (h[i] & ~m) | (g[i] & m);
        const uint32_t w[4] = {h[0] | h[1] << 26, h[1] >> 6 | h[2] << 20, h[2] >> 12 | h[3] << 14, h[3] >> 18 | h[4] << 8};
        uint64_t f = 0;
        for (int i = 0; i < 4; ++i) {
            f += static_cast<uint64_t>(w[i]) + s[i];
            put32(tag + 4 * i, static_cast<uint32_t>(f));
            f >>= 32;
        }
    }
};

void tag_of(const uint8_t key[32], const uint8_t nonce[12], const uint8_t* extra, size_t extra_n, const uint8_t* sealed, size_t n, uint8_t tag[16]) {
    uint8_t once[64], len[16] = {};
    chacha_block(key, 0, nonce, once);
    Poly p(once);
    p.padded(extra, extra_n);
    p.padded(sealed, n);
    put32(len, static_cast<uint32_t>(extra_n));
    put32(len + 8, static_cast<uint32_t>(n));
    p.block(len);
    p.end(tag);
}

}  // namespace

void x25519(uint8_t out[32], const uint8_t secret[32], const uint8_t theirs[32]) {
    uint8_t k[32];
    memcpy(k, secret, 32);
    k[0] &= 248;
    k[31] = static_cast<uint8_t>((k[31] & 127) | 64);
    Fe x1, x2 = {{1}}, z2 = {{0}}, x3, z3 = {{1}};
    for (int i = 0; i < 8; ++i) x1.w[i] = le32(theirs + 4 * i);
    x1.w[7] &= 0x7fffffffu;
    x3 = x1;
    uint32_t swapped = 0;
    for (int t = 254; t >= 0; --t) {  // section 5's ladder
        const uint32_t bit = k[t / 8] >> (t & 7) & 1u;
        swap_if(swapped ^ bit, &x2, &x3);
        swap_if(swapped ^ bit, &z2, &z3);
        swapped = bit;
        const Fe a = add(x2, z2), b = sub(x2, z2), aa = mul(a, a), bb = mul(b, b), e = sub(aa, bb);
        const Fe da = mul(sub(x3, z3), a), cb = mul(add(x3, z3), b), p = add(da, cb), q = sub(da, cb);
        x3 = mul(p, p);
        z3 = mul(x1, mul(q, q));
        x2 = mul(aa, bb);
        z2 = mul(e, add(aa, times(e, 121665)));
    }
    swap_if(swapped, &x2, &x3);
    swap_if(swapped, &z2, &z3);
    // x2 / z2: z2 to the power of 2^255 - 21, whose bits are all ones but for 2 and 4.
    Fe inv = z2;
    for (int i = 253; i >= 0; --i) {
        inv = mul(inv, inv);
        if (i != 2 && i != 4) inv = mul(inv, z2);
    }
    Fe r = mul(x2, inv);
    // The one number below 2^255 - 19 that it is: twice, as it can be above that by more than once.
    for (int round = 0; round < 2; ++round) {
        Fe g;
        uint64_t c = 19;
        for (int i = 0; i < 8; ++i) {
            c += r.w[i];
            g.w[i] = static_cast<uint32_t>(c);
            c >>= 32;
        }
        const uint32_t over = 0u - static_cast<uint32_t>(c != 0 || g.w[7] >> 31);
        g.w[7] &= 0x7fffffffu;
        if (c) g.w[7] |= 0x80000000u;  // it was above 2^256 - 19: the next round takes the rest
        for (int i = 0; i < 8; ++i) r.w[i] = (r.w[i] & ~over) | (g.w[i] & over);
    }
    for (int i = 0; i < 8; ++i) put32(out + 4 * i, r.w[i]);
}

void x25519_public(uint8_t out[32], const uint8_t secret[32]) {
    static const uint8_t kBase[32] = {9};
    x25519(out, secret, kBase);
}

void seal(const uint8_t key[32], const uint8_t nonce[12], const uint8_t* extra, size_t extra_n, const uint8_t* in, size_t n, uint8_t* out) {
    chacha(key, nonce, in, n, out);
    tag_of(key, nonce, extra, extra_n, out, n, out + n);
}

bool unseal(const uint8_t key[32], const uint8_t nonce[12], const uint8_t* extra, size_t extra_n, const uint8_t* in, size_t n, uint8_t* out) {
    if (n < kSealTag) return false;
    n -= kSealTag;
    uint8_t tag[16], wrong = 0;
    tag_of(key, nonce, extra, extra_n, in, n, tag);
    for (size_t k = 0; k < kSealTag; ++k) wrong = static_cast<uint8_t>(wrong | (tag[k] ^ in[n + k]));
    if (wrong) return false;
    chacha(key, nonce, in, n, out);
    return true;
}

void sha256(const uint8_t* p, size_t n, uint8_t out[32]) {
    static const uint32_t k[64] = {
        0x428a2f98u, 0x71374491u, 0xb5c0fbcfu, 0xe9b5dba5u, 0x3956c25bu, 0x59f111f1u, 0x923f82a4u, 0xab1c5ed5u, 0xd807aa98u, 0x12835b01u, 0x243185beu, 0x550c7dc3u, 0x72be5d74u,
        0x80deb1feu, 0x9bdc06a7u, 0xc19bf174u, 0xe49b69c1u, 0xefbe4786u, 0x0fc19dc6u, 0x240ca1ccu, 0x2de92c6fu, 0x4a7484aau, 0x5cb0a9dcu, 0x76f988dau, 0x983e5152u, 0xa831c66du,
        0xb00327c8u, 0xbf597fc7u, 0xc6e00bf3u, 0xd5a79147u, 0x06ca6351u, 0x14292967u, 0x27b70a85u, 0x2e1b2138u, 0x4d2c6dfcu, 0x53380d13u, 0x650a7354u, 0x766a0abbu, 0x81c2c92eu,
        0x92722c85u, 0xa2bfe8a1u, 0xa81a664bu, 0xc24b8b70u, 0xc76c51a3u, 0xd192e819u, 0xd6990624u, 0xf40e3585u, 0x106aa070u, 0x19a4c116u, 0x1e376c08u, 0x2748774cu, 0x34b0bcb5u,
        0x391c0cb3u, 0x4ed8aa4au, 0x5b9cca4fu, 0x682e6ff3u, 0x748f82eeu, 0x78a5636fu, 0x84c87814u, 0x8cc70208u, 0x90befffau, 0xa4506cebu, 0xbef9a3f7u, 0xc67178f2u};
    uint32_t h[8] = {0x6a09e667u, 0xbb67ae85u, 0x3c6ef372u, 0xa54ff53au, 0x510e527fu, 0x9b05688cu, 0x1f83d9abu, 0x5be0cd19u};
    const size_t whole = n / 64, blocks = (n + 9 + 63) / 64;
    for (size_t b = 0; b < blocks; ++b) {
        uint8_t m[64];
        if (b < whole) {
            memcpy(m, p + b * 64, 64);
        } else {
            memset(m, 0, sizeof m);
            const size_t at = b * 64, left = at < n ? n - at : 0;
            if (left) memcpy(m, p + at, left);
            if (b == whole) m[left] = 0x80;
            if (b + 1 == blocks)
                for (int i = 0; i < 8; ++i) m[63 - i] = static_cast<uint8_t>(static_cast<uint64_t>(n) * 8 >> (8 * i));
        }
        uint32_t w[64];
        for (int i = 0; i < 16; ++i) w[i] = static_cast<uint32_t>(m[4 * i]) << 24 | static_cast<uint32_t>(m[4 * i + 1]) << 16 | static_cast<uint32_t>(m[4 * i + 2]) << 8 | m[4 * i + 3];
        for (int i = 16; i < 64; ++i)
            w[i] = w[i - 16] + w[i - 7] + (rotr(w[i - 15], 7) ^ rotr(w[i - 15], 18) ^ w[i - 15] >> 3) + (rotr(w[i - 2], 17) ^ rotr(w[i - 2], 19) ^ w[i - 2] >> 10);
        uint32_t v[8];
        memcpy(v, h, sizeof v);
        for (int i = 0; i < 64; ++i) {
            const uint32_t t1 = v[7] + (rotr(v[4], 6) ^ rotr(v[4], 11) ^ rotr(v[4], 25)) + ((v[4] & v[5]) ^ (~v[4] & v[6])) + k[i] + w[i];
            const uint32_t t2 = (rotr(v[0], 2) ^ rotr(v[0], 13) ^ rotr(v[0], 22)) + ((v[0] & v[1]) ^ (v[0] & v[2]) ^ (v[1] & v[2]));
            memmove(v + 1, v, 7 * sizeof v[0]);
            v[4] += t1;
            v[0] = t1 + t2;
        }
        for (int i = 0; i < 8; ++i) h[i] += v[i];
    }
    for (int i = 0; i < 8; ++i)
        for (int j = 0; j < 4; ++j) out[4 * i + j] = static_cast<uint8_t>(h[i] >> (24 - 8 * j));
}

}  // namespace net
