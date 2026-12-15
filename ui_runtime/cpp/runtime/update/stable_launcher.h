#pragma once
#include "install_transaction.h"
namespace NativeUpdate {
bool rememberStableLauncher(const std::filesystem::path &,const InstallIdentity &,std::string *error);
bool stableLauncherMatches(const std::filesystem::path &,const Package &authenticatedPackage);
}
