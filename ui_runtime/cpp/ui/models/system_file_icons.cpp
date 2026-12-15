#include "system_file_icons.h"
#include "local_files.h"
#include "runtime/file_shell_commands.h"
#include "runtime/file_image_cache_store.h"
#include "runtime/native_bitmap_image.h"
#include "runtime/runtime_paths.h"
#include <QCryptographicHash>
#include <utility>
#include <QSysInfo>
#include <QBuffer>
#include <QScopeGuard>
#include "../theme/icons.h"
#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QIcon>
#include <QLibrary>
#include <QMimeDatabase>
#include <QImageReader>
#include <QPointer>
#include <QRunnable>
#include <QThreadPool>
#include <QAbstractEventDispatcher>
#include <QStandardPaths>
#include <array>
#include <vector>
#ifdef Q_OS_WIN
#include "runtime/update/native_io.h"
#include <qt_windows.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shlwapi.h>
#include <wrl/client.h>
#endif

static_assert(FileImageCacheStore::IconBatchRasterLimit==SystemFileIcons::ByteLimit,"Icon batch and presentation budgets must agree");
namespace {
QPointer<SystemFileIcons> &sharedSystemFileIcons(){static QPointer<SystemFileIcons> value;return value;}
struct Artwork {QImage image;QStringList names;bool associations=false;};
bool matchingArtworkStamp(const QString &kind,qint64 stored,qint64 requested){
    return kind.startsWith("type:")||stored==requested;
}
#ifndef Q_OS_WIN
struct GioApi {
    QLibrary library{"libgio-2.0.so.0"};
    template<class T>T symbol(const char *name){if(!library.isLoaded()){library.setLoadHints(QLibrary::PreventUnloadHint);library.load();}return reinterpret_cast<T>(library.resolve(name));}
    void *(*defaultApp)(const char *,int)=symbol<decltype(defaultApp)>("g_app_info_get_default_for_type");
    void *(*getIcon)(void *)=symbol<decltype(getIcon)>("g_app_info_get_icon");
    quintptr (*themedType)()=symbol<decltype(themedType)>("g_themed_icon_get_type");
    quintptr (*fileType)()=symbol<decltype(fileType)>("g_file_icon_get_type");
    int (*isType)(void *,quintptr)=symbol<decltype(isType)>("g_type_check_instance_is_a");
    const char *const *(*names)(void *)=symbol<decltype(names)>("g_themed_icon_get_names");
    void *(*iconFile)(void *)=symbol<decltype(iconFile)>("g_file_icon_get_file");
    char *(*filePath)(void *)=symbol<decltype(filePath)>("g_file_get_path");
    void (*freeMemory)(void *)=symbol<decltype(freeMemory)>("g_free");
    void (*unref)(void *)=symbol<decltype(unref)>("g_object_unref");
    void *(*monitor)()=symbol<decltype(monitor)>("g_app_info_monitor_get");
    quintptr (*connectSignal)(void *,const char *,void (*)(),void *,void *,int)=symbol<decltype(connectSignal)>("g_signal_connect_data");
    void (*disconnectSignal)(void *,quintptr)=symbol<decltype(disconnectSignal)>("g_signal_handler_disconnect");
};
GioApi &gio(){static GioApi value;return value;}
QImage iconFile(const QString &path,int side){
    if(!QDir::isAbsolutePath(path)||path.startsWith("//")||QFileInfo(path).size()>16*1024*1024)return {};
    QImageReader reader(path);const auto size=reader.size();if(!size.isValid()||qint64(size.width())*size.height()>1024*1024)return {};
    reader.setScaledSize(size.scaled(side,side,Qt::KeepAspectRatio));return reader.read();
}
#endif
struct SpecialFolder {
    QStandardPaths::StandardLocation location;const char *theme;
#ifdef Q_OS_WIN
    const KNOWNFOLDERID *native;
#endif
};
const auto &specialFolders(){
    static const std::array<SpecialFolder,7> values={{
#ifdef Q_OS_WIN
      {QStandardPaths::DesktopLocation,"user-desktop",&FOLDERID_Desktop},
      {QStandardPaths::DocumentsLocation,"folder-documents",&FOLDERID_Documents},
      {QStandardPaths::DownloadLocation,"folder-download",&FOLDERID_Downloads},
      {QStandardPaths::MusicLocation,"folder-music",&FOLDERID_Music},
      {QStandardPaths::PicturesLocation,"folder-pictures",&FOLDERID_Pictures},
      {QStandardPaths::MoviesLocation,"folder-videos",&FOLDERID_Videos},
      {QStandardPaths::HomeLocation,"user-home",&FOLDERID_Profile}
#else
      {QStandardPaths::DesktopLocation,"user-desktop"},{QStandardPaths::DocumentsLocation,"folder-documents"},
      {QStandardPaths::DownloadLocation,"folder-download"},{QStandardPaths::MusicLocation,"folder-music"},
      {QStandardPaths::PicturesLocation,"folder-pictures"},{QStandardPaths::MoviesLocation,"folder-videos"},
      {QStandardPaths::HomeLocation,"user-home"}
#endif
    }};
    return values;
}
QString folderIdentity(const QString &path){
    return LocalFiles::pathIdentity(path);
}
QString category(const QString &path,bool folder){
    if(path=="@computer")return "computer";
    if(folder){
        const auto normalized=QDir::fromNativeSeparators(path);
#ifdef Q_OS_WIN
        if(normalized.size()==3&&normalized[1]==':'&&normalized[2]=='/')return "drive:"+normalized.toUpper();
#else
        if(normalized=="/")return "drive:/";
#endif
        return {};
    }
    if(Icons::archiveName(path))return {};
    const auto info=QFileInfo(path);const auto suffix=info.suffix().toLower();
#ifdef Q_OS_WIN
    static const QStringList itemArtwork={"lnk","url","appref-ms","library-ms","search-ms","ico","icl","cpl","msc","scr","dll"};
    if(QDir::isAbsolutePath(path)&&itemArtwork.contains(suffix))return "item:"+LocalFiles::pathIdentity(path);
#endif
    static const QStringList plainNames={".gitignore",".gitattributes",".gitmodules",".editorconfig"};
    // Text-based formats with their own application (HTML, scripts, etc.)
    // retain native associations; inheritance from text/plain is too broad.
    if(suffix=="txt"||suffix=="log"||suffix=="text"||suffix.size()>128||plainNames.contains(info.fileName().toLower()))return {};
    if(suffix=="exe"&&QDir::isAbsolutePath(path))return "application:"+LocalFiles::pathIdentity(path);
    return "type:"+suffix;
}
Artwork load(const QString &path,const QString &kind,int side){
    Artwork result;
    if(kind.startsWith("special:")){
        for(const auto &folder:specialFolders())if(kind==QString("special:%1").arg(int(folder.location))){
#ifdef Q_OS_WIN
            PIDLIST_ABSOLUTE id=nullptr;
            if(SUCCEEDED(SHGetKnownFolderIDList(*folder.native,KF_FLAG_DONT_VERIFY,nullptr,&id))){
                SHFILEINFOW info{};
                if(SHGetFileInfoW(reinterpret_cast<LPCWSTR>(id),0,&info,sizeof(info),SHGFI_PIDL|SHGFI_ICON|SHGFI_LARGEICON)&&info.hIcon){
                    result.image=QImage::fromHICON(info.hIcon);DestroyIcon(info.hIcon);
                }
                CoTaskMemFree(id);
            }
#else
            result.names={QString::fromLatin1(folder.theme)};
#endif
            return result;
        }
    }
#ifdef Q_OS_WIN
    SHSTOCKICONID stock=SIID_INVALID;
    if(kind=="computer")stock=SIID_DESKTOPPC;
    else if(kind.startsWith("drive:")){
        const auto root=QDir::toNativeSeparators(path);const auto type=GetDriveTypeW(reinterpret_cast<LPCWSTR>(root.utf16()));
        stock=type==DRIVE_REMOTE?SIID_DRIVENET:type==DRIVE_REMOVABLE?SIID_DRIVEREMOVE:type==DRIVE_CDROM?SIID_DRIVECD:type==DRIVE_RAMDISK?SIID_DRIVERAM:SIID_DRIVEFIXED;
    }
    HICON icon=nullptr;
    if(stock!=SIID_INVALID){
        SHSTOCKICONINFO info{};info.cbSize=sizeof(info);
        if(SUCCEEDED(SHGetStockIconInfo(stock,SHGSI_ICONLOCATION,&info)))SHDefExtractIconW(info.szPath,info.iIcon,0,&icon,nullptr,MAKELONG(side,0));
        if(!icon&&SUCCEEDED(SHGetStockIconInfo(stock,SHGSI_ICON|SHGSI_LARGEICON,&info)))icon=info.hIcon;
    }else if(kind.startsWith("item:")){
        const auto native=QDir::toNativeSeparators(path);
        Microsoft::WRL::ComPtr<IShellItemImageFactory> factory;
        if(SUCCEEDED(SHCreateItemFromParsingName(reinterpret_cast<LPCWSTR>(native.utf16()),nullptr,IID_PPV_ARGS(&factory)))){
            HBITMAP bitmap=nullptr;
            if(SUCCEEDED(factory->GetImage(SIZE{side,side},SIIGBF_ICONONLY|SIIGBF_BIGGERSIZEOK,&bitmap))&&bitmap){result.image=NativeBitmapImage::fromHandle(bitmap,256);DeleteObject(bitmap);if(!result.image.isNull())return result;}
        }
        SHFILEINFOW info{};
        if(SHGetFileInfoW(reinterpret_cast<LPCWSTR>(native.utf16()),0,&info,sizeof(info),SHGFI_ICON|SHGFI_LARGEICON|SHGFI_ADDOVERLAYS))icon=info.hIcon;
    }else if(kind.startsWith("application:")){
        // Resource extraction is data-only and confined to the cancellable
        // disposable helper, including mapped drives and UNC executables.
        const auto native=QDir::toNativeSeparators(path);
        SHDefExtractIconW(reinterpret_cast<LPCWSTR>(native.utf16()),0,0,&icon,nullptr,MAKELONG(side,0));
        if(!icon){
            SHSTOCKICONINFO info{};info.cbSize=sizeof(info);
            if(SUCCEEDED(SHGetStockIconInfo(SIID_APPLICATION,SHGSI_ICONLOCATION,&info)))
                SHDefExtractIconW(info.szPath,info.iIcon,0,&icon,nullptr,MAKELONG(side,0));
            if(!icon&&SUCCEEDED(SHGetStockIconInfo(SIID_APPLICATION,SHGSI_ICON|SHGSI_LARGEICON,&info)))icon=info.hIcon;
        }
    }else {
        const auto extension='.'+QFileInfo(path).suffix();wchar_t location[32768]{};DWORD length=32768;
        if(SUCCEEDED(AssocQueryStringW(ASSOCF_INIT_IGNOREUNKNOWN,ASSOCSTR_DEFAULTICON,reinterpret_cast<LPCWSTR>(extension.utf16()),nullptr,location,&length))){
            wchar_t expanded[32768]{};const auto count=ExpandEnvironmentStringsW(location,expanded,32768);
            if(count>0&&count<=32768){
                const int index=PathParseIconLocationW(expanded);auto file=QString::fromWCharArray(expanded);
                if(file=="%1"&&kind.startsWith("application:"))file=path;
                // Read local icon resources as data, never instantiate registered IExtractIcon handlers.
                const auto normalized=QDir::fromNativeSeparators(file);
                const auto root=QDir::toNativeSeparators(normalized.left(3));
                const auto drive=GetDriveTypeW(reinterpret_cast<LPCWSTR>(root.utf16()));
                if(QDir::isAbsolutePath(file)&&!normalized.startsWith("//")&&(drive==DRIVE_FIXED||drive==DRIVE_RAMDISK)&&
                    NativeUpdate::plainPath(std::filesystem::u8path(file.toUtf8().constData())))
                    SHDefExtractIconW(reinterpret_cast<LPCWSTR>(file.utf16()),index,0,&icon,nullptr,MAKELONG(side,0));
            }
        }
    }
    if(!icon&&kind.startsWith("type:")){
        // Ask the Shell for the registered type icon even before any instance
        // has been opened. This also resolves indirect/default icon resources.
        const auto extension='.'+QFileInfo(path).suffix();SHFILEINFOW info{};
        if(SHGetFileInfoW(reinterpret_cast<LPCWSTR>(extension.utf16()),FILE_ATTRIBUTE_NORMAL,&info,sizeof(info),
                         SHGFI_USEFILEATTRIBUTES|SHGFI_ICON|SHGFI_LARGEICON))icon=info.hIcon;
    }
    if(icon){result.image=QImage::fromHICON(icon);DestroyIcon(icon);}
#else
    if(kind=="computer")result.names={"computer"};
    else if(kind.startsWith("drive:"))result.names={"drive-harddisk"};
    else {
        result.associations=true;
        const auto mime=QMimeDatabase().mimeTypeForFile(path,QMimeDatabase::MatchExtension);
        const auto &api=gio();
        if(api.defaultApp&&api.getIcon&&api.themedType&&api.isType&&api.names&&api.unref){
            if(auto *app=api.defaultApp(mime.name().toUtf8().constData(),0)){
                if(auto *icon=api.getIcon(app);icon){
                    if(api.isType(icon,api.themedType())){if(const auto values=api.names(icon))for(int n=0;values[n]&&n<32;++n)result.names.append(QString::fromUtf8(values[n]));}
                    else if(api.fileType&&api.iconFile&&api.filePath&&api.freeMemory&&api.isType(icon,api.fileType()))if(auto *file=api.iconFile(icon))if(auto *name=api.filePath(file)){result.image=iconFile(QString::fromUtf8(name),side);api.freeMemory(name);}
                }
                api.unref(app);
            }
        }
        result.names<<mime.iconName()<<mime.genericIconName();
    }
    Q_UNUSED(side);
#endif
    return result;
}
QImage resolvedArtwork(const Artwork &result,int side,const QImage &previous={}){
    QImage image=result.image;
    if(image.isNull())for(const auto &name:result.names)if(QIcon::hasThemeIcon(name)){image=QIcon::fromTheme(name).pixmap(side).toImage();if(!image.isNull())break;}
    if(image.isNull())image=previous;
    if(!image.isNull()&&(image.width()>side||image.height()>side))image=image.scaled(side,side,Qt::KeepAspectRatio,Qt::SmoothTransformation);
    return Icons::visibleArtwork(image);
}
}
SystemFileIcons *SystemFileIcons::instance(){auto &value=sharedSystemFileIcons();if(!value)value=new SystemFileIcons(qApp);return value;}
void SystemFileIcons::retireApplicationResources(){
    auto &value=sharedSystemFileIcons();
    if(auto *owner=value.data()){value.clear();delete owner;}
}
SystemFileIcons::SystemFileIcons(QObject *parent):QObject(parent){
    m_workers=new QThreadPool(this);m_workers->setMaxThreadCount(1);m_workers->setExpiryTimeout(1000);m_workers->setObjectName("systemArtworkWorkers");
    m_cacheWorkers=new QThreadPool(this);m_cacheWorkers->setMaxThreadCount(1);m_cacheWorkers->setExpiryTimeout(1000);m_cacheWorkers->setObjectName("systemArtworkCacheWorker");
    qApp->installNativeEventFilter(this);m_nativeFilterInstalled=true;
    if(auto *dispatcher=QAbstractEventDispatcher::instance(qApp->thread()))
        connect(dispatcher,&QObject::destroyed,this,[this]{m_nativeFilterInstalled=false;},Qt::DirectConnection);
    connect(qApp,&QCoreApplication::aboutToQuit,this,&SystemFileIcons::shutdown);
}
SystemFileIcons::~SystemFileIcons(){
    shutdown();
#ifndef Q_OS_WIN
    if(m_monitor){const auto &api=gio();if(m_monitorConnection)api.disconnectSignal(m_monitor,m_monitorConnection);api.unref(m_monitor);}
#endif
}
void SystemFileIcons::shutdown(){
    if(m_shuttingDown)return;m_shuttingDown=true;
    if(m_nativeFilterInstalled&&qApp){qApp->removeNativeEventFilter(this);m_nativeFilterInstalled=false;}
    // Stop native reads before admitting the final cache writes. Queued reads
    // have no shutdown value and must not hold the process behind the updater.
    // Running helpers observe the same cancellation token and retire normally.
    m_cancel->store(true);m_artworkFlights.clear();m_artworkFlightCount=0;m_untrackedArtwork=0;m_workers->clear();m_cacheWorkers->clear();flushPendingWrites();
    m_workers->waitForDone(5000);m_cacheWorkers->waitForDone(5000);
}
void SystemFileIcons::startAssociationMonitor(){
    if(m_monitorStarted)return;m_monitorStarted=true;
#ifndef Q_OS_WIN
    const auto &api=gio();if(!api.monitor||!api.connectSignal||!api.disconnectSignal||!api.unref)return;
    m_monitor=api.monitor();if(!m_monitor)return;
    const auto callback=+[](void *,void *data){QPointer<SystemFileIcons> owner(static_cast<SystemFileIcons *>(data));QMetaObject::invokeMethod(qApp,[owner]{if(owner)owner->invalidate();},Qt::QueuedConnection);};
    m_monitorConnection=api.connectSignal(m_monitor,"changed",reinterpret_cast<void (*)()>(callback),this,nullptr,0);
#endif
}
void SystemFileIcons::invalidate(){
    if(m_shuttingDown)return;
    // The on-disk stamp describes the OS, Qt and theme name, not the shell's
    // current association generation. Do not trust it after a live change.
    m_diskInvalidated=true;
    m_dirtyWrites.clear();m_writeCancel->store(true);m_writeCancel=std::make_shared<std::atomic_bool>(false);
    ++m_revision;m_catalogQueried=false;m_cancel->store(true);m_cancel=std::make_shared<std::atomic_bool>(false);m_pending.clear();m_artworkFlights.clear();m_artworkFlightCount=0;m_untrackedArtwork=0;
    if(m_warming){m_warming=false;m_diskReady=false;ensurePersistentCache();}emit changed();
}
bool SystemFileIcons::publishArtwork(const QString &key,const QString &kind,const QImage &image,int side,qint64 stamp,quint64 revision,const QByteArray &persistedStamp){
    if(revision!=m_revision)return false;
    auto *previous=m_cache.object(key);
    if(image.isNull()){
        if(previous&&!previous->image.isNull()&&matchingArtworkStamp(kind,previous->contentStamp,stamp))previous->revision=revision;
        return false;
    }
    const bool altered=!previous||previous->image!=image||previous->side!=side||previous->contentStamp!=stamp;
    const auto persisted=!persistedStamp.isEmpty()?persistedStamp:(previous&&!altered&&previous->persistedStamp==m_diskStamp?previous->persistedStamp:QByteArray());
    const auto cost=qMax(1,int((image.sizeInBytes()+key.size()*2+128+1023)/1024));
    m_cache.insert(key,new Entry{image,side,revision,persisted,stamp},cost);
    if(persisted.isEmpty())persist(key,kind,image,side);
    return true;
}
void SystemFileIcons::whenCacheReady(QObject *owner,std::function<void()> ready){
    ensurePersistentCache();if(!owner||!ready)return;if(cacheReady()){ready();return;}
    m_cacheWaiters.append({owner,std::move(ready)});
}
bool SystemFileIcons::preparePresentationItem(const QString &path,qint64 contentStamp,int physicalSide){
    const auto kind=category(path,false);if(kind.isEmpty())return true;
    const int side=physicalSide<=64?64:physicalSide<=128?128:256;
    request(path,false,side,true,contentStamp);
    const auto *entry=m_cache.object(kind+'|'+QIcon::themeName());
    const auto stamp=(kind.startsWith("application:")||kind.startsWith("item:"))?contentStamp:0;
    return entry&&entry->revision==m_revision&&!entry->image.isNull()&&entry->side>=side&&matchingArtworkStamp(kind,entry->contentStamp,stamp);
}
std::shared_ptr<SystemFileIcons::ArtworkFlight> SystemFileIcons::artworkFlight(const QString &key,int side,qint64 stamp,bool cacheOnly)const{
    for(const auto &flight:m_artworkFlights.value(key))
        if(flight->side==side&&flight->stamp==stamp&&flight->cacheOnly==cacheOnly&&!flight->canceled.load()&&flight->waiters.size()<16)return flight;
    return {};
}
std::shared_ptr<SystemFileIcons::ArtworkFlight> SystemFileIcons::beginArtworkFlight(const QString &key,int side,qint64 stamp,bool cacheOnly){
    auto flight=std::make_shared<ArtworkFlight>();flight->key=key;flight->side=side;flight->stamp=stamp;
    flight->cacheOnly=cacheOnly;flight->sequence=++m_artworkSequence;
    if(m_artworkFlightCount<128){flight->tracked=true;++m_artworkFlightCount;m_artworkFlights[key].append(flight);m_pending.insert(key);}
    else ++m_untrackedArtwork;
    return flight;
}
void SystemFileIcons::finishArtworkFlight(const std::shared_ptr<ArtworkFlight> &flight){
    if(flight->tracked){auto it=m_artworkFlights.find(flight->key);if(it==m_artworkFlights.end())return;
        it->removeAll(flight);--m_artworkFlightCount;if(it->isEmpty()){m_artworkFlights.erase(it);m_pending.remove(flight->key);}}
    else --m_untrackedArtwork;
    const auto waiters=std::move(flight->waiters);for(const auto &waiter:waiters)if(waiter)waiter();
}
void SystemFileIcons::attachOwner(const std::shared_ptr<ArtworkFlight> &flight,QObject *owner){
    if(!owner){flight->anonymous=true;return;}
    if(!m_visibleOwners.contains(owner)){m_visibleOwners.insert(owner);connect(owner,&QObject::destroyed,this,[this,owner]{setVisibleWanted(owner,{});m_visibleOwners.remove(owner);});}
    for(const auto &existing:std::as_const(flight->owners))if(existing==owner)return;
    if(flight->owners.size()>=16){flight->anonymous=true;return;}
    flight->owners.append(owner);
}
void SystemFileIcons::setVisibleWanted(QObject *owner,const QVariantList &items){
    if(!owner||m_shuttingDown)return;
    QSet<const ArtworkFlight *> visibleFlights;QVariantList wanted;int bytes=0;
    for(const auto &item:items){const auto row=item.toMap();const auto path=row.value("path").toString();
        if(path.isEmpty()||path.size()>32768)continue;
        auto kind=category(path,row.value("folder").toBool());if(kind.isEmpty()&&row.value("folder").toBool())kind=m_specialFolders.value(folderIdentity(path));
        if(kind.isEmpty())continue;const auto key=kind+'|'+QIcon::themeName();
        // Preserve already admitted visible work even beyond this scan's
        // bounded prefetch slice. Only tracked keys can enlarge this set.
        const int requested=qBound(1,row.value("side",64).toInt(),256),side=requested<=64?64:requested<=128?128:256;
        const qint64 stamp=(kind.startsWith("application:")||kind.startsWith("item:"))?row.value("modified").toLongLong():0;
        const auto existing=m_artworkFlights.constFind(key);if(existing!=m_artworkFlights.cend())for(const auto &flight:*existing)
            if(flight->side==side&&flight->stamp==stamp)visibleFlights.insert(flight.get());
        if(wanted.size()>=64)continue;
        const int cost=(key.size()+path.size())*2;if(cost>256*1024-bytes)continue;bytes+=cost;wanted.append(row);
    }
    for(auto at=m_artworkFlights.begin();at!=m_artworkFlights.end();++at)for(const auto &flight:at.value()){
        if(visibleFlights.contains(flight.get()))continue;
        for(auto it=flight->owners.begin();it!=flight->owners.end();)if(!*it||*it==owner)it=flight->owners.erase(it);else ++it;
        if(!flight->anonymous&&flight->owners.isEmpty())flight->canceled.store(true);
    }
    for(const auto &item:wanted){const auto row=item.toMap();request(row.value("path").toString(),row.value("folder").toBool(),row.value("side").toInt(),true,row.value("modified").toLongLong(),owner);}
}
bool SystemFileIcons::preparePresentation(const QVariantList &items,QObject *owner,std::function<bool()> valid,std::function<void()> ready,bool cacheOnly){
    struct Item {QString path,kind,key;qint64 stamp=0;int side=64;};
    if(!owner||!ready)return false;QList<Item> selected;QList<std::shared_ptr<ArtworkFlight>> shared;QSet<QString> seen;qint64 workBytes=0;
    for(const auto &value:items){const auto item=value.toMap();const auto path=item.value("path").toString();
        if(path.isEmpty()||path.size()>32768||seen.contains(path))continue;seen.insert(path);
        const auto kind=category(path,false);if(kind.isEmpty())continue;const int requested=qBound(1,item.value("side",64).toInt(),256),side=requested<=64?64:requested<=128?128:256;
        const auto key=kind+'|'+QIcon::themeName();const qint64 stamp=(kind.startsWith("application:")||kind.startsWith("item:"))?item.value("modified").toLongLong():0;const auto *entry=m_cache.object(key);
        if(entry&&entry->revision==m_revision&&!entry->image.isNull()&&entry->side>=side&&matchingArtworkStamp(kind,entry->contentStamp,stamp))continue;
        if(const auto flight=artworkFlight(key,side,stamp,cacheOnly)){if(!shared.contains(flight))shared.append(flight);continue;}
        if(kind.startsWith("type:")){
            auto existing=std::find_if(selected.begin(),selected.end(),[&key](const Item &candidate){return candidate.key==key;});
            if(existing!=selected.end()){
                const qint64 extra=qint64(side)*side*4-qint64(existing->side)*existing->side*4;
                if(extra>0&&workBytes+extra<=ByteLimit){existing->side=side;workBytes+=extra;}
                continue;
            }
        }
        if(selected.size()>=qMax(0,128-m_artworkFlightCount)||selected.size()>=64)return false;
        const qint64 bytes=qint64(side)*side*4;if(workBytes+bytes>ByteLimit)return false;workBytes+=bytes;
        selected.append({path,kind,key,stamp,side});
    }
    if(selected.isEmpty()&&shared.isEmpty()){ready();return true;}
    QList<std::shared_ptr<ArtworkFlight>> started;for(const auto &item:selected)started.append(beginArtworkFlight(item.key,item.side,item.stamp,cacheOnly));
    for(const auto &flight:shared)attachOwner(flight,owner);for(const auto &flight:started)attachOwner(flight,owner);
    struct Completion {int pending=0;QPointer<QObject> owner;QMetaObject::Connection retired;std::function<bool()> valid;std::function<void()> ready;
        ~Completion(){QObject::disconnect(retired);}};
    const auto completion=std::make_shared<Completion>();completion->pending=shared.size()+started.size();completion->owner=owner;
    completion->valid=std::move(valid);completion->ready=std::move(ready);
    if(!shared.isEmpty())completion->retired=connect(owner,&QObject::destroyed,qApp,[weak=std::weak_ptr<Completion>(completion)]{if(auto state=weak.lock()){state->valid={};state->ready={};}});
    const auto finished=[completion]{if(--completion->pending==0){QObject::disconnect(completion->retired);
        if(completion->owner&&(!completion->valid||completion->valid())&&completion->ready)completion->ready();}};
    for(const auto &flight:shared)flight->waiters.append(finished);for(const auto &flight:started)flight->waiters.append(finished);
    if(selected.isEmpty())return true;
    const auto revision=m_revision;const auto cancel=m_cancel;const auto diskStamp=m_diskStamp;const bool diskTrusted=!m_diskInvalidated;const QPointer<SystemFileIcons> guard=this;++m_submitted;
    const auto finish=[guard,selected,started,revision,diskStamp](QVariantList rows){
        QMetaObject::invokeMethod(qApp,[guard,selected,started,rows=std::move(rows),revision,diskStamp]()mutable{
            if(!guard||guard->m_revision!=revision)return;
            for(int i=0;i<selected.size();++i){const auto &item=selected[i];const auto row=rows.value(i).toMap();if(!row.value("ok").toBool()||started[i]->superseded)continue;
                const bool cached=row.value("cached").toBool();Artwork result;if(cached)result.image=row.value("image").value<QImage>();else {const auto encoded=row.value("image").toString();if(encoded.size()<=768*1024)result.image=QImage::fromData(QByteArray::fromBase64(encoded.toLatin1()),"PNG");result.names=row.value("names").toStringList();result.associations=row.value("associations").toBool();}
                const int side=row.value("side",item.side).toInt();const auto image=resolvedArtwork(result,side);
                if(!image.isNull())for(const auto &other:guard->m_artworkFlights.value(item.key))if(other->sequence<started[i]->sequence&&(other->stamp!=item.stamp||other->side<=side))other->superseded=true;
                guard->publishArtwork(item.key,item.kind,image,side,item.stamp,revision,cached?diskStamp:QByteArray());if(result.associations)guard->startAssociationMonitor();}
            for(const auto &flight:started){guard->finishArtworkFlight(flight);if(!guard)return;}emit guard->changed();
        },Qt::QueuedConnection);
    };
    const auto directShell=[this,selected,cancel,finish]{
        QVariantList request;for(const auto &item:selected)request.append(QVariantMap{{"path",item.path},{"kind",item.kind},{"side",item.side}});
        m_workers->start(QRunnable::create([cancel,finish,request=std::move(request)]{
            const auto rows=FileShellCommands::readArtworkBatchInWorker(request,cancel).value("rows").toList();if(!cancel->load())finish(rows);
        }));
    };
    auto *cacheJob=QRunnable::create([guard,selected,revision,cancel,diskStamp,diskTrusted,cacheOnly,finish]()mutable{
        QVariantList rows;rows.resize(selected.size());QVariantList request;QList<int> missing;
        QList<FileImageCacheStore::IconRead> diskRequests;if(diskTrusted)for(const auto &item:selected)
            diskRequests.append({QCryptographicHash::hash(item.key.toUtf8(),QCryptographicHash::Sha256),item.side});
        const auto cachedRows=diskTrusted?FileImageCacheStore::readIcons(diskRequests,diskStamp,cancel):QList<FileImageCacheStore::Entry>{};
        for(int i=0;i<selected.size();++i){if(cancel->load())return;const auto &item=selected[i];const auto cached=cachedRows.value(i);
            if(!cached.image.isNull()&&matchingArtworkStamp(item.kind,cached.metadata.value("contentStamp").toLongLong(),item.stamp))rows[i]=QVariantMap{{"ok",true},{"cached",true},{"image",cached.image},{"side",cached.side}};
            else {missing.append(i);request.append(QVariantMap{{"path",item.path},{"kind",item.kind},{"side",item.side}});}}
        if(cancel->load())return;
        if(cacheOnly||request.isEmpty()){finish(std::move(rows));return;}
        QMetaObject::invokeMethod(qApp,[guard,revision,cancel,finish,request=std::move(request),missing=std::move(missing),rows=std::move(rows)]()mutable{
            if(!guard||guard->m_revision!=revision||cancel->load())return;
            guard->m_workers->start(QRunnable::create([cancel,finish,request=std::move(request),missing=std::move(missing),rows=std::move(rows)]()mutable{
                const auto shell=FileShellCommands::readArtworkBatchInWorker(request,cancel).value("rows").toList();for(int i=0;i<missing.size();++i)rows[missing[i]]=shell.value(i);
                if(!cancel->load())finish(std::move(rows));
            }));
        },Qt::QueuedConnection);
    });
    if(cacheOnly)m_cacheWorkers->start(cacheJob);
    else if(!m_cacheWorkers->tryStart(cacheJob)){delete cacheJob;directShell();}
    return true;
}
void SystemFileIcons::ensurePersistentCache(){
    if(m_shuttingDown)return;
    const auto root=RuntimePaths::iconCacheDirectory();
    const auto stamp=QCryptographicHash::hash(QByteArray("CRF.SystemArtwork.v3|")+QSysInfo::kernelVersion().toUtf8()+'|'+QT_VERSION_STR+'|'+QIcon::themeName().toUtf8(),QCryptographicHash::Sha256);
    if(m_diskRoot==root&&m_diskStamp==stamp&&(m_diskReady||m_warming))return;
    if(m_diskRoot!=root||m_diskStamp!=stamp){
        m_dirtyWrites.clear();m_writeCancel->store(true);m_writeCancel=std::make_shared<std::atomic_bool>(false);
        m_cancel->store(true);m_cancel=std::make_shared<std::atomic_bool>(false);++m_revision;m_pending.clear();m_artworkFlights.clear();m_artworkFlightCount=0;m_untrackedArtwork=0;
        if(m_diskRoot!=root){m_cache.clear();m_specialFolders.clear();}m_catalogQueried=false;m_catalogLoaded=0;
        m_diskRoot=root;m_diskStamp=stamp;m_diskReady=false;m_warming=false;
    }
    m_warming=true;m_pending.insert("@persistent-cache");const auto revision=m_revision;const auto cancel=m_cancel;const bool diskTrusted=!m_diskInvalidated;const QPointer<SystemFileIcons> guard=this;
    m_cacheWorkers->start(QRunnable::create([guard,root,stamp,revision,cancel,diskTrusted]{
        auto publish=[guard,root,stamp,revision,cancel](QList<FileImageCacheStore::Entry> entries){
        QMetaObject::invokeMethod(qApp,[guard,root,stamp,revision,cancel,entries=std::move(entries)]{
            if(!guard||cancel->load()||guard->m_revision!=revision)return;
            if(RuntimePaths::iconCacheDirectory()!=root){guard->m_warming=false;guard->m_diskReady=false;guard->ensurePersistentCache();return;}
            for(auto at=entries.crbegin();at!=entries.crend();++at){const auto &entry=*at;
                auto key=entry.metadata.value("cacheKey").toString();if(key.isEmpty()||key.size()>65536||QCryptographicHash::hash(key.toUtf8(),QCryptographicHash::Sha256)!=entry.key)continue;
                auto kind=entry.metadata.value("kind").toString();qint64 contentStamp=entry.metadata.value("contentStamp").toLongLong();bool migrated=false;
                if(kind.startsWith("item:")||kind.startsWith("application:")){
                    const auto prefix=kind.startsWith("item:")?QStringLiteral("item:"):QStringLiteral("application:");
                    const auto normalized=prefix+LocalFiles::pathIdentity(kind.mid(prefix.size()));
                    if(normalized!=kind&&key.startsWith(kind+'|')){key=normalized+key.mid(kind.size());kind=normalized;migrated=true;}
                }
                if((kind.startsWith("item:")||kind.startsWith("application:"))&&!entry.metadata.contains("contentStamp")){
                    const int separator=key.lastIndexOf('|');bool ok=false;const auto legacy=key.mid(separator+1).toLongLong(&ok);
                    if(ok&&separator>=kind.size()+1){contentStamp=legacy;key.truncate(separator);migrated=true;}
                }
                const auto *previous=guard->m_cache.object(key);if(previous&&previous->revision==revision)continue;
                const auto image=previous&&previous->side>entry.side?previous->image:entry.image;const int side=previous?qMax(previous->side,entry.side):entry.side;
                const int cost=qMax(1,int((image.sizeInBytes()+key.size()*2+128+1023)/1024));
                const int oldCost=previous?qMax(1,int((previous->image.sizeInBytes()+key.size()*2+128+1023)/1024)):0;
                if(cost>guard->m_cache.maxCost()-guard->m_cache.totalCost()+oldCost)continue;
                const auto persisted=previous&&previous->side>entry.side?previous->persistedStamp:(migrated?QByteArray():stamp);
                guard->m_cache.insert(key,new Entry{image,side,revision,persisted,contentStamp},cost);
                if(guard->m_catalogLoaded!=revision&&kind.startsWith("special:")&&key.startsWith(kind+'|'))for(const auto &alias:entry.metadata.value("aliases").toStringList())
                    if(guard->m_specialFolders.size()<64&&alias.size()<=32768&&QDir::isAbsolutePath(alias))guard->m_specialFolders.insert(folderIdentity(alias),kind);
            }
            guard->m_pending.remove("@persistent-cache");guard->m_warming=false;guard->m_diskReady=true;
            auto waiting=std::move(guard->m_cacheWaiters);guard->m_cacheWaiters.clear();
            for(auto &waiter:waiting)if(waiter.owner&&waiter.ready)waiter.ready();
            if(guard)emit guard->changed();
        },Qt::QueuedConnection);
        };
        bool delivered=false;
        QList<FileImageCacheStore::Entry> entries;
        if(diskTrusted&&!cancel->load()&&RuntimePaths::iconCacheDirectory()==root)
            entries=FileImageCacheStore::preload(FileImageCacheStore::Domain::Icons,stamp,ByteLimit,64,{},[&](const QList<FileImageCacheStore::Entry> &verified){delivered=true;publish(verified);});
        if(!delivered)publish(std::move(entries));
    }));
}
void SystemFileIcons::persist(const QString &key,const QString &kind,const QImage &image,int){
    if(image.isNull())return;
    for(auto at=m_dirtyWrites.begin();at!=m_dirtyWrites.end();)if(!m_cache.contains(at.key()))at=m_dirtyWrites.erase(at);else ++at;
    if(m_cache.contains(key))m_dirtyWrites.insert(key,kind.size());pumpWrites();
}
void SystemFileIcons::pumpWrites(){
    while(m_diskWrites<2&&!m_dirtyWrites.isEmpty()){
        auto at=m_dirtyWrites.begin();const auto key=at.key(),kind=key.left(at.value());m_dirtyWrites.erase(at);
        const auto *entry=m_cache.object(key);if(!entry||entry->image.isNull())continue;
        const auto image=entry->image;const int side=entry->side;const auto imageKey=image.cacheKey();
        QVariantMap metadata{{"cacheKey",key},{"kind",kind},{"contentStamp",entry->contentStamp}};QStringList aliases;
        if(kind.startsWith("special:"))for(auto it=m_specialFolders.cbegin();it!=m_specialFolders.cend();++it)if(it.value()==kind)aliases.append(it.key());
        if(!aliases.isEmpty())metadata.insert("aliases",aliases);
        const auto root=m_diskRoot;const auto stamp=m_diskStamp;const auto cancel=m_writeCancel;const QPointer<SystemFileIcons> guard=this;++m_diskWrites;
        m_cacheWorkers->start(QRunnable::create([guard,root,stamp,cancel,key,image,imageKey,side,metadata]{
            const bool saved=!cancel->load()&&RuntimePaths::iconCacheDirectory()==root&&FileImageCacheStore::write(FileImageCacheStore::Domain::Icons,QCryptographicHash::hash(key.toUtf8(),QCryptographicHash::Sha256),stamp,image,side,metadata);
            QMetaObject::invokeMethod(qApp,[guard,cancel,key,imageKey,stamp,side,saved]{if(!guard)return;--guard->m_diskWrites;
                if(saved&&!cancel->load())if(auto *entry=guard->m_cache.object(key);entry&&entry->side==side&&entry->image.cacheKey()==imageKey)entry->persistedStamp=stamp;
                guard->pumpWrites();
            },Qt::QueuedConnection);
        }));
    }
}
void SystemFileIcons::flushPendingWrites(){
    // Shutdown drains already decoded values; references share cache pixels.
    // This does not launch a decoder, poll the UI or retain a hidden widget.
    struct Write {QString key;QImage image;int side;QVariantMap metadata;};QList<Write> writes;
    for(auto at=m_dirtyWrites.cbegin();at!=m_dirtyWrites.cend();++at){
        const auto *entry=m_cache.object(at.key());if(!entry||entry->image.isNull())continue;
        const auto kind=at.key().left(at.value());QVariantMap metadata{{"cacheKey",at.key()},{"kind",kind},{"contentStamp",entry->contentStamp}};QStringList aliases;
        if(kind.startsWith("special:"))for(auto alias=m_specialFolders.cbegin();alias!=m_specialFolders.cend();++alias)if(alias.value()==kind)aliases.append(alias.key());
        if(!aliases.isEmpty())metadata.insert("aliases",aliases);
        writes.append({at.key(),entry->image,entry->side,metadata});
    }
    m_dirtyWrites.clear();if(writes.isEmpty())return;
    const auto root=m_diskRoot;const auto stamp=m_diskStamp;const auto cancel=m_writeCancel;
    m_cacheWorkers->start(QRunnable::create([root,stamp,cancel,writes=std::move(writes)]{
        for(const auto &write:writes){if(cancel->load()||RuntimePaths::iconCacheDirectory()!=root)break;
            FileImageCacheStore::write(FileImageCacheStore::Domain::Icons,QCryptographicHash::hash(write.key.toUtf8(),QCryptographicHash::Sha256),stamp,write.image,write.side,write.metadata);}
    }));
}
bool SystemFileIcons::nativeEventFilter(const QByteArray &,void *message,qintptr *){
    if(m_shuttingDown)return false;
#ifdef Q_OS_WIN
    const auto *event=static_cast<const MSG *>(message);if(event&&(event->message==WM_SETTINGCHANGE||event->message==WM_THEMECHANGED))invalidate();
#else
    Q_UNUSED(message);
#endif
    return false;
}
QVariantMap SystemFileIcons::artworkInHelper(const QString &path,const QString &kind,int side){
    if(!qApp||(!qApp->arguments().contains("--file-shell-host")&&!qApp->arguments().contains("--file-shell-artwork-host"))||side<1||side>256)return {{"ok",false}};
#ifdef Q_OS_WIN
    const auto initialized=CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED);
    const auto release=qScopeGuard([&]{if(SUCCEEDED(initialized))CoUninitialize();});
