// Copyright (c) 2025-2026 natusor (MONEU)
// Distributed under the MIT software license

#include "nodehost.h"
#include "rpcclient.h"

#include <QByteArray>
#include <QDir>
#include <QFile>
#include <QMetaObject>
#include <QString>

int MoneuNodeMain(int argc, char* argv[]);
void RequestShutdown();

namespace mi {

// A new installation carries the first part of the chain with it. The file
// is copied into the data directory once, before the node first starts, and
// the node reads it from there and checks every block in it. A data
// directory that already holds blocks is left as it is.
bool PlaceBootstrapFile(const std::string& dataDir, const QString& source)
{
    const QString dir = QString::fromStdString(dataDir);
    const QString target = dir + QStringLiteral("/bootstrap.dat");
    const QString partial = target + QStringLiteral(".part");

    QFile::remove(partial);
    if (QFile::exists(dir + QStringLiteral("/blocks")) || QFile::exists(target))
        return false;

    QFile in(source);
    if (!in.open(QIODevice::ReadOnly)) return false;
    if (!QDir().mkpath(dir)) return false;

    QFile out(partial);
    if (!out.open(QIODevice::WriteOnly | QIODevice::Truncate)) return false;

    bool ok = true;
    while (ok) {
        const QByteArray chunk = in.read(1 << 20);
        if (chunk.isEmpty()) break;
        ok = out.write(chunk) == chunk.size();
    }
    ok = ok && in.error() == QFileDevice::NoError && in.atEnd() && out.flush();
    out.close();

    if (ok) ok = QFile::rename(partial, target);
    if (!ok) QFile::remove(partial);
    return ok;
}

NodeHost::NodeHost(const std::vector<std::string>& nodeArgs,
                   const std::string& dataDir, QObject* parent)
    : QObject(parent)
    , mArgs(nodeArgs)
    , mDataDir(dataDir)
    , mRunning(false)
    , mEmbedded(false)
{
}

NodeHost::~NodeHost()
{
    if (mThread.joinable()) {
        RequestShutdown();
        mThread.join();
    }
}

bool NodeHost::Start()
{
    RpcClient probe(mDataDir);
    if (probe.PortOpen()) {
        mEmbedded = false;
        return true;
    }

    mEmbedded = true;
    mRunning = true;
    mThread = std::thread([this]() {
        std::vector<std::string> store;
        store.push_back("moneu-mi");
        store.insert(store.end(), mArgs.begin(), mArgs.end());
        std::vector<char*> argv;
        for (size_t i = 0; i < store.size(); ++i) argv.push_back(&store[i][0]);
        argv.push_back(nullptr);

#ifdef Q_OS_ANDROID
        PlaceBootstrapFile(mDataDir, QStringLiteral("assets:/bootstrap.dat"));
#endif

        int code = 1;
        try {
            code = MoneuNodeMain(static_cast<int>(store.size()), argv.data());
        } catch (...) {
            code = 1;
        }
        mRunning = false;
        QMetaObject::invokeMethod(this, [this, code]() {
            Q_EMIT NodeExited(code);
        }, Qt::QueuedConnection);
    });
    return false;
}

void NodeHost::RequestStop()
{
    if (mEmbedded) RequestShutdown();
}

void NodeHost::Join()
{
    if (mThread.joinable()) mThread.join();
}

} // namespace mi
