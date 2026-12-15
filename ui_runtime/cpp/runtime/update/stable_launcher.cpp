#include "stable_launcher.h"
#include "native_io.h"
#include "signature.h"
#include <algorithm>

namespace NativeUpdate {
namespace fs=std::filesystem;
namespace {
fs::path directory(const fs::path &root){return updateDirectory(root)/"version-history";}
bool matches(const fs::path &root,const Package &package){
    const auto executable=package.product+(package.profile.rfind("win-",0)==0?".exe":"");
    const auto found=std::find_if(package.files.begin(),package.files.end(),[&](const auto &file){return file.path==fs::u8path(executable)&&file.critical;});
    if(found==package.files.end()||!regularFileWithin(root,found->path))return false;
    std::error_code code;
    return fs::file_size(accessPath(root/found->path),code)==found->size&&!code
        &&UpdateSignature::sha256File(accessPath(root/found->path))==found->sha256;
}
bool proof(const fs::path &root,const InstallIdentity &id,Package *package){
    std::string manifest,signature;
    return readBounded(directory(root)/"stable-launcher.manifest",16*1024*1024,&manifest,nullptr)
        &&readBounded(directory(root)/"stable-launcher.signature",16384,&signature,nullptr)
        &&loadPackage(manifest,{signature.begin(),signature.end()},id.publicKey,id.product,id.profile,package,nullptr);
}
}
bool stableLauncherMatches(const fs::path &root,const Package &authenticatedPackage){
    if(authenticatedPackage.verificationKey.empty())return false;
    Package source;
    return proof(root,{authenticatedPackage.product,authenticatedPackage.profile,authenticatedPackage.verificationKey},&source)
        &&matches(root,source);
}
bool rememberStableLauncher(const fs::path &root,const InstallIdentity &id,std::string *error){
    Package current;
    if(!loadInstalledPackage(root,id.publicKey,id.product,id.profile,&current,error))return false;
    if(!matches(root,current)){
        if(stableLauncherMatches(root,current))return true;
        if(error)*error="Stable launcher has no matching signed proof";return false;
    }
    std::string manifest,signature;
    if(!readBounded(root/"runtime/update.manifest",16*1024*1024,&manifest,error)
        ||!readBounded(root/"runtime/update.signature",16384,&signature,error)
        ||!makeDirectory(directory(root),error)
        ||!durableWrite(directory(root)/"stable-launcher.manifest",manifest,error)
        ||!durableWrite(directory(root)/"stable-launcher.signature",signature,error))return false;
    // Both durable files precede runtime mutation. After an interrupted write,
    // the unchanged current installation remains the authenticated retry source.
    return stableLauncherMatches(root,current);
}
}
