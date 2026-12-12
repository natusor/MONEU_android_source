// Copyright (c) 2025-2026 natusor (MONEU)
// Distributed under the MIT software license

#ifndef MONEU_MI_MIUTIL_H
#define MONEU_MI_MIUTIL_H

#include <QColor>
#include <QFont>
#include <QString>

#include <cstddef>
#include <cstdint>
#include <string>

class QMutex;

namespace mi {

namespace color {
extern QColor Paper;
extern QColor PaperSpeck;
extern QColor Card;
extern QColor CardBand;
extern QColor Ink;
extern QColor InkSoft;
extern QColor Title;
extern QColor Unit;
extern QColor Green;
extern QColor GreenText;
extern QColor Gold;
extern QColor Yellow;
extern QColor Mint;
extern QColor Shadow;
extern QColor Dash;
extern QColor Red;
extern QColor Disabled;
extern QColor Edge;
extern QColor Drop;
extern QColor Track;
extern QColor OutText;
}

void UseDarkColors();
bool DarkColors();

// Size of the main window at full scale.
static const int MI_FULL_WIDTH = 1480;
static const int MI_FULL_HEIGHT = 820;

static const int MI_PHONE_WIDTH = 430;
static const int MI_PHONE_HEIGHT = 932;

// Room between a phone message and the frame of the app.
static const int MI_POPUP_SIDE = 16;

void SetUiScale(qreal scale);
qreal UiScale();
int Px(qreal size);

void SetPhoneLayout(bool on);
bool PhoneLayout();

// Keeps an Android screen from going dark while long work runs.
void KeepScreenOn(bool on);

QFont MonoFont(int pixelSize, bool bold = false, qreal letterSpacing = 0.0);
QFont DigitFont(int pixelSize, bool bold = false, qreal letterSpacing = 0.0);

QString FormatAmount(int64_t units);
QString FormatSignedAmount(int64_t units);
QString GroupDigits(int64_t value);
QString FormatHashRate(double hashesPerSecond);
QString ShortAddress(const QString& address);
// Long words such as an address or a file path get places to break a line.
QString Breakable(const QString& text);

int64_t CoinsToUnits(double coins);
int64_t EstimateFeeUnits(int inputs, int outputs, size_t messageBytes);
bool ParseAmountText(const std::string& text, int64_t& out, std::string& why);

std::string AddressFromHashHex(const std::string& hashHex);
bool HashHexFromAddress(const std::string& address, std::string& hashHexOut);

std::string NoiseFilePathText(const std::string& dataDir);
std::string WalletFilePathText(const std::string& dataDir);
bool FileExists(const std::string& path);

QMutex& MinerCallLock();

} // namespace mi

#endif // MONEU_MI_MIUTIL_H
