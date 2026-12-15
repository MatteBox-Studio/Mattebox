"""Internal extraction unit; import_update_backend.py is the sole generator."""
from pathlib import Path

PREFIX='ui_runtime/cpp/runtime/update/'
SOURCES={
    'store':'ui_runtime/cpp/ui_runtime/src/launcher_version_store.cpp',
    'store_header':'ui_runtime/cpp/ui_runtime/src/launcher_version_store.h',
    'delta':'ui_runtime/cpp/ui_runtime/src/launcher_version_delta.cpp',
    'delta_header':'ui_runtime/cpp/ui_runtime/src/launcher_version_delta.h',
}


def replace_section(source,begin,end,replacement):
    first=source.index(begin);last=source.index(end,first)
    return source[:first]+replacement+'\n\n'+source[last:]


def outputs(reference,notice):
    original={name:(Path(reference)/path).read_text(encoding='utf-8') for name,path in SOURCES.items()}
    values={}
    for name,source in original.items():
        source=source.replace('SpVersionStore','NativeHistoryImpl').replace('SpUpdateSignature','UpdateSignature')
        source=source.replace('launcher_version_store.h','history_store_internal.h').replace('launcher_version_delta.h','history_delta_internal.h')
        source=source.replace('"update_signature.h"','"../signature.h"')
        source=source.replace('"ui_runtime"','"runtime"').replace('.sp-version-switch','.frame-version-switch')
        source=source.replace('ui_runtime/runtime/package_manifest.json','runtime/update.manifest')
        source=source.replace('Local\\\\SimProxyVersionSwitch-','Local\\\\FrameVersionSwitch-')
        source=source.replace('"SimProxyVersionSwitch-"','"FrameVersionSwitch-"')
        source=source.replace('"runtime/package_manifest.json"','"update.manifest"')
        source=source.replace('"runtime" / "package_manifest.json"','"update.manifest"')
        source=source.replace('"simproxy.exe"','HistoryAdapter::launcherName()').replace('"simproxy"','HistoryAdapter::launcherName()')
        if name=='store':
            source=source.replace('relative == fs::path("runtime/update.manifest")',
                                  'HistoryAdapter::isIdentityFile(relative)')
            source=source.replace('ScopedSwitchLock lock(root, 60000);','ScopedSwitchLock lock(root);')
            source=source.replace('const fs::path path = root / ".frame-version-switch.lock";',
                'const fs::path path = directory(root) / "history.lock";\n    if(!NativeUpdate::makeDirectory(path.parent_path(),nullptr)||!NativeUpdate::plainPath(path,true))return;')
            source=source.replace('open(path.c_str(), O_CREAT | O_RDWR | O_CLOEXEC, 0600)',
                'open(path.c_str(), O_CREAT | O_RDWR | O_CLOEXEC | O_NOFOLLOW, 0600)')
            source=source.replace('''    fs::remove_all(tx, error);
    if (error && failure) *failure = "cleanup-transaction:" + error.message();
    return !error;''','''    return HistoryAdapter::retireTransaction(root,tx,failure)
        || fs::is_regular_file(tx/"committed");''')
            source=source.replace('''    if (!recoverInterruptedSwitch(root, failure)) return false;
    std::istringstream request''','''    if (!recoverInterruptedSwitch(root, failure)) return false;
    if(fs::exists(root/".frame-version-switch")){
        if(failure)*failure="previous-history-cleanup-pending";return false;
    }
    std::istringstream request''')
            source=source.replace('#include "history_store_internal.h"','#include "history_store_internal.h"\n#include "../history_adapter.h"\n#include "../native_io.h"')
            source=replace_section(source,'fs::path accessPath(', 'constexpr std::array<const char *, 5>',
                'fs::path accessPath(const fs::path &path){return NativeUpdate::accessPath(path);}')
            source=replace_section(source,'constexpr std::array<const char *, 5> kVersionedRoots',
                'constexpr std::array<const char *, 1> kProgramRoots',
                'constexpr std::array<const char *, 1> kVersionedRoots{"runtime"};')
            source=replace_section(source,'std::string readText(', 'std::int64_t nowMillis()', '''std::string readText(const fs::path &path){
    std::string value;NativeUpdate::readBounded(path,16*1024*1024,&value,nullptr);return value;
}
bool writeText(const fs::path &path,const std::string &value){
    return NativeUpdate::makeDirectory(path.parent_path(),nullptr)&&NativeUpdate::durableWrite(path,value,nullptr);
}
std::string jsonString(const fs::path &path,const std::string &key){
    const auto metadata=HistoryAdapter::metadata(path.parent_path());
    if(key=="app_version")return metadata.version;
    if(key=="snapshot_id_format")return metadata.idFormat;
    if(key=="snapshot_index_format")return metadata.indexFormat;
    if(key=="snapshot_storage_format")return metadata.storageFormat;
    return {};
}''')
            source=replace_section(source,'std::string manifestHash(', 'struct CheckedSnapshotFile', '''std::string manifestHash(const fs::path &runtime){return HistoryAdapter::metadata(runtime).identity;}
std::string versionName(const fs::path &runtime){return HistoryAdapter::metadata(runtime).version;}
bool validLaunchTree(const fs::path &root){
    return !HistoryAdapter::metadata(root/"runtime").identity.empty()
        &&NativeUpdate::regularFileWithin(root,fs::path("runtime")/HistoryAdapter::launcherName());
}''')
            source=replace_section(source,'RuntimeLayout activeRuntimeLayout(', 'bool eligibleVersion(',
                'RuntimeLayout activeRuntimeLayout(const fs::path &){return {}; }')
            source=replace_section(source,'bool eligibleVersion(', 'bool markPublicRelease(',
                'bool eligibleVersion(const std::string &version){return NativeUpdate::validPackageVersion(version);}')
            exported='''bool validateSelected(const fs::path &root,const std::string &id,std::string *failure){
    if(validSnapshotId(id))for(const auto &version:available(root))if(version.id==id){
        if(validSnapshot(directory(root)/"snapshots"/id,version,nullptr,{},true))return true;
        if(failure)*failure="target-snapshot-integrity";return false;
    }
    if(failure)*failure="target-version-not-available";return false;
}
'''
            source=source.replace('} // namespace NativeHistoryImpl',exported+'\n} // namespace NativeHistoryImpl')
        if name=='store_header':
            source=source.replace('} // namespace NativeHistoryImpl',
                'bool validateSelected(const std::filesystem::path &,const std::string &,std::string *);\n} // namespace NativeHistoryImpl')
        if name=='delta':
            source=source.replace('#include "history_delta_internal.h"','#include "history_delta_internal.h"\n#include "../history_adapter.h"')
            source=source.replace('file.relative == fs::path("runtime/update.manifest")',
                                  'HistoryAdapter::isIdentityFile(file.relative)')
        target={'store':'imported/history_store_internal.cpp','store_header':'imported/history_store_internal.h',
            'delta':'imported/history_delta_internal.cpp','delta_header':'imported/history_delta_internal.h'}[name]
        values[PREFIX+target]=notice+source
    return values
