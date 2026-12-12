// Copyright (c) 2025-2026 natusor (MONEU)
// Distributed under the MIT software license

#include "miutil.h"

#include "chainparams.h"
#include "primitives/keys.h"
#include "primitives/script.h"
#include "primitives/transaction.h"

extern "C" {
#include "crypto/base58.h"
}

#include <QFileInfo>
#include <QMutex>

#ifdef Q_OS_ANDROID
#include <QCoreApplication>
#include <QJniObject>
#include <QVariant>
#endif

#include <cmath>
#include <cstring>
#include <vector>

namespace mi {

// Every text in MI goes through here, so this one factor sets how large
// the whole interface reads.
static const qreal TEXT_SCALE = 1.25;

// Set once at start from the size of the screen, so the whole window fits
// on a small laptop screen the same way it fits on a large one.
static qreal g_uiScale = 1.0;

void SetUiScale(qreal scale)
{
    g_uiScale = qBound<qreal>(0.6, scale, 1.0);
}

qreal UiScale()
{
    return g_uiScale;
}

int Px(qreal size)
{
    return qRound(size * g_uiScale);
}

namespace color {
QColor Paper(0xFB, 0xFA, 0xF6);
QColor PaperSpeck(0xB8, 0xB0, 0x9C);
QColor Card(0xFF, 0xFF, 0xFF);
QColor CardBand(0xEC, 0xEF, 0xEB);
QColor Ink(0x1C, 0x1C, 0x14);
QColor InkSoft(0x2A, 0x27, 0x20);
QColor Title(0xB4, 0x5A, 0x14);
QColor Unit(0xB0, 0x5E, 0x22);
QColor Green(0x1E, 0x78, 0x36);
QColor GreenText(0x2F, 0x6A, 0x3A);
QColor Gold(0xC9, 0xA6, 0x33);
QColor Yellow(0xE6, 0xC6, 0x45);
QColor Mint(0xCF, 0xE6, 0xD5);
QColor Shadow(0x1F, 0x1A, 0x0C);
QColor Dash(0xD6, 0xD0, 0xC0);
QColor Red(0xB3, 0x26, 0x1E);
QColor Disabled(0x9A, 0x95, 0x8A);
QColor Edge(0x1C, 0x1C, 0x14);
QColor Drop(0x1C, 0x1C, 0x14);
QColor Track(0xE4, 0xE0, 0xD4);
QColor OutText(0x1C, 0x1C, 0x14);
}

static bool g_darkColors = false;

void UseDarkColors()
{
    g_darkColors = true;
    color::Paper = QColor(0x1F, 0x21, 0x31);
    color::PaperSpeck = QColor(0x9A, 0x9C, 0xB4);
    color::Card = QColor(0x2A, 0x2C, 0x40);
    color::CardBand = QColor(0x30, 0x32, 0x48);
    color::Ink = QColor(0xF5, 0xF5, 0xF7);
    color::InkSoft = QColor(0xD9, 0xC0, 0x8A);
    color::Title = QColor(0xE8, 0xA3, 0x3D);
    color::Unit = QColor(0xE0, 0xA0, 0x50);
    color::Green = QColor(0x3D, 0xDC, 0x6A);
    color::GreenText = QColor(0x3D, 0xDC, 0x6A);
    color::Mint = QColor(0x2E, 0x5A, 0x44);
    color::Shadow = QColor(0x00, 0x00, 0x00);
    color::Dash = QColor(0x3A, 0x3C, 0x52);
    color::Red = QColor(0xF2, 0x85, 0x86);
    color::Disabled = QColor(0x9A, 0x82, 0x55);
    color::Edge = QColor(0x4A, 0x4D, 0x66);
    color::Drop = QColor(0x12, 0x13, 0x1D);
    color::Track = QColor(0x33, 0x35, 0x4B);
    color::OutText = QColor(0xF2, 0x85, 0x86);
}

bool DarkColors()
{
    return g_darkColors;
}

static bool g_phoneLayout = false;

void SetPhoneLayout(bool on)
{
    g_phoneLayout = on;
}

bool PhoneLayout()
{
    return g_phoneLayout;
}

void KeepScreenOn(bool on)
{
#ifdef Q_OS_ANDROID
    // WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON
    const jint keepScreenOn = 128;
    QNativeInterface::QAndroidApplication::runOnAndroidMainThread(
        [on, keepScreenOn]() -> QVariant {
            if (!QNativeInterface::QAndroidApplication::isActivityContext())
                return QVariant();
            const QJniObject activity = QNativeInterface::QAndroidApplication::context();
            if (!activity.isValid()) return QVariant();
            QJniObject window = activity.callObjectMethod("getWindow",
                                                          "()Landroid/view/Window;");
            if (!window.isValid()) return QVariant();
            window.callMethod<void>(on ? "addFlags" : "clearFlags", "(I)V", keepScreenOn);
            return QVariant();
        });
#else
    (void)on;
#endif
}

QFont MonoFont(int pixelSize, bool bold, qreal letterSpacing)
{
    if (!g_phoneLayout) return DigitFont(pixelSize, bold, letterSpacing);
    QFont f(QStringLiteral("Roboto"));
    f.setStyleHint(QFont::SansSerif);
    f.setPixelSize(qMax(12, qRound(pixelSize * TEXT_SCALE * g_uiScale)));
    f.setWeight(bold ? QFont::Medium : QFont::Normal);
    if (letterSpacing != 0.0) {
        f.setLetterSpacing(QFont::AbsoluteSpacing,
                           qMax<qreal>(1.0, qRound(letterSpacing * TEXT_SCALE * g_uiScale)));
    }
    return f;
}

QFont DigitFont(int pixelSize, bool bold, qreal letterSpacing)
{
    QFont f(QStringLiteral("DejaVu Sans Mono"));
    f.setStyleHint(QFont::TypeWriter);
#if defined(WIN32)
    f.setFamily(QStringLiteral("Consolas"));
#endif
    // Never below 12 pixels, so no text in MI gets too small to read.
    f.setPixelSize(qMax(12, qRound(pixelSize * TEXT_SCALE * g_uiScale)));
    f.setBold(bold);
    f.setHintingPreference(QFont::PreferFullHinting);
    if (letterSpacing != 0.0) {
        // Whole pixels only. A fraction of a pixel between letters blurs them.
        f.setLetterSpacing(QFont::AbsoluteSpacing,
                           qMax<qreal>(1.0, qRound(letterSpacing * TEXT_SCALE * g_uiScale)));
    }
    return f;
}

QString FormatAmount(int64_t units)
{
    const bool negative = units < 0;
    const uint64_t magnitude = negative
        ? (~static_cast<uint64_t>(units) + 1ull)
        : static_cast<uint64_t>(units);
    const uint64_t coin = static_cast<uint64_t>(::NetParams::COIN);
    const uint64_t whole = magnitude / coin;
    const uint64_t frac = magnitude % coin;
    QString out = QString::number(whole) + QLatin1Char('.') +
                  QString::number(frac).rightJustified(8, QLatin1Char('0'));
    if (negative) out.prepend(QLatin1Char('-'));
    return out;
}

QString FormatSignedAmount(int64_t units)
{
    if (units > 0) return QLatin1Char('+') + FormatAmount(units);
    return FormatAmount(units);
}

QString GroupDigits(int64_t value)
{
    const bool negative = value < 0;
    QString digits = QString::number(negative ? -value : value);
    QString out;
    int count = 0;
    for (int i = digits.size() - 1; i >= 0; --i) {
        out.prepend(digits[i]);
        if (++count % 3 == 0 && i > 0) out.prepend(QLatin1Char(' '));
    }
    if (negative) out.prepend(QLatin1Char('-'));
    return out;
}

QString FormatHashRate(double h)
{
    static const char* units[] = {"H/s", "kH/s", "MH/s", "GH/s", "TH/s",
                                  "PH/s", "EH/s"};
    if (!(h > 0.0)) return QStringLiteral("0 H/s");
    int u = 0;
    while (h >= 1000.0 && u < 6) {
        h /= 1000.0;
        ++u;
    }
    return QString::number(h, 'f', 2) + QLatin1Char(' ') +
           QLatin1String(units[u]);
}

QString ShortAddress(const QString& address)
{
    if (address.size() <= 10) return address;
    return address.left(5) + QChar(0x2026) + address.right(3);
}

int64_t CoinsToUnits(double coins)
{
    return static_cast<int64_t>(
        std::llround(coins * static_cast<double>(::NetParams::COIN)));
}

bool ParseAmountText(const std::string& text, int64_t& out, std::string& why)
{
    if (text.empty()) { why = "amount is empty"; return false; }

    const int64_t coin = ::NetParams::COIN;
    const int64_t maxMoney = static_cast<int64_t>(::NetParams::MAX_MONEY);

    size_t i = 0;
    int64_t whole = 0;
    size_t wholeDigits = 0;
    while (i < text.size() && text[i] >= '0' && text[i] <= '9') {
        if (whole > maxMoney / coin) {
            why = "amount out of range";
            return false;
        }
        whole = whole * 10 + (text[i] - '0');
        ++i;
        ++wholeDigits;
    }

    int64_t frac = 0;
    size_t fracDigits = 0;
    if (i < text.size() && text[i] == '.') {
        ++i;
        while (i < text.size() && text[i] >= '0' && text[i] <= '9') {
            if (fracDigits >= 8) {
                why = "amount has more than eight decimal places";
                return false;
            }
            frac = frac * 10 + (text[i] - '0');
            ++i;
            ++fracDigits;
        }
    }

    if (i != text.size()) { why = "amount is not a number"; return false; }
    if (wholeDigits == 0 && fracDigits == 0) {
        why = "amount has no digits";
        return false;
    }

    for (size_t k = fracDigits; k < 8; ++k) frac *= 10;

    if (whole > (maxMoney - frac) / coin) {
        why = "amount out of range";
        return false;
    }
    out = whole * coin + frac;
    return true;
}

static int HexValue(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

std::string AddressFromHashHex(const std::string& hashHex)
{
    if (hashHex.size() != 64) return std::string();
    uint8_t payload[33];
    payload[0] = ::NetParams::PUBKEY_ADDRESS_PREFIX;
    for (size_t i = 0; i < 32; ++i) {
        const int hi = HexValue(hashHex[2 * i]);
        const int lo = HexValue(hashHex[2 * i + 1]);
        if (hi < 0 || lo < 0) return std::string();
        payload[1 + i] = static_cast<uint8_t>((hi << 4) | lo);
    }
    char out[128];
    const int n = base58_encode_check(payload, 33, out, sizeof(out));
    if (n <= 0) return std::string();
    return std::string(out);
}

bool HashHexFromAddress(const std::string& address, std::string& hashHexOut)
{
    uint8_t prefix = 0;
    MONEU::bytes32 hash;
    if (!MONEU::DecodeNoiseAddress(address, prefix, hash)) return false;
    if (prefix != ::NetParams::PUBKEY_ADDRESS_PREFIX) return false;
    static const char* digits = "0123456789abcdef";
    hashHexOut.clear();
    hashHexOut.reserve(64);
    for (size_t i = 0; i < hash.size(); ++i) {
        hashHexOut.push_back(digits[(hash[i] >> 4) & 0xF]);
        hashHexOut.push_back(digits[hash[i] & 0xF]);
    }
    return true;
}

std::string NoiseFilePathText(const std::string& dataDir)
{
    return dataDir + "/wallet" + "/noise.dat";
}

std::string WalletFilePathText(const std::string& dataDir)
{
    return dataDir + "/wallet" + "/wallet.dat";
}

bool FileExists(const std::string& path)
{
    return QFileInfo::exists(QString::fromStdString(path));
}

// Same size rule the node applies in sendtoaddress: the serialized
// transaction plus the noise proofs each input will carry.
int64_t EstimateFeeUnits(int inputs, int outputs, size_t messageBytes)
{
    MONEU::Transaction tx;
    for (int i = 0; i < inputs; ++i) tx.AddInput(MONEU::TxInput());
    for (int o = 0; o < outputs; ++o)
        tx.AddOutput(MONEU::TxOutput(1, MONEU::bytes32()));
    if (messageBytes > 0)
        tx.AddOutput(MONEU::TxOutput(
            0, MONEU::CreateNullData(std::vector<uint8_t>(messageBytes, 0))));

    size_t depth = 0;
    uint32_t leaves = ::NetParams::NOISE_LEAF_COUNT_VALUE;
    while (leaves > 1) {
        leaves >>= 1;
        ++depth;
    }
    const size_t proof = 4 + 32 + 32 + 4 + depth * 32 + depth;
    const size_t perInput = 4 + proof * ::NetParams::NOISE_PROOFS_PER_INPUT;
    const int64_t size = static_cast<int64_t>(
        tx.GetSerializedSize(true) + static_cast<size_t>(inputs) * perInput);
    const int64_t perByte = size * ::NetParams::MIN_FEE_PER_BYTE;
    return perByte > ::NetParams::MIN_TX_FEE ? perByte : ::NetParams::MIN_TX_FEE;
}

QMutex& MinerCallLock()
{
    static QMutex lock;
    return lock;
}

QString Breakable(const QString& text)
{
    QString out;
    int run = 0;
    for (const QChar c : text) {
        out += c;
        if (c.isSpace()) {
            run = 0;
            continue;
        }
        ++run;
        if (c == QLatin1Char('/') || run % 16 == 0) out += QChar(0x200B);
    }
    return out;
}

} // namespace mi