#endif
    const auto artwork=load(path,kind,side);QByteArray bytes;
    if(!artwork.image.isNull()){QBuffer buffer(&bytes);buffer.open(QIODevice::WriteOnly);if(!artwork.image.save(&buffer,"PNG")||bytes.size()>512*1024)return {{"ok",false}};}
    return {{"ok",true},{"image",QString::fromLatin1(bytes.toBase64())},{"names",artwork.names},{"associations",artwork.associations}};
}
QVariantMap SystemFileIcons::artworkBatchInHelper(const QVariantList &items){
    if(!qApp||(!qApp->arguments().contains("--file-shell-host")&&!qApp->arguments().contains("--file-shell-artwork-host"))||items.isEmpty()||items.size()>64)return {{"ok",false}};
    std::vector<QVariantMap> rows(size_t(items.size()));
    for(int i=0;i<items.size();++i){const auto item=items[i].toMap();const auto path=item.value("path").toString(),kind=item.value("kind").toString();const int side=item.value("side").toInt();
        if(path.isEmpty()||path.size()>32768||path.contains(QChar::Null)||kind.isEmpty()||kind.size()>32780||side<1||side>256)return {{"ok",false}};}
    QThreadPool pool;pool.setMaxThreadCount(qMin(8,items.size()));
    for(int i=0;i<items.size();++i){const auto item=items[i].toMap();pool.start(QRunnable::create([&,i,item]{rows[size_t(i)]=artworkInHelper(item.value("path").toString(),item.value("kind").toString(),item.value("side").toInt());}));}
    pool.waitForDone();QVariantList result;result.reserve(items.size());for(auto &row:rows)result.append(std::move(row));return {{"ok",true},{"rows",result}};
}
QVariantMap SystemFileIcons::folderCatalogInHelper(){
    if(!qApp||!qApp->arguments().contains("--file-shell-host"))return {{"ok",false}};
    QVariantMap paths;
    for(const auto &folder:specialFolders())for(const auto &path:QStandardPaths::standardLocations(folder.location))
        if(!path.isEmpty()&&path.size()<=32768&&paths.size()<64)paths.insert(folderIdentity(path),QString("special:%1").arg(int(folder.location)));
    return {{"ok",true},{"paths",paths}};
}
void SystemFileIcons::requestFolderCatalog(){
    if(m_catalogQueried||m_pending.contains("@folder-catalog")||m_pending.size()>=2)return;
    m_catalogQueried=true;m_pending.insert("@folder-catalog");++m_submitted;
    const QPointer<SystemFileIcons> guard=this;const auto cancel=m_cancel;const auto revision=m_revision;
    m_workers->start(QRunnable::create([guard,cancel,revision]{
        const auto reply=FileShellCommands::readArtworkCatalogInWorker(cancel);
        QMetaObject::invokeMethod(qApp,[guard,reply,revision]{
            if(!guard||guard->m_revision!=revision)return;guard->m_pending.remove("@folder-catalog");
            if(reply.value("ok").toBool()){
                guard->m_catalogLoaded=revision;guard->m_specialFolders.clear();
                const auto paths=reply.value("paths").toMap();
                for(auto it=paths.cbegin();it!=paths.cend();++it)if(guard->m_specialFolders.size()<64)guard->m_specialFolders.insert(it.key(),it.value().toString());
            }
            emit guard->changed();
        },Qt::QueuedConnection);
    }));
}
QImage SystemFileIcons::request(const QString &path,bool folder,int physicalSide,bool allowLoad,qint64 contentStamp,QObject *owner){
    if(path.size()>32768)return {};auto kind=category(path,folder);
    if(kind.isEmpty()&&(!folder||!QDir::isAbsolutePath(path)))return {};
    ensurePersistentCache();
    if(folder&&kind.isEmpty()){
        if(!QDir::isAbsolutePath(path))return {};
        if(allowLoad)requestFolderCatalog();kind=m_specialFolders.value(folderIdentity(path));
    }
    if(kind.isEmpty())return {};
    const auto key=kind+'|'+QIcon::themeName();const auto stamp=(kind.startsWith("application:")||kind.startsWith("item:"))?contentStamp:0;const int side=physicalSide<=64?64:physicalSide<=128?128:256;
    const auto *entry=m_cache.object(key);
    // A caller without a source timestamp cannot establish that a previously
    // shown image is stale. Preserve it as a provisional image while the
    // normal refresh runs; a known different timestamp must never reuse it.
    const QImage best=entry&&(!stamp||matchingArtworkStamp(kind,entry->contentStamp,stamp))?entry->image:QImage();
    if(entry&&entry->revision==m_revision&&entry->side>=side&&matchingArtworkStamp(kind,entry->contentStamp,stamp))return best;
    if(!allowLoad)return best;
    if(const auto existing=artworkFlight(key,side,stamp,false);existing&&!existing->canceled.load()){attachOwner(existing,owner);return best;}
    if(m_pending.size()>=2||m_artworkFlightCount>=128||m_artworkFlights.value(key).size()>=4)return best;
    const auto revision=m_revision;const auto cancel=m_cancel;QPointer<SystemFileIcons> guard(this);const auto flight=beginArtworkFlight(key,side,stamp,false);attachOwner(flight,owner);++m_submitted;
    const auto diskStamp=m_diskStamp;const bool diskTrusted=!m_diskInvalidated;
    const auto publish=[guard,key,kind,side,stamp,revision,flight,diskStamp](const Artwork &result,bool cached){
        QMetaObject::invokeMethod(qApp,[guard,key,kind,result,side,stamp,revision,flight,cached,diskStamp]{
            if(!guard||guard->m_revision!=revision)return;
            if(result.associations)guard->startAssociationMonitor();
            if(!flight->superseded&&!flight->canceled.load()){
                const auto image=resolvedArtwork(result,side);
                if(!image.isNull())for(const auto &other:guard->m_artworkFlights.value(key))
                    if(other->sequence<flight->sequence&&(other->stamp!=stamp||other->side<=side))other->superseded=true;
                guard->publishArtwork(key,kind,image,side,stamp,revision,cached?diskStamp:QByteArray());
            }
            guard->finishArtworkFlight(flight);if(guard)emit guard->changed();
        },Qt::QueuedConnection);
    };
    const auto launchShell=[guard,path,kind,side,revision,cancel,publish,flight]{
        if(!guard||guard->m_revision!=revision||cancel->load())return;
        if(flight->canceled.load()){guard->finishArtworkFlight(flight);if(guard)emit guard->changed();return;}
        guard->m_workers->start(QRunnable::create([path,kind,side,cancel,publish,flight]{
            if(cancel->load())return;if(flight->canceled.load()){publish({},false);return;}Artwork result;
            const auto reply=FileShellCommands::readArtworkInWorker(path,kind,side,cancel);const auto encoded=reply.value("image").toString();
            if(reply.value("ok").toBool()&&encoded.size()<=768*1024){result.image=QImage::fromData(QByteArray::fromBase64(encoded.toLatin1()),"PNG");result.names=reply.value("names").toStringList();result.associations=reply.value("associations").toBool();}
            if(!cancel->load())publish(result,false);
        }));
    };
    // A blocked cache transaction cannot hold a new interactive demand in its
    // queue. Its independent Shell lane supplies the same source icon instead.
    auto *cacheJob=QRunnable::create([key,kind,side,stamp,cancel,diskStamp,diskTrusted,publish,flight,launchShell]{
        if(diskTrusted&&!cancel->load()&&!flight->canceled.load()){
            const auto stored=FileImageCacheStore::read(FileImageCacheStore::Domain::Icons,QCryptographicHash::hash(key.toUtf8(),QCryptographicHash::Sha256),diskStamp,side);
            if(!stored.image.isNull()&&matchingArtworkStamp(kind,stored.metadata.value("contentStamp").toLongLong(),stamp)){
                Artwork result;result.image=stored.image;publish(result,true);return;
            }
        }
        QMetaObject::invokeMethod(qApp,launchShell,Qt::QueuedConnection);
    });
    if(!m_cacheWorkers->tryStart(cacheJob)){delete cacheJob;launchShell();}
    return best;
}
