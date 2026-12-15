#pragma once
#include "update_controller.h"
namespace UpdateProtocol {
bool prepareUserDataHandoff(const QString &installRoot);
bool preservesLocalReleaseOrdering(const UpdateSnapshot &snapshot);
UpdateSnapshot prepareInstallation(const UpdateOptions &, const UpdateSnapshot &,
                                    const std::shared_ptr<std::atomic_bool> &, UpdateController *cancellationOwner,
                                    bool explicitlyUseLocal = false, const QByteArray &passwordOverride = {});
void readInstalledIdentity(UpdateOptions *options);
bool recordPublicIdentity(const UpdateOptions &,const Release &,const QString &publicReleaseId,bool headerPresent);
UpdateSnapshot prepareHistorySwitch(const UpdateOptions &,const UpdateSnapshot &,const QString &versionId,
                                    const std::shared_ptr<std::atomic_bool> &);
QString previousInstallationFailure(const UpdateOptions &options, bool retainedArchive);
}
