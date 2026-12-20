#include <QtTest>
#include <QAbstractButton>
#include <QMouseEvent>
#include <QDragEnterEvent>
#include <QMimeData>
#include <QTemporaryDir>
#include <QDir>
#include <QFile>
#include <QScrollBar>
#include <QScopeGuard>
#include <QJsonDocument>
#include <QLockFile>
#include <QContextMenuEvent>
#include <QLabel>
#include <QAbstractItemModelTester>
#include <QVariantAnimation>
#include <QWheelEvent>
#include <QTimer>
#include <QWindow>
#include <QPainter>
#include <QAbstractNativeEventFilter>
#include <qpa/qplatformdrag.h>
#include <qpa/qwindowsysteminterface.h>
#include <private/qhighdpiscaling_p.h>
#ifdef Q_OS_WIN
#include <qt_windows.h>
#endif
#include "ui/controls/title_tab_bar.h"
#include "ui/controls/title_status.h"
#include "ui/controls/side_navigation.h"
#include "ui/controls/navigation_splitter.h"
#include "ui/controls/file_browser.h"
#include "ui/controls/file_bookmarks_menu.h"
#include "ui/controls/file_drag_source.h"
#include "ui/controls/file_tree.h"
#include "ui/controls/file_tiles.h"
#include "ui/controls/path_bar.h"
#include "ui/controls/menu_list.h"
#include "ui/controls/app_menu.h"
#include "ui/controls/app_tool_tip.h"
#include "ui/controls/surface.h"
#include "ui/controls/popup_surface.h"
#include "ui/controls/notice_tip.h"
#include "runtime/browser_hints.h"
#include "runtime/file_archive.h"
#include "runtime/file_directory_snapshot.h"
#include "runtime/file_locations.h"
#include "runtime/folder_tab_cache.h"
#include "runtime/tab_manifest_store.h"
#include "ui/models/file_model.h"
#include "ui/models/file_hierarchy.h"
#include "ui/models/local_files.h"
#include "ui/models/file_star_results.h"
#include "ui/models/system_file_icons.h"
#include "ui/models/file_directory_model.h"
#include "ui/windows/window_folder_tabs.h"
#include "ui/windows/child_window_host.h"
#include "ui/delegates/file_delegate.h"
#include "ui/pages/files_page.h"
#include "ui/pages/archive_files_page.h"
#include "runtime/file_bookmarks.h"
#include "runtime/runtime_paths.h"
#include "ui/theme/theme.h"
#include "ui/windows/template_window.h"
#include "windowing/title_bar.h"
#include "helpers/menu_show_probe.h"
#include "helpers/tab_snapshot_probe.h"
#include "helpers/native_tab_drag_fixture.h"
#include "helpers/drag_selection_probe.h"
#include "helpers/tab_click_lifecycle_probe.h"
class FolderTabsTests final:public QObject {
    Q_OBJECT
#ifdef Q_OS_WIN
    static bool activateNativeWindow(HWND window){
        if(!window||!IsWindow(window))return false;
        ShowWindow(window,SW_SHOWNORMAL);
        SetWindowPos(window,HWND_TOP,0,0,0,0,SWP_NOMOVE|SWP_NOSIZE|SWP_SHOWWINDOW);
        SetActiveWindow(window);SetFocus(window);SetForegroundWindow(window);
        QCoreApplication::processEvents();
        return GetForegroundWindow()==window;
    }
#endif
    static void movePointer(QWidget *widget,QPoint position){
        QMouseEvent event(QEvent::MouseMove,position,widget->mapToGlobal(position),Qt::NoButton,Qt::NoButton,Qt::NoModifier);
        QApplication::sendEvent(widget,&event);
    }
    static void mergeFromCaption(FramelessWindow *child){
#ifdef Q_OS_WIN
        const auto hwnd=reinterpret_cast<HWND>(child->winId());
        const auto nativeMenu=GetSystemMenu(hwnd,FALSE);
        class MenuProbe final:public QAbstractNativeEventFilter {
        public:
            HWND window=nullptr;
            HMENU menu=nullptr;
            bool opened=false;
            bool nativeEventFilter(const QByteArray &,void *message,qintptr *)override{
                const auto *native=static_cast<MSG *>(message);
                if(native->hwnd==window&&native->message==WM_INITMENUPOPUP&&
                   reinterpret_cast<HMENU>(native->wParam)==menu){
                    opened=true;
                    PostMessageW(window,WM_CANCELMODE,0,0);
                }
                return false;
            }
        } probe;
        probe.window=hwnd;probe.menu=nativeMenu;
        QApplication::instance()->installNativeEventFilter(&probe);
        const auto removeProbe=qScopeGuard([&]{QApplication::instance()->removeNativeEventFilter(&probe);});
        const auto captionPoint=child->titleBar()->mapToGlobal(QPoint(120,15));
        const qreal ratio=child->devicePixelRatioF();
        SendMessageW(hwnd,WM_NCRBUTTONUP,HTCAPTION,
                     MAKELPARAM(qRound(captionPoint.x()*ratio),qRound(captionPoint.y()*ratio)));
        QVERIFY(!probe.opened);
#else
        const auto point=QPoint(120,15);
        QContextMenuEvent event(QContextMenuEvent::Mouse,point,child->titleBar()->mapToGlobal(point));
        QApplication::sendEvent(child->titleBar(),&event);
#endif
        AppMenu *titleMenu=nullptr;
        for(auto *candidate:child->findChildren<QMenu *>())
            if(candidate->isVisible())titleMenu=dynamic_cast<AppMenu *>(candidate);
        QVERIFY(titleMenu);
        QCOMPARE(titleMenu->actions().size(),1);
        QCOMPARE(titleMenu->actions().first()->text(),QString::fromUtf16(u"\u5408\u5e76\u5230\u4e3b\u7a97\u53e3"));
        titleMenu->actions().first()->trigger();
    }
private slots:
    void selectedFileDragDataUsesCurrentSelection(){DragSelectionProbe::run();}
    void openingADirectoryFromFilteredResultsStartsAnUnfilteredWindow(){
        QTemporaryDir files;QDir root(files.path());QVERIFY(root.mkdir("Child"));
        for(const auto &name:{"alpha.txt","beta.png"}){QFile file(root.filePath("Child/"+QString::fromLatin1(name)));QVERIFY(file.open(QIODevice::WriteOnly));}
        TemplateWindow window;window.restoreNavigation();window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));
        auto *browser=window.findChild<FileBrowser *>();QVERIFY(browser);QVERIFY(browser->navigate(files.path()));QTRY_VERIFY(browser->settleRestoration());
        QVERIFY(browser->setFilter("Child"));QVERIFY(browser->setConstraints(2,{},{}));QTRY_COMPARE(browser->activeView()->model()->rowCount(browser->activeView()->rootIndex()),1);
        browser->openInNewWindowRequested(root.filePath("Child"),true);
        QPointer<FramelessWindow> child;
        QTRY_VERIFY(([&]{for(auto *widget:QApplication::topLevelWidgets())if(widget->objectName()=="independentChildWindow"){auto *candidate=widget->findChild<FileBrowser *>();if(candidate&&candidate->directory()==root.filePath("Child")){child=qobject_cast<FramelessWindow *>(widget);return bool(child);}}return false;})());
        auto *opened=child->findChild<FileBrowser *>();QVERIFY(opened);QTRY_VERIFY(opened->settleRestoration());
        QVERIFY(opened->state().query.isEmpty());QCOMPARE(opened->state().filterType,0);QVERIFY(opened->state().dateFrom.isEmpty());
        QTRY_COMPARE(opened->activeView()->model()->rowCount(opened->activeView()->rootIndex()),2);child->close();QCoreApplication::sendPostedEvents(nullptr,QEvent::DeferredDelete);
        QCOMPARE(browser->state().query,QString("Child"));QCOMPARE(browser->state().filterType,2);
    }
    void firstParentNavigationRetainsTheRestoredOrigin_data(){
        QTest::addColumn<int>("mode");QTest::addColumn<bool>("placeholderHistory");
        for(int mode=0;mode<3;++mode)for(bool placeholder:{false,true})QTest::newRow(qPrintable(QString("%1-%2").arg(mode).arg(placeholder)))<<mode<<placeholder;
    }
    void firstParentNavigationRetainsTheRestoredOrigin(){
        QFETCH(int,mode);QFETCH(bool,placeholderHistory);QTemporaryDir files;QDir root(files.path());QVERIFY(root.mkpath("Parent/Child"));
        FileBrowser::State initial;initial.directory=root.filePath("Parent/Child");initial.mode=FileBrowser::Mode(mode);
        if(placeholderHistory){initial.history.append(FileBrowser::Location{});initial.historyIndex=0;}
        FileBrowser browser(nullptr,nullptr,FileBrowser::Presentation::Browser,&initial);browser.resize(700,450);browser.show();QVERIFY(QTest::qWaitForWindowExposed(&browser));QTRY_VERIFY(browser.settleRestoration());
        QCOMPARE(browser.state().history.size(),1);QCOMPARE(browser.state().history.first().directory,initial.directory);
        browser.up();QTRY_COMPARE(browser.directory(),root.filePath("Parent"));QTRY_VERIFY(browser.settleRestoration());
        QCOMPARE(browser.state().history.size(),2);QCOMPARE(browser.state().historyIndex,1);
        browser.back();QTRY_COMPARE(browser.directory(),initial.directory);QTRY_VERIFY(browser.settleRestoration());
        browser.forward();QTRY_COMPARE(browser.directory(),root.filePath("Parent"));QTRY_VERIFY(browser.settleRestoration());
    }
    void inactiveFileDragDefersNativeActivation(){
#ifndef Q_OS_WIN
        QSKIP("Windows mouse activation contract");
#else
        QTemporaryDir files;QFile file(files.filePath("item.txt"));QVERIFY(file.open(QIODevice::WriteOnly));file.close();
      TemplateWindow window;window.resize(900,650);window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));
      auto *browser=window.findChild<FileBrowser *>();QVERIFY(browser);QVERIFY(browser->navigate(files.path()));QTRY_VERIFY(browser->settleRestoration());
      QWidget foregroundPeer(nullptr,Qt::Window);foregroundPeer.setWindowTitle(QStringLiteral("Foreground witness"));foregroundPeer.resize(160,100);foregroundPeer.move(20,20);
      foregroundPeer.show();QVERIFY(QTest::qWaitForWindowExposed(&foregroundPeer));
      for(auto mode:{FileBrowser::Mode::Details,FileBrowser::Mode::Tree,FileBrowser::Mode::Tiles}){
        browser->setMode(mode);QTRY_VERIFY(browser->settleRestoration());auto *view=browser->activeView();QTRY_COMPARE(view->model()->rowCount(view->rootIndex()),1);
        const auto index=view->model()->index(0,view->property("fileNameColumn").toInt(),view->rootIndex());const auto point=FileDelegate::nameTextRect(view,index).center();
        window.move(QCursor::pos()-view->viewport()->mapTo(&window,point));QCoreApplication::processEvents();
        const auto hwnd=reinterpret_cast<HWND>(window.winId());const auto foreground=reinterpret_cast<HWND>(foregroundPeer.winId());
        QVERIFY2(activateNativeWindow(foreground),"The native desktop did not grant the foreground precondition");const auto foregroundBefore=GetForegroundWindow();QVERIFY(hwnd!=foregroundBefore);
        QCOMPARE(SendMessageW(hwnd,WM_MOUSEACTIVATE,reinterpret_cast<WPARAM>(hwnd),MAKELPARAM(HTCLIENT,WM_LBUTTONDOWN)),LRESULT(MA_NOACTIVATE));
        QTest::mousePress(view->viewport(),Qt::LeftButton,Qt::NoModifier,point);QCOMPARE(GetForegroundWindow(),foregroundBefore);
        QEvent cancelled(QEvent::UngrabMouse);QApplication::sendEvent(view->viewport(),&cancelled);QTest::mouseRelease(view->viewport(),Qt::LeftButton,Qt::NoModifier,point);QTRY_COMPARE(GetForegroundWindow(),hwnd);
        QVERIFY2(activateNativeWindow(foreground),"The native desktop did not restore the foreground witness");
        // A release can be rerouted when capture changes.  The following
        // ordinary control press must retire that stale row gesture before
        // Windows evaluates activation; the guard is window-wide, not a
        // per-button contract.
        window.move(QCursor::pos()-view->viewport()->mapTo(&window,point));QCoreApplication::processEvents();
        QCOMPARE(SendMessageW(hwnd,WM_MOUSEACTIVATE,reinterpret_cast<WPARAM>(hwnd),MAKELPARAM(HTCLIENT,WM_LBUTTONDOWN)),LRESULT(MA_NOACTIVATE));
        const auto *navigation=window.findChild<QWidget *>("browserNavigationButtons");QVERIFY(navigation);
        QAbstractButton *refresh=nullptr;for(auto *button:navigation->findChildren<QAbstractButton *>())if(button->isVisible()&&button->isEnabled()){refresh=button;break;}QVERIFY(refresh);
        window.move(QCursor::pos()-refresh->mapTo(&window,refresh->rect().center()));QCoreApplication::processEvents();
        QVERIFY(SendMessageW(hwnd,WM_MOUSEACTIVATE,reinterpret_cast<WPARAM>(hwnd),MAKELPARAM(HTCLIENT,WM_LBUTTONDOWN))!=LRESULT(MA_NOACTIVATE));
        const auto inactiveForeground=foregroundBefore;
        const auto oldStyle=GetWindowLongPtrW(hwnd,GWL_EXSTYLE);
        window.move(QCursor::pos()-view->viewport()->mapTo(&window,point));QCoreApplication::processEvents();
        QCOMPARE(SendMessageW(hwnd,WM_MOUSEACTIVATE,reinterpret_cast<WPARAM>(hwnd),MAKELPARAM(HTCLIENT,WM_LBUTTONDOWN)),LRESULT(MA_NOACTIVATE));
        QCOMPARE(GetWindowLongPtrW(hwnd,GWL_EXSTYLE),oldStyle);
        FileDragSource::runNativeDrag(view->viewport(),[&]{
            QCOMPARE(GetWindowLongPtrW(hwnd,GWL_EXSTYLE),oldStyle);SetCapture(hwnd);
            SetForegroundWindow(hwnd);QCoreApplication::processEvents();QCOMPARE(GetForegroundWindow(),inactiveForeground);
            SetWindowPos(hwnd,HWND_TOP,0,0,0,0,SWP_NOMOVE|SWP_NOSIZE|SWP_NOACTIVATE);QCoreApplication::processEvents();QCOMPARE(GetForegroundWindow(),inactiveForeground);
        });
        QCOMPARE(GetWindowLongPtrW(hwnd,GWL_EXSTYLE),oldStyle);QVERIFY(GetCapture()!=hwnd);QCOMPARE(GetForegroundWindow(),inactiveForeground);
        AppToolTip::show(view->viewport(),QStringLiteral("Passive tip"));QCOMPARE(GetForegroundWindow(),inactiveForeground);
        QWidget *tip=nullptr;for(auto *candidate:QApplication::topLevelWidgets())if(candidate->objectName()=="sharedHoverTip")tip=candidate;
        QVERIFY(tip);const auto tipHandle=reinterpret_cast<HWND>(tip->winId());QVERIFY(GetWindowLongPtrW(tipHandle,GWL_EXSTYLE)&WS_EX_NOACTIVATE);QCOMPARE(GetWindow(tipHandle,GW_OWNER),HWND(nullptr));AppToolTip::hide();
        class PaintWitness final:public QObject { public:int paints=0;bool eventFilter(QObject *,QEvent *event)override{if(event->type()==QEvent::Paint)++paints;return false;} } witness;
        view->viewport()->installEventFilter(&witness);view->viewport()->update();QCoreApplication::sendPostedEvents(nullptr,QEvent::UpdateRequest);QCoreApplication::processEvents();
        QVERIFY2(witness.paints>0,"A passive tooltip must not disconnect the owning view from Windows composition");
        view->selectionModel()->select(index,QItemSelectionModel::ClearAndSelect|QItemSelectionModel::Rows);QCOMPARE(view->selectionModel()->selectedRows().size(),1);
        view->viewport()->removeEventFilter(&witness);
        QTest::mouseRelease(view->viewport(),Qt::LeftButton,Qt::NoModifier,point);QCOMPARE(GetForegroundWindow(),inactiveForeground);
        QEvent leave(QEvent::Leave);QApplication::sendEvent(view->viewport(),&leave);
        window.move(QCursor::pos()-view->viewport()->mapTo(&window,point));QCoreApplication::processEvents();
        QCOMPARE(SendMessageW(hwnd,WM_MOUSEACTIVATE,reinterpret_cast<WPARAM>(hwnd),MAKELPARAM(HTCLIENT,WM_LBUTTONDOWN)),LRESULT(MA_NOACTIVATE));
        QTest::mousePress(view->viewport(),Qt::LeftButton,Qt::NoModifier,point);QCOMPARE(GetForegroundWindow(),inactiveForeground);
        QTest::mouseRelease(view->viewport(),Qt::LeftButton,Qt::NoModifier,point);
        QTest::qWait(20);const auto clickForeground=GetForegroundWindow();QVERIFY(clickForeground==hwnd||clickForeground==nullptr);
        const QPoint blank(view->viewport()->width()/2,view->viewport()->height()-10);QVERIFY(!view->indexAt(blank).isValid());
        window.move(QCursor::pos()-view->viewport()->mapTo(&window,blank));QCoreApplication::processEvents();
        QVERIFY(SendMessageW(hwnd,WM_MOUSEACTIVATE,reinterpret_cast<WPARAM>(hwnd),MAKELPARAM(HTCLIENT,WM_LBUTTONDOWN))!=LRESULT(MA_NOACTIVATE));
        window.move(QCursor::pos()-view->viewport()->mapTo(&window,point));QCoreApplication::processEvents();
        Surface overlay(Surface::Kind::Settings,&window);overlay.setGeometry(QRect(window.mapFromGlobal(QCursor::pos())-QPoint(20,20),QSize(40,40)));overlay.show();overlay.raise();QCoreApplication::processEvents();
        QVERIFY(overlay.rect().contains(overlay.mapFromGlobal(QCursor::pos())));
        QVERIFY(SendMessageW(hwnd,WM_MOUSEACTIVATE,reinterpret_cast<WPARAM>(hwnd),MAKELPARAM(HTCLIENT,WM_LBUTTONDOWN))!=LRESULT(MA_NOACTIVATE));
      }
      foregroundPeer.hide();window.activateWindow();QTRY_VERIFY(window.isActiveWindow());
#endif
    }
    void inactiveItemClickActivatesOnRelease_data(){
        QTest::addColumn<int>("mode");QTest::addColumn<bool>("artwork");
        for(int mode=0;mode<3;++mode)for(bool artwork:{false,true})
            QTest::newRow(qPrintable(QString("mode-%1-%2").arg(mode).arg(artwork?"artwork":"text")))<<mode<<artwork;
    }
    void inactiveItemClickActivatesOnRelease(){
#ifndef Q_OS_WIN
        QSKIP("Windows mouse activation contract");
#else
        QFETCH(int,mode);QFETCH(bool,artwork);QTemporaryDir files;QFile file(files.filePath("item.txt"));QVERIFY(file.open(QIODevice::WriteOnly));file.close();
        TemplateWindow window;window.resize(900,650);window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));
        auto *browser=window.findChild<FileBrowser *>();QVERIFY(browser);QVERIFY(browser->navigate(files.path()));browser->setMode(FileBrowser::Mode(mode));QTRY_VERIFY(browser->settleRestoration());
        auto *view=browser->activeView();QTRY_COMPARE(view->model()->rowCount(view->rootIndex()),1);const auto index=view->model()->index(0,view->property("fileNameColumn").toInt(),view->rootIndex());
        const auto text=FileDelegate::nameTextRect(view,index),body=FileDelegate::itemContentRect(view,index);
        const auto point=!artwork?text.center():mode==int(FileBrowser::Mode::Tiles)?QPoint(body.center().x(),body.top()+Theme::dp(20)):QPoint(text.left()-Theme::dp(16),text.center().y());
        QVERIFY(view->indexAt(point).isValid());QWidget foreground(nullptr,Qt::Window);foreground.resize(160,100);foreground.show();QVERIFY(QTest::qWaitForWindowExposed(&foreground));
        window.move(QCursor::pos()-view->viewport()->mapTo(&window,point));QCoreApplication::processEvents();const auto hwnd=reinterpret_cast<HWND>(window.winId()),peer=reinterpret_cast<HWND>(foreground.winId());
        QVERIFY2(activateNativeWindow(peer),"The native desktop did not grant the foreground precondition");QCOMPARE(SendMessageW(hwnd,WM_MOUSEACTIVATE,reinterpret_cast<WPARAM>(hwnd),MAKELPARAM(HTCLIENT,WM_LBUTTONDOWN)),LRESULT(MA_NOACTIVATE));
        QTest::mousePress(view->viewport(),Qt::LeftButton,Qt::NoModifier,point);QCOMPARE(GetForegroundWindow(),peer);
        QTest::mouseRelease(view->viewport(),Qt::LeftButton,Qt::NoModifier,point);QTRY_COMPARE(GetForegroundWindow(),hwnd);
