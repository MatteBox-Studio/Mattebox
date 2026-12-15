#include <QtTest>
#include <QPainter>
#include <QPainterPath>
#include <QSettings>
#include <QTemporaryDir>
#include <QDir>
#include <QElapsedTimer>
#include <QCryptographicHash>
#include <QScopeGuard>
#include <QAbstractButton>
#include <QScrollBar>
#include <QHeaderView>
#include <QVBoxLayout>
#include <QLabel>
#include <QEventLoop>
#include <QTimer>
#include <QStyledItemDelegate>
#include <QBackingStore>
#include <QScrollArea>
#include <QPaintEvent>
#include <QDragEnterEvent>
#include <QDragMoveEvent>
#include <QDropEvent>
#include <QMimeData>
#include <QFile>
#include "runtime/file_types.h"
#include <QListView>
#include <QWheelEvent>
#include <QProcess>
#include <QProcessEnvironment>
#include <QStandardItemModel>
#include <QMouseEvent>
#include <QKeyEvent>
#include <future>
#include <limits>
#include "ui/theme/theme.h"
#include "ui/theme/icons.h"
#include "ui/delegates/file_delegate.h"
#include "ui/theme/theme_appearance.h"
#include "ui/controls/surface.h"
#include "windowing/window_shadow_paint.h"
#include "ui/controls/starfield_widget.h"
#include "ui/controls/title_tab_bar.h"
#include "ui/controls/side_navigation.h"
#include "ui/controls/navigation_splitter.h"
#include "ui/theme/pixel_paint.h"
#include "windowing/corner_clip.h"
#include "ui/windows/template_window.h"
#include "ui/windows/window_folder_tabs.h"
#include "ui/controls/file_startup_snapshot.h"
#include "ui/controls/menu_list.h"
#include "runtime/file_bookmarks.h"
#include "windowing/window_services.h"
#include "ui/controls/file_table.h"
#include "ui/controls/file_tree.h"
#include "ui/controls/file_tiles.h"
#include "runtime/file_thumbnail_cache.h"
#include "ui/controls/file_browser.h"
#include "ui/models/local_files.h"
#include "ui/models/system_file_icons.h"
#include "ui/models/file_hierarchy.h"
#include "ui/windows/application_window_policy.h"
#include "runtime/application_behavior.h"
#include "runtime/runtime_paths.h"
#include "runtime/folder_tab_cache.h"
#include <QSortFilterProxyModel>
#include "ui/controls/color_wheel.h"
#include "runtime/process_stats_backend.h"
#include <cmath>
#ifdef Q_OS_WIN
#include <qt_windows.h>
#include <shlobj.h>
#include <shellapi.h>
#include <shobjidl.h>
#endif

#include "helpers/paint_profiler.h"
#include <QLockFile>
#include <QSemaphore>
#include "runtime/file_operations.h"
#include "helpers/startup_tree_transaction_probe.h"
#include "helpers/tab_projection_owner_probe.h"
#include "helpers/sidebar_cost_probe.h"
#include "helpers/same_tab_tree_probe.h"
#include "helpers/sidebar_pixel_frames.h"

class FieldRasterTest final : public QObject {
    Q_OBJECT
    QTemporaryDir settings;
    static QImage render(QWidget &owner,QSize size,qreal ratio,bool card,bool precise,qreal radius=-1){
        QImage result(qRound(size.width()*ratio),qRound(size.height()*ratio),QImage::Format_RGB32);result.setDevicePixelRatio(ratio);result.fill(Qt::black);
        QPainter p(&result);p.setRenderHint(QPainter::SmoothPixmapTransform);const QRect bounds(QPoint(),size);
        if(precise)Theme::paintField(p,bounds,&owner,card?QRectF(bounds):QRectF(),radius);
        else {
            auto background=Theme::backgroundBrush(&owner);auto *appearance=ThemeAppearance::instance();bool resolvedSurface=false;
            if(card && &appearance->preciseBackground(true)!=&appearance->preciseBackground()){
                QBrush mapped(appearance->preciseBackground(true).convertToFormat(QImage::Format_RGB32));
                mapped.setTransform(background.transform());background=mapped;resolvedSurface=true;
            }
            p.fillRect(bounds,background);if(card&&!resolvedSurface)p.fillRect(bounds,Theme::surfaceBrush(bounds));
        }
        return result;
    }
private slots:
    void copiedRealStartupKeepsVisibleShortcutArtwork(){
#ifndef Q_OS_WIN
        QSKIP("Windows shortcut startup diagnostic");
#else
        const auto root=qEnvironmentVariable("FRAME_USER_STARTUP_COPY");if(root.isEmpty())QSKIP("Explicit copied user-state diagnostic only");
        const auto previous=RuntimePaths::applicationRoot();const auto restore=qScopeGuard([&]{if(QFileInfo(previous).isDir())RuntimePaths::initialize(previous,false);});
        QVERIFY(RuntimePaths::initialize(root,false));TemplateWindow window;window.resize(773,890);
        auto *profiler=static_cast<PaintProfiler *>(qApp);const auto cleanup=qScopeGuard([&]{profiler->afterPaint={};});
        QElapsedTimer startup;startup.start();qint64 firstElapsed=-1;
        QHash<QString,QByteArray> first;QHash<QString,QImage> firstImages,lastImages;QHash<QString,QSize> firstSizes,lastSizes;int frames=0,firstMissing=0,firstCount=0,changed=0;bool captured=false;
        profiler->afterPaint=[&](QObject *object){auto *browser=window.findChild<FileBrowser *>();auto *view=browser?browser->activeView():nullptr;
            if(!view||object!=view->viewport()||!view->model()||!view->model()->rowCount(view->rootIndex()))return;
            QSet<QString> seen;QHash<QString,QByteArray> current;int missing=0;
            const auto kind=view->property("fileViewKind").toString();const int zoom=view->property("fileZoom").isValid()?view->property("fileZoom").toInt():100;
            const int side=kind=="tiles"?FileDelegate::tileMetrics(zoom).artwork:Theme::dp((kind=="details"?36:22)*zoom/100.);
            for(int y=0;y<view->viewport()->height();y+=qMax(1,Theme::dp(4))){const auto index=view->indexAt(QPoint(view->viewport()->width()/2,y)).siblingAtColumn(0);
                if(!index.isValid())continue;const auto path=index.data(FileModel::PathRole).toString();if(!path.endsWith(".lnk",Qt::CaseInsensitive)||seen.contains(path))continue;seen.insert(path);
                const auto stamp=index.data(FileModel::ModifiedTimeRole).toDateTime().toMSecsSinceEpoch();
                const auto image=SystemFileIcons::instance()->request(path,false,qCeil(side*view->viewport()->devicePixelRatioF()),false,stamp);
                if(image.isNull()){++missing;current.insert(path,{});continue;}
                const auto normalized=image.scaled(32,32,Qt::KeepAspectRatio,Qt::SmoothTransformation).convertToFormat(QImage::Format_ARGB32_Premultiplied);
                if(!captured){firstImages.insert(path,normalized);firstSizes.insert(path,image.size());}lastImages.insert(path,normalized);lastSizes.insert(path,image.size());
                current.insert(path,QCryptographicHash::hash(QByteArray(reinterpret_cast<const char *>(normalized.constBits()),normalized.sizeInBytes()),QCryptographicHash::Sha256));
            }
            if(current.isEmpty())return;++frames;if(!captured){captured=true;firstElapsed=startup.elapsed();first=current;firstCount=current.size();firstMissing=missing;}
            else for(auto it=current.cbegin();it!=current.cend();++it)if(first.contains(it.key())&&first.value(it.key())!=it.value())++changed;
        };
        window.restoreNavigation();window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));
        QTRY_VERIFY_WITH_TIMEOUT(window.findChild<FileBrowser *>()&&window.findChild<FileBrowser *>()->settleRestoration(),30000);
        QTRY_COMPARE_WITH_TIMEOUT(SystemFileIcons::instance()->runningJobs(),0,30000);QTest::qWait(5000);profiler->afterPaint={};
        qInfo()<<"copied-real-startup-shortcut-frames"<<"captured"<<captured<<"first-count"<<firstCount<<"first-missing"<<firstMissing<<"changed"<<changed<<"frames"<<frames<<"first-ms"<<firstElapsed;
        if(!captured)QSKIP("Copied startup state has no visible shortcuts");
        int resized=0,changedKeys=0;for(auto it=first.cbegin();it!=first.cend();++it)if(lastImages.contains(it.key())){
            const auto image=lastImages.value(it.key());const auto digest=QCryptographicHash::hash(QByteArray(reinterpret_cast<const char *>(image.constBits()),image.sizeInBytes()),QCryptographicHash::Sha256);
            if(digest!=it.value()){++changedKeys;if(firstSizes.value(it.key())!=lastSizes.value(it.key()))++resized;}}
        qInfo()<<"copied-real-startup-shortcut-summary"<<"changed-items"<<changedKeys<<"size-changed"<<resized;
        const auto diagnostic=qEnvironmentVariable("FRAME_STARTUP_ICON_MOSAIC");if(!diagnostic.isEmpty()){
            auto keys=firstImages.keys();std::sort(keys.begin(),keys.end());QImage mosaic(qMax(1,int(keys.size()))*40,80,QImage::Format_ARGB32_Premultiplied);mosaic.fill(Qt::white);QPainter painter(&mosaic);
            for(int i=0;i<keys.size();++i){painter.drawImage(QPoint(i*40,0),firstImages.value(keys[i]));painter.drawImage(QPoint(i*40,40),lastImages.value(keys[i]));}painter.end();QVERIFY(mosaic.save(diagnostic));
        }
        QCOMPARE(firstMissing,0);QCOMPARE(changed,0);
#endif
    }
    void defaultDayFoundationKeepsDecorationAndSeparatesCards(){
        auto *owner=ThemeAppearance::instance();Theme::setDark(false);
        owner->preview(ThemeAppearance::defaultPrimary(false),ThemeAppearance::defaultBrightness(false));owner->flushPreview();owner->applyColors();
        const auto background=Theme::backgroundField.textureImage(),surface=Theme::surfaceField.textureImage();
        QVERIFY(!background.isNull()&&!surface.isNull());
        int minimumHeadStep=255,maximumStep=0;bool decorated=false;
        for(int y=0;y<background.height();++y)for(int x=0;x<background.width();++x){
            decorated|=background.pixel(x,y)!=background.pixel(background.width()-1-x,background.height()-1-y);
            const auto back=background.pixelColor(x,y),card=surface.pixelColor(x,y);
            const int step=qGray(card.rgb())-qGray(back.rgb());if(x<12&&y<12)minimumHeadStep=qMin(minimumHeadStep,step);maximumStep=qMax(maximumStep,step);
        }
        QVERIFY(decorated);QVERIFY(minimumHeadStep>=8);QVERIFY(maximumStep<=32);
    }
    void compactShadowsNeverCompositeOverlappingSlices(){
        const bool dark=Theme::dark;const int scale=Theme::scalePercent();const auto restore=qScopeGuard([&]{Theme::setDark(dark);Theme::setScalePercent(scale);});Theme::setDark(true);
        const QImage asset(":/ui_runtime/resources/window_shadow.png");QVERIFY(!asset.isNull());int sourceAlpha=0;for(int y=0;y<asset.height();++y)for(int x=0;x<asset.width();++x)sourceAlpha=qMax(sourceAlpha,asset.pixelColor(x,y).alpha());
        for(int percent:{85,100,107,125,150,200})for(int height:{1,2,8,20,80})for(bool horizontal:{false,true}){
            Theme::setScalePercent(percent);const int inset=Theme::surfaceShadowInset();QImage image((horizontal?300:height)+inset*2,(horizontal?height:300)+inset*2,QImage::Format_ARGB32_Premultiplied);image.fill(Qt::transparent);
            {QPainter painter(&image);WindowShadowPaint::paint(painter,QRectF(image.rect()),inset,Theme::surfaceRadius(),WindowShadowPaint::Profile::Surface);}
            int alpha=0;for(int y=0;y<image.height();++y)for(int x=0;x<image.width();++x)alpha=qMax(alpha,image.pixelColor(x,y).alpha());
            QVERIFY2(alpha<=qCeil(sourceAlpha*Theme::surfaceShadowOpacity())+1,qPrintable(QString("Overlapping shadow slices: scale=%1 height=%2 alpha=%3").arg(percent).arg(height).arg(alpha)));
        }
    }
    void executableWithoutIconUsesWindowsApplicationArtwork(){
#ifdef Q_OS_WIN
        QTemporaryDir temporary;const auto path=temporary.filePath("unbranded.exe");QVERIFY(QFile::copy(QCoreApplication::applicationFilePath(),path));const auto native=QDir::toNativeSeparators(path);
        QCOMPARE(ExtractIconExW(reinterpret_cast<LPCWSTR>(native.utf16()),-1,nullptr,nullptr,0),UINT(0));
        auto *icons=SystemFileIcons::instance();QImage actual;QTRY_VERIFY_WITH_TIMEOUT(!(actual=icons->request(path,false,64)).isNull(),15000);
        SHSTOCKICONINFO info{};info.cbSize=sizeof(info);QVERIFY(SUCCEEDED(SHGetStockIconInfo(SIID_APPLICATION,SHGSI_ICONLOCATION,&info)));HICON systemIcon=nullptr;
        QVERIFY(SUCCEEDED(SHDefExtractIconW(info.szPath,info.iIcon,0,&systemIcon,nullptr,MAKELONG(64,0)))&&systemIcon);
        const auto expected=Icons::visibleArtwork(QImage::fromHICON(systemIcon)).scaled(64,64,Qt::IgnoreAspectRatio,Qt::SmoothTransformation).convertToFormat(QImage::Format_ARGB32_Premultiplied);DestroyIcon(systemIcon);
        const auto observed=actual.scaled(64,64,Qt::IgnoreAspectRatio,Qt::SmoothTransformation).convertToFormat(QImage::Format_ARGB32_Premultiplied);
        quint64 difference=0;for(int y=0;y<64;++y)for(int x=0;x<64;++x){const auto a=observed.pixel(x,y),b=expected.pixel(x,y);difference+=qAbs(qRed(a)-qRed(b))+qAbs(qGreen(a)-qGreen(b))+qAbs(qBlue(a)-qBlue(b))+qAbs(qAlpha(a)-qAlpha(b));}
        QVERIFY2(difference<quint64(64*64*45),qPrintable(QString("Stock icon difference %1 actual %2x%3 expected %4x%5").arg(difference).arg(actual.width()).arg(actual.height()).arg(expected.width()).arg(expected.height())));
#else
        QSKIP("Windows application stock icon");
#endif
    }
    void startupTreeNeverPaintsPartialSavedStructure(){verifyStartupTreeFirstFrame(static_cast<PaintProfiler *>(qApp));}
    void manyTabsNeverPaintAnEmptyTarget(){verifyManyTabFramesHaveRows(static_cast<PaintProfiler *>(qApp));}
    void oversizedStartupNeverPaintsPartialTree(){verifyOversizedStartupTreeFrame(static_cast<PaintProfiler *>(qApp));}
    void legacyUnboundOfflineStartupKeepsTree(){verifyLegacyUnboundOfflineStartup(static_cast<PaintProfiler *>(qApp));}
    void coldTokenWithoutFrameNeverPaintsEmpty(){verifyColdTokenWithoutFrameNeverPaintsEmpty(static_cast<PaintProfiler *>(qApp));}
    void committedFirstScreenRestoresOfflineWithLockedSnapshot(){verifyColdTokenWithoutFrameNeverPaintsEmpty(static_cast<PaintProfiler *>(qApp),true,false);}
    void committedFirstScreenRestoresOfflineWithReadableSnapshot(){verifyColdTokenWithoutFrameNeverPaintsEmpty(static_cast<PaintProfiler *>(qApp),false,false);}
    void migratedTokenNeverPaintsEmpty(){verifyColdTokenWithoutFrameNeverPaintsEmpty(static_cast<PaintProfiler *>(qApp),false);}
    void liveLargeTabNeverPaintsEmptyAfterEviction(){verifyLiveLargeTabAfterEviction(static_cast<PaintProfiler *>(qApp));}
    void liveTabOver256KiBNeverPaintsEmpty(){verifyLiveLargeTabAfterEviction(static_cast<PaintProfiler *>(qApp),1800,256*1024);}
    void liveTabOver512KiBNeverPaintsEmpty(){verifyLiveLargeTabAfterEviction(static_cast<PaintProfiler *>(qApp),3600,512*1024);}
    void expandedTabNeverPaintsOldRowsDuringBlockedCapture(){verifyExpandedTabWithBlockedCapture(static_cast<PaintProfiler *>(qApp));}
    void confirmedRemovedRootNeverPaintsOldRows(){verifyConfirmedRemovedRootNeverPaintsOldRows(static_cast<PaintProfiler *>(qApp));}
    void tabProjectionOwnershipAndReconciliation(){verifyTabProjectionOwnershipAndReconciliation(static_cast<PaintProfiler *>(qApp));}
    void liveTabSwitchNeverPaintsCollapsedSavedTree(){
        QTemporaryDir files;QDir root(files.path());QVERIFY(root.mkpath("Tree/Parent/Child"));QVERIFY(root.mkdir("Other"));
        TemplateWindow window;window.resize(1050,700);window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));
        auto *browser=window.findChild<FileBrowser *>();QVERIFY(browser);QVERIFY(browser->navigate(root.filePath("Tree")));
        auto state=browser->state();state.mode=FileBrowser::Mode::Tree;state.expanded={root.filePath("Tree/Parent")};
        browser->restoreState(state);QTRY_VERIFY(browser->settleRestoration());
#ifdef Q_OS_WIN
        const auto snapshot=FileStartupSnapshot::capture(browser->localFiles(),browser->activeView(),state.directory,state.tileZoom);QVERIFY(!snapshot.isEmpty());
        auto alternate=state.directory;alternate[0]=alternate[0].isUpper()?alternate[0].toLower():alternate[0].toUpper();
        QVERIFY(FileStartupSnapshot::decode(snapshot,alternate));
