#include "host_acceptance.h"
#include "ui/controls/file_tree.h"
#include "ui/controls/file_tiles.h"
#include "ui/delegates/file_delegate.h"
#include "ui/controls/tile_thumbnails.h"
#include "ui/models/system_file_icons.h"
#include "ui/theme/raster_icons.h"
#include "ui/theme/pixel_paint.h"
#include "runtime/directory_monitor.h"
#include "runtime/file_thumbnail_cache.h"
#include "runtime/folder_tab_cache.h"
#include "runtime/performance_policy.h"
#include "runtime/native_lifecycle_backend.h"
#include "windowing/native_shadow_bitmap.h"
#include <QSaveFile>
#include <QJsonArray>
#include <QColorSpace>
#include <QImageReader>
#include <QThreadPool>
#include <functional>

#include "helpers/thumbnail_memory_evidence.h"
#include "helpers/workspace_allocation_evidence.h"
#include "imported/runtime_smoke_input.h"
#include "ui/windows/template_window.h"
#include "ui/windows/window_folder_tabs.h"
#include "ui/controls/file_table.h"
#include "ui/controls/side_navigation.h"
#include "ui/models/file_model.h"
#include "ui/controls/release_notes_view.h"
#include "ui/controls/update_card.h"
#include "ui/pages/component_library_page.h"
#include "ui/controls/option_select.h"
#include "ui/controls/action_button.h"
#include "ui/controls/number_input.h"
#include "ui/controls/text_input.h"
#include "ui/controls/icon_gallery.h"
#include "ui/controls/task_progress.h"
#include "ui/controls/color_wheel.h"
#include "ui/controls/separator.h"
#include "ui/controls/app_tool_tip.h"
#include "ui/controls/popup_surface.h"
#include "ui/controls/app_toast.h"
#include <QHelpEvent>
#include <QContextMenuEvent>
#include "ui/controls/app_menu.h"
#include "ui/controls/file_browser.h"
#include "ui/controls/file_document_preview.h"
#include "ui/controls/image_view.h"
#include "runtime/document_preview.h"
#include "ui/pages/files_page.h"
#include "ui/models/local_files.h"
#include "ui/windows/child_window_host.h"
#include "runtime/file_operations.h"
#include <QMimeData>
#include <QLabel>
#include "runtime/file_shell_commands.h"
#include "helpers/menu_show_probe.h"
#include "helpers/interactive_geometry.h"
#include <QTemporaryDir>
#include <QPointer>
#include "ui/theme/theme.h"
#include "ui/theme/icons.h"
#include "ui/theme/theme_appearance.h"
#include "windowing/title_bar.h"
#include "windowing/corner_clip.h"
#include <QApplication>
#include <QScreen>
#include <QAbstractButton>
#include <QHeaderView>
#include <QSlider>
#include <QStyleOptionSlider>
#include <QScrollArea>
#include <QScrollBar>
#include <QSplitter>
#include <QTextBrowser>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QElapsedTimer>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QLabel>
#include <QListView>
#include <vector>
#ifdef Q_OS_WIN
#include <qt_windows.h>
#include <psapi.h>
static QVariantMap committedRegionSummary(){
    qulonglong privateBytes=0,imageBytes=0,mappedBytes=0;
    MEMORY_BASIC_INFORMATION region={};quintptr address=0;
    while(VirtualQuery(reinterpret_cast<const void *>(address),&region,sizeof(region))==sizeof(region)){
        const quintptr base=reinterpret_cast<quintptr>(region.BaseAddress),next=base+region.RegionSize;
        if(region.State==MEM_COMMIT){
            if(region.Type==MEM_PRIVATE)privateBytes+=region.RegionSize;
            else if(region.Type==MEM_IMAGE)imageBytes+=region.RegionSize;
            else if(region.Type==MEM_MAPPED)mappedBytes+=region.RegionSize;
        }
        if(next<=address)break;address=next;
    }
    constexpr double mib=1024.*1024.;
    return {{"privateCommittedMiB",privateBytes/mib},{"imageCommittedMiB",imageBytes/mib},
            {"mappedCommittedMiB",mappedBytes/mib}};
}
#endif
#include <QtTest>

