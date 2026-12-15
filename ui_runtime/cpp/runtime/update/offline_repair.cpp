#include "offline_repair.h"
#include "retail_archive.h"
#include "update_controller.h"
#include "update_installation.h"
#include "launcher_service.h"
#include "generated_application_info.h"
#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QTemporaryDir>
#include <cstdio>
#include <utility>

namespace UpdateProtocol {
int runOfflineRepair(QCoreApplication &application, const QString &bundlePath,
                     const QString &installationRoot) {
    const QFileInfo bundle(bundlePath);
    const QFileInfo root(installationRoot);
    if (!bundle.isAbsolute() || !bundle.isFile() || !root.isAbsolute() || !root.isDir()) {
        std::fputs("Offline repair requires an existing bundle and installation root.\n", stderr);
        return 2;
    }

    QTemporaryDir cache(QDir(QDir::tempPath()).filePath(QStringLiteral("frame-offline-repair-XXXXXX")));
    if (!cache.isValid()) {
        std::fputs("Cannot create the offline repair workspace.\n", stderr);
        return 3;
    }

    UpdateOptions options;
    options.product = QString::fromLatin1(ApplicationInfo::product);
    options.installed.currentVersion = QString::fromLatin1(ApplicationInfo::version);
    options.installed.profile = QString::fromStdString(NativeUpdate::applicationInstallIdentity().profile);
    options.publicKeyDer = QByteArray::fromBase64(ApplicationInfo::publicKeyBase64);
    options.fullPasswordRevision = embeddedPasswordRevision();
    options.fullPassword = embeddedFullPassword();
    options.cacheDirectory = cache.path();
    options.installRoot = root.absoluteFilePath();
    options.handoffParentExecutable = QCoreApplication::applicationFilePath();
    options.enabled = !options.publicKeyDer.isEmpty();
    readInstalledIdentity(&options);
    if (!options.enabled) {
        std::fputs("This runtime has no offline update trust anchor.\n", stderr);
        return 4;
    }

    UpdateController controller(std::move(options));
    int result = 5;
    bool finished = false;
    bool preparationRequested = false;
    const auto fail = [&](const QString &message) {
        if (finished) return;
        finished = true;
        std::fprintf(stderr, "%s\n", message.toUtf8().constData());
        result = 5;
        application.exit(result);
    };
    QObject::connect(&controller, &UpdateController::changed, &application, [&] {
        const auto snapshot = controller.snapshot();
        if (snapshot.busy) return;
        if (snapshot.state == UpdateSnapshot::State::Ready && snapshot.error.isEmpty() && !preparationRequested) {
            preparationRequested = true;
            if (!controller.requestRestartToApply()) fail(QStringLiteral("Cannot start offline repair preparation."));
            return;
        }
        if (!snapshot.error.isEmpty()) fail(snapshot.error);
        else if (snapshot.state == UpdateSnapshot::State::Failed)
            fail(QStringLiteral("Offline repair validation failed."));
    });
    QObject::connect(&controller, &UpdateController::restartAuthorized, &application, [&] {
        if (finished) return;
        finished = true;
        result = 0;
        QMetaObject::invokeMethod(&application, "quit", Qt::QueuedConnection);
    });
    if (!controller.importOffline(bundle.absoluteFilePath())) return 5;
    application.exec();
    return result;
}
}
