#include "history_adapter.h"
#include "native_io.h"
#include "signature.h"
#include <map>

namespace NativeHistoryImpl::HistoryAdapter {
namespace fs=std::filesystem;
namespace {
struct Scope {
    fs::path root;
    NativeUpdate::InstallIdentity identity;
    std::map<std::string,Metadata> cache;
};
thread_local Scope *active=nullptr;
}
struct Context::Data {Scope scope;Scope *previous=nullptr;bool valid=false;};
Context::Context(const fs::path &root,const NativeUpdate::InstallIdentity &identity):m_data(std::make_unique<Data>()){
    m_data->scope.root=NativeUpdate::accessPath(root).lexically_normal();m_data->scope.identity=identity;
    m_data->valid=root.is_absolute()&&NativeUpdate::plainPath(root)&&!identity.publicKey.empty()
        &&!identity.product.empty()&&!identity.profile.empty()
        &&NativeUpdate::plainPath(root/"runtime",true)
        &&NativeUpdate::plainPath(root/".frame-version-switch",true)
        &&NativeUpdate::plainPath(NativeUpdate::updateDirectory(root)/"version-history",true);
    m_data->previous=active;active=m_data->valid?&m_data->scope:nullptr;
}
Context::~Context(){active=m_data->previous;}
bool Context::valid()const{return m_data->valid;}
bool isIdentityFile(const fs::path &relative){
    return relative==fs::path("runtime/update.manifest")||relative==fs::path("runtime/update.signature");
}
Metadata metadata(const fs::path &runtime){
    if(!active)return {};
    const auto path=NativeUpdate::accessPath(runtime).lexically_normal();
    const auto relative=path.lexically_relative(active->root);
    if(relative.empty()||relative.is_absolute()||*relative.begin()==".."||path.filename()!="runtime")return {};
    std::string manifest,signature;
    if(!NativeUpdate::readBounded(path/"update.manifest",16*1024*1024,&manifest,nullptr))return {};
    if(!NativeUpdate::readBounded(path/"update.signature",16384,&signature,nullptr)){
        // Earlier shared snapshots could omit the detached signature. Only the
        // identical active manifest may supply it; normal parsing still verifies
        // the signature, and dependency preservation materializes it before change.
        std::error_code error;
        if(fs::symlink_status(NativeUpdate::accessPath(path/"update.signature"),error).type()!=fs::file_type::not_found)return {};
        std::string installed;
        const auto current=active->root/"runtime";
        if(path==current||!NativeUpdate::readBounded(current/"update.manifest",16*1024*1024,&installed,nullptr)
            ||installed!=manifest||!NativeUpdate::readBounded(current/"update.signature",16384,&signature,nullptr))return {};
    }
    const auto key=UpdateSignature::sha256Data(manifest)+UpdateSignature::sha256Data(signature);
    if(const auto found=active->cache.find(key);found!=active->cache.end())return found->second;
    NativeUpdate::Package package;const auto &id=active->identity;
    if(!NativeUpdate::loadPackage(manifest,{signature.begin(),signature.end()},id.publicKey,id.product,id.profile,&package,nullptr))return {};
    Metadata result{package.version,package.releaseId,package.snapshotIdFormat,package.snapshotIndexFormat,package.snapshotStorageFormat};
    if(active->cache.size()<32)active->cache.emplace(key,result);
    return result;
}
std::string launcherName(){
    if(!active)return {};
    const auto &id=active->identity;
    return id.product+(id.profile.rfind("win-",0)==0?".exe":"");
}
bool retireTransaction(const fs::path &root,const fs::path &transaction,std::string *error){
    const auto garbage=NativeUpdate::updateDirectory(root)/"version-history/garbage";
    if(!NativeUpdate::makeDirectory(garbage,error))return false;
    for(unsigned index=0;index<4096;++index){
        const auto target=garbage/("switch-retired-"+std::to_string(index));
        std::error_code code;
        if(fs::symlink_status(NativeUpdate::accessPath(target),code).type()!=fs::file_type::not_found)continue;
        return NativeUpdate::durableRename(transaction,target,error);
    }
    if(error)*error="History retirement capacity exceeded";return false;
}
}
