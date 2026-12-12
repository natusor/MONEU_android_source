// Copyright (c) 2025-2026 natusor (MONEU)
// Distributed under the MIT software license

#include "miningservice.h"

#ifdef Q_OS_ANDROID

#include <QCoreApplication>
#include <QDeadlineTimer>
#include <QFuture>
#include <QJniEnvironment>
#include <QJniObject>
#include <QMutex>
#include <QMutexLocker>
#include <QOperatingSystemVersion>
#include <QVariant>

#include <jni.h>

namespace mi {
namespace mining_service {

static const char SERVICE_CLASS[]  = "cc/moneu/wallet/MiningService";
static const char SERVICE_NAME[]   = "cc.moneu.wallet.MiningService";
static const char SERVICE_ACTION[] = "cc.moneu.wallet.action.MINING";

static const jint PERMISSION_GRANTED = 0;
static const jint PERMISSION_REQUEST = 7301;

static QMutex gLock;
static std::function<void()> gTaskRemoved;

static bool gActive     = false;
static bool gRegistered = false;
static bool gAsked      = false;

static QString gTitle;
static QString gText;
static QString gDetail;

} // namespace mining_service
} // namespace mi

// Called by the service when the user swipes the application out of the
// recent list. It arrives on the Android main thread, so the handler is
// handed to the main thread of the application before it runs. Exported
// under its own name too, so the system still finds it where the explicit
// binding did not take.
extern "C" JNIEXPORT void JNICALL
Java_cc_moneu_wallet_MiningService_nativeTaskRemoved(JNIEnv*, jclass)
{
    std::function<void()> handler;
    {
        QMutexLocker lock(&mi::mining_service::gLock);
        handler = mi::mining_service::gTaskRemoved;
    }
    if (!handler) return;
    QCoreApplication* app = QCoreApplication::instance();
    if (!app) return;
    QMetaObject::invokeMethod(app, [handler]() { handler(); }, Qt::QueuedConnection);
}

namespace mi {
namespace mining_service {

static void BindNatives()
{
    if (gRegistered) return;
    gRegistered = true;
    QJniEnvironment env;
    env.registerNativeMethods(
        SERVICE_CLASS,
        {{"nativeTaskRemoved", "()V",
          reinterpret_cast<void*>(Java_cc_moneu_wallet_MiningService_nativeTaskRemoved)}});
    env.checkAndClearExceptions();
}

// The intent that names the service. Built from the component name, so it
// does not depend on where the generated resource class of the package ends
// up.
static QJniObject ServiceIntent(const QJniObject& context)
{
    if (!context.isValid()) return QJniObject();
    QJniObject package =
        context.callObjectMethod("getPackageName", "()Ljava/lang/String;");
    if (!package.isValid()) return QJniObject();
    QJniObject component("android/content/ComponentName",
                         "(Ljava/lang/String;Ljava/lang/String;)V",
                         package.object<jstring>(),
                         QJniObject::fromString(QString::fromLatin1(SERVICE_NAME))
                             .object<jstring>());
    if (!component.isValid()) return QJniObject();
    QJniObject intent("android/content/Intent");
    if (!intent.isValid()) return QJniObject();
    intent.callObjectMethod("setComponent",
                            "(Landroid/content/ComponentName;)Landroid/content/Intent;",
                            component.object());
    intent.callObjectMethod("setAction", "(Ljava/lang/String;)Landroid/content/Intent;",
                            QJniObject::fromString(QString::fromLatin1(SERVICE_ACTION))
                                .object<jstring>());
    return intent;
}

static void PutText(QJniObject& intent, const char* key, const QString& value)
{
    intent.callObjectMethod(
        "putExtra", "(Ljava/lang/String;Ljava/lang/String;)Landroid/content/Intent;",
        QJniObject::fromString(QString::fromLatin1(key)).object<jstring>(),
        QJniObject::fromString(value).object<jstring>());
}

void Start(const QString& title, const QString& text, const QString& detail)
{
    if (gActive && title == gTitle && text == gText && detail == gDetail) return;

    QJniObject context = QNativeInterface::QAndroidApplication::context();
    if (!context.isValid()) return;

    BindNatives();

    QJniObject intent = ServiceIntent(context);
    if (!intent.isValid()) return;
    PutText(intent, "title", title);
    PutText(intent, "text", text);
    PutText(intent, "detail", detail);

    context.callObjectMethod(
        "startForegroundService",
        "(Landroid/content/Intent;)Landroid/content/ComponentName;", intent.object());
    QJniEnvironment env;
    env.checkAndClearExceptions();

    gActive = true;
    gTitle  = title;
    gText   = text;
    gDetail = detail;
}

void Stop()
{
    if (!gActive) return;
    gActive = false;
    gTitle.clear();
    gText.clear();
    gDetail.clear();

    QJniObject context = QNativeInterface::QAndroidApplication::context();
    if (!context.isValid()) return;
    QJniObject intent = ServiceIntent(context);
    if (!intent.isValid()) return;
    context.callMethod<jboolean>("stopService", "(Landroid/content/Intent;)Z",
                                 intent.object());
    QJniEnvironment env;
    env.checkAndClearExceptions();
}

bool Active()
{
    return gActive;
}

void AskNotificationPermission()
{
    if (gAsked) return;
    gAsked = true;
    // The permission exists from Android 13 on. Below that the notification
    // is always allowed.
    if (QOperatingSystemVersion::current() <
        QOperatingSystemVersion(QOperatingSystemVersion::Android, 13))
        return;

    QNativeInterface::QAndroidApplication::runOnAndroidMainThread([]() -> QVariant {
        QJniObject context = QNativeInterface::QAndroidApplication::context();
        if (!context.isValid()) return QVariant();

        QJniEnvironment env;
        // Only an activity can ask. If this ever runs without one, mining
        // still works and the notification is simply not shown.
        jclass activity = env.findClass("android/app/Activity");
        if (!activity || !env->IsInstanceOf(context.object(), activity)) {
            env.checkAndClearExceptions();
            return QVariant();
        }

        QJniObject name = QJniObject::fromString(
            QStringLiteral("android.permission.POST_NOTIFICATIONS"));
        const jint state = context.callMethod<jint>(
            "checkSelfPermission", "(Ljava/lang/String;)I", name.object<jstring>());
        if (state == PERMISSION_GRANTED) return QVariant();

        jclass stringClass = env.findClass("java/lang/String");
        if (!stringClass) {
            env.checkAndClearExceptions();
            return QVariant();
        }
        jobjectArray list = env->NewObjectArray(1, stringClass, name.object<jstring>());
        if (!list) {
            env.checkAndClearExceptions();
            return QVariant();
        }
        context.callMethod<void>("requestPermissions", "([Ljava/lang/String;I)V", list,
                                 PERMISSION_REQUEST);
        env->DeleteLocalRef(list);
        env.checkAndClearExceptions();
        return QVariant();
    });
}

void SetTaskRemovedHandler(std::function<void()> handler)
{
    QMutexLocker lock(&gLock);
    gTaskRemoved = handler;
}

} // namespace mining_service
} // namespace mi

#else // away from Android there is nothing to keep alive

namespace mi {
namespace mining_service {

void Start(const QString&, const QString&, const QString&) {}
void Stop() {}
bool Active() { return false; }
void AskNotificationPermission() {}
void SetTaskRemovedHandler(std::function<void()>) {}

} // namespace mining_service
} // namespace mi

#endif
