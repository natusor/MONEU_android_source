// Copyright (c) 2026 natusor (MONEU)
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://www.opensource.org/licenses/mit-license.php.

// The name comes from Alatyr, the stone at the centre of the world in Slavic
// myth that was said to be unbreakable. Half of the state lies hidden like the
// stone beneath the sea and it is never output.

#include "alatyr256.h"

extern "C" {
#include "memzero.h"
}

#include <cstring>

namespace {

const int      NW     = 32;          // words in the state, 1024 bits
const int      RATE   = 16;          // words absorbed per block, 512 bits
const int      ROUNDS = 16;          // permutation rounds
const uint8_t  DOMAIN = 0x21;        // domain separation byte
const uint32_t PHI32  = 0x9E3779B9u; // golden ratio constant
const uint32_t IV     = 0x6A09E667u; // frac(sqrt(2)), the SHA-2 IV word

inline uint32_t Rotl(uint32_t x, int n)
{
    return (x << n) | (x >> (32 - n));
}

inline void QuarterRound(uint32_t* s, int a, int b, int c, int d)
{
    s[a] += s[b]; s[d] = Rotl(s[d] ^ s[a], 16);
    s[c] += s[d]; s[b] = Rotl(s[b] ^ s[c], 12);
    s[a] += s[b]; s[d] = Rotl(s[d] ^ s[a],  8);
    s[c] += s[d]; s[b] = Rotl(s[b] ^ s[c],  7);
}

void Permute(uint32_t* s)
{
    for (int r = 0; r < ROUNDS; ++r) {
        // Round constant RC[j] = PHI32 * (j + 1), plus the round number.
        for (int j = 0; j < NW; ++j)
            s[j] ^= PHI32 * static_cast<uint32_t>(j + 1) + static_cast<uint32_t>(r);
        for (int c = 0; c < 8; ++c)
            QuarterRound(s, c, 8 + c, 16 + c, 24 + c);
        for (int c = 0; c < 8; ++c)
            QuarterRound(s, c, 8 + ((c + 1) & 7), 16 + ((c + 2) & 7), 24 + ((c + 3) & 7));
    }
}

void Absorb(uint32_t* s, const uint8_t* block)
{
    for (int i = 0; i < RATE; ++i) {
        s[i] ^= static_cast<uint32_t>(block[4 * i])
              | (static_cast<uint32_t>(block[4 * i + 1]) << 8)
              | (static_cast<uint32_t>(block[4 * i + 2]) << 16)
              | (static_cast<uint32_t>(block[4 * i + 3]) << 24);
    }
    Permute(s);
}

} // namespace

void Alatyr256(const uint8_t* data, size_t len, uint8_t out[ALATYR256_OUTPUT_SIZE])
{
    uint32_t s[NW];
    for (int j = 0; j < NW; ++j) s[j] = IV ^ (PHI32 * static_cast<uint32_t>(j));

    const size_t full = len / 64;
    for (size_t b = 0; b < full; ++b) Absorb(s, data + 64 * b);

    // Padding: the domain byte, zeros up to a 64-byte boundary, then the top
    // bit of the last byte set.
    uint8_t last[64];
    std::memset(last, 0, sizeof(last));
    const size_t rest = len - 64 * full;
    if (rest) std::memcpy(last, data + 64 * full, rest);
    last[rest] = DOMAIN;
    last[63] |= 0x80;
    Absorb(s, last);

    for (int i = 0; i < 8; ++i) {
        out[4 * i]     = static_cast<uint8_t>(s[i]);
        out[4 * i + 1] = static_cast<uint8_t>(s[i] >> 8);
        out[4 * i + 2] = static_cast<uint8_t>(s[i] >> 16);
        out[4 * i + 3] = static_cast<uint8_t>(s[i] >> 24);
    }
    memzero(last, sizeof(last));
    memzero(s, sizeof(s));
}
