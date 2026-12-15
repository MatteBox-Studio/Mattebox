#include "file_directory_snapshot.h"
#include "file_locations.h"
#include "file_types.h"
#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QFile>
#include <QVariantList>
#include <QLibrary>
#include <QStorageInfo>
#include <QScopeGuard>
#include <QUrl>
#ifdef Q_OS_WIN
#include <qt_windows.h>
#include <lm.h>
#include <shlobj.h>
#include <wrl/client.h>
#include <QScopeGuard>
#else
#include <dirent.h>
#include <sys/stat.h>
#include <cerrno>
#include <unistd.h>
#include <fcntl.h>
#endif

namespace {
// Runs only in the isolated directory worker.  The identity is evidence, not
// a path heuristic: an unavailable mount may expose its parent filesystem.
QVariantMap mountEvidence(const QString &path,const QString &resolvedPath={}){
    if(path.isEmpty()||!QDir::isAbsolutePath(path))return {};
    QString existing=resolvedPath.isEmpty()?path:resolvedPath;
    while(resolvedPath.isEmpty()&&QFileInfo(existing).canonicalFilePath().isEmpty()){
        const auto parent=QFileInfo(existing).absolutePath();
        if(parent==existing)return {};
        existing=parent;
    }
    if(resolvedPath.isEmpty())existing=QFileInfo(existing).canonicalFilePath();
#ifdef Q_OS_WIN
    wchar_t root[MAX_PATH+1]{};const auto native=QDir::toNativeSeparators(existing);
    if(!GetVolumePathNameW(reinterpret_cast<LPCWSTR>(native.utf16()),root,MAX_PATH))return {};
    const auto type=GetDriveTypeW(root);DWORD serial=0;
    if(type==DRIVE_REMOTE)return {{"identity",QString::fromWCharArray(root).toCaseFolded()},{"local",false},{"remote",true}};
    if((type!=DRIVE_FIXED&&type!=DRIVE_REMOVABLE)||!GetVolumeInformationW(root,nullptr,0,&serial,nullptr,nullptr,nullptr,0))return {};
    return {{"identity",QString::fromWCharArray(root).toCaseFolded()+QString::number(serial,16)},{"local",true}};
#else
    QFile info(QStringLiteral("/proc/self/mountinfo"));if(!info.open(QIODevice::ReadOnly))return {};
    QByteArray best;QList<QByteArray> fields;
    for(;;){
        const auto line=info.readLine();if(line.isEmpty())break;
        const auto parts=line.trimmed().split(' ');const int separator=parts.indexOf("-");
        if(parts.size()<7||separator<6||separator+1>=parts.size())continue;
        auto root=parts[4];root.replace("\\040"," ");root.replace("\\011","\t");root.replace("\\012","\n");root.replace("\\134","\\");
        const auto mount=QFile::decodeName(root);
        if((existing==mount||existing.startsWith(mount.endsWith('/')?mount:mount+'/'))&&root.size()>=best.size()){best=root;fields=parts;}
    }
    if(fields.isEmpty())return {};
    const auto fs=fields[fields.indexOf("-")+1];
    static const QList<QByteArray> local={"ext2","ext3","ext4","xfs","btrfs","zfs","tmpfs","overlay","vfat","exfat","ntfs","ntfs3","f2fs"};
    const bool remote=fs=="cifs"||fs=="smb3"||fs=="nfs"||fs=="nfs4"||fs=="9p"||fs=="vboxsf"||fs=="fuse.vmhgfs-fuse";
    return {{"identity",QString::fromLatin1(fields[0])+':'+QFile::decodeName(best)},{"local",local.contains(fs)},{"remote",remote}};
#endif
}
QVariantMap failure(const QString &path,int code,const char *stage){
    return {{"ok",false},{"path",path},{"nativeStatus",code},{"stage",stage},
        {"network",FileLocations::usesNetworkPathLane(path)},{"mountEvidence",mountEvidence(path)}};
}


#ifndef Q_OS_WIN
QVariantMap providerDirectory(const QString &address){
    QLibrary gio("libgio-2.0.so.0");gio.setLoadHints(QLibrary::PreventUnloadHint);
    const auto create=reinterpret_cast<void *(*)(const char *)>(gio.resolve("g_file_new_for_uri"));
    const auto enumerate=reinterpret_cast<void *(*)(void *,const char *,int,void *,void **)>(gio.resolve("g_file_enumerate_children"));
    const auto next=reinterpret_cast<void *(*)(void *,void *,void **)>(gio.resolve("g_file_enumerator_next_file"));
    const auto nameOf=reinterpret_cast<const char *(*)(void *)>(gio.resolve("g_file_info_get_name"));
    const auto typeOf=reinterpret_cast<int (*)(void *)>(gio.resolve("g_file_info_get_file_type"));
    const auto sizeOf=reinterpret_cast<qint64 (*)(void *)>(gio.resolve("g_file_info_get_size"));
    const auto modifiedOf=reinterpret_cast<quint64 (*)(void *,const char *)>(gio.resolve("g_file_info_get_attribute_uint64"));
    const auto hidden=reinterpret_cast<int (*)(void *)>(gio.resolve("g_file_info_get_is_hidden"));
    const auto unref=reinterpret_cast<void (*)(void *)>(gio.resolve("g_object_unref"));
    const auto freeError=reinterpret_cast<void (*)(void *)>(gio.resolve("g_error_free"));
    if(!create||!enumerate||!next||!nameOf||!typeOf||!sizeOf||!modifiedOf||!hidden||!unref||!freeError)return failure(address,-1,"provider-unavailable");
    const auto network=FileLocations::networkAddress(address),path=FileLocations::localAddress(address,{});
    if(path.isEmpty()||!QDir::isAbsolutePath(path))return failure(address,-1,"provider-address");
    const auto uri=network.isEmpty()?QUrl::fromLocalFile(path).toString(QUrl::FullyEncoded):network;
    auto *file=create(uri.toUtf8().constData());if(!file)return failure(path,-1,"provider-file");
    const auto releaseFile=qScopeGuard([&]{unref(file);});void *error=nullptr;
    auto *iterator=enumerate(file,"standard::name,standard::type,standard::size,standard::is-hidden,time::modified",0,nullptr,&error);
    if(!iterator){if(error)freeError(error);return failure(path,-1,"provider-enumerate");}
    const auto releaseIterator=qScopeGuard([&]{unref(iterator);});QVariantList entries;
    while(auto *info=next(iterator,nullptr,&error)){
        const auto releaseInfo=qScopeGuard([&]{unref(info);});const auto *name=nameOf(info);if(!name)continue;
        const auto entry=QString::fromUtf8(name);if(entry=="."||entry==".."||entry.contains('/'))continue;
        if(entries.size()>=FileDirectorySnapshot::MaximumEntries)return failure(path,-1,"entry-limit");
        const int type=typeOf(info);const bool folder=type==2||type==6;
        QVariantMap row{{"name",entry},{"folder",folder},{"kind",folder?"directory":"file"},
            {"hidden",bool(hidden(info))},{"bytes",folder?0:sizeOf(info)},{"modified",qint64(modifiedOf(info,"time::modified"))*1000}};
        if(type==1&&FileTypes::knownImageName(entry))row.insert("regularFile",true);
        entries.append(std::move(row));
    }
    if(error){freeError(error);return failure(path,-1,"provider-next");}
    return {{"ok",true},{"path",path},{"entries",entries},{"kind",FileLocations::networkServer(address).isEmpty()?"directory":"server"}};
}
#endif
#ifdef Q_OS_WIN
QString extended(QString path){
    path=QDir::toNativeSeparators(path);
    if(path.startsWith("\\\\?\\"))return path;
    return path.startsWith("\\\\")?"\\\\?\\UNC\\"+path.mid(2):"\\\\?\\"+path;
}
qint64 modified(const FILETIME &value){
    const quint64 ticks=(quint64(value.dwHighDateTime)<<32)|value.dwLowDateTime;
    return ticks? qint64(ticks/10000)-11644473600000LL:0;
}
QVariantMap shares(const QString &path){
    using Enumerate=NET_API_STATUS (NET_API_FUNCTION *)(LMSTR,DWORD,LPBYTE *,DWORD,LPDWORD,LPDWORD,LPDWORD);
    using Free=NET_API_STATUS (NET_API_FUNCTION *)(LPVOID);
    QLibrary library("netapi32");const auto enumerate=reinterpret_cast<Enumerate>(library.resolve("NetShareEnum"));
    const auto release=reinterpret_cast<Free>(library.resolve("NetApiBufferFree"));
    if(!enumerate||!release)return failure(path,ERROR_PROC_NOT_FOUND,"shares");
    const auto server=QDir::toNativeSeparators(path);DWORD resume=0;QVariantList entries;
    NET_API_STATUS status=NO_ERROR;
    do{
        LPBYTE bytes=nullptr;DWORD count=0,total=0;
        status=enumerate(const_cast<LPWSTR>(reinterpret_cast<LPCWSTR>(server.utf16())),1,&bytes,64*1024,&count,&total,&resume);
        if(status!=NO_ERROR&&status!=ERROR_MORE_DATA){if(bytes)release(bytes);return failure(path,status,"shares");}
        auto *rows=reinterpret_cast<SHARE_INFO_1 *>(bytes);
        for(DWORD i=0;i<count;++i)if((rows[i].shi1_type&STYPE_MASK)==STYPE_DISKTREE){
            if(entries.size()>=FileDirectorySnapshot::MaximumEntries){release(bytes);return failure(path,ERROR_BUFFER_OVERFLOW,"entry-limit");}
            const auto name=QString::fromWCharArray(rows[i].shi1_netname);
            entries.append(QVariantMap{{"name",name},{"folder",true},{"kind","share"},{"hidden",false},{"bytes",0},{"modified",0}});
        }
        if(bytes)release(bytes);
    }while(status==ERROR_MORE_DATA);
    return {{"ok",true},{"path",path},{"entries",entries},{"kind","server"}};
}
QVariantMap roots(){
    const DWORD mask=GetLogicalDrives();if(!mask)return failure({},GetLastError(),"roots");
    QVariantList entries;
    for(int i=0;i<26;++i)if(mask&(DWORD(1)<<i)){
        const QChar letter(ushort('A'+i));
        const QString name=QString(letter)+":";
        const bool network=FileLocations::isMappedNetworkDrive(letter);
        entries.append(QVariantMap{{"name",name+"/"},{"path",name+"/"},{"folder",true},{"kind",network?"network-drive":"drive"},{"hidden",false},{"bytes",0},{"modified",0}});
    }
    return {{"ok",true},{"path",QString()},{"entries",entries},{"kind","computer"}};
}
QVariantMap directoryReceipt(const QString &path,const QVariantList &entries){
    QVariantMap receipt{{"ok",true},{"path",path},{"entries",entries},{"kind","directory"}};
    if(path.size()>=3&&path[1]==':'&&path[2]=='/'){
        const auto root=path.left(3);const auto native=QDir::toNativeSeparators(root);wchar_t label[261]{};
        const bool known=GetVolumeInformationW(reinterpret_cast<LPCWSTR>(native.utf16()),label,261,nullptr,nullptr,nullptr,nullptr,0)!=FALSE;
        receipt.insert("volume",QVariantMap{{"path",root},{"label",QString::fromWCharArray(label)},{"type",int(GetDriveTypeW(reinterpret_cast<LPCWSTR>(native.utf16())))},{"known",known}});
    }
    return receipt;
}
#endif
}
QVariantMap FileDirectorySnapshot::readProviderDirectory(const QString &address){
#ifdef Q_OS_WIN
    return read(FileLocations::localAddress(address,{}));
#else
    return providerDirectory(address);
#endif
}
QVariantMap FileDirectorySnapshot::volume(const QString &path){
    if(!QDir::isAbsolutePath(path))return failure(path,-1,"address");
    const QStorageInfo volume(path);
    int type=0;
#ifdef Q_OS_WIN
    const auto native=QDir::toNativeSeparators(path);type=int(GetDriveTypeW(reinterpret_cast<LPCWSTR>(native.utf16())));
#endif
    return {{"ok",volume.isValid()&&volume.isReady()},{"path",path},
        {"total",volume.bytesTotal()},{"available",volume.bytesAvailable()},{"label",volume.displayName()},{"type",type}};
}
QVariantMap FileDirectorySnapshot::read(const QString &input,bool presentationMetadata){
    auto path=QDir::cleanPath(QDir::fromNativeSeparators(input));
#ifndef Q_OS_WIN
    if(!FileLocations::networkAddress(input).isEmpty()){
        const auto resolved=FileLocations::resolveNetworkLocation(input);
        if(!resolved.value("ok").toBool())return resolved;
        path=resolved.value("path").toString();
        if(!FileLocations::networkServer(path).isEmpty())return readProviderDirectory(path);
    }
#endif
    if(input.isEmpty()){
#ifdef Q_OS_WIN
        return roots();
#else
        return {{"ok",true},{"path",QString()},{"kind","computer"},{"entries",QVariantList{QVariantMap{{"name","/"},{"path","/"},{"folder",true},{"kind","drive"},{"bytes",0},{"modified",0}}}}};
#endif
    }
    if(path.size()>32768||path.contains(QChar::Null)||!QDir::isAbsolutePath(path))return failure(path,-1,"address");
    QVariantList entries;
#ifdef Q_OS_WIN
    if(path.startsWith("//")&&!path.mid(2).contains('/'))return shares(path);
    const auto native=extended(path);const DWORD attributes=GetFileAttributesW(reinterpret_cast<LPCWSTR>(native.utf16()));
    if(attributes==INVALID_FILE_ATTRIBUTES)return failure(path,GetLastError(),"attributes");
    if(!(attributes&FILE_ATTRIBUTE_DIRECTORY))return failure(path,ERROR_DIRECTORY,"attributes");
    // Preserve the logical drive/share root. Directory enumeration returns the
    // actual spelling even when Windows accepted a case-insensitive lookup.
    const auto firstComponent=path.startsWith("//")?path.indexOf('/',path.indexOf('/',2)+1)+1:3;
    bool presentationPathTrusted=presentationMetadata;
    if(firstComponent>0&&presentationMetadata){
        QString display=path.left(firstComponent);
        if(display.size()>=3&&display.at(1)==':')display[0]=display.at(0).toUpper();
        const auto components=path.mid(firstComponent).split('/',Qt::SkipEmptyParts);
        for(const auto &component:components){
            if(!display.endsWith('/'))display+='/';
            const auto query=extended(display+component);
            WIN32_FIND_DATAW found{};
            const auto entry=FindFirstFileW(reinterpret_cast<LPCWSTR>(query.utf16()),&found);
            if(entry==INVALID_HANDLE_VALUE){presentationPathTrusted=false;display+=component;continue;}
            FindClose(entry);
            const auto name=QString::fromWCharArray(found.cFileName);
            display+=name.compare(component,Qt::CaseInsensitive)==0?name:component;
        }
        path=display;
    }
    const auto pattern=native+(native.endsWith('\\')?"*":"\\*");WIN32_FIND_DATAW data{};
    const auto handle=FindFirstFileExW(reinterpret_cast<LPCWSTR>(pattern.utf16()),FindExInfoBasic,&data,FindExSearchNameMatch,nullptr,FIND_FIRST_EX_LARGE_FETCH);
    if(handle==INVALID_HANDLE_VALUE){const auto error=GetLastError();if(error!=ERROR_FILE_NOT_FOUND&&error!=ERROR_NO_MORE_FILES)return failure(path,error,"enumerate");}
    else{
        do{
            const auto name=QString::fromWCharArray(data.cFileName);if(name=="."||name=="..")continue;
            if(entries.size()>=MaximumEntries){FindClose(handle);return failure(path,ERROR_BUFFER_OVERFLOW,"entry-limit");}
            const bool folder=(data.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY)!=0;
            const bool regularFile=!folder&&!(data.dwFileAttributes&(FILE_ATTRIBUTE_REPARSE_POINT|FILE_ATTRIBUTE_DEVICE));
            QVariantMap row{{"name",name},{"folder",folder},{"kind",folder?"directory":"file"},
                {"hidden",bool(data.dwFileAttributes&FILE_ATTRIBUTE_HIDDEN)},{"bytes",folder?0:qint64((quint64(data.nFileSizeHigh)<<32)|data.nFileSizeLow)},
                {"modified",modified(data.ftLastWriteTime)},{"link",bool(data.dwFileAttributes&FILE_ATTRIBUTE_REPARSE_POINT)}};
            if(regularFile&&FileTypes::knownImageName(name))row.insert("regularFile",true);
            entries.append(std::move(row));
        }while(FindNextFileW(handle,&data));
        const auto error=GetLastError();FindClose(handle);if(error!=ERROR_NO_MORE_FILES)return failure(path,error,"enumerate");
    }
#else
    const auto bytes=QFile::encodeName(path);DIR *directory=opendir(bytes.constData());if(!directory)return failure(path,errno,"enumerate");
    errno=0;
    while(auto *entry=readdir(directory)){
        const auto name=QFile::decodeName(entry->d_name);if(name=="."||name=="..")continue;
        if(entries.size()>=MaximumEntries){closedir(directory);return failure(path,EOVERFLOW,"entry-limit");}
        struct stat metadata{};if(fstatat(dirfd(directory),entry->d_name,&metadata,AT_SYMLINK_NOFOLLOW)!=0){
            if(errno==ENOENT){errno=0;continue;}
            const auto error=errno;closedir(directory);return failure(path,error,"metadata");
        }
        const bool link=S_ISLNK(metadata.st_mode);
        if(link){struct stat target{};if(fstatat(dirfd(directory),entry->d_name,&target,0)==0)metadata=target;}
        const bool folder=S_ISDIR(metadata.st_mode);
        QVariantMap row{{"name",name},{"folder",folder},{"kind",folder?"directory":"file"},{"hidden",name.startsWith('.')},
            {"link",link},{"bytes",folder?0:qint64(metadata.st_size)},{"modified",qint64(metadata.st_mtim.tv_sec)*1000+metadata.st_mtim.tv_nsec/1000000}};
        if(S_ISREG(metadata.st_mode)&&FileTypes::knownImageName(name))row.insert("regularFile",true);
        entries.append(std::move(row));
        errno=0;
    }
    const auto error=errno;
    // The already-open descriptor gives the resolved directory without another
    // potentially blocking filesystem traversal for each successful listing.
    const auto descriptor=QByteArray("/proc/self/fd/")+QByteArray::number(dirfd(directory));
    char target[4096];const auto length=::readlink(descriptor.constData(),target,sizeof(target));
    QString openedPath;if(length>0&&length<qsizetype(sizeof(target)))openedPath=QFile::decodeName(QByteArray(target,length));
    closedir(directory);if(error)return failure(path,error,"enumerate");
    const auto evidence=openedPath.isEmpty()||openedPath.endsWith(QStringLiteral(" (deleted)"))?QVariantMap{}:mountEvidence(path,openedPath);
#endif
#ifdef Q_OS_WIN
    auto result=presentationMetadata?directoryReceipt(path,entries):QVariantMap{{"ok",true},{"path",path},{"entries",entries},{"kind","directory"}};
    result.insert("presentationPathTrusted",presentationPathTrusted);
    result.insert("mountEvidence",mountEvidence(path));return result;
#else
    return {{"ok",true},{"path",path},{"entries",entries},{"kind","directory"},{"mountEvidence",evidence}};
#endif
}

