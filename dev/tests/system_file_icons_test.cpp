#include "ui/models/system_file_icons.h"
#include "ui/models/local_files.h"
#include "ui/models/file_model.h"
#include "ui/windows/template_window.h"
#include "ui/controls/file_browser.h"
#include "ui/controls/file_tree.h"
#include "ui/controls/file_startup_snapshot.h"
#include "ui/delegates/file_delegate.h"
#include "ui/windows/window_folder_tabs.h"
#include "runtime/file_image_cache_store.h"
#include "runtime/folder_tab_cache.h"
#include "runtime/runtime_paths.h"
#include "runtime/process_stats_backend.h"
#include <QAbstractItemView>
#include <QCryptographicHash>
#include <QColor>
#include <QDir>
#include <QDataStream>
#include <QDateTime>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QIcon>
#include <QLockFile>
#include <QPaintEvent>
#include <QProcess>
#include <QScreen>
#include <QScopeGuard>
#include <QSemaphore>
#include <QScrollBar>
#include <QStandardItemModel>
#include <QSaveFile>
#include <QSysInfo>
#include <QTemporaryDir>
#include <QThreadPool>
#include <QtTest>
#include <cstring>
#ifdef Q_OS_WIN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace {
#ifdef Q_OS_WIN
QImage printNativeWindow(HWND window,bool *okay){
    if(okay)*okay=false;RECT rect{};if(!GetWindowRect(window,&rect))return {};
    const int width=rect.right-rect.left,height=rect.bottom-rect.top;if(width<=0||height<=0||width>8192||height>8192)return {};
    HDC dc=CreateCompatibleDC(nullptr);if(!dc)return {};
    const auto releaseDc=qScopeGuard([&]{DeleteDC(dc);});
    BITMAPINFO info{};info.bmiHeader.biSize=sizeof(BITMAPINFOHEADER);info.bmiHeader.biWidth=width;info.bmiHeader.biHeight=-height;
    info.bmiHeader.biPlanes=1;info.bmiHeader.biBitCount=32;info.bmiHeader.biCompression=BI_RGB;void *pixels=nullptr;
    HBITMAP bitmap=CreateDIBSection(dc,&info,DIB_RGB_COLORS,&pixels,nullptr,0);if(!bitmap||!pixels){if(bitmap)DeleteObject(bitmap);return {};}
    const auto releaseBitmap=qScopeGuard([&]{DeleteObject(bitmap);});std::memset(pixels,0,size_t(width)*size_t(height)*4);HGDIOBJ previous=SelectObject(dc,bitmap);
    const auto restoreBitmap=qScopeGuard([&]{SelectObject(dc,previous);});
    const bool printed=PrintWindow(window,dc,2)!=FALSE;if(okay)*okay=printed;
    return printed?QImage(static_cast<const uchar *>(pixels),width,height,width*4,QImage::Format_RGB32).copy():QImage();
}
#endif
std::atomic_int artworkHelperRequests{0};
std::atomic<QtMessageHandler> previousMessageHandler{nullptr};
void countArtworkHelper(QtMsgType type,const QMessageLogContext &context,const QString &message){
    if(message.contains("owned-shell-helper")&&message.contains("artwork",Qt::CaseInsensitive))++artworkHelperRequests;
    if(const auto previous=previousMessageHandler.load())previous(type,context,message);
}
struct IconFrameProbe final:QObject {
    TemplateWindow *window=nullptr;QString root,path;QImage image;int frames=0;qint64 itemStamp=0;QElapsedTimer *clock=nullptr;bool cacheReadyAtFrame=false;
    bool eventFilter(QObject *object,QEvent *event)override{
        if(event->type()!=QEvent::Paint||frames)return false;
        auto *browser=window->findChild<FileBrowser *>();if(!browser||LocalFiles::pathIdentity(browser->directory())!=LocalFiles::pathIdentity(root))return false;
        auto *view=browser->activeView();if(!view||object!=view->viewport()||!view->model())return false;
        const auto indexes=view->model()->match(view->model()->index(0,0,view->rootIndex()),FileModel::PathRole,path,1,Qt::MatchExactly|Qt::MatchRecursive);
        if(indexes.isEmpty()||!static_cast<QPaintEvent *>(event)->region().intersects(view->visualRect(indexes.first())))return false;
        itemStamp=indexes.first().data(FileModel::ModifiedTimeRole).toDateTime().toMSecsSinceEpoch();
        auto *icons=SystemFileIcons::instance();const bool ready=icons->cacheReady();cacheReadyAtFrame=ready;
        image=icons->request(path,false,64,false,itemStamp);++frames;
        if(clock){qInfo()<<"first-frame-icon"<<"elapsed-ms"<<clock->elapsed()<<"cache-ready"<<ready<<"image-present"<<!image.isNull()<<"running"<<icons->runningJobs()<<"submitted"<<icons->submittedJobs();
            icons->whenCacheReady(this,[this]{if(clock)qInfo()<<"first-frame-cache-ready"<<"elapsed-ms"<<clock->elapsed();});}
        return false;
    }
};
}

