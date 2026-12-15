#include "ui/controls/app_dialog.h"
#include "ui/controls/app_menu.h"
#include "ui/controls/app_tool_tip.h"
#include "ui/controls/action_button.h"
#include "ui/controls/menu_list.h"
#include "ui/controls/popup_surface.h"
#include "ui/controls/path_bar.h"
#include "ui/models/file_model.h"
#include "ui/controls/file_browser.h"
#include "ui/controls/file_row_actions.h"
#include "ui/controls/file_tree.h"
#include "ui/controls/selection_band.h"
#include <QContextMenuEvent>
#include "ui/controls/text_input.h"
#include "ui/controls/scroll_style.h"
#include "ui/pages/file_properties_page.h"
#include "ui/pages/file_property_capabilities.h"
#include "ui/pages/files_page.h"
#include "helpers/menu_show_probe.h"
#include <QScopeGuard>
#include <QFileDialog>
#include <QAbstractScrollArea>
#include <QWidgetAction>
#include <QClipboard>
#include <QTimer>
#include <QSemaphore>
#include <QThreadPool>
#include <QRunnable>
#include "ui/controls/surface.h"
#include "ui/controls/file_bookmarks_menu.h"
#include "runtime/file_bookmarks.h"
#include "runtime/file_shell_commands.h"
#include "runtime/file_operations.h"
#include "runtime/runtime_paths.h"
#include "helpers/interactive_geometry.h"
#include "imported/runtime_smoke_input.h"
#include <QAbstractButton>
#include <QApplication>
#include <QPushButton>
#include <QFileDialog>
#include "ui/models/local_files.h"
#include <QEnterEvent>
#include <QDrag>
#include <QDragEnterEvent>
#include <QMimeData>
#include <QLabel>
#include <QMouseEvent>
#include <QInputMethodEvent>
#include <QWheelEvent>
#include <QStandardItemModel>
#include <QStyledItemDelegate>
#include <QVBoxLayout>
#include <QTemporaryDir>
#include <QtTest>
#include <QScrollBar>
#include <QStyleOption>
#include <QPainter>
#include <QJsonDocument>
#include <QJsonObject>
#include <QScreen>
#include "ui/theme/icons.h"
#include "ui/theme/theme.h"
#include "ui/windows/child_window_host.h"
#include "windowing/frameless_window.h"
#include "helpers/address_bookmark_probe.h"
#include "helpers/file_property_capability_probe.h"

namespace {
void movePointer(QWidget *target,QPoint global){
    QMouseEvent event(QEvent::MouseMove,target->mapFromGlobal(global),global,
                      Qt::NoButton,Qt::NoButton,Qt::NoModifier);
    QApplication::sendEvent(target,&event);
}
class FirstShow final : public QObject {
public:
    QSize panelSize;bool contentVisible=false;QWidget *content=nullptr;
    bool eventFilter(QObject *object,QEvent *event) override {
        if(event->type()==QEvent::Show&&object->objectName()=="sharedDialogOverlay"){
            auto *widget=qobject_cast<QWidget *>(object);
            panelSize=widget->findChild<QWidget *>("sharedDialogPanel")->size();
            contentVisible=content->isVisibleTo(widget);
        }
        return false;
    }
};
class PointerBoundaryEvents final : public QObject {
public:
    int enters=0;
    bool eventFilter(QObject *,QEvent *event) override {
        if(event->type()==QEvent::Enter)++enters;
        return false;
    }
};
}
class PopupLifetimeTests final : public QObject {
    Q_OBJECT
    QTemporaryDir m_settings;
    RuntimeSmokeInput m_input{false};
    void moveThroughWindow(QWidget *target,QPoint local){
        auto *window=target->window();
        m_input.mouse(window->windowHandle(),QEvent::MouseMove,target->mapTo(window,local));
    }
private slots:
    void trailingMenuCommandsRetireWithTheirRow(){
        QWidget host;host.resize(500,350);PopupSurface::trackHover(&host);host.show();QVERIFY(QTest::qWaitForWindowExposed(&host));
        MenuList list(&host);list.setGeometry(10,10,350,250);QStandardItemModel model(&list);
        auto *item=new QStandardItem("Account");auto *command=new QAction("Remove",&model);command->setObjectName("trailingRemove");command->setProperty("glyph","close-action");
        MenuRowActions actions;actions.commands.append(command);item->setData(QVariant::fromValue(actions),MenuList::TrailingActionsRole);model.appendRow(item);list.setCommandModel(&model);list.show();
        m_input.activate(host.windowHandle());moveThroughWindow(list.viewport(),list.visualRect(model.index(0,0)).center());
        QTRY_VERIFY(list.findChild<QAbstractButton *>("trailingRemove"));QPointer<QWidget> editor=list.findChild<QWidget *>("menuCommandRowEditor");QVERIFY(editor);
        QSignalSpy triggered(command,&QAction::triggered);list.findChild<QAbstractButton *>("trailingRemove")->click();QCOMPARE(triggered.size(),1);
        list.hide();QTRY_VERIFY(editor.isNull());
    }
    void menuPressDragReleaseInvokesTheFinalCommand_data(){QTest::addColumn<bool>("startOnAction");QTest::newRow("edge")<<false;QTest::newRow("action")<<true;}
    void menuPressDragReleaseInvokesTheFinalCommand(){
        QFETCH(bool,startOnAction);
        QWidget host;host.resize(400,300);host.show();QVERIFY(QTest::qWaitForWindowExposed(&host));
            AppMenu menu(&host);auto *first=menu.addAction("First");auto *second=menu.addAction("Second");
            QSignalSpy firstInvoked(first,&QAction::triggered),secondInvoked(second,&QAction::triggered);
            menu.popup(host.mapToGlobal(QPoint(30,30)));QVERIFY(QTest::qWaitForWindowExposed(&menu));
            const QPoint start=startOnAction?menu.actionGeometry(first).center():QPoint(menu.bodyRect().left()+1,menu.actionGeometry(first).center().y());
            if(!startOnAction)QVERIFY(!menu.actionAt(start));
            const QPoint end=menu.actionGeometry(second).center();
            QTest::mousePress(&menu,Qt::LeftButton,Qt::NoModifier,start);
            QMouseEvent motion(QEvent::MouseMove,QPointF(end),QPointF(menu.mapToGlobal(end)),Qt::NoButton,Qt::LeftButton,Qt::NoModifier);
            QApplication::sendEvent(&menu,&motion);
            QVERIFY(menu.isVisible());
            QCOMPARE(menu.activeAction(),second);
            QTest::mouseRelease(&menu,Qt::LeftButton,Qt::NoModifier,end);
            QCOMPARE(firstInvoked.size(),0);QCOMPARE(secondInvoked.size(),1);

            menu.popup(host.mapToGlobal(QPoint(30,30)));QVERIFY(QTest::qWaitForWindowExposed(&menu));
            QTest::mouseClick(&menu,Qt::LeftButton,Qt::NoModifier,menu.actionGeometry(first).center());
            QCOMPARE(firstInvoked.size(),1);QCOMPARE(secondInvoked.size(),1);
    }

    void floatingScrollBarPreservesButtonClicksAndTakesOverDragging_data(){
        QTest::addColumn<Qt::Orientation>("orientation");QTest::addColumn<int>("scale");
        for(const auto orientation:{Qt::Vertical,Qt::Horizontal})for(const int scale:{85,100,150})
            QTest::newRow(qPrintable(QString("%1-%2").arg(int(orientation)).arg(scale)))<<orientation<<scale;
    }
    void floatingScrollBarPreservesButtonClicksAndTakesOverDragging(){
        QFETCH(Qt::Orientation,orientation);QFETCH(int,scale);const int previous=Theme::scalePercent();
        const auto restore=qScopeGuard([&]{Theme::setScalePercent(previous);});Theme::setScalePercent(scale);
        QAbstractScrollArea area;area.resize(420,300);
        area.show();QVERIFY(QTest::qWaitForWindowExposed(&area));auto *bar=orientation==Qt::Vertical?area.verticalScrollBar():area.horizontalScrollBar();bar->setRange(0,1000);bar->setPageStep(100);QTRY_VERIFY(bar->isVisible());
        QAction action("Overlap command",&area);ActionButton button(&action,"close-action",0,area.viewport(),ActionButton::Appearance::Plain);
        const auto global=bar->mapToGlobal(bar->rect().center());const auto center=area.viewport()->mapFromGlobal(global);
        button.setGeometry(QRect(center-QPoint(20,20),QSize(40,40)));button.show();
        QCOMPARE(ScrollStyle::overlapInputTarget(bar,global),&button);QSignalSpy triggered(&action,&QAction::triggered);
        const auto point=area.mapFromGlobal(global);moveThroughWindow(&button,button.rect().center());
        m_input.mouse(area.windowHandle(),QEvent::MouseButtonPress,point,Qt::LeftButton,Qt::LeftButton);QCOMPARE(triggered.count(),0);
        m_input.mouse(area.windowHandle(),QEvent::MouseMove,point+QPoint(0,qMax(1,QApplication::startDragDistance()/3)),Qt::NoButton,Qt::LeftButton);QVERIFY(!bar->isSliderDown());
        m_input.mouse(area.windowHandle(),QEvent::MouseButtonRelease,point,Qt::LeftButton,Qt::NoButton);QCOMPARE(triggered.count(),1);
        const int distance=qMax(60,QApplication::startDragDistance()*2);const QPoint delta=orientation==Qt::Vertical?QPoint(0,distance):QPoint(distance,0);
        const int initial=bar->value();m_input.mouse(area.windowHandle(),QEvent::MouseButtonPress,point,Qt::LeftButton,Qt::LeftButton);
        m_input.mouse(area.windowHandle(),QEvent::MouseMove,point+delta,Qt::NoButton,Qt::LeftButton);
        QCOMPARE(PopupSurface::pointerPosition(),global+delta);
        QVERIFY(bar->isSliderDown());QVERIFY(bar->value()>initial);QVERIFY(!button.isDown());QCOMPARE(triggered.count(),1);
        m_input.mouse(area.windowHandle(),QEvent::MouseButtonRelease,point+delta,Qt::LeftButton,Qt::NoButton);
        QVERIFY(!bar->isSliderDown());QCOMPARE(triggered.count(),1);
        m_input.mouse(area.windowHandle(),QEvent::MouseButtonPress,point,Qt::LeftButton,Qt::LeftButton);area.hide();
        QVERIFY(!button.isDown());QVERIFY(!bar->isSliderDown());QCOMPARE(triggered.count(),1);
    }
    void draggingFloatingBarKeepsRowHoverAtThePhysicalPointer(){
        QStandardItemModel model;for(int i=0;i<1000;++i)model.appendRow(new QStandardItem(QString("Row %1").arg(i)));
        MenuList view;view.setCommandModel(&model);view.resize(420,300);view.show();QVERIFY(QTest::qWaitForWindowExposed(&view));
        auto *bar=view.verticalScrollBar();QTRY_VERIFY(bar->isVisible());
        QAction action("Overlap command",&view);ActionButton button(&action,"close-action",0,view.viewport(),ActionButton::Appearance::Plain);
        const auto global=bar->mapToGlobal(bar->rect().center());const auto center=view.viewport()->mapFromGlobal(global);
        button.setGeometry(QRect(center-QPoint(20,20),QSize(40,40)));button.show();
        const auto point=view.mapFromGlobal(global);const QPoint delta(0,qMax(60,QApplication::startDragDistance()*2));
        m_input.mouse(view.windowHandle(),QEvent::MouseMove,point);
        m_input.mouse(view.windowHandle(),QEvent::MouseButtonPress,point,Qt::LeftButton,Qt::LeftButton);
        m_input.mouse(view.windowHandle(),QEvent::MouseMove,point+delta,Qt::NoButton,Qt::LeftButton);
        QCOMPARE(PopupSurface::pointerPosition(),global+delta);QVERIFY(bar->value()>0);
        const auto actual=view.indexAt(view.viewport()->mapFromGlobal(global+delta));QVERIFY(actual.isValid());QVERIFY(view.pointerOver(actual));
        m_input.mouse(view.windowHandle(),QEvent::MouseButtonRelease,point+delta,Qt::LeftButton,Qt::NoButton);
        QVERIFY(view.pointerOver(actual));
    }
    void nativeFileSelectionOnlyBlocksItsOwningIndependentWindow(){
        QWidget main;main.resize(800,600);main.show();QVERIFY(QTest::qWaitForWindowExposed(&main));
        auto *host=ChildWindowHost::forOwner(&main);
        auto *one=host->open("chooser-one","One",[]{return new QWidget;});
        auto *two=host->open("chooser-two","Two",[]{return new QWidget;});
        QVERIFY(one&&two);QVERIFY(QTest::qWaitForWindowExposed(one));QVERIFY(QTest::qWaitForWindowExposed(two));
        bool selected=false;
        QPointer<QObject> lifetime=AppDialog::selectPaths(one,AppDialog::FileSelection::Directory,"Owned directory",QDir::tempPath(),{},[&](const auto &){selected=true;});
        QVERIFY(lifetime);const auto cleanup=qScopeGuard([&]{if(lifetime)delete lifetime;});
#ifdef Q_OS_WIN
        QTRY_VERIFY(lifetime->property("nativeSelectionProcessId").toULongLong()>0);
        const auto pickerPid=DWORD(lifetime->property("nativeSelectionProcessId").toULongLong());
        const auto picker=[pickerPid]()->HWND{struct Search{DWORD pid;HWND result=nullptr;} found{pickerPid};
            EnumWindows([](HWND window,LPARAM value)->BOOL{auto *found=reinterpret_cast<Search *>(value);DWORD pid=0;GetWindowThreadProcessId(window,&pid);
                if(pid==found->pid&&IsWindowVisible(window)){wchar_t name[128]{};GetClassNameW(window,name,128);if(QString::fromWCharArray(name)=="#32770"){found->result=window;return FALSE;}}return TRUE;
            },reinterpret_cast<LPARAM>(&found));return found.result;};
        QTRY_VERIFY_WITH_TIMEOUT(picker()!=nullptr,15000);
        QTRY_VERIFY(!IsWindowEnabled(reinterpret_cast<HWND>(one->winId())));
        QVERIFY(IsWindowEnabled(reinterpret_cast<HWND>(two->winId())));
        QVERIFY(IsWindowEnabled(reinterpret_cast<HWND>(main.winId())));
        QCOMPARE(GetWindow(picker(),GW_OWNER),reinterpret_cast<HWND>(one->winId()));
        QVERIFY(PostMessageW(picker(),WM_CLOSE,0,0));
#else
        auto *dialog=qApp->activeWindow();Q_UNUSED(dialog);
        QVERIFY(one->isEnabled());QVERIFY(two->isEnabled());
        for(auto *window:QApplication::topLevelWidgets())if(auto *chooser=qobject_cast<QFileDialog *>(window))chooser->reject();
#endif
        QTRY_VERIFY_WITH_TIMEOUT(lifetime.isNull(),10000);QVERIFY(!selected);QVERIFY(one->isEnabled());
        auto *caller=new QWidget(one);
        lifetime=AppDialog::selectPaths(caller,AppDialog::FileSelection::OpenFile,"Owned file",{},{},[](const auto &){});
        QVERIFY(lifetime);delete caller;
        QTRY_VERIFY(lifetime.isNull());QVERIFY(one->isEnabled());one->close();two->close();
    }
    void sharedCommandVisibilityFollowsItsAction(){
        AppMenu menu;auto *command=menu.addAction("Asynchronous command");command->setData("pending");
        menu.presentCommand(command);QCOMPARE(menu.actions().size(),1);auto *entry=menu.actions().first();
        auto *content=qobject_cast<QWidgetAction *>(entry);QVERIFY(content);auto *row=content->defaultWidget();QVERIFY(row);
        command->setVisible(false);QVERIFY(!entry->isVisible());QVERIFY(row->isHidden());
        command->setVisible(true);QVERIFY(entry->isVisible());QVERIFY(!row->isHidden());
        command->setEnabled(false);QVERIFY(!entry->isEnabled());
        command->setEnabled(true);QVERIFY(entry->isEnabled());
    }
  void nativeMenuOpensBeforeExtensionDiscoveryInEveryView(){
    QTemporaryDir files,preferences;const auto originalRoot=RuntimePaths::applicationRoot();
    const auto restore=qScopeGuard([&]{RuntimePaths::initialize(originalRoot,false);});
    QVERIFY(RuntimePaths::initialize(preferences.path(),false));
    const QStringList openPath{QString::fromUtf16(u"\u6253\u5f00\u65b9\u5f0f")};
    const auto openId=FileShellCommands::commandId("@group",openPath,{});
    const auto commandKey="fileBrowser/systemCommands/"+QSysInfo::kernelType();
    QVERIFY(RuntimePaths::setUserData(commandKey,QVariantMap{{openId,QVariantMap{{"id",openId},{"title",openPath.first()},{"groupPath",openPath}}}}));
    QVERIFY(RuntimePaths::setUserData(commandKey+"/openWithInitialized",true));
    FilesPage page(nullptr,nullptr,true);page.resize(1100,700);page.show();
    QVERIFY(QTest::qWaitForWindowExposed(&page));auto *browser=page.browser();
    QVERIFY(browser->navigate(files.path()));QTRY_VERIFY(browser->settleRestoration());
    auto *shell=page.findChild<FileShellCommands *>();QVERIFY(shell);
    connect(browser->localFiles(),&FileDirectoryModel::directoryReadFailed,&page,[](const QString &path,const QVariantMap &receipt){qInfo()<<"menu-fixture-read-failed"<<path<<receipt;});
    connect(browser->localFiles(),&LocalFiles::directoryLoadFailed,&page,[&](const QString &path){qInfo()<<"menu-fixture-load-failed"<<path<<QFileInfo::exists(path)<<browser->localFiles()->index(path).isValid()<<browser->localFiles()->directoryError(path);});
    QString pendingNavigation;
    connect(browser->localFiles(),&QAbstractItemModel::rowsAboutToBeRemoved,&page,[&](const QModelIndex &parent,int first,int last){for(int row=first;row<=last;++row){const auto path=browser->localFiles()->filePath(browser->localFiles()->index(row,0,parent));if(path==pendingNavigation)qInfo()<<"menu-fixture-pending-removal"<<path;}});
    shell->setContext(files.path(),{});QTRY_VERIFY(shell->ready()||shell->failed());
    auto *workers=qApp->findChild<QThreadPool *>("fileShellCommandWorkers");QVERIFY(workers);
    const auto id=FileShellCommands::commandId("fixture",{},"Unavailable extension");
    QVERIFY(shell->setChosen(QVariantMap{{"id",id},{"title","Unavailable extension"},{"verb","fixture"}},true));
    int sequence=0;
    for(auto mode:{FileBrowser::Mode::Details,FileBrowser::Mode::Tree,FileBrowser::Mode::Tiles}){
      browser->setMode(mode);
      for(bool background:{false,true}){
        auto gate=std::make_shared<QSemaphore>(),admitted=std::make_shared<QSemaphore>();
        const int lanes=workers->maxThreadCount();bool released=false;
        const auto unblock=[&]{if(!released){released=true;gate->release(lanes);}};
        const auto cleanup=qScopeGuard(unblock);
        for(int lane=0;lane<lanes;++lane)workers->start(QRunnable::create([gate,admitted]{admitted->release();gate->acquire();}));
        QVERIFY(admitted->tryAcquire(lanes,15000));
        // Unique contexts guarantee a cache miss without relying on an actual
        // network timeout or touching the user's mapped drives.
        const auto folder=files.filePath(QString::number(sequence++));QVERIFY(QDir().mkpath(folder));
        QFile file(folder+"/selected.txt");QVERIFY(file.open(QIODevice::WriteOnly));file.write("fixture");file.close();
        QVERIFY(QDir().mkpath(folder+"/selected-folder"));pendingNavigation=folder;QVERIFY(browser->navigate(folder));
        QTRY_VERIFY(browser->settleRestoration());auto *view=browser->activeView();
        QTRY_COMPARE(browser->directory(),folder);
        pendingNavigation.clear();
        QTRY_COMPARE(view->model()->rowCount(view->rootIndex()),2);view->doItemsLayout();
        const auto hit=view->model()->index(0,0,view->rootIndex());QVERIFY(hit.isValid());
        browser->selectIds(background?QStringList{}:QStringList{folder+"/selected.txt",folder+"/selected-folder"});
        // Retire any navigation snapshot. Root admission requires the actual
        // current context; a blocked helper cannot expose stale saved commands.
        shell->setContext(files.filePath("unused-"+QString::number(sequence)),{});
        QVERIFY(!shell->ready()&&!shell->failed());
        bool shown=false,pending=false,settled=false;int showCount=0;QPointer<QMenu> retired;
        MenuShowProbe probe;probe.owner=&page;probe.shown=[&](QMenu *menu){
          qInfo()<<"native-menu-admission-diagnostic"<<int(mode)<<background<<++showCount<<shell->ready()<<shell->failed()<<shell->context();
          // This contract concerns first exposure. A later native re-show after
          // discovery must not overwrite the first frame or register twice.
          if(shown)return;
          retired=menu;shown=true;pending=!shell->ready()&&!shell->failed();
          QMetaObject::invokeMethod(menu,[&,menu]{
            for(auto *action:menu->actions())if(action->isVisible())if(auto *entry=qobject_cast<QWidgetAction *>(action);entry&&entry->defaultWidget()){
              const auto previous=entry->defaultWidget()->geometry();QCOMPARE(previous,menu->actionGeometry(action));
              QVERIFY(entry->defaultWidget()->isVisibleTo(menu));
            }
            unblock();
            shell->whenContextReady(menu,[&,menu](bool current){
              QMetaObject::invokeMethod(menu,[&,menu,current]{
                const auto close=qScopeGuard([menu]{menu->close();});QVERIFY(current);
                for(auto *action:menu->findChildren<QAction *>())if(action->data().toString()==id)QVERIFY(!action->isVisible());
                QRect previous;
                for(auto *action:menu->actions())if(action->isVisible()){
                  const auto bounds=menu->actionGeometry(action);if(bounds.isEmpty())continue;
                  QVERIFY(!bounds.intersects(previous));previous=bounds;
                  if(auto *entry=qobject_cast<QWidgetAction *>(action);entry&&entry->defaultWidget()){
                    QVERIFY(entry->defaultWidget()->isVisibleTo(menu));QCOMPARE(entry->defaultWidget()->geometry(),bounds);
                  }
                }
                settled=true;
              },Qt::QueuedConnection);
            });
          },Qt::QueuedConnection);
        };qApp->installEventFilter(&probe);
        const auto local=background?QPoint(view->viewport()->width()-4,view->viewport()->height()-4):view->visualRect(hit).center();
        browser->moreRequested(view->viewport()->mapToGlobal(local));
        QTRY_VERIFY_WITH_TIMEOUT(shown,1000);
        QTRY_VERIFY_WITH_TIMEOUT(settled,15000);QVERIFY2(pending,"Local menu did not expose its stable built-in frame before native extension discovery");
        QCoreApplication::sendPostedEvents(nullptr,QEvent::DeferredDelete);QVERIFY(retired.isNull());
      }
    }
  }

