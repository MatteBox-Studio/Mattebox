#pragma once
#include "package_archive.h"
#include <QByteArray>
#include <QString>
#include "../archive_process.h"

namespace UpdateProtocol {
using RetailResult = ArchiveProcess::Result;
bool isRetailArchive(const std::filesystem::path &archive);
QString retailToolPath(const QString &installRoot, const QString &profile);
QString embeddedPasswordRevision();
QByteArray embeddedFullPassword();
RetailResult extractRetailArchive(const std::filesystem::path &archive,
    const std::filesystem::path &destination, const std::filesystem::path &active,
    const NativeUpdate::InstallIdentity &, const QString &tool, const QByteArray &password,
    NativeUpdate::ExtractedPackage *, QString *error, const std::function<bool()> &cancelled = {},
    bool allowPortableProgram = false);
}
