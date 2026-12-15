// Copyright (c) 2025-2026 natusor (MONEU)
// Distributed under the MIT software license

// Writes the blocks of the active chain, from genesis up to a chosen height,
// into one file a new node can read instead of asking the network for them.
//
// It works on a copy of a data directory and never on the directory of a
// running node. The file holds the blocks in height order, each one as the
// network magic, the block size and the block itself, which is the layout
// of the block files on disk. The last block has to be a checkpoint, as a
// node only reads a file that ends at one.

#include <iostream>
#include <fstream>
#include <string>
#include <vector>
#include <cstdint>
#include <cstdio>
#include <cstdlib>

#include <boost/filesystem.hpp>

#include "storage/chain_state.h"
#include "node/data_dir.h"
#include "primitives/block.h"
#include "chainparams.h"

#include "crypto/sha2.h"

namespace fs = boost::filesystem;

using MONEU::Block;
using MONEU::BlockHeader;
using PNC::bytes32;

static std::string HashToHex(const uint8_t* data, size_t len)
{
    static const char* digits = "0123456789abcdef";
    std::string out;
    out.reserve(len * 2);
    for (size_t i = 0; i < len; ++i) {
        out.push_back(digits[data[i] >> 4]);
        out.push_back(digits[data[i] & 0x0F]);
    }
    return out;
}

static bool SamePath(const fs::path& a, const fs::path& b)
{
    boost::system::error_code ec;
    if (!fs::exists(a, ec) || !fs::exists(b, ec)) return false;
    const bool same = fs::equivalent(a, b, ec);
    return !ec && same;
}

static int Fail(const std::string& what)
{
    std::cout << "Stopped: " << what << std::endl;
    return 1;
}

int main(int argc, char* argv[])
{
    if (argc != 4) {
        std::cout << "Usage: moneu-bootstrap <copy of data directory> "
                     "<last height> <output file>\n";
        return 1;
    }

    const fs::path dataDir(argv[1]);
    const fs::path outPath(argv[3]);

    uint32_t lastHeight = 0;
    try {
        size_t used = 0;
        const unsigned long value = std::stoul(argv[2], &used, 10);
        if (used != std::string(argv[2]).size() || value > 0x7FFFFFFFul) {
            return Fail("the height is not a number");
        }
        lastHeight = static_cast<uint32_t>(value);
    } catch (const std::exception&) {
        return Fail("the height is not a number");
    }

    if (lastHeight == 0 || !NetParams::IsCheckpoint(lastHeight)) {
        std::string list;
        for (size_t i = 0; i < NetParams::CHECKPOINT_COUNT; ++i) {
            const uint64_t h = NetParams::MAINNET_CHECKPOINTS[i].height;
            if (h == 0) continue;
            if (!list.empty()) list += ", ";
            list += std::to_string(h);
        }
        return Fail("the file must end at a checkpoint. Checkpoints: " +
                    list);
    }

    if (!fs::is_directory(dataDir / "blocks") ||
        !fs::is_directory(dataDir / "chain") ||
        !fs::is_directory(dataDir / "chainstate")) {
        return Fail("no chain data in " + dataDir.string());
    }
    if (SamePath(dataDir, MONEU::node::DataDir().GetDataDir())) {
        return Fail("this is the data directory of the node itself. "
                    "Make a copy and point at the copy");
    }
    if (fs::exists(outPath)) {
        return Fail("the output file already exists");
    }

    try {
        MONEU::storage::ChainState chain(dataDir, 32 * 1024 * 1024);
        if (!chain.Initialize()) {
            return Fail("the chain data could not be opened");
        }

        const uint32_t tip = chain.GetHeight();
        if (lastHeight > tip) {
            return Fail("the chain in this directory ends at height " +
                        std::to_string(tip));
        }

        std::ofstream out(outPath.string(),
                          std::ios::binary | std::ios::trunc);
        if (!out.is_open()) {
            return Fail("cannot create " + outPath.string());
        }

        SHA256_CTX sha;
        sha256_Init(&sha);

        uint64_t total = 0;
        bytes32 prevHash;
        prevHash.fill(0);
        bytes32 lastHash;
        lastHash.fill(0);

        for (uint32_t height = 0; height <= lastHeight; ++height) {
            bytes32 hash;
            Block block;
            if (!chain.GetBlockHashByHeight(height, hash) ||
                !chain.GetBlock(block, hash)) {
                out.close();
                fs::remove(outPath);
                return Fail("cannot read the block at height " +
                            std::to_string(height));
            }

            const BlockHeader& hdr = block.GetHeader();
            bool sound = hdr.GetHash() == hash &&
                         hdr.GetHeight() == height;
            if (height == 0) {
                sound = sound && hash == NetParams::GetGenesisHash();
            } else {
                sound = sound && hdr.GetPrevBlockHash() == prevHash;
            }
            if (sound && NetParams::IsCheckpoint(height)) {
                sound = hash == NetParams::GetCheckpointHash(height);
            }
            if (!sound) {
                out.close();
                fs::remove(outPath);
                return Fail("the block at height " +
                            std::to_string(height) +
                            " does not belong to the chain");
            }

            const std::vector<uint8_t> data = block.Serialize();
            const uint32_t size = static_cast<uint32_t>(data.size());

            uint8_t frame[8];
            for (int i = 0; i < 4; ++i) {
                frame[i] = NetParams::MAINNET_MAGIC[i];
            }
            frame[4] = static_cast<uint8_t>( size        & 0xFF);
            frame[5] = static_cast<uint8_t>((size >>  8) & 0xFF);
            frame[6] = static_cast<uint8_t>((size >> 16) & 0xFF);
            frame[7] = static_cast<uint8_t>((size >> 24) & 0xFF);

            out.write(reinterpret_cast<const char*>(frame), sizeof(frame));
            out.write(reinterpret_cast<const char*>(data.data()),
                      static_cast<std::streamsize>(data.size()));
            if (!out.good()) {
                out.close();
                fs::remove(outPath);
                return Fail("writing the output file failed");
            }

            sha256_Update(&sha, frame, sizeof(frame));
            sha256_Update(&sha, data.data(), data.size());
            total += sizeof(frame) + data.size();

            prevHash = hash;
            lastHash = hash;

            if (height % 5000 == 0 || height == lastHeight) {
                std::cout << "block " << height << " of " << lastHeight
                          << std::endl;
            }
        }

        out.flush();
        out.close();
        if (out.fail()) {
            fs::remove(outPath);
            return Fail("writing the output file failed");
        }

        uint8_t digest[SHA256_DIGEST_LENGTH];
        sha256_Final(&sha, digest);

        std::cout << "\n";
        std::cout << "file      " << outPath.string() << "\n";
        std::cout << "blocks    0 to " << lastHeight << "\n";
        std::cout << "bytes     " << total << "\n";
        std::cout << "last hash " << HashToHex(lastHash.data(),
                                               lastHash.size()) << "\n";
        std::cout << "sha256    " << HashToHex(digest, sizeof(digest))
                  << "\n";
        std::cout << "the last block is the checkpoint at height "
                  << lastHeight << "\n";
    } catch (const std::exception& e) {
        boost::system::error_code ec;
        fs::remove(outPath, ec);
        return Fail(e.what());
    }

    return 0;
}