QVariantMap FileDirectorySnapshot::inspect(const QString &path){
    bool folder=false,regular=false;
#ifdef Q_OS_WIN
    const auto server=FileLocations::networkServer(path);
    if(!server.isEmpty()){
        const auto initialized=CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED);
        const auto release=qScopeGuard([&]{if(SUCCEEDED(initialized))CoUninitialize();});
        Microsoft::WRL::ComPtr<IShellItem> item;
        const auto native=QDir::toNativeSeparators("//"+server);
        auto status=SHCreateItemFromParsingName(reinterpret_cast<LPCWSTR>(native.utf16()),nullptr,IID_PPV_ARGS(&item));
        SFGAOF attributes=SFGAO_FOLDER;
        if(SUCCEEDED(status))status=item?item->GetAttributes(SFGAO_FOLDER,&attributes):E_UNEXPECTED;
        if(FAILED(status)||!(attributes&SFGAO_FOLDER)){
            auto result=failure(path,int(FAILED(status)?status:HRESULT_FROM_WIN32(ERROR_DIRECTORY)),"inspect-server");
            result.insert("missing",false);return result;
        }
        return {{"ok",true},{"exists",true},{"missing",false},{"folder",true},{"path",path},{"kind","server"}};
    }
    WIN32_FILE_ATTRIBUTE_DATA metadata{};const auto native=extended(path);
    if(!GetFileAttributesExW(reinterpret_cast<LPCWSTR>(native.utf16()),GetFileExInfoStandard,&metadata)){
        const auto code=GetLastError();auto result=failure(path,int(code),"inspect-entry");
        result.insert("missing",code==ERROR_FILE_NOT_FOUND||code==ERROR_PATH_NOT_FOUND||code==ERROR_DIRECTORY);return result;
    }
    folder=bool(metadata.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY);
    regular=!folder&&!(metadata.dwFileAttributes&FILE_ATTRIBUTE_DEVICE);
#else
    if(!FileLocations::networkServer(path).isEmpty()){
        auto result=FileLocations::resolveNetworkLocation(path);result.insert("folder",result.value("ok").toBool());
        result.insert("exists",result.value("ok").toBool());result.insert("missing",false);return result;
    }
    struct stat metadata{};const auto native=QFile::encodeName(path);
    if(::stat(native.constData(),&metadata)){
        const int code=errno;auto result=failure(path,code,"inspect-entry");result.insert("missing",code==ENOENT||code==ENOTDIR);return result;
    }
    folder=S_ISDIR(metadata.st_mode);regular=S_ISREG(metadata.st_mode);
#endif
    return {{"ok",QFileInfo(path).isReadable()},{"exists",true},{"missing",false},{"folder",folder},{"regular",regular},{"path",path}};
}
