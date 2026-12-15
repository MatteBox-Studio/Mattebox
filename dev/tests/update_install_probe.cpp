#include "runtime/update/install_transaction.h"
#include "runtime/update/native_io.h"
#include <cstdlib>
#include <cstdio>

int main(int argc, char **argv) {
    if (argc != 9) return 2;
    const auto root = std::filesystem::u8path(argv[1]), stage = std::filesystem::u8path(argv[2]);
    std::string manifest, signature, key, error;
    if (!NativeUpdate::readBounded(std::filesystem::u8path(argv[3]), 16 * 1024 * 1024, &manifest, &error)
        || !NativeUpdate::readBounded(std::filesystem::u8path(argv[4]), 16384, &signature, &error)
        || !NativeUpdate::readBounded(std::filesystem::u8path(argv[5]), 16384, &key, &error)) return 3;
    NativeUpdate::InstallIdentity identity{"CRoundedFrame", argv[6], {key.begin(), key.end()}};
    NativeUpdate::InstallLock lock(NativeUpdate::updateDirectory(root)); if (!lock.acquired()) return 4;
    const auto checkpoint = [&](const std::string &value) { if (value == argv[8]) std::_Exit(77); };
    const auto result = std::string(argv[7]) == "recover"
        ? NativeUpdate::recoverInstall(root, identity, &error, checkpoint)
        : NativeUpdate::applyInstall(root, stage, manifest, {signature.begin(), signature.end()}, identity, &error, checkpoint);
    if (result == NativeUpdate::InstallResult::Failed) { std::fprintf(stderr, "%s\n", error.c_str()); return 5; }
    return 0;
}
