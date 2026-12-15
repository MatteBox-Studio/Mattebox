#pragma once
#include "install_transaction.h"

namespace NativeUpdate {
enum class WorkerOperation { Update, History };
std::string applicationMetadata();
InstallIdentity applicationInstallIdentity();
// Blocking handshake, called by the controller's job thread, never by a view.
bool startUpdateWorker(const std::filesystem::path &worker, const std::filesystem::path &root,
                       const std::string &jobId, const std::string &manifestId, std::string *error,
                       WorkerOperation operation=WorkerOperation::Update,
                       const std::filesystem::path &parentExecutable={});
int runNativeLauncher(const std::filesystem::path &self, const std::vector<std::string> &arguments,
                       const InstallIdentity &identity,bool interactive=false);
void showLauncherFailure(const std::filesystem::path &root,const InstallIdentity &identity);
}