#endif
    }
    void doubleClickCollapsedDirectoryNavigates(){
        QTemporaryDir files;QVERIFY(QDir(files.path()).mkpath("Child/Nested"));
        for(auto mode:{FileBrowser::Mode::Details,FileBrowser::Mode::Tree,FileBrowser::Mode::Tiles})for(bool artwork:{false,true}){
            qInfo()<<"collapsed-double-click-mode"<<int(mode)<<"artwork"<<artwork;
            FileBrowser browser;browser.resize(950,650);browser.show();QVERIFY(browser.navigate(files.path()));browser.setMode(mode);
            QTRY_VERIFY(browser.settleRestoration());auto *view=browser.activeView();QTRY_COMPARE(view->model()->rowCount(view->rootIndex()),1);
            const auto index=view->model()->index(0,view->property("fileNameColumn").toInt(),view->rootIndex());
            if(auto *tree=qobject_cast<QTreeView *>(view))QVERIFY(!tree->isExpanded(index));
            const auto textRect=FileDelegate::nameTextRect(view,index),body=FileDelegate::itemContentRect(view,index);
            const auto point=!artwork?QPoint(textRect.left()+3,textRect.center().y()):mode==FileBrowser::Mode::Tiles?QPoint(body.center().x(),body.top()+Theme::dp(20)):QPoint(textRect.left()-Theme::dp(16),textRect.center().y());
            QTest::mouseClick(view->viewport(),Qt::LeftButton,Qt::NoModifier,point);
            QTest::mouseDClick(view->viewport(),Qt::LeftButton,Qt::NoModifier,point);
            QTRY_COMPARE(LocalFiles::pathIdentity(browser.directory()),LocalFiles::pathIdentity(files.filePath("Child")));
        }
    }
    void collapsedParentStaysCollapsedAcrossRefresh(){
        QTemporaryDir files;QDir root(files.path());QVERIFY(root.mkpath("Parent/Child/Leaf"));
        FileBrowser browser;browser.resize(900,650);browser.setMode(FileBrowser::Mode::Tree);browser.show();
        QVERIFY(browser.navigate(files.path()));QTRY_VERIFY(browser.settleRestoration());
        auto *tree=qobject_cast<FileTree *>(browser.activeView());QVERIFY(tree);
        const auto find=[tree](const QString &path){return tree->model()->match(tree->model()->index(0,0,tree->rootIndex()),FileModel::IdentityRole,path,1,Qt::MatchExactly|Qt::MatchRecursive).value(0).siblingAtColumn(0);};
        QModelIndex parent;QTRY_VERIFY((parent=find(root.filePath("Parent"))).isValid());tree->setExpanded(parent,true);
        QModelIndex child;QTRY_VERIFY((child=find(root.filePath("Parent/Child"))).isValid());tree->setExpanded(child,true);QVERIFY(tree->isExpanded(parent));
        tree->setExpanded(parent,false);QVERIFY(!tree->isExpanded(parent));
        browser.requestRefresh();QTRY_VERIFY(browser.settleRestoration());QTest::qWait(100);
        parent=find(root.filePath("Parent"));QVERIFY(parent.isValid());QVERIFY(!tree->isExpanded(parent));
    }
    void missingRestoredDirectoryRemainsAndRefreshesAfterCreation(){
      for(auto mode:{FileBrowser::Mode::Details,FileBrowser::Mode::Tree,FileBrowser::Mode::Tiles}){
        QTemporaryDir temporary;QDir root(temporary.path());const auto missing=root.filePath("offline");
        FileBrowser browser;browser.resize(900,600);browser.show();
        auto state=browser.state();state.directory=missing;state.mode=mode;
        QSignalSpy failures(browser.localFiles(),&FileDirectoryModel::directoryReadFailed);
        browser.restoreState(state);browser.requestRefresh();QTRY_VERIFY(browser.localFiles()->hasDirectoryLoadError(missing));
        const int settledFailures=failures.size();QVERIFY(settledFailures>0);QTest::qWait(250);QCOMPARE(failures.size(),settledFailures);
        QCOMPARE(LocalFiles::pathIdentity(browser.directory()),LocalFiles::pathIdentity(missing));
        browser.restoreState(browser.state());QCOMPARE(LocalFiles::pathIdentity(browser.directory()),LocalFiles::pathIdentity(missing));
        QVERIFY(root.mkdir("offline"));QFile file(QDir(missing).filePath("returned.txt"));QVERIFY(file.open(QIODevice::WriteOnly));file.close();
        QSignalSpy refreshed(browser.localFiles(),&LocalFiles::directoryReloaded);browser.requestRefresh();QTRY_VERIFY(!refreshed.isEmpty());QVERIFY(refreshed.last().at(1).toBool());
        QTRY_VERIFY(browser.localFiles()->index(file.fileName()).isValid());QCOMPARE(LocalFiles::pathIdentity(browser.directory()),LocalFiles::pathIdentity(missing));
        QVERIFY(file.remove());QVERIFY(root.rmdir("offline"));refreshed.clear();browser.requestRefresh();QTRY_VERIFY(!refreshed.isEmpty());QVERIFY(!refreshed.last().at(1).toBool());
        QCOMPARE(LocalFiles::pathIdentity(browser.directory()),LocalFiles::pathIdentity(missing));
        QVERIFY(root.mkdir("offline"));QVERIFY(file.open(QIODevice::WriteOnly));file.close();refreshed.clear();browser.requestRefresh();QTRY_VERIFY(!refreshed.isEmpty());QVERIFY(refreshed.last().at(1).toBool());
        QTRY_VERIFY(browser.localFiles()->index(file.fileName()).isValid());QCOMPARE(LocalFiles::pathIdentity(browser.directory()),LocalFiles::pathIdentity(missing));
      }
    }
    void failedTreeDisclosureRetriesOnNextExplicitExpansion(){
        QTemporaryDir files;QDir root(files.path());QVERIFY(root.mkpath("Parent/Child"));
        FileBrowser browser;browser.resize(900,600);browser.setMode(FileBrowser::Mode::Tree);browser.show();QVERIFY(QTest::qWaitForWindowExposed(&browser));
        QVERIFY(browser.navigate(files.path()));QTRY_COMPARE(browser.activeView()->rootIndex().data(FileModel::PathRole).toString(),files.path());
        auto *local=browser.localFiles();local->setWatchingEnabled(false);auto *tree=qobject_cast<FileTree *>(browser.activeView());QVERIFY(tree);QTRY_COMPARE(tree->model()->rowCount(tree->rootIndex()),1);
        const auto path=root.filePath("Parent");QVERIFY(root.rename("Parent","Offline"));local->prepareLocation(path,&browser,[](const QString &){});QTRY_VERIFY(local->hasDirectoryLoadError(path));
        QVERIFY(root.rename("Offline","Parent"));const auto index=tree->model()->index(0,0,tree->rootIndex());QVERIFY(index.isValid());tree->setExpanded(index,true);
        QTRY_VERIFY(local->isDirectoryLoaded(path));QTRY_VERIFY(tree->isExpanded(index));QCOMPARE(tree->model()->rowCount(index),1);
    }
    void failedRetainedBranchVerificationKeepsExpandedRows(){
        QTemporaryDir files;QDir root(files.path());QVERIFY(root.mkpath("Parent/Child"));
        FileBrowser browser;browser.resize(900,600);browser.setMode(FileBrowser::Mode::Tree);browser.show();QVERIFY(browser.navigate(files.path()));
        auto *local=browser.localFiles();local->setWatchingEnabled(false);FileTree *tree=nullptr;QTRY_VERIFY((tree=qobject_cast<FileTree *>(browser.activeView())));
        QTRY_VERIFY(browser.settleRestoration());QTRY_COMPARE(tree->model()->rowCount(tree->rootIndex()),1);const auto parent=root.filePath("Parent");
        const auto index=tree->model()->index(0,0,tree->rootIndex());tree->setExpanded(index,true);QTRY_VERIFY(local->isDirectoryLoaded(parent));QTRY_VERIFY(tree->isExpanded(index));QTRY_VERIFY(browser.state().expanded.contains(parent));
        QVERIFY(root.rename("Parent","Offline"));local->reloadDirectory(parent,false,true);QTRY_VERIFY(local->hasDirectoryLoadError(parent));
        QVERIFY(local->isDirectoryLoaded(parent));QVERIFY(browser.state().expanded.contains(parent));QVERIFY(tree->isExpanded(index));QCOMPARE(tree->model()->rowCount(index),1);
        QVERIFY(root.rename("Offline","Parent"));tree->setExpanded(index,false);tree->setExpanded(index,true);
        QTRY_VERIFY(!local->hasDirectoryLoadError(parent));QTRY_VERIFY(tree->isExpanded(index));QCOMPARE(tree->model()->rowCount(index),1);
    }
    void retainedPresentationDoesNotWaitForShortcutArtwork(){
        QTemporaryDir data,files;QTRY_VERIFY(FolderTabCache::idle());const auto previous=RuntimePaths::applicationRoot();
        const auto restore=qScopeGuard([&]{RuntimePaths::initialize(previous,false);});QVERIFY(RuntimePaths::initialize(data.path(),false));
        auto *icons=SystemFileIcons::instance();bool warmed=false;icons->whenCacheReady(this,[&]{warmed=true;});QTRY_VERIFY_WITH_TIMEOUT(warmed,15000);
        QVariantList items;for(int i=0;i<32;++i)items.append(QVariantMap{{"path",files.filePath(QString("Missing-%1.lnk").arg(i))},{"side",64},{"modified",0}});
        bool ready=false;QElapsedTimer elapsed;elapsed.start();icons->preparePresentation(items,this,[]{return true;},[&]{ready=true;},true);
        QTRY_VERIFY_WITH_TIMEOUT(ready,3000);QVERIFY2(elapsed.elapsed()<3000,"Retained presentation waited for native shortcut artwork");
    }
    void unavailableVisitedTabRestoresItsRetainedRows(){
        QTRY_VERIFY(FolderTabCache::idle());
        QTemporaryDir data;const auto previous=RuntimePaths::applicationRoot();
        const auto restore=qScopeGuard([&]{RuntimePaths::initialize(previous,false);});QVERIFY(RuntimePaths::initialize(data.path(),false));
        for(auto mode:{FileBrowser::Mode::Details,FileBrowser::Mode::Tree,FileBrowser::Mode::Tiles}){
            QTemporaryDir files;QDir root(files.path());QVERIFY(root.mkdir("Source"));QVERIFY(root.mkdir("Target"));
            for(int i=0;i<80;++i){QFile file(root.filePath(QString("Target/item-%1.txt").arg(i,3,10,QChar('0'))));QVERIFY(file.open(QIODevice::WriteOnly));file.close();}
            TemplateWindow window;window.resize(1000,650);window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));auto *browser=window.findChild<FileBrowser *>();
            QVERIFY(browser->navigate(root.filePath("Source")));browser->setMode(mode);QTRY_COMPARE(browser->activeView()->rootIndex().data(FileModel::PathRole).toString(),root.filePath("Source"));
            auto *tabs=WindowFolderTabs::forBrowser(browser);
            QVERIFY(tabs->open(root.filePath("Target")));QTRY_COMPARE(tabs->currentIndex(),1);QTRY_COMPARE(browser->activeView()->model()->rowCount(browser->activeView()->rootIndex()),80);
            browser->activeView()->verticalScrollBar()->setValue(browser->activeView()->verticalScrollBar()->maximum()/2);QCoreApplication::processEvents();const auto before=browser->state();QVERIFY(!before.scrollIdentity.isEmpty());
            tabs->activate(0);QTRY_COMPARE(tabs->currentIndex(),0);
            QTRY_COMPARE(LocalFiles::pathIdentity(browser->directory()),LocalFiles::pathIdentity(root.filePath("Source")));
            QTRY_COMPARE(LocalFiles::pathIdentity(browser->activeView()->rootIndex().data(FileModel::IdentityRole).toString()),LocalFiles::pathIdentity(root.filePath("Source")));
            QTRY_VERIFY(FolderTabCache::idle());LocalFileSnapshot::Rows saved;
            QVERIFY(readTabSnapshot(tabs->stateAt(1).tabCacheToken,root.filePath("Target"),&saved));qInfo()<<"network-tab-snapshot-rows"<<int(mode)<<80<<saved->rows.size();
            auto *local=browser->localFiles();local->setWatchingEnabled(false);local->setTabRetainedDirectories({});local->releaseUnreferencedDirectories({root.filePath("Source")});
            QTRY_VERIFY(!local->isDirectoryLoaded(root.filePath("Target")));QVERIFY(root.rename("Target","Offline"));
            tabs->activate(1);tabs->activate(0);QTRY_VERIFY(FolderTabCache::idle());QCOMPARE(tabs->currentIndex(),0);
            QCOMPARE(LocalFiles::pathIdentity(browser->directory()),LocalFiles::pathIdentity(root.filePath("Source")));
            tabs->activate(1);QTRY_COMPARE_WITH_TIMEOUT(tabs->currentIndex(),1,5000);QCOMPARE(LocalFiles::pathIdentity(browser->directory()),LocalFiles::pathIdentity(root.filePath("Target")));
            QTRY_COMPARE_WITH_TIMEOUT(LocalFiles::pathIdentity(browser->activeView()->rootIndex().data(FileModel::IdentityRole).toString()),LocalFiles::pathIdentity(root.filePath("Target")),5000);
            QTRY_VERIFY(browser->activeView()->model()->rowCount(browser->activeView()->rootIndex())>0);
            QTRY_VERIFY_WITH_TIMEOUT(local->hasDirectoryLoadError(root.filePath("Target")),5000);QVERIFY(!window.findChild<QWidget *>("sharedToastSurface"));
            const auto after=browser->state();QCOMPARE(after.scrollIdentity,before.scrollIdentity);QCOMPARE(after.scrollOffset,before.scrollOffset);
        }
        QTRY_VERIFY(FolderTabCache::idle());
        QVERIFY(QDir(RuntimePaths::folderTabCacheDirectory()).entryList({"*.bin"},QDir::Files).isEmpty());
    }
    void unavailableFilteredNetworkTabReusesCompletedResults(){
        QTRY_VERIFY(FolderTabCache::idle());QTemporaryDir data,files;const auto previous=RuntimePaths::applicationRoot();
        const auto restore=qScopeGuard([&]{RuntimePaths::initialize(previous,false);});QVERIFY(RuntimePaths::initialize(data.path(),false));
        {QDir root(files.path());QVERIFY(root.mkdir("Target"));QVERIFY(root.mkdir("Other"));
        for(int i=0;i<80;++i){QFile file(root.filePath(QString("Target/match-%1.txt").arg(i,3,10,QLatin1Char('0'))));QVERIFY(file.open(QIODevice::WriteOnly));file.close();}
        TemplateWindow window;window.resize(1000,650);window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));auto *browser=window.findChild<FileBrowser *>();
        QVERIFY(browser->navigate(root.filePath("Target")));browser->setFilter("match");QTRY_VERIFY(browser->state().searchResults&&browser->state().searchResults->complete());
        QTRY_COMPARE(browser->activeView()->model()->rowCount(browser->activeView()->rootIndex()),80);browser->activeView()->verticalScrollBar()->setValue(browser->activeView()->verticalScrollBar()->maximum()/2);QCoreApplication::processEvents();
        const auto before=browser->state();QVERIFY(!before.scrollIdentity.isEmpty());auto *tabs=WindowFolderTabs::forBrowser(browser);
        QVERIFY(tabs->open(root.filePath("Other")));QTRY_COMPARE(tabs->currentIndex(),1);browser->localFiles()->setWatchingEnabled(false);browser->localFiles()->releaseUnreferencedDirectories({});QVERIFY(root.rename("Target","Offline"));
        tabs->activate(0);QTRY_COMPARE_WITH_TIMEOUT(tabs->currentIndex(),0,5000);QCOMPARE(browser->state().query,QString("match"));
        QTRY_COMPARE(browser->activeView()->model()->rowCount(browser->activeView()->rootIndex()),80);QCOMPARE(browser->state().scrollIdentity,before.scrollIdentity);QCOMPARE(browser->state().scrollOffset,before.scrollOffset);}
        QTRY_VERIFY(FolderTabCache::idle());
    }
    void independentWindowRetiresOnlyItsOwnTabSnapshots(){
        QTRY_VERIFY(FolderTabCache::idle());QTemporaryDir data,files;const auto previous=RuntimePaths::applicationRoot();
        const auto restore=qScopeGuard([&]{RuntimePaths::initialize(previous,false);});QVERIFY(RuntimePaths::initialize(data.path(),false));
        {QDir root(files.path());for(const auto *name:{"Main","MainOther","Child","ChildOther"}){QVERIFY(root.mkdir(name));QFile entry(root.filePath(QString(name)+"/item.txt"));QVERIFY(entry.open(QIODevice::WriteOnly));}
        TemplateWindow window;window.resize(1000,650);window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));auto *mainBrowser=window.findChild<FileBrowser *>();
        QVERIFY(mainBrowser->navigate(root.filePath("Main")));QTRY_COMPARE(LocalFiles::pathIdentity(mainBrowser->activeView()->rootIndex().data(FileModel::IdentityRole).toString()),LocalFiles::pathIdentity(root.filePath("Main")));auto *mainTabs=WindowFolderTabs::forBrowser(mainBrowser);
        QVERIFY(mainTabs->open(root.filePath("MainOther")));QTRY_COMPARE(mainTabs->currentIndex(),1);const auto mainToken=mainTabs->stateAt(0).tabCacheToken;QVERIFY(!mainToken.isEmpty());
        FileBrowser::State state;state.directory=root.filePath("Child");FilesPage::openDirectory(&window,state,{},true);auto *host=ChildWindowHost::forOwner(&window);FramelessWindow *child=nullptr;
        QTRY_VERIFY(([&]{for(auto *candidate:QApplication::topLevelWidgets())if(candidate->property("independentWindowHost").value<QObject *>()==host)child=qobject_cast<FramelessWindow *>(candidate);return child!=nullptr;})());
        auto *childBrowser=child->findChild<FileBrowser *>();QVERIFY(childBrowser);QTRY_VERIFY(childBrowser->settleRestoration());auto *childTabs=WindowFolderTabs::forBrowser(childBrowser);
        QVERIFY(childTabs->open(root.filePath("ChildOther")));QTRY_COMPARE(childTabs->currentIndex(),1);const auto childToken=childTabs->stateAt(0).tabCacheToken;QVERIFY(!childToken.isEmpty());
        QTRY_VERIFY(FolderTabCache::idle());QVERIFY(tabSnapshotExists(mainToken));QVERIFY(tabSnapshotExists(childToken));
        QVERIFY(host->closeChildren());QCoreApplication::sendPostedEvents(nullptr,QEvent::DeferredDelete);QTRY_VERIFY(FolderTabCache::idle());
        QVERIFY(tabSnapshotExists(mainToken));QVERIFY(!tabSnapshotExists(childToken));}
        QTRY_VERIFY(FolderTabCache::idle());QVERIFY(QDir(RuntimePaths::folderTabCacheDirectory()).entryList({"*.bin"},QDir::Files).isEmpty());
    }
    void bookmarkIndependentWindowLoadsAndRefreshesVisibleRows(){
        QTemporaryDir data,files;const auto previous=RuntimePaths::applicationRoot();
        const auto restore=qScopeGuard([&]{RuntimePaths::initialize(previous,false);});QVERIFY(RuntimePaths::initialize(data.path(),false));
        QVERIFY(QDir(files.path()).mkdir("Favorite"));const auto path=files.filePath("Favorite");
        QFile item(QDir(path).filePath("existing.txt"));QVERIFY(item.open(QIODevice::WriteOnly));item.write("data");item.close();
        QVERIFY(FileBookmarks::instance()->add({{path,"Visible rows target",true}}));
        for(auto mode:{FileBrowser::Mode::Details,FileBrowser::Mode::Tree,FileBrowser::Mode::Tiles}){
            FilesPage host(nullptr,nullptr,true);host.resize(1100,700);host.show();QVERIFY(QTest::qWaitForWindowExposed(&host));
            host.browser()->setMode(mode);QTRY_VERIFY(host.browser()->settleRestoration());
            QWidget anchor(&host);anchor.setGeometry(20,20,30,30);
            QPointer<AppMenu> menu=showFileBookmarksMenu(&host,&anchor,{},[&](const QString &target,bool folder){host.browser()->openInNewWindowRequested(target,folder);});
            QVERIFY(QTest::qWaitForWindowExposed(menu));auto *list=menu->findChild<QListView *>();QVERIFY(list);QModelIndex target;
            for(int row=0;row<list->model()->rowCount();++row){const auto index=list->model()->index(row,0);if(index.data(Qt::UserRole).toMap().value("name")=="Visible rows target")target=index;}
            QVERIFY(target.isValid());list->scrollTo(target);QCoreApplication::processEvents();bool chosen=false;
            MenuShowProbe probe;probe.owner=menu;probe.shown=[&](QMenu *options){QMetaObject::invokeMethod(options,[&,options]{
                auto *command=options->findChild<QAction *>("openInNewWindow");QVERIFY(command);options->setActiveAction(command);QTest::keyClick(options,Qt::Key_Return);chosen=true;
            },Qt::QueuedConnection);};qApp->installEventFilter(&probe);
            const auto removeProbe=qScopeGuard([&]{qApp->removeEventFilter(&probe);});
            list->customContextMenuRequested(list->visualRect(target).center());QTRY_VERIFY(chosen);
            FilesPage *child=nullptr;QTRY_VERIFY(([&]{for(auto *window:QApplication::topLevelWidgets())if(window!=&host)if(auto *page=window->findChild<FilesPage *>();page&&page!=&host)child=page;return child!=nullptr;})());
            auto *browser=child->browser();QTRY_VERIFY(browser->settleRestoration());QCOMPARE(LocalFiles::pathIdentity(browser->directory()),LocalFiles::pathIdentity(path));
            auto *view=browser->activeView();QVERIFY(view);
            const bool visible=QTest::qWaitFor([&]{return view->model()->rowCount(view->rootIndex())==1;},10000);
            if(!visible){const auto source=browser->localFiles()->index(path);auto *proxy=qobject_cast<QSortFilterProxyModel *>(view->model());
                qWarning()<<"bookmark-child-rows"<<int(mode)<<"source"<<source<<"sourceRows"<<browser->localFiles()->rowCount(source)
                    <<"loaded"<<browser->localFiles()->isDirectoryLoaded(path)<<"viewRoot"<<view->rootIndex()<<"mappedRoot"<<(proxy?proxy->mapFromSource(source):QModelIndex())
                    <<"state"<<browser->localFiles()->synchronizationState();
                const auto childIndex=browser->localFiles()->index(0,0,source);
                qWarning()<<"bookmark-child-filter"<<childIndex.data()<<childIndex.data(FileModel::EntryVisibleRole)
                    <<"mapped"<<(proxy?proxy->mapFromSource(childIndex):QModelIndex());
                for(auto entry=source;entry.isValid();entry=entry.parent())
                    qWarning()<<"bookmark-ancestor"<<entry.data(FileModel::IdentityRole)<<entry.data(FileModel::EntryVisibleRole);}
            QVERIFY(visible);
            QSignalSpy refreshed(browser->localFiles(),&LocalFiles::directoryReloaded);browser->requestRefresh();QTRY_VERIFY(!refreshed.isEmpty());
            QVERIFY(refreshed.last().at(1).toBool());QCOMPARE(view->model()->rowCount(view->rootIndex()),1);
            QVERIFY(ChildWindowHost::forOwner(&host)->closeChildren());
        }
    }
    void firstTabMeetsExpandedSidebarCard(){
        const bool previousDark=Theme::dark;const int previousScale=Theme::scalePercent();
        const auto restore=qScopeGuard([&]{Theme::setScalePercent(previousScale);Theme::setDark(previousDark);});
        QTemporaryDir files;TemplateWindow window;window.resize(1100,700);window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));
        auto *tabs=WindowFolderTabs::forBrowser(window.findChild<FileBrowser *>());QVERIFY(tabs->open(files.path()));tabs->activate(0);
        auto *side=window.findChild<SideNavigation *>();QVERIFY(side);QVERIFY(side->isVisible());movePointer(&window,QPoint(600,300));QTest::qWait(150);
        auto *bar=tabs->bar();auto *splitter=window.findChild<NavigationSplitter *>();QVERIFY(splitter);
        for(bool dark:{false,true})for(int scale:{85,100,125,150,200}){
            Theme::setDark(dark);Theme::setScalePercent(scale);tabs->activate(0);QCoreApplication::processEvents();
            for(int width:{180,300,120,44,240,44}){
                splitter->beginWidthDrag();side->setCollapsed(width<96);splitter->setSizes({Theme::dp(width),splitter->width()-Theme::dp(width)});splitter->endWidthDrag();
                QCoreApplication::processEvents();auto *connection=window.findChild<QWidget *>("titleTabSurfaceConnection");QVERIFY(connection&&connection->isVisible());
                QCOMPARE(connection->height(),Theme::dp(1));
                auto *card=connection->parentWidget();const int cardLeft=bar->mapFromGlobal(card->mapToGlobal(QPoint())).x();
                const auto outline=bar->surfacePath(0,true).boundingRect();
                const auto *surface=dynamic_cast<Surface *>(card);QVERIFY(surface);
                const int tangent=qBound(0,cardLeft+surface->cornerRadius(),qMax(0,bar->width()-bar->minimumSizeHint().width()));
                QVERIFY2(qAbs(outline.left()-tangent)<=1,qPrintable(QString("Tab foot %1, card tangent %2, width %3, scale %4").arg(outline.left()).arg(tangent).arg(width).arg(scale)));
                const auto geometry=connection->geometry();const auto before=window.grab().toImage();movePointer(bar,bar->tabRect(0).center());
                QCOMPARE(connection->geometry(),geometry);movePointer(&window,QPoint(600,300));
                connection->hide();const auto without=window.grab().toImage();connection->show();
                const auto origin=card->mapTo(&window,QPoint());const qreal ratio=before.devicePixelRatio();
                for(int y=qCeil((origin.y()+Theme::dp(2))*ratio);y<qCeil((origin.y()+Theme::surfaceRadius()+4)*ratio);++y)
                    for(int x=qCeil((origin.x()-Theme::dp(4))*ratio);x<qCeil((origin.x()+Theme::surfaceRadius()+4)*ratio);++x)
                        QCOMPARE(before.pixel(x,y),without.pixel(x,y));
            }
        }
    }
    void directoryReceiptCanWaitForTheRetainedFirstFrame(){
        QTemporaryDir files;QFile item(files.filePath("entry.txt"));QVERIFY(item.open(QIODevice::WriteOnly));item.write("data");item.close();
        std::function<void()> held;bool defer=true;LocalFiles::DirectoryAdmission admission;
        admission.deferReceipt=[&](const QString &path,std::function<void()> ready){if(!defer||LocalFiles::pathIdentity(path)!=LocalFiles::pathIdentity(files.path()))return false;held=std::move(ready);return true;};
        LocalFiles model(nullptr,admission);model.setWatchingEnabled(false);model.prepareLocation(files.path(),this);
        QTRY_VERIFY(held);QVERIFY(!model.isDirectoryLoaded(files.path()));defer=false;auto resume=std::move(held);resume();
        QTRY_VERIFY(model.isDirectoryLoaded(files.path()));QVERIFY(model.index(item.fileName()).isValid());
    }
    void tabHoverCannotReappearAfterLeavingTheWindow(){
        TitleTabBar tabs;tabs.resize(700,Theme::chromeHeight());tabs.setTabs({"One","Two"},0);tabs.show();QVERIFY(QTest::qWaitForWindowExposed(&tabs));
        const auto point=tabs.tabRect(1).center();movePointer(&tabs,point);auto *close=tabs.findChild<QAbstractButton *>("folderTabClose");QTRY_VERIFY(close&&close->isVisible());
        QEvent leave(QEvent::Leave);QApplication::sendEvent(&tabs,&leave);QVERIFY(!close->isVisible());
        tabs.reconcilePointer(tabs.mapToGlobal(point),true);QVERIFY(!close->isVisible());
        tabs.resize(710,tabs.height());QVERIFY(!close->isVisible());movePointer(&tabs,tabs.tabRect(1).center());QTRY_VERIFY(close->isVisible());
    }
    void commonTabMenuAndCloseModeApplyAcrossWindows(){
        auto settings=RuntimePaths::settings();const auto old=settings.value("fileBrowser/tabCloseByMiddle");settings.remove("fileBrowser/tabCloseByMiddle");settings.sync();
        const auto restore=qScopeGuard([old]{auto store=RuntimePaths::settings();if(old.isValid())store.setValue("fileBrowser/tabCloseByMiddle",old);else store.remove("fileBrowser/tabCloseByMiddle");store.sync();});
        QTemporaryDir files;for(const auto &name:{"One","Two"})QVERIFY(QDir(files.path()).mkdir(name));
        TemplateWindow window;window.resize(1050,700);window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));
        auto *tabs=WindowFolderTabs::forBrowser(window.findChild<FileBrowser *>());QVERIFY(tabs->open(files.filePath("One")));QVERIFY(tabs->open(files.filePath("Two")));
        auto *bar=tabs->bar();QVERIFY(bar->closeByMiddle());QVERIFY(!bar->findChild<QAbstractButton *>("folderTabsLock"));
        auto *close=bar->findChild<QAbstractButton *>("folderTabClose");movePointer(bar,bar->tabRect(1).center());QVERIFY(close&&!close->isVisible());
        const auto showMenu=[&]()->AppMenu *{const auto point=bar->tabRect(1).center();QContextMenuEvent event(QContextMenuEvent::Mouse,point,bar->mapToGlobal(point));QApplication::sendEvent(bar,&event);for(auto *item:window.findChildren<QMenu *>("folderTabMenu"))if(item->isVisible())return dynamic_cast<AppMenu *>(item);return nullptr;};
        auto *menu=showMenu();QVERIFY(menu);QVERIFY(menu->actions().first()->objectName()=="lockFolderTabs");QVERIFY(menu->actions().first()->isChecked());
        auto *lock=menu->findChild<QAction *>("lockFolderTabs");lock->trigger();QVERIFY(!bar->isLocked());menu->close();
        menu=showMenu();QVERIFY(menu);auto *open=menu->findChild<QAction *>("detachFolderTab");QVERIFY(open&&open->isEnabled());const int original=tabs->count();open->trigger();menu->close();
        auto *host=ChildWindowHost::forOwner(&window);QTRY_COMPARE(host->windowCount(),1);QCOMPARE(tabs->count(),original-1);
        FramelessWindow *child=nullptr;for(auto *candidate:QApplication::topLevelWidgets())if(candidate->property("independentWindowHost").value<QObject *>()==host)child=qobject_cast<FramelessWindow *>(candidate);QVERIFY(child);
        auto *other=WindowFolderTabs::forBrowser(child->findChild<FileBrowser *>());QVERIFY(other);QVERIFY(other->open(files.filePath("Two")));QVERIFY(other->bar()->closeByMiddle());
        menu=showMenu();QVERIFY(menu);auto *cross=menu->findChild<QAction *>("closeTabsByCross");QVERIFY(cross);cross->trigger();QVERIFY(!bar->closeByMiddle());QVERIFY(!other->bar()->closeByMiddle());menu->close();
        menu=showMenu();QVERIFY(menu);auto *middle=menu->findChild<QAction *>("closeTabsByMiddle");QVERIFY(middle);middle->trigger();QVERIFY(bar->closeByMiddle());QVERIFY(other->bar()->closeByMiddle());menu->close();
        child->showTitleSystemMenu(child->titleBar()->mapToGlobal(QPoint(10,10)));QMenu *caption=nullptr;for(auto *item:child->findChildren<QMenu *>("folderTabMenu"))if(item->isVisible())caption=item;QVERIFY(caption);QCOMPARE(caption->actions().first()->objectName(),QString("lockFolderTabs"));
        auto *others=caption->findChild<QAction *>("closeOtherFolderTabs");QVERIFY(others);const auto retained=other->stateAt(other->currentIndex()).directory;others->trigger();QCOMPARE(other->count(),1);QCOMPARE(other->stateAt(0).directory,retained);caption->close();
        const int before=tabs->count();const auto first=bar->tabRect(0).center(),second=bar->tabRect(1).center();
        QTest::mousePress(bar,Qt::MiddleButton,Qt::NoModifier,first);QTest::mouseRelease(bar,Qt::MiddleButton,Qt::NoModifier,second);QCOMPARE(tabs->count(),before);
        QTest::mouseClick(bar,Qt::MiddleButton,Qt::NoModifier,second);QCOMPARE(tabs->count(),before-1);
    }
    void singlePageIndependentWindowMergesWithoutATabStrip(){
        QTemporaryDir files;
        TemplateWindow window;window.resize(1050,700);window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        auto *mainTabs=WindowFolderTabs::forBrowser(window.findChild<FileBrowser *>());
        const int initialCount=mainTabs->count();
        window.setPresentationActive(false);window.hide();
        FileBrowser::State state;
        state.directory=files.path();state.mode=FileBrowser::Mode::Tiles;
        FilesPage::openDirectory(&window,state,{},true);
        auto *host=ChildWindowHost::forOwner(&window);
        FramelessWindow *child=nullptr;
        for(auto *candidate:QApplication::topLevelWidgets())
            if(candidate->property("independentWindowHost").value<QObject *>()==host)
                child=qobject_cast<FramelessWindow *>(candidate);
        QVERIFY(child);
        auto *tabs=WindowFolderTabs::forBrowser(child->findChild<FileBrowser *>());
        QCOMPARE(tabs->count(),1);
        QVERIFY(tabs->bar()->isHidden());
        mergeFromCaption(child);
        QCoreApplication::sendPostedEvents(nullptr,QEvent::DeferredDelete);
        QCOMPARE(host->windowCount(),0);
        QTRY_VERIFY(window.isVisible());
        QCOMPARE(mainTabs->count(),initialCount+1);
        QTRY_COMPARE(mainTabs->stateAt(mainTabs->currentIndex()).directory,files.path());
        QCOMPARE(mainTabs->stateAt(mainTabs->currentIndex()).mode,FileBrowser::Mode::Tiles);
    }
    void independentTabsMergeIndividuallyAndAsOneWindow(){
        QTemporaryDir files;
        for(const auto &name:{"One","Two","Three"})QVERIFY(QDir(files.path()).mkdir(name));
        TemplateWindow window;
        window.resize(1050,700);window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        auto *mainTabs=WindowFolderTabs::forBrowser(window.findChild<FileBrowser *>());
        const int originalCount=mainTabs->count();
        FileBrowser::State state;state.directory=files.filePath("One");
        FilesPage::openDirectory(&window,state,{},true);
        auto *host=ChildWindowHost::forOwner(&window);
        FramelessWindow *child=nullptr;
        for(auto *candidate:QApplication::topLevelWidgets())
            if(candidate->property("independentWindowHost").value<QObject *>()==host)
                child=qobject_cast<FramelessWindow *>(candidate);
        QVERIFY(child);
        auto *childTabs=WindowFolderTabs::forBrowser(child->findChild<FileBrowser *>());
        QVERIFY(childTabs->open(files.filePath("Two")));
        QVERIFY(childTabs->open(files.filePath("Three")));
        QTRY_COMPARE(childTabs->currentIndex(),2);
        child->findChild<FileBrowser *>()->setMode(FileBrowser::Mode::Tree);
        QVERIFY(childTabs->mergeToMain(2));
        QCOMPARE(mainTabs->count(),originalCount+1);
        QCOMPARE(childTabs->count(),2);
        QVERIFY(child->isVisible());
        QTRY_COMPARE(mainTabs->stateAt(mainTabs->currentIndex()).directory,files.filePath("Three"));
        QCOMPARE(mainTabs->stateAt(mainTabs->currentIndex()).mode,FileBrowser::Mode::Tree);
        QVERIFY(!childTabs->mergeToMain(99));
        QCOMPARE(childTabs->count(),2);
        // Exercise the actual tab menu, including a locked tab strip.
        auto *bar=childTabs->bar();bar->setLocked(true);
        const auto point=bar->tabRect(0).center();
        QContextMenuEvent context(QContextMenuEvent::Mouse,point,bar->mapToGlobal(point));
        QApplication::sendEvent(bar,&context);
        AppMenu *menu=nullptr;
        for(auto *candidate:child->findChildren<QMenu *>())if(auto *app=dynamic_cast<AppMenu *>(candidate))menu=app;
        QVERIFY(menu);
        QVERIFY(menu->isVisible());
        auto *merge=menu->findChild<QAction *>("mergeFolderTab");QVERIFY(merge);merge->trigger();menu->close();
        QCOMPARE(childTabs->count(),1);
        QCOMPARE(mainTabs->count(),originalCount+2);
        mergeFromCaption(child);
        QCoreApplication::sendPostedEvents(nullptr,QEvent::DeferredDelete);
        QCOMPARE(host->windowCount(),0);
        QCOMPARE(mainTabs->count(),originalCount+3);
        QVERIFY(window.isVisible());
        FilesPage::openDirectory(&window,state,{},true);
        child=nullptr;
        for(auto *candidate:QApplication::topLevelWidgets())
            if(candidate->property("independentWindowHost").value<QObject *>()==host)
                child=qobject_cast<FramelessWindow *>(candidate);
        QVERIFY(child);
        childTabs=WindowFolderTabs::forBrowser(child->findChild<FileBrowser *>());
        QVERIFY(childTabs->open(files.filePath("Two")));
        QVERIFY(childTabs->mergeToMain());
        QCoreApplication::sendPostedEvents(nullptr,QEvent::DeferredDelete);
        QCOMPARE(mainTabs->count(),originalCount+5);
        QCOMPARE(host->windowCount(),0);
        QCOMPARE(mainTabs->stateAt(originalCount+3).directory,files.filePath("One"));
        QCOMPARE(mainTabs->stateAt(originalCount+4).directory,files.filePath("Two"));
    }
    void tabGlyphsAndCloseShareTheVisibleBodyCenter(){
        const int previousScale=Theme::scalePercent();const bool previousDark=Theme::dark;
        const auto restore=qScopeGuard([&]{Theme::setScalePercent(previousScale);Theme::setDark(previousDark);});
        for(bool dark:{false,true})for(int scale:{85,100,125,150,200}){
            Theme::setDark(dark);Theme::setScalePercent(scale);TitleTabBar tabs;tabs.resize(1000,Theme::chromeHeight());
            const QStringList labels{QStringLiteral("project"),QString::fromUtf16(u"\u5171\u4eab"),QStringLiteral("gyp")};
            tabs.setTabs(labels,0);tabs.show();QVERIFY(QTest::qWaitForWindowExposed(&tabs));movePointer(&tabs,QPoint(-1,-1));
            const auto verifyInk=[&](int index){
                const auto image=tabs.grab().toImage();const qreal ratio=image.devicePixelRatio();
                const auto body=tabs.tabRect(index).adjusted(0,Theme::dp(5),0,-Theme::dp(3));
                const int padding=Theme::dp(index==0?6:8);
                const int left=qCeil((body.left()+padding)*ratio),right=qFloor((body.left()+padding+QFontMetrics(Theme::font(Theme::captionTabFontPixels()),&tabs).horizontalAdvance(labels[index]))*ratio);
                int top=image.height(),bottom=-1;const QColor foreground=Theme::titleTextColor("caption");
                for(int y=qCeil(body.top()*ratio);y<qFloor((body.bottom()+1)*ratio);++y)for(int x=left;x<right;++x){
                    const auto pixel=image.pixelColor(x,y);
                    const auto background=image.pixelColor(qMax(0,left-2),y);
                    const auto distance=[&](QColor color){return qAbs(pixel.red()-color.red())+qAbs(pixel.green()-color.green())+qAbs(pixel.blue()-color.blue());};
                    // Include visible antialiased dots/descenders on both themes,
                    // rather than measuring only almost-opaque foreground pixels.
                    if(distance(foreground)<distance(background)){top=qMin(top,y);bottom=qMax(bottom,y);}
                }
                QVERIFY(bottom>=top);
                const qreal expected=QRectF(body).center().y()*ratio;
                QVERIFY2(qAbs((top+bottom+1)/2.-expected)<=1.5*ratio,qPrintable(QString("scale %1 label %2 ink %3..%4 center %5").arg(scale).arg(index).arg(top).arg(bottom).arg(expected)));
            };
            for(int index=0;index<labels.size();++index)verifyInk(index);
            movePointer(&tabs,tabs.tabRect(1).center());auto *close=tabs.findChild<QAbstractButton *>("folderTabClose");QTRY_VERIFY(close->isVisible());verifyInk(1);
            const auto body=tabs.tabRect(1).adjusted(0,Theme::dp(5),0,-Theme::dp(3));
            QVERIFY(qAbs(QRectF(close->geometry()).center().y()-QRectF(body).center().y())<=.5);
        }
    }
    void inactiveTabHoverUsesTheThemeFillInDayAndNight(){
        const bool previous=Theme::dark;
        const auto restore=qScopeGuard([&]{Theme::setDark(previous);});
        for(bool night:{false,true}){
            Theme::setDark(night);
            TitleTabBar tabs;tabs.resize(500,Theme::chromeHeight());tabs.setTabs({"Current","Other"},0);
            tabs.show();QVERIFY(QTest::qWaitForWindowExposed(&tabs));
            const auto fill=tabs.surfacePath(1,false).boundingRect();
            const QPoint point(qRound(fill.center().x()),qRound(fill.top()+3));
            const auto pixel=[&]{
                const auto image=tabs.grab().toImage();
                const auto dpr=image.devicePixelRatio();
                return image.pixelColor(qRound(point.x()*dpr),qRound(point.y()*dpr));
            };
            movePointer(&tabs,QPoint(0,0));
            const auto before=pixel();
            movePointer(&tabs,tabs.tabRect(1).center());
            const auto after=pixel();
            QCOMPARE(after.rgb(),Theme::captionTabHoverColor().rgb());
            QVERIFY(after.rgb()!=before.rgb());
            if(!night)QCOMPARE(after.rgb(),Theme::buttonHoverColor().rgb());
        }
    }
    void commonHoverRadiusAndActiveInverseCornerRemainConcentric(){
        const int previous=Theme::scalePercent();const auto restore=qScopeGuard([&]{Theme::setScalePercent(previous);});
        for(int scale:{85,100,110,125,150,200}){
            Theme::setScalePercent(scale);TitleTabBar tabs;tabs.resize(1200,Theme::chromeHeight());tabs.setTabs({"Left","Right"},0);
            const auto active=tabs.surfacePath(0,true),hover=tabs.surfacePath(1,false);const qreal radius=Theme::actionRadius(),gap=Theme::dp(3),outer=radius+gap;
            const QPointF center(QRectF(tabs.tabRect(0)).right()+outer,tabs.height()-outer);
            const QRectF cell(tabs.tabRect(1)),fill=hover.boundingRect();
            QCOMPARE(fill.top()-cell.top(),qreal(Theme::dp(5)));
            QCOMPARE(fill.left()-cell.left(),gap);QCOMPARE(cell.right()-fill.right(),gap);QCOMPARE(cell.bottom()-fill.bottom(),gap);
            for(qreal degrees:{200.,210.,225.,240.,250.}){const qreal angle=qDegreesToRadians(degrees);const QPointF direction(qCos(angle),-qSin(angle));
                QVERIFY(hover.contains(center+direction*(radius-.15)));QVERIFY(!hover.contains(center+direction*(radius+.15)));
                QVERIFY(!active.contains(center+direction*(outer-.15)));QVERIFY(active.contains(center+direction*(outer+.15)));
            }
            QStringList labels;for(int index=0;index<17;++index)labels.append(QString(40,QLatin1Char('W')));
            const QFontMetrics metrics(Theme::font(Theme::captionTabFontPixels()),&tabs);const int minimum=metrics.horizontalAdvance(QString(3,QChar(0x5b57)))+2*Theme::dp(8),maximum=metrics.horizontalAdvance(QString(8,QChar(0x5b57)))+2*Theme::dp(8);
            tabs.resize(Theme::chromeButtonSize()+qRound(outer)+Theme::dp(6)+(minimum+maximum)*labels.size()/2,Theme::chromeHeight());tabs.setTabs(labels,0);
            QCOMPARE(tabs.tabRect(labels.size()-1).right()+1+qRound(outer),tabs.width());
        }
    }
    void firstUseHintsTrackVisibleFoldersAndRequireSuccessfulMiddleOpen(){
        QTemporaryDir preferences,files;const auto previous=RuntimePaths::applicationRoot();const auto restore=qScopeGuard([&]{RuntimePaths::initialize(previous,false);});QVERIFY(RuntimePaths::initialize(preferences.path(),false));
        QTemporaryDir documents;QFile document(documents.filePath("Document.txt"));QVERIFY(document.open(QIODevice::WriteOnly));document.close();
        QVERIFY(QDir(files.path()).mkdir("Sparse"));QVERIFY(QDir(files.filePath("Sparse")).mkdir("One"));QVERIFY(QDir(files.filePath("Sparse")).mkdir("Two"));
        for(int index=0;index<30;++index)QVERIFY(QDir(files.path()).mkdir(QString("Folder-%1").arg(index,2,10,QLatin1Char('0'))));
        auto *hints=BrowserHints::instance();QTRY_VERIFY_WITH_TIMEOUT(hints->shouldShow(BrowserHints::Kind::ViewTabs),3500);
        BrowserHints immediate(nullptr,3000);QVERIFY(immediate.shouldShow(BrowserHints::Kind::MenuTabs));
        TemplateWindow window;window.resize(1100,700);window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));auto *browser=window.findChild<FileBrowser *>();QVERIFY(browser->navigate(files.path()));
        for(auto mode:{FileBrowser::Mode::Details,FileBrowser::Mode::Tree,FileBrowser::Mode::Tiles}){
            browser->setMode(mode);QTRY_VERIFY(browser->settleRestoration());QTRY_COMPARE(browser->activeView()->model()->rowCount(browser->activeView()->rootIndex()),31);
            NoticeTip *tip=nullptr;QTRY_VERIFY((tip=browser->findChild<NoticeTip *>("viewFolderTabHint"))&&tip->bubble());const auto anchor=tip->anchorRect();QVERIFY(browser->activeView()->viewport()->rect().contains(anchor));QVERIFY(browser->activeView()->indexAt(anchor.center()).data(FileModel::FolderRole).toBool());
        }
        QVERIFY(browser->navigate(files.filePath("Sparse")));browser->setMode(FileBrowser::Mode::Details);QTRY_VERIFY(browser->settleRestoration());QTRY_COMPARE(browser->activeView()->model()->rowCount(browser->activeView()->rootIndex()),2);
        NoticeTip *tip=nullptr;QTRY_VERIFY((tip=browser->findChild<NoticeTip *>("viewFolderTabHint"))&&tip->bubble());QCOMPARE(tip->bubble()->property("noticePlacement").toInt(),int(AppToolTip::Placement::Below));
        QVERIFY(browser->navigate(documents.path()));QTRY_VERIFY(browser->settleRestoration());QTRY_COMPARE(browser->activeView()->model()->rowCount(browser->activeView()->rootIndex()),1);
        QTRY_VERIFY(!browser->findChild<NoticeTip *>("viewFolderTabHint")||!browser->findChild<NoticeTip *>("viewFolderTabHint")->bubble());QVERIFY(!hints->completed(BrowserHints::Kind::ViewTabs));
        QVERIFY(browser->navigate(files.filePath("Sparse")));QTRY_VERIFY(browser->settleRestoration());QTRY_COMPARE(browser->activeView()->model()->rowCount(browser->activeView()->rootIndex()),2);QTRY_VERIFY((tip=browser->findChild<NoticeTip *>("viewFolderTabHint"))&&tip->bubble());
        emit browser->openInNewTabRequested(QString(32769,QLatin1Char('x')),FileBrowser::TabOrigin::View);QVERIFY(!hints->completed(BrowserHints::Kind::ViewTabs));
        auto *view=browser->activeView();const auto folder=view->model()->index(0,view->property("fileNameColumn").toInt(),view->rootIndex());QVERIFY(folder.data(FileModel::FolderRole).toBool());
        QTest::mouseClick(view->viewport(),Qt::MiddleButton,Qt::NoModifier,view->visualRect(folder).center());QTRY_VERIFY(hints->completed(BrowserHints::Kind::ViewTabs));QVERIFY(!hints->completed(BrowserHints::Kind::MenuTabs));
        auto *tabs=WindowFolderTabs::forBrowser(browser);QCOMPARE(tabs->count(),2);QTRY_VERIFY(!browser->findChild<QObject *>("folderTabHintOwner"));
        QVERIFY(FileBookmarks::instance()->addToGroup({{files.filePath("Sparse"),"Sparse",true}},{}));auto *button=browser->findChild<QAbstractButton *>("browserBookmarksButton");QVERIFY(button);button->click();QMenu *menu=nullptr;QTRY_VERIFY((menu=browser->findChild<QMenu *>("fileBookmarksMenu"))&&menu->isVisible());
        auto *list=menu->findChild<MenuList *>("fileBookmarksList");QVERIFY(list);NoticeTip *menuTip=nullptr;QTRY_VERIFY((menuTip=menu->findChild<NoticeTip *>("menuFolderTabHint"))&&menuTip->bubble());
        QTRY_VERIFY(menu->geometry().contains(menuTip->bubble()->geometry()));
        QModelIndex target;for(int row=0;row<list->model()->rowCount();++row){const auto index=list->model()->index(row,0);if(LocalFiles::pathIdentity(index.data(Qt::UserRole).toMap().value("path").toString())==LocalFiles::pathIdentity(files.filePath("Sparse")))target=index;}
        QVERIFY(target.isValid());list->scrollTo(target);QCoreApplication::processEvents();QTest::mouseClick(list->viewport(),Qt::MiddleButton,Qt::NoModifier,list->visualRect(target).center());
        QTRY_VERIFY(hints->completed(BrowserHints::Kind::MenuTabs));QTRY_COMPARE(tabs->count(),2);QCOMPARE(tabs->currentIndex(),0);QVERIFY(RuntimePaths::settings().value("fileBrowser/viewTabHintCompleted").toBool());QVERIFY(RuntimePaths::settings().value("fileBrowser/menuTabHintCompleted").toBool());
    }
    void unlockedDragFollowsThePointerAndCommitsOnceAfterAnimatedAvoidance(){
        TitleTabBar tabs;tabs.resize(900,Theme::chromeHeight());tabs.setTabs({"A","Longer-folder-name","Pictures"},0);tabs.show();QVERIFY(QTest::qWaitForWindowExposed(&tabs));tabs.setLocked(false);
        const auto first=tabs.tabRect(0),neighbor=tabs.tabRect(1),last=tabs.tabRect(2);QSignalSpy moved(&tabs,&TitleTabBar::tabMoved);
        const auto motion=[&](QPoint point){QMouseEvent event(QEvent::MouseMove,point,tabs.mapToGlobal(point),Qt::NoButton,Qt::LeftButton,Qt::NoModifier);QApplication::sendEvent(&tabs,&event);};
        QTest::mousePress(&tabs,Qt::LeftButton,Qt::NoModifier,first.center());motion(last.center());QCOMPARE(moved.size(),0);QCOMPARE(tabs.tabRect(0).center().x(),last.center().x());
        auto *animation=tabs.findChild<QVariantAnimation *>("titleTabGeometryAnimation");QVERIFY(animation);animation->setCurrentTime(48);QVERIFY(tabs.tabRect(1).left()<neighbor.left());QVERIFY(tabs.tabRect(1).left()>neighbor.left()-first.width());
        motion(first.center());QTRY_COMPARE(tabs.tabRect(1),neighbor);QCOMPARE(moved.size(),0);
        motion(last.center());QTRY_COMPARE(tabs.tabRect(1).left(),neighbor.left()-first.width());QCOMPARE(moved.size(),0);
        QTest::mouseRelease(&tabs,Qt::LeftButton,Qt::NoModifier,last.center());QCOMPARE(moved.size(),1);QCOMPARE(moved.first().at(0).toInt(),0);QCOMPARE(moved.first().at(1).toInt(),2);movePointer(&tabs,QPoint(-10,-10));QTRY_COMPARE(tabs.geometryBytes(),0);
        QTest::mousePress(&tabs,Qt::LeftButton,Qt::NoModifier,first.center());motion(last.center());QEvent cancel(QEvent::WindowDeactivate);QApplication::sendEvent(&tabs,&cancel);QCOMPARE(tabs.geometryBytes(),0);QTest::mouseRelease(&tabs,Qt::LeftButton,Qt::NoModifier,last.center());QCOMPARE(moved.size(),1);movePointer(&tabs,QPoint(-10,-10));QTRY_COMPARE(tabs.geometryBytes(),0);
        tabs.setTabs({"A","B",QString(20,QLatin1Char('W'))},2);const auto narrow=tabs.tabRect(0),wide=tabs.tabRect(2);
        QTest::mousePress(&tabs,Qt::LeftButton,Qt::NoModifier,wide.center());motion(narrow.center());QTRY_COMPARE(tabs.tabRect(0).left(),narrow.left()+wide.width());QCOMPARE(moved.size(),1);
        QTest::mouseRelease(&tabs,Qt::LeftButton,Qt::NoModifier,narrow.center());QCOMPARE(moved.size(),2);QCOMPARE(moved.last().at(0).toInt(),2);QCOMPARE(moved.last().at(1).toInt(),0);
    }
    void activeTabConnectionCoversTheWholePhysicalCardEdge(){
        QWidget window;window.resize(700,180);
        TitleTabBar tabs(&window);tabs.setGeometry(0,1,700,Theme::chromeHeight());
        Surface card(Surface::Kind::Table,&window);card.setGeometry(0,tabs.geometry().bottom()+1,700,120);
        tabs.setTabs({"First","Second"},0);tabs.setConnectionTarget(&card);
        const int center=tabs.tabRect(0).center().x();
        for(const qreal ratio:{1.,1.25,1.5,1.75,2.}){
            QImage image(qCeil(tabs.width()*ratio),qCeil((tabs.height()+3)*ratio),QImage::Format_ARGB32_Premultiplied);
            image.setDevicePixelRatio(ratio);image.fill(Qt::transparent);
            {QPainter painter(&image);painter.translate(0,1);tabs.paintConnection(painter);}
            QCOMPARE(image.pixelColor(qRound(center*ratio),qRound((tabs.height()+1)*ratio)),Theme::surface);
        }
    }
    void activeTabMeetsTheCardAtEveryUiScale(){
        const int previous=Theme::scalePercent();const bool night=Theme::dark;const auto restore=qScopeGuard([&]{Theme::setScalePercent(previous);Theme::setDark(night);});
        QTemporaryDir directory;
        TemplateWindow window;window.setMinimumWidth(1200);window.resize(1200,800);window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));
        auto *tabs=WindowFolderTabs::forBrowser(window.findChild<FileBrowser *>());QVERIFY(tabs->open(directory.path()));
        tabs->activate(0); // Sample an opaque body, not the intentional overflow fade.
        for(bool dark:{false,true})for(int scale=85;scale<=200;++scale){
            Theme::setDark(dark);
            Theme::setScalePercent(scale);QCoreApplication::processEvents();
            auto *bar=tabs->bar();auto *connection=window.findChild<QWidget *>("titleTabSurfaceConnection");QVERIFY(connection);
            const auto image=window.grab().toImage();const qreal ratio=image.devicePixelRatio();
            const QPoint center=bar->mapTo(&window,bar->tabRect(tabs->currentIndex()).center());
            const int edge=qRound(connection->parentWidget()->mapTo(&window,QPoint()).y()*ratio);
            const QColor expected=dark?image.pixelColor(qRound(center.x()*ratio),edge+1):Theme::surface;
            for(int y=edge-2;y<=edge+1;++y)
                {const auto actual=image.pixelColor(qRound(center.x()*ratio),y);const int tolerance=dark?1:0;QVERIFY2(qAbs(actual.red()-expected.red())<=tolerance&&qAbs(actual.green()-expected.green())<=tolerance&&qAbs(actual.blue()-expected.blue())<=tolerance,qPrintable(QString("scale %1 DPR %2 row %3 edge %4 actual %5 expected %6").arg(scale).arg(ratio).arg(y).arg(edge).arg(actual.name()).arg(expected.name())));}
        }
    }
    void fileDragDwellSwitchesTabsAndCancelsOnLeave(){
        TitleTabBar tabs;tabs.resize(700,Theme::chromeHeight());tabs.setTabs({"Source","Destination"},0);
        tabs.show();QVERIFY(QTest::qWaitForWindowExposed(&tabs));
        QSignalSpy changes(&tabs,&TitleTabBar::currentChanged);
        QMimeData files;files.setUrls({QUrl::fromLocalFile(QDir::temp().filePath("example.txt"))});
        const auto point=tabs.tabRect(1).center();
        const auto move=[&]{
            QDragEnterEvent enter(point,Qt::CopyAction,&files,Qt::LeftButton,Qt::NoModifier);
            QApplication::sendEvent(&tabs,&enter);QVERIFY(enter.isAccepted());
            QDragMoveEvent hover(point,Qt::CopyAction,&files,Qt::LeftButton,Qt::NoModifier);
            QApplication::sendEvent(&tabs,&hover);QVERIFY(hover.isAccepted());
        };
        move();QTest::qWait(200);QCOMPARE(changes.size(),0);
        QDragLeaveEvent leave;QApplication::sendEvent(&tabs,&leave);
        QTest::qWait(550);QCOMPARE(changes.size(),0);
        move();QTRY_COMPARE(changes.size(),1);QCOMPARE(changes.first().first().toInt(),1);
        QDropEvent drop(point,Qt::CopyAction,&files,Qt::LeftButton,Qt::NoModifier);
        QApplication::sendEvent(&tabs,&drop);QVERIFY(!drop.isAccepted());
    }
    void fileDragWheelScrollsOverflowingTabsBeforeDrop(){TitleTabBar tabs;tabs.resize(Theme::dp(250),Theme::chromeHeight());QStringList labels;for(int index=0;index<12;++index)labels.append(QString("Folder-%1-long-name").arg(index));tabs.setTabs(labels,0);tabs.show();QVERIFY(QTest::qWaitForWindowExposed(&tabs));QMimeData files;files.setUrls({QUrl::fromLocalFile(QDir::temp().filePath("example.txt"))});const QPoint point=tabs.tabRect(0).center();QDragEnterEvent enter(point,Qt::CopyAction,&files,Qt::LeftButton,Qt::NoModifier);QApplication::sendEvent(&tabs,&enter);QVERIFY(enter.isAccepted());
        const int before=tabs.tabRect(0).left();QWheelEvent wheel(point,tabs.mapToGlobal(point),{},QPoint(0,-120),Qt::LeftButton,Qt::NoModifier,Qt::NoScrollPhase,false);QApplication::sendEvent(&tabs,&wheel);QVERIFY(wheel.isAccepted());QVERIFY(tabs.tabRect(0).left()<before);QDragLeaveEvent leave;QApplication::sendEvent(&tabs,&leave);QVERIFY(!tabs.findChild<QObject *>("sharedExternalDragWheelRoute",Qt::FindDirectChildrenOnly));}
  void externalShiftMoveShowsTheMovedFile(){
    QTemporaryDir temporary; QVERIFY(temporary.isValid()); QDir root(temporary.path());
    QVERIFY(root.mkpath("source")); QVERIFY(root.mkpath("destination"));
    FileBrowser browser; browser.resize(1100,760); browser.show(); QVERIFY(QTest::qWaitForWindowExposed(&browser));
    QVERIFY(browser.navigate(root.filePath("destination"))); auto *local=browser.localFiles();
    QTRY_VERIFY(local->isDirectoryLoaded(root.filePath("destination")));
    int serial=0;
    for(auto mode:{FileBrowser::Mode::Details,FileBrowser::Mode::Tree,FileBrowser::Mode::Tiles}){
      const auto name=QString("move-%1.txt").arg(++serial); const auto source=root.filePath("source/"+name);
      const auto destination=root.filePath("destination/"+name); QFile file(source); QVERIFY(file.open(QIODevice::WriteOnly)); QCOMPARE(file.write("move-fixture"),qint64(12)); file.close();
      browser.setMode(mode); auto *view=browser.activeView(); QCoreApplication::processEvents();
      QMimeData external; external.setUrls({QUrl::fromLocalFile(source)});
      const QPoint point(view->viewport()->width()-20,view->viewport()->height()-20);
      QDragEnterEvent enter(point,Qt::CopyAction|Qt::MoveAction,&external,Qt::LeftButton,Qt::ShiftModifier);
      QApplication::sendEvent(view->viewport(),&enter); QVERIFY(enter.isAccepted());
      QSignalSpy finished(local,&LocalFiles::operationFinished);
      QDropEvent drop(point,Qt::CopyAction|Qt::MoveAction,&external,Qt::LeftButton,Qt::ShiftModifier);
      QApplication::sendEvent(view->viewport(),&drop); QVERIFY(drop.isAccepted());
#ifdef Q_OS_WIN
      QCOMPARE(drop.dropAction(),Qt::TargetMoveAction);
#else
      QCOMPARE(drop.dropAction(),Qt::MoveAction);
#endif
      QTRY_COMPARE_WITH_TIMEOUT(finished.size(),1,15000); QVERIFY2(finished.last()[0].toBool(),qPrintable(finished.last()[1].toString()));
      QVERIFY(!QFileInfo::exists(source)); QVERIFY(QFileInfo::exists(destination));
      QTRY_VERIFY(local->index(destination).isValid());
      auto *proxy=qobject_cast<QSortFilterProxyModel *>(view->model()); QVERIFY(proxy);
      QVERIFY(proxy->mapFromSource(local->index(destination)).isValid());
    }
  }
    void externalMoveReachesThePlatformWithTargetOwnership(){
        QTemporaryDir files;QVERIFY(QDir(files.path()).mkdir("destination"));
        const auto source=files.filePath("source.txt"),destination=files.filePath("destination/source.txt");
        QFile file(source);QVERIFY(file.open(QIODevice::WriteOnly));QCOMPARE(file.write("platform"),qint64(8));file.close();
        FileBrowser browser;browser.resize(900,600);browser.show();QVERIFY(QTest::qWaitForWindowExposed(&browser));
        QVERIFY(browser.navigate(files.filePath("destination")));QTRY_VERIFY(browser.settleRestoration());
        auto *view=browser.activeView();const auto point=view->viewport()->mapTo(&browser,view->viewport()->rect().center());
        QMimeData payload;payload.setUrls({QUrl::fromLocalFile(source)});
        const auto allowed=Qt::CopyAction|Qt::MoveAction;
        const auto nativePoint=QHighDpi::toNativeLocalPosition(point,browser.windowHandle());
        const auto enter=QWindowSystemInterface::handleDrag(browser.windowHandle(),&payload,nativePoint,allowed,Qt::LeftButton,Qt::ShiftModifier);
        QVERIFY(enter.isAccepted());
        const auto drop=QWindowSystemInterface::handleDrop(browser.windowHandle(),&payload,nativePoint,allowed,Qt::LeftButton,Qt::ShiftModifier);
        QVERIFY(drop.isAccepted());
#ifdef Q_OS_WIN
        QCOMPARE(drop.acceptedAction(),Qt::TargetMoveAction);
#else
        QCOMPARE(drop.acceptedAction(),Qt::MoveAction);
#endif
        QTRY_VERIFY_WITH_TIMEOUT(QFileInfo::exists(destination),15000);QVERIFY(!QFileInfo::exists(source));
    }
    void crossWindowFileDragCanEnterDirectlyOnATab_data(){
        QTest::addColumn<bool>("move");QTest::addColumn<bool>("enterGap");QTest::addColumn<bool>("releaseGap");QTest::addColumn<bool>("interiorGap");
        for(bool move:{false,true})for(bool gap:{false,true})QTest::newRow(qPrintable(QString("%1-%2").arg(move?"move":"copy").arg(gap?"gap":"direct")))<<move<<gap<<false<<false;
        QTest::newRow("gap-release")<<false<<true<<true<<false;
        QTest::newRow("gap-interior")<<false<<true<<false<<true;
    }
    void crossWindowFileDragCanEnterDirectlyOnATab(){
        QFETCH(bool,move);QFETCH(bool,enterGap);QFETCH(bool,releaseGap);QFETCH(bool,interiorGap);
        QTemporaryDir files;QDir root(files.path());QVERIFY(root.mkdir("Source"));QVERIFY(root.mkdir("Destination"));
        const auto source=root.filePath("Source/item.txt"),destination=root.filePath("Destination");QFile item(source);QVERIFY(item.open(QIODevice::WriteOnly));item.write("content");item.close();
        TemplateWindow from,to;from.show();to.show();QVERIFY(QTest::qWaitForWindowExposed(&from));QVERIFY(QTest::qWaitForWindowExposed(&to));
        auto *sourceBrowser=from.findChild<FileBrowser *>();auto *targetBrowser=to.findChild<FileBrowser *>();QVERIFY(sourceBrowser&&targetBrowser);
        QVERIFY(sourceBrowser->navigate(root.filePath("Source")));QVERIFY(targetBrowser->navigate(destination));
        QTRY_VERIFY(sourceBrowser->localFiles()->index(source).isValid());QTRY_VERIFY(targetBrowser->settleRestoration());
        auto *tabs=WindowFolderTabs::forBrowser(targetBrowser);QVERIFY(tabs);QVERIFY(tabs->open(files.path()));QTRY_COMPARE(tabs->currentIndex(),1);auto *bar=tabs->bar();QVERIFY(bar&&bar->isVisible());
        std::unique_ptr<QMimeData> data(sourceBrowser->localFiles()->mimeData({sourceBrowser->localFiles()->index(source)}));QVERIFY(data&&data->hasUrls());
        const auto point=bar->mapTo(&to,bar->tabRect(0).center());const auto actions=Qt::CopyAction|Qt::MoveAction|Qt::LinkAction;
        const auto modifiers=move?Qt::ShiftModifier:Qt::ControlModifier;
        class DragEvents final:public QObject {public:QStringList received;bool eventFilter(QObject *object,QEvent *event)override{
            if(event->type()==QEvent::DragEnter||event->type()==QEvent::DragMove||event->type()==QEvent::DragLeave)
                received.append(QString::number(int(event->type()))+':'+object->objectName());return false;}} events;
        bar->installEventFilter(&events);
        auto *sourceView=sourceBrowser->activeView();QVERIFY(sourceView);QTRY_VERIFY(sourceView->model()->rowCount(sourceView->rootIndex())>0);
        const auto row=sourceView->model()->index(0,sourceView->property("fileNameColumn").toInt(),sourceView->rootIndex());const auto sourcePoint=sourceView->viewport()->mapTo(&from,sourceView->visualRect(row).center());
        QWindowSystemInterface::handleDrag(from.windowHandle(),data.get(),QHighDpi::toNativeLocalPosition(sourcePoint,from.windowHandle()),actions,Qt::LeftButton,modifiers);
        QWindowSystemInterface::handleDrag(from.windowHandle(),nullptr,QPoint(),Qt::IgnoreAction,Qt::NoButton,Qt::NoModifier);
        if(enterGap){QPoint gap(-1,-1);
            for(int x=interiorGap?4:0;x<bar->width();++x){const QPoint candidate(x,bar->height()/2);
                if(!bar->tabRect(0).contains(candidate)&&!bar->tabRect(1).contains(candidate)&&!bar->childAt(candidate)&&to.childAt(bar->mapTo(&to,candidate))==bar){gap=candidate;break;}}
            QVERIFY2(gap.x()>=0,"Target tab strip needs a bare gap for initial drag entry");
            const auto gapPoint=bar->mapTo(&to,gap);
            const auto initial=QWindowSystemInterface::handleDrag(to.windowHandle(),data.get(),QHighDpi::toNativeLocalPosition(gapPoint,to.windowHandle()),actions,Qt::LeftButton,modifiers);
            if(!initial.isAccepted()){
                QDragEnterEvent direct(gap,actions,data.get(),Qt::LeftButton,modifiers);QApplication::sendEvent(bar,&direct);
                qInfo()<<"tab-gap-drag-diagnostic"<<"bar"<<bar->geometry()<<"gap"<<gap<<"window-point"<<gapPoint
                       <<"window-hit"<<to.childAt(gapPoint)<<"received"<<events.received<<"direct-accepted"<<direct.isAccepted()<<"direct-action"<<direct.dropAction();
            }
            QVERIFY2(initial.isAccepted(),"A file drag entering the tab strip gap must keep receiving drag movement");
            const auto withinGap=QWindowSystemInterface::handleDrag(to.windowHandle(),data.get(),QHighDpi::toNativeLocalPosition(gapPoint+QPoint(0,1),to.windowHandle()),actions,Qt::LeftButton,modifiers);
            QVERIFY2(withinGap.isAccepted(),"A file drag moving within the tab strip gap must keep receiving drag movement");
            if(releaseGap){
                const auto drop=QWindowSystemInterface::handleDrop(to.windowHandle(),data.get(),QHighDpi::toNativeLocalPosition(gapPoint,to.windowHandle()),actions,Qt::LeftButton,modifiers);
                QVERIFY(!drop.isAccepted());QVERIFY(QFileInfo::exists(source));QVERIFY(!QFileInfo::exists(QDir(destination).filePath("item.txt")));return;
            }
        }
        const auto nativePoint=QHighDpi::toNativeLocalPosition(point,to.windowHandle());
        const auto enter=QWindowSystemInterface::handleDrag(to.windowHandle(),data.get(),nativePoint,actions,Qt::LeftButton,modifiers);
        QVERIFY2(enter.isAccepted(),"Initial cross-window drag directly onto the tab was rejected");
        const auto drop=QWindowSystemInterface::handleDrop(to.windowHandle(),data.get(),nativePoint,actions,Qt::LeftButton,modifiers);QVERIFY(drop.isAccepted());
        QTRY_VERIFY_WITH_TIMEOUT(QFileInfo::exists(QDir(destination).filePath("item.txt")),15000);QCOMPARE(QFileInfo::exists(source),!move);
    }
    void nativeQuickTabDragFixture(){runNativeQuickTabDragFixture();}
    void fileDragEnteringSourceTabKeepsRoute_data(){
        QTest::addColumn<bool>("hasTarget");QTest::addColumn<bool>("releaseOnSource");
        QTest::newRow("cross-window-to-other-tab")<<true<<false;
        QTest::newRow("source-drop-rejected")<<true<<true;
        QTest::newRow("no-valid-target")<<false<<true;
    }
    void fileDragEnteringSourceTabKeepsRoute(){
        QFETCH(bool,hasTarget);QFETCH(bool,releaseOnSource);
        QTemporaryDir files;QDir root(files.path());QVERIFY(root.mkdir("Source"));QVERIFY(root.mkdir("Destination"));QVERIFY(root.mkpath("Source/child"));
        const auto source=hasTarget?root.filePath("Source/item.txt"):root.filePath("Source"),destination=root.filePath("Destination");
        if(hasTarget){QFile item(source);QVERIFY(item.open(QIODevice::WriteOnly));item.write("content");item.close();}
        TemplateWindow from,to;from.show();to.show();QVERIFY(QTest::qWaitForWindowExposed(&from));QVERIFY(QTest::qWaitForWindowExposed(&to));
        auto *sourceBrowser=from.findChild<FileBrowser *>(),*targetBrowser=to.findChild<FileBrowser *>();QVERIFY(sourceBrowser&&targetBrowser);
        QVERIFY(sourceBrowser->navigate(hasTarget?root.filePath("Source"):files.path()));QVERIFY(targetBrowser->navigate(root.filePath("Source")));
        QTRY_COMPARE_WITH_TIMEOUT(LocalFiles::pathIdentity(targetBrowser->directory()),LocalFiles::pathIdentity(root.filePath("Source")),10000);
        QTRY_VERIFY(sourceBrowser->localFiles()->index(source).isValid());QTRY_VERIFY(targetBrowser->settleRestoration());
        auto *tabs=WindowFolderTabs::forBrowser(targetBrowser);QVERIFY(tabs);
        QVERIFY(tabs->open(hasTarget?destination:root.filePath("Source/child")));QTRY_COMPARE(tabs->currentIndex(),1);tabs->activate(0);QTRY_COMPARE(tabs->currentIndex(),0);
        auto *bar=tabs->bar();QVERIFY(bar&&bar->isVisible());std::unique_ptr<QMimeData> data(sourceBrowser->localFiles()->mimeData({sourceBrowser->localFiles()->index(source)}));QVERIFY(data&&data->hasUrls());
        const auto native=[&](int index){return QHighDpi::toNativeLocalPosition(bar->mapTo(&to,bar->tabRect(index).center()),to.windowHandle());};
        auto *sourceView=sourceBrowser->activeView();QVERIFY(sourceView);QTRY_VERIFY(sourceView->model()->rowCount(sourceView->rootIndex())>0);
        const auto sourceRow=sourceView->model()->index(0,sourceView->property("fileNameColumn").toInt(),sourceView->rootIndex());
        const auto sourcePoint=sourceView->viewport()->mapTo(&from,sourceView->visualRect(sourceRow).center());
        QWindowSystemInterface::handleDrag(from.windowHandle(),data.get(),QHighDpi::toNativeLocalPosition(sourcePoint,from.windowHandle()),Qt::MoveAction,Qt::LeftButton,Qt::NoModifier);
        QWindowSystemInterface::handleDrag(from.windowHandle(),nullptr,QPoint(),Qt::IgnoreAction,Qt::NoButton,Qt::NoModifier);
        const auto enter=QWindowSystemInterface::handleDrag(to.windowHandle(),data.get(),native(0),Qt::MoveAction,Qt::LeftButton,Qt::NoModifier);
        if(!enter.isAccepted()&&hasTarget){QDragEnterEvent direct(bar->tabRect(0).center(),Qt::MoveAction,data.get(),Qt::LeftButton,Qt::NoModifier);QApplication::sendEvent(bar,&direct);
            qInfo()<<"source-tab-drag-diagnostic"<<"hit"<<to.childAt(bar->mapTo(&to,bar->tabRect(0).center()))<<"bar"<<bar<<"direct"<<direct.isAccepted()<<"tabs"<<tabs->stateAt(0).directory<<tabs->stateAt(1).directory;}
        QCOMPARE(enter.isAccepted(),hasTarget);
        if(!hasTarget){QWindowSystemInterface::handleDrag(to.windowHandle(),nullptr,QPoint(),Qt::IgnoreAction,Qt::NoButton,Qt::NoModifier);return;}
        QCOMPARE(enter.acceptedAction(),Qt::IgnoreAction);
        auto *preview=to.findChild<QWidget *>("fileTransferPreview");QVERIFY(preview&&preview->isVisible());auto *label=preview->findChild<QLabel *>();QVERIFY(label);const auto forbidden=label->text();
        if(!releaseOnSource){const auto move=QWindowSystemInterface::handleDrag(to.windowHandle(),data.get(),native(1),Qt::MoveAction,Qt::LeftButton,Qt::NoModifier);QVERIFY(move.isAccepted());QCOMPARE(move.acceptedAction(),Qt::MoveAction);QVERIFY(label->text()!=forbidden);QVERIFY(label->text().contains("Destination"));}
        const auto drop=QWindowSystemInterface::handleDrop(to.windowHandle(),data.get(),native(releaseOnSource?0:1),Qt::MoveAction,Qt::LeftButton,Qt::NoModifier);
        QCOMPARE(drop.isAccepted(),!releaseOnSource);
        if(releaseOnSource){QVERIFY(QFileInfo::exists(source));QVERIFY(!QFileInfo::exists(QDir(destination).filePath("item.txt")));}
        else{QTRY_VERIFY_WITH_TIMEOUT(QFileInfo::exists(QDir(destination).filePath("item.txt")),15000);QVERIFY(!QFileInfo::exists(source));}
    }
    void droppingFilesDirectlyOnATab_data(){
        QTest::addColumn<bool>("copy");QTest::addColumn<bool>("waitForActivation");
        for(bool copy:{false,true})for(bool wait:{false,true})QTest::newRow(qPrintable(QString("%1-%2").arg(copy).arg(wait)))<<copy<<wait;
    }
    void droppingFilesDirectlyOnATab(){
        QFETCH(bool,copy);QFETCH(bool,waitForActivation);QTemporaryDir files;QDir root(files.path());QVERIFY(root.mkdir("Destination"));
        const auto source=root.filePath("payload.txt"),destination=root.filePath("Destination");QFile file(source);QVERIFY(file.open(QIODevice::WriteOnly));QCOMPARE(file.write("content"),7);file.close();
        TemplateWindow window;window.resize(1000,650);window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));auto *browser=window.findChild<FileBrowser *>();QVERIFY(browser->navigate(files.path()));QTRY_VERIFY(browser->settleRestoration());
        auto *tabs=WindowFolderTabs::forBrowser(browser);QVERIFY(tabs->open(destination));QTRY_COMPARE(tabs->currentIndex(),1);tabs->activate(0);QTRY_COMPARE(tabs->currentIndex(),0);
        QMimeData data;data.setUrls({QUrl::fromLocalFile(source)});const auto action=copy?Qt::CopyAction:Qt::MoveAction;const auto modifiers=copy?Qt::ControlModifier:Qt::NoModifier;auto *bar=tabs->bar();const auto point=bar->tabRect(1).center();
        QDragEnterEvent enter(point,action,&data,Qt::LeftButton,modifiers);QApplication::sendEvent(bar,&enter);QVERIFY(enter.isAccepted());
        auto *preview=window.findChild<QWidget *>("fileTransferPreview");QVERIFY(preview);QVERIFY(preview->isVisible());
        auto *label=preview->findChild<QLabel *>();QVERIFY(label);QVERIFY(label->text().contains("Destination"));
        if(waitForActivation)QTRY_COMPARE(tabs->currentIndex(),1);
        QDropEvent drop(point,action,&data,Qt::LeftButton,modifiers);QApplication::sendEvent(bar,&drop);QVERIFY(drop.isAccepted());
