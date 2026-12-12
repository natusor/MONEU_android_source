// Copyright (c) 2026 natusor (MONEU)
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://www.opensource.org/licenses/mit-license.php.

#ifndef MONEU_CRYPTO_ALATYR256_H
#define MONEU_CRYPTO_ALATYR256_H

#include <cstddef>
#include <cstdint>

// ALATYR-256, a sponge on a 1024-bit ARX permutation: rate 512 bits,
// capacity 512 bits, 16 rounds, 256-bit digest. Its security is a design
// target until public analysis, so MONEU only uses it together with SHA-512.
static const size_t ALATYR256_OUTPUT_SIZE = 32;

void Alatyr256(const uint8_t* data, size_t len, uint8_t out[ALATYR256_OUTPUT_SIZE]);

#endif // MONEU_CRYPTO_ALATYR256_H
