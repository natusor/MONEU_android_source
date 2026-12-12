// Copyright (c) 2025-2026 natusor (MONEU)
// Distributed under the MIT software license

#ifndef MONEU_MI_PHONEENTROPY_H
#define MONEU_MI_PHONEENTROPY_H

#include <QList>
#include <QObject>
#include <QString>

#include <cstddef>
#include <cstdint>
#include <mutex>
#include <vector>

class QSensor;

namespace mi {

// Motion sensor readings for the noise file on a phone. They are mixed into
// every portion together with the timing noise and the kernel generator.
class PhoneEntropy : public QObject {
    Q_OBJECT

public:
    explicit PhoneEntropy(QObject* parent = nullptr);
    ~PhoneEntropy();

    // Android, or MI_PHONE_ENTROPY=1 on a computer.
    static bool Wanted();

    // GUI thread.
    bool Start(QString& why);
    void Stop();

    // Noise thread.
    void AppendSensors(std::vector<uint8_t>& batch);

    static const size_t SENSOR_MIX_BYTES = 256;

private:
    void Add(const uint8_t* data, size_t size);

    QList<QSensor*> mSensors;

    std::mutex           mLock;
    std::vector<uint8_t> mMix;
    size_t               mPos;
    bool                 mRunning;
};

} // namespace mi

#endif // MONEU_MI_PHONEENTROPY_H
