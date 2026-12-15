#include "log_export.h"
#include "file_operation_history.h"
#include "generated_application_info.h"
#include "windowing/frameless_window.h"
#include "windowing/window_shadow_policy.h"
#include "process_stats_backend.h"
#include "file_thumbnail_cache.h"
#include "mapped_raster.h"
#include "windowing/native_shadow_bitmap.h"
#include "ui/theme/icons.h"
#include "ui/theme/pixel_paint.h"
#include "ui/theme/raster_icons.h"
#include <QCoreApplication>
#include <QDateTime>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QJsonObject>
#include <QJsonArray>
#include <QJsonDocument>
#include <QApplication>
#include <QWidget>
#include <QBackingStore>
#include <QImage>
#include <QWindow>
#include <QScreen>
#include <QSet>
#include <QSysInfo>
#include <QTemporaryFile>
#include <QThread>
#include <QtCore/qscopeguard.h>
#include <miniz.h>
#include <memory>
#include <algorithm>
#include <cwchar>
#ifdef Q_OS_WIN
#include <windows.h>
#include <dwmapi.h>
#elif defined(Q_OS_LINUX)
#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <sys/syscall.h>
#include <unistd.h>
#endif

namespace {
QJsonObject resourceSnapshot(){
    QJsonObject result{{"thumbnail_cache_bytes",double(FileThumbnailCache::memoryBytes())},
        {"native_menu_icon_bytes",double(Icons::nativeMenuIconCacheBytes())},
        {"material_cache_bytes",double(PixelPaint::materialCacheBytes())},
        {"glyph_cache_bytes",double(RasterIcons::memoryBytes())},
        {"shadow_cpu_bytes",double(NativeShadowBitmap::liveBytes())},
        {"thumbnail_source_bytes",double(MappedRaster::liveBytes(MappedRaster::Domain::ThumbnailSource))},
        {"page_reveal_bytes",double(MappedRaster::liveBytes(MappedRaster::Domain::PageReveal))},
        {"image_preview_bytes",double(MappedRaster::liveBytes(MappedRaster::Domain::ImagePreview))}};
    qint64 backing=0;int windows=0;
    for(auto *window:QApplication::topLevelWidgets()){
        if(!window->isVisible()||!window->windowHandle()||!window->windowHandle()->isExposed())continue;
        ++windows;
        if(auto *store=window->backingStore())
            if(auto *image=dynamic_cast<QImage *>(store->paintDevice()))backing+=image->sizeInBytes();
    }
    result.insert("visible_windows",windows);result.insert("visible_image_backing_bytes",double(backing));
    result.insert("limitations","Cache costs and backing bytes are not private residency; other allocations and GPU memory are not attributed.");
#ifdef Q_OS_WIN
    using SummaryFn=BOOL (WINAPI *)(HANDLE,DWORD,LPHEAP_SUMMARY);
    const auto summarize=reinterpret_cast<SummaryFn>(GetProcAddress(GetModuleHandleW(L"kernel32.dll"),"HeapSummary"));
    QJsonObject heaps{{"available",bool(summarize)}};
    if(summarize){
        HANDLE handles[128]{};const DWORD required=GetProcessHeaps(0,nullptr);
        const DWORD found=GetProcessHeaps(128,handles);quint64 allocated=0,committed=0,reserved=0;int accepted=0,failed=0;
        for(DWORD i=0;i<qMin<DWORD>(found,128);++i){HEAP_SUMMARY summary{};summary.cb=sizeof(summary);
            if(!summarize(handles[i],0,&summary)){++failed;continue;}
            ++accepted;allocated+=summary.cbAllocated;committed+=summary.cbCommitted;reserved+=summary.cbReserved;
        }
        heaps.insert("count",int(required));heaps.insert("sampled",accepted);heaps.insert("failed",failed);
        heaps.insert("complete",found>0&&found==required&&found<=128&&failed==0);
        heaps.insert("allocated_bytes",double(allocated));heaps.insert("committed_bytes",double(committed));heaps.insert("reserved_bytes",double(reserved));
    }
    result.insert("windows_heap",heaps);
#endif
    return result;
}
bool publishWithoutReplacement(const QString &source,const QString &target,QString &error){
#ifdef Q_OS_WIN
    if(MoveFileExW(reinterpret_cast<LPCWSTR>(source.utf16()),reinterpret_cast<LPCWSTR>(target.utf16()),0))return true;
    error=QString("Archive publication failed (Windows error %1)").arg(GetLastError());return false;
#elif defined(Q_OS_LINUX)
    const auto from=QFile::encodeName(source),to=QFile::encodeName(target);
    if(::syscall(SYS_renameat2,AT_FDCWD,from.constData(),AT_FDCWD,to.constData(),1)==0)return true;
    if((errno==ENOSYS||errno==EINVAL)&&::link(from.constData(),to.constData())==0){
        ::unlink(from.constData());return true;
    }
    error=QString::fromLocal8Bit(std::strerror(errno));return false;
#else
    QFile file(source);if(file.rename(target))return true;error=file.errorString();return false;
#endif
}
bool cancelled(){return QThread::currentThread()->isInterruptionRequested();}
size_t writeArchive(void *opaque,mz_uint64 offset,const void *buffer,size_t length){
    auto *file=static_cast<QFile *>(opaque);
    if(cancelled()||!file->seek(qint64(offset)))return 0;
    const auto count=file->write(static_cast<const char *>(buffer),qint64(length));
    return count<0?0:size_t(count);
}
QString archiveError(mz_zip_archive &archive){
    return QString::fromLatin1(mz_zip_get_error_string(mz_zip_get_last_error(&archive)));
}
QJsonArray windowSurfaces(){
    QJsonArray rows;int visited=0;
    const auto append=[&](QWidget *widget,const char *kind){
        const auto geometry=widget->geometry();QJsonObject row{{"kind",QString::fromLatin1(kind)},{"class",QString::fromLatin1(widget->metaObject()->className())},
            {"visible",widget->isVisible()},{"window",widget->isWindow()},{"x",geometry.x()},{"y",geometry.y()},{"width",geometry.width()},{"height",geometry.height()},
            {"handle",QString::number(quintptr(widget->internalWinId()),16)}};
#ifdef Q_OS_WIN
        if(const auto *frame=qobject_cast<const FramelessWindow *>(widget)){
            row.insert("custom_chrome",frame->customChrome());row.insert("external_shadow",frame->externalWindowShadow());
            row.insert("shadow_pixels_verified",false);
            const HWND hwnd=reinterpret_cast<HWND>(frame->internalWinId());
            if(hwnd){DWORD corner=0;COLORREF border=0;RECT bounds={};BOOL composition=FALSE;
                const HRESULT cornerStatus=DwmGetWindowAttribute(hwnd,33,&corner,sizeof(corner));
                const HRESULT borderStatus=DwmGetWindowAttribute(hwnd,34,&border,sizeof(border));
                const HRESULT boundsStatus=DwmGetWindowAttribute(hwnd,9,&bounds,sizeof(bounds));
                const HRESULT compositionStatus=DwmIsCompositionEnabled(&composition);
                row.insert("dwm_corner_status",QString::number(quint32(cornerStatus),16));row.insert("dwm_corner",int(corner));
                row.insert("dwm_border_status",QString::number(quint32(borderStatus),16));row.insert("dwm_border_color",QString::number(quint32(border),16));
                row.insert("dwm_bounds_status",QString::number(quint32(boundsStatus),16));
                row.insert("dwm_bounds_x",int(bounds.left));row.insert("dwm_bounds_y",int(bounds.top));
                row.insert("dwm_bounds_width",int(bounds.right-bounds.left));row.insert("dwm_bounds_height",int(bounds.bottom-bounds.top));
                row.insert("dwm_composition_status",QString::number(quint32(compositionStatus),16));row.insert("dwm_composition",bool(composition));
                row.insert("native_visible",bool(IsWindowVisible(hwnd)));
                row.insert("native_style",QString::number(quintptr(GetWindowLongPtrW(hwnd,GWL_STYLE)),16));
                row.insert("native_exstyle",QString::number(quintptr(GetWindowLongPtrW(hwnd,GWL_EXSTYLE)),16));
            }
        }
#endif
        rows.append(row);
    };
    const auto walk=[&](auto &&self,QObject *object,int depth)->void{
        if(!object||depth>64||++visited>4096||rows.size()>=128)return;
        if(auto *widget=qobject_cast<QWidget *>(object)){
            if(widget->objectName()=="sharedSurfaceShadow")append(widget,"surface-shadow");
            else if(widget->objectName()=="sharedDialogOverlay")append(widget,"dialog-overlay");
        }
        for(auto *child:object->children())self(self,child,depth+1);
    };
    for(auto *window:QApplication::topLevelWidgets()){
        if(rows.size()>=128||visited>=4096)break;append(window,"qt-window");walk(walk,window,0);
    }
#ifdef Q_OS_WIN
    EnumThreadWindows(GetCurrentThreadId(),[](HWND window,LPARAM value)->BOOL{
        auto &items=*reinterpret_cast<QJsonArray *>(value);if(items.size()>=128)return FALSE;
        wchar_t name[64]{};if(!GetClassNameW(window,name,64)||wcscmp(name,L"FramelessNativeShadowWindow")!=0)return TRUE;
        RECT rect{};GetWindowRect(window,&rect);const auto owner=GetWindow(window,GW_OWNER);
        items.append(QJsonObject{{"kind","native-shadow"},{"visible",bool(IsWindowVisible(window))},{"ownerVisible",bool(owner&&IsWindowVisible(owner))},
            {"handle",QString::number(quintptr(window),16)},{"owner",QString::number(quintptr(owner),16)},
            {"x",int(rect.left)},{"y",int(rect.top)},{"width",int(rect.right-rect.left)},{"height",int(rect.bottom-rect.top)}});return TRUE;
    },reinterpret_cast<LPARAM>(&rows));
#endif
    return rows;
}
}