class HostAcceptance final : public QObject {
    Q_OBJECT
    TemplateWindow &window;
    QString artifactDirectory;
    RuntimeSmokeInput input{false};
    ThumbnailMemoryEvidence *memoryEvidence=nullptr;
    void recordAboutMetrics(const QString &stage,qint64 elapsed=0,bool allocationEvidence=false) {
        if(memoryEvidence)memoryEvidence->mark(stage,-1);
        QJsonObject sample{{"stage",stage},{"windowObjects",window.findChildren<QObject *>().size()},
                           {"inputAndPaintNs",elapsed}};
        sample["clientLogicalWidth"]=window.width();sample["clientLogicalHeight"]=window.height();
        sample["devicePixelRatio"]=window.devicePixelRatioF();
        const auto *performance=PerformancePolicy::instance();
        sample["autoTrimMemory"]=performance->autoTrim();
        sample["memoryPolicyLastCheck"]=QJsonObject::fromVariantMap(performance->lastCheck());
        sample["previewBytes"]=FileThumbnailCache::memoryBytes();
        sample["systemIconBytes"]=SystemFileIcons::instance()->cachedBytes();
        sample["nativeMenuIconBytes"]=Icons::nativeMenuIconCacheBytes();
        sample["materialBytes"]=PixelPaint::materialCacheBytes();
        sample["glyphBytes"]=RasterIcons::memoryBytes();
        sample["shadowCpuBytes"]=NativeShadowBitmap::liveBytes();
        sample["thumbnailSourceRasterBytes"]=MappedRaster::liveBytes(MappedRaster::Domain::ThumbnailSource);
        sample["pageRevealRasterBytes"]=MappedRaster::liveBytes(MappedRaster::Domain::PageReveal);
        sample["imagePreviewRasterBytes"]=MappedRaster::liveBytes(MappedRaster::Domain::ImagePreview);
        if(qEnvironmentVariableIntValue("FRAME_DIAG_HEAP_SUMMARY")>0){
            auto diagnostic=ProcessStatsBackend().sample(false,true,false).value("memoryDetails").toMap();
#ifdef Q_OS_WIN
            diagnostic.insert("regions",committedRegionSummary());
#endif
            sample["diagnosticMemory"]=QJsonObject::fromVariantMap(diagnostic);
        }
        if(allocationEvidence)
            sample["allocationEvidence"]=QJsonObject::fromVariantMap(workspaceAllocationEvidence());
        if(qEnvironmentVariableIntValue("FRAME_DIAG_LOCAL_FILE_OWNERS")>0){
            if(auto *browser=window.findChild<FileBrowser *>()){
                QJsonObject owners{{"currentDirectory",browser->directory()},{"mode",int(browser->mode())}};
                if(auto *local=browser->localFiles()){
                    QJsonArray directories;auto paths=local->loadedDirectoryPaths();paths.sort();int totalRows=0;
                    for(const auto &path:paths){const auto index=local->index(path);const int rows=index.isValid()?local->rowCount(index):-1;
                        directories.append(QJsonObject{{"path",path},{"rows",rows}});if(rows>0)totalRows+=rows;}
                    owners["loadedDirectories"]=directories;owners["loadedRows"]=totalRows;
                    owners["synchronization"]=QJsonObject::fromVariantMap(local->synchronizationState());
                }
                if(auto *tabs=window.findChild<WindowFolderTabs *>("windowFolderTabs",Qt::FindDirectChildrenOnly)){
                    QJsonArray states;for(int i=0;i<tabs->count();++i){const auto state=tabs->stateAt(i);
                        states.append(QJsonObject{{"directory",state.directory},{"mode",int(state.mode)},
                            {"expandedCount",int(state.expanded.size())},{"snapshotRows",state.rows?int(state.rows->rows.size()):0},
                            {"presentationBytes",int(state.tabPresentation.size())},{"hasCacheToken",!state.tabCacheToken.isEmpty()},
                            {"hasSearchResults",bool(state.searchResults)}});}
                    owners["tabCount"]=tabs->count();owners["currentTab"]=tabs->currentIndex();owners["tabs"]=states;
                }
                sample["localFileOwners"]=owners;
            }
        }
#ifdef Q_OS_WIN
        const auto target=reinterpret_cast<HWND>(window.winId());
        const auto shadow=GetWindow(target,GW_HWNDNEXT);
        wchar_t shadowClass[128]{};
        const bool shadowAdjacent=shadow&&GetClassNameW(shadow,shadowClass,128)>0
            &&QString::fromWCharArray(shadowClass)==QStringLiteral("FramelessNativeShadowWindow");
        sample["nativeShadowAdjacent"]=shadowAdjacent;
        sample["nativeShadowVisible"]=shadowAdjacent&&IsWindowVisible(shadow);
        constexpr int capacity=65536;
        std::vector<quintptr> buffer(capacity+1);
        auto *working=reinterpret_cast<PSAPI_WORKING_SET_INFORMATION *>(buffer.data());
        if(QueryWorkingSet(GetCurrentProcess(),working,DWORD(buffer.size()*sizeof(quintptr)))) {
            quint64 pages=0;
            for(ULONG_PTR index=0;index<working->NumberOfEntries&&index<capacity;++index)
                pages+=!working->WorkingSetInfo[index].Shared;
            SYSTEM_INFO info={};GetSystemInfo(&info);
            sample["privateWorkingSetBytes"]=qint64(pages*info.dwPageSize);
        }
        PROCESS_MEMORY_COUNTERS_EX counters={};
        if(GetProcessMemoryInfo(GetCurrentProcess(),reinterpret_cast<PROCESS_MEMORY_COUNTERS *>(&counters),sizeof(counters))) {
            sample["privateBytes"]=qint64(counters.PrivateUsage);
            sample["totalWorkingSetBytes"]=qint64(counters.WorkingSetSize);
            sample["peakTotalWorkingSetBytes"]=qint64(counters.PeakWorkingSetSize);
        }
#else
        QFile file("/proc/self/smaps_rollup");
        if(file.open(QIODevice::ReadOnly)) {
            qint64 kib=0;
            for(const auto &line:file.readAll().split('\n'))
                if(line.startsWith("Private_Clean:")||line.startsWith("Private_Dirty:")||line.startsWith("Private_Hugetlb:"))
                    kib+=line.simplified().split(' ').value(1).toLongLong();
            sample["ussBytes"]=kib*1024;
        }
#endif
        qInfo().noquote()<<"about-lifecycle"<<QJsonDocument(sample).toJson(QJsonDocument::Compact);
    }
    void mouse(QWidget *widget, QEvent::Type type, QPoint point,
               Qt::MouseButton button=Qt::NoButton, Qt::MouseButtons buttons=Qt::NoButton,
               Qt::KeyboardModifiers modifiers=Qt::NoModifier) {
        auto *root=widget->window();
        input.mouse(root->windowHandle(),type,widget->mapTo(root,point),button,buttons,modifiers);
    }
    void click(QWidget *widget) {
        for(auto *parent=widget->parentWidget();parent;parent=parent->parentWidget())
            if(auto *scroll=qobject_cast<QScrollArea *>(parent))scroll->ensureWidgetVisible(widget);
        QCoreApplication::processEvents();
        QVERIFY(widget->visibleRegion().contains(widget->rect().center()));
        mouse(widget,QEvent::MouseMove,widget->rect().center());
        mouse(widget,QEvent::MouseButtonPress,widget->rect().center(),Qt::LeftButton,Qt::LeftButton);
        mouse(widget,QEvent::MouseButtonRelease,widget->rect().center(),Qt::LeftButton);
    }
public:
    explicit HostAcceptance(TemplateWindow &host,const QString &report,ThumbnailMemoryEvidence *memory=nullptr):window(host),
        artifactDirectory(QFileInfo(report).absolutePath()),memoryEvidence(memory) {}
private slots:
    void browserConsoleChurnReleasesPages(){
        auto *performance=PerformancePolicy::instance();
        if(performance->autoTrim()){
            QVERIFY(performance->unlock(qEnvironmentVariable("FRAMELESS_DEVELOPER_PASSWORD",QStringLiteral("code"))));
            QVERIFY(performance->setAutoTrim(false));
        }
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        for(int i=0;i<32;++i){
            QFile file(directory.filePath(QStringLiteral("sample-%1.txt").arg(i)));
            QVERIFY(file.open(QIODevice::WriteOnly));
        }
        window.setFilesSource(TemplateWindow::FilesSource::Local);
        window.showPage(SideNavigation::FilesPage);
        auto *browser=window.findChild<FileBrowser *>();
        QVERIFY(browser&&browser->navigate(directory.path()));
        QTRY_VERIFY(browser->settleRestoration());
        QTRY_VERIFY(FolderTabCache::idle());
        recordAboutMetrics("browser-console-before");
        for(int i=0;i<20;++i){
            QPointer<FileBrowser> outgoing=window.findChild<FileBrowser *>();
            window.showPage(SideNavigation::ConsolePage);
            QVERIFY(outgoing.isNull());
            QPointer<QWidget> console=window.findChild<QWidget *>("consolePage");
            QVERIFY(console);
            QTest::qWait(50);
            if(i%5==0)recordAboutMetrics(QStringLiteral("console-round-%1").arg(i));
            window.showPage(SideNavigation::FilesPage);
            QVERIFY(console.isNull());
            QTest::qWait(50);
        }
        QTRY_VERIFY(FolderTabCache::idle());
        recordAboutMetrics("browser-console-after");
        QTest::qWait(2500);
        recordAboutMetrics("browser-console-idle");
    }
    void realRetainedTabLatency(){
        const auto target=qEnvironmentVariable("FRAME_DIAG_RETAINED_DIRECTORY");if(target.isEmpty())QSKIP("Explicit read-only directory diagnostic only");
        QVERIFY2(QFileInfo(target).isDir(),qPrintable(target));QTemporaryDir local;QVERIFY(local.isValid());
        window.setFilesSource(TemplateWindow::FilesSource::Local);auto *files=window.findChild<FilesPage *>();QVERIFY(files);
        auto *browser=files->browser();QVERIFY(browser);QVERIFY(browser->navigate(local.path()));QTRY_VERIFY_WITH_TIMEOUT(browser->settleRestoration(),15000);
        auto *tabs=WindowFolderTabs::forBrowser(browser);QVERIFY(tabs);QVERIFY(tabs->open(target));QTRY_COMPARE_WITH_TIMEOUT(tabs->currentIndex(),1,30000);
        QTRY_VERIFY_WITH_TIMEOUT(browser->settleRestoration(),30000);
        struct PaintProbe final:QObject {FileBrowser *browser=nullptr;QString target;QElapsedTimer clock;qint64 first=-1;
            bool eventFilter(QObject *object,QEvent *event)override{
                if(first<0&&event->type()==QEvent::Paint&&browser->activeView()&&object==browser->activeView()->viewport()&&
                   LocalFiles::pathIdentity(browser->directory())==LocalFiles::pathIdentity(target))first=clock.elapsed();return false;
            }} probe;
        probe.browser=browser;probe.target=target;qApp->installEventFilter(&probe);
        const auto remove=qScopeGuard([&]{qApp->removeEventFilter(&probe);});
        for(const auto mode:{FileBrowser::Mode::Details,FileBrowser::Mode::Tree,FileBrowser::Mode::Tiles}){
            browser->setMode(mode);QTRY_VERIFY_WITH_TIMEOUT(browser->settleRestoration(),30000);
            tabs->activate(0);QTRY_COMPARE_WITH_TIMEOUT(tabs->currentIndex(),0,30000);QTRY_VERIFY_WITH_TIMEOUT(FolderTabCache::idle(),30000);
            for(int round=0;round<3;++round){
                probe.first=-1;probe.clock.restart();tabs->activate(1);QTRY_COMPARE_WITH_TIMEOUT(tabs->currentIndex(),1,30000);
                const auto published=probe.clock.elapsed();QCoreApplication::processEvents();
                qInfo("real-retained-tab mode=%d round=%d published-ms=%lld first-paint-ms=%lld rows=%d",int(mode),round,
                      published,probe.first,browser->activeView()->model()->rowCount(browser->activeView()->rootIndex()));
                tabs->activate(0);QTRY_COMPARE_WITH_TIMEOUT(tabs->currentIndex(),0,30000);QTRY_VERIFY_WITH_TIMEOUT(FolderTabCache::idle(),30000);
            }
            tabs->activate(1);QTRY_COMPARE_WITH_TIMEOUT(tabs->currentIndex(),1,30000);
        }
    }
    void realTreeTabMemoryLifecycle(){
        const auto paths=qEnvironmentVariable("FRAME_DIAG_TAB_DIRECTORIES").split(QDir::listSeparator(),Qt::SkipEmptyParts);
        QVERIFY2(paths.size()>=3,"FRAME_DIAG_TAB_DIRECTORIES requires at least three existing directories");
        for(const auto &path:paths)QVERIFY2(QFileInfo(path).isDir(),qPrintable(path));
        const int rounds=qBound(1,qEnvironmentVariableIntValue("FRAME_DIAG_TAB_ROUNDS"),20);
        const bool allocations=qEnvironmentVariableIntValue("FRAME_MEMORY_ALLOCATION_EVIDENCE")>0;
        window.setFilesSource(TemplateWindow::FilesSource::Local);
        auto *files=window.findChild<FilesPage *>();QVERIFY(files);auto *browser=files->browser();QVERIFY(browser);
        QVERIFY(browser->navigate(QDir::cleanPath(paths.first())));QTRY_VERIFY_WITH_TIMEOUT(browser->settleRestoration(),10000);
        browser->setMode(FileBrowser::Mode::Tree);QTRY_VERIFY_WITH_TIMEOUT(browser->settleRestoration(),10000);
        auto *tabs=WindowFolderTabs::forBrowser(browser);QVERIFY(tabs);
        const auto expandFirst=[&]{
            auto *tree=qobject_cast<QTreeView *>(browser->activeView());if(!tree)return QString();
            const auto root=tree->rootIndex();auto *model=tree->model();if(!model)return QString();
            for(int row=0;row<model->rowCount(root);++row){const auto index=model->index(row,0,root);
                if(index.data(FileModel::FolderRole).toBool()){tree->setExpanded(index,true);return index.data(FileModel::PathRole).toString();}}
            return QString();
        };
        auto expanded=expandFirst();QVERIFY2(!expanded.isEmpty(),qPrintable(QString("No expandable directory in %1").arg(paths.first())));
        QTRY_VERIFY_WITH_TIMEOUT(browser->localFiles()->isDirectoryLoaded(expanded),10000);
        QCoreApplication::processEvents();recordAboutMetrics("tree-tabs-start",0,allocations);
        for(int i=1;i<paths.size();++i){QVERIFY(tabs->open(QDir::cleanPath(paths[i])));
            QTRY_COMPARE_WITH_TIMEOUT(tabs->currentIndex(),i,10000);QTRY_VERIFY_WITH_TIMEOUT(browser->settleRestoration(),10000);
            browser->setMode(FileBrowser::Mode::Tree);QTRY_VERIFY_WITH_TIMEOUT(browser->settleRestoration(),10000);
            expanded=expandFirst();QVERIFY2(!expanded.isEmpty(),qPrintable(QString("No expandable directory in %1").arg(paths[i])));
            QTRY_VERIFY_WITH_TIMEOUT(browser->localFiles()->isDirectoryLoaded(expanded),10000);
            QCoreApplication::processEvents();recordAboutMetrics(QString("tree-tabs-open-%1").arg(i),0,allocations);}
        for(int round=0;round<rounds;++round){
            for(int i=0;i<paths.size();++i){tabs->activate(i);QTRY_COMPARE_WITH_TIMEOUT(tabs->currentIndex(),i,10000);
                QTRY_VERIFY_WITH_TIMEOUT(browser->settleRestoration(),10000);QCoreApplication::processEvents();
                if(round==0&&qEnvironmentVariableIsSet("FRAME_DIAG_TAB_STEPS"))
                    recordAboutMetrics(QString("tree-tabs-first-activate-%1").arg(i),0,allocations);}
            if(!qEnvironmentVariableIsSet("FRAME_DIAG_SKIP_MODE_CHURN"))
                for(const auto mode:{FileBrowser::Mode::Details,FileBrowser::Mode::Tiles,FileBrowser::Mode::Tree}){
                    browser->setMode(mode);QTRY_VERIFY_WITH_TIMEOUT(browser->settleRestoration(),10000);QCoreApplication::processEvents();
                    if(round==0&&qEnvironmentVariableIsSet("FRAME_DIAG_TAB_STEPS"))
                        recordAboutMetrics(QString("tree-tabs-first-mode-%1").arg(int(mode)),0,allocations);}
            recordAboutMetrics(QString("tree-tabs-round-%1").arg(round+1),0,allocations);
        }
        if(qEnvironmentVariableIsSet("FRAME_DIAG_TAB_RESIZE")){
            const QSize original=window.size();
            for(int step=0;step<40;++step){
                window.resize(original+QSize(qMin(step,39-step)*8,0));
                QTest::qWait(20);
            }
            window.resize(original);
            QCoreApplication::processEvents();
            recordAboutMetrics("tree-tabs-after-resize",0,allocations);
        }
        recordAboutMetrics("tree-tabs-before-idle",0,allocations);
        const int idle=qEnvironmentVariableIntValue("FRAME_DIAG_IDLE_SECONDS");
        if(idle>0){QTest::qWait(qBound(1,idle,300)*1000);recordAboutMetrics("tree-tabs-idle",0,allocations);}
        if(qEnvironmentVariableIsSet("FRAME_DIAG_ALLOCATOR_COMPACT")){
            recordAboutMetrics("tree-tabs-before-diagnostic-allocator-compact",0,allocations);
            QElapsedTimer diagnosticClock;diagnosticClock.start();NativeLifecycle::compactAllocator();
            const auto compactNs=diagnosticClock.nsecsElapsed();
            recordAboutMetrics("tree-tabs-after-diagnostic-allocator-compact",compactNs,allocations);
            diagnosticClock.restart();window.repaint();QCoreApplication::processEvents();
            recordAboutMetrics("tree-tabs-after-diagnostic-repaint",diagnosticClock.nsecsElapsed(),allocations);
        }
        while(tabs->count()>1){tabs->close(tabs->count()-1);QTRY_VERIFY_WITH_TIMEOUT(browser->settleRestoration(),10000);}
        recordAboutMetrics("tree-tabs-closed",0,allocations);
    }
    void sourcePageWorkflowLifecycle(){
        const bool allocations=qEnvironmentVariableIntValue("FRAME_MEMORY_ALLOCATION_EVIDENCE")>0;
        recordAboutMetrics("source-pages-cold",0,allocations);
        QList<int> pages{int(SideNavigation::LayoutPage),int(SideNavigation::AboutPage),
                         int(SideNavigation::ComponentLibrary),int(SideNavigation::ItemsPage),
                         int(SideNavigation::FilesPage)};
        const auto diagnosticSequence=qEnvironmentVariable("FRAME_DIAG_PAGE_SEQUENCE");
        if(!diagnosticSequence.isEmpty()){
            pages.clear();
            for(const auto &entry:diagnosticSequence.split(',')){
                bool okay=false;const int page=entry.toInt(&okay);
                if(okay&&page>=SideNavigation::FilesPage&&page<=SideNavigation::ItemsPage)pages.append(page);
            }
            QVERIFY2(!pages.isEmpty(),"FRAME_DIAG_PAGE_SEQUENCE contains no valid page identifiers");
        }
        for(const int page:pages){
            window.showPage(page);QCoreApplication::processEvents();QTest::qWait(100);
            if(page==SideNavigation::ComponentLibrary){
                auto *library=window.findChild<ComponentLibraryPage *>();QVERIFY(library);
                if(!qEnvironmentVariableIsSet("FRAME_DIAG_SKIP_LIBRARY_CHURN")){
                    for(int group=0;group<ComponentLibraryPage::categories().size();++group){
                        library->setCurrentCategory(group);QCoreApplication::processEvents();QTest::qWait(30);
                        recordAboutMetrics(QString("source-library-%1").arg(group),0,allocations);
                    }
                }
            }else if(page==SideNavigation::ItemsPage){
                auto *continueAction=window.findChild<QAction *>("itemsStarfieldContinue");QVERIFY(continueAction);
                if(!qEnvironmentVariableIsSet("FRAME_DIAG_SKIP_ITEMS_CHURN")){
                    continueAction->trigger();
                    QTRY_VERIFY_WITH_TIMEOUT(!window.findChild<QWidget *>("itemsStarfieldOverlay"),5000);
                }
            }
            recordAboutMetrics(QString("source-page-%1").arg(page),0,allocations);
        }
        auto *files=window.findChild<FilesPage *>();QVERIFY(files);
        // Tree, tabs and document preview are contracts of the local browser.
        // Do not let the preceding diagnostic page sequence decide which
        // backing source this part of the acceptance happens to exercise.
        window.setFilesSource(TemplateWindow::FilesSource::Local);
        files=window.findChild<FilesPage *>();QVERIFY(files);
        const auto realBrowserRoot=qEnvironmentVariable("FRAME_DIAG_REAL_BROWSER_ROOT");
        if(!realBrowserRoot.isEmpty()){
            QVERIFY2(files->browser()->navigate(QDir::cleanPath(realBrowserRoot)),
                qPrintable(QStringLiteral("Cannot navigate real browser root: %1").arg(realBrowserRoot)));
            QTRY_VERIFY_WITH_TIMEOUT(files->browser()->settleRestoration(),10000);
            QCoreApplication::processEvents();QTest::qWait(100);
            recordAboutMetrics("source-local-browser",0,allocations);
        }
        files->browser()->setMode(FileBrowser::Mode::Tree);
        QTRY_VERIFY(files->browser()->settleRestoration());QCoreApplication::processEvents();QTest::qWait(100);
        recordAboutMetrics("source-tree",0,allocations);
        QTemporaryDir tabRoot;QVERIFY(tabRoot.isValid());QVERIFY(QDir(tabRoot.path()).mkdir("second"));QVERIFY(QDir(tabRoot.path()).mkdir("third"));
        const auto third=tabRoot.filePath("third");
        QFile previewText(QDir(third).filePath("preview.md"));QVERIFY(previewText.open(QIODevice::WriteOnly));
        previewText.write("# Preview\n\nMemory acceptance content.");previewText.close();
        const auto previewImage=QDir(third).filePath("preview.png");
        QVERIFY(QFile::copy(":/branding/application-512.png",previewImage));
        auto *tabs=WindowFolderTabs::forBrowser(files->browser());QVERIFY(tabs);
        QVERIFY(tabs->open(tabRoot.filePath("second")));QTRY_VERIFY(files->browser()->settleRestoration());
        QVERIFY(tabs->open(third));QTRY_VERIFY(files->browser()->settleRestoration());
        QCOMPARE(tabs->count(),3);QCoreApplication::processEvents();QTest::qWait(100);
        recordAboutMetrics("source-tree-3-tabs",0,allocations);
        auto *preview=files->browser()->findChild<FileDocumentPreview *>();QVERIFY(preview);
        const auto imageView=[&]{return dynamic_cast<ImageView *>(window.findChild<QWidget *>("documentPreviewImage"));};
        const bool textChurn=!qEnvironmentVariableIsSet("FRAME_DIAG_SKIP_TEXT_PREVIEW");
        const bool imageChurn=!qEnvironmentVariableIsSet("FRAME_DIAG_SKIP_IMAGE_PREVIEW");
        const bool modeChurn=!qEnvironmentVariableIsSet("FRAME_DIAG_SKIP_MODE_CHURN");
        if(textChurn||imageChurn){
            preview->setExpanded(true);
            if(textChurn){
                files->browser()->selectIds({previewText.fileName()});
                QTRY_VERIFY_WITH_TIMEOUT(window.findChild<QTextBrowser *>("documentPreviewText"),10000);
                QTRY_VERIFY(window.findChild<QTextBrowser *>("documentPreviewText")->toPlainText().contains("Memory acceptance content."));
                recordAboutMetrics("source-preview-text",0,allocations);
            }
            if(imageChurn){
                files->browser()->selectIds({previewImage});
                QTRY_VERIFY_WITH_TIMEOUT(imageView(),10000);
                QTRY_VERIFY(!imageView()->image().isNull());
                recordAboutMetrics("source-preview-image",0,allocations);
            }
        }
        if(modeChurn){
            for(const auto [mode,stage]:{std::pair{FileBrowser::Mode::Details,"source-mode-details"},
                                         std::pair{FileBrowser::Mode::Tiles,"source-mode-tiles"},
                                         std::pair{FileBrowser::Mode::Tree,"source-mode-tree"}}){
                files->browser()->setMode(mode);QTRY_VERIFY(files->browser()->settleRestoration());
                QCoreApplication::processEvents();QTest::qWait(100);recordAboutMetrics(stage,0,allocations);
            }
        }
        if(textChurn||imageChurn){
            preview->setExpanded(false);
            QTRY_VERIFY(!window.findChild<QTextBrowser *>("documentPreviewText"));
            QTRY_VERIFY(!imageView());
            recordAboutMetrics("source-preview-retired",0,allocations);
        }
        QTRY_COMPARE(DocumentPreview::activeRequests(),0);
        QTRY_COMPARE(DocumentPreview::pendingRequests(),0);
        recordAboutMetrics("source-pages-settled",0,allocations);
        const int idleSeconds=qEnvironmentVariableIntValue("FRAME_DIAG_IDLE_SECONDS");
        if(idleSeconds>0){QTest::qWait(qBound(1,idleSeconds,300)*1000);recordAboutMetrics("source-pages-natural-idle",0,allocations);}
    }
    void documentPreviewUsesProductionEntryAndIndependentHost(){
        AppToast::show(&window,QString::fromUtf16(u"\u63d0\u793a\u5173\u95ed\u9a8c\u6536"));
        QPointer<QWidget> toast=window.findChild<QWidget *>("sharedToastSurface");QVERIFY(toast);
        auto *close=toast->findChild<QAbstractButton *>("sharedToastClose");QVERIFY(close);QTest::mouseClick(close,Qt::LeftButton);QTRY_VERIFY(!toast);
        QTemporaryDir files;QFile source(files.filePath("preview.md"));QVERIFY(source.open(QIODevice::WriteOnly));source.write("# Preview\n\nShared entry **content**.");source.close();
        QImage picture(640,360,QImage::Format_RGB32);picture.fill(Qt::blue);const auto imagePath=files.filePath("picture.png");QVERIFY(picture.save(imagePath));
        window.setFilesSource(TemplateWindow::FilesSource::Local);
        auto *children=ChildWindowHost::forOwner(&window);
        const auto restore=qScopeGuard([&]{children->closeChildren();window.setFilesSource(TemplateWindow::FilesSource::Samples);});
        auto *page=window.findChild<FilesPage *>();QVERIFY(page);auto *browser=page->browser();QVERIFY(browser);
        QVERIFY(browser->navigate(files.path()));QTRY_VERIFY(browser->settleRestoration());browser->selectIds({source.fileName()});
        auto *preview=browser->findChild<FileDocumentPreview *>();QVERIFY(preview);QVERIFY(!browser->window()->findChild<QTextBrowser *>("documentPreviewText"));
        auto *toggle=dynamic_cast<ActionButton *>(browser->window()->findChild<QWidget *>("documentPreviewToggle"));QVERIFY(toggle);toggle->click();
        QPointer<QTextBrowser> body=browser->window()->findChild<QTextBrowser *>("documentPreviewText");QVERIFY(body);QTRY_VERIFY(body->toPlainText().contains("Shared entry content."));
        auto *relocate=dynamic_cast<ActionButton *>(browser->window()->findChild<QWidget *>("documentPreviewPlacement"));QVERIFY(relocate);
        QVERIFY(preview->rightDocked());relocate->click();QTRY_VERIFY(!preview->rightDocked());relocate->click();
        QTRY_VERIFY(preview->rightDocked());QTest::qWait(180);QVERIFY(window.grab().save(artifactDirectory+"/document-preview-normal-right.png"));
        QVERIFY(QDir(files.path()).mkdir("other"));auto *tabs=WindowFolderTabs::forBrowser(browser);QVERIFY(tabs);const int originalTab=tabs->currentIndex();
        QVERIFY(tabs->open(files.filePath("other")));QTRY_COMPARE(browser->directory(),files.filePath("other"));QTRY_VERIFY(browser->settleRestoration());
        auto *panel=browser->window()->findChild<QWidget *>("documentPreviewSurface");QVERIFY(panel);auto *card=panel->parentWidget();QVERIFY(card);auto *hit=card->childAt(panel->mapTo(card,panel->rect().center()));QVERIFY(hit);QVERIFY(hit==panel||panel->isAncestorOf(hit));
        tabs->activate(originalTab);QTRY_COMPARE(browser->directory(),files.path());QTRY_VERIFY(browser->settleRestoration());browser->selectIds({source.fileName()});QTRY_VERIFY(body->toPlainText().contains("Shared entry content."));
        browser->selectIds({files.filePath("other")});QTRY_COMPARE(body->toPlainText(),QString("other/\n"));browser->selectIds({source.fileName()});QTRY_VERIFY(body->toPlainText().contains("Shared entry content."));
        FileBrowser *childBrowser=nullptr;
        auto *child=children->open("document-preview-real-entry","Preview",[&]{auto *content=new FilesPage(nullptr,nullptr,true);childBrowser=content->browser();return content;},QSize(720,560));
        QVERIFY(child);QVERIFY(childBrowser);QVERIFY(QTest::qWaitForWindowExposed(child));QVERIFY(childBrowser->navigate(files.path()));QTRY_VERIFY(childBrowser->settleRestoration());childBrowser->selectIds({source.fileName()});
        auto *childPreview=childBrowser->findChild<FileDocumentPreview *>();QVERIFY(childPreview);childPreview->setExpanded(true);
        QTRY_VERIFY(childBrowser->window()->findChild<QTextBrowser *>("documentPreviewText"));auto *childText=childBrowser->window()->findChild<QTextBrowser *>("documentPreviewText");QTRY_VERIFY(childText->toPlainText().contains("Shared entry content."));
        childBrowser->selectIds({files.filePath("other")});QTRY_COMPARE(childText->toPlainText(),QString("other/\n"));childBrowser->selectIds({source.fileName()});QTRY_VERIFY(childText->toPlainText().contains("Shared entry content."));
        childPreview->setRightDocked(true);QTest::qWait(180);const auto childTextGeometry=childText->geometry();
        childPreview->setExpanded(false);QCOMPARE(childText->geometry(),childTextGeometry);childBrowser->resize(childBrowser->size()+QSize(1,1));
        QTRY_VERIFY(!childBrowser->window()->findChild<QTextBrowser *>("documentPreviewText"));
        childPreview->setExpanded(true);QTRY_VERIFY(childBrowser->window()->findChild<QTextBrowser *>("documentPreviewText"));
        QTRY_VERIFY(childBrowser->window()->findChild<QTextBrowser *>("documentPreviewText")->toPlainText().contains("Shared entry content."));
        for(auto *target:{browser,childBrowser}){
            target->refresh();QTRY_VERIFY(target->settleRestoration());target->selectIds({imagePath});
            const auto image=[&]{return dynamic_cast<ImageView *>(target->window()->findChild<QWidget *>("documentPreviewImage"));};
            QTRY_VERIFY(image()&&!image()->image().isNull());
            auto *lock=target->window()->findChild<QAbstractButton *>("documentPreviewLock");QVERIFY(lock&&lock->isVisible());QCOMPARE(lock->parentWidget(),target->window()->findChild<QWidget *>("documentPreviewSurface"));
            QVERIFY(!target->window()->grab().isNull());QTest::mouseClick(lock,Qt::LeftButton);
            target->selectIds({source.fileName()});QVERIFY(image());QTest::mouseClick(lock,Qt::LeftButton);
            QTRY_VERIFY(target->window()->findChild<QTextBrowser *>("documentPreviewText"));QTRY_VERIFY(target->window()->findChild<QTextBrowser *>("documentPreviewText")->toPlainText().contains("Shared entry content."));
        }
        preview->setExpanded(false);QTRY_VERIFY(!body);
        QPointer<QWidget> retired(child);child->close();QTRY_VERIFY(retired.isNull());QTRY_COMPARE(DocumentPreview::activeRequests(),0);QCOMPARE(DocumentPreview::pendingRequests(),0);
    }
    void imageCodecPathsMatchTheNormalEntryAndItsHelper(){
        QTemporaryDir files;const auto path=files.filePath("ordinary.jpg");
        QImage fixture(64,32,QImage::Format_RGB32);fixture.fill(Qt::blue);
        qInfo()<<"normal-image-plugin-paths"<<QCoreApplication::libraryPaths()<<QImageReader::supportedImageFormats();
        QVERIFY(fixture.save(path,"JPEG"));
        QImageReader reader(path);const auto parentSize=reader.size();QSize helperSize;
        QThreadPool pool;pool.start([&]{helperSize=FileShellCommands::readImageSizeInWorker(path,std::make_shared<std::atomic_bool>(false));});
        QVERIFY(pool.waitForDone(10000));
        qInfo()<<"normal-image-codecs"<<QCoreApplication::libraryPaths()<<QImageReader::supportedImageFormats()<<parentSize<<reader.errorString()<<helperSize;
        QVERIFY(parentSize.isValid());QCOMPARE(helperSize,parentSize);
        for(const auto colorSpace:{QColorSpace(QColorSpace::SRgb),QColorSpace(QColorSpace::DisplayP3)}){
            const auto png=files.filePath("alpha.png");
            QImage alpha(129,93,QImage::Format_ARGB32);alpha.setColorSpace(colorSpace);
            for(int y=0;y<alpha.height();++y)for(int x=0;x<alpha.width();++x)
                alpha.setPixel(x,y,qRgba(x*7%256,y*11%256,(x+y)*13%256,(x*17+y*5)%256));
            QVERIFY(alpha.save(png,"PNG"));
            QImageReader reference(png);reference.setAutoTransform(true);
            reference.setScaledSize(alpha.size().scaled(37,37,Qt::KeepAspectRatio));
            const auto expected=FileThumbnailCache::compactPreview(reference.read().convertToFormat(QImage::Format_ARGB32_Premultiplied));QVERIFY(!expected.isNull());
            QImage actual;pool.start([&]{actual=FileShellCommands::readThumbnailInWorker(png,37,std::make_shared<std::atomic_bool>(false),true);});
            QVERIFY(pool.waitForDone(10000));QCOMPARE(actual,expected);
        }
    }
void mixedUserOperationsKeepResourceLifetimesBounded(){
    const auto root=qEnvironmentVariable("FRAME_MIXED_FIXTURES");
    if(root.isEmpty())QSKIP("Explicit generated mixed-workload fixtures required");
    QDir corpus(root);QFile manifest(corpus.filePath("workload.json"));QVERIFY(manifest.open(QIODevice::ReadOnly));
    const auto input=QJsonDocument::fromJson(manifest.readAll()).object();
    QCOMPARE(input.value("imagePathsPerGroup").toInt(),128);
    const auto directories=input.value("expanded").toArray();QCOMPARE(directories.size(),64);
    QVERIFY(!qEnvironmentVariableIsSet("FRAME_MEMORY_CACHE_ABLATION"));
    auto *performance=PerformancePolicy::instance();
    QVERIFY(performance->unlock(qEnvironmentVariable("FRAMELESS_DEVELOPER_PASSWORD",QStringLiteral("code"))));
    QVERIFY(performance->setAutoTrim(false));
    QVERIFY(!performance->autoTrim());
    ProcessStatsBackend stats;QJsonArray samples,tabSwitchMs;QElapsedTimer wall;wall.start();
    qint64 previousBeat=0,maxBeatGap=0;int beats=0;std::function<void()> readinessProbe;
    QTimer heartbeat;heartbeat.setInterval(10);
    connect(&heartbeat,&QTimer::timeout,&heartbeat,[&]{const auto now=wall.elapsed();
        if(previousBeat)maxBeatGap=qMax(maxBeatGap,now-previousBeat);previousBeat=now;++beats;if(readinessProbe)readinessProbe();});
    heartbeat.start();
    const auto browser=[&]()->FileBrowser *{auto *page=window.findChild<FilesPage *>();return page?page->browser():nullptr;};
    const auto record=[&](const QString &stage,int cycle){
        QJsonObject row=QJsonObject::fromVariantMap(stats.sample(false,true,false).value("memoryDetails").toMap());
        row["stage"]=stage;row["cycle"]=cycle;row["elapsedMs"]=wall.elapsed();row["epochMs"]=QDateTime::currentMSecsSinceEpoch();
        row["widgetCount"]=QApplication::allWidgets().size();row["heartbeats"]=beats;row["maxHeartbeatGapMs"]=maxBeatGap;
        if(qEnvironmentVariableIntValue("FRAME_MEMORY_WIDGET_CLASSES")>0){
            QHash<QString,int> widgetClasses;
            for(const auto *widget:QApplication::allWidgets())++widgetClasses[QString::fromLatin1(widget->metaObject()->className())];
            QJsonObject classCounts;for(auto it=widgetClasses.cbegin();it!=widgetClasses.cend();++it)classCounts[it.key()]=it.value();
            row["widgetClasses"]=classCounts;
        }
        row["previewBytes"]=FileThumbnailCache::memoryBytes();row["previewJobs"]=TileThumbnails::activeWorkerJobs();
        if(qEnvironmentVariableIsSet("FRAME_WORKLOAD_HELPER_ATTRIBUTION")){
            qint64 demanded=0;for(auto *top:QApplication::topLevelWidgets())for(auto *owner:top->findChildren<TileThumbnails *>())demanded+=owner->cachedBytes();
            row["visiblePreviewBytes"]=demanded;
        }
        row["systemIconBytes"]=SystemFileIcons::instance()->cachedBytes();row["nativeMenuIconBytes"]=Icons::nativeMenuIconCacheBytes();
        row["materialBytes"]=PixelPaint::materialCacheBytes();row["glyphBytes"]=RasterIcons::memoryBytes();
        row["shadowCpuBytes"]=NativeShadowBitmap::liveBytes();
        int paths=0;for(auto *top:QApplication::topLevelWidgets())
            for(auto *watch:top->findChildren<DirectoryMonitor *>())paths+=watch->paths().size();
        row["visibleAndHiddenWidgetWatchPaths"]=paths;samples.append(row);
        qInfo().noquote()<<"mixed-memory-checkpoint"<<QJsonDocument(row).toJson(QJsonDocument::Compact);
    };
    window.setFilesSource(TemplateWindow::FilesSource::Local);
    window.showPage(SideNavigation::FilesPage);QTRY_VERIFY(browser());record("mixed-start",-1);
    auto *children=ChildWindowHost::forOwner(&window);
    const auto retire=qScopeGuard([&]{children->closeChildren();});
    const bool single=qEnvironmentVariableIntValue("FRAME_MEMORY_SINGLE_WINDOW")>0;
    for(int cycle=0;cycle<2;++cycle){
        QVERIFY(browser()->navigate(corpus.filePath("tree")));QTRY_VERIFY(browser()->settleRestoration());
        browser()->setMode(FileBrowser::Mode::Tree);QTRY_VERIFY(browser()->settleRestoration());auto *tree=qobject_cast<FileTree *>(browser()->activeView());QVERIFY(tree);
        for(const auto &entry:directories){
            const auto path=corpus.filePath(entry.toString());
            const auto find=[&]{return tree->model()->match(tree->model()->index(0,0,tree->rootIndex()),
                FileModel::IdentityRole,path,1,Qt::MatchExactly|Qt::MatchRecursive);};
            QTRY_VERIFY(!find().isEmpty());tree->setExpanded(find().first(),true);
            QTRY_VERIFY(browser()->localFiles()->isDirectoryLoaded(path));
        }
        tree->verticalScrollBar()->setValue(tree->verticalScrollBar()->maximum());record("tree-expanded",cycle);
        tree->collapseAllItems();QCoreApplication::processEvents();record("tree-collapsed",cycle);
        // Follow the production asynchronous admission and actual Show receipt.
        // No user commands/clipboard/files are changed.
        for(int menuRound=0;menuRound<3;++menuRound){
            int shown=0;QPointer<QMenu> retired;
            MenuShowProbe probe;probe.owner=window.findChild<FilesPage *>();
            probe.shown=[&](QMenu *menu){
                ++shown;retired=menu;
                QMetaObject::invokeMethod(menu,[menu]{menu->close();},Qt::QueuedConnection);
            };
            qApp->installEventFilter(&probe);
            const auto removeProbe=qScopeGuard([&]{qApp->removeEventFilter(&probe);});
            tree->customContextMenuRequested(QPoint(20,20));QTRY_COMPARE(shown,1);
            QTRY_VERIFY(retired.isNull());
            QCoreApplication::sendPostedEvents(nullptr,QEvent::DeferredDelete);
        }
        record("menus-retired",cycle);
        for(const auto &group:{QString("images"),QString("exr")}){
            QVERIFY(browser()->navigate(corpus.filePath(group)));QTRY_VERIFY(browser()->settleRestoration());
            QCOMPARE(LocalFiles::pathIdentity(browser()->directory()),LocalFiles::pathIdentity(corpus.filePath(group)));
            browser()->setMode(FileBrowser::Mode::Tiles);QTRY_VERIFY(browser()->settleRestoration());browser()->setZoom(100);
            auto *tiles=qobject_cast<FileTiles *>(browser()->activeView());QVERIFY(tiles);
            QTRY_COMPARE(tiles->model()->rowCount(tiles->rootIndex()),128);
            QSet<QString> observed;const int screens=qMax(1,(tiles->verticalScrollBar()->maximum()+tiles->viewport()->height()-1)/tiles->viewport()->height());
            for(int screen=0;screen<=screens;++screen){
                tiles->verticalScrollBar()->setValue(qMin(tiles->verticalScrollBar()->maximum(),screen*tiles->viewport()->height()));
                QCoreApplication::processEvents();
                const int side=qCeil(FileDelegate::tileMetrics(tiles->property("fileZoom").toInt()).artwork*tiles->viewport()->devicePixelRatioF());
                const auto ready=[&]{bool result=true;
                    for(int row=0;row<tiles->model()->rowCount(tiles->rootIndex());++row){
                        const auto index=tiles->model()->index(row,tiles->modelColumn(),tiles->rootIndex());
                        if(!tiles->visualRect(index).intersects(tiles->viewport()->rect()))continue;
                        const auto path=index.data(FileModel::IdentityRole).toString();
                        observed.insert(path);result&=!tiles->thumbnail(index,side).isNull();
                    }return result;};
                const bool complete=QTest::qWaitFor(ready,30000);
                if(!complete){
                    record(group+"-missing-preview",cycle);
                    qWarning()<<"mixed-image-codecs"<<QCoreApplication::libraryPaths()<<QImageReader::supportedImageFormats();
                    for(int row=0;row<tiles->model()->rowCount(tiles->rootIndex());++row){
                        const auto index=tiles->model()->index(row,tiles->modelColumn(),tiles->rootIndex());
                        if(!tiles->visualRect(index).intersects(tiles->viewport()->rect()))continue;
                        qWarning()<<"mixed-preview-receipt"<<index.data(FileModel::PathRole)<<tiles->thumbnail(index,128).size()
                            <<tiles->isVisible()<<tiles->visualRect(index)<<tiles->findChild<TileThumbnails *>()->runningJobs();
                    }
                }
                QVERIFY(complete);
                if(FileThumbnailCache::memoryBytes()>FileThumbnailCache::MemoryLimit)qWarning()<<"thumbnail-budget-exceeded"<<FileThumbnailCache::memoryBytes()<<"prepared"<<FileThumbnailCache::preparedMemoryBytes(browser())<<"visible"<<tiles->findChild<TileThumbnails *>()->cachedBytes();
                QVERIFY(FileThumbnailCache::memoryBytes()<=FileThumbnailCache::MemoryLimit);
                QVERIFY(TileThumbnails::activeWorkerJobs()<=TileThumbnails::MaximumWorkerJobs);record(group+"-screen",cycle);
            }
            QVERIFY(observed.size()>80);record(group+"-all-screens",cycle);
            tiles->verticalScrollBar()->setValue(0);QCoreApplication::processEvents();
            QTRY_COMPARE_WITH_TIMEOUT(TileThumbnails::activeWorkerJobs(),0,15000);
            record(group+"-before-resize",cycle);
            const auto originalSize=window.size();QElapsedTimer resizing;resizing.start();
            for(int step=0;step<80;++step){
                window.resize(originalSize.width()+(step<40?step:79-step)*4,originalSize.height());
                QCoreApplication::processEvents();
            }
            window.resize(originalSize);QCoreApplication::processEvents();
            record(group+"-after-resize-"+QString::number(resizing.elapsed())+"ms",cycle);
            QTRY_COMPARE_WITH_TIMEOUT(TileThumbnails::activeWorkerJobs(),0,15000);
            QTest::qWait(1000);record(group+"-resize-settled",cycle);
            // Cancel outstanding work through the real mode/navigation path.
            tiles->verticalScrollBar()->setValue(0);browser()->setZoom(400);
            QCoreApplication::processEvents();QPointer<QWidget> retired=tiles;
            browser()->setMode(FileBrowser::Mode::Details);QVERIFY(retired.isNull());
            QTRY_COMPARE_WITH_TIMEOUT(TileThumbnails::activeWorkerJobs(),0,15000);
            browser()->setMode(FileBrowser::Mode::Tree);QTRY_VERIFY(browser()->settleRestoration());browser()->setMode(FileBrowser::Mode::Tiles);QTRY_VERIFY(browser()->settleRestoration());
            QCOMPARE(LocalFiles::pathIdentity(browser()->directory()),LocalFiles::pathIdentity(corpus.filePath(group)));
            record(group+"-mode-reentry",cycle);
        }
        qInfo()<<"mixed-tab-before-pages"<<QFileInfo(browser()->directory()).fileName();
        for(int page:{int(SideNavigation::LayoutPage),int(SideNavigation::AboutPage),int(SideNavigation::ComponentLibrary),int(SideNavigation::FilesPage)}){
            window.showPage(page);QCoreApplication::processEvents();
            if(page==SideNavigation::ComponentLibrary){auto *library=window.findChild<ComponentLibraryPage *>();QVERIFY(library);
                for(int category=0;category<ComponentLibraryPage::categories().size();++category){library->setCurrentCategory(category);QCoreApplication::processEvents();}}
        }
        QTRY_VERIFY(browser());QTRY_VERIFY(browser()->settleRestoration());record("same-state-after-pages",cycle);
        auto *tabs=WindowFolderTabs::forBrowser(browser());QVERIFY(tabs);
        const int originalTabs=tabs->count();qInfo()<<"mixed-tab-after-pages"<<QFileInfo(browser()->directory()).fileName()<<QFileInfo(tabs->stateAt(tabs->currentIndex()).directory).fileName();
        QVERIFY(tabs->open(corpus.filePath("images")));QTRY_VERIFY(browser()->settleRestoration());qInfo()<<"mixed-tab-after-images"<<QFileInfo(tabs->stateAt(0).directory).fileName()<<QFileInfo(browser()->directory()).fileName();
        QVERIFY(tabs->open(corpus.filePath("tree")));QTRY_VERIFY(browser()->settleRestoration());qInfo()<<"mixed-tab-after-tree"<<QFileInfo(tabs->stateAt(0).directory).fileName()<<QFileInfo(browser()->directory()).fileName();
        QCOMPARE(tabs->count(),originalTabs+2);
        QHash<QString,int> tabIndexes;
        for(int index=0;index<tabs->count();++index)tabIndexes.insert(QFileInfo(tabs->stateAt(index).directory).fileName(),index);
        if(!tabIndexes.contains("exr"))qWarning()<<"mixed-tab-identities"<<tabIndexes.keys()<<"browser"<<QFileInfo(browser()->directory()).fileName()<<"original-tabs"<<originalTabs;
        QVERIFY(tabIndexes.contains("exr"));QVERIFY(tabIndexes.contains("images"));QVERIFY(tabIndexes.contains("tree"));
        for(int round=0;round<6;++round)for(const auto &name:{QString("images"),QString("exr"),QString("tree")}){
            QElapsedTimer switching;switching.start();tabs->activate(tabIndexes.value(name));const auto activated=switching.elapsed();
            qint64 observedReady=-1;
            const auto visibleReady=[&]{auto *tiles=qobject_cast<FileTiles *>(browser()->activeView());if(!tiles||browser()->mode()!=FileBrowser::Mode::Tiles||tiles->model()->rowCount(tiles->rootIndex())!=128)return false;bool visible=false;
                for(int row=0;row<tiles->model()->rowCount(tiles->rootIndex());++row){const auto item=tiles->model()->index(row,tiles->modelColumn(),tiles->rootIndex());
                    if(!tiles->visualRect(item).intersects(tiles->viewport()->rect()))continue;
                    const int side=qCeil(FileDelegate::tileMetrics(tiles->property("fileZoom").toInt()).artwork*tiles->viewport()->devicePixelRatioF());
                    visible=true;if(tiles->thumbnail(item,side).isNull())return false;}
                return visible;};
            readinessProbe=[&]{if(observedReady<0&&tabs->currentIndex()==tabIndexes.value(name)&&browser()->settleRestoration()&&(name=="tree"||visibleReady()))observedReady=switching.elapsed();};
            QTRY_VERIFY(browser()->settleRestoration());const auto settled=switching.elapsed();
            if(name!="tree"){
                browser()->setMode(FileBrowser::Mode::Tiles);QTRY_VERIFY(browser()->settleRestoration());
                auto *tiles=qobject_cast<FileTiles *>(browser()->activeView());QVERIFY(tiles);QTRY_COMPARE(tiles->model()->rowCount(tiles->rootIndex()),128);
                QTRY_VERIFY_WITH_TIMEOUT(visibleReady(),60000);
            }
            if(observedReady<0)observedReady=switching.elapsed();readinessProbe={};
            tabSwitchMs.append(QJsonObject{{"cycle",cycle},{"round",round},{"tab",name},{"activationMs",activated},
                {"settledMs",settled},{"readyMs",switching.elapsed()},{"firstObservedReadyMs",observedReady}});
            record("tab-"+name+"-round-"+QString::number(round),cycle);
        }
        while(tabs->count()>originalTabs)tabs->close(tabs->count()-1);
        QCOMPARE(tabs->count(),originalTabs);QTRY_VERIFY(browser()->settleRestoration());
        QTRY_COMPARE_WITH_TIMEOUT(TileThumbnails::activeWorkerJobs(),0,15000);record("tabs-retired",cycle);
        if(!single){
            const int configured=qEnvironmentVariableIntValue("FRAME_MEMORY_WINDOW_COUNT");
            const int totalWindows=configured>0?qBound(2,configured,16):8;
            QList<QPointer<FramelessWindow>> opened;
            for(int index=0;index<totalWindows-1;++index){FileBrowser::State state;state.directory=corpus.filePath("exr");
                auto *child=children->open(QString("mixed-memory-%1").arg(index),"Owned mixed workload",
                    [state]{return new FilesPage(nullptr,nullptr,true,FilesPage::Presentation::Browser,&state,false);},
                    QSize(640+(index%4)*55,520+(index%3)*45));
                QVERIFY(child);opened.append(child);QVERIFY(QTest::qWaitForWindowExposed(child));
                auto *childPage=child->findChild<FilesPage *>();QVERIFY(childPage);auto *childBrowser=childPage->browser();QVERIFY(childBrowser);
                QTRY_VERIFY(childBrowser->settleRestoration());childBrowser->setMode(FileBrowser::Mode::Tiles);QTRY_VERIFY(childBrowser->settleRestoration());childBrowser->setZoom(100);
                auto *childTiles=qobject_cast<FileTiles *>(childBrowser->activeView());QVERIFY(childTiles);QTRY_COMPARE(childTiles->model()->rowCount(childTiles->rootIndex()),128);
                const int maximum=childTiles->verticalScrollBar()->maximum();
                childTiles->verticalScrollBar()->setValue(maximum?maximum*(index+1)/(totalWindows-1):0);QCoreApplication::processEvents();
                const auto previewsReady=[&]{
                    bool visible=false;
                    for(int row=0;row<childTiles->model()->rowCount(childTiles->rootIndex());++row){
                        const auto item=childTiles->model()->index(row,childTiles->modelColumn(),childTiles->rootIndex());
                        if(!childTiles->visualRect(item).intersects(childTiles->viewport()->rect()))continue;
                        const int side=qCeil(FileDelegate::tileMetrics(childTiles->property("fileZoom").toInt()).artwork*childTiles->viewport()->devicePixelRatioF());
                        visible=true;if(childTiles->thumbnail(item,side).isNull())return false;
                    }
                    return visible;
                };
                QTRY_VERIFY_WITH_TIMEOUT(previewsReady(),60000);
            }
            for(const auto child:opened){
                auto *tiles=child?child->findChild<TileThumbnails *>():nullptr;QVERIFY(tiles);
                QTRY_COMPARE_WITH_TIMEOUT(tiles->runningJobs(),0,60000);
            }
            QTRY_COMPARE_WITH_TIMEOUT(TileThumbnails::activeWorkerJobs(),0,60000);
            record(QString::number(totalWindows)+"-live-windows-preview-complete",cycle);
            for(auto child:opened){child->close();QTRY_VERIFY(child.isNull());}
            record("children-destroyed",cycle);
        }
    }
    QTRY_COMPARE_WITH_TIMEOUT(TileThumbnails::activeWorkerJobs(),0,15000);
    QTest::qWait(1000);record("settled-one-second",2);QTest::qWait(32000);record("natural-idle-32-seconds",2);
    const auto output=qEnvironmentVariable("FRAME_MIXED_MEMORY_REPORT");QVERIFY(!output.isEmpty());
    const int configured=qEnvironmentVariableIntValue("FRAME_MEMORY_WINDOW_COUNT");
    const int liveWindowTarget=single?1:(configured>0?qBound(2,configured,16):8);
    const QJsonObject report{{"fixtureRoot",root},{"singleMainWindow",single},{"liveWindowTarget",liveWindowTarget},{"autoTrim",false},
        {"fixtureDiversity",input.value("uniqueImageContentsClaim")},{"mainProcessSamples",samples},{"tabSwitchMs",tabSwitchMs},
        {"peakSemantics","main process checkpoints; helper aggregate/exact peak requires separate owned-process-tree instrumentation"},
        {"radianceFormatScope","HDR included in visible preview readiness; streaming native codec and persistent-cache replay have separate contracts"},
        {"restartScope","in-process reentry only; separate cold-process persistent-cache replay required"}};
    QSaveFile file(output);QVERIFY(file.open(QIODevice::WriteOnly));const auto bytes=QJsonDocument(report).toJson();
    QCOMPARE(file.write(bytes),bytes.size());QVERIFY(file.commit());
}