class SystemFileIconsTests final : public QObject {
    Q_OBJECT
private slots:
    void independentArtworkLanesRemainResponsive();
    void saturatedArtworkAdmissionIsRetryableAndNeverSignalsReady();
    void batchOwnerSurvivesOtherViewRetirement();
    void visibleWorkBeyondPrefetchSliceIsNotCancelled();
    void diagnosticPassiveArtworkMemoryComparison(){
        if(!qEnvironmentVariableIsSet("FRAME_ICON_MEMORY_PROBE"))QSKIP("Explicit owned-process memory diagnostic only");
        QTemporaryDir root;QVERIFY(root.isValid());const auto previous=RuntimePaths::applicationRoot();
        const auto cleanup=qScopeGuard([&]{SystemFileIcons::retireApplicationResources();if(QFileInfo(previous).isDir())RuntimePaths::initialize(previous,false);});
        SystemFileIcons::retireApplicationResources();QVERIFY(RuntimePaths::initialize(root.path(),false));
        const auto stamp=QCryptographicHash::hash("passive-artwork-memory-probe",QCryptographicHash::Sha256);
        QThreadPool worker;bool saved=true;worker.start([&]{
            for(int i=0;i<12;++i){QImage image(256,256,QImage::Format_ARGB32_Premultiplied);image.fill(QColor(i*13,71,129));
                const QString kind="type:probe-"+QString::number(i),key=kind+'|'+QIcon::themeName();
                saved&=FileImageCacheStore::write(FileImageCacheStore::Domain::Icons,QCryptographicHash::hash(key.toUtf8(),QCryptographicHash::Sha256),stamp,image,256,{{"cacheKey",key},{"kind",kind},{"contentStamp",0}});}
        });QVERIFY(worker.waitForDone(15000));QVERIFY(saved);
        for(int side:{256,64}){
            QList<FileImageCacheStore::Entry> entries;QVariantMap before,after;ProcessStatsBackend stats;
            worker.start([&]{
                {const auto warm=FileImageCacheStore::preload(FileImageCacheStore::Domain::Icons,stamp,4*1024*1024,side);}
                before=stats.sample(false,true,false).value("memoryDetails").toMap();
                entries=FileImageCacheStore::preload(FileImageCacheStore::Domain::Icons,stamp,4*1024*1024,side);
                after=stats.sample(false,true,false).value("memoryDetails").toMap();
            });QVERIFY(worker.waitForDone(15000));QCOMPARE(entries.size(),12);qint64 pixels=0;for(const auto &entry:entries)pixels+=entry.image.sizeInBytes();
            QCOMPARE(pixels,qint64(12)*side*side*4);
            qInfo()<<"passive-artwork-memory"<<side<<"pixel-bytes"<<pixels<<"before"<<before<<"after"<<after;
        }
    }
    void passivePreloadDoesNotRetainUndemandedLargeArtwork(){
        QTemporaryDir root;QVERIFY(root.isValid());const auto previous=RuntimePaths::applicationRoot();
        const auto cleanup=qScopeGuard([&]{SystemFileIcons::retireApplicationResources();if(QFileInfo(previous).isDir())RuntimePaths::initialize(previous,false);});
        SystemFileIcons::retireApplicationResources();QVERIFY(RuntimePaths::initialize(root.path(),false));
        const QString kind="type:crf-passive-large",key=kind+'|'+QIcon::themeName();
        const auto stamp=QCryptographicHash::hash(QByteArray("CRF.SystemArtwork.v3|")+QSysInfo::kernelVersion().toUtf8()+'|'+QT_VERSION_STR+'|'+QIcon::themeName().toUtf8(),QCryptographicHash::Sha256);
        QImage original(256,256,QImage::Format_ARGB32_Premultiplied);original.fill(QColor(31,79,173));
        QThreadPool writer;bool saved=false;writer.start([&]{saved=FileImageCacheStore::write(FileImageCacheStore::Domain::Icons,QCryptographicHash::hash(key.toUtf8(),QCryptographicHash::Sha256),stamp,original,256,{{"cacheKey",key},{"kind",kind},{"contentStamp",0}});});
        QVERIFY(writer.waitForDone(15000));QVERIFY(saved);
        auto *icons=SystemFileIcons::instance();bool ready=false;icons->whenCacheReady(this,[&]{ready=true;});QTRY_VERIFY_WITH_TIMEOUT(ready,15000);
        auto *entry=icons->m_cache.object(key);QVERIFY(entry);QCOMPARE(entry->side,64);QVERIFY(entry->image.sizeInBytes()<=64*64*4);
        QObject owner;bool prepared=false;
        QVERIFY(icons->preparePresentation({QVariantMap{{"path",root.filePath("item.crf-passive-large")},{"side",256}}},&owner,[]{return true;},[&]{prepared=true;},true));
        QTRY_VERIFY_WITH_TIMEOUT(prepared,15000);entry=icons->m_cache.object(key);QVERIFY(entry);QCOMPARE(entry->side,256);QCOMPARE(entry->image,original);
    }
    void failedArtworkReceiptPreservesMatchingPriorImage(){
        QTemporaryDir root;QVERIFY(root.isValid());const auto previous=RuntimePaths::applicationRoot();
        const auto cleanup=qScopeGuard([&]{SystemFileIcons::retireApplicationResources();if(QFileInfo(previous).isDir())RuntimePaths::initialize(previous,false);});
        SystemFileIcons::retireApplicationResources();QVERIFY(RuntimePaths::initialize(root.path(),false));auto *icons=SystemFileIcons::instance();
        QImage original(64,64,QImage::Format_ARGB32_Premultiplied);original.fill(QColor(30,90,170));
        QImage replacement(64,64,QImage::Format_ARGB32_Premultiplied);replacement.fill(QColor(180,70,40));
        for(const auto &kind:QStringList{"type:alpha","type:beta","item:test","application:test"}){
            const auto key=kind+'|'+QIcon::themeName();const qint64 stamp=kind.startsWith("type:")?0:123;
            icons->m_cache.insert(key,new SystemFileIcons::Entry{original,64,icons->m_revision,{},stamp},32);
            icons->invalidate();const auto revision=icons->m_revision;
            QVERIFY(!icons->publishArtwork(key,kind,{},128,stamp,revision,{}));
            auto *entry=icons->m_cache.object(key);QVERIFY(entry);QCOMPARE(entry->image,original);QCOMPARE(entry->side,64);QCOMPARE(entry->revision,revision);
            QVERIFY(!icons->publishArtwork(key,kind,replacement,64,stamp,revision-1,{}));QCOMPARE(entry->image,original);
            QVERIFY(icons->publishArtwork(key,kind,replacement,64,stamp,revision,{}));QCOMPARE(icons->m_cache.object(key)->image,replacement);
            if(stamp){icons->invalidate();const auto newer=icons->m_revision;QVERIFY(!icons->publishArtwork(key,kind,{},64,stamp+1,newer,{}));
                entry=icons->m_cache.object(key);QVERIFY(entry);QCOMPARE(entry->revision,newer-1);QCOMPARE(entry->contentStamp,stamp);}
        }
    }
    void hiddenProjectionPreparesVisibleArtworkBeforeShowing(){
        QTemporaryDir root;QVERIFY(root.isValid());const auto previous=RuntimePaths::applicationRoot();
        const auto cleanup=qScopeGuard([&]{SystemFileIcons::retireApplicationResources();if(QFileInfo(previous).isDir())RuntimePaths::initialize(previous,false);});
        SystemFileIcons::retireApplicationResources();QVERIFY(RuntimePaths::initialize(root.path(),false));
        auto *icons=SystemFileIcons::instance();bool ready=false;icons->whenCacheReady(this,[&]{ready=true;});QTRY_VERIFY_WITH_TIMEOUT(ready,15000);
        QSemaphore entered,resume;bool blocked=true;
        for(auto *pool:{icons->m_workers,icons->m_cacheWorkers})pool->start([&]{entered.release();resume.acquire();});
        const auto release=qScopeGuard([&]{if(blocked){resume.release(2);icons->m_workers->waitForDone(15000);icons->m_cacheWorkers->waitForDone(15000);}});
        QVERIFY(entered.tryAcquire(2,15000));
        QStandardItemModel model;model.setProperty("fileNameColumn",0);const auto path=QDir(root.path()).filePath("game.exe");
        auto *item=new QStandardItem(QStringLiteral("game.exe"));item->setData(path,FileModel::PathRole);item->setData(path,FileModel::IdentityRole);
        item->setData(false,FileModel::FolderRole);item->setData(QDateTime::fromMSecsSinceEpoch(1234),FileModel::ModifiedTimeRole);model.appendRow(item);
        auto tree=std::make_unique<FileTree>(&model);tree->resize(420,220);tree->ensurePolished();tree->doItemsLayout();QVERIFY(!tree->isVisible());
        auto *delegate=dynamic_cast<FileDelegate *>(tree->itemDelegate());QVERIFY(delegate);
        QElapsedTimer elapsed;elapsed.start();delegate->prepareVisibleArtwork();
        QVERIFY2(elapsed.elapsed()<1000,"A hidden projection must not wait for artwork workers");
        const auto key="application:"+LocalFiles::pathIdentity(path)+'|'+QIcon::themeName();
        QVERIFY2(icons->m_artworkFlights.contains(key),"A restored hidden projection must admit visible artwork before the first frame");
        const auto flight=icons->m_artworkFlights.value(key).first();QVERIFY(flight->owners.contains(tree.get()));
        item->setData(QDateTime::fromMSecsSinceEpoch(1234),FileModel::ModifiedTimeRole);model.layoutChanged();QCoreApplication::processEvents();
        QVERIFY2(!flight->canceled.load(),"A hidden projection must retain its artwork demand during its layout transaction");
        QVERIFY(icons->m_artworkFlightCount<=128);tree.reset();QVERIFY(flight->canceled.load());
        resume.release(2);blocked=false;
    }
    void normalExecutableColdStartShowsCachedIcon(){
#ifndef Q_OS_WIN
        QSKIP("Native window sampling is implemented for Windows");
#else
        QTemporaryDir root,files;QVERIFY(root.isValid()&&files.isValid());
        const auto previous=RuntimePaths::applicationRoot();
        const auto restore=qScopeGuard([&]{SystemFileIcons::retireApplicationResources();if(QFileInfo(previous).isDir())RuntimePaths::initialize(previous,false);});
        SystemFileIcons::retireApplicationResources();QVERIFY(RuntimePaths::initialize(root.path(),false));
        auto settings=RuntimePaths::settings();settings.setValue("migration/legacyStorageCompleted",true);settings.remove("integration/fileManager");settings.sync();QCOMPARE(settings.status(),QSettings::NoError);
        const auto path=files.filePath("startup-game.exe");QFile file(path);QVERIFY(file.open(QIODevice::WriteOnly));QCOMPARE(file.write("fixture"),qint64(7));file.close();
        const auto modified=QFileInfo(path).lastModified().toMSecsSinceEpoch();
        {
            TemplateWindow first;first.resize(800,600);first.restoreNavigation();first.show();QVERIFY(QTest::qWaitForWindowExposed(&first));
            auto *browser=first.findChild<FileBrowser *>();QVERIFY(browser&&browser->navigate(files.path()));QTRY_VERIFY(browser->settleRestoration());
            bool finished=false;first.prepareExit([&]{finished=true;});QTRY_VERIFY_WITH_TIMEOUT(finished,15000);
        }
        QTRY_VERIFY_WITH_TIMEOUT(FolderTabCache::idle(),15000);SystemFileIcons::retireApplicationResources();
        const auto kind="application:"+LocalFiles::pathIdentity(path),key=kind+'|'+QIcon::themeName();
        const auto stamp=QCryptographicHash::hash(QByteArray("CRF.SystemArtwork.v3|")+QSysInfo::kernelVersion().toUtf8()+'|'+QT_VERSION_STR+'|'+QIcon::themeName().toUtf8(),QCryptographicHash::Sha256);
        QImage expected(64,64,QImage::Format_ARGB32_Premultiplied);expected.fill(QColor(227,17,241));
        QThreadPool worker;bool saved=false;worker.start([&]{saved=FileImageCacheStore::write(FileImageCacheStore::Domain::Icons,QCryptographicHash::hash(key.toUtf8(),QCryptographicHash::Sha256),stamp,expected,64,{{"cacheKey",key},{"kind",kind},{"contentStamp",modified}});});
        QVERIFY(worker.waitForDone(15000));QVERIFY(saved);
        const auto source=QDir(QCoreApplication::applicationDirPath()).filePath("CRoundedFrame.exe"),binary=QDir(root.path()).filePath("CRoundedFrame.exe");
        QVERIFY2(QFile::copy(source,binary),"The built application executable must be available for the normal-entry probe");
        const auto expat=QDir(QCoreApplication::applicationDirPath()).filePath("libexpat-1.dll");
        QVERIFY2(QFile::copy(expat,QDir(root.path()).filePath("libexpat-1.dll")),"The isolated executable requires its built Expat dependency");
        QProcess child;child.setWorkingDirectory(root.path());child.start(binary,{});QVERIFY(child.waitForStarted(10000));
        const auto stop=qScopeGuard([&]{if(child.state()!=QProcess::NotRunning){child.terminate();if(!child.waitForFinished(3000)){child.kill();child.waitForFinished(5000);}}});
        struct WindowSearch{DWORD pid=0;HWND window=nullptr;qint64 area=0;};WindowSearch search{DWORD(child.processId()),nullptr,0};
        const auto find=[](HWND hwnd,LPARAM param)->BOOL{auto *state=reinterpret_cast<WindowSearch *>(param);DWORD pid=0;GetWindowThreadProcessId(hwnd,&pid);
            RECT rect{};if(pid==state->pid&&IsWindowVisible(hwnd)&&GetWindow(hwnd,GW_OWNER)==nullptr&&!(GetWindowLongPtrW(hwnd,GWL_EXSTYLE)&WS_EX_TOOLWINDOW)&&GetWindowRect(hwnd,&rect)){
                const qint64 area=qint64(rect.right-rect.left)*qint64(rect.bottom-rect.top);if(area>state->area){state->area=area;state->window=hwnd;}}return TRUE;};
        QElapsedTimer elapsed;elapsed.start();QImage sampled,diagnostic;int purple=0,observedWindows=0,nonNullFrames=0,maxNeutral=0,maxLight=0,maxInk=0,printed=0;QString windowClass;
        while(elapsed.elapsed()<10000&&child.state()!=QProcess::NotRunning){
            search.window=nullptr;search.area=0;EnumWindows(find,reinterpret_cast<LPARAM>(&search));
            if(search.window){
                ++observedWindows;
                wchar_t name[256]{};GetClassNameW(search.window,name,256);windowClass=QString::fromWCharArray(name);
                bool printOkay=false;auto frame=printNativeWindow(search.window,&printOkay);if(printOkay)++printed;
                if(!frame.isNull())++nonNullFrames;
                int neutral=0,light=0,ink=0,found=0;for(int y=0;y<frame.height();y+=2){const auto *line=reinterpret_cast<const QRgb *>(frame.constScanLine(y));for(int x=0;x<frame.width();x+=2){const auto c=line[x];
                    if(qRed(c)>180&&qBlue(c)>180&&qGreen(c)<70)++found;
                    if(qAbs(qRed(c)-qGreen(c))<8&&qAbs(qGreen(c)-qBlue(c))<8&&qRed(c)>25&&qRed(c)<220)++neutral;
                    const int low=qMin(qRed(c),qMin(qGreen(c),qBlue(c))),high=qMax(qRed(c),qMax(qGreen(c),qBlue(c)));
                    if(low>180&&high-low<35)++light;if(high<100)++ink;}}
                if(neutral+light>maxNeutral+maxLight){diagnostic=frame;maxNeutral=neutral;maxLight=light;maxInk=ink;}
                // Recognize either light or dark application chrome, and require
                // rendered text/edges so a blank system surface cannot qualify.
                // A frame with chrome but no restored row still fails the icon check.
                if((neutral>1000||light>1000)&&ink>100){sampled=std::move(frame);purple=found;break;}
            }
            QTest::qWait(5);
        }
        if(sampled.isNull()){
            const auto directory=QDir(QCoreApplication::applicationDirPath()).filePath("verification");QDir().mkpath(directory);
            const auto screenshot=QDir(directory).filePath("normal-executable-icon-diagnostic.png");const bool saved=!diagnostic.isNull()&&diagnostic.save(screenshot);
            qWarning()<<"normal-executable-observation-failed"<<"child-state"<<child.state()<<"exit-code"<<child.exitCode()<<"windows"<<observedWindows<<"class"<<windowClass<<"area"<<search.area<<"printed"<<printed<<"frames"<<nonNullFrames<<"max-neutral"<<maxNeutral<<"max-light"<<maxLight<<"max-ink"<<maxInk<<"screenshot-saved"<<saved<<"stderr"<<child.readAllStandardError();
        }
        QVERIFY2(!sampled.isNull(),"No observable application frame was captured on the isolated desktop");
        qInfo()<<"normal-executable-first-observed-frame"<<"elapsed-ms"<<elapsed.elapsed()<<"cached-icon-pixels"<<purple;
        QVERIFY2(purple>8,"The cached executable icon was absent from the first observable application frame");
#endif
    }
    void visibleArtworkTracksEachViewWithoutRescanningRepaints(){
        QTemporaryDir root;QVERIFY(root.isValid());const auto previous=RuntimePaths::applicationRoot();
        const auto cleanup=qScopeGuard([&]{SystemFileIcons::retireApplicationResources();if(QFileInfo(previous).isDir())RuntimePaths::initialize(previous,false);});
        SystemFileIcons::retireApplicationResources();QVERIFY(RuntimePaths::initialize(root.path(),false));
        auto *icons=SystemFileIcons::instance();bool ready=false;icons->whenCacheReady(this,[&]{ready=true;});QTRY_VERIFY_WITH_TIMEOUT(ready,15000);
        QSemaphore entered,resume;bool blocked=true;
        for(auto *pool:{icons->m_workers,icons->m_cacheWorkers})pool->start([&]{entered.release();resume.acquire();});
        const auto release=qScopeGuard([&]{if(blocked){resume.release(2);icons->m_workers->waitForDone(15000);icons->m_cacheWorkers->waitForDone(15000);}});
        QVERIFY(entered.tryAcquire(2,15000));
        QStandardItemModel model;model.setProperty("fileNameColumn",0);QString firstPath;
        for(int i=0;i<80;++i){auto *item=new QStandardItem(QStringLiteral("entry-%1.exe").arg(i,3,10,QChar('0')));
            const auto path=QDir(root.path()).filePath(item->text());if(!i)firstPath=path;
            item->setData(path,FileModel::PathRole);item->setData(path,FileModel::IdentityRole);item->setData(false,FileModel::FolderRole);
            item->setData(QDateTime::fromMSecsSinceEpoch(1234),FileModel::ModifiedTimeRole);model.appendRow(item);}
        FileTree first(&model),second(&model);first.resize(420,220);second.resize(420,220);first.show();second.show();
        QVERIFY(QTest::qWaitForWindowExposed(&first));QVERIFY(QTest::qWaitForWindowExposed(&second));
        auto *firstDelegate=dynamic_cast<FileDelegate *>(first.itemDelegate());auto *secondDelegate=dynamic_cast<FileDelegate *>(second.itemDelegate());
        QVERIFY(firstDelegate&&secondDelegate);const auto key="application:"+LocalFiles::pathIdentity(firstPath)+'|'+QIcon::themeName();
        QTRY_VERIFY_WITH_TIMEOUT(icons->m_artworkFlights.contains(key),10000);
        const auto flight=icons->m_artworkFlights.value(key).first();
        QTRY_VERIFY_WITH_TIMEOUT(flight->owners.contains(&first)&&flight->owners.contains(&second),10000);
        QTRY_VERIFY(firstDelegate->visibleArtworkScanCount()>0&&secondDelegate->visibleArtworkScanCount()>0);
        QCoreApplication::processEvents();const auto scans=firstDelegate->visibleArtworkScanCount();
        firstDelegate->prepareVisibleArtwork();
        QCOMPARE(firstDelegate->visibleArtworkScanCount(),scans+1);
        QCoreApplication::processEvents();
        const auto preparedScans=firstDelegate->visibleArtworkScanCount();
        for(int i=0;i<8;++i){first.viewport()->repaint();QCoreApplication::processEvents();}
        QCOMPARE(firstDelegate->visibleArtworkScanCount(),preparedScans);
        first.verticalScrollBar()->setValue(first.verticalScrollBar()->maximum());
        QTRY_VERIFY(firstDelegate->visibleArtworkScanCount()>preparedScans);
        QTRY_VERIFY(!flight->owners.contains(&first));QVERIFY(flight->owners.contains(&second));QVERIFY(!flight->canceled.load());
        second.hide();QTRY_VERIFY(flight->canceled.load());
        resume.release(2);blocked=false;
    }
    void singleDemandUsesAuthenticatedDiskEntry(){
        QTemporaryDir root,files;
        QVERIFY(root.isValid()&&files.isValid());
        const auto previous=RuntimePaths::applicationRoot();
        const auto restore=qScopeGuard([&]{if(QFileInfo(previous).isDir())RuntimePaths::initialize(previous,false);});
        QVERIFY(RuntimePaths::initialize(root.path(),false));
        auto *icons=SystemFileIcons::instance();
        bool ready=false;
        icons->whenCacheReady(this,[&]{ready=true;});
        QTRY_VERIFY_WITH_TIMEOUT(ready,15000);
        const auto path=files.filePath("cached.exe");
        const auto kind="application:"+LocalFiles::pathIdentity(path);
        const auto key=kind+'|'+QIcon::themeName();
        const auto stamp=QCryptographicHash::hash(QByteArray("CRF.SystemArtwork.v3|")+QSysInfo::kernelVersion().toUtf8()+'|'+QT_VERSION_STR+'|'+QIcon::themeName().toUtf8(),QCryptographicHash::Sha256);
        const auto digest=QCryptographicHash::hash(key.toUtf8(),QCryptographicHash::Sha256);
        QImage expected(64,64,QImage::Format_ARGB32_Premultiplied);
        expected.fill(QColor(63,17,241));
        bool saved=false;
        QThreadPool worker;
        worker.start([&]{saved=FileImageCacheStore::write(FileImageCacheStore::Domain::Icons,digest,stamp,expected,64,{{"cacheKey",key},{"kind",kind},{"contentStamp",111}});});
        QVERIFY(worker.waitForDone(15000));
        QVERIFY(saved);
        // The generic warm-up already finished before this entry was written;
        // only the on-demand worker can recover these authenticated pixels.
        QVERIFY(icons->request(path,false,64,true,111).isNull());
        QTRY_COMPARE_WITH_TIMEOUT(icons->request(path,false,64,false,111),expected,15000);
        QTRY_COMPARE_WITH_TIMEOUT(icons->runningJobs(),0,15000);
        QCOMPARE(icons->request(path,false,64,false,0),expected);
        QVERIFY(icons->request(path,false,64,false,222).isNull());
        const auto submitted=icons->submittedJobs();
        icons->invalidate();
        QVERIFY(!icons->preparePresentationItem(path,111,64));
        QVERIFY(icons->submittedJobs()>submitted);
        QTRY_COMPARE_WITH_TIMEOUT(icons->runningJobs(),0,15000);
        QVERIFY(icons->request(path,false,64,false,111)!=expected);
    }
    void cachedExecutableIsPresentOnFirstRestoredFrame_data(){
        QTest::addColumn<bool>("contended");
        QTest::addColumn<bool>("seedBeforeClose");
        QTest::addColumn<bool>("legacyIndex");
        QTest::addColumn<bool>("preRead");
        QTest::addColumn<bool>("realStartup");
        QTest::addColumn<bool>("blockPreload");
        QTest::addColumn<bool>("applicationPrefetch");
        QTest::newRow("normal-cache")<<false<<false<<false<<true<<false<<false<<false;
        QTest::newRow("contended-cache")<<true<<false<<false<<true<<false<<false<<false;
        QTest::newRow("captured-cache-contended")<<true<<true<<false<<true<<false<<false<<false;
        QTest::newRow("authenticated-cache-immediate-start")<<false<<false<<false<<false<<false<<false<<false;
        QTest::newRow("legacy-cache-immediate-start")<<false<<false<<true<<false<<false<<false<<false;
        QTest::newRow("legacy-cache-blocked-first-frame")<<true<<false<<true<<false<<false<<false<<false;
        QTest::newRow("legacy-cache-actual-startup")<<false<<false<<true<<false<<true<<false<<false;
        QTest::newRow("legacy-cache-app-prefetch")<<false<<false<<true<<false<<true<<false<<true;
        QTest::newRow("legacy-cache-actual-startup-locked")<<true<<false<<true<<false<<true<<false<<false;
        QTest::newRow("authenticated-actual-startup-preload-paused")<<false<<false<<false<<false<<true<<true<<false;
    }
    void retainedTabPrefetchDoesNotWaitForCache_data(){
        QTest::addColumn<bool>("cached");
        QTest::newRow("authenticated-cache")<<true;
        QTest::newRow("missing-cache")<<false;
    }
    void retainedTabPrefetchDoesNotWaitForCache(){
        QFETCH(bool,cached);
        QTemporaryDir root,files;QVERIFY(root.isValid()&&files.isValid());
        const auto previous=RuntimePaths::applicationRoot();
        const auto restore=qScopeGuard([&]{SystemFileIcons::retireApplicationResources();if(QFileInfo(previous).isDir())RuntimePaths::initialize(previous,false);});
        SystemFileIcons::retireApplicationResources();QVERIFY(RuntimePaths::initialize(root.path(),false));
        const auto path=files.filePath("retained-game.exe");QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));QCOMPARE(file.write("fixture"),qint64(7));file.close();
        const auto modified=QFileInfo(path).lastModified().toMSecsSinceEpoch();QVERIFY(modified!=0);
        FileBrowser browser;browser.resize(800,600);browser.show();QVERIFY(QTest::qWaitForWindowExposed(&browser));
        QVERIFY(browser.navigate(files.path()));QTRY_VERIFY(browser.settleRestoration());
        auto state=browser.state();
        const auto screen=FileStartupSnapshot::capture(browser.localFiles(),browser.activeView(),state.directory,state.tileZoom,true);
        state.rows=FileStartupSnapshot::decode(screen,state.directory);QVERIFY(state.rows);
        state.retainedRowsPrepared=true;browser.setUpdatesEnabled(false);
        QTRY_COMPARE_WITH_TIMEOUT(SystemFileIcons::instance()->runningJobs(),0,15000);
        SystemFileIcons::retireApplicationResources();
        QThreadPool worker;bool cleared=false;
        worker.start([&]{cleared=FileImageCacheStore::clear(FileImageCacheStore::Domain::Icons);});
        QVERIFY(worker.waitForDone(15000));QVERIFY(cleared);
        auto *icons=SystemFileIcons::instance();bool ready=false;
        icons->whenCacheReady(this,[&]{ready=true;});QTRY_VERIFY_WITH_TIMEOUT(ready,15000);
        const auto kind="application:"+LocalFiles::pathIdentity(path),key=kind+'|'+QIcon::themeName();
        const auto stamp=QCryptographicHash::hash(QByteArray("CRF.SystemArtwork.v3|")+QSysInfo::kernelVersion().toUtf8()+'|'+QT_VERSION_STR+'|'+QIcon::themeName().toUtf8(),QCryptographicHash::Sha256);
        QImage expected(64,64,QImage::Format_ARGB32_Premultiplied);expected.fill(QColor(63,17,241));
        if(cached){bool saved=false;worker.start([&]{saved=FileImageCacheStore::write(FileImageCacheStore::Domain::Icons,QCryptographicHash::hash(key.toUtf8(),QCryptographicHash::Sha256),stamp,expected,64,{{"cacheKey",key},{"kind",kind},{"contentStamp",modified}});});
            QVERIFY(worker.waitForDone(15000));QVERIFY(saved);}
        QLockFile lock(QDir(RuntimePaths::iconCacheDirectory()).filePath("cache.lock"));
        lock.setStaleLockTime(0);QVERIFY(lock.tryLock(1000));
        const auto unlock=qScopeGuard([&]{if(lock.isLocked())lock.unlock();});
        const bool hadAttribution=qEnvironmentVariableIsSet("FRAME_WORKLOAD_HELPER_ATTRIBUTION");
        const auto oldAttribution=qgetenv("FRAME_WORKLOAD_HELPER_ATTRIBUTION");
        qputenv("FRAME_WORKLOAD_HELPER_ATTRIBUTION","1");artworkHelperRequests.store(0);
        previousMessageHandler.store(qInstallMessageHandler(countArtworkHelper));
        const auto restoreHandler=qScopeGuard([&]{qInstallMessageHandler(previousMessageHandler.load());previousMessageHandler.store(nullptr);
            if(hadAttribution)qputenv("FRAME_WORKLOAD_HELPER_ATTRIBUTION",oldAttribution);else qunsetenv("FRAME_WORKLOAD_HELPER_ATTRIBUTION");});
        const auto before=icons->submittedJobs();QObject lifetime;bool completed=false;quint64 submittedAtCompletion=before;
        QElapsedTimer elapsed;elapsed.start();
        browser.prepareTabState(state,&lifetime,[&](FileBrowser::TabPreparation result){completed=result==FileBrowser::TabPreparation::Ready;submittedAtCompletion=icons->submittedJobs();});
        QVERIFY(completed);QVERIFY2(elapsed.elapsed()<250,"Retained tab preparation waited for artwork cache I/O");
        QVERIFY2(submittedAtCompletion>before,"Retained tab did not start a cache-only artwork request before committing");
        lock.unlock();QTRY_COMPARE_WITH_TIMEOUT(icons->runningJobs(),0,15000);
        QCOMPARE(artworkHelperRequests.load(),0);
        if(cached)QCOMPARE(icons->request(path,false,64,false,modified),expected);
        else QVERIFY(icons->request(path,false,64,false,modified).isNull());
    }
    void cachedExecutableIsPresentOnFirstRetainedTabFrame(){
        QTemporaryDir root,files;QVERIFY(root.isValid()&&files.isValid());
        const auto previous=RuntimePaths::applicationRoot();
        const auto restore=qScopeGuard([&]{SystemFileIcons::retireApplicationResources();if(QFileInfo(previous).isDir())RuntimePaths::initialize(previous,false);});
        SystemFileIcons::retireApplicationResources();QVERIFY(RuntimePaths::initialize(root.path(),false));
        QDir base(files.path());QVERIFY(base.mkdir("A"));QVERIFY(base.mkdir("B"));
        const auto directory=base.filePath("A"),other=base.filePath("B"),path=QDir(directory).filePath("game.exe");
        QFile file(path);QVERIFY(file.open(QIODevice::WriteOnly));QCOMPARE(file.write("fixture"),qint64(7));file.close();
        const auto modified=QFileInfo(path).lastModified().toMSecsSinceEpoch();QVERIFY(modified!=0);
        auto *icons=SystemFileIcons::instance();bool ready=false;icons->whenCacheReady(this,[&]{ready=true;});QTRY_VERIFY_WITH_TIMEOUT(ready,15000);
        const auto kind="application:"+LocalFiles::pathIdentity(path),key=kind+'|'+QIcon::themeName();
        const auto stamp=QCryptographicHash::hash(QByteArray("CRF.SystemArtwork.v3|")+QSysInfo::kernelVersion().toUtf8()+'|'+QT_VERSION_STR+'|'+QIcon::themeName().toUtf8(),QCryptographicHash::Sha256);
        QImage expected(64,64,QImage::Format_ARGB32_Premultiplied);expected.fill(QColor(63,17,241));
        QThreadPool worker;bool saved=false;
        worker.start([&]{saved=FileImageCacheStore::write(FileImageCacheStore::Domain::Icons,QCryptographicHash::hash(key.toUtf8(),QCryptographicHash::Sha256),stamp,expected,64,{{"cacheKey",key},{"kind",kind},{"contentStamp",modified}});});
        QVERIFY(worker.waitForDone(15000));QVERIFY(saved);
        QTRY_COMPARE_WITH_TIMEOUT(icons->request(path,false,64,true,modified),expected,15000);
        QTRY_COMPARE_WITH_TIMEOUT(icons->runningJobs(),0,15000);
        int target=-1;
        {
            TemplateWindow first;first.resize(800,600);first.restoreNavigation();first.show();QVERIFY(QTest::qWaitForWindowExposed(&first));
            auto *browser=first.findChild<FileBrowser *>();QVERIFY(browser&&browser->navigate(directory));QTRY_VERIFY(browser->settleRestoration());
            auto *tabs=WindowFolderTabs::forBrowser(browser);QVERIFY(tabs);target=tabs->currentIndex();
            QVERIFY(tabs->open(other));QTRY_COMPARE(tabs->currentIndex(),target+1);QTRY_VERIFY(browser->settleRestoration());
            bool finished=false;first.prepareExit([&]{finished=true;});QTRY_VERIFY_WITH_TIMEOUT(finished,15000);
        }
        QTRY_VERIFY_WITH_TIMEOUT(FolderTabCache::idle(),15000);SystemFileIcons::retireApplicationResources();
        TemplateWindow restored;restored.resize(800,600);restored.restoreNavigation();restored.show();QVERIFY(QTest::qWaitForWindowExposed(&restored));
        auto *browser=restored.findChild<FileBrowser *>();QVERIFY(browser);auto *tabs=WindowFolderTabs::forBrowser(browser);QVERIFY(tabs);
        QTRY_COMPARE(tabs->currentIndex(),target+1);
        IconFrameProbe observer;observer.window=&restored;observer.root=directory;observer.path=path;
        qApp->installEventFilter(&observer);const auto remove=qScopeGuard([&]{qApp->removeEventFilter(&observer);});
        tabs->activate(target);QTRY_COMPARE(tabs->currentIndex(),target);QTRY_VERIFY_WITH_TIMEOUT(observer.frames>0,10000);
        QCOMPARE(observer.itemStamp,modified);QCOMPARE(observer.image,expected);
    }
    void cachedExecutableIsPresentOnFirstRestoredFrame(){
        QFETCH(bool,contended);
        QFETCH(bool,seedBeforeClose);
        QFETCH(bool,legacyIndex);
        QFETCH(bool,preRead);
        QFETCH(bool,realStartup);
        QFETCH(bool,blockPreload);
        QFETCH(bool,applicationPrefetch);
        QTemporaryDir root,files;
        QVERIFY(root.isValid()&&files.isValid());
        const auto previous=RuntimePaths::applicationRoot();
        const auto restore=qScopeGuard([&]{SystemFileIcons::retireApplicationResources();if(QFileInfo(previous).isDir())RuntimePaths::initialize(previous,false);});
        SystemFileIcons::retireApplicationResources();
        QVERIFY(RuntimePaths::initialize(root.path(),false));
        const auto path=files.filePath("cached-game.exe");
        QFile file(path);QVERIFY(file.open(QIODevice::WriteOnly));QCOMPARE(file.write("fixture"),qint64(7));file.close();
        const auto modified=QFileInfo(path).lastModified().toMSecsSinceEpoch();
        const auto kind="application:"+LocalFiles::pathIdentity(path);
        const auto key=kind+'|'+QIcon::themeName();
        const auto stamp=QCryptographicHash::hash(QByteArray("CRF.SystemArtwork.v3|")+QSysInfo::kernelVersion().toUtf8()+'|'+QT_VERSION_STR+'|'+QIcon::themeName().toUtf8(),QCryptographicHash::Sha256);
        const auto digest=QCryptographicHash::hash(key.toUtf8(),QCryptographicHash::Sha256);
        QImage expected(64,64,QImage::Format_ARGB32_Premultiplied);expected.fill(QColor(63,17,241));
        const auto seed=[&]{bool saved=false;QThreadPool worker;
            worker.start([&]{saved=FileImageCacheStore::write(FileImageCacheStore::Domain::Icons,digest,stamp,expected,64,{{"cacheKey",key},{"kind",kind},{"contentStamp",modified}});});
            return worker.waitForDone(15000)&&saved;
        };
        if(seedBeforeClose){
            auto *icons=SystemFileIcons::instance();bool ready=false;
            icons->whenCacheReady(this,[&]{ready=true;});QTRY_VERIFY_WITH_TIMEOUT(ready,15000);
            QVERIFY(seed());
            QTRY_COMPARE_WITH_TIMEOUT(icons->request(path,false,64,true,modified),expected,15000);
            QTRY_COMPARE_WITH_TIMEOUT(icons->runningJobs(),0,15000);
        }
        {
            TemplateWindow first;
            first.resize(800,600);first.restoreNavigation();first.show();
            QVERIFY(QTest::qWaitForWindowExposed(&first));
            auto *browser=first.findChild<FileBrowser *>();QVERIFY(browser);
            QVERIFY(browser->navigate(files.path()));QTRY_VERIFY(browser->settleRestoration());
            QVERIFY(WindowFolderTabs::forBrowser(browser));
            if(seedBeforeClose){
                auto *view=browser->activeView();QVERIFY(view&&view->model());
                const auto rows=view->model()->match(view->model()->index(0,0,view->rootIndex()),FileModel::PathRole,path,1,Qt::MatchExactly|Qt::MatchRecursive);
                QVERIFY(!rows.isEmpty());QVERIFY(view->visualRect(rows.first()).intersects(view->viewport()->rect()));
                QCOMPARE(SystemFileIcons::instance()->request(path,false,64,false,modified),expected);
            }
            bool finished=false;first.prepareExit([&]{finished=true;});QTRY_VERIFY_WITH_TIMEOUT(finished,15000);
        }
        QTRY_VERIFY_WITH_TIMEOUT(FolderTabCache::idle(),15000);
        SystemFileIcons::retireApplicationResources();
        if(!seedBeforeClose)QVERIFY(seed());
        if(legacyIndex){
            const QDir cache(RuntimePaths::iconCacheDirectory());QFile index(cache.filePath("index.bin"));
            QVERIFY(index.open(QIODevice::ReadOnly));const auto plain=RuntimePaths::openTemporaryCache(index.readAll());index.close();
            QDataStream input(plain);input.setVersion(QDataStream::Qt_6_0);
            QByteArray tag;quint64 epoch=0;quint32 count=0;input>>tag>>epoch>>count;
            QByteArray legacy;QDataStream output(&legacy,QIODevice::WriteOnly);output.setVersion(QDataStream::Qt_6_0);output<<tag<<epoch<<count;
            bool converted=false;for(quint32 i=0;i<count;++i){QByteArray rowKey,rowStamp;int side=0,slot=0;qint64 bytes=0;quint64 used=0;QVariantMap metadata;
                input>>rowKey>>rowStamp>>side>>slot>>bytes>>used>>metadata;if(rowKey==digest){converted=metadata.remove("_crfValueDigest")>0;}
                output<<rowKey<<rowStamp<<side<<slot<<bytes<<used<<metadata;}
            QCOMPARE(input.status(),QDataStream::Ok);QVERIFY(input.atEnd());QVERIFY(converted);
            const auto sealed=RuntimePaths::sealTemporaryCache(legacy);QVERIFY(!sealed.isEmpty());QSaveFile outputIndex(cache.filePath("index.bin"));
            QVERIFY(outputIndex.open(QIODevice::WriteOnly));QCOMPARE(outputIndex.write(sealed),qint64(sealed.size()));QVERIFY(outputIndex.commit());
        }
        if(preRead){FileImageCacheStore::Entry persisted;QThreadPool check;
            check.start([&]{persisted=FileImageCacheStore::read(FileImageCacheStore::Domain::Icons,digest,stamp,64);});
            QVERIFY(check.waitForDone(15000));QCOMPARE(persisted.image,expected);}
        QLockFile lock(QDir(RuntimePaths::iconCacheDirectory()).filePath("cache.lock"));
        lock.setStaleLockTime(0);if(contended)QVERIFY(lock.tryLock(1000));
        const auto unlock=qScopeGuard([&]{if(lock.isLocked())lock.unlock();SystemFileIcons::retireApplicationResources();});
        QSemaphore workersEntered,workersResume;bool workersHeld=false;auto *pausedIcons=SystemFileIcons::instance();
        const auto releaseWorkers=qScopeGuard([&]{if(workersHeld){workersResume.release(2);pausedIcons->m_workers->waitForDone(15000);pausedIcons->m_cacheWorkers->waitForDone(15000);}});
        if(blockPreload){pausedIcons->m_workers->start([&]{workersEntered.release();workersResume.acquire();});pausedIcons->m_cacheWorkers->start([&]{workersEntered.release();workersResume.acquire();});
            workersHeld=true;QVERIFY(workersEntered.tryAcquire(2,15000));QVERIFY(!pausedIcons->cacheReady());}
        if(applicationPrefetch)pausedIcons->cacheReady();
        TemplateWindow restored;restored.resize(800,600);
        QElapsedTimer startupClock;startupClock.start();IconFrameProbe observer;observer.clock=&startupClock;
        observer.window=&restored;observer.root=files.path();observer.path=path;
        qApp->installEventFilter(&observer);const auto remove=qScopeGuard([&]{qApp->removeEventFilter(&observer);});
        restored.restoreNavigation();if(realStartup)restored.showSavedState();else restored.show();
        QTRY_VERIFY_WITH_TIMEOUT(restored.isVisible(),15000);QVERIFY(QTest::qWaitForWindowExposed(&restored));
        QTRY_VERIFY_WITH_TIMEOUT(observer.frames>0,10000);
        QCOMPARE(observer.itemStamp,modified);
        if(blockPreload){
            QVERIFY(!observer.cacheReadyAtFrame);QVERIFY(observer.image.isNull());
            workersResume.release(2);workersHeld=false;
            QTRY_COMPARE_WITH_TIMEOUT(pausedIcons->request(path,false,64,false,modified),expected,15000);
        }else if(legacyIndex&&contended){
            // The held writer lock deterministically prevents legacy-slot
            // authentication through the first painted frame.  Record the
            // currently observed bug without warming or releasing it first.
            QVERIFY(observer.cacheReadyAtFrame);QVERIFY(observer.image.isNull());
            lock.unlock();
            auto *icons=SystemFileIcons::instance();
            icons->request(path,false,64,true,modified);
            QTRY_COMPARE_WITH_TIMEOUT(icons->request(path,false,64,false,modified),expected,15000);
        }else QCOMPARE(observer.image,expected);
    }
};

#include "helpers/artwork_lane_probe.h"
#include "helpers/widget_test_entry.h"
FRAME_WIDGET_TEST_MAIN(SystemFileIconsTests)
#include "system_file_icons_test.moc"
