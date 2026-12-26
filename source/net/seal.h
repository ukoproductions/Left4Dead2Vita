// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v1.0.1 messages that only one other player can read, sent over a channel that anybody can listen to. [Ours]
//
// X25519 ([RFC 7748]) gives two players the same secret from each other's public key, SHA-256 ([FIPS 180-4]) makes a
// key of it for each direction, and ChaCha20-Poly1305 ([RFC 8439]) seals. Written from those documents;
// tests/host/seal_test.cpp has their examples. It hides the players' internet addresses from everybody else who reads
// the public message servers (net/meet.h). It does not prove who somebody is: whoever is met is a stranger all the same.
#pragma once

#include <stddef.h>
#include <stdint.h>

namespace net {

constexpr size_t kSealTag = 16;  // a sealed message is this much longer

void sha256(const uint8_t* p, size_t n, uint8_t out[32]);

// The public key of `secret` (32 random bytes), and the secret shared with the holder of `theirs`.
void x25519_public(uint8_t out[32], const uint8_t secret[32]);
void x25519(uint8_t out[32], const uint8_t secret[32], const uint8_t theirs[32]);

// `out` holds n + kSealTag bytes. A key and a nonce must never be used for two different messages.
void seal(const uint8_t key[32], const uint8_t nonce[12], const uint8_t* extra, size_t extra_n, const uint8_t* in, size_t n, uint8_t* out);
// `n`: with the tag; `out` holds n - kSealTag bytes. False (and nothing written) if a bit of it is not as it was sealed.
bool unseal(const uint8_t key[32], const uint8_t nonce[12], const uint8_t* extra, size_t extra_n, const uint8_t* in, size_t n, uint8_t* out);

}  // namespace net