size_t LogExport::readSnapshot(void *opaque,std::uint64_t offset,void *buffer,size_t length){
    auto &source=*static_cast<Snapshot *>(opaque);
    if(offset==std::uint64_t(source.size))return 0;
    if(cancelled()||offset>std::uint64_t(source.size)||!source.file->seek(qint64(offset))){
        source.failed=true;return 0;
    }
    const size_t requested=qMin(length,size_t(source.size-qint64(offset)));
    size_t total=0;
    while(total<requested&&!cancelled()){
        const auto count=source.file->read(static_cast<char *>(buffer)+total,qMin<qint64>(qint64(requested-total),65536));
        if(count<=0)break;
        total+=size_t(count);
    }
    if(total!=requested)source.failed=true;
    return total;
}

LogExport::~LogExport(){
    if(m_worker)m_worker->requestInterruption();
}
bool LogExport::startAutomatic(const QString &directory,const QStringList &roots){
    const QString name=QString::fromLatin1(ApplicationInfo::product)+"-logs-"+QDateTime::currentDateTime().toString("yyyyMMdd")+".zip";
    return startExport(QDir(directory).filePath(name),roots,true);
}
bool LogExport::start(const QString &destination,const QStringList &roots){
    return startExport(destination,roots,false);
}
bool LogExport::startExport(const QString &destination,const QStringList &roots,bool automatic){
    if(m_worker)return false;
    auto error=std::make_shared<QString>();
    auto published=std::make_shared<QString>(destination);
    const auto product=QString::fromLatin1(ApplicationInfo::product);
    QJsonObject support{{"application",product},{"version",QCoreApplication::applicationVersion()},
        {"collected_at",QDateTime::currentDateTimeUtc().toString(Qt::ISODate)},
        {"os",QSysInfo::prettyProductName()},{"kernel",QSysInfo::kernelVersion()},
        {"architecture",QSysInfo::currentCpuArchitecture()},{"build_architecture",QSysInfo::buildCpuArchitecture()},
        {"qt",QString::fromLatin1(qVersion())},{"platform",QGuiApplication::platformName()},
        {"process_bits",int(sizeof(void *)*8)},
        {"privacy","File transfer logs may contain source and destination paths, including user names. Display adapter device identifiers may be included in window diagnostics. Crash dumps and diagnostic stack records may contain sensitive process memory."}};
    if(auto *screen=QGuiApplication::primaryScreen()){
        support.insert("screen_width",screen->size().width());support.insert("screen_height",screen->size().height());
        support.insert("device_pixel_ratio",screen->devicePixelRatio());support.insert("logical_dpi",screen->logicalDotsPerInch());
    }
    QString report=product+" support information\n=================================\n";
    for(auto it=support.constBegin();it!=support.constEnd();++it)
        report+=it.key()+": "+it.value().toVariant().toString()+"\n";
    report+="window_surfaces_json: "+QString::fromUtf8(QJsonDocument(windowSurfaces()).toJson(QJsonDocument::Compact))+"\n";
    ProcessStatsBackend processStats;
    report+="process_memory_json: "+QString::fromUtf8(QJsonDocument::fromVariant(processStats.sample(false,true,false)).toJson(QJsonDocument::Compact))+"\n";
    report+="resource_snapshot_json: "+QString::fromUtf8(QJsonDocument(resourceSnapshot()).toJson(QJsonDocument::Compact))+"\n";
#ifdef Q_OS_WIN
    const auto &shadow=windowShadowCapabilities();
    const QJsonObject shadowFacts{{"windows11",shadow.windows11},{"display_fallback",shadow.displayFallback},
        {"dwm_composition",shadow.dwmComposition},
        {"system_candidate",systemShadowCandidate(shadow)},{"remote_session",shadow.remoteSession},
        {"force_custom",shadow.forceCustom},{"force_system",shadow.forceSystem},{"assume_system",shadow.assumeSystem},
        {"displays",shadow.displays}};
    report+="window_shadow_capabilities_json: "+QString::fromUtf8(QJsonDocument(shadowFacts).toJson(QJsonDocument::Compact))+"\n";
#endif
    const QByteArray heading=report.toUtf8();
    m_worker=QThread::create([destination,roots,error,heading,automatic,published,product]{
        const QFileInfo target(destination);
        if(!automatic&&target.exists()){*error="Archive already exists";return;}
        if(!QDir().mkpath(target.absolutePath())){*error="Cannot create export directory";return;}
        auto temporary=std::make_unique<QTemporaryFile>(QDir(target.absolutePath()).filePath("."+product+"-export-XXXXXX.part"));
        auto &output=*temporary;
        if(!output.open()){*error=output.errorString();return;}
        if(!output.setPermissions(QFile::ReadOwner|QFile::WriteOwner)){*error=output.errorString();return;}
        mz_zip_archive archive{};archive.m_pWrite=writeArchive;archive.m_pIO_opaque=&output;
        if(!mz_zip_writer_init_v2(&archive,0,MZ_ZIP_FLAG_WRITE_ZIP64)){*error=archiveError(archive);return;}
        auto cleanup=qScopeGuard([&]{mz_zip_writer_end(&archive);});
        if(!mz_zip_writer_add_mem(&archive,"support-info.txt",heading.constData(),size_t(heading.size()),6)){
            *error=archiveError(archive);return;
        }
        QSet<QString> seen,members;
        for(qsizetype rootIndex=0;rootIndex<roots.size();++rootIndex){
            const QFileInfo rootInfo(roots[rootIndex]);
            if(!rootInfo.exists()||rootInfo.isSymLink()||!rootInfo.isDir())continue;
            const QDir root(rootInfo.canonicalFilePath());
            QDirIterator files(root.absolutePath(),QDir::Files|QDir::Hidden|QDir::NoSymLinks,QDirIterator::Subdirectories);
            while(files.hasNext()){
                if(cancelled()){*error="Export cancelled";return;}
                const QFileInfo info(files.next());const auto path=info.canonicalFilePath();
                if(path.isEmpty()||path==output.fileName()||seen.contains(path))continue;
                const auto components=root.relativeFilePath(path).split('/');
                if(std::any_of(components.cbegin(),components.cend(),FileHistory::isStorageName))continue;
                if(seen.size()>=4096){*error="Too many log files to export";return;}
                seen.insert(path);
                QFile file(path);
                if(!file.open(QIODevice::ReadOnly)){
                    if(!file.exists())continue;
                    *error=file.errorString();return;
                }
                const auto relative=root.relativeFilePath(path);
                if(relative==".."||relative.startsWith("../")){*error="Log escaped its source directory";return;}
                const QString memberName="logs/"+relative;
                if(members.contains(memberName)){*error="Duplicate log archive member";return;}
                members.insert(memberName);
                const auto member=memberName.toUtf8();
                const qint64 size=file.size();
                Snapshot snapshot{&file,size};
                if(size<0||!mz_zip_writer_add_read_buf_callback(&archive,member.constData(),readSnapshot,&snapshot,
                    mz_uint64(size),nullptr,nullptr,0,6,nullptr,0,nullptr,0)||snapshot.failed){
                    if(snapshot.failed&&!cancelled()){*error="Log changed or became unreadable during export";return;}
                    *error=cancelled()?"Export cancelled":archiveError(archive);return;
                }
            }
        }
        if(cancelled()){*error="Export cancelled";return;}
        if(!mz_zip_writer_finalize_archive(&archive)){*error=archiveError(archive);return;}
        if(!output.flush()){*error=output.errorString();return;}
        mz_zip_writer_end(&archive);cleanup.dismiss();
        const QString temporaryPath=output.fileName();
        output.setAutoRemove(false);
        temporary.reset(); // QTemporaryFile::close alone retains its native engine handle.
        const auto removeTemporary=qScopeGuard([&]{QFile::remove(temporaryPath);});
        // Publish with no replacement. Concurrent exporters retry the next date sequence.
        for(int sequence=1;sequence<=10000;++sequence){
            if(cancelled()){*error="Export cancelled";return;}
            const QString candidate=sequence==1?destination:QDir(target.absolutePath()).filePath(
                target.completeBaseName()+"-"+QString::number(sequence)+".zip");
            QString publicationError;
            if(publishWithoutReplacement(temporaryPath,candidate,publicationError)){
                *published=candidate;return;
            }
            const QFileInfo occupied(candidate);
            if(!automatic||(!occupied.exists()&&!occupied.isSymLink())){*error=publicationError;return;}
        }
        *error="Too many exports with the same date";
    });
    auto *worker=m_worker;
    // The value-owned task can outlive its requesting page. Its thread retires
    // itself; destroying the UI requests cancellation without joining disk I/O.
    connect(worker,&QThread::finished,worker,&QObject::deleteLater);
    connect(worker,&QThread::finished,this,[this,published,error]{
        m_worker=nullptr;emit finished(*published,*error);
    });
    worker->start();return true;
}