#endif
        auto *tabs=WindowFolderTabs::forBrowser(browser);const int treeTab=tabs->currentIndex();QVERIFY(tabs->open(root.filePath("Other")));QTRY_COMPARE(tabs->currentIndex(),treeTab+1);QTRY_VERIFY(browser->settleRestoration());const int otherTab=tabs->currentIndex();
        browser->localFiles()->releaseUnreferencedDirectories({});QVERIFY(!browser->localFiles()->isDirectoryLoaded(root.filePath("Tree/Parent/Child")));
        auto *profiler=static_cast<PaintProfiler *>(qApp);const auto cleanup=qScopeGuard([&]{profiler->afterPaint={};});
        int frames=0;bool collapsed=false;
        profiler->afterPaint=[&](QObject *object){
            auto *view=qobject_cast<FileTree *>(browser->activeView());
            if(!view||object!=view->viewport()||LocalFiles::pathIdentity(view->rootIndex().data(FileModel::IdentityRole).toString())!=LocalFiles::pathIdentity(root.filePath("Tree")))return;++frames;auto *model=view->model();
            const auto indexes=model->match(model->index(0,0,view->rootIndex()),FileModel::IdentityRole,root.filePath("Tree/Parent"),1,Qt::MatchExactly|Qt::MatchRecursive);
            if(indexes.isEmpty()||!view->isExpanded(indexes.first())||model->rowCount(indexes.first())==0||!view->visualRect(model->index(0,0,indexes.first())).isValid())collapsed=true;
        };
        for(int cycle=0;cycle<4;++cycle){tabs->activate(treeTab);QTRY_VERIFY(browser->settleRestoration());browser->activeView()->viewport()->update();QTRY_VERIFY(frames>cycle);tabs->activate(otherTab);QTRY_VERIFY(browser->settleRestoration());}
        QVERIFY2(!collapsed,"A live tab switch submitted a collapsed or incomplete tree frame");
    }
    void offlineTreeTabKeepsExpandedBranchesAndAnchorInEveryFrame(){
        QTRY_VERIFY(FolderTabCache::idle());
        QTemporaryDir files,data;const auto old=RuntimePaths::applicationRoot();const auto restore=qScopeGuard([&]{RuntimePaths::initialize(old,false);});QVERIFY(RuntimePaths::initialize(data.path(),false));
        {QDir root(files.path());QVERIFY(root.mkpath("Tree/Alpha/Child"));QVERIFY(root.mkpath("Tree/Zeta/Child"));QVERIFY(root.mkdir("Other"));
        for(const auto *branch:{"Alpha","Zeta"})for(int i=0;i<80;++i)QVERIFY(root.mkdir(QString("Tree/%1/Child/Item-%2").arg(branch).arg(i,3,10,QLatin1Char('0'))));
        TemplateWindow window;window.resize(1050,700);window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));auto *browser=window.findChild<FileBrowser *>();QVERIFY(browser->navigate(root.filePath("Tree")));
        auto state=browser->state();state.mode=FileBrowser::Mode::Tree;state.expanded={root.filePath("Tree/Alpha"),root.filePath("Tree/Alpha/Child"),root.filePath("Tree/Zeta"),root.filePath("Tree/Zeta/Child")};browser->restoreState(state);QTRY_VERIFY(browser->settleRestoration());
        auto *view=browser->activeView();view->verticalScrollBar()->setValue(view->verticalScrollBar()->maximum()/2);QCoreApplication::processEvents();const auto before=browser->state();QVERIFY(!before.scrollIdentity.isEmpty());
        auto *tabs=WindowFolderTabs::forBrowser(browser);const int treeTab=tabs->currentIndex();
        QVERIFY(tabs->open(root.filePath("Other")));QTRY_COMPARE(tabs->currentIndex(),treeTab+1);QCOMPARE(before.expanded,state.expanded);QCOMPARE(tabs->stateAt(treeTab).expanded,state.expanded);QCOMPARE(tabs->stateAt(treeTab).scrollIdentity,before.scrollIdentity);QCOMPARE(tabs->stateAt(treeTab).scrollOffset,before.scrollOffset);browser->localFiles()->setWatchingEnabled(false);browser->localFiles()->releaseUnreferencedDirectories({});QVERIFY(root.rename("Tree","Offline"));
        auto *profiler=static_cast<PaintProfiler *>(qApp);const auto cleanup=qScopeGuard([&]{profiler->afterPaint={};});int frames=0;bool invalid=false;
        profiler->afterPaint=[&](QObject *object){if(tabs->currentIndex()!=treeTab)return;auto *v=browser->activeView();if(!v||object!=v->viewport())return;++frames;const auto current=browser->state();bool incomplete=false;auto *tree=qobject_cast<QTreeView *>(v);for(const auto &path:state.expanded){const auto found=v->model()->match(v->model()->index(0,0,v->rootIndex()),FileModel::IdentityRole,path,1,Qt::MatchExactly|Qt::MatchRecursive);if(found.isEmpty()||!tree||!tree->isExpanded(found.first())||v->model()->rowCount(found.first())==0||!v->visualRect(v->model()->index(0,0,found.first())).isValid())incomplete=true;}if(current.scrollIdentity!=before.scrollIdentity||current.scrollOffset!=before.scrollOffset||current.expanded!=state.expanded||v->model()->rowCount(v->rootIndex())==0||incomplete){invalid=true;qInfo()<<"offline-tree-frame"<<before.scrollIdentity<<before.scrollOffset<<current.scrollIdentity<<current.scrollOffset<<state.expanded<<current.expanded<<v->model()->rowCount(v->rootIndex());for(const auto &path:state.expanded){const auto found=v->model()->match(v->model()->index(0,0,v->rootIndex()),FileModel::IdentityRole,path,1,Qt::MatchExactly|Qt::MatchRecursive);qInfo()<<"offline-expansion"<<path<<found.size()<<(tree&&!found.isEmpty()&&tree->isExpanded(found.first()))<<(!found.isEmpty()?v->model()->rowCount(found.first()):0);}}};
        tabs->activate(treeTab);QTRY_COMPARE_WITH_TIMEOUT(tabs->currentIndex(),treeTab,5000);browser->activeView()->viewport()->update();QTRY_VERIFY(frames>0);QVERIFY2(!invalid,"An offline tree frame lost its rows, expansion, or scroll anchor");}
        QTRY_VERIFY(FolderTabCache::idle());
    }
    void liveTreeTabKeepsScrolledAnchorInEveryFrame(){
        QTemporaryDir files;QDir root(files.path());QVERIFY(root.mkpath("Tree/Alpha/Child"));QVERIFY(root.mkpath("Tree/Parent/Child"));QVERIFY(root.mkpath("Tree/Zeta/Child"));QVERIFY(root.mkdir("Other"));
        for(const auto *branch:{"Alpha","Parent","Zeta"})for(int i=0;i<160;++i)
            QVERIFY(root.mkdir(QString("Tree/%1/Child/Item-%2").arg(branch).arg(i,3,10,QLatin1Char('0'))));
        TemplateWindow window;window.resize(1050,700);window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));
        auto *browser=window.findChild<FileBrowser *>();QVERIFY(browser->navigate(root.filePath("Tree")));
        auto state=browser->state();state.mode=FileBrowser::Mode::Tree;state.expanded={root.filePath("Tree/Alpha"),root.filePath("Tree/Alpha/Child"),root.filePath("Tree/Parent"),root.filePath("Tree/Parent/Child"),root.filePath("Tree/Zeta"),root.filePath("Tree/Zeta/Child")};
        browser->restoreState(state);QTRY_VERIFY(browser->settleRestoration());
        auto *view=browser->activeView();const QPointer<QAbstractItemView> originalView=view;const auto wanted=root.filePath("Tree/Parent/Child/Item-080");
        const auto find=[&](QAbstractItemView *v){const auto search=[&](auto &&self,const QModelIndex &parent)->QModelIndex{
            for(int row=0;row<v->model()->rowCount(parent);++row){const auto index=v->model()->index(row,0,parent);
                if(LocalFiles::pathIdentity(index.data(FileModel::IdentityRole).toString())==LocalFiles::pathIdentity(wanted))return index;
                if(v->model()->hasChildren(index)){const auto found=self(self,index);if(found.isValid())return found;}}
            return {};};return search(search,v->rootIndex());};
        bool synchronized=false;QVERIFY(browser->localFiles()->whenSynchronized(browser,[&]{synchronized=true;}));QTRY_VERIFY(synchronized);
        QModelIndex target;QTRY_VERIFY((target=find(view)).isValid());view->scrollTo(target,QAbstractItemView::PositionAtCenter);QCoreApplication::processEvents();
        const int expected=view->visualRect(target).top(),expectedX=view->visualRect(target).left();QVERIFY(view->verticalScrollBar()->value()>0);
        auto *tabs=WindowFolderTabs::forBrowser(browser);const int treeTab=tabs->currentIndex();QVERIFY(tabs->open(root.filePath("Other")));QTRY_COMPARE(tabs->currentIndex(),treeTab+1);QTRY_VERIFY(browser->settleRestoration());const int otherTab=tabs->currentIndex();
        for(int extra=0;extra<4;++extra){const auto path=root.filePath(QString("Extra-%1").arg(extra));QVERIFY(QDir().mkpath(path));QFile entry(QDir(path).filePath("entry.txt"));QVERIFY(entry.open(QIODevice::WriteOnly));entry.close();QVERIFY(tabs->open(path));QTRY_COMPARE(tabs->currentIndex(),otherTab+extra+1);}
        tabs->activate(otherTab);QTRY_COMPARE(tabs->currentIndex(),otherTab);
        // Exercise the real cold-return path: the retained tab descriptor still
        // owns its expanded families after the shared directory cache retires.
        QTRY_VERIFY_WITH_TIMEOUT(FolderTabCache::idle(),15000);browser->localFiles()->setTabRetainedDirectories({});browser->localFiles()->releaseUnreferencedDirectories({});
        QTRY_VERIFY(!browser->localFiles()->isDirectoryLoaded(root.filePath("Tree/Parent/Child")));
        auto *profiler=static_cast<PaintProfiler *>(qApp);const auto cleanup=qScopeGuard([&]{profiler->afterPaint={};});QList<int> frames;
        profiler->afterPaint=[&](QObject *object){if(tabs->currentIndex()!=treeTab)return;auto *v=browser->activeView();if(!v||object!=v->viewport())return;const auto index=find(v);frames.append(index.isValid()&&v->visualRect(index).left()==expectedX?v->visualRect(index).top():-100000);};
        for(int cycle=0;cycle<20;++cycle){
            for(int extra=0;extra<4;++extra)tabs->activate(otherTab+extra+1);
            QElapsedTimer switching;switching.start();qint64 readyNs=-1;
            const auto measured=connect(browser,&FileBrowser::restorationReady,browser,[&]{if(readyNs<0)readyNs=switching.nsecsElapsed();});
            const int before=frames.size();QSignalSpy treeReady(browser,&FileBrowser::restorationReady);tabs->activate(treeTab);
            QTRY_COMPARE(tabs->currentIndex(),treeTab);QTRY_VERIFY(treeReady.count()>0);
            disconnect(measured);qInfo()<<"six-tab-restoration-ms"<<cycle<<readyNs/1000000.;
            QCOMPARE(LocalFiles::pathIdentity(browser->activeView()->rootIndex().data(FileModel::IdentityRole).toString()),LocalFiles::pathIdentity(root.filePath("Tree")));
            QVERIFY2(originalView,"The original tree view was destroyed during retained tab switching");QCOMPARE(browser->activeView(),view);
            QCOMPARE(browser->state().expanded,state.expanded);
            QVERIFY2(browser->activeView()->model()->rowCount(browser->activeView()->rootIndex())>0,"The restored tree tab committed an empty target view");
            browser->activeView()->viewport()->update();QTRY_VERIFY(frames.size()>before);
            QSignalSpy otherReady(browser,&FileBrowser::restorationReady);tabs->activate(otherTab);
            QTRY_COMPARE(tabs->currentIndex(),otherTab);QTRY_VERIFY(otherReady.count()>0);
            QCOMPARE(LocalFiles::pathIdentity(browser->activeView()->rootIndex().data(FileModel::IdentityRole).toString()),LocalFiles::pathIdentity(root.filePath("Other")));
        }
        qInfo()<<"live-tree-anchor-frames"<<expected<<frames;
        for(int actual:frames)QVERIFY2(qAbs(actual-expected)<=1,qPrintable(QString("Expected anchor %1, observed %2").arg(expected).arg(actual)));
    }
    void liveTabKeepsEveryViewAtANonTopAnchor_data(){
        QTest::addColumn<int>("mode");
        QTest::newRow("details")<<int(FileBrowser::Mode::Details);
        QTest::newRow("tree")<<int(FileBrowser::Mode::Tree);
        QTest::newRow("tiles")<<int(FileBrowser::Mode::Tiles);
    }
    void liveTabKeepsEveryViewAtANonTopAnchor(){
        QFETCH(int,mode);const int previousScale=Theme::scalePercent();const auto restoreScale=qScopeGuard([previousScale]{Theme::setScalePercent(previousScale);});Theme::setScalePercent(106);
        QTemporaryDir files;QDir root(files.path());QVERIFY(root.mkdir("Rows"));QVERIFY(root.mkdir("Other"));
        for(int row=0;row<180;++row)QVERIFY(root.mkdir(QString("Rows/Item-%1").arg(row,3,10,QChar('0'))));
        TemplateWindow window;window.resize(784,903);window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));
        auto *browser=window.findChild<FileBrowser *>();QVERIFY(browser);browser->setMode(FileBrowser::Mode(mode));if(mode==int(FileBrowser::Mode::Tiles))browser->setZoom(200);QVERIFY(browser->navigate(root.filePath("Rows")));QTRY_VERIFY(browser->settleRestoration());
        const auto wanted=root.filePath("Rows/Item-100");const auto find=[&](QAbstractItemView *view){
            return view->model()->match(view->model()->index(0,view->property("fileNameColumn").toInt(),view->rootIndex()),FileModel::IdentityRole,wanted,1,Qt::MatchExactly).value(0);
        };
        auto *view=browser->activeView();QModelIndex target;QTRY_VERIFY((target=find(view)).isValid());view->scrollTo(target,QAbstractItemView::PositionAtCenter);QCoreApplication::processEvents();
        const auto saved=browser->state();QVERIFY(!saved.scrollIdentity.isEmpty());QVERIFY(saved.scroll.y()>0);const int expected=view->visualRect(target).top();
        auto *tabs=WindowFolderTabs::forBrowser(browser);const int retained=tabs->currentIndex();QVERIFY(tabs->open(root.filePath("Other")));QTRY_COMPARE(tabs->currentIndex(),retained+1);const int other=tabs->currentIndex();
        auto *profiler=static_cast<PaintProfiler *>(qApp);const auto cleanup=qScopeGuard([&]{profiler->afterPaint={};});QList<int> frames;
        profiler->afterPaint=[&](QObject *object){if(tabs->currentIndex()!=retained)return;auto *current=browser->activeView();if(!current||object!=current->viewport())return;
            const auto anchor=find(current);frames.append(anchor.isValid()?current->visualRect(anchor).top():std::numeric_limits<int>::lowest());};
        for(int cycle=0;cycle<12;++cycle){const int before=frames.size();tabs->activate(retained);QTRY_VERIFY(browser->settleRestoration());browser->activeView()->viewport()->update();QTRY_VERIFY(frames.size()>before);
            tabs->activate(other);QTRY_VERIFY(browser->settleRestoration());}
        qInfo()<<"live-tab-anchor-frames"<<mode<<expected<<frames;
        for(int actual:frames)QVERIFY2(qAbs(actual-expected)<=1,qPrintable(QString("Mode %1 expected anchor %2, observed %3").arg(mode).arg(expected).arg(actual)));
    }
    void interruptedTabRestorationCannotReplaceTheSavedAnchor_data(){
        liveTabKeepsEveryViewAtANonTopAnchor_data();
    }
    void interruptedTabRestorationCannotReplaceTheSavedAnchor(){
        QFETCH(int,mode);const int previousScale=Theme::scalePercent();const auto restoreScale=qScopeGuard([previousScale]{Theme::setScalePercent(previousScale);});Theme::setScalePercent(106);
        QTemporaryDir files;QDir root(files.path());QVERIFY(root.mkdir("Rows"));QVERIFY(root.mkdir("Other"));
        for(int row=0;row<240;++row)QVERIFY(root.mkdir(QString("Rows/Item-%1").arg(row,3,10,QChar('0'))));
        TemplateWindow window;window.resize(784,903);window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));
        auto *browser=window.findChild<FileBrowser *>();QVERIFY(browser);browser->setMode(FileBrowser::Mode(mode));if(mode==int(FileBrowser::Mode::Tiles))browser->setZoom(200);
        QVERIFY(browser->navigate(root.filePath("Rows")));QTRY_VERIFY(browser->settleRestoration());
        const auto wanted=root.filePath("Rows/Item-140");const auto find=[&](QAbstractItemView *view){
            return view->model()->match(view->model()->index(0,view->property("fileNameColumn").toInt(),view->rootIndex()),FileModel::IdentityRole,wanted,1,Qt::MatchExactly).value(0);
        };
        auto *view=browser->activeView();QModelIndex target;QTRY_VERIFY((target=find(view)).isValid());view->scrollTo(target,QAbstractItemView::PositionAtCenter);QCoreApplication::processEvents();
        const int expected=view->visualRect(target).top();QVERIFY(browser->state().scroll.y()>0);
        auto *tabs=WindowFolderTabs::forBrowser(browser);const int retained=tabs->currentIndex();QVERIFY(tabs->open(root.filePath("Other")));QTRY_COMPARE(tabs->currentIndex(),retained+1);const int other=tabs->currentIndex();
        for(int cycle=0;cycle<12;++cycle){
            tabs->activate(retained);
            // Slow hosts can receive another tab command before retained rows,
            // native directory verification and the first paint have settled.
            tabs->activate(other);QTRY_VERIFY(browser->settleRestoration());
        }
        auto *profiler=static_cast<PaintProfiler *>(qApp);const auto cleanup=qScopeGuard([&]{profiler->afterPaint={};});QList<int> frames;
        profiler->afterPaint=[&](QObject *object){if(tabs->currentIndex()!=retained)return;auto *current=browser->activeView();if(!current||object!=current->viewport())return;
            const auto anchor=find(current);frames.append(anchor.isValid()?current->visualRect(anchor).top():std::numeric_limits<int>::lowest());};
        tabs->activate(retained);QTRY_VERIFY(browser->settleRestoration());browser->activeView()->viewport()->update();QTRY_VERIFY(!frames.isEmpty());
        qInfo()<<"interrupted-tab-anchor-frames"<<mode<<expected<<frames;
        for(int actual:frames)QVERIFY2(qAbs(actual-expected)<=1,qPrintable(QString("Mode %1 expected anchor %2, observed %3").arg(mode).arg(expected).arg(actual)));
    }
    void copiedInstalledTabStateKeepsEverySavedAnchor(){
        const auto root=qEnvironmentVariable("FRAME_INSTALLED_TAB_STATE_ROOT");if(root.isEmpty())QSKIP("Copied installed-state probe only");
        const auto previous=RuntimePaths::applicationRoot();const auto restore=qScopeGuard([&]{RuntimePaths::initialize(previous,false);});QVERIFY(RuntimePaths::initialize(root,false));
        TemplateWindow window;window.resize(784,903);window.restoreNavigation();window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));
        auto *browser=window.findChild<FileBrowser *>();QVERIFY(browser);auto *tabs=WindowFolderTabs::forBrowser(browser);QVERIFY(tabs);QVERIFY(tabs->count()>1);
        auto *profiler=static_cast<PaintProfiler *>(qApp);const auto cleanup=qScopeGuard([&]{profiler->afterPaint={};});int checked=0;QStringList failures;
        for(int tab=0;tab<tabs->count();++tab){
            const auto saved=tabs->stateAt(tab);qInfo()<<"installed-tab-state"<<tab<<int(saved.mode)<<saved.directory<<saved.scroll<<saved.scrollIdentity<<saved.scrollOffset<<saved.expanded<<saved.tabPresentation.size();
            if(saved.scrollIdentity.isEmpty()||saved.scroll.y()<=0||!QFileInfo(saved.directory).isDir())continue;
            const int away=(tab+1)%tabs->count();tabs->activate(away);QTRY_VERIFY_WITH_TIMEOUT(browser->settleRestoration(),15000);
            QList<int> frames;int firstFrameMs=-1;QElapsedTimer activation;activation.start();profiler->afterPaint=[&](QObject *object){if(tabs->currentIndex()!=tab)return;auto *view=browser->activeView();if(!view||object!=view->viewport())return;
                const auto matches=view->model()->match(view->model()->index(0,view->property("fileNameColumn").toInt(),view->rootIndex()),FileModel::IdentityRole,saved.scrollIdentity,1,Qt::MatchExactly|Qt::MatchRecursive);
                if(frames.isEmpty())firstFrameMs=int(activation.elapsed());frames.append(matches.isEmpty()?std::numeric_limits<int>::lowest():view->visualRect(matches.first()).top());};
            tabs->activate(tab);QVERIFY2(browser->activeView()&&browser->activeView()->model()->rowCount(browser->activeView()->rootIndex())>0,
                "A retained tab must submit nonempty rows synchronously from activate()");
            QTRY_VERIFY_WITH_TIMEOUT(browser->settleRestoration(),15000);browser->activeView()->viewport()->update();QTRY_VERIFY(!frames.isEmpty());QTest::qWait(250);browser->activeView()->viewport()->update();QCoreApplication::processEvents();
            qInfo()<<"installed-tab-anchor-frames"<<tab<<int(saved.mode)<<saved.scroll<<saved.directory<<saved.scrollIdentity<<saved.scrollOffset<<frames<<"first-ms"<<firstFrameMs<<"settled-ms"<<activation.elapsed()<<"rows"<<browser->activeView()->model()->rowCount(browser->activeView()->rootIndex());
            for(int actual:frames)if(qAbs(actual-saved.scrollOffset)>1)failures.append(QString("Tab %1 expected anchor %2, observed %3").arg(tab).arg(saved.scrollOffset).arg(actual));
            ++checked;
        }
        QVERIFY2(checked>0,"Copied installed state has no local non-top tab anchor");
        QVERIFY2(failures.isEmpty(),qPrintable(failures.join(';')));
    }
    void bookmarkMiddleClickDoesNotSubmitAnEmptyBrowserFrame_data(){
        QTest::addColumn<int>("mode");
        QTest::newRow("details")<<int(FileBrowser::Mode::Details);
        QTest::newRow("tree")<<int(FileBrowser::Mode::Tree);
        QTest::newRow("tiles")<<int(FileBrowser::Mode::Tiles);
    }
    void bookmarkMiddleClickDoesNotSubmitAnEmptyBrowserFrame(){
        QFETCH(int,mode);
        QTemporaryDir data,files;const auto prior=RuntimePaths::applicationRoot();const auto restore=qScopeGuard([&]{RuntimePaths::initialize(prior,false);});QVERIFY(RuntimePaths::initialize(data.path(),false));
        QDir root(files.path());QVERIFY(root.mkdir("Source"));QVERIFY(root.mkdir("Target"));QFile source(root.filePath("Source/source.txt"));QVERIFY(source.open(QIODevice::WriteOnly));source.close();QFile entry(root.filePath("Target/item.txt"));QVERIFY(entry.open(QIODevice::WriteOnly));entry.close();
        QVERIFY(FileBookmarks::instance()->add({{root.filePath("Target"),"Target",true}}));
        TemplateWindow window;window.resize(1050,700);window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));
        auto *browser=window.findChild<FileBrowser *>();browser->setMode(FileBrowser::Mode(mode));QVERIFY(browser->navigate(root.filePath("Source")));QTRY_VERIFY(browser->settleRestoration());
        auto *tabs=WindowFolderTabs::forBrowser(browser);const int count=tabs->count();auto *action=browser->findChild<QAction *>("browserBookmarks");QVERIFY(action);action->trigger();
        auto *menu=window.findChild<QWidget *>("fileBookmarksMenu");QVERIFY(menu&&menu->isVisible());auto *list=menu->findChild<MenuList *>("fileBookmarksList");QVERIFY(list);
        QModelIndex target;for(int row=0;row<list->model()->rowCount();++row){const auto index=list->model()->index(row,0);if(index.data(Qt::UserRole).toMap().value("name")=="Target")target=index;}QVERIFY(target.isValid());
        auto *profiler=static_cast<PaintProfiler *>(qApp);const auto cleanup=qScopeGuard([&]{profiler->afterPaint={};});int emptyFrames=0;
        profiler->afterPaint=[&](QObject *object){if(tabs->count()<=count)return;auto *view=browser->activeView();if(object!=browser&&(!view||object!=view->viewport()))return;
            if(!view||(LocalFiles::pathIdentity(browser->directory())==LocalFiles::pathIdentity(root.filePath("Target"))&&view->model()->rowCount(view->rootIndex())==0))++emptyFrames;};
        QTest::mouseClick(list->viewport(),Qt::MiddleButton,Qt::NoModifier,list->visualRect(target).center());QTRY_COMPARE(tabs->count(),count+1);QTRY_VERIFY(browser->settleRestoration());
        QVERIFY(browser->activeView());browser->activeView()->viewport()->update();QCoreApplication::processEvents();QCOMPARE(emptyFrames,0);
    }
    void coldInactiveTabProbe(){
        const auto root=qEnvironmentVariable("FRAME_COLD_TAB_ROOT");if(root.isEmpty())QSKIP("Child-only cold tab restoration probe");QVERIFY(RuntimePaths::initialize(root,false));
        const auto wanted=qEnvironmentVariable("FRAME_COLD_TAB_ANCHOR");const int offset=qEnvironmentVariableIntValue("FRAME_COLD_TAB_OFFSET");
        TemplateWindow window;window.resize(1050,700);window.restoreNavigation();window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));
        auto *browser=window.findChild<FileBrowser *>();QVERIFY(browser);QTRY_VERIFY(browser->settleRestoration());auto *tabs=WindowFolderTabs::forBrowser(browser);QCOMPARE(tabs->count(),2);QCOMPARE(tabs->currentIndex(),0);const auto target=tabs->stateAt(1);
        const bool shortcuts=qEnvironmentVariableIntValue("FRAME_COLD_TAB_SHORTCUTS")!=0;int missingArtwork=0,changedArtwork=0;QHash<QString,QByteArray> artwork;
        QVERIFY(!browser->localFiles()->isDirectoryLoaded(target.directory));auto *profiler=static_cast<PaintProfiler *>(qApp);const auto cleanup=qScopeGuard([profiler]{profiler->afterPaint={};});QList<int> frames;QElapsedTimer elapsed;qint64 firstFrameMs=-1;
        profiler->afterPaint=[&](QObject *object){auto *view=browser->activeView();if(!view||object!=view->viewport()||tabs->currentIndex()!=1)return;
            if(firstFrameMs<0)firstFrameMs=elapsed.elapsed();
            if(!view->model()||view->model()->rowCount(view->rootIndex())==0){frames.append(std::numeric_limits<int>::lowest());return;}
            const auto rootIdentity=LocalFiles::pathIdentity(view->rootIndex().data(FileModel::IdentityRole).toString());if(rootIdentity!=LocalFiles::pathIdentity(target.directory)){frames.append(std::numeric_limits<int>::lowest()+1);return;}
            const auto find=[&](auto &&self,const QModelIndex &parent)->QModelIndex{
                for(int row=0;row<view->model()->rowCount(parent);++row){const auto index=view->model()->index(row,view->property("fileNameColumn").toInt(),parent);
                    if(LocalFiles::pathIdentity(index.data(FileModel::IdentityRole).toString())==LocalFiles::pathIdentity(wanted))return index;
                    if(view->model()->hasChildren(index)){const auto child=self(self,index);if(child.isValid())return child;}}
                return {};};
            const auto anchor=find(find,view->rootIndex());
            frames.append(anchor.isValid()?view->visualRect(anchor).top():std::numeric_limits<int>::lowest()+2);
            if(shortcuts){QSet<QString> seen;const auto kind=view->property("fileViewKind").toString();const int zoom=view->property("fileZoom").isValid()?view->property("fileZoom").toInt():100;
                const int side=kind=="tiles"?FileDelegate::tileMetrics(zoom).artwork:Theme::dp((kind=="details"?36:22)*zoom/100.);
                for(int y=0;y<view->viewport()->height();y+=qMax(1,Theme::dp(4))){const auto index=view->indexAt(QPoint(view->viewport()->width()/2,y)).siblingAtColumn(0);const auto path=index.data(FileModel::PathRole).toString();
                    if(!path.endsWith(".lnk",Qt::CaseInsensitive)||seen.contains(path))continue;seen.insert(path);const auto stamp=index.data(FileModel::ModifiedTimeRole).toDateTime().toMSecsSinceEpoch();
                    const auto image=SystemFileIcons::instance()->request(path,false,qCeil(side*view->viewport()->devicePixelRatioF()),false,stamp);if(image.isNull()){++missingArtwork;continue;}
                    const auto normalized=image.scaled(32,32,Qt::KeepAspectRatio,Qt::SmoothTransformation).convertToFormat(QImage::Format_ARGB32_Premultiplied);
                    const auto digest=QCryptographicHash::hash(QByteArray(reinterpret_cast<const char *>(normalized.constBits()),normalized.sizeInBytes()),QCryptographicHash::Sha256);
                    if(artwork.contains(path)&&artwork.value(path)!=digest)++changedArtwork;else artwork.insert(path,digest);
                }}
        };
        elapsed.start();tabs->activate(1);QTRY_VERIFY(browser->settleRestoration());QTRY_VERIFY(!frames.isEmpty());QTest::qWait(150);profiler->afterPaint={};
        qInfo()<<"cold-tab-submitted-offsets"<<int(target.mode)<<wanted<<offset<<frames<<"first-ms"<<firstFrameMs;
        for(int actual:frames)QCOMPARE(actual,offset);
        if(shortcuts){QVERIFY(!artwork.isEmpty());QCOMPARE(missingArtwork,0);qInfo()<<"native-artwork-promotions"<<changedArtwork;}
    }
    void inactiveTabsRestoreBeforeTheirFirstSubmittedRows_data(){QTest::addColumn<int>("mode");QTest::addColumn<bool>("shortcuts");for(int mode=0;mode<3;++mode)for(bool shortcuts:{false,true})QTest::newRow(qPrintable(QString("%1-%2").arg(mode).arg(shortcuts)))<<mode<<shortcuts;}
    void inactiveTabsRestoreBeforeTheirFirstSubmittedRows(){
        QFETCH(int,mode);QFETCH(bool,shortcuts);
#ifndef Q_OS_WIN
        if(shortcuts)QSKIP("Windows Shell shortcut artwork");
#else
        const auto initialized=CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED);QVERIFY(SUCCEEDED(initialized)||initialized==RPC_E_CHANGED_MODE);
        const auto retireCom=qScopeGuard([&]{if(SUCCEEDED(initialized))CoUninitialize();});
