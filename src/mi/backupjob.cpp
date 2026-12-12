// Copyright (c) 2025-2026 natusor (MONEU)
// Distributed under the MIT software license

#include "backupjob.h"
#include "milang.h"
#include "miutil.h"

extern "C" {
#include "crypto/memzero.h"
#include "crypto/sha2.h"
}

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QStandardPaths>

#ifdef Q_OS_ANDROID
#include <QCoreApplication>
#include <QJniEnvironment>
#include <QJniObject>
#endif

#ifdef Q_OS_UNIX
#include <unistd.h>
#endif

#include <cstring>

namespace mi {

static const char    COPY_MAGIC[8]    = {'M', 'O', 'N', 'E', 'U', 'B', 'A', 'K'};
static const quint32 COPY_VERSION     = 1;
static const quint32 COPY_ENTRIES     = 2;
static const qint64  HEAD_BYTES       = 16;
static const qint64  HASH_BYTES       = 32;
static const quint32 MAX_NAME_BYTES   = 32;
static const qint64  CHUNK_BYTES      = 1 << 20;
static const qint64  MAX_WALLET_BYTES = 256LL << 20;
static const qint64  MAX_NOISE_BYTES  = 64LL << 20;
static const char    WALLET_NAME[]    = "wallet.dat";
static const char    NOISE_NAME[]     = "noise.dat";
// The first bytes the node writes: WalletManager file versions 4 and 5,
// and the NoiseStore magic.
static const quint32 WALLET_VERSION_NEW = 5;
static const quint32 WALLET_VERSION_OLD = 4;
static const char    NOISE_MAGIC[4]   = {'M', 'N', 'Z', '2'};

class Sha256 {
public:
    Sha256() { sha256_Init(&mCtx); }
    ~Sha256() { memzero(&mCtx, sizeof(mCtx)); }

    void Add(const char* data, qint64 len)
    {
        sha256_Update(&mCtx, reinterpret_cast<const uint8_t*>(data), static_cast<size_t>(len));
    }

    QByteArray Done()
    {
        uint8_t digest[SHA256_DIGEST_LENGTH];
        sha256_Final(&mCtx, digest);
        const QByteArray out(reinterpret_cast<const char*>(digest), SHA256_DIGEST_LENGTH);
        memzero(digest, sizeof(digest));
        return out;
    }

private:
    SHA256_CTX mCtx;
};

static void PutU32(QByteArray& b, quint32 v)
{
    for (int i = 0; i < 4; ++i) b.append(static_cast<char>((v >> (8 * i)) & 0xFF));
}

static void PutU64(QByteArray& b, quint64 v)
{
    for (int i = 0; i < 8; ++i) b.append(static_cast<char>((v >> (8 * i)) & 0xFF));
}

static quint32 GetU32(const char* p)
{
    quint32 v = 0;
    for (int i = 0; i < 4; ++i) v |= static_cast<quint32>(static_cast<uchar>(p[i])) << (8 * i);
    return v;
}

static quint64 GetU64(const char* p)
{
    quint64 v = 0;
    for (int i = 0; i < 8; ++i) v |= static_cast<quint64>(static_cast<uchar>(p[i])) << (8 * i);
    return v;
}

static void Wipe(QByteArray& b)
{
    if (!b.isEmpty()) memzero(b.data(), static_cast<size_t>(b.size()));
    b.clear();
}

static bool LooksLikeWallet(const QByteArray& head)
{
    if (head.size() < 4) return false;
    const quint32 version = GetU32(head.constData());
    return version == WALLET_VERSION_NEW || version == WALLET_VERSION_OLD;
}

static bool LooksLikeNoise(const QByteArray& head)
{
    return head.size() >= 4 && std::memcmp(head.constData(), NOISE_MAGIC, 4) == 0;
}

static bool ReadWhole(const QString& path, qint64 limit, QByteArray& out)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) return false;
    const qint64 size = f.size();
    if (size <= 0 || size > limit) return false;
    out = f.read(size);
    return out.size() == size;
}

