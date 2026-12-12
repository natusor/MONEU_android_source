// Copyright (c) 2025-2026 natusor (MONEU)
// Distributed under the MIT software license

#include "historyscanner.h"
#include "mainwindow.h"
#include "milang.h"
#include "miutil.h"
#include "rpcworker.h"
#include "widgets.h"

#include "node/data_dir.h"

#ifdef WIN32
#undef NOGDI
#include <winsock2.h>
#include <windows.h>
#endif

#include <QApplication>
#include <QDir>
#include <QIcon>
#include <QPalette>
#include <QScreen>
#include <QStandardPaths>
#include <QStringList>
#include <QStyle>

#include <string>
#include <vector>

static const char* MI_STYLE =
    "QDialog, QMessageBox { background: #FBFAF6; }"
    "QDialog QLabel, QMessageBox QLabel { color: #1C1C14; }"
    "QLineEdit { background: #FFFFFF; color: #1C1C14;"
    "  border: 2px solid #1C1C14; border-radius: 6px; padding: 5px 8px; }"
    "QPushButton { color: white; font-weight: bold;"
    "  background: qlineargradient(x1:0, y1:0, x2:0, y2:1,"
    "    stop:0 #46CCBA, stop:0.45 #14A392, stop:1 #0B766A);"
    "  border: 2px solid #9AA3A8; border-radius: 7px; padding: 6px 16px;"
    "  min-width: 70px; }"
    "QPushButton:disabled { color: #E4E6E8;"
    "  background: qlineargradient(x1:0, y1:0, x2:0, y2:1,"
    "    stop:0 #9CA3A9, stop:1 #656C72); border-color: #7D8388; }"
    "QPushButton:hover { background: qlineargradient(x1:0, y1:0, x2:0, y2:1,"
    "    stop:0 #58D8C7, stop:0.45 #1CB2A0, stop:1 #0F8577); }"
    "QPushButton:pressed { background: qlineargradient(x1:0, y1:0, x2:0, y2:1,"
    "    stop:0 #12907F, stop:1 #08665B); }"
    "QTableWidget { background: #FFFFFF; alternate-background-color: #F5F4EF;"
    "  color: #1C1C14; gridline-color: #D6D0C0; border: 2px solid #1C1C14;"
    "  selection-background-color: #CFE6D5; selection-color: #1C1C14; }"
    "QHeaderView::section { background: #E6E1D3; color: #1C1C14;"
    "  border: none; border-bottom: 2px solid #1C1C14; padding: 4px 6px; }"
    "QProgressBar { background: #E4E0D4; border: 2px solid #1C1C14;"
    "  border-radius: 7px; height: 14px; }"
    "QProgressBar::chunk { background: #1E7836; border-radius: 5px; }"
    "QCheckBox { color: #1C1C14; }"
    "QDialogButtonBox { dialogbuttonbox-buttons-have-icons: 0; }"
    "QToolTip { background: #FFFFFF; color: #1C1C14; border: 1px solid #1C1C14; }";