#ifdef Q_OS_WIN
        QCOMPARE(drop.dropAction(),copy?Qt::CopyAction:Qt::TargetMoveAction);
#else
        QCOMPARE(drop.dropAction(),action);
#endif
        QVERIFY(!window.findChild<QWidget *>("fileTransferPreview"));
        QTRY_VERIFY_WITH_TIMEOUT(QFileInfo::exists(QDir(destination).filePath("payload.txt")),15000);QCOMPARE(QFileInfo::exists(source),copy);
#ifdef Q_OS_WIN
        if(!waitForActivation)tabs->activate(1);
        QTRY_COMPARE(tabs->currentIndex(),1);
        QTRY_VERIFY(browser->activeView()->property("itemAttentionOwner").value<QObject *>());
#endif
    }
    void crossVolumeDirectoryDropOnTabReportsSuccess(){
#ifndef Q_OS_WIN
        QSKIP("Windows cross-volume Shell move");
#else
        const auto parent=qEnvironmentVariable("FRAME_NATIVE_CROSS_VOLUME_ROOT");
        if(parent.isEmpty())QSKIP("Explicit cross-volume fixture parent required");
        QTemporaryDir source,destination(QDir(parent).filePath(".crf-owned-tab-XXXXXX"));
        QVERIFY(source.isValid()&&destination.isValid());const auto folder=source.filePath("tree");
        QVERIFY(QDir().mkpath(folder+"/child"));
        for(int i=0;i<200;++i){QFile file(folder+"/child/"+QString::number(i));QVERIFY(file.open(QIODevice::WriteOnly));QCOMPARE(file.write("owned"),qint64(5));}
        TemplateWindow window;window.resize(1000,650);window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));
        auto *browser=window.findChild<FileBrowser *>();QVERIFY(browser);QVERIFY(browser->navigate(source.path()));QTRY_VERIFY(browser->settleRestoration());
        auto *tabs=WindowFolderTabs::forBrowser(browser);QVERIFY(tabs);QVERIFY(tabs->open(destination.path()));QTRY_COMPARE(tabs->currentIndex(),1);
        tabs->activate(0);QTRY_COMPARE(tabs->currentIndex(),0);auto *bar=tabs->bar();const auto point=bar->tabRect(1).center();
        QMimeData data;data.setUrls({QUrl::fromLocalFile(folder)});QSignalSpy finished(browser->localFiles(),&LocalFiles::operationFinished);
        QDragEnterEvent enter(point,Qt::MoveAction,&data,Qt::LeftButton,Qt::NoModifier);QApplication::sendEvent(bar,&enter);QVERIFY(enter.isAccepted());
        QDropEvent drop(point,Qt::MoveAction,&data,Qt::LeftButton,Qt::NoModifier);QApplication::sendEvent(bar,&drop);QVERIFY(drop.isAccepted());QCOMPARE(drop.dropAction(),Qt::TargetMoveAction);
        QTRY_COMPARE_WITH_TIMEOUT(finished.size(),1,30000);QVERIFY2(finished.last()[0].toBool(),qPrintable(finished.last()[1].toString()));
        QVERIFY(!QFileInfo::exists(folder));for(int i=0;i<200;++i){QFile file(destination.filePath("tree/child/"+QString::number(i)));QVERIFY(file.open(QIODevice::ReadOnly));QCOMPARE(file.readAll(),QByteArray("owned"));}
