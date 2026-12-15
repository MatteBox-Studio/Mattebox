#include "version_history.h"
#include "history_adapter.h"
#include "imported/history_store_internal.h"
#include "native_io.h"
#include "stable_launcher.h"
#include <algorithm>

namespace NativeUpdate {
namespace fs=std::filesystem;
namespace H=NativeHistoryImpl;
namespace {
class Operation final {
public:
    Operation(const fs::path &root,const InstallIdentity &id,std::string *error=nullptr):context(root,id){
        if(context.valid())lock=std::make_unique<H::ScopedSwitchLock>(root);
        okay=lock&&lock->acquired();
        if(!okay&&error)*error="Version history is busy or its installation is unsafe";
    }
    H::HistoryAdapter::Context context;
    std::unique_ptr<H::ScopedSwitchLock> lock;
    bool okay=false;
};
bool runtimePath(const fs::path &path){return !path.empty()&&*path.begin()=="runtime";}
H::SnapshotProgressCallback adaptProgress(const HistoryProgressCallback &progress){
    if(!progress)return {};
    return [progress](const H::SnapshotProgress &state){
        progress({state.stage,state.files,state.bytes,state.totalFiles,state.totalBytes});
    };
}
}
VersionHistory::VersionHistory(fs::path root,InstallIdentity identity):m_root(std::move(root)),m_identity(std::move(identity)){}
std::vector<HistoryVersion> VersionHistory::entries(std::string *error)const{
    Operation operation(m_root,m_identity,error);std::vector<HistoryVersion> result;
    if(operation.okay)for(const auto &item:H::available(m_root))
        result.push_back({item.id,item.name,item.manifestSha256,item.savedAt,item.pinned});
    return result;
}
bool VersionHistory::markPublic(const std::string &releaseId,std::string *error)const{
    Operation operation(m_root,m_identity,error);if(!operation.okay)return false;
    // Admission is bound to the authenticated installed package, never a
    // version name or the fact that the user has entered a candidate code.
    Package installed;
    if(!loadInstalledPackage(m_root,m_identity.publicKey,m_identity.product,m_identity.profile,&installed,error)
        ||installed.releaseId!=releaseId){if(error)*error="Public identity differs from installed program";return false;}
    return H::markPublicRelease(m_root,releaseId);
}
int VersionHistory::retention()const{
    Operation operation(m_root,m_identity);return operation.okay?H::retentionLimit(m_root):2;
}
bool VersionHistory::setRetention(int limit,std::string *error)const{
    Operation operation(m_root,m_identity,error);
    if(!operation.okay)return false;
    if(limit<1||limit>10){if(error)*error="Retention must be between 1 and 10";return false;}
    if(!H::setRetentionLimit(m_root,limit))return false;
    H::enforceRetention(m_root,true);return true;
}
bool VersionHistory::pin(const std::string &id,bool pinned,std::string *error)const{
    Operation operation(m_root,m_identity,error);return operation.okay&&H::setPinned(m_root,id,pinned,error);
}
bool VersionHistory::remove(const std::string &id,std::string *error)const{
    Operation operation(m_root,m_identity,error);return operation.okay&&H::deleteVersion(m_root,id,error);
}
std::optional<std::size_t> VersionHistory::pinnedCount()const{
    Operation operation(m_root,m_identity);return operation.okay?H::pinnedVersionCount(m_root):std::nullopt;
}
bool VersionHistory::save(std::string *error,const HistoryProgressCallback &progress)const{
    Operation operation(m_root,m_identity,error);return operation.okay&&H::saveCurrent(m_root,error,adaptProgress(progress));
}
bool VersionHistory::protect(const fs::path &payload,const Package &incoming,std::string *error,const HistoryProgressCallback &progress)const{
    Operation operation(m_root,m_identity,error);if(!operation.okay)return false;
    const auto count=H::pinnedVersionCount(m_root);
    if(!count||*count>std::size_t(H::retentionLimit(m_root))){if(error)*error="Pinned history exceeds retention; increase the limit or unpin versions";return false;}
    const auto callback=adaptProgress(progress);
    if(incoming.kind=="full")return H::saveCurrentForFullUpdate(m_root,payload/"runtime",error,callback);
    if(incoming.snapshotStorageFormat!="delta-v1")return H::saveCurrent(m_root,error,callback);
    std::vector<H::RuntimeMutation> changes;
    for(const auto &file:incoming.files)if(file.apply&&runtimePath(file.path))changes.push_back({file.path,file.sha256});
    for(const auto &path:incoming.removed)if(runtimePath(path))changes.push_back({path,{}});
    changes.push_back({"runtime/update.manifest",{}});changes.push_back({"runtime/update.signature",{}});
    return H::saveCurrent(m_root,error,callback,&changes,nullptr,false);
}
bool VersionHistory::compact(bool incremental,std::string *error)const{
    Operation operation(m_root,m_identity,error);if(!operation.okay)return false;
    H::enforceRetention(m_root,true);return H::compactHistory(m_root,error,incremental);
}
bool VersionHistory::recover(std::string *error,const std::function<bool()> &beforeRollback)const{
    Operation operation(m_root,m_identity,error);if(!operation.okay)return false;
    const auto tx=m_root/".frame-version-switch";
    if(!plainPath(tx,true)||!plainPath(tx/"committed",true)){
        if(error)*error="Unsafe version switch transaction";return false;
    }
    if(fs::is_directory(accessPath(tx))&&!fs::exists(accessPath(tx/"committed"))&&beforeRollback&&!beforeRollback())return false;
    return H::recoverInterruptedSwitch(m_root,error);
}
bool VersionHistory::switchTo(const std::string &id,std::string *error)const{
    Operation operation(m_root,m_identity,error);if(!operation.okay)return false;
    const auto rows=H::available(m_root);
    if(std::none_of(rows.begin(),rows.end(),[&](const auto &row){return row.id==id;})){
        if(error)*error="Requested history version is unavailable";return false;
    }
    const auto request=H::directory(m_root)/"switch-request";
    if(!rememberStableLauncher(m_root,m_identity,error))return false;
    if(!makeDirectory(request.parent_path(),error)||!durableWrite(request,id+'\n',error))return false;
    return H::applyRequestedSwitch(m_root,error);
}
void VersionHistory::collect()const{
    H::HistoryAdapter::Context context(m_root,m_identity);if(context.valid())H::cleanupGarbage(m_root);
}
bool VersionHistory::validate(const std::string &id,std::string *error)const{
    Operation operation(m_root,m_identity,error);return operation.okay&&H::validateSelected(m_root,id,error);
}
std::optional<Package> VersionHistory::target(const std::string &id,std::string *error)const{
    Operation operation(m_root,m_identity,error);if(!operation.okay)return {};
    for(const auto &row:H::available(m_root))if(row.id==id){
        Package result;
        if(loadInstalledPackage(H::directory(m_root)/"snapshots"/id,m_identity.publicKey,m_identity.product,m_identity.profile,&result,error)
            &&result.releaseId==row.manifestSha256)return result;
        return {};
    }
    if(error)*error="Requested history version is unavailable";return {};
}
}