static QByteArray EntryHead(const char* name, const QByteArray& content)
{
    QByteArray b;
    const quint32 nameLen = static_cast<quint32>(std::strlen(name));
    PutU32(b, nameLen);
    b.append(name, static_cast<int>(nameLen));
    PutU64(b, static_cast<quint64>(content.size()));
    Sha256 h;
    h.Add(content.constData(), content.size());
    b.append(h.Done());
    return b;
}

static void SyncToDisk(QFile& f)
{
    f.flush();
#ifdef Q_OS_UNIX
    if (f.handle() >= 0) ::fsync(f.handle());
#endif
}

#ifdef Q_OS_ANDROID
static QJniObject Resolver()
{
    QJniObject context = QNativeInterface::QAndroidApplication::context();
    if (!context.isValid()) return QJniObject();
    return context.callObjectMethod("getContentResolver",
                                    "()Landroid/content/ContentResolver;");
}

static QJniObject ParseUri(const QString& text)
{
    return QJniObject::callStaticObjectMethod(
        "android/net/Uri", "parse", "(Ljava/lang/String;)Landroid/net/Uri;",
        QJniObject::fromString(text).object<jstring>());
}

// Opens a content URI and hands over a plain file descriptor that the
// caller owns from then on.
static int OpenUriFd(const QJniObject& uri, const char* mode)
{
    QJniObject resolver = Resolver();
    if (!resolver.isValid() || !uri.isValid()) return -1;
    QJniObject pfd = resolver.callObjectMethod(
        "openFileDescriptor",
        "(Landroid/net/Uri;Ljava/lang/String;)Landroid/os/ParcelFileDescriptor;",
        uri.object(), QJniObject::fromString(QString::fromLatin1(mode)).object<jstring>());
    if (!pfd.isValid()) return -1;
    return pfd.callMethod<jint>("detachFd", "()I");
}

static void PutText(QJniObject& values, const char* key, const QString& value)
{
    values.callMethod<void>("put", "(Ljava/lang/String;Ljava/lang/String;)V",
                            QJniObject::fromString(QString::fromLatin1(key)).object<jstring>(),
                            QJniObject::fromString(value).object<jstring>());
}

static void PutInt(QJniObject& values, const char* key, int value)
{
    QJniObject boxed = QJniObject::callStaticObjectMethod(
        "java/lang/Integer", "valueOf", "(I)Ljava/lang/Integer;", static_cast<jint>(value));
    values.callMethod<void>("put", "(Ljava/lang/String;Ljava/lang/Integer;)V",
                            QJniObject::fromString(QString::fromLatin1(key)).object<jstring>(),
                            boxed.object());
}

// MediaStore.Downloads, Android 10 and later. The entry stays pending, and
// so invisible to other apps, until the copy has been written and checked.
static QJniObject InsertDownload(const QString& name)
{
    QJniObject resolver = Resolver();
    QJniObject collection = QJniObject::getStaticObjectField(
        "android/provider/MediaStore$Downloads", "EXTERNAL_CONTENT_URI",
        "Landroid/net/Uri;");
    if (!resolver.isValid() || !collection.isValid()) return QJniObject();
    QJniObject values("android/content/ContentValues");
    if (!values.isValid()) return QJniObject();
    PutText(values, "_display_name", name);
    PutText(values, "mime_type", QStringLiteral("application/octet-stream"));
    PutText(values, "relative_path", QStringLiteral("Download/MONEU"));
    PutInt(values, "is_pending", 1);
    return resolver.callObjectMethod(
        "insert", "(Landroid/net/Uri;Landroid/content/ContentValues;)Landroid/net/Uri;",
        collection.object(), values.object());
}

static bool PublishDownload(const QJniObject& uri)
{
    QJniObject resolver = Resolver();
    QJniObject values("android/content/ContentValues");
    if (!resolver.isValid() || !values.isValid()) return false;
    PutInt(values, "is_pending", 0);
    const jint rows = resolver.callMethod<jint>(
        "update",
        "(Landroid/net/Uri;Landroid/content/ContentValues;Ljava/lang/String;[Ljava/lang/String;)I",
        uri.object(), values.object(), static_cast<jstring>(nullptr),
        static_cast<jobjectArray>(nullptr));
    return rows == 1;
}

