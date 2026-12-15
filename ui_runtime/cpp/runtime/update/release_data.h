#pragma once
#include "install_transaction.h"
#include <QJsonObject>
#include <QString>

namespace ReleaseData {
enum class Policy { Preserve, FollowDefaults, ReplaceOnce };
// Store-level entry: replacement and provenance are committed in one document.
bool applyJsonFile(const QString &path,const QJsonObject &defaults,Policy policy,
                   const QString &revision,QString *error=nullptr);
// Normal user saves retain release receipts even when the editor knows only data.
bool saveJsonFile(const QString &path,const QJsonObject &value,QString *error=nullptr);
// Startup entry: only signed, inventory-bound runtime defaults may select data.
bool applyInstalled(const std::filesystem::path &root,const NativeUpdate::InstallIdentity &,
                    QString *error=nullptr);
}