#endif
        QTemporaryDir files,preferences;QDir directory(files.path());QVERIFY(directory.mkdir("A"));QVERIFY(directory.mkpath("B/Parent/Child/Nested"));
        const auto active=directory.filePath("A"),inactive=directory.filePath("B"),deep=directory.filePath("B/Parent/Child/Nested");
        for(int row=0;row<200;++row)for(const auto &root:{inactive,deep}){
            const auto path=QDir(root).filePath(QString("Item-%1.%2").arg(row,3,10,QLatin1Char('0')).arg(shortcuts&&row>=85&&row<=110?"lnk":"txt"));
#ifdef Q_OS_WIN
            if(shortcuts&&row>=85&&row<=110){IShellLinkW *link=nullptr;QVERIFY(SUCCEEDED(CoCreateInstance(CLSID_ShellLink,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&link))));
                const auto targetPath=QDir::toNativeSeparators(QCoreApplication::applicationFilePath()),native=QDir::toNativeSeparators(path);
                QVERIFY(SUCCEEDED(link->SetPath(reinterpret_cast<LPCWSTR>(targetPath.utf16()))));IPersistFile *persist=nullptr;QVERIFY(SUCCEEDED(link->QueryInterface(IID_PPV_ARGS(&persist))));
                const auto saved=persist->Save(reinterpret_cast<LPCOLESTR>(native.utf16()),TRUE);persist->Release();link->Release();QVERIFY(SUCCEEDED(saved));continue;}
