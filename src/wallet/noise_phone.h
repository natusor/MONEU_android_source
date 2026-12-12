// Copyright (c) 2025-2026 natusor (MONEU)
// Distributed under the MIT software license

#ifndef MONEU_WALLET_NOISE_PHONE_H
#define MONEU_WALLET_NOISE_PHONE_H

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace MONEU {

// Noise for the noise file on a phone. The phone timer is too coarse for the
// short timings of a computer, so it times walks through a buffer larger than
// the caches, and the kernel random generator goes into every portion.
class PhoneNoise {
public:
    PhoneNoise();
    ~PhoneNoise();

    // The raw timing is tested before anything is mixed, as on a computer.
    bool Check(std::string& why);

    // Appends the raw noise for one portion of the file.
    bool Harvest(std::vector<uint8_t>& batch, std::string& why);

    static const size_t   WALK_BYTES = 8u << 20;
    static const unsigned WALK_STEPS = 64;
    static const unsigned WALKS_PER_PORTION = 16;
    static const size_t   KERNEL_BYTES = 64;

private:
    uint64_t Walk();
    bool ReadKernel(uint8_t* out, size_t size);

    std::vector<uint32_t> mNext;
    uint32_t              mPos;
};

} // namespace MONEU

#endif // MONEU_WALLET_NOISE_PHONE_H
