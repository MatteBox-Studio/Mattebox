#include <QtTest>
#include <QTemporaryDir>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QAbstractItemView>
#include <functional>
#include <filesystem>
#include <QStandardPaths>
#include <QLineEdit>
#include <QProcess>
#include <QProcessEnvironment>
#include <QTimer>
#include <QThreadPool>
#include <QSemaphore>
#include <QScopeGuard>
#include <QApplication>
#include <QClipboard>
#include <QMimeData>
#include "runtime/background_process.h"
#include "runtime/file_operations.h"
#include "runtime/file_operation_history.h"
#include "runtime/file_mutation.h"
#include "runtime/directory_monitor.h"
#include "runtime/directory_fallback.h"
#include "runtime/file_locations.h"
#include "runtime/mime_provider_identity.h"
#include "ui/theme/localized_text.h"
#ifdef Q_OS_WIN
#include <qt_windows.h>
#include <sherrors.h>
#include "runtime/directory_events_windows.h"
#include <QJsonDocument>
#include <QElapsedTimer>
#include <QThread>
#include <array>
#endif
#include "ui/controls/file_browser.h"
#include "runtime/mime_batch_owner.h"
#include "runtime/mime_classification_service.h"
#include "runtime/file_types.h"
#include "ui/controls/tile_thumbnails.h"
#include "runtime/file_thumbnail_cache.h"
#include "runtime/runtime_paths.h"
#include "runtime/folder_tab_cache.h"
#include "ui/models/local_files.h"
#include "ui/models/file_model.h"
#include "ui/windows/template_window.h"
#include "ui/windows/window_folder_tabs.h"
#include "imported/runtime_smoke_input.h"

class FileOperationHistoryTests final:public QObject {
    Q_OBJECT
    RuntimeSmokeInput m_input{false};
    FileOperations *owner()const{return FileOperations::instance();}
    static bool write(const QString &path,const QByteArray &bytes="data"){QFile file(path);return file.open(QIODevice::WriteOnly)&&file.write(bytes)==bytes.size();}
    static QByteArray read(const QString &path){QFile file(path);return file.open(QIODevice::ReadOnly)?file.readAll():QByteArray();}
    static QString historyMove(const QString &from,const QString &to){
        const auto error=FileMutation::rename(from,to);return error?QString::fromStdString(error.message()):QString();
    }
    bool run(const std::function<quint64()> &start,bool success=true){
        QSignalSpy results(owner(),&FileOperations::finished);const auto id=start();if(!id)return false;
        const auto result=[&]{for(const auto &row:results)if(row[0].toULongLong()==id)return row;return QList<QVariant>();};
        const bool done=QTest::qWaitFor([&]{return !result().isEmpty();},15000);
        if(done&&result()[1].toBool()!=success)qWarning()<<"file history job failed"<<result()[2];
        return done&&result()[1].toBool()==success&&QTest::qWaitFor([&]{return owner()->historyCleanupCount()==0;},5000);
    }
private slots:
    void mappedProviderClassificationUsesTheSharedNamespaceOwner(){
#ifdef Q_OS_WIN
        for(const auto device:{u"\\Device\\Mup\\server\\share",u"\\Device\\hgfs\\share",u"\\Device\\VBoxMiniRdr\\share",u"\\Device\\WebDavRedirector\\share"})
            QVERIFY(FileLocations::networkDosDevice(QStringView(device)));
        QVERIFY(!FileLocations::networkDosDevice(u"\\Device\\HarddiskVolume4"));
#else
        QSKIP("Windows DOS device classification");
#endif
    }
    void mappedSharedDirectoryRestoresCorrectStartupRoot(){
#ifndef Q_OS_WIN
        QSKIP("Windows mapped-share acceptance");
#else
        const auto root=qEnvironmentVariable("FRAME_TEST_SHARED_DIRECTORY");if(root.isEmpty())QSKIP("Explicit isolated shared-directory fixture not provided");
        QTemporaryDir data,other;QTemporaryDir shared(QDir(root).filePath("crf-startup-XXXXXX"));QVERIFY(data.isValid()&&other.isValid()&&shared.isValid());
        QVERIFY(QDir(shared.path()).mkdir("nested"));QVERIFY(write(QDir(shared.path()).filePath("expected.txt")));
        const auto previous=RuntimePaths::applicationRoot();const auto restore=qScopeGuard([&]{QTRY_VERIFY_WITH_TIMEOUT(FolderTabCache::idle(),15000);QVERIFY(RuntimePaths::initialize(previous,false));});QVERIFY(RuntimePaths::initialize(data.path(),false));
        {TemplateWindow window;window.restoreNavigation();window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));auto *browser=window.findChild<FileBrowser *>();QVERIFY(browser&&browser->navigate(shared.path()));QTRY_VERIFY_WITH_TIMEOUT(browser->settleRestoration(),15000);
         auto state=browser->state();state.mode=FileBrowser::Mode::Tree;browser->restoreState(state);QTRY_VERIFY_WITH_TIMEOUT(browser->settleRestoration(),15000);
         auto *tabs=WindowFolderTabs::forBrowser(browser);const int target=tabs->currentIndex();QVERIFY(tabs->open(other.path()));QTRY_VERIFY_WITH_TIMEOUT(tabs->currentIndex()!=target,15000);tabs->activate(target);QTRY_COMPARE_WITH_TIMEOUT(tabs->currentIndex(),target,15000);QTRY_VERIFY_WITH_TIMEOUT(browser->settleRestoration(),15000);
         bool done=false;window.prepareExit([&]{done=true;});QTRY_VERIFY_WITH_TIMEOUT(done,15000);}
        QTRY_VERIFY_WITH_TIMEOUT(FolderTabCache::idle(),15000);TemplateWindow window;
        struct RootPaintProbe final:QObject{TemplateWindow *window=nullptr;QString target;bool wrong=false;int frames=0;
          bool eventFilter(QObject *object,QEvent *event)override{if(event->type()!=QEvent::Paint||!window->isVisible())return false;auto *browser=window->findChild<FileBrowser *>();if(!browser||LocalFiles::pathIdentity(browser->directory())!=LocalFiles::pathIdentity(target))return false;auto *view=browser->activeView();if(!view||object!=view->viewport()||!view->model())return false;++frames;const auto root=view->rootIndex();if(view->model()->rowCount(root)>0&&(!root.isValid()||LocalFiles::pathIdentity(root.data(FileModel::IdentityRole).toString())!=LocalFiles::pathIdentity(target)))wrong=true;return false;}} probe;
        probe.window=&window;probe.target=shared.path();qApp->installEventFilter(&probe);const auto removeProbe=qScopeGuard([&]{qApp->removeEventFilter(&probe);});
        window.restoreNavigation();window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));auto *browser=window.findChild<FileBrowser *>();QVERIFY(browser);
        QTRY_COMPARE_WITH_TIMEOUT(LocalFiles::pathIdentity(browser->directory()),LocalFiles::pathIdentity(shared.path()),15000);
        const auto correct=[&]{auto *view=browser->activeView();return view&&view->model()&&view->rootIndex().isValid()&&LocalFiles::pathIdentity(view->rootIndex().data(FileModel::IdentityRole).toString())==LocalFiles::pathIdentity(shared.path());};
        QTRY_VERIFY_WITH_TIMEOUT(correct(),20000);QTRY_VERIFY_WITH_TIMEOUT(browser->localFiles()->index(QDir(shared.path()).filePath("expected.txt")).isValid(),20000);
        QTRY_VERIFY_WITH_TIMEOUT(probe.frames>0,10000);QVERIFY2(!probe.wrong,"The restored shared tab painted rows from another model root");QVERIFY2(correct(),"The restored shared tab is showing another model root");
