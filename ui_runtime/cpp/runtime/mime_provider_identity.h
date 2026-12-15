#pragma once
#include <QByteArray>
#include <QHash>
#include <QStringList>

// Hash the ordered provider inputs without loading QMimeDatabase. Empty means
// that an input could not be verified within the bound; callers must not reuse.
QByteArray mimeProviderIdentity(const QStringList &roots, const QString &coreLibrary,
                                const QByteArray &cacheSetting);
QStringList mimeProviderRoots();
QStringList mimeProviderWatchDirectories(const QStringList &roots);
QHash<QString,QStringList> mimeProviderWatchInterests(const QStringList &roots,const QStringList &watched);
QString mimeProviderCoreLibrary();