static void DeleteDownload(const QJniObject& uri)
{
    QJniObject resolver = Resolver();
    if (!resolver.isValid() || !uri.isValid()) return;
    resolver.callMethod<jint>(
        "delete", "(Landroid/net/Uri;Ljava/lang/String;[Ljava/lang/String;)I",
        uri.object(), static_cast<jstring>(nullptr), static_cast<jobjectArray>(nullptr));
}

static void DeleteDocument(const QJniObject& uri)
{
    QJniObject resolver = Resolver();
    if (!resolver.isValid() || !uri.isValid()) return;
    QJniObject::callStaticMethod<jboolean>(
        "android/provider/DocumentsContract", "deleteDocument",
        "(Landroid/content/ContentResolver;Landroid/net/Uri;)Z",
        resolver.object(), uri.object());
}

static QString DisplayName(const QJniObject& uri)
{
    QJniObject resolver = Resolver();
    if (!resolver.isValid() || !uri.isValid()) return QString();
    QJniEnvironment env;
    jclass stringClass = env.findClass("java/lang/String");
    if (!stringClass) return QString();
    QJniObject column = QJniObject::fromString(QStringLiteral("_display_name"));
    jobjectArray projection = env->NewObjectArray(1, stringClass, column.object<jstring>());
    if (!projection) {
        env.checkAndClearExceptions();
        return QString();
    }
    QJniObject cursor = resolver.callObjectMethod(
        "query",
        "(Landroid/net/Uri;[Ljava/lang/String;Ljava/lang/String;[Ljava/lang/String;"
        "Ljava/lang/String;)Landroid/database/Cursor;",
        uri.object(), projection, static_cast<jstring>(nullptr),
        static_cast<jobjectArray>(nullptr), static_cast<jstring>(nullptr));
    env->DeleteLocalRef(projection);
    if (!cursor.isValid()) return QString();
    QString name;
    if (cursor.callMethod<jboolean>("moveToFirst", "()Z"))
        name = cursor.callObjectMethod("getString", "(I)Ljava/lang/String;",
                                       static_cast<jint>(0)).toString();
    cursor.callMethod<void>("close", "()V");
    return name;
}

static bool OpenUri(QFile& f, const QJniObject& uri, const char* mode,
                    QIODevice::OpenMode openMode)
{
    const int fd = OpenUriFd(uri, mode);
    if (fd < 0) return false;
    if (f.open(fd, openMode, QFileDevice::AutoCloseHandle)) return true;
    ::close(fd);
    return false;
}
#endif

#ifndef Q_OS_ANDROID
static QString UniquePath(const QString& folder, const QString& name)
{
    QString path = folder + QLatin1Char('/') + name;
    const int dot = name.lastIndexOf(QLatin1Char('.'));
    const QString stem = dot > 0 ? name.left(dot) : name;
    const QString ext = dot > 0 ? name.mid(dot) : QString();
    for (int n = 2; QFile::exists(path) && n < 1000; ++n)
        path = folder + QLatin1Char('/') + stem + QStringLiteral("-%1").arg(n) + ext;
    return path;
}
#endif

BackupJob::BackupJob(const std::string& dataDir)
    : mDataDir(dataDir)
{
}

QString BackupJob::DefaultFolder()
{
#ifdef Q_OS_ANDROID
    return QStringLiteral("Download/MONEU");
#else
    QString downloads = QStandardPaths::writableLocation(QStandardPaths::DownloadLocation);
    if (downloads.isEmpty()) downloads = QDir::homePath();
    return downloads + QStringLiteral("/MONEU");
#endif
}

QString BackupJob::NewFileName()
{
    return QStringLiteral("moneu-backup-") +
           QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-dd-HHmmss")) +
           QStringLiteral(".moneu");
}

