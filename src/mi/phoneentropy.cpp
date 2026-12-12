// Copyright (c) 2025-2026 natusor (MONEU)
// Distributed under the MIT software license

#include "phoneentropy.h"

#include <QAccelerometer>
#include <QGyroscope>
#include <QMagnetometer>
#include <QSensor>
#include <QSensorReading>

#ifdef Q_OS_ANDROID
#include <sys/system_properties.h>
#endif

#include <algorithm>
#include <cstring>
#include <string>

namespace mi {

namespace {

#ifdef Q_OS_ANDROID
std::string AndroidProperty(const char* name)
{
    char value[PROP_VALUE_MAX] = {0};
    __system_property_get(name, value);
    return value;
}

// An emulator has no real hardware noise.
bool RunsInEmulator()
{
    if (AndroidProperty("ro.kernel.qemu") == "1") return true;
    if (AndroidProperty("ro.boot.qemu") == "1") return true;
    const std::string hw = AndroidProperty("ro.hardware");
    return hw == "goldfish" || hw == "ranchu" || hw == "vbox86";
}
#endif

} // namespace

PhoneEntropy::PhoneEntropy(QObject* parent)
    : QObject(parent)
    , mMix(SENSOR_MIX_BYTES, 0)
    , mPos(0)
    , mRunning(false)
{
}

PhoneEntropy::~PhoneEntropy()
{
    Stop();
}

bool PhoneEntropy::Wanted()
{
#ifdef Q_OS_ANDROID
    return true;
#else
    return qEnvironmentVariableIntValue("MI_PHONE_ENTROPY") != 0;
#endif
}

bool PhoneEntropy::Start(QString& why)
{
    Stop();

#ifdef Q_OS_ANDROID
    if (RunsInEmulator()) {
        why = QStringLiteral("This is an emulator. It has no real hardware noise, so "
                             "the noise file is not made here. Use a real phone or a "
                             "computer.");
        return false;
    }
#else
    (void)why;
#endif

    {
        std::lock_guard<std::mutex> g(mLock);
        std::fill(mMix.begin(), mMix.end(), 0);
        mPos = 0;
        mRunning = true;
    }

    // A phone without some of these sensors still makes the noise file.
    const QList<QSensor*> sensors = {new QAccelerometer(this), new QGyroscope(this),
                                     new QMagnetometer(this)};
    for (QSensor* s : sensors) {
        if (!s->connectToBackend()) {
            delete s;
            continue;
        }
        connect(s, &QSensor::readingChanged, this, [this, s]() {
            QSensorReading* r = s->reading();
            if (!r) return;
            uint8_t buf[8 * 4];
            size_t n = 0;
            const quint64 ts = r->timestamp();
            std::memcpy(buf + n, &ts, sizeof(ts));
            n += sizeof(ts);
            for (int i = 0; i < r->valueCount() && i < 3; ++i) {
                const double v = r->value(i).toDouble();
                std::memcpy(buf + n, &v, sizeof(v));
                n += sizeof(v);
            }
            Add(buf, n);
        });
        s->start();
        mSensors.append(s);
    }
    return true;
}

void PhoneEntropy::Stop()
{
    for (QSensor* s : mSensors) {
        s->stop();
        s->deleteLater();
    }
    mSensors.clear();
    std::lock_guard<std::mutex> g(mLock);
    mRunning = false;
    std::fill(mMix.begin(), mMix.end(), 0);
    mPos = 0;
}

void PhoneEntropy::Add(const uint8_t* data, size_t size)
{
    std::lock_guard<std::mutex> g(mLock);
    if (!mRunning) return;
    for (size_t i = 0; i < size; ++i) {
        mMix[mPos] ^= data[i];
        mPos = (mPos + 1) % mMix.size();
    }
}

void PhoneEntropy::AppendSensors(std::vector<uint8_t>& batch)
{
    std::lock_guard<std::mutex> g(mLock);
    batch.insert(batch.end(), mMix.begin(), mMix.end());
}

} // namespace mi