#endif
    }
    void deletingFolderInvalidatesParentTabSnapshot(){
        QTemporaryDir files;QDir root(files.path());QVERIFY(root.mkdir("Target"));QVERIFY(root.mkpath("Target/Child"));
        QFile nested(root.filePath("Target/Child/inside.txt"));QVERIFY(nested.open(QIODevice::WriteOnly));nested.close();
        const auto target=root.filePath("Target");TemplateWindow window;window.resize(1000,650);window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));
        auto *browser=window.findChild<FileBrowser *>();QVERIFY(browser->navigate(files.path()));QTRY_VERIFY(browser->settleRestoration());
        QAbstractItemModelTester modelTester(browser->localFiles(),QAbstractItemModelTester::FailureReportingMode::QtTest);modelTester.setUseFetchMore(false);
        auto *tabs=WindowFolderTabs::forBrowser(browser);QVERIFY(tabs->open(target));QTRY_COMPARE(tabs->currentIndex(),1);
        FileTree *tree=nullptr;QTRY_VERIFY((tree=qobject_cast<FileTree *>(browser->activeView())));QTRY_COMPARE(tree->model()->rowCount(tree->rootIndex()),1);
        const auto child=tree->model()->index(0,0,tree->rootIndex());tree->setExpanded(child,true);QTRY_VERIFY(browser->localFiles()->isDirectoryLoaded(root.filePath("Target/Child")));
        tabs->activate(0);QTRY_COMPARE(tabs->currentIndex(),0);QSignalSpy completed(browser->localFiles(),&LocalFiles::operationFinished);
        const auto token=tabs->stateAt(1).tabCacheToken;QVERIFY(!token.isEmpty());QTRY_VERIFY(FolderTabCache::idle());LocalFileSnapshot::Rows snapshot;QVERIFY(readTabSnapshot(token,target,&snapshot));
        const auto savedChild=snapshot->paths.constFind(LocalFiles::pathIdentity(root.filePath("Target/Child")));QVERIFY(savedChild!=snapshot->paths.cend());QVERIFY(snapshot->rows.at(*savedChild).childrenComplete);
        QVERIFY(LocalFileSnapshot::completeForPresentation(snapshot,target,{root.filePath("Target/Child")}));auto incomplete=std::make_shared<LocalFileRows>(*snapshot);incomplete->rows[*savedChild].childrenComplete=false;
        QVERIFY(!LocalFileSnapshot::completeForPresentation(incomplete,target,{root.filePath("Target/Child")}));
        browser->localFiles()->removePermanently({target});QTRY_VERIFY_WITH_TIMEOUT(!completed.isEmpty(),15000);QVERIFY(completed.last().at(0).toBool());
        QVERIFY(tabs->stateAt(1).expanded.contains(root.filePath("Target/Child")));
        QStringList removed;connect(browser->localFiles(),&QAbstractItemModel::rowsAboutToBeRemoved,&window,[&](const QModelIndex &parent,int first,int last){for(int row=first;row<=last;++row)removed.append(browser->localFiles()->filePath(browser->localFiles()->index(row,0,parent)));});
        QSignalSpy failures(browser->localFiles(),&FileDirectoryModel::directoryReadFailed);
        tabs->activate(1);QTRY_COMPARE(tabs->currentIndex(),1);QTRY_VERIFY(!failures.isEmpty());QTest::qWait(300);
        QStringList failedPaths;for(const auto &failure:failures)failedPaths.append(failure.at(0).toString());QVERIFY2(failures.size()==1,qPrintable(failedPaths.join(" | ")));
        tree=qobject_cast<FileTree *>(browser->activeView());QVERIFY(tree);
        QVERIFY2(tree->rootIndex().isValid(),qPrintable(QString("directory=%1 source=%2 loaded=%3 expanded=%4 removed=%5").arg(browser->directory()).arg(browser->localFiles()->index(target).isValid()).arg(browser->localFiles()->isDirectoryLoaded(target)).arg(browser->state().expanded.size()).arg(removed.join(" | "))));
        QCOMPARE(tree->model()->rowCount(tree->rootIndex()),1);
        const auto retainedChild=tree->model()->index(0,0,tree->rootIndex());QVERIFY(tree->isExpanded(retainedChild));QCOMPARE(tree->model()->rowCount(retainedChild),1);
        QVERIFY(browser->localFiles()->hasDirectoryLoadError(target));
        tabs->activate(0);QTRY_COMPARE(tabs->currentIndex(),0);
        tree=qobject_cast<FileTree *>(browser->activeView());QVERIFY(tree);
        QTRY_VERIFY(!browser->localFiles()->index(target).isValid()||!browser->localFiles()->entryVisible(browser->localFiles()->index(target)));
        QTRY_VERIFY(FolderTabCache::idle());
        browser->localFiles()->reloadDirectory(root.path(),false);
        QTRY_VERIFY(!browser->localFiles()->index(target).isValid());
    }
    void windowsDirectoryReceiptKeepsFilesystemCase(){
#ifdef Q_OS_WIN
        QTemporaryDir files;QVERIFY(files.isValid());
        QDir root(files.path());QVERIFY(root.mkpath("UPPER/NestedCase"));
        const auto receipt=FileDirectorySnapshot::read(root.filePath("upper/nestedcase"));
        QVERIFY(receipt.value("ok").toBool());
        QVERIFY(receipt.value("path").toString().endsWith("/UPPER/NestedCase"));
#endif
    }
    void folderTabDragPreservesOriginAndUsesDestinationDrop_data(){
        QTest::addColumn<int>("mode");
        QTest::addColumn<int>("action");
        for(int mode=0;mode<3;++mode)for(const auto action:{Qt::CopyAction,Qt::MoveAction})
            QTest::newRow(qPrintable(QString("mode-%1-action-%2").arg(mode).arg(int(action))))<<mode<<int(action);
    }
    void folderTabDragPreservesOriginAndUsesDestinationDrop(){
        QFETCH(int,mode);QFETCH(int,action);
        const auto operation=Qt::DropAction(action);
        const auto modifiers=operation==Qt::CopyAction?Qt::ControlModifier:Qt::NoModifier;
        QTemporaryDir files;QVERIFY(files.isValid());
        QDir root(files.path());QVERIFY(root.mkdir("Destination"));
        const auto destination=root.filePath("Destination"),source=root.filePath("payload.txt");
        QFile item(source);QVERIFY(item.open(QIODevice::WriteOnly));QCOMPARE(item.write("test"),4);item.close();
        TemplateWindow window;window.resize(1100,700);window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));
        auto *browser=window.findChild<FileBrowser *>();QVERIFY(browser&&browser->navigate(files.path()));
        browser->setMode(FileBrowser::Mode(mode));
        QTRY_COMPARE(browser->activeView()->rootIndex().data(FileModel::PathRole).toString(),files.path());
        auto *tabs=WindowFolderTabs::forBrowser(browser);QVERIFY(tabs->open(destination));
        QTRY_COMPARE(browser->activeView()->rootIndex().data(FileModel::PathRole).toString(),destination);
        QTest::mouseClick(tabs->bar(),Qt::LeftButton,Qt::NoModifier,tabs->bar()->tabRect(0).center());
        QTRY_COMPARE(browser->activeView()->rootIndex().data(FileModel::PathRole).toString(),files.path());
        const QPointer<QAbstractItemView> origin=browser->activeView();
        class RetiringDirectoryProbe final:public QObject {
        public:
            std::function<void()> ready;
            bool fired=false;
            bool eventFilter(QObject *,QEvent *event)override{
                if(event->type()==QEvent::Hide&&!fired){fired=true;if(ready)ready();}
                return false;
            }
        } retiring;
        const QPointer<FileViewFilter> projection=qobject_cast<FileViewFilter *>(origin->model());
        const QPointer<QObject> subscriptions=origin->findChild<QObject *>("fileBrowserViewSubscriptions");QVERIFY(subscriptions);
        retiring.ready=[&]{
            QVERIFY(subscriptions.isNull());
            if(projection)QVERIFY(QMetaObject::invokeMethod(projection,"directoryReady",Qt::DirectConnection,Q_ARG(QString,destination)));
        };
        origin->installEventFilter(&retiring);
        QMimeData payload;payload.setUrls({QUrl::fromLocalFile(source)});
        FileDragSource::runNativeDrag(origin,[&]{
            auto *bar=tabs->bar();
            const auto target=bar->tabRect(1).center();
            QDragEnterEvent enter(target,operation,&payload,Qt::LeftButton,modifiers);
            QApplication::sendEvent(bar,&enter);QVERIFY(enter.isAccepted());
            QTRY_COMPARE(browser->activeView()->rootIndex().data(FileModel::PathRole).toString(),destination);
            QVERIFY(origin&&origin!=browser->activeView()&&!origin->isVisible());
            QCOMPARE(browser->findChildren<QObject *>("fileBrowserViewSubscriptions").size(),1);
            auto *viewport=browser->activeView()->viewport();const auto point=viewport->rect().center();
            QDragEnterEvent destinationEnter(point,operation,&payload,Qt::LeftButton,modifiers);
            QApplication::sendEvent(viewport,&destinationEnter);QVERIFY(destinationEnter.isAccepted());
            QDropEvent drop(point,operation,&payload,Qt::LeftButton,modifiers);
            QApplication::sendEvent(viewport,&drop);QVERIFY(drop.isAccepted());
        });
        QTRY_VERIFY(origin.isNull());
        QTRY_VERIFY(QFileInfo::exists(QDir(destination).filePath("payload.txt")));
        QTRY_COMPARE(QFileInfo::exists(source),operation==Qt::CopyAction);
    }
    void widthLimitMeasuresFourToEightChineseGlyphsWhenSpacePermits(){
        TitleTabBar tabs;tabs.resize(1200,Theme::chromeHeight());
        tabs.setTabs({QString(12,QChar(0x5b57)),QString(40,QLatin1Char('W')),"abcdefgh"},0);
        const QFontMetrics metrics(Theme::font(Theme::captionTabFontPixels()),&tabs);const int maximum=metrics.horizontalAdvance(QString(8,QChar(0x5b57)));
        QCOMPARE(tabs.tabRect(0).width(),maximum+2*Theme::dp(8));QCOMPARE(tabs.tabRect(1).width(),maximum+2*Theme::dp(8));
        const int textWidth=tabs.tabRect(2).width()-2*Theme::dp(8);
        QVERIFY(textWidth>=metrics.horizontalAdvance("abcdefgh"));QCOMPARE(metrics.elidedText("abcdefgh",Qt::ElideRight,textWidth),QString("abcdefgh"));
        tabs.setTabs({"A","B"},0);QCOMPARE(tabs.tabRect(0).width(),metrics.horizontalAdvance(QString(4,QChar(0x5b57)))+2*Theme::dp(8));
    }
    void closeFitsAfterACompleteShortChineseLabel(){
        TitleTabBar tabs;tabs.resize(700,Theme::chromeHeight());const auto title=QString::fromUtf16(u"\u8d44\u6599");tabs.setTabs({title,"Other"},0);tabs.show();QVERIFY(QTest::qWaitForWindowExposed(&tabs));
        const auto rect=tabs.tabRect(0);const QFontMetrics metrics(Theme::font(Theme::captionTabFontPixels()),&tabs);const int start=rect.left()+Theme::dp(6),end=start+metrics.horizontalAdvance(title);
        const auto idle=tabs.grab().toImage();movePointer(&tabs,QPoint(start+1,rect.center().y()));auto *close=tabs.findChild<QAbstractButton *>("folderTabClose");QTRY_VERIFY(close&&close->isVisible());
        QCOMPARE(tabs.tabRect(0),rect);
        QCOMPARE(rect.right()-close->geometry().right(),Theme::dp(3));
        QVERIFY(close->x()>end);
        QVERIFY(rect.contains(close->geometry()));
        const auto hovered=tabs.grab().toImage();const qreal dpr=idle.devicePixelRatio();const QRect label(qRound(start*dpr),qRound((rect.center().y()-Theme::dp(8))*dpr),qRound((end-start)*dpr),qRound(Theme::dp(16)*dpr));QCOMPARE(idle.copy(label),hovered.copy(label));
        tabs.setTabs({title,"PSH"},0);
        const auto inactive=tabs.tabRect(1);
        movePointer(&tabs,inactive.center());QTRY_VERIFY(close->isVisible());
        const int textEnd=inactive.left()+Theme::dp(8)+metrics.horizontalAdvance("PSH");
        QCOMPARE(inactive.right()-Theme::dp(3)-close->geometry().right(),Theme::dp(3));
        QVERIFY(close->x()>textEnd);
    }
    void dayTabCloseHasAVisibleHoverState(){
        const bool dark=Theme::dark;const auto restore=qScopeGuard([&]{Theme::setDark(dark);});Theme::setDark(false);
        TitleTabBar tabs;tabs.resize(700,Theme::chromeHeight());tabs.setTabs({"Current","Other"},0);tabs.show();QVERIFY(QTest::qWaitForWindowExposed(&tabs));
        movePointer(&tabs,tabs.tabRect(0).center());auto *close=tabs.findChild<QAbstractButton *>("folderTabClose");QTRY_VERIFY(close&&close->isVisible());
        movePointer(close,close->rect().center());const auto hovered=close->grab().toImage();
        movePointer(&tabs,tabs.tabRect(1).center());QTRY_VERIFY(close->isVisible());const auto ordinary=close->grab().toImage();
        QVERIFY(hovered!=ordinary);
    }
    void visibleWindowsDriveSpellingIsStableBeforeFolderLoading(){
#ifdef Q_OS_WIN
        QCOMPARE(FileLocations::localAddress("c:/",{}),QString("C:/"));
        QCOMPARE(FileLocations::browserLocation("c:/").directory,QString("C:/"));
        QCOMPARE(FileLocations::browserLocation("C:/").directory,QString("C:/"));
        QTemporaryDir directory;QVERIFY(directory.isValid());
        FileBrowser browser;auto restored=browser.state();const auto lower=directory.path().toLower();
        restored.directory=lower;restored.expanded={lower};restored.history={{lower,{lower+"/entry"},{}}};restored.historyIndex=0;
        browser.restoreState(restored);
        QCOMPARE(browser.state().directory,FileLocations::localAddress(lower,{}));
        QVERIFY(browser.state().expanded.contains(FileLocations::localAddress(lower,{})));
        QCOMPARE(browser.state().history.first().directory,FileLocations::localAddress(lower,{}));
#endif
    }
    void nativeDirectoryReceiptCorrectsCachedTabPathSpelling(){
#ifdef Q_OS_WIN
        class ReceiptModel final:public FileDirectoryModel {
        public:
            bool publish(const QString &path,const QVariantMap &receipt){return applyDirectory(path,receipt);}
        private:
            void requestDirectory(const QString &)override{}
        } model;
        QSignalSpy loaded(&model,&FileDirectoryModel::directoryLoaded);
        model.setRootPath("C:/mixed");
        QVERIFY(model.publish("C:/mixed",{{"ok",true},{"path","C:/mixed"},{"entries",QVariantList{QVariantMap{{"name","Inner"},{"folder",true}}}}}));
        QCOMPARE(model.filePath(model.index("C:/mixed/Inner")),QString("C:/mixed/Inner"));
        QVERIFY(model.publish("C:/Mixed",{{"ok",true},{"path","C:/Mixed"},{"entries",QVariantList{QVariantMap{{"name","Inner"},{"folder",true}}}}}));
        QCOMPARE(model.rootPath(),QString("C:/Mixed"));
        QCOMPARE(model.filePath(model.index("c:/mixed")),QString("C:/Mixed"));
        QCOMPARE(model.fileName(model.index("c:/mixed")),QString("Mixed"));
        QCOMPARE(model.filePath(model.index("c:/mixed/inner")),QString("C:/Mixed/Inner"));
        QCOMPARE(loaded.last().first().toString(),QString("C:/Mixed"));
#endif
    }
    void titleMenuSpacingRemainsNativeCaption(){
        TemplateWindow window;window.resize(1100,700);window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));
        auto *left=window.findChild<QAbstractButton *>("updateTitleMenuButton");auto *right=window.findChild<QAbstractButton *>("settingsTitleMenuButton");QVERIFY(left&&right);
        const int end=left->mapToGlobal(QPoint(left->width(),left->height()/2)).x();
        const auto start=right->mapToGlobal(QPoint(0,right->height()/2));QVERIFY(start.x()>end);
        QVERIFY(window.isTitleCaption(QPoint((end+start.x())/2,start.y())));
        QVERIFY(!window.isTitleCaption(left->mapToGlobal(left->rect().center())));
        QVERIFY(!window.isTitleCaption(right->mapToGlobal(right->rect().center())));
    }
    void elisionNeverChangesTheHoveredLabelBaseline(){
        const auto restore=qScopeGuard([]{Theme::setScalePercent(100);});Theme::setDark(true);
        for(const int scale:{85,100,105,107,125,150,200})for(int length=6;length<=18;++length){
            Theme::setScalePercent(scale);TitleTabBar tabs;tabs.resize(Theme::dp(250),Theme::chromeHeight());
            tabs.setTabs({"active",QString(length,QLatin1Char('a'))+"gyp"},0);tabs.show();QVERIFY(QTest::qWaitForWindowExposed(&tabs));
            movePointer(&tabs,QPoint(-1,-1));const auto cell=tabs.tabRect(1);const auto idle=tabs.grab().toImage();
            movePointer(&tabs,cell.center());auto *close=tabs.findChild<QAbstractButton *>("folderTabClose");QTRY_VERIFY(close->isVisible());
            const auto hovered=tabs.grab().toImage();const qreal dpr=idle.devicePixelRatio();
            const QRect prefix(qRound((cell.left()+Theme::dp(8))*dpr),qRound(cell.top()*dpr),qRound(Theme::dp(12)*dpr),qRound(cell.height()*dpr));
            const auto bounds=[&](const QImage &image){
                int top=image.height(),bottom=-1;
                for(int y=prefix.top();y<=prefix.bottom();++y)for(int x=prefix.left();x<=prefix.right();++x)
                    if(image.pixelColor(x,y).lightness()>180){top=qMin(top,y);bottom=qMax(bottom,y);}
                return QPair<int,int>(top,bottom);
            };
            QCOMPARE(bounds(idle),bounds(hovered));
        }
    }
    void hoverCloseReplacesTheLabelTailWithoutMovingAnyTabs(){
        QTemporaryDir files;QVERIFY(QDir(files.path()).mkdir("Project"));TemplateWindow window;window.resize(1100,700);window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));
        auto *browser=window.findChild<FileBrowser *>();auto *session=WindowFolderTabs::forBrowser(browser);QVERIFY(session->open(files.filePath("Project")));
        auto *bar=session->bar();bar->setCloseByMiddle(false);auto *close=bar->findChild<QAbstractButton *>("folderTabClose");QVERIFY(close);
        QTRY_COMPARE(bar->height(),Theme::chromeHeight());QCoreApplication::processEvents();
        const auto before=bar->tabRect(1),neighbor=bar->tabRect(0);const auto idlePixels=bar->grab().toImage();movePointer(bar,before.center());
        QTRY_VERIFY(close->isVisible());QCOMPARE(bar->tabRect(1),before);QCOMPARE(bar->tabRect(0),neighbor);QVERIFY(before.contains(close->geometry()));QVERIFY(before.right()-close->geometry().right()>=Theme::dp(3));
        QVERIFY(!bar->findChild<QVariantAnimation *>("titleTabGeometryAnimation"));QCOMPARE(bar->geometryBytes(),0);
        const auto hoveredPixels=bar->grab().toImage();const qreal dpr=idlePixels.devicePixelRatio();const QRect prefix(qRound((before.left()+Theme::dp(6))*dpr),qRound((before.center().y()-Theme::dp(7))*dpr),qRound(Theme::dp(10)*dpr),qRound(Theme::dp(14)*dpr));
        QCOMPARE(idlePixels.copy(prefix),hoveredPixels.copy(prefix));
        QTest::mouseClick(bar,Qt::LeftButton,Qt::NoModifier,QPoint(before.left()+Theme::dp(8),before.center().y()));QCOMPARE(bar->tabRect(1),before);QCOMPARE(bar->tabRect(0),neighbor);QVERIFY(close->isVisible());
        QVERIFY(qAbs(close->geometry().center().y()-before.adjusted(0,Theme::dp(5),0,-Theme::dp(3)).center().y())<=1);
        movePointer(browser,QPoint(browser->width()/2,browser->height()/2));QTRY_VERIFY(!close->isVisible());QTRY_COMPARE(bar->tabRect(1),before);
        QTRY_COMPARE(bar->geometryBytes(),0);
        QString tip;QRect anchor;QVERIFY(bar->toolTipTarget(before.center(),tip,anchor));QCOMPARE(tip,QDir::toNativeSeparators(files.filePath("Project")));QCOMPARE(anchor,before);
        QVERIFY(!bar->toolTipTarget(QPoint(-1,-1),tip,anchor));
        Surface *surface=nullptr;for(auto *parent=browser->parentWidget();parent;parent=parent->parentWidget())if((surface=dynamic_cast<Surface *>(parent)))break;
        QVERIFY(surface);QTRY_VERIFY(!bar->connectionGeometry().isEmpty());QVERIFY(bar->connectionGeometry().height()<=Theme::dp(2));
        QVERIFY(!bar->findChild<QAbstractButton *>("folderTabsLock"));QVERIFY(bar->tabRect(0).left()>=0);
        session->close(1);QVERIFY(bar->connectionGeometry().isEmpty());
    }
    void auxiliaryCaptionRevealsWithoutReservingCollapsedSpace(){
        QTemporaryDir files;QVERIFY(QDir(files.path()).mkdir("Project"));TemplateWindow window;window.resize(1100,700);window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));
        auto *browser=window.findChild<FileBrowser *>();auto *tabs=WindowFolderTabs::forBrowser(browser);QVERIFY(tabs->open(files.filePath("Project")));
        auto *title=window.titleBar();auto *handle=title->auxiliaryRevealHandle();auto *group=title->auxiliaryContent();QVERIFY(handle&&group);QTRY_VERIFY(handle->isVisible());QVERIFY(group->isHidden());QCOMPARE(group->width(),0);
        auto *update=window.findChild<QAbstractButton *>("updateTitleMenuButton");auto *settings=window.findChild<QAbstractButton *>("settingsTitleMenuButton");QVERIFY(update&&settings);QVERIFY(!update->isVisible());QVERIFY(!settings->isVisible());
        const auto pointAt=[](QWidget *widget,QPoint point){QCursor::setPos(widget->mapToGlobal(point));movePointer(widget,point);};
        const QRect body=browser->geometry();pointAt(handle,handle->rect().center());QTest::qWait(100);QCOMPARE(group->width(),0);QTRY_VERIFY(group->isVisible()&&group->width()>0);QTest::qWait(Theme::captionRevealDurationMs+30);QVERIFY(update->isVisible());QVERIFY(settings->isVisible());QCOMPARE(browser->geometry(),body);
        pointAt(&window,QPoint(window.width()/2,window.height()/2));QTRY_VERIFY(group->isHidden());pointAt(handle,handle->rect().center());
        QTRY_VERIFY(group->isVisible());auto *reveal=title->findChild<QVariantAnimation *>("captionAuxiliaryAnimation");QVERIFY(reveal);const int targetWidth=reveal->endValue().toInt();QVERIFY(targetWidth>0);
        auto *caption=title->findChild<QLabel *>("captionTitle");QVERIFY(caption&&caption->isHidden());auto *menus=title->findChild<QWidget *>("titleMenuBar");QVERIFY(menus);QVERIFY2(targetWidth<=menus->sizeHint().width()+Theme::dp(Theme::captionButtonSpacing*2),"Hidden title must not reserve reveal width");
        const auto transit=handle->mapToGlobal(QPoint(handle->width()+targetWidth-Theme::dp(5),handle->height()/2));pointAt(title,title->mapFromGlobal(transit));QTRY_COMPARE(group->width(),targetWidth);QVERIFY(group->isVisible());
        QEvent clientLeave(QEvent::Leave);QApplication::sendEvent(window.windowHandle(),&clientLeave);QTest::qWait(Theme::captionRevealDurationMs+30);QCOMPARE(group->width(),targetWidth);QVERIFY(group->isVisible());
        QTest::mouseClick(update,Qt::LeftButton);QMenu *menu=nullptr;QTRY_VERIFY((menu=window.findChild<QMenu *>("updateTitleMenuButtonPopup"))&&menu->isVisible());QVERIFY(group->isVisible());
        pointAt(menu,menu->rect().center());QTest::qWait(Theme::captionRevealDurationMs+30);QVERIFY(group->isVisible());menu->close();
        pointAt(&window,QPoint(window.width()/2,window.height()/2));QTRY_VERIFY(group->isHidden());QCOMPARE(group->width(),0);QCOMPARE(browser->geometry(),body);
        tabs->close(1);QVERIFY(handle->isHidden());QVERIFY(group->isVisible());QVERIFY(update->isVisible());QVERIFY(settings->isVisible());
    }
    void nativeGeometryInteractionDoesNotRevealCaptionOrRehoverTabs(){
        QTemporaryDir files;
        TemplateWindow window;window.resize(850,620);window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        auto *tabs=WindowFolderTabs::forBrowser(window.findChild<FileBrowser *>());
        QVERIFY(tabs);
        for(int i=0;i<12;++i){
            const auto name=QString("Folder-%1").arg(i);
            QVERIFY(QDir(files.path()).mkdir(name));QVERIFY(tabs->open(files.filePath(name)));
        }
        auto *title=window.titleBar();auto *handle=title->auxiliaryRevealHandle();
        auto *group=title->auxiliaryContent();auto *bar=title->findChild<TitleTabBar *>();
        QVERIFY(handle&&group&&bar);
        QWidget independent;
        movePointer(&window,window.rect().center());QTRY_VERIFY(group->isHidden());
#ifdef Q_OS_WIN
        const auto hwnd=reinterpret_cast<HWND>(window.winId());
        RECT original{};QVERIFY(GetWindowRect(hwnd,&original));
        SendMessageW(hwnd,WM_ENTERSIZEMOVE,0,0);
        auto retire=qScopeGuard([&]{SendMessageW(hwnd,WM_EXITSIZEMOVE,0,0);});
#else
        title->setNativeInteractionActive(true);
#endif
        for(int width:{820,780,840,800,850}){
#ifdef Q_OS_WIN
            RECT proposed=original;proposed.left=original.right-qRound(width*window.devicePixelRatioF());
            SendMessageW(hwnd,WM_SIZING,WMSZ_TOPLEFT,reinterpret_cast<LPARAM>(&proposed));
            QVERIFY(SetWindowPos(hwnd,nullptr,proposed.left,proposed.top,proposed.right-proposed.left,
                proposed.bottom-proposed.top,SWP_NOZORDER|SWP_NOACTIVATE));
#else
            window.resize(width,620);
#endif
            QCoreApplication::processEvents();
            movePointer(handle,handle->rect().center());
            movePointer(bar,bar->rect().center());
            QVERIFY(group->isHidden());
            QVERIFY(!PopupSurface::acceptsPointer(handle,handle->mapToGlobal(handle->rect().center())));
            QVERIFY(PopupSurface::acceptsPointer(&independent,independent.pos()));
            QString text;QRect anchor;
            QVERIFY(!bar->toolTipTarget(bar->rect().center(),text,anchor));
            for(int index=1;index<tabs->count();++index)
                QVERIFY(bar->tabRect(index-1).right()<bar->tabRect(index).left());
        }
#ifdef Q_OS_WIN
        SendMessageW(hwnd,WM_EXITSIZEMOVE,0,0);
        retire.dismiss();
#else
        title->setNativeInteractionActive(false);
#endif
        QVERIFY(PopupSurface::acceptsPointer(handle,handle->mapToGlobal(handle->rect().center())));
        QEvent leave(QEvent::Leave);QApplication::sendEvent(handle,&leave);
        QVERIFY(group->isHidden());
        movePointer(handle,handle->rect().center());QTRY_VERIFY(group->isVisible());
    }
    void lockMetricsAndTabAppearanceFollowTheCaption(){
        QTemporaryDir files;QVERIFY(QDir(files.path()).mkdir("Project"));QVERIFY(QDir(files.path()).mkdir("PSH"));
        for(bool night:{false,true}){
            Theme::setDark(night);TemplateWindow window;window.resize(1100,700);window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));auto *browser=window.findChild<FileBrowser *>();auto *tabs=WindowFolderTabs::forBrowser(browser);QVERIFY(tabs->open(files.filePath("Project")));QVERIFY(tabs->open(files.filePath("PSH")));
            movePointer(&window,QPoint(600,300));QTest::qWait(150);QVERIFY(!tabs->bar()->findChild<QAbstractButton *>("folderTabsLock"));tabs->bar()->setLocked(false);tabs->bar()->setCloseByMiddle(false);
            QVERIFY(window.titleBar()->grab().save(QCoreApplication::applicationDirPath()+QString("/folder-tabs-%1.png").arg(night?"night":"day")));
            QVERIFY(window.grab().save(QCoreApplication::applicationDirPath()+QString("/folder-tabs-window-%1.png").arg(night?"night":"day")));
            auto *connection=window.findChild<QWidget *>("titleTabSurfaceConnection");QVERIFY(connection);const auto withConnection=window.grab().toImage();const auto edgeOrigin=connection->mapTo(&window,QPoint());const auto logical=connection->geometry();connection->hide();const auto withoutConnection=window.grab().toImage();connection->show();
            const qreal ratio=withConnection.devicePixelRatio();const int top=qRound(edgeOrigin.y()*ratio),left=qRound(edgeOrigin.x()*ratio),right=qRound((edgeOrigin.x()+logical.width())*ratio);
            for(int y=top+1;y<qMin(top+5,withConnection.height());++y)for(int x=qMax(0,left);x<qMin(right,withConnection.width());++x)QCOMPARE(withConnection.pixel(x,y),withoutConnection.pixel(x,y));
            const auto before=tabs->bar()->grab().toImage();movePointer(tabs->bar(),tabs->bar()->tabRect(1).center());QTRY_VERIFY(tabs->bar()->findChild<QAbstractButton *>("folderTabClose")->isVisible());const auto hovered=tabs->bar()->grab().toImage();
            const auto sample=[&](const QImage &image,QPoint point){return image.pixelColor(qRound(point.x()*image.devicePixelRatio()),qRound(point.y()*image.devicePixelRatio()));};
            const auto tab=tabs->bar()->tabRect(1);const auto corner=tab.topLeft()+QPoint(Theme::dp(2),Theme::dp(5));
            QCOMPARE(sample(before,corner),sample(hovered,corner));
            const auto edge=QPoint(tab.left()+Theme::dp(3)+1,tab.center().y());QVERIFY(sample(before,edge)!=sample(hovered,edge));
            QVERIFY(window.titleBar()->grab().save(QCoreApplication::applicationDirPath()+QString("/folder-tabs-%1-hover.png").arg(night?"night":"day")));
            QCOMPARE(tabs->bar()->tabRect(1).right()+1,tabs->bar()->tabRect(2).left());
        }
    }
    void restartingTabsKeepsTheSharedFirstScreenVerification(){
        QTemporaryDir preferences,files;const auto previous=RuntimePaths::applicationRoot();const auto restore=qScopeGuard([&]{RuntimePaths::initialize(previous,false);});QVERIFY(RuntimePaths::initialize(preferences.path(),false));
        QVERIFY(QDir(files.path()).mkdir("Active"));const auto directory=files.filePath("Active");
        for(int row=0;row<60;++row){QFile file(QDir(directory).filePath(QString("Item-%1.txt").arg(row,3,10,QLatin1Char('0'))));QVERIFY(file.open(QIODevice::WriteOnly));}
        {
            TemplateWindow window;window.restoreNavigation();window.resize(1100,700);window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));auto *browser=window.findChild<FileBrowser *>();
            QVERIFY(browser->navigate(files.path()));QTRY_VERIFY(browser->activeView());QTRY_COMPARE(browser->activeView()->rootIndex().data(FileModel::PathRole).toString(),files.path());
            auto *tabs=WindowFolderTabs::forBrowser(browser);QVERIFY(tabs->open(directory));QTRY_COMPARE(tabs->currentIndex(),1);browser->setMode(FileBrowser::Mode::Tree);browser->setZoom(150);
            QTRY_COMPARE(browser->activeView()->model()->rowCount(browser->activeView()->rootIndex()),60);browser->activeView()->doItemsLayout();browser->activeView()->verticalScrollBar()->setValue(120);QCoreApplication::processEvents();
            for(int index=0;index<tabs->count();++index)QVERIFY(!tabs->stateAt(index).rows);
            bool ready=false;window.prepareExit([&]{ready=true;});QTRY_VERIFY_WITH_TIMEOUT(ready,10000);
        }
        QVERIFY(!RuntimePaths::userData("fileBrowser/location").toMap().value("firstScreen").toMap().isEmpty());
        QVERIFY(QFile::remove(QDir(directory).filePath("Item-000.txt")));for(const auto *name:{"New-A.txt","New-B.txt"}){QFile file(QDir(directory).filePath(name));QVERIFY(file.open(QIODevice::WriteOnly));}
        TemplateWindow restored;restored.restoreNavigation();restored.resize(1100,700);restored.show();QVERIFY(QTest::qWaitForWindowExposed(&restored));
        auto *browser=restored.findChild<FileBrowser *>();auto *tabs=WindowFolderTabs::forBrowser(browser);QCOMPARE(tabs->count(),2);QCOMPARE(browser->directory(),directory);QCOMPARE(browser->mode(),FileBrowser::Mode::Tree);QCOMPARE(browser->state().treeZoom,150);
        QTRY_COMPARE(browser->activeView()->model()->rowCount(browser->activeView()->rootIndex()),61);QCOMPARE(restored.findChildren<FileBrowser *>().size(),1);
    }
    void resizingTabBarDuringClickPreservesPointerIntent(){verifyTabClickSurvivesResize();verifyReentrantTabActivationKeepsLatestIntent();}
    void tabMetadataRefreshPreservesOnlyTheSamePointerTarget(){verifyTabClickTracksIdentity();}
    void keyboardAndCaptionCancellationRetainNativeOwners(){
        TitleTabBar tabs;tabs.resize(700,Theme::chromeHeight());tabs.setTabs({"One","Two"},0);tabs.show();QVERIFY(QTest::qWaitForWindowExposed(&tabs));
        QSignalSpy activate(&tabs,&TitleTabBar::currentChanged),maximize(&tabs,&TitleTabBar::windowMaximizeRequested),menu(&tabs,&TitleTabBar::windowSystemMenuRequested);
        QTest::keyClick(&tabs,Qt::Key_Right);QCOMPARE(activate.last().first().toInt(),1);
        const int before=activate.size();const auto point=tabs.tabRect(0).center();QTest::mousePress(&tabs,Qt::LeftButton,Qt::NoModifier,point);QEvent deactivate(QEvent::WindowDeactivate);QApplication::sendEvent(&tabs,&deactivate);QTest::mouseRelease(&tabs,Qt::LeftButton,Qt::NoModifier,point);QCOMPARE(activate.size(),before);
        QTest::mouseDClick(&tabs,Qt::LeftButton,Qt::NoModifier,point);QCOMPARE(maximize.size(),1);
        QContextMenuEvent context(QContextMenuEvent::Mouse,point,tabs.mapToGlobal(point));QApplication::sendEvent(&tabs,&context);QCOMPARE(menu.size(),1);
        tabs.setLocked(false);QApplication::sendEvent(&tabs,&context);QCOMPARE(menu.size(),1);
    }
    void bookmarkAndAddressMiddleClicksUseTheSameTabAdmission(){
        for(bool address:{false,true}){
            QTemporaryDir files;QVERIFY(QDir(files.path()).mkdir("Target"));QVERIFY(QDir(files.path()).mkdir("Other"));const auto target=files.filePath("Target"),other=files.filePath("Other");
            TemplateWindow window;window.resize(1100,700);window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));auto *browser=window.findChild<FileBrowser *>();
            QVERIFY(browser->navigate(files.path()));QTRY_VERIFY(browser->activeView());QTRY_COMPARE(browser->activeView()->rootIndex().data(FileModel::PathRole).toString(),files.path());
            auto *collection=address?FileBookmarks::addresses():FileBookmarks::instance();QVERIFY(collection->addToGroup({{target,"Target",true},{other,"Other",true}},{}));
            if(address){auto *path=browser->findChild<PathBar *>();QVERIFY(path);path->setEditing(true);}else {auto *button=browser->findChild<QAbstractButton *>("browserBookmarksButton");QVERIFY(button);button->click();}
            QMenu *menu=nullptr;QTRY_VERIFY((menu=browser->findChild<QMenu *>(address?"addressBookmarksMenu":"fileBookmarksMenu"))&&menu->isVisible());
            auto *list=menu->findChild<MenuList *>("fileBookmarksList");QTRY_VERIFY(list);QModelIndex entry;
            const auto find=[&]{for(int row=0;row<list->model()->rowCount();++row){const auto index=list->model()->index(row,0);if(LocalFiles::pathIdentity(index.data(Qt::UserRole).toMap().value("path").toString())==LocalFiles::pathIdentity(target))return index;}return QModelIndex();};
            QTRY_VERIFY((entry=find()).isValid());list->scrollTo(entry);QCoreApplication::processEvents();
            const auto before=collection->rows();const auto point=list->visualRect(entry).center();
            for(int row=0;row<list->model()->rowCount();++row){const auto candidate=list->model()->index(row,0);if(LocalFiles::pathIdentity(candidate.data(Qt::UserRole).toMap().value("path").toString())==LocalFiles::pathIdentity(other)){list->setCurrentIndex(candidate);break;}}
            QTest::mousePress(list->viewport(),Qt::MiddleButton,Qt::NoModifier,point);
            QMouseEvent move(QEvent::MouseMove,point+QPoint(0,QApplication::startDragDistance()*2),list->viewport()->mapToGlobal(point+QPoint(0,QApplication::startDragDistance()*2)),Qt::NoButton,Qt::MiddleButton,Qt::NoModifier);QApplication::sendEvent(list->viewport(),&move);
            QTest::mouseRelease(list->viewport(),Qt::MiddleButton,Qt::NoModifier,point);QCOMPARE(collection->rows(),before);
            auto *tabs=WindowFolderTabs::forBrowser(browser);QTRY_COMPARE(tabs->count(),2);QTRY_COMPARE(LocalFiles::pathIdentity(browser->directory()),LocalFiles::pathIdentity(target));QCOMPARE(window.findChildren<FileBrowser *>().size(),1);
        }
    }
    void middleFolderOpenUsesOneBrowserInEveryView(){
        for(auto mode:{FileBrowser::Mode::Details,FileBrowser::Mode::Tree,FileBrowser::Mode::Tiles}){
            QTemporaryDir files;QVERIFY(QDir(files.path()).mkdir("Folder"));QFile file(files.filePath("Document.txt"));QVERIFY(file.open(QIODevice::WriteOnly));file.close();
            TemplateWindow window;window.resize(1100,700);window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));
            auto *browser=window.findChild<FileBrowser *>();QVERIFY(browser->navigate(files.path()));browser->setMode(mode);
            QTRY_COMPARE(browser->activeView()->rootIndex().data(FileModel::PathRole).toString(),files.path());
            auto *view=browser->activeView();QTRY_COMPARE(view->model()->rowCount(view->rootIndex()),2);
            QModelIndex folder,document;for(int row=0;row<2;++row){auto index=view->model()->index(row,view->property("fileNameColumn").toInt(),view->rootIndex());if(index.data(FileModel::FolderRole).toBool())folder=index;else document=index;}
            auto *tabs=WindowFolderTabs::forBrowser(browser);QVERIFY(tabs);QCOMPARE(tabs->count(),1);
            QTest::mouseClick(view->viewport(),Qt::MiddleButton,Qt::NoModifier,view->visualRect(document).center());QCOMPARE(tabs->count(),1);
            view->selectionModel()->select(document,QItemSelectionModel::ClearAndSelect|QItemSelectionModel::Rows);const auto point=view->visualRect(folder).center();
            QTest::mousePress(view->viewport(),Qt::MiddleButton,Qt::NoModifier,point);
            QMouseEvent movement(QEvent::MouseMove,point+QPoint(0,QApplication::startDragDistance()*2),view->viewport()->mapToGlobal(point+QPoint(0,QApplication::startDragDistance()*2)),Qt::NoButton,Qt::MiddleButton,Qt::NoModifier);QApplication::sendEvent(view->viewport(),&movement);
            QTest::mouseRelease(view->viewport(),Qt::MiddleButton,Qt::NoModifier,point);
            QTRY_COMPARE(tabs->count(),2);QTRY_COMPARE(tabs->currentIndex(),1);QTRY_COMPARE(browser->directory(),files.filePath("Folder"));
            QCOMPARE(window.findChildren<FileBrowser *>().size(),1);QVERIFY(!tabs->bar()->isHidden());
            tabs->close(1);QCOMPARE(tabs->count(),1);QVERIFY(tabs->bar()->isHidden());QTRY_COMPARE(browser->directory(),files.path());
        }
    }
    void middleDoubleClickPressStillOpensFolderInEveryView(){
        QTemporaryDir files;QVERIFY(QDir(files.path()).mkdir("Folder"));
        for(auto mode:{FileBrowser::Mode::Details,FileBrowser::Mode::Tree,FileBrowser::Mode::Tiles}){
            FileBrowser browser;browser.resize(1000,650);browser.setMode(mode);browser.show();QVERIFY(QTest::qWaitForWindowExposed(&browser));
            QVERIFY(browser.navigate(files.path()));QTRY_COMPARE(browser.activeView()->rootIndex().data(FileModel::PathRole).toString(),files.path());auto *view=browser.activeView();QTRY_COMPARE(view->model()->rowCount(view->rootIndex()),1);
            const auto folder=view->model()->index(0,view->property("fileNameColumn").toInt(),view->rootIndex());QVERIFY(folder.data(FileModel::FolderRole).toBool());
            QSignalSpy opened(&browser,&FileBrowser::openInNewTabRequested);const auto point=view->visualRect(folder).center();
            QTest::mouseDClick(view->viewport(),Qt::MiddleButton,Qt::NoModifier,point);QTest::mouseRelease(view->viewport(),Qt::MiddleButton,Qt::NoModifier,point);
            QCOMPARE(opened.count(),1);QCOMPARE(opened.first().first().toString(),files.filePath("Folder"));
        }
    }
    void repeatedNewTabRequestsShareOnePreparedAdmission(){
        QTemporaryDir files;QVERIFY(QDir(files.path()).mkdir("Source"));QVERIFY(QDir(files.path()).mkdir("Target"));
        QFile entry(files.filePath("Target/item.txt"));QVERIFY(entry.open(QIODevice::WriteOnly));entry.close();
        TemplateWindow window;window.resize(1100,700);window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));
        auto *browser=window.findChild<FileBrowser *>();QVERIFY(browser->navigate(files.filePath("Source")));QTRY_VERIFY(browser->settleRestoration());
        auto *tabs=WindowFolderTabs::forBrowser(browser);QVERIFY(tabs);int completed=0;
        for(int request=0;request<2;++request)browser->prepareNewTab(files.filePath("Target"),&window,[&](bool ready){QVERIFY(ready);++completed;QVERIFY(tabs->open(files.filePath("Target")));});
        QTRY_COMPARE(completed,2);QCOMPARE(tabs->count(),2);QCOMPARE(tabs->currentIndex(),1);
        QTRY_COMPARE(LocalFiles::pathIdentity(browser->directory()),LocalFiles::pathIdentity(files.filePath("Target")));
        QVERIFY(browser->activeView());QTRY_COMPARE(browser->activeView()->model()->rowCount(browser->activeView()->rootIndex()),1);
    }
    void preparedTabPublishesBeforeViewportDecoration(){
        QTemporaryDir files;QVERIFY(QDir(files.path()).mkdir("Source"));QVERIFY(QDir(files.path()).mkdir("Target"));QFile item(files.filePath("Target/item.txt"));QVERIFY(item.open(QIODevice::WriteOnly));QCOMPARE(item.write("item"),qint64(4));item.close();
        TemplateWindow window;window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));auto *browser=window.findChild<FileBrowser *>();QVERIFY(browser->navigate(files.filePath("Source")));QTRY_VERIFY(browser->settleRestoration());
        auto *tabs=WindowFolderTabs::forBrowser(browser);QVERIFY(tabs->open(files.filePath("Target")));QTRY_COMPARE(tabs->currentIndex(),1);QTRY_VERIFY(browser->settleRestoration());tabs->activate(0);QTRY_COMPARE(tabs->currentIndex(),0);
        SystemFileIcons::instance()->invalidate();tabs->activate(1);QCOMPARE(tabs->currentIndex(),1);QCOMPARE(LocalFiles::pathIdentity(browser->directory()),LocalFiles::pathIdentity(files.filePath("Target")));QVERIFY(!browser->presentationPending());
    }
    void repeatedOpenOfTheOnlyTabKeepsOneIdentity(){
        QTemporaryDir files;QVERIFY(files.isValid());
        TemplateWindow window;window.resize(900,600);window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));
        auto *browser=window.findChild<FileBrowser *>();QVERIFY(browser);QVERIFY(browser->navigate(files.path()));QTRY_VERIFY(browser->settleRestoration());
        auto *tabs=WindowFolderTabs::forBrowser(browser);QVERIFY(tabs);QCOMPARE(tabs->count(),1);
        QVERIFY(tabs->open(QDir::cleanPath(files.path()+QStringLiteral("/."))));
        QCOMPARE(tabs->count(),1);QCOMPARE(tabs->currentIndex(),0);
        QCOMPARE(LocalFiles::pathIdentity(browser->directory()),LocalFiles::pathIdentity(files.path()));
    }
    void nestedTabPreparationKeepsItsDemandUntilCompletion(){
        QTemporaryDir files;QVERIFY(QDir(files.path()).mkdir("Target"));QFile file(files.filePath("Target/file.unknown_extension"));QVERIFY(file.open(QIODevice::WriteOnly));file.close();
        FileBrowser browser;browser.resize(900,600);browser.show();QVERIFY(QTest::qWaitForWindowExposed(&browser));QVERIFY(browser.navigate(files.path()));QTRY_VERIFY(browser.settleRestoration());
        int completed=0;browser.prepareNewTab(files.filePath("Target"),&browser,[&](bool ready){QVERIFY(ready);++completed;
            SystemFileIcons::instance()->invalidate();browser.prepareNewTab(files.filePath("Target"),&browser,[&](bool nestedReady){QVERIFY(nestedReady);++completed;});});
        QTRY_COMPARE_WITH_TIMEOUT(completed,2,30000);
    }
    void closingBrowserRetiresPendingTabPreparation(){
        QTemporaryDir files;QVERIFY(QDir(files.path()).mkdir("Target"));
        auto *window=new TemplateWindow;window->show();QVERIFY(QTest::qWaitForWindowExposed(window));
        auto *browser=window->findChild<FileBrowser *>();QVERIFY(browser);
        auto token=std::make_shared<int>(1);std::weak_ptr<int> retired=token;
        bool prepared=false;
        browser->prepareNewTab(files.filePath("Target"),window,[token,&prepared](bool ready){prepared=ready;});token.reset();
        QVERIFY(prepared);QVERIFY(retired.expired());delete window;QCoreApplication::processEvents();
        QVERIFY(retired.expired());
    }
    void persistedTabScreensStayWithinTheSharedByteBudget(){
        QTemporaryDir preferences;const auto previous=RuntimePaths::applicationRoot();const auto restore=qScopeGuard([&]{RuntimePaths::initialize(previous,false);});
        QVERIFY(RuntimePaths::initialize(preferences.path(),false));QVariantList saved;
        const auto encoded=QString::fromLatin1(QByteArray(30*1024,'x').toBase64());
        for(int i=0;i<12;++i)saved.append(QVariantMap{{"directory",QString()},{"mode",0},{"firstScreen",encoded}});
        QVERIFY(RuntimePaths::setUserData("fileBrowser/tabs",QVariantMap{{"schema",1},{"current",0},{"tabs",saved}}));
        FramelessWindow window;WindowFolderTabs tabs(&window,[]{return static_cast<FileBrowser *>(nullptr);});QVERIFY(tabs.enablePersistence());QCOMPARE(tabs.count(),12);
        qsizetype bytes=0;for(int i=0;i<tabs.count();++i)bytes+=tabs.stateAt(i).tabPresentation.size();
        QVERIFY(bytes<=256*1024);QVERIFY(bytes>0);
    }
    void mainTabsPersistButAnIndependentSessionCannotOverwriteThem(){
        QTemporaryDir preferences,files;const auto previous=RuntimePaths::applicationRoot();const auto restore=qScopeGuard([&]{RuntimePaths::initialize(previous,false);});QVERIFY(RuntimePaths::initialize(preferences.path(),false));
        QVERIFY(QDir(files.path()).mkdir("One"));QVERIFY(QDir(files.path()).mkdir("Two"));
        {
            TemplateWindow window;window.restoreNavigation();window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));auto *browser=window.findChild<FileBrowser *>();
            QVERIFY(browser->navigate(files.path()));QTRY_COMPARE(browser->activeView()->rootIndex().data(FileModel::PathRole).toString(),files.path());
            auto *tabs=WindowFolderTabs::forBrowser(browser);QVERIFY(tabs->open(files.filePath("One")));QVERIFY(tabs->open(files.filePath("Two")));QTRY_COMPARE(tabs->currentIndex(),2);tabs->move(2,1);QCOMPARE(tabs->currentIndex(),1);
            QVERIFY(browser->setFilter("session-only"));QVERIFY(browser->setConstraints(1,QDate::currentDate().toString(Qt::ISODate),{}));
            bool saved=false;
            window.prepareExit([&]{saved=true;});
            QTRY_VERIFY_WITH_TIMEOUT(saved,10000);
        }
        const auto saved=QJsonDocument::fromVariant(RuntimePaths::userData("fileBrowser/tabs")).toJson(QJsonDocument::Compact);
        {
            TemplateWindow window;window.restoreNavigation();window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));auto *browser=window.findChild<FileBrowser *>();auto *tabs=WindowFolderTabs::forBrowser(browser);
            QCOMPARE(tabs->count(),3);QCOMPARE(tabs->currentIndex(),1);QVERIFY(tabs->bar()->isLocked());QTRY_COMPARE(browser->directory(),files.filePath("Two"));
            QVERIFY(browser->state().query.isEmpty());QCOMPARE(browser->state().filterType,0);QVERIFY(browser->state().dateFrom.isEmpty());
            FileBrowser::State childState;childState.directory=files.path();FilesPage::openDirectory(&window,childState);
            FramelessWindow *child=nullptr;for(auto *widget:QApplication::topLevelWidgets())if(widget->objectName()=="independentChildWindow")child=qobject_cast<FramelessWindow *>(widget);
            QVERIFY(child);auto *childBrowser=child->findChild<FileBrowser *>();QVERIFY(childBrowser);auto *childTabs=WindowFolderTabs::forBrowser(childBrowser);QVERIFY(childTabs);QVERIFY(childTabs!=tabs);
            QVERIFY(childTabs->open(files.filePath("One")));child->close();QCoreApplication::sendPostedEvents(nullptr,QEvent::DeferredDelete);
            QCOMPARE(QJsonDocument::fromVariant(RuntimePaths::userData("fileBrowser/tabs")).toJson(QJsonDocument::Compact),saved);
            window.showPage(SideNavigation::LayoutPage);QVERIFY(!window.findChild<FileBrowser *>());tabs->activate(2);
            QTRY_VERIFY(window.findChild<FileBrowser *>());QTRY_COMPARE(window.findChild<FileBrowser *>()->directory(),files.filePath("One"));QCOMPARE(window.findChildren<FileBrowser *>().size(),1);
        }
    }
    void mainTabManifestFlushWaitsWithoutBlockingInput(){
        QTemporaryDir preferences,files;const auto previous=RuntimePaths::applicationRoot();const auto restore=qScopeGuard([&]{RuntimePaths::initialize(previous,false);});
        QVERIFY(RuntimePaths::initialize(preferences.path(),false));QVERIFY(QDir(files.path()).mkdir("Other"));
        TemplateWindow window;window.restoreNavigation();window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));auto *browser=window.findChild<FileBrowser *>();
        QVERIFY(browser->navigate(files.path()));QTRY_VERIFY(browser->settleRestoration());auto *tabs=WindowFolderTabs::forBrowser(browser);
        QVERIFY(tabs->open(files.filePath("Other")));QTRY_COMPARE(tabs->currentIndex(),1);auto *store=dynamic_cast<TabManifestStore *>(window.findChild<QObject *>("tabManifestStore"));QVERIFY(store);
        QTRY_VERIFY_WITH_TIMEOUT(store->idle(),10000);QTRY_VERIFY_WITH_TIMEOUT(FolderTabCache::idle(),10000);
        QLockFile lock(RuntimePaths::userDataKeyFile()+".lock");lock.setStaleLockTime(0);QVERIFY(lock.tryLock(0));
        tabs->move(0,1);bool inputDelivered=false;QMetaObject::invokeMethod(&window,[&]{inputDelivered=true;},Qt::QueuedConnection);QTRY_VERIFY(inputDelivered);
        bool exited=false;window.prepareExit([&]{exited=true;});QTest::qWait(60);QVERIFY(!exited);lock.unlock();
        QTRY_VERIFY_WITH_TIMEOUT(exited,10000);bool okay=false;const auto saved=RuntimePaths::userData("fileBrowser/tabs",&okay).toMap();QVERIFY(okay);
        QCOMPARE(saved.value("tabs").toList().size(),2);QCOMPARE(saved.value("current").toInt(),tabs->currentIndex());
    }
    void mainTabManifestFailureKeepsWindowAndOriginalFile(){
        QTemporaryDir preferences,files;const auto previous=RuntimePaths::applicationRoot();const auto restore=qScopeGuard([&]{RuntimePaths::initialize(previous,false);});
        QVERIFY(RuntimePaths::initialize(preferences.path(),false));QVERIFY(QDir(files.path()).mkdir("Other"));
        TemplateWindow window;window.restoreNavigation();window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));auto *browser=window.findChild<FileBrowser *>();
        QVERIFY(browser->navigate(files.path()));QTRY_VERIFY(browser->settleRestoration());auto *tabs=WindowFolderTabs::forBrowser(browser);
        QVERIFY(tabs->open(files.filePath("Other")));QTRY_COMPARE(tabs->currentIndex(),1);auto *store=dynamic_cast<TabManifestStore *>(window.findChild<QObject *>("tabManifestStore"));QVERIFY(store);
        QTRY_VERIFY_WITH_TIMEOUT(store->idle(),10000);QTRY_VERIFY_WITH_TIMEOUT(FolderTabCache::idle(),10000);const auto path=RuntimePaths::userDataFile("fileBrowser/tabs");
        QFile file(path);QVERIFY(file.open(QIODevice::ReadOnly));const auto original=file.readAll();file.close();QVERIFY(!original.isEmpty());auto corrupt=original;corrupt[corrupt.size()-1]^=1;
        QVERIFY(file.open(QIODevice::WriteOnly|QIODevice::Truncate));QCOMPARE(file.write(corrupt),qint64(corrupt.size()));file.close();
        bool exited=false;window.prepareExit([&]{exited=true;});QTRY_VERIFY_WITH_TIMEOUT(store->idle(),10000);QTest::qWait(100);QVERIFY(!exited);QVERIFY(window.isVisible());
        QVERIFY(file.open(QIODevice::ReadOnly));QCOMPARE(file.readAll(),corrupt);file.close();
        QVERIFY(file.open(QIODevice::WriteOnly|QIODevice::Truncate));QCOMPARE(file.write(original),qint64(original.size()));file.close();
        window.cancelExitPreparation();window.prepareExit([&]{exited=true;});QTRY_VERIFY_WITH_TIMEOUT(exited,10000);
    }
    void persistentMergeWaitsForCommit_data(){
        QTest::addColumn<int>("scenario");QTest::newRow("success")<<0;QTest::newRow("source-closed")<<1;QTest::newRow("write-fails")<<2;
    }
    void persistentMergeWaitsForCommit(){
        QFETCH(int,scenario);QTemporaryDir preferences,files;const auto previous=RuntimePaths::applicationRoot();const auto restore=qScopeGuard([&]{RuntimePaths::initialize(previous,false);});
        QVERIFY(RuntimePaths::initialize(preferences.path(),false));QVERIFY(QDir(files.path()).mkdir("Child"));QVERIFY(QDir(files.path()).mkdir("Parent"));
        TemplateWindow window;window.restoreNavigation();window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));auto *main=WindowFolderTabs::forBrowser(window.findChild<FileBrowser *>());
        auto *store=dynamic_cast<TabManifestStore *>(window.findChild<QObject *>("tabManifestStore"));QVERIFY(store);
        QVERIFY(main->open(files.filePath("Parent")));QTRY_COMPARE(main->currentIndex(),1);QTRY_VERIFY_WITH_TIMEOUT(store->idle(),10000);const int before=main->count();
        FileBrowser::State state;state.directory=files.filePath("Child");FilesPage::openDirectory(&window,state,{},true);auto *host=ChildWindowHost::forOwner(&window);
        QPointer<FramelessWindow> child;for(auto *candidate:QApplication::topLevelWidgets())if(candidate->property("independentWindowHost").value<QObject *>()==host)child=qobject_cast<FramelessWindow *>(candidate);
        QVERIFY(child);auto *childTabs=WindowFolderTabs::forBrowser(child->findChild<FileBrowser *>());QTRY_VERIFY_WITH_TIMEOUT(store->idle(),10000);
        const auto path=RuntimePaths::userDataFile("fileBrowser/tabs");QFile file(path);QByteArray original;
        QLockFile lock(RuntimePaths::userDataKeyFile()+".lock");lock.setStaleLockTime(0);
        if(scenario==2){QVERIFY(file.open(QIODevice::ReadOnly));original=file.readAll();file.close();QVERIFY(!original.isEmpty());auto corrupt=original;corrupt[corrupt.size()-1]^=1;
            QVERIFY(file.open(QIODevice::WriteOnly|QIODevice::Truncate));QCOMPARE(file.write(corrupt),qint64(corrupt.size()));file.close();}
        else QVERIFY(lock.tryLock(0));
        QVERIFY(childTabs->mergeToMain());QCOMPARE(main->count(),before);QVERIFY(child);
        if(scenario==1){child->close();QTRY_VERIFY(child.isNull());}else if(scenario==0){QTest::qWait(50);QVERIFY(child);QCOMPARE(main->count(),before);}
        if(scenario!=2)lock.unlock();
        QTRY_VERIFY_WITH_TIMEOUT(store->idle(),10000);
        if(scenario==0){QTRY_COMPARE(main->count(),before+1);QTRY_VERIFY(child.isNull());}
        else {QCOMPARE(main->count(),before);if(scenario==2){QVERIFY(child);QVERIFY(file.open(QIODevice::WriteOnly|QIODevice::Truncate));QCOMPARE(file.write(original),qint64(original.size()));file.close();child->close();}}
        bool exited=false;window.prepareExit([&]{exited=true;});QTRY_VERIFY_WITH_TIMEOUT(exited,10000);
    }
    void boundedVirtualHeadersAndOverflowKeepTheCurrentTabReachable(){
        TitleTabBar tabs;tabs.resize(700,Theme::chromeHeight());tabs.setTabs({"A","1234567890123456","Pictures"},0);tabs.show();QVERIFY(QTest::qWaitForWindowExposed(&tabs));
        QVERIFY(tabs.isLocked());QVERIFY(tabs.tabRect(1).width()>tabs.tabRect(0).width());
        QCOMPARE(tabs.findChildren<QAbstractButton *>().size(),1);
        QStringList labels;for(int i=0;i<256;++i)labels.append(QString("Folder-%1").arg(i));tabs.resize(250,tabs.height());tabs.setTabs(labels,255);
        QVERIFY(!tabs.findChild<QAbstractButton *>("folderTabsScrollLeft"));
        QVERIFY(tabs.rect().intersects(tabs.tabRect(255)));QCOMPARE(tabs.findChildren<QAbstractButton *>().size(),1);
        const int before=tabs.tabRect(255).x();QWheelEvent wheel(tabs.rect().center(),tabs.mapToGlobal(tabs.rect().center()),QPoint(),QPoint(0,120),Qt::NoButton,Qt::NoModifier,Qt::NoScrollPhase,false);QApplication::sendEvent(&tabs,&wheel);QVERIFY(wheel.isAccepted());QVERIFY(tabs.tabRect(255).x()>before);
    }
    void overflowConnectionIsClippedAndRetiresWithTheOffscreenTab(){
        QWidget window;window.resize(500,150);TitleTabBar tabs(&window);tabs.setGeometry(20,0,270,Theme::chromeHeight());Surface card(Surface::Kind::Table,&window);card.setGeometry(0,tabs.height(),500,100);tabs.setConnectionTarget(&card);
        connect(&tabs,&TitleTabBar::layoutChanged,&tabs,&TitleTabBar::synchronizeConnection);QStringList labels;for(int i=0;i<30;++i)labels.append(QString("Folder-%1").arg(i));tabs.setTabs(labels,0);window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));tabs.synchronizeConnection();QVERIFY(!tabs.connectionGeometry().isEmpty());
        const int left=0;
        const auto verifyClip=[&]{const QRect connection=tabs.connectionGeometry();if(connection.isEmpty())return;QVERIFY(connection.left()>=tabs.x()+left);QVERIFY(connection.right()<tabs.geometry().right()+1);};verifyClip();
        QWheelEvent wheel(tabs.rect().center(),tabs.mapToGlobal(tabs.rect().center()),QPoint(-Theme::dp(35),0),QPoint(),Qt::NoButton,Qt::NoModifier,Qt::ScrollUpdate,false);QApplication::sendEvent(&tabs,&wheel);verifyClip();
        const int protectedLeft=Theme::actionRadius()+Theme::dp(3);
        QVERIFY(tabs.connectionGeometry().isEmpty()||tabs.connectionGeometry().left()>=tabs.x()+protectedLeft);
        QString tooltip;QRect anchor;QVERIFY(!tabs.toolTipTarget(QPoint(protectedLeft-1,tabs.height()/2),tooltip,anchor));
        card.move(tabs.x()+Theme::dp(30)-card.cornerRadius(),card.y());tabs.synchronizeConnection();QApplication::sendEvent(&tabs,&wheel);
        const int expandedLeft=Theme::dp(30);QVERIFY(tabs.toolTipTarget(QPoint(expandedLeft+1,tabs.height()/2),tooltip,anchor));QCOMPARE(anchor.left(),expandedLeft);
        for(qreal ratio:{1.,1.25,1.5,2.}){QImage image(qCeil(tabs.width()*ratio),qCeil((tabs.height()+Theme::dp(1))*ratio),QImage::Format_ARGB32_Premultiplied);image.setDevicePixelRatio(ratio);image.fill(Qt::transparent);{QPainter painter(&image);tabs.paintConnection(painter);}for(int y=0;y<image.height();++y)for(int x=0;x<qFloor(protectedLeft*ratio);++x)QCOMPARE(image.pixelColor(x,y).alpha(),0);}
        for(qreal ratio:{1.,1.25,1.5,2.}){QImage image(qCeil(tabs.width()*ratio),qCeil((tabs.height()+Theme::dp(1))*ratio),QImage::Format_ARGB32_Premultiplied);image.setDevicePixelRatio(ratio);image.fill(Qt::transparent);{QPainter painter(&image);tabs.paintConnection(painter);}for(int y=0;y<image.height();++y)for(int x=0;x<qFloor(left*ratio);++x)QCOMPARE(image.pixelColor(x,y).alpha(),0);}
        for(bool night:{false,true}){Theme::setDark(night);window.setPalette(Theme::palette());window.setAutoFillBackground(true);QVERIFY(window.grab().save(QCoreApplication::applicationDirPath()+QString("/folder-tabs-overflow-left-%1.png").arg(night?"night":"day")));}
        QWheelEvent endWheel(tabs.rect().center(),tabs.mapToGlobal(tabs.rect().center()),QPoint(-10000,0),QPoint(),Qt::NoButton,Qt::NoModifier,Qt::ScrollUpdate,false);QApplication::sendEvent(&tabs,&endWheel);QVERIFY(tabs.connectionGeometry().isEmpty());
        tabs.setTabs(labels,29);QVERIFY(tabs.rect().intersects(tabs.tabRect(29)));QWheelEvent reverseWheel(tabs.rect().center(),tabs.mapToGlobal(tabs.rect().center()),QPoint(Theme::dp(35),0),QPoint(),Qt::NoButton,Qt::NoModifier,Qt::ScrollUpdate,false);QApplication::sendEvent(&tabs,&reverseWheel);verifyClip();
        for(bool night:{false,true}){Theme::setDark(night);window.setPalette(Theme::palette());QVERIFY(window.grab().save(QCoreApplication::applicationDirPath()+QString("/folder-tabs-overflow-right-%1.png").arg(night?"night":"day")));}
    } void verticalDetachUsesSharedPreviewAndCancelsWithoutChangingTheSession(){
        TitleTabBar tabs;tabs.resize(700,Theme::chromeHeight());tabs.setTabs({"Documents","Pictures"},0);tabs.setLocked(false);tabs.show();QVERIFY(QTest::qWaitForWindowExposed(&tabs));QSignalSpy detached(&tabs,&TitleTabBar::detachRequested),reordered(&tabs,&TitleTabBar::tabMoved);
        const QPoint start=tabs.tabRect(0).center(),outside(start.x(),tabs.height()+Theme::dp(50));
        const auto dragTo=[&](QPoint position){QMouseEvent event(QEvent::MouseMove,position,tabs.mapToGlobal(position),Qt::NoButton,Qt::LeftButton,Qt::NoModifier);QApplication::sendEvent(&tabs,&event);};
        QTest::mousePress(&tabs,Qt::LeftButton,Qt::NoModifier,start);dragTo(outside);auto *preview=tabs.findChild<QWidget *>("sharedFileDragPreview");QVERIFY(preview);QVERIFY(preview->isVisible());QCOMPARE(preview->size(),FileDelegate::dragPreviewSize(1));QVERIFY(preview->testAttribute(Qt::WA_TransparentForMouseEvents));
        dragTo(start);QVERIFY(!tabs.findChild<QWidget *>("sharedFileDragPreview"));dragTo(QPoint(start.x(),tabs.height()+Theme::dp(16)));QVERIFY(!tabs.findChild<QWidget *>("sharedFileDragPreview"));dragTo(QPoint(start.x(),tabs.height()+Theme::dp(16)+1));QVERIFY(tabs.findChild<QWidget *>("sharedFileDragPreview"));QTest::keyClick(&tabs,Qt::Key_Escape);QVERIFY(!tabs.findChild<QWidget *>("sharedFileDragPreview"));QTest::mouseRelease(&tabs,Qt::LeftButton,Qt::NoModifier,outside);QCOMPARE(detached.size(),0);QCOMPARE(reordered.size(),0);
        QTest::mousePress(&tabs,Qt::LeftButton,Qt::NoModifier,start);dragTo(outside);QTest::mouseRelease(&tabs,Qt::LeftButton,Qt::NoModifier,outside);QCOMPARE(detached.size(),1);QCOMPARE(detached.first().first().toInt(),0);QVERIFY(!tabs.findChild<QWidget *>("sharedFileDragPreview"));
    } void detachCommitsOnlySuccessfulUnchangedReceiptsAndUsesTheSharedChildHost(){
        QTemporaryDir files;QVERIFY(QDir(files.path()).mkdir("One"));QVERIFY(QDir(files.path()).mkdir("Two"));TemplateWindow window;window.resize(1050,700);window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));auto *browser=window.findChild<FileBrowser *>();auto *tabs=WindowFolderTabs::forBrowser(browser);QVERIFY(tabs->open(files.filePath("One")));QVERIFY(tabs->open(files.filePath("Two")));const int count=tabs->count();
        std::function<void(bool)> receipt;tabs->setDetachHandler([&](const FileBrowser::State &,std::function<void(bool)> complete){receipt=std::move(complete);});tabs->detach(1);QCOMPARE(tabs->count(),count);receipt(false);QCOMPARE(tabs->count(),count);
        tabs->detach(1);tabs->move(1,2);receipt(true);QCOMPARE(tabs->count(),count);
        tabs->setDetachHandler([&](const FileBrowser::State &state,std::function<void(bool)> complete){FilesPage::openDirectory(&window,state,std::move(complete),true);});const auto directory=tabs->stateAt(1).directory;tabs->detach(1);QCOMPARE(tabs->count(),count-1);auto *host=ChildWindowHost::forOwner(&window);QCOMPARE(host->windowCount(),1);FramelessWindow *child=nullptr;for(auto *candidate:QApplication::topLevelWidgets())if(candidate->objectName()=="independentChildWindow"&&candidate->property("independentWindowHost").value<QObject *>()==host)child=qobject_cast<FramelessWindow *>(candidate);QVERIFY(child);auto *childBrowser=child->findChild<FileBrowser *>();QVERIFY(childBrowser);QCOMPARE(childBrowser->directory(),directory);QVERIFY(!WindowFolderTabs::forBrowser(childBrowser)->bar()->isVisible());
        child->close();QCoreApplication::sendPostedEvents(nullptr,QEvent::DeferredDelete);QCOMPARE(host->windowCount(),0);QVERIFY(window.isVisible());
    } void nonFilePagesRestoreTheNormalCaptionAndKeepTheTabSession(){
        QTemporaryDir folder;TemplateWindow window;window.resize(1050,700);window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));
        auto *tabs=WindowFolderTabs::forBrowser(window.findChild<FileBrowser *>());QVERIFY(tabs&&tabs->open(folder.path()));QTRY_COMPARE(tabs->currentIndex(),1);auto *caption=window.titleBar();tabs->bar()->setLocked(false);
        for(int page:{int(SideNavigation::ItemsPage),int(SideNavigation::LayoutPage),int(SideNavigation::AboutPage),int(SideNavigation::ComponentLibrary)}){
            window.showPage(page);QVERIFY(tabs->bar()->isHidden());QVERIFY(caption->auxiliaryContent()->isVisible());QVERIFY(caption->auxiliaryRevealHandle()->isHidden());QCOMPARE(tabs->count(),2);
            window.showPage(SideNavigation::FilesPage);QVERIFY(tabs->bar()->isVisible());QVERIFY(caption->auxiliaryContent()->isHidden());QCOMPARE(tabs->currentIndex(),1);QVERIFY(!tabs->bar()->isLocked());
            auto *browser=window.findChild<FileBrowser *>();QVERIFY(browser);QCOMPARE(browser->directory(),folder.path());
        }
    } void sessionCleanupSurvivesCaptionBeingDestroyedFirst(){
        QTemporaryDir folder;TemplateWindow window;window.resize(1050,700);window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));
        auto *browser=window.findChild<FileBrowser *>();auto *tabs=WindowFolderTabs::forBrowser(browser);QVERIFY(tabs&&tabs->open(folder.path()));QPointer<TitleTabBar> bar=tabs->bar();
        delete bar.data();QVERIFY(bar.isNull());QVERIFY(!tabs->bar());tabs->unbind();
        QVERIFY(!window.findChild<QWidget *>("titleTabSurfaceConnection"));
    } void tabDragUsesTheTitleCommandThresholdAndOriginalPressAnchor(){
        TitleTabBar tabs;tabs.resize(700,Theme::chromeHeight());tabs.setTabs({"Documents","Pictures"},0);
        tabs.show();QVERIFY(QTest::qWaitForWindowExposed(&tabs));
        QSignalSpy move(&tabs,&TitleTabBar::windowMoveRequested);
        const QPointF local=QPointF(tabs.tabRect(0).center())+QPointF(.25,.25);
        const QPointF global=QPointF(tabs.mapToGlobal(QPoint()))+local;
        QMouseEvent press(QEvent::MouseButtonPress,local,global,Qt::LeftButton,Qt::LeftButton,Qt::NoModifier);
        QApplication::sendEvent(&tabs,&press);
        for(const auto delta:{QPointF(3,4),QPointF(4,4)}){
            QMouseEvent motion(QEvent::MouseMove,local+delta,global+delta,Qt::NoButton,Qt::LeftButton,Qt::NoModifier);
            QApplication::sendEvent(&tabs,&motion);
            QCOMPARE(move.size(),delta==QPointF(3,4)?0:1);
        }
        QCOMPARE(move.first().first().toPoint(),global.toPoint());
        QMouseEvent release(QEvent::MouseButtonRelease,local,global,Qt::LeftButton,Qt::NoButton,Qt::NoModifier);
        QApplication::sendEvent(&tabs,&release);
    } void clickAndDragHaveDistinctLockedAndUnlockedOwners(){
        TitleTabBar tabs;tabs.resize(700,Theme::chromeHeight());tabs.setTabs({"Documents","Pictures","Projects"},0);tabs.show();QVERIFY(QTest::qWaitForWindowExposed(&tabs));
        QSignalSpy activate(&tabs,&TitleTabBar::currentChanged),move(&tabs,&TitleTabBar::windowMoveRequested),reorder(&tabs,&TitleTabBar::tabMoved),close(&tabs,&TitleTabBar::closeRequested);
        QTest::mouseClick(&tabs,Qt::LeftButton,Qt::NoModifier,tabs.tabRect(1).center());QCOMPARE(activate.size(),1);
        const auto drag=[&](QWidget *target,QPoint from,QPoint to){QTest::mousePress(target,Qt::LeftButton,Qt::NoModifier,from);
            QMouseEvent motion(QEvent::MouseMove,to,target->mapToGlobal(to),Qt::NoButton,Qt::LeftButton,Qt::NoModifier);QApplication::sendEvent(target,&motion);
            QTest::mouseRelease(target,Qt::LeftButton,Qt::NoModifier,to);};
        drag(&tabs,tabs.tabRect(0).center(),tabs.tabRect(1).center());QCOMPARE(move.size(),1);QCOMPARE(reorder.size(),0);QCOMPARE(activate.size(),1);
        tabs.setLocked(false);drag(&tabs,tabs.tabRect(0).center(),tabs.tabRect(1).center());QCOMPARE(reorder.size(),1);QCOMPARE(move.size(),1);
        movePointer(&tabs,tabs.tabRect(0).center());auto *button=tabs.findChild<QAbstractButton *>("folderTabClose");QTRY_VERIFY(button->isVisible());
        drag(button,button->rect().center(),button->rect().center()+QPoint(35,0));QCOMPARE(close.size(),0);QCOMPARE(move.size(),2);
    }
    void titleStatusKeepsItsFullWidthAndFourUnitTrailingGap(){
        TemplateWindow window;window.resize(1100,700);window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));
        auto *status=window.findChild<TitleStatus *>();QVERIFY(status);QCOMPARE(status->minimumSizeHint().width(),status->sizeHint().width());
        QCOMPARE(status->sizeHint().width(),QFontMetrics(Theme::font(Theme::bodyFontPixels())).horizontalAdvance(status->text()));
        auto *palette=window.titleBar()->paletteButton;QVERIFY(palette->isVisible());
        QTRY_COMPARE(palette->x()-(status->x()+status->width()),Theme::dp(4));QVERIFY(status->width()>=status->sizeHint().width());
        auto *title=window.titleBar();
        auto *divider=title->findChild<QWidget *>("captionWindowControlDivider");QVERIFY(divider);
        const QList<QWidget *> controls{palette,title->themeButton,title->pinButton,divider,
                                       title->minimizeButton,title->maximizeButton,title->closeButton};
        QCOMPARE(divider->width(),Theme::dp(8));
        for(qsizetype i=1;i<controls.size();++i)
            QCOMPARE(controls[i]->x()-(controls[i-1]->x()+controls[i-1]->width()),Theme::dp(2));
    }
};
#include "helpers/widget_test_entry.h"
FRAME_WIDGET_TEST_MAIN(FolderTabsTests)
#include "folder_tabs_test.moc"