    void breadcrumbDismissalLeavesTheFirstRowCommandBandGestureAvailable(){
        QTemporaryDir directory;QVERIFY(QDir(directory.path()).mkdir("a-folder"));
        for(int i=0;i<6;++i){QFile file(directory.filePath(QString("b%1.zip").arg(i)));QVERIFY(file.open(QIODevice::WriteOnly));file.write("fixture");}
        FileBrowser browser;browser.setMode(FileBrowser::Mode::Tree);browser.resize(1000,700);browser.show();QVERIFY(QTest::qWaitForWindowExposed(&browser));m_input.activate(browser.windowHandle());
        QVERIFY(browser.navigate(directory.path()));QTRY_VERIFY(browser.settleRestoration());browser.sort(0,Qt::AscendingOrder);
        auto *tree=qobject_cast<FileTree *>(browser.activeView());QVERIFY(tree);QTRY_COMPARE(tree->model()->rowCount(tree->rootIndex()),7);
        for(auto *object:tree->children())if(auto *actions=dynamic_cast<FileRowActions *>(object))actions->setOpenOnHover(true);
        QSignalSpy opened(&browser,&FileBrowser::openInNewWindowRequested);
        for(const auto *name:{"rowOpenInNewWindowButton","rowToggleExpandedButton"}){
            auto *bar=browser.findChild<PathBar *>();auto *segment=bar->findChild<QAbstractButton *>("pathSegment-"+directory.path());QVERIFY(segment);
            QContextMenuEvent context(QContextMenuEvent::Mouse,segment->rect().center(),segment->mapToGlobal(segment->rect().center()));QApplication::sendEvent(segment,&context);
            QPointer<QMenu> menu=bar->findChild<QMenu *>("breadcrumbContextMenu");QVERIFY(menu&&menu->isVisible());
            const auto dismiss=tree->viewport()->mapToGlobal(tree->visualRect(tree->model()->index(5,0,tree->rootIndex())).center());
            m_input.mouse(menu->windowHandle(),QEvent::MouseButtonPress,menu->mapFromGlobal(dismiss),Qt::LeftButton,Qt::LeftButton);
            m_input.mouse(browser.windowHandle(),QEvent::MouseButtonRelease,browser.mapFromGlobal(dismiss),Qt::LeftButton,Qt::NoButton);QVERIFY(!menu||!menu->isVisible());
            const auto first=tree->model()->index(0,0,tree->rootIndex());moveThroughWindow(tree->viewport(),tree->visualRect(first).center());
            QWidget *panel=nullptr;for(auto *candidate:tree->viewport()->findChildren<QWidget *>("fileRowCommands"))if(candidate->isVisible()&&candidate->isEnabled())panel=candidate;QVERIFY(panel);
            QTRY_VERIFY_WITH_TIMEOUT(panel->findChild<QAbstractButton *>(name),1200);
            auto *button=panel->findChild<QAbstractButton *>(name);QVERIFY(button);moveThroughWindow(button,button->rect().center());
            const auto origin=button->mapTo(tree->viewport(),button->rect().center());
            QVERIFY(button->isVisible());QCOMPARE(tree->viewport()->childAt(origin),button);
            m_input.mouse(browser.windowHandle(),QEvent::MouseButtonPress,tree->viewport()->mapTo(&browser,origin),Qt::LeftButton,Qt::LeftButton);
            QVERIFY2(button->isDown(),name);
            m_input.mouse(browser.windowHandle(),QEvent::MouseMove,tree->viewport()->mapTo(&browser,origin-QPoint(QApplication::startDragDistance()+2,0)),Qt::NoButton,Qt::LeftButton);
            QVERIFY(tree->viewport()->findChild<QWidget *>("sharedSelectionBand"));
            auto *pointer=tree->findChild<SelectionBand *>(QString(),Qt::FindDirectChildrenOnly);QVERIFY(pointer);QVERIFY(pointer->pointerPressed());
            QFocusEvent retiredPopupFocus(QEvent::FocusOut,Qt::PopupFocusReason);QApplication::sendEvent(tree->viewport(),&retiredPopupFocus);
            QVERIFY(tree->viewport()->findChild<QWidget *>("sharedSelectionBand"));
            const auto end=tree->visualRect(tree->model()->index(3,0,tree->rootIndex())).center();
            m_input.mouse(browser.windowHandle(),QEvent::MouseMove,tree->viewport()->mapTo(&browser,end),Qt::NoButton,Qt::LeftButton);QCOMPARE(browser.selectedIds().size(),4);
            m_input.mouse(browser.windowHandle(),QEvent::MouseButtonRelease,tree->viewport()->mapTo(&browser,end),Qt::LeftButton,Qt::NoButton);
            QVERIFY(!tree->viewport()->findChild<QWidget *>("sharedSelectionBand"));QCOMPARE(opened.size(),0);QVERIFY(!tree->isExpanded(first));
            QCoreApplication::sendPostedEvents(nullptr,QEvent::DeferredDelete);
        }
    }
    void breadcrumbContextCommandsUseTheClickedDirectoryAndRetire(){verifyBreadcrumbContextCommandsUseTheClickedDirectoryAndRetire();}
    void menuGlyphInkFitsTheSameSlot(){verifyMenuGlyphInkFitsTheSameSlot();}
    void addressContextMenusBookmarkPaths(){verifyAddressBookmarkMenus();}
    void breadcrumbLabelsFollowDelayedMetadataWithoutReplacingButtons(){
        QStandardItemModel model;model.setProperty("fileNameColumn",0);
        auto *drive=new QStandardItem("c:/");drive->setData("c:/",FileModel::IdentityRole);model.appendRow(drive);
        auto *folder=new QStandardItem("project");folder->setData("c:/project",FileModel::IdentityRole);drive->appendRow(folder);
        PathBar bar;bar.resize(800,45);bar.setPath(&model,{drive->index(),folder->index()},"Computer");bar.show();QVERIFY(QTest::qWaitForWindowExposed(&bar));
        QPointer<QAbstractButton> button=bar.findChild<QAbstractButton *>("pathSegment-c:/");QVERIFY(button);QCOMPARE(button->text(),QString("c:/"));
        const QString label="Local drive (C:)";QVERIFY(model.setData(drive->index(),label));QCOMPARE(button->text(),label);
        bar.setPath(&model,{drive->index(),folder->index()},"Computer");QCOMPARE(bar.findChild<QAbstractButton *>("pathSegment-c:/"),button.data());
        QSignalSpy navigation(&bar,&PathBar::navigateRequested);QTest::mouseClick(button,Qt::LeftButton);QCOMPARE(navigation.count(),1);QCOMPARE(navigation.first().first().toString(),QString("c:/"));
    }
    void commandArtworkScaleKeepsItsSharedColumnCenter(){
        AppMenu menu;auto *view=new MenuList(&menu);auto *model=new QStandardItemModel(view);QPixmap artwork(48,48);artwork.fill(Qt::red);
        for(int scale:{80,100}){auto *row=new QStandardItem(QIcon(artwork),"Item");row->setData(scale,MenuList::DecorationScaleRole);model->appendRow(row);}
        view->setCommandModel(model);menu.addContentWidget(view);menu.popup({100,100});QVERIFY(QTest::qWaitForWindowExposed(&menu));const auto image=view->viewport()->grab().toImage();
        const auto bounds=[&](int row){QRect ink;const auto area=view->visualRect(model->index(row,0));const auto dpr=image.devicePixelRatio();
            for(int y=qRound(area.top()*dpr);y<qMin(image.height(),qRound((area.bottom()+1)*dpr));++y)for(int x=0;x<image.width();++x){const auto color=image.pixelColor(x,y);if(color.red()>245&&color.green()<10&&color.blue()<10){const QRect pixel(x,y,1,1);ink=ink.isNull()?pixel:ink.united(pixel);}}
            return ink;};
        const auto builtin=bounds(0),native=bounds(1);QVERIFY(!builtin.isEmpty());QVERIFY(!native.isEmpty());QVERIFY(builtin.width()<native.width());QVERIFY(qAbs(builtin.center().x()-native.center().x())<=1);
    }
    void addressPopupPublishesTheTextCursorBeforeAnotherPointerMove(){
        QWidget host;host.resize(800,400);PathBar bar(&host);bar.setGeometry(20,20,650,45);bar.setAddress("C:/short");
        PopupSurface::trackHover(&host);host.show();QVERIFY(QTest::qWaitForWindowExposed(&host));m_input.activate(host.windowHandle());
        const auto point=bar.mapTo(&host,bar.rect().center());
        m_input.mouse(host.windowHandle(),QEvent::MouseMove,point);
        m_input.mouse(host.windowHandle(),QEvent::MouseButtonPress,point,Qt::LeftButton,Qt::LeftButton);
        m_input.mouse(host.windowHandle(),QEvent::MouseButtonRelease,point,Qt::LeftButton,Qt::NoButton);
        auto *menu=bar.findChild<QMenu *>("addressBookmarksMenu");QVERIFY(menu&&menu->isVisible());
        QCOMPARE(menu->cursor().shape(),Qt::IBeamCursor);QCOMPARE(bar.editor()->cursor().shape(),Qt::IBeamCursor);
    }
    void inputAccessoriesRetireAfterTheirCurrentPointerDelivery(){
        QWidget host;host.resize(600,200);QAction action("Accessory",&host);TextInput editor(&host);editor.setGeometry(20,20,500,45);
        host.show();QVERIFY(QTest::qWaitForWindowExposed(&host));m_input.activate(host.windowHandle());QSignalSpy invoked(&action,&QAction::triggered);
        QPointer<ActionButton> trailing=editor.setTrailingAction(&action,"more");QVERIFY(trailing);moveThroughWindow(trailing,trailing->rect().center());
        editor.setTrailingAction(nullptr,{});QVERIFY(trailing);QVERIFY(!trailing->isVisible());QVERIFY(!trailing->isEnabled());trailing->click();QCOMPARE(invoked.count(),0);
        QCoreApplication::sendPostedEvents(nullptr,QEvent::DeferredDelete);QVERIFY(!trailing);
        editor.setEchoMode(QLineEdit::Password);QPointer<QAbstractButton> reveal=editor.findChild<QAbstractButton *>("passwordVisibilityButton");QVERIFY(reveal);
        moveThroughWindow(reveal,reveal->rect().center());editor.setEchoMode(QLineEdit::Normal);
        QVERIFY(reveal);QVERIFY(!reveal->isVisible());QVERIFY(!reveal->isEnabled());
        QCoreApplication::sendPostedEvents(nullptr,QEvent::DeferredDelete);QVERIFY(!reveal);
    }
    void fileHoverCommandsRetireAfterTheWindowPointerDispatch(){
        QTemporaryDir directory;QFile file(directory.filePath("file.txt"));QVERIFY(file.open(QIODevice::WriteOnly));file.close();
        for(auto mode:{FileBrowser::Mode::Details,FileBrowser::Mode::Tree}){
            FileBrowser browser;browser.resize(900,500);browser.setMode(mode);browser.show();QVERIFY(QTest::qWaitForWindowExposed(&browser));
            QVERIFY(browser.navigate(directory.path()));QTRY_VERIFY(browser.settleRestoration());
            auto *view=browser.activeView();QTRY_COMPARE(view->model()->rowCount(view->rootIndex()),1);m_input.activate(browser.windowHandle());
            for(int cycle=0;cycle<5;++cycle){
                const auto index=view->model()->index(0,0,view->rootIndex());moveThroughWindow(view->viewport(),view->visualRect(index).center());
                QPointer<QWidget> panel=view->viewport()->findChild<QWidget *>("fileRowCommands");QVERIFY(panel);
                auto *button=panel->findChild<QAbstractButton *>();QVERIFY(button);moveThroughWindow(button,button->rect().center());
                moveThroughWindow(&browser,QPoint(12,12));
                QVERIFY(panel);QVERIFY(!panel->isVisible());QVERIFY(!panel->isEnabled());
                QVERIFY(view->property("fileRowActionIdentity").toString().isEmpty());
                QCoreApplication::sendPostedEvents(nullptr,QEvent::DeferredDelete);QVERIFY(!panel);
            }
        }
    }
    void inputMenuTogglesDoNotRequirePointerMotion_data(){
        QTest::addColumn<bool>("address");
        QTest::newRow("address")<<true;QTest::newRow("filter")<<false;
    }
    void inputMenuTogglesDoNotRequirePointerMotion(){
        QFETCH(bool,address);FileBrowser browser;browser.resize(900,550);browser.show();
        QVERIFY(QTest::qWaitForWindowExposed(&browser));m_input.activate(browser.windowHandle());
        auto *bar=browser.findChild<PathBar *>();QVERIFY(bar);
        if(address)bar->setEditing(true);
        auto *editor=address?static_cast<QLineEdit *>(bar->editor()):browser.findChild<QLineEdit *>("browserSearch");QVERIFY(editor);
        auto *button=browser.findChild<QAbstractButton *>(address?"addressBookmarksButton":"browserFilterButton");QVERIFY(button);
        if(!address)button->click();
        for(int cycle=0;cycle<6;++cycle){
            QPointer<QWidget> menu=QApplication::activePopupWidget();QVERIFY(menu);
            const auto global=button->mapToGlobal(button->rect().center());
            m_input.mouse(menu->windowHandle(),QEvent::MouseButtonPress,menu->mapFromGlobal(global),Qt::LeftButton,Qt::LeftButton);
            QVERIFY(!menu->isVisible());QVERIFY(editor->isVisible());QVERIFY(!button->isDown());
            m_input.mouse(browser.windowHandle(),QEvent::MouseButtonRelease,browser.mapFromGlobal(global),Qt::LeftButton,Qt::NoButton);
            QCoreApplication::sendPostedEvents(nullptr,QEvent::DeferredDelete);QVERIFY(!QApplication::activePopupWidget());
            m_input.mouse(browser.windowHandle(),QEvent::MouseButtonPress,browser.mapFromGlobal(global),Qt::LeftButton,Qt::LeftButton);
            QVERIFY(button->isDown());
            m_input.mouse(browser.windowHandle(),QEvent::MouseButtonRelease,browser.mapFromGlobal(global),Qt::LeftButton,Qt::NoButton);
            QVERIFY(QApplication::activePopupWidget());QVERIFY(editor->isVisible());
        }
        QApplication::activePopupWidget()->close();
    }
    void embeddedAddressToggleKeepsEditingThroughWindowPointerDelivery(){
        QWidget host;host.resize(800,400);PathBar bar(&host);bar.setGeometry(20,20,650,45);bar.setAddress("C:/editable-address");
        host.show();QVERIFY(QTest::qWaitForWindowExposed(&host));m_input.activate(host.windowHandle());bar.setEditing(true);
        auto *editor=bar.editor();editor->setText("C:/unsaved-address");
        class FocusTrace final:public QObject{public:QWidget *editor=nullptr;bool eventFilter(QObject *object,QEvent *event)override{
            if(object==editor&&(event->type()==QEvent::FocusOut||event->type()==QEvent::FocusIn))qInfo()<<"address-focus"<<event->type()<<static_cast<QFocusEvent *>(event)->reason()<<QApplication::focusWidget()<<QApplication::activePopupWidget();
            return false;}} trace;trace.editor=editor;editor->installEventFilter(&trace);
        for(int cycle=0;cycle<4;++cycle){
            QPointer<QAbstractButton> more=bar.findChild<QAbstractButton *>("addressBookmarksButton");QVERIFY(more);
            QPointer<QMenu> menu=bar.findChild<QMenu *>("addressBookmarksMenu");QVERIFY(menu&&menu->isVisible());
            const auto global=more->mapToGlobal(more->rect().center());
            m_input.mouse(menu->windowHandle(),QEvent::MouseMove,menu->mapFromGlobal(global));
            m_input.mouse(menu->windowHandle(),QEvent::MouseButtonPress,menu->mapFromGlobal(global),Qt::LeftButton,Qt::LeftButton);
            m_input.mouse(host.windowHandle(),QEvent::MouseButtonRelease,host.mapFromGlobal(global),Qt::LeftButton,Qt::NoButton);
            QVERIFY(editor->isVisible());QCOMPARE(editor->text(),QString("C:/unsaved-address"));QVERIFY(more);
            QCoreApplication::sendPostedEvents(nullptr,QEvent::DeferredDelete);
            QVERIFY(editor->isVisible());QCOMPARE(editor->text(),QString("C:/unsaved-address"));
            m_input.mouse(host.windowHandle(),QEvent::MouseButtonPress,host.mapFromGlobal(global),Qt::LeftButton,Qt::LeftButton);
            m_input.mouse(host.windowHandle(),QEvent::MouseButtonRelease,host.mapFromGlobal(global),Qt::LeftButton,Qt::NoButton);
            QVERIFY(editor->isVisible());QTRY_VERIFY(bar.findChild<QMenu *>("addressBookmarksMenu"));
        }
    }
    void anchoredContentRestoresAuthoredBoundsWhenDetachedOrScaled(){
        const auto previous=Theme::scalePercent();const auto restore=qScopeGuard([&]{Theme::setScalePercent(previous);});Theme::setScalePercent(100);
        QWidget host,anchor(&host);host.resize(800,600);anchor.setGeometry(20,20,320,40);host.show();QVERIFY(QTest::qWaitForWindowExposed(&host));
        AppMenu menu(&host);auto *body=new QWidget(&menu);body->setMinimumWidth(100);body->setMaximumWidth(900);auto *layout=AppMenu::contentLayout(body);layout->addWidget(new QLabel(QString(160,'W'),body));menu.addContentWidget(body);
        menu.setDropDownAnchor(&anchor,true);menu.popup(anchor.mapToGlobal(QPoint(0,anchor.height())));QVERIFY(QTest::qWaitForWindowExposed(&menu));QCOMPARE(body->maximumWidth(),anchor.width()-2*AppMenu::contentInset());
        anchor.resize(420,40);QCOMPARE(body->maximumWidth(),anchor.width()-2*AppMenu::contentInset());
        menu.setDropDownAnchor(nullptr);QCOMPARE(body->maximumWidth(),900);QCOMPARE(body->minimumWidth(),100);
        menu.setDropDownAnchor(&anchor,true);Theme::setScalePercent(150);QCOMPARE(body->maximumWidth(),anchor.width()-2*AppMenu::contentInset());
        menu.setDropDownAnchor(nullptr);QCOMPARE(body->maximumWidth(),1350);QCOMPARE(body->minimumWidth(),150);menu.close();
    }
    void firstAddressPopupPaintUsesSettledAnchorGeometry_data(){
        QTest::addColumn<int>("width");QTest::addColumn<int>("scale");
        for(int width:{360,700})for(int scale:{100,150})QTest::newRow(qPrintable(QString("%1-%2").arg(width).arg(scale)))<<width<<scale;
    }
    void firstAddressPopupPaintUsesSettledAnchorGeometry(){
        QFETCH(int,width);QFETCH(int,scale);const auto oldScale=Theme::scalePercent();QTemporaryDir preferences;
        const auto restore=qScopeGuard([&]{Theme::setScalePercent(oldScale);RuntimePaths::initialize(m_settings.path(),false);});
        QVERIFY(RuntimePaths::initialize(preferences.path(),false));Theme::setScalePercent(scale);
        QVERIFY(FileBookmarks::addresses()->add({{m_settings.path(),QString(160,'W'),true}}));
        FileBrowser browser;browser.resize(width+650,500);browser.show();QVERIFY(QTest::qWaitForWindowExposed(&browser));QVERIFY(browser.navigate(m_settings.path()));
        auto *path=browser.findChild<PathBar *>();QVERIFY(path);auto &bar=*path;
        class Frames final:public QObject {public:PathBar *bar;QList<QRect> bodies,lists;
            bool eventFilter(QObject *object,QEvent *event)override{
                if(event->type()==QEvent::Paint)if(auto *menu=dynamic_cast<AppMenu *>(object);menu&&menu->parentWidget()==bar){
                    bodies.append(QRect(menu->mapToGlobal(menu->bodyRect().topLeft()),menu->bodyRect().size()));
                    if(auto *list=menu->findChild<MenuList *>("fileBookmarksList"))lists.append(QRect(list->mapToGlobal(QPoint()),list->size()));
                }
                return false;
            }
        } frames;frames.bar=&bar;qApp->installEventFilter(&frames);bar.setEditing(true);QTRY_VERIFY(!frames.bodies.isEmpty());QTest::qWait(250);
        const auto expected=bar.mapToGlobal(QPoint(0,bar.height()));
        for(const auto &body:frames.bodies){QCOMPARE(body.topLeft(),expected);QCOMPARE(body.width(),bar.width());}
        QVERIFY(!frames.lists.isEmpty());for(const auto &list:frames.lists){QVERIFY(list.left()>=expected.x());QVERIFY(list.right()<expected.x()+bar.width());QCOMPARE(list.left(),frames.lists.first().left());QCOMPARE(list.width(),frames.lists.first().width());}
    }
    void editablePopupSurvivesDeferredDescendantRetirement(){
        QWidget host;host.resize(650,450);TextInput input(&host);input.setGeometry(20,20,500,40);host.show();QVERIFY(QTest::qWaitForWindowExposed(&host));
        AppMenu menu(&host);auto *body=new QWidget(&menu);menu.addContentWidget(body);menu.setInputAnchor(&input);menu.popup({100,100});QVERIFY(QTest::qWaitForWindowExposed(&menu));
        for(int cycle=0;cycle<12;++cycle){
            auto *branch=new QWidget(body);
            for(int row=0;row<4;++row){auto *container=new QWidget(branch);new QLabel("one",container);new QLabel("two",container);new QLabel("three",container);}
            QPointer<QWidget> retired=branch;branch->deleteLater();QCoreApplication::sendPostedEvents(nullptr,QEvent::DeferredDelete);QVERIFY(retired.isNull());QVERIFY(menu.isVisible());
        }
        QTest::keyClicks(&menu,"still alive");QCOMPARE(input.text(),QString("still alive"));QTest::qWait(1200);QVERIFY(menu.isVisible());
    }
    void replacingMissingBookmarkContinuesTheOriginalOpen_data(){
        QTest::addColumn<bool>("folder");QTest::addColumn<bool>("separate");
        for(bool folder:{false,true})for(bool separate:{false,true})QTest::newRow(qPrintable(QString("folder-%1-separate-%2").arg(folder).arg(separate)))<<folder<<separate;
    }
    void replacingMissingBookmarkContinuesTheOriginalOpen(){
        QFETCH(bool,folder);QFETCH(bool,separate);QTemporaryDir files,preferences;
        const auto restorePreferences=qScopeGuard([&]{RuntimePaths::initialize(m_settings.path(),false);});QVERIFY(RuntimePaths::initialize(preferences.path(),false));
        const auto chosen=files.filePath(folder?"replacement-folder":"replacement.txt"),missing=files.filePath("missing");
        if(folder)QVERIFY(QDir().mkdir(chosen));else {QFile file(chosen);QVERIFY(file.open(QIODevice::WriteOnly));}
        auto *store=FileBookmarks::addresses();QVERIFY(store->add({{missing,missing,folder}}));
        QWidget host,anchor(&host);host.resize(900,700);anchor.setGeometry(20,20,40,30);host.show();QVERIFY(QTest::qWaitForWindowExposed(&host));
        QString opened;bool route=false;
        QPointer<AppMenu> menu=showFileBookmarksMenu(&host,&anchor,[&](const QString &path,bool){opened=path;route=false;},[&](const QString &path,bool){opened=path;route=true;},{},store);
        QVERIFY(QTest::qWaitForWindowExposed(menu));auto *view=menu->findChild<MenuList *>("fileBookmarksList");QVERIFY(view);QModelIndex target;
        for(int row=0;row<view->model()->rowCount();++row){const auto index=view->model()->index(row,0);if(LocalFiles::pathIdentity(index.data(Qt::UserRole).toMap().value("path").toString())==LocalFiles::pathIdentity(missing))target=index;}
        QVERIFY(target.isValid());view->scrollTo(target);view->doItemsLayout();moveThroughWindow(view->viewport(),view->visualRect(target).center());view->reconcilePointer(view->viewport()->mapToGlobal(view->visualRect(target).center()));QVERIFY(view->pointerOver(target));view->activate(target);
        if(separate){auto *row=view->indexWidget(target);QVERIFY(row);auto *open=row->findChild<QAbstractButton *>("openBookmarkInNewWindow");QVERIFY(open);open->click();}
        else QTest::mouseClick(view->viewport(),Qt::LeftButton,Qt::NoModifier,view->visualRect(target).center());
        AppDialog *dialog=nullptr;QTRY_VERIFY((dialog=host.findChild<AppDialog *>("sharedDialogOverlay")));QVERIFY(opened.isEmpty());
        class Picker final:public QObject {
        public:QString path;bool seen=false;
            bool eventFilter(QObject *object,QEvent *event)override{
                if(event->type()==QEvent::Show)if(auto *picker=qobject_cast<QFileDialog *>(object);picker&&!seen){
                    seen=true;const QPointer<QFileDialog> live=picker;
                    QMetaObject::invokeMethod(picker,[live,path=path]{if(!live)return;live->setDirectory(QFileInfo(path).absolutePath());live->selectFile(path);QMetaObject::invokeMethod(live,"accept",Qt::QueuedConnection);},Qt::QueuedConnection);
                }return false;
            }
        } picker;picker.path=chosen;qApp->installEventFilter(&picker);
        const bool nativeDialogs=QApplication::testAttribute(Qt::AA_DontUseNativeDialogs);
        const auto restore=qScopeGuard([&]{QApplication::setAttribute(Qt::AA_DontUseNativeDialogs,nativeDialogs);});
        QApplication::setAttribute(Qt::AA_DontUseNativeDialogs,true);
        auto *replace=dialog->findChild<QAbstractButton *>("dialogAcceptButton");QVERIFY(replace);replace->click();
        QVERIFY(picker.seen);QTRY_COMPARE(LocalFiles::pathIdentity(opened),LocalFiles::pathIdentity(chosen));QCOMPARE(route,separate);
    }
    void interactiveGeometryRejectsOverlapsAndEscapedCommandSlots(){
        QWidget host;host.resize(300,150);QPushButton one("one",&host),two("two",&host);one.setGeometry(10,10,80,35);two.setGeometry(50,10,80,35);host.show();QVERIFY(QTest::qWaitForWindowExposed(&host));
        InteractiveGeometryProbe overlap(&host);overlap.sample();QVERIFY(overlap.failure.contains("overlap"));
        two.move(220,10);two.resize(100,35);InteractiveGeometryProbe escape(&host);escape.sample();QVERIFY(escape.failure.contains("exceeds"));
        two.setGeometry(110,10,80,35);InteractiveGeometryProbe valid(&host);valid.sample();QVERIFY(valid.failure.isEmpty());
        QAbstractScrollArea scrolling;scrolling.resize(300,150);scrolling.show();QVERIFY(QTest::qWaitForWindowExposed(&scrolling));
        auto *viewport=scrolling.viewport();auto *bar=scrolling.verticalScrollBar();bar->setRange(0,100);
        QPushButton clipped("clipped",viewport);clipped.setGeometry(10,viewport->height()-12,80,35);clipped.show();
        InteractiveGeometryProbe visibleClip(&scrolling);visibleClip.sample();QVERIFY(visibleClip.failure.isEmpty());
        QPushButton overlapClip("overlap",viewport);overlapClip.setGeometry(50,viewport->height()-9,80,35);overlapClip.show();
        InteractiveGeometryProbe overlapAtEdge(&scrolling);overlapAtEdge.sample();QVERIFY(overlapAtEdge.failure.contains("overlap"));overlapClip.hide();
        clipped.move(-1,viewport->height()-12);InteractiveGeometryProbe horizontalEscape(&scrolling);horizontalEscape.sample();QVERIFY(horizontalEscape.failure.contains("exceeds"));
        clipped.move(10,viewport->height()-12);bar->setValue(bar->maximum());InteractiveGeometryProbe settledEscape(&scrolling);settledEscape.sample();QVERIFY(settledEscape.failure.contains("exceeds"));
    }
    void computerBookmarkRowsNeverAllocateAliasActions(){
        auto *store=FileBookmarks::instance();
        for(const auto &item:store->rows()){const auto row=item.toMap();if(row.value("id")=="system-computer"&&!row.value("expanded").toBool())QVERIFY(store->toggle("system-computer"));}
        QWidget host,anchor(&host);host.resize(900,700);anchor.setGeometry(20,20,40,30);host.show();QVERIFY(QTest::qWaitForWindowExposed(&host));
        QPointer<AppMenu> menu=showFileBookmarksMenu(&host,&anchor,{},[](const QString &,bool){});QVERIFY(QTest::qWaitForWindowExposed(menu));
        auto *view=menu->findChild<MenuList *>("fileBookmarksList");QVERIFY(view);int checked=0;
        for(int row=0;row<view->model()->rowCount();++row){const auto index=view->model()->index(row,0);if(index.data(Qt::UserRole).toMap().value("parent")!="system-computer")continue;
            view->scrollTo(index);view->doItemsLayout();moveThroughWindow(view->viewport(),view->visualRect(index).center());view->reconcilePointer(view->viewport()->mapToGlobal(view->visualRect(index).center()));view->activate(index);
            auto *editor=view->indexWidget(index);QVERIFY(editor);QVERIFY(!editor->findChild<QAbstractButton *>("renameBookmark"));QVERIFY(editor->findChild<QAbstractButton *>("openBookmarkInNewWindow"));++checked;
        }
        QVERIFY(checked>0);menu->close();
    }
    void addressBookmarkDefaultPlacementNeverCreatesAnImplicitGroup(){
        QTemporaryDir preferences,files;const auto restore=qScopeGuard([&]{RuntimePaths::initialize(m_settings.path(),false);});QVERIFY(RuntimePaths::initialize(preferences.path(),false));
        auto *store=FileBookmarks::addresses();QVERIFY(store->rows().isEmpty());QVERIFY(store->addToGroup({{files.path(),files.path(),true}}));QVERIFY(store->userGroups().isEmpty());QCOMPARE(store->rows().size(),1);QVERIFY(store->rows().first().toMap().value("parent").toString().isEmpty());
        QVERIFY(store->addGroup("Explicit group"));const auto id=store->userGroups().first().toMap().value("id").toString();QVERIFY(store->addToGroup({{files.filePath("inside"),"inside",true}},id));
        QVERIFY(store->addToGroup({{files.filePath("outside"),"outside",true}}));QCOMPARE(store->userGroups().size(),1);
        bool root=false,grouped=false;for(const auto &item:store->rows()){const auto row=item.toMap();if(row.value("name")=="outside")root=row.value("parent").toString().isEmpty();if(row.value("name")=="inside")grouped=row.value("parent")==id;}QVERIFY(root);QVERIFY(grouped);
    }
    void ordinaryBookmarkAliasUsesTheExistingInlineEditor(){
        auto *store=FileBookmarks::instance();QTemporaryDir files;QVERIFY(store->add({{files.path(),"Alias before",true}}));
        QStringList collapsed;for(const auto &item:store->rows()){const auto entry=item.toMap();if(entry.value("kind")=="group"&&!entry.value("expanded").toBool())collapsed.append(entry.value("id").toString());}for(const auto &id:collapsed)QVERIFY(store->toggle(id));
        QWidget host,anchor(&host);host.resize(900,700);anchor.setGeometry(20,20,40,30);host.show();QVERIFY(QTest::qWaitForWindowExposed(&host));
        QPointer<AppMenu> menu=showFileBookmarksMenu(&host,&anchor,{},[](const QString &,bool){});QVERIFY(QTest::qWaitForWindowExposed(menu));
        auto *view=menu->findChild<MenuList *>("fileBookmarksList");QVERIFY(view);QModelIndex index;
        for(int row=0;row<view->model()->rowCount();++row)if(LocalFiles::pathIdentity(view->model()->index(row,0).data(Qt::UserRole).toMap().value("path").toString())==LocalFiles::pathIdentity(files.path()))index=view->model()->index(row,0);
        QVERIFY(index.isValid());view->scrollTo(index);moveThroughWindow(view->viewport(),view->visualRect(index).center());auto *row=view->indexWidget(index);QVERIFY(row);
        auto *alias=row->findChild<QAbstractButton *>("renameBookmark");QVERIFY(alias);alias->click();QCoreApplication::sendPostedEvents(nullptr,QEvent::DeferredDelete);
        auto *editor=row->findChild<QLineEdit *>("bookmarkRename");QVERIFY(editor);QVERIFY(!row->findChild<QAbstractButton *>("renameBookmark"));QVERIFY(!row->findChild<QAbstractButton *>("removeBookmark"));
        editor->setText("Alias after");QTest::keyClick(editor,Qt::Key_Return);QTRY_COMPARE(index.data(Qt::UserRole).toMap().value("name").toString(),QString("Alias after"));menu->close();
    }
    void bookmarkContextCopiesPathAndShowsToast(){
        auto *store=FileBookmarks::instance();QTemporaryDir files;QVERIFY(store->add({{files.path(),"Copy target",true}}));
        QWidget host,anchor(&host);host.resize(900,700);anchor.setGeometry(20,20,40,30);host.show();QVERIFY(QTest::qWaitForWindowExposed(&host));
        QPointer<AppMenu> menu=showFileBookmarksMenu(&host,&anchor,{},[](const QString &,bool){});QVERIFY(QTest::qWaitForWindowExposed(menu));
        auto *view=menu->findChild<MenuList *>("fileBookmarksList");QVERIFY(view);QModelIndex index;
        for(int row=0;row<view->model()->rowCount();++row){const auto item=view->model()->index(row,0);if(LocalFiles::pathIdentity(item.data(Qt::UserRole).toMap().value("path").toString())==LocalFiles::pathIdentity(files.path()))index=item;}
        QVERIFY(index.isValid());const auto storedPath=index.data(Qt::UserRole).toMap().value("path").toString();view->scrollTo(index);view->doItemsLayout();bool triggered=false;
        QTimer::singleShot(0,&host,[&]{for(auto *popup:QApplication::topLevelWidgets())if(auto *context=dynamic_cast<AppMenu *>(popup))if(auto *action=context->findChild<QAction *>("copyBookmarkPath"))for(auto *button:context->findChildren<QAbstractButton *>())if(dynamic_cast<ActionButton *>(button)&&button->text()==action->text()){triggered=true;button->click();return;}});
        QTimer::singleShot(3000,&host,[]{if(auto *popup=QApplication::activePopupWidget())popup->close();});
        emit view->customContextMenuRequested(view->visualRect(index).center());
        QVERIFY(triggered);QCOMPARE(QApplication::clipboard()->text(),FileOperations::clipboardPaths({storedPath}));
        QTRY_VERIFY(host.findChild<QObject *>("sharedCommandToast"));
    }
    void addressEditorContextMenuRetainsItsEditorAcrossRepeatedPopupSessions(){
        PathBar bar;bar.resize(600,45);bar.setAddress("C:/editable-address");bar.show();
        QVERIFY(QTest::qWaitForWindowExposed(&bar));bar.setEditing(true);
        QPointer<TextInput> editor=bar.editor();
        for(int cycle=0;cycle<8;++cycle){
            const auto point=editor->rect().center();
            QPointer<QMenu> addresses=bar.findChild<QMenu *>("addressBookmarksMenu");
            const auto global=editor->mapToGlobal(point);
            auto *native=addresses&&addresses->isVisible()?addresses->windowHandle():bar.windowHandle();
            m_input.mouse(native,QEvent::MouseButtonPress,native->mapFromGlobal(global),Qt::RightButton,Qt::RightButton);
            m_input.mouse(bar.windowHandle(),QEvent::MouseButtonRelease,bar.mapFromGlobal(global),Qt::RightButton,Qt::NoButton);
            QCoreApplication::processEvents();
            QVERIFY(editor);QVERIFY(editor->isVisible());
            auto *popup=QApplication::activePopupWidget();QVERIFY(popup);
            QVERIFY(popup!=bar.findChild<QMenu *>("addressBookmarksMenu"));
            popup->close();QCoreApplication::sendPostedEvents(nullptr,QEvent::DeferredDelete);
            QVERIFY(editor);QVERIFY(editor->isVisible());
            editor->setFocus();QTest::keyClicks(editor,"x");
            QVERIFY(editor->text().endsWith('x'));
            auto *more=bar.findChild<QAbstractButton *>("addressBookmarksButton");QVERIFY(more);more->click();
        }
    }
    void editablePopupRoutesGrabbedPointerBackToItsExternalEditor(){
        PathBar bar;bar.resize(600,45);bar.setAddress("C:/editable-address");bar.show();
        QVERIFY(QTest::qWaitForWindowExposed(&bar));bar.setEditing(true);
        auto *editor=bar.editor();QPointer<AppMenu> menu=dynamic_cast<AppMenu *>(bar.findChild<QMenu *>("addressBookmarksMenu"));
        QVERIFY(menu);QVERIFY(QTest::qWaitForWindowExposed(menu));
        const auto menuCursor=Qt::ArrowCursor;
        const QPoint global=editor->mapToGlobal(QPoint(editor->textMargins().left()+editor->fontMetrics().horizontalAdvance("C:/edi"),editor->height()/2));
        const auto send=[&](QEvent::Type type,Qt::MouseButton button,Qt::MouseButtons buttons){
            QMouseEvent event(type,QPointF(menu->mapFromGlobal(global)),QPointF(global),button,buttons,Qt::NoModifier);
            QApplication::sendEvent(menu,&event);
        };
        send(QEvent::MouseMove,Qt::NoButton,Qt::NoButton);QCOMPARE(menu->cursor().shape(),editor->cursor().shape());
        send(QEvent::MouseButtonPress,Qt::LeftButton,Qt::LeftButton);
        send(QEvent::MouseButtonRelease,Qt::LeftButton,Qt::NoButton);
        QVERIFY(editor->isVisible());QVERIFY(menu->isVisible());QVERIFY(!editor->hasSelectedText());QVERIFY(editor->cursorPosition()>0);QVERIFY(editor->cursorPosition()<editor->text().size());
        send(QEvent::MouseButtonPress,Qt::LeftButton,Qt::LeftButton);
        const auto outside=editor->mapToGlobal(QPoint(editor->width()+25,editor->height()/2));
        QMouseEvent move(QEvent::MouseMove,QPointF(menu->mapFromGlobal(outside)),QPointF(outside),Qt::NoButton,Qt::LeftButton,Qt::NoModifier);
        QApplication::sendEvent(menu,&move);QVERIFY(editor->hasSelectedText());
        QMouseEvent release(QEvent::MouseButtonRelease,QPointF(menu->mapFromGlobal(outside)),QPointF(outside),Qt::LeftButton,Qt::NoButton,Qt::NoModifier);
        QApplication::sendEvent(menu,&release);QVERIFY(editor->isVisible());QVERIFY(menu->isVisible());
        send(QEvent::MouseButtonPress,Qt::LeftButton,Qt::LeftButton);send(QEvent::MouseButtonRelease,Qt::LeftButton,Qt::NoButton);
        const auto text=editor->text();QTest::keyClicks(menu,"x");QCOMPARE(editor->text().size(),text.size()+1);
        auto *more=bar.findChild<QAbstractButton *>("addressBookmarksButton");QVERIFY(more);
        const auto toggle=more->mapToGlobal(more->rect().center());
        QMouseEvent close(QEvent::MouseButtonPress,QPointF(menu->mapFromGlobal(toggle)),QPointF(toggle),Qt::LeftButton,Qt::LeftButton,Qt::NoModifier);
        QApplication::sendEvent(menu,&close);QVERIFY(!menu->isVisible());QVERIFY(!more->isDown());
        QMouseEvent closeRelease(QEvent::MouseButtonRelease,QPointF(menu->mapFromGlobal(toggle)),QPointF(toggle),Qt::LeftButton,Qt::NoButton,Qt::NoModifier);
        QApplication::sendEvent(menu,&closeRelease);QVERIFY(!menu->isVisible());QVERIFY(editor->isVisible());
        QCOMPARE(editor->text().size(),text.size()+1);QCOMPARE(menu->cursor().shape(),menuCursor);
    }
    void editablePopupKeepsTextCompositionAndNavigationWithItsInputOwner(){
        QWidget host;host.resize(600,400);TextInput editor(&host);editor.setGeometry(20,20,500,40);editor.setConsumeSubmitKeys();host.show();QVERIFY(QTest::qWaitForWindowExposed(&host));editor.setFocus();
        AppMenu menu(&host);auto *view=new MenuList(&menu);auto *model=new QStandardItemModel(view);model->appendRow(new QStandardItem("First"));model->appendRow(new QStandardItem("Second"));view->setCommandModel(model);menu.addContentWidget(view);menu.setInputAnchor(&editor);
        QSignalSpy submitted(&editor,&QLineEdit::returnPressed),activated(view,&QAbstractItemView::activated);
        menu.popup(editor.mapToGlobal(QPoint(0,editor.height())));QVERIFY(QTest::qWaitForWindowExposed(&menu));
        QTest::keyClicks(&menu,"typed");QCOMPARE(editor.text(),QString("typed"));QVERIFY(editor.hasFocus());
        editor.setCursorPosition(2);QTest::keyClick(&menu,Qt::Key_Up);QCOMPARE(editor.cursorPosition(),0);QVERIFY(menu.isVisible());
        QTest::keyClick(&menu,Qt::Key_Down);QCOMPARE(editor.cursorPosition(),editor.text().size());QVERIFY(!view->selectionPainted(view->currentIndex()));
        QTest::keyClicks(&menu,"x");QCOMPARE(editor.text(),QString("typedx"));QVERIFY(!view->selectionPainted(view->currentIndex()));QCOMPARE(activated.count(),0);
        QInputMethodEvent preedit(QString::fromUtf16(u"\u6d4b"),{});QApplication::sendEvent(&menu,&preedit);QVERIFY(editor.property("sharedInputComposing").toBool());
        QTest::keyClick(&menu,Qt::Key_Return);QCOMPARE(submitted.count(),0);QVERIFY(menu.isVisible());
        QInputMethodEvent commit;commit.setCommitString(QString::fromUtf16(u"\u6d4b"));QApplication::sendEvent(&menu,&commit);QVERIFY(!editor.property("sharedInputComposing").toBool());QVERIFY(editor.text().endsWith(QString::fromUtf16(u"\u6d4b")));
        QTest::keyClick(&menu,Qt::Key_Return);QCOMPARE(submitted.count(),1);QVERIFY(!menu.isVisible());QCOMPARE(activated.count(),0);
        menu.popup(editor.mapToGlobal(QPoint(0,editor.height())));QVERIFY(QTest::qWaitForWindowExposed(&menu));QTest::keyClick(view,Qt::Key_Down);QVERIFY(view->currentIndex().isValid());QVERIFY(view->selectionPainted(view->currentIndex()));QTest::keyClick(view,Qt::Key_Return);QCOMPARE(activated.count(),1);QCOMPARE(submitted.count(),1);menu.close();
    }
    void addressEditorArrowsStayInTextWhenBookmarksAreOpen(){
        const auto previous=RuntimePaths::userData("fileBrowser/addressBookmarks");
        const QVariant empty=QVariantMap{{"version",2},{"entries",QVariantList{}}};
        const auto restore=qScopeGuard([&]{RuntimePaths::setUserData("fileBrowser/addressBookmarks",previous.isValid()?previous:empty);});
        QVERIFY(RuntimePaths::setUserData("fileBrowser/addressBookmarks",empty));
        QTemporaryDir directory;QVERIFY(directory.isValid());
        QVERIFY(FileBookmarks::addresses()->addToGroup({{directory.path(),"Fixture",true}}));
        PathBar bar;bar.resize(600,45);bar.setAddress(directory.path());bar.show();QVERIFY(QTest::qWaitForWindowExposed(&bar));bar.setEditing(true);
        auto *editor=bar.editor();QVERIFY(editor);auto *menu=dynamic_cast<AppMenu *>(bar.findChild<QMenu *>("addressBookmarksMenu"));
        QVERIFY(menu);QVERIFY(QTest::qWaitForWindowExposed(menu));auto *view=menu->findChild<MenuList *>("fileBookmarksList");QVERIFY(view);QVERIFY(view->model()->rowCount()>0);
        editor->setCursorPosition(2);QTest::keyClick(editor,Qt::Key_Up);QCOMPARE(editor->cursorPosition(),0);QVERIFY(menu->isVisible());
        QTest::keyClick(menu,Qt::Key_Down);QCOMPARE(editor->cursorPosition(),editor->text().size());QVERIFY(menu->isVisible());
        QTest::keyClick(view,Qt::Key_Down);QVERIFY(view->currentIndex().isValid());QVERIFY(view->selectionPainted(view->currentIndex()));
        QInputMethodEvent preedit(QString::fromUtf16(u"\u6d4b"),{});QApplication::sendEvent(editor,&preedit);QVERIFY(editor->property("sharedInputComposing").toBool());
        const auto selected=view->currentIndex();QTest::keyClick(menu,Qt::Key_Down);QVERIFY(menu->isVisible());QVERIFY(editor->property("sharedInputComposing").toBool());QCOMPARE(view->currentIndex(),selected);
        QInputMethodEvent commit;commit.setCommitString(QString::fromUtf16(u"\u6d4b"));QApplication::sendEvent(editor,&commit);QVERIFY(!editor->property("sharedInputComposing").toBool());menu->close();
    }
    void visibleCommandReorderDoesNotPublishIntermediateMenuSizes(){
        class Sizes final:public QObject {public:QList<QSize> values;bool eventFilter(QObject *object,QEvent *event)override{if(event->type()==QEvent::Resize)values.append(static_cast<QWidget *>(object)->size());return false;}} sizes;
        AppMenu menu;
        for(const auto *id:{"a","b","divider","c","d"}){
            if(QString(id)=="divider"){menu.addSeparator();continue;}
            auto *action=QString(id)=="b"?menu.addSubMenu(id)->menuAction():menu.addAction(id);action->setObjectName(id);menu.presentCommand(action);
        }
        menu.setRowOrder({"a","b","c","d"},[](QStringList){});menu.popup({120,120});QVERIFY(QTest::qWaitForWindowExposed(&menu));
        const auto original=menu.size();menu.installEventFilter(&sizes);
        for(int cycle=0;cycle<6;++cycle){QVERIFY(menu.moveRow(cycle%2?"a":"b",cycle%2?"b":"a"));QCOMPARE(menu.size(),original);}
        for(const auto &size:sizes.values)QCOMPARE(size,original);
    }
    void addressFavoritesReuseTheBookmarkMenuAndKeepTheirOwnCollection(){
        const auto previous=RuntimePaths::userData("fileBrowser/addressBookmarks");
        const QVariant empty=QVariantMap{{"version",2},{"entries",QVariantList{}}};
        const auto restore=qScopeGuard([&]{RuntimePaths::setUserData("fileBrowser/addressBookmarks",previous.isValid()?previous:empty);});
        QVERIFY(RuntimePaths::setUserData("fileBrowser/addressBookmarks",empty));
        auto *store=FileBookmarks::addresses();QVERIFY(store->rows().isEmpty());QVERIFY(!store->includesSystemLocations());
        const auto ordinaryCount=FileBookmarks::instance()->entries().size();
        QTemporaryDir directory;QVERIFY(directory.isValid());QDir root(directory.path());QVERIFY(root.mkdir("first"));QVERIFY(root.mkdir("second"));
        PathBar bar;bar.resize(500,45);bar.setAddress(root.filePath("first"));bar.show();QVERIFY(QTest::qWaitForWindowExposed(&bar));QVERIFY(!bar.findChild<QAbstractButton *>("addressBookmarksButton"));bar.setEditing(true);
        auto *more=bar.findChild<QAbstractButton *>("addressBookmarksButton");QVERIFY(dynamic_cast<ActionButton *>(more));QVERIFY(bar.editor()->rect().contains(more->geometry()));
        QSignalSpy submitted(&bar,&PathBar::addressSubmitted),newWindow(&bar,&PathBar::openInNewWindowRequested);
        const auto open=[&]()->AppMenu *{bar.setEditing(true);for(auto *candidate:bar.findChildren<QMenu *>())if(candidate->objectName()=="addressBookmarksMenu"&&candidate->isVisible())return dynamic_cast<AppMenu *>(candidate);auto *button=bar.findChild<QAbstractButton *>("addressBookmarksButton");if(button)button->click();for(auto *candidate:bar.findChildren<QMenu *>())if(candidate->objectName()=="addressBookmarksMenu"&&candidate->isVisible())return dynamic_cast<AppMenu *>(candidate);return nullptr;};
        QPointer<AppMenu> menu=open();QVERIFY(menu);QVERIFY(QTest::qWaitForWindowExposed(menu));
        auto *view=menu->findChild<MenuList *>("fileBookmarksList");QVERIFY(!view);
        QVERIFY(!menu->findChild<QAbstractButton *>("toggleQuickAccess"));QVERIFY(!menu->findChild<QAction *>("toggleQuickAccessAction"));
        auto *plus=menu->findChild<QAbstractButton *>("addBookmarkGroup");QVERIFY(plus);QVERIFY(!menu->findChild<QLabel *>("emptyBookmarksMessage"));
        QCOMPARE(open(),menu.data());plus->click();view=menu->findChild<MenuList *>("fileBookmarksList");QVERIFY(view);auto *groupEditor=menu->findChild<QLineEdit *>("bookmarkRename");QVERIFY(groupEditor);groupEditor->setText("Addresses");QTest::keyClick(groupEditor,Qt::Key_Return);QCOMPARE(store->userGroups().size(),1);
        QCOMPARE(menu->bodyRect().width(),bar.editor()->width());
        QCOMPARE(menu->mapToGlobal(menu->bodyRect().topLeft()),bar.editor()->mapToGlobal(QPoint(0,bar.editor()->height())));
        bar.editor()->setText(root.filePath("second"));
        auto *copy=menu->findChild<QAbstractButton *>("copyBookmarkAddress"),*paste=menu->findChild<QAbstractButton *>("pasteBookmarkAddress");
        QVERIFY(copy&&paste);QCOMPARE(copy->size(),paste->size());QVERIFY(copy->geometry().right()<paste->geometry().left());
        copy->click();QCOMPARE(QApplication::clipboard()->text(),root.filePath("second"));QVERIFY(menu->isVisible());
        auto *current=dynamic_cast<ActionButton *>(menu->findChild<QAbstractButton *>("bookmarkCurrentDirectory"));QVERIFY(current);current->click();
        QCOMPARE(store->entries().size(),1);QCOMPARE(FileBookmarks::instance()->entries().size(),ordinaryCount);
        QVERIFY(store->entries().first().path.endsWith("/second"));QCOMPARE(store->userGroups().size(),1);
        QVERIFY(store->addToGroup({{root.filePath("first"),"First",true}}));QCOMPARE(store->entries().size(),2);
        QCOMPARE(view->model()->rowCount(),3);
        auto *model=view->model();QModelIndex first,second;
        for(int row=0;row<model->rowCount();++row){const auto index=model->index(row,0);const auto path=index.data(Qt::ToolTipRole).toString();if(path.endsWith("/first"))first=index;if(path.endsWith("/second"))second=index;}
        QVERIFY(first.isValid());QVERIFY(second.isValid());const int destination=first.row();const auto id=second.data(Qt::UserRole).toMap().value("id").toString();
        std::unique_ptr<QMimeData> data(model->mimeData({second}));QVERIFY(model->dropMimeData(data.get(),Qt::MoveAction,first.row(),0,{}));
        QMimeData foreign;foreign.setData("application/x-crf-bookmark",QJsonDocument(QJsonObject{{"collection",FileBookmarks::instance()->collectionId()},{"id",id}}).toJson(QJsonDocument::Compact));
        QVERIFY(!model->canDropMimeData(&foreign,Qt::MoveAction,0,0,{}));
        QVERIFY(store->rows().at(destination).toMap().value("id").toString()==id);
        menu->close();QCoreApplication::sendPostedEvents(nullptr,QEvent::DeferredDelete);QVERIFY(menu.isNull());
        menu=open();QVERIFY(menu);QVERIFY(QTest::qWaitForWindowExposed(menu));view=menu->findChild<MenuList *>("fileBookmarksList");QVERIFY(view);
        first=view->model()->index(destination,0);QCOMPARE(first.data(Qt::UserRole).toMap().value("id").toString(),id);
        view->reconcilePointer(view->viewport()->mapToGlobal(view->visualRect(first).center()));view->activate(first);
        QVERIFY(view->indexWidget(first));QVERIFY(view->indexWidget(first)->findChild<QAbstractButton *>("removeBookmark"));QVERIFY(!view->indexWidget(first)->findChild<QAbstractButton *>("renameBookmark"));
        auto *separate=view->indexWidget(first)->findChild<QAbstractButton *>("openBookmarkInNewWindow");QVERIFY(separate);separate->click();QTRY_COMPARE(newWindow.count(),1);QCOMPARE(submitted.count(),0);QCoreApplication::sendPostedEvents(nullptr,QEvent::DeferredDelete);
        menu=open();QVERIFY(menu);view=menu->findChild<MenuList *>("fileBookmarksList");QVERIFY(view);first=view->model()->index(destination,0);
        const auto expectedAddress=first.data(Qt::ToolTipRole).toString();
        QTest::mouseClick(view->viewport(),Qt::LeftButton,Qt::NoModifier,view->visualRect(first).center());QTRY_COMPARE(submitted.count(),1);
        QCOMPARE(submitted.first().first().toString(),expectedAddress);
        QCOMPARE(bar.editor()->text(),submitted.first().first().toString());QCoreApplication::sendPostedEvents(nullptr,QEvent::DeferredDelete);
        menu=open();QVERIFY(menu);QList<FileBookmarks::Entry> additions;for(int i=0;i<10;++i){const auto path=root.filePath(QString("extra-%1").arg(i));QVERIFY(QDir().mkpath(path));additions.append({path,path,true});}QVERIFY(store->addToGroup(additions));
        view=menu->findChild<MenuList *>("fileBookmarksList");QCOMPARE(view->sizeHint().height(),6*view->sizeHintForRow(0));QTRY_VERIFY(view->verticalScrollBar()->maximum()>0);
        bar.setEditing(false);QCoreApplication::sendPostedEvents(nullptr,QEvent::DeferredDelete);QVERIFY(!bar.findChild<QAbstractButton *>("addressBookmarksButton"));QVERIFY(!bar.findChild<QAction *>("addressBookmarksAction"));
    }
    void embeddedRowsUseTheOrdinaryMenuOuterInset(){
        const int oldScale=Theme::scalePercent();
        const auto restore=qScopeGuard([&]{Theme::setScalePercent(oldScale);});
        for(int scale:{85,100,150}){
            Theme::setScalePercent(scale);
            AppMenu ordinary;auto *command=ordinary.addAction("Command");ordinary.popup({100,100});
            QVERIFY(QTest::qWaitForWindowExposed(&ordinary));
            const QRect reference=ordinary.actionGeometry(command);const QRect panel=ordinary.bodyRect();
            const QMargins expected(reference.left()-panel.left(),reference.top()-panel.top(),panel.right()-reference.right(),panel.bottom()-reference.bottom());
            ordinary.close();
            AppMenu embedded;MenuList *list=new MenuList(&embedded);QStandardItemModel model;
            model.appendRow(new QStandardItem("Command"));list->setCommandModel(&model);embedded.addContentWidget(list);embedded.popup({100,100});
            QVERIFY(QTest::qWaitForWindowExposed(&embedded));
            const QRect row(list->viewport()->mapTo(&embedded,list->visualRect(model.index(0,0)).topLeft()),list->visualRect(model.index(0,0)).size());
            const auto body=embedded.bodyRect();
            const QMargins actual(row.left()-body.left(),row.top()-body.top(),body.right()-row.right(),body.bottom()-row.bottom());
            qInfo()<<"menu-outer-insets"<<scale<<expected<<actual;
            QCOMPARE(actual,expected);embedded.close();
        }
    }
    void listMenuHighlightReachesTheOrdinaryMenuInset(){
        const auto changed=[](const QImage &before,const QImage &after){QRect bounds;for(int y=0;y<before.height();++y)for(int x=0;x<before.width();++x)if(before.pixel(x,y)!=after.pixel(x,y))bounds=bounds.united(QRect(x,y,1,1));return bounds;};
        AppMenu ordinary;auto *command=ordinary.addAction("Command");ordinary.popup({100,100});QVERIFY(QTest::qWaitForWindowExposed(&ordinary));
        ordinary.setActiveAction(nullptr);const auto before=ordinary.grab().toImage();ordinary.setActiveAction(command);const auto nativeInk=changed(before,ordinary.grab().toImage());
        QVERIFY(!nativeInk.isEmpty());const qreal dpr=before.devicePixelRatio();const qreal reference=nativeInk.left()/dpr-ordinary.bodyRect().left();ordinary.close();
        AppMenu embedded;auto *list=new MenuList(&embedded);auto *model=new QStandardItemModel(list);model->appendRow(new QStandardItem("Command"));list->setCommandModel(model);embedded.addContentWidget(list);embedded.popup({100,100});QVERIFY(QTest::qWaitForWindowExposed(&embedded));
        const auto idle=embedded.grab().toImage();const auto index=model->index(0,0);list->reconcilePointer(list->viewport()->mapToGlobal(list->visualRect(index).center()));
        const auto listInk=changed(idle,embedded.grab().toImage());QVERIFY(!listInk.isEmpty());
        const qreal actual=listInk.left()/idle.devicePixelRatio()-embedded.bodyRect().left();
        QVERIFY2(qAbs(actual-reference)<.9,qPrintable(QString("ordinary=%1 list=%2").arg(reference).arg(actual)));embedded.close();
    }
    void pendingPopupRequestsCancelOnInputAndHostRetirement(){
        QWidget host;host.resize(300,200);host.show();QVERIFY(QTest::qWaitForWindowExposed(&host));
        QPointer<QObject> pending=AppMenu::deferredRequest(&host);QVERIFY(pending);
        QTest::mousePress(&host,Qt::LeftButton,Qt::NoModifier,QPoint(100,100));QVERIFY(!pending||pending->property("cancelled").toBool());QTest::mouseRelease(&host,Qt::LeftButton);
        QCoreApplication::sendPostedEvents(nullptr,QEvent::DeferredDelete);QVERIFY(pending.isNull());
        pending=AppMenu::deferredRequest(&host);host.hide();QCoreApplication::sendPostedEvents(nullptr,QEvent::DeferredDelete);QVERIFY(pending.isNull());
    }
    void commandSubmenuSwitchRetiresItsSiblingAndPlainCommandClosesIt(){
        AppMenu menu;auto *first=menu.addSubMenu("First");first->menuAction()->setObjectName("firstBranch");first->addAction("First leaf");menu.presentCommand(first->menuAction());
        auto *second=menu.addSubMenu("Second");second->menuAction()->setObjectName("secondBranch");second->addAction("Second leaf");menu.presentCommand(second->menuAction());
        auto *plain=menu.addAction("Plain");plain->setObjectName("plainCommand");menu.presentCommand(plain);
        menu.popup(QPoint(100,100));QVERIFY(QTest::qWaitForWindowExposed(&menu));
        auto *one=menu.findChild<QAbstractButton *>("firstBranchButton"),*two=menu.findChild<QAbstractButton *>("secondBranchButton"),*leaf=menu.findChild<QAbstractButton *>("plainCommandButton");QVERIFY(one&&two&&leaf);
        moveThroughWindow(one,one->rect().center());QTRY_VERIFY(first->isVisible());
        const auto moveFromChild=[&](QMenu *child,QAbstractButton *target){const auto global=target->mapToGlobal(target->rect().center());m_input.mouse(child->windowHandle(),QEvent::MouseMove,child->mapFromGlobal(global));};
        moveFromChild(first,two);QTRY_VERIFY_WITH_TIMEOUT(second->isVisible()&&!first->isVisible(),250);
        moveFromChild(second,leaf);QTRY_VERIFY_WITH_TIMEOUT(!second->isVisible(),250);QVERIFY(menu.isVisible());
    }
    void submenuLifetimeDoesNotPaintItsParentAsSelected(){
        AppMenu menu;auto *child=menu.addSubMenu("Branch");child->menuAction()->setObjectName("branchHover");child->addAction("Child");menu.presentCommand(child->menuAction());
        auto *plain=menu.addAction("Other");plain->setObjectName("otherHover");menu.presentCommand(plain);
        menu.popup(QPoint(100,100));QVERIFY(QTest::qWaitForWindowExposed(&menu));
        auto *branch=menu.findChild<QAbstractButton *>("branchHoverButton"),*other=menu.findChild<QAbstractButton *>("otherHoverButton");QVERIFY(branch&&other);
        const QPoint sample(6,branch->height()/2);
        moveThroughWindow(other,other->rect().center());const auto neutral=branch->grab().toImage().pixelColor(sample);
        for(int cycle=0;cycle<4;++cycle){
            if(cycle%2){
                const auto point=branch->mapTo(&menu,branch->rect().center());
                m_input.mouse(menu.windowHandle(),QEvent::MouseButtonPress,point,Qt::LeftButton,Qt::LeftButton);
                m_input.mouse(menu.windowHandle(),QEvent::MouseButtonRelease,point,Qt::LeftButton,Qt::NoButton);
            }else moveThroughWindow(branch,branch->rect().center());
            QTRY_VERIFY(child->isVisible());
            const auto point=child->bodyRect().center();m_input.mouse(child->windowHandle(),QEvent::MouseMove,point);QCoreApplication::processEvents();
            QVERIFY(!branch->isDown());
            QCOMPARE(branch->grab().toImage().pixelColor(sample),neutral);
            const auto global=other->mapToGlobal(other->rect().center());m_input.mouse(child->windowHandle(),QEvent::MouseMove,child->mapFromGlobal(global));
            QTRY_VERIFY(!child->isVisible());
            for(int frame=0;frame<6;++frame){QCoreApplication::processEvents();QCOMPARE(branch->grab().toImage().pixelColor(sample),neutral);}
        }
    }
    void commandHighlightsHaveAVisibleSharedRowGap(){
        AppMenu menu;auto *one=menu.addAction("One"),*two=menu.addAction("Two");one->setObjectName("gapOne");two->setObjectName("gapTwo");menu.presentCommand(one);menu.presentCommand(two);
        menu.popup(QPoint(100,100));QVERIFY(QTest::qWaitForWindowExposed(&menu));auto *first=menu.findChild<QAbstractButton *>("gapOneButton"),*second=menu.findChild<QAbstractButton *>("gapTwoButton");QVERIFY(first&&second);
        const int gap=second->mapTo(&menu,QPoint()).y()-first->mapTo(&menu,QPoint(0,first->height())).y();QVERIFY(gap>=Theme::dp(2));
    }
    void iconlessCommandMenusDoNotReserveAnEmptyIconColumn(){
        QStandardItemModel model(2,1);model.setData(model.index(0,0),"Name");model.setData(model.index(1,0),"Size");
        MenuList view;view.setCommandModel(&model);QVERIFY(!view.property("menuIconColumn").toBool());
        model.setData(model.index(1,0),Icons::glyph("copy"),Qt::DecorationRole);QVERIFY(view.property("menuIconColumn").toBool());
        model.setData(model.index(1,0),QIcon(),Qt::DecorationRole);QVERIFY(!view.property("menuIconColumn").toBool());
    }
    void disabledCommandCannotOpenItsSubmenu(){
        AppMenu menu;auto *child=menu.addSubMenu("Disabled child");child->menuAction()->setObjectName("disabledChild");child->addAction("Leaf");
        menu.presentCommand(child->menuAction());child->menuAction()->setEnabled(false);
        menu.popup(QPoint(100,100));QVERIFY(QTest::qWaitForWindowExposed(&menu));
        auto *button=menu.findChild<QAbstractButton *>("disabledChildButton");QVERIFY(button);QVERIFY(!button->isEnabled());
        QEnterEvent enter(button->rect().center(),button->mapTo(&menu,button->rect().center()),button->mapToGlobal(button->rect().center()));QApplication::sendEvent(button,&enter);
        QTest::keyClick(button,Qt::Key_Right);QVERIFY(!child->isVisible());
    }
    void glyphIconsClearTheirUnusedPixels(){
        for(const auto *name:{"link","plus","star","details","archive-artwork"}){
            const auto image=Icons::glyph(name).pixmap(QSize(32,32)).toImage();QVERIFY(!image.isNull());
            QCOMPARE(image.pixelColor(0,0).alpha(),0);QCOMPARE(image.pixelColor(image.width()-1,image.height()-1).alpha(),0);
        }
    }
    void singleAndNativeCommandsUseThePairedButtonOwner(){
        AppMenu menu;auto *copy=menu.addAction("Copy"),*paste=menu.addAction("Paste");
        copy->setProperty("glyph","copy");paste->setProperty("glyph","copy");menu.addActionPair(copy,paste);
        auto *single=menu.addAction("Path");single->setObjectName("sharedSingle");single->setProperty("glyph","link");menu.presentCommand(single);
        auto *native=menu.addAction("Native");native->setObjectName("sharedNative");native->setIcon(Icons::glyph("copy"));menu.presentCommand(native);
        auto *child=menu.addSubMenu("Child");child->menuAction()->setObjectName("sharedChild");menu.presentCommand(child->menuAction());child->addAction("Leaf");
        menu.popup(QPoint(100,100));QVERIFY(QTest::qWaitForWindowExposed(&menu));
        auto *one=dynamic_cast<ActionButton *>(menu.findChild<QAbstractButton *>("sharedSingleButton"));
        auto *two=dynamic_cast<ActionButton *>(menu.findChild<QAbstractButton *>("sharedNativeButton"));
        auto *branch=dynamic_cast<ActionButton *>(menu.findChild<QAbstractButton *>("sharedChildButton"));QVERIFY(one&&two&&branch);
        QCOMPARE(one->height(),two->height());QCOMPARE(one->height(),branch->height());
        QSignalSpy triggered(native,&QAction::triggered);QTest::mouseClick(two,Qt::LeftButton);QCOMPARE(triggered.count(),1);QVERIFY(!menu.isVisible());
    }
    void rowEditorHintsResolveWithoutRenameOrSelection(){
        AppToolTip::install();MenuList view;QStandardItemModel model(1,1);
        model.setData(model.index(0,0),"Bookmark");model.setData(model.index(0,0),"C:/Folder",Qt::ToolTipRole);view.setModel(&model);
        auto *editor=new QWidget;view.setIndexWidget(model.index(0,0),editor);view.resize(260,80);view.show();QVERIFY(QTest::qWaitForWindowExposed(&view));
        movePointer(editor,editor->mapToGlobal(editor->rect().center()));
        QHelpEvent help(QEvent::ToolTip,editor->rect().center(),editor->mapToGlobal(editor->rect().center()));QApplication::sendEvent(editor,&help);
        QTRY_VERIFY_WITH_TIMEOUT([]{for(auto *widget:QApplication::topLevelWidgets())if(widget->property("sharedToolTip").toBool()&&widget->isVisible())return true;return false;}(),Theme::hoverTipDelayMs+1000);
        AppToolTip::hide();
    }
    void sharedMenuScrollerKeepsItsArrowBandReadable(){
        const bool previous=Theme::dark;const auto restore=qScopeGuard([&]{Theme::setDark(previous);});
        for(bool dark:{false,true})for(bool down:{false,true}){
            Theme::setDark(dark);QImage image(240,40,QImage::Format_ARGB32_Premultiplied);image.fill(Qt::transparent);
            {QPainter painter(&image);ScrollStyle::paintMenuScroller(painter,image.rect(),down);}
            QVERIFY2(image.pixelColor(5,image.height()/2).alphaF()>.7,"Menu arrows require an opaque-enough central fade band");
            const int edge=down?image.height()-1:0;QVERIFY(image.pixelColor(5,edge).alphaF()>.98);
        }
    }
    void explicitInlineEditorSwitchReleasesTheOldHeldRow(){
        MenuList view;QStandardItemModel model(2,1);model.setData(model.index(0,0),"First");model.setData(model.index(1,0),"Second");view.setModel(&model);
        view.resize(240,120);view.show();QVERIFY(QTest::qWaitForWindowExposed(&view));
        view.holdEditor(model.index(0,0));QVERIFY(view.isPersistentEditorOpen(model.index(0,0)));
        view.holdEditor(model.index(1,0));QVERIFY(!view.isPersistentEditorOpen(model.index(0,0)));QVERIFY(view.isPersistentEditorOpen(model.index(1,0)));
    }
    void menuOwnedContextPopupUsesItsClickInsteadOfCascadeGeometry(){
        AppMenu parent;parent.addAction("One");parent.addAction("Two");parent.popup(QPoint(100,100));QVERIFY(QTest::qWaitForWindowExposed(&parent));
        AppMenu context(&parent);context.addAction("Alias");
        const auto click=parent.mapToGlobal(QPoint(parent.bodyRect().left()+40,parent.bodyRect().bottom()-8));
        context.popup(click);QVERIFY(QTest::qWaitForWindowExposed(&context));
        QCOMPARE(context.mapToGlobal(context.bodyRect().topLeft()),click);
    }
    void embeddedMenuListsShareOverflowFadesAndNativeScrollActions(){
        MenuList view;QStandardItemModel model(40,1);view.setModel(&model);
        for(int row=0;row<40;++row){model.setData(model.index(row,0),QString("Item %1").arg(row));model.setData(model.index(row,0),QSize(160,Theme::menuRowHeight()),Qt::SizeHintRole);}
        view.resize(240,6*Theme::menuRowHeight());view.show();QVERIFY(QTest::qWaitForWindowExposed(&view));
        auto *bar=view.verticalScrollBar();QTRY_VERIFY(bar->maximum()>0);
        auto *top=view.findChild<QWidget *>("menuScrollTop"),*bottom=view.findChild<QWidget *>("menuScrollBottom");
        QVERIFY2(top&&bottom,"Embedded lists must expose the same overflow edges as native menu actions");
        QVERIFY(!top->isVisible());QVERIFY(bottom->isVisible());
        bar->setValue(bar->maximum()/2);QVERIFY(top->isVisible());QVERIFY(bottom->isVisible());
        const int position=bar->value();QTest::mouseClick(top,Qt::LeftButton);QVERIFY(bar->value()<position);
        bar->setValue(bar->maximum());QVERIFY(top->isVisible());QVERIFY(!bottom->isVisible());
    }
    void pairedCommandsDismissBeforeInvokingTheirBusinessAction(){
        AppMenu menu;auto *first=menu.addAction("Copy"),*second=menu.addAction("Paste");first->setObjectName("first");second->setObjectName("second");
        QObject business;bool retired=false;connect(second,&QAction::triggered,&business,[&]{retired=!menu.isVisible();});
        menu.addActionPair(first,second);menu.popup(QPoint(100,100));QCoreApplication::processEvents();
        auto *button=menu.findChild<QAbstractButton *>("secondButton");QVERIFY(button);QSignalSpy triggered(second,&QAction::triggered);
        QTest::mouseClick(button,Qt::LeftButton);QCOMPARE(triggered.count(),1);
        QVERIFY2(retired,"Native menu ordering closes the popup before executing a command");
    }
    void pairedSubmenuDoesNotStealItsSiblingCommand(){
        AppMenu menu;auto *star=menu.addAction("Star");star->setObjectName("pairStar");star->setProperty("glyph","star-filled");
        auto *groups=menu.addSubMenu("Bookmarks");groups->addAction("Group");auto *bookmark=groups->menuAction();bookmark->setObjectName("pairBookmark");
        menu.addActionPair(star,bookmark);QSignalSpy starred(star,&QAction::triggered),hidden(groups,&QMenu::aboutToHide);
        menu.popup(QPoint(100,100));QVERIFY(QTest::qWaitForWindowExposed(&menu));
        auto *left=menu.findChild<QAbstractButton *>("pairStarButton"),*right=menu.findChild<QAbstractButton *>("pairBookmarkButton");QVERIFY(left&&right);
        QCOMPARE(left->parentWidget(),right->parentWidget());QTest::mouseClick(right,Qt::LeftButton);QTRY_VERIFY(groups->isVisible());QVERIFY(menu.isVisible());
        QTest::mouseClick(right,Qt::LeftButton);QCOMPARE(hidden.count(),0);QVERIFY(groups->isVisible());
        QEnterEvent enter(QPointF(left->rect().center()),QPointF(left->rect().center()),QPointF(left->mapToGlobal(left->rect().center())));QApplication::sendEvent(left,&enter);
        QTRY_VERIFY(!groups->isVisible());QTest::mouseClick(left,Qt::LeftButton);QCOMPARE(starred.count(),1);QVERIFY(!menu.isVisible());
    }
    void childWindowHandoffFadesOnlyItsRetiringDialogScrim(){
        QWidget host;host.resize(800,600);host.show();QVERIFY(QTest::qWaitForWindowExposed(&host));
        QPointer<FramelessWindow> child;
        QPointer<AppDialog> dialog=AppDialog::confirm(&host,"Open","Continue",[&]{
            child=ChildWindowHost::forOwner(&host)->open("handoff","Child",[]{return new QWidget;});
        });
        dialog->setChildWindowHandoff();
        dialog->accept();QVERIFY(child);QVERIFY(dialog&&dialog->isVisible());
        QCOMPARE(dialog->findChild<QVariantAnimation *>()->duration(),240);
        QVERIFY(!dialog->findChild<QWidget *>("sharedDialogPanel")->isVisible());
        QTRY_VERIFY(!dialog||dialog->property("dialogHandoffOpacity").toDouble()<1.);
        QTRY_VERIFY(dialog.isNull());
        auto *ordinary=AppDialog::message(&host,"Normal","Done");ordinary->close();QVERIFY(!ordinary->isVisible());
        child->close();
    }
    void unrelatedChildWindowsCannotRetireAnotherDialog(){
        QWidget host;host.resize(800,600);host.show();QVERIFY(QTest::qWaitForWindowExposed(&host));
        auto *dialog=AppDialog::input(&host,"Input","Keep this draft",[](QString){});
        auto *child=ChildWindowHost::forOwner(&host)->open("unrelated","Child",[]{return new QWidget;});
        QVERIFY(child);QVERIFY(dialog->isVisible());QVERIFY(dialog->findChild<QWidget *>("sharedDialogPanel")->isVisible());
        QVERIFY(!dialog->property("dialogHandoffOpacity").isValid());child->close();dialog->close();
        bool retiredBeforeCallback=false;AppDialog *ordinary=nullptr;
        ordinary=AppDialog::confirm(&host,"Immediate","Close first",[&]{retiredBeforeCallback=!ordinary->isVisible();});
        ordinary->accept();QVERIFY(retiredBeforeCallback);
    }
    void pairedCommandsKeepIndependentAdmissionAndKeyboardFocus(){
        AppMenu menu;auto *first=menu.addAction("Copy"),*second=menu.addAction("Paste");
        first->setObjectName("first");second->setObjectName("second");
        menu.addActionPair(first,second);menu.addAction("Other");
        QSignalSpy firstTriggered(first,&QAction::triggered),secondTriggered(second,&QAction::triggered);
        menu.popup(QPoint(100,100));QCoreApplication::processEvents();
        auto *left=dynamic_cast<ActionButton *>(menu.findChild<QAbstractButton *>("firstButton"));
        auto *right=dynamic_cast<ActionButton *>(menu.findChild<QAbstractButton *>("secondButton"));
        QVERIFY(left&&right);QCOMPARE(left->parentWidget(),right->parentWidget());
        QVERIFY(left->toolTip().isEmpty());QVERIFY(right->toolTip().isEmpty());
        second->setToolTip("Changed action hint");QVERIFY(right->toolTip().isEmpty());
        QCOMPARE(right->accessibleName(),second->text());
        QCOMPARE(left->geometry().top(),right->geometry().top());QVERIFY(!left->geometry().intersects(right->geometry()));
        left->setFocus();QTest::keyClick(left,Qt::Key_Right);QCOMPARE(QApplication::focusWidget(),right);
        QTest::keyClick(right,Qt::Key_Left);QCOMPARE(QApplication::focusWidget(),left);
        second->setEnabled(false);QVERIFY(!right->isEnabled());
        first->setEnabled(false);QVERIFY(!menu.actions().first()->isEnabled());
        first->setEnabled(true);QVERIFY(menu.actions().first()->isEnabled());
        QTest::mouseClick(right,Qt::LeftButton);QCOMPARE(secondTriggered.count(),0);QVERIFY(menu.isVisible());
        second->setEnabled(true);QVERIFY(right->isEnabled());
        QTest::mouseClick(right,Qt::LeftButton);QCOMPARE(secondTriggered.count(),1);QCOMPARE(firstTriggered.count(),0);
        QVERIFY(!menu.isVisible());
    }
    void submenuArrowsUseThePublicLineGlyph(){
        AppMenu menu;QStyleOption option;option.rect=QRect(0,0,20,20);option.state=QStyle::State_Enabled;
        QImage actual(20,20,QImage::Format_ARGB32_Premultiplied),expected(actual.size(),actual.format());actual.fill(Qt::transparent);expected.fill(Qt::transparent);
        {QPainter p(&actual);menu.style()->drawPrimitive(QStyle::PE_IndicatorArrowRight,&option,&p,&menu);}
        {QPainter p(&expected);Icons::paint(p,option.rect,"chevron-right",Theme::text);}
        QCOMPARE(actual,expected);
    }
    void menuSeparatorsHaveVisibleContrastInBothThemes(){
        const bool previous=Theme::dark;const auto restore=qScopeGuard([&]{Theme::setDark(previous);});
        for(bool night:{false,true}){
            Theme::setDark(night);AppMenu menu;menu.addAction("First");auto *separator=menu.addSeparator();menu.addAction("Second");menu.popup(QPoint(100,100));QCoreApplication::processEvents();
            const auto image=menu.grab().toImage();const auto point=menu.actionGeometry(separator).center();const auto dpr=image.devicePixelRatio();int contrast=0;
            for(int dy=-2;dy<=2;++dy){const auto pixel=image.pixelColor(qRound(point.x()*dpr),qRound(point.y()*dpr)+dy);
                contrast=qMax(contrast,qMax(qAbs(pixel.red()-Theme::surface.red()),qMax(qAbs(pixel.green()-Theme::surface.green()),qAbs(pixel.blue()-Theme::surface.blue()))));}
            QVERIFY2(contrast>=20,"Public menu separators must remain visible against the menu surface");menu.close();
        }
    }
    void collapsedAndHiddenDividersNeverPaintIntoTheShadow(){
        const bool previous=Theme::dark;const auto restore=qScopeGuard([&]{Theme::setDark(previous);});
        for(bool night:{false,true}){
            Theme::setDark(night);AppMenu reference;reference.addAction("First");reference.addSeparator();reference.addAction("Second");reference.popup({100,100});QVERIFY(QTest::qWaitForWindowExposed(&reference));
            const auto expected=reference.grab().toImage();reference.close();
            AppMenu menu;auto *leading=menu.addSeparator();menu.addAction("First");auto *hidden=menu.addSeparator();hidden->setVisible(false);menu.addSeparator();menu.addAction("Second");auto *trailing=menu.addSeparator();
            menu.popup({100,100});QVERIFY(QTest::qWaitForWindowExposed(&menu));QVERIFY(menu.actionGeometry(leading).isEmpty());QVERIFY(menu.actionGeometry(trailing).isEmpty());QVERIFY(menu.actionGeometry(hidden).isEmpty());
            const auto image=menu.grab().toImage();QCOMPARE(image.size(),expected.size());const int inset=qRound(AppMenu::shadowInset()*image.devicePixelRatio());
            QCOMPARE(image.copy(0,0,image.width(),inset),expected.copy(0,0,expected.width(),inset));
            QCOMPARE(image.copy(0,image.height()-inset,image.width(),inset),expected.copy(0,expected.height()-inset,expected.width(),inset));menu.close();
        }
    }
    void legacySavedCommandOrderKeepsItsGroupingDividerVisible(){
        QTemporaryDir data;const auto restore=qScopeGuard([&]{RuntimePaths::initialize(m_settings.path(),false);});QVERIFY(RuntimePaths::initialize(data.path(),false));
        const auto populate=[](AppMenu &menu){auto *one=menu.addAction("First");one->setObjectName("one");menu.presentCommand(one);menu.addSeparator();auto *two=menu.addAction("Second");two->setObjectName("two");menu.presentCommand(two);};
        AppMenu menu;populate(menu);const auto offered=menu.rowOrder();QCOMPARE(offered.size(),3);const auto divider=offered[1];
        QVERIFY(RuntimePaths::setUserData("fileBrowser/contextMenuOrder",QStringList{"one","two",divider}));
        menu.setRowOrder(FileShellCommands::menuOrder(offered),{});QCOMPARE(menu.rowOrder(),offered);menu.popup({100,100});QVERIFY(QTest::qWaitForWindowExposed(&menu));
        QAction *separator=nullptr;for(auto *action:menu.actions())if(action->isSeparator())separator=action;QVERIFY(separator);QVERIFY(!menu.actionGeometry(separator).isEmpty());QVERIFY(menu.bodyRect().contains(menu.actionGeometry(separator).center()));
        QVERIFY(FileShellCommands::saveMenuOrder(menu.rowOrder()));menu.close();AppMenu reopened;populate(reopened);reopened.setRowOrder(FileShellCommands::menuOrder(reopened.rowOrder()),{});QCOMPARE(reopened.rowOrder(),offered);
    }
    void submenuRemainsOpenAcrossItsMaterialGap_data(){
        QTest::addColumn<bool>("commands");QTest::addColumn<bool>("rtl");
        QTest::newRow("native-right")<<false<<false;QTest::newRow("native-left")<<false<<true;
        QTest::newRow("commands-right")<<true<<false;QTest::newRow("commands-left")<<true<<true;
    }
    void submenuRemainsOpenAcrossItsMaterialGap(){
        QFETCH(bool,commands);QFETCH(bool,rtl);
        AppMenu parent;parent.addAction("First");auto *child=parent.addSubMenu("Child");
        parent.setLayoutDirection(rtl?Qt::RightToLeft:Qt::LeftToRight);
        QAction *anchor=commands?parent.presentCommand(child->menuAction()):child->menuAction();
        for(int i=0;i<8;++i)child->addAction(QString("Command %1").arg(i));
        parent.popup(QPoint(rtl?600:180,200));QCoreApplication::processEvents();
        parent.setActiveAction(anchor);
        child->popup(QPoint(400,200));QCoreApplication::processEvents();
        QVERIFY(child->isVisible());
        const auto row=parent.actionGeometry(anchor);movePointer(&parent,parent.mapToGlobal(row.center()));
        const auto body=parent.bodyRect().translated(parent.mapToGlobal(QPoint()));
        const auto target=child->bodyRect().translated(child->mapToGlobal(QPoint()));
        const bool right=target.center().x()>body.center().x();
        const int from=right?body.right()+1:target.right()+1,to=right?target.left()-1:body.left()-1;
        QVERIFY2(to>=from,"Fixture needs a real material gap between popup bodies");
        const int start=parent.mapToGlobal(row.center()).x();
        const int finish=right?to:from;
        for(int x=start;right?x<=finish:x>=finish;x+=right?1:-1){movePointer(&parent,QPoint(x,parent.mapToGlobal(row.center()).y()));QVERIFY(child->isVisible());QCOMPARE(parent.activeAction(),anchor);}
        movePointer(child,child->mapToGlobal(child->actionGeometry(child->actions().first()).center()));QVERIFY(child->isVisible());
        movePointer(&parent,QPoint(qMin(body.left(),target.left())-50,qMin(body.top(),target.top())-50));
        QVERIFY(!child->isVisible());QVERIFY(!parent.activeAction());
    }
    void selectedEditorSurvivesLayoutWithoutRetainingPointerHover(){
        AppMenu menu;auto *view=new MenuList;QStandardItemModel model(2,1);view->setModel(&model);
        model.setData(model.index(0,0),"First");model.setData(model.index(1,0),"Second");
        menu.addContentWidget(view);menu.popup(QPoint(100,100));QCoreApplication::processEvents();
        const auto selected=model.index(0,0);
        view->selectionModel()->setCurrentIndex(selected,QItemSelectionModel::ClearAndSelect);
        moveThroughWindow(view->viewport(),view->visualRect(selected).center());QVERIFY(view->isPersistentEditorOpen(selected));QVERIFY(view->pointerOver(selected));
        view->reconcilePointer(menu.mapToGlobal(QPoint(-20,-20)));
        QVERIFY(view->isPersistentEditorOpen(selected));QVERIFY(!view->pointerOver(selected));
        const auto other=model.index(1,0);moveThroughWindow(view->viewport(),view->visualRect(other).center());QVERIFY(view->isPersistentEditorOpen(other));
        view->reconcilePointer(menu.mapToGlobal(QPoint(-20,-20)));
        QVERIFY(!view->isPersistentEditorOpen(other));QVERIFY(!view->pointerOver(other));
    }
    void initTestCase(){
        QVERIFY(m_settings.isValid());
        QVERIFY(RuntimePaths::initialize(m_settings.path(),false));
    }
    void customContentIsSizedOnFirstShow(){
        QWidget host;host.resize(900,800);host.show();
        auto *content=new QWidget;auto *layout=new QVBoxLayout(content);
        auto *label=new QLabel("Custom content",content);label->setFixedHeight(280);layout->addWidget(label);
        FirstShow capture;capture.content=content;qApp->installEventFilter(&capture);
        auto *dialog=AppDialog::content(&host,"Title",content);
        qApp->removeEventFilter(&capture);
        QVERIFY(capture.contentVisible);
        QCOMPARE(capture.panelSize,dialog->findChild<QWidget *>("sharedDialogPanel")->size());
        QVERIFY(capture.panelSize.height()>=280);
        QCoreApplication::processEvents();
        QCOMPARE(capture.panelSize,dialog->findChild<QWidget *>("sharedDialogPanel")->size());
    }
  void imagePropertiesKeepTheirFirstPanelGeometryAndSummarizeSelections(){verifyImagePropertiesGeometryAndSelections();}
  void singleImagePropertiesPublishPixelDimensionsAndRetireOnSelectionChange(){verifyImagePropertiesCapabilityAndSelectionChange();}
    void propertiesLoadingHasNoLayoutRow(){
        FilePropertiesPage page;
        auto *statistics=page.findChild<FileStatistics *>();
        QVERIFY(!page.findChild<QLabel *>("propertiesStatus"));
        FileStatisticsResult result;result.complete=false;statistics->changed(result);
        const auto pending=page.sizeHint();
        result.complete=true;result.errors=1;result.errorDetails={"diagnostic"};statistics->changed(result);
        QVERIFY(!page.findChild<QLabel *>("propertiesStatus"));QCOMPARE(page.sizeHint(),pending);
        QCOMPARE(page.property("statisticsErrors").toULongLong(),qulonglong(1));
        QCOMPARE(page.findChild<QLabel *>("propertiesSize")->toolTip(),QString("diagnostic"));
    }
    void listPointerExitRetiresEditorButChildEntryDoesNot(){
        AppMenu menu;auto *view=new MenuList;QStandardItemModel model(2,1);
        model.setData(model.index(0,0),"First");view->setModel(&model);
        menu.addContentWidget(view);menu.popup(QPoint(100,100));QCoreApplication::processEvents();
        const auto index=model.index(0,0);const auto point=view->viewport()->mapToGlobal(view->visualRect(index).center());
        moveThroughWindow(view->viewport(),view->visualRect(index).center());
        QVERIFY(view->isPersistentEditorOpen(index));
        auto *editor=view->viewport()->findChild<QWidget *>();QVERIFY(editor);
        moveThroughWindow(editor,editor->mapFromGlobal(point));QEvent leave(QEvent::Leave);QApplication::sendEvent(view->viewport(),&leave);
        QVERIFY(view->isPersistentEditorOpen(index));
        moveThroughWindow(&menu,QPoint(-20,-20));
        QVERIFY(!view->isPersistentEditorOpen(index));
    }
    void nativePointerExitClearsHoverAndPreservesKeyboardAndSubmenu(){
        AppMenu menu;auto *action=menu.addAction("First");auto *child=menu.addSubMenu("Child");child->addAction("Nested");
        menu.popup(QPoint(100,100));QCoreApplication::processEvents();
        movePointer(&menu,menu.mapToGlobal(menu.actionGeometry(action).center()));menu.setActiveAction(action);
        movePointer(&menu,menu.mapToGlobal(QPoint(0,0)));QVERIFY(!menu.activeAction());
        QTest::keyClick(&menu,Qt::Key_Down);auto *keyboard=menu.activeAction();QVERIFY(keyboard);
        movePointer(&menu,menu.mapToGlobal(QPoint(-10,-10)));QCOMPARE(menu.activeAction(),keyboard);
        movePointer(&menu,menu.mapToGlobal(menu.actionGeometry(child->menuAction()).center()));
        menu.setActiveAction(child->menuAction());QCOMPARE(menu.activeAction(),child->menuAction());
        child->popup(menu.mapToGlobal(QPoint(menu.width(),30)));QCOMPARE(menu.activeAction(),child->menuAction());
        movePointer(child,child->mapToGlobal(child->actionGeometry(child->actions().first()).center()));
        QCOMPARE(menu.activeAction(),child->menuAction());
        QEvent leave(QEvent::Leave);QApplication::sendEvent(&menu,&leave);
        QCOMPARE(menu.activeAction(),child->menuAction());
        movePointer(child,menu.mapToGlobal(QPoint(-20,-20)));QVERIFY(!menu.activeAction());
    }
    void listKeyboardSelectionSurvivesOutsidePointer(){
        AppMenu menu;auto *view=new MenuList;QStandardItemModel model(2,1);view->setModel(&model);
        menu.addContentWidget(view);menu.popup(QPoint(100,100));QCoreApplication::processEvents();
        const auto index=model.index(0,0);view->setCurrentIndex(index);view->activate(index);
        QTest::keyClick(view,Qt::Key_Down);const auto selected=view->currentIndex();
        view->activate(selected);QVERIFY(view->isPersistentEditorOpen(selected));
        movePointer(&menu,menu.mapToGlobal(QPoint(-10,-10)));
        QCOMPARE(view->currentIndex(),selected);
        QVERIFY(view->isPersistentEditorOpen(selected));
    }
    void bookmarkRemovalKeepsItsMenuThroughConfirmation_data(){
        QTest::addColumn<bool>("addresses");QTest::addColumn<bool>("dark");QTest::addColumn<int>("scale");
        for(bool addresses:{false,true})for(bool dark:{false,true})for(int scale:{85,100,150})QTest::newRow(qPrintable(QString("addresses-%1-dark-%2-scale-%3").arg(addresses).arg(dark).arg(scale)))<<addresses<<dark<<scale;
    }
    void bookmarkRemovalKeepsItsMenuThroughConfirmation(){
        QFETCH(bool,addresses);QFETCH(bool,dark);QFETCH(int,scale);const bool previous=Theme::dark;const int previousScale=Theme::scalePercent();const auto restore=qScopeGuard([&]{Theme::setDark(previous);Theme::setScalePercent(previousScale);});Theme::setDark(dark);Theme::setScalePercent(scale);
        auto *store=addresses?FileBookmarks::addresses():FileBookmarks::instance();
        const auto path=m_settings.filePath(QString("retained-delete-%1-%2").arg(addresses).arg(dark));QFile file(path);QVERIFY(file.open(QIODevice::WriteOnly));file.write("preserve actual file");file.close();
        QVERIFY(store->add({{path,"Retained deletion",false}}));
        QWidget host,anchor(&host);host.resize(900,700);anchor.setGeometry(20,20,40,30);host.show();QVERIFY(QTest::qWaitForWindowExposed(&host));
        QPointer<AppMenu> menu=showFileBookmarksMenu(&host,&anchor,{},[](const QString &,bool){},{},store);QVERIFY(QTest::qWaitForWindowExposed(menu));QPointer<MenuList> view=dynamic_cast<MenuList *>(menu->findChild<QListView *>());QVERIFY(view);InteractiveGeometryProbe geometry(menu);
        const auto find=[&]{if(!view)return QModelIndex();for(int row=0;row<view->model()->rowCount();++row){const auto index=view->model()->index(row,0);if(index.data(Qt::UserRole).toMap().value("path").toString().compare(path,Qt::CaseInsensitive)==0)return index;}return QModelIndex();};
        const auto click=[&](QAbstractButton *button){auto *window=button->window();const auto point=button->mapTo(window,button->rect().center());m_input.mouse(window->windowHandle(),QEvent::MouseButtonPress,point,Qt::LeftButton,Qt::LeftButton);m_input.mouse(window->windowHandle(),QEvent::MouseButtonRelease,point,Qt::LeftButton,{});};
        for(bool accept:{false,true}){
            const auto index=find();QVERIFY(index.isValid());view->scrollTo(index);moveThroughWindow(view->viewport(),view->visualRect(index).center());
            auto *editor=view->indexWidget(index);QVERIFY(editor);QPointer<ActionButton> remove=dynamic_cast<ActionButton *>(editor->findChild<QAbstractButton *>("removeBookmark"));QVERIFY(remove);
            const int compact=remove->width(),right=remove->geometry().right();click(remove);
            if(!remove->confirmationArmed()){
                const auto point=remove->mapTo(menu,remove->rect().center());
                qWarning()<<"bookmark confirmation routing"<<view->visualRect(find())<<view->viewport()->rect()<<remove->geometry()<<remove->isVisible()<<point<<menu->childAt(point)<<remove.data();
            }
            QVERIFY(remove->confirmationArmed());QVERIFY(find().isValid());QVERIFY(!host.findChild<AppDialog *>("sharedDialogOverlay"));
            QTRY_VERIFY(remove->width()>compact);QCOMPARE(remove->geometry().right(),right);geometry.sample();QVERIFY2(geometry.failure.isEmpty(),qPrintable(geometry.failure));
            if(accept)click(remove);else moveThroughWindow(view->viewport(),QPoint(-10,-10));
            QCoreApplication::sendPostedEvents(nullptr,QEvent::DeferredDelete);QVERIFY(menu);QVERIFY(menu->isVisible());QCOMPARE(find().isValid(),!accept);QVERIFY(QFileInfo::exists(path));
        }
        menu->close();
    }
    void contextualPopupDismissalDoesNotActivateTheUnderlyingRow(){
        QWidget host;host.resize(900,700);host.show();QVERIFY(QTest::qWaitForWindowExposed(&host));
        AppMenu parent(&host);auto *list=new MenuList(&parent);auto *model=new QStandardItemModel(list);model->appendRow(new QStandardItem("Folder"));list->setCommandModel(model);parent.addContentWidget(list);
        parent.popup(host.mapToGlobal(QPoint(40,40)));QVERIFY(QTest::qWaitForWindowExposed(&parent));QSignalSpy clicked(list,&QAbstractItemView::clicked);
        m_input.mouse(parent.windowHandle(),QEvent::MouseButtonPress,list->viewport()->mapTo(&parent,list->visualRect(model->index(0,0)).center()),Qt::RightButton,Qt::RightButton);
        AppMenu context(&parent);context.setDismissalGuard(list->viewport());context.addAction("Alias");context.popup(parent.mapToGlobal(QPoint(parent.width()+20,0)));QVERIFY(QTest::qWaitForWindowExposed(&context));
        const auto global=list->viewport()->mapToGlobal(list->visualRect(model->index(0,0)).center());
        m_input.mouse(context.windowHandle(),QEvent::MouseButtonPress,context.mapFromGlobal(global),Qt::LeftButton,Qt::LeftButton);
        QVERIFY(!context.isVisible());QVERIFY(parent.isVisible());
        m_input.mouse(parent.windowHandle(),QEvent::MouseButtonRelease,parent.mapFromGlobal(global),Qt::LeftButton,Qt::NoButton);QCOMPARE(clicked.count(),0);
    }
    void contextualPopupWithoutADismissalGuardReplaysTheFirstClick(){
        QWidget host;host.resize(900,700);host.show();QVERIFY(QTest::qWaitForWindowExposed(&host));m_input.activate(host.windowHandle());
        AppMenu parent(&host);auto *list=new MenuList(&parent);auto *model=new QStandardItemModel(list);model->appendRow(new QStandardItem("Folder"));list->setCommandModel(model);parent.addContentWidget(list);
        parent.popup(host.mapToGlobal(QPoint(40,40)));QVERIFY(QTest::qWaitForWindowExposed(&parent));QSignalSpy clicked(list,&QAbstractItemView::clicked);
        AppMenu context(&parent);context.addAction("Other");context.popup(parent.mapToGlobal(QPoint(parent.width()+20,0)));QVERIFY(QTest::qWaitForWindowExposed(&context));
        const auto global=list->viewport()->mapToGlobal(list->visualRect(model->index(0,0)).center());
        m_input.mouse(context.windowHandle(),QEvent::MouseButtonPress,context.mapFromGlobal(global),Qt::LeftButton,Qt::LeftButton);QVERIFY(!context.isVisible());QVERIFY(parent.isVisible());
        m_input.mouse(parent.windowHandle(),QEvent::MouseButtonRelease,parent.mapFromGlobal(global),Qt::LeftButton,Qt::NoButton);QCOMPARE(clicked.count(),1);
    }
    void contextualPopupOwnsHoverWithoutRetiringItsParentOrItself(){
        QWidget host;host.resize(900,700);host.show();QVERIFY(QTest::qWaitForWindowExposed(&host));
        AppMenu parent(&host);auto *list=new MenuList(&parent);auto *model=new QStandardItemModel(list);
        model->appendRow(new QStandardItem("First"));model->appendRow(new QStandardItem("Second"));list->setCommandModel(model);parent.addContentWidget(list);
        parent.popup(host.mapToGlobal(QPoint(50,50)));QVERIFY(QTest::qWaitForWindowExposed(&parent));
        const auto first=model->index(0,0);moveThroughWindow(list->viewport(),list->visualRect(first).center());QVERIFY(list->pointerOver(first));
        AppMenu context(&parent);auto *alias=context.addAction("Alias");context.addAction("New window");
        context.popup(list->viewport()->mapToGlobal(list->visualRect(first).topLeft()));QVERIFY(QTest::qWaitForWindowExposed(&context));
        for(int i=0;i<5;++i){
            moveThroughWindow(&context,context.actionGeometry(alias).center()+QPoint(i,0));
            QVERIFY(context.isVisible());QVERIFY(parent.isVisible());QVERIFY(!list->pointerOver(first));
        }
        context.close();QVERIFY(parent.isVisible());moveThroughWindow(list->viewport(),list->visualRect(first).center());QVERIFY(list->pointerOver(first));
    }
    void realBookmarkChildExitUsesWindowRoutingAndPreservesKeyboard(){
        QWidget host;host.resize(900,700);auto *anchor=new QWidget(&host);anchor->setGeometry(50,20,100,30);
        host.show();QVERIFY(QTest::qWaitForWindowExposed(&host));
        QVERIFY(FileBookmarks::instance()->add({{m_settings.filePath("first"),"First",false},
                                                {m_settings.filePath("second"),"Second",false}}));
        QPointer<AppMenu> menu=showFileBookmarksMenu(&host,anchor,{});QVERIFY(menu);
        QVERIFY(QTest::qWaitForWindowExposed(menu));
        auto *view=dynamic_cast<MenuList *>(menu->findChild<QListView *>("fileBookmarksList"));QVERIFY(view);
        QCOMPARE(view->selectionPaintPolicy(),MenuList::SelectionPaintPolicy::TransientPointer);
        QModelIndex first;for(int row=0;row<view->model()->rowCount();++row){const auto index=view->model()->index(row,0);if(index.data().toString()=="First"){first=index;break;}}QVERIFY(first.isValid());
        moveThroughWindow(view->viewport(),view->visualRect(first).center());
        QTRY_VERIFY(view->isPersistentEditorOpen(first));
        auto *remove=menu->findChild<QAbstractButton *>("removeBookmark");QVERIFY(remove);
        PointerBoundaryEvents childBoundary;remove->installEventFilter(&childBoundary);
        QPointer<QAbstractButton> editorChild(remove);
        moveThroughWindow(remove,remove->rect().center());
        QVERIFY(view->isPersistentEditorOpen(first));QVERIFY(editorChild);QVERIFY(childBoundary.enters>0);
        // Exercise the popup grab; retirement may hide the child before Leave.
        moveThroughWindow(&host,QPoint(850,650));
        QVERIFY(menu->isVisible());QVERIFY(!view->isPersistentEditorOpen(first));
        QVERIFY(!editorChild||!editorChild->isVisible());
        QCoreApplication::sendPostedEvents(nullptr,QEvent::DeferredDelete);QVERIFY(editorChild.isNull());
        view->setCurrentIndex(first);QTest::keyClick(view,Qt::Key_Down);const auto selected=view->currentIndex();QVERIFY(selected.isValid());
        QVERIFY(view->isPersistentEditorOpen(selected));
        moveThroughWindow(&host,QPoint(830,630));
        QCOMPARE(view->currentIndex(),selected);QVERIFY(view->isPersistentEditorOpen(selected));
        moveThroughWindow(view->viewport(),view->visualRect(selected).center());
        auto *selectedEditor=view->indexWidget(selected);QVERIFY(selectedEditor);remove=selectedEditor->findChild<QAbstractButton *>("removeBookmark");QVERIFY(remove);
        QPointer<QAbstractButton> keyboardChild(remove);
        moveThroughWindow(remove,remove->rect().center());QTest::keyClick(remove,Qt::Key_Right);
        moveThroughWindow(&host,QPoint(810,610));
        QCOMPARE(view->currentIndex(),selected);QVERIFY(view->isPersistentEditorOpen(selected));QVERIFY(keyboardChild);
        menu->close();QCoreApplication::sendPostedEvents(nullptr,QEvent::DeferredDelete);QVERIFY(menu.isNull());
    }
    void nativeWindowRoutingPreservesKeyboardAcrossLeave(){
        QWidget host;host.resize(900,700);host.show();QVERIFY(QTest::qWaitForWindowExposed(&host));
        AppMenu menu(&host);auto *first=menu.addAction("First");menu.addAction("Second");
        menu.popup(host.mapToGlobal(QPoint(50,50)));QVERIFY(QTest::qWaitForWindowExposed(&menu));
        moveThroughWindow(&menu,menu.actionGeometry(first).center());QTRY_COMPARE(menu.activeAction(),first);
        QTest::keyClick(&menu,Qt::Key_Down);auto *selected=menu.activeAction();QVERIFY(selected);
        moveThroughWindow(&host,QPoint(850,650));QCOMPARE(menu.activeAction(),selected);
        moveThroughWindow(&menu,menu.actionGeometry(first).center());QTRY_COMPARE(menu.activeAction(),first);
        moveThroughWindow(&host,QPoint(830,630));QVERIFY(!menu.activeAction());
    }
    void nativeSubmenuUsesWindowRoutingWithoutLosingParentAction_data(){
        QTest::addColumn<bool>("enterParentFirst");
        QTest::newRow("parent-then-child")<<true;
        QTest::newRow("direct-child-takeover")<<false;
    }
    void submenuGrabStillRoutesWheelToTheParentMenu(){
        QStandardItemModel model;for(int i=0;i<40;++i)model.appendRow(new QStandardItem(QString("Item %1").arg(i)));
        AppMenu menu;auto *view=new MenuList(&menu);view->setCommandModel(&model);menu.addContentWidget(view);
        menu.popup(QPoint(100,100));QVERIFY(QTest::qWaitForWindowExposed(&menu));QTRY_VERIFY(view->verticalScrollBar()->maximum()>0);
        auto *child=new AppMenu(&menu);child->addAction("Nested");const QPersistentModelIndex index=model.index(1,0);
        child->setContentAnchor(view->viewport(),[view,index]{return view->visualRect(index);});
        child->popup(view->viewport()->mapToGlobal(view->visualRect(index).topRight()));QVERIFY(QTest::qWaitForWindowExposed(child));
        const auto global=view->viewport()->mapToGlobal(view->viewport()->rect().center());
        QWheelEvent wheel(QPointF(child->mapFromGlobal(global)),QPointF(global),QPoint(),QPoint(0,-120),Qt::NoButton,Qt::NoModifier,Qt::NoScrollPhase,false);
        QApplication::sendEvent(child,&wheel);QTRY_VERIFY(view->verticalScrollBar()->value()>0);QVERIFY(menu.isVisible());
    }
    void plainMenuChoicesToggleOnEveryClickAndThroughASubmenuGrab(){
        QStandardItemModel model;auto *item=new QStandardItem("Choice");item->setData(Qt::Unchecked,Qt::CheckStateRole);model.appendRow(item);
        AppMenu menu;auto *view=new MenuList(&menu);view->setCommandModel(&model);menu.addContentWidget(view);
        int clicks=0;connect(view,&QAbstractItemView::clicked,&menu,[&](const QModelIndex &index){++clicks;model.setData(index,index.data(Qt::CheckStateRole).toInt()==Qt::Checked?Qt::Unchecked:Qt::Checked,Qt::CheckStateRole);});
        menu.popup(QPoint(120,120));QVERIFY(QTest::qWaitForWindowExposed(&menu));const auto index=model.index(0,0);const auto point=view->visualRect(index).center();
        for(int i=0;i<20;++i){
            QMouseEvent down(i%2?QEvent::MouseButtonDblClick:QEvent::MouseButtonPress,QPointF(point),QPointF(view->viewport()->mapToGlobal(point)),Qt::LeftButton,Qt::LeftButton,Qt::NoModifier);QApplication::sendEvent(view->viewport(),&down);
            QMouseEvent up(QEvent::MouseButtonRelease,QPointF(point),QPointF(view->viewport()->mapToGlobal(point)),Qt::LeftButton,Qt::NoButton,Qt::NoModifier);QApplication::sendEvent(view->viewport(),&up);
            QCOMPARE(clicks,i+1);
            QVERIFY(!view->selectionPainted(index));
        }
        auto *child=new AppMenu(&menu);child->addAction("Nested");child->setContentAnchor(view->viewport(),[view,index]{return view->visualRect(index);});
        child->popup(view->viewport()->mapToGlobal(view->visualRect(index).topRight()));QVERIFY(QTest::qWaitForWindowExposed(child));
        const auto global=view->viewport()->mapToGlobal(point);
        m_input.mouse(child->windowHandle(),QEvent::MouseButtonPress,child->mapFromGlobal(global),Qt::LeftButton,Qt::LeftButton);
        m_input.mouse(menu.windowHandle(),QEvent::MouseButtonRelease,menu.mapFromGlobal(global),Qt::LeftButton,{});
        QTRY_COMPARE(clicks,21);QVERIFY(menu.isVisible());
    }
    void commandMenuTextUsesOneIconColumnAndEighteenDefaultRows(){
        QStandardItemModel model;for(int row=0;row<20;++row)model.appendRow(new QStandardItem("Label"));
        QPixmap artwork(20,20);artwork.fill(Qt::red);model.setData(model.index(0,0),QIcon(artwork),Qt::DecorationRole);
        MenuList view;view.setCommandModel(&model);
        const int available=view.screen()->availableGeometry().height()-2*(AppMenu::shadowInset()+AppMenu::contentInset());
        QCOMPARE(view.sizeHint().height(),qMin(18,qMax(1,available/Theme::menuRowHeight()))*Theme::menuRowHeight());
        QList<int> firstInk;
        for(int row=0;row<2;++row){
            QImage image(300,Theme::menuRowHeight(),QImage::Format_ARGB32_Premultiplied);image.fill(Qt::white);
            QPainter painter(&image);QStyleOptionViewItem option;option.rect=image.rect();option.state=QStyle::State_Enabled;
            view.itemDelegate()->paint(&painter,option,model.index(row,0));painter.end();int left=-1;
            for(int x=Theme::dp(58);x<image.width()&&left<0;++x)for(int y=0;y<image.height();++y){const auto pixel=image.pixelColor(x,y);if(pixel.red()<180&&pixel.green()<180&&pixel.blue()<180){left=x;break;}}
            QVERIFY(left>=0);firstInk.append(left);
        }QCOMPARE(firstInk[0],firstInk[1]);
    }
    void sharedCommandExecReturnsTheOriginalAction_data(){
        QTest::addColumn<bool>("keyboard");QTest::newRow("pointer")<<false;QTest::newRow("keyboard")<<true;
    }
    void sharedCommandExecReturnsTheOriginalAction(){
        QFETCH(bool,keyboard);AppMenu menu;auto *command=menu.addAction("Command");menu.presentCommand(command);QSignalSpy triggered(command,&QAction::triggered);
        QMetaObject::invokeMethod(&menu,[&]{
            if(keyboard){QTest::keyClick(&menu,Qt::Key_Down);QTest::keyClick(&menu,Qt::Key_Return);}
            else {for(auto *button:menu.findChildren<QAbstractButton *>())if(button->text()==command->text()){button->click();return;}QFAIL("Shared command button is absent");}
        },Qt::QueuedConnection);
        QCOMPARE(menu.exec(QPoint(120,120)),command);QCOMPARE(triggered.count(),1);
    }
    void embeddedRowCommandsHaveAnOptInBrighterHover(){
        const bool previous=Theme::dark;const auto restore=qScopeGuard([&]{Theme::setDark(previous);});
        for(bool dark:{false,true}){Theme::setDark(dark);const auto normal=Theme::buttonHoverColor();const auto nested=Theme::buttonHoverColor(true);
            QVERIFY(Theme::relativeLuminance(nested)>Theme::relativeLuminance(normal));QImage image(100,40,QImage::Format_ARGB32_Premultiplied);image.fill(Qt::transparent);QPainter painter(&image);
            QCOMPARE(ActionButton::paintFlat(painter,image.rect(),ActionButton::Appearance::Plain,true,true,false,false,true),nested);
            QCOMPARE(ActionButton::paintFlat(painter,image.rect(),ActionButton::Appearance::Plain,true,true),normal);
        }
    }
    void menuContentWidthIsScalableAndStillAllowsLongCommands(){
        const int previous=Theme::scalePercent();const auto restore=qScopeGuard([&]{Theme::setScalePercent(previous);});
        for(int scale:{85,100,150}){Theme::setScalePercent(scale);AppMenu menu;menu.setMinimumContentWidth(208);auto *action=menu.addAction("Short");menu.presentCommand(action);menu.refreshContentLayout();
            QCOMPARE(menu.minimumWidth(),qMax(Theme::dp(200),Theme::dp(208)+2*AppMenu::shadowInset()));action->setText(QString(80,'W'));menu.refreshContentLayout();QVERIFY(menu.sizeHint().width()>menu.minimumWidth());}
    }
    void pairedCommandsDoNotInheritTheVerticalIconColumn(){
        AppMenu menu;auto *star=menu.addAction("Star");star->setProperty("glyph","star-filled");star->setIcon(Icons::glyph("star-filled"));
        auto *child=menu.addSubMenu("Bookmark");menu.addActionPair(star,child->menuAction());menu.refreshContentLayout();
        ActionButton *button=nullptr;for(auto *candidate:menu.findChildren<QAbstractButton *>())if(candidate->text()=="Bookmark")button=dynamic_cast<ActionButton *>(candidate);
        QVERIFY(button);QAction referenceAction(button->text());ActionButton reference(&referenceAction,{},0);reference.setFlexibleWidth(true);
        reference.setTrailingGlyph("chevron-right");QCOMPARE(button->presentationSize(false),reference.presentationSize(false));
    }
    void menuSelectionPaintPolicySeparatesPointerKeyboardAndChecks(){
        MenuList view;QStandardItemModel model(2,1);
        model.setData(model.index(0,0),"Checked command");model.setData(model.index(0,0),Qt::Checked,Qt::CheckStateRole);
        view.setCommandModel(&model);view.resize(300,100);view.show();QVERIFY(QTest::qWaitForWindowExposed(&view));
        const auto index=model.index(0,0);const auto point=view.visualRect(index).center();
        QCOMPARE(view.selectionPaintPolicy(),MenuList::SelectionPaintPolicy::TransientPointer);
        QTest::mousePress(view.viewport(),Qt::LeftButton,Qt::NoModifier,point);QVERIFY(view.selectionPainted(index));
        QTest::mouseRelease(view.viewport(),Qt::LeftButton,Qt::NoModifier,point);
        QVERIFY(view.selectionModel()->isSelected(index));QVERIFY(!view.selectionPainted(index));
        QKeyEvent escape(QEvent::KeyPress,Qt::Key_Escape,Qt::NoModifier);view.reconcileKeyboardSelection(escape);QVERIFY(!view.selectionPainted(index));
        QKeyEvent control(QEvent::KeyPress,Qt::Key_C,Qt::ControlModifier,QString(QChar(3)));view.reconcileKeyboardSelection(control);QVERIFY(!view.selectionPainted(index));
        QCOMPARE(index.data(Qt::CheckStateRole).toInt(),int(Qt::Checked));
        QTest::mousePress(view.viewport(),Qt::LeftButton,Qt::NoModifier,point);
        const auto other=view.visualRect(model.index(1,0)).center();
        QMouseEvent held(QEvent::MouseMove,other,view.viewport()->mapToGlobal(other),Qt::NoButton,Qt::LeftButton,Qt::NoModifier);QApplication::sendEvent(view.viewport(),&held);
        QVERIFY(!view.selectionPainted(index));QTest::mouseRelease(view.viewport(),Qt::LeftButton,Qt::NoModifier,other);
        view.setCurrentIndex(index);
        view.setFocus();QTest::keyClick(&view,Qt::Key_Down);QVERIFY(view.selectionPainted(view.currentIndex()));
        QTest::mouseClick(view.viewport(),Qt::LeftButton,Qt::NoModifier,point);QVERIFY(!view.selectionPainted(index));
        view.setSelectionPaintPolicy(MenuList::SelectionPaintPolicy::Retained);QVERIFY(view.selectionPainted(index));
        view.setSelectionPaintPolicy(MenuList::SelectionPaintPolicy::TransientPointer);QVERIFY(!view.selectionPainted(index));
        view.hide();view.show();QVERIFY(!view.selectionPainted(index));
    }
    void contextTargetRetainsOnlyItsOwnSelectionAndRetiresByPopupLifetime(){
        AppMenu menu;auto *view=new MenuList;QStandardItemModel model(2,1);model.setData(model.index(0,0),"First");model.setData(model.index(1,0),"Second");
        view->setCommandModel(&model);menu.addContentWidget(view);menu.popup({100,100});QVERIFY(QTest::qWaitForWindowExposed(&menu));
        const auto first=model.index(0,0),second=model.index(1,0);moveThroughWindow(view->viewport(),view->visualRect(first).center());QVERIFY(view->pointerOver(first));
        auto *one=new AppMenu(&menu);one->addAction("Context one");view->setContextTarget(first,one);one->popup({400,100});QVERIFY(QTest::qWaitForWindowExposed(one));
        QVERIFY(view->selectionPainted(first));QVERIFY(!view->pointerOver(first));
        AppMenu two(&menu);two.addAction("Context two");view->setContextTarget(second,&two);two.popup({400,200});QVERIFY(QTest::qWaitForWindowExposed(&two));
        one->close();delete one;QVERIFY(view->selectionPainted(second));QVERIFY(!view->selectionPainted(first));QVERIFY(!view->pointerOver(first));
        two.close();QVERIFY(!view->selectionPainted(second));menu.close();
        MenuList editing;editing.setModel(&model);editing.setSelectionPaintPolicy(MenuList::SelectionPaintPolicy::TransientPointer);editing.resize(300,100);editing.show();QVERIFY(QTest::qWaitForWindowExposed(&editing));
        editing.setCurrentIndex(first);editing.holdEditor(first);QVERIFY(editing.indexWidget(first));QVERIFY(editing.selectionPainted(first));
        AppMenu context;context.addAction("Other target");editing.setContextTarget(second,&context);context.popup({400,100});QVERIFY(QTest::qWaitForWindowExposed(&context));
        QVERIFY(!editing.selectionPainted(first));QVERIFY(editing.selectionPainted(second));context.close();QVERIFY(editing.selectionPainted(first));QVERIFY(!editing.selectionPainted(second));
    }
    void commandRowsReorderAsPairsWithoutRecreatingOrInvokingButtons_data(){
        QTest::addColumn<int>("slot");QTest::addColumn<bool>("submenu");QTest::addColumn<bool>("dark");
        for(int slot=0;slot<2;++slot)for(bool submenu:{false,true})for(bool dark:{false,true})QTest::newRow(qPrintable(QString("slot-%1-submenu-%2-dark-%3").arg(slot).arg(submenu).arg(dark)))<<slot<<submenu<<dark;
    }
    void commandRowsReorderAsPairsWithoutRecreatingOrInvokingButtons(){
        QFETCH(int,slot);QFETCH(bool,submenu);QFETCH(bool,dark);const bool previous=Theme::dark;const auto restore=qScopeGuard([&]{Theme::setDark(previous);});Theme::setDark(dark);AppMenu menu;
        auto *copy=menu.addAction("Copy"),*paste=submenu?menu.addSubMenu("Paste")->menuAction():menu.addAction("Paste"),*properties=menu.addAction("Properties");
        if(submenu)paste->menu()->addAction("Nested command");
        copy->setObjectName("copy");paste->setObjectName("paste");properties->setObjectName("properties");
        menu.addActionPair(copy,paste);menu.addSeparator();menu.presentCommand(properties);
        QPointer<QAbstractButton> first;for(auto *button:menu.findChildren<QAbstractButton *>())if(button->text()==(slot?paste:copy)->text())first=button;
        QVERIFY(first);QSignalSpy copied(copy,&QAction::triggered),pasted(paste,&QAction::triggered);QStringList saved;
        menu.setRowOrder({"copy+paste","properties"},[&](QStringList order){saved=order;});
        menu.popup(QPoint(120,120));QVERIFY(QTest::qWaitForWindowExposed(&menu));
        QAbstractButton *target=nullptr;for(auto *button:menu.findChildren<QAbstractButton *>())if(button->text()==properties->text())target=button;
        QVERIFY(target);QTest::mousePress(first,Qt::LeftButton);
        const auto end=target->mapToGlobal(QPoint(target->width()/2,target->height()-2));
        QScopedPointer<QDrag> drag(menu.createRowDrag());QVERIFY(drag);QVERIFY(!drag->pixmap().isNull());
        const auto pixels=drag->pixmap().toImage();QCOMPARE(pixels.pixelColor(0,0).alpha(),0);QCOMPARE(pixels.pixelColor(pixels.width()-1,pixels.height()-1).alpha(),0);
        QCOMPARE(menu.createRowDrag(),drag.data());
        QVERIFY(drag->pixmap().deviceIndependentSize().width()>first->width());
        const auto local=menu.mapFromGlobal(end);
        QMimeData foreign;foreign.setData("application/x-crf-menu-row","foreign");
        QDragEnterEvent rejected(local,Qt::MoveAction,&foreign,Qt::LeftButton,Qt::NoModifier);QApplication::sendEvent(&menu,&rejected);QVERIFY(!rejected.isAccepted());
        QDragEnterEvent enter(local,Qt::MoveAction,drag->mimeData(),Qt::LeftButton,Qt::NoModifier);QApplication::sendEvent(&menu,&enter);QVERIFY(enter.isAccepted());
        QDragMoveEvent move(local,Qt::MoveAction,drag->mimeData(),Qt::LeftButton,Qt::NoModifier);QApplication::sendEvent(&menu,&move);QVERIFY(move.isAccepted());QVERIFY(!menu.rowDropIndicatorRect().isEmpty());
        QDropEvent drop(local,Qt::MoveAction,drag->mimeData(),Qt::LeftButton,Qt::NoModifier);QApplication::sendEvent(&menu,&drop);QVERIFY(drop.isAccepted());QVERIFY(menu.rowDropIndicatorRect().isEmpty());
        QTest::mouseRelease(first,Qt::LeftButton);
        auto expected=menu.rowOrder();expected.removeAll("properties");expected.removeAll("copy+paste");QCOMPARE(expected.size(),1);
        QCOMPARE(menu.rowOrder(),QStringList({expected.first(),"properties","copy+paste"}));QCOMPARE(saved,menu.rowOrder());
        const int objects=menu.findChildren<QObject *>().size();
        for(int cycle=0;cycle<20;++cycle){QVERIFY(menu.moveRow("copy+paste","properties"));QVERIFY(menu.moveRow("copy+paste",{}));}
        QCOMPARE(menu.findChildren<QObject *>().size(),objects);
        QVERIFY(first);QCOMPARE(copied.count(),0);QCOMPARE(pasted.count(),0);QVERIFY(menu.isVisible());
        QTest::mousePress(first,Qt::LeftButton);
        // The retired native object may die after the next press was admitted.
        // It must not clear that newer gesture, including submenu anchors.
        drag.reset();QScopedPointer<QDrag> cancelled(menu.createRowDrag());QVERIFY(cancelled);
        QVERIFY(cancelled->source()!=&menu);QVERIFY(qobject_cast<QWidget *>(cancelled->source()));
        const auto cancelPoint=menu.bodyRect().center();
        QDragEnterEvent reenter(cancelPoint,Qt::MoveAction,cancelled->mimeData(),Qt::LeftButton,Qt::NoModifier);QApplication::sendEvent(&menu,&reenter);QVERIFY(reenter.isAccepted());
        QDragMoveEvent again(cancelPoint,Qt::MoveAction,cancelled->mimeData(),Qt::LeftButton,Qt::NoModifier);QApplication::sendEvent(&menu,&again);QVERIFY(again.isAccepted());QVERIFY(!menu.rowDropIndicatorRect().isEmpty());
        QDragLeaveEvent leave;QApplication::sendEvent(&menu,&leave);QVERIFY(menu.rowDropIndicatorRect().isEmpty());
        menu.close();QVERIFY(menu.rowDropIndicatorRect().isEmpty());menu.popup({120,120});QVERIFY(QTest::qWaitForWindowExposed(&menu));
        QDragEnterEvent expired(local,Qt::MoveAction,cancelled->mimeData(),Qt::LeftButton,Qt::NoModifier);QApplication::sendEvent(&menu,&expired);QVERIFY(!expired.isAccepted());cancelled.reset();
        menu.close();QCoreApplication::sendPostedEvents(nullptr,QEvent::DeferredDelete);QVERIFY(first);
    }
    void consumedHeldMovesDoNotLeaveACommandPressedOutsideItsBounds(){
        class ConsumeMove final:public QObject {bool eventFilter(QObject *,QEvent *event)override{return event->type()==QEvent::MouseMove;}} consume;
        QWidget host;host.resize(500,160);QAction action("Command",&host);ActionButton button(&action,{},0,&host,ActionButton::Appearance::Plain);button.move(20,20);
        host.show();QVERIFY(QTest::qWaitForWindowExposed(&host));const auto outside=host.mapToGlobal(QPoint(450,120));movePointer(&button,outside);
        const auto neutral=button.grab().toImage();QTest::mousePress(&button,Qt::LeftButton);QVERIFY(button.isDown());button.installEventFilter(&consume);
        QMouseEvent move(QEvent::MouseMove,button.mapFromGlobal(outside),outside,Qt::NoButton,Qt::LeftButton,Qt::NoModifier);QApplication::sendEvent(&button,&move);
        QVERIFY(button.isDown());QCOMPARE(button.grab().toImage(),neutral);
        QMouseEvent release(QEvent::MouseButtonRelease,button.mapFromGlobal(outside),outside,Qt::LeftButton,Qt::NoButton,Qt::NoModifier);QApplication::sendEvent(&button,&release);QVERIFY(!button.isDown());
    }
    void cancelledActivationCannotRearmItsPaintAfterGrabRetirement(){
        const bool previous=Theme::dark;const auto restore=qScopeGuard([&]{Theme::setDark(previous);});
        for(bool dark:{false,true}){
            Theme::setDark(dark);QWidget host;QVBoxLayout layout(&host);QAction original("Original",&host),next("Next",&host);
            ActionButton first(&original,{},220,&host,ActionButton::Appearance::Plain),second(&next,{},220,&host,ActionButton::Appearance::Plain);layout.addWidget(&first);layout.addWidget(&second);host.show();QVERIFY(QTest::qWaitForWindowExposed(&host));
            PopupSurface::reconcileContentHover(&host,host.mapToGlobal(QPoint(-20,-20)));const auto neutral=first.grab().toImage();QSignalSpy invoked(&original,&QAction::triggered);
            QTest::mousePress(&first,Qt::LeftButton);first.cancelActivation();QEvent ungrab(QEvent::UngrabMouse);QApplication::sendEvent(&first,&ungrab);
            // Native grab return can re-arm QAbstractButton's private down state
            // without admitting a new activation. It must remain terminally cancelled.
            first.setDown(true);PopupSurface::reconcileContentHover(&host,second.mapToGlobal(second.rect().center()));
            QVERIFY(first.isDown());QCOMPARE(first.grab().toImage(),neutral);QVERIFY(PopupSurface::pointerOver(&second));QVERIFY(!PopupSurface::pointerOver(&first));
            QTest::mouseRelease(&first,Qt::LeftButton);QCOMPARE(invoked.size(),0);
            QTest::keyClick(&first,Qt::Key_Tab);first.setDown(true);PopupSurface::reconcileContentHover(&host,second.mapToGlobal(second.rect().center()));QCOMPARE(first.grab().toImage(),neutral);first.setDown(false);
            QTest::keyPress(&first,Qt::Key_Space);QVERIFY(first.grab().toImage()!=neutral);QTest::keyRelease(&first,Qt::Key_Space);QCOMPARE(invoked.size(),1);
            QTest::mouseClick(&first,Qt::LeftButton);QCOMPARE(invoked.size(),2);
        }
    }
    void iconlessCommandRowsDoNotReserveAnEmptyGlyphSlot(){
        AppMenu menu;auto *action=new QAction("Plain child",&menu);menu.addAction(action);menu.presentCommand(action);
        ActionButton reference(action,{},0,nullptr,ActionButton::Appearance::Plain);reference.setFlexibleWidth(true);
        ActionButton *button=nullptr;for(auto *candidate:menu.findChildren<QAbstractButton *>())if(candidate->text()==action->text())button=dynamic_cast<ActionButton *>(candidate);
        QVERIFY(button);QCOMPARE(button->presentationSize(false),reference.presentationSize(false));
        auto *sibling=new QAction("With artwork",&menu);sibling->setIcon(Icons::glyph("copy"));menu.addAction(sibling);menu.presentCommand(sibling);menu.refreshContentLayout();
        reference.setGlyphSlotEnabled(true);QCOMPARE(button->presentationSize(false),reference.presentationSize(false));
        auto *child=menu.addSubMenu("Independent level");auto *plain=child->addAction("Plain child");child->presentCommand(plain);child->refreshContentLayout();
        ActionButton *childButton=nullptr;for(auto *candidate:child->findChildren<QAbstractButton *>())if(candidate->text()==plain->text())childButton=dynamic_cast<ActionButton *>(candidate);
        QVERIFY(childButton);reference.setGlyphSlotEnabled(false);QCOMPARE(childButton->presentationSize(false),reference.presentationSize(false));
        sibling->setIcon(QIcon());menu.refreshContentLayout();QCOMPARE(button->presentationSize(false),reference.presentationSize(false));
    }
    void reorderedSeparatorBlocksMatchTheReopenedMenu(){
        const auto populate=[](AppMenu &menu){for(const auto &id:QStringList{"one","two","three"}){if(id=="three")menu.addSeparator();auto *action=menu.addAction(id);action->setObjectName(id);menu.presentCommand(action);}};
        const auto signature=[](const AppMenu &menu){QStringList result;for(auto *action:menu.actions())result.append(action->isSeparator()?QString("separator"):action->property("menuRowId").toString());return result;};
        AppMenu live;populate(live);live.setRowOrder(live.rowOrder(),[](const auto &){});QVERIFY(live.moveRow("three","one"));
        QCOMPARE(signature(live),QStringList({"three","one","two","separator"}));
        AppMenu reopened;populate(reopened);reopened.setRowOrder(live.rowOrder(),{});QCOMPARE(signature(reopened),signature(live));
    }
    void dropFeedbackAndCommitAgreeOnBothSidesOfADivider(){
        for(bool below:{false,true}){
            const auto populate=[](AppMenu &menu){auto *a=menu.addAction("First");a->setObjectName("first");menu.presentCommand(a);menu.addSeparator();auto *b=menu.addAction("Second");b->setObjectName("second");menu.presentCommand(b);};
            AppMenu menu;populate(menu);menu.setRowOrder(menu.rowOrder(),[](const auto &){});menu.popup({120,120});QVERIFY(QTest::qWaitForWindowExposed(&menu));
            QAction *divider=nullptr;QAbstractButton *first=nullptr;for(auto *action:menu.actions())if(action->isSeparator())divider=action;
            for(auto *button:menu.findChildren<QAbstractButton *>())if(button->text()=="First")first=button;QVERIFY(first);QVERIFY(divider);
            const auto dividerRect=menu.actionGeometry(divider);const auto point=QPoint(dividerRect.center().x(),below?dividerRect.bottom()+1:dividerRect.top());
            QTest::mousePress(first,Qt::LeftButton);QScopedPointer<QDrag> drag(menu.createRowDrag());QVERIFY(drag);
            QDragEnterEvent enter(point,Qt::MoveAction,drag->mimeData(),Qt::LeftButton,Qt::NoModifier);QApplication::sendEvent(&menu,&enter);QVERIFY(enter.isAccepted());
            QDragMoveEvent move(point,Qt::MoveAction,drag->mimeData(),Qt::LeftButton,Qt::NoModifier);QApplication::sendEvent(&menu,&move);QVERIFY(move.isAccepted());
            const auto line=menu.rowDropIndicatorRect();QVERIFY(below?line.top()>dividerRect.bottom():line.top()<=dividerRect.top());
            QDropEvent drop(point,Qt::MoveAction,drag->mimeData(),Qt::LeftButton,Qt::NoModifier);QApplication::sendEvent(&menu,&drop);QVERIFY(drop.isAccepted());QTest::mouseRelease(first,Qt::LeftButton);
            const auto order=menu.rowOrder();const int split=order.indexOf(divider->property("menuRowId").toString());QVERIFY(below?order.indexOf("first")>split:order.indexOf("first")<split);
            AppMenu reopened;populate(reopened);reopened.setRowOrder(order,{});QCOMPARE(reopened.rowOrder(),order);menu.close();
        }
    }
    void clickingAnOpenSubmenuParentDoesNotRecreateThePopup(){
        for(bool virtualRows:{false,true}){
            AppMenu menu;QStandardItemModel model;MenuList *view=nullptr;
            auto *child=menu.addSubMenu("Child");child->addAction("Nested");
            if(virtualRows){
                model.appendRow(new QStandardItem("Child"));view=new MenuList;
                view->setCommandModel(&model);menu.addContentWidget(view);
                child->setContentAnchor(view->viewport(),[view,&model]{return view->visualRect(model.index(0,0));});
            }
            menu.popup(QPoint(120,120));QVERIFY(QTest::qWaitForWindowExposed(&menu));
            const auto point=virtualRows?view->viewport()->mapToGlobal(view->visualRect(model.index(0,0)).center()):menu.mapToGlobal(menu.actionGeometry(child->menuAction()).center());
            child->popup(point+QPoint(120,0));QVERIFY(QTest::qWaitForWindowExposed(child));
            QSignalSpy hidden(child,&QMenu::aboutToHide),shown(child,&QMenu::aboutToShow);
            for(int repeat=0;repeat<4;++repeat){
                m_input.mouse(child->windowHandle(),QEvent::MouseButtonPress,child->mapFromGlobal(point),Qt::LeftButton,Qt::LeftButton);
                m_input.mouse(child->windowHandle(),QEvent::MouseButtonRelease,child->mapFromGlobal(point),Qt::LeftButton,{});
                QVERIFY(child->isVisible());QCOMPARE(hidden.count(),0);QCOMPARE(shown.count(),0);
            }
            menu.close();
        }
    }
    void virtualSubmenuRetiresWhenThePointerEntersAnotherParentRow(){
        AppMenu menu;QStandardItemModel model;model.appendRow(new QStandardItem("Branch"));model.appendRow(new QStandardItem("Other"));
        auto *view=new MenuList;view->setCommandModel(&model);menu.addContentWidget(view);
        auto *child=new AppMenu(&menu);child->addAction("Nested");
        child->setContentAnchor(view->viewport(),[view,&model]{return view->visualRect(model.index(0,0));});
        menu.popup(QPoint(120,120));QVERIFY(QTest::qWaitForWindowExposed(&menu));
        child->popup(menu.mapToGlobal(menu.rect().topRight()));QVERIFY(QTest::qWaitForWindowExposed(child));
        const auto global=view->viewport()->mapToGlobal(view->visualRect(model.index(1,0)).center());
        m_input.mouse(child->windowHandle(),QEvent::MouseMove,child->mapFromGlobal(global));
        QVERIFY(menu.isVisible());QVERIFY(!child->isVisible());
    }
    void delayedParentEnterCannotReplaceANewerChildPointerPosition(){
        AppMenu menu;QStandardItemModel model;model.appendRow(new QStandardItem("Branch"));model.appendRow(new QStandardItem("Other"));
        auto *view=new MenuList;view->setCommandModel(&model);menu.addContentWidget(view);
        auto *child=new AppMenu(&menu);auto *command=child->addAction("Nested");child->presentCommand(command);
        child->setContentAnchor(view->viewport(),[view,&model]{return view->visualRect(model.index(0,0));});
        menu.popup(QPoint(120,120));QVERIFY(QTest::qWaitForWindowExposed(&menu));
        m_input.mouse(menu.windowHandle(),QEvent::MouseMove,view->viewport()->mapTo(&menu,view->visualRect(model.index(0,0)).center()));
        child->popup(menu.mapToGlobal(menu.rect().topRight()));QVERIFY(QTest::qWaitForWindowExposed(child));
        const auto point=child->actionGeometry(child->actions().first()).center();m_input.mouse(child->windowHandle(),QEvent::MouseMove,point);
        const auto old=view->viewport()->mapToGlobal(view->visualRect(model.index(1,0)).center());
        QEnterEvent delayed(QPointF(menu.mapFromGlobal(old)),QPointF(menu.mapFromGlobal(old)),QPointF(old));QApplication::sendEvent(&menu,&delayed);
        QVERIFY(menu.isVisible());QVERIFY(child->isVisible());
        m_input.mouse(child->windowHandle(),QEvent::MouseMove,child->mapFromGlobal(old));QVERIFY(!child->isVisible());menu.close();
    }
    void virtualSubmenuParentsDoNotPaintNativeSelectionAsChosen(){
        QStandardItemModel model;model.appendRow(new QStandardItem("Branch"));model.setData(model.index(0,0),true,MenuList::SubmenuRole);
        MenuList view;view.setCommandModel(&model);
        const auto render=[&](bool selected){
            QImage image(300,Theme::menuRowHeight(),QImage::Format_ARGB32_Premultiplied);image.fill(Qt::white);
            QPainter painter(&image);QStyleOptionViewItem option;option.rect=image.rect();option.state=QStyle::State_Enabled;
            if(selected)option.state|=QStyle::State_Selected;
            view.itemDelegate()->paint(&painter,option,model.index(0,0));return image;
        };
        QCOMPARE(render(true),render(false));
    }
    void addressCommitDoesNotTransferFocusToTheNextField(){
        QWidget host;auto *layout=new QVBoxLayout(&host);auto *path=new PathBar;auto *filter=new TextInput;
        layout->addWidget(path);layout->addWidget(filter);host.resize(600,180);host.show();QVERIFY(QTest::qWaitForWindowExposed(&host));m_input.activate(host.windowHandle());
        path->setAddress("C:/folder");path->setEditing(true);QCOMPARE(QApplication::focusWidget(),path->editor());
        path->setEditing(false);QVERIFY(!filter->hasFocus());QCOMPARE(QApplication::focusWidget(),path);
    }
    void nativeSubmenuUsesWindowRoutingWithoutLosingParentAction(){
        QFETCH(bool,enterParentFirst);
        QWidget host;host.resize(900,700);host.show();QVERIFY(QTest::qWaitForWindowExposed(&host));
        AppMenu menu(&host);auto *child=menu.addSubMenu("Child");child->addAction("Nested");
        menu.popup(host.mapToGlobal(QPoint(50,50)));QVERIFY(QTest::qWaitForWindowExposed(&menu));
        QTest::keyClick(&menu,Qt::Key_Down);QTest::keyClick(&menu,Qt::Key_Right);
        QTRY_VERIFY(child->isVisible());QCOMPARE(menu.activeAction(),child->menuAction());
        moveThroughWindow(&host,QPoint(850,650));
        QCOMPARE(menu.activeAction(),child->menuAction());QVERIFY(child->isVisible());
        if(enterParentFirst)moveThroughWindow(&menu,menu.actionGeometry(child->menuAction()).center());
        moveThroughWindow(child,child->actionGeometry(child->actions().first()).center());
        QCOMPARE(menu.activeAction(),child->menuAction());QVERIFY(child->isVisible());
        moveThroughWindow(&host,QPoint(850,650));
        QVERIFY(!menu.activeAction());QVERIFY(!child->isVisible());
    }
};
#include "helpers/widget_test_entry.h"
FRAME_WIDGET_TEST_MAIN(PopupLifetimeTests)
#include "popup_lifetime_test.moc"
