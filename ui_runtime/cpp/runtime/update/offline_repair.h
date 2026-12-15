#pragma once
#include <QString>

class QCoreApplication;

namespace UpdateProtocol {
int runOfflineRepair(QCoreApplication &application, const QString &bundlePath,
                     const QString &installationRoot);
}
