// Copyright (c) 2025-2026 natusor (MONEU)
// Distributed under the MIT software license

#ifndef MONEU_MI_BACKUPJOB_H
#define MONEU_MI_BACKUPJOB_H

#include <QObject>
#include <QString>

#include <string>

namespace mi {

// One file that holds the wallet file and the noise file together, each
// with its SHA-256, and a SHA-256 of the whole copy at the end.
class BackupJob : public QObject {
    Q_OBJECT

public:
    explicit BackupJob(const std::string& dataDir);

    // An empty target saves into Download/MONEU. Otherwise the copy goes to
    // the path or content URI the user chose.
    void Save(const QString& target);

    // Restores only into a data directory without a wallet and without a
    // noise file. Nothing is changed unless the whole copy checks out.
    void Restore(const QString& source);

    static QString DefaultFolder();
    static QString NewFileName();

Q_SIGNALS:
    void Step(const QString& text);
    void Progress(qint64 done, qint64 total);
    void Finished(bool ok, bool restored, const QString& text);

private:
    std::string mDataDir;
};

} // namespace mi

#endif // MONEU_MI_BACKUPJOB_H
