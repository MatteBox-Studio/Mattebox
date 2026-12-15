#pragma once
#include <QVariantMap>
#include <QString>

// Runs only in the disposable file-shell helper.
namespace FileShortcutProperties {
QVariantMap inspect(const QString &path);
QVariantMap update(const QString &path,const QVariantMap &request);
}
