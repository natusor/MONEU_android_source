// Copyright (c) 2025-2026 natusor (MONEU)
// Distributed under the MIT software license

#include "noise_phone.h"

#include <algorithm>
#include <chrono>
#include <fstream>
#include <set>

#if defined(__linux__)
#include <sys/random.h>
#include <cerrno>
#endif

namespace MONEU {

namespace {

uint64_t NowNs()
{
    return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count());
}

void AppendU64(std::vector<uint8_t>& buf, uint64_t v)
{
    for (int i = 0; i < 8; ++i) buf.push_back(static_cast<uint8_t>(v >> (8 * i)));
}

uint64_t SplitMix(uint64_t& state)
{
    uint64_t z = (state += 0x9E3779B97F4A7C15ULL);
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL;
    return z ^ (z >> 31);
}

} // namespace

PhoneNoise::PhoneNoise()
    : mPos(0)
{
}

PhoneNoise::~PhoneNoise()
{
    std::fill(mNext.begin(), mNext.end(), 0);
}

// The time of a walk of dependent reads through the buffer. One cycle through
// the whole buffer, so a walk does not settle in a cache.
uint64_t PhoneNoise::Walk()
{
    const uint32_t mask = static_cast<uint32_t>(mNext.size() - 1);
    const uint64_t start = NowNs();
    uint32_t p = mPos;
    for (unsigned k = 0; k < WALK_STEPS; ++k) p = mNext[p];
    const uint64_t took = NowNs() - start;
    mPos = (p + static_cast<uint32_t>(took)) & mask;
    return took;
}

bool PhoneNoise::ReadKernel(uint8_t* out, size_t size)
{
#if defined(__linux__)
    size_t got = 0;
    while (got < size) {
        const ssize_t n = getrandom(out + got, size - got, 0);
        if (n < 0) {
            if (errno == EINTR) continue;
            return false;
        }
        got += static_cast<size_t>(n);
    }
    return true;
#else
    std::ifstream f("/dev/urandom", std::ios::binary);
    if (!f.is_open()) return false;
    f.read(reinterpret_cast<char*>(out), static_cast<std::streamsize>(size));
    return f.gcount() == static_cast<std::streamsize>(size);
#endif
}

bool PhoneNoise::Check(std::string& why)
{
    const size_t entries = WALK_BYTES / sizeof(uint32_t);
    mNext.assign(entries, 0);
    uint64_t state = NowNs() ^ reinterpret_cast<uintptr_t>(this);
    for (size_t i = 0; i < entries; ++i) mNext[i] = static_cast<uint32_t>(i);
    for (size_t i = entries - 1; i > 0; --i)
        std::swap(mNext[i], mNext[static_cast<size_t>(SplitMix(state) % i)]);
    mPos = static_cast<uint32_t>(SplitMix(state)) & static_cast<uint32_t>(entries - 1);

    const uint64_t first = NowNs();
    for (volatile int spin = 0; spin < 100000; ++spin) { }
    if (NowNs() == first) {
        why = "the phone timer does not advance";
        return false;
    }

    unsigned distinct = 0;
    uint64_t prev = NowNs();
    for (unsigned i = 0; i < 1000; ++i) {
        const uint64_t now = NowNs();
        if (now != prev) ++distinct;
        prev = now;
    }
    if (distinct < 20) {
        why = "the phone timer is too coarse: only " + std::to_string(distinct) +
              " of 1000 consecutive reads differed";
        return false;
    }

    std::set<uint64_t> seen;
    for (unsigned i = 0; i < 256; ++i) seen.insert(Walk());
    if (seen.size() < 8) {
        why = "the memory timings barely vary: only " + std::to_string(seen.size()) +
              " distinct values in 256 walks";
        return false;
    }

    uint8_t probe[KERNEL_BYTES];
    if (!ReadKernel(probe, sizeof(probe))) {
        why = "the kernel random generator could not be read";
        return false;
    }
    std::fill(probe, probe + sizeof(probe), 0);
    return true;
}

bool PhoneNoise::Harvest(std::vector<uint8_t>& batch, std::string& why)
{
    if (mNext.empty()) {
        why = "the phone noise was not checked first";
        return false;
    }
    uint64_t lowest = ~0ULL, highest = 0;
    for (unsigned i = 0; i < WALKS_PER_PORTION; ++i) {
        const uint64_t took = Walk();
        lowest = std::min(lowest, took);
        highest = std::max(highest, took);
        AppendU64(batch, took);
    }
    // Every walk of a portion taking exactly as long means the timer stopped.
    if (lowest == highest) {
        why = "the phone timer stopped while the noise file was made";
        return false;
    }

    uint8_t kernel[KERNEL_BYTES];
    if (!ReadKernel(kernel, sizeof(kernel))) {
        why = "the kernel random generator could not be read";
        return false;
    }
    batch.insert(batch.end(), kernel, kernel + sizeof(kernel));
    std::fill(kernel, kernel + sizeof(kernel), 0);
    return true;
}

} // namespace MONEU