static const char* MI_STYLE_DARK =
    "QDialog, QMessageBox { background: #1F2131; }"
    "QDialog QLabel, QMessageBox QLabel { color: #F5F5F7; }"
    "QLineEdit { background: #2A2C40; color: #F5F5F7;"
    "  border: 2px solid #4A4D66; border-radius: 6px; padding: 5px 8px; }"
    "QLineEdit:focus { border-color: #C9A633; }"
    "QPushButton { color: white; font-weight: bold;"
    "  background: qlineargradient(x1:0, y1:0, x2:0, y2:1,"
    "    stop:0 #46CCBA, stop:0.45 #14A392, stop:1 #0B766A);"
    "  border: 2px solid #5C5F7A; border-radius: 7px; padding: 6px 16px;"
    "  min-width: 70px; }"
    "QPushButton:disabled { color: #C8C9D4;"
    "  background: qlineargradient(x1:0, y1:0, x2:0, y2:1,"
    "    stop:0 #6E7088, stop:1 #4A4D66); border-color: #5C5F7A; }"
    "QPushButton:pressed { background: qlineargradient(x1:0, y1:0, x2:0, y2:1,"
    "    stop:0 #12907F, stop:1 #08665B); }"
    "QTableWidget { background: #2A2C40; alternate-background-color: #26283A;"
    "  color: #F5F5F7; gridline-color: #3A3C52; border: 2px solid #4A4D66;"
    "  selection-background-color: #2E5A44; selection-color: #F5F5F7; }"
    "QHeaderView::section { background: #33354B; color: #F5F5F7;"
    "  border: none; border-bottom: 2px solid #4A4D66; padding: 4px 6px; }"
    "QProgressBar { background: #33354B; border: 2px solid #4A4D66;"
    "  border-radius: 7px; height: 14px; color: #F5F5F7; }"
    "QProgressBar::chunk { background: #3DDC6A; border-radius: 5px; }"
    "QCheckBox { color: #F5F5F7; }"
    "QDialogButtonBox { dialogbuttonbox-buttons-have-icons: 0; button-layout: 0; }"
    "QToolTip { background: #2A2C40; color: #F5F5F7; border: 1px solid #4A4D66; }";

static void UseDarkPalette(QApplication& app)
{
    QApplication::setStyle(QStringLiteral("Fusion"));
    QPalette pal;
    const QColor page(0x1F, 0x21, 0x31);
    const QColor field(0x2A, 0x2C, 0x40);
    const QColor text(0xF5, 0xF5, 0xF7);
    pal.setColor(QPalette::Window, page);
    pal.setColor(QPalette::WindowText, text);
    pal.setColor(QPalette::Base, field);
    pal.setColor(QPalette::AlternateBase, QColor(0x26, 0x28, 0x3A));
    pal.setColor(QPalette::Text, text);
    pal.setColor(QPalette::Button, QColor(0x33, 0x35, 0x4B));
    pal.setColor(QPalette::ButtonText, text);
    pal.setColor(QPalette::BrightText, Qt::white);
    pal.setColor(QPalette::Highlight, QColor(0x2E, 0x5A, 0x44));
    pal.setColor(QPalette::HighlightedText, text);
    pal.setColor(QPalette::ToolTipBase, field);
    pal.setColor(QPalette::ToolTipText, text);
    pal.setColor(QPalette::Link, QColor(0xE8, 0xA3, 0x3D));
#if QT_VERSION >= QT_VERSION_CHECK(5, 12, 0)
    pal.setColor(QPalette::PlaceholderText, QColor(0x8D, 0x8F, 0xA3));
#endif
    pal.setColor(QPalette::Disabled, QPalette::WindowText, QColor(0x6E, 0x70, 0x88));
    pal.setColor(QPalette::Disabled, QPalette::Text, QColor(0x6E, 0x70, 0x88));
    pal.setColor(QPalette::Disabled, QPalette::ButtonText, QColor(0x6E, 0x70, 0x88));
    app.setPalette(pal);
}

