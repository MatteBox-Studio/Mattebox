#pragma once
#include <QString>
#include <QVariantMap>
namespace NativeLifecycle {
int totalMemoryMb();
QVariantMap systemMemory();
bool developerKeyPresent(const QString &path);
bool persistDeveloperKey(const QString &path);
bool lockDeveloperKey(const QString &path);
void compactAllocator();
bool cleanReclaimEnabled();
QVariantMap releaseHotMemory(bool privateDue,bool cleanDue);
}