#endif
    }
    void directoryFallbackWorkerLifetimeTracksVisibleDemand(){
        QTemporaryDir files;QVERIFY(files.isValid());DirectoryFallback first,second;
        first.setPaths({files.path()});auto *pool=qApp->findChild<QThreadPool *>("speculativeNetworkPathWorkers");QVERIFY(pool);QCOMPARE(pool->expiryTimeout(),4000);
        second.setPaths({files.path()});first.setPaths({});QCOMPARE(pool->expiryTimeout(),4000);
        second.setPaths({});QCOMPARE(pool->expiryTimeout(),1000);
        LocalFiles native;native.setFallbackVisible(true);native.watchDirectory(files.path(),{});native.prepareLocation(files.path(),&native);
        QTRY_VERIFY_WITH_TIMEOUT(native.isDirectoryLoaded(files.path()),15000);auto *monitor=native.findChild<DirectoryMonitor *>();QVERIFY(monitor);
        QTRY_VERIFY_WITH_TIMEOUT(monitor->isSettled()&&monitor->registeredPaths().contains(files.path()),15000);
        QVERIFY(!native.findChild<DirectoryFallback *>());
    }
    void unsupportedSharedTabStopsAndResumesOnActivation(){
#ifndef Q_OS_WIN
        QSKIP("Windows mapped-share acceptance");
#else
        const auto root=qEnvironmentVariable("FRAME_TEST_SHARED_DIRECTORY"),alias=qEnvironmentVariable("FRAME_TEST_SHARED_ALIAS");
        if(root.isEmpty()||alias.isEmpty())QSKIP("Explicit isolated shared-directory fixture not provided");
        QTemporaryDir data,other;QTemporaryDir shared(QDir(root).filePath("crf-tab-XXXXXX"));QVERIFY(data.isValid()&&other.isValid()&&shared.isValid());
        const auto previous=RuntimePaths::applicationRoot();const auto restore=qScopeGuard([&]{QTRY_VERIFY_WITH_TIMEOUT(FolderTabCache::idle(),15000);QVERIFY(RuntimePaths::initialize(previous,false));});
        QVERIFY(RuntimePaths::initialize(data.path(),false));const auto aliasPath=QDir(alias).filePath(QFileInfo(shared.path()).fileName());QVERIFY(QFileInfo(aliasPath).isDir());
        TemplateWindow window;window.restoreNavigation();window.resize(900,650);window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));
        auto *browser=window.findChild<FileBrowser *>();QVERIFY(browser&&browser->navigate(shared.path()));QTRY_VERIFY_WITH_TIMEOUT(browser->settleRestoration(),15000);
        auto *tabs=WindowFolderTabs::forBrowser(browser);QVERIFY(tabs);const int target=tabs->currentIndex();
        QTRY_VERIFY_WITH_TIMEOUT(browser->localFiles()->findChild<DirectoryFallback *>(),15000);
        QVERIFY(tabs->open(other.path()));QTRY_VERIFY_WITH_TIMEOUT(tabs->currentIndex()!=target,15000);
        QTRY_VERIFY_WITH_TIMEOUT(!browser->localFiles()->findChild<DirectoryFallback *>(),15000);
        const auto python=QStandardPaths::findExecutable("python");QVERIFY(!python.isEmpty());QProcess child;
        child.start(python,{QStringLiteral("-c"),QStringLiteral("from pathlib import Path; import sys; Path(sys.argv[1]).write_bytes(b'external')"),QDir(aliasPath).filePath("while-inactive.txt")});
        QVERIFY(child.waitForStarted(5000));QVERIFY(child.waitForFinished(15000));QCOMPARE(child.exitCode(),0);
        tabs->activate(target);QTRY_COMPARE_WITH_TIMEOUT(tabs->currentIndex(),target,15000);
        QTRY_VERIFY_WITH_TIMEOUT(browser->localFiles()->findChild<DirectoryFallback *>(),15000);
        QTRY_VERIFY_WITH_TIMEOUT(browser->localFiles()->index(QDir(shared.path()).filePath("while-inactive.txt")).isValid(),20000);
        window.hide();QTRY_VERIFY_WITH_TIMEOUT(!browser->localFiles()->findChild<DirectoryFallback *>(),10000);
        window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));QTRY_VERIFY_WITH_TIMEOUT(browser->localFiles()->findChild<DirectoryFallback *>(),15000);
