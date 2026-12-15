#pragma once
#include <QString>
#include <QVariantMap>

// The override is for controlled callers/tests; production uses the system desktop location.
QVariantMap createApplicationDesktopShortcut(const QString &executable,
                                             const QString &desktopDirectoryOverride={});
QVariantMap registerApplicationDesktopIdentity(const QString &executable,
                                              const QString &applicationsDirectoryOverride={},bool source=false);
QVariantMap applicationAutoStartStatus(const QString &executable,const QString &directoryOverride={});
QVariantMap setApplicationAutoStart(const QString &executable,bool enabled,const QString &directoryOverride={});