int main(int argc, char* argv[])
{
#ifdef WIN32
    WSADATA wsa;
    WSAStartup(MAKEWORD(2, 2), &wsa);
#endif
#if QT_VERSION < QT_VERSION_CHECK(6, 0, 0)
    QCoreApplication::setAttribute(Qt::AA_EnableHighDpiScaling);
    QCoreApplication::setAttribute(Qt::AA_UseHighDpiPixmaps);
#endif
#if QT_VERSION >= QT_VERSION_CHECK(5, 14, 0)
    // Windows at 125 or 150 percent keeps that exact factor. Rounded to a whole
    // number it made the window larger than the screen.
    QGuiApplication::setHighDpiScaleFactorRoundingPolicy(
        Qt::HighDpiScaleFactorRoundingPolicy::PassThrough);
#endif

    QApplication app(argc, argv);
    mi::InstallLanguage(app);

    bool phone = false;
#ifdef Q_OS_ANDROID
    phone = true;
#endif
    if (qEnvironmentVariableIsSet("MI_PHONE_LAYOUT"))
        phone = qEnvironmentVariableIntValue("MI_PHONE_LAYOUT") != 0;
    mi::SetPhoneLayout(phone);

    if (QScreen* screen = QGuiApplication::primaryScreen()) {
        const QRect avail = screen->availableGeometry();
        if (phone)
            mi::SetUiScale(static_cast<qreal>(qMin(avail.width(), mi::MI_PHONE_WIDTH)) /
                           mi::MI_PHONE_WIDTH);
        else
            mi::SetUiScale(qMin(avail.width() * 0.94 / mi::MI_FULL_WIDTH,
                                avail.height() * 0.90 / mi::MI_FULL_HEIGHT));
    }
    if (phone) app.installEventFilter(new mi::PhoneDialogFit(&app));
    QApplication::setOrganizationName(QStringLiteral("MONEU"));
    QApplication::setApplicationName(QStringLiteral("MI"));
    QApplication::setApplicationVersion(QStringLiteral(MI_VERSION));
    QApplication::setWindowIcon(QIcon(QStringLiteral(":/mi/moneu_64.png")));
    QApplication::setQuitOnLastWindowClosed(false);
    app.setFont(mi::MonoFont(13, true));
    if (phone) {
        mi::UseDarkColors();
        UseDarkPalette(app);
        app.setStyleSheet(QString::fromLatin1(MI_STYLE_DARK));
    } else {
        app.setStyleSheet(QString::fromLatin1(MI_STYLE));
    }

    mi::RegisterMetaTypes();
    qRegisterMetaType<mi::TxRecord>("mi::TxRecord");
    qRegisterMetaType<QVector<mi::TxRecord> >("QVector<mi::TxRecord>");

    std::vector<std::string> nodeArgs;
    std::string dataDirArg;
    const QStringList args = QApplication::arguments();
    for (int i = 1; i < args.size(); ++i) {
        const std::string a = args[i].toStdString();
        if (a == "-daemon" || a == "--daemon" || a == "-help" || a == "--help" ||
            a == "-h" || a == "-version" || a == "--version" || a == "-v")
            continue;
        if (a.compare(0, 9, "-datadir=") == 0) dataDirArg = a.substr(9);
        nodeArgs.push_back(a);
    }

#ifdef Q_OS_ANDROID
    if (dataDirArg.empty()) {
        const QString appDir =
            QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
        QDir().mkpath(appDir);
        dataDirArg = (appDir + QStringLiteral("/.moneu")).toStdString();
        nodeArgs.push_back("-datadir=" + dataDirArg);
    }
#endif

    std::string dataDir;
    if (!dataDirArg.empty()) {
        dataDir = dataDirArg;
    } else {
        MONEU::node::DataDir defaults;
        dataDir = defaults.GetDataDir().string();
    }

    int code = 0;
    {
        mi::MainWindow window(nodeArgs, dataDir);
        if (phone) {
            if (QScreen* screen = QGuiApplication::primaryScreen()) {
                const QRect avail = screen->availableGeometry();
#ifdef Q_OS_ANDROID
                window.setGeometry(avail);
#else
                const QSize size(qMin(avail.width(), mi::MI_PHONE_WIDTH),
                                 qMin(avail.height(), mi::MI_PHONE_HEIGHT));
                window.setGeometry(QStyle::alignedRect(Qt::LeftToRight, Qt::AlignCenter,
                                                       size, avail));
#endif
            }
#ifdef Q_OS_ANDROID
            window.showMaximized();
#else
            window.show();
#endif
        } else {
            window.show();
        }
        window.Start();
        code = app.exec();
    }

#ifdef WIN32
    WSACleanup();
#endif
    return code;
}
