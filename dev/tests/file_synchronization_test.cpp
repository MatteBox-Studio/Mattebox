#include "ui/controls/file_browser.h"
#include "ui/controls/file_row_actions.h"
#include "ui/controls/app_dialog.h"
#include "ui/pages/files_page.h"
#include "ui/windows/template_window.h"
#include "ui/controls/selectable_label.h"
#include "ui/controls/path_bar.h"
#include "ui/models/local_files.h"
#include "ui/models/file_directory_model.h"
#include "ui/models/file_model.h"
#include "ui/models/file_hierarchy.h"
#include "ui/models/local_file_snapshot.h"
#include "ui/controls/file_startup_snapshot.h"
#include "ui/controls/file_tree.h"
#include "ui/controls/menu_list.h"
#include "ui/delegates/file_delegate.h"
#include "runtime/runtime_paths.h"
#include "runtime/file_types.h"
#include "runtime/file_locations.h"
#include "runtime/background_process.h"
#include "runtime/file_operations.h"
#include "runtime/file_bookmarks.h"
#include "runtime/file_shell_commands.h"
#include "runtime/directory_monitor.h"
#include "runtime/file_directory_snapshot.h"
#include "helpers/thumbnail_memory_evidence.h"
#include <QAbstractItemView>
#include <QAbstractButton>
#include <QAction>
#include <QMouseEvent>
#include <QApplication>
#include <QUrl>
#include <QAccessible>
#include <cstdio>
#ifdef Q_OS_WIN
#include <qt_windows.h>
#include <shlobj.h>
#include <wrl/client.h>
#endif
#include <QDir>
#include <QFile>
#include <QSemaphore>
#include <QScopeGuard>
#include <QHBoxLayout>
#include <QProcess>
#include <QScrollBar>
#include <QTemporaryDir>
#include <QThread>
#include <QTimeZone>
#include <QTreeView>
#include <QMimeData>
#include <QDragEnterEvent>
#include <QDragMoveEvent>
#include <QDropEvent>
#include <QWheelEvent>
#include <QListView>
#include "ui/controls/smooth_scroll.h"
#include "ui/controls/item_attention.h"
#include "ui/theme/pixel_paint.h"
#include "ui/theme/theme.h"
#include <QPainter>
#include <QUuid>
#include <QtTest>
#include <QStandardItemModel>
#include <QAbstractItemModelTester>
#ifdef Q_OS_WIN
#include <qt_windows.h>
#endif