void BackupJob::Save(const QString& target)
{
    const QString saveError = Tr("The wallet copy could not be saved: %1");
    QByteArray wallet;
    QByteArray noise;
    auto fail = [&](const QString& why) {
        Wipe(wallet);
        Wipe(noise);
        Q_EMIT Finished(false, false, saveError.arg(why));
    };

    if (!ReadWhole(QString::fromStdString(WalletFilePathText(mDataDir)), MAX_WALLET_BYTES,
                   wallet)) {
        fail(Tr("the wallet file cannot be read"));
        return;
    }
    if (!ReadWhole(QString::fromStdString(NoiseFilePathText(mDataDir)), MAX_NOISE_BYTES,
                   noise)) {
        fail(Tr("the noise file cannot be read"));
        return;
    }
    if (!LooksLikeWallet(wallet) || !LooksLikeNoise(noise)) {
        fail(Tr("the wallet files are not in the expected format"));
        return;
    }

    QByteArray head(COPY_MAGIC, sizeof(COPY_MAGIC));
    PutU32(head, COPY_VERSION);
    PutU32(head, COPY_ENTRIES);
    const QByteArray walletHead = EntryHead(WALLET_NAME, wallet);
    const QByteArray noiseHead = EntryHead(NOISE_NAME, noise);
    const qint64 total = head.size() + walletHead.size() + wallet.size() +
                         noiseHead.size() + noise.size() + HASH_BYTES;

    QFile out;
    QString shown;
    QString path;
#ifdef Q_OS_ANDROID
    QJniObject uri;
    bool download = false;
#endif
    if (target.isEmpty()) {
#ifdef Q_OS_ANDROID
        shown = NewFileName();
        uri = InsertDownload(shown);
        if (!uri.isValid()) {
            fail(Tr("Download/MONEU cannot be written"));
            return;
        }
        download = true;
        if (!OpenUri(out, uri, "w", QIODevice::WriteOnly)) {
            DeleteDownload(uri);
            fail(Tr("Download/MONEU cannot be written"));
            return;
        }
#else
        const QString folder = DefaultFolder();
        if (!QDir().mkpath(folder)) {
            fail(Tr("%1 cannot be created").arg(QDir::toNativeSeparators(folder)));
            return;
        }
        path = UniquePath(folder, NewFileName());
        out.setFileName(path);
        if (!out.open(QIODevice::WriteOnly | QIODevice::NewOnly)) {
            fail(Tr("%1 cannot be written").arg(QDir::toNativeSeparators(path)));
            return;
        }
        out.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner);
        shown = QDir::toNativeSeparators(path);
#endif
    } else {
#ifdef Q_OS_ANDROID
        if (target.startsWith(QStringLiteral("content:"))) {
            uri = ParseUri(target);
            if (!OpenUri(out, uri, "wt", QIODevice::WriteOnly)) {
                fail(Tr("the chosen place cannot be written"));
                return;
            }
        }
#endif
        if (!out.isOpen()) {
            path = target;
            out.setFileName(path);
            if (!out.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
                fail(Tr("%1 cannot be written").arg(QDir::toNativeSeparators(path)));
                return;
            }
            shown = QDir::toNativeSeparators(path);
        }
    }

    auto removeCopy = [&]() {
        out.close();
#ifdef Q_OS_ANDROID
        if (uri.isValid()) {
            if (download)
                DeleteDownload(uri);
            else
                DeleteDocument(uri);
            return;
        }
#endif
        if (!path.isEmpty()) QFile::remove(path);
    };

    Q_EMIT Step(Tr("Saving the wallet copy\nDo NOT close the app"));
    Sha256 whole;
    qint64 done = 0;
    auto put = [&](const QByteArray& bytes, bool hashed) -> bool {
        const char* p = bytes.constData();
        qint64 left = bytes.size();
        while (left > 0) {
            const qint64 step = qMin(left, CHUNK_BYTES);
            if (out.write(p, step) != step) return false;
            if (hashed) whole.Add(p, step);
            p += step;
            left -= step;
            done += step;
            Q_EMIT Progress(done, total);
        }
        return true;
    };
    bool written = put(head, true) && put(walletHead, true) && put(wallet, true) &&
                   put(noiseHead, true) && put(noise, true);
    const QByteArray trailer = whole.Done();
    written = written && put(trailer, false);
    if (written) SyncToDisk(out);
    written = written && out.error() == QFileDevice::NoError;
    out.close();
    Wipe(wallet);
    Wipe(noise);
    if (!written) {
        removeCopy();
        fail(Tr("writing the copy failed. Check that the phone has free space."));
        return;
    }

    Q_EMIT Step(Tr("Checking the wallet copy\nDo NOT close the app"));
    Q_EMIT Progress(0, total);
    QFile back;
    bool opened = false;
