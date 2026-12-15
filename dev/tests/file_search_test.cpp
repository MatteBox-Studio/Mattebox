#include <QtTest>
#include <QTemporaryDir>
#include <QDir>
#include <QFile>
#include <QTimer>
#include <QElapsedTimer>
#include <QAbstractItemView>
#include <QAbstractProxyModel>
#include <QAction>
#include <QWheelEvent>
#include <QScrollBar>
#include <cerrno>
#include "ui/controls/text_input.h"
#include "ui/controls/selectable_label.h"
#include "ui/controls/file_browser.h"
#include "ui/controls/app_toast.h"
#include "ui/models/file_hierarchy.h"
#include "ui/models/local_files.h"
#include "ui/models/file_star_results.h"
#include "runtime/file_types.h"
#include "runtime/file_locations.h"
#include "runtime/process_stats_backend.h"
#include "ui/controls/option_select.h"
#include "ui/windows/template_window.h"
#include "ui/windows/window_folder_tabs.h"
#include "ui/models/system_file_icons.h"
#include "runtime/runtime_paths.h"
#include "runtime/file_thumbnail_cache.h"
#include "runtime/directory_monitor.h"

class FileSearchTests final:public QObject {
    Q_OBJECT
private slots:
    void readFailureMessagesUseTheReceiptWithoutProbingThePath(){
        QTemporaryDir existing;QVERIFY(existing.isValid());
        const QString missing=QString::fromUtf16(u"\u8def\u5f84\u4e0d\u5b58\u5728\u6216\u5df2\u4e0d\u53ef\u7528");
        const QString denied=QString::fromUtf16(u"\u8bbf\u95ee\u88ab\u62d2\u7edd\uff0c\u8bf7\u68c0\u67e5\u6743\u9650");
        const QString network=QString::fromUtf16(u"\u65e0\u6cd5\u8bbf\u95ee\u7f51\u7edc\u4f4d\u7f6e\uff0c\u8bf7\u68c0\u67e5\u7f51\u7edc\u8fde\u63a5\u6216\u5171\u4eab\u8def\u5f84");
        const QString unknownNetwork=QString::fromUtf16(u"\u65e0\u6cd5\u8bfb\u53d6\u7f51\u7edc\u4f4d\u7f6e");
        const QString unreadable=QString::fromUtf16(u"\u65e0\u6cd5\u8bfb\u53d6\u6b64\u4f4d\u7f6e");
        QCOMPARE(FileLocations::readFailureMessage(existing.path(),{{"nativeStatus",2}}),missing);
        QCOMPARE(FileLocations::readFailureMessage(existing.path(),{{"nativeStatus",2},{"network",true}}),missing);
#ifdef Q_OS_WIN
        const int deniedStatus=5,networkStatus=1231,timeoutStatus=121;
#else
        const int deniedStatus=EACCES,networkStatus=ENETUNREACH,timeoutStatus=ETIMEDOUT;
#endif
        QCOMPARE(FileLocations::readFailureMessage(existing.path(),{{"nativeStatus",deniedStatus}}),denied);
        QCOMPARE(FileLocations::readFailureMessage(existing.path(),{{"nativeStatus",deniedStatus},{"network",true}}),denied);
        QCOMPARE(FileLocations::readFailureMessage("//203.0.113.1/share",{{"nativeStatus",deniedStatus}}),denied);
#ifdef Q_OS_WIN
        QCOMPARE(FileLocations::readFailureMessage(existing.path(),{{"nativeStatus",65},{"network",true}}),denied);
        QCOMPARE(FileLocations::readFailureMessage(existing.path(),{{"nativeStatus",1314},{"network",true}}),denied);
#else
        QCOMPARE(FileLocations::readFailureMessage(existing.path(),{{"nativeStatus",EPERM},{"network",true}}),denied);
#endif
        QCOMPARE(FileLocations::readFailureMessage(existing.path(),{{"nativeStatus",networkStatus},{"network",true}}),network);
        QCOMPARE(FileLocations::readFailureMessage(existing.path(),{{"nativeStatus",timeoutStatus}}),unreadable);
        QCOMPARE(FileLocations::readFailureMessage(existing.path(),{{"nativeStatus",timeoutStatus},{"network",true}}),network);
        QCOMPARE(FileLocations::readFailureMessage(existing.path(),{{"nativeStatus",999999},{"network",true}}),unknownNetwork);
        QCOMPARE(FileLocations::readFailureMessage(existing.path(),{{"network",true}}),unknownNetwork);
        QCOMPARE(FileLocations::readFailureMessage(existing.path()),unreadable);
        QElapsedTimer elapsed;elapsed.start();for(int i=0;i<1000;++i)QCOMPARE(FileLocations::readFailureMessage("//203.0.113.1/share"),unknownNetwork);
        QVERIFY2(elapsed.elapsed()<2000,"Failure message formatting must not wait for the network path");
    }
    void cachedMappedVolumeClassifiesFailuresWithoutAReceiptHint(){
#ifdef Q_OS_WIN
        FileBrowser browser;auto *local=browser.localFiles();QVERIFY(local);local->setWatchingEnabled(false);QTRY_VERIFY(local->isDirectoryLoaded({}));
        QString root;for(char letter='Z';letter>='A';--letter){const auto candidate=QString(QChar(letter))+":/";if(!local->index(candidate).isValid()){root=candidate;break;}}
        if(root.isEmpty())QSKIP("All drive letters are already present");
        local->adoptSearchEntries({},QVariantList{QVariantMap{{"name",root},{"path",root},{"folder",true},{"kind","network-drive"},{"listedRoot",true}}},false);
        QVERIFY(local->index(root).isValid());
        const auto expected=QString::fromUtf16(u"\u65e0\u6cd5\u8bfb\u53d6\u7f51\u7edc\u4f4d\u7f6e");
        QCOMPARE(local->readFailureMessage(root+"missing"),expected);
        QCOMPARE(browser.fileReadFailureMessage(root+"missing"),expected);
#endif
    }
    void recursiveFilterRefreshReportsItsFinalReceipt(){
        QTemporaryDir files;QDir root(files.path());QVERIFY(root.mkdir("Target"));const auto target=root.filePath("Target");
        QFile image(QDir(target).filePath("image.png"));QVERIFY(image.open(QIODevice::WriteOnly));image.close();
        FileBrowser browser;browser.resize(900,650);browser.show();QVERIFY(QTest::qWaitForWindowExposed(&browser));
        QVERIFY(browser.navigate(target));QTRY_VERIFY(browser.settleRestoration());QVERIFY(browser.setConstraints(FileTypes::Images,{},{}));QTRY_VERIFY(browser.settleRestoration());
        auto *projection=qobject_cast<QAbstractProxyModel *>(browser.activeView()->model());QVERIFY(projection);
        auto *query=dynamic_cast<FileStarResults *>(projection->sourceModel());QVERIFY(query);QTRY_VERIFY(query->complete());
        auto *action=browser.findChild<QAction *>("browserRefresh");QVERIFY(action);action->trigger();
        QTRY_VERIFY(query->complete());QWidget *toast=nullptr;QTRY_VERIFY((toast=browser.findChild<QWidget *>("sharedToastSurface"))&&toast->isVisible());
        QCOMPARE(toast->property("toastLevel").toInt(),int(AppToast::Level::Success));delete browser.findChild<QObject *>("sharedCommandToast");
        browser.localFiles()->setWatchingEnabled(false);QVERIFY(root.rename("Target","Offline"));action->trigger();QTRY_VERIFY(query->complete());
        QTRY_VERIFY((toast=browser.findChild<QWidget *>("sharedToastSurface"))&&toast->isVisible());QCOMPARE(toast->property("toastLevel").toInt(),int(AppToast::Level::Error));
        QVERIFY(!toast->findChild<QLabel *>("sharedToastRepeat"));
    }
    void recursiveRefreshCompletesOnlyLiveConsumersOfLatestScan(){
        QTemporaryDir files;QFile image(files.filePath("image.png"));QVERIFY(image.open(QIODevice::WriteOnly));image.close();
        FileViewFilter predicate;QVERIFY(predicate.setConstraints(FileTypes::Images,{},{}));
        auto query=FileStarResults::sharedQuery(files.path(),{QString(),false,int(FileTypes::Images),QString(),QString(),false},&predicate);
        QTRY_VERIFY(query->complete());QObject live;auto *retired=new QObject;int delivered=0,retiredDelivered=0;
        query->refresh(retired,[&](const QVariantMap &){++retiredDelivered;});
        query->refresh(&live,[&](const QVariantMap &receipt){QVERIFY(receipt.value("ok").toBool());++delivered;});
        query->refresh(&live,[&](const QVariantMap &receipt){QVERIFY(receipt.value("ok").toBool());++delivered;});delete retired;
        QTRY_COMPARE(delivered,2);QCOMPARE(retiredDelivered,0);QVERIFY(query->complete());
    }
    void clearingAReturnedTabReleasesItsCompletedQuery(){
        QTemporaryDir preferences,files,other;const auto previous=RuntimePaths::applicationRoot();
        const auto restore=qScopeGuard([&]{RuntimePaths::initialize(previous,false);});QVERIFY(RuntimePaths::initialize(preferences.path(),false));
        QDir root(files.path());QVERIFY(root.mkdir("Deep"));
        for(int row=0;row<300;++row){QFile file(root.filePath(QString("Deep/image-%1.png").arg(row)));QVERIFY(file.open(QIODevice::WriteOnly));}
        TemplateWindow window;window.resize(1000,700);window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));
        auto *browser=window.findChild<FileBrowser *>();QVERIFY(browser);QVERIFY(browser->navigate(files.path()));QTRY_VERIFY(browser->settleRestoration());
        auto *tabs=WindowFolderTabs::forBrowser(browser);QVERIFY(tabs);QVERIFY(browser->setConstraints(FileTypes::Images,{},{}));QTRY_VERIFY(browser->settleRestoration());
        auto *projection=qobject_cast<QAbstractProxyModel *>(browser->activeView()->model());QVERIFY(projection);
        QPointer<FileStarResults> query=dynamic_cast<FileStarResults *>(projection->sourceModel());QVERIFY(query);QTRY_VERIFY(query->complete());QCOMPARE(query->rowCount(),300);
        const int original=tabs->currentIndex();QVERIFY(tabs->open(other.path()));QVERIFY(query);
        QTRY_VERIFY(tabs->currentIndex()!=original);QTRY_COMPARE(browser->directory(),other.path());
        tabs->activate(original);QTRY_COMPARE(tabs->currentIndex(),original);QTRY_VERIFY(browser->settleRestoration());
        QCOMPARE(qobject_cast<QAbstractProxyModel *>(browser->activeView()->model())->sourceModel(),query.data());
        const std::weak_ptr<FileStarResults> lease=browser->state().searchResults;
        browser->clearFilters();QTRY_VERIFY(browser->settleRestoration());QVERIFY(!browser->state().searchResults);QVERIFY(!tabs->stateAt(original).searchResults);
        QTest::qWait(100);qInfo()<<"cleared-returned-query-consumers"<<lease.use_count();
        QTRY_VERIFY_WITH_TIMEOUT(!query,5000);
        QCOMPARE(browser->activeView()->model()->rowCount(browser->activeView()->rootIndex()),1);
    }
    void actualMainWindowImageFilterReleasesDemand(){
        const auto directory=qEnvironmentVariable("FRAME_TEST_SEARCH_ROOT");if(directory.isEmpty())QSKIP("Explicit actual-directory acceptance only");
        QTemporaryDir preferences;const auto previous=RuntimePaths::applicationRoot();
        const auto restore=qScopeGuard([&]{RuntimePaths::initialize(previous,false);});QVERIFY(RuntimePaths::initialize(preferences.path(),false));
        TemplateWindow window;window.resize(1000,700);window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));
        auto *browser=window.findChild<FileBrowser *>();QVERIFY(browser);QVERIFY(browser->navigate(directory));QTRY_VERIFY_WITH_TIMEOUT(browser->settleRestoration(),15000);
        ProcessStatsBackend stats;const auto snapshot=[&]{return QVariantMap{{"process",stats.sample(false,true,false)},
            {"icons",SystemFileIcons::instance()->cachedBytes()},{"thumbnails",FileThumbnailCache::memoryBytes()},
            {"watchThreads",DirectoryMonitor::activeWorkerThreads()}};};
        qInfo()<<"actual-main-images-before"<<snapshot();
        double firstRetired=0;
        for(int cycle=0;cycle<3;++cycle){
            QVERIFY(browser->setConstraints(FileTypes::Images,{},{}));QTRY_VERIFY_WITH_TIMEOUT(browser->settleRestoration(),15000);
            auto *projection=qobject_cast<QAbstractProxyModel *>(browser->activeView()->model());QVERIFY(projection);
            QPointer<FileStarResults> query=dynamic_cast<FileStarResults *>(projection->sourceModel());QVERIFY(query);
            QTRY_VERIFY_WITH_TIMEOUT(query->complete(),15000);qInfo()<<"actual-main-images-loaded"<<cycle<<snapshot();
            auto *clear=browser->findChild<QAction *>("browserFilterClearInline");QVERIFY(clear);clear->trigger();
            QTRY_VERIFY(browser->settleRestoration());QTRY_VERIFY_WITH_TIMEOUT(!query,5000);QTest::qWait(1100);
            const auto retired=snapshot();qInfo()<<"actual-main-images-cleared"<<cycle<<retired;
            const auto bytes=retired.value("process").toMap().value("memoryDetails").toMap().value("private").toDouble();
            if(!cycle)firstRetired=bytes;else QVERIFY2(bytes-firstRetired<3.,"Cleared actual-directory cycles accumulate private memory");
        }
    }
    void sparseRootCannotTriggerAnUnfilteredNativeRead(){
        QTemporaryDir files;
        for(int row=0;row<4000;++row){QFile file(files.filePath(QString("other-%1.txt").arg(row)));QVERIFY(file.open(QIODevice::WriteOnly));}
        QFile image(files.filePath("needle.png"));QVERIFY(image.open(QIODevice::WriteOnly));image.close();
        FileViewFilter predicate;QVERIFY(predicate.setConstraints(FileTypes::Images,{},{}));
        auto query=FileStarResults::sharedQuery(files.path(),{QString(),false,int(FileTypes::Images),QString(),QString(),false},&predicate);
        QTRY_VERIFY_WITH_TIMEOUT(query->complete(),10000);QCOMPARE(query->rowCount(),1);
        auto *native=qobject_cast<LocalFiles *>(query->sourceModel());QVERIFY(native);const auto root=native->index(files.path());
        QVERIFY(root.isValid());QCOMPARE(native->rowCount(root),1);QVERIFY(!native->canFetchMore(root));QVERIFY(!native->directoryPending(files.path()));
        native->reloadDirectory(files.path());QVERIFY(!native->directoryPending(files.path()));QCOMPARE(native->rowCount(root),1);
    }
    void initialMatchesStreamBeforeCompletionWithoutResettingPublishedRows(){
        QTemporaryDir files;QDir root(files.path());
        for(int row=0;row<600;++row){QFile file(root.filePath(QString("needle-%1.png").arg(row)));QVERIFY(file.open(QIODevice::WriteOnly));}
        FileViewFilter predicate;QVERIFY(predicate.setQuery("needle",false));QVERIFY(predicate.setConstraints(FileTypes::Images,{},{}));
        auto query=FileStarResults::sharedQuery(files.path(),{"needle",false,int(FileTypes::Images),QString(),QString(),false},&predicate);
        QSignalSpy resets(query.get(),&QAbstractItemModel::modelReset);int insertions=0;bool incremental=false;int previous=0;
        QObject observation;
        connect(query.get(),&QAbstractItemModel::rowsInserted,&observation,[&]{
            ++insertions;incremental|=!query->complete();QVERIFY(query->rowCount()>previous);previous=query->rowCount();
        });
        QTRY_VERIFY_WITH_TIMEOUT(query->complete(),10000);QCOMPARE(query->rowCount(),600);QVERIFY(incremental);QVERIFY(insertions>=3);QCOMPARE(resets.count(),0);
        const QPersistentModelIndex first(query->index(0,0));const auto identity=first.data(FileModel::IdentityRole);
        query->refresh();QCOMPARE(query->rowCount(),600);QTRY_VERIFY_WITH_TIMEOUT(query->complete(),10000);
        QCOMPARE(query->rowCount(),600);QCOMPARE(resets.count(),0);QVERIFY(first.isValid());QCOMPARE(first.data(FileModel::IdentityRole),identity);
    }
    void actualDirectoryImagesThroughFilterMenu(){
        const auto directory=qEnvironmentVariable("FRAME_TEST_SEARCH_ROOT");if(directory.isEmpty())QSKIP("Explicit actual-directory acceptance only");
        FileBrowser browser;browser.resize(900,650);browser.show();QVERIFY(QTest::qWaitForWindowExposed(&browser));
        QVERIFY(browser.navigate(directory));QTRY_VERIFY_WITH_TIMEOUT(browser.settleRestoration(),15000);
        auto *action=browser.findChild<QAction *>("browserFilterAction");QVERIFY(action);action->trigger();
        auto *select=dynamic_cast<OptionSelect *>(browser.findChild<QComboBox *>());QVERIFY(select);select->setCurrentIndex(select->findData(FileTypes::Images));
        ProcessStatsBackend stats;const auto before=stats.sample(false,true,false);
        auto *apply=browser.findChild<QAction *>("browserFilterApply");QVERIFY(apply);QElapsedTimer elapsed;elapsed.start();apply->trigger();
        QTRY_VERIFY_WITH_TIMEOUT(browser.settleRestoration(),15000);
        auto *projection=qobject_cast<QAbstractProxyModel *>(browser.activeView()->model());QVERIFY(projection);
        auto *query=dynamic_cast<FileStarResults *>(projection->sourceModel());QVERIFY(query);
        qint64 firstRows=-1;bool visibleBeforeComplete=false;
        QObject observation;
        connect(projection,&QAbstractItemModel::rowsInserted,&observation,[&]{
            if(firstRows<0&&projection->rowCount(browser.activeView()->rootIndex())>0){firstRows=elapsed.elapsed();visibleBeforeComplete=!query->complete();}
            const auto *status=browser.findChild<SelectableLabel *>("browserStatus");QVERIFY(status);
            QVERIFY(status->text().startsWith(QString::number(projection->rowCount(browser.activeView()->rootIndex()))+' '));
        });
        class PaintObservation final:public QObject {
        public:std::function<void()> painted;
            bool eventFilter(QObject *,QEvent *event)override{if(event->type()==QEvent::Paint&&painted)painted();return false;}
        } paint;
        qint64 firstPaint=-1;bool paintedBeforeComplete=false;
        paint.painted=[&]{if(firstPaint<0&&projection->rowCount(browser.activeView()->rootIndex())>0){firstPaint=elapsed.elapsed();paintedBeforeComplete=!query->complete();}};
        browser.activeView()->viewport()->installEventFilter(&paint);
        QTimer scrolling;QElapsedTimer wheelBeat;wheelBeat.start();qint64 longestWheelGap=0,longestWheelDelivery=0;int wheelSteps=0,scrollChanges=0,selectionGestures=0;
        connect(browser.activeView()->verticalScrollBar(),&QScrollBar::valueChanged,&observation,[&]{if(!query->complete())++scrollChanges;});
        connect(&scrolling,&QTimer::timeout,&observation,[&]{
            longestWheelGap=qMax(longestWheelGap,wheelBeat.restart());if(query->complete()||projection->rowCount()<40)return;
            auto *viewport=browser.activeView()->viewport();const QPoint point(80,80);QWheelEvent wheel(point,viewport->mapToGlobal(point),{},QPoint(0,-120),Qt::NoButton,Qt::NoModifier,Qt::NoScrollPhase,false);
            QElapsedTimer delivery;delivery.start();QApplication::sendEvent(viewport,&wheel);++wheelSteps;
            if(wheelSteps%8==0){
                const auto row=browser.activeView()->indexAt(viewport->rect().center());
                if(row.isValid()){QTest::mouseClick(viewport,Qt::LeftButton,Qt::NoModifier,viewport->rect().center());QTest::keyClick(viewport,Qt::Key_Down);if(browser.activeView()->selectionModel()->hasSelection())++selectionGestures;}
            }
            longestWheelDelivery=qMax(longestWheelDelivery,delivery.elapsed());
        });scrolling.start(32);
        QTRY_VERIFY_WITH_TIMEOUT(query->complete(),15000);
        scrolling.stop();
        QTRY_VERIFY_WITH_TIMEOUT(browser.activeView()->model()->rowCount(browser.activeView()->rootIndex())>0,15000);
        QCOMPARE(browser.state().filterType,int(FileTypes::Images));
        for(int row=0;row<projection->rowCount(browser.activeView()->rootIndex());++row){
            const auto entry=projection->index(row,0,browser.activeView()->rootIndex());
            QVERIFY(!entry.data(FileModel::FolderRole).toBool());
            QVERIFY(FileTypes::accepts(FileTypes::Images,entry.data(FileModel::PathRole).toString(),false));
            QVERIFY(!projection->hasChildren(entry));
        }
        QTRY_VERIFY(firstPaint>=0);QVERIFY(visibleBeforeComplete);QVERIFY(paintedBeforeComplete);
        qInfo()<<"actual-images-first-ms"<<firstRows<<"first-paint-ms"<<firstPaint<<"complete-ms"<<elapsed.elapsed()<<"rows"<<browser.activeView()->model()->rowCount(browser.activeView()->rootIndex())<<"wheel-steps"<<wheelSteps<<"scroll-changes"<<scrollChanges<<"selection-keyboard-gestures"<<selectionGestures<<"wheel-gap-ms"<<longestWheelGap<<"input-delivery-ms"<<longestWheelDelivery;
        auto *status=browser.findChild<SelectableLabel *>("browserStatus");QVERIFY(status);QVERIFY(status->text().startsWith(QString::number(projection->rowCount())));
        QVERIFY(wheelSteps>2);QVERIFY(scrollChanges>2);QVERIFY(selectionGestures>0);QVERIFY2(longestWheelGap<100,qPrintable(QString::number(longestWheelGap)));QVERIFY2(longestWheelDelivery<50,qPrintable(QString::number(longestWheelDelivery)));
        const auto loaded=stats.sample(false,true,false);QPointer<FileStarResults> retired(query);
        auto *clear=browser.findChild<QAction *>("browserFilterClearInline");QVERIFY(clear);clear->trigger();
        QTRY_VERIFY(browser.settleRestoration());QTest::qWait(1100);
        qInfo()<<"actual-images-memory-before"<<before<<"loaded"<<loaded<<"cleared"<<stats.sample(false,true,false)<<"query-retained"<<bool(retired);
        QVERIFY2(!retired,"An explicitly cleared query must release its model and watchers when no other view or tab consumes it");
    }
    void sparseScanRetainsMatchesRatherThanEveryVisitedEntry(){
        QTemporaryDir files;QDir root(files.path());
        for(int directory=0;directory<10;++directory){const auto name=QString::number(directory);QVERIFY(root.mkdir(name));
            for(int row=0;row<1000;++row){QFile file(root.filePath(name+QString("/%1-%2.txt").arg(row==0?"needle":"other").arg(row)));QVERIFY(file.open(QIODevice::WriteOnly));}}
        FileBrowser browser;browser.resize(700,450);browser.show();QVERIFY(QTest::qWaitForWindowExposed(&browser));
        QVERIFY(browser.navigate(files.path()));QTRY_VERIFY(browser.settleRestoration());
        ProcessStatsBackend stats;const auto memory=[&]{return stats.sample(false,true,false).value("memoryDetails").toMap().value("private").toDouble();};
        const double before=memory();double peak=before;QTimer sampling;connect(&sampling,&QTimer::timeout,this,[&]{peak=qMax(peak,memory());});sampling.start(5);QElapsedTimer elapsed;elapsed.start();
        QVERIFY(browser.setFilter("needle"));QTRY_COMPARE_WITH_TIMEOUT(browser.activeView()->model()->rowCount(browser.activeView()->rootIndex()),10,15000);
        sampling.stop();const double loaded=memory();
        auto *query=dynamic_cast<FileStarResults *>(qobject_cast<QAbstractProxyModel *>(browser.activeView()->model())->sourceModel());QVERIFY(query);QTRY_VERIFY(query->complete());
        auto *native=qobject_cast<LocalFiles *>(query->sourceModel());QVERIFY(native);int cachedRows=0;
        for(const auto &path:native->loadedDirectoryPaths())if(LocalFiles::pathIdentity(path).startsWith(LocalFiles::pathIdentity(files.path())))cachedRows+=native->rowCount(native->index(path));
        QVERIFY2(cachedRows<=20,qPrintable(QString::number(cachedRows)));QVERIFY(peak-before<32.0);QVERIFY(loaded-before<12.0);
        qInfo()<<"sparse-search-entries"<<10000<<"matches"<<10<<"cached-native-rows"<<cachedRows<<"elapsed-ms"<<elapsed.elapsed()<<"private-before-MiB"<<before<<"peak-MiB"<<peak<<"loaded-MiB"<<loaded;
        browser.clearFilters();QTRY_VERIFY(browser.settleRestoration());qInfo()<<"sparse-search-clear-MiB"<<memory();
    }
    void completedQueriesAreSharedAcrossWindowsAndReturnWithoutRecounting(){
        QTemporaryDir files;QDir root(files.path());QVERIFY(root.mkdir("Deep"));
        for(int row=0;row<300;++row){QFile file(root.filePath(QString("Deep/needle-%1.txt").arg(row)));QVERIFY(file.open(QIODevice::WriteOnly));}
        FileBrowser first;first.resize(700,450);first.show();QVERIFY(QTest::qWaitForWindowExposed(&first));
        QVERIFY(first.navigate(files.path()));QTRY_VERIFY(first.settleRestoration());QVERIFY(first.setFilter("needle"));
        const auto pending=first.state();QVERIFY(pending.searchResults);QVERIFY(!pending.searchResults->complete());
        QVERIFY(!pending.forDirectory(files.path()).searchResults);
        first.clearFilters();QVERIFY(!first.state().searchResults);
        first.restoreState(pending);
        QCOMPARE(qobject_cast<QAbstractProxyModel *>(first.activeView()->model())->sourceModel(),pending.searchResults.get());
        QTRY_COMPARE(first.activeView()->model()->rowCount(first.activeView()->rootIndex()),300);
        auto *query=dynamic_cast<FileStarResults *>(qobject_cast<QAbstractProxyModel *>(first.activeView()->model())->sourceModel());QVERIFY(query);QTRY_VERIFY(query->complete());
        QSignalSpy resets(query,&QAbstractItemModel::modelReset);const auto state=first.state();
        FileBrowser second(nullptr,nullptr,FileBrowser::Presentation::Browser,&state);second.resize(700,450);second.show();QVERIFY(QTest::qWaitForWindowExposed(&second));
        QTRY_VERIFY(second.settleRestoration());
        QCOMPARE(qobject_cast<QAbstractProxyModel *>(second.activeView()->model())->sourceModel(),query);
        QCOMPARE(second.activeView()->model()->rowCount(second.activeView()->rootIndex()),300);
        first.clearFilters();QTRY_COMPARE(first.activeView()->model()->rowCount(first.activeView()->rootIndex()),1);
        QVERIFY(first.setFilter("needle"));QTRY_VERIFY(first.settleRestoration());
        QCOMPARE(qobject_cast<QAbstractProxyModel *>(first.activeView()->model())->sourceModel(),query);
        QCOMPARE(first.activeView()->model()->rowCount(first.activeView()->rootIndex()),300);QCOMPARE(resets.size(),0);
        query->refresh();QTRY_VERIFY(query->complete());QCOMPARE(resets.size(),0);
        QFile added(root.filePath("Deep/needle-added.txt"));QVERIFY(added.open(QIODevice::WriteOnly));added.close();query->refresh();
        QTRY_COMPARE(query->rowCount(),301);QCOMPARE(resets.size(),1);
        QCOMPARE(first.activeView()->model()->rowCount(first.activeView()->rootIndex()),301);
        QCOMPARE(second.activeView()->model()->rowCount(second.activeView()->rootIndex()),301);
        QVERIFY(first.findChild<SelectableLabel *>("browserStatus")->text().startsWith("301 "));
        QVERIFY(second.findChild<SelectableLabel *>("browserStatus")->text().startsWith("301 "));
    }
    void filterHintAndInlineClearUseTheCompleteFilterTransaction(){
        QTemporaryDir files;QFile file(files.filePath("image.png"));QVERIFY(file.open(QIODevice::WriteOnly));file.close();
        FileBrowser browser;browser.resize(700,450);browser.show();QVERIFY(QTest::qWaitForWindowExposed(&browser));
        QVERIFY(browser.navigate(files.path()));QTRY_VERIFY(browser.settleRestoration());
        QVERIFY(browser.setConstraints(FileTypes::Images,QDate::currentDate().toString(Qt::ISODate),{}));
        QTRY_VERIFY(browser.settleRestoration());
        auto *edit=dynamic_cast<TextInput *>(browser.findChild<QLineEdit *>("browserSearch"));QVERIFY(edit);QVERIFY(edit->text().isEmpty());
        QCOMPARE(edit->placeholderText(),QString::fromUtf16(u"\u4ec5\u56fe\u7247"));
        auto *clear=browser.findChild<QAction *>("browserFilterClearInline");QVERIFY(clear);QVERIFY(clear->isVisible());
        clear->trigger();QVERIFY(browser.state().query.isEmpty());QCOMPARE(browser.state().filterType,0);QVERIFY(browser.state().dateFrom.isEmpty());QVERIFY(!clear->isVisible());
        QCOMPARE(edit->placeholderText(),QString::fromUtf16(u"\u7b5b\u9009\u540d\u79f0"));
    }
    void denseFilteringRemainsResponsiveAndRetiresOnReplacement(){
        QTemporaryDir temporary;QDir root(temporary.path());
        for(int directory=0;directory<8;++directory){
            const auto name=QString::number(directory);QVERIFY(root.mkdir(name));
            for(int row=0;row<256;++row){QFile file(root.filePath(name+QString("/%1-%2.txt").arg(row%4==0?"needle":"other").arg(row)));QVERIFY(file.open(QIODevice::WriteOnly));}
        }
        FileBrowser browser;browser.resize(900,650);browser.show();QVERIFY(QTest::qWaitForWindowExposed(&browser));
        QVERIFY(browser.navigate(temporary.path()));QTRY_VERIFY(browser.settleRestoration());
        ProcessStatsBackend stats;const auto before=stats.sample(false,true,false);
        QElapsedTimer elapsed,beat;elapsed.start();beat.start();qint64 longest=0;int beats=0;QTimer heartbeat;
        connect(&heartbeat,&QTimer::timeout,this,[&]{longest=qMax(longest,beat.restart());++beats;});heartbeat.start(5);
        QVERIFY(browser.setFilter("needle"));
        QTRY_COMPARE_WITH_TIMEOUT(browser.activeView()->model()->rowCount(browser.activeView()->rootIndex()),512,10000);
        const auto duration=elapsed.elapsed();const auto loaded=stats.sample(false,true,false);
        QVERIFY(beats>0);QVERIFY2(longest<100,qPrintable(QString::number(longest)));
        auto *view=browser.activeView();for(int row=0;row<512;++row){const auto index=view->model()->index(row,0,view->rootIndex());QCOMPARE(index.parent(),view->rootIndex());QVERIFY(index.data().toString().contains("needle"));}
        QVERIFY(browser.setFilter("other"));QVERIFY(browser.setFilter("no-such-name"));
        QTRY_COMPARE_WITH_TIMEOUT(browser.activeView()->model()->rowCount(browser.activeView()->rootIndex()),0,5000);
        QVERIFY(browser.setFilter({}));QTRY_VERIFY(browser.findChildren<QObject *>("fileStarResults").isEmpty());
        QTRY_COMPARE(browser.activeView()->model()->rowCount(browser.activeView()->rootIndex()),8);
        QTRY_VERIFY(!browser.localFiles()->isDirectoryLoaded(root.filePath("0")));
        heartbeat.stop();QVERIFY(browser.state().expanded.isEmpty());
        qInfo()<<"search-dense-ms"<<duration<<"max-gui-gap-ms"<<longest<<"memory-before"<<before<<"loaded"<<loaded<<"retired"<<stats.sample(false,true,false);
    }
    void collapsedDescendantsAreDiscoveredWithoutDisclosure(){
        QTemporaryDir temporary;QDir root(temporary.path());QVERIFY(root.mkpath("Parent/Collapsed/Deep"));
        const auto wanted=root.filePath("Parent/Collapsed/Deep/needle.txt");QFile file(wanted);QVERIFY(file.open(QIODevice::WriteOnly));file.close();
        FileBrowser browser;browser.resize(1100,700);browser.show();QVERIFY(QTest::qWaitForWindowExposed(&browser));
        QVERIFY(browser.navigate(root.filePath("Parent")));QTRY_VERIFY(browser.settleRestoration());
        QVERIFY(browser.setFilter("needle"));
        QTRY_VERIFY_WITH_TIMEOUT(browser.activeView()->model()->rowCount(browser.activeView()->rootIndex())==1,5000);
        auto *view=browser.activeView();const auto top=view->model()->index(0,0,view->rootIndex());
        QCOMPARE(top.data(FileModel::IdentityRole).toString(),wanted);
        QCOMPARE(top.parent(),view->rootIndex());QVERIFY(!view->model()->hasChildren(top));
        QVERIFY(browser.state().expanded.isEmpty());QVERIFY(browser.setFilter({}));
    }
    void collapsedTreeFilteringDiscoversUnloadedDescendants_data(){
        QTest::addColumn<int>("filterKind");
        QTest::newRow("name")<<0;QTest::newRow("type")<<1;
        QTest::newRow("date")<<2;
    }
    void collapsedTreeFilteringDiscoversUnloadedDescendants(){
        QFETCH(int,filterKind);QTemporaryDir files;QDir root(files.path());
        QVERIFY(root.mkpath("Unopened/Deeper"));
        const auto wanted=root.filePath("Unopened/Deeper/needle.png");QFile file(wanted);QVERIFY(file.open(QIODevice::WriteOnly));file.close();
        FileBrowser browser;browser.resize(700,450);browser.show();QVERIFY(QTest::qWaitForWindowExposed(&browser));
        QVERIFY(browser.navigate(files.path()));QTRY_VERIFY(browser.settleRestoration());
        QVERIFY(browser.state().expanded.isEmpty());
        QVERIFY(!browser.localFiles()->isDirectoryLoaded(root.filePath("Unopened/Deeper")));
        if(filterKind==0)QVERIFY(browser.setFilter("needle"));
        else if(filterKind==1)QVERIFY(browser.setConstraints(FileTypes::Images,{},{}));
        else QVERIFY(browser.setConstraints(FileTypes::All,QDate::currentDate().toString(Qt::ISODate),QDate::currentDate().toString(Qt::ISODate)));
        QTRY_VERIFY(browser.settleRestoration());
        auto *view=browser.activeView();auto *proxy=qobject_cast<FileViewFilter *>(view->model());QVERIFY(proxy);
        QTRY_VERIFY(!proxy->match(proxy->index(0,0,view->rootIndex()),FileModel::IdentityRole,wanted,1,Qt::MatchExactly).isEmpty());
        QTRY_COMPARE(proxy->rowCount(view->rootIndex()),filterKind==2?3:1);
        QVERIFY(browser.state().expanded.isEmpty());
        QVERIFY(browser.setFilter({}));QVERIFY(browser.setConstraints(FileTypes::All,{},{}));
        QTRY_VERIFY(!browser.localFiles()->isDirectoryLoaded(root.filePath("Unopened/Deeper")));
    }
};
#include "helpers/widget_test_entry.h"
FRAME_WIDGET_TEST_MAIN(FileSearchTests)
#include "file_search_test.moc"
