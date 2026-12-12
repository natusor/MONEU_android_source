// Copyright (c) 2025-2026 natusor (MONEU)
// Distributed under the MIT software license

#ifndef MONEU_MI_MILANG_H
#define MONEU_MI_MILANG_H

#include <QLocale>
#include <QString>

#include <cstddef>

class QCoreApplication;

namespace mi {

// One line of the translation table. The English text is the key.
struct LangText {
    const char* en;
    const char* pt;
    const char* ru;
};

extern const LangText LANG_TEXT[];
extern const size_t LANG_TEXT_COUNT;

// Messages from the node or the wallet code that carry a value. %1, %2 and
// %3 stand for the values, which are translated too when they are known.
extern const LangText LANG_MESSAGES[];
extern const size_t LANG_MESSAGES_COUNT;

// Russian or Portuguese when the system uses it, English otherwise.
// MI_LANG=en, pt or ru overrides the system language.
void InstallLanguage(QCoreApplication& app);

// Text shown to the user, in the chosen language.
QString Tr(const char* english);

// Text with a count in it. The translation keeps every plural form,
// separated by '|'. The result still holds %1 for the number.
QString TrCount(qint64 n, const char* one, const char* many);

// Messages from the node or the wallet code, translated when they are known.
QString TrMessage(const QString& english);

// The same, without the word "error:" in front, as the phone shows it.
QString PhoneMessage(const QString& english);

// Locale for dates in the chosen language.
QLocale DateLocale();
QString DateFormat();

} // namespace mi

#endif // MONEU_MI_MILANG_H
