// Copyright (c) 2025-2026 natusor (MONEU)
// Distributed under the MIT software license

#include "dialogs.h"
#include "milang.h"
#include "miutil.h"
#include "widgets.h"

#include "chainparams.h"

#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QCloseEvent>
#include <QDateTime>
#include <QDialogButtonBox>
#include <QEvent>
#include <QFormLayout>
#include <QFrame>
#include <QGuiApplication>
#include <QScrollArea>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QIcon>
#include <QInputMethod>
#include <QLabel>
#include <QLineEdit>
#include <QLocale>
#include <QMessageBox>
#include <QPainter>
#include <QPainterPath>
#include <QPixmap>
#include <QProgressBar>
#include <QPushButton>
#include <QSpinBox>
#include <QThread>
#include <QTableWidget>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>

namespace mi {

namespace {

class TapToPaste : public QObject {
public:
    explicit TapToPaste(QLineEdit* field)
        : QObject(field)
        , mField(field)
    {
    }

protected:
    bool eventFilter(QObject*, QEvent* event) override
    {
        if (event->type() == QEvent::MouseButtonRelease && mField->text().isEmpty()) {
            const QString text = QApplication::clipboard()->text().trimmed();
            std::string hash;
            if (!text.isEmpty() && HashHexFromAddress(text.toStdString(), hash))
                mField->setText(text);
        }
        return false;
    }

private:
    QLineEdit* mField;
};

} // namespace

static QLabel* Label(const QString& text, QWidget* parent, int px = 14,
                     bool bold = true)
{
    QLabel* l = new QLabel(text, parent);
    l->setFont(MonoFont(px, bold));
    l->setTextFormat(Qt::PlainText);
    l->setWordWrap(true);
    return l;
}

// An open eye when the passphrase is shown, a crossed eye when it is hidden.
static QIcon EyeIcon(bool shown)
{
    const int s = 96;
    QPixmap pm(s, s);
    pm.fill(Qt::transparent);
    QPainter p(&pm);
    p.setRenderHint(QPainter::Antialiasing);
    const QColor ink = QApplication::palette().color(QPalette::Text);
    p.setPen(QPen(ink, 7, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    p.setBrush(Qt::NoBrush);
    QPainterPath eye;
    eye.moveTo(8, 48);
    eye.quadTo(48, 6, 88, 48);
    eye.quadTo(48, 90, 8, 48);
    p.drawPath(eye);
    p.setBrush(ink);
    p.drawEllipse(QPointF(48, 48), 13, 13);
    if (!shown) p.drawLine(QPointF(18, 82), QPointF(78, 14));
    p.end();
    return QIcon(pm);
}

// The field with a button beside it that shows or hides what was typed.
static QWidget* WithReveal(QLineEdit* field, QWidget* parent)
{
    QWidget* row = new QWidget(parent);
    QHBoxLayout* h = new QHBoxLayout(row);
    h->setContentsMargins(0, 0, 0, 0);
    h->setSpacing(Px(8));
    h->addWidget(field, 1);
    QToolButton* eye = new QToolButton(row);
    eye->setCheckable(true);
    eye->setAutoRaise(true);
    eye->setFocusPolicy(Qt::NoFocus);
    eye->setIcon(EyeIcon(false));
    eye->setIconSize(QSize(Px(28), Px(28)));
    eye->setFixedSize(Px(46), Px(46));
    QObject::connect(eye, &QToolButton::toggled, field, [field, eye](bool shown) {
        field->setEchoMode(shown ? QLineEdit::Normal : QLineEdit::Password);
        eye->setIcon(EyeIcon(shown));
    });
    h->addWidget(eye);
    return row;
}

// Text still being composed by the on-screen keyboard goes into the field,
// and the keyboard lets go of the field before the dialog closes.
static void ReleaseKeyboard(QWidget* dialog)
{
    QInputMethod* im = QGuiApplication::inputMethod();
    if (im) {
        im->commit();
        im->hide();
    }
    if (QWidget* f = dialog->focusWidget()) f->clearFocus();
}

static void MakeRed(QLabel* l)
{
    l->setStyleSheet(QStringLiteral("color: %1;").arg(color::Red.name()));
}

static QLabel* Heading(const QString& text, QWidget* parent)
{
    QLabel* l = new QLabel(text, parent);
    l->setFont(MonoFont(15, true, 3.0));
    l->setTextFormat(Qt::PlainText);
    return l;
}

static QTableWidgetItem* Cell(const QString& text, bool right = false)
{
    QTableWidgetItem* item = new QTableWidgetItem(text);
    item->setFlags(Qt::ItemIsSelectable | Qt::ItemIsEnabled);
    if (right) item->setTextAlignment(Qt::AlignRight | Qt::AlignVCenter);
    return item;
}

static QTableWidget* MakeTable(const QStringList& headers, QWidget* parent)
{
    QTableWidget* t = new QTableWidget(parent);
    t->setColumnCount(headers.size());
    t->setHorizontalHeaderLabels(headers);
    t->verticalHeader()->setVisible(false);
    t->setSelectionBehavior(QAbstractItemView::SelectRows);
    t->setSelectionMode(QAbstractItemView::SingleSelection);
    t->setEditTriggers(QAbstractItemView::NoEditTriggers);
    t->setFont(MonoFont(13, true));
    t->horizontalHeader()->setFont(MonoFont(13, true));
    t->setAlternatingRowColors(true);
    return t;
}

// On a phone every message sits in the middle of the screen inside the frame
// of the app, half the screen high, with OK centred below the text. A long
// text keeps its letter size and scrolls in its box.
static void ShowPopup(QWidget* parent, const QString& text)
{
    QDialog d(parent);
    d.setWindowTitle(QStringLiteral("MONEU"));
    d.setModal(true);
    d.setProperty("miPopup", true);
    // The message covers the page with the plain background of the app, so
    // no button of the page shows at its edge.
    QVBoxLayout* page = new QVBoxLayout(&d);
    page->setContentsMargins(0, 0, 0, 0);
    PaperWidget* paper = new PaperWidget(&d);
    page->addWidget(paper);
    QVBoxLayout* outer = new QVBoxLayout(paper);
    outer->setContentsMargins(0, 0, 0, 0);
    QWidget* card = new QWidget(paper);
    card->setObjectName(QStringLiteral("miPopupCard"));
    outer->addStretch(1);
    outer->addWidget(card, 0, Qt::AlignHCenter);
    outer->addStretch(1);
    QVBoxLayout* v = new QVBoxLayout(card);
    const int margin = Px(14);
    v->setContentsMargins(margin, margin, margin, margin);
    v->setSpacing(margin);

    QFrame* box = new QFrame(card);
    box->setObjectName(QStringLiteral("miPopupBox"));
    box->setStyleSheet(QStringLiteral(
        "QFrame#miPopupBox { border: 2px solid #C9A13B; border-radius: %1px;"
        " background: qlineargradient(x1:0, y1:0, x2:0, y2:1, stop:0 #2A2D40, stop:1 #23263A); }")
        .arg(Px(10)));
    QVBoxLayout* bv = new QVBoxLayout(box);
    const int pad = Px(14);
    bv->setContentsMargins(pad, pad, pad, pad);

    QScrollArea* scroll = new QScrollArea(box);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setWidgetResizable(true);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    scroll->setStyleSheet(QStringLiteral(
        "QScrollArea, QScrollArea > QWidget, QScrollArea > QWidget > QWidget"
        " { background: transparent; border: none; }"
        "QScrollBar:vertical { width: %1px; background: transparent; margin: 0; }"
        "QScrollBar::handle:vertical { background: #E9C46A; border-radius: %2px;"
        " min-height: %3px; }"
        "QScrollBar::add-line:vertical, QScrollBar::sub-line:vertical { height: 0; }"
        "QScrollBar::add-page:vertical, QScrollBar::sub-page:vertical"
        " { background: transparent; }").arg(Px(6)).arg(Px(3)).arg(Px(40)));
    PhoneScrollGesture(scroll);
    QStringList lines = text.split(QLatin1Char('\n'));
    for (QString& line : lines) line = line.trimmed();
    QLabel* body = Label(Breakable(lines.join(QLatin1Char('\n'))), scroll, 16, true);
    body->setAlignment(Qt::AlignCenter);
    body->setStyleSheet(QStringLiteral("QLabel { color: white; background: transparent; }"));
    scroll->setWidget(body);
    bv->addWidget(scroll);
    v->addWidget(box, 1);

    QPushButton* ok = new QPushButton(Tr("OK"), card);
    ok->setDefault(true);
    ok->setMinimumSize(Px(160), Px(52));
    ok->setFont(MonoFont(16, true));
    ok->setStyleSheet(QStringLiteral(
        "QPushButton { color: white; border-radius: %1px; background: qlineargradient("
        "x1:0, y1:0, x2:0, y2:1, stop:0 #5CCB6E, stop:0.45 #239A3B, stop:1 #146C2A); }"
        "QPushButton:pressed { background: #10561F; }").arg(Px(12)));
    QObject::connect(ok, &QPushButton::clicked, &d, &QDialog::accept);
    QHBoxLayout* row = new QHBoxLayout();
    row->addStretch(1);
    row->addWidget(ok);
    row->addStretch(1);
    v->addLayout(row);

    d.exec();
}

void ShowText(QWidget* parent, const QString& title, const QString& text,
              bool error)
{
    if (PhoneLayout()) {
        ShowPopup(parent, PhoneMessage(text));
        return;
    }
    QMessageBox box(error ? QMessageBox::Critical : QMessageBox::Information,
                    title, TrMessage(text), QMessageBox::Ok, parent);
    box.setTextFormat(Qt::PlainText);
    box.setTextInteractionFlags(Qt::TextSelectableByMouse);
    QLabel* body = box.findChild<QLabel*>(QStringLiteral("qt_msgbox_label"));
    if (body) body->setFont(MonoFont(13, true));
    box.exec();
}

void ShowNotice(QWidget* parent, const QString& text)
{
    ShowPopup(parent, text);
}

QString FormatTime(qint64 secs)
{
    if (secs <= 0) return QString();
    const QDateTime t = QDateTime::fromSecsSinceEpoch(secs).toLocalTime();
    return DateLocale().toString(t, DateFormat());
}

PassphraseDialog::PassphraseDialog(Mode mode, const QString& title,
                                   const QString& prompt, QWidget* parent)
    : QDialog(parent)
    , mMode(mode)
    , mSecond(nullptr)
{
    setWindowTitle(title);
    setModal(true);
    setProperty("miPhoneCentered", true);
    QVBoxLayout* v = new QVBoxLayout(this);
    v->setContentsMargins(24, 22, 24, 18);
    v->setSpacing(10);
    v->addWidget(Heading(title.toUpper(), this));
    v->addWidget(Label(prompt, this));

    QFormLayout* f = new QFormLayout();
    mFirst = new QLineEdit(this);
    mFirst->setEchoMode(QLineEdit::Password);
    mFirst->setMinimumWidth(Px(400));
    f->addRow(Label(Tr("Passphrase"), this, 13, true), WithReveal(mFirst, this));
    if (mode == Create) {
        mSecond = new QLineEdit(this);
        mSecond->setEchoMode(QLineEdit::Password);
        f->addRow(Label(Tr("Repeat"), this, 13, true), WithReveal(mSecond, this));
    }
    v->addLayout(f);

    mProblem = Label(QString(), this, 13, true);
    MakeRed(mProblem);
    mProblem->hide();
    v->addWidget(mProblem);

    QDialogButtonBox* buttons =
        new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    v->addWidget(buttons);
    mFirst->setFocus();
}

PassphraseDialog::~PassphraseDialog()
{
    mFirst->clear();
    if (mSecond) mSecond->clear();
}

QString PassphraseDialog::Passphrase() const
{
    return mFirst->text();
}

void PassphraseDialog::reject()
{
    ReleaseKeyboard(this);
    QDialog::reject();
}

void PassphraseDialog::accept()
{
    ReleaseKeyboard(this);
    if (mFirst->text().isEmpty()) {
        mProblem->setText(Tr("Enter the passphrase."));
        mProblem->show();
        mFirst->setFocus();
        return;
    }
    if (mMode == Create && mFirst->text().size() < 8) {
        mProblem->setText(Tr("Passphrase must be at least 8 characters"));
        mProblem->show();
        mFirst->setFocus();
        return;
    }
    if (mMode == Create) {
        for (const QChar c : mFirst->text()) {
            if (c.unicode() < 0x20 || c.unicode() > 0x7e) {
                mProblem->setText(Tr("The passphrase may use only English letters a-z "
                                     "and A-Z, digits and keyboard symbols."));
                mProblem->show();
                mFirst->setFocus();
                return;
            }
        }
    }
    if (mMode == Create && mFirst->text() != mSecond->text()) {
        mProblem->setText(Tr("The two passphrases are not the same."));
        mProblem->show();
        mSecond->clear();
        mSecond->setFocus();
        return;
    }
    QDialog::accept();
}

MnemonicDialog::MnemonicDialog(const QString& mnemonic, const QString& warning,
                               QWidget* parent)
    : QDialog(parent)
{
    setWindowTitle(Tr("Wallet created"));
    setModal(true);
    QVBoxLayout* v = new QVBoxLayout(this);
    v->setContentsMargins(24, 22, 24, 18);
    v->setSpacing(12);
    v->addWidget(Heading(Tr("RECOVERY WORDS"), this));

    QLabel* warn = Label(TrMessage(warning), this, 14, true);
    MakeRed(warn);
    v->addWidget(warn);

    QGridLayout* g = new QGridLayout();
    g->setHorizontalSpacing(26);
    g->setVerticalSpacing(6);
    const QString clean = mnemonic.simplified();
    const QStringList words = clean.isEmpty() ? QStringList()
                                              : clean.split(QLatin1Char(' '));
    const int columns = PhoneLayout() ? 2 : 3;
    const int rows = (words.size() + columns - 1) / columns;
    for (int i = 0; i < words.size(); ++i) {
        QLabel* w = Label(QStringLiteral("%1. %2").arg(i + 1, 2).arg(words[i]),
                          this, 15, true);
        w->setWordWrap(false);
        w->setTextInteractionFlags(Qt::TextSelectableByMouse);
        g->addWidget(w, rows > 0 ? i % rows : 0, rows > 0 ? i / rows : 0);
    }
    v->addLayout(g);

    QCheckBox* done = new QCheckBox(
        PhoneLayout() ? Tr("I wrote these words on paper")
                      : Tr("I have written these words down on paper"), this);
    done->setFont(MonoFont(13, true));
    if (PhoneLayout()) {
        done->setFont(MonoFont(17, true));
        done->setMinimumHeight(Px(60));
        done->setStyleSheet(QStringLiteral(
            "QCheckBox { spacing: %1px; }"
            "QCheckBox::indicator { width: %2px; height: %2px; }")
            .arg(Px(16)).arg(Px(36)));
        // A gold frame, so the empty box is plain to see on the dark page.
        QPalette pal = done->palette();
        pal.setColor(QPalette::Window, QColor(0xE8, 0xC2, 0x4A));
        pal.setColor(QPalette::Base, QColor(0x2A, 0x2C, 0x40));
        done->setPalette(pal);
    }
    v->addWidget(done);

    QDialogButtonBox* buttons = new QDialogButtonBox(QDialogButtonBox::Ok, this);
    QPushButton* ok = buttons->button(QDialogButtonBox::Ok);
    ok->setEnabled(false);
    connect(done, &QCheckBox::toggled, ok, &QPushButton::setEnabled);
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    v->addWidget(buttons);
}

AddressDialog::AddressDialog(const QString& address, QWidget* parent)
    : QDialog(parent)
{
    setWindowTitle(Tr("New address"));
    setModal(true);
    QVBoxLayout* v = new QVBoxLayout(this);
    v->setContentsMargins(24, 22, 24, 18);
    v->setSpacing(12);
    v->addWidget(Heading(Tr("NEW ADDRESS"), this));
    if (PhoneLayout()) {
        // The whole address in two lines, so it can be read and checked.
        const int half = (address.size() + 1) / 2;
        QLabel* shown = new QLabel(address.left(half) + QLatin1Char('\n') + address.mid(half),
                                   this);
        shown->setTextFormat(Qt::PlainText);
        shown->setFont(DigitFont(15, true));
        shown->setAlignment(Qt::AlignCenter);
        shown->setStyleSheet(QStringLiteral(
            "QLabel { color: #F5F5F7; background: #2A2C40; border: 2px solid #C9A633;"
            " border-radius: %1px; padding: %2px; }").arg(Px(6)).arg(Px(10)));
        v->addWidget(shown);
    } else {
        QLineEdit* field = new QLineEdit(address, this);
        field->setReadOnly(true);
        field->setFont(DigitFont(15, true));
        field->setMinimumWidth(Px(700));
        v->addWidget(field);
    }

    QDialogButtonBox* buttons = new QDialogButtonBox(QDialogButtonBox::Close, this);
    QPushButton* copy = buttons->addButton(Tr("Copy"),
                                           QDialogButtonBox::ActionRole);
    connect(copy, &QPushButton::clicked, this, [address]() {
        QApplication::clipboard()->setText(address);
    });
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    v->addWidget(buttons);
}

AddressesDialog::AddressesDialog(const QVariantList& rows, QWidget* parent)
    : QDialog(parent)
{
    setWindowTitle(Tr("Addresses"));
    setModal(true);
    resize(Px(1180), Px(560));
    QVBoxLayout* v = new QVBoxLayout(this);
    v->setContentsMargins(24, 22, 24, 18);
    v->setSpacing(12);
    v->addWidget(Heading(Tr("ADDRESSES"), this));

    mTable = MakeTable(QStringList() << Tr("Address")
                                     << Tr("Type")
                                     << Tr("Spendable")
                                     << Tr("Immature"), this);
    mTable->setRowCount(rows.size());
    int r = 0;
    for (int pass = 0; pass < 2; ++pass) {
        for (const QVariant& item : rows) {
            const QVariantMap row = item.toMap();
            const bool change = row.value(QStringLiteral("change")).toBool();
            if ((pass == 0) == change) continue;
            const bool known = row.value(QStringLiteral("known")).toBool();
            mTable->setItem(r, 0, Cell(row.value(QStringLiteral("address")).toString()));
            mTable->setItem(r, 1, Cell(change ? Tr("change")
                                              : Tr("receive")));
            mTable->setItem(r, 2, Cell(known ? FormatAmount(row.value(
                                           QStringLiteral("spendable")).toLongLong())
                                             : QStringLiteral("—"), true));
            mTable->setItem(r, 3, Cell(known ? FormatAmount(row.value(
                                           QStringLiteral("immature")).toLongLong())
                                             : QStringLiteral("—"), true));
            ++r;
        }
    }
    mTable->resizeColumnsToContents();
    mTable->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Stretch);
    v->addWidget(mTable);

    QDialogButtonBox* buttons = new QDialogButtonBox(QDialogButtonBox::Close, this);
    QPushButton* copy = buttons->addButton(Tr("Copy address"),
                                           QDialogButtonBox::ActionRole);
    connect(copy, &QPushButton::clicked, this, [this]() {
        const int row = mTable->currentRow();
        if (row < 0 || !mTable->item(row, 0)) return;
        QApplication::clipboard()->setText(mTable->item(row, 0)->text());
    });
    connect(mTable, &QTableWidget::cellDoubleClicked, this, [this](int row, int) {
        if (mTable->item(row, 0))
            QApplication::clipboard()->setText(mTable->item(row, 0)->text());
    });
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    v->addWidget(buttons);
}

SendDialog::SendDialog(qint64 spendable, bool spendableKnown, QWidget* parent)
    : QDialog(parent)
{
    setWindowTitle(Tr("Send"));
    setModal(true);
    QVBoxLayout* v = new QVBoxLayout(this);
    v->setContentsMargins(24, 22, 24, 18);
    v->setSpacing(12);
    v->addWidget(Heading(Tr("SEND"), this));
    v->addWidget(Label(Tr("Spendable: %1")
                           .arg(spendableKnown ? FormatAmount(spendable) +
                                                     QStringLiteral(" MONEU")
                                               : QStringLiteral("—")),
                       this, 13, true));

    QFormLayout* f = new QFormLayout();
    mAddress = new QLineEdit(this);
    mAddress->setMinimumWidth(Px(700));
    mAddress->setFont(DigitFont(14, true));
    if (PhoneLayout()) {
        mAddress->setPlaceholderText(Tr("Tap to paste address"));
        mAddress->installEventFilter(new TapToPaste(mAddress));
    }
    mAmount = new QLineEdit(this);
    mAmount->setPlaceholderText(QStringLiteral("0.00000000"));
    mAmount->setFont(DigitFont(14, true));
    mMessage = new QLineEdit(this);
    mMessage->setPlaceholderText(Tr("optional, up to 300 bytes"));
    mMessage->setFont(MonoFont(14, true));
    f->addRow(Label(Tr("Pay to"), this, 13, true), mAddress);
    f->addRow(Label(Tr("Amount (MONEU)"), this, 13, true), mAmount);
    f->addRow(Label(Tr("Message"), this, 13, true), mMessage);
    v->addLayout(f);

    mProblem = Label(QString(), this, 13, true);
    MakeRed(mProblem);
    mProblem->hide();
    v->addWidget(mProblem);

    QDialogButtonBox* buttons =
        new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    buttons->button(QDialogButtonBox::Ok)->setText(Tr("Send"));
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    v->addWidget(buttons);
    mAddress->setFocus();
}

QString SendDialog::Address() const { return mAddress->text().trimmed(); }
QString SendDialog::Amount() const { return mAmount->text().trimmed(); }
QString SendDialog::Message() const { return mMessage->text(); }

void SendDialog::accept()
{
    if (Address().isEmpty()) {
        mProblem->setText(Tr("Enter the address to pay to."));
        mProblem->show();
        mAddress->setFocus();
        return;
    }
    if (Amount().isEmpty()) {
        mProblem->setText(Tr("Enter the amount."));
        mProblem->show();
        mAmount->setFocus();
        return;
    }
    // The phone shows no "error:" in front of a problem.
    auto problem = [this](const QString& text) {
        mProblem->setText(PhoneLayout() ? PhoneMessage(text) : text);
        mProblem->show();
    };
    int64_t units = 0;
    std::string why;
    if (!ParseAmountText(Amount().toStdString(), units, why)) {
        problem(Tr("error: ") + Tr("Invalid amount: %1")
                    .arg(TrMessage(QString::fromStdString(why))));
        mAmount->setFocus();
        return;
    }
    if (units <= 0) {
        problem(Tr("error: ") + Tr("Amount must be positive"));
        mAmount->setFocus();
        return;
    }
    const int bytes = Message().toUtf8().size();
    if (bytes > 300) {
        problem(Tr("error: ") + Tr("message is %1 bytes; the limit is 300").arg(bytes));
        mMessage->setFocus();
        return;
    }
    ReleaseKeyboard(this);
    QDialog::accept();
}

void SendDialog::reject()
{
    ReleaseKeyboard(this);
    QDialog::reject();
}

ConfirmSendDialog::ConfirmSendDialog(const QString& address,
                                     const QString& amount, int messageBytes,
                                     QWidget* parent)
    : QDialog(parent)
    , mTimer(new QTimer(this))
    , mLeft(3)
{
    setWindowTitle(Tr("Confirm send"));
    setModal(true);
    QVBoxLayout* v = new QVBoxLayout(this);
    v->setContentsMargins(24, 22, 24, 18);
    v->setSpacing(12);
    v->addWidget(Heading(Tr("CONFIRM SEND"), this));

    int64_t units = 0;
    std::string why;
    ParseAmountText(amount.toStdString(), units, why);
    const size_t message = messageBytes > 0 ? static_cast<size_t>(messageBytes) : 0;
    const int64_t fee = EstimateFeeUnits(1, 2, message);
    const int64_t extra = EstimateFeeUnits(2, 2, message) - fee;

    v->addWidget(Label(FormatAmount(units) + QStringLiteral(" MONEU"), this, 22, true));
    v->addWidget(Label(Tr("to"), this, 13));
    QLabel* to = Label(address, this, 15, true);
    to->setTextInteractionFlags(Qt::TextSelectableByMouse);
    v->addWidget(to);

    QFormLayout* f = new QFormLayout();
    f->addRow(Label(Tr("Recipient gets"), this, 13, true),
              Label(FormatAmount(units) + QStringLiteral(" MONEU"), this, 13, true));
    f->addRow(Label(Tr("Fee"), this, 13, true),
              Label(Tr("about %1 MONEU").arg(FormatAmount(fee)), this, 13, true));
    f->addRow(Label(Tr("Total paid"), this, 13, true),
              Label(Tr("about %1 MONEU").arg(FormatAmount(units + fee)), this, 13, true));
    v->addLayout(f);
    v->addWidget(Label(Tr("The node sets the exact fee from the size of "
                          "the transaction. If it has to combine several "
                          "coins, each one adds about %1 MONEU. The rest "
                          "of the coins comes back to a new address of "
                          "your wallet.").arg(FormatAmount(extra)),
                       this, 12));

    QDialogButtonBox* buttons = new QDialogButtonBox(QDialogButtonBox::Cancel, this);
    mYes = buttons->addButton(Tr("Send (%1)").arg(3),
                              QDialogButtonBox::AcceptRole);
    mYes->setEnabled(false);
    buttons->button(QDialogButtonBox::Cancel)->setDefault(true);
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    v->addWidget(buttons);

    connect(mTimer, &QTimer::timeout, this, &ConfirmSendDialog::Tick);
    mTimer->start(1000);
}

void ConfirmSendDialog::Tick()
{
    --mLeft;
    if (mLeft <= 0) {
        mTimer->stop();
        mYes->setText(Tr("Send"));
        mYes->setEnabled(true);
        return;
    }
    mYes->setText(Tr("Send (%1)").arg(mLeft));
}

QString RecordType(const TxRecord& r)
{
    if (r.coinbase) return Tr("Mining reward");
    if (r.toSelf) return Tr("To yourself");
    if (r.fee >= 0) return Tr("Sent");
    return r.amount >= 0 ? Tr("Received") : Tr("Sent");
}

bool RecordIncoming(const TxRecord& r)
{
    return r.fee < 0 && r.amount >= 0;
}

QString RecordAmountText(const TxRecord& r)
{
    if (r.fee >= 0) {
        if (r.toSelf) return FormatAmount(r.sent);
        return FormatSignedAmount(-r.sent);
    }
    return FormatSignedAmount(r.amount);
}

static QString RecordStatus(const TxRecord& r, qint64 tip)
{
    if (r.pending || r.height < 0) return Tr("Pending");
    const qint64 confirmations = tip >= r.height ? tip - r.height + 1 : 0;
    if (r.coinbase) {
        const qint64 mature = r.height +
            static_cast<qint64>(::NetParams::COINBASE_MATURITY);
        if (tip < mature)
            return Tr("Immature, spendable at height %1")
                .arg(GroupDigits(mature));
    }
    return TrCount(confirmations, "%1 confirmation", "%1 confirmations")
        .arg(GroupDigits(confirmations));
}

TxDetailsDialog::TxDetailsDialog(const TxRecord& r, qint64 tip, QWidget* parent)
    : QDialog(parent)
{
    setWindowTitle(Tr("Transaction"));
    setModal(true);
    QVBoxLayout* v = new QVBoxLayout(this);
    v->setContentsMargins(24, 22, 24, 18);
    v->setSpacing(10);
    v->addWidget(Heading(Tr("TRANSACTION"), this));

    QFormLayout* f = new QFormLayout();
    f->addRow(Label(Tr("Type"), this, 13, true),
              Label(RecordType(r), this));
    const QString unit = QStringLiteral(" MONEU");
    if (r.fee >= 0) {
        f->addRow(Label(r.toSelf ? Tr("Amount moved")
                                 : Tr("Amount sent"), this, 13, true),
                  Label(FormatAmount(r.sent) + unit, this));
        f->addRow(Label(Tr("Fee"), this, 13, true),
                  Label(FormatAmount(r.fee) + unit, this));
        if (!r.toSelf)
            f->addRow(Label(Tr("Total paid"), this, 13, true),
                      Label(FormatAmount(r.sent + r.fee) + unit, this));
        if (r.change > 0)
            f->addRow(Label(Tr("Change back to you"), this, 13, true),
                      Label(FormatAmount(r.change) + unit, this));
        f->addRow(Label(Tr("Balance change"), this, 13, true),
                  Label(FormatSignedAmount(r.amount) + unit, this));
    } else {
        f->addRow(Label(Tr("Amount"), this, 13, true),
                  Label(FormatSignedAmount(r.amount) + unit, this));
    }
    if (!r.from.isEmpty() && r.fee < 0) {
        QLabel* from = Label(r.from, this);
        from->setFont(DigitFont(14, true));
        from->setTextInteractionFlags(Qt::TextSelectableByMouse);
        f->addRow(Label(Tr("From"), this, 13, true), from);
    }
    QLabel* address = Label(r.address, this);
    address->setFont(DigitFont(14, true));
    address->setTextInteractionFlags(Qt::TextSelectableByMouse);
    f->addRow(Label(Tr("To"), this, 13, true), address);
    f->addRow(Label(Tr("Date"), this, 13, true),
              Label(FormatTime(r.time), this));
    f->addRow(Label(Tr("Status"), this, 13, true),
              Label(RecordStatus(r, tip), this));
    if (r.height >= 0 && !r.pending)
        f->addRow(Label(Tr("Block height"), this, 13, true),
                  Label(GroupDigits(r.height), this));
    QLabel* txid = Label(r.txid, this, 13);
    txid->setTextInteractionFlags(Qt::TextSelectableByMouse);
    f->addRow(Label(Tr("Transaction id"), this, 13, true), txid);
    v->addLayout(f);

    QDialogButtonBox* buttons = new QDialogButtonBox(QDialogButtonBox::Close, this);
    QPushButton* copy = buttons->addButton(Tr("Copy id"),
                                           QDialogButtonBox::ActionRole);
    const QString id = r.txid;
    connect(copy, &QPushButton::clicked, this, [id]() {
        QApplication::clipboard()->setText(id);
    });
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    v->addWidget(buttons);
    setMinimumWidth(Px(980));
}

HistoryDialog::HistoryDialog(const QVector<TxRecord>& records, qint64 tip,
                             QWidget* parent)
    : QDialog(parent)
    , mRecords(records)
    , mTip(tip)
{
    setWindowTitle(Tr("History"));
    setModal(true);
    resize(Px(1500), Px(680));
    QVBoxLayout* v = new QVBoxLayout(this);
    v->setContentsMargins(24, 22, 24, 18);
    v->setSpacing(12);
    v->addWidget(Heading(Tr("HISTORY"), this));

    QTableWidget* t = MakeTable(QStringList() << Tr("Date")
                                              << Tr("Type")
                                              << Tr("Address")
                                              << Tr("Amount")
                                              << Tr("Fee")
                                              << Tr("Status"), this);
    t->setRowCount(records.size());
    for (int i = 0; i < records.size(); ++i) {
        const TxRecord& r = records[i];
        t->setItem(i, 0, Cell(FormatTime(r.time)));
        t->setItem(i, 1, Cell(RecordType(r)));
        t->setItem(i, 2, Cell(RecordIncoming(r) && !r.from.isEmpty()
                                  ? Tr("from %1").arg(r.from)
                                  : Tr("to %1").arg(r.address)));
        QTableWidgetItem* amount = Cell(RecordAmountText(r), true);
        amount->setForeground(RecordIncoming(r) ? color::GreenText : color::OutText);
        t->setItem(i, 3, amount);
        t->setItem(i, 4, Cell(r.fee >= 0 ? FormatAmount(r.fee) : QString(), true));
        t->setItem(i, 5, Cell(RecordStatus(r, tip)));
    }
    t->resizeColumnsToContents();
    t->horizontalHeader()->setSectionResizeMode(2, QHeaderView::Stretch);
    connect(t, &QTableWidget::cellDoubleClicked, this, [this](int row, int) {
        if (row < 0 || row >= mRecords.size()) return;
        TxDetailsDialog d(mRecords[row], mTip, this);
        d.exec();
    });
    v->addWidget(t);
    v->addWidget(Label(Tr("Double-click a row for details."), this, 12));

    QDialogButtonBox* buttons = new QDialogButtonBox(QDialogButtonBox::Close, this);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    v->addWidget(buttons);
}

static QString Bytes(qlonglong n)
{
    if (n < 1024) return Tr("%1 B").arg(n);
    if (n < 1024 * 1024) return Tr("%1 KB").arg(n / 1024.0, 0, 'f', 1);
    if (n < 1024LL * 1024 * 1024)
        return Tr("%1 MB").arg(n / (1024.0 * 1024.0), 0, 'f', 1);
    return Tr("%1 GB").arg(n / (1024.0 * 1024.0 * 1024.0), 0, 'f', 2);
}

NetworkDialog::NetworkDialog(const QVariantMap& d, QWidget* parent)
    : QDialog(parent)
{
    setWindowTitle(Tr("Network"));
    setModal(true);
    resize(Px(1180), Px(580));
    QVBoxLayout* v = new QVBoxLayout(this);
    v->setContentsMargins(24, 22, 24, 18);
    v->setSpacing(12);
    v->addWidget(Heading(Tr("NETWORK"), this));

    QFormLayout* f = new QFormLayout();
    f->addRow(Label(Tr("Node"), this, 13, true),
              Label(d.value(QStringLiteral("subversion")).toString(), this));
    f->addRow(Label(Tr("Port"), this, 13, true),
              Label(QString::number(d.value(QStringLiteral("localport")).toLongLong()),
                    this));
    f->addRow(Label(Tr("Connections"), this, 13, true),
              Label(Tr("%1 out, %2 in")
                        .arg(d.value(QStringLiteral("outbound")).toLongLong())
                        .arg(d.value(QStringLiteral("inbound")).toLongLong()), this));
    f->addRow(Label(Tr("Received / sent"), this, 13, true),
              Label(Bytes(d.value(QStringLiteral("recv")).toLongLong()) +
                        QStringLiteral(" / ") +
                        Bytes(d.value(QStringLiteral("sent")).toLongLong()), this));
    v->addLayout(f);

    const QVariantList peers = d.value(QStringLiteral("peers")).toList();
    QTableWidget* t = MakeTable(QStringList() << Tr("Peer")
                                              << Tr("Direction")
                                              << Tr("Version")
                                              << Tr("Height")
                                              << Tr("Ping"), this);
    t->setRowCount(peers.size());
    for (int i = 0; i < peers.size(); ++i) {
        const QVariantMap p = peers[i].toMap();
        t->setItem(i, 0, Cell(p.value(QStringLiteral("addr")).toString()));
        t->setItem(i, 1, Cell(p.value(QStringLiteral("inbound")).toBool()
                                  ? Tr("in") : Tr("out")));
        t->setItem(i, 2, Cell(p.value(QStringLiteral("subver")).toString()));
        t->setItem(i, 3, Cell(GroupDigits(p.value(QStringLiteral("height")).toLongLong()),
                              true));
        const double ping = p.value(QStringLiteral("ping")).toDouble();
        t->setItem(i, 4, Cell(ping > 0.0 ? Tr("%1 ms")
                                               .arg(qRound(ping * 1000.0))
                                         : QStringLiteral("—"), true));
    }
    t->resizeColumnsToContents();
    t->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Stretch);
    v->addWidget(t);

    QDialogButtonBox* buttons = new QDialogButtonBox(QDialogButtonBox::Close, this);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    v->addWidget(buttons);
}

SettingsDialog::SettingsDialog(int threads, const QString& dataDir,
                               bool embedded, QWidget* parent)
    : QDialog(parent)
{
    setWindowTitle(Tr("Settings"));
    setModal(true);
    QVBoxLayout* v = new QVBoxLayout(this);
    v->setContentsMargins(24, 22, 24, 18);
    v->setSpacing(12);
    v->addWidget(Heading(Tr("SETTINGS"), this));

    QFormLayout* f = new QFormLayout();
    mThreads = new QSpinBox(this);
    if (PhoneLayout()) {
        const int most = qMax(1, QThread::idealThreadCount());
        mThreads->setRange(1, most);
        mThreads->setValue(qBound(1, threads, most));
        mThreads->setFont(DigitFont(18, true));
        mThreads->setMinimumHeight(Px(56));
        mThreads->setButtonSymbols(QAbstractSpinBox::NoButtons);
        mThreads->setAlignment(Qt::AlignCenter);
        const QString step = QStringLiteral("QPushButton { min-width: %1px; min-height: %2px;"
                                            " padding: 0px; border-radius: %3px; }")
                                 .arg(qMax(0, Px(56) - 4))
                                 .arg(qMax(0, Px(56) - 4))
                                 .arg(Px(12));
        QPushButton* less = new QPushButton(QString(QChar(0x2212)), this);
        QPushButton* more = new QPushButton(QStringLiteral("+"), this);
        for (QPushButton* b : {less, more}) {
            b->setFont(DigitFont(24, true));
            b->setAutoDefault(false);
            b->setStyleSheet(step);
        }
        connect(less, &QPushButton::clicked, mThreads, &QSpinBox::stepDown);
        connect(more, &QPushButton::clicked, mThreads, &QSpinBox::stepUp);
        QHBoxLayout* row = new QHBoxLayout();
        row->setSpacing(Px(16));
        row->addWidget(less);
        row->addWidget(mThreads, 1);
        row->addWidget(more);
        f->addRow(Label(Tr("Mining threads"), this, 13, true), row);
        f->addRow(Label(TrCount(most,
                                "This phone has %1 thread. More threads mine "
                                "faster and use more battery.",
                                "This phone has %1 threads. More threads mine "
                                "faster and use more battery.")
                            .arg(most),
                        this, 12, false));
    } else {
        mThreads->setRange(1, 32);
        mThreads->setValue(threads);
        mThreads->setFont(MonoFont(14, true));
        f->addRow(Label(Tr("CPU threads when there is no graphics card"),
                        this, 13, true), mThreads);
    }
    QLabel* dir = Label(dataDir, this);
    dir->setTextInteractionFlags(Qt::TextSelectableByMouse);
    f->addRow(Label(Tr("Data directory"), this, 13, true), dir);
    f->addRow(Label(Tr("Node"), this, 13, true),
              Label(embedded ? Tr("runs inside MI")
                             : Tr("already running, MI is connected to it"),
                    this));
    f->addRow(Label(Tr("Version"), this, 13, true),
              Label(QStringLiteral("MONEU Interface (MI) " MI_VERSION), this));
    v->addLayout(f);

    QDialogButtonBox* buttons =
        new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    v->addWidget(buttons);
}

int SettingsDialog::Threads() const
{
    return mThreads->value();
}

void SettingsDialog::accept()
{
    ReleaseKeyboard(this);
    QDialog::accept();
}

void SettingsDialog::reject()
{
    ReleaseKeyboard(this);
    QDialog::reject();
}

BusyDialog::BusyDialog(const QString& text, QWidget* parent)
    : QDialog(parent, Qt::Dialog | Qt::CustomizeWindowHint | Qt::WindowTitleHint)
    , mDone(false)
{
    setWindowTitle(QStringLiteral("MONEU"));
    setModal(true);
    QVBoxLayout* v = new QVBoxLayout(this);
    v->setContentsMargins(26, 22, 26, 22);
    v->setSpacing(12);
    mText = Label(text, this, 14, true);
    mText->setWordWrap(false);
    mText->setMinimumWidth(Px(580));
    v->addWidget(mText);
    mBar = new QProgressBar(this);
    mBar->setRange(0, 0);
    mBar->setTextVisible(false);
    v->addWidget(mBar);
    mCount = Label(QString(), this, 13, true);
    mCount->hide();
    v->addWidget(mCount);
}

void BusyDialog::SetText(const QString& text)
{
    mText->setText(text);
}

void BusyDialog::SetProgress(qint64 value, qint64 maximum)
{
    if (maximum <= 0) return;
    mBar->setRange(0, 1000);
    mBar->setValue(static_cast<int>((value * 1000) / maximum));
    mCount->setText(Tr("%1 / %2 MB")
                        .arg(value / (1024 * 1024))
                        .arg(maximum / (1024 * 1024)));
    mCount->show();
}

void BusyDialog::reject()
{
    if (mDone) QDialog::reject();
}

void BusyDialog::Finish()
{
    mDone = true;
    QDialog::accept();
}

void BusyDialog::closeEvent(QCloseEvent* event)
{
    if (!mDone) {
        event->ignore();
        return;
    }
    QDialog::closeEvent(event);
}

ShutdownWindow::ShutdownWindow(QWidget* parent)
    : QWidget(parent, Qt::Window | Qt::CustomizeWindowHint | Qt::WindowTitleHint)
{
    setWindowTitle(QStringLiteral("MONEU"));
    QVBoxLayout* v = new QVBoxLayout(this);
    v->setContentsMargins(30, 26, 30, 26);
    v->addWidget(Label(Tr("MONEU is shutting down...\n\n"
                          "Do not shut down the computer until "
                          "this window disappears."), this, 14, true));
    setMinimumWidth(Px(580));
}

void ShutdownWindow::closeEvent(QCloseEvent* event)
{
    event->ignore();
}

} // namespace mi
