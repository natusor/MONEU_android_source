// Copyright (c) 2025-2026 natusor (MONEU)
// Distributed under the MIT software license

#ifndef MONEU_MI_MININGSERVICE_H
#define MONEU_MI_MININGSERVICE_H

#include <QString>

#include <functional>

namespace mi {

// Keeps the node and the miner running on Android while the screen is off.
// The system freezes a process in the background and may end it, and a
// service on the foreground with a wake lock is the only way it allows the
// work to carry on. Away from Android every call here does nothing.
namespace mining_service {

// Shows the notification and takes the wake lock. Calling it again only
// writes the new text into the notification, and the same text twice costs
// nothing.
void Start(const QString& title, const QString& text, const QString& detail);

// Drops the notification and the wake lock.
void Stop();

// True between Start and Stop.
bool Active();

// Asks once for the right to show the notification. Mining runs whether it
// is given or not, only the notification depends on it.
void AskNotificationPermission();

// Runs when the user swipes the application out of the recent list. The
// handler is called on the main thread.
void SetTaskRemovedHandler(std::function<void()> handler);

} // namespace mining_service

} // namespace mi

#endif // MONEU_MI_MININGSERVICE_H