#endif
    }
    void unsupportedDirectoryFallbackOnlyPublishesChangedPaths(){
        QTemporaryDir first,second;QVERIFY(first.isValid()&&second.isValid());
        QVERIFY(write(first.filePath("first.txt")));QVERIFY(write(second.filePath("second.txt")));
        DirectoryFallback fallback;QSignalSpy changed(&fallback,&DirectoryFallback::changed);auto *timer=fallback.findChild<QTimer *>("unsupportedDirectoryFallback");QVERIFY(timer);
        fallback.setPaths({first.path(),second.path()});QTRY_COMPARE_WITH_TIMEOUT(changed.size(),2,15000);QTRY_VERIFY(timer->isActive());QCOMPARE(timer->interval(),2000);
        changed.clear();timer->start(0);QTRY_VERIFY_WITH_TIMEOUT(timer->isActive()&&timer->interval()==2000,15000);QTest::qWait(100);QCOMPARE(changed.size(),0);
        QVERIFY(write(second.filePath("new.txt")));timer->start(0);QTRY_COMPARE_WITH_TIMEOUT(changed.size(),1,15000);QCOMPARE(changed.first().first().toString(),second.path());
        changed.clear();fallback.invalidate(second.path());timer->start(0);
        QTRY_COMPARE_WITH_TIMEOUT(changed.size(),1,15000);QCOMPARE(changed.first().first().toString(),second.path());
        fallback.setPaths({});QVERIFY(!timer->isActive());changed.clear();QVERIFY(write(first.filePath("after-stop.txt")));QTest::qWait(250);QCOMPARE(changed.size(),0);
    }
    void fallbackChangeDuringReadSchedulesFreshReceipt(){
#ifndef Q_OS_WIN
        QSKIP("Windows mapped-share acceptance");
#else
        const auto root=qEnvironmentVariable("FRAME_TEST_SHARED_DIRECTORY"),alias=qEnvironmentVariable("FRAME_TEST_SHARED_ALIAS");
        if(root.isEmpty()||alias.isEmpty())QSKIP("Explicit isolated shared-directory fixture not provided");
        QTemporaryDir directory(QDir(root).filePath("crf-race-XXXXXX"));QVERIFY(directory.isValid());
        const auto aliasPath=QDir(alias).filePath(QFileInfo(directory.path()).fileName());QVERIFY(QFileInfo(aliasPath).isDir());
        bool hold=false;std::function<void()> receipt;LocalFiles::DirectoryAdmission admission;
        admission.deferReceipt=[&](const QString &path,std::function<void()> resume){if(hold&&LocalFiles::pathIdentity(path)==LocalFiles::pathIdentity(directory.path())){hold=false;receipt=std::move(resume);return true;}return false;};
        LocalFiles files(nullptr,admission);files.setFallbackVisible(true);files.watchDirectory(directory.path(),{});files.prepareLocation(directory.path(),&files);
        QTRY_VERIFY_WITH_TIMEOUT(files.isDirectoryLoaded(directory.path()),15000);
        DirectoryFallback *fallback=nullptr;QTimer *timer=nullptr;
        QTRY_VERIFY_WITH_TIMEOUT((fallback=files.findChild<DirectoryFallback *>())&&(timer=fallback->findChild<QTimer *>("unsupportedDirectoryFallback"))&&timer->isActive(),15000);
        hold=true;files.reloadDirectory(directory.path(),false,true,false);QTRY_VERIFY_WITH_TIMEOUT(bool(receipt),15000);
        QSignalSpy changed(fallback,&DirectoryFallback::changed);const auto python=QStandardPaths::findExecutable("python");QVERIFY(!python.isEmpty());QProcess child;
        child.start(python,{QStringLiteral("-c"),QStringLiteral("from pathlib import Path; import sys; Path(sys.argv[1]).write_bytes(b'external')"),QDir(aliasPath).filePath("during-read.txt")});
        QVERIFY(child.waitForStarted(5000));QVERIFY(child.waitForFinished(15000));QCOMPARE(child.exitCode(),0);
        QTRY_VERIFY_WITH_TIMEOUT(!changed.isEmpty(),15000);auto deliver=std::move(receipt);deliver();
        QTRY_VERIFY_WITH_TIMEOUT(files.index(QDir(directory.path()).filePath("during-read.txt")).isValid(),15000);
#endif
    }
    void externalMappedAliasUpdatesVisibleDirectory(){
#ifndef Q_OS_WIN
        QSKIP("Windows mapped-share acceptance");
#else
        const auto root=qEnvironmentVariable("FRAME_TEST_SHARED_DIRECTORY"),alias=qEnvironmentVariable("FRAME_TEST_SHARED_ALIAS");
        if(root.isEmpty()||alias.isEmpty())QSKIP("Explicit isolated shared-directory fixture not provided");
        const auto python=QStandardPaths::findExecutable("python");if(python.isEmpty())QSKIP("External fixture writer unavailable");
        QTemporaryDir directory(QDir(root).filePath("crf-monitor-XXXXXX"));QVERIFY(directory.isValid());
        const auto name=QFileInfo(directory.path()).fileName();const auto aliasPath=QDir(alias).filePath(name);
        QVERIFY(QFileInfo(aliasPath).isDir());LocalFiles files;files.setFallbackVisible(true);files.watchDirectory(directory.path(),{});files.prepareLocation(directory.path(),&files);
        QTRY_VERIFY_WITH_TIMEOUT(files.isDirectoryLoaded(directory.path()),15000);
        auto *monitor=files.findChild<DirectoryMonitor *>();QVERIFY(monitor);
        QTRY_VERIFY_WITH_TIMEOUT(monitor->isSettled(),15000);
        QTimer *fallback=nullptr;if(monitor->unsupportedPaths().contains(directory.path())){
            QTRY_VERIFY_WITH_TIMEOUT((fallback=files.findChild<QTimer *>("unsupportedDirectoryFallback"))&&fallback->isActive(),15000);
        }else QVERIFY2(monitor->registeredPaths().contains(directory.path()),"Neither native notifications nor an explicit unsupported result was reported");
        const auto target=QDir(aliasPath).filePath("external.txt");QProcess child;
        child.start(python,{QStringLiteral("-c"),QStringLiteral("from pathlib import Path; import sys; Path(sys.argv[1]).write_bytes(b'external')"),target});
        QVERIFY(child.waitForStarted(5000));QVERIFY(child.waitForFinished(15000));QCOMPARE(child.exitCode(),0);
        QTRY_VERIFY_WITH_TIMEOUT(files.index(QDir(directory.path()).filePath("external.txt")).isValid(),15000);
        files.setFallbackVisible(false);QVERIFY(!files.findChild<QTimer *>("unsupportedDirectoryFallback"));
#endif
    }
    void smallRetainedThumbnailPresentationReusesMemoryImmediately(){
        QTemporaryDir directory;QVERIFY(directory.isValid());const auto path=directory.filePath("cached.png");
        const auto key=FileThumbnailCache::identity(path,12,34);QImage image(32,32,QImage::Format_ARGB32);image.fill(Qt::red);
        FileThumbnailCache::remember(key,image,64,FileThumbnailCache::Validation::Verified);
        QVariantList rows{QVariantMap{{"name","cached.png"},{"path",path},{"folder",false},{"bytes",12},{"modified",34}},
            QVariantMap{{"name","manifest.json"},{"path",directory.filePath("manifest.json")},{"folder",false},{"bytes",5},{"modified",34}}};
        QObject owner;bool selected=false,ready=false;
        TileThumbnails::prepareCachedPresentation(&owner,rows,directory.path(),{},[&](const QVariantList &cached){
            selected=cached.size()==1;if(!selected)return QVariantList{};auto row=cached.first().toMap();row.insert("previewSide",64);return QVariantList{row};
        },[&]{ready=true;},FileThumbnailCache::ReadPolicy::RetainedPresentation,&owner);
        QTRY_VERIFY(ready);QVERIFY(selected);QVERIFY(!FileThumbnailCache::memory(key).image.isNull());
        FileThumbnailCache::releasePreparedMemory(&owner);
        auto *cancelled=new QObject;bool late=false;
        TileThumbnails::prepareCachedPresentation(cancelled,rows,directory.path(),{},[&](const QVariantList &){late=true;return QVariantList{};},[&]{late=true;});
        delete cancelled;QCoreApplication::processEvents();QVERIFY(!late);
    }
    void unknownImageTypeUsesAsyncClassificationBeforeThumbnail(){
        const QString name="preview.ora";
        if(!FileTypes::accepts(FileTypes::Images,name,false)||FileTypes::knownImageName(name)||FileTypes::definitelyNotMedia(name))
            QSKIP("The current provider does not expose a distinct image/openraster filename");
        QTemporaryDir files;QVERIFY(files.isValid());const auto path=files.filePath(name);
        QImage image(24,24,QImage::Format_ARGB32);image.fill(Qt::red);QVERIFY(image.save(path,"PNG"));
        QFileInfo info(path);TileThumbnails thumbnails;thumbnails.beginVisibleSet(1);
        QVERIFY(thumbnails.request(path,info.size(),info.lastModified().toMSecsSinceEpoch(),64).isNull());
        QTRY_VERIFY_WITH_TIMEOUT((thumbnails.request(path,info.size(),info.lastModified().toMSecsSinceEpoch(),64),thumbnails.submittedJobs()>0),30000);
        QTRY_VERIFY_WITH_TIMEOUT(!thumbnails.request(path,info.size(),info.lastModified().toMSecsSinceEpoch(),64).isNull(),30000);
    }
    void classificationServiceUsesRealMonitorAndHelper(){
        QString executable=QDir(QCoreApplication::applicationDirPath()).filePath("CRoundedFrame");
#ifdef Q_OS_WIN
        executable+=".exe";
#endif
        QVERIFY2(QFileInfo::exists(executable),qPrintable(executable));
        MimeBatchOwner batch(executable,nullptr,{"--mime-classifier-host"});MimeClassificationService service(&batch);QObject lifetime;int completed=0;
        const auto complete=[&](bool okay,QList<int> values){QVERIFY(okay);QCOMPARE(values.size(),1);++completed;};
        QVERIFY(service.request({"monitor-check.unknown"},&lifetime,complete));QTRY_COMPARE_WITH_TIMEOUT(completed,1,30000);
        int flags=0;QVERIFY(service.lookup("monitor-check.unknown",&flags));
        auto *monitor=service.findChild<DirectoryMonitor *>();QVERIFY(monitor);QVERIFY(!monitor->registeredPaths().isEmpty());
        const auto old=service.providerGeneration();emit monitor->subscriptionLost(monitor->registeredPaths().first());
        QVERIFY(service.providerGeneration()!=old);QVERIFY(!service.lookup("monitor-check.unknown",&flags));
    }
    void classificationRequestsSurviveProviderReplacementAndRespectCancellation(){
        QString executable=QDir(QCoreApplication::applicationDirPath()).filePath("CRoundedFrame");
#ifdef Q_OS_WIN
        executable+=".exe";
#endif
        QVERIFY(QFileInfo::exists(executable));
        MimeBatchOwner batch(executable,nullptr,{"--mime-classifier-host"});MimeClassificationService service(&batch);
        QObject first,second;int completed=0,failed=0,cancelled=0;
        const auto done=[&](bool okay,QList<int> flags){++completed;if(!okay||flags.size()!=1)++failed;};
        QVERIFY(service.request({"first.png"},&first,done));
        QTRY_VERIFY_WITH_TIMEOUT(batch.pendingCount()>0,10000);
        QVERIFY(service.request({"second.jpg"},&second,done));
        auto *discarded=new QObject;
        QVERIFY(service.request({"cancelled.gif"},discarded,[&](bool,QList<int>){++cancelled;}));
        service.invalidate();delete discarded;
        QTRY_COMPARE_WITH_TIMEOUT(completed,2,30000);
        QCOMPARE(failed,0);QCOMPARE(cancelled,0);
        QTRY_COMPARE_WITH_TIMEOUT(batch.pendingCount(),0,10000);
    }
    void providerInterestsKeepRealInputsAndIgnoreUnrelatedAncestors(){
        QTemporaryDir files;QVERIFY(files.isValid());const auto parent=files.path();
        const auto root=files.filePath("mime"),packages=files.filePath("mime/packages"),unknown=files.filePath("other");
        const auto interests=mimeProviderWatchInterests({root},{parent,root,packages,unknown});
        QCOMPARE(interests.value(parent),QStringList{"mime"});
        QVERIFY(!interests.contains(root));
        QVERIFY(!interests.contains(packages));QVERIFY(!interests.contains(unknown));
    }
    void directoryInterestFiltersUnrelatedChildrenAndKeepsRealChanges(){
        QTemporaryDir files;QVERIFY(files.isValid());
        DirectoryMonitor all,selected;QSignalSpy allSettled(&all,&DirectoryMonitor::settled),selectedSettled(&selected,&DirectoryMonitor::settled);
        QSignalSpy allChanges(&all,&DirectoryMonitor::changed),selectedChanges(&selected,&DirectoryMonitor::changed);
        selected.setChildNameInterests({{files.path(),QStringList{"mime"}}});all.setPaths({files.path()});selected.setPaths({files.path()});
        QTRY_VERIFY_WITH_TIMEOUT(!allSettled.isEmpty()&&!selectedSettled.isEmpty(),10000);
        {QFile file(files.filePath("unrelated.txt"));QVERIFY(file.open(QIODevice::WriteOnly));file.write("x");}
        QTRY_VERIFY_WITH_TIMEOUT(!allChanges.isEmpty(),10000);QTest::qWait(150);QCOMPARE(selectedChanges.size(),0);
        QVERIFY(QDir(files.path()).mkdir("mime"));QTRY_VERIFY_WITH_TIMEOUT(!selectedChanges.isEmpty(),10000);
        selectedChanges.clear();QVERIFY(QDir(files.path()).rename("mime","moved"));QTRY_VERIFY_WITH_TIMEOUT(!selectedChanges.isEmpty(),10000);
        selectedChanges.clear();QVERIFY(QDir(files.path()).rename("moved","mime"));QTRY_VERIFY_WITH_TIMEOUT(!selectedChanges.isEmpty(),10000);
        selectedChanges.clear();QVERIFY(QDir(files.path()).rmdir("mime"));QTRY_VERIFY_WITH_TIMEOUT(!selectedChanges.isEmpty(),10000);
        selected.setChildNameInterests({});QTRY_VERIFY_WITH_TIMEOUT(selected.isSettled(),10000);selectedChanges.clear();
        {QFile file(files.filePath("another.txt"));QVERIFY(file.open(QIODevice::WriteOnly));file.write("x");}
        QTRY_VERIFY_WITH_TIMEOUT(!selectedChanges.isEmpty(),10000);
    }
    void initTestCase(){QStandardPaths::setTestModeEnabled(true);}
    void init(){if(qEnvironmentVariableIsSet("FRAME_HISTORY_EXIT_FIXTURE"))return;QTRY_COMPARE(owner()->pendingCount(),0);QVERIFY(owner()->clearHistory());}
    void cleanup(){if(qEnvironmentVariableIsSet("FRAME_HISTORY_EXIT_FIXTURE"))return;QTRY_COMPARE(owner()->pendingCount(),0);QVERIFY(owner()->clearHistory());}
    void localizedNotificationsPreserveDataAndRejectRawSystemProse(){
        const auto fallback=QString::fromUtf16(u"\u64cd\u4f5c\u672a\u5b8c\u6210");
        QCOMPARE(UiText::notification("Rename could not be completed: C:/folder",fallback),fallback);
        QCOMPARE(UiText::notification(QString::fromUtf16(u"\u64cd\u4f5c\u5931\u8d25\uff1aPermission denied"),fallback),fallback);
        const auto localized=QString::fromUtf16(u"\u91cd\u547d\u540d\u672a\u5b8c\u6210\u3002\n\u8def\u5f84\uff1aC:/My original files/\u8d44\u6599\n\u76f8\u5173\u5360\u7528\u8fdb\u7a0b\uff1anode.exe\uff08PID 123\uff09");
        QCOMPARE(UiText::notification(localized,fallback),localized);
        for(const auto reason:{std::errc::permission_denied,std::errc::device_or_resource_busy,std::errc::file_exists,std::errc::no_space_on_device}){
            const auto text=FileMutation::describe(FileMutation::Action::Rename,{},std::make_error_code(reason));
            QVERIFY(text!=fallback);QCOMPARE(UiText::notification(text,fallback),text);
        }
#ifdef Q_OS_WIN
        QCOMPARE(FileMutation::inspect(FileMutation::Action::Move,{},std::error_code(int(COPYENGINE_E_REQUIRES_ELEVATION),std::system_category())).reason,FileMutation::Reason::Denied);
#endif
    }

    void unrelatedMutationsRunTogetherWhileOverlappingWritesWait(){
        QTemporaryDir directory;
        const auto first=directory.filePath("first"),second=directory.filePath("second");
        QSemaphore release;
        std::atomic_int started{0},completed{0};
        const auto operation=[&]{
            started.fetch_add(1,std::memory_order_release);
            release.acquire();
            completed.fetch_add(1,std::memory_order_release);
        };
        owner()->runMutation({first},operation,{directory.filePath("source-a")});
        owner()->runMutation({second},operation,{directory.filePath("source-b")});
        QVERIFY(QTest::qWaitFor([&]{return started.load(std::memory_order_acquire)==2;},2000));
        release.release(2);
        QVERIFY(QTest::qWaitFor([&]{return completed.load(std::memory_order_acquire)==2;},2000));

        started.store(0);completed.store(0);
        owner()->runMutation({first},operation,{directory.filePath("source-c")});
        owner()->runMutation({first},operation,{directory.filePath("source-d")});
        QVERIFY(QTest::qWaitFor([&]{return started.load(std::memory_order_acquire)==1;},1000));
        release.release();
        QVERIFY(QTest::qWaitFor([&]{return started.load(std::memory_order_acquire)==2;},2000));
        release.release();
        QVERIFY(QTest::qWaitFor([&]{return completed.load(std::memory_order_acquire)==2;},2000));
    }

    void preparedMutationsRespectRunningLaneAndConflictOrder(){
        QTemporaryDir directory;QVERIFY(directory.isValid());
        const auto first=directory.filePath("first"),second=directory.filePath("second"),third=directory.filePath("third");
        QSemaphore releaseFirst,releaseSecond,releasePrepared,releaseConflict;
        std::atomic_bool firstStarted{false},secondStarted{false},preparedStarted{false},conflictStarted{false};std::atomic_int completed{0};
        std::function<void()> ready;
        const auto releaseAll=qScopeGuard([&]{if(ready)ready();releaseFirst.release();releaseSecond.release();releasePrepared.release();releaseConflict.release();QTest::qWaitFor([&]{return completed.load()==4;},5000);});
        owner()->runMutation({first},[&]{firstStarted=true;releaseFirst.acquire();++completed;});
        owner()->runMutation({third},[&]{preparedStarted=true;releasePrepared.acquire();++completed;},{},[&](std::function<void()> done){ready=std::move(done);});
        owner()->runMutation({second},[&]{secondStarted=true;releaseSecond.acquire();++completed;});
        owner()->runMutation({first},[&]{conflictStarted=true;releaseConflict.acquire();++completed;});
        QTRY_VERIFY_WITH_TIMEOUT(bool(ready),5000);QTRY_VERIFY_WITH_TIMEOUT(firstStarted.load()&&secondStarted.load(),5000);
        ready();bool drained=false;QMetaObject::invokeMethod(this,[&]{drained=true;},Qt::QueuedConnection);QTRY_VERIFY(drained);
        QVERIFY(!preparedStarted.load());QVERIFY(!conflictStarted.load());
        releaseFirst.release();QTRY_VERIFY_WITH_TIMEOUT(preparedStarted.load(),5000);QVERIFY(!conflictStarted.load());
        releaseSecond.release();QTRY_VERIFY_WITH_TIMEOUT(conflictStarted.load(),5000);
        releasePrepared.release();releaseConflict.release();QTRY_COMPARE_WITH_TIMEOUT(completed.load(),4,5000);
    }

    void renameWaitsForDestinationMutation(){
        QTemporaryDir directory;QVERIFY(directory.isValid());
        const auto source=directory.filePath("source.txt"),target=directory.filePath("target.txt");QVERIFY(write(source,"source"));
        QSemaphore release;std::atomic_bool started{false};
        const auto cleanup=qScopeGuard([&]{release.release();});
        owner()->runMutation({target},[&]{started=true;release.acquire();});
        QTRY_VERIFY_WITH_TIMEOUT(started.load(),5000);QSignalSpy finished(owner(),&FileOperations::finished);
        const auto id=owner()->rename(source,QStringLiteral("target.txt"));QVERIFY(id);
        QTest::qWait(100);QVERIFY(QFile::exists(source));QVERIFY(!QFile::exists(target));QCOMPARE(finished.size(),0);
        release.release();QTRY_COMPARE_WITH_TIMEOUT(finished.size(),1,5000);QVERIFY(finished.first().at(1).toBool());
        QVERIFY(!QFile::exists(source));QVERIFY(QFile::exists(target));
    }

    void clipboardTransfersDeduplicateOnlyWhileInFlight(){
        QTemporaryDir directory;QVERIFY(directory.isValid());
        const auto source=directory.filePath("source.txt"),target=directory.filePath("target"),other=directory.filePath("other");
        QVERIFY(write(source));QVERIFY(QDir().mkpath(target));QVERIFY(QDir().mkpath(other));
        QSemaphore release;std::atomic_bool started{false};
        const auto cleanup=qScopeGuard([&]{release.release();});
        owner()->runMutation({QDir(target).filePath("source.txt")},[&]{started=true;release.acquire();});
        QTRY_VERIFY_WITH_TIMEOUT(started.load(),5000);
        QObject firstWindow,secondWindow;
        const auto oldRevision=FileOperations::clipboardRevision(100,1),newRevision=FileOperations::clipboardRevision(101,1);
        QCOMPARE(FileOperations::clipboardRevision(100,2),oldRevision);QVERIFY(newRevision!=oldRevision);
        QVERIFY(FileOperations::clipboardRevision(0,1)!=FileOperations::clipboardRevision(0,2));
        const auto first=owner()->transferClipboardWithRevision({source},target,true,&firstWindow,oldRevision);QVERIFY(first.id);QVERIFY(!first.duplicate);
        for(int i=0;i<7;++i){const auto repeated=owner()->transferClipboardWithRevision({source},target,true,&secondWindow,oldRevision);QCOMPARE(repeated.id,first.id);QVERIFY(repeated.duplicate);}
        const auto independent=owner()->transferClipboardWithRevision({source},other,true,&secondWindow,oldRevision);QVERIFY(independent.id);QVERIFY(independent.id!=first.id);
        QTRY_VERIFY_WITH_TIMEOUT(!owner()->m_transfers.contains(independent.id),15000);
        const auto move=owner()->transferClipboardWithRevision({source},target,false,&firstWindow,oldRevision);QVERIFY(move.id);QVERIFY(move.id!=first.id);
        const auto drag=owner()->transfer({source},target,true);QVERIFY(drag);QVERIFY(drag!=first.id);
        const auto newer=owner()->transferClipboardWithRevision({source},target,true,&firstWindow,newRevision);QVERIFY(newer.id);QVERIFY(newer.id!=first.id);
        owner()->cancelTransfer(newer.id);
        const auto retry=owner()->transferClipboardWithRevision({source},target,true,&firstWindow,newRevision);QVERIFY(retry.id);QVERIFY(retry.id!=newer.id);
        owner()->cancelTransfer(first.id);owner()->cancelTransfer(move.id);owner()->cancelTransfer(drag);owner()->cancelTransfer(retry.id);
        release.release();QTRY_COMPARE_WITH_TIMEOUT(owner()->pendingCount(),0,15000);
        const auto after=owner()->transferClipboardWithRevision({source},target,true,&firstWindow,newRevision);QVERIFY(after.id);QVERIFY(!after.duplicate);
        owner()->cancelTransfer(after.id);QTRY_COMPARE_WITH_TIMEOUT(owner()->pendingCount(),0,15000);
    }

    void cancellingAnAdmittedTransferRetiresWithoutReportingAFailure(){
        QTemporaryDir source,destination;const auto path=source.filePath("retained.bin"),target=destination.filePath("retained.bin");QVERIFY(write(path,"original"));
        for(bool conflict:{false,true}){
            if(conflict)QVERIFY(write(target,"retained-destination"));
            QSignalSpy cancelled(owner(),&FileOperations::transferCancelled),finished(owner(),&FileOperations::finished),conflicts(owner(),&FileOperations::transferConflict);
            const auto job=owner()->transfer({path},destination.path(),true);QVERIFY(job);owner()->cancelTransfer(job);
            QTRY_COMPARE(cancelled.count(),1);QCOMPARE(cancelled.first().first().toULongLong(),job);QCOMPARE(finished.count(),0);QCOMPARE(conflicts.count(),0);
            QTRY_COMPARE(owner()->pendingCount(),0);QCOMPARE(owner()->undoCount(),0);QCOMPARE(read(path),QByteArray("original"));
            if(conflict)QCOMPARE(read(target),QByteArray("retained-destination"));else QVERIFY(!QFileInfo::exists(target));
        }
    }




    void nativeRenameNeverOverwritesAnExistingEntry(){
        QTemporaryDir directory;const auto before=directory.filePath("before"),after=directory.filePath("after");
        QVERIFY(write(before,"original"));QVERIFY(write(after,"retained"));
        QVERIFY(FileMutation::rename(before,after));QCOMPARE(read(before),QByteArray("original"));QCOMPARE(read(after),QByteArray("retained"));
        QVERIFY(QFile::remove(after));QVERIFY(!FileMutation::rename(before,after));QCOMPARE(read(after),QByteArray("original"));
    }
    void rootSourcesShareAndIgnoreUnrelatedTraffic(){
#ifndef Q_OS_WIN
        QSKIP("Windows shared root observer contract; Linux retains scoped inotify watches");
#else
        QTRY_COMPARE(WindowsDirectoryEvents::statistics().value("sources").toInt(),0);
        QTemporaryDir directory;const auto watched=directory.filePath("watched"),unrelated=directory.filePath("unrelated");
        QVERIFY(QDir().mkpath(watched));QVERIFY(QDir().mkpath(unrelated));
        {
            DirectoryMonitor first,second;QSignalSpy a(&first,&DirectoryMonitor::settled),b(&second,&DirectoryMonitor::settled);
            first.setPaths({watched});second.setPaths({watched});QTRY_VERIFY(!a.isEmpty()&&!b.isEmpty());
            auto before=WindowsDirectoryEvents::statistics();QCOMPARE(before.value("sources").toInt(),1);QCOMPARE(before.value("threads").toInt(),1);
            QCOMPARE(before.value("subscriptions").toInt(),2);QCOMPARE(before.value("bufferBytes").toULongLong(),quint64(65536));
            QSignalSpy changed(&first,&DirectoryMonitor::changed);QElapsedTimer elapsed;elapsed.start();
            for(int item=0;item<4000;++item){const auto name=QDir(unrelated).filePath(QString::number(item));QVERIFY(write(name));QVERIFY(QFile::remove(name));}
            const auto marker=QDir(watched).filePath("marker");QVERIFY(write(marker));QTRY_VERIFY(!changed.isEmpty());
            const auto after=WindowsDirectoryEvents::statistics();
            qInfo().noquote()<<"root-observer-storm"<<QJsonDocument::fromVariant(QVariantMap{{"elapsedNs",elapsed.nsecsElapsed()},{"cpu100ns",after.value("processingCpu100ns").toULongLong()-before.value("processingCpu100ns").toULongLong()},{"records",after.value("records").toULongLong()-before.value("records").toULongLong()},{"batches",after.value("batches").toULongLong()-before.value("batches").toULongLong()},{"overflows",after.value("overflows").toULongLong()-before.value("overflows").toULongLong()},{"deliveries",after.value("deliveries").toULongLong()-before.value("deliveries").toULongLong()}}).toJson(QJsonDocument::Compact);
            // Thousands of unrelated writes cannot queue thousands of GUI events.
            QVERIFY(after.value("deliveries").toULongLong()-before.value("deliveries").toULongLong()<=quint64(4));
            QCOMPARE(after.value("sources").toInt(),1);
        }
        QTRY_COMPARE(WindowsDirectoryEvents::statistics().value("sources").toInt(),0);
        QTRY_COMPARE(WindowsDirectoryEvents::statistics().value("threads").toInt(),0);
        QCOMPARE(WindowsDirectoryEvents::statistics().value("subscriptions").toInt(),0);
#endif
    }
    void volumeAliasSharesThePhysicalSourceAndReceivesChanges(){
#ifndef Q_OS_WIN
        QSKIP("Windows physical volume alias contract");
#else
        QTemporaryDir directory;QVERIFY(directory.isValid());
        std::array<wchar_t,32768> root{},volume{};
        const auto native=QDir::toNativeSeparators(directory.path());
        QVERIFY(GetVolumePathNameW(reinterpret_cast<LPCWSTR>(native.utf16()),root.data(),DWORD(root.size())));
        QVERIFY(GetVolumeNameForVolumeMountPointW(root.data(),volume.data(),DWORD(volume.size())));
        auto alias=QString::fromWCharArray(volume.data());alias.replace('\\','/');
        alias+=directory.path().mid(QString::fromWCharArray(root.data()).size());
        QObject receiver;int ordinary=0,physical=0;
        WindowsDirectoryEvents first(&receiver,[&](const QString &path){QCOMPARE(path,directory.path());++ordinary;});
        WindowsDirectoryEvents second(&receiver,[&](const QString &path){QCOMPARE(path,alias);++physical;});
        const auto baseline=WindowsDirectoryEvents::statistics().value("sources").toInt();
        QVERIFY(first.addPath(directory.path()));QVERIFY(second.addPath(alias));
        QCOMPARE(WindowsDirectoryEvents::statistics().value("sources").toInt(),baseline+1);
        QVERIFY(write(directory.filePath("native-alias.bin"),"metadata"));
        QTRY_VERIFY(ordinary>0&&physical>0);
        first.removePath(directory.path());second.removePath(alias);
        QTRY_COMPARE(WindowsDirectoryEvents::statistics().value("sources").toInt(),baseline);
#endif
    }
    void failedNativeRootCanReadmitAnUnchangedDirectoryList(){
#ifndef Q_OS_WIN
        QSKIP("Windows overlapped cancellation/rearm failure contract");
#else
        QTemporaryDir files;DirectoryMonitor monitor;
        QSignalSpy settled(&monitor,&DirectoryMonitor::settled),changed(&monitor,&DirectoryMonitor::changed),lost(&monitor,&DirectoryMonitor::subscriptionLost);
        monitor.setPaths({files.path()});QTRY_VERIFY(!settled.isEmpty());QVERIFY(monitor.newlySubscribedPaths().contains(files.path()));
        settled.clear();changed.clear();QVERIFY(DirectoryEventsTest::failNativeRoot(files.path()));
        QTRY_VERIFY(!changed.isEmpty());QTRY_VERIFY(!lost.isEmpty());QCOMPARE(lost.first().first().toString(),files.path());
        QTRY_VERIFY_WITH_TIMEOUT(!settled.isEmpty()&&monitor.registeredPaths().contains(files.path()),10000);
        changed.clear();QVERIFY(write(files.filePath("after-rearm")));QTRY_VERIFY(!changed.isEmpty());
        settled.clear();lost.clear();QVERIFY(DirectoryEventsTest::failNativeRoot(files.path()));
        QTRY_VERIFY(!lost.isEmpty());QTRY_VERIFY_WITH_TIMEOUT(!settled.isEmpty()&&monitor.registeredPaths().contains(files.path()),10000);
        changed.clear();QVERIFY(write(files.filePath("after-second-rearm")));QTRY_VERIFY(!changed.isEmpty());
#endif
    }
    void retiredFailureCannotRemoveANewerSamePathSubscription(){
#ifndef Q_OS_WIN
        QSKIP("Windows queued native root-failure generation contract");
#else
        QTRY_COMPARE(WindowsDirectoryEvents::statistics().value("sources").toInt(),0);
        QTemporaryDir files;const auto firstPath=files.filePath("first"),secondPath=files.filePath("second");
        QVERIFY(QDir().mkdir(firstPath));QVERIFY(QDir().mkdir(secondPath));
        QObject firstReceiver,secondReceiver;int delivered=0,lost=0;
        WindowsDirectoryEvents first(&firstReceiver,[&](const QString &){++delivered;},[&](const QString &){++lost;});
        WindowsDirectoryEvents second(&secondReceiver,[](const QString &){});
        QVERIFY(first.addPath(firstPath));QVERIFY(second.addPath(secondPath));
        QVERIFY(DirectoryEventsTest::failNativeRoot(firstPath));
        // Let the native dispatcher queue the loss receipt while withholding
        // this test thread's event delivery. Replace its logical generation.
        QElapsedTimer deadline;deadline.start();
        while(WindowsDirectoryEvents::statistics().value("sources").toInt()!=0&&deadline.elapsed()<3000)QThread::msleep(1);
        QCOMPARE(WindowsDirectoryEvents::statistics().value("sources").toInt(),0);
        first.removePath(firstPath);QVERIFY(first.addPath(firstPath));
        QCoreApplication::sendPostedEvents(&firstReceiver,QEvent::MetaCall);QCOMPARE(lost,0);
        QVERIFY(first.directories().contains(firstPath));
        QVERIFY(write(QDir(firstPath).filePath("new-generation")));QTRY_VERIFY(delivered>0);
        QCOMPARE(lost,0);
#endif
    }
    void ignoredDirectoryCanReadmitAnUnchangedDirectoryList(){
#ifndef Q_OS_LINUX
        QSKIP("Linux native inotify ignored subscription contract");
#else
        QTemporaryDir files;const auto path=files.filePath("watched");QVERIFY(QDir().mkdir(path));DirectoryMonitor monitor;
        QSignalSpy settled(&monitor,&DirectoryMonitor::settled),changed(&monitor,&DirectoryMonitor::changed);
        monitor.setPaths({path});QTRY_VERIFY(!settled.isEmpty());QVERIFY(monitor.newlySubscribedPaths().contains(path));
        settled.clear();changed.clear();QVERIFY(QDir().rmdir(path));
        QTRY_VERIFY(!changed.isEmpty());QTRY_VERIFY(monitor.newlySubscribedPaths().isEmpty());
        QTRY_VERIFY(!settled.isEmpty());QTRY_VERIFY(monitor.isSettled());settled.clear();
        QVERIFY(QDir().mkdir(path));monitor.setPaths({path});QTRY_VERIFY(!settled.isEmpty());QVERIFY(monitor.newlySubscribedPaths().contains(path));
        changed.clear();QVERIFY(write(QDir(path).filePath("after-rearm")));QTRY_VERIFY(!changed.isEmpty());
#endif
    }
    void rootRouteKeepsReceivingMetadataAfterAnExternalAncestorRename(){
#ifndef Q_OS_WIN
        QSKIP("Windows root-route relocation; inotify inode relocation has separate coverage");
#else
        QTemporaryDir directory;const auto before=directory.filePath("parent"),nested=QDir(before).filePath("nested"),after=directory.filePath("renamed");
        QVERIFY(QDir().mkpath(nested));DirectoryMonitor monitor;
        QSignalSpy settled(&monitor,&DirectoryMonitor::settled),changed(&monitor,&DirectoryMonitor::changed);
        monitor.setPaths({nested});QTRY_VERIFY(!settled.isEmpty());QVERIFY(monitor.newlySubscribedPaths().contains(nested));
        QVERIFY(!FileMutation::rename(before,after));QTRY_VERIFY(!changed.isEmpty());changed.clear();
        QVERIFY(write(QDir(after).filePath("nested/new.bin"),QByteArray(32768,'x')));QTRY_VERIFY(!changed.isEmpty());
        changed.clear();QVERIFY(write(QDir(after).filePath("nested/new.bin"),QByteArray(65536,'y')));QTRY_VERIFY(!changed.isEmpty());
#endif
    }
    void externalAncestorRenameDoesNotNeedTheWatcherProcessToReleaseItsHandles(){
        const auto watched=qEnvironmentVariable("FRAME_ANCESTOR_WATCH_PATH"),ready=qEnvironmentVariable("FRAME_ANCESTOR_WATCH_READY"),stop=qEnvironmentVariable("FRAME_ANCESTOR_WATCH_STOP"),changed=qEnvironmentVariable("FRAME_ANCESTOR_WATCH_CHANGED");
        if(!watched.isEmpty()){
            DirectoryMonitor monitor;QSignalSpy subscribed(&monitor,&DirectoryMonitor::settled);
            connect(&monitor,&DirectoryMonitor::changed,this,[&](const QString &){write(changed,"native-change");});
            monitor.setPaths({watched});QTRY_VERIFY_WITH_TIMEOUT(!subscribed.isEmpty(),10000);
            QVERIFY(monitor.newlySubscribedPaths().contains(watched));QVERIFY(write(ready,"native-ready"));
            QTRY_VERIFY_WITH_TIMEOUT(QFileInfo::exists(stop),20000);return;
        }
        QTemporaryDir directory;const auto parent=directory.filePath("parent"),nested=QDir(parent).filePath("nested"),renamed=directory.filePath("renamed");
        QVERIFY(QDir().mkpath(nested));QVERIFY(write(QDir(nested).filePath("retained.txt"),"retained"));
        const auto readyPath=directory.filePath("ready"),stopPath=directory.filePath("stop"),changedPath=directory.filePath("changed");
        QProcess child;auto environment=QProcessEnvironment::systemEnvironment();
        environment.insert("FRAME_ANCESTOR_WATCH_PATH",nested);environment.insert("FRAME_ANCESTOR_WATCH_READY",readyPath);
        environment.insert("FRAME_ANCESTOR_WATCH_STOP",stopPath);environment.insert("FRAME_ANCESTOR_WATCH_CHANGED",changedPath);child.setProcessEnvironment(environment);
        BackgroundProcess::prepare(child);child.start(QCoreApplication::applicationFilePath(),{"externalAncestorRenameDoesNotNeedTheWatcherProcessToReleaseItsHandles","-o",directory.filePath("child.txt,txt")});
        const auto retire=qScopeGuard([&]{write(stopPath);if(child.state()!=QProcess::NotRunning&&!child.waitForFinished(5000)){child.kill();child.waitForFinished(5000);}});
        QVERIFY(child.waitForStarted());QTRY_VERIFY_WITH_TIMEOUT(QFileInfo::exists(readyPath),10000);
        // No FileOperations mutation lease or cooperative message reaches the
        // other process: this models Explorer or another ordinary application.
        QVERIFY(!FileMutation::rename(parent,renamed));QCOMPARE(read(QDir(renamed).filePath("nested/retained.txt")),QByteArray("retained"));
        QVERIFY(write(QDir(renamed).filePath("nested/new.txt"),"new-content"));QTRY_VERIFY_WITH_TIMEOUT(QFileInfo::exists(changedPath),10000);
        QVERIFY(write(stopPath));QTRY_COMPARE_WITH_TIMEOUT(child.state(),QProcess::NotRunning,10000);QCOMPARE(child.exitCode(),0);
    }
    void activeDirectoryMonitoringDoesNotPreventRenameOrMove(){
        QTemporaryDir source,destination;const auto before=source.filePath("watched"),after=source.filePath("renamed");
        QVERIFY(QDir().mkpath(QDir(before).filePath("nested/deeper")));QVERIFY(write(QDir(before).filePath("child.txt")));
        DirectoryMonitor monitor;QSignalSpy ready(&monitor,&DirectoryMonitor::settled);monitor.setPaths({source.path(),before,QDir(before).filePath("nested"),QDir(before).filePath("nested/deeper")});QTRY_VERIFY(!ready.isEmpty());
        DirectoryMonitor observer;QSignalSpy observed(&observer,&DirectoryMonitor::settled);observer.setPaths({QDir(before).filePath("nested/deeper")});QTRY_VERIFY(!observed.isEmpty());
        QVERIFY(run([&]{return owner()->rename(before,"renamed");}));QVERIFY(QFileInfo::exists(QDir(after).filePath("child.txt")));
        ready.clear();monitor.setPaths({source.path(),after,QDir(after).filePath("nested/deeper")});QTRY_VERIFY(!ready.isEmpty());
        QVERIFY(run([&]{return owner()->transfer({after},destination.path(),false);}));QVERIFY(QFileInfo::exists(destination.filePath("renamed/child.txt")));
        ready.clear();monitor.setPaths({destination.filePath("renamed/nested/deeper")});QTRY_VERIFY(!ready.isEmpty());
        QVERIFY(run([&]{return owner()->transfer({destination.filePath("renamed")},source.path(),false);}));QVERIFY(QFileInfo::exists(QDir(after).filePath("child.txt")));
        ready.clear();monitor.setPaths({QDir(after).filePath("nested/deeper")});QTRY_VERIFY(!ready.isEmpty());
        QVERIFY(run([&]{return owner()->removePermanently({after});}));QVERIFY(!QFileInfo::exists(after));
    }
    void occupiedFolderRenameAndMoveFailWithoutCopyingOrAddingHistory(){
#ifndef Q_OS_WIN
        QSKIP("Windows deny-delete sharing contract; POSIX occupied directories have different semantics");
#else
        QTemporaryDir directory,destination;const auto source=directory.filePath("occupied");QVERIFY(QDir().mkdir(source));QVERIFY(write(QDir(source).filePath("child.txt")));
        const auto native=QDir::toNativeSeparators(source);
        HANDLE lock=CreateFileW(reinterpret_cast<LPCWSTR>(native.utf16()),GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_WRITE,nullptr,OPEN_EXISTING,FILE_FLAG_BACKUP_SEMANTICS,nullptr);
        QVERIFY(lock!=INVALID_HANDLE_VALUE);const auto release=qScopeGuard([&]{if(lock!=INVALID_HANDLE_VALUE)CloseHandle(lock);});
        QSignalSpy results(owner(),&FileOperations::finished);
        QVERIFY(run([&]{return owner()->rename(source,"renamed");},false));
        QVERIFY(results.last()[2].toString().contains(QString::fromUtf16(u"\u4f7f\u7528")));QCOMPARE(owner()->undoCount(),0);
        QVERIFY(!results.last()[2].toString().contains("PID"));QVERIFY(!results.last()[2].toString().contains(source));
        QVERIFY(run([&]{return owner()->transfer({source},destination.path(),false);},false));
        QVERIFY(QDir(destination.path()).entryList(QDir::AllEntries|QDir::Hidden|QDir::NoDotAndDotDot).isEmpty());QCOMPARE(owner()->undoCount(),0);
        CloseHandle(lock);lock=INVALID_HANDLE_VALUE;
        QVERIFY(run([&]{return owner()->rename(source,"renamed");}));QVERIFY(QFileInfo::exists(directory.filePath("renamed/child.txt")));QCOMPARE(owner()->undoCount(),1);
#endif
    }



    void tenTransactionsAreRetainedAndANewOperationRetiresRedo(){
        QTemporaryDir source;
        for(int i=0;i<11;++i){const auto path=source.filePath(QString::number(i));QVERIFY(write(path));QVERIFY(run([&]{return owner()->rename(path,QString::number(i)+"-renamed");}));}
        QCOMPARE(owner()->undoCount(),10);for(int i=0;i<10;++i)QVERIFY(run([&]{return owner()->undo();}));
        QVERIFY(QFileInfo::exists(source.filePath("0-renamed")));QCOMPARE(owner()->undoCount(),0);QCOMPARE(owner()->redoCount(),10);
        for(int i=0;i<2;++i)QVERIFY(run([&]{return owner()->redo();}));
        QVERIFY(write(source.filePath("branch")));QVERIFY(run([&]{return owner()->rename(source.filePath("branch"),"branch-renamed");}));
        QCOMPARE(owner()->redoCount(),0);QCOMPARE(owner()->undoCount(),3);
    }
    void permanentDeletionUsesNoHistorySlotAndCannotBeRestored(){
        QTemporaryDir source;QVERIFY(write(source.filePath("original")));QVERIFY(write(source.filePath("deleted")));
        QVERIFY(run([&]{return owner()->rename(source.filePath("original"),"renamed");}));QCOMPARE(owner()->undoCount(),1);
        QVERIFY(run([&]{return owner()->removePermanently({source.filePath("deleted")});}));QCOMPARE(owner()->undoCount(),1);
        QVERIFY(run([&]{return owner()->undo();}));QVERIFY(!QFileInfo::exists(source.filePath("deleted")));QVERIFY(!QFileInfo::exists(source.filePath("renamed")));QVERIFY(QFileInfo::exists(source.filePath("original")));
    }
    void recycledBatchCanBeRestoredAndDeletedAgain(){
        QTemporaryDir source;QStringList paths;for(int i=0;i<20;++i){const auto path=source.filePath(QString::number(i));QVERIFY(write(path));paths.append(path);}
        if(!FileOperations::recycleBinEnabled()){
            QVERIFY(run([&]{return owner()->trash(paths);},false));QCOMPARE(owner()->undoCount(),0);for(const auto &path:paths)QVERIFY(QFileInfo::exists(path));
            QSKIP("Native recycling is disabled by existing system policy; rejection and zero history verified without changing policy");
        }
        QVERIFY(run([&]{return owner()->trash(paths);}));QCOMPARE(owner()->undoCount(),1);for(const auto &path:paths)QVERIFY(!QFileInfo::exists(path));
        QVERIFY(run([&]{return owner()->undo();}));for(const auto &path:paths)QCOMPARE(read(path),QByteArray("data"));
        QVERIFY(run([&]{return owner()->redo();}));for(const auto &path:paths)QVERIFY(!QFileInfo::exists(path));
        QVERIFY(run([&]{return owner()->undo();}));for(const auto &path:paths)QCOMPARE(read(path),QByteArray("data"));
    }

    void storageFollowsAncestorMovesWithoutRewritingChronologicalUndoPaths(){
        QTemporaryDir files;const auto parent=files.filePath("parent"),renamed=files.filePath("renamed");QVERIFY(QDir().mkpath(parent));
        const auto path=QDir(parent).filePath("created");QVERIFY(write(path,"new"));
        FileOperationTransaction history;FileHistory::created(&history,path);
        QVERIFY(FileHistory::replay(history,true,historyMove).isEmpty());
        const auto key=history.storage.first();QVERIFY(!history.storageLocations.value(key).verifiedLocation().isEmpty());
        QVERIFY(!FileMutation::rename(parent,renamed));
        const auto relocated=history.storageLocations.value(key).verifiedLocation();
        QVERIFY(!relocated.isEmpty());QCOMPARE(QFileInfo(relocated).absolutePath(),renamed);
        QVERIFY(!FileMutation::rename(renamed,parent));
        QVERIFY(FileHistory::replay(history,false,historyMove).isEmpty());QCOMPARE(read(path),QByteArray("new"));
        FileHistory::cleanup(history);QCOMPARE(read(path),QByteArray("new"));
    }
    void externalAncestorRenameRetainsTheIdentityOfOwnedStorage(){
        QTemporaryDir files;const auto parent=files.filePath("parent"),renamed=files.filePath("renamed");QVERIFY(QDir().mkpath(parent));
        const auto path=QDir(parent).filePath("created");QVERIFY(write(path,"new"));
        FileOperationTransaction history;FileHistory::created(&history,path);
        QVERIFY(FileHistory::replay(history,true,historyMove).isEmpty());
        QVERIFY(QDir().rename(parent,renamed));
        QVERIFY(!history.storageLocations.value(history.storage.first()).verifiedLocation().isEmpty());
        FileHistory::cleanup(history);
        QVERIFY(QDir(renamed).entryList(QDir::AllEntries|QDir::Hidden|QDir::NoDotAndDotDot).isEmpty());
    }
    void cleanupPreservesAnUnownedReplacementAtAFormerStorageName(){
        QTemporaryDir files;const auto original=files.filePath("created");QVERIFY(write(original,"owned"));
        FileOperationTransaction history;FileHistory::created(&history,original);
        QVERIFY(FileHistory::replay(history,true,historyMove).isEmpty());
        const auto path=history.storageLocations.value(history.storage.first()).verifiedLocation();QVERIFY(!path.isEmpty());
        QVERIFY(QFile::rename(path,files.filePath("retained-original")));QVERIFY(write(path,"unowned replacement"));
        FileHistory::cleanup(history);
        QCOMPARE(read(path),QByteArray("unowned replacement"));QCOMPARE(read(files.filePath("retained-original")),QByteArray("owned"));
    }
    void applicationExitRetiresHistoryWithoutAnotherGuiAcknowledgement(){
        const auto childRoot=qEnvironmentVariable("FRAME_HISTORY_EXIT_FIXTURE");
        if(!childRoot.isEmpty()){
            const auto target=QDir(childRoot).filePath("target");
            QVERIFY(run([&]{return owner()->create(FileCreation::defaults().first(),target,"entry");}));QCOMPARE(owner()->undoCount(),1);
            QVERIFY(write(QDir(target).filePath("entry/original"),"owned-created-content"));
            QVERIFY(run([&]{return owner()->undo();}));
            const auto storage=QDir(target).entryList({".crf-history-*"},QDir::Dirs|QDir::Hidden|QDir::NoDotAndDotDot);QCOMPARE(storage.size(),1);
            // Keep a live subscriber through application destruction. The owner
            // must not require another GUI-loop turn to retire its own storage.
            auto *monitor=new DirectoryMonitor(qApp);QSignalSpy settled(monitor,&DirectoryMonitor::settled);
            const auto path=QDir(target).filePath(storage.first());monitor->setPaths({path});
            QTRY_VERIFY(!settled.isEmpty());QVERIFY(monitor->newlySubscribedPaths().contains(path));return;
        }
        QTemporaryDir fixture;QVERIFY(QDir().mkpath(fixture.filePath("target")));
        QProcess child;BackgroundProcess::prepare(child);auto environment=QProcessEnvironment::systemEnvironment();environment.insert("FRAME_HISTORY_EXIT_FIXTURE",fixture.path());child.setProcessEnvironment(environment);
        const auto report=fixture.filePath("child.txt");child.start(QCoreApplication::applicationFilePath(),{"applicationExitRetiresHistoryWithoutAnotherGuiAcknowledgement","-o",report+",txt"});
        QVERIFY(child.waitForStarted());QTRY_VERIFY_WITH_TIMEOUT(child.state()==QProcess::NotRunning,20000);
        QCOMPARE(child.exitStatus(),QProcess::NormalExit);QFile output(report);QVERIFY(output.open(QIODevice::ReadOnly));const auto detail=output.readAll();QVERIFY2(child.exitCode()==0,detail.constData());
        QVERIFY(!QFileInfo::exists(fixture.filePath("target/entry")));
        const auto leftovers=QDir(fixture.filePath("target")).entryList({".crf-*"},QDir::AllEntries|QDir::Hidden|QDir::NoDotAndDotDot);
        QVERIFY2(leftovers.isEmpty(),qPrintable(leftovers.join(',')));
    }
    void creationAndBrowserShortcutsUseTheSharedHistoryWithoutStealingTextUndo(){
        for(auto mode:{FileBrowser::Mode::Tree,FileBrowser::Mode::Details,FileBrowser::Mode::Tiles}){
            QVERIFY(owner()->clearHistory());QTemporaryDir files;FileBrowser browser;browser.resize(900,650);browser.setMode(mode);browser.show();QVERIFY(QTest::qWaitForWindowExposed(&browser));QVERIFY(browser.navigate(files.path()));
            QVERIFY(run([&]{return owner()->create(FileCreation::defaults().first(),files.path(),"created");}));QCOMPARE(owner()->undoCount(),1);
            auto *search=browser.findChild<QLineEdit *>("browserSearch");QVERIFY(search);m_input.activate(browser.windowHandle());search->setFocus();QTest::keyClicks(search,"draft");QTest::keyClick(search,Qt::Key_Z,Qt::ControlModifier);
            QCOMPARE(search->text(),QString());QCOMPARE(owner()->undoCount(),1);QVERIFY(QFileInfo::exists(files.filePath("created")));
            auto *view=browser.activeView();view->setFocus();QTest::keyClick(view,Qt::Key_Z,Qt::ControlModifier);QTRY_COMPARE(owner()->undoCount(),0);QVERIFY(!QFileInfo::exists(files.filePath("created")));
            QTest::keyClick(view,Qt::Key_Z,Qt::ControlModifier|Qt::ShiftModifier);QTRY_COMPARE(owner()->redoCount(),0);QVERIFY(QFileInfo::exists(files.filePath("created")));
        }
    }
};
#include "helpers/widget_test_entry.h"
FRAME_WIDGET_TEST_MAIN(FileOperationHistoryTests)
#include "file_operation_history_test.moc"