#endif
            QFile file(path);QVERIFY(file.open(QIODevice::WriteOnly));}
        const auto previous=RuntimePaths::applicationRoot();const auto restore=qScopeGuard([&]{RuntimePaths::initialize(previous,false);});QVERIFY(RuntimePaths::initialize(preferences.path(),false));QString anchor;int offset=0;
        {
            TemplateWindow window;window.resize(1050,700);window.restoreNavigation();window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));auto *browser=window.findChild<FileBrowser *>();QVERIFY(browser->navigate(active));QTRY_VERIFY(browser->settleRestoration());auto *tabs=WindowFolderTabs::forBrowser(browser);QVERIFY(tabs->open(inactive));QTRY_COMPARE(tabs->currentIndex(),1);QTRY_VERIFY(browser->settleRestoration());
            auto state=browser->state();state.mode=FileBrowser::Mode(mode);state.treeZoom=140;state.tileZoom=140;if(mode==1)state.expanded={directory.filePath("B/Parent"),directory.filePath("B/Parent/Child"),deep};browser->restoreState(state);QTRY_VERIFY(browser->settleRestoration());
            auto *view=browser->activeView();const auto wanted=QDir(mode==1?deep:inactive).filePath(shortcuts?"Item-100.lnk":"Item-100.txt");const auto find=[&]{return view->model()->match(view->model()->index(0,view->property("fileNameColumn").toInt(),view->rootIndex()),FileModel::IdentityRole,wanted,1,Qt::MatchExactly|Qt::MatchRecursive).value(0);};QModelIndex selected;QTRY_VERIFY((selected=find()).isValid());view->scrollTo(selected,QAbstractItemView::PositionAtCenter);QCoreApplication::processEvents();QVERIFY(view->verticalScrollBar()->value()>0);
            if(shortcuts)QTRY_COMPARE_WITH_TIMEOUT(SystemFileIcons::instance()->runningJobs(),0,30000);
            const auto captured=browser->state();anchor=captured.scrollIdentity;offset=captured.scrollOffset;QVERIFY(!anchor.isEmpty());tabs->activate(0);QTRY_VERIFY(browser->settleRestoration());
        }
        QProcess child;auto environment=QProcessEnvironment::systemEnvironment();environment.insert("FRAME_COLD_TAB_ROOT",preferences.path());environment.insert("FRAME_COLD_TAB_ANCHOR",anchor);environment.insert("FRAME_COLD_TAB_OFFSET",QString::number(offset));environment.insert("FRAME_COLD_TAB_SHORTCUTS",shortcuts?"1":"0");child.setProcessEnvironment(environment);
        const auto report=QDir(preferences.path()).filePath(QString("cold-tab-probe-%1-%2.txt").arg(mode).arg(shortcuts));child.start(QCoreApplication::applicationFilePath(),{"coldInactiveTabProbe","-o",report+",txt"});QVERIFY(child.waitForStarted(5000));QVERIFY(child.waitForFinished(60000));QFile file(report);QVERIFY(file.open(QIODevice::ReadOnly));
        const auto result=QByteArray("child exit=")+QByteArray::number(child.exitCode())+" status="+QByteArray::number(child.exitStatus())+'\n'+file.readAll()+child.readAllStandardError();QVERIFY2(child.exitStatus()==QProcess::NormalExit&&child.exitCode()==0,result.constData());
    }
    void horizontalEdgeFadeMatchesTheSharedVerticalCurve(){
        for(qreal ratio:{1.,1.25,1.5,2.})for(bool increasing:{false,true})for(bool stronger:{false,true}){
            const int extent=qRound(24*ratio);QImage horizontal(extent,extent,QImage::Format_ARGB32_Premultiplied),vertical=horizontal;horizontal.fill(Qt::transparent);vertical.fill(Qt::transparent);horizontal.setDevicePixelRatio(ratio);vertical.setDevicePixelRatio(ratio);
            const auto fill=[](QPainter &p,const QRectF &stripe){p.fillRect(stripe,Qt::white);};
            {QPainter painter(&horizontal);PixelPaint::edgeFade(painter,QRectF(0,0,24,24),Qt::Horizontal,increasing,fill,stronger);}
            {QPainter painter(&vertical);PixelPaint::edgeFade(painter,QRectF(0,0,24,24),increasing,fill,stronger);}
            int previous=increasing?0:255;for(int x=0;x<extent;++x){const int alpha=horizontal.pixelColor(x,extent/2).alpha();QVERIFY(increasing?alpha>=previous:alpha<=previous);previous=alpha;for(int y=0;y<extent;++y)QCOMPARE(horizontal.pixel(x,y),vertical.pixel(y,x));}
            QCOMPARE(horizontal.pixelColor(0,extent/2).alpha(),increasing?0:255);QCOMPARE(horizontal.pixelColor(extent-1,extent/2).alpha(),increasing?255:0);
        }
    }
  void coldRestorationKeepsTheFooterAtTheBottomBeforeAViewExists(){
    QTemporaryDir directory;QVERIFY(QDir(directory.path()).mkpath("Parent/Child"));
    FileBrowser::State state;state.mode=FileBrowser::Mode::Tree;state.directory=directory.path();
    state.expanded={directory.filePath("Parent"),directory.filePath("Parent/Child")};
    FileBrowser browser(nullptr,nullptr,FileBrowser::Presentation::Browser,&state);
    browser.resize(1100,700);browser.show();browser.layout()->activate();
    auto *footer=browser.findChild<QWidget *>("browserFooter");QVERIFY(footer);
    QVERIFY2(footer->geometry().bottom()>=browser.height()-2,"Pending directory admission must retain the viewport's expanding slot");
    QTRY_VERIFY(browser.settleRestoration());QVERIFY(browser.activeView());browser.layout()->activate();
    QVERIFY(footer->geometry().bottom()>=browser.height()-2);
    QVERIFY(browser.activeView()->height()>browser.height()/2);
  }
    void rootOverlaysCannotPaintIntoTheInlineShadowExterior(){
        QWidget root;root.setAttribute(Qt::WA_TranslucentBackground);root.resize(400,300);
        class Cover final:public QWidget{public:using QWidget::QWidget;void paintEvent(QPaintEvent *)override{QPainter p(this);p.fillRect(rect(),Qt::red);}};
        Cover cover(&root);StarfieldWidget stars(&root);stars.hide();CornerClip clip(&root);
        for(int radius:{0,12})for(const QSize size:{QSize(400,300),QSize(517,283),QSize(321,397)}){
            root.resize(size);cover.setGeometry(root.rect());const QRect body=root.rect().adjusted(24,24,-24,-24);
            clip.synchronize(body,radius,24);clip.raise();root.show();QVERIFY(QTest::qWaitForWindowExposed(&root));
            cover.hide();stars.hide();const auto expected=root.grab().toImage();
            for(QWidget *overlay:{static_cast<QWidget *>(&cover),static_cast<QWidget *>(&stars)}){
            overlay->show();clip.raise();const auto actual=root.grab().toImage();
            int checked=0;for(int y=0;y<actual.height();++y)for(int x=0;x<actual.width();++x){
                const QPointF point((x+.5)/actual.devicePixelRatio(),(y+.5)/actual.devicePixelRatio());
                if(QRectF(body).adjusted(-2,-2,2,2).contains(point))continue;
                QCOMPARE(actual.pixel(x,y),expected.pixel(x,y));++checked;
            }QVERIFY(checked>1000);overlay->hide();}
            root.move(root.pos()+QPoint(19,11));
        }
    }
    void wheelScaleKeepsTheTabConnectionInEveryBackingFrame(){
        const int previous=Theme::scalePercent();const auto restore=qScopeGuard([&]{Theme::setScalePercent(previous);});
        QTemporaryDir directory;TemplateWindow window;window.resize(1200,800);window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));
        auto *tabs=WindowFolderTabs::forBrowser(window.findChild<FileBrowser *>());QVERIFY(tabs->open(directory.path()));
        QTRY_COMPARE(window.findChild<FileBrowser *>()->directory(),directory.path());
        QTRY_VERIFY(tabs->bar()->isVisible());
        auto *bar=tabs->bar();auto *profiler=static_cast<PaintProfiler *>(qApp);QString failure;int frames=0;
        const auto retire=qScopeGuard([&]{profiler->afterPaint={};});
        profiler->afterPaint=[&](QObject *object){
            auto *widget=qobject_cast<QWidget *>(object);if(!widget||widget->window()!=&window||widget->objectName()!="roundedCornerClip")return;
            ++frames;auto *connection=window.findChild<QWidget *>("titleTabSurfaceConnection");
            if(!connection){
                failure=QString("Missing connection scale %1 bar %2,%3 height %4 visible %5 tabs %6").arg(Theme::scalePercent()).arg(bar->mapTo(&window,QPoint()).x()).arg(bar->mapTo(&window,QPoint()).y()).arg(bar->height()).arg(bar->isVisible()).arg(tabs->count());
                for(auto *parent=window.findChild<FileBrowser *>()->parentWidget();parent;parent=parent->parentWidget())if(auto *surface=dynamic_cast<Surface *>(parent)){failure+=QString(" cardTop %1 visible %2").arg(surface->mapTo(&window,QPoint()).y()).arg(surface->isVisible());break;}
                return;
            }
            const auto *image=dynamic_cast<const QImage *>(window.backingStore()->paintDevice());if(!image)return;
            const qreal ratio=image->devicePixelRatio();const int x=qRound(bar->mapTo(&window,bar->tabRect(tabs->currentIndex()).center()).x()*ratio);
            const int edge=qRound(connection->parentWidget()->mapTo(&window,QPoint()).y()*ratio);
            for(int y=edge-2;y<=edge+1;++y)if(image->pixelColor(x,y)!=Theme::surface)
                failure=QString("Scale %1 DPR %2 frame %3 row %4/%5 has a seam").arg(Theme::scalePercent()).arg(ratio).arg(frames).arg(y).arg(edge);
        };
        const bool previousDark=Theme::dark;const auto restoreDark=qScopeGuard([&]{Theme::setDark(previousDark);});
        for(bool night:{false,true}){
        Theme::setDark(night);Theme::setScalePercent(85);
        for(int direction:{1,-1})for(int step=0;step<17;++step){
            QWheelEvent wheel(QPointF(200,20),window.mapToGlobal(QPoint(200,20)),QPoint(),QPoint(0,direction*120),Qt::NoButton,Qt::ControlModifier,Qt::NoScrollPhase,false);
            QApplication::sendEvent(&window,&wheel);QTest::qWait(2);
            QVERIFY2(failure.isEmpty(),qPrintable(failure));
        }
        }
        QVERIFY(frames>10);
    }
    void scaleTransactionPreservesDisabledRootsAndDestroyedWindows(){
        const int previous=Theme::scalePercent();const auto restore=qScopeGuard([&]{Theme::setScalePercent(previous);});
        QWidget enabled,disabled;enabled.show();disabled.show();
        disabled.setUpdatesEnabled(false);
        QPointer<QWidget> temporary=new QWidget;temporary->show();
        connect(Theme::notifier(),&Theme::Notifier::scaleChanged,&enabled,[&]{delete temporary.data();enabled.repaint();});
        Theme::setScalePercent(previous==200?199:previous+1);
        QVERIFY(enabled.updatesEnabled());QVERIFY(!disabled.updatesEnabled());QVERIFY(!temporary);
    }
    void starfieldPageExitRetiresTheSceneAndItsBackingPixels(){
        TemplateWindow window;window.resize(960,640);window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));
        for(int destination:{int(SideNavigation::LayoutPage),int(SideNavigation::AboutPage)}){
            window.showPage(SideNavigation::ItemsPage);
            QPointer<StarfieldWidget> stars=window.findChild<StarfieldWidget *>();QVERIFY(stars);
            QTest::qWait(40);window.showPage(destination);
            // The existing 140 ms page fade is intentional; wait on retirement,
            // not a new timeout in the product or an arbitrary long test sleep.
            QTRY_VERIFY(stars.isNull());
            QVERIFY(!window.findChild<QWidget *>("itemsStarfieldLogin"));
            QVERIFY(!window.property("starfieldBackgroundStrength").isValid());
            QCoreApplication::sendPostedEvents(nullptr,QEvent::UpdateRequest);QCoreApplication::processEvents();
            auto *device=dynamic_cast<const QImage *>(window.backingStore()->paintDevice());QVERIFY(device&&!device->isNull());
            const QImage settled=device->copy();const auto repainted=window.grab().toImage();
            auto *page=window.findChild<QScrollArea *>("pageViewport");QVERIFY(page);
            const QRect area=page->geometry().translated(page->parentWidget()->mapTo(&window,QPoint()));
            const qreal ratio=settled.devicePixelRatio();
            for(int y=qCeil(area.top()*ratio);y<qFloor(area.bottom()*ratio);++y)
                for(int x=qCeil(area.left()*ratio);x<qFloor(area.right()*ratio);++x)
                    QCOMPARE(settled.pixel(x,y),repainted.pixel(x,y));
        }
    }
    void physicalEdgeClipNeverPaintsBeyondOnePixel(){
        for(qreal ratio:{1.,1.25,1.5,2.})for(auto edge:{Qt::TopEdge,Qt::BottomEdge,Qt::LeftEdge,Qt::RightEdge}){
            QImage image(QSize(qRound(64*ratio),qRound(40*ratio)),QImage::Format_ARGB32_Premultiplied);image.setDevicePixelRatio(ratio);image.fill(Qt::transparent);
            const QRectF bounds(4,7,32,9);QPainter painter(&image);painter.translate(.2,.3);PixelPaint::clipToPhysicalEdge(painter,bounds,edge);painter.fillRect(bounds,Qt::white);painter.end();
            const bool vertical=edge==Qt::LeftEdge||edge==Qt::RightEdge;const int axis=qRound((vertical?(edge==Qt::LeftEdge?4.2:36.2):(edge==Qt::TopEdge?7.3:16.3))*ratio)-((edge==Qt::BottomEdge||edge==Qt::RightEdge)?1:0);int painted=0;
            for(int y=0;y<image.height();++y)for(int x=0;x<image.width();++x)if(qAlpha(image.pixel(x,y))){++painted;QCOMPARE(vertical?x:y,axis);}QVERIFY(painted>0);
        }
    }
    void openBottomOutlineRetainsTheOtherPhysicalEdges(){
        for(qreal ratio:{1.,1.25,1.5,2.}){
            const auto render=[&](Qt::Edges open){QImage image(QSize(qRound(80*ratio),qRound(40*ratio)),QImage::Format_ARGB32_Premultiplied);image.setDevicePixelRatio(ratio);image.fill(Qt::transparent);
                QPainter painter(&image);QPainterPath path;path.addRect(QRectF(10,8,60,24));QPainterPath edge;edge.moveTo(10,32);edge.lineTo(10,8);edge.lineTo(70,8);edge.lineTo(70,32);
                PixelPaint::outlinedPath(painter,path,open?edge:path,QColor(32,32,32),QColor(230,230,230));painter.end();return image;};
            const auto closed=render({}),opened=render(Qt::BottomEdge);const int last=qRound(32*ratio)-1;
            for(int y=0;y<opened.height();++y)for(int x=0;x<opened.width();++x)if(y!=last)QCOMPARE(opened.pixel(x,y),closed.pixel(x,y));
            for(int x=qCeil(12*ratio);x<qFloor(68*ratio);++x){QCOMPARE(closed.pixelColor(x,last),QColor(230,230,230));QCOMPARE(opened.pixelColor(x,last),QColor(32,32,32));}
        }
    }
    void preparedTileBackgroundMatchesPerCellErasure(){
        ThemeAppearance::instance()->applyColors();
        class ErasingDelegate final:public QStyledItemDelegate {
        public:QAbstractItemDelegate *original;bool erase=false;mutable int preparedCalls=0;
            ErasingDelegate(QAbstractItemDelegate *source,QObject *parent):QStyledItemDelegate(parent),original(source){}
            void paint(QPainter *p,const QStyleOptionViewItem &option,const QModelIndex &index)const override{
                const auto *tiles=qobject_cast<const FileTiles *>(option.widget);
                if(tiles&&tiles->backgroundPreparedForItems())++preparedCalls;
                if(erase){p->save();p->setClipRect(option.rect,Qt::IntersectClip);p->setRenderHint(QPainter::Antialiasing,false);
                    Surface::paintBackground(*p,option.rect,tiles?tiles->viewport():option.widget);p->restore();}
                original->paint(p,option,index);
            }
            QSize sizeHint(const QStyleOptionViewItem &option,const QModelIndex &index)const override{return original->sizeHint(option,index);}
        };
        for(bool night:{false,true}){
            Theme::setDark(night);Surface surface(Surface::Kind::Table);QVBoxLayout layout(&surface);
            QStandardItemModel model(45,1);model.setProperty("fileNameColumn",0);
            for(int row=0;row<45;++row){const auto index=model.index(row,0);model.setData(index,QString("File-%1 wrapped label.txt").arg(row));model.setData(index,FileModel::Name,FileModel::ColumnKindRole);}
            auto *view=new FileTiles(&model,&surface);layout.addWidget(view);surface.resize(643,427);surface.show();QVERIFY(QTest::qWaitForWindowExposed(&surface));
            auto *delegate=new ErasingDelegate(view->itemDelegate(),view);view->setItemDelegate(delegate);
            view->selectionModel()->select(model.index(1,0),QItemSelectionModel::Select);view->verticalScrollBar()->setValue(37);QCoreApplication::processEvents();
            for(qreal ratio:{1.,1.25,1.5,2.}){
                const auto render=[&](bool erase){delegate->erase=erase;QImage image(qCeil(view->viewport()->width()*ratio),qCeil(view->viewport()->height()*ratio),QImage::Format_RGB32);
                    image.setDevicePixelRatio(ratio);image.fill(Qt::magenta);QPainter painter(&image);view->viewport()->render(&painter);return image;};
                for(bool eraseFirst:{true,false}){
                const auto first=render(eraseFirst);
                const auto second=render(!eraseFirst);
                const auto &prepared=eraseFirst?second:first;
                const auto &erased=eraseFirst?first:second;
                if(prepared!=erased){
                    QRect changed;
                    int count=0;
                    for(int y=0;y<prepared.height();++y)for(int x=0;x<prepared.width();++x){
                        if(prepared.pixel(x,y)==erased.pixel(x,y))continue;
                        changed|=QRect(x,y,1,1);
                        if(count++<4)qInfo()<<"tile-raster-delta"<<QPoint(x,y)<<prepared.pixelColor(x,y)<<erased.pixelColor(x,y);
                    }
                    qInfo()<<"tile-raster-difference"<<night<<ratio<<count<<changed;
                }
                QCOMPARE(prepared,erased);QVERIFY(delegate->preparedCalls>0);QVERIFY(!view->backgroundPreparedForItems());
                }
            }
        }
    }
    void inactiveSelectionDoesNotComputeTileGeometry(){
        class GeometryList final:public QListView {
        public:mutable int lookups=0;
            QRect visualRect(const QModelIndex &index)const override{++lookups;return QListView::visualRect(index);}
        } view;
        QStandardItemModel model(1,1);model.setData(model.index(0,0),"Item");view.setModel(&model);view.setProperty("fileViewKind","tiles");view.setProperty("fileZoom",100);
        view.resize(400,200);view.show();QVERIFY(QTest::qWaitForWindowExposed(&view));
        QImage image(400,200,QImage::Format_ARGB32_Premultiplied);image.fill(Qt::transparent);QPainter painter(&image);
        view.lookups=0;FileDelegate::paintSelection(painter,&view,model.index(0,0),false,false);QCOMPARE(view.lookups,0);
        FileDelegate::paintSelection(painter,&view,model.index(0,0),true,false);QVERIFY(view.lookups>0);
    }
    void tilePaintAndLayoutDiagnostic(){
        if(!qEnvironmentVariableIsSet("CRF_PROFILE_TILE_DELEGATE"))QSKIP("Explicit owned diagnostic ablation; not performance acceptance");
        Theme::setDark(true);TemplateWindow window(nullptr,nullptr,nullptr,TemplateWindow::FilesSource::Samples);window.resize(1280,800);window.showSavedState();QVERIFY(QTest::qWaitForWindowExposed(&window));
        auto *browser=window.findChild<FileBrowser *>();auto *table=window.findChild<FileTable *>();QVERIFY(browser&&table);
        auto *proxy=qobject_cast<QSortFilterProxyModel *>(table->model());QVERIFY(proxy);auto *source=dynamic_cast<FileModel *>(proxy->sourceModel());QVERIFY(source);
        QVector<FileEntry> rows;for(int row=0;row<1000;++row){FileEntry value;value.name=QString("motion-%1.txt").arg(row);value.id=QString("profile-%1").arg(row);rows.append(value);}source->appendBatch(rows);
        browser->setMode(FileBrowser::Mode::Tiles);auto *view=browser->activeView();QVERIFY(view);
        class TimedDelegate final:public QStyledItemDelegate {
        public:QAbstractItemDelegate *source;mutable qint64 paintNs=0,hintNs=0;mutable int paints=0,hints=0;int suppress=0;
            TimedDelegate(QAbstractItemDelegate *original,QObject *parent):QStyledItemDelegate(parent),source(original){}
            void paint(QPainter *p,const QStyleOptionViewItem &option,const QModelIndex &index)const override{
                ++paints;QElapsedTimer clock;clock.start();
                if(suppress!=1){p->save();if(suppress==2)p->setClipRect(QRect(),Qt::IntersectClip);source->paint(p,option,index);p->restore();}paintNs+=clock.nsecsElapsed();
            }
            QSize sizeHint(const QStyleOptionViewItem &option,const QModelIndex &index)const override{
                ++hints;QElapsedTimer clock;clock.start();const auto result=source->sizeHint(option,index);hintNs+=clock.nsecsElapsed();return result;
            }
        };
        auto *delegate=new TimedDelegate(view->itemDelegate(),view);view->setItemDelegate(delegate);
        const auto drain=[]{QCoreApplication::processEvents();QCoreApplication::sendPostedEvents(nullptr,QEvent::UpdateRequest);QCoreApplication::processEvents();};drain();QTest::qWait(250);drain();
        auto *bar=view->verticalScrollBar();QVERIFY(bar->maximum()>0);
        for(int suppress:{0,1,2}){
            delegate->suppress=suppress;delegate->paintNs=delegate->hintNs=0;delegate->paints=delegate->hints=0;QElapsedTimer clock;clock.start();
            for(int frame=0;frame<60;++frame){bar->setValue(frame*47%(bar->maximum()+1));drain();}
            qInfo()<<"tile-diagnostic suppress-content"<<suppress<<"elapsed-ns"<<clock.nsecsElapsed()<<"delegate-paint-ns"<<delegate->paintNs<<"paint-count"<<delegate->paints<<"sizehint-ns"<<delegate->hintNs<<"hint-count"<<delegate->hints;
        }
    }
    void sidebarTransitionPixelFrames(){sidebarTransitionPixelFramesImpl();}
    void sidebarTransitionInterruptionFrames(){sidebarTransitionInterruptionFramesImpl();}
    void realDirectorySidebarCostByView(){
        QTemporaryDir directory;QVERIFY(directory.isValid());QDir root(directory.path());
        for(int row=0;row<160;++row){QFile file(root.filePath(QString("profile-%1.txt").arg(row)));QVERIFY(file.open(QIODevice::WriteOnly));file.write("sample");}
        TemplateWindow window;window.resize(1280,800);window.showSavedState();QVERIFY(QTest::qWaitForWindowExposed(&window));
        auto *browser=window.findChild<FileBrowser *>();QVERIFY(browser);QVERIFY(browser->navigate(root.path()));
        QTRY_VERIFY_WITH_TIMEOUT(browser->localFiles()->isDirectoryLoaded(root.path()),15000);
        auto *toggle=window.findChild<QAction *>("toggleSideNavigation");QVERIFY(toggle);
        for(auto mode:{FileBrowser::Mode::Details,FileBrowser::Mode::Tree,FileBrowser::Mode::Tiles}){
            browser->setMode(mode);QCoreApplication::processEvents();QTest::qWait(300);
            qInfo()<<"sidebar-real-directory-view"<<int(mode);
            measureSidebarDetailed(static_cast<PaintProfiler *>(qApp),window,browser,toggle,Theme::dark);
        }
    }
    void resizeScrollAndNavigationCost(){
        for(bool night:{false,true}){
            Theme::setDark(night);auto *appearance=ThemeAppearance::instance();appearance->preview(ThemeAppearance::defaultPrimary(night),ThemeAppearance::defaultBrightness(night));appearance->flushPreview();
            TemplateWindow window(nullptr,nullptr,nullptr,TemplateWindow::FilesSource::Samples);window.resize(1280,800);window.showSavedState();QVERIFY(QTest::qWaitForWindowExposed(&window));
            auto *browser=window.findChild<FileBrowser *>();QVERIFY(browser);auto *table=window.findChild<FileTable *>();QVERIFY(table);
            auto *proxy=qobject_cast<QSortFilterProxyModel *>(table->model());QVERIFY(proxy);auto *source=dynamic_cast<FileModel *>(proxy->sourceModel());QVERIFY(source);
            QVector<FileEntry> entries;for(int row=0;row<1000;++row){FileEntry item;item.name=QString("motion-%1.txt").arg(row);item.id=QString("motion-%1").arg(row);entries.append(item);}source->appendBatch(entries);
            auto *toggle=window.findChild<QAction *>("toggleSideNavigation");QVERIFY(toggle);
            const auto drain=[]{QCoreApplication::processEvents();QCoreApplication::sendPostedEvents(nullptr,QEvent::UpdateRequest);QCoreApplication::processEvents();};
            drain();QTest::qWait(250);drain();
            auto *profiler=static_cast<PaintProfiler *>(qApp);ProcessStatsBackend counters;counters.sample(true,true,false);
            const auto measure=[&](const char *phase,const std::function<void(int)> &step,int frames){
                qInfo()<<"host-motion-begin"<<night<<phase;
                if(Theme::starfieldDiagnosticsEnabled())Theme::starfieldFieldTiming={};
                QVector<qint64> costs,steps,drains;profiler->paints.clear();profiler->paintCounts.clear();profiler->updateNs=0;profiler->updateCount=0;profiler->measuring=true;
                for(int frame=0;frame<frames;++frame){
                    QElapsedTimer clock;clock.start();
                    step(frame);
                    const auto synchronous=clock.nsecsElapsed();
                    drain();
                    const auto total=clock.nsecsElapsed();
                    costs.append(total);steps.append(synchronous);drains.append(total-synchronous);
                }
                profiler->measuring=false;std::sort(costs.begin(),costs.end());
                std::sort(steps.begin(),steps.end());std::sort(drains.begin(),drains.end());
                const int p95=(frames-1)*95/100;
                qInfo()<<"host-motion-dispatch"<<night<<phase<<"step-p95-ns"<<steps[p95]<<"drain-p95-ns"<<drains[p95];
                qInfo()<<"host-motion-paint-counts"<<night<<phase<<profiler->paintCounts;
                if(Theme::starfieldDiagnosticsEnabled()){
                    const auto field=Theme::starfieldFieldTiming;
                    qInfo()<<"host-motion-field"<<night<<phase<<"root-ns"<<field.rootNs<<"surface-ns"<<field.surfaceNs;
                }
                qInfo()<<"host-motion"<<night<<phase<<"dpr"<<window.devicePixelRatioF()<<"p50-ns"<<costs[costs.size()/2]<<"p95-ns"<<costs[(costs.size()-1)*95/100]<<"max-ns"<<costs.last()<<"paint-ns"<<profiler->paints<<"update-ns"<<profiler->updateNs<<"update-count"<<profiler->updateCount<<"stats"<<counters.sample(true,true,false);
            };
            measure("resize",[&](int frame){window.resize(1200+frame%20*4,740+frame%20*3);},60);
#ifdef Q_OS_WIN
            const auto nativeResize=[&](const char *phase){
                const auto handle=reinterpret_cast<HWND>(window.winId());RECT original{};QVERIFY(GetWindowRect(handle,&original));
                SendMessageW(handle,WM_ENTERSIZEMOVE,0,0);const auto leave=qScopeGuard([&]{SendMessageW(handle,WM_EXITSIZEMOVE,0,0);});
                measure(phase,[&](int frame){RECT proposal=original;proposal.right+=frame%20*3;proposal.bottom+=frame%20*2;
                    SendMessageW(handle,WM_SIZING,WMSZ_BOTTOMRIGHT,reinterpret_cast<LPARAM>(&proposal));
                    QVERIFY(SetWindowPos(handle,nullptr,0,0,proposal.right-proposal.left,proposal.bottom-proposal.top,SWP_NOMOVE|SWP_NOZORDER|SWP_NOACTIVATE));},60);
            };
            nativeResize("native-live-resize");
#endif
            for(auto mode:{FileBrowser::Mode::Details,FileBrowser::Mode::Tree,FileBrowser::Mode::Tiles}){
                browser->setMode(mode);drain();auto *view=browser->activeView();QVERIFY(view);auto *bar=view->verticalScrollBar();QVERIFY(bar->maximum()>0);
                measure(mode==FileBrowser::Mode::Details?"details-scroll":mode==FileBrowser::Mode::Tree?"tree-scroll":"tiles-scroll",[&](int frame){bar->setValue((frame*47)%(bar->maximum()+1));},60);
            }
#ifdef Q_OS_WIN
            nativeResize("native-live-resize-tiles");
#endif
            QVector<qint64> intervals;QElapsedTimer animationClock;int lastWidth=-1,paintedWidths=0;qint64 lastPaint=-1;
            profiler->afterPaint=[&](QObject *object){auto *viewport=browser->activeView()->viewport();if(object!=viewport||!animationClock.isValid()||viewport->width()==lastWidth)return;
                const auto now=animationClock.nsecsElapsed();if(lastPaint>=0)intervals.append(now-lastPaint);lastPaint=now;lastWidth=viewport->width();++paintedWidths;};
            measure("sidebar",[&](int){lastPaint=-1;lastWidth=browser->activeView()->viewport()->width();animationClock.restart();toggle->trigger();QTest::qWait(180);},6);
            profiler->afterPaint={};std::sort(intervals.begin(),intervals.end());QVERIFY(!intervals.isEmpty());
            qInfo()<<"sidebar-painted-widths"<<night<<paintedWidths<<"interval-p95-ns"<<intervals[(intervals.size()-1)*95/100]<<"max-ns"<<intervals.last();
            measureSidebarDetailed(static_cast<PaintProfiler *>(qApp),window,browser,toggle,night);
        }
    }
    void sharedDirtySubmissionNeedsNoPointerMovement_data(){
        QTest::addColumn<int>("route");QTest::addColumn<bool>("frameless");
        for(bool frameless:{true,false}){
            const QString prefix=frameless?QString():QString("ordinary-widget/");
            QTest::newRow(qPrintable(prefix+"programmatic-state"))<<0<<frameless;
            QTest::newRow(qPrintable(prefix+"mouse-release-state"))<<1<<frameless;
            QTest::newRow(qPrintable(prefix+"keyboard-state"))<<2<<frameless;
            QTest::newRow(qPrintable(prefix+"standard-header-sort"))<<3<<frameless;
#ifdef Q_OS_WIN
            QTest::newRow(qPrintable(prefix+"native-header-sort"))<<4<<frameless;
#endif
        }
    }
    void sharedDirtySubmissionNeedsNoPointerMovement(){
        QFETCH(int,route);QFETCH(bool,frameless);WindowServices::instance();
        class Panel final:public QWidget {
        public:bool changed=false;
            void change(){changed=true;update();}
        protected:
            void paintEvent(QPaintEvent *)override{QPainter painter(this);painter.fillRect(rect(),changed?Qt::red:Qt::blue);}
            void mouseReleaseEvent(QMouseEvent *event)override{change();event->accept();}
            void keyPressEvent(QKeyEvent *event)override{if(event->key()==Qt::Key_Space){change();event->accept();}else QWidget::keyPressEvent(event);}
        };
        std::unique_ptr<QWidget> owner;
        if(frameless)owner=std::make_unique<FramelessWindow>();else owner=std::make_unique<QWidget>();
        auto &window=*owner;QStandardItemModel model(3,1);model.setData(model.index(0,0),"111");model.setData(model.index(1,0),"222");model.setData(model.index(2,0),"333");
        auto *panel=new Panel;panel->setFocusPolicy(Qt::StrongFocus);auto *tree=new QTreeView;
        QWidget *content=panel;
        if(route>=3){tree->setModel(&model);tree->setSortingEnabled(true);tree->header()->setSectionsClickable(true);tree->sortByColumn(0,Qt::AscendingOrder);content=tree;delete panel;panel=nullptr;}
        else {delete tree;tree=nullptr;}
        if(auto *frame=dynamic_cast<FramelessWindow *>(&window))frame->setContent(content);
        else {auto *layout=new QVBoxLayout(&window);layout->addWidget(content);}
        window.resize(700,500);window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));if(panel)panel->setFocus();
        for(int pass=0;pass<3;++pass)QCoreApplication::processEvents();
        class RetainedDirtyRequest final:public QObject {
        public:bool armed=true;int suppressed=0;
        protected:bool eventFilter(QObject *,QEvent *event)override{
            if(armed&&event->type()==QEvent::UpdateRequest){armed=false;++suppressed;return true;}return false;
        }
        } retained;window.installEventFilter(&retained);
        auto *profiler=static_cast<PaintProfiler *>(qApp);bool committed=false;QEventLoop idle;QTimer deadline;deadline.setSingleShot(true);
        const auto retire=qScopeGuard([&]{profiler->afterPaint={};});
        connect(&deadline,&QTimer::timeout,&idle,&QEventLoop::quit);
        profiler->afterPaint=[&](QObject *object){
            const bool correct=panel?object==panel&&panel->changed:object==tree->viewport()&&model.index(0,0).data().toString()=="333";
            if(correct){committed=true;QMetaObject::invokeMethod(&idle,&QEventLoop::quit,Qt::QueuedConnection);}
        };
        const auto click=[](QWidget *target){const QPointF local(30,10),global=target->mapToGlobal(local.toPoint());
            QMouseEvent press(QEvent::MouseButtonPress,local,global,Qt::LeftButton,Qt::LeftButton,Qt::NoModifier);QApplication::sendEvent(target,&press);
            QMouseEvent release(QEvent::MouseButtonRelease,local,global,Qt::LeftButton,Qt::NoButton,Qt::NoModifier);QApplication::sendEvent(target,&release);
        };
        if(route==0)panel->change();else if(route==1)click(panel);
        else if(route==2){QKeyEvent press(QEvent::KeyPress,Qt::Key_Space,Qt::NoModifier),release(QEvent::KeyRelease,Qt::Key_Space,Qt::NoModifier);QApplication::sendEvent(panel,&press);QApplication::sendEvent(panel,&release);}
        else if(route==3){click(tree->header()->viewport());QCOMPARE(model.index(0,0).data().toString(),QString("333"));}
