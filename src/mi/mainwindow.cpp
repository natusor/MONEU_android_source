// Copyright (c) 2025-2026 natusor (MONEU)
// Distributed under the MIT software license

#include "mainwindow.h"

#include "backupjob.h"
#include "dialogs.h"
#include "milang.h"
#include "miningservice.h"
#include "miutil.h"
#include "nodehost.h"
#include "noisejob.h"
#include "widgets.h"

#ifdef MI_PHONE_ENTROPY
#include "phoneentropy.h"
#endif

#include <QApplication>
#include <QCloseEvent>
#include <QDateTime>
#include <QDir>
#include <QElapsedTimer>
#include <QFileDialog>
#include <QFileInfo>
#include <QFrame>
#include <QGridLayout>
#include <QKeyEvent>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QInputMethod>
#include <QLabel>
#include <QMouseEvent>
#include <QScreen>
#include <QScrollArea>
#include <QSettings>
#include <QStackedWidget>
#include <QStandardPaths>
#include <QStyle>
#include <QTimer>
#include <QVBoxLayout>

#ifdef Q_OS_ANDROID
#include <QOperatingSystemVersion>
#endif

namespace mi {

static const int CHAIN_POLL_MS = 1000;
static const int WALLET_POLL_MS = 60000;
static const int HISTORY_POLL_MS = 10000;
static const int HISTORY_ROWS = 5;
// The hash rate moves every second and the mining notification is not worth
// rewriting that often.
static const qint64 MINING_NOTE_MS = 30000;

// Opening a window on Android takes the same lock inside Qt that the
// on-screen keyboard takes on its way out:
//
//   Failed to acquire deadlock protector for 'QAndroidInputContext::
//   runOnQtThread()' while already locked by 'QAndroidPlatformOpenGLWindow::
//   eglSurface()'.
//
// The new window holds the lock and waits for its drawing surface, the
// keyboard needs the same lock to finish leaving, and the surface cannot
// arrive until it does. Neither moves, and ten seconds later Qt ends the
// whole process. So the keyboard is sent down first and the window waits
// until it is really gone, with the events of the window that is leaving let
// through meanwhile. Taps are held back, so nothing is pressed twice.
static const int WINDOW_SETTLE_GRACE_MS = 250;
static const int WINDOW_SETTLE_MAX_MS   = 1500;

static void SettleWindows()
{
#ifdef Q_OS_ANDROID
    QInputMethod* method = QGuiApplication::inputMethod();
    if (method) method->hide();

    QElapsedTimer waited;
    waited.start();
    qint64 downSince = -1;
    while (waited.elapsed() < WINDOW_SETTLE_MAX_MS) {
        QCoreApplication::processEvents(QEventLoop::ExcludeUserInputEvents, 20);
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        if (method && method->isVisible()) {
            downSince = -1;
            continue;
        }
        if (downSince < 0) downSince = waited.elapsed();
        if (waited.elapsed() - downSince >= WINDOW_SETTLE_GRACE_MS) break;
    }
#endif
}

static QLabel* MakeLabel(const QString& text, const QFont& font,
                         const QColor& ink, QWidget* parent)
{
    QLabel* l = new QLabel(text, parent);
    l->setFont(font);
    l->setTextFormat(Qt::PlainText);
    QPalette pal = l->palette();
    pal.setColor(QPalette::WindowText, ink);
    l->setPalette(pal);
    return l;
}

static void SetInk(QLabel* l, const QColor& ink)
{
    QPalette pal = l->palette();
    pal.setColor(QPalette::WindowText, ink);
    l->setPalette(pal);
}

static QString PhoneBalanceText(int64_t units)
{
    const QString text = FormatAmount(units);
    const int dot = text.indexOf(QLatin1Char('.'));
    if (dot < 0) return text.toHtmlEscaped();
    return text.left(dot).toHtmlEscaped() +
           QStringLiteral("<span style='font-size:%1px; color:%2'>%3</span>")
               .arg(DigitFont(22, true).pixelSize())
               .arg(color::InkSoft.name())
               .arg(text.mid(dot).toHtmlEscaped());
}

MainWindow::MainWindow(const std::vector<std::string>& nodeArgs,
                       const std::string& dataDir)
    : mDataDir(dataDir)
    , mNode(new NodeHost(nodeArgs, dataDir, this))
    , mPoller(new Poller(dataDir))
    , mActions(new Actions(dataDir))
    , mHistory(nullptr)
    , mNoise(new NoiseJob(dataDir))
    , mBackup(new BackupJob(dataDir))
    , mPhoneEntropy(nullptr)
    , mChainTimer(new QTimer(this))
    , mWalletTimer(new QTimer(this))
    , mHistoryTimer(new QTimer(this))
    , mShutdownTimer(new QTimer(this))
    , mChainPollBusy(false)
    , mWalletPollBusy(false)
    , mHistoryBusy(false)
    , mNodeReady(false)
    , mAskedUnlock(false)
    , mBusy(false)
    , mShuttingDown(false)
    , mStopRequested(false)
    , mNodeGone(false)
    , mNoiseRunning(false)
    , mNodeExitCode(0)
    , mLastTotal(-1)
    , mHistoryScanned(0)
    , mHistoryTip(0)
    , mShutdownWindow(nullptr)
    , mPendingRow(nullptr)
    , mPending(nullptr)
{
    const QString cacheDir =
        QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    mHistory = new HistoryScanner(dataDir, cacheDir);
    mRestoreWait = QSettings().value(QStringLiteral("wallet/restoreWait"), false).toBool();

    setWindowTitle(QStringLiteral("MONEU Interface (MI) " MI_VERSION));
    BuildUi();

    mPollThread.setObjectName(QStringLiteral("mi-poll"));
    mActionThread.setObjectName(QStringLiteral("mi-action"));
    mHistoryThread.setObjectName(QStringLiteral("mi-history"));
    mNoiseThread.setObjectName(QStringLiteral("mi-noise"));
    mBackupThread.setObjectName(QStringLiteral("mi-backup"));

    mPoller->moveToThread(&mPollThread);
    mActions->moveToThread(&mActionThread);
    mHistory->moveToThread(&mHistoryThread);
    mNoise->moveToThread(&mNoiseThread);
    mBackup->moveToThread(&mBackupThread);
    connect(&mPollThread, &QThread::finished, mPoller, &QObject::deleteLater);
    connect(&mActionThread, &QThread::finished, mActions, &QObject::deleteLater);
    connect(&mHistoryThread, &QThread::finished, mHistory, &QObject::deleteLater);
    connect(&mNoiseThread, &QThread::finished, mNoise, &QObject::deleteLater);
    connect(&mBackupThread, &QThread::finished, mBackup, &QObject::deleteLater);

    connect(mPoller, &Poller::ChainUpdated, this, &MainWindow::OnChainUpdated);
    connect(mPoller, &Poller::WalletUpdated, this, &MainWindow::OnWalletUpdated);
    connect(mActions, &Actions::Finished, this, &MainWindow::OnActionFinished);
    connect(mHistory, &HistoryScanner::Updated, this, &MainWindow::OnHistoryUpdated);
    connect(mHistory, &HistoryScanner::Progress, this, &MainWindow::OnHistoryProgress);
    connect(mNoise, &NoiseJob::Progress, this, &MainWindow::OnNoiseProgress);
    connect(mNoise, &NoiseJob::Finished, this, &MainWindow::OnNoiseFinished);
    connect(mBackup, &BackupJob::Step, this, [this](const QString& text) {
        if (mBusyDialog) mBusyDialog->SetText(text);
    });
    connect(mBackup, &BackupJob::Progress, this, [this](qint64 done, qint64 total) {
        if (mBusyDialog) mBusyDialog->SetProgress(done, total);
    });
    connect(mBackup, &BackupJob::Finished, this, &MainWindow::OnBackupFinished);
    connect(mNode, &NodeHost::NodeExited, this, &MainWindow::OnNodeExited);

    connect(mChainTimer, &QTimer::timeout, this, &MainWindow::PollChain);
    connect(mWalletTimer, &QTimer::timeout, this, &MainWindow::PollWallet);
    connect(mHistoryTimer, &QTimer::timeout, this, &MainWindow::CycleHistory);
    connect(mShutdownTimer, &QTimer::timeout, this, &MainWindow::CheckShutdown);
}

MainWindow::~MainWindow()
{
    // After a normal close the history thread has finished and already
    // deleted the scanner, so it is told to stop only while that thread runs.
    if (mHistory && !mHistoryThread.isFinished()) mHistory->RequestStop();
    mining_service::Stop();
#ifdef MI_PHONE_ENTROPY
    if (mPhoneEntropy) mPhoneEntropy->Stop();
#endif
    mPollThread.quit();
    mActionThread.quit();
    mHistoryThread.quit();
    mNoiseThread.quit();
    mBackupThread.quit();
    mPollThread.wait();
    mActionThread.wait();
    mHistoryThread.wait();
    mNoiseThread.wait();
    mBackupThread.wait();
    if (mNode->Embedded()) {
        mNode->RequestStop();
        mNode->Join();
    }
    delete mShutdownWindow;
}

void MainWindow::Start()
{
    // Swiping the application out of the recent list is a quit. The node is
    // closed the ordinary way so the chain database is written out, and
    // nothing is left mining behind the user's back. While the noise file is
    // being made nothing is closed, because that file must not be cut in half.
    mining_service::SetTaskRemovedHandler([this]() {
        if (mShuttingDown || mNoiseRunning) return;
        BeginShutdown();
    });

    mPollThread.start();
    mActionThread.start();
    mHistoryThread.start();
    mNoiseThread.start();
    mBackupThread.start();

    mNode->Start();
    UpdateStatus();
    UpdateButtons();

    mChainTimer->start(CHAIN_POLL_MS);
    mWalletTimer->start(WALLET_POLL_MS);
    mHistoryTimer->start(HISTORY_POLL_MS);
    PollChain();
}

void MainWindow::BuildUi()
{
    if (PhoneLayout()) {
        BuildPhoneUi();
        return;
    }

    PaperWidget* root = new PaperWidget(this);
    setCentralWidget(root);

    QGridLayout* g = new QGridLayout(root);
    g->setContentsMargins(Px(32), Px(10), Px(32), Px(16));
    g->setHorizontalSpacing(Px(36));
    g->setVerticalSpacing(Px(8));

    QLabel* title = MakeLabel(QStringLiteral("MONEU"), MonoFont(40, true, 112.0),
                              color::Title, root);
    title->setAlignment(Qt::AlignCenter);
    title->setAttribute(Qt::WA_TransparentForMouseEvents);
    g->addWidget(title, 0, 0, 1, 3);

    mShield = new ShieldCard(root);
    mShield->setFixedWidth(Px(410));
    g->addWidget(mShield, 1, 0, Qt::AlignTop);

    g->addWidget(BuildBalance(root), 1, 1, Qt::AlignTop);

    QWidget* history = BuildHistory(root);
    QHBoxLayout* historyRow = new QHBoxLayout();
    historyRow->setContentsMargins(0, 0, 0, 0);
    historyRow->addSpacing(Px(150));
    historyRow->addWidget(history, 0, Qt::AlignLeft);
    historyRow->addStretch(1);
    g->addLayout(historyRow, 2, 0, 1, 2);

    mStatus = new QLabel(root);
    mStatus->setFont(MonoFont(14, true));
    mStatus->setTextFormat(Qt::RichText);
    mStatus->setWordWrap(false);
    SetInk(mStatus, color::Ink);
    connect(mStatus, &QLabel::linkActivated, this, [this](const QString&) {
        if (!mBusy) PromptUnlock(nullptr);
    });
    g->addWidget(mStatus, 3, 0, 1, 2, Qt::AlignBottom | Qt::AlignLeft);

    QWidget* right = BuildRightPanel(root);
    right->setFixedWidth(Px(420));
    g->addWidget(right, 0, 2, 4, 1);

    g->setColumnStretch(1, 1);
    g->setRowStretch(2, 1);

    // Opens as a window in the middle of the screen, never over the whole of it.
    const QRect screen = QGuiApplication::primaryScreen()->availableGeometry();
    const QSize start(qMin(Px(MI_FULL_WIDTH), qRound(screen.width() * 0.94)),
                      qMin(Px(MI_FULL_HEIGHT), qRound(screen.height() * 0.90)));
    setGeometry(QStyle::alignedRect(Qt::LeftToRight, Qt::AlignCenter, start, screen));
    root->setFocusPolicy(Qt::StrongFocus);
    root->setFocus();
}

static QScrollArea* PhoneScroll(QWidget* parent, QVBoxLayout*& content)
{
    QScrollArea* scroll = new QScrollArea(parent);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setWidgetResizable(true);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    scroll->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    scroll->setStyleSheet(QStringLiteral(
        "QScrollArea, QScrollArea > QWidget, QScrollArea > QWidget > QWidget"
        " { background: transparent; border: none; }"));
    scroll->viewport()->setAutoFillBackground(false);
    QWidget* box = new QWidget(scroll);
    box->setAutoFillBackground(false);
    scroll->setWidget(box);
    PhoneKeepPageWidth(scroll);
    PhoneScrollGesture(scroll);
    content = new QVBoxLayout(box);
    content->setContentsMargins(Px(22), Px(18), Px(22), Px(18));
    content->setSpacing(Px(12));
    return scroll;
}

// A caption of two words sits on two lines, which keeps buttons even.
static QString TwoLines(const QString& text)
{
    const int middle = text.size() / 2;
    int best = -1;
    for (int i = 0; i < text.size(); ++i) {
        if (!text.at(i).isSpace()) continue;
        if (best < 0 || qAbs(i - middle) < qAbs(best - middle)) best = i;
    }
    if (best < 0) return text;
    QString out = text;
    out[best] = QLatin1Char('\n');
    return out;
}

static QHBoxLayout* PhoneActions(const QList<MiButton*>& buttons, bool atBottom)
{
    QHBoxLayout* h = new QHBoxLayout();
    if (atBottom)
        h->setContentsMargins(Px(22), Px(8), Px(22), Px(10));
    else
        h->setContentsMargins(0, Px(4), 0, Px(4));
    h->setSpacing(Px(12));
    for (MiButton* b : buttons) {
        b->setMinimumSize(Px(150), Px(58));
        b->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        b->setFont(MonoFont(15, true, 1.0));
        h->addWidget(b);
    }
    return h;
}

static QLabel* PhoneHeading(const QString& text, QWidget* parent)
{
    return MakeLabel(text, MonoFont(15, true, 3.0), color::Ink, parent);
}

static QLabel* PhonePassHint(QWidget* parent)
{
    QLabel* l = MakeLabel(
        Tr("Use the same passphrase for the noise file as for the wallet."),
        MonoFont(13, true), Qt::white, parent);
    l->setWordWrap(true);
    // A hint wears the dark box with the gold rim of the messages, so it is
    // plainly not a button.
    l->setStyleSheet(QStringLiteral(
        "QLabel { color: #F5F5F7; border: 2px solid #C9A13B; border-radius: %1px;"
        " padding: %2px %3px; background: qlineargradient(x1:0, y1:0, x2:0, y2:1,"
        " stop:0 #2A2D40, stop:1 #23263A); }")
        .arg(Px(8)).arg(Px(4)).arg(Px(9)));
    return l;
}

static QLabel* PhoneRow(QVBoxLayout* v, QWidget* parent, const QString& name)
{
    QHBoxLayout* h = new QHBoxLayout();
    h->addWidget(MakeLabel(name, MonoFont(15, true, 0.5), color::InkSoft, parent));
    h->addStretch(1);
    QLabel* value = MakeLabel(QStringLiteral("\u2014"), DigitFont(16, true), color::Ink, parent);
    value->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    h->addWidget(value);
    v->addLayout(h);
    return value;
}

static QLabel* KeepInk(QLabel* l, const QColor& ink)
{
    l->setStyleSheet(QStringLiteral("color: %1;").arg(ink.name()));
    return l;
}

static QWidget* PhoneHistoryList(const QVector<TxRecord>& records, QWidget* parent)
{
    QVBoxLayout* v = nullptr;
    QScrollArea* scroll = PhoneScroll(parent, v);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(Px(4));
    QWidget* box = scroll->widget();
    if (records.isEmpty())
        v->addWidget(KeepInk(MakeLabel(Tr("No transactions yet."),
                                       MonoFont(13, true), color::InkSoft, box),
                             color::InkSoft));
    for (const TxRecord& r : records) {
        const bool in = RecordIncoming(r);
        QGridLayout* g = new QGridLayout();
        g->setHorizontalSpacing(Px(10));
        g->setVerticalSpacing(1);
        g->addWidget(MakeLabel(RecordType(r), MonoFont(15, true), color::Ink, box), 0, 0);
        QLabel* amount = MakeLabel(RecordAmountText(r) + QStringLiteral(" MONEU"),
                                   DigitFont(15, true), in ? color::GreenText : color::OutText,
                                   box);
        amount->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
        KeepInk(amount, in ? color::GreenText : color::OutText);
        g->addWidget(amount, 0, 1);
        const bool fromKnown = in && !r.from.isEmpty();
        g->addWidget(MakeLabel((fromKnown ? Tr("from %1") : Tr("to %1"))
                                   .arg(ShortAddress(fromKnown ? r.from : r.address)),
                               DigitFont(13, true), color::Ink, box), 1, 0, 1, 2);
        QString detail = FormatTime(r.time);
        if (r.fee >= 0)
            detail += QStringLiteral(" \u00b7 ") + Tr("fee %1 MONEU").arg(FormatAmount(r.fee));
        if (r.pending) detail += QStringLiteral(" \u00b7 ") + Tr("pending");
        QLabel* when = KeepInk(MakeLabel(detail, MonoFont(12, true), color::InkSoft, box),
                               color::InkSoft);
        when->setWordWrap(true);
        g->addWidget(when, 2, 0, 1, 2);
        g->setColumnStretch(0, 1);
        v->addLayout(g);
        v->addWidget(new DashedLine(box));
    }
    v->addStretch(1);
    return scroll;
}

void MainWindow::BuildPhoneUi()
{
    PaperWidget* root = new PaperWidget(this);
    setCentralWidget(root);
    QVBoxLayout* v = new QVBoxLayout(root);
    v->setContentsMargins(Px(4), Px(4), Px(4), Px(4));
    v->setSpacing(0);

    mPhonePages = new QStackedWidget(root);
    mPhonePages->addWidget(BuildPhoneWallet());
    mPhonePages->addWidget(BuildPhoneMining());
    mPhonePages->addWidget(BuildPhoneShield());
    mPhonePages->addWidget(BuildPhoneMore());
    v->addWidget(mPhonePages, 1);

    QHBoxLayout* tabs = new QHBoxLayout();
    tabs->setContentsMargins(0, 0, 0, 0);
    tabs->setSpacing(0);
    const QStringList names = {Tr("WALLET"), Tr("MINING"), Tr("SHIELD"), Tr("MORE")};
    for (int i = 0; i < names.size(); ++i) {
        PhoneTab* tab = new PhoneTab(names[i], root);
        connect(tab, &QAbstractButton::clicked, this, [this, i]() { ShowPhonePage(i); });
        tabs->addWidget(tab);
        mPhoneTabs.append(tab);
    }
    v->addLayout(tabs);
    ShowPhonePage(0);

    root->setFocusPolicy(Qt::StrongFocus);
    root->setFocus();
    qApp->installEventFilter(this);
}

// The Android back key never closes the app. It closes the open dialog or
// returns to the wallet page. Dialogs that must be answered stay open.
bool MainWindow::eventFilter(QObject* watched, QEvent* event)
{
    const QEvent::Type type = event->type();
    // A tap on the coin unlocks the wallet. A drag that starts on it scrolls.
    if (watched == mLogo && mLogo &&
        (type == QEvent::MouseButtonPress || type == QEvent::MouseButtonRelease)) {
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
        const QPoint at = static_cast<QMouseEvent*>(event)->globalPosition().toPoint();
#else
        const QPoint at = static_cast<QMouseEvent*>(event)->globalPos();
#endif
        if (type == QEvent::MouseButtonPress) {
            mLogoPress = at;
            mLogoPressed = true;
        } else if (mLogoPressed) {
            mLogoPressed = false;
            if ((at - mLogoPress).manhattanLength() < Px(24) && !mBusy && !mShuttingDown)
                EnsureUnlocked([]() {});
        }
        return false;
    }
    if (mPhonePages && (type == QEvent::KeyPress || type == QEvent::KeyRelease) &&
        static_cast<QKeyEvent*>(event)->key() == Qt::Key_Back) {
        QKeyEvent* key = static_cast<QKeyEvent*>(event);
        key->accept();
        if (type == QEvent::KeyRelease && !key->isAutoRepeat()) {
            QWidget* modal = QApplication::activeModalWidget();
            QDialog* dialog = qobject_cast<QDialog*>(modal);
            if (dialog) {
                if (!dialog->inherits("mi::BusyDialog") &&
                    !dialog->inherits("mi::MnemonicDialog"))
                    dialog->reject();
            } else if (!modal && mPhonePages->currentIndex() != 0) {
                ShowPhonePage(0);
            }
        }
        return true;
    }
    return QMainWindow::eventFilter(watched, event);
}

void MainWindow::ShowPhonePage(int index)
{
    if (!mPhonePages) return;
    mPhonePages->setCurrentIndex(index);
    for (int i = 0; i < mPhoneTabs.size(); ++i) mPhoneTabs[i]->setChecked(i == index);
}

QWidget* MainWindow::BuildPhoneWallet()
{
    QWidget* page = new QWidget();
    QVBoxLayout* pv = new QVBoxLayout(page);
    pv->setContentsMargins(0, 0, 0, 0);
    pv->setSpacing(0);
    QVBoxLayout* v = nullptr;
    QScrollArea* scroll = PhoneScroll(page, v);
    QWidget* box = scroll->widget();

    QLabel* title = MakeLabel(QStringLiteral("MONEU"), DigitFont(28, true, 18.0),
                              color::Title, box);
    title->setAlignment(Qt::AlignCenter);
    title->setContentsMargins(qRound(title->font().letterSpacing()), 0, 0, 0);
    title->setAttribute(Qt::WA_TransparentForMouseEvents);
    v->addWidget(title);
    mLogo = new CoinLogo(box, 0.8);
    v->addWidget(mLogo, 0, Qt::AlignHCenter);
    v->addStretch(1);

    mStatus = new QLabel(box);
    mStatus->setFont(MonoFont(14, true));
    mStatus->setTextFormat(Qt::RichText);
    mStatus->setWordWrap(true);
    mStatus->setAlignment(Qt::AlignCenter);
    SetInk(mStatus, color::Ink);
    connect(mStatus, &QLabel::linkActivated, this, [this](const QString&) {
        if (!mBusy) PromptUnlock(nullptr);
    });
    v->addWidget(mStatus);

    v->addWidget(PhoneHeading(Tr("BALANCE"), box));
    QHBoxLayout* amount = new QHBoxLayout();
    amount->setSpacing(Px(8));
    mBalance = MakeLabel(QStringLiteral("\u2014"), DigitFont(34, true), color::Ink, box);
    mBalance->setTextFormat(Qt::RichText);
    amount->addWidget(mBalance, 0, Qt::AlignBottom);
    amount->addWidget(MakeLabel(QStringLiteral("MONEU"), MonoFont(17, true), color::Unit, box),
                      0, Qt::AlignBottom);
    amount->addStretch(1);
    v->addLayout(amount);

    QHBoxLayout* parts = new QHBoxLayout();
    parts->setSpacing(Px(28));
    QVBoxLayout* sp = new QVBoxLayout();
    sp->setSpacing(1);
    sp->addWidget(MakeLabel(Tr("Spendable"), MonoFont(13, true, 0.5),
                            color::InkSoft, box));
    mSpendable = MakeLabel(QStringLiteral("\u2014"), DigitFont(14, true), color::Ink, box);
    sp->addWidget(mSpendable);
    QVBoxLayout* im = new QVBoxLayout();
    im->setSpacing(1);
    im->addWidget(MakeLabel(Tr("Immature mining"), MonoFont(13, true, 0.5),
                            color::InkSoft, box));
    mImmature = MakeLabel(QStringLiteral("\u2014"), DigitFont(14, true), color::Ink, box);
    im->addWidget(mImmature);
    parts->addLayout(sp);
    parts->addLayout(im);
    parts->addStretch(1);
    v->addLayout(parts);

    mPendingRow = new QWidget(box);
    QHBoxLayout* pr = new QHBoxLayout(mPendingRow);
    pr->setContentsMargins(0, 0, 0, 0);
    pr->setSpacing(Px(10));
    pr->addWidget(MakeLabel(Tr("Waiting for a block"), MonoFont(13, true, 0.5),
                            color::InkSoft, mPendingRow));
    mPending = MakeLabel(QString(), DigitFont(14, true), color::Ink, mPendingRow);
    pr->addWidget(mPending);
    pr->addStretch(1);
    mPendingRow->hide();
    v->addWidget(mPendingRow);

    mSend = new MiButton(Tr("SEND"), MiButton::Green, box);
    mNewAddress = new MiButton(Tr("RECEIVE"), MiButton::Green, box);
    connect(mSend, &QAbstractButton::clicked, this, &MainWindow::OnSend);
    connect(mNewAddress, &QAbstractButton::clicked, this, &MainWindow::OnNewAddress);
    v->addLayout(PhoneActions({mSend, mNewAddress}, false));

    mPhoneNewAddress = new MiButton(Tr("CREATE ADDRESS"), MiButton::Green, box);
    mPhoneNewAddress->setMinimumSize(Px(190), Px(42));
    mPhoneNewAddress->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
    mPhoneNewAddress->setFont(MonoFont(13, true, 0.8));
    connect(mPhoneNewAddress, &QAbstractButton::clicked, this, &MainWindow::OnNewAddress);
    QHBoxLayout* newAddressRow = new QHBoxLayout();
    newAddressRow->setContentsMargins(0, 0, 0, Px(4));
    newAddressRow->addStretch(1);
    newAddressRow->addWidget(mPhoneNewAddress);
    newAddressRow->addStretch(1);
    v->addLayout(newAddressRow);

    mSetupCard = new QWidget(box);
    QVBoxLayout* sv = new QVBoxLayout(mSetupCard);
    sv->setContentsMargins(0, 0, 0, 0);
    sv->setSpacing(Px(10));
    sv->addWidget(PhoneHeading(Tr("GET STARTED"), mSetupCard));
    mCreateWallet = new MiButton(Tr("CREATE WALLET"), MiButton::Yellow, mSetupCard);
    mNoiseFile = new MiButton(Tr("NOISE FILE"), MiButton::Yellow, mSetupCard);
    mSetupRestore = new MiButton(Tr("RESTORE WALLET COPY"), MiButton::Yellow, mSetupCard);
    for (MiButton* b : {mCreateWallet, mNoiseFile, mSetupRestore}) {
        b->setMinimumHeight(Px(54));
        b->setFont(MonoFont(15, true, 1.0));
    }
    mSetupRestore->hide();
    sv->addWidget(mCreateWallet);
    sv->addWidget(PhonePassHint(mSetupCard));
    sv->addWidget(mNoiseFile);
    sv->addWidget(mSetupRestore);
    connect(mCreateWallet, &QAbstractButton::clicked, this, &MainWindow::OnCreateWallet);
    connect(mNoiseFile, &QAbstractButton::clicked, this, &MainWindow::OnNoiseFile);
    connect(mSetupRestore, &QAbstractButton::clicked, this, &MainWindow::OnRestore);
    mSetupCard->hide();
    v->addWidget(mSetupCard);

    BuildHistory(box)->hide();
    v->addStretch(1);
    pv->addWidget(scroll, 1);

    QFont statFont = MonoFont(17, true);
    statFont.setWeight(QFont::Bold);
    QGridLayout* stats = new QGridLayout();
    stats->setContentsMargins(Px(22), Px(6), Px(22), Px(10));
    stats->setHorizontalSpacing(Px(10));
    stats->setVerticalSpacing(Px(2));
    stats->addWidget(MakeLabel(Tr("Network"), statFont, color::GreenText, page),
                     0, 0);
    mWalletNet = MakeLabel(QStringLiteral("\u2014"), statFont, color::GreenText, page);
    mWalletNet->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    stats->addWidget(mWalletNet, 0, 1);
    mWalletMiningName = MakeLabel(QStringLiteral("\u25CF ") + Tr("Mining"), statFont, color::InkSoft,
                                  page);
    stats->addWidget(mWalletMiningName, 1, 0);
    mWalletMining = MakeLabel(QStringLiteral("\u2014"), statFont, color::InkSoft, page);
    mWalletMining->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    stats->addWidget(mWalletMining, 1, 1);
    stats->setColumnStretch(0, 1);
    pv->addLayout(stats);
    return page;
}

QWidget* MainWindow::BuildPhoneMining()
{
    QWidget* page = new QWidget();
    QVBoxLayout* pv = new QVBoxLayout(page);
    pv->setContentsMargins(0, 0, 0, 0);
    pv->setSpacing(0);
    QVBoxLayout* v = nullptr;
    QScrollArea* scroll = PhoneScroll(page, v);
    QWidget* box = scroll->widget();

    v->addWidget(PhoneHeading(Tr("MINING"), box));
    v->addStretch(1);
    mStartMining = new MiButton(TwoLines(Tr("START MINING")), MiButton::Yellow, box);
    mStopMining = new MiButton(TwoLines(Tr("STOP MINING")), MiButton::Graphite, box);
    mStartMining->SetRim(QColor(0x2A, 0xC4, 0x6B));
    mStopMining->SetRim(QColor(0xD4, 0x3B, 0x2F));
    connect(mStartMining, &QAbstractButton::clicked, this, &MainWindow::OnStartMining);
    connect(mStopMining, &QAbstractButton::clicked, this, &MainWindow::OnStopMining);
    QHBoxLayout* miningRow = PhoneActions({mStartMining, mStopMining}, false);
    miningRow->setSpacing(Px(22));
    v->addLayout(miningRow);

    v->addSpacing(Px(26));
    CoinLogo* coin = new CoinLogo(box, 1.0);
    coin->setAttribute(Qt::WA_TransparentForMouseEvents);
    v->addWidget(coin, 0, Qt::AlignHCenter);
    v->addSpacing(Px(18));

    mMiningState = PhoneRow(v, box, Tr("Mining"));
    mMiningState->setTextFormat(Qt::RichText);
    mNetHash = PhoneRow(v, box, Tr("Network hash"));
    mNextBits = PhoneRow(v, box, Tr("Next bits"));
    mHeight = PhoneRow(v, box, Tr("Block height"));
    mSyncState = PhoneRow(v, box, Tr("Synchronized"));
    KeepInk(mSyncState, color::GreenText);
    mPeers = PhoneRow(v, box, Tr("Connected nodes"));
    v->addStretch(2);
    pv->addWidget(scroll, 1);
    return page;
}

QWidget* MainWindow::BuildPhoneShield()
{
    QVBoxLayout* v = nullptr;
    QScrollArea* scroll = PhoneScroll(nullptr, v);
    QWidget* box = scroll->widget();

    mShield = new ShieldCard(box);
    v->addWidget(mShield);
    v->addStretch(1);
    return scroll;
}

QWidget* MainWindow::BuildPhoneMore()
{
    QWidget* page = new QWidget();
    QVBoxLayout* pv = new QVBoxLayout(page);
    pv->setContentsMargins(0, 0, 0, 0);
    pv->setSpacing(0);
    QVBoxLayout* v = nullptr;
    QScrollArea* scroll = PhoneScroll(page, v);
    QWidget* box = scroll->widget();
    v->setSpacing(Px(22));

    QHBoxLayout* nav = new QHBoxLayout();
    mNetwork = new NavButton(Tr("Network"), NavButton::Globe, box);
    mSettings = new NavButton(Tr("Settings"), NavButton::Gear, box);
    nav->addStretch(1);
    nav->addWidget(mNetwork);
    nav->addStretch(2);
    nav->addWidget(mSettings);
    nav->addStretch(1);
    v->addLayout(nav);
    connect(mNetwork, &QAbstractButton::clicked, this, &MainWindow::OnNetwork);
    connect(mSettings, &QAbstractButton::clicked, this, &MainWindow::OnSettings);

    v->addStretch(1);
    mAddresses = new MiButton(Tr("ADDRESSES"), MiButton::Green, box);
    mAddresses->setMinimumHeight(Px(54));
    connect(mAddresses, &QAbstractButton::clicked, this, &MainWindow::OnAddresses);
    v->addWidget(mAddresses);
    v->addWidget(PhonePassHint(box));
    QHBoxLayout* files = new QHBoxLayout();
    files->setSpacing(Px(22));
    MiButton* create = new MiButton(TwoLines(Tr("CREATE WALLET")), MiButton::Yellow, box);
    MiButton* noise = new MiButton(TwoLines(Tr("NOISE FILE")), MiButton::Yellow, box);
    for (MiButton* b : {create, noise}) {
        b->setMinimumSize(Px(150), Px(74));
        b->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        files->addWidget(b);
    }
    connect(create, &QAbstractButton::clicked, this, &MainWindow::OnCreateWallet);
    connect(noise, &QAbstractButton::clicked, this, &MainWindow::OnNoiseFile);
    v->addLayout(files);

    // RESTORE without a wallet, BACKUP once the wallet and noise file exist.
    mPhoneBackup = new MiButton(Tr("BACKUP"), MiButton::Yellow, box);
    mPhoneRestore = new MiButton(Tr("RESTORE WALLET COPY"), MiButton::Yellow, box);
    QHBoxLayout* copyRow = new QHBoxLayout();
    copyRow->addStretch(1);
    for (MiButton* b : {mPhoneBackup, mPhoneRestore}) {
        b->setMinimumSize(Px(300), Px(54));
        b->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
        b->hide();
        copyRow->addWidget(b);
    }
    copyRow->addStretch(1);
    connect(mPhoneBackup, &QAbstractButton::clicked, this, &MainWindow::OnBackup);
    connect(mPhoneRestore, &QAbstractButton::clicked, this, &MainWindow::OnRestore);
    CoinLogo* coin = new CoinLogo(box, 1.0);
    coin->setAttribute(Qt::WA_TransparentForMouseEvents);
    v->addWidget(coin, 0, Qt::AlignHCenter);
    v->addLayout(copyRow);
    v->addStretch(1);
    pv->addWidget(scroll, 1);
    return page;
}

void MainWindow::keyPressEvent(QKeyEvent* event)
{
    if (mPhonePages && event->key() == Qt::Key_Back && mPhonePages->currentIndex() != 0) {
        ShowPhonePage(0);
        event->accept();
        return;
    }
    QMainWindow::keyPressEvent(event);
}

QWidget* MainWindow::BuildBalance(QWidget* parent)
{
    QWidget* box = new QWidget(parent);
    QVBoxLayout* v = new QVBoxLayout(box);
    v->setContentsMargins(0, Px(8), 0, 0);
    v->setSpacing(Px(4));

    v->addWidget(MakeLabel(Tr("BALANCE"), MonoFont(15, true, 3.0),
                           color::Ink, box));

    QHBoxLayout* top = new QHBoxLayout();
    QVBoxLayout* total = new QVBoxLayout();
    total->setSpacing(Px(2));
    total->addWidget(MakeLabel(Tr("Total balance"),
                               MonoFont(13, true, 0.5), color::InkSoft, box));
    QHBoxLayout* amount = new QHBoxLayout();
    amount->setSpacing(Px(8));
    mBalance = MakeLabel(QStringLiteral("—"), MonoFont(30, true),
                         color::Ink, box);
    amount->addWidget(mBalance, 0, Qt::AlignBottom);
    amount->addWidget(MakeLabel(QStringLiteral("MONEU"), MonoFont(17, true),
                                color::Unit, box), 0, Qt::AlignBottom);
    amount->addStretch(1);
    total->addLayout(amount);
    top->addLayout(total, 1);

    mSend = new MiButton(QStringLiteral("→ ") + Tr("SEND"), MiButton::Green, box);
    mSend->setFixedSize(Px(150), Px(46));
    connect(mSend, &QAbstractButton::clicked, this, &MainWindow::OnSend);
    top->addWidget(mSend, 0, Qt::AlignVCenter);
    v->addLayout(top);
    v->addSpacing(Px(8));

    QHBoxLayout* parts = new QHBoxLayout();
    parts->setSpacing(Px(36));
    QVBoxLayout* sp = new QVBoxLayout();
    sp->setSpacing(1);
    sp->addWidget(MakeLabel(Tr("Spendable"), MonoFont(13, true, 0.5),
                            color::InkSoft, box));
    mSpendable = MakeLabel(QStringLiteral("—"), MonoFont(14, true),
                           color::Ink, box);
    sp->addWidget(mSpendable);
    QVBoxLayout* im = new QVBoxLayout();
    im->setSpacing(1);
    im->addWidget(MakeLabel(Tr("Immature mining"),
                            MonoFont(13, true, 0.5), color::InkSoft, box));
    mImmature = MakeLabel(QStringLiteral("—"), MonoFont(14, true),
                          color::Ink, box);
    im->addWidget(mImmature);
    parts->addLayout(sp);
    parts->addLayout(im);
    parts->addStretch(1);
    v->addLayout(parts);

    // The node counts confirmed coins only, so a payment still waiting for a
    // block is shown here until it is in one.
    mPendingRow = new QWidget(box);
    QHBoxLayout* pr = new QHBoxLayout(mPendingRow);
    pr->setContentsMargins(0, Px(6), 0, 0);
    pr->setSpacing(Px(10));
    pr->addWidget(MakeLabel(Tr("Waiting for a block"),
                            MonoFont(13, true, 0.5), color::InkSoft, mPendingRow));
    mPending = MakeLabel(QString(), MonoFont(14, true), color::Ink, mPendingRow);
    pr->addWidget(mPending);
    pr->addStretch(1);
    mPendingRow->hide();
    v->addWidget(mPendingRow);
    return box;
}

QWidget* MainWindow::BuildHistory(QWidget* parent)
{
    QWidget* box = new QWidget(parent);
    box->setFixedWidth(Px(740));
    QVBoxLayout* v = new QVBoxLayout(box);
    v->setContentsMargins(0, Px(14), 0, 0);
    v->setSpacing(Px(6));

    QHBoxLayout* head = new QHBoxLayout();
    head->addWidget(MakeLabel(Tr("HISTORY"), MonoFont(15, true, 3.0),
                              color::Ink, box));
    head->addStretch(1);
    mAll = new MiButton(Tr("ALL"), MiButton::Small, box);
    mAll->setFixedSize(Px(84), Px(38));
    connect(mAll, &QAbstractButton::clicked, this, &MainWindow::OnAll);
    head->addWidget(mAll);
    v->addLayout(head);
    v->addSpacing(Px(4));

    mNoHistory = MakeLabel(Tr("No transactions yet."),
                           MonoFont(13, true), color::InkSoft, box);
    v->addWidget(mNoHistory);

    for (int i = 0; i < HISTORY_ROWS; ++i) {
        HistoryRow row;
        row.box = new QWidget(box);
        QGridLayout* g = new QGridLayout(row.box);
        g->setContentsMargins(0, Px(4), 0, Px(6));
        g->setHorizontalSpacing(Px(12));
        g->setVerticalSpacing(1);
        row.type = MakeLabel(QString(), MonoFont(16, true), color::Ink, row.box);
        row.address = MakeLabel(QString(), MonoFont(13, true), color::Ink, row.box);
        row.address->setTextInteractionFlags(Qt::TextSelectableByMouse);
        row.detail = MakeLabel(QString(), MonoFont(13, true), color::InkSoft, row.box);
        if (PhoneLayout()) row.detail->setWordWrap(true);
        row.amount = MakeLabel(QString(), MonoFont(17, true), color::Ink, row.box);
        row.amount->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
        row.unit = MakeLabel(QStringLiteral("MONEU"), MonoFont(13, true),
                             color::Unit, row.box);
        row.unit->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
        row.arrow = new MiButton(QString(), MiButton::Arrow, row.box);
        row.arrow->setFixedSize(Px(40), Px(40));
        connect(row.arrow, &QAbstractButton::clicked, this, [this, i]() { OnRow(i); });
        g->addWidget(row.type, 0, 0);
        g->addWidget(row.amount, 0, 1);
        g->addWidget(row.unit, 0, 2);
        g->addWidget(row.address, 1, 0, 1, 3);
        g->addWidget(row.detail, 2, 0, 1, 3);
        g->addWidget(row.arrow, 0, 3, 3, 1, Qt::AlignVCenter);
        g->setColumnStretch(0, 1);
        row.box->hide();
        v->addWidget(row.box);
        mRows.append(row);
    }
    v->addStretch(1);
    return box;
}

QWidget* MainWindow::BuildRightPanel(QWidget* parent)
{
    QWidget* box = new QWidget(parent);
    QVBoxLayout* v = new QVBoxLayout(box);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(Px(4));

    mLogo = new CoinLogo(box);
    v->addWidget(mLogo, 0, Qt::AlignHCenter);

    v->addWidget(MakeLabel(Tr("MINING"), MonoFont(15, true, 3.0),
                           color::Ink, box));

    auto addRow = [box, v](const QString& name, QLabel*& value) {
        QHBoxLayout* h = new QHBoxLayout();
        h->addWidget(MakeLabel(name, MonoFont(13, true, 0.5), color::InkSoft, box));
        h->addStretch(1);
        value = MakeLabel(QStringLiteral("—"), MonoFont(15, true), color::Ink, box);
        value->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
        h->addWidget(value);
        v->addLayout(h);
    };

    addRow(Tr("Mining"), mMiningState);
    mMiningState->setTextFormat(Qt::RichText);
    v->addWidget(new DashedLine(box));
    addRow(Tr("Network hash"), mNetHash);
    v->addWidget(new DashedLine(box));
    addRow(Tr("Next bits"), mNextBits);
    v->addSpacing(Px(10));

    QGridLayout* buttons = new QGridLayout();
    buttons->setHorizontalSpacing(Px(12));
    buttons->setVerticalSpacing(Px(12));
    mStartMining = new MiButton(Tr("START MINING"), MiButton::Green, box);
    mStopMining = new MiButton(Tr("STOP MINING"), MiButton::Graphite, box);
    mNewAddress = new MiButton(Tr("NEW ADDRESS"), MiButton::Green, box);
    mAddresses = new MiButton(Tr("ADDRESSES"), MiButton::Green, box);
    for (MiButton* b : {mStartMining, mStopMining, mNewAddress, mAddresses}) {
        b->setMinimumSize(Px(190), Px(46));
        b->setFont(MonoFont(14, true, 0.8));
    }
    buttons->addWidget(mStartMining, 0, 0);
    buttons->addWidget(mStopMining, 0, 1);
    buttons->addWidget(mNewAddress, 1, 0);
    buttons->addWidget(mAddresses, 1, 1);
    v->addLayout(buttons);
    v->addSpacing(Px(8));

    addRow(Tr("Connected nodes"), mPeers);
    v->addWidget(new DashedLine(box));
    addRow(Tr("Block height"), mHeight);
    v->addSpacing(Px(8));

    QLabel* samePass = MakeLabel(
        Tr("Use the same passphrase for the noise file as for the wallet."),
        MonoFont(14, true), Qt::white, box);
    samePass->setWordWrap(true);
    samePass->setStyleSheet(QStringLiteral(
        "QLabel { color: white; border: 2px solid #5B16B0; border-radius: %1px;"
        " padding: %2px %3px; background: qlineargradient(x1:0, y1:0, x2:0, y2:1,"
        " stop:0 #B46CFF, stop:1 #7A2BE2); }")
        .arg(Px(8)).arg(Px(5)).arg(Px(9)));
    v->addWidget(samePass);
    v->addSpacing(Px(8));

    QHBoxLayout* yellow = new QHBoxLayout();
    yellow->setSpacing(Px(12));
    mCreateWallet = new MiButton(Tr("CREATE WALLET"), MiButton::Yellow, box);
    mNoiseFile = new MiButton(Tr("NOISE FILE"), MiButton::Yellow, box);
    for (MiButton* b : {mCreateWallet, mNoiseFile}) {
        b->setMinimumSize(Px(190), Px(46));
        b->setFont(MonoFont(14, true, 0.8));
    }
    yellow->addWidget(mCreateWallet);
    yellow->addWidget(mNoiseFile);
    v->addLayout(yellow);

    QHBoxLayout* nav = new QHBoxLayout();
    mNetwork = new NavButton(Tr("Network"), NavButton::Globe, box);
    mSettings = new NavButton(Tr("Settings"), NavButton::Gear, box);
    nav->addStretch(1);
    nav->addWidget(mNetwork);
    nav->addStretch(2);
    nav->addWidget(mSettings);
    nav->addStretch(1);
    v->addLayout(nav);
    v->addStretch(1);

    connect(mStartMining, &QAbstractButton::clicked, this, &MainWindow::OnStartMining);
    connect(mStopMining, &QAbstractButton::clicked, this, &MainWindow::OnStopMining);
    connect(mNewAddress, &QAbstractButton::clicked, this, &MainWindow::OnNewAddress);
    connect(mAddresses, &QAbstractButton::clicked, this, &MainWindow::OnAddresses);
    connect(mCreateWallet, &QAbstractButton::clicked, this, &MainWindow::OnCreateWallet);
    connect(mNoiseFile, &QAbstractButton::clicked, this, &MainWindow::OnNoiseFile);
    connect(mNetwork, &QAbstractButton::clicked, this, &MainWindow::OnNetwork);
    connect(mSettings, &QAbstractButton::clicked, this, &MainWindow::OnSettings);
    return box;
}

void MainWindow::PollChain()
{
    if (mChainPollBusy || mShuttingDown) return;
    mChainPollBusy = true;
    Poller* poller = mPoller;
    QMetaObject::invokeMethod(poller, [poller]() { poller->PollChain(); },
                              Qt::QueuedConnection);
}

void MainWindow::PollWallet()
{
    if (mWalletPollBusy || mShuttingDown || !mNodeReady) return;
    mWalletPollBusy = true;
    Poller* poller = mPoller;
    QMetaObject::invokeMethod(poller, [poller]() { poller->PollWallet(); },
                              Qt::QueuedConnection);
}

void MainWindow::CycleHistory()
{
    if (mHistoryBusy || mShuttingDown || !mNodeReady) return;
    if (!mWallet.ok || !mWallet.initialized) return;
    mHistoryBusy = true;
    HistoryScanner* scanner = mHistory;
    QPointer<MainWindow> self(this);
    QMetaObject::invokeMethod(scanner, [scanner, self]() {
        scanner->Cycle();
        if (self) {
            QMetaObject::invokeMethod(self.data(), [self]() {
                if (self) self->mHistoryBusy = false;
            }, Qt::QueuedConnection);
        }
    }, Qt::QueuedConnection);
}

void MainWindow::OnChainUpdated(const ChainInfo& info)
{
    mChainPollBusy = false;
    if (mShuttingDown) return;

    if (!info.ok) {
        mChain.ok = false;
        mChain.error = info.error;
        UpdateStatus();
        return;
    }

    const bool first = !mNodeReady;
    const bool moved = info.height != mChain.height;
    mChain = info;
    mNodeReady = true;

    mHeight->setText(GroupDigits(info.height));
    if (mSyncState) {
        // Rounded down, so 100.00% shows only when every block is there.
        if (info.peers > 0 && info.peerHeight > 0) {
            const qint64 basis = qMin<qint64>(10000, (info.height * 10000) / info.peerHeight);
            mSyncState->setText(QStringLiteral("%1.%2%")
                                    .arg(basis / 100)
                                    .arg(basis % 100, 2, 10, QLatin1Char('0')));
        } else {
            mSyncState->setText(QStringLiteral("—"));
        }
    }
    mPeers->setText(QString::number(info.peers));
    mNetHash->setText(FormatHashRate(info.networkHash));
    mNextBits->setText(QString::number(info.nextBits, 16).rightJustified(8, QLatin1Char('0')));
    mMiningState->setText(QStringLiteral("<span style='color:%1'>●</span> %2")
        .arg(info.mining ? color::Green.name() : color::Disabled.name())
        .arg(info.mining ? Tr("ON") : Tr("OFF")));
    mMiningState->setToolTip(info.mining
        ? Tr("This computer: %1").arg(FormatHashRate(info.hashRate))
        : QString());
    if (mWalletNet) {
        mWalletNet->setText(FormatHashRate(info.networkHash));
        mWalletMining->setText(info.mining ? FormatHashRate(info.hashRate)
                                           : Tr("OFF"));
        const QColor ink = info.mining ? color::GreenText : color::InkSoft;
        SetInk(mWalletMiningName, ink);
        SetInk(mWalletMining, ink);
    }

    if (first) {
        UpdateButtons();
        PollWallet();
    } else if (moved) {
        PollWallet();
        CycleHistory();
    }
    if (mRestoreWait && ChainSynced()) {
        SetRestoreWait(false);
        PollWallet();
    }
    UpdateStatus();
    UpdateButtons();
    SyncMiningService();
}

void MainWindow::OnWalletUpdated(const WalletInfo& info)
{
    mWalletPollBusy = false;
    if (mShuttingDown) return;

    const bool becameLoaded = info.ok && info.initialized &&
                              !(mWallet.ok && mWallet.initialized);
    mWallet = info;

    if (info.ok && info.noiseLoaded && info.leavesTotal > 0)
        mShield->SetLeaves(info.leavesLeft, info.leavesTotal);
    else
        mShield->Clear();

    if (info.ok && info.balanceKnown) {
        mBalance->setText(PhoneLayout() ? PhoneBalanceText(info.total)
                                        : FormatAmount(info.total));
        mSpendable->setText(FormatAmount(info.spendable) + QStringLiteral(" MONEU"));
        mImmature->setText(FormatAmount(info.immature) + QStringLiteral(" MONEU"));
        if (mLastTotal >= 0 && info.total > mLastTotal) mLogo->Pulse();
        mLastTotal = info.total;
    } else if (!info.ok || !info.initialized) {
        mBalance->setText(QStringLiteral("—"));
        mSpendable->setText(QStringLiteral("—"));
        mImmature->setText(QStringLiteral("—"));
    }

    if (becameLoaded) CycleHistory();

    if (mRestoreWait && info.ok &&
        (!info.walletFile || (info.initialized && !info.locked)))
        SetRestoreWait(false);

    if (info.ok && info.walletFile && (!info.initialized || info.locked) &&
        !mAskedUnlock && !mBusy && !mRestoreWait) {
        mAskedUnlock = true;
        QTimer::singleShot(0, this, [this]() {
            if (!mBusy && !mShuttingDown) PromptUnlock(nullptr);
        });
    }
    UpdateStatus();
    UpdateButtons();
}

void MainWindow::OnHistoryUpdated(const QVector<TxRecord>& records)
{
    mRecords = records;
    qint64 pending = 0;
    bool anyPending = false;
    for (const TxRecord& r : records) {
        if (!r.pending) continue;
        anyPending = true;
        pending += r.amount;
    }
    if (anyPending) {
        mPending->setText(FormatSignedAmount(pending) + QStringLiteral(" MONEU"));
        mPendingRow->show();
    } else {
        mPendingRow->hide();
    }
    const int shown = qMin(mRows.size(), records.size());
    mNoHistory->setVisible(shown == 0);
    for (int i = 0; i < mRows.size(); ++i) {
        HistoryRow& row = mRows[i];
        if (i >= shown) {
            row.box->hide();
            continue;
        }
        const TxRecord& r = records[i];
        const bool in = RecordIncoming(r);
        row.type->setText(RecordType(r));
        const bool fromKnown = RecordIncoming(r) && !r.from.isEmpty();
        const QString who = fromKnown ? r.from : r.address;
        row.address->setText((fromKnown ? Tr("from %1") : Tr("to %1"))
                             .arg(PhoneLayout() ? ShortAddress(who) : who));
        QString detail = FormatTime(r.time);
        if (r.fee >= 0)
            detail += QStringLiteral(" · ") + Tr("fee %1 MONEU").arg(FormatAmount(r.fee));
        if (r.pending) detail += QStringLiteral(" · ") + Tr("pending");
        row.detail->setText(detail);
        row.amount->setText(RecordAmountText(r));
        SetInk(row.amount, in ? color::GreenText : color::OutText);
        row.arrow->setText(in ? QStringLiteral("←") : QStringLiteral("→"));
        row.box->show();
    }
}

void MainWindow::OnHistoryProgress(qint64 scanned, qint64 tip)
{
    mHistoryScanned = scanned;
    mHistoryTip = tip;
    UpdateStatus();
}

void MainWindow::RunAction(const QString& text, std::function<void()> work)
{
    mBusy = true;
    UpdateButtons();
    EndBusyDialog();
    SettleWindows();
    BusyDialog* d = new BusyDialog(text, this);
    d->setAttribute(Qt::WA_DeleteOnClose);
    d->setWindowModality(Qt::ApplicationModal);
    d->show();
    mBusyDialog = d;
    QMetaObject::invokeMethod(mActions, work, Qt::QueuedConnection);
}

void MainWindow::EndBusyDialog()
{
    if (mBusyDialog) {
        BusyDialog* d = mBusyDialog.data();
        mBusyDialog.clear();
        d->Finish();
    }
}

void MainWindow::EnsureUnlocked(std::function<void()> then)
{
    if (mWallet.ok && mWallet.walletFile &&
        (!mWallet.initialized || mWallet.locked)) {
        if (mRestoreWait) {
            ShowInfo(Tr("The restored wallet opens when the blockchain is synced."));
            return;
        }
        PromptUnlock(then);
        return;
    }
    then();
}

void MainWindow::PromptUnlock(std::function<void()> then)
{
    PassphraseDialog d(PassphraseDialog::Single, Tr("Unlock wallet"),
                       Tr("Enter the passphrase of your wallet."), this);
    if (ExecDialog(d) != QDialog::Accepted) return;
    const QString pass = d.Passphrase();
    mAfterUnlock = then;
    Actions* actions = mActions;
    RunAction(Tr("Unlocking the wallet..."), [actions, pass]() {
        actions->Unlock(pass, QStringLiteral("unlock"));
    });
}

void MainWindow::ShowError(const QString& text)
{
    SettleWindows();
    ShowText(this, QStringLiteral("MONEU"), text, true);
}

void MainWindow::ShowInfo(const QString& text)
{
    SettleWindows();
    ShowText(this, QStringLiteral("MONEU"), text, false);
}

int MainWindow::MiningThreads() const
{
    QSettings s;
    const int fallback = PhoneLayout() ? 1 : qMax(1, QThread::idealThreadCount() - 1);
    const int threads = s.value(QStringLiteral("mining/threads"), fallback).toInt();
    return qBound(1, threads, PhoneLayout() ? qMax(1, QThread::idealThreadCount()) : 32);
}

// Holds the Android service to what the node is really doing. The node is the
// only source of truth here, so the notification and the wake lock cannot
// drift away from the work. Away from Android every call is empty.
void MainWindow::SyncMiningService()
{
    if (mShuttingDown || !mChain.ok || !mChain.mining) {
        mining_service::Stop();
        return;
    }

    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    if (mining_service::Active() && now - mMiningNoteMs < MINING_NOTE_MS) return;
    mMiningNoteMs = now;

    mining_service::Start(
        Tr("MONEU is mining"),
        Tr("%1, block %2").arg(FormatHashRate(mChain.hashRate),
                               GroupDigits(mChain.height)),
        Tr("The phone stays awake and the battery drains faster while this "
           "runs. Press STOP MINING in the app to end it."));
}

void MainWindow::OnActionFinished(const ActionResult& r)
{
    EndBusyDialog();
    if (mShuttingDown) {
        mBusy = false;
        return;
    }

    if (r.kind == QStringLiteral("noise-check")) {
        if (!r.ok) {
            mNoisePass.fill(QLatin1Char('\0'));
            mNoisePass.clear();
            mBusy = false;
            UpdateButtons();
            ShowError(TrMessage(r.text) + QStringLiteral("\n\n") +
                      Tr("The noise file needs the same passphrase you chose for the wallet."));
            return;
        }
        QString busyText = Tr("Do NOT shut down and do NOT interrupt\n"
                              "Your hardware is stressed on purpose to gather "
                              "physical entropy.");
#ifdef MI_PHONE_ENTROPY
        if (PhoneEntropy::Wanted()) {
            if (!mPhoneEntropy) mPhoneEntropy = new PhoneEntropy(this);
            QString why;
            if (!mPhoneEntropy->Start(why)) {
                mNoisePass.fill(QLatin1Char('\0'));
                mNoisePass.clear();
                mBusy = false;
                UpdateButtons();
                ShowError(why);
                return;
            }
            mNoise->SetPhoneEntropy(mPhoneEntropy);
            busyText = Tr("Creating the noise file\nDo NOT close the app");
        }
#endif
        KeepScreenOn(true);
        BusyDialog* d = new BusyDialog(busyText, this);
        d->setAttribute(Qt::WA_DeleteOnClose);
        d->setWindowModality(Qt::ApplicationModal);
        d->show();
        mBusyDialog = d;
        mNoiseRunning = true;
        NoiseJob* job = mNoise;
        const QString pass = mNoisePass;
        QMetaObject::invokeMethod(job, [job, pass]() { job->Run(pass); },
                                  Qt::QueuedConnection);
        return;
    }

    mBusy = false;
    UpdateButtons();

    if (r.kind == QStringLiteral("unlock")) {
        std::function<void()> then = mAfterUnlock;
        mAfterUnlock = nullptr;
        if (!r.ok) {
            ShowError(r.text);
        } else {
            mActionNote = PhoneLayout() ? Tr("Wallet unlocked.") : r.text;
            mWallet.initialized = true;
            mWallet.locked = false;
            PollWallet();
            if (then) then();
        }
    } else if (r.kind == QStringLiteral("noise-load")) {
        mNoisePass.fill(QLatin1Char('\0'));
        mNoisePass.clear();
        if (r.ok) mActionNote = r.text;
        else ShowError(r.text);
        PollWallet();
    } else if (r.kind == QStringLiteral("create")) {
        if (!r.ok) {
            ShowError(r.text);
        } else {
            mLastTotal = -1;
            MnemonicDialog d(r.data.value(QStringLiteral("mnemonic")).toString(),
                             r.data.value(QStringLiteral("warning")).toString(), this);
            ExecDialog(d);
            const QString unlock = r.data.value(QStringLiteral("unlock")).toString();
            if (PhoneLayout()) {
                ShowInfo(Tr("Wallet created\nNow press NOISE FILE"));
                mActionNote = Tr("Wallet unlocked.");
            } else {
                if (!unlock.isEmpty()) ShowInfo(unlock);
                mActionNote = unlock;
            }
        }
        PollWallet();
    } else if (r.kind == QStringLiteral("newaddress")) {
        if (!r.ok) {
            ShowError(r.text);
        } else {
            AddressDialog d(r.text, this);
            ExecDialog(d);
        }
        PollWallet();
    } else if (r.kind == QStringLiteral("addresses")) {
        if (!r.ok) {
            ShowError(r.text);
        } else {
            AddressesDialog d(r.data.value(QStringLiteral("rows")).toList(), this);
            ExecDialog(d);
        }
    } else if (r.kind == QStringLiteral("startmining")) {
        if (!r.ok) {
            ShowError(r.text);
        } else {
            const QString device = r.data.value(QStringLiteral("device")).toString();
            const QString address = r.data.value(QStringLiteral("address")).toString();
            mActionAddress = address;
            // Asked once, now that the user has mining on and the phone has
            // something to tell them about it.
            mining_service::AskNotificationPermission();
            if (device == QStringLiteral("gpu"))
                mActionNote = Tr("Mining on the graphics card to %1").arg(address);
            else
                mActionNote = Tr("Mining on %1 CPU thread(s) to %2")
                                  .arg(r.data.value(QStringLiteral("threads")).toLongLong())
                                  .arg(address);
        }
        PollChain();
    } else if (r.kind == QStringLiteral("stopmining")) {
        if (!r.ok) ShowError(r.text);
        else {
            mActionNote = Tr("Mining stopped.");
            mActionAddress.clear();
        }
        PollChain();
    } else if (r.kind == QStringLiteral("send")) {
        if (!r.ok) {
            ShowError(r.text);
        } else {
            const qint64 amount = r.data.value(QStringLiteral("amount")).toLongLong();
            QString paid;
            if (r.data.contains(QStringLiteral("fee"))) {
                const qint64 fee = r.data.value(QStringLiteral("fee")).toLongLong();
                paid = QStringLiteral("\n\n") + Tr("Fee: %1 MONEU").arg(FormatAmount(fee)) +
                       QStringLiteral("\n") +
                       Tr("Total paid: %1 MONEU").arg(FormatAmount(amount + fee)) +
                       QStringLiteral("\n") +
                       Tr("Change back to your wallet: %1 MONEU")
                           .arg(FormatAmount(r.data.value(QStringLiteral("change")).toLongLong()));
            }
            ShowInfo(Tr("Sent %1 MONEU to").arg(FormatAmount(amount)) + QStringLiteral("\n") +
                     r.data.value(QStringLiteral("address")).toString() + paid +
                     QStringLiteral("\n\n") + Tr("Transaction id:") + QStringLiteral("\n") +
                     r.text +
                     (r.data.contains(QStringLiteral("noise"))
                          ? QStringLiteral("\n\n") +
                                r.data.value(QStringLiteral("noise")).toString()
                          : QString()));
            HistoryScanner* scanner = mHistory;
            const QString txid = r.text;
            QMetaObject::invokeMethod(scanner, [scanner, txid]() {
                scanner->AddPending(txid);
            }, Qt::QueuedConnection);
        }
        PollWallet();
    } else if (r.kind == QStringLiteral("network")) {
        if (!r.ok) {
            ShowError(r.text);
        } else {
            NetworkDialog d(r.data, this);
            ExecDialog(d);
        }
    }
    UpdateStatus();
    UpdateButtons();
}

void MainWindow::OnNoiseProgress(qint64 produced, qint64 target)
{
    if (mBusyDialog) mBusyDialog->SetProgress(produced, target);
}

void MainWindow::OnNoiseFinished(bool ok, const QString& text)
{
    mNoiseRunning = false;
    KeepScreenOn(false);
#ifdef MI_PHONE_ENTROPY
    if (mPhoneEntropy) mPhoneEntropy->Stop();
#endif
    EndBusyDialog();
    if (mShuttingDown) {
        mNoisePass.fill(QLatin1Char('\0'));
        mNoisePass.clear();
        mBusy = false;
        return;
    }
    if (!ok) {
        mNoisePass.fill(QLatin1Char('\0'));
        mNoisePass.clear();
        mBusy = false;
        UpdateButtons();
        ShowError(text);
        return;
    }

    if (PhoneLayout()) {
        const qint64 bytes = QFileInfo(QString::fromStdString(NoiseFilePathText(mDataDir))).size();
        ShowInfo(Tr("Noise file ready\nSize: %1 MB\nThe OTP shield is active")
                     .arg(qRound64(bytes / (1024.0 * 1024.0))));
    } else {
        ShowInfo(text);
    }
    mActionNote = Tr("Wait 10 seconds before creating addresses for this wallet.");
    UpdateStatus();
    PollWallet();
    QTimer::singleShot(10000, this, [this]() {
        if (mShuttingDown) {
            mNoisePass.fill(QLatin1Char('\0'));
            mNoisePass.clear();
            mBusy = false;
            return;
        }
        const QString pass = mNoisePass;
        Actions* actions = mActions;
        RunAction(Tr("Loading the noise file..."), [actions, pass]() {
            actions->Unlock(pass, QStringLiteral("noise-load"));
        });
    });
}

void MainWindow::OnCreateWallet()
{
    if (mBusy) return;
    if (FileExists(WalletFilePathText(mDataDir))) {
        if (PhoneLayout())
            ShowInfo(Tr("Wallet exists"));
        else
            ShowError(QStringLiteral("error: Wallet already exists. Use loadwallet."));
        return;
    }
    PassphraseDialog d(PassphraseDialog::Create, Tr("Create wallet"),
                       Tr("Choose a passphrase of at least 8 characters from "
                          "English letters a-z and A-Z, digits and keyboard "
                          "symbols. "
                          "The noise file will be protected with the "
                          "same passphrase."), this);
    if (ExecDialog(d) != QDialog::Accepted) return;
    const QString pass = d.Passphrase();
    for (const QChar c : pass) {
        if (c.unicode() < 0x20 || c.unicode() > 0x7e) {
            ShowError(QStringLiteral("error: The passphrase may use only English "
                                     "letters a-z and A-Z, digits and keyboard "
                                     "symbols."));
            return;
        }
    }
    Actions* actions = mActions;
    RunAction(Tr("Creating the wallet..."), [actions, pass]() {
        actions->CreateWallet(pass);
    });
}

void MainWindow::OnNoiseFile()
{
    if (mBusy) return;
    const std::string noisePath = NoiseFilePathText(mDataDir);
    if (FileExists(noisePath)) {
        if (PhoneLayout())
            ShowInfo(Tr("Noise file exists\nThis wallet is bound to it"));
        else
            ShowError(Tr("error: ") +
                      Tr("a noise file already exists: %1\n"
                         "The addresses of this wallet are bound to it. "
                         "A new noise file belongs to a new wallet only.")
                          .arg(QString::fromStdString(noisePath)));
        return;
    }
    PassphraseDialog d(PassphraseDialog::Single, Tr("Noise file"),
                       Tr("Enter the same passphrase you chose for the "
                          "wallet. The noise file is encrypted with it."), this);
    if (ExecDialog(d) != QDialog::Accepted) return;
    const QString pass = d.Passphrase();
    if (pass.toStdString().size() < 8) {
        ShowError(QStringLiteral("error: passphrase must be at least 8 characters"));
        return;
    }
    mNoisePass = pass;
    Actions* actions = mActions;
    RunAction(Tr("Checking the passphrase..."), [actions, pass]() {
        actions->Unlock(pass, QStringLiteral("noise-check"));
    });
}

void MainWindow::OnNewAddress()
{
    if (mBusy) return;
    EnsureUnlocked([this]() {
        Actions* actions = mActions;
        RunAction(Tr("Creating a new address..."), [actions]() {
            actions->NewAddress();
        });
    });
}

void MainWindow::OnAddresses()
{
    if (mBusy) return;
    EnsureUnlocked([this]() {
        Actions* actions = mActions;
        RunAction(Tr("Reading the addresses..."), [actions]() {
            actions->LoadAddresses();
        });
    });
}

void MainWindow::OnStartMining()
{
    if (mBusy) return;
    EnsureUnlocked([this]() {
        Actions* actions = mActions;
        const int threads = MiningThreads();
        RunAction(Tr("Starting mining..."), [actions, threads]() {
            actions->StartMining(threads);
        });
    });
}

void MainWindow::OnStopMining()
{
    if (mBusy) return;
    Actions* actions = mActions;
    RunAction(Tr("Stopping mining..."), [actions]() {
        actions->StopMining();
    });
}

// Every window of the application opens through here, so the pause above
// happens in one place and nowhere else has to remember it.
int MainWindow::ExecDialog(QDialog& dialog)
{
    SettleWindows();
    return dialog.exec();
}

void MainWindow::OnSend()
{
    if (mBusy) return;
    EnsureUnlocked([this]() {
        SendDialog d(mWallet.spendable, mWallet.ok && mWallet.balanceKnown, this);
        QVBoxLayout* dv = qobject_cast<QVBoxLayout*>(d.layout());
        if (PhoneLayout() && dv) {
            dv->addSpacing(Px(8));
            dv->addWidget(PhoneHeading(Tr("HISTORY"), &d));
            dv->addWidget(PhoneHistoryList(mRecords, &d), 1);
            d.setProperty("miPhoneFitted", true);
        }
        if (ExecDialog(d) != QDialog::Accepted) return;
        const QString address = d.Address();
        const QString amount = d.Amount();
        const QString message = d.Message();
        ConfirmSendDialog c(address, amount, message.toUtf8().size(), this);
        if (ExecDialog(c) != QDialog::Accepted) return;
        Actions* actions = mActions;
        RunAction(Tr("Sending..."), [actions, address, amount, message]() {
            actions->Send(address, amount, message);
        });
    });
}

void MainWindow::OnAll()
{
    HistoryDialog d(mRecords, mChain.height, this);
    ExecDialog(d);
}

void MainWindow::OnRow(int index)
{
    if (index < 0 || index >= mRecords.size()) return;
    TxDetailsDialog d(mRecords[index], mChain.height, this);
    ExecDialog(d);
}

void MainWindow::OnNetwork()
{
    if (mBusy || !mNodeReady) return;
    Actions* actions = mActions;
    RunAction(Tr("Reading the network..."), [actions]() {
        actions->LoadNetwork();
    });
}

void MainWindow::OnSettings()
{
    SettingsDialog d(MiningThreads(), QString::fromStdString(mDataDir),
                     mNode->Embedded(), this);
    if (ExecDialog(d) != QDialog::Accepted) return;
    QSettings s;
    s.setValue(QStringLiteral("mining/threads"), d.Threads());
}

void MainWindow::UpdateButtons()
{
    const bool ready = mNodeReady && !mBusy && !mShuttingDown;
    mSend->setEnabled(ready);
    mNewAddress->setEnabled(ready);
    if (mPhoneNewAddress) mPhoneNewAddress->setEnabled(ready);
    mAddresses->setEnabled(ready);
    mCreateWallet->setEnabled(ready);
    mNoiseFile->setEnabled(ready);
    mNetwork->setEnabled(ready);
    mStartMining->setEnabled(ready && !mChain.mining);
    mStopMining->setEnabled(ready && mChain.mining);
    mAll->setEnabled(!mShuttingDown);
    if (mPhoneBackup && mPhoneRestore) {
        const bool hasWallet = FileExists(WalletFilePathText(mDataDir));
        const bool hasNoise = FileExists(NoiseFilePathText(mDataDir));
        mPhoneBackup->setVisible(hasWallet && hasNoise);
        mPhoneRestore->setVisible(mNodeReady && !hasWallet && !hasNoise);
        mPhoneBackup->setEnabled(ready);
        mPhoneRestore->setEnabled(ready);
        if (mSetupRestore) {
            mSetupRestore->setVisible(mNodeReady && !hasWallet && !hasNoise);
            mSetupRestore->setEnabled(ready);
        }
    }
}

void MainWindow::SetRestoreWait(bool on)
{
    mRestoreWait = on;
    QSettings s;
    if (on)
        s.setValue(QStringLiteral("wallet/restoreWait"), true);
    else
        s.remove(QStringLiteral("wallet/restoreWait"));
    UpdateStatus();
}

// Synced once the chain reaches the height the connected nodes report. A
// restored wallet opens only then, so the unlock sees every spent leaf.
bool MainWindow::ChainSynced() const
{
    return mNodeReady && mChain.ok && mChain.peers > 0 && mChain.peerHeight > 0 &&
           mChain.height >= mChain.peerHeight;
}

void MainWindow::OnBackup()
{
    if (mBusy) return;
    if (!FileExists(WalletFilePathText(mDataDir)) || !FileExists(NoiseFilePathText(mDataDir))) {
        ShowNotice(this, Tr("A copy needs the wallet and its noise file."));
        return;
    }
    QString target;
#ifdef Q_OS_ANDROID
    // Android 9 has no shared Download folder for apps, so the user picks it.
    if (QOperatingSystemVersion::current() < QOperatingSystemVersion::Android10) {
        target = QFileDialog::getSaveFileName(this, Tr("Save the wallet copy"),
                                              BackupJob::NewFileName());
        if (target.isEmpty()) return;
    }
#endif
    BackupJob* job = mBackup;
    mBusy = true;
    UpdateButtons();
    EndBusyDialog();
    KeepScreenOn(true);
    BusyDialog* d = new BusyDialog(Tr("Saving the wallet copy\nDo NOT close the app"), this);
    d->setAttribute(Qt::WA_DeleteOnClose);
    d->setWindowModality(Qt::ApplicationModal);
    d->show();
    mBusyDialog = d;
    QMetaObject::invokeMethod(job, [job, target]() { job->Save(target); },
                              Qt::QueuedConnection);
}

void MainWindow::OnRestore()
{
    if (mBusy) return;
    if (FileExists(WalletFilePathText(mDataDir)) || FileExists(NoiseFilePathText(mDataDir))) {
        ShowNotice(this, Tr("A wallet already exists here. Nothing was changed."));
        return;
    }
    QString folder;
#ifndef Q_OS_ANDROID
    folder = BackupJob::DefaultFolder();
    if (!QDir(folder).exists()) folder.clear();
#endif
    const QString source = QFileDialog::getOpenFileName(this, Tr("Choose the wallet copy"),
                                                        folder);
    if (source.isEmpty()) return;
    BackupJob* job = mBackup;
    mBusy = true;
    UpdateButtons();
    EndBusyDialog();
    KeepScreenOn(true);
    BusyDialog* d = new BusyDialog(Tr("Restoring the wallet\nDo NOT close the app"), this);
    d->setAttribute(Qt::WA_DeleteOnClose);
    d->setWindowModality(Qt::ApplicationModal);
    d->show();
    mBusyDialog = d;
    QMetaObject::invokeMethod(job, [job, source]() { job->Restore(source); },
                              Qt::QueuedConnection);
}

void MainWindow::OnBackupFinished(bool ok, bool restored, const QString& text)
{
    KeepScreenOn(false);
    EndBusyDialog();
    mBusy = false;
    if (mShuttingDown) return;
    UpdateButtons();
    if (ok && restored) {
        mAskedUnlock = false;
        SetRestoreWait(!ChainSynced());
    }
    ShowNotice(this, text);
    PollWallet();
    UpdateStatus();
    UpdateButtons();
}

void MainWindow::UpdateStatus()
{
    QStringList lines;
    if (!mNodeReady) {
        if (!mChain.error.isEmpty() && !mNode->Embedded())
            lines << (PhoneLayout() ? PhoneMessage(mChain.error) : TrMessage(mChain.error)).toHtmlEscaped();
        else
            lines << (mNode->Embedded() ? Tr("Starting the node...")
                                        : Tr("Connecting to the node..."));
    } else if (!mChain.ok && !mChain.error.isEmpty()) {
        lines << (PhoneLayout() ? PhoneMessage(mChain.error) : TrMessage(mChain.error)).toHtmlEscaped();
    } else if (mWallet.ok) {
        if (!mWallet.walletFile) {
            if (!PhoneLayout())
                lines << Tr("No wallet yet. Press CREATE WALLET, then NOISE FILE.");
        } else if (mRestoreWait && (!mWallet.initialized || mWallet.locked)) {
            lines << Tr("Wallet restored. It opens when the blockchain is synced: %1 / %2")
                         .arg(GroupDigits(mChain.height))
                         .arg(mChain.peerHeight > 0 ? GroupDigits(mChain.peerHeight)
                                                    : QStringLiteral("?"))
                         .toHtmlEscaped();
        } else if ((!mWallet.initialized || mWallet.locked) && PhoneLayout()) {
            lines << Tr("Tap the logo to unlock the wallet").toHtmlEscaped();
        } else if (!mWallet.initialized || mWallet.locked) {
            lines << Tr("Wallet locked.").toHtmlEscaped() + QStringLiteral(" <a href='unlock'>") +
                         Tr("Unlock").toHtmlEscaped() + QStringLiteral("</a>");
        } else if (!mWallet.noiseFile) {
            if (!PhoneLayout())
                lines << Tr("No noise file yet. Press NOISE FILE.");
        }
    }
    if (mNodeReady && mHistoryTip > 0 && mHistoryScanned < mHistoryTip)
        lines << Tr("Reading history: %1 / %2")
                     .arg(GroupDigits(mHistoryScanned))
                     .arg(GroupDigits(mHistoryTip));
    if (!mActionNote.isEmpty()) {
        if (!PhoneLayout()) {
            lines << TrMessage(mActionNote).toHtmlEscaped();
        } else {
            // The address wears the gold of the title and may break a line.
            const QString note = PhoneMessage(mActionNote);
            const QStringList parts = mActionAddress.isEmpty()
                                          ? QStringList{note}
                                          : note.split(mActionAddress);
            QString html;
            for (int i = 0; i < parts.size(); ++i) {
                if (i > 0)
                    html += QStringLiteral("<span style='color:%1'>%2</span>")
                                .arg(color::Title.name(),
                                     Breakable(mActionAddress).toHtmlEscaped());
                html += Breakable(parts.at(i)).toHtmlEscaped();
            }
            lines << html;
        }
    }
    mStatus->setText(lines.join(QStringLiteral("<br>")));
    if (PhoneLayout()) mStatus->setVisible(!lines.isEmpty());
    if (mSetupCard) {
        mSetupCard->setVisible(mWallet.ok && (!mWallet.walletFile || !mWallet.noiseFile));
        mCreateWallet->setVisible(!mWallet.walletFile);
        // A noise file needs a wallet first.
        mNoiseFile->setVisible(mWallet.walletFile);
    }
}

void MainWindow::OnNodeExited(int code)
{
    mNodeGone = true;
    mNodeExitCode = code;
    if (mShuttingDown) return;
    BeginShutdown();
}

void MainWindow::closeEvent(QCloseEvent* event)
{
    if (mShuttingDown) {
        event->ignore();
        return;
    }
    if (mNoiseRunning) {
        event->ignore();
        ShowInfo(Tr("Do NOT shut down and do NOT interrupt\n"
                    "Your hardware is stressed on purpose to gather "
                    "physical entropy."));
        return;
    }
    event->ignore();
    BeginShutdown();
}

void MainWindow::BeginShutdown()
{
    if (mShuttingDown) return;
    mShuttingDown = true;
    mChainTimer->stop();
    mWalletTimer->stop();
    mHistoryTimer->stop();
    EndBusyDialog();
    mHistory->RequestStop();
    UpdateButtons();

    hide();
    if (mNode->Embedded() || mNodeGone) {
        mShutdownWindow = new ShutdownWindow();
        mShutdownWindow->show();
    }

    mPollThread.quit();
    mActionThread.quit();
    mHistoryThread.quit();
    mNoiseThread.quit();
    mShutdownTimer->start(200);
}

void MainWindow::CheckShutdown()
{
    if (!mPollThread.isFinished() || !mActionThread.isFinished() ||
        !mHistoryThread.isFinished() || !mNoiseThread.isFinished())
        return;

    if (mNode->Embedded() && mNode->Running()) {
        if (!mStopRequested) {
            mStopRequested = true;
            mNode->RequestStop();
        }
        return;
    }
    mShutdownTimer->stop();
    mNode->Join();
    // Held until here on purpose, so the processor stays awake while the node
    // writes the chain database out.
    mining_service::Stop();

    if (mNodeGone && mNodeExitCode != 0) {
        if (mShutdownWindow) mShutdownWindow->hide();
        ShowText(nullptr, QStringLiteral("MONEU"),
                 Tr("The MONEU node stopped with exit code %1.\n"
                    "See %2/logs/moneu.log for the reason.")
                     .arg(mNodeExitCode)
                     .arg(QString::fromStdString(mDataDir)), true);
    }
    QApplication::exit(0);
}

} // namespace mi