#ifdef Q_OS_ANDROID
    if (uri.isValid()) opened = OpenUri(back, uri, "r", QIODevice::ReadOnly);
#endif
    if (!opened && !path.isEmpty()) {
        back.setFileName(path);
        opened = back.open(QIODevice::ReadOnly);
    }
    bool same = opened;
    if (same) {
        Sha256 check;
        QByteArray buf;
        qint64 left = total - HASH_BYTES;
        qint64 read = 0;
        while (same && left > 0) {
            buf = back.read(qMin(left, CHUNK_BYTES));
            if (buf.isEmpty()) {
                same = false;
                break;
            }
            check.Add(buf.constData(), buf.size());
            left -= buf.size();
            read += buf.size();
            Q_EMIT Progress(read, total);
        }
        const QByteArray stored = same ? back.read(HASH_BYTES) : QByteArray();
        same = same && stored == trailer && check.Done() == trailer && back.read(1).isEmpty();
        Q_EMIT Progress(total, total);
    }
    back.close();
    if (!same) {
        removeCopy();
        fail(Tr("the saved copy does not match the wallet, so it was removed. "
                "Check that the phone has free space."));
        return;
    }

#ifdef Q_OS_ANDROID
    if (uri.isValid()) {
        if (download && !PublishDownload(uri)) {
            removeCopy();
            fail(Tr("Download/MONEU cannot be written"));
            return;
        }
        const QString name = DisplayName(uri);
        if (!name.isEmpty()) shown = name;
        if (download) {
            Q_EMIT Finished(true, false,
                            Tr("The wallet copy is saved in Download/MONEU as\n%1").arg(shown));
            return;
        }
    }
#endif
    if (shown.isEmpty()) {
        Q_EMIT Finished(true, false, Tr("The wallet copy is saved."));
        return;
    }
    Q_EMIT Finished(true, false, Tr("The wallet copy is saved as\n%1").arg(shown));
}

