// Copyright (c) 2025-2026 natusor (MONEU)
// Distributed under the MIT software license

#include "milang.h"

#include <QCoreApplication>
#include <QHash>
#include <QRegularExpression>
#include <QStringList>
#include <QTranslator>
#include <QVector>

namespace mi {

namespace {

enum Lang { LANG_EN, LANG_PT, LANG_RU };

struct Message {
    QRegularExpression english;
    QString text;
};

Lang gLang = LANG_EN;
QHash<QString, QString> gText;
QVector<Message> gMessages;

// Every translation lives in the table, so no compiled .qm files are needed.
// Qt's own button texts such as "OK" and "Cancel" come through here as well.
class TableTranslator : public QTranslator {
public:
    explicit TableTranslator(QObject* parent) : QTranslator(parent) {}

    QString translate(const char*, const char* source, const char* = nullptr,
                      int = -1) const override
    {
        if (!source) return QString();
        const auto it = gText.constFind(QString::fromUtf8(source));
        return it == gText.constEnd() ? QString() : it.value();
    }

    bool isEmpty() const override { return gText.isEmpty(); }
};

Lang PickLang()
{
    QString name = qEnvironmentVariable("MI_LANG");
    if (name.isEmpty()) {
        const QStringList ui = QLocale::system().uiLanguages();
        name = ui.isEmpty() ? QLocale::system().name() : ui.first();
    }
    const QLocale::Language language = QLocale(name).language();
    if (language == QLocale::Russian) return LANG_RU;
    if (language == QLocale::Portuguese) return LANG_PT;
    return LANG_EN;
}

// "Fee %1 is below %2" becomes ^Fee (.*?) is below (.*?)$
QRegularExpression MessagePattern(const QString& english)
{
    static const QRegularExpression slot(QStringLiteral("%[1-9]"));
    QString pattern = QStringLiteral("^");
    int from = 0;
    QRegularExpressionMatchIterator it = slot.globalMatch(english);
    while (it.hasNext()) {
        const QRegularExpressionMatch m = it.next();
        pattern += QRegularExpression::escape(english.mid(from, m.capturedStart() - from));
        pattern += QStringLiteral("(.*?)");
        from = m.capturedEnd();
    }
    pattern += QRegularExpression::escape(english.mid(from)) + QStringLiteral("$");
    return QRegularExpression(pattern, QRegularExpression::DotMatchesEverythingOption);
}

int PluralForm(qint64 n)
{
    const qint64 a = n < 0 ? -n : n;
    if (gLang == LANG_RU) {
        if (a % 10 == 1 && a % 100 != 11) return 0;
        if (a % 10 >= 2 && a % 10 <= 4 && (a % 100 < 12 || a % 100 > 14)) return 1;
        return 2;
    }
    return a <= 1 ? 0 : 1;
}

} // namespace

void InstallLanguage(QCoreApplication& app)
{
    gLang = PickLang();
    gText.clear();
    gMessages.clear();
    if (gLang == LANG_EN) return;
    for (size_t i = 0; i < LANG_TEXT_COUNT; ++i) {
        const char* text = gLang == LANG_RU ? LANG_TEXT[i].ru : LANG_TEXT[i].pt;
        if (text && *text)
            gText.insert(QString::fromUtf8(LANG_TEXT[i].en), QString::fromUtf8(text));
    }
    for (size_t i = 0; i < LANG_MESSAGES_COUNT; ++i) {
        const char* text = gLang == LANG_RU ? LANG_MESSAGES[i].ru : LANG_MESSAGES[i].pt;
        if (!text || !*text) continue;
        const QString english = QString::fromUtf8(LANG_MESSAGES[i].en);
        gText.insert(english, QString::fromUtf8(text));
        gMessages.append(Message{MessagePattern(english), QString::fromUtf8(text)});
    }
    app.installTranslator(new TableTranslator(&app));
}

QString Tr(const char* english)
{
    return QCoreApplication::translate("MI", english);
}

QString TrCount(qint64 n, const char* one, const char* many)
{
    if (gLang == LANG_EN) return QString::fromUtf8(n == 1 ? one : many);
    const QString forms = Tr(many);
    const QStringList parts = forms.split(QLatin1Char('|'));
    const int form = qMin(PluralForm(n), parts.size() - 1);
    return parts.value(form);
}

QString TrMessage(const QString& english)
{
    if (gLang == LANG_EN || english.isEmpty()) return english;

    QString body = english;
    QString lead;
    const QString error = QStringLiteral("error: ");
    if (body.startsWith(error)) {
        lead = Tr("error: ");
        body = body.mid(error.size());
    }
    const auto whole = gText.constFind(body);
    if (whole != gText.constEnd()) return lead + whole.value();

    for (const Message& message : gMessages) {
        const QRegularExpressionMatch m = message.english.match(body);
        if (!m.hasMatch()) continue;
        QStringList values;
        for (int i = 1; i <= m.lastCapturedIndex(); ++i)
            values << TrMessage(m.captured(i));
        // All values go in at once, so a % inside a value is left alone.
        QString out = message.text;
        if (values.size() == 1) out = out.arg(values[0]);
        else if (values.size() == 2) out = out.arg(values[0], values[1]);
        else if (values.size() >= 3) out = out.arg(values[0], values[1], values[2]);
        return lead + out;
    }
    return english;
}

QString PhoneMessage(const QString& english)
{
    QString shown = TrMessage(english);
    for (const QString& prefix : {Tr("error: "), QStringLiteral("error: ")}) {
        if (shown.startsWith(prefix, Qt::CaseInsensitive)) {
            shown = shown.mid(prefix.size());
            break;
        }
    }
    // The node names the step that went wrong, which means nothing to a
    // person. A translation already says it in plain words.
    for (const QString& step : {QStringLiteral("CreateTransaction failed: "),
                                QStringLiteral("Unlock failed: "),
                                QStringLiteral("Wallet create failed: ")}) {
        if (shown.startsWith(step)) {
            shown = shown.mid(step.size());
            break;
        }
    }
    if (!shown.isEmpty()) shown[0] = shown[0].toUpper();
    return shown;
}

QLocale DateLocale()
{
    if (gLang == LANG_RU) return QLocale(QLocale::Russian, QLocale::Russia);
    if (gLang == LANG_PT) return QLocale(QLocale::Portuguese, QLocale::Brazil);
    return QLocale(QLocale::English);
}

QString DateFormat()
{
    return gLang == LANG_EN ? QStringLiteral("MMM d HH:mm") : QStringLiteral("d MMM HH:mm");
}

} // namespace mi