class FileSynchronizationTests final:public QObject {
    Q_OBJECT
    QTemporaryDir m_settings;
    static QString name(int number){return QString("Item-%1").arg(number,3,10,QChar('0'));}
    static void write(const QString &path,const QByteArray &bytes){QFile file(path);QVERIFY(file.open(QIODevice::WriteOnly));QCOMPARE(file.write(bytes),bytes.size());}
    static void checkRows(FileBrowser *browser,const QString &directory){
        auto *view=browser->activeView();auto *model=view->model();const auto root=view->rootIndex();QSet<QString> seen;
        for(int row=0;row<model->rowCount(root);++row){
            const auto index=model->index(row,view->property("fileNameColumn").toInt(),root);QVERIFY(index.isValid());QVERIFY(!index.data().toString().isEmpty());
            const auto path=index.data(FileModel::IdentityRole).toString();QVERIFY(path.startsWith(directory+'/'));QVERIFY(!seen.contains(path));seen.insert(path);QCOMPARE(index.parent(),root);
        }
        for(int y=0;y<view->viewport()->height();y+=11){
            const auto index=view->indexAt(QPoint(view->viewport()->width()/2,y));if(!index.isValid())continue;
            QVERIFY(!index.siblingAtColumn(view->property("fileNameColumn").toInt()).data().toString().isEmpty());
        }
        QVERIFY(!browser->grab().isNull());
    }
private slots:
    void unloadedTreeDisclosurePublishesCompleteChildrenAtomically(){
        QTemporaryDir files;QDir root(files.path());QVERIFY(root.mkpath("Parent/Retained"));
        write(root.filePath("Parent/ordinary.txt"),"ordinary");
        FileBrowser browser;browser.resize(900,600);browser.setMode(FileBrowser::Mode::Tree);browser.show();
        QVERIFY(QTest::qWaitForWindowExposed(&browser));QVERIFY(browser.navigate(root.path()));QTRY_VERIFY(browser.settleRestoration());
        auto *tree=qobject_cast<FileTree *>(browser.activeView());QVERIFY(tree);
        QTRY_COMPARE(tree->model()->rowCount(tree->rootIndex()),1);
        const auto parent=tree->model()->index(0,0,tree->rootIndex());QVERIFY(parent.isValid());
        QVERIFY(!browser.localFiles()->isDirectoryLoaded(root.filePath("Parent")));
        int incompletePaints=0;
        struct PaintProbe final:QObject{
            QTreeView *tree=nullptr;QModelIndex parent;int *incomplete=nullptr;
            bool eventFilter(QObject *,QEvent *event)override{
                if(event->type()==QEvent::Paint&&tree->isExpanded(parent)&&tree->model()->rowCount(parent)!=2)++*incomplete;
                return false;
            }
        } probe;
        probe.tree=tree;probe.parent=parent;probe.incomplete=&incompletePaints;tree->viewport()->installEventFilter(&probe);
        tree->setExpanded(parent,true);
        QVERIFY(!tree->isExpanded(parent));
        QTRY_VERIFY(tree->isExpanded(parent));QCOMPARE(tree->model()->rowCount(parent),2);
        QCoreApplication::processEvents();QCOMPARE(incompletePaints,0);
    }
    void failedOperationsDoNotWaitForAnUnrelatedSlowDirectoryRefresh(){
        QTemporaryDir files;bool hold=false;QList<std::function<void(QString)>> replies;
        LocalFiles::DirectoryAdmission admission;
        admission.required=[](const QString &){return true;};
        admission.resolve=[&](const QString &path,QObject *,std::function<void(QString)> reply){if(hold)replies.append(std::move(reply));else reply(path);};
        LocalFiles model(nullptr,admission);model.setWatchingEnabled(false);
        model.prepareLocation(files.path(),this);QTRY_VERIFY(model.isDirectoryLoaded(files.path()));
        hold=true;model.reloadDirectory(files.path());QTRY_COMPARE(replies.size(),1);
        QSignalSpy finished(&model,&LocalFiles::operationFinished);
        model.removePermanently({files.filePath("missing.txt")});
        QTRY_COMPARE_WITH_TIMEOUT(FileOperations::instance()->pendingCount(),0,15000);
        QTRY_COMPARE(finished.size(),1);QVERIFY(!finished.first()[0].toBool());
        QVERIFY(!finished.first()[1].toString().isEmpty());QCOMPARE(replies.size(),1);
        hold=false;replies.takeFirst()(files.path());QTRY_VERIFY(model.isDirectoryLoaded(files.path()));
    }
    void postMutationReadSupersedesAnOlderReadOfTheSameDirectory(){
        QTemporaryDir files;const auto branch=files.filePath("branch");QVERIFY(QDir().mkpath(branch));write(QDir(branch).filePath("before.txt"),"before");
        bool hold=false;QList<std::function<void(QString)>> admissions;
        LocalFiles::DirectoryAdmission admission;
        admission.required=[&](const QString &path){return hold&&LocalFiles::pathIdentity(path)==LocalFiles::pathIdentity(branch);};
        admission.resolve=[&](const QString &,QObject *,std::function<void(QString)> reply){admissions.append(std::move(reply));};
        LocalFiles model(nullptr,admission);model.setWatchingEnabled(false);
        model.prepareLocation(files.path(),this);QTRY_VERIFY(model.isDirectoryLoaded(files.path()));
        model.prepareLocation(branch,this);QTRY_VERIFY(model.isDirectoryLoaded(branch));
        hold=true;model.reloadDirectory(branch,false,true);QTRY_COMPARE(admissions.size(),1);
        write(QDir(branch).filePath("after.txt"),"after");
        FileOperations::instance()->directoryContentsChanged(0x51,{branch});
        QTRY_COMPARE(admissions.size(),2);
        admissions[1](branch);QTRY_COMPARE(model.rowCount(model.index(branch)),2);
        admissions[0](branch);QCoreApplication::processEvents();QCOMPARE(model.rowCount(model.index(branch)),2);
    }
    void serverNamespaceInspectionFollowsShellFolderSemantics(){
#ifndef Q_OS_WIN
        QSKIP("Windows Shell namespace; the GIO provider is exercised separately");
#else
        const auto initialized=CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED);QVERIFY(SUCCEEDED(initialized));
        const auto release=qScopeGuard([&]{CoUninitialize();});Microsoft::WRL::ComPtr<IShellItem> item;
        auto status=SHCreateItemFromParsingName(L"\\\\localhost",nullptr,IID_PPV_ARGS(&item));SFGAOF attributes=SFGAO_FOLDER;
        if(SUCCEEDED(status))status=item->GetAttributes(SFGAO_FOLDER,&attributes);
        const bool expected=SUCCEEDED(status)&&bool(attributes&SFGAO_FOLDER);
        bool done=false;QVariantMap receipt;
        FileShellCommands::inspectEntry("//localhost",this,[&](QVariantMap value){receipt=std::move(value);done=true;});QTRY_VERIFY(done);
        QCOMPARE(receipt.value("ok").toBool(),expected);QVERIFY(!receipt.value("missing").toBool());QVERIFY(!receipt.contains("entries"));
        if(expected){QVERIFY(receipt.value("folder").toBool());QCOMPARE(receipt.value("kind").toString(),QString("server"));}
        qInfo()<<"local-server-shell-folder-baseline"<<expected;
#endif
    }
    void directoryProviderPreservesEntriesAndDistinguishesFailure(){
        QTemporaryDir files;QVERIFY(QDir(files.path()).mkdir("folder"));write(files.filePath("plain.txt"),"12345");write(files.filePath(".hidden"),"hidden");
        for(const auto &address:{files.path(),QUrl::fromLocalFile(files.path()).toString()}){
            const auto result=FileDirectorySnapshot::readProviderDirectory(address);QVERIFY2(result.value("ok").toBool(),qPrintable(result.value("stage").toString()));
            const auto entries=result.value("entries").toList();QCOMPARE(entries.size(),3);QHash<QString,QVariantMap> names;
            for(const auto &entry:entries)names.insert(entry.toMap().value("name").toString(),entry.toMap());
            QVERIFY(names.value("folder").value("folder").toBool());QVERIFY(names.contains(".hidden"));
            QVERIFY(!names.value("plain.txt").value("folder").toBool());QCOMPARE(names.value("plain.txt").value("bytes").toLongLong(),qint64(5));
        }
        const auto missing=FileDirectorySnapshot::readProviderDirectory(files.filePath("missing"));QVERIFY(!missing.value("ok").toBool());QVERIFY(!missing.contains("entries"));
    }
    void nativeTopologyNotificationRevalidatesLoadedComputerRootsWithoutReset(){
        LocalFiles first,second;first.setWatchingEnabled(false);second.setWatchingEnabled(false);
        first.prepareLocation({},this);second.prepareLocation({},this);
        QTRY_VERIFY(first.isDirectoryLoaded({}));QTRY_VERIFY(second.isDirectoryLoaded({}));
        QVERIFY(first.rowCount()>0);QPersistentModelIndex retained(first.index(0,0));const auto identity=retained.data(FileModel::IdentityRole);
        QSignalSpy firstReload(&first,&LocalFiles::directoryReloaded),secondReload(&second,&LocalFiles::directoryReloaded);
        QSignalSpy firstReset(&first,&QAbstractItemModel::modelReset),secondReset(&second,&QAbstractItemModel::modelReset);
        FileVolumes::instance()->notifyTopologyChanged();
        const auto rootReceipt=[](const QSignalSpy &spy){for(const auto &row:spy)if(row.first().toString().isEmpty())return true;return false;};
        QTRY_VERIFY(rootReceipt(firstReload));QTRY_VERIFY(rootReceipt(secondReload));
        QCOMPARE(firstReset.count(),0);QCOMPARE(secondReset.count(),0);QVERIFY(retained.isValid());QCOMPARE(retained.data(FileModel::IdentityRole),identity);
    }
    void explicitSelectionAdmitsANewEntryInAnAlreadyOpenDirectory_data(){
        QTest::addColumn<int>("mode");QTest::addColumn<bool>("address");
        for(int mode:{0,1,2})for(bool address:{false,true})QTest::newRow(qPrintable(QString("%1-%2").arg(mode).arg(address)))<<mode<<address;
    }
    void explicitSelectionAdmitsANewEntryInAnAlreadyOpenDirectory(){
        QFETCH(int,mode);QFETCH(bool,address);QTemporaryDir files;
        for(int row=0;row<100;++row)write(files.filePath(name(row)+".txt"),"old");
        FileBrowser browser;browser.localFiles()->setWatchingEnabled(false);browser.setMode(FileBrowser::Mode(mode));QTRY_VERIFY(browser.settleRestoration());browser.resize(800,500);browser.show();
        QVERIFY(browser.navigate(files.path()));QTRY_VERIFY(browser.settleRestoration());bool ready=false;
        QVERIFY(browser.localFiles()->whenSynchronized(this,[&]{ready=true;}));QTRY_VERIFY(ready);
        auto *view=browser.activeView();const auto previous=browser.state();QSignalSpy resets(view->model(),&QAbstractItemModel::modelReset);
        const auto created=files.filePath("zzz-new-download.txt");write(created,"new download");QVERIFY(!browser.localFiles()->index(created).isValid());
        if(address)browser.openAddress(files.path(),{created});else browser.selectIds({created},true);
        QTRY_VERIFY(browser.localFiles()->index(created).isValid());QTRY_COMPARE(browser.selectedIds(),QStringList{created});
        QCOMPARE(browser.activeView(),view);QCOMPARE(resets.count(),0);QCOMPARE(browser.state().history.size(),previous.history.size());
        const auto selected=view->selectionModel()->selectedRows(0);QCOMPARE(selected.size(),1);
        QVERIFY(view->viewport()->rect().intersects(view->visualRect(selected.first())));
    }
    void entryInspectionDistinguishesMissingPathsWithoutEnumeratingChildren(){
        QTemporaryDir files;const auto path=files.filePath("entry.txt");write(path,"fixture");
        for(const auto &target:{files.path(),path,files.filePath("missing")}){
            QVariantMap receipt;bool done=false;
            FileShellCommands::inspectEntry(target,this,[&](QVariantMap result){receipt=std::move(result);done=true;});QTRY_VERIFY(done);
            QCOMPARE(receipt.value("path").toString(),target);QVERIFY(!receipt.contains("entries"));
            if(target.endsWith("missing")){QVERIFY(!receipt.value("ok").toBool());QVERIFY(receipt.value("missing").toBool());}
            else {QVERIFY(receipt.value("ok").toBool());QVERIFY(receipt.value("exists").toBool());QCOMPARE(receipt.value("folder").toBool(),target==files.path());}
        }
    }
    void changingExpandedSubscriptionsDoesNotReloadUnchangedDirectories(){
        QTemporaryDir files;const auto one=files.filePath("one"),two=files.filePath("two");
        QVERIFY(QDir().mkpath(one));QVERIFY(QDir().mkpath(two));write(QDir(one).filePath("child.txt"),"one");write(QDir(two).filePath("child.txt"),"two");
        LocalFiles model;model.watchDirectory(files.path());auto *monitor=model.findChild<DirectoryMonitor *>();QVERIFY(monitor);
        QSignalSpy settled(monitor,&DirectoryMonitor::settled);QTRY_VERIFY(!settled.isEmpty());
        bool ready=false;QVERIFY(model.whenSynchronized(this,[&]{ready=true;}));QTRY_VERIFY(ready);
        QSignalSpy reloads(&model,&LocalFiles::directoryReloaded);
        QSignalSpy changes(monitor,&DirectoryMonitor::changed);
        connect(monitor,&DirectoryMonitor::settled,this,[&]{qInfo()<<"accepted-native-subscriptions"<<monitor->newlySubscribedPaths();});
        connect(monitor,&DirectoryMonitor::changed,this,[](const QString &path){qInfo()<<"native-directory-event"<<path;});
        connect(&model,&LocalFiles::directoryReloaded,this,[](const QString &path,bool,int){qInfo()<<"revalidated-directory"<<path;});
        for(const auto &expanded:{QSet<QString>{one},QSet<QString>{one,two},QSet<QString>{two}}){
            const int previous=settled.count();model.watchDirectory(files.path(),expanded);QTRY_VERIFY(settled.count()>previous);
            QVERIFY(!monitor->newlySubscribedPaths().contains(files.path()));
            ready=false;QVERIFY(model.whenSynchronized(this,[&]{ready=true;}));QTRY_VERIFY(ready);
            const auto root=LocalFiles::pathIdentity(files.path());int rootChanges=0,rootReads=0;
            for(const auto &row:changes)if(LocalFiles::pathIdentity(row[0].toString())==root)++rootChanges;
            for(const auto &row:reloads)if(LocalFiles::pathIdentity(row[0].toString())==root)++rootReads;
            // Windows can publish real parent metadata changes while opening a
            // child. Those still require incremental metadata reconciliation.
            QVERIFY2(rootReads<=rootChanges,"A subscription change alone must not schedule an unchanged root; each root read needs its own native change receipt");
        }
        QVERIFY(model.isDirectoryLoaded(one));QVERIFY(model.isDirectoryLoaded(two));
    }
    void independentMonitorsShareAndRetireOneWorkerThread(){
        QTemporaryDir files;const auto one=files.filePath("one"),two=files.filePath("two");
        QVERIFY(QDir().mkpath(one));QVERIFY(QDir().mkpath(two));
        auto *first=new DirectoryMonitor;auto *second=new DirectoryMonitor;
        QSignalSpy firstSettled(first,&DirectoryMonitor::settled),secondSettled(second,&DirectoryMonitor::settled);
        QSignalSpy firstChanged(first,&DirectoryMonitor::changed),secondChanged(second,&DirectoryMonitor::changed);
        first->setPaths({one});second->setPaths({two});
        QTRY_VERIFY(!firstSettled.isEmpty()&&!secondSettled.isEmpty());
        QCOMPARE(DirectoryMonitor::activeWorkerThreads(),1);
        write(QDir(one).filePath("first.txt"),"first");write(QDir(two).filePath("second.txt"),"second");
        QTRY_VERIFY(!firstChanged.isEmpty()&&!secondChanged.isEmpty());
        delete first;delete second;
        QTRY_COMPARE(DirectoryMonitor::activeWorkerThreads(),0);
    }
    void refreshCompletionFollowsViewAdmission(){
        QTemporaryDir files;QVERIFY(files.isValid());write(files.filePath("before.txt"),"before");
        LocalFiles model;FileViewFilter projection;projection.setSourceModel(&model);
        model.setRootPath(files.path());model.watchDirectory(files.path());
        QTRY_VERIFY(model.isDirectoryLoaded(files.path()));
        const auto sourceRoot=model.index(files.path());QVERIFY(sourceRoot.isValid());
        projection.keepAncestors({sourceRoot.data(FileModel::IdentityRole).toString()});
        const auto visibleRoot=projection.mapFromSource(sourceRoot);QVERIFY(visibleRoot.isValid());
        QTRY_COMPARE(projection.rowCount(visibleRoot),1);
        write(files.filePath("after.txt"),"after");
        bool viewReady=false,completed=false;
        connect(&projection,&FileViewFilter::directoryReady,&model,[&](const QString &path){
            if(LocalFiles::pathIdentity(path)==LocalFiles::pathIdentity(files.path()))viewReady=true;
        });
        connect(&model,&LocalFiles::directoryReloaded,&model,[&](const QString &path,bool success,int requests){
            if(LocalFiles::pathIdentity(path)!=LocalFiles::pathIdentity(files.path())||!requests)return;
            QVERIFY(success);QVERIFY(viewReady);
            QCOMPARE(projection.rowCount(projection.mapFromSource(model.index(files.path()))),2);
            completed=true;
        });
        model.reloadDirectory(files.path());QTRY_VERIFY(completed);
    }
    void retiringViewClosesNativeSubscriptionsBeforeRenameAdmission(){
        QTemporaryDir files;
        for(int cycle=0;cycle<12;++cycle){
            const auto before=files.filePath(QString::number(cycle));
            const auto nested=before+"/nested";QVERIFY(QDir().mkpath(nested));
            auto *monitor=new DirectoryMonitor;QSignalSpy settled(monitor,&DirectoryMonitor::settled);
            monitor->setPaths({nested});QTRY_COMPARE(settled.count(),1);
            delete monitor;
            bool ready=false,renamed=false;std::shared_ptr<void> lease;
            DirectoryMonitor::prepareMutation({before},this,[&](std::shared_ptr<void> held){
                lease=std::move(held);renamed=QDir().rename(before,before+"-renamed");ready=true;
            });
            QTRY_VERIFY(ready);QVERIFY(lease);QVERIFY(renamed);lease.reset();
        }
    }
    void resumedNativeSubscriptionHasANewRevalidationToken(){
        QTemporaryDir files;DirectoryMonitor monitor;QSignalSpy settled(&monitor,&DirectoryMonitor::settled);
        monitor.setPaths({files.path()});QTRY_COMPARE(settled.count(),1);QVERIFY(monitor.newlySubscribedPaths().contains(files.path()));
        std::shared_ptr<void> lease;bool ready=false;
        DirectoryMonitor::prepareMutation({files.path()},this,[&](std::shared_ptr<void> held){lease=std::move(held);ready=true;});QTRY_VERIFY(ready);QVERIFY(lease);
        const int previous=settled.count();lease.reset();QTRY_VERIFY(settled.count()>previous);
        QVERIFY2(monitor.newlySubscribedPaths().contains(files.path()),"A resumed handle must revalidate changes missed during its lease even if its path is unchanged");
    }
    void retiringAnActiveBranchReloadReleasesTheSynchronizationQueue(){
        QTemporaryDir files;const auto branch=files.filePath("branch");QVERIFY(QDir().mkpath(branch));write(QDir(branch).filePath("child"),"data");
        bool hold=false;QList<std::function<void(QString)>> admissions;
        LocalFiles::DirectoryAdmission admission;
        admission.required=[&](const QString &path){return hold&&LocalFiles::pathIdentity(path)==LocalFiles::pathIdentity(branch);};
        admission.resolve=[&](const QString &,QObject *,std::function<void(QString)> reply){admissions.append(std::move(reply));};
        LocalFiles model(nullptr,admission);model.setWatchingEnabled(false);model.watchDirectory(files.path(),{branch});
        model.prepareLocation(files.path(),this);QTRY_VERIFY(model.isDirectoryLoaded(files.path()));
        model.prepareLocation(branch,this);QTRY_VERIFY(model.isDirectoryLoaded(branch));
        hold=true;model.reloadDirectory(branch);QTRY_COMPARE(admissions.size(),1);
        model.watchDirectory(files.path(),{});model.releaseUnreferencedDirectories({});
        bool synchronized=false;QVERIFY(model.whenSynchronized(this,[&]{synchronized=true;}));QTRY_VERIFY(synchronized);
        admissions.first()(branch);QVERIFY(!model.isDirectoryLoaded(branch));
        hold=false;model.watchDirectory(files.path(),{branch});model.prepareLocation(branch,this);QTRY_VERIFY(model.isDirectoryLoaded(branch));
    }
    void saturatedSpeculationReservesInteractiveRefreshAdmission(){
        QTemporaryDir files;const auto root=files.filePath("root");QVERIFY(QDir().mkpath(root));write(QDir(root).filePath("item.txt"),"data");
        bool hold=false;QList<QPair<QString,std::function<void(QString)>>> admissions;LocalFiles::DirectoryAdmission admission;
        admission.required=[&](const QString &){return hold;};
        admission.resolve=[&](const QString &path,QObject *,std::function<void(QString)> reply){admissions.append({path,std::move(reply)});};
        LocalFiles model(nullptr,admission);model.setWatchingEnabled(false);model.prepareLocation(root,this);QTRY_VERIFY(model.isDirectoryLoaded(root));
        hold=true;
        for(int i=0;i<24;++i)model.prepareLocation(files.filePath(QString("offline-%1").arg(i)),this,{},true);
        QCOMPARE(admissions.size(),16);
        QSignalSpy reloaded(&model,&LocalFiles::directoryReloaded);model.reloadDirectory(root);
        QTRY_COMPARE(admissions.size(),17);
        auto refresh=std::move(admissions.last().second);refresh(root);
        QTRY_VERIFY_WITH_TIMEOUT(!reloaded.isEmpty(),5000);QVERIFY(reloaded.last().at(1).toBool());
        QCOMPARE(admissions.size(),17);
    }
    void slowBranchCannotBlockAnotherDirectoryOrItsFileOperation_data(){QTest::addColumn<int>("slowCount");for(int count:{1,4})QTest::newRow(qPrintable(QString::number(count)))<<count;}
    void slowBranchCannotBlockAnotherDirectoryOrItsFileOperation(){
        QFETCH(int,slowCount);QTemporaryDir files;const auto fast=files.filePath("fast"),victim=QDir(fast).filePath("victim.txt");QSet<QString> slow;
        QVERIFY(QDir().mkpath(fast));for(int i=0;i<slowCount;++i){const auto path=files.filePath(QString("slow-%1").arg(i));QVERIFY(QDir().mkpath(path));write(QDir(path).filePath("keep.txt"),"keep");slow.insert(path);}write(victim,"delete");
        bool hold=false;QList<std::function<void(QString)>> admissions;LocalFiles::DirectoryAdmission admission;
        admission.required=[&](const QString &path){return hold&&slow.contains(path);};
        admission.resolve=[&](const QString &,QObject *,std::function<void(QString)> reply){admissions.append(std::move(reply));};
        LocalFiles model(nullptr,admission);model.setWatchingEnabled(false);auto expanded=slow;expanded.insert(fast);model.watchDirectory(files.path(),expanded);
        model.prepareLocation(files.path(),this);QTRY_VERIFY(model.isDirectoryLoaded(files.path()));for(const auto &path:slow)model.prepareLocation(path,this);model.prepareLocation(fast,this);
        for(const auto &path:slow)QTRY_VERIFY(model.isDirectoryLoaded(path));QTRY_VERIFY(model.isDirectoryLoaded(fast));QVERIFY(model.index(victim).isValid());
        hold=true;for(const auto &path:slow)model.reloadDirectory(path);QTRY_COMPARE(admissions.size(),qMin(slowCount,2));QSignalSpy finished(&model,&LocalFiles::operationFinished);
        model.removePermanently({victim});QTRY_VERIFY_WITH_TIMEOUT(!QFileInfo::exists(victim),10000);
        QTRY_VERIFY_WITH_TIMEOUT(!model.index(victim).isValid(),5000);QTRY_VERIFY_WITH_TIMEOUT(!finished.isEmpty(),5000);
        bool scoped=false,all=false;QVERIFY(model.whenDirectoriesSynchronized({fast},this,[&]{scoped=true;}));QVERIFY(model.whenSynchronized(this,[&]{all=true;}));
        QTRY_VERIFY(scoped);QVERIFY(!all);QCOMPARE(admissions.size(),qMin(slowCount,2));QVERIFY(finished.last()[0].toBool());
    }
    void unreachableNetworkAdmissionCannotBlockLocalDeletion(){
        QTemporaryDir files;const auto victim=files.filePath("victim.txt"),network=QStringLiteral("//unavailable.invalid/share");write(victim,"delete");
        QVERIFY(FileLocations::usesNetworkPathLane(network));QVERIFY(FileLocations::usesNetworkPathLane("smb://unavailable.invalid/share"));
        QVERIFY(!FileLocations::usesNetworkPathLane(files.path()));QList<std::function<void(QString)>> admissions;LocalFiles::DirectoryAdmission admission;
        admission.required=[&](const QString &path){return path.contains(QStringLiteral("unavailable.invalid"));};
        admission.resolve=[&](const QString &,QObject *,std::function<void(QString)> reply){admissions.append(std::move(reply));};
        LocalFiles model(nullptr,admission);model.setWatchingEnabled(false);model.watchDirectory(files.path());model.prepareLocation(files.path(),this);
        QTRY_VERIFY(model.isDirectoryLoaded(files.path()));QVERIFY(model.index(victim).isValid());model.reloadDirectory(network);QTRY_COMPARE(admissions.size(),1);
        QSignalSpy finished(&model,&LocalFiles::operationFinished);model.removePermanently({victim});QTRY_VERIFY_WITH_TIMEOUT(!QFileInfo::exists(victim),10000);
        QTRY_VERIFY_WITH_TIMEOUT(!model.index(victim).isValid(),5000);QTRY_VERIFY_WITH_TIMEOUT(!finished.isEmpty(),5000);QVERIFY(finished.last()[0].toBool());QCOMPARE(admissions.size(),1);
    }
    void stalledNetworkMutationsCannotBlockLocalOrReorderConflicts(){
        struct State { std::atomic_int started{0};std::atomic_bool local{false},conflict{false};QSemaphore release; };
        auto state=std::make_shared<State>();const auto unblock=qScopeGuard([state]{state->release.release(2);});
        QTemporaryDir files;QVERIFY(files.isValid());auto *ops=FileOperations::instance();
        const auto blocked=[state]{++state->started;state->release.acquire();};
        ops->runMutation({QStringLiteral("//unavailable.invalid/share/a")},blocked);
        ops->runMutation({QStringLiteral("//other.invalid/share/a")},blocked);
        QTRY_COMPARE_WITH_TIMEOUT(state->started.load(),2,5000);
        ops->runMutation({QStringLiteral("//unavailable.invalid/share/b")},[state]{state->conflict=true;});
        ops->runMutation({files.filePath(QStringLiteral("local"))},[state]{state->local=true;});
        QTRY_VERIFY_WITH_TIMEOUT(state->local.load(),5000);QVERIFY(!state->conflict.load());
        state->release.release(2);QTRY_VERIFY_WITH_TIMEOUT(state->conflict.load(),5000);
    }
    void stalledNetworkWatcherCannotBlockLocalChangesOrMutationAdmission(){
        QTemporaryDir files;DirectoryMonitor monitor;QSignalSpy settled(&monitor,&DirectoryMonitor::settled),changed(&monitor,&DirectoryMonitor::changed);
        monitor.setPaths({files.path(),QStringLiteral("shell:frame-invalid-watch")});QTRY_VERIFY(monitor.m_networkMonitor&&monitor.m_networkMonitor->m_worker);
        QTRY_VERIFY(monitor.m_registrationTokens.contains(files.path()));std::atomic_bool entered{false};QSemaphore release;
        const auto unblock=qScopeGuard([&]{release.release();});const QPointer<QObject> remote=monitor.m_networkMonitor->m_worker;
        QMetaObject::invokeMethod(remote,[&]{entered.store(true);release.acquire();},Qt::QueuedConnection);QTRY_VERIFY_WITH_TIMEOUT(entered.load(),5000);
        write(files.filePath("new.txt"),"local");QTRY_VERIFY_WITH_TIMEOUT(!changed.isEmpty(),5000);
        bool ready=false;std::shared_ptr<void> lease;DirectoryMonitor::prepareMutation({files.path()},this,[&](std::shared_ptr<void> value){lease=std::move(value);ready=true;});
        QTRY_VERIFY_WITH_TIMEOUT(ready,5000);QVERIFY(lease);lease.reset();QVERIFY(!settled.isEmpty());
        release.release();monitor.setPaths({files.path()});QTRY_COMPARE_WITH_TIMEOUT(DirectoryMonitor::activeWorkerThreads(),1,5000);
    }
    void stalledNetworkWatcherCannotBlockAnotherNetworkMutationAdmission(){
        DirectoryMonitor monitor;const QString first="shell:frame-stalled-one",second="shell:frame-stalled-two";
        monitor.setPaths({first,second});QTRY_VERIFY(monitor.m_networkMonitor&&monitor.m_networkMonitor->m_worker);
        std::atomic_bool entered{false};QSemaphore release;const auto unblock=qScopeGuard([&]{release.release();});
        const QPointer<QObject> worker=monitor.m_networkMonitor->m_worker;
        QMetaObject::invokeMethod(worker,[&]{entered.store(true);release.acquire();},Qt::QueuedConnection);QTRY_VERIFY_WITH_TIMEOUT(entered.load(),5000);
        bool ready=false;std::shared_ptr<void> lease;
        DirectoryMonitor::prepareMutation({second},this,[&](std::shared_ptr<void> value){lease=std::move(value);ready=true;});
        QVERIFY(ready);QVERIFY(lease);lease.reset();release.release();
        monitor.setPaths({});QTRY_VERIFY_WITH_TIMEOUT(monitor.isSettled(),5000);
    }
    void cancelledBranchAdmissionCanBeExpandedAgainWithoutAcceptingOldReplies(){
        QTemporaryDir files;const auto folder=files.filePath("parent");QVERIFY(QDir().mkpath(folder));write(QDir(folder).filePath("child.txt"),"child");
        QList<std::function<void(QString)>> admissions;
        LocalFiles::DirectoryAdmission admission;
        admission.required=[&](const QString &path){return LocalFiles::pathIdentity(path)==LocalFiles::pathIdentity(folder);};
        admission.resolve=[&](const QString &,QObject *,std::function<void(QString)> reply){admissions.append(std::move(reply));};
        LocalFiles model(nullptr,admission);model.setWatchingEnabled(false);model.prepareLocation(files.path(),this);
        QTRY_VERIFY(model.isDirectoryLoaded(files.path()));
        for(int cycle=0;cycle<24;++cycle){
            const auto index=model.index(folder);QVERIFY(index.isValid());
            model.watchDirectory(files.path(),{folder});QVERIFY(model.canFetchMore(index));model.fetchMore(index);
            QVERIFY(!model.canFetchMore(index));QCOMPARE(admissions.size(),cycle*2+1);
            model.watchDirectory(files.path(),{});model.releaseUnreferencedDirectories({});
            QVERIFY2(model.canFetchMore(index),"A retired request must relinquish pending state before a subsequent expansion");
            model.watchDirectory(files.path(),{folder});model.fetchMore(index);QCOMPARE(admissions.size(),cycle*2+2);
            admissions[cycle*2](folder);QVERIFY(!model.isDirectoryLoaded(folder));
            admissions[cycle*2+1](folder);QTRY_VERIFY(model.isDirectoryLoaded(folder));QCOMPARE(model.rowCount(index),1);
            model.watchDirectory(files.path(),{});model.releaseUnreferencedDirectories({});
            QCOMPARE(model.rowCount(index),0);QVERIFY(!model.isDirectoryLoaded(folder));
        }
    }
    void rapidHoveredFolderClicksKeepTheButtonAndChildrenUsable(){
        QTemporaryDir files;QVERIFY(QDir(files.path()).mkdir("parent"));write(files.filePath("parent/child.txt"),"child");
        FileBrowser browser;browser.setMode(FileBrowser::Mode::Tree);browser.resize(900,600);browser.show();
        QVERIFY(QTest::qWaitForWindowExposed(&browser));QVERIFY(browser.navigate(files.path()));QTRY_VERIFY(browser.settleRestoration());
        auto *tree=qobject_cast<FileTree *>(browser.activeView());QVERIFY(tree);
        const auto index=tree->model()->index(0,0,tree->rootIndex());QVERIFY(index.isValid());const auto point=tree->visualRect(index).center();
        QMouseEvent move(QEvent::MouseMove,QPointF(point),QPointF(tree->viewport()->mapToGlobal(point)),Qt::NoButton,Qt::NoButton,Qt::NoModifier);
        QApplication::sendEvent(tree->viewport(),&move);
        for(int cycle=0;cycle<48;++cycle){
            QApplication::sendEvent(tree->viewport(),&move);
            auto *panel=tree->viewport()->findChild<QWidget *>("fileRowCommands");QVERIFY(panel);QVERIFY(panel->isVisible());
            auto *button=qobject_cast<QAbstractButton *>(panel->layout()->itemAt(0)->widget());QVERIFY(button);QVERIFY(button->isEnabled());
            QTest::mouseClick(button,Qt::LeftButton);
            if(cycle%2==0)QTRY_VERIFY(tree->isExpanded(index));else QCOMPARE(tree->isExpanded(index),false);
            if(cycle%8==7)QCoreApplication::processEvents();
        }
        tree->expand(index);QTRY_VERIFY(browser.localFiles()->isDirectoryLoaded(files.filePath("parent")));
        QTRY_COMPARE(tree->model()->rowCount(index),1);QVERIFY(tree->isExpanded(index));
    }
    void sharedScrollIntentExcludesProgrammaticLayoutChanges(){
        QStandardItemModel model;for(int row=0;row<100;++row)model.appendRow(new QStandardItem(name(row)));
        QTreeView view;view.setModel(&model);view.setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);view.resize(400,280);view.show();
        QVERIFY(QTest::qWaitForWindowExposed(&view));int intents=0;QObject receiver;
        SmoothScroll::observeUserIntent(&view,&receiver,[&]{++intents;});auto *bar=view.verticalScrollBar();
        QVERIFY(bar->maximum()>0);bar->setValue(80);QCOMPARE(intents,0);
        bar->setMaximum(bar->maximum()-1);QCOMPARE(intents,0);
        bar->triggerAction(QAbstractSlider::SliderPageStepAdd);QVERIFY(intents>0);const auto before=intents;
        QWheelEvent zoom(QPointF(50,50),QPointF(view.viewport()->mapToGlobal(QPoint(50,50))),{},QPoint(0,120),Qt::NoButton,Qt::ControlModifier,Qt::NoScrollPhase,false);
        QApplication::sendEvent(view.viewport(),&zoom);QCOMPARE(intents,before);
        QWheelEvent scroll(QPointF(50,50),QPointF(view.viewport()->mapToGlobal(QPoint(50,50))),{},QPoint(0,-120),Qt::NoButton,Qt::NoModifier,Qt::NoScrollPhase,false);
        QApplication::sendEvent(view.viewport(),&scroll);QVERIFY(intents>before);
    }
    void renameRetainsViewportAndExpandedDescendants_data(){
        QTest::addColumn<int>("mode");
        for(int mode:{0,1,2})QTest::newRow(qPrintable(QString::number(mode)))<<mode;
    }
    void renameRetainsViewportAndExpandedDescendants(){
        QFETCH(int,mode);QTemporaryDir temporary;QDir root(temporary.path());
        QVERIFY(root.mkpath("Parent/Expanded"));
        for(int i=0;i<100;++i)write(root.filePath("Parent/"+name(i)+".txt"),"fixture");
        write(root.filePath("Parent/Expanded/child.txt"),"fixture");
        FileBrowser browser;browser.resize(900,550);browser.show();
        QVERIFY(browser.navigate(root.filePath("Parent")));auto state=browser.state();
        state.mode=FileBrowser::Mode(mode);state.expanded={root.filePath("Parent/Expanded")};browser.restoreState(state);
        QTRY_VERIFY(browser.settleRestoration());auto *view=browser.activeView();
        view->verticalScrollBar()->setValue(qMin(350,view->verticalScrollBar()->maximum()));
        const auto anchor=browser.state();QVERIFY(!anchor.scrollIdentity.isEmpty());
        QSignalSpy resets(view->model(),&QAbstractItemModel::modelReset);
        QSignalSpy done(FileOperations::instance(),&FileOperations::finished);
        QVERIFY(FileOperations::instance()->rename(root.filePath("Parent"),"Renamed"));
        QTRY_VERIFY(!done.isEmpty());QVERIFY(done.last()[1].toBool());
        QTRY_COMPARE(browser.directory(),root.filePath("Renamed"));
        QTRY_VERIFY(browser.localFiles()->isDirectoryLoaded(root.filePath("Renamed")));
        QCOMPARE(browser.activeView(),view);QCOMPARE(resets.count(),0);
        const auto expected=root.filePath("Renamed")+anchor.scrollIdentity.mid(root.filePath("Parent").size());
        const auto matches=view->model()->match(view->model()->index(0,0,view->rootIndex()),FileModel::IdentityRole,expected,1,Qt::MatchExactly|Qt::MatchRecursive);
        QVERIFY(!matches.isEmpty());
        QVERIFY2(qAbs(view->visualRect(matches.first()).top()-anchor.scrollOffset)<=1,"Renaming an ancestor must preserve the visible row and its offset");
        QVERIFY(browser.state().expanded.contains(root.filePath("Renamed/Expanded")));
        if(auto *tree=qobject_cast<FileTree *>(view)){
            const auto expanded=tree->model()->match(tree->model()->index(0,0,tree->rootIndex()),FileModel::IdentityRole,root.filePath("Renamed/Expanded"),1,Qt::MatchExactly|Qt::MatchRecursive);
            QVERIFY(!expanded.isEmpty());QVERIFY(tree->isExpanded(expanded.first()));
            auto *monitor=browser.localFiles()->findChild<DirectoryMonitor *>();QVERIFY(monitor);
            QSignalSpy watchChanges(monitor,&DirectoryMonitor::changed),watchSettled(monitor,&DirectoryMonitor::settled);
            QSignalSpy reloads(browser.localFiles(),&LocalFiles::directoryReloaded);
            write(root.filePath("Renamed/Expanded/after.txt"),"new");
            const bool observed=QTest::qWaitFor([&]{return browser.localFiles()->index(root.filePath("Renamed/Expanded/after.txt")).isValid();},5000);
            if(!observed)qWarning()<<"rename-watch-failure"<<monitor->paths()<<monitor->m_registrationTokens<<monitor->m_admissionPending
                <<watchChanges<<watchSettled.count()<<reloads<<browser.localFiles()->synchronizationState();
            QVERIFY(observed);
        }
    }
    void renameBetweenReloadAdmissionAndCompletionRetiresTheMovedRequest(){
        QTemporaryDir temporary;QDir root(temporary.path());QVERIFY(root.mkdir("before"));
        const auto before=root.filePath("before"),after=root.filePath("after");write(QDir(before).filePath("item.txt"),"fixture");
        LocalFiles model;model.setWatchingEnabled(false);model.watchDirectory(root.path(),{before});
        model.prepareLocation(root.path(),this);QTRY_VERIFY(model.isDirectoryLoaded(root.path()));
        model.prepareLocation(before,this);QTRY_VERIFY(model.isDirectoryLoaded(before));
        bool moved=false;QSignalSpy completed(&model,&LocalFiles::directoryReloaded);
        connect(&model,&FileDirectoryModel::directoryLoaded,&model,[&](const QString &path){
            if(moved||path!=before)return;moved=true;QVERIFY(root.rename("before","after"));
            emit FileOperations::instance()->renamed(before,after);
        });
        model.reloadDirectory(before,true);QTRY_VERIFY(moved);
        QTRY_VERIFY_WITH_TIMEOUT(!model.synchronizationState().value("reloadActive").toBool(),5000);
        QTRY_VERIFY(model.isDirectoryLoaded(after));
        model.reloadDirectory(after,true);QTRY_VERIFY_WITH_TIMEOUT(!completed.isEmpty(),5000);
        QTRY_VERIFY_WITH_TIMEOUT(!model.synchronizationState().value("reloadActive").toBool(),5000);
    }
    void viewRetirementUnpublishesItsPointerBeforeNativeChildrenAreDestroyed(){
        QTemporaryDir directory;write(directory.filePath("file.txt"),"fixture");
        FileBrowser browser;browser.resize(900,600);browser.show();QVERIFY(QTest::qWaitForWindowExposed(&browser));QVERIFY(browser.navigate(directory.path()));
        int retired=0;
        for(const auto mode:{FileBrowser::Mode::Details,FileBrowser::Mode::Tree,FileBrowser::Mode::Tiles,FileBrowser::Mode::Details}){
            if(browser.mode()==mode)continue;auto *view=browser.activeView();
            connect(view,&QObject::destroyed,this,[&]{QVERIFY(!browser.activeView());++retired;});
            browser.setMode(mode);QTRY_VERIFY(browser.settleRestoration());QVERIFY(browser.activeView());QCoreApplication::processEvents();
        }
        QVERIFY(retired>=3);
    }
    void inputOnRetainedRowsCancelsThePendingDirectoryInsteadOfChangingItsSelection(){
        QTemporaryDir directory;QVERIFY(QDir(directory.path()).mkpath("old"));QVERIFY(QDir(directory.path()).mkpath("new"));
        const auto old=directory.filePath("old"),next=directory.filePath("new"),selected=directory.filePath("old/chosen.txt");write(selected,"old");write(directory.filePath("new/other.txt"),"new");
        FileBrowser browser;browser.resize(900,600);browser.show();QVERIFY(QTest::qWaitForWindowExposed(&browser));QVERIFY(browser.navigate(old));QTRY_VERIFY(browser.settleRestoration());
        auto *view=browser.activeView();QTRY_COMPARE(view->rootIndex().data(FileModel::IdentityRole).toString(),old);
        QVERIFY(browser.navigate(next));QCOMPARE(browser.directory(),next);QCOMPARE(view->rootIndex().data(FileModel::IdentityRole).toString(),old);
        const auto index=view->model()->index(0,0,view->rootIndex());const auto point=FileDelegate::nameTextRect(view,index).center();
        QMouseEvent press(QEvent::MouseButtonPress,QPointF(point),QPointF(view->viewport()->mapToGlobal(point)),Qt::LeftButton,Qt::LeftButton,Qt::NoModifier);QApplication::sendEvent(view->viewport(),&press);
        QMouseEvent release(QEvent::MouseButtonRelease,QPointF(point),QPointF(view->viewport()->mapToGlobal(point)),Qt::LeftButton,Qt::NoButton,Qt::NoModifier);QApplication::sendEvent(view->viewport(),&release);
        QCOMPARE(browser.directory(),old);QCOMPARE(browser.selectedIds(),QStringList{selected});QCoreApplication::processEvents();QCOMPARE(browser.directory(),old);
    }
    void coldVolumeBreadcrumbDoesNotPublishARawDriveAlias(){
#ifndef Q_OS_WIN
        QSKIP("Windows drive display metadata; shared navigation contracts run separately on Linux");
#else
        if(!qEnvironmentVariableIsSet("FRAME_COLD_BREADCRUMB_CHILD")){
            QProcess child;BackgroundProcess::prepare(child);auto environment=QProcessEnvironment::systemEnvironment();environment.insert("FRAME_COLD_BREADCRUMB_CHILD","1");child.setProcessEnvironment(environment);
            wchar_t name[256]{};DWORD needed=0;QVERIFY(GetUserObjectInformationW(GetThreadDesktop(GetCurrentThreadId()),UOI_NAME,name,sizeof(name),&needed));
            const auto desktop=std::make_shared<std::wstring>(name);if(desktop->find(L"CRoundedFrame-test-")!=0)QSKIP("Cold visible fixture requires an owned private desktop");
            const auto previous=child.createProcessArgumentsModifier();child.setCreateProcessArgumentsModifier([previous,desktop](QProcess::CreateProcessArguments *arguments){if(previous)previous(arguments);arguments->startupInfo->lpDesktop=desktop->data();arguments->startupInfo->wShowWindow=SW_SHOWNOACTIVATE;});
            const auto report=QFileInfo(QString::fromUtf8(__FILE__)).absoluteDir().filePath("../artifacts/cold-breadcrumb-20261101/child.txt");QVERIFY(QDir().mkpath(QFileInfo(report).absolutePath()));
            child.start(QCoreApplication::applicationFilePath(),{"coldVolumeBreadcrumbDoesNotPublishARawDriveAlias","-o",report+",txt"});QVERIFY(child.waitForStarted());
            QTRY_COMPARE_WITH_TIMEOUT(child.state(),QProcess::NotRunning,20000);QFile log(report);QVERIFY(log.open(QIODevice::ReadOnly));const auto evidence=log.readAll()+child.readAllStandardError();QVERIFY2(child.exitCode()==0,evidence.constData());return;
        }
        QTemporaryDir directory;write(directory.filePath("fixture.txt"),"fixture");FileBrowser::State initial;initial.directory=directory.path();
        FileBrowser browser(nullptr,nullptr,FileBrowser::Presentation::Browser,&initial);browser.resize(900,600);
        auto *bar=browser.findChild<PathBar *>();QVERIFY(bar);const auto drive=directory.path().left(3);
        const auto label=[&]{for(auto *button:bar->findChildren<QAbstractButton *>())if(button->objectName().compare("pathSegment-"+drive,Qt::CaseInsensitive)==0)return button->text();return QString();};
        class Observer final:public QObject {public:std::function<void()> record;bool eventFilter(QObject *,QEvent *event)override{if(event->type()==QEvent::Paint)record();return false;}} observer;
        QStringList presented;observer.record=[&]{const auto text=label();if(!text.isEmpty())presented.append(text);};bar->installEventFilter(&observer);
        browser.show();QVERIFY(QTest::qWaitForWindowExposed(&browser));QTRY_VERIFY(browser.localFiles()->isDirectoryLoaded(directory.path()));QTRY_VERIFY(!label().isEmpty());bar->repaint();
        const auto finalLabel=label();QVERIFY(finalLabel.compare(drive,Qt::CaseInsensitive)!=0);QVERIFY(!presented.isEmpty());
        bool capacityReady=false;FileShellCommands::readVolume(drive,&browser,[&](QVariantMap receipt){receipt.insert("path",drive);FileVolumes::instance()->adoptLabel(receipt);capacityReady=true;});QTRY_VERIFY_WITH_TIMEOUT(capacityReady,10000);bar->repaint();
        for(const auto &text:presented)QCOMPARE(text,finalLabel);
        browser.navigate({});browser.navigate(directory.path());QTRY_COMPARE(label(),finalLabel);
#endif
    }
    void explicitNativeSelectionRevealsAnOffscreenRowWithoutReplacingNavigation(){
        QTemporaryDir directory;for(int i=0;i<90;++i)write(directory.filePath(name(i)+".txt"),"fixture");
        for(const auto mode:{FileBrowser::Mode::Details,FileBrowser::Mode::Tree,FileBrowser::Mode::Tiles}){
            FileBrowser browser;browser.resize(800,450);browser.setMode(mode);QTRY_VERIFY(browser.settleRestoration());browser.show();QVERIFY(QTest::qWaitForWindowExposed(&browser));QVERIFY(browser.navigate(directory.path()));
            QTRY_VERIFY(browser.settleRestoration());auto *view=browser.activeView();QTRY_COMPARE(view->model()->rowCount(view->rootIndex()),90);browser.sort(0,Qt::AscendingOrder);
            const auto index=view->model()->index(89,0,view->rootIndex());const auto path=index.data(FileModel::IdentityRole).toString();
            QVERIFY(!view->visualRect(index).intersects(view->viewport()->rect()));browser.selectIds({path},true);QCOMPARE(browser.selectedIds(),QStringList{path});
            QVERIFY(view->visualRect(index).intersects(view->viewport()->rect()));QCOMPARE(browser.directory(),directory.path());
        }
    }
    void starQueryProjectsIndependentResultsAndUnfilteredFolderChildren(){
        QTemporaryDir directory,outside;QVERIFY(QDir(directory.path()).mkpath("Parent/nested"));
        const auto parent=directory.filePath("Parent"),deep=directory.filePath("Parent/nested/deep.txt");
        write(directory.filePath("Parent/ordinary.txt"),"ordinary");write(deep,"star");write(directory.filePath("not-starred.txt"),"ordinary");write(outside.filePath("outside.txt"),"outside");
        QVERIFY(FileBookmarks::instance()->setStarred({parent,deep,outside.filePath("outside.txt")},true));
        const auto cleanup=qScopeGuard([&]{FileBookmarks::instance()->setStarred({parent,deep,outside.filePath("outside.txt")},false);});
        for(const auto mode:{FileBrowser::Mode::Details,FileBrowser::Mode::Tree,FileBrowser::Mode::Tiles}){
            FileBrowser browser;browser.resize(1000,700);browser.setMode(mode);QTRY_VERIFY(browser.settleRestoration());browser.show();QVERIFY(QTest::qWaitForWindowExposed(&browser));QVERIFY(browser.navigate(directory.path()));
            QTRY_VERIFY(browser.localFiles()->isDirectoryLoaded(directory.path()));QVERIFY(!browser.findChild<QObject *>("fileStarResults"));
            QVERIFY(browser.setFilter("*"));auto *view=browser.activeView();auto *model=view->model();
            QAbstractItemModelTester tester(model,QAbstractItemModelTester::FailureReportingMode::QtTest);tester.setUseFetchMore(false);
            QTRY_COMPARE(model->rowCount(view->rootIndex()),2);QVERIFY(!view->rootIndex().isValid());
            QSet<QString> paths;QModelIndex folder;
            for(int row=0;row<2;++row){const auto index=model->index(row,0);paths.insert(LocalFiles::pathIdentity(index.data(FileModel::IdentityRole).toString()));if(index.data(FileModel::FolderRole).toBool())folder=index;}
            QCOMPARE(paths,QSet<QString>({LocalFiles::pathIdentity(parent),LocalFiles::pathIdentity(deep)}));QVERIFY(folder.isValid());
            if(auto *tree=qobject_cast<FileTree *>(view)){
                tree->setExpanded(folder,true);QTRY_COMPARE(model->rowCount(folder),2);QTRY_VERIFY(tree->isExpanded(folder));
                QSet<QString> children;for(int row=0;row<model->rowCount(folder);++row)children.insert(model->index(row,0,folder).data().toString());
                QCOMPARE(children,QSet<QString>({"nested","ordinary.txt"}));
                const auto nested=model->index(0,0,folder).data().toString()=="nested"?model->index(0,0,folder):model->index(1,0,folder);
                tree->setExpanded(nested,true);QTRY_VERIFY(tree->isExpanded(nested));
                tree->setExpanded(folder,false);QVERIFY(!tree->isExpanded(folder));
                QSignalSpy refreshed(browser.localFiles(),&LocalFiles::directoryReloaded);
                browser.requestRefresh();QTRY_VERIFY_WITH_TIMEOUT(!refreshed.isEmpty(),15000);
                QTRY_VERIFY(!tree->isExpanded(folder));
                tree->setExpanded(folder,true);QVERIFY(tree->isExpanded(nested));
            }
            QVERIFY(FileBookmarks::instance()->setStarred({deep},false));QTRY_COMPARE(model->rowCount(),1);
            QVERIFY(FileBookmarks::instance()->setStarred({deep},true));QTRY_COMPARE(model->rowCount(),2);
            QVERIFY(browser.setFilter({}));QVERIFY(!browser.findChild<QObject *>("fileStarResults"));
            QTRY_COMPARE(browser.activeView()->rootIndex().data(FileModel::IdentityRole).toString(),directory.path());QTRY_COMPARE(browser.activeView()->model()->rowCount(browser.activeView()->rootIndex()),2);
        }
    }
    void decorationCannotDelayOrRepublishDirectoryReceipt(){
        QTemporaryDir directory,other;write(directory.filePath("first.txt"),"first");
        QList<std::function<void()>> presentations;
        LocalFiles::DirectoryAdmission admission;admission.preparePresentation=[&](const QString &path,const QVariantList &,const QByteArray &,QObject *,std::function<void()> ready){if(path==directory.path())presentations.append(std::move(ready));else ready();};
        LocalFiles model(nullptr,admission);model.setWatchingEnabled(false);model.watchDirectory(directory.path());
        QTRY_COMPARE(presentations.size(),1);QTRY_VERIFY(model.isDirectoryLoaded(directory.path()));QCOMPARE(model.rowCount(model.index(directory.path())),1);
        model.watchDirectory(other.path());model.cancelLocationPreparation(directory.path(),&model);
        write(directory.filePath("second.txt"),"second");model.reloadDirectory(directory.path());
        QTRY_COMPARE(presentations.size(),2);QTRY_VERIFY(model.isDirectoryLoaded(directory.path()));QCOMPARE(model.rowCount(model.index(directory.path())),2);
        presentations[1]();QCOMPARE(model.rowCount(model.index(directory.path())),2);
        presentations[0]();QCOMPARE(model.rowCount(model.index(directory.path())),2);
    }
    void rapidNavigationRetainsEveryHistoryIntentAndTheLatestSelection(){
        QTemporaryDir directory;const auto paths=QStringList{directory.filePath("A"),directory.filePath("B"),directory.filePath("C")};
        for(const auto &path:paths){QVERIFY(QDir().mkpath(path));write(QDir(path).filePath("chosen.txt"),"fixture");}
        FileBrowser browser;browser.resize(900,600);browser.show();QVERIFY(QTest::qWaitForWindowExposed(&browser));
        for(const auto &path:paths){QVERIFY(browser.navigate(path));QCOMPARE(browser.directory(),path);}
        const auto chosen=QDir(paths.last()).filePath("chosen.txt");browser.selectIds({chosen});QCOMPARE(browser.selectedIds(),QStringList{chosen});
        auto *view=browser.activeView();QTRY_COMPARE(view->rootIndex().data(FileModel::IdentityRole).toString(),paths.last());QCOMPARE(browser.selectedIds(),QStringList{chosen});
        browser.back();QCOMPARE(browser.directory(),paths[1]);QTRY_COMPARE(view->rootIndex().data(FileModel::IdentityRole).toString(),paths[1]);
        browser.back();QCOMPARE(browser.directory(),paths[0]);QTRY_COMPARE(view->rootIndex().data(FileModel::IdentityRole).toString(),paths[0]);
    }
    void directoryTransitionsNeverPublishAnEmptyOrComputerFrame_data(){
        QTest::addColumn<int>("mode");QTest::addColumn<int>("route");
        for(int mode=0;mode<3;++mode)for(int route=0;route<3;++route)QTest::newRow(qPrintable(QString("%1-%2").arg(mode).arg(route)))<<mode<<route;
    }
    void directoryTransitionsNeverPublishAnEmptyOrComputerFrame(){
        QFETCH(int,mode);QFETCH(int,route);QTemporaryDir files;QDir root(files.path());QVERIFY(root.mkdir("first"));QVERIFY(root.mkdir("second"));
        const auto first=root.filePath("first"),second=root.filePath("second");
        for(const auto &directory:{first,second})for(int i=0;i<80;++i)write(QDir(directory).filePath(name(i)+".txt"),"row");
        FileBrowser browser;browser.setMode(FileBrowser::Mode(mode));QTRY_VERIFY(browser.settleRestoration());browser.resize(900,600);browser.show();QVERIFY(QTest::qWaitForWindowExposed(&browser));
        if(route==2){QVERIFY(browser.navigate(second));QTRY_VERIFY(browser.localFiles()->isDirectoryLoaded(second));}
        QVERIFY(browser.navigate(first));QTRY_VERIFY(browser.localFiles()->isDirectoryLoaded(first));QTRY_VERIFY(browser.settleRestoration());auto *view=browser.activeView();QTRY_COMPARE(view->model()->rowCount(view->rootIndex()),80);
        class Frames final:public QObject {public:QAbstractItemView *view;QString first,second;bool empty=false,alien=false;int paints=0;
            bool eventFilter(QObject *,QEvent *event)override{if(event->type()==QEvent::Paint){++paints;const auto rows=view->model()->rowCount(view->rootIndex());empty|=rows==0;
                if(rows){const auto path=view->model()->index(0,0,view->rootIndex()).data(FileModel::IdentityRole).toString();alien|=!path.startsWith(first+'/')&&!path.startsWith(second+'/');}}
                return false;}} frames;
        frames.view=view;frames.first=first;frames.second=second;view->viewport()->installEventFilter(&frames);
        if(route==0)QVERIFY(browser.navigate(second));else if(route==1)browser.openAddress(second);else browser.back();
        view->viewport()->repaint();QTRY_COMPARE(browser.directory(),second);QTRY_VERIFY(browser.localFiles()->isDirectoryLoaded(second));
        QTRY_VERIFY(view->model()->index(0,0,view->rootIndex()).data(FileModel::IdentityRole).toString().startsWith(second+'/'));
        view->viewport()->repaint();QVERIFY(frames.paints>0);QVERIFY2(!frames.empty,"Navigation painted an empty intermediate frame");QVERIFY2(!frames.alien,"Navigation temporarily exposed the Computer root");
    }
    void rememberedOtherLocationsDoNotKeepTheirDirectoryPayloadsAlive(){
        QTemporaryDir directory;const auto oldRoot=directory.filePath("Old"),newRoot=directory.filePath("New"),parent=QDir(oldRoot).filePath("Parent");
        QVERIFY(QDir().mkpath(parent));QVERIFY(QDir().mkpath(newRoot));write(QDir(parent).filePath("Child.txt"),"content");
        auto rows=std::make_shared<LocalFileRows>();rows->directory=oldRoot;
        LocalFileRows::Row folder;folder.path=parent;folder.parentPath=oldRoot;folder.editName="Parent";folder.folder=true;folder.childrenComplete=true;
        LocalFileRows::Row file;file.path=QDir(parent).filePath("Child.txt");file.parentPath=parent;file.editName="Child.txt";rows->rows={folder,file};
        LocalFiles model;model.setWatchingEnabled(false);model.restoreRows(rows);model.watchDirectory(oldRoot,{parent});
        QPersistentModelIndex payload=model.index(file.path);QVERIFY(payload.isValid());const QSet<QString> remembered{parent};
        model.watchDirectory(newRoot,remembered);model.releaseUnreferencedDirectories(remembered);
        QVERIFY(!payload.isValid());QCOMPARE(remembered,QSet<QString>{parent});
        model.prepareLocation(parent,&model);QTRY_VERIFY_WITH_TIMEOUT(model.isDirectoryLoaded(parent),10000);
        QVERIFY(model.index(file.path).isValid());
    }
    void olderParentReceiptsCannotRetireANewerChildAdmission(){
        class Cache final:public FileDirectoryModel {
        public:using FileDirectoryModel::applyDirectory;
            void requestDirectory(const QString &path)override{markDirectoryPending(path);}
        };
        QTemporaryDir files;const auto parent=files.filePath("Parent"),child=parent+"/Child";
        for(bool complete:{false,true}){
            Cache cache;cache.setRootPath(parent);
            const QVariantMap empty{{"ok",true},{"entries",QVariantList{}},{"readGeneration",1}};
            QVERIFY(cache.applyDirectory(parent,empty));cache.setRootPath(child);
            const QVariantMap receipt{{"ok",true},{"complete",complete},{"readGeneration",3},
                {"entries",QVariantList{QVariantMap{{"name","payload.txt"},{"folder",false}}}}};
            QVERIFY(cache.applyDirectory(child,receipt));QPersistentModelIndex admitted=cache.index(child),payload=cache.index(child+"/payload.txt");
            cache.setRootPath(parent);auto older=empty;older.insert("readGeneration",2);QVERIFY(cache.applyDirectory(parent,older));
            QVERIFY2(admitted.isValid()&&payload.isValid(),"An older parent snapshot retired a newer child admission");
            auto newer=empty;newer.insert("readGeneration",4);QVERIFY(cache.applyDirectory(parent,newer));
            QVERIFY(!admitted.isValid());QVERIFY(!payload.isValid());
        }
    }
    void retainedFirstScreenIncludesScrollContext_data(){
        QTest::addColumn<int>("mode");for(int mode=0;mode<3;++mode)QTest::newRow(qPrintable(QString::number(mode)))<<mode;
    }
    void retainedFirstScreenIncludesScrollContext(){
        QFETCH(int,mode);QTemporaryDir files;
        for(int i=0;i<180;++i)write(files.filePath(name(i)+".txt"),"fixture");
        FileBrowser browser;browser.resize(720,440);browser.show();
        QVERIFY(QTest::qWaitForWindowExposed(&browser));QVERIFY(browser.navigate(files.path()));
        QTRY_VERIFY(browser.settleRestoration());browser.setMode(FileBrowser::Mode(mode));QTRY_VERIFY(browser.settleRestoration());
        auto *view=browser.activeView();view->doItemsLayout();auto *scroll=view->verticalScrollBar();
        QVERIFY(scroll->maximum()>0);scroll->setValue(scroll->maximum()/2+7);QCoreApplication::processEvents();
        QModelIndex first,last;
        for(int row=0;row<view->model()->rowCount(view->rootIndex());++row){
            const auto index=view->model()->index(row,0,view->rootIndex());
            if(view->visualRect(index).intersects(view->viewport()->rect())){if(!first.isValid())first=index;last=index;}
        }
        QVERIFY(first.isValid());QVERIFY(first.row()>0);QVERIFY(last.row()+1<view->model()->rowCount(view->rootIndex()));
        const auto record=FileStartupSnapshot::capture(browser.localFiles(),view,files.path(),browser.state().tileZoom);
        const auto rows=FileStartupSnapshot::decode(record,files.path());QVERIFY(rows);
        const auto preceding=view->model()->index(first.row()-1,0,view->rootIndex()).data(FileModel::IdentityRole).toString();
        const auto following=view->model()->index(last.row()+1,0,view->rootIndex()).data(FileModel::IdentityRole).toString();
        QVERIFY2(rows->paths.contains(LocalFiles::pathIdentity(preceding)),"The retained viewport has no preceding scroll context");
        QVERIFY2(rows->paths.contains(LocalFiles::pathIdentity(following)),"The retained viewport has no following scroll context");
        auto saved=browser.state();saved.rows=rows;
        FileBrowser restored(nullptr,nullptr,FileBrowser::Presentation::Browser,&saved);restored.resize(browser.size());
        QTRY_VERIFY(restored.settleRestoration());
        const auto retained=restored.state();
        QCOMPARE(LocalFiles::pathIdentity(retained.scrollIdentity),LocalFiles::pathIdentity(saved.scrollIdentity));QCOMPARE(retained.scrollOffset,saved.scrollOffset);
        class VerifiedPaint final:public QObject {
        public:std::function<void()> record;
            bool eventFilter(QObject *,QEvent *event)override{if(event->type()==QEvent::Paint)record();return false;}
        } observer;
        bool verifiedFrame=false,queued=false;FileBrowser::State verified;
        observer.record=[&]{
            if(restored.hasStartupPreview()||verifiedFrame||queued)return;
            queued=true;QMetaObject::invokeMethod(&observer,[&]{verified=restored.state();verifiedFrame=true;},Qt::QueuedConnection);
        };
        restored.activeView()->viewport()->installEventFilter(&observer);
        restored.show();QVERIFY(QTest::qWaitForWindowExposed(&restored));
        QTRY_VERIFY_WITH_TIMEOUT(verifiedFrame,15000);
        QCOMPARE(LocalFiles::pathIdentity(verified.scrollIdentity),LocalFiles::pathIdentity(saved.scrollIdentity));QCOMPARE(verified.scrollOffset,saved.scrollOffset);
    }
    void persistedFirstScreenRevalidatesWithoutReplacingTheView_data(){
        QTest::addColumn<int>("mode");for(int mode=0;mode<3;++mode)QTest::newRow(qPrintable(QString::number(mode)))<<mode;
    }
    void persistedFirstScreenRevalidatesWithoutReplacingTheView(){
        QFETCH(int,mode);QTemporaryDir parentDirectory,preferences;QTemporaryDir files(parentDirectory.filePath("child-XXXXXX"));
        write(parentDirectory.filePath("sibling.txt"),"fixture");
        const auto restore=qScopeGuard([&]{RuntimePaths::initialize(m_settings.path(),false);});QVERIFY(RuntimePaths::initialize(preferences.path(),false));
        for(int i=0;i<40;++i)write(files.filePath(name(i)+".txt"),"fixture");
        {
            FileBrowser browser(nullptr,nullptr,FileBrowser::Presentation::Browser,nullptr,true);browser.resize(900,600);browser.show();
            QVERIFY(QTest::qWaitForWindowExposed(&browser));QVERIFY(browser.navigate(files.path()));QTRY_VERIFY(browser.settleRestoration());
            browser.setMode(FileBrowser::Mode(mode));QTRY_VERIFY(browser.settleRestoration());
        }
        bool okay=false;const auto location=RuntimePaths::userData("fileBrowser/location",&okay).toMap();QVERIFY(okay);
        const auto screen=location.value("firstScreen").toMap();QVERIFY(!screen.isEmpty());
        QVERIFY(screen.value("rows").toList().size()<=FileStartupSnapshot::maximumRows);
        QVERIFY(QJsonDocument::fromVariant(screen).toJson(QJsonDocument::Compact).size()<=FileStartupSnapshot::snapshotByteLimit);
        const auto decoded=FileStartupSnapshot::decode(screen,files.path());QVERIFY(decoded);QVERIFY(decoded->startupPreview);
        QString removed;
        for(const auto &row:decoded->rows)if(!row.folder){removed=row.path;break;}QVERIFY(!removed.isEmpty());
        QVERIFY(QFile::remove(removed));write(files.filePath("new-after-exit.txt"),"new");
        FileBrowser browser(nullptr,nullptr,FileBrowser::Presentation::Browser,nullptr,true);browser.resize(900,600);
        QVERIFY(browser.hasStartupPreview());QVERIFY(browser.localFiles()->index(removed).isValid());
        QTRY_VERIFY(browser.activeView()&&!browser.startupPresentationPending());auto *view=browser.activeView();
        QSignalSpy startupReloads(browser.localFiles(),&LocalFiles::directoryReloaded);
        browser.show();QVERIFY(QTest::qWaitForWindowExposed(&browser));
        QTRY_VERIFY_WITH_TIMEOUT(!browser.hasStartupPreview(),15000);
        QTRY_VERIFY(!browser.localFiles()->index(removed).isValid());
        QTRY_VERIFY(browser.localFiles()->index(files.filePath("new-after-exit.txt")).isValid());
        QCOMPARE(browser.activeView(),view);
        QTRY_VERIFY(!startupReloads.isEmpty());
        for(const auto &receipt:startupReloads)QCOMPARE(receipt.at(2).toInt(),0);
        const auto parent=QFileInfo(files.path()).absolutePath();
        QVERIFY(!browser.localFiles()->isDirectoryLoaded(parent));
        QVERIFY(browser.navigate(parent));
        QTRY_VERIFY(browser.localFiles()->isDirectoryLoaded(parent));
        QVERIFY(browser.localFiles()->index(parentDirectory.filePath("sibling.txt")).isValid());
        auto hidden=screen;auto hiddenRows=hidden.value("rows").toList();
        for(auto &value:hiddenRows){auto metadata=value.toMap();if(metadata.value("path").toString()==removed){metadata.insert("hidden",true);value=metadata;}}
        hidden.insert("rows",hiddenRows);const auto hiddenPreview=FileStartupSnapshot::decode(hidden,files.path());QVERIFY(hiddenPreview);
        QVERIFY(hiddenPreview->rows[hiddenPreview->paths.value(LocalFiles::pathIdentity(removed))].visible);
        auto wrong=screen;wrong.insert("directory",files.filePath("other"));QVERIFY(!FileStartupSnapshot::decode(wrong,files.path()));
        auto duplicate=screen;auto rows=duplicate.value("rows").toList();rows.append(rows.first());duplicate.insert("rows",rows);
        QVERIFY(!FileStartupSnapshot::decode(duplicate,files.path()));
        auto oversized=screen;oversized.insert("padding",QString(FileStartupSnapshot::snapshotByteLimit,'x'));
        QVERIFY(!FileStartupSnapshot::decode(oversized,files.path()));
    }
    void cachedMetadataReadsShareFieldsAndPreservePublishedAdmission(){
        class Cache final:public FileDirectoryModel {
        public:using FileDirectoryModel::applyDirectory;
        protected:void requestDirectory(const QString &)override{}
        } cache;
#ifdef Q_OS_WIN
        const QString path="Q:/";
#else
        const QString path="/";
#endif
        cache.setRootPath(path);
        QVERIFY(cache.applyDirectory({},{{"ok",true},{"entries",QVariantList{QVariantMap{{"name",path},{"path",path},{"folder",true}}}}}));
        const auto root=cache.index(path);QVERIFY(cache.isListedRoot(root));
        QVERIFY(cache.entryMetadata(root).value("listedRoot").toBool());
        QVERIFY(cache.metadataValue(root,QStringLiteral("listedRoot")).toBool());
        const auto receipt=[](int bytes){return QVariantMap{{"ok",true},{"entries",QVariantList{QVariantMap{{"name","payload.txt"},{"folder",false},{"bytes",bytes}}}}};};
        QVERIFY(cache.applyDirectory(path,receipt(7)));const auto child=cache.index(QDir(path).filePath("payload.txt"));QVERIFY(child.isValid());
        const auto snapshot=cache.cachedEntryMetadata(child),another=cache.cachedEntryMetadata(child);
        QVERIFY2(snapshot.isSharedWith(another),"Read-only field snapshots must not detach the node metadata map");
        QVERIFY(!snapshot.contains("listedRoot"));QVERIFY(!cache.isListedRoot(child));
        QCOMPARE(cache.metadataValue(child,QStringLiteral("bytes")).toInt(),7);
        QCOMPARE(cache.metadataValue(child,QStringLiteral("missing"),19).toInt(),19);
        auto edited=snapshot;edited.insert("bytes",99);
        QCOMPARE(cache.metadataValue(child,QStringLiteral("bytes")).toInt(),7);
        QVERIFY(cache.applyDirectory(path,receipt(11)));
        QCOMPARE(snapshot.value("bytes").toInt(),7);QCOMPARE(cache.metadataValue(child,QStringLiteral("bytes")).toInt(),11);
        QVERIFY(cache.applyDirectory(path,{{"ok",true},{"entries",QVariantList{}}}));
        QCOMPARE(snapshot.value("name").toString(),QString("payload.txt"));
    }
    void completedDirectoryPublishesItsAdmissionThroughTheStandardModelSignal(){
        class Cache final:public FileDirectoryModel {
        public:using FileDirectoryModel::applyDirectory;
        protected:void requestDirectory(const QString &)override{}
        } cache;
        class Projection final:public QSortFilterProxyModel {
        protected:bool filterAcceptsRow(int row,const QModelIndex &parent)const override{
            const auto *cache=static_cast<FileDirectoryModel *>(sourceModel());
            return !cache->entryMetadata(cache->index(row,0,parent)).value("provisional").toBool();
        }
        } projection;
#ifdef Q_OS_WIN
        const QString path="C:/";
#else
        const QString path="/";
#endif
        const auto root=cache.setRootPath(path);QVERIFY(root.isValid());
        projection.setSourceModel(&cache);QVERIFY(!projection.mapFromSource(root).isValid());
        QSignalSpy changed(&cache,&QAbstractItemModel::dataChanged);
        QVERIFY(cache.applyDirectory(path,{{"ok",true},{"entries",QVariantList{}}}));
        QVERIFY(cache.directoryLoadedFromCache(path));QVERIFY(!cache.entryMetadata(root).value("provisional").toBool());
        QVERIFY2(!changed.isEmpty(),"Directory completion changed visibility metadata without notifying standard model consumers");
        QVERIFY2(projection.mapFromSource(root).isValid(),"The completed directory stayed filtered because its own row was never published");
    }
    void completedParentPublishesItsChildrenToStandardProjections(){
        class Cache final:public FileDirectoryModel {
        public:using FileDirectoryModel::applyDirectory;
        protected:void requestDirectory(const QString &)override{}
        } cache;
        class Projection final:public QSortFilterProxyModel {
        public:QString directory;
        protected:bool filterAcceptsRow(int,const QModelIndex &parent)const override{
            const auto *cache=static_cast<FileDirectoryModel *>(sourceModel());
            return cache->filePath(parent)!=directory||cache->directoryLoadedFromCache(directory);
        }
        } projection;
#ifdef Q_OS_WIN
        const QString path="Q:/parent-admission-fixture";
#else
        const QString path="/parent-admission-fixture";
#endif
        cache.setRootPath(path);projection.directory=path;projection.setSourceModel(&cache);
        const QVariantList rows{QVariantMap{{"name","Child"},{"folder",true}}};
        QVERIFY(cache.applyDirectory(path,{{"ok",true},{"complete",false},{"entries",rows}}));
        const auto child=cache.index(path+"/Child");QVERIFY(child.isValid());
        QVERIFY(!projection.mapFromSource(child).isValid());
        QVERIFY(cache.applyDirectory(path,{{"ok",true},{"entries",rows}}));
        QVERIFY(cache.directoryLoadedFromCache(path));
        QVERIFY2(projection.mapFromSource(child).isValid(),"Completion must publish the changed admission of existing child rows");
        int childNotifications=0;
        connect(&cache,&QAbstractItemModel::dataChanged,&cache,[&](const QModelIndex &first){if(first.parent()==child.parent())++childNotifications;});
        QVERIFY(cache.applyDirectory(path,{{"ok",true},{"entries",rows}}));
        QCOMPARE(childNotifications,0); // Unchanged refresh must not rescan every child.

    }
    void unchangedProjectionSourceKeepsItsDirectoryAdmissionOrder(){
        QTemporaryDir files;QVERIFY(QDir(files.path()).mkpath("Parent/Child"));
        LocalFiles model;FileViewFilter projection;projection.setSourceModel(&model);
        QSet<QString> admitted;bool observed=false,premature=false;
        connect(&projection,&FileViewFilter::directoryReady,&model,[&](const QString &path){admitted.insert(LocalFiles::pathIdentity(path));});
        connect(&model,&FileDirectoryModel::directoryLoaded,&model,[&](const QString &path){
            if(LocalFiles::pathIdentity(path)!=LocalFiles::pathIdentity(files.filePath("Parent")))return;
            observed=true;premature=!admitted.contains(LocalFiles::pathIdentity(path));
        });
        // Restoring a live browser repeats this setter with the same model.
        // It must not reorder the projection admission behind native observers.
        projection.setSourceModel(&model);model.prepareLocation(files.filePath("Parent"),&model);
        QTRY_VERIFY_WITH_TIMEOUT(observed,15000);
        QVERIFY2(!premature,"An unchanged source reordered native completion ahead of visible projection admission");
    }
    void coldTreeRestorationPublishesAfterItsProjectionIsReady(){
        QTemporaryDir files,preferences;
        const auto restore=qScopeGuard([&]{RuntimePaths::initialize(m_settings.path(),false);});QVERIFY(RuntimePaths::initialize(preferences.path(),false));
        QVERIFY(QDir(files.path()).mkpath("Parent/Child/Nested/Payload"));
        FileBrowser browser;browser.resize(900,600);browser.show();QVERIFY(QTest::qWaitForWindowExposed(&browser));
        auto state=browser.state();state.directory.clear();state.mode=FileBrowser::Mode::Tree;
        state.expanded={files.filePath("Parent"),files.filePath("Parent/Child"),files.filePath("Parent/Child/Nested")};
        for(auto path=files.path();!path.isEmpty();){state.expanded.insert(path);const auto next=QFileInfo(path).dir().absolutePath();if(next==path)break;path=next;}
        auto *projection=browser.findChild<FileViewFilter *>();QVERIFY(projection);
        bool premature=false;int completed=0;
        connect(&browser,&FileBrowser::restorationReady,&browser,[&]{
            ++completed;auto *tree=qobject_cast<FileTree *>(browser.activeView());
            for(const auto &path:state.expanded){const auto index=projection->mapFromSource(browser.localFiles()->index(path));
                if(!tree||!index.isValid()||!tree->isExpanded(index))premature=true;}
        });
        browser.restoreState(state);QTRY_VERIFY_WITH_TIMEOUT(completed>0,15000);
        QVERIFY2(!premature,"Restoration completed before the native receipt reached its visible projection");
        auto *tree=qobject_cast<FileTree *>(browser.activeView());QVERIFY(tree);
        for(const auto &path:state.expanded){const auto index=projection->mapFromSource(browser.localFiles()->index(path));QVERIFY(index.isValid());QVERIFY(tree->isExpanded(index));}
    }
    void restoredDirectoryGroupsUseTheNativeIdentityBeforeFirstPaint(){
        QTemporaryDir directory;const auto root=directory.path(),parent=directory.filePath("Parent");
        auto rows=std::make_shared<LocalFileRows>();rows->directory=root;
#ifdef Q_OS_WIN
        rows->directory=rows->directory.toCaseFolded();
#endif
        LocalFileRows::Row folder;folder.path=parent;folder.parentPath=root;folder.editName="Parent";folder.folder=true;folder.childrenComplete=true;
        LocalFileRows::Row file;file.path=QDir(parent).filePath("Child.txt");file.parentPath=parent;file.editName="Child.txt";
        rows->rows={folder,file};LocalFiles model;model.restoreRows(rows);
        QVERIFY(model.isDirectoryLoaded(rows->directory));QCOMPARE(model.rowCount(model.index(root)),1);
        const auto restored=model.index(parent);QVERIFY(restored.isValid());QVERIFY(model.isDirectoryLoaded(parent));
        QCOMPARE(model.rowCount(restored),1);QCOMPARE(model.fileName(restored),QString("Parent"));
        QCOMPARE(model.fileName(model.index(0,0,restored)),QString("Child.txt"));
    }
    void deniedColdDirectorySettlesWithoutPretendingToBeEmpty(){
#ifdef Q_OS_WIN
        QSKIP("POSIX directory permission fixture; Windows directory/error contracts run separately");
#else
        QTemporaryDir directory;const auto path=directory.path();write(directory.filePath("visible.txt"),"content");
        const auto permissions=QFile::permissions(path);QVERIFY(QFile::setPermissions(path,{}));
        const auto restore=qScopeGuard([&]{QFile::setPermissions(path,permissions);});
        FileBrowser::State initial;initial.directory=path;
        FileBrowser browser(nullptr,nullptr,FileBrowser::Presentation::Browser,&initial);
        auto *model=browser.localFiles();QTRY_VERIFY_WITH_TIMEOUT(model->hasDirectoryLoadError(path),10000);
        QVERIFY(!model->isDirectoryLoaded(path));QVERIFY(browser.settleRestoration());QCOMPARE(browser.directory(),path);
        auto *status=browser.findChild<SelectableLabel *>("browserStatus");QVERIFY(status);
        QCOMPARE(status->text(),QString::fromUtf16(u"\u65e0\u6cd5\u8bbf\u95ee\u6b64\u4f4d\u7f6e"));
        QVERIFY(QFile::setPermissions(path,permissions));model->reloadDirectory(path);
        QTRY_VERIFY_WITH_TIMEOUT(model->isDirectoryLoaded(path),10000);QVERIFY(browser.settleRestoration());
        QTRY_VERIFY(status->text()!=QString::fromUtf16(u"\u65e0\u6cd5\u8bbf\u95ee\u6b64\u4f4d\u7f6e"));
        QVERIFY(browser.navigate({}));
#endif
    }
  void retainedCollapsedFoldersKeepDisclosureThroughTheSharedProjection(){
    for(bool children:{false,true}){
      auto rows=std::make_shared<LocalFileRows>();LocalFileRows::Row row;
      row.path="/retained/folder";row.folder=true;row.hasChildren=children;row.display[0]="retained folder";
      for(auto &flags:row.flags)flags=Qt::ItemIsEnabled|Qt::ItemIsSelectable;
      rows->rows.append(row);rows->roots.append(0);rows->headers[0].insert(FileModel::ColumnKindRole,FileModel::Name);
      LocalFileSnapshot snapshot(rows,nullptr,nullptr);FileViewFilter projection;projection.setSourceModel(&snapshot);
      const auto index=projection.index(0,0);QVERIFY(index.isValid());QCOMPARE(snapshot.hasChildren(snapshot.index(0,0)),children);
      QCOMPARE(projection.hasChildren(index),children);QCOMPARE(projection.rowCount(index),0);
      FileTree view(&projection);view.resize(640,340);view.doItemsLayout();
      // Synchronous first rendering, with no native gatherer or later event to
      // repair a missing branch. Empty folders retain their ordinary leaf state.
      QImage frame(view.size(),QImage::Format_ARGB32_Premultiplied);frame.fill(Qt::transparent);view.render(&frame);
      QCOMPARE(!FileDelegate::disclosureRect(&view,index).isEmpty(),children);
    }
  }
    void directoryAdmissionCoalescesAndDoesNotPublishFailureAsEmpty(){
        QTemporaryDir files;write(files.filePath("ready.txt"),"ready");
        int requests=0;std::function<void(QString)> finish;
        LocalFiles::DirectoryAdmission admission;
        admission.required=[&](const QString &path){return LocalFiles::pathIdentity(path)==LocalFiles::pathIdentity(files.path());};
        admission.resolve=[&](const QString &,QObject *,std::function<void(QString)> callback){++requests;finish=std::move(callback);};
        LocalFiles model(nullptr,admission);QSignalSpy failure(&model,&LocalFiles::directoryLoadFailed);
        const auto root=model.setRootPath(files.path());QVERIFY(root.isValid());QCOMPARE(requests,1);QVERIFY(!model.canFetchMore(root));QVERIFY(!model.isDirectoryLoaded(files.path()));
        int completed=0;model.prepareLocation(files.path(),&model,[&](const QString &path){QVERIFY(path.isEmpty());++completed;});QCOMPARE(requests,1);
        finish({});QCOMPARE(failure.size(),1);QCOMPARE(completed,1);QVERIFY(model.hasDirectoryLoadError(files.path()));QVERIFY(!model.isDirectoryLoaded(files.path()));QVERIFY(!model.canFetchMore(root));
        model.prepareLocation(files.path(),&model,[&](const QString &path){QCOMPARE(path,files.path());++completed;});QCOMPARE(requests,2);QVERIFY(!model.hasDirectoryLoadError(files.path()));finish(files.path());
        QTRY_VERIFY(model.isDirectoryLoaded(files.path()));QTRY_COMPARE(model.rowCount(root),1);QCOMPARE(completed,2);
        auto *retiring=new LocalFiles(nullptr,admission);retiring->setRootPath(files.path());const auto stale=finish;delete retiring;stale(files.path());
    }
    void cacheOnlyDirectoryReceiptsPreserveIdentityThroughSparseRemoval(){
        class Cache final:public FileDirectoryModel {
        public:using FileDirectoryModel::applyDirectory;int requests=0;
            void requestDirectory(const QString &path)override{++requests;markDirectoryPending(path);}
        } cache;
#ifdef Q_OS_WIN
        const QString path="Q:/not-a-real-model-test-directory";
#else
        const QString path="/not-a-real-model-test-directory";
#endif
        const auto root=cache.setRootPath(path);QVERIFY(root.isValid());QCOMPARE(cache.requests,1);QVERIFY(cache.directoryPending(path));
        QVariantList entries;for(int i=0;i<10000;++i)entries.append(QVariantMap{{"name",QString("Item-%1").arg(i)},{"folder",false},{"bytes",i}});
        QSignalSpy inserted(&cache,&QAbstractItemModel::rowsInserted),removed(&cache,&QAbstractItemModel::rowsRemoved);
        QVERIFY(cache.applyDirectory(path,{{"ok",true},{"entries",entries}}));QCOMPARE(inserted.size(),1);QCOMPARE(cache.rowCount(root),10000);
        QPersistentModelIndex retained=cache.index(9001,0,root),retired=cache.index(9000,0,root);const auto identity=cache.filePath(retained);
        QVariantList sparse;for(int i=1;i<entries.size();i+=2)sparse.append(entries[i]);
        QVERIFY(cache.applyDirectory(path,{{"ok",true},{"entries",sparse}}));QCOMPARE(removed.size(),1);QCOMPARE(cache.rowCount(root),5000);
        QVERIFY(retained.isValid());QVERIFY(!retired.isValid());QCOMPARE(cache.filePath(retained),identity);QCOMPARE(retained.row(),4500);
        QCOMPARE(cache.index(identity),QModelIndex(retained));QVERIFY(cache.directoryLoadedFromCache(path));QCOMPARE(cache.requests,1);
        QVERIFY(!cache.applyDirectory(path,{{"ok",false},{"stage","unavailable"}}));QCOMPARE(cache.rowCount(root),5000);
        QVERIFY(!cache.directoryError(path).isEmpty());QCOMPARE(cache.filePath(retained),identity);
    }
    void changedItemsPreferVisibleOutputsAfterDateSorting_data(){ownedOperationsReachEveryIndependentWindowWithoutAWatcher_data();}
    void changedItemsPreferVisibleOutputsAfterDateSorting(){
        QFETCH(int,mode);QTemporaryDir files;
        for(int i=0;i<100;++i)write(files.filePath(name(i)+".txt"),"fixture");
        FileBrowser browser;browser.setMode(FileBrowser::Mode(mode));QTRY_VERIFY(browser.settleRestoration());browser.resize(700,450);browser.show();QVERIFY(QTest::qWaitForWindowExposed(&browser));QVERIFY(browser.navigate(files.path()));
        QTRY_VERIFY(browser.settleRestoration());auto *view=browser.activeView();QTRY_COMPARE(view->model()->rowCount(view->rootIndex()),100);
        browser.sort(3,Qt::DescendingOrder);view->doItemsLayout();QCoreApplication::processEvents();
        const auto top=view->model()->index(0,0,view->rootIndex()),bottom=view->model()->index(99,0,view->rootIndex());
        view->verticalScrollBar()->setValue(0);QVERIFY(view->visualRect(top).intersects(view->viewport()->rect()));
        QVERIFY(browser.revealChangedItems({bottom.data(FileModel::IdentityRole).toString(),top.data(FileModel::IdentityRole).toString()}));
        QTRY_VERIFY(ItemAttention::opacity(view,top)>0.);QCOMPARE(view->verticalScrollBar()->value(),0);
        QTRY_VERIFY(!view->viewport()->findChild<QObject *>("itemAttention"));QCOMPARE(view->verticalScrollBar()->value(),0);
    }
    void dateSortedRevealDoesNotVisitThePreviousScrollDestination_data(){ownedOperationsReachEveryIndependentWindowWithoutAWatcher_data();}
    void dateSortedRevealDoesNotVisitThePreviousScrollDestination(){
        QFETCH(int,mode);QTemporaryDir files;for(int i=0;i<100;++i)write(files.filePath(name(i)+".txt"),"fixture");
        FileBrowser browser;browser.setMode(FileBrowser::Mode(mode));QTRY_VERIFY(browser.settleRestoration());browser.resize(700,450);browser.show();QVERIFY(QTest::qWaitForWindowExposed(&browser));QVERIFY(browser.navigate(files.path()));
        QTRY_VERIFY(browser.settleRestoration());browser.sort(3,Qt::DescendingOrder);auto *view=browser.activeView();view->doItemsLayout();QCoreApplication::processEvents();
        const auto top=view->model()->index(0,0,view->rootIndex());auto *bar=view->verticalScrollBar();QVERIFY(bar->maximum()>100);
        QObject lifetime;SmoothScroll::scrollTo(view,Qt::Vertical,bar->maximum(),&lifetime,[](bool){});
        auto *owner=view->findChild<QObject *>("sharedWheelScroll");QVERIFY(owner);QVariantAnimation *motion=nullptr;
        for(auto *animation:owner->findChildren<QVariantAnimation *>())if(animation->state()==QAbstractAnimation::Running)motion=animation;
        QVERIFY(motion);motion->setDuration(120);motion->setCurrentTime(80);bar->setValue(60);
        QSignalSpy moves(bar,&QScrollBar::valueChanged);bool presented=false;
        QVERIFY(browser.revealChangedItems({top.data(FileModel::IdentityRole).toString()},[&]{presented=true;}));QTRY_VERIFY(presented);
        for(const auto &move:moves)QVERIFY2(move.first().toInt()<=60,"Reveal must never replay the old scroll destination");
        QTRY_VERIFY(ItemAttention::opacity(view,top)>0.);QVERIFY(bar->value()<=60);
    }
    void dateSortedRevealYieldsImmediatelyToTreeDisclosure_data(){
        QTest::addColumn<bool>("preloaded");
        QTest::newRow("cold")<<false;QTest::newRow("loaded")<<true;
    }
    void dateSortedRevealYieldsImmediatelyToTreeDisclosure(){
        QFETCH(bool,preloaded);
        QTemporaryDir files;QVERIFY(QDir(files.path()).mkpath("Result/Child"));
        for(int i=0;i<100;++i)write(files.filePath(name(i)+".txt"),"fixture");
        FileBrowser browser;browser.setMode(FileBrowser::Mode::Tree);browser.resize(700,450);browser.show();QVERIFY(QTest::qWaitForWindowExposed(&browser));QVERIFY(browser.navigate(files.path()));
        QTRY_VERIFY(browser.settleRestoration());auto *tree=qobject_cast<FileTree *>(browser.activeView());QVERIFY(tree);QTRY_COMPARE(tree->model()->rowCount(tree->rootIndex()),101);browser.sort(3,Qt::DescendingOrder);
        auto *proxy=qobject_cast<QSortFilterProxyModel *>(tree->model());QVERIFY(proxy);const QPersistentModelIndex folder=proxy->mapFromSource(browser.localFiles()->index(files.filePath("Result")));QVERIFY(folder.isValid());
        if(preloaded){tree->expand(folder);QTRY_VERIFY(browser.localFiles()->isDirectoryLoaded(files.filePath("Result")));tree->collapse(folder);QCoreApplication::processEvents();}
        tree->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);tree->doItemsLayout();tree->scrollTo(folder,QAbstractItemView::PositionAtCenter);auto *bar=tree->verticalScrollBar();
        const auto folderRect=tree->visualRect(folder);const int upper=bar->value()+folderRect.top()+5,lower=bar->value()+folderRect.bottom()-tree->viewport()->height()-4;
        bar->setValue(upper<=bar->maximum()?upper:lower);
        QVERIFY(tree->visualRect(folder).intersects(tree->viewport()->rect()));QVERIFY(!tree->viewport()->rect().contains(tree->visualRect(folder)));
        const auto deferred=browser.captureChangedItemsPresenter();bool presented=false;QVERIFY(browser.revealChangedItems({files.filePath("Result")},[&]{presented=true;}));QTRY_VERIFY(presented);
        tree->expand(folder);QTRY_VERIFY(tree->isExpanded(folder));const int anchor=tree->visualRect(folder).top();
        QTRY_VERIFY(browser.localFiles()->isDirectoryLoaded(files.filePath("Result")));QTest::qWait(350);QCOMPARE(tree->visualRect(folder).top(),anchor);
        presented=false;QVERIFY(deferred({files.filePath("Result")},[&]{presented=true;}));QTRY_VERIFY(presented);QTest::qWait(350);QCOMPARE(tree->visualRect(folder).top(),anchor);
        tree->collapse(folder);const int collapsedAnchor=tree->visualRect(folder).top();
        QCoreApplication::processEvents();QCOMPARE(tree->visualRect(folder).top(),collapsedAnchor);
    }
    void hoveredCommandsKeepStarsAndButtonsRightAligned(){
        QTemporaryDir files;const QStringList names{"a.zip",QString(90,'W')+".zip"};
        for(const auto &name:names)write(files.filePath(name),"fixture");
        for(const auto mode:{FileBrowser::Mode::Details,FileBrowser::Mode::Tree}){
            FileBrowser browser;browser.resize(1100,500);browser.setMode(mode);QTRY_VERIFY(browser.settleRestoration());browser.show();QVERIFY(QTest::qWaitForWindowExposed(&browser));QVERIFY(browser.navigate(files.path()));
            QTRY_VERIFY(browser.settleRestoration());auto *view=browser.activeView();QTRY_COMPARE(view->model()->rowCount(view->rootIndex()),2);
            for(auto *object:view->children())if(auto *actions=dynamic_cast<FileRowActions *>(object))actions->setOpenOnHover(true);
            for(const auto &name:names){
                const auto path=files.filePath(name);QVERIFY(FileBookmarks::instance()->setStarred({path},true));
                const auto matches=view->model()->match(view->model()->index(0,0,view->rootIndex()),FileModel::IdentityRole,path,1,Qt::MatchExactly);QVERIFY(!matches.isEmpty());const auto index=matches.first();
                const auto bounds=FileDelegate::nameTextRect(view,index);const auto plain=FileDelegate::nameSlots(view,index);
                QCOMPARE(plain.star.right(),bounds.right());
                const auto point=view->visualRect(index).center();QMouseEvent move(QEvent::MouseMove,QPointF(point),QPointF(view->viewport()->mapToGlobal(point)),Qt::NoButton,Qt::NoButton,Qt::NoModifier);QApplication::sendEvent(view->viewport(),&move);
                const auto placement=FileDelegate::nameSlots(view,index);QVERIFY(!placement.open.isEmpty());QVERIFY(!placement.extract.isEmpty());
                QCOMPARE(placement.star.right(),bounds.right());QCOMPARE(placement.star,plain.star);
                QCOMPARE(placement.expand.left()-placement.extract.right()-1,Theme::dp(4));
                QCOMPARE(placement.open.left()-placement.expand.right()-1,Theme::dp(4));QCOMPARE(placement.star.left()-placement.open.right()-1,Theme::dp(4));
                QVERIFY(placement.text.right()<placement.open.left());QVERIFY(FileBookmarks::instance()->setStarred({path},false));
            }
        }
    }
    void hoveredRowCommandsHandMovementToSelectionWithoutExecuting(){
        QTemporaryDir files;for(int i=0;i<8;++i)write(files.filePath(QString("archive%1.zip").arg(i)),"fixture");
        for(const auto mode:{FileBrowser::Mode::Details,FileBrowser::Mode::Tree}){
            FileBrowser browser;browser.resize(900,500);browser.setMode(mode);QTRY_VERIFY(browser.settleRestoration());browser.show();QVERIFY(QTest::qWaitForWindowExposed(&browser));QVERIFY(browser.navigate(files.path()));
            QTRY_VERIFY(browser.settleRestoration());auto *view=browser.activeView();QTRY_COMPARE(view->model()->rowCount(view->rootIndex()),8);
            for(auto *object:view->children())if(auto *actions=dynamic_cast<FileRowActions *>(object))actions->setOpenOnHover(true);
            QSignalSpy opened(&browser,&FileBrowser::openInNewWindowRequested),extracted(&browser,&FileBrowser::extractNamedRequested);
            for(const auto *name:{"rowOpenInNewWindowButton","rowExtractNamedButton"}){
                browser.clearSelection();const auto first=view->model()->index(0,0,view->rootIndex());const auto point=view->visualRect(first).center();
                QMouseEvent hover(QEvent::MouseMove,QPointF(point),QPointF(view->viewport()->mapToGlobal(point)),Qt::NoButton,Qt::NoButton,Qt::NoModifier);QApplication::sendEvent(view->viewport(),&hover);
                QWidget *panel=nullptr;for(auto *candidate:view->viewport()->findChildren<QWidget *>("fileRowCommands"))if(candidate->isVisible()&&candidate->isEnabled())panel=candidate;
                QVERIFY(panel);QTRY_VERIFY_WITH_TIMEOUT(panel->findChild<QAbstractButton *>(name),1200);
                auto *button=panel->findChild<QAbstractButton *>(name);QVERIFY(button);
                const auto origin=button->rect().center();QTest::mousePress(button,Qt::LeftButton,{},origin);
                const auto destination=view->visualRect(view->model()->index(1,0,view->rootIndex())).center();
                const auto global=view->viewport()->mapToGlobal(destination);const auto local=button->mapFromGlobal(global);
                QMouseEvent move(QEvent::MouseMove,QPointF(local),QPointF(global),Qt::NoButton,Qt::LeftButton,Qt::NoModifier);QApplication::sendEvent(button,&move);
                QVERIFY(view->viewport()->findChild<QWidget *>("sharedSelectionBand"));QCOMPARE(browser.selectedIds().size(),2);
                QCOMPARE(QWidget::mouseGrabber(),view->viewport());
                QCoreApplication::sendPostedEvents(nullptr,QEvent::DeferredDelete);
                const auto last=view->visualRect(view->model()->index(4,0,view->rootIndex())).center();QVERIFY(view->viewport()->rect().contains(last));
                QMouseEvent continued(QEvent::MouseMove,QPointF(last),QPointF(view->viewport()->mapToGlobal(last)),Qt::NoButton,Qt::LeftButton,Qt::NoModifier);QApplication::sendEvent(view->viewport(),&continued);
                QVERIFY(view->viewport()->findChild<QWidget *>("sharedSelectionBand"));QCOMPARE(browser.selectedIds().size(),5);
                QTest::mouseRelease(view->viewport(),Qt::LeftButton,{},last);QVERIFY(!view->viewport()->findChild<QWidget *>("sharedSelectionBand"));QVERIFY(QWidget::mouseGrabber()!=view->viewport());
                QCOMPARE(opened.size(),0);QCOMPARE(extracted.size(),0);
                QCoreApplication::sendPostedEvents(nullptr,QEvent::DeferredDelete);
            }
        }
    }
    void hoveredRowCommandsShareSlotsAndReleaseInvisibleBindings(){
        ThumbnailMemoryEvidence memory;memory.mark("before",0);
        QTemporaryDir files;write(files.filePath("archive.zip"),"fixture");write(files.filePath("ordinary.txt"),"fixture");
        for(const auto mode:{FileBrowser::Mode::Details,FileBrowser::Mode::Tree}){
            FileBrowser browser;browser.resize(1100,500);browser.setMode(mode);QTRY_VERIFY(browser.settleRestoration());browser.show();QVERIFY(QTest::qWaitForWindowExposed(&browser));QVERIFY(browser.navigate(files.path()));
            QTRY_VERIFY(browser.settleRestoration());auto *view=browser.activeView();QTRY_COMPARE(view->model()->rowCount(view->rootIndex()),2);
            for(auto *object:view->children())if(auto *actions=dynamic_cast<FileRowActions *>(object))actions->setOpenOnHover(true);
            QSignalSpy opened(&browser,&FileBrowser::openInNewWindowRequested),extracted(&browser,&FileBrowser::extractNamedRequested);
            QVERIFY(!view->viewport()->findChild<QWidget *>("fileRowCommands"));
            const auto move=[&](const QModelIndex &index){
                const auto point=view->visualRect(index).center();
                QMouseEvent event(QEvent::MouseMove,QPointF(point),QPointF(view->viewport()->mapToGlobal(point)),Qt::NoButton,Qt::NoButton,Qt::NoModifier);
                QApplication::sendEvent(view->viewport(),&event);
            };
            for(const auto &name:{QString("archive.zip"),QString("ordinary.txt")}){
                const auto path=files.filePath(name);const auto matches=view->model()->match(view->model()->index(0,0,view->rootIndex()),FileModel::IdentityRole,path,1,Qt::MatchExactly);QVERIFY(!matches.isEmpty());
                const auto index=matches.first();move(index);
                auto *panel=view->viewport()->findChild<QWidget *>("fileRowCommands");QVERIFY(panel);memory.mark("hover",int(mode));
                const auto placement=FileDelegate::nameSlots(view,index);QVERIFY(!placement.open.isEmpty());QVERIFY(view->visualRect(index).contains(panel->geometry()));
                QVERIFY(placement.text.right()<placement.open.left());
                QTRY_VERIFY_WITH_TIMEOUT(panel->findChild<QAbstractButton *>("rowOpenInNewWindowButton"),1200);
                const auto buttons=panel->findChildren<QAbstractButton *>();QCOMPARE(buttons.size(),name.endsWith("zip")?3:2);
                auto *open=panel->findChild<QAbstractButton *>("rowOpenInNewWindowButton");QVERIFY(open);QTest::mouseClick(open,Qt::LeftButton);QCOMPARE(opened.last().first().toString(),path);
                if(name.endsWith("zip")){QVERIFY(placement.extract.right()<placement.expand.left());auto *extract=panel->findChild<QAbstractButton *>("rowExtractNamedButton");QVERIFY(extract);QTest::mouseClick(extract,Qt::LeftButton);QCOMPARE(extracted.last().first().toStringList(),QStringList{path});}
                QPointer<QWidget> retiring=panel;QEvent leave(QEvent::Leave);QApplication::sendEvent(view->viewport(),&leave);
                QVERIFY(retiring);QVERIFY(!retiring->isVisible());QCoreApplication::sendPostedEvents(nullptr,QEvent::DeferredDelete);QVERIFY(!retiring);
                QVERIFY(!view->viewport()->findChild<QWidget *>("fileRowCommands"));
                QVERIFY(view->property("fileRowActionIdentity").toString().isEmpty());
                move(index);QVERIFY(view->viewport()->findChild<QWidget *>("fileRowCommands"));
                browser.hide();QCoreApplication::sendPostedEvents(nullptr,QEvent::DeferredDelete);QVERIFY(!view->viewport()->findChild<QWidget *>("fileRowCommands"));browser.show();QVERIFY(QTest::qWaitForWindowExposed(&browser));
            }
        }
        memory.mark("retired",0);
        const auto output=QFileInfo(QString::fromUtf8(__FILE__)).absoluteDir().filePath("../artifacts/row-actions");QVERIFY(QDir().mkpath(output));
#ifdef Q_OS_WIN
        const auto report=QDir(output).filePath("windows-memory.json");
#else
        const auto report=QDir(output).filePath("linux-memory.json");
#endif
        QVERIFY(memory.write(report));
    }
    void hoveredFolderExpansionUsesTheTreeStateAndRetiresItsBindings(){
        QTemporaryDir files;QVERIFY(QDir(files.path()).mkdir("parent"));write(files.filePath("parent/child.txt"),"child");
        for(int i=0;i<50;++i)write(files.filePath(QString("z%1.txt").arg(i,3,10,QChar('0'))),"row");
        FileBrowser browser;browser.setMode(FileBrowser::Mode::Tree);browser.resize(900,600);browser.show();QVERIFY(QTest::qWaitForWindowExposed(&browser));QVERIFY(browser.navigate(files.path()));browser.sort(0,Qt::AscendingOrder);
        auto *tree=qobject_cast<FileTree *>(browser.activeView());QVERIFY(tree);QTRY_COMPARE(tree->model()->rowCount(tree->rootIndex()),51);
        const auto index=tree->model()->index(0,0,tree->rootIndex());const auto point=tree->visualRect(index).center();
        QMouseEvent move(QEvent::MouseMove,QPointF(point),QPointF(tree->viewport()->mapToGlobal(point)),Qt::NoButton,Qt::NoButton,Qt::NoModifier);QApplication::sendEvent(tree->viewport(),&move);
        auto *panel=tree->viewport()->findChild<QWidget *>("fileRowCommands");QVERIFY(panel);const auto placement=FileDelegate::nameSlots(tree,index);
        QVERIFY2(!placement.expand.isEmpty(),qPrintable(QString("folder=%1 id=%2 hover=%3 textWidth=%4 panel=%5").arg(index.data(FileModel::FolderRole).toBool()).arg(index.data(FileModel::IdentityRole).toString(),tree->property("fileRowActionIdentity").toString()).arg(FileDelegate::nameTextRect(tree,index).width()).arg(panel->isVisible())));QVERIFY(!placement.open.intersects(placement.expand));QVERIFY(tree->visualRect(index).contains(panel->geometry()));
        QVERIFY(placement.expand.right()<placement.open.left());QPointer<QWidget> original=panel;
        auto *action=panel->findChild<QAction *>("rowToggleExpanded");QVERIFY(action);QVERIFY(!tree->isExpanded(index));action->trigger();QTRY_VERIFY(tree->isExpanded(index));
        QTRY_VERIFY(browser.localFiles()->isDirectoryLoaded(files.filePath("parent")));
        action->trigger();QVERIFY(!tree->isExpanded(index));QCoreApplication::processEvents();QVERIFY(original);QVERIFY(original->isVisible());
        QTest::mouseClick(tree->viewport(),Qt::LeftButton,{},point);QVERIFY(original);QVERIFY(original->isVisible());
        tree->verticalScrollBar()->setValue(tree->visualRect(index).height()*5);QCoreApplication::sendPostedEvents(nullptr,QEvent::DeferredDelete);
        const auto hovered=tree->property("filePointerIndex").value<QPersistentModelIndex>();
        QCOMPARE(QModelIndex(hovered),tree->indexAt(point).siblingAtColumn(0));QVERIFY(hovered!=index);QVERIFY(!original);
        QPointer<QWidget> retiring=tree->viewport()->findChild<QWidget *>("fileRowCommands");QVERIFY(retiring);browser.hide();QCoreApplication::sendPostedEvents(nullptr,QEvent::DeferredDelete);QVERIFY(!retiring);
    }
    void hoveredArchiveExtractionUsesTheSelectedArchiveBatch(){
        QTemporaryDir files;const auto first=files.filePath("first.zip"),second=files.filePath("second.7z"),text=files.filePath("ordinary.txt"),folder=files.filePath("folder.zip");
        for(const auto &path:{first,second,text})write(path,"fixture");QVERIFY(QDir().mkpath(folder));
        FileBrowser browser;browser.resize(1000,600);browser.show();QVERIFY(QTest::qWaitForWindowExposed(&browser));QVERIFY(browser.navigate(files.path()));
        QTRY_VERIFY(browser.settleRestoration());auto *view=browser.activeView();QTRY_COMPARE(view->model()->rowCount(view->rootIndex()),4);browser.selectIds({first,second,text,folder});
        const auto index=view->model()->match(view->model()->index(0,0,view->rootIndex()),FileModel::IdentityRole,first,1,Qt::MatchExactly).first();const auto point=view->visualRect(index).center();
        QMouseEvent move(QEvent::MouseMove,QPointF(point),QPointF(view->viewport()->mapToGlobal(point)),Qt::NoButton,Qt::NoButton,Qt::NoModifier);QApplication::sendEvent(view->viewport(),&move);
        auto *panel=view->viewport()->findChild<QWidget *>("fileRowCommands");QVERIFY(panel);auto *action=panel->findChild<QAction *>("rowExtractNamed");QVERIFY(action);
        QSignalSpy extracted(&browser,&FileBrowser::extractNamedRequested);action->trigger();QCOMPARE(extracted.count(),1);
        auto paths=extracted.first().first().toStringList();paths.sort();QStringList expected{first,second};expected.sort();QCOMPARE(paths,expected);QCOMPARE(browser.selectedIds().size(),4);
    }
    void expandedNestedDirectoriesWatchExternalChangesAndRetireHiddenWatches(){
        QTemporaryDir files;QVERIFY(QDir(files.path()).mkpath("Deep/Nested"));
        const auto deep=files.filePath("Deep"),nested=files.filePath("Deep/Nested");write(QDir(nested).filePath("before.txt"),"before");
        FileBrowser browser;browser.resize(900,500);browser.setMode(FileBrowser::Mode::Tree);browser.show();QVERIFY(QTest::qWaitForWindowExposed(&browser));QVERIFY(browser.navigate(files.path()));
        QTRY_VERIFY(browser.localFiles()->isDirectoryLoaded(files.path()));
        auto *tree=qobject_cast<QTreeView *>(browser.activeView());QVERIFY(tree);
        for(const auto &path:{deep,nested}){
            const auto matches=tree->model()->match(tree->model()->index(0,0,tree->rootIndex()),FileModel::IdentityRole,path,1,Qt::MatchExactly|Qt::MatchRecursive);QVERIFY(!matches.isEmpty());tree->setExpanded(matches.first(),true);QTRY_VERIFY(browser.localFiles()->isDirectoryLoaded(path));
        }
        auto *monitor=browser.localFiles()->findChild<DirectoryMonitor *>();QVERIFY(monitor);QVERIFY(monitor->paths().contains(nested));
        write(QDir(nested).filePath("after.txt"),"after");
        QTRY_COMPARE(browser.localFiles()->rowCount(browser.localFiles()->index(nested)),2);
        QVERIFY(QFile::remove(QDir(nested).filePath("before.txt")));QTRY_COMPARE(browser.localFiles()->rowCount(browser.localFiles()->index(nested)),1);
        const auto matches=tree->model()->match(tree->model()->index(0,0,tree->rootIndex()),FileModel::IdentityRole,deep,1,Qt::MatchExactly|Qt::MatchRecursive);QVERIFY(!matches.isEmpty());tree->setExpanded(matches.first(),false);
        QVERIFY(!monitor->paths().contains(nested));
    }
    void deletingExpandedDirectoryRetiresItsWatchWithoutReadFailure_data(){
        QTest::addColumn<int>("operation");
        QTest::newRow("owned-delete")<<0;QTest::newRow("external-delete")<<1;
        QTest::newRow("external-rename")<<2;QTest::newRow("external-move")<<3;
    }
    void deletingExpandedDirectoryRetiresItsWatchWithoutReadFailure(){
        QFETCH(int,operation);
        QTemporaryDir files;QVERIFY(QDir(files.path()).mkpath("Deep/Nested"));
        const auto deep=files.filePath("Deep"),nested=files.filePath("Deep/Nested");
        FileBrowser browser;browser.resize(900,500);browser.setMode(FileBrowser::Mode::Tree);browser.show();
        QVERIFY(QTest::qWaitForWindowExposed(&browser));QVERIFY(browser.navigate(files.path()));
        QTRY_VERIFY(browser.localFiles()->isDirectoryLoaded(files.path()));
        auto *tree=qobject_cast<QTreeView *>(browser.activeView());QVERIFY(tree);
        for(const auto &path:{deep,nested}){
            const auto matches=tree->model()->match(tree->model()->index(0,0,tree->rootIndex()),FileModel::IdentityRole,path,1,Qt::MatchExactly|Qt::MatchRecursive);
            QVERIFY(!matches.isEmpty());tree->setExpanded(matches.first(),true);QTRY_VERIFY(browser.localFiles()->isDirectoryLoaded(path));
        }
        QSignalSpy failures(browser.localFiles(),&FileDirectoryModel::directoryReadFailed);
        QSignalSpy completed(browser.localFiles(),&LocalFiles::operationFinished);
        QTemporaryDir destination;
        if(operation==0){browser.localFiles()->removePermanently({deep});QTRY_COMPARE_WITH_TIMEOUT(completed.size(),1,15000);QVERIFY(completed.first().first().toBool());}
        else if(operation==1)QVERIFY(QDir(deep).removeRecursively());
        else if(operation==2)QVERIFY(QDir().rename(deep,files.filePath("Renamed")));
        else QVERIFY(QDir().rename(deep,destination.filePath("Moved")));
        QTRY_VERIFY_WITH_TIMEOUT(!browser.localFiles()->index(deep).isValid(),15000);
        QTest::qWait(500);for(const auto &failure:failures)qWarning()<<"unexpected-directory-failure"<<failure;QCOMPARE(failures.size(),0);
        auto *monitor=browser.localFiles()->findChild<DirectoryMonitor *>();QVERIFY(monitor);
        QVERIFY(!monitor->paths().contains(deep));QVERIFY(!monitor->paths().contains(nested));
    }
    void largeFileDeletionReachesTheSharedOperationReceipt(){
        QTemporaryDir files;QVERIFY(files.isValid());const auto path=files.filePath("large-delete.bin");
        QFile file(path);QVERIFY(file.open(QIODevice::WriteOnly));const QByteArray block(1024*1024,'x');
        for(int i=0;i<220;++i)QCOMPARE(file.write(block),qint64(block.size()));
        file.close();QCOMPARE(QFileInfo(path).size(),qint64(220)*1024*1024);
        FileBrowser browser;browser.resize(900,500);browser.show();QVERIFY(QTest::qWaitForWindowExposed(&browser));
        QVERIFY(browser.navigate(files.path()));QTRY_VERIFY(browser.localFiles()->index(path).isValid());
        QSignalSpy finished(browser.localFiles(),&LocalFiles::operationFinished);QElapsedTimer elapsed;elapsed.start();
        browser.localFiles()->removePermanently({path});QTRY_COMPARE_WITH_TIMEOUT(finished.size(),1,60000);
        QVERIFY2(finished.first().first().toBool(),qPrintable(finished.first()[1].toString()));
        QVERIFY(!QFileInfo::exists(path));qInfo()<<"large-delete-admission-to-feedback-ms"<<elapsed.elapsed();
    }
    void largeFileDeleteFromTheConfirmedUserEntry(){
        QTemporaryDir files;QVERIFY(files.isValid());const auto path=files.filePath("large-entry.bin");
        QFile file(path);QVERIFY(file.open(QIODevice::WriteOnly));const QByteArray block(1024*1024,'x');
        for(int i=0;i<220;++i)QCOMPARE(file.write(block),qint64(block.size()));file.close();
        TemplateWindow window;window.resize(1100,700);window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));
        auto *page=window.findChild<FilesPage *>();QVERIFY(page);auto *browser=page->browser();QVERIFY(browser->navigate(files.path()));
        QTRY_VERIFY(browser->localFiles()->index(path).isValid());browser->selectIds({path});
        auto *remove=page->findChild<QAction *>("deleteAction");QVERIFY(remove&&remove->isEnabled());remove->trigger();
        auto *dialog=window.findChild<AppDialog *>("sharedDialogOverlay");QVERIFY(dialog);
        QSignalSpy finished(browser->localFiles(),&LocalFiles::operationFinished);QElapsedTimer elapsed;elapsed.start();
        dialog->findChild<QAbstractButton *>("dialogAcceptButton")->click();QTRY_COMPARE_WITH_TIMEOUT(finished.size(),1,60000);
        QVERIFY2(finished.first().first().toBool(),qPrintable(finished.first()[1].toString()));
        QVERIFY(!QFileInfo::exists(path));qInfo()<<"large-delete-confirm-to-feedback-ms"<<elapsed.elapsed();
    }
    void largeFileRecycleUsesTheSharedSystemOperation(){
#ifndef Q_OS_WIN
        QSKIP("Windows native recycle operation");
#else
        if(!FileOperations::recycleBinEnabled())QSKIP("Recycle bin disabled by system policy");
        QTemporaryDir files;QVERIFY(files.isValid());const auto path=files.filePath("large-recycle.bin");
        QFile file(path);QVERIFY(file.open(QIODevice::WriteOnly));const QByteArray block(1024*1024,'x');
        for(int i=0;i<220;++i)QCOMPARE(file.write(block),qint64(block.size()));file.close();
        FileBrowser browser;browser.resize(900,500);browser.show();QVERIFY(QTest::qWaitForWindowExposed(&browser));
        QVERIFY(browser.navigate(files.path()));QTRY_VERIFY(browser.localFiles()->index(path).isValid());
        QSignalSpy finished(browser.localFiles(),&LocalFiles::operationFinished);QElapsedTimer elapsed;elapsed.start();
        browser.localFiles()->moveToTrash({path});QTRY_COMPARE_WITH_TIMEOUT(finished.size(),1,60000);
        QVERIFY2(finished.first().first().toBool(),qPrintable(finished.first()[1].toString()));QVERIFY(!QFileInfo::exists(path));
        qInfo()<<"large-recycle-admission-to-feedback-ms"<<elapsed.elapsed();
        QVERIFY(browser.localFiles()->undoOperation());QTRY_COMPARE_WITH_TIMEOUT(finished.size(),2,60000);
        QVERIFY2(finished.last().first().toBool(),qPrintable(finished.last()[1].toString()));QVERIFY(QFileInfo::exists(path));
#endif
    }
    void defaultFileActivationRunsInTheIsolatedHelper(){
        QTemporaryDir files;const auto marker=files.filePath("opened.marker");
        const auto previous=qgetenv("CRF_OPEN_PROBE_MARKER");qputenv("CRF_OPEN_PROBE_MARKER",marker.toUtf8());
        const auto restore=qScopeGuard([&]{if(previous.isNull())qunsetenv("CRF_OPEN_PROBE_MARKER");else qputenv("CRF_OPEN_PROBE_MARKER",previous);});
        QString path=QString::fromUtf8(FRAME_OPEN_PROBE_PATH);
#ifndef Q_OS_WIN
        const auto data=files.filePath("data"),config=files.filePath("config");QVERIFY(QDir().mkpath(data+"/applications"));QVERIFY(QDir().mkpath(config));
        const auto oldData=qgetenv("XDG_DATA_HOME"),oldConfig=qgetenv("XDG_CONFIG_HOME");
        qputenv("XDG_DATA_HOME",data.toUtf8());qputenv("XDG_CONFIG_HOME",config.toUtf8());
        const auto restoreXdg=qScopeGuard([&]{if(oldData.isNull())qunsetenv("XDG_DATA_HOME");else qputenv("XDG_DATA_HOME",oldData);if(oldConfig.isNull())qunsetenv("XDG_CONFIG_HOME");else qputenv("XDG_CONFIG_HOME",oldConfig);});
        write(data+"/applications/crf-open-probe.desktop",("[Desktop Entry]\nType=Application\nName=CRF owned probe\nExec="+path+" %u\nTerminal=false\nMimeType=text/plain;\n").toUtf8());
        write(config+"/mimeapps.list","[Default Applications]\ntext/plain=crf-open-probe.desktop\n");
        path=files.filePath("document.txt");write(path,"owned document");
#endif
        bool done=false,success=false;
        FileShellCommands::openDefault(path,this,[&](bool result){success=result;done=true;});
        QVERIFY(!done);QTRY_VERIFY(done);QVERIFY(success);QTRY_VERIFY(QFileInfo::exists(marker));
        QFile receipt(marker);QVERIFY(receipt.open(QIODevice::ReadOnly));QCOMPARE(receipt.readAll(),QByteArray("opened"));
        done=false;success=true;
        FileShellCommands::openDefault(files.filePath("missing.txt"),this,[&](bool result){success=result;done=true;});
        QVERIFY(!done);QTRY_VERIFY(done);QVERIFY(!success);
    }
    void pendingOrFailedLocationsNeverInventVisibleFolderRows(){
        QTemporaryDir files;write(files.filePath("real.txt"),"real");
        std::function<void(QString)> finish;LocalFiles::DirectoryAdmission admission;
        admission.required=[](const QString &){return true;};
        admission.resolve=[&](const QString &,QObject *,std::function<void(QString)> callback){finish=std::move(callback);};
        LocalFiles model(nullptr,admission);
        model.setRootPath(files.path());QVERIFY(bool(finish));finish(files.path());QTRY_VERIFY(model.isDirectoryLoaded(files.path()));
        const auto missing=files.filePath("missing/nested");bool done=false;
        model.prepareLocation(missing,&model,[&](const QString &path){QVERIFY(path.isEmpty());done=true;});
        QVERIFY(model.index(missing).isValid());QVERIFY(!model.entryVisible(model.index(missing)));finish({});
        QVERIFY(done);QVERIFY(!model.index(missing).isValid());QCOMPARE(model.rowCount(model.index(files.path())),1);
    }
    void lateDirectoryFailureCannotResurrectARemovedBranch(){
        QTemporaryDir files;const auto child=files.filePath("Removed");QVERIFY(QDir().mkpath(child));
        std::function<void(QString)> finish;LocalFiles::DirectoryAdmission admission;
        admission.required=[&](const QString &path){return LocalFiles::pathIdentity(path)==LocalFiles::pathIdentity(child);};
        admission.resolve=[&](const QString &,QObject *,std::function<void(QString)> callback){finish=std::move(callback);};
        LocalFiles model(nullptr,admission);model.setRootPath(files.path());QTRY_VERIFY(model.isDirectoryLoaded(files.path()));QVERIFY(model.index(child).isValid());
        model.prepareLocation(child,&model);QVERIFY(bool(finish));QVERIFY(QDir().rmdir(child));
        model.reloadDirectory(files.path());QTRY_VERIFY(!model.index(child).isValid());
        QSignalSpy invalidated(&model,&LocalFiles::directoryInvalidated);finish({});
        QCOMPARE(invalidated.size(),1);QVERIFY(!model.index(child).isValid());QCOMPARE(model.rowCount(model.index(files.path())),0);
    }
    void closedDirectoryBranchesRetireMetadataWithoutReplacingActiveIdentities(){
        class Cache final:public FileDirectoryModel {
        public:using FileDirectoryModel::applyDirectory;using FileDirectoryModel::retainDirectories;
            void requestDirectory(const QString &path)override{markDirectoryPending(path);}
        } cache;
#ifdef Q_OS_WIN
        const QString path="Q:/retention-test";
#else
        const QString path="/retention-test";
#endif
        cache.setRootPath(path);QVERIFY(cache.applyDirectory(path,{{"ok",true},{"entries",QVariantList{QVariantMap{{"name","A"},{"folder",true}},QVariantMap{{"name","B"},{"folder",true}}}}}));
        QVariantList children;for(int i=0;i<10000;++i)children.append(QVariantMap{{"name",QString("file-%1.txt").arg(i)},{"folder",false}});
        const auto a=QDir(path).filePath("A"),b=QDir(path).filePath("B");
        QVERIFY(cache.applyDirectory(a,{{"ok",true},{"entries",children}}));QVERIFY(cache.applyDirectory(b,{{"ok",true},{"entries",children}}));
        QPersistentModelIndex retired=cache.index(QDir(a).filePath("file-9999.txt")),retained=cache.index(QDir(b).filePath("file-9999.txt"));
        cache.retainDirectories({path,b});QCOMPARE(cache.rowCount(cache.index(a)),0);QVERIFY(!cache.directoryLoadedFromCache(a));QVERIFY(!retired.isValid());QVERIFY(retained.isValid());QCOMPARE(cache.rowCount(cache.index(b)),10000);
        cache.retainDirectories({b});QVERIFY(!cache.index(a).isValid());QVERIFY(retained.isValid());QVERIFY(cache.directoryLoadedFromCache(b));
    }
    void directoryReceiptsRejectMalformedRowsAndRetireChangedKinds(){
        class Cache final:public FileDirectoryModel {
        public:using FileDirectoryModel::applyDirectory;using FileDirectoryModel::renameCachedEntry;
            void requestDirectory(const QString &path)override{markDirectoryPending(path);}
        } cache;
#ifdef Q_OS_WIN
        const QString path="Q:/cache-model-test";
#else
        const QString path="/cache-model-test";
#endif
        const auto root=cache.setRootPath(path);QVERIFY(root.isValid());
        const QVariantMap folder{{"name","Folder"},{"folder",true}};
        QVERIFY(cache.applyDirectory(path,{{"ok",true},{"entries",QVariantList{folder}}}));
        const auto child=QDir(path).filePath("Folder");
        QVERIFY(cache.applyDirectory(child,{{"ok",true},{"entries",QVariantList{QVariantMap{{"name","nested.txt"},{"folder",false}}}}}));
        QPersistentModelIndex retained=cache.index(child),nested=cache.index(QDir(child).filePath("nested.txt"));
        QVERIFY(!cache.applyDirectory(path,{{"ok",true},{"entries",QVariantList{QVariantMap{{"name","../escaped"},{"folder",false}}}}}));
        QVERIFY(retained.isValid());QVERIFY(nested.isValid());QCOMPARE(cache.rowCount(root),1);
        QVERIFY(cache.applyDirectory(path,{{"ok",true},{"entries",QVariantList{QVariantMap{{"name","Folder"},{"folder",false}}}}}));
        QVERIFY(retained.isValid());QVERIFY(!nested.isValid());QVERIFY(!cache.isDir(retained));QVERIFY(!cache.hasChildren(retained));
        const auto renamed=QDir(path).filePath("Renamed.txt");QVERIFY(cache.renameCachedEntry(child,renamed));
        QCOMPARE(cache.filePath(retained),renamed);QCOMPARE(cache.fileName(retained),QString("Renamed.txt"));
        QVERIFY(!cache.index(child).isValid());
    }
    void accessibilityBindingsExistOnlyWhileTheNativeServiceIsActive(){
        const bool wasActive=QAccessible::isActive();QAccessible::setActive(false);
        const auto restoreAccessibility=qScopeGuard([wasActive]{QAccessible::setActive(wasActive);});
        QStandardItemModel first,second;first.appendRow(new QStandardItem("First"));second.appendRow(new QStandardItem("Second"));
        MenuList list;list.setModel(&first);
        const auto count=[&]{return list.findChildren<QObject *>("itemViewAccessibility",Qt::FindDirectChildrenOnly).size();};
        QCOMPARE(count(),0);
        QAccessible::setActive(true);
#ifdef Q_OS_LINUX
        if(!QAccessible::isActive())QSKIP("This SDK/session has no active native accessibility bridge; inactive binding absence was checked");
#endif
        QVERIFY(QAccessible::isActive());QCOMPARE(count(),1);
        list.setModel(&second);QCOMPARE(count(),1);
        QAccessible::setActive(false);QCOMPARE(count(),0);
        QAccessible::setActive(true);QCOMPARE(count(),1);
    }
    void treeAccessibilityNavigationRemainsAcyclicAcrossHierarchyChanges(){
        const bool wasActive=QAccessible::isActive();QAccessible::setActive(true);
        const auto restoreAccessibility=qScopeGuard([wasActive]{QAccessible::setActive(wasActive);});
#ifdef Q_OS_LINUX
        if(!QAccessible::isActive())QSKIP("This SDK/session has no active native accessibility bridge; Windows topology coverage is separate");
#endif
        QVERIFY(QAccessible::isActive());
        QStandardItemModel source;source.setColumnCount(4);
        for(int group=0;group<6;++group){
            auto *parent=new QStandardItem(QString("Group %1").arg(group));source.appendRow(parent);parent->setColumnCount(4);
            for(int row=0;row<20;++row){
                auto *child=new QStandardItem(QString("Item %1").arg(row));parent->appendRow(child);
                if(row%5==0){child->setColumnCount(4);child->appendRow(new QStandardItem("Nested"));}
            }
        }
        FileViewFilter projection;projection.setSourceModel(&source);
        FileTree view(&projection);view.resize(650,400);view.show();QVERIFY(QTest::qWaitForWindowExposed(&view));
        auto *accessible=QAccessible::queryAccessibleInterface(&view);QVERIFY(accessible);
        for(int cycle=0;cycle<4;++cycle){
            view.expandAll();view.doItemsLayout();
            for(int row=0;row<projection.rowCount();++row){
                const auto parent=projection.index(row,0);const auto child=projection.index(3,0,parent);
                view.selectionModel()->select(child,QItemSelectionModel::Select|QItemSelectionModel::Rows);
            }
            for(int child=0;child<accessible->childCount();++child)QVERIFY(accessible->child(child));
            if(cycle%2)view.collapseAll();else projection.sort(0,Qt::DescendingOrder);
            view.doItemsLayout();
            for(int slot=0;slot<accessible->childCount();++slot){
                auto *child=accessible->child(slot);QVERIFY(child);
                QCOMPARE(accessible->indexOfChild(child),slot);
            }
        }
    }
    void mediaTypeFiltersShareTheClassifierAcrossModes_data(){ownedOperationsReachEveryIndependentWindowWithoutAWatcher_data();}
    void mediaTypeFiltersShareTheClassifierAcrossModes(){
        QFETCH(int,mode);QTemporaryDir files;
        for(const auto &name:QStringList{"notes.txt","README.md","bundle.tar.gz","report.pdf","program.exe"})QVERIFY(FileTypes::definitelyNotMedia(name));
        for(const auto &name:QStringList{"movie.MP4","clip.MKV"}){QVERIFY(!FileTypes::definitelyNotMedia(name));QVERIFY(FileTypes::knownVideoName(name));}
        for(const auto &name:QStringList{"photo.PNG","picture.JPEG"}){QVERIFY(!FileTypes::definitelyNotMedia(name));QVERIFY(FileTypes::knownImageName(name));}
        for(const auto &name:QStringList{"movie.MP4","clip.MKV","photo.PNG","picture.JPEG","backup.RAR","bundle.tar.gz","audio.mp3","track.FLAC","notes.txt"})write(files.filePath(name),{});
        QVERIFY(QDir(files.path()).mkdir("folder.mp4"));
        FileBrowser browser;browser.setMode(FileBrowser::Mode(mode));QTRY_VERIFY(browser.settleRestoration());browser.resize(700,450);browser.show();QVERIFY(QTest::qWaitForWindowExposed(&browser));QVERIFY(browser.navigate(files.path()));
        QTRY_VERIFY(browser.settleRestoration());auto *view=browser.activeView();QTRY_COMPARE(view->model()->rowCount(view->rootIndex()),10);
        for(int type:{FileTypes::Videos,FileTypes::Audio,FileTypes::Images,FileTypes::Archives}){
            QVERIFY(browser.setConstraints(type,{},{}));QTRY_VERIFY(browser.settleRestoration());QTRY_COMPARE(browser.activeView()->model()->rowCount(browser.activeView()->rootIndex()),2);view=browser.activeView();
            for(int row=0;row<2;++row){const auto item=view->model()->index(row,view->property("fileNameColumn").toInt(),view->rootIndex());QVERIFY(!item.data(FileModel::FolderRole).toBool());QVERIFY(FileTypes::accepts(type,item.data().toString(),false));}
            const auto retained=browser.retirementState();QCOMPARE(retained.filterType,type);browser.restoreState(retained);QTRY_VERIFY(browser.settleRestoration());QTRY_COMPARE(browser.activeView()->model()->rowCount(browser.activeView()->rootIndex()),2);view=browser.activeView();
        }
        QVERIFY(!browser.setConstraints(FileTypes::Count,{},{}));QVERIFY(browser.setConstraints(FileTypes::All,{},{}));QTRY_COMPARE(browser.activeView()->model()->rowCount(browser.activeView()->rootIndex()),10);
    }
    void committedItemsRevealBeforeTwoLazyAttentionCycles_data(){ownedOperationsReachEveryIndependentWindowWithoutAWatcher_data();}
    void committedItemsRevealBeforeTwoLazyAttentionCycles(){
        QFETCH(int,mode);QTemporaryDir files;
        for(int i=0;i<100;++i)QVERIFY(QDir(files.path()).mkdir(name(i)));
        FileBrowser browser;browser.setMode(FileBrowser::Mode(mode));QTRY_VERIFY(browser.settleRestoration());browser.resize(650,400);browser.show();QVERIFY(QTest::qWaitForWindowExposed(&browser));QVERIFY(browser.navigate(files.path()));
        QTRY_VERIFY(browser.settleRestoration());auto *view=browser.activeView();QTRY_COMPARE(view->model()->rowCount(view->rootIndex()),100);
        QVERIFY(!view->viewport()->findChild<QObject *>("itemAttention"));
        const auto target=view->model()->index(95,0,view->rootIndex());const auto identity=target.data(FileModel::IdentityRole).toString();
        QVERIFY(!view->visualRect(target).intersects(view->viewport()->rect()));
        QSignalSpy moves(view->verticalScrollBar(),&QScrollBar::valueChanged);
        bool presented=false;QVERIFY(browser.revealChangedItems({identity},[&]{presented=true;}));QTRY_VERIFY(presented);
        auto *owner=view->viewport()->findChild<QObject *>("itemAttention");QVERIFY(owner);QPointer<QObject> retired=owner;
        auto *motion=owner->findChild<QVariantAnimation *>();QVERIFY(motion);QCOMPARE(motion->duration(),1000);QCOMPARE(motion->loopCount(),2);
        QSignalSpy loops(motion,&QVariantAnimation::currentLoopChanged);QTRY_VERIFY(ItemAttention::opacity(view,target)>0.);
        QVERIFY(view->visualRect(target).intersects(view->viewport()->rect()));
        QVERIFY(moves.size()>1);
        motion->setCurrentTime(500);
        QImage actual(240,50,QImage::Format_ARGB32_Premultiplied),expected(actual.size(),actual.format());actual.fill(Qt::transparent);expected.fill(Qt::transparent);
        {QPainter painter(&actual);ItemAttention::paint(painter,view,target,QRectF(0,0,240,50));}
        {QPainter painter(&expected);PixelPaint::menuRow(painter,QRectF(0,0,240,50),true,false);}
        QCOMPARE(actual,expected);
        const auto rect=view->visualRect(target);auto *bar=view->verticalScrollBar();
        if(bar->value()>bar->minimum()&&bar->value()<bar->maximum())QVERIFY(qAbs(rect.center().y()-view->viewport()->rect().center().y())<=rect.height());
        QTRY_COMPARE(loops.size(),1);QTRY_VERIFY(retired.isNull());QCOMPARE(ItemAttention::opacity(view,target),0.);
        ItemAttention::reveal(view,{target});QPointer<QObject> hidden=view->viewport()->findChild<QObject *>("itemAttention");QVERIFY(hidden);browser.hide();QTRY_VERIFY(hidden.isNull());
        browser.show();QVERIFY(QTest::qWaitForWindowExposed(&browser));ItemAttention::reveal(view,{target});ItemAttention::reveal(view,{target});
        QCoreApplication::sendPostedEvents(nullptr,QEvent::DeferredDelete);QCOMPARE(view->viewport()->findChildren<QObject *>("itemAttention").size(),1);
    }
    void networkNamespaceVisibilityDoesNotInheritBackingRootAttributes(){
#ifdef Q_OS_WIN
        for(const auto &parent:QStringList{"//server","//server/","\\\\server"}){
            for(const auto &name:QStringList{"disk","disk two",QString::fromUtf16(u"\u5171\u4eab")})
                for(bool hidden:{false,true})QVERIFY(LocalFiles::entryVisible(parent,name,true,hidden));
            QVERIFY(!LocalFiles::entryVisible(parent,"private$",true,false));
            QVERIFY(!LocalFiles::entryVisible(parent,"IPC$",false,false));
        }
#endif
        QVERIFY(LocalFiles::entryVisible("/ordinary/parent","hidden",true,true));
        QVERIFY(LocalFiles::entryVisible("//server/share","hidden",true,true));
        for(bool folder:{false,true})for(bool hiddenAttribute:{false,true}){
            QVERIFY(LocalFiles::entryVisible("/ordinary/parent",".entry",folder,hiddenAttribute));
            QVERIFY(LocalFiles::entryVisible("//server/share",".entry",folder,hiddenAttribute));
        }
        QStandardItemModel source;source.setProperty("fileNameColumn",0);
        auto *root=new QStandardItem("Server");root->setData("//server",FileModel::IdentityRole);root->setData(true,FileModel::EntryVisibleRole);source.appendRow(root);
        for(int i=0;i<4;++i){auto *item=new QStandardItem(QString("Share%1").arg(i));item->setData(true,FileModel::EntryVisibleRole);item->setData(true,FileModel::FolderRole);root->appendRow(item);}
        auto *hidden=new QStandardItem("Hidden branch");hidden->setData(false,FileModel::EntryVisibleRole);root->child(0)->appendRow(hidden);
        auto *needle=new QStandardItem("needle");needle->setData(true,FileModel::EntryVisibleRole);hidden->appendRow(needle);
        FileViewFilter projection;projection.setSourceModel(&source);auto server=projection.mapFromSource(root->index());QCOMPARE(projection.rowCount(server),4);
        QVERIFY(projection.setQuery("needle",false));QCOMPARE(projection.rowCount(),0);
        QVERIFY(projection.setQuery({},false));QCOMPARE(projection.rowCount(projection.mapFromSource(root->index())),4);
    }
    void ordinaryHiddenContentIsVisibleAcrossModesAndSnapshots_data(){ownedOperationsReachEveryIndependentWindowWithoutAWatcher_data();}
    void ordinaryHiddenContentIsVisibleAcrossModesAndSnapshots(){
        QFETCH(int,mode);QTemporaryDir directory;QVERIFY(directory.isValid());QDir root(directory.path());QVERIFY(root.mkdir("public"));
        const auto hidden=root.filePath(".hidden");QVERIFY(QDir().mkpath(hidden));write(QDir(hidden).filePath("needle.txt"),"hidden child");
        const auto hiddenFile=root.filePath(".hidden-file");write(hiddenFile,"hidden file");
#ifdef Q_OS_WIN
        QVERIFY(SetFileAttributesW(reinterpret_cast<LPCWSTR>(QDir::toNativeSeparators(hidden).utf16()),FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_HIDDEN|FILE_ATTRIBUTE_SYSTEM));
        QVERIFY(SetFileAttributesW(reinterpret_cast<LPCWSTR>(QDir::toNativeSeparators(hiddenFile).utf16()),FILE_ATTRIBUTE_HIDDEN|FILE_ATTRIBUTE_SYSTEM));
#endif
        FileBrowser browser;browser.resize(850,620);browser.setMode(FileBrowser::Mode(mode));QTRY_VERIFY(browser.settleRestoration());browser.show();QVERIFY(QTest::qWaitForWindowExposed(&browser));QVERIFY(browser.navigate(root.path()));
        auto *native=browser.localFiles();QTRY_VERIFY(native->isDirectoryLoaded(root.path()));QTRY_VERIFY(browser.settleRestoration());auto *view=browser.activeView();QTRY_COMPARE(view->model()->rowCount(view->rootIndex()),3);
        const auto entry=native->index(hidden);QVERIFY(entry.isValid());QVERIFY(entry.data(FileModel::EntryVisibleRole).toBool());native->fetchMore(entry);QTRY_VERIFY(native->isDirectoryLoaded(hidden));
        QCOMPARE(view->model()->rowCount(view->rootIndex()),3);
        const auto rows=LocalFileSnapshot::capture(native,root.path(),{});QVERIFY(rows);LocalFileSnapshot snapshot(rows,native,nullptr);QVERIFY(snapshot.indexForPath(hidden).isValid());
        QVERIFY(snapshot.indexForPath(hiddenFile).isValid());
        QVERIFY(browser.navigate(hidden));QTRY_COMPARE(view->model()->rowCount(view->rootIndex()),1);
        QTRY_VERIFY(view->model()->index(0,0,view->rootIndex()).data(FileModel::IdentityRole).toString().endsWith("/needle.txt"));
        QVERIFY(browser.navigate(root.path()));QTRY_COMPARE(view->model()->rowCount(view->rootIndex()),3);
        const auto retained=browser.state();browser.restoreState(retained);QTRY_VERIFY(browser.settleRestoration());view=browser.activeView();QCOMPARE(view->model()->rowCount(view->rootIndex()),3);
    }
    void initTestCase(){QVERIFY(RuntimePaths::initialize(m_settings.path(),false));}
    void ownedOperationsReachEveryIndependentWindowWithoutAWatcher_data(){
        QTest::addColumn<int>("mode");for(int mode=0;mode<3;++mode)QTest::newRow(qPrintable(QString::number(mode)))<<mode;
    }
    void externalContentWritesRefreshSizeAndModifiedTimeWithoutReset_data(){ownedOperationsReachEveryIndependentWindowWithoutAWatcher_data();}
    void externalContentWritesRefreshSizeAndModifiedTimeWithoutReset(){
        QFETCH(int,mode);QTemporaryDir directory;const auto path=directory.filePath("README.md");write(path,"old");
        const auto now=QDateTime::fromSecsSinceEpoch(QDateTime::currentSecsSinceEpoch(),QTimeZone::UTC);
        {QFile file(path);QVERIFY(file.open(QIODevice::ReadWrite));QVERIFY(file.setFileTime(now.addDays(-2),QFileDevice::FileModificationTime));}
        FileBrowser browser;browser.setMode(FileBrowser::Mode(mode));QTRY_VERIFY(browser.settleRestoration());browser.resize(800,550);browser.show();QVERIFY(QTest::qWaitForWindowExposed(&browser));QVERIFY(browser.navigate(directory.path()));
        QTRY_VERIFY(browser.settleRestoration());auto *local=browser.localFiles();QTRY_VERIFY(local->isDirectoryLoaded(directory.path()));
        QTRY_VERIFY(local->findChild<DirectoryMonitor *>());auto *monitor=local->findChild<DirectoryMonitor *>();const auto watched=monitor->paths();QVERIFY(!watched.isEmpty());
        QSignalSpy ready(monitor,&DirectoryMonitor::settled);monitor->setPaths({});monitor->setPaths(watched);QTRY_VERIFY(!ready.isEmpty());
        const QPersistentModelIndex item(local->index(path));QVERIFY(item.isValid());browser.selectIds({path});QTRY_COMPARE(browser.selectedIds(),QStringList({path}));
        QTRY_COMPARE(item.data(FileModel::ModifiedTimeRole).toDateTime().toSecsSinceEpoch(),now.addDays(-2).toSecsSinceEpoch());
        QSignalSpy resets(local,&QAbstractItemModel::modelReset),changed(local,&QAbstractItemModel::dataChanged);
        const QByteArray contents("updated content with a different size");
        {QFile file(path);QVERIFY(file.open(QIODevice::WriteOnly|QIODevice::Truncate));QCOMPARE(file.write(contents),contents.size());QVERIFY(file.flush());QVERIFY(file.setFileTime(now,QFileDevice::FileModificationTime));}
        QTRY_COMPARE_WITH_TIMEOUT(item.data(FileModel::BytesRole).toLongLong(),qint64(contents.size()),10000);
        QTRY_COMPARE_WITH_TIMEOUT(item.data(FileModel::ModifiedTimeRole).toDateTime().toSecsSinceEpoch(),now.toSecsSinceEpoch(),10000);
        QVERIFY(!changed.isEmpty());QCOMPARE(resets.size(),0);QVERIFY(item.isValid());QCOMPARE(browser.selectedIds(),QStringList({path}));
    }
    void ownedOperationsReachEveryIndependentWindowWithoutAWatcher(){
        QFETCH(int,mode);QTemporaryDir source,destination;write(source.filePath("copied.txt"),"copy");write(source.filePath("moved.txt"),"move");write(destination.filePath("sentinel.txt"),"keep selection");
        auto *operations=FileOperations::instance();QTRY_COMPARE(operations->pendingCount(),0);QVERIFY(operations->clearHistory());
        FileBrowser origin,target,observer;FileBrowser *browsers[]{&origin,&target,&observer};
        for(int i=0;i<3;++i){auto *browser=browsers[i];browser->setMode(FileBrowser::Mode(mode));browser->localFiles()->setWatchingEnabled(false);browser->resize(650,400);browser->show();QVERIFY(QTest::qWaitForWindowExposed(browser));QVERIFY(browser->navigate(i?destination.path():source.path()));}
        const auto rows=[](FileBrowser &browser){return browser.activeView()->model()->rowCount(browser.activeView()->rootIndex());};
        for(auto *browser:browsers)QTRY_VERIFY(browser->localFiles()->isDirectoryLoaded(browser->directory()));
        QTRY_COMPARE(rows(origin),2);QTRY_COMPARE(rows(target),1);QTRY_COMPARE(rows(observer),1);
        QSignalSpy targetResets(target.activeView()->model(),&QAbstractItemModel::modelReset),observerResets(observer.activeView()->model(),&QAbstractItemModel::modelReset);
        const QPersistentModelIndex sentinel(observer.localFiles()->index(destination.filePath("sentinel.txt")));
        target.selectIds({destination.filePath("sentinel.txt")});observer.selectIds({destination.filePath("sentinel.txt")});
        QSignalSpy originReloads(origin.localFiles(),&LocalFiles::directoryReloaded),observerReloads(observer.localFiles(),&LocalFiles::directoryReloaded);
        QMimeData mime;mime.setUrls({QUrl::fromLocalFile(source.filePath("copied.txt"))});QSignalSpy completed(operations,&FileOperations::finished);
        int visibleAtSuccess=-1;connect(target.localFiles(),&LocalFiles::operationFinished,&target,[&](bool ok,const QString &){if(ok)visibleAtSuccess=rows(target);});
        QVERIFY(target.localFiles()->dropMimeData(&mime,Qt::CopyAction,-1,-1,target.localFiles()->index(destination.path())));
        QTRY_COMPARE(completed.size(),1);QVERIFY(completed.last()[1].toBool());
        QTRY_COMPARE_WITH_TIMEOUT(rows(target),2,3000);QTRY_COMPARE_WITH_TIMEOUT(rows(observer),2,3000);
        // Native completion owns feedback; watcherless directory reconciliation
        // is allowed to finish afterward and must not delay the Toast receipt.
        QTRY_VERIFY(visibleAtSuccess==1||visibleAtSuccess==2);
        QCOMPARE(originReloads.size(),0);for(const auto &receipt:observerReloads)QCOMPARE(receipt[2].toInt(),0);
        QVERIFY(target.localFiles()->setData(target.localFiles()->index(destination.filePath("copied.txt")),"renamed.txt"));
        const auto renamed=[&]{auto *view=observer.activeView();return !view->model()->match(view->model()->index(0,0,view->rootIndex()),FileModel::IdentityRole,destination.filePath("renamed.txt"),1,Qt::MatchExactly).isEmpty();};QTRY_VERIFY(renamed());
        QVERIFY(operations->transfer({source.filePath("moved.txt")},destination.path(),false));QTRY_COMPARE(completed.size(),2);
        QTRY_COMPARE(rows(origin),1);QTRY_COMPARE(rows(target),3);QTRY_COMPARE(rows(observer),3);
        // Native transfer fixtures disable the session-wide Shell undo stack.
        // Exercise the reverse public transfer rather than inventing app undo.
        QVERIFY(operations->transfer({destination.filePath("moved.txt")},source.path(),false));QTRY_COMPARE(completed.size(),3);QTRY_COMPARE(rows(origin),2);QTRY_COMPARE(rows(observer),2);
        QVERIFY(operations->transfer({source.filePath("moved.txt")},destination.path(),false));QTRY_COMPARE(completed.size(),4);QTRY_COMPARE(rows(origin),1);QTRY_COMPARE(rows(observer),3);
        for(auto *browser:{&target,&observer})QCOMPARE(browser->selectedIds(),QStringList({destination.filePath("sentinel.txt")}));
        QVERIFY(operations->create(FileCreation::defaults().first(),destination.path(),"Created folder"));QTRY_COMPARE(completed.size(),5);QTRY_COMPARE(rows(target),4);QTRY_COMPARE(rows(observer),4);
        QCOMPARE(targetResets.count(),0);QCOMPARE(observerResets.count(),0);QVERIFY(sentinel.isValid());
        QVERIFY(observer.navigate(destination.filePath("Created folder")));QTRY_VERIFY(observer.localFiles()->isDirectoryLoaded(observer.directory()));
        QVERIFY(operations->removePermanently({destination.filePath("Created folder")}));QTRY_COMPARE(completed.size(),6);QTRY_COMPARE(rows(target),3);
        QCOMPARE(LocalFiles::pathIdentity(observer.directory()),LocalFiles::pathIdentity(destination.filePath("Created folder")));
        QVERIFY(operations->clearHistory());QTRY_COMPARE(operations->historyCleanupCount(),0);
        QCOMPARE(targetResets.count(),0);QCOMPARE(observerResets.count(),0);
    }
    void archiveOperationReceiptsReachWatcherlessViews_data(){ownedOperationsReachEveryIndependentWindowWithoutAWatcher_data();}
    void archiveOperationReceiptsReachWatcherlessViews(){
        QFETCH(int,mode);QTemporaryDir source,destination;write(source.filePath("payload.txt"),"archive payload");QVERIFY(QDir(destination.path()).mkdir("output"));
        FileBrowser root,nested;for(auto *browser:{&root,&nested}){browser->setMode(FileBrowser::Mode(mode));browser->localFiles()->setWatchingEnabled(false);browser->resize(650,400);browser->show();QVERIFY(QTest::qWaitForWindowExposed(browser));}
        QVERIFY(root.navigate(destination.path()));QVERIFY(nested.navigate(destination.filePath("output")));
        const auto rows=[](FileBrowser &browser){return browser.activeView()->model()->rowCount(browser.activeView()->rootIndex());};
        QTRY_VERIFY(root.localFiles()->isDirectoryLoaded(root.directory()));QTRY_VERIFY(nested.localFiles()->isDirectoryLoaded(nested.directory()));QTRY_COMPARE(rows(root),1);QTRY_COMPARE(rows(nested),0);
        QSignalSpy rootResets(root.activeView()->model(),&QAbstractItemModel::modelReset),nestedResets(nested.activeView()->model(),&QAbstractItemModel::modelReset);
        auto *operations=FileOperations::instance();QSignalSpy completed(operations,&FileOperations::archiveFinished);
        FileArchive::Request create;create.operation=FileArchive::Operation::CreateZip;create.sources={source.filePath("payload.txt")};create.destination=destination.filePath("bundle.zip");QVERIFY(operations->archive(create));
        QTRY_COMPARE(completed.size(),1);const auto created=completed.last()[1].value<FileArchive::Result>();QCOMPARE(created.status,FileArchive::Status::Success);QCOMPARE(created.outputPaths,QStringList{create.destination});QTRY_COMPARE(rows(root),2);
        bool createdVisible=false;QVERIFY(root.revealChangedItems(created.outputPaths,[&]{createdVisible=rows(root)==2;}));QTRY_VERIFY(createdVisible);
        QTRY_VERIFY(root.activeView()->property("itemAttentionOwner").value<QObject *>());
        FileArchive::Request extract;extract.operation=FileArchive::Operation::Extract;extract.sources={create.destination};extract.destination=destination.filePath("output");QVERIFY(operations->archive(extract));
        QTRY_COMPARE(completed.size(),2);const auto result=completed.last()[1].value<FileArchive::Result>();QCOMPARE(result.status,FileArchive::Status::Success);QVERIFY(result.changedDirectories.contains(extract.destination));
        QCOMPARE(result.outputPaths,QStringList{QDir(extract.destination).filePath("payload.txt")});
        bool visibleAtPresentation=false;QVERIFY(nested.revealChangedItems(result.outputPaths,[&]{visibleAtPresentation=rows(nested)==1;}));QTRY_VERIFY(visibleAtPresentation);QTRY_COMPARE(rows(nested),1);
        QCOMPARE(rootResets.count(),0);QCOMPARE(nestedResets.count(),0);
    }
    void wheelThenMoveDropPreservesTheScrolledViewport_data(){
        QTest::addColumn<int>("mode");for(int mode=0;mode<3;++mode)QTest::newRow(qPrintable(QString::number(mode)))<<mode;
    }
    void wheelThenMoveDropPreservesTheScrolledViewport(){
        QFETCH(int,mode);QTemporaryDir files;for(int i=0;i<120;++i)QVERIFY(QDir(files.path()).mkdir(name(i)));
        const auto source=files.filePath("000-source.txt"),target=files.filePath(name(90));write(source,"move");
        FileBrowser browser;browser.setMode(FileBrowser::Mode(mode));QTRY_VERIFY(browser.settleRestoration());browser.resize(1050,700);browser.show();QVERIFY(QTest::qWaitForWindowExposed(&browser));QVERIFY(browser.navigate(files.path()));
        auto *view=browser.activeView();QTRY_VERIFY(browser.localFiles()->isDirectoryLoaded(files.path()));QTRY_COMPARE(view->model()->rowCount(view->rootIndex()),121);
        QVERIFY(!view->viewport()->grab().isNull());browser.selectIds({source});
        const auto found=view->model()->match(view->model()->index(0,0,view->rootIndex()),FileModel::IdentityRole,target,1,Qt::MatchExactly);QVERIFY(!found.isEmpty());const QPersistentModelIndex destination=found.first();
        view->scrollTo(destination,QAbstractItemView::PositionAtCenter);QCoreApplication::processEvents();
        QMimeData mime;mime.setUrls({QUrl::fromLocalFile(source)});auto point=view->visualRect(destination).center();
        QDragEnterEvent enter(point,Qt::MoveAction,&mime,Qt::LeftButton,Qt::NoModifier);QApplication::sendEvent(view->viewport(),&enter);QVERIFY(enter.isAccepted());
        QWheelEvent wheel(point,view->viewport()->mapToGlobal(point),QPoint(),QPoint(0,-120),Qt::LeftButton,Qt::NoModifier,Qt::NoScrollPhase,false);QApplication::sendEvent(view->viewport(),&wheel);QVERIFY(wheel.isAccepted());
        point=view->visualRect(destination).center();QDragMoveEvent move(point,Qt::MoveAction,&mime,Qt::LeftButton,Qt::NoModifier);QApplication::sendEvent(view->viewport(),&move);QVERIFY(move.isAccepted());
        const auto anchor=browser.state();QVERIFY(!anchor.scrollIdentity.isEmpty());
        QDropEvent drop(point,Qt::MoveAction,&mime,Qt::LeftButton,Qt::NoModifier);QApplication::sendEvent(view->viewport(),&drop);QVERIFY(drop.isAccepted());QVERIFY(!SmoothScroll::dragActive(view));
        QTRY_VERIFY(QFileInfo::exists(QDir(target).filePath("000-source.txt")));QTRY_VERIFY(!QFileInfo::exists(source));QTRY_COMPARE(view->model()->rowCount(view->rootIndex()),120);QCoreApplication::processEvents();
        const auto kept=view->model()->match(view->model()->index(0,0,view->rootIndex()),FileModel::IdentityRole,anchor.scrollIdentity,1,Qt::MatchExactly);QVERIFY(!kept.isEmpty());
        const int tolerance=mode==2?view->visualRect(kept.first()).height():2;
        QVERIFY2(qAbs(view->visualRect(kept.first()).top()-anchor.scrollOffset)<=tolerance,"A drop must not scroll back to the former selected source or an unrelated row");
    }
    void mutator(){
        const auto path=qEnvironmentVariable("FRAME_SYNC_DIRECTORY");if(path.isEmpty())QSKIP("Owned external mutation child only");
        const QFileInfo info(path),base(info.absolutePath());
        QVERIFY(!info.isSymLink());QVERIFY(info.isDir());QCOMPARE(info.fileName(),QString("data"));
        QVERIFY(base.fileName().startsWith("CRF-filesystem-sync-"));QCOMPARE(base.absolutePath(),QFileInfo(QDir::tempPath()).canonicalFilePath());
        QFile marker(QDir(base.absoluteFilePath()).filePath(".fixture-owner"));QVERIFY(marker.open(QIODevice::ReadOnly));QCOMPARE(marker.readAll(),qgetenv("FRAME_SYNC_TOKEN"));
        const int delay=qEnvironmentVariableIntValue("FRAME_SYNC_DELAY");
        for(int i=0;i<60;++i){
            const auto target=QDir(path).filePath(name(i));QCOMPARE(QFileInfo(target).absolutePath(),path);QVERIFY(QDir(target).removeRecursively());
            if(delay)QThread::msleep(delay);
        }
        if(qEnvironmentVariableIsSet("FRAME_SYNC_RECREATE")){
            for(int i=0;i<60;++i){const auto folder=QDir(path).filePath(name(i)+"/Replacement");QVERIFY(QDir().mkpath(folder));write(QDir(folder).filePath("new.txt"),"new");}
        }
        if(qEnvironmentVariableIsSet("FRAME_SYNC_REMOVE_ROOT"))QVERIFY(QDir(path).removeRecursively());
    }
    void externalChangesRetireEveryVisibleRowAndItsMetadata_data(){
        QTest::addColumn<int>("mode");QTest::addColumn<int>("delay");QTest::addColumn<int>("mutation");
        for(auto mode:{FileBrowser::Mode::Details,FileBrowser::Mode::Tree,FileBrowser::Mode::Tiles})for(int delay:{0,15})for(int mutation:{0,1,2})
            QTest::newRow(qPrintable(QString("%1-%2-%3").arg(int(mode)).arg(delay).arg(mutation)))<<int(mode)<<delay<<mutation;
    }
    void externalChangesRetireEveryVisibleRowAndItsMetadata(){
        QFETCH(int,mode);QFETCH(int,delay);QFETCH(int,mutation);QTemporaryDir temporary(QDir::tempPath()+"/CRF-filesystem-sync-XXXXXX");QVERIFY(temporary.isValid());
        const auto directory=temporary.filePath("data");const auto token=QUuid::createUuid().toByteArray();write(temporary.filePath(".fixture-owner"),token);
        for(int i=0;i<60;++i){const auto folder=QDir(directory).filePath(name(i)+"/Nested");QVERIFY(QDir().mkpath(folder));write(QDir(folder).filePath("leaf.txt"),"fixture");}
        QVERIFY(QDir().mkpath(QDir(directory).filePath("Survivor")));
        QWidget host;auto *layout=new QHBoxLayout(&host);FileBrowser *browsers[]{new FileBrowser,new FileBrowser};
        for(auto *browser:browsers){layout->addWidget(browser);browser->setMode(FileBrowser::Mode(mode));browser->setZoom(160);QVERIFY(browser->navigate(directory));}
        host.resize(1300,700);host.show();QVERIFY(QTest::qWaitForWindowExposed(&host));
        for(auto *browser:browsers){
            QTRY_VERIFY(browser->localFiles()->isDirectoryLoaded(directory));QTRY_VERIFY(browser->settleRestoration());auto *view=browser->activeView();QTRY_COMPARE(view->model()->rowCount(view->rootIndex()),61);
            if(auto *tree=qobject_cast<QTreeView *>(view))for(int i=0;i<8;++i){
                const auto parent=QDir(directory).filePath(name(i));const auto children=view->model()->match(view->model()->index(0,0,view->rootIndex()),FileModel::IdentityRole,parent,1,Qt::MatchExactly);QVERIFY(!children.isEmpty());tree->setExpanded(children.first(),true);QTRY_VERIFY(browser->localFiles()->isDirectoryLoaded(parent));
            }
            QStringList selected;for(int i=0;i<30;++i)selected.append(QDir(directory).filePath(name(i)));browser->selectIds(selected);view->verticalScrollBar()->setValue(view->verticalScrollBar()->maximum()/2);
        }
        QProcess child;auto environment=QProcessEnvironment::systemEnvironment();environment.insert("FRAME_SYNC_DIRECTORY",directory);environment.insert("FRAME_SYNC_TOKEN",QString::fromLatin1(token));environment.insert("FRAME_SYNC_DELAY",QString::number(delay));
        if(mutation==1)environment.insert("FRAME_SYNC_RECREATE","1");if(mutation==2)environment.insert("FRAME_SYNC_REMOVE_ROOT","1");
        child.setProcessEnvironment(environment);BackgroundProcess::prepare(child);
        child.start(QCoreApplication::applicationFilePath(),{"mutator","-o",temporary.filePath("mutator.txt,txt")});QVERIFY(child.waitForStarted());
        QElapsedTimer timeout;timeout.start();
        while(child.state()!=QProcess::NotRunning&&timeout.elapsed()<15000){QTest::qWait(16);for(auto *browser:browsers)if(browser->directory()==directory)checkRows(browser,directory);}
        QVERIFY(child.waitForFinished(1000)||child.state()==QProcess::NotRunning);QCOMPARE(child.exitStatus(),QProcess::NormalExit);QCOMPARE(child.exitCode(),0);
        for(auto *browser:browsers){
            if(mutation==2){
                QTRY_VERIFY_WITH_TIMEOUT(browser->localFiles()->hasDirectoryLoadError(directory),10000);
                QCOMPARE(LocalFiles::pathIdentity(browser->directory()),LocalFiles::pathIdentity(directory));
                QSignalSpy failures(browser->localFiles(),&LocalFiles::directoryLoadFailed);
                QTest::qWait(250);const int count=failures.size();QTest::qWait(250);QCOMPARE(failures.size(),count);
                continue;
            }
            const int expected=mutation==1?61:1;
            auto *view=browser->activeView();QTRY_COMPARE_WITH_TIMEOUT(view->model()->rowCount(view->rootIndex()),expected,10000);checkRows(browser,directory);
            if(mutation!=1)QTRY_VERIFY(browser->selectedIds().isEmpty());
            else for(const auto &path:browser->selectedIds())QVERIFY(QFileInfo::exists(path));
            const auto state=browser->retirementState();for(const auto &path:state.expanded)QVERIFY2(QFileInfo(path).isDir(),"Removed expansion identities must not survive external removal");
            browser->restoreState(state);QTRY_VERIFY(browser->settleRestoration());QCOMPARE(browser->directory(),directory);QCOMPARE(browser->activeView()->model()->rowCount(browser->activeView()->rootIndex()),expected);checkRows(browser,directory);
        }
    }
};
#include "helpers/widget_test_entry.h"
FRAME_WIDGET_TEST_MAIN(FileSynchronizationTests)
#include "file_synchronization_test.moc"