void BackupJob::Restore(const QString& source)
{
    const QString notCopy = Tr("This file is not a MONEU wallet copy. Nothing was changed.");
    const QString damaged = Tr("The wallet copy is damaged. Nothing was changed.");
    const QString walletDir = QString::fromStdString(mDataDir) + QStringLiteral("/wallet");
    const QString walletPath = QString::fromStdString(WalletFilePathText(mDataDir));
    const QString noisePath = QString::fromStdString(NoiseFilePathText(mDataDir));
    const QString walletTemp = walletPath + QStringLiteral(".restore");
    const QString noiseTemp = noisePath + QStringLiteral(".restore");

    auto cleanup = [&]() {
        QFile::remove(walletTemp);
        QFile::remove(noiseTemp);
    };
    auto fail = [&](const QString& text) {
        cleanup();
        Q_EMIT Finished(false, false, text);
    };

    if (QFile::exists(walletPath) || QFile::exists(noisePath)) {
        Q_EMIT Finished(false, false,
                        Tr("A wallet already exists here. Nothing was changed."));
        return;
    }

    QFile in;
    bool opened = false;
#ifdef Q_OS_ANDROID
    if (source.startsWith(QStringLiteral("content:")))
        opened = OpenUri(in, ParseUri(source), "r", QIODevice::ReadOnly);
#endif
    if (!opened) {
        in.setFileName(source);
        opened = in.open(QIODevice::ReadOnly);
    }
    if (!opened) {
        Q_EMIT Finished(false, false,
                        Tr("The chosen file cannot be read. Nothing was changed."));
        return;
    }
    const qint64 total = in.size();

    Q_EMIT Step(Tr("Restoring the wallet\nDo NOT close the app"));
    Sha256 whole;
    qint64 done = 0;
    auto take = [&](qint64 len, QByteArray& out, bool hashed) -> bool {
        out = in.read(len);
        if (out.size() != len) return false;
        if (hashed) whole.Add(out.constData(), out.size());
        done += len;
        if (total > 0) Q_EMIT Progress(done, total);
        return true;
    };

    QByteArray head;
    if (!take(HEAD_BYTES, head, true) ||
        std::memcmp(head.constData(), COPY_MAGIC, sizeof(COPY_MAGIC)) != 0) {
        fail(notCopy);
        return;
    }
    if (GetU32(head.constData() + 8) != COPY_VERSION ||
        GetU32(head.constData() + 12) != COPY_ENTRIES) {
        fail(Tr("This wallet copy was made by a newer MONEU Wallet. "
                "Update the app first. Nothing was changed."));
        return;
    }

    if (!QDir().mkpath(walletDir)) {
        fail(Tr("The wallet could not be restored: %1 cannot be created. Nothing was changed.")
                 .arg(QDir::toNativeSeparators(walletDir)));
        return;
    }
    QFile::setPermissions(walletDir, QFileDevice::ReadOwner | QFileDevice::WriteOwner |
                                         QFileDevice::ExeOwner);
    cleanup();

    bool haveWallet = false;
    bool haveNoise = false;
    for (quint32 e = 0; e < COPY_ENTRIES; ++e) {
        QByteArray field;
        if (!take(4, field, true)) {
            fail(damaged);
            return;
        }
        const quint32 nameLen = GetU32(field.constData());
        QByteArray name;
        if (nameLen == 0 || nameLen > MAX_NAME_BYTES || !take(nameLen, name, true)) {
            fail(damaged);
            return;
        }
        const bool isWallet = name == QByteArray(WALLET_NAME);
        const bool isNoise = name == QByteArray(NOISE_NAME);
        if ((!isWallet && !isNoise) || (isWallet && haveWallet) || (isNoise && haveNoise)) {
            fail(damaged);
            return;
        }
        QByteArray sizeField;
        QByteArray expected;
        if (!take(8, sizeField, true) || !take(HASH_BYTES, expected, true)) {
            fail(damaged);
            return;
        }
        const quint64 size = GetU64(sizeField.constData());
        const quint64 limit = static_cast<quint64>(isWallet ? MAX_WALLET_BYTES : MAX_NOISE_BYTES);
        if (size < 4 || size > limit) {
            fail(damaged);
            return;
        }

        QFile part(isWallet ? walletTemp : noiseTemp);
        if (!part.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
            fail(Tr("The wallet could not be restored: %1 cannot be written. "
                    "Nothing was changed.").arg(QDir::toNativeSeparators(walletDir)));
            return;
        }
        part.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner);
        Sha256 entry;
        QByteArray first;
        qint64 left = static_cast<qint64>(size);
        bool good = true;
        while (left > 0) {
            QByteArray chunk;
            if (!take(qMin(left, CHUNK_BYTES), chunk, true)) {
                good = false;
                break;
            }
            if (first.isEmpty()) first = chunk.left(4);
            entry.Add(chunk.constData(), chunk.size());
            if (part.write(chunk) != chunk.size()) {
                part.close();
                fail(Tr("The wallet could not be restored. Check that the phone has free "
                        "space. Nothing was changed."));
                return;
            }
            left -= chunk.size();
        }
        if (good) SyncToDisk(part);
        good = good && part.error() == QFileDevice::NoError;
        part.close();
        if (!good || entry.Done() != expected) {
            fail(damaged);
            return;
        }
        if (isWallet ? !LooksLikeWallet(first) : !LooksLikeNoise(first)) {
            fail(notCopy);
            return;
        }
        if (isWallet) haveWallet = true;
        if (isNoise) haveNoise = true;
    }

    const QByteArray computed = whole.Done();
    QByteArray stored;
    if (!take(HASH_BYTES, stored, false) || stored != computed || !in.read(1).isEmpty()) {
        fail(damaged);
        return;
    }
    in.close();

    if (QFile::exists(walletPath) || QFile::exists(noisePath)) {
        fail(Tr("A wallet already exists here. Nothing was changed."));
        return;
    }
    if (!QFile::rename(noiseTemp, noisePath)) {
        fail(Tr("The wallet could not be restored. Nothing was changed."));
        return;
    }
    if (!QFile::rename(walletTemp, walletPath)) {
        QFile::remove(noisePath);
        fail(Tr("The wallet could not be restored. Nothing was changed."));
        return;
    }
    Q_EMIT Finished(true, true,
                    Tr("The wallet is restored.\nWhen the blockchain is synced, "
                       "the app asks for your passphrase."));
}

} // namespace mi