    void independentBrowserCanonicalizesItsTitleKeyAndInitialSize(){
        auto *children=ChildWindowHost::forOwner(&window);
        const auto close=qScopeGuard([&]{children->closeChildren();});
        FileBrowser::State state;
#ifdef Q_OS_WIN
        state.directory="::{20D04FE0-3AEA-1069-A2D8-08002B30309D}/";
#endif
        FilesPage::openDirectory(&window,state);
        FramelessWindow *child=nullptr;
        for(auto *top:QApplication::topLevelWidgets())if(top->property("childWindowKey")=="browser:")child=qobject_cast<FramelessWindow *>(top);
        QVERIFY(child);QVERIFY(QTest::qWaitForWindowExposed(child));QVERIFY(!child->windowTitle().startsWith("::{"));QVERIFY(!child->windowTitle().isEmpty());
        auto *page=child->findChild<FilesPage *>();QVERIFY(page);QVERIFY(page->browser()->directory().isEmpty());
        const auto available=child->screen()->availableGeometry().size();
        QCOMPARE(child->width(),qMin(820,qMax(child->minimumWidth(),available.width()*7/10)));
        QCOMPARE(child->height(),qMin(640,qMax(child->minimumHeight(),available.height()*4/5)));
        const auto same=child;const auto count=children->windowCount();state.directory.clear();FilesPage::openDirectory(&window,state);
        QCOMPARE(children->windowCount(),count);QCOMPARE(child,same);QPointer<QWidget> retired=child;child->close();QTRY_VERIFY(retired.isNull());
    }
    void independentWindowPastePublishesRowsBeforeItsOwnSuccessToast(){
        window.setFilesSource(TemplateWindow::FilesSource::Local);
        auto *children=ChildWindowHost::forOwner(&window);const auto restore=qScopeGuard([&]{children->closeChildren();window.setFilesSource(TemplateWindow::FilesSource::Samples);});
        QTemporaryDir source,destination;FileBrowser::State state;state.directory=destination.path();FilesPage::openDirectory(&window,state);
        FilesPage *target=nullptr;QTRY_VERIFY(([&]{for(auto *top:QApplication::topLevelWidgets())if(top!=&window)if(auto *page=top->findChild<FilesPage *>();page&&page->browser()->directory()==destination.path())target=page;return target!=nullptr;})());
        QVERIFY(QTest::qWaitForWindowExposed(target->window()));QPointer<FilesPage> retired=target;auto *browser=target->browser();browser->localFiles()->setWatchingEnabled(false);QTRY_VERIFY(browser->settleRestoration());
        const int rootToasts=window.findChildren<QWidget *>("sharedToastSurface",Qt::FindDirectChildrenOnly).size();recordAboutMetrics("independent-paste-before");
        for(int mode=0;mode<3;++mode){
            browser->setMode(FileBrowser::Mode(mode));QTRY_COMPARE(browser->activeView()->model()->rowCount(browser->activeView()->rootIndex()),mode);
            const auto path=source.filePath(QString("payload-%1.txt").arg(mode));QFile file(path);QVERIFY(file.open(QIODevice::WriteOnly));file.write("real entry paste\n");file.close();
            bool visibleAtSuccess=false;const auto connection=connect(browser->localFiles(),&LocalFiles::operationFinished,target,[&](bool ok,const QString &){visibleAtSuccess=ok&&browser->activeView()->model()->rowCount(browser->activeView()->rootIndex())==mode+1;});const auto disconnect=qScopeGuard([&]{QObject::disconnect(connection);});
            QSignalSpy ready(browser->localFiles(),&LocalFiles::operationFinished);QMimeData mime;mime.setUrls({QUrl::fromLocalFile(path)});
            QVERIFY(browser->localFiles()->dropMimeData(&mime,Qt::CopyAction,-1,-1,browser->localFiles()->index(destination.path())));QTRY_COMPARE(ready.size(),1);QVERIFY(visibleAtSuccess);
            auto *toast=target->window()->findChild<QLabel *>("sharedToastText");QVERIFY(toast);QCOMPARE(toast->text(),ready.last()[1].toString());
            QCOMPARE(window.findChildren<QWidget *>("sharedToastSurface",Qt::FindDirectChildrenOnly).size(),rootToasts);
        }
        QVERIFY(children->closeChildren());QCoreApplication::sendPostedEvents(nullptr,QEvent::DeferredDelete);QTRY_VERIFY(retired.isNull());recordAboutMetrics("independent-paste-after");
    }
    void fileContextCommandsKeepTheirRowsAndRetireAcrossRealEntryCycles(){
        window.setFilesSource(TemplateWindow::FilesSource::Local);
        const auto restoreSource=qScopeGuard([&]{window.setFilesSource(TemplateWindow::FilesSource::Samples);});
        QTemporaryDir files;QVERIFY(QDir(files.path()).mkdir("Folder"));QFile fixture(files.filePath("sample.md"));QVERIFY(fixture.open(QIODevice::WriteOnly));fixture.write("acceptance\n");fixture.close();
        window.showPage(SideNavigation::FilesPage);auto *page=window.findChild<FilesPage *>();QVERIFY(page);auto *browser=page->browser();QVERIFY(browser->navigate(files.path()));
        window.show();window.raise();window.activateWindow();QVERIFY(QTest::qWaitForWindowActive(&window));
        QTRY_VERIFY(browser->settleRestoration());
        QTRY_COMPARE(browser->activeView()->model()->rowCount(browser->activeView()->rootIndex()),2);
        recordAboutMetrics("file-menu-before");const int baseline=window.findChildren<QObject *>().size();
        QStringList retainedOrder;
        const bool previousTheme=Theme::dark;const auto restoreTheme=qScopeGuard([&]{Theme::setDark(previousTheme);});
        for(int cycle=0;cycle<12;++cycle){
            Theme::setDark(cycle>=6);
            browser->setMode(FileBrowser::Mode(cycle%3));auto *view=browser->activeView();QTRY_COMPARE(view->model()->rowCount(view->rootIndex()),2);
            const auto path=files.filePath(cycle%2?"Folder":"sample.md");browser->selectIds({path});QModelIndex hit;
            for(int row=0;row<2;++row){auto index=view->model()->index(row,0,view->rootIndex());if(index.data(FileModel::IdentityRole)==path)hit=index;}
            QVERIFY(hit.isValid());view->doItemsLayout();bool inspected=false;QPointer<QMenu> retired;QPointer<QAbstractButton> retiredButton;QElapsedTimer admission;admission.start();
            MenuShowProbe probe;probe.owner=page;probe.shown=[&](QMenu *menu){QMetaObject::invokeMethod(menu,[&,menu]{
                const auto close=qScopeGuard([menu]{menu->close();});
                qInfo()<<"file-menu-admission-ns"<<cycle<<admission.nsecsElapsed();
                retired=menu;auto *shared=dynamic_cast<AppMenu *>(menu);QVERIFY(shared);const auto sequence=shared->rowOrder();QVERIFY(sequence.contains("propertiesMenuSnapshot"));
                if(cycle>0)QVERIFY(sequence.indexOf("linkMenuSnapshot+pasteMenuSnapshot")>sequence.indexOf("propertiesMenuSnapshot"));
                QAction *openWith=nullptr;for(auto *action:shared->actions())if(action->isVisible()&&action->property("openWithCommand").toBool()){QVERIFY(!openWith);openWith=action;}
                auto *shell=page->findChild<FileShellCommands *>();QVERIFY(shell);if(!shell->rootReady()&&!shell->failed())QVERIFY(shared->isVisible());bool applicable=false;
                for(const auto &value:shell->currentRows())applicable|=value.toMap().value("openWith").toBool();
                if(shell->ready())QCOMPARE(bool(openWith),applicable);
                if(openWith){QVERIFY(openWith->isEnabled());QVERIFY(openWith->menu());QCOMPARE(openWith->property("glyph").toString(),QString("more"));QVERIFY(!openWith->icon().isNull());}
                auto *archive=shared->findChild<QMenu *>("archiveContextMenu");QVERIFY(archive);QCOMPARE(archive->menuAction()->property("glyph").toString(),QString("archive"));
                for(auto *button:shared->findChildren<QAbstractButton *>())if(button->objectName()=="linkMenuSnapshotButton")retiredButton=button;
                QVERIFY(retiredButton);const int objects=shared->findChildren<QObject *>().size();
                QElapsedTimer reorder;reorder.start();const auto pair="linkMenuSnapshot+pasteMenuSnapshot";QVERIFY(shared->moveRow(pair,{}));QCOMPARE(shared->rowOrder().last(),QString(pair));
                qInfo()<<"file-menu-reorder-ns"<<cycle<<reorder.nsecsElapsed();
                QCOMPARE(shared->findChildren<QObject *>().size(),objects);retainedOrder=shared->rowOrder();recordAboutMetrics(QString("file-menu-live-%1").arg(cycle));
                if(cycle==0||cycle==6)QVERIFY(shared->grab().save(QDir(artifactDirectory).filePath(QString("browser-menu-%1-%2.png").arg(QSysInfo::kernelType(),cycle?"dark":"light"))));
                inspected=true;menu->close();
            },Qt::QueuedConnection);};qApp->installEventFilter(&probe);
            const auto point=view->visualRect(hit).center();QContextMenuEvent context(QContextMenuEvent::Mouse,point,view->viewport()->mapToGlobal(point));QApplication::sendEvent(view->viewport(),&context);
            QTRY_VERIFY_WITH_TIMEOUT(inspected,15000);QCoreApplication::sendPostedEvents(nullptr,QEvent::DeferredDelete);QVERIFY(retired.isNull());QVERIFY(retiredButton.isNull());
            recordAboutMetrics(QString("file-menu-after-%1").arg(cycle));QVERIFY(window.findChildren<QObject *>().size()<=baseline+24);
        }
        QVERIFY(!retainedOrder.isEmpty());
    }
    void nightHaloSettingsSnapshot(){
        const bool previous=Theme::dark;const int page=window.currentPage();
        const auto restore=qScopeGuard([&]{window.showPage(page);Theme::setDark(previous);});
        window.showPage(SideNavigation::LayoutPage);Theme::setDark(true);QCoreApplication::processEvents();
        QVERIFY(window.grab().save(artifactDirectory+"/night-halo-settings.png"));
    }
    void componentLibrarySharedExtensionsUseProductionEntry(){
        window.showPage(SideNavigation::ComponentLibrary);auto *library=window.findChild<ComponentLibraryPage *>();QVERIFY(library);
        library->setCurrentCategory(0);QWidget *slide=nullptr;
        for(auto *widget:library->findChildren<QWidget *>("libraryControl"))if(widget->property("catalogVariant")=="entry-slide")slide=widget;
        QVERIFY(slide);auto *command=slide->findChild<QAbstractButton *>();QVERIFY(command);click(command);
        QTRY_VERIFY(library->findChild<QWidget *>("sharedEntrySlide"));QTRY_VERIFY(!library->findChild<QWidget *>("sharedEntrySlide"));
        library->setCurrentCategory(1);TextInput *drop=nullptr;
        for(auto *widget:library->findChildren<QLineEdit *>())if(widget->property("catalogVariant")=="local-file-drop")drop=dynamic_cast<TextInput *>(widget);
        QVERIFY(drop);QVERIFY(drop->findChild<QObject *>("sharedLocalFileDrop"));
        library->setCurrentCategory(7);FileTable *table=nullptr;
        for(auto *widget:library->findChildren<FileTable *>())if(widget->property("catalogVariant")=="table-row-commands")table=widget;
        QVERIFY(table);QVERIFY(table->model()->rowCount()>0);QPointer<QWidget> retired=library;window.showPage(SideNavigation::FilesPage);QTRY_VERIFY(retired.isNull());
    }
    void componentLibraryUsesRealControlsAndReleasesEveryGroup(){
        const int previousScale=Theme::scalePercent();const bool previousDark=Theme::dark;
        const auto restore=qScopeGuard([&]{window.showPage(0);Theme::setScalePercent(previousScale);Theme::setDark(previousDark);});
        int settled=-1;
        for(int cycle=0;cycle<3;++cycle){
            Theme::setDark(cycle%2);Theme::setScalePercent(cycle==2?150:100);
            auto *navigation=window.findChild<QAbstractButton *>("navigationPage3");QVERIFY(navigation);
            click(navigation);QTRY_COMPARE(window.currentPage(),int(SideNavigation::ComponentLibrary));
            auto *page=window.findChild<QWidget *>("componentLibraryPage");QVERIFY(dynamic_cast<ComponentLibraryPage *>(page));
            QPointer<QWidget> alive=page;
            auto *selector=page->findChild<QComboBox *>("componentLibraryCategory");QVERIFY(dynamic_cast<OptionSelect *>(selector));
            QCOMPARE(selector->count(),9);
            InteractiveGeometryProbe geometry(page);
            const auto buttons=page->findChildren<QAbstractButton *>("libraryControl");
            int materials[3]={0,0,0};
            QSet<QString> variants;QSet<QPair<int,int>> materialVariants;int icons=0,checked=0,disabled=0;
            for(auto *widget:buttons){
                QVERIFY(dynamic_cast<ActionButton *>(widget));
                const auto variant=widget->property("catalogVariant").toString();
                if(!variant.isEmpty()){QVERIFY(!variants.contains(variant));variants.insert(variant);}
                else if(widget->property("libraryMaterial").isValid()){
                    const auto material=widget->property("libraryMaterial").toInt(),appearance=widget->property("libraryAppearance").toInt();
                    QVERIFY(material>=0&&material<3);++materials[material];QVERIFY(!materialVariants.contains({material,appearance}));materialVariants.insert({material,appearance});
                }else if(!widget->isEnabled())++disabled;
                else if(widget->property("libraryCheckable").toBool()){
                    QAction *command=nullptr;for(auto *action:page->findChildren<QAction *>())if(action->isCheckable()){QVERIFY(!command);command=action;}
                    QVERIFY(command);QVERIFY(command->isChecked());QSignalSpy toggled(command,&QAction::toggled);
                    widget->click();QCOMPARE(toggled.size(),1);QVERIFY(!command->isChecked());widget->click();QCOMPARE(toggled.size(),2);QVERIFY(command->isChecked());++checked;
                }
                else {QVERIFY2(widget->text().isEmpty(),qPrintable(widget->text()+" / "+widget->accessibleName()));++icons;}
            }
            for(int count:materials)QCOMPARE(count,4);
            QCOMPARE(variants,QSet<QString>({"icon-text-plain","icon-text-primary","icon-text-outline","icon-text-border-only","icon-text-danger","selection-clear","hover-label-reveal","inline-confirmation","outline-only","two-line-trailing-command","secondary-secret-text","multiple-trailing-commands"}));
            QCOMPARE(icons,4);QCOMPARE(checked,1);QCOMPARE(disabled,1);
            geometry.sample();QVERIFY2(geometry.failure.isEmpty(),qPrintable(geometry.failure));
            QWidget *slidePanel=nullptr;for(auto *widget:page->findChildren<QWidget *>("libraryControl"))if(widget->property("catalogVariant")=="entry-slide")slidePanel=widget;
            QVERIFY(slidePanel);auto *slideCommand=slidePanel->findChild<QAbstractButton *>();QVERIFY(slideCommand);click(slideCommand);
            QTRY_VERIFY(page->findChild<QWidget *>("sharedEntrySlide"));QTRY_VERIFY(!page->findChild<QWidget *>("sharedEntrySlide"));
            QPointer<QWidget> old=page->findChild<QWidget *>("componentLibraryContent");
            for(int group=1;group<selector->count();++group){
                selector->setCurrentIndex(group);QVERIFY(old.isNull());
                old=page->findChild<QWidget *>("componentLibraryContent");QVERIFY(old);
                QCOMPARE(old->property("category").toInt(),group);
                QCOMPARE(page->findChildren<QWidget *>("componentLibraryContent").size(),1);
                geometry.sample();QVERIFY2(geometry.failure.isEmpty(),qPrintable(geometry.failure));
                if(group==8){
                    auto *icons=old->findChild<IconGallery *>("libraryIcons");QVERIFY(icons);
                    QVERIFY(icons->count()>=40);
                    QCOMPARE(icons->findChildren<QAbstractButton *>().size(),0);
                }
                if(group==1){
                    auto *number=old->findChild<QSpinBox *>();QVERIFY(dynamic_cast<NumberInput *>(number));
                    QCOMPARE(number->value(),1080);number->setValue(2080);
                }
                if(group==2){
                    auto *slider=old->findChild<QSlider *>();QVERIFY(slider);slider->setValue(60);
                    auto *bar=old->findChild<QWidget *>("libraryControl");QVERIFY(dynamic_cast<TaskProgress *>(bar));
                    QCOMPARE(bar->accessibleName(),QStringLiteral("60%"));
                }
                if(group==3){
                    auto *trigger=old->findChild<QAbstractButton *>("libraryControl");QVERIFY(trigger);click(trigger);
                    QTRY_VERIFY(QApplication::activePopupWidget());
                    QPointer<QWidget> popup=QApplication::activePopupWidget();QVERIFY(dynamic_cast<AppMenu *>(popup.data()));
                    popup->close();QTRY_VERIFY(popup.isNull());
                    auto *history=old->findChild<QAbstractButton *>("libraryVersionHistory");QVERIFY(history);click(history);
                    QTRY_VERIFY(QApplication::activePopupWidget());popup=QApplication::activePopupWidget();
                    QCOMPARE(popup->objectName(),QStringLiteral("applicationVersionHistoryMenu"));
                    popup->close();QTRY_VERIFY(popup.isNull());
                }
                QCoreApplication::processEvents();
                if(group==8){
                    auto *icons=old->findChild<IconGallery *>("libraryIcons");QVERIFY(icons);
                    const int duplicate=Icons::names().indexOf("duplicate");QVERIFY(duplicate>=0);
                    const QRect row=icons->itemRect(duplicate);const QPoint point=row.center();
                    QMouseEvent move(QEvent::MouseMove,QPointF(point),QPointF(icons->mapToGlobal(point)),Qt::NoButton,Qt::NoButton,Qt::NoModifier);
                    QCoreApplication::sendEvent(icons,&move);
                    const auto hover=icons->grab().toImage();const qreal ratio=hover.devicePixelRatio();
                    const QPoint sample(row.right()-Theme::dp(4),row.center().y());
                    QCOMPARE(hover.pixelColor(qFloor(sample.x()*ratio),qFloor(sample.y()*ratio)).rgb(),Theme::hover.rgb());
                    QVERIFY(window.grab().save(artifactDirectory+QString("/component-library-icons-hover-%1.png").arg(cycle)));
                }
                const auto samples=old->findChildren<QWidget *>("librarySample");
                for(auto *sample:samples){
                    auto *control=sample->layout()->itemAt(1)->widget();QVERIFY(control);
                    QVERIFY2(sample->rect().contains(control->geometry()),qPrintable(control->accessibleName()));
                    auto *title=sample->layout()->itemAt(0)->widget();QCOMPARE(title->y(),0);
                }
                if(group==4){
                    auto *wheel=old->findChild<ColorWheel *>();QVERIFY(wheel);
                    QCOMPARE(wheel->width(),wheel->sizeHint().width());
                }
                if(group==5){
                    ReleaseNotesView *notes=nullptr;
                    for(auto *widget:old->findChildren<QWidget *>())if(auto *view=dynamic_cast<ReleaseNotesView *>(widget))notes=view;
                    QVERIFY(notes);QList<QPair<QWidget *,int>> peers;
                    const int rowTop=notes->parentWidget()->y();
                    for(auto *sample:samples)if(sample->y()==rowTop)peers.append({sample,sample->y()});
                    notes->toggleSection(0);QCoreApplication::processEvents();
                    for(const auto &peer:peers)QCOMPARE(peer.first->y(),peer.second);
                }
                if(group==6){
                    int separators=0;
                    for(auto *widget:old->findChildren<QWidget *>())if(auto *divider=dynamic_cast<Separator *>(widget)){
                        QVERIFY(divider->width()>Theme::dp(100));QVERIFY(divider->height()>0);++separators;
                    }
                    QCOMPARE(separators,2);
                }
                if(cycle==0&&group>=1&&group<=8)QVERIFY(window.grab().save(artifactDirectory+QString("/component-library-group-%1.png").arg(group)));
            }
            QElapsedTimer paint;paint.start();selector->setCurrentIndex(0);QCoreApplication::processEvents();
            recordAboutMetrics(QString("library-visible-%1").arg(cycle),paint.nsecsElapsed());
            QImage preview=window.grab().toImage();QVERIFY(!preview.isNull());
            if(cycle<2)QVERIFY(preview.save(artifactDirectory+QString("/component-library-%1.png").arg(cycle?"dark":"light")));
            click(window.findChild<QAbstractButton *>("navigationPage0"));QTRY_VERIFY(alive.isNull());
            QCoreApplication::sendPostedEvents(nullptr,QEvent::DeferredDelete);QCoreApplication::processEvents();
            recordAboutMetrics(QString("library-released-%1").arg(cycle));
            const int objects=window.findChildren<QObject *>().size();
            if(cycle==0)settled=objects;else QCOMPARE(objects,settled);
        }
        window.showPage(SideNavigation::ComponentLibrary);
        auto *library=dynamic_cast<ComponentLibraryPage *>(window.findChild<QWidget *>("componentLibraryPage"));QVERIFY(library);
        library->setCurrentCategory(4);QPointer<QWidget> retired=library;
        window.showPage(SideNavigation::AboutPage);QVERIFY(retired.isNull());
        window.showPage(SideNavigation::ComponentLibrary);
        library=dynamic_cast<ComponentLibraryPage *>(window.findChild<QWidget *>("componentLibraryPage"));QVERIFY(library);
        QCOMPARE(library->currentCategory(),4);library->setCurrentCategory(0);
    }
    void daySurfaceElevationReleasesAcrossRealPages(){
        const bool previous=Theme::dark;
        const auto restore=qScopeGuard([&]{window.showPage(0);Theme::setDark(previous);});
        Theme::setDark(false);
        int settled[3]={-1,-1,-1};
        for(int cycle=0;cycle<6;++cycle)for(int page=0;page<3;++page){
            QElapsedTimer elapsed;elapsed.start();window.showPage(page);
            QCoreApplication::sendPostedEvents(nullptr,QEvent::DeferredDelete);QCoreApplication::processEvents();
            recordAboutMetrics(QString("surface-page-%1-cycle-%2").arg(page).arg(cycle),elapsed.nsecsElapsed());
            const int count=window.findChildren<QWidget *>("sharedSurfaceShadow").size();
            QCOMPARE(count,page==1?4:2);
            QCOMPARE(window.findChildren<QWidget *>("proxySettingsSurface").size(),page==1?1:0);
            QCOMPARE(window.findChildren<UpdateCard *>().size(),page==2?1:0);
            const auto notes=window.findChildren<QWidget *>("aboutChangelog");
            QCOMPARE(notes.size(),page==2?1:0);
            if(!notes.isEmpty())QVERIFY(dynamic_cast<ReleaseNotesView *>(notes.front()));
            const int objects=window.findChildren<QObject *>().size();
            if(settled[page]<0)settled[page]=objects;else QCOMPARE(objects,settled[page]);
            Theme::setDark(true);QCOMPARE(window.findChildren<QWidget *>("sharedSurfaceShadow").size(),count);
            Theme::setDark(false);
        }
    }
    void sharedPopupCyclesReleaseSurfacesAndKeepResourcesBounded(){
        int settledObjects=-1;
        for(int cycle=0;cycle<6;++cycle)for(const char *name:{"updateTitleMenuButton","PaletteWindowButton"}){
            auto *button=window.findChild<QAbstractButton *>(name);QVERIFY(button);
            const QString stage=QString("popup-%1-%2").arg(name).arg(cycle);
            recordAboutMetrics(stage+"-before");QElapsedTimer timer;timer.start();
            click(button);QTRY_VERIFY(QApplication::activePopupWidget());
            QPointer<AppMenu> menu=dynamic_cast<AppMenu *>(QApplication::activePopupWidget());QVERIFY(menu);
            const auto pixels=menu->grab().toImage();QVERIFY(!pixels.isNull());
            recordAboutMetrics(stage+"-shown",timer.nsecsElapsed());
            qInfo()<<"popup-backing-store-bytes"<<pixels.sizeInBytes();
            menu->close();QCoreApplication::sendPostedEvents(nullptr,QEvent::DeferredDelete);
            QTRY_VERIFY(menu.isNull());QVERIFY(!QApplication::activePopupWidget());
            recordAboutMetrics(stage+"-after");
            const int count=window.findChildren<QObject *>().size();
            if(settledObjects<0)settledObjects=count;else QCOMPARE(count,settledObjects);
        }
    }
    void desktopShortcutUsesSettingsMenuAndSharedFeedback(){
#ifndef Q_OS_LINUX
        QSKIP("Actual desktop writes are confined to the owned Linux HOME; Windows uses sandboxed native-link contracts");
#else
        QVERIFY(!qEnvironmentVariable("WIDGETS_OWNED_XEPHYR_PID").isEmpty());
        QVERIFY(QDir::homePath().contains("croundedframe-desktop-"));
        auto *button=window.findChild<QAbstractButton *>("settingsTitleMenuButton");QVERIFY(button);
        auto *action=window.findChild<QAction *>("createDesktopShortcut");QVERIFY(action);
        for(int attempt=0;attempt<2;++attempt){
            click(button);QTRY_VERIFY(QApplication::activePopupWidget());
            auto *menu=dynamic_cast<AppMenu *>(QApplication::activePopupWidget());QVERIFY(menu);
            QCOMPARE(menu->actions().size(),3);
            QCOMPARE(menu->actions().at(1),window.findChild<QAction *>("openSettingsWindow"));
            QCOMPARE(menu->actions().last(),action);
            const auto point=menu->actionGeometry(action).center();
            mouse(menu,QEvent::MouseMove,point);
            mouse(menu,QEvent::MouseButtonPress,point,Qt::LeftButton,Qt::LeftButton);
            mouse(menu,QEvent::MouseButtonRelease,point,Qt::LeftButton);
            QTRY_VERIFY(!QApplication::activePopupWidget());
            const auto expected=QString::fromUtf16(attempt?u"\u5df2\u5b58\u5728":u"\u5df2\u521b\u5efa");
            const auto hasFeedback=[&]{for(auto *label:window.findChildren<QLabel *>("sharedToastText"))if(label->text().contains(expected))return true;return false;};
            QTRY_VERIFY(hasFeedback());
            const auto path=QDir(QStandardPaths::writableLocation(QStandardPaths::DesktopLocation)).filePath("croundedframe.desktop");
            QFile file(path);QVERIFY(file.open(QIODevice::ReadOnly));
            QVERIFY(file.readAll().contains("Name=CRoundedFrame\n"));QVERIFY(QFileInfo(path).isExecutable());
        }
#endif
    }
    void customChromeCannotSilentlyFallBackToSystemDecorations(){
        QVERIFY(window.customChrome());
        QVERIFY(window.windowFlags().testFlag(Qt::FramelessWindowHint));
        QVERIFY(window.testAttribute(Qt::WA_TranslucentBackground));
        QVERIFY(window.titleBar()->isVisible());
        QVERIFY(window.titleBar()->height()>=36);
        QVERIFY(window.titleBar()->closeButton->isVisible());
        CornerClip *clip=nullptr;
        for(auto *child:window.findChildren<QWidget *>())if(auto *candidate=dynamic_cast<CornerClip *>(child)){clip=candidate;break;}
        QVERIFY(clip);
        if(!window.isMaximized()&&!window.isFullScreen()){
            QCOMPARE(clip->radius(),Theme::windowCornerRadius);
            const auto *body=window.findChild<QWidget *>("sharedWindowBody");QVERIFY(body);
            const auto image=window.grab().toImage();
            const qreal dpr=image.devicePixelRatio();
            const QColor corner=image.pixelColor(qRound(body->x()*dpr),qRound(body->y()*dpr));
            if(window.shadowInset()>0){
                QVERIFY(corner.alpha()>0&&corner.alpha()<255);
                QCOMPARE(corner.red(),0);QCOMPARE(corner.green(),0);QCOMPARE(corner.blue(),0);
            }else QCOMPARE(corner.alpha(),0);
            QCOMPARE(image.pixelColor(0,0).alpha(),0);
        }
    }
    void initTestCase() {
        QVERIFY(!input.native());
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        input.activate(window.windowHandle());
        QCOMPARE(window.currentPage(),0);
        // Retain the old deterministic file-table fixture; local disk admission
        // and the default real home are covered by FileBrowserTests.
        window.setFilesSource(TemplateWindow::FilesSource::Samples);
    }
    void emptyListSpaceSupportsContextAndBandSelection(){
        window.resize(window.width(),qMax(window.height(),Theme::dp(850)));
        QCoreApplication::processEvents();
        auto *table=window.findChild<FileTable *>();QVERIFY(table);
        auto *viewport=table->viewport();
        const int last=table->model()->rowCount()-1;QVERIFY(last>=0);
        const QRect row=table->visualRect(table->model()->index(last,1));
        const QPoint start(viewport->width()-Theme::dp(60),qMin(viewport->height()-20,row.bottom()+Theme::dp(45)));
        QVERIFY(!table->indexAt(start).isValid());
        const QPoint end(Theme::dp(60),row.center().y());
        mouse(viewport,QEvent::MouseButtonPress,start,Qt::LeftButton,Qt::LeftButton);
        mouse(viewport,QEvent::MouseMove,end,Qt::NoButton,Qt::LeftButton);
        auto *band=viewport->findChild<QWidget *>("sharedSelectionBand");QVERIFY(band);QVERIFY(band->isVisible());
        QVERIFY(!table->selectionModel()->selectedRows().isEmpty());
        mouse(viewport,QEvent::MouseButtonRelease,end,Qt::LeftButton);
        QVERIFY(!viewport->findChild<QWidget *>("sharedSelectionBand"));
        QSignalSpy contextRequested(table,&FileTable::moreRequested);
        bool menuShown=false;
        QMetaObject::invokeMethod(&window,[&]{
            if(auto *popup=dynamic_cast<AppMenu *>(QApplication::activePopupWidget())){menuShown=true;popup->close();}
        },Qt::QueuedConnection);
        QContextMenuEvent context(QContextMenuEvent::Mouse,start,viewport->mapToGlobal(start));
        QApplication::sendEvent(viewport,&context);
        QCOMPARE(contextRequested.size(),1);
        QVERIFY(menuShown);
        input.activate(window.windowHandle());
        input.mouse(window.windowHandle(),QEvent::MouseMove,QPoint(window.width()/2,window.height()/2));
    }
    void scaleChurnRealEntryAttribution(){
        if(!qEnvironmentVariableIsSet("FRAME_REAL_SCALE_DIAGNOSTIC"))QSKIP("Explicit scale attribution only");
        const int original=Theme::scalePercent();const auto restore=qScopeGuard([&]{Theme::setScalePercent(original);});
        window.showPage(SideNavigation::LayoutPage);QCoreApplication::processEvents();
        recordAboutMetrics("scale_entry_cold",0,true);
        for(int cycle=0;cycle<10;++cycle){
            for(int value=85;value<=200;value+=5){Theme::setScalePercent(value);QCoreApplication::processEvents();}
            for(int value=200;value>=85;value-=5){Theme::setScalePercent(value);QCoreApplication::processEvents();}
            recordAboutMetrics(QString("scale_cycle_%1").arg(cycle),0,true);
        }
        Theme::setScalePercent(original);QTest::qWait(1000);recordAboutMetrics("scale_idle_1s",0,true);
        QTest::qWait(9000);recordAboutMetrics("scale_idle_10s",0,true);
        QTest::qWait(20000);recordAboutMetrics("scale_idle_30s",0,true);
    }
    void navigationSliderAndPageReclamation() {
        for(int cycle=0;cycle<3;++cycle) {
            QPointer<FileTable> table=window.findChild<FileTable *>();QVERIFY(table);
            auto *settings=window.findChild<QAbstractButton *>("navigationPage1");QVERIFY(settings);
            click(settings);QTRY_COMPARE(window.currentPage(),1);QVERIFY(table.isNull());
            auto *slider=window.findChild<QSlider *>("fontScaleSlider");QVERIFY(slider);
            const int previous=Theme::scalePercent();
            QStyleOptionSlider option;option.initFrom(slider);option.rect=slider->rect();
            option.orientation=Qt::Horizontal;option.minimum=slider->minimum();option.maximum=slider->maximum();
            option.sliderPosition=slider->value();
            const auto groove=slider->style()->subControlRect(QStyle::CC_Slider,&option,QStyle::SC_SliderGroove,slider);
            const QPoint point(slider->width()*3/4,groove.center().y());
            mouse(slider,QEvent::MouseButtonPress,point,Qt::LeftButton,Qt::LeftButton);
            mouse(slider,QEvent::MouseButtonRelease,point,Qt::LeftButton);
            QTRY_VERIFY(Theme::scalePercent()!=previous);
            auto *reset=window.findChild<QAbstractButton *>("resetFontScaleButton");QVERIFY(reset);
            click(reset);QTRY_COMPARE(Theme::scalePercent(),100);
            QPointer<QWidget> page=window.findChild<QWidget *>("layoutSettingsPage");QVERIFY(page);
            auto *home=window.findChild<QAbstractButton *>("navigationPage0");QVERIFY(home);
            click(home);QTRY_COMPARE(window.currentPage(),0);QVERIFY(page.isNull());
        }
    }
    void realHostNativeResizeRestoresNavigationHover(){
        auto *first=window.findChild<QAbstractButton *>("navigationPage0");
        auto *second=window.findChild<QAbstractButton *>("navigationPage2");
        QVERIFY(first);QVERIFY(second);QVERIFY(first->isVisible());QVERIFY(second->isVisible());
        const QPoint firstGlobal=first->mapToGlobal(first->rect().center());
        const QPoint secondGlobal=second->mapToGlobal(second->rect().center());
        mouse(first,QEvent::MouseMove,first->rect().center());
        QVERIFY(PopupSurface::pointerOver(first,firstGlobal));
#ifdef Q_OS_WIN
        const HWND hwnd=reinterpret_cast<HWND>(window.winId());
        SendMessageW(hwnd,WM_ENTERSIZEMOVE,0,0);
#else
        window.titleBar()->setNativeInteractionActive(true);
#endif
        QVERIFY(!PopupSurface::pointerOver(first,firstGlobal));
#ifdef Q_OS_WIN
        SendMessageW(hwnd,WM_EXITSIZEMOVE,0,0);
#else
        window.titleBar()->setNativeInteractionActive(false);
#endif
        QVERIFY(!PopupSurface::pointerOver(first,firstGlobal));
        mouse(second,QEvent::MouseMove,second->rect().center());
        QVERIFY(PopupSurface::pointerOver(second,secondGlobal));
        QVERIFY(!PopupSurface::pointerOver(first,secondGlobal));
        mouse(first,QEvent::MouseMove,first->rect().center());
        QVERIFY(PopupSurface::pointerOver(first,firstGlobal));
        QVERIFY(!PopupSurface::pointerOver(second,firstGlobal));
    }
    void realHostTooltipAlphaAndReclamation(){
        auto *source=window.findChild<QAbstractButton *>("navigationPage2");QVERIFY(source);
        mouse(&window,QEvent::MouseMove,QPoint(window.width()/2,window.height()/2));
        QCoreApplication::processEvents();
        mouse(source,QEvent::MouseMove,source->rect().center());
        QCoreApplication::processEvents();
        QHelpEvent help(QEvent::ToolTip,source->rect().center(),source->mapToGlobal(source->rect().center()));
        QApplication::sendEvent(source,&help);
        QPointer<QWidget> tip;
        QTRY_VERIFY(([&]{for(auto *widget:QApplication::topLevelWidgets())if(widget->objectName()=="sharedHoverTip")tip=widget;return bool(tip);})());
        QVERIFY(tip);QVERIFY(tip->isVisible());QVERIFY(tip->windowFlags().testFlag(Qt::FramelessWindowHint));
        QCOMPARE(tip->property("toolTipResolvedPlacement").toInt(),int(AppToolTip::Placement::Right));
        const auto image=tip->grab().toImage();QVERIFY(image.hasAlphaChannel());QCOMPARE(image.pixelColor(0,0).alpha(),0);
#ifdef Q_OS_WIN
        QVERIFY(GetWindowLongPtrW(reinterpret_cast<HWND>(tip->winId()),GWL_EXSTYLE)&WS_EX_LAYERED);
#endif
        QVERIFY(image.save(artifactDirectory+"/host-tooltip-alpha.png"));
        AppToolTip::hide();QVERIFY(tip.isNull());
    }
    void headerSortAndHover() {
        auto *table=window.findChild<FileTable *>();QVERIFY(table);
        auto *header=table->horizontalHeader();
        auto *proxy=static_cast<QSortFilterProxyModel *>(table->model());
        const QPoint point(header->sectionViewportPosition(1)+Theme::dp(50),header->height()/2);
        Qt::SortOrder previous=Qt::AscendingOrder;
        for(int cycle=0;cycle<4;++cycle) {
            mouse(header->viewport(),QEvent::MouseButtonPress,point,Qt::LeftButton,Qt::LeftButton);
            mouse(header->viewport(),QEvent::MouseButtonRelease,point,Qt::LeftButton);
            QCOMPARE(proxy->sortColumn(),1);
            if(cycle)QVERIFY(proxy->sortOrder()!=previous);
            previous=proxy->sortOrder();
        }
        auto *button=window.findChild<QAbstractButton *>("folderActionButton");QVERIFY(button);
        mouse(button,QEvent::MouseMove,button->rect().center());QTRY_VERIFY(button->underMouse());
    }
    void navigationSplitterQpaGesture() {
        auto *navigation=window.findChild<SideNavigation *>();QVERIFY(navigation);
        QVERIFY(!window.findChild<QAbstractButton *>("navigationToggle"));
        auto *splitter=window.findChild<QSplitter *>("navigationSplitter");QVERIFY(splitter);
        const auto drag=[&](int delta){
            auto *handle=splitter->handle(1);const QPoint start=handle->rect().center();
            const QPoint origin=handle->mapTo(&window,start);
            mouse(handle,QEvent::MouseButtonPress,start,Qt::LeftButton,Qt::LeftButton);
            for(int step=1;step<=8;++step)
                input.mouse(window.windowHandle(),QEvent::MouseMove,origin+QPoint(delta*step/8,0),Qt::NoButton,Qt::LeftButton);
            input.mouse(window.windowHandle(),QEvent::MouseButtonRelease,origin+QPoint(delta,0),Qt::LeftButton);
        };
        drag(170);QTRY_VERIFY(!navigation->isCollapsed());
        const int before=navigation->width();drag(64);QVERIFY(navigation->width()>before);
        const int width=navigation->width();drag(-500);QTRY_VERIFY(navigation->isCollapsed());
        QCOMPARE(navigation->width(),Theme::dp(44));
        drag(width-Theme::dp(44));QTRY_VERIFY(!navigation->isCollapsed());
        QVERIFY(qAbs(navigation->width()-width)<=2);
        drag(-500);QTRY_VERIFY(navigation->isCollapsed());
    }
    void navigationSplitterCanRegrabAtReleasePosition(){
        auto *navigation=window.findChild<SideNavigation *>();QVERIFY(navigation);
        auto *splitter=window.findChild<QSplitter *>("navigationSplitter");QVERIFY(splitter);
        auto *handle=splitter->handle(1);
        const QPoint origin=handle->mapTo(&window,handle->rect().center());
        input.mouse(window.windowHandle(),QEvent::MouseMove,origin);
        input.mouse(window.windowHandle(),QEvent::MouseButtonPress,origin,Qt::LeftButton,Qt::LeftButton);
        const QPoint released=origin+QPoint(150,0);
        for(int step=1;step<=10;++step)
            input.mouse(window.windowHandle(),QEvent::MouseMove,origin+QPoint(15*step,0),Qt::NoButton,Qt::LeftButton);
        input.mouse(window.windowHandle(),QEvent::MouseButtonRelease,released,Qt::LeftButton);
        QCoreApplication::processEvents();
        const int before=navigation->width();
        input.mouse(window.windowHandle(),QEvent::MouseButtonPress,released,Qt::LeftButton,Qt::LeftButton);
        for(int step=1;step<=6;++step)
            input.mouse(window.windowHandle(),QEvent::MouseMove,released+QPoint(6*step,0),Qt::NoButton,Qt::LeftButton);
        input.mouse(window.windowHandle(),QEvent::MouseButtonRelease,released+QPoint(36,0),Qt::LeftButton);
        QVERIFY2(navigation->width()>before+Theme::dp(15),"Second press at the unchanged release point must grab the splitter");
        navigation->setCollapsed(true);
    }
    void ctrlWheelUsesApplicationZoomOwner() {
        const int previous=Theme::scalePercent();
        auto *viewport=window.findChild<QScrollArea *>("pageViewport");QVERIFY(viewport);
        const QPoint local=viewport->viewport()->mapTo(&window,QPoint(40,40));
        // The shared QPA wheel owner keeps click/hover/wheel event ordering.
        QVERIFY(input.wheel(window.windowHandle(),local,QPoint(0,120),{},Qt::ControlModifier));
        QTRY_VERIFY(Theme::scalePercent()>previous);
        auto *settings=window.findChild<QAbstractButton *>("navigationPage1");click(settings);
        auto *reset=window.findChild<QAbstractButton *>("resetFontScaleButton");QVERIFY(reset);
        click(reset);QTRY_COMPARE(Theme::scalePercent(),100);
        click(window.findChild<QAbstractButton *>("navigationPage0"));
        QVERIFY(input.wheelPreservedSystemCursor());
    }
    void wheelContinuityOnRealModelAndView() {
        auto *table=window.findChild<FileTable *>();QVERIFY(table);
        auto *proxy=static_cast<QSortFilterProxyModel *>(table->model());
        auto *model=static_cast<FileModel *>(proxy->sourceModel());
        const int initialRows=model->rowCount();
        for(int row=0;row<120;++row)
            model->append({QStringLiteral("fixture-%1.zip").arg(row),"Today",{},1024,true});
        auto *bar=table->verticalScrollBar();QTRY_VERIFY(bar->maximum()>1000);
        QSignalSpy changes(bar,&QScrollBar::valueChanged);
        const int before=bar->value();
        const QPoint local=table->viewport()->mapTo(&window,QPoint(100,80));
        QVERIFY(input.wheel(window.windowHandle(),local,QPoint(0,-120)));
        QVERIFY(input.wheel(window.windowHandle(),local,QPoint(0,-120)));
        const int destination=before+Theme::dp(144);
        QTRY_COMPARE(bar->value(),destination);
        bool intermediate=false;
        for(const auto &change:changes)
            intermediate|=change.first().toInt()>before&&change.first().toInt()<destination;
        QVERIFY(intermediate);
        QVERIFY(model->removeRows(initialRows,120));
        QTRY_COMPARE(bar->value(),0);
        QVERIFY(input.wheelPreservedSystemCursor());
    }
    void aboutPageUsesSharedNavigationAndReleasesMarkdown() {
        for(int cycle=0;cycle<5;++cycle){
            recordAboutMetrics(QStringLiteral("before-%1").arg(cycle));
            auto *about=window.findChild<QAbstractButton *>("navigationPage2");QVERIFY(about);
            QPointer<FileTable> table=window.findChild<FileTable *>();QVERIFY(table);
            QElapsedTimer elapsed;elapsed.start();
            click(about);QTRY_COMPARE(window.currentPage(),2);QVERIFY(table.isNull());window.repaint();
            recordAboutMetrics(QStringLiteral("shown-%1").arg(cycle),elapsed.nsecsElapsed());
            QPointer<QTextBrowser> markdown=window.findChild<QTextBrowser *>("aboutChangelog");QVERIFY(markdown);
            QVERIFY(markdown->isReadOnly());QVERIFY(!markdown->toPlainText().isEmpty());
            QPointer<QTextDocument> document=markdown->document();
            const auto coldDate=document->find(QRegularExpression("\\([^\\n)]*\\)"));
            if(coldDate.hasSelection()){
                auto first=coldDate;first.setPosition(coldDate.selectionStart());
                const auto start=markdown->cursorRect(first),end=markdown->cursorRect(coldDate);
                const QRect visible=start.united(end).intersected(markdown->viewport()->rect());
                QVERIFY2(!visible.isEmpty(),"Version date is outside the first visible frame");
                const auto pixels=markdown->viewport()->grab(visible).toImage();int ink=0;
                for(int y=0;y<pixels.height();++y)for(int x=0;x<pixels.width();++x){
                    const auto color=pixels.pixelColor(x,y);
                    ink+=qAbs(color.red()-Theme::text.red())<20&&qAbs(color.green()-Theme::text.green())<20&&qAbs(color.blue()-Theme::text.blue())<20;
                }
                QVERIFY2(ink>3,"Version date has no ink before the first toggle");
                if(cycle==0)QVERIFY(window.grab().save(QDir(artifactDirectory).filePath("about-first-entry.png")));
            }
            if(cycle==0){
                auto *notes=static_cast<ReleaseNotesView *>(markdown.data());
                // Capture the real runtime file before installing the bounded
                // test fixture. A missing user changelog remains supported.
                if(notes->sectionCount()>0){
                    const QPoint header=notes->cursorRect(QTextCursor(notes->document())).center();
                    mouse(notes->viewport(),QEvent::MouseButtonPress,header,Qt::LeftButton,Qt::LeftButton);
                    mouse(notes->viewport(),QEvent::MouseButtonRelease,header,Qt::LeftButton);
                    QVERIFY(notes->sectionExpanded(0));
                    const bool previous=Theme::dark;
                    for(bool dark:{false,true}){
                        Theme::setDark(dark);window.repaint();
                        QVERIFY(window.grab().save(QDir(artifactDirectory).filePath(dark?"about-dark-changelog.png":"about-light-changelog.png")));
                        if(!dark){
                            auto selected=notes->document()->find(QRegularExpression("\\([^\\n)]*\\)"));
                            if(selected.hasSelection()){
                                const auto expected=selected.selectedText();const int end=selected.selectionEnd();
                                selected.setPosition(selected.selectionStart());const QPoint first=notes->cursorRect(selected).center();
                                selected.setPosition(end);const QPoint last=notes->cursorRect(selected).center();
                                mouse(notes->viewport(),QEvent::MouseButtonPress,first,Qt::LeftButton,Qt::LeftButton);
                                mouse(notes->viewport(),QEvent::MouseMove,last,Qt::NoButton,Qt::LeftButton);
                                mouse(notes->viewport(),QEvent::MouseButtonRelease,last,Qt::LeftButton);
                                QCOMPARE(notes->textCursor().selectedText(),expected);
                                QVERIFY(notes->sectionExpanded(0));window.repaint();
                                QVERIFY(window.grab().save(QDir(artifactDirectory).filePath("about-light-date-selection.png")));
                            }
                        }
                    }
                    Theme::setDark(previous);
                }
                notes->setMarkdownText("## v0.2 (2026-10-19)\n\n- **Window template**\n  - Shared controls and DPI\n  - Continuous scrolling\n\n## v0.1 (2026-10-18)\n\n- Initial release\n");
                QCOMPARE(notes->sectionCount(),2);QVERIFY(!notes->sectionExpanded(0));
                mouse(notes->viewport(),QEvent::MouseButtonPress,notes->cursorRect(notes->document()->find("v0.2")).center(),Qt::LeftButton,Qt::LeftButton);
                mouse(notes->viewport(),QEvent::MouseButtonRelease,notes->cursorRect(notes->document()->find("v0.2")).center(),Qt::LeftButton);
                QVERIFY(notes->sectionExpanded(0));
                const bool previous=Theme::dark;
                for(bool dark:{false,true}){
                    Theme::setDark(dark);window.repaint();
                    QVERIFY(window.grab().save(QDir(artifactDirectory).filePath(dark?"about-dark-fixture.png":"about-light-fixture.png")));
                }
                Theme::setDark(previous);
            }
            auto *home=window.findChild<QAbstractButton *>("navigationPage0");QVERIFY(home);
            click(home);QTRY_COMPARE(window.currentPage(),0);
            QVERIFY(markdown.isNull());QVERIFY(document.isNull());
            recordAboutMetrics(QStringLiteral("after-%1").arg(cycle));
        }
    }
};

int runHostAcceptance(QApplication &,TemplateWindow &window,const QString &report) {
    std::unique_ptr<ThumbnailMemoryEvidence> memory;
    if(qEnvironmentVariableIsSet("FRAME_MEMORY_CONTINUOUS"))
        memory=std::make_unique<ThumbnailMemoryEvidence>(qEnvironmentVariableIntValue("FRAME_MEMORY_RETAIN_SAMPLES")>0?4096:0);
    HostAcceptance acceptance(window,report,memory.get());
    QStringList arguments{"host-acceptance"};const auto supplied=QCoreApplication::arguments();
    for(int i=0;i<supplied.size();++i)if(supplied[i]=="--acceptance-test"){
        if(i+1>=supplied.size()||!QRegularExpression("^[A-Za-z_][A-Za-z0-9_]*$").match(supplied[i+1]).hasMatch())return 2;
        arguments.append(supplied[++i]);
    }
    arguments.append({"-o",report+",txt"});const int result=QTest::qExec(&acceptance,arguments);
    if(memory&&!memory->write(report+".memory.json"))return 2;
    return result;
}
#include "host_acceptance.moc"
