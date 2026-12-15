#pragma once
#include <QVariantMap>
#include <QString>

// Isolated helper backend only. The window consumes plain metadata receipts.
namespace FileDirectorySnapshot {
constexpr int MaximumEntries=100000;
QVariantMap read(const QString &path,bool presentationMetadata=true);
QVariantMap volume(const QString &path);
QVariantMap inspect(const QString &path);
QVariantMap readProviderDirectory(const QString &address);
}