#ifdef Q_OS_WIN
        else {
            const auto point=tree->header()->viewport()->mapTo(&window,QPoint(30,10));const auto ratio=window.devicePixelRatioF();
            const auto position=MAKELPARAM(qRound(point.x()*ratio),qRound(point.y()*ratio));
            const auto handle=reinterpret_cast<HWND>(window.winId());
            QVERIFY(PostMessageW(handle,WM_LBUTTONDOWN,MK_LBUTTON,position));QVERIFY(PostMessageW(handle,WM_LBUTTONUP,0,position));
        }
#endif
        QCoreApplication::sendPostedEvents(&window,QEvent::UpdateRequest);
        deadline.start(2000);idle.exec();QCOMPARE(retained.suppressed,1);
        QVERIFY2(committed,"Dirty state was never submitted by the shared window pipeline without another pointer event");
    }
    void cleanInputDoesNotForceAnUnrelatedPaint(){
        FramelessWindow window;auto *content=new QWidget;window.setContent(content);window.resize(500,350);window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));for(int pass=0;pass<3;++pass)QCoreApplication::processEvents();
        auto *profiler=static_cast<PaintProfiler *>(qApp);int paints=0;
        const auto retire=qScopeGuard([&]{profiler->afterPaint={};});
        profiler->afterPaint=[&](QObject *object){if(object==content)++paints;};
        const QPointF local(20,20),global=content->mapToGlobal(local.toPoint());
        for(int input=0;input<20;++input){QMouseEvent move(QEvent::MouseMove,local,global,Qt::NoButton,Qt::NoButton,Qt::NoModifier);QApplication::sendEvent(content,&move);}
        for(int pass=0;pass<3;++pass){QCoreApplication::sendPostedEvents(nullptr,QEvent::MetaCall);QCoreApplication::sendPostedEvents(&window,QEvent::UpdateRequest);}
        QCOMPARE(paints,0);
    }
    void repeatedLayoutRequestsShareOneQueuedCommit(){
        FramelessWindow window;auto *content=new QWidget;auto *layout=new QVBoxLayout(content);
        layout->addWidget(new QLabel("One coalesced commit",content));window.setContent(content);
        window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));QCoreApplication::processEvents();
        auto *profiler=static_cast<PaintProfiler *>(qApp);int paints=0;
        const auto release=qScopeGuard([profiler]{profiler->afterPaint={};});
        profiler->afterPaint=[&](QObject *object){if(object==content)++paints;};
        for(int request=0;request<20;++request)window.requestPresentationFrame();
        QCoreApplication::sendPostedEvents(nullptr,QEvent::MetaCall);
        QCoreApplication::sendPostedEvents(&window,QEvent::UpdateRequest);
        QCOMPARE(paints,1);
    }
    void anEmptyUpdateRequestDoesNotSupersedeARequiredLayoutCommit(){
        FramelessWindow window;auto *content=new QWidget;auto *layout=new QVBoxLayout(content);
        layout->addWidget(new QLabel("An empty dispatch is not a frame",content));window.setContent(content);
        window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));QCoreApplication::processEvents();
        auto *profiler=static_cast<PaintProfiler *>(qApp);int paints=0;
        const auto release=qScopeGuard([profiler]{profiler->afterPaint={};});
        profiler->afterPaint=[&](QObject *object){if(object==content)++paints;};
        window.requestPresentationFrame();QEvent empty(QEvent::UpdateRequest);QApplication::sendEvent(&window,&empty);
        QCOMPARE(paints,0);
        QCoreApplication::sendPostedEvents(nullptr,QEvent::MetaCall);
        QCoreApplication::sendPostedEvents(&window,QEvent::UpdateRequest);
        QVERIFY2(paints>0,"An empty Qt update discarded a required shared presentation frame");
    }
    void aLaterLayoutRequestSurvivesAnEarlierFrameInTheSameQueue(){
        FramelessWindow window;auto *content=new QWidget;auto *layout=new QVBoxLayout(content);
        layout->addWidget(new QLabel("One submitted frame",content));window.setContent(content);
        window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));QCoreApplication::processEvents();
        auto *profiler=static_cast<PaintProfiler *>(qApp);int paints=0;
        const auto release=qScopeGuard([profiler]{profiler->afterPaint={};});
        profiler->afterPaint=[&](QObject *object){if(object==content)++paints;};
        for(int request=0;request<20;++request)window.requestPresentationFrame();
        window.repaint();QVERIFY(paints>0);const auto committed=paints;
        window.requestPresentationFrame();
        QCoreApplication::sendPostedEvents(nullptr,QEvent::MetaCall);
        QCoreApplication::sendPostedEvents(&window,QEvent::UpdateRequest);
        QVERIFY2(paints>committed,"An earlier frame swallowed the later structural presentation request");
    }
    void sharedWindowLayoutCommitsRetainedDirtyContentWithoutPointerMovement(){
        FramelessWindow window;auto *content=new QWidget;auto *layout=new QVBoxLayout(content);
        auto *label=new QLabel("Before",content);layout->addWidget(label);window.setContent(content);
        window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));QCoreApplication::processEvents();
        class RetainedDirtyRequest final:public QObject {
        public:
            bool armed=true;int suppressed=0;
            bool eventFilter(QObject *,QEvent *event)override{
                if(armed&&event->type()==QEvent::UpdateRequest){armed=false;++suppressed;return true;}return false;
            }
        } retained;window.installEventFilter(&retained);
        auto *profiler=static_cast<PaintProfiler *>(qApp);int contentPaints=0;
        const auto release=qScopeGuard([profiler]{profiler->afterPaint={};});
        profiler->afterPaint=[&](QObject *object){if(object==content)++contentPaints;};
        label->hide();
        QCoreApplication::sendPostedEvents(&window,QEvent::UpdateRequest);
        QEventLoop idle;QTimer deadline;deadline.setSingleShot(true);
        connect(&deadline,&QTimer::timeout,&idle,&QEventLoop::quit);
        profiler->afterPaint=[&](QObject *object){if(object==content){++contentPaints;QMetaObject::invokeMethod(&idle,&QEventLoop::quit,Qt::QueuedConnection);}};
        deadline.start(2000);idle.exec();
        QCOMPARE(retained.suppressed,1);
        QVERIFY2(contentPaints>0,"A shared window layout changed but retained dirty content was never committed without another input event");
    }
    void pageReplacementCommitsRetainedDirtyContentWithoutPointerMovement_data(){
        QTest::addColumn<int>("source");QTest::addColumn<int>("target");QTest::addColumn<bool>("collapsed");
        for(bool collapsed:{false,true})for(int target=0;target<SideNavigation::PageCount;++target)
            QTest::newRow(qPrintable(QString("page-%1-collapsed-%2").arg(target).arg(collapsed)))<<(target+1)%SideNavigation::PageCount<<target<<collapsed;
    }
    void pageReplacementCommitsRetainedDirtyContentWithoutPointerMovement(){
        QFETCH(int,source);QFETCH(int,target);QFETCH(bool,collapsed);
        TemplateWindow window(nullptr,nullptr,nullptr,TemplateWindow::FilesSource::Samples);
        window.findChild<SideNavigation *>()->setCollapsed(collapsed);
        window.showPage(source);window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));
        QCoreApplication::processEvents();
        auto *viewport=window.findChild<QScrollArea *>("pageViewport");QVERIFY(viewport);
        class RetainedDirtyRequest final:public QObject {
        public:
            bool armed=true;int suppressed=0;
            bool eventFilter(QObject *,QEvent *event)override{
                if(armed&&event->type()==QEvent::UpdateRequest){armed=false;++suppressed;return true;}return false;
            }
        } retained;
        window.installEventFilter(&retained);
        auto *profiler=static_cast<PaintProfiler *>(qApp);int contentPaints=0;
        const auto release=qScopeGuard([profiler]{profiler->afterPaint={};});
        profiler->afterPaint=[&](QObject *object){auto *widget=qobject_cast<QWidget *>(object);auto *page=viewport->widget();
            if(page&&widget&&(widget==page||page->isAncestorOf(widget)))++contentPaints;};
        auto *button=window.findChild<QAbstractButton *>(QString("navigationPage%1").arg(target));QVERIFY(button);
        button->click();QCOMPARE(window.currentPage(),target);
        // Characterize Qt's retained-dirty state without injecting movement,
        // grab(), update(), a fake paint or a test-side presentation request.
        QCoreApplication::sendPostedEvents(&window,QEvent::UpdateRequest);
        QEventLoop idle;QTimer deadline;deadline.setSingleShot(true);
        connect(&deadline,&QTimer::timeout,&idle,&QEventLoop::quit);
        profiler->afterPaint=[&](QObject *object){auto *widget=qobject_cast<QWidget *>(object);auto *page=viewport->widget();
            if(page&&widget&&(widget==page||page->isAncestorOf(widget))){++contentPaints;QMetaObject::invokeMethod(&idle,&QEventLoop::quit,Qt::QueuedConnection);}};
        deadline.start(2000);idle.exec();
        QCOMPARE(retained.suppressed,1);
        QVERIFY2(contentPaints>0,"Page state changed but no new content reached the real backing store without another input event");
        const auto *image=dynamic_cast<const QImage *>(window.backingStore()->paintDevice());QVERIFY(image&&!image->isNull());
    }
    void minimizationCapturesTheVisibleAnchorBeforeNativeStateChanges(){
        QTemporaryDir files,startup;QDir root(files.path());QVERIFY(root.mkdir("Parent"));
        for(int i=0;i<100;++i)QVERIFY(root.mkdir(QString("Parent/Item%1").arg(i,3,10,QChar('0'))));
        ApplicationBehavior behavior(nullptr,QCoreApplication::applicationFilePath(),startup.path());TemplateWindow window;
        window.resize(1000,700);window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));ApplicationWindowPolicy policy(&window,&behavior,[](QSystemTrayIcon *){return true;});
        auto *browser=window.findChild<FileBrowser *>();QVERIFY(browser->navigate(files.path()));auto state=browser->state();state.mode=FileBrowser::Mode::Tree;state.expanded={root.filePath("Parent")};browser->restoreState(state);
        QTRY_VERIFY(browser->settleRestoration());auto *tree=qobject_cast<FileTree *>(browser->activeView());auto *proxy=qobject_cast<QSortFilterProxyModel *>(tree->model());
        tree->scrollTo(proxy->mapFromSource(browser->localFiles()->index(root.filePath("Parent/Item050"))),QAbstractItemView::PositionAtTop);
        const auto visible=browser->state();QVERIFY(visible.scrollIdentity.endsWith("Item050"));window.showMinimized();
        const auto retired=browser->retirementState();QCOMPARE(retired.scrollIdentity,visible.scrollIdentity);QCOMPARE(retired.scrollOffset,visible.scrollOffset);
    }
    void rapidNavigationRetainsEveryHistoryIntentAndTheLatestSelection(){
        QTemporaryDir directory;
        const QStringList paths{directory.filePath("A"),directory.filePath("B"),directory.filePath("C")};
        for(const auto &path:paths){QVERIFY(QDir().mkpath(path));QFile file(QDir(path).filePath("chosen.txt"));QVERIFY(file.open(QIODevice::WriteOnly));QCOMPARE(file.write("fixture"),qint64(7));}
        FileBrowser browser;browser.resize(900,600);browser.show();QVERIFY(QTest::qWaitForWindowExposed(&browser));
        for(const auto &path:paths){QVERIFY(browser.navigate(path));QCOMPARE(browser.directory(),path);}
        const auto chosen=QDir(paths.last()).filePath("chosen.txt");browser.selectIds({chosen});QCOMPARE(browser.state().selection,QStringList{chosen});
        auto *view=browser.activeView();QTRY_COMPARE(view->rootIndex().data(FileModel::IdentityRole).toString(),paths.last());QTRY_COMPARE(browser.selectedIds(),QStringList{chosen});
        browser.back();QCOMPARE(browser.directory(),paths[1]);QTRY_COMPARE(view->rootIndex().data(FileModel::IdentityRole).toString(),paths[1]);
        browser.back();QCOMPARE(browser.directory(),paths[0]);QTRY_COMPARE(view->rootIndex().data(FileModel::IdentityRole).toString(),paths[0]);
        browser.forward();QCOMPARE(browser.directory(),paths[1]);QTRY_COMPARE(view->rootIndex().data(FileModel::IdentityRole).toString(),paths[1]);
        browser.forward();QCOMPARE(browser.directory(),paths[2]);QTRY_COMPARE(view->rootIndex().data(FileModel::IdentityRole).toString(),paths[2]);QCOMPARE(browser.selectedIds(),QStringList{chosen});
        QCOMPARE(browser.activeView(),view);
    }
    void historyNavigationAdmitsExpandedTreeAndAnchorBeforeItsFirstPaint(){historyTreeFirstFrameProbe();}
    void sameTabNavigationAdmitsExpandedTreeBeforeEveryTargetFrame(){sameTabTreeFirstFrameProbe();}
    void tabNavigationPreservesPathSpellingOnEveryFrame(){tabPathSpellingFirstFrameProbe();}
    void savedPresentationGeometryColdProbe(){
        const auto root=qEnvironmentVariable("FRAME_SAVED_PRESENTATION_ROOT");if(root.isEmpty())QSKIP("Owned cold saved-geometry probe only");
        QVERIFY(RuntimePaths::initialize(root,false));QCOMPARE(FileThumbnailCache::memoryBytes(),qint64(0));
        TemplateWindow window;window.resize(640,480);window.restoreNavigation();window.setStateKey("saved-screen-probe");
        auto *browser=window.findChild<FileBrowser *>();QVERIFY(browser);QVERIFY(browser->hasStartupPreview());
        auto *profiler=static_cast<PaintProfiler *>(qApp);bool painted=false;QStringList missing;QPointer<QAbstractItemView> firstView;
        const auto retire=qScopeGuard([&]{profiler->afterPaint={};});
        profiler->afterPaint=[&](QObject *object){
            auto *live=window.findChild<FileBrowser *>();auto *tiles=live?qobject_cast<FileTiles *>(live->activeView()):nullptr;
            if(painted||!tiles||object!=tiles->viewport()||!window.isVisible())return;
            painted=true;firstView=tiles;
            const auto visible=tiles->visibleIndexes(tiles->viewport()->rect());
            if(visible.isEmpty())missing.append("empty-first-screen");
            for(const auto &index:visible){
                const auto path=index.data(FileModel::PathRole).toString();
                if(index.data(FileModel::FolderRole).toBool())continue;
                const auto key=FileThumbnailCache::identity(path,index.data(FileModel::BytesRole).toLongLong(),index.data(FileModel::ModifiedTimeRole).toDateTime().toMSecsSinceEpoch());
                if(FileThumbnailCache::memory(key).image.isNull())missing.append(path);
            }
            qInfo()<<"saved-presentation-first-frame"<<window.size()<<tiles->viewport()->size()<<visible.size()<<missing
                <<"anchor"<<browser->state().scrollIdentity<<browser->state().scrollOffset<<browser->state().scroll;
            
        };
        qInfo()<<"saved-presentation-before-show"<<browser->state().scrollIdentity<<browser->state().scrollOffset<<browser->state().scroll;
        window.showSavedState();QTRY_VERIFY_WITH_TIMEOUT(painted,15000);
        QVERIFY2(missing.isEmpty(),qPrintable(missing.join('\n')));QVERIFY(firstView);
        QCOMPARE(browser->activeView(),firstView.data());
        if(!window.isMaximized()&&!window.isFullScreen())window.resize(window.width()+80,window.height()+40);
        bool prepared=false;window.whenPresentationPrepared([&]{prepared=true;});QTRY_VERIFY(prepared);
        QCOMPARE(browser->activeView(),firstView.data());
    }
    void savedPresentationGeometryKeepsEveryVisibleCachedPicture_data(){
        QTest::addColumn<bool>("maximized");QTest::newRow("saved-normal")<<false;QTest::newRow("saved-maximized")<<true;
    }
    void savedPresentationGeometryKeepsEveryVisibleCachedPicture(){
        QFETCH(bool,maximized);QTemporaryDir files,preferences;const auto previousRoot=RuntimePaths::applicationRoot();
        const auto restore=qScopeGuard([&]{QTRY_VERIFY_WITH_TIMEOUT(FolderTabCache::idle(),15000);QTRY_VERIFY_WITH_TIMEOUT(RuntimePaths::initialize(previousRoot,false),15000);});QTRY_VERIFY_WITH_TIMEOUT(RuntimePaths::initialize(preferences.path(),false),15000);
        QStringList paths;QImage preview(96,64,QImage::Format_RGB32);preview.fill(Qt::blue);
        for(int i=0;i<128;++i){const auto path=files.filePath(QString("image-%1.png").arg(i,3,10,QChar('0')));QVERIFY(preview.save(path));paths.append(path);}
        const bool stored=std::async(std::launch::async,[paths,preview]{
            for(const auto &path:paths){const QFileInfo info(path);const auto key=FileThumbnailCache::identity(path,info.size(),info.lastModified().toMSecsSinceEpoch());
                FileThumbnailCache::persist(path,key,preview,256);if(FileThumbnailCache::disk(path,key,256,true).image.isNull())return false;}
            return true;
        }).get();QVERIFY(stored);
        {
            FileBrowser browser(nullptr,nullptr,FileBrowser::Presentation::Browser,nullptr,true);browser.resize(1400,900);browser.show();
            QVERIFY(QTest::qWaitForWindowExposed(&browser));QVERIFY(browser.navigate(files.path()));QTRY_VERIFY(browser.settleRestoration());
            browser.setMode(FileBrowser::Mode::Tiles);QTRY_VERIFY(browser.settleRestoration());
        }
        QVERIFY(!RuntimePaths::userData("fileBrowser/location").toMap().value("firstScreen").toMap().isEmpty());
        auto settings=RuntimePaths::windowSettings();settings.beginGroup("saved-screen-probe");
        settings.setValue("normalGeometry",QRect(20,20,640,480));settings.setValue("state",int(maximized?Qt::WindowMaximized:Qt::WindowNoState));settings.sync();
        QProcess child;auto environment=QProcessEnvironment::systemEnvironment();environment.insert("FRAME_SAVED_PRESENTATION_ROOT",preferences.path());child.setProcessEnvironment(environment);
        const auto report=preferences.filePath("saved-geometry.txt");child.start(QCoreApplication::applicationFilePath(),{"savedPresentationGeometryColdProbe","-o",report+",txt"});
        QVERIFY(child.waitForStarted(5000));QVERIFY(child.waitForFinished(60000));QFile result(report);QVERIFY(result.open(QIODevice::ReadOnly));const auto output=result.readAll();
        QVERIFY2(child.exitStatus()==QProcess::NormalExit&&child.exitCode()==0,output.constData());
    }
    void persistedFirstScreenHasRowsInTheFirstShownViewport_data(){
        QTest::addColumn<int>("mode");for(int mode=0;mode<3;++mode)QTest::newRow(qPrintable(QString::number(mode)))<<mode;
    }
    void persistedFirstScreenHasRowsInTheFirstShownViewport(){
        QFETCH(int,mode);QTemporaryDir files,preferences;
        const auto previousRoot=RuntimePaths::applicationRoot();
        const auto restore=qScopeGuard([&]{RuntimePaths::initialize(previousRoot,false);});QVERIFY(RuntimePaths::initialize(preferences.path(),false));
        for(int i=0;i<32;++i){QFile file(files.filePath(QString("file-%1.txt").arg(i)));QVERIFY(file.open(QIODevice::WriteOnly));file.write("fixture");}
        {
            FileBrowser browser(nullptr,nullptr,FileBrowser::Presentation::Browser,nullptr,true);browser.resize(1000,600);browser.show();
            QVERIFY(QTest::qWaitForWindowExposed(&browser));QVERIFY(browser.navigate(files.path()));QTRY_VERIFY(browser.settleRestoration());
            browser.setMode(FileBrowser::Mode(mode));QTRY_VERIFY(browser.settleRestoration());
        }
        QVERIFY(!RuntimePaths::userData("fileBrowser/location").toMap().value("firstScreen").toMap().isEmpty());
        TemplateWindow window;window.resize(1050,700);window.restoreNavigation();
        auto *browser=window.findChild<FileBrowser *>();QVERIFY(browser);QVERIFY(browser->hasStartupPreview());
        auto *profiler=static_cast<PaintProfiler *>(qApp);bool painted=false,empty=false;QString firstIdentity;
        const auto retire=qScopeGuard([&]{profiler->afterPaint={};});
        profiler->afterPaint=[&](QObject *object){
            auto *live=window.findChild<FileBrowser *>();auto *view=live?live->activeView():nullptr;
            if(painted||!view||object!=view->viewport()||!window.isVisible())return;
            painted=true;const auto root=view->rootIndex();empty=view->model()->rowCount(root)==0;
            if(!empty)firstIdentity=view->model()->index(0,0,root).data(FileModel::IdentityRole).toString();
        };
        window.showSavedState();QTRY_VERIFY(window.isVisible());QTRY_VERIFY(painted);
        QVERIFY2(!empty,"A persisted screen must not publish an empty first viewport frame");
        QVERIFY2(LocalFiles::pathIdentity(firstIdentity).startsWith(LocalFiles::pathIdentity(files.path())+"/"),qPrintable(firstIdentity));
        ApplicationBehavior behavior(nullptr,QCoreApplication::applicationFilePath(),preferences.path());
        QVERIFY(behavior.setCloseAction(ApplicationBehavior::CloseAction::Tray));
        ApplicationWindowPolicy policy(&window,&behavior,[](QSystemTrayIcon *){return true;});
        for(bool tray:{false,true}){
            if(tray){window.close();QTRY_VERIFY(!window.isVisible());}
            else {window.showMinimized();QTRY_VERIFY(window.isMinimized());}
            QCoreApplication::processEvents();painted=false;empty=false;firstIdentity.clear();
            policy.restore();QTRY_VERIFY(window.isVisible()&&!window.isMinimized());QTRY_VERIFY(painted);
            QVERIFY2(!empty,"Every host restore route must retain a nonempty first viewport");
            QVERIFY2(LocalFiles::pathIdentity(firstIdentity).startsWith(LocalFiles::pathIdentity(files.path())+"/"),qPrintable(firstIdentity));
        }
    }
    void restoredTreeKeepsIndentationInEverySubmittedBackingStoreFrame_data(){
        QTest::addColumn<int>("zoom");
        QTest::addColumn<bool>("computerRoot");
        QTest::newRow("directory-default")<<100<<false;
        QTest::newRow("directory-large")<<160<<false;
        QTest::newRow("computer-default")<<100<<true;
        QTest::newRow("computer-large")<<160<<true;
    }
    void aScrolledMoveKeepsItsAnchorInEveryPaintedFrame_data(){
        QTest::addColumn<int>("mode");for(int mode=0;mode<3;++mode)QTest::newRow(qPrintable(QString::number(mode)))<<mode;
    }
    void aScrolledMoveKeepsItsAnchorInEveryPaintedFrame(){
        QFETCH(int,mode);QTemporaryDir files;QDir root(files.path());
        QVERIFY(root.mkdir("000-source"));
        for(int i=0;i<120;++i)QVERIFY(root.mkdir(QString("Folder-%1").arg(i,3,10,QChar('0'))));
        const auto source=root.filePath("000-source"),destination=root.filePath("Folder-090");
        FileBrowser browser;browser.setMode(FileBrowser::Mode(mode));browser.resize(1050,700);browser.show();QVERIFY(QTest::qWaitForWindowExposed(&browser));QVERIFY(browser.navigate(files.path()));
        QTRY_VERIFY(browser.activeView());QTRY_VERIFY(browser.settleRestoration());
        auto *view=browser.activeView();QVERIFY(view);auto *profiler=static_cast<PaintProfiler *>(qApp);const auto retire=qScopeGuard([profiler]{profiler->afterPaint={};});int initialFrames=0;
        profiler->afterPaint=[&](QObject *object){if(object==view->viewport()&&browser.localFiles()->isDirectoryLoaded(files.path())&&view->model()->rowCount(view->rootIndex())==121)++initialFrames;};
        view->viewport()->update();QTRY_VERIFY(initialFrames>0);profiler->afterPaint={};browser.selectIds({source});
        const auto find=[view](const QString &id){return view->model()->match(view->model()->index(0,0,view->rootIndex()),FileModel::IdentityRole,id,1,Qt::MatchExactly).value(0);};
        const QPersistentModelIndex target=find(destination);QVERIFY(target.isValid());view->scrollTo(target,QAbstractItemView::PositionAtCenter);QCoreApplication::processEvents();
        QVERIFY2(view->visualRect(target).intersects(view->viewport()->rect()),"The scrolled destination must be visible before the drag begins");
        QMimeData mime;mime.setUrls({QUrl::fromLocalFile(source)});auto point=view->visualRect(target).center();
        QDragEnterEvent enter(point,Qt::MoveAction,&mime,Qt::LeftButton,Qt::NoModifier);QApplication::sendEvent(view->viewport(),&enter);QVERIFY(enter.isAccepted());
        QVERIFY2(view->visualRect(target).intersects(view->viewport()->rect()),"Entering a drag must not restore a former viewport anchor");
        QWheelEvent wheel(point,view->viewport()->mapToGlobal(point),{},QPoint(0,-120),Qt::LeftButton,Qt::NoModifier,Qt::NoScrollPhase,false);QApplication::sendEvent(view->viewport(),&wheel);QVERIFY(wheel.isAccepted());
        point=view->visualRect(target).center();QDragMoveEvent move(point,Qt::MoveAction,&mime,Qt::LeftButton,Qt::NoModifier);QApplication::sendEvent(view->viewport(),&move);
        QVERIFY2(move.isAccepted(),qPrintable(QString("point=%1,%2 bounds=%3,%4 path=%5 folder=%6 native=%7 action=%8").arg(point.x()).arg(point.y()).arg(view->viewport()->width()).arg(view->viewport()->height()).arg(view->indexAt(point).data(FileModel::IdentityRole).toString()).arg(view->indexAt(point).data(FileModel::FolderRole).toBool()).arg(browser.localFiles()->canDropMimeData(&mime,Qt::MoveAction,-1,-1,browser.localFiles()->index(destination))).arg(int(move.proposedAction()))));
        const auto anchor=browser.state();QVERIFY(!anchor.scrollIdentity.isEmpty());
        QList<int> offsets;bool missing=false;
        profiler->afterPaint=[&](QObject *object){
            if(object!=view->viewport())return;
            const auto index=find(anchor.scrollIdentity);if(!index.isValid()){missing=true;return;}
            offsets.append(view->visualRect(index).top());
        };
        QDropEvent drop(point,Qt::MoveAction,&mime,Qt::LeftButton,Qt::NoModifier);QApplication::sendEvent(view->viewport(),&drop);QVERIFY(drop.isAccepted());
        QTRY_VERIFY(QFileInfo::exists(QDir(destination).filePath("000-source")));QTRY_COMPARE(view->model()->rowCount(view->rootIndex()),120);
        QTest::qWait(200);view->viewport()->update();QTest::qWait(20);QVERIFY(!offsets.isEmpty());QVERIFY(!missing);
        const int tolerance=mode==2?view->visualRect(find(anchor.scrollIdentity)).height():2;
        for(int offset:offsets)QVERIFY2(qAbs(offset-anchor.scrollOffset)<=tolerance,qPrintable(QString("Intermediate painted anchor changed: expected %1, frames %2").arg(anchor.scrollOffset).arg([&]{QStringList values;for(int item:offsets)values.append(QString::number(item));return values.join(',');}())));
    }
    void restoredTreeKeepsIndentationInEverySubmittedBackingStoreFrame(){
        QFETCH(int,zoom);QFETCH(bool,computerRoot);
        // The default Windows temp path crosses hidden AppData. The shared
        // default visibility policy must allow restoring this complete branch.
        QTemporaryDir files,startup;QVERIFY(files.isValid());QDir root(files.path());QVERIFY(root.mkpath("Parent/Child/Nested"));
        for(int i=0;i<200;++i)QVERIFY(root.mkdir(QString("Parent/Child/Nested/Folder-%1").arg(i)));
        ApplicationBehavior behavior(nullptr,QCoreApplication::applicationFilePath(),startup.path());QVERIFY(behavior.setCloseAction(ApplicationBehavior::CloseAction::Tray));
        TemplateWindow window;window.resize(1050,700);window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));
        window.restoreNavigation();
        ApplicationWindowPolicy policy(&window,&behavior,[](QSystemTrayIcon *){return true;});
        auto *browser=window.findChild<FileBrowser *>();QVERIFY(browser);QVERIFY(browser->navigate(files.path()));
        auto state=browser->state();state.mode=FileBrowser::Mode::Tree;state.treeZoom=zoom;
        state.expanded={root.filePath("Parent"),root.filePath("Parent/Child"),root.filePath("Parent/Child/Nested")};
        const auto removed=root.filePath("RemovedWhileClosed");state.expanded.insert(removed);
        if(computerRoot){
            state.directory.clear();
            for(auto parent=files.path();!parent.isEmpty();){
                state.expanded.insert(parent);const auto next=QFileInfo(parent).dir().absolutePath();
                if(next==parent)break;parent=next;
            }
        }
        browser->restoreState(state);
        QTRY_VERIFY2(browser->localFiles()->isDirectoryLoaded(root.filePath("Parent/Child/Nested")),qPrintable(QString("requested=%1 native=%2 native-loaded=%3").arg(root.filePath("Parent/Child/Nested"),browser->localFiles()->filePath(browser->localFiles()->index(root.filePath("Parent/Child/Nested")))).arg(browser->localFiles()->isDirectoryLoaded(browser->localFiles()->filePath(browser->localFiles()->index(root.filePath("Parent/Child/Nested")))))));QTRY_VERIFY(browser->settleRestoration());
        auto *tree=qobject_cast<FileTree *>(browser->activeView());QVERIFY(tree);auto *proxy=qobject_cast<QSortFilterProxyModel *>(tree->model());QVERIFY(proxy);
        QVERIFY(!browser->state().expanded.contains(removed));
        tree->scrollTo(proxy->mapFromSource(browser->localFiles()->index(root.filePath("Parent"))),QAbstractItemView::PositionAtCenter);QCoreApplication::processEvents();
        tree->scrollTo(proxy->mapFromSource(browser->localFiles()->index(root.filePath("Parent"))),QAbstractItemView::PositionAtTop);
        QCoreApplication::processEvents();
        QList<int> centers;for(const auto &path:{root.filePath("Parent"),root.filePath("Parent/Child"),root.filePath("Parent/Child/Nested")})
            centers.append(tree->visualRect(proxy->mapFromSource(browser->localFiles()->index(path))).center().y());
        const auto signature=[centers](const QImage &image,qreal ratio){
            QList<int> result;for(int center:centers){int left=-1;const int y=qRound(center*ratio);
                if(y>=0&&y<image.height())for(int x=0;x<qMin(image.width(),qRound(600*ratio));++x){const auto pixel=image.pixelColor(x,y),background=image.pixelColor(0,y);if(qMax(qAbs(pixel.red()-background.red()),qMax(qAbs(pixel.green()-background.green()),qAbs(pixel.blue()-background.blue())))>60){left=x;break;}}
                result.append(left);
            }return result;
        };
        const auto expected=signature(tree->viewport()->grab().toImage(),window.devicePixelRatioF());
        qInfo()<<"restore-indent-geometry"<<centers<<expected<<tree->viewport()->rect()<<tree->verticalScrollBar()->value()<<tree->verticalScrollBar()->maximum();
        if(expected[0]<0)for(const auto &path:state.expanded){const auto native=browser->localFiles()->index(path);const auto projected=proxy->mapFromSource(native);
            qInfo()<<"restore-indent-unresolved"<<path<<native.isValid()<<browser->localFiles()->isDirectoryLoaded(path)<<browser->localFiles()->isDirectoryLoaded(browser->localFiles()->filePath(native.parent()))<<projected.isValid()<<tree->isExpanded(projected)<<tree->visualRect(projected)<<projected.parent().data()<<browser->localFiles()->entryMetadata(native);
            qInfo()<<"restore-indent-projection"<<(proxy->sourceModel()==browser->localFiles())<<native.row()<<browser->localFiles()->rowCount(native.parent())
                   <<browser->localFiles()->index(native.row(),0,native.parent()).data(FileModel::IdentityRole)<<native.data(FileModel::EntryVisibleRole)<<native.parent().data(FileModel::EntryVisibleRole)
                   <<browser->state().query<<browser->state().starredOnly<<browser->state().filterType<<browser->state().expanded;
        }
        if(expected[0]<0){
            const auto target=browser->localFiles()->index(root.filePath("Parent"));
            const auto mapped=[&]{return proxy->mapFromSource(target).isValid();};
            for(auto source=target;source.isValid();source=source.parent()){
                const auto fresh=browser->localFiles()->index(source.row(),source.column(),source.parent());
                qInfo()<<"restore-source-index-consistency"<<browser->localFiles()->filePath(source)<<source.row()<<(source==fresh);
            }
            auto *filter=qobject_cast<FileViewFilter *>(proxy);QVERIFY(filter);
            filter->setQuery(browser->state().query,browser->state().regex);
            qInfo()<<"restore-indent-filter-probe"<<mapped();
            const int column=proxy->sortColumn();const auto order=proxy->sortOrder();
            proxy->sort(-1);qInfo()<<"restore-indent-unsorted-probe"<<mapped();
            proxy->sort(column,order);proxy->invalidate();
            qInfo()<<"restore-indent-invalidate-probe"<<mapped();
        }
        QVERIFY(expected[0]>=0);QVERIFY(expected[1]>expected[0]);QVERIFY(expected[2]>expected[1]);
        qInfo()<<"restore-indent-baseline"<<browser->state().scroll<<centers;
        auto *profiler=static_cast<PaintProfiler *>(qApp);const auto retire=qScopeGuard([profiler]{profiler->afterPaint={};});
        QList<QList<int>> frames;QImage bad;bool recording=false;
        profiler->afterPaint=[&](QObject *object){
            if(!recording)return;auto *viewport=qobject_cast<QWidget *>(object);if(!viewport)return;
            auto *view=qobject_cast<FileTree *>(viewport->parentWidget());if(!view||view->viewport()!=viewport||view->window()!=&window)return;
            const auto *image=dynamic_cast<const QImage *>(window.backingStore()->paintDevice());if(!image)return;
            const qreal ratio=window.devicePixelRatioF();const auto origin=viewport->mapTo(&window,QPoint());
            const auto probe=image->copy(QRect(qRound(origin.x()*ratio),qRound(origin.y()*ratio),qRound(qMin(600,viewport->width())*ratio),qRound(qMin(centers.last()+20,viewport->height())*ratio)));
            const auto next=signature(probe,ratio);if(frames.isEmpty()||frames.last()!=next)frames.append(next);
            qInfo()<<"restore-indent-frame"<<view->verticalScrollBar()->value()<<view->indexAt(QPoint(view->indentation()*12,centers.first())).data()<<next;
            if(bad.isNull())for(int row=0;row<expected.size();++row)if(qAbs(next[row]-expected[row])>1){bad=probe;break;}
        };
        for(int cycle=0;cycle<9;++cycle){
            const int route=cycle%3;
            frames.clear();bad={};recording=false;
            if(route==2)window.showPage(SideNavigation::ComponentLibrary);
            else if(route==1)window.close();else window.showMinimized();
            QTRY_VERIFY(!window.findChild<FileBrowser *>());recording=true;
            if(route==2)window.showPage(SideNavigation::FilesPage);
            else if(route==1)policy.restore();else {
#ifdef Q_OS_WIN
                QVERIFY(PostMessageW(reinterpret_cast<HWND>(window.winId()),WM_SYSCOMMAND,SC_RESTORE,0));
#else
                window.restoreFromMinimized();
#endif
            }
            QTRY_VERIFY(!frames.isEmpty());QTRY_VERIFY(window.findChild<FileBrowser *>());
            browser=window.findChild<FileBrowser *>();QTRY_VERIFY(browser->localFiles()->isDirectoryLoaded(root.filePath("Parent/Child/Nested")));QTRY_VERIFY(!browser->state().rows);
            window.requestPresentationFrame();QCoreApplication::processEvents();recording=false;
            qInfo()<<"restore-first-frame-indent"<<route<<expected<<frames;
            if(!bad.isNull())bad.save(QCoreApplication::applicationDirPath()+QString("/restore-indent-%1.png").arg(route));
            QVERIFY2(bad.isNull(),"A submitted tree frame lost its saved hierarchy indentation");
        }
    }
    void rowGapsKeepOnePhysicalWidthAcrossScrollPhases(){
        for(qreal ratio:{1.,1.25,1.5,1.75,2.})for(int scroll=0;scroll<8;++scroll){
            QImage image(400,qCeil(600*ratio),QImage::Format_ARGB32_Premultiplied);
            image.setDevicePixelRatio(ratio);image.fill(Qt::transparent);
            {QPainter painter(&image);painter.translate(0,-scroll);
                for(int row=0;row<8;++row)PixelPaint::menuRow(painter,QRectF(0,row*67,300,67),true,false);}
            QList<int> gaps;int run=0;bool ink=false;
            for(int y=0;y<image.height();++y){
                if(qAlpha(image.pixel(150,y))>0){if(ink&&run)gaps.append(run);ink=true;run=0;}
                else if(ink)++run;
            }
            QVERIFY(gaps.size()>=5);
            for(int gap:gaps)QCOMPARE(gap,gaps.first());
        }
    }
    void tonedSurfacesHaveOneAlignedOutline(){
        const bool previous=Theme::dark;
        const auto restore=qScopeGuard([&]{Theme::setDark(previous);});
        for(bool dark:{false,true})for(qreal ratio:{1.,1.25,1.5,2.})
        for(auto tone:{Surface::Tone::Success,Surface::Tone::Warning,Surface::Tone::Error}){
            Theme::setDark(dark);
            Surface surface(Surface::Kind::Toolbar);surface.resize(203,89);surface.setTone(tone);
            QImage actual(qRound(203*ratio),qRound(89*ratio),QImage::Format_ARGB32_Premultiplied);
            actual.setDevicePixelRatio(ratio);actual.fill(Qt::transparent);
            {QPainter painter(&actual);surface.render(&painter,QPoint(),QRegion(),QWidget::DrawChildren);}
            QImage expected(actual.size(),actual.format());expected.setDevicePixelRatio(ratio);expected.fill(Qt::transparent);
            QColor color=tone==Surface::Tone::Success?QColor(24,145,75):tone==Surface::Tone::Warning?QColor(195,135,12):QColor(205,58,65);
            QColor fill=color;fill.setAlpha(dark?44:25);color.setAlpha(150);
            {QPainter painter(&expected);
                Theme::paintField(painter,surface.bodyRect(),&surface,surface.bodyRect(),-1);
                PixelPaint::roundedSurfaceBrush(painter,surface.bodyRect(),surface.cornerRadius(),fill,color,PixelPaint::BoundsMode::WidgetClip);
            }
            const int right=qRound(surface.bodyRect().right()*ratio)-1;
            const int bottom=qRound(surface.bodyRect().bottom()*ratio)-1;
            for(QPoint point:{QPoint(0,bottom/2),QPoint(right,bottom/2),QPoint(right/2,0),QPoint(right/2,bottom)}){
                const QColor a=actual.pixelColor(point),e=expected.pixelColor(point);
                const int error=qMax(qAbs(a.red()-e.red()),qMax(qAbs(a.green()-e.green()),qAbs(a.blue()-e.blue())));
                QVERIFY2(error<=2,qPrintable(QString("tone=%1 dark=%2 dpr=%3 x=%4 y=%5 expected=%6 actual=%7")
                    .arg(int(tone)).arg(dark).arg(ratio).arg(point.x()).arg(point.y()).arg(e.name()).arg(a.name())));
            }
        }
    }
    void initTestCase(){
        QVERIFY(settings.isValid());QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat,QSettings::UserScope,settings.path());
    }
    void clipPartitionAndDpiDoNotCreateSeams(){
        Theme::setDark(true);auto *appearance=ThemeAppearance::instance();appearance->preview(QColor("#106ebe"),-.3);appearance->flushPreview();
        QWidget owner;
        for(QSize size:{QSize(640,240),QSize(420,240),QSize(240,360)})for(qreal ratio:{1.,1.25,1.5,2.})for(qreal radius:{-1.,12.}){
            owner.resize(size);const auto full=render(owner,size,ratio,true,true,radius);
            QImage divided(full.size(),full.format());divided.setDevicePixelRatio(ratio);divided.fill(Qt::magenta);
            if(radius>=0)divided.fill(Qt::black);
            for(int y=0;y<full.height();y+=37)for(int x=0;x<full.width();x+=113){
                QPainter p(&divided);p.setClipRect(QRectF(x/ratio,y/ratio,qMin(113,full.width()-x)/ratio,qMin(37,full.height()-y)/ratio));
                Theme::paintField(p,QRect(QPoint(),size),&owner,QRect(QPoint(),size),radius);
            }
            QCOMPARE(divided,full);
        }
    }
    void integerFieldsRemainFlat(){
        Theme::setDark(true);
        const auto saved=Theme::backgroundField;
        const auto restore=qScopeGuard([&]{Theme::backgroundField=saved;});
        const QColor color("#202428");
        QImage flat(48,48,QImage::Format_RGB32);flat.fill(color);
        Theme::backgroundField=QBrush(flat);
        QWidget owner;owner.resize(640,240);
        for(qreal ratio:{1.,1.25,1.5,2.}){
            const auto image=render(owner,owner.size(),ratio,false,true);
            QImage expected(image.size(),image.format());expected.setDevicePixelRatio(ratio);expected.fill(color);
            QCOMPARE(image,expected);
        }
    }
    void ownerlessSurfaceKeepsItsTransparentContract(){
        Theme::setDark(true);
        QImage actual(320,120,QImage::Format_ARGB32_Premultiplied),expected(actual.size(),actual.format());
        actual.fill(Qt::transparent);expected.fill(Qt::transparent);
        {QPainter p(&actual);Surface::paintBody(p,actual.rect());}
        {QPainter p(&expected);PixelPaint::roundedSurfaceBrush(p,expected.rect(),Theme::surfaceRadius(),Theme::surfaceBrush(expected.rect()),Theme::surfaceOutlineColor());}
        QCOMPARE(actual,expected);
    }
    void sourcesAreSharedBoundedAndReleasedInDay(){
        Theme::setDark(true);auto *appearance=ThemeAppearance::instance();appearance->preview(QColor("#106ebe"),-.3);appearance->flushPreview();
        QCOMPARE(appearance->preciseBackground().format(),QImage::Format_RGBA64_Premultiplied);
        QCOMPARE(appearance->preciseBackground().sizeInBytes()+appearance->preciseSurface().sizeInBytes()+appearance->preciseSurface(true).sizeInBytes(),qsizetype(37248));
        QCOMPARE(appearance->preciseBackground(true).sizeInBytes(),qsizetype(18432));
        const auto key=appearance->preciseBackground().cacheKey();appearance->applyColors();QCOMPARE(appearance->preciseBackground().cacheKey(),key);
        QWidget owner;owner.resize(640,240);render(owner,owner.size(),2.,true,true);
        owner.resize(1900,700);render(owner,owner.size(),1.,true,true);
        const qsizetype expectedScratch=ThemeAppearance::nightCardGradient?2*128*128*8+128*16*12:0;QCOMPARE(Theme::fieldRasterScratchBytes(),expectedScratch);
        owner.resize(900,600);render(owner,owner.size(),1.,true,true);QCOMPARE(Theme::fieldRasterScratchBytes(),expectedScratch);
        Theme::setDark(false);const auto actual=render(owner,owner.size(),1.,true,true),legacy=render(owner,owner.size(),1.,true,false);
        QCOMPARE(actual,legacy);QVERIFY(appearance->preciseBackground().isNull());QVERIFY(appearance->preciseBackground(true).isNull());QCOMPARE(Theme::fieldRasterScratchBytes(),qsizetype(0));
    }
    void neutralCardBaseIgnoresUnrelatedMulticolorUnderlay(){
        Theme::setDark(true);auto *appearance=ThemeAppearance::instance();
        appearance->preview(QColor("#106ebe"),-.3);appearance->flushPreview();
        const auto &mapped=appearance->preciseBackground(true);
        QCOMPARE(mapped.size(),QSize(48,48));QCOMPARE(mapped.sizeInBytes(),qsizetype(18432));
        for(int y=0;y<48;++y)for(int x=0;x<48;++x)QCOMPARE(mapped.pixelColor(x,y).alpha(),255);
        for(int y=0;y<48;++y)for(int x=0;x<48;++x)QCOMPARE(mapped.pixelColor(x,y),mapped.pixelColor(0,0));
        QWidget owner;owner.resize(900,700);
        const auto rootBefore=render(owner,owner.size(),1.25,false,true);
        const auto cardBefore=render(owner,owner.size(),1.25,true,true);
        const auto saved=Theme::backgroundField;
        const auto restore=qScopeGuard([&]{Theme::backgroundField=saved;});
        QImage alternate(48,48,QImage::Format_RGB32);alternate.fill(QColor("#e03070"));
        Theme::backgroundField=QBrush(alternate);
        QVERIFY(render(owner,owner.size(),1.25,false,true)!=rootBefore);
        QCOMPARE(render(owner,owner.size(),1.25,true,true),cardBefore);
        const auto key=mapped.cacheKey();
        for(QSize size:{QSize(400,240),QSize(1200,700),QSize(640,480)}){
            owner.resize(size);render(owner,size,1.,true,true);QCOMPARE(mapped.cacheKey(),key);
        }
    }
    void oversizedSurfaceKeepsVisibleRootPrecision(){
        Theme::setDark(true);QWidget root;root.resize(640,480);QWidget child(&root);child.setGeometry(20,20,1600,2000);
        auto *appearance=ThemeAppearance::instance();
        for(qreal brightness:{-1.,-.3,1.}){
            appearance->preview(QColor("#106ebe"),brightness);appearance->flushPreview();
            const QRect bounds(0,0,600,400);QImage ideal(bounds.size(),QImage::Format_RGBA64_Premultiplied),actual(bounds.size(),QImage::Format_RGB32);
            {
                QPainter p(&ideal);p.setRenderHint(QPainter::SmoothPixmapTransform);
                QBrush background(appearance->preciseBackground(true));background.setTransform(Theme::backgroundBrush(&child).transform());p.fillRect(bounds,background);
            }
            {QPainter p(&actual);Theme::paintField(p,bounds,&child,child.rect());}
            for(int y=0;y<actual.height();++y){const auto *a=reinterpret_cast<const QRgba64 *>(ideal.constScanLine(y));const auto *b=reinterpret_cast<const QRgb *>(actual.constScanLine(y));
                for(int x=0;x<actual.width();++x)if(qAbs(a[x].red()-qRed(b[x])*257)>514||qAbs(a[x].green()-qGreen(b[x])*257)>514||qAbs(a[x].blue()-qBlue(b[x])*257)>514)QFAIL("Visible oversized field lost precision");}
        }
    }
    void opaqueViewportCoversEmptySpaceAndAnchorsScrolledRows(){
        for(bool night:{false,true}){
            Theme::setDark(night);TemplateWindow window(nullptr,nullptr,nullptr,TemplateWindow::FilesSource::Samples);window.resize(1000,720);window.showSavedState();QVERIFY(QTest::qWaitForWindowExposed(&window));
            auto *table=window.findChild<FileTable *>();QVERIFY(table);
            auto *proxy=qobject_cast<QSortFilterProxyModel *>(table->model());QVERIFY(proxy);
            auto *source=dynamic_cast<FileModel *>(proxy->sourceModel());QVERIFY(source);source->removeRows(0,source->rowCount());QCoreApplication::processEvents();
            const auto expected=[&]{
                const auto size=table->viewport()->size();const qreal ratio=table->viewport()->devicePixelRatioF();
                QImage image(qRound(size.width()*ratio),qRound(size.height()*ratio),QImage::Format_RGB32);image.setDevicePixelRatio(ratio);
                QPainter p(&image);p.setRenderHint(QPainter::SmoothPixmapTransform);Surface::paintBackground(p,QRect(QPoint(),size),table->viewport());return image;
            };
            auto actual=table->viewport()->grab().toImage().convertToFormat(QImage::Format_RGB32);
            QCOMPARE(actual,expected());
            for(int i=0;i<200;++i){FileEntry entry;entry.name=QString("row-%1").arg(i);source->append(entry);}
            QCoreApplication::processEvents();
            for(int value:{table->verticalScrollBar()->maximum()/2,table->verticalScrollBar()->maximum(),0}){
                table->verticalScrollBar()->setValue(value);QCoreApplication::processEvents();
                actual=table->viewport()->grab().toImage();const auto background=expected();const qreal ratio=actual.devicePixelRatio();
                const int row=qMax(0,table->rowAt(0));const int y=table->visualRect(table->model()->index(row+1,FileModel::Sharing)).center().y();
                const QPoint point(qRound((table->viewport()->width()-4)*ratio),qRound(y*ratio));
                QCOMPARE(actual.pixelColor(point),background.pixelColor(point));
            }
            class TransparentDelegate final : public QStyledItemDelegate {
            public:
                using QStyledItemDelegate::QStyledItemDelegate;
                void paint(QPainter *,const QStyleOptionViewItem &,const QModelIndex &) const override {}
            };
            table->setItemDelegate(new TransparentDelegate(table));QCoreApplication::processEvents();
            actual=table->viewport()->grab().toImage().convertToFormat(QImage::Format_RGB32);QCOMPARE(actual,expected());
        }
    }
    void headerErasesUnusedSectionsAndTracksRootField(){
        for(bool night:{false,true}){
            Theme::setDark(night);TemplateWindow window(nullptr,nullptr,nullptr,TemplateWindow::FilesSource::Samples);window.resize(1000,720);window.showSavedState();
            QVERIFY(QTest::qWaitForWindowExposed(&window));auto *table=window.findChild<FileTable *>();QVERIFY(table);
            auto *header=table->horizontalHeader();header->setStretchLastSection(false);
            const auto expected=[&]{
                const auto size=header->viewport()->size();const qreal ratio=header->viewport()->devicePixelRatioF();
                QImage image(qRound(size.width()*ratio),qRound(size.height()*ratio),QImage::Format_RGB32);image.setDevicePixelRatio(ratio);
                QPainter p(&image);p.setRenderHint(QPainter::SmoothPixmapTransform);Surface::paintBackground(p,QRect(QPoint(),size),header->viewport());return image;
            };
            for(int column=0;column<header->count();++column)header->hideSection(column);
            QCoreApplication::processEvents();QCOMPARE(header->viewport()->grab().toImage().convertToFormat(QImage::Format_RGB32),expected());
            header->showSection(0);header->resizeSection(0,50);QCoreApplication::processEvents();
            auto actual=header->viewport()->grab().toImage().convertToFormat(QImage::Format_RGB32);auto background=expected();
            const QRect unused(qRound(60*actual.devicePixelRatio()),0,actual.width()-qRound(60*actual.devicePixelRatio()),actual.height());
            const auto matching=[&]{
                // Qt's legacy day sampler rounds clipped spans independently.
                const int tolerance=night?0:1;
                for(int y=0;y<actual.height();++y)for(int x=unused.left();x<actual.width();++x){
                    const auto a=actual.pixelColor(x,y),b=background.pixelColor(x,y);
                    if(qAbs(a.red()-b.red())>tolerance||qAbs(a.green()-b.green())>tolerance||qAbs(a.blue()-b.blue())>tolerance)return false;
                }
                return true;
            };
            QVERIFY(matching());
            auto *appearance=ThemeAppearance::instance();appearance->preview(QColor("#b04080"),-.3);appearance->flushPreview();QCoreApplication::processEvents();
            actual=header->viewport()->grab().toImage().convertToFormat(QImage::Format_RGB32);background=expected();QVERIFY(matching());
            for(int column=0;column<header->count();++column){header->showSection(column);header->resizeSection(column,300);}
            QCoreApplication::processEvents();
            for(int value:{table->horizontalScrollBar()->maximum(),0}){
                table->horizontalScrollBar()->setValue(value);QCoreApplication::processEvents();
                actual=header->viewport()->grab().toImage().convertToFormat(QImage::Format_RGB32);background=expected();
                const int y=qRound(2*actual.devicePixelRatio());
                for(int x=0;x<actual.width();++x){
                    const auto a=actual.pixelColor(x,y),b=background.pixelColor(x,y);const int tolerance=night?0:1;
                    QVERIFY(qAbs(a.red()-b.red())<=tolerance&&qAbs(a.green()-b.green())<=tolerance&&qAbs(a.blue()-b.blue())<=tolerance);
                }
            }
        }
    }
    void tableBottomOutlineSurvivesOpaqueViewport(){
        for(bool night:{false,true}){
            Theme::setDark(night);TemplateWindow window(nullptr,nullptr,nullptr,TemplateWindow::FilesSource::Samples);window.resize(1000,720);window.showSavedState();
            QVERIFY(QTest::qWaitForWindowExposed(&window));
            auto *table=window.findChild<FileTable *>();QVERIFY(table);
            Surface *surface=nullptr;
            for(auto *parent=table->parentWidget();parent&&!surface;parent=parent->parentWidget())surface=dynamic_cast<Surface *>(parent);
            QVERIFY(surface);
            for(int height=720;height<728;++height){
                window.resize(1000,height);QCoreApplication::processEvents();
                const auto actual=window.grab().toImage();const qreal ratio=actual.devicePixelRatio();
                const auto origin=surface->mapTo(&window,QPoint());
                QImage expected(actual.size(),QImage::Format_ARGB32_Premultiplied);expected.setDevicePixelRatio(ratio);expected.fill(Qt::transparent);
                {QPainter p(&expected);p.translate(origin);PixelPaint::roundedSurfaceBrush(p,surface->bodyRect(),surface->cornerRadius(),QBrush(Qt::NoBrush),Theme::surfaceOutlineColor(),PixelPaint::BoundsMode::WidgetClip);}
                const int x=qRound((origin.x()+surface->width()/2.)*ratio);
                int tested=0;
                for(int y=qMax(0,int((origin.y()+surface->height())*ratio)-4);y<qMin(actual.height(),int((origin.y()+surface->height())*ratio)+1);++y){
                    if(expected.pixelColor(x,y).alpha()!=255)continue;
                    ++tested;
                    QVERIFY2(actual.pixelColor(x,y)==expected.pixelColor(x,y),qPrintable(QString("bottom outline overwritten: night=%1 height=%2 dpr=%3 y=%4 actual=%5 expected=%6").arg(night).arg(height).arg(ratio).arg(y).arg(actual.pixelColor(x,y).name()).arg(expected.pixelColor(x,y).name())));
                }
                QVERIFY(tested>0);
            }
        }
    }
    void largeBandUpdatesStripsWithoutLeavingStalePixels(){
        class PaintedArea final : public QObject {
        public:
            qint64 area=0;
            bool eventFilter(QObject *,QEvent *event) override {
                if(event->type()==QEvent::Paint)for(const QRect &rect:static_cast<QPaintEvent *>(event)->region())area+=qint64(rect.width())*rect.height();
                return false;
            }
        };
        double worstFraction=0;
        for(bool night:{false,true}){
            Theme::setDark(night);TemplateWindow window(nullptr,nullptr,nullptr,TemplateWindow::FilesSource::Samples);window.resize(1400,860);window.showSavedState();QVERIFY(QTest::qWaitForWindowExposed(&window));
            auto *table=window.findChild<FileTable *>();QVERIFY(table);auto *viewport=table->viewport();
            const auto mouse=[&](QEvent::Type type,QPoint point,Qt::MouseButton button,Qt::MouseButtons buttons){
                QMouseEvent event(type,point,viewport->mapToGlobal(point),button,buttons,Qt::NoModifier);QApplication::sendEvent(viewport,&event);
            };
            const auto drain=[]{QCoreApplication::processEvents();QCoreApplication::sendPostedEvents(nullptr,QEvent::UpdateRequest);QCoreApplication::processEvents();};
            drain();const QPoint anchor(viewport->width()-20,viewport->height()-20);QVERIFY(!table->indexAt(anchor).isValid());
            mouse(QEvent::MouseButtonPress,anchor,Qt::LeftButton,Qt::LeftButton);
            mouse(QEvent::MouseMove,QPoint(20,20),Qt::NoButton,Qt::LeftButton);drain();
            PaintedArea recorder;viewport->installEventFilter(&recorder);ProcessStatsBackend counters;counters.sample(true,true,false);QElapsedTimer timer;timer.start();
            for(int frame=0;frame<60;++frame){mouse(QEvent::MouseMove,QPoint(20+frame%10,20+frame%10),Qt::NoButton,Qt::LeftButton);drain();}
            qInfo()<<"large-band night"<<night<<"update-ns"<<timer.nsecsElapsed()/60<<"repaint-fraction"<<double(recorder.area)/(60.*viewport->width()*viewport->height())<<"stats"<<counters.sample(true,true,false);
            worstFraction=qMax(worstFraction,double(recorder.area)/(60.*viewport->width()*viewport->height()));
            viewport->removeEventFilter(&recorder);
            const auto capture=[&]{
                const auto *image=dynamic_cast<const QImage *>(window.backingStore()->paintDevice());
                if(!image)return QImage();
                const qreal ratio=window.devicePixelRatioF();const auto origin=viewport->mapTo(&window,QPoint());
                return image->copy(QRect(qRound(origin.x()*ratio),qRound(origin.y()*ratio),qRound(viewport->width()*ratio),qRound(viewport->height()*ratio)));
            };
            const auto matchesRepaint=[&]{
                const auto partial=capture();if(partial.isNull())return false;
                window.update();drain();const auto full=capture();if(partial.size()!=full.size())return false;
                if(night)return partial==full;
                for(int y=0;y<full.height();++y)for(int x=0;x<full.width();++x){
                    const auto a=partial.pixelColor(x,y),b=full.pixelColor(x,y);
                    if(qAbs(a.red()-b.red())>1||qAbs(a.green()-b.green())>1||qAbs(a.blue()-b.blue())>1)return false;
                }
                return true;
            };
            QVERIFY(matchesRepaint());
            QPointer<QWidget> band=viewport->findChild<QWidget *>("sharedSelectionBand");QVERIFY(band);
            QCOMPARE(table->selectedSourceRows(),QList<int>({0,1,2}));
            for(QPoint point:{QPoint(2,2),QPoint(250,120),anchor+QPoint(50,50),QPoint(-50,-50),QPoint(anchor.x()+20,100),QPoint(50,anchor.y()+30)}){
                mouse(QEvent::MouseMove,point,Qt::NoButton,Qt::LeftButton);drain();QVERIFY(matchesRepaint());
            }
            window.resize(1200,760);drain();QVERIFY(matchesRepaint());
            auto *proxy=qobject_cast<QSortFilterProxyModel *>(table->model());QVERIFY(proxy);
            auto *source=dynamic_cast<FileModel *>(proxy->sourceModel());QVERIFY(source);
            for(int row=0;row<40;++row){FileEntry entry;entry.name=QString("extra-%1").arg(row);source->append(entry);}
            drain();
            for(int value:{table->verticalScrollBar()->maximum(),0}){
                table->verticalScrollBar()->setValue(value);drain();QVERIFY(matchesRepaint());QCOMPARE(band->geometry(),viewport->rect());
            }
            mouse(QEvent::MouseButtonRelease,QPoint(29,29),Qt::LeftButton,Qt::NoButton);drain();QVERIFY(band.isNull());
        }
        QVERIFY2(worstFraction<.25,"A small change to a large band repainted its unchanged interior");
    }
    void pairedPaintCost(){
        Theme::setDark(true);auto *appearance=ThemeAppearance::instance();appearance->preview(QColor("#106ebe"),-.3);appearance->flushPreview();
        QWidget owner;const QSize size(1280,800);owner.resize(size);
        for(qreal ratio:{1.,2.})for(bool precise:{false,true}){
            const auto pixels=render(owner,size,ratio,true,precise);
            qInfo()<<"field-paint pixels"<<ratio<<precise<<QCryptographicHash::hash(QByteArrayView(reinterpret_cast<const char *>(pixels.constBits()),pixels.sizeInBytes()),QCryptographicHash::Sha256).toHex();
            render(owner,size,ratio,true,precise);QElapsedTimer timer;timer.start();
            for(int i=0;i<12;++i)render(owner,size,ratio,true,precise);
            qInfo()<<"field-paint dpr"<<ratio<<"precise"<<precise<<"ns"<<timer.nsecsElapsed()/12<<"scratch-bytes"<<Theme::fieldRasterScratchBytes();
        }
    }
    void interactiveHostCost(){
        Theme::setDark(true);auto *appearance=ThemeAppearance::instance();appearance->preview(QColor("#106ebe"),-.3);appearance->flushPreview();
        TemplateWindow window(nullptr,nullptr,nullptr,TemplateWindow::FilesSource::Samples);window.resize(1280,800);window.showSavedState();QVERIFY(QTest::qWaitForWindowExposed(&window));
        auto *table=window.findChild<FileTable *>();QVERIFY(table);
        const auto mouse=[](QWidget *target,QEvent::Type type,QPoint point,Qt::MouseButton button,Qt::MouseButtons buttons){
            QMouseEvent event(type,point,target->mapToGlobal(point),button,buttons,Qt::NoModifier);QApplication::sendEvent(target,&event);
        };
        const int budget=qEnvironmentVariableIntValue("WIDGETS_FIELD_FRAME_MS");QElapsedTimer frameClock;frameClock.start();
        const auto drain=[&]{QCoreApplication::processEvents();QCoreApplication::sendPostedEvents(nullptr,QEvent::UpdateRequest);QCoreApplication::processEvents();
            if(budget>frameClock.elapsed())QTest::qWait(budget-int(frameClock.elapsed()));frameClock.restart();};
        drain();ProcessStatsBackend counters;counters.sample(true,true,false);QElapsedTimer timer;timer.start();
        auto *viewport=table->viewport();const QPoint anchor(viewport->width()-20,viewport->height()-20);
        QVERIFY(!table->indexAt(anchor).isValid());
        for(int cycle=0;cycle<3;++cycle){
            mouse(viewport,QEvent::MouseButtonPress,anchor,Qt::LeftButton,Qt::LeftButton);
            for(int frame=0;frame<20;++frame){mouse(viewport,QEvent::MouseMove,QPoint(40+frame*5,35+frame*8),Qt::NoButton,Qt::LeftButton);drain();}
            mouse(viewport,QEvent::MouseButtonRelease,QPoint(135,187),Qt::LeftButton,Qt::NoButton);drain();
        }
        qInfo()<<"host-band 60 frames ns"<<timer.nsecsElapsed()/60<<"stats"<<counters.sample(true,true,false);
        auto *button=window.findChild<QAbstractButton *>("PaletteWindowButton");QVERIFY(button);button->click();drain();
        auto *popup=QApplication::activePopupWidget();QVERIFY(popup);auto *wheel=popup->findChild<ColorWheel *>();QVERIFY(wheel);
        const auto point=[&](int frame){const qreal angle=frame*6.283185307179586/60;return wheel->rect().center()+QPoint(qRound(50*std::cos(angle)),qRound(50*std::sin(angle)));};
        mouse(wheel,QEvent::MouseButtonPress,point(0),Qt::LeftButton,Qt::LeftButton);drain();
        QSignalSpy changes(appearance,&ThemeAppearance::changed);counters.sample(true,true,false);timer.restart();
        qint64 applyNs=0;auto *profiler=static_cast<PaintProfiler *>(qApp);profiler->paints.clear();profiler->measuring=true;
        for(int frame=0;frame<60;++frame){mouse(wheel,QEvent::MouseMove,point(frame),Qt::NoButton,Qt::LeftButton);
            QElapsedTimer apply;apply.start();appearance->flushPreview();applyNs+=apply.nsecsElapsed();drain();}
        profiler->measuring=false;
        qInfo()<<"host-wheel 60 frames ns"<<timer.nsecsElapsed()/60<<"apply-ns"<<applyNs/60<<"applied"<<changes.size()<<"stats"<<counters.sample(true,true,false);
        qInfo()<<"host-wheel paint totals ns"<<profiler->paints;
        QVERIFY(changes.size()>=58);mouse(wheel,QEvent::MouseButtonRelease,point(59),Qt::LeftButton,Qt::NoButton);popup->close();drain();
    }
};
#include "helpers/widget_test_entry.h"
int main(int argc,char **argv){PaintProfiler app(argc,argv);WidgetTestEnvironment::install(app);FieldRasterTest test;return QTest::qExec(&test,argc,argv);}
#include "field_raster_test.moc"
