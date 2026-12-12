// Copyright (c) 2025-2026 natusor (MONEU)
// Distributed under the MIT software license

#include "noisejob.h"
#include "milang.h"

#include "chainparams.h"
#include "primitives/keys.h"
#include "wallet/noise_generator.h"
#include "wallet/noise_phone.h"
#include "wallet/noise_store.h"
#include "wallet/noise_tree.h"

#ifdef MI_PHONE_ENTROPY
#include "phoneentropy.h"
#endif

#include <sys/stat.h>
#ifdef WIN32
#include <direct.h>
#endif

#include <algorithm>
#include <iomanip>
#include <sstream>
#include <vector>

namespace mi {

static const size_t   NOISE_FILE_BYTES = ::NetParams::NOISE_FILE_BYTES;
static const uint32_t NOISE_LEAF_COUNT = ::NetParams::NOISE_LEAF_COUNT_VALUE;

static std::string ToHex(const MONEU::bytes32& b)
{
    static const char* hex = "0123456789abcdef";
    std::string out;
    out.reserve(64);
    for (size_t i = 0; i < b.size(); ++i) {
        out.push_back(hex[(b[i] >> 4) & 0xF]);
        out.push_back(hex[b[i] & 0xF]);
    }
    return out;
}

static bool EnsureDir(const std::string& path)
{
    struct stat st;
    if (stat(path.c_str(), &st) == 0) {
        return (st.st_mode & S_IFDIR) != 0;
    }
#ifdef WIN32
    return _mkdir(path.c_str()) == 0;
#else
    return mkdir(path.c_str(), 0700) == 0;
#endif
}

static bool PathExists(const std::string& path)
{
    struct stat st;
    return stat(path.c_str(), &st) == 0;
}

NoiseJob::NoiseJob(const std::string& dataDir)
    : mDataDir(dataDir)
{
}

void NoiseJob::Run(const QString& passphraseText)
{
    std::string passphrase = passphraseText.toStdString();
    auto finish = [&](bool ok, const QString& text) {
        std::fill(passphrase.begin(), passphrase.end(), '\0');
        passphrase.clear();
        Q_EMIT Finished(ok, text);
    };
    auto text = [](const std::string& s) { return QString::fromStdString(s); };
    const QString error = Tr("error: ");

    if (passphrase.size() < 8) {
        finish(false, error + Tr("passphrase must be at least 8 characters"));
        return;
    }

    const std::string dataDir = mDataDir;
    if (dataDir.empty()) {
        finish(false, error + Tr("cannot determine data directory"));
        return;
    }
    if (!EnsureDir(dataDir)) {
        finish(false, error + Tr("cannot create %1").arg(text(dataDir)));
        return;
    }
    const std::string walletDir = dataDir + "/wallet";
    if (!EnsureDir(walletDir)) {
        finish(false, error + Tr("cannot create %1").arg(text(walletDir)));
        return;
    }
    const std::string noisePath = walletDir + "/noise.dat";
    if (PathExists(noisePath)) {
        finish(false, error + Tr("a noise file already exists: %1\n"
                                 "The addresses of this wallet are bound to it. "
                                 "A new noise file belongs to a new wallet only.")
                                  .arg(text(noisePath)));
        return;
    }

    PhoneEntropy* phone = nullptr;
#ifdef MI_PHONE_ENTROPY
    phone = mPhone;
#endif

    MONEU::PhoneNoise phoneNoise;
    if (phone) {
        std::string why;
        if (!phoneNoise.Check(why)) {
            finish(false, Tr("makenoise: refusing to generate - %1")
                              .arg(TrMessage(text(why))));
            return;
        }
    } else {
        std::string why;
        if (!MONEU::NoiseGenerator::CheckTimingSources(why)) {
            finish(false, Tr("makenoise: refusing to generate - %1")
                              .arg(TrMessage(text(why))));
            return;
        }
    }

    MONEU::NoiseGenerator::ProgressFn progress =
        [this](size_t produced, size_t target) {
            Q_EMIT Progress(static_cast<qint64>(produced),
                            static_cast<qint64>(target));
        };

    std::vector<uint8_t> noise;
    if (phone) {
#ifdef MI_PHONE_ENTROPY
        std::string why;
        noise = MONEU::NoiseGenerator::Generate(
            NOISE_FILE_BYTES, 0, progress,
            [phone, &phoneNoise, &why](std::vector<uint8_t>& batch) {
                if (!phoneNoise.Harvest(batch, why)) return false;
                phone->AppendSensors(batch);
                return true;
            },
            true);
        if (noise.empty()) {
            finish(false, Tr("makenoise: stopped - %1").arg(TrMessage(text(why))));
            return;
        }
#endif
    } else {
        noise = MONEU::NoiseGenerator::Generate(NOISE_FILE_BYTES, 0, progress);
    }
    if (noise.size() != NOISE_FILE_BYTES) {
        std::fill(noise.begin(), noise.end(), 0);
        finish(false, error + Tr("noise generation produced wrong size"));
        return;
    }

    MONEU::bytes32 kps;
    if (!MONEU::NoiseTreeBuilder::ComputeRoot(
            noise.data(), noise.size(), NOISE_LEAF_COUNT, walletDir, kps)) {
        std::fill(noise.begin(), noise.end(), 0);
        finish(false, error + Tr("failed to compute KPS"));
        return;
    }

    if (PathExists(noisePath)) {
        std::fill(noise.begin(), noise.end(), 0);
        finish(false, error + Tr("a noise file was created meanwhile: %1\n"
                                 "It is kept. This run is discarded.")
                                  .arg(text(noisePath)));
        return;
    }

    const bool written =
        MONEU::NoiseStore::EncryptToFile(noise, passphrase, noisePath);
    std::fill(noise.begin(), noise.end(), 0);
    if (!written) {
        finish(false, error + Tr("failed to write noise file"));
        return;
    }

    const double mbps =
        MONEU::NoiseGenerator::LastBytesPerSecond() / (1024.0 * 1024.0);

    const QString nl = QStringLiteral("\n");
    const QString indent = QStringLiteral("  ");
    QString out = Tr("Done. Noise shield (OTP file) created.") + nl +
        indent + Tr("KPS (public key of noise): %1").arg(text(ToHex(kps))) + nl +
        indent + Tr("File: %1").arg(text(noisePath)) + nl +
        indent + Tr("Size: %1 MB  (%2 leaves)")
                     .arg(static_cast<qulonglong>(NOISE_FILE_BYTES / (1024 * 1024)))
                     .arg(static_cast<qulonglong>(NOISE_LEAF_COUNT)) + nl +
        indent + Tr("Rate: %1 MB/s").arg(mbps, 0, 'f', 2) + nl;
    if (phone)
        out += indent + Tr("Mixed with ALATYR-256 and SHA-512") + nl;
    out += nl + Tr("Wait 10 seconds before creating addresses for this wallet.") + nl +
           Tr("Copy the noise file to TWO separate drives - it is "
              "REQUIRED to sign transactions.") + nl +
           Tr("Lose it and you lose access to funds, even with your seed.");
    finish(true, out);
}

} // namespace mi
