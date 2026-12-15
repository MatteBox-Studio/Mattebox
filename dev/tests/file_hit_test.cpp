#include <QtTest>
#include <QAbstractItemView>
#include <QAbstractButton>
#include <QWidgetAction>
#include <QPushButton>
#include <QStandardItemModel>
#include <QTemporaryDir>
#include <QMouseEvent>
#include <QVariantAnimation>
#include "ui/controls/wrap_layout.h"
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QInputMethodEvent>
#include <QDragEnterEvent>
#include <QDragMoveEvent>
#include <QDropEvent>
#include "ui/controls/app_tool_tip.h"
#include <QDragLeaveEvent>
#include <QWheelEvent>
#include <QMimeData>
#include <QDir>
#include <QFile>
#include <QStorageInfo>
#include <QScrollBar>
#include <QHeaderView>
#include <QClipboard>
#include <QContextMenuEvent>
#ifdef Q_OS_WIN
#include <qt_windows.h>
#include <shlobj.h>
#include <wrl/client.h>
#endif
#include "ui/models/local_files.h"
#include "ui/models/file_model.h"
#include "ui/models/local_file_snapshot.h"
#include "ui/models/file_hierarchy.h"
#include "ui/controls/task_progress.h"
#include "ui/pages/files_page.h"
#include "ui/windows/child_window_host.h"
#include "ui/pages/file_properties_page.h"
#include "ui/controls/app_menu.h"
#include "ui/controls/action_button.h"
#include "ui/controls/app_dialog.h"
#include "ui/controls/text_input.h"
#include "ui/controls/file_viewport_fade.h"
#include "ui/controls/file_bookmarks_menu.h"
#include "ui/controls/menu_list.h"
#include "runtime/file_creation.h"
#include "runtime/file_operations.h"
#include "runtime/file_bookmarks.h"
#include "runtime/file_shell_commands.h"
#include <QPainter>
#include <memory>
#include "runtime/runtime_paths.h"
#include "ui/controls/file_table.h"
#include "ui/controls/file_tree.h"
#include "ui/controls/file_tiles.h"
#include "ui/controls/file_browser.h"
#include "ui/controls/wrapped_text_input.h"
#include "ui/controls/selectable_label.h"
#include "ui/controls/selection_band.h"
#include "ui/controls/file_drag_source.h"
#include "helpers/file_drag_handoff_probe.h"
#include "ui/controls/smooth_scroll.h"
#include "ui/delegates/file_delegate.h"
#include "ui/theme/theme.h"
#include "ui/theme/icons.h"
#include "imported/runtime_smoke_input.h"

class ProjectedStateProbe final:public QStyledItemDelegate {
public:
    mutable QList<QPair<QPersistentModelIndex,QStyle::State>> seen;
    FileDelegate delegate;
    explicit ProjectedStateProbe(QObject *parent):QStyledItemDelegate(parent){}
    void paint(QPainter *p,const QStyleOptionViewItem &option,const QModelIndex &index)const override{seen.append({index,option.state});delegate.paint(p,option,index);}
    QSize sizeHint(const QStyleOptionViewItem &option,const QModelIndex &index)const override{return delegate.sizeHint(option,index);}
};
#include "helpers/menu_show_probe.h"

class FileHitTests final:public QObject{
    Q_OBJECT
    QTemporaryDir m_root;
    RuntimeSmokeInput m_input{false};
    void mouse(QAbstractItemView *view,QEvent::Type type,QPoint point,Qt::MouseButton button=Qt::NoButton,Qt::MouseButtons buttons={}){
        m_input.mouse(view->windowHandle(),type,view->viewport()->mapTo(view,point),button,buttons);
    }
    void clickBookmarkRename(QListView *view,const QModelIndex &index){
        auto *shared=dynamic_cast<MenuList *>(view);QVERIFY(shared);view->scrollTo(index);QCoreApplication::processEvents();
        auto *popup=view->window();const auto point=view->viewport()->mapTo(popup,view->visualRect(index).center());
        m_input.mouse(popup->windowHandle(),QEvent::MouseMove,point);QCoreApplication::processEvents();
        auto *row=view->indexWidget(index);QVERIFY(row);auto *button=row->findChild<QAbstractButton *>("renameBookmark");
        QVERIFY(button&&button->isVisible()&&button->isEnabled());button->click();
    }
private slots:
    void tooltipPathHeightComesFromTheSameLayoutThatPaintsItsText(){
        const int previous=Theme::scalePercent();const auto restore=qScopeGuard([&]{AppToolTip::hide();Theme::setScalePercent(previous);});
        QWidget source;source.resize(600,300);source.show();QVERIFY(QTest::qWaitForWindowExposed(&source));
        for(int scale:{85,100,150,200}){
            Theme::setScalePercent(scale);
            for(const auto &text:{QString("c:/users/yq/appdata/local/programs"),QString("c:/").repeated(100)}){
                AppToolTip::show(&source,text,source.rect());QWidget *tip=nullptr;for(auto *top:QApplication::topLevelWidgets())if(top->objectName()=="sharedHoverTip"&&top->isVisible())tip=top;
                QVERIFY(tip);const int lines=tip->property("toolTipTextLineCount").toInt();QVERIFY(lines>=1);
                if(text.size()<100)QCOMPARE(lines,1);else QVERIFY(lines>1);
                QCOMPARE(tip->property("toolTipBody").toRect().height(),tip->property("toolTipTextHeight").toInt()+Theme::dp(14));
                tip->grab();AppToolTip::hide();QCoreApplication::sendPostedEvents(nullptr,QEvent::DeferredDelete);
            }
        }
    }
    void bookmarkLeafCommandsShareTheNewWindowCallbackAndReserveTheirOwnSlots(){
        QTemporaryDir preferences,files;const auto restore=qScopeGuard([&]{RuntimePaths::initialize(m_root.path(),false);});QVERIFY(RuntimePaths::initialize(preferences.path(),false));
        auto *store=FileBookmarks::instance();QVERIFY(store->add({{files.path(),"Folder",true}}));
        QStringList collapsedGroups;for(const auto &item:store->rows()){const auto entry=item.toMap();if(entry.value("kind")=="group"&&!entry.value("expanded").toBool())collapsedGroups.append(entry.value("id").toString());}for(const auto &id:collapsedGroups)QVERIFY(store->toggle(id));
        bool computerOpen=false;for(const auto &item:store->rows()){const auto entry=item.toMap();if(entry.value("id")=="system-computer")computerOpen=entry.value("expanded").toBool();}if(!computerOpen)QVERIFY(store->toggle("system-computer"));
        QWidget host,anchor(&host);host.resize(900,700);anchor.setGeometry(20,20,40,30);host.show();QVERIFY(QTest::qWaitForWindowExposed(&host));QString opened;
        auto *menu=showFileBookmarksMenu(&host,&anchor,{},[&](const QString &path,bool){opened=path;});auto *view=dynamic_cast<MenuList *>(menu->findChild<QListView *>());QVERIFY(view);QAbstractButton *chosen=nullptr;bool volume=false;QString expected;
        for(int row=0;row<view->model()->rowCount();++row){const auto index=view->model()->index(row,0);const auto entry=index.data(Qt::UserRole).toMap();if(entry.value("kind")=="group")continue;
            view->scrollTo(index);view->activate(index);auto *editor=view->indexWidget(index);QVERIFY(editor);
            QVERIFY(!editor->findChild<QAbstractButton *>("removeBookmark"));
            if(entry.value("parent")!="system-computer")QVERIFY(!editor->findChild<QAbstractButton *>("openBookmarkInNewWindow"));
            m_input.mouse(menu->windowHandle(),QEvent::MouseMove,view->viewport()->mapTo(menu,view->visualRect(index).center()));
            auto *open=editor->findChild<QAbstractButton *>("openBookmarkInNewWindow");QVERIFY(open);
            QVERIFY(editor->rect().contains(open->geometry()));
            if(auto *remove=editor->findChild<QAbstractButton *>("removeBookmark")){
                auto *alias=editor->findChild<QAbstractButton *>("renameBookmark");QVERIFY(alias);
                QCOMPARE(alias->geometry().left()-open->geometry().right()-1,Theme::dp(4));
                QCOMPARE(remove->geometry().left()-alias->geometry().right()-1,Theme::dp(4));
            }else QVERIFY(entry.value("protected").toBool());
            if(entry.value("parent")=="system-computer"){volume=true;QCOMPARE(editor->findChild<QLabel *>("bookmarkName")->text(),entry.value("name").toString());}
        }
        for(int row=0;row<view->model()->rowCount();++row){const auto index=view->model()->index(row,0);const auto entry=index.data(Qt::UserRole).toMap();if(entry.value("name")=="Folder"){
            expected=entry.value("path").toString();view->scrollTo(index);view->activate(index);m_input.mouse(menu->windowHandle(),QEvent::MouseMove,view->viewport()->mapTo(menu,view->visualRect(index).center()));
            auto *editor=view->indexWidget(index);QVERIFY(editor);chosen=editor->findChild<QAbstractButton *>("openBookmarkInNewWindow");QVERIFY(chosen);
            QPointer<QAbstractButton> retired=chosen,retiredRemove=editor->findChild<QAbstractButton *>("removeBookmark");QVERIFY(retiredRemove);m_input.mouse(menu->windowHandle(),QEvent::MouseMove,QPoint(5,5));QCoreApplication::sendPostedEvents(nullptr,QEvent::DeferredDelete);QVERIFY(retired.isNull());QVERIFY(retiredRemove.isNull());
            m_input.mouse(menu->windowHandle(),QEvent::MouseMove,view->viewport()->mapTo(menu,view->visualRect(index).center()));view->activate(index);chosen=view->indexWidget(index)->findChild<QAbstractButton *>("openBookmarkInNewWindow");break;}}
        QVERIFY(chosen);QVERIFY(volume);chosen->click();QTRY_COMPARE(opened,expected);
    }
    void renameReturnCommitsWithoutActivatingTheEntry(){
        for(auto mode:{FileBrowser::Mode::Details,FileBrowser::Mode::Tree,FileBrowser::Mode::Tiles}){
            FileModel model;FileBrowser browser(&model);browser.setMode(mode);browser.resize(1000,700);browser.show();QVERIFY(QTest::qWaitForWindowExposed(&browser));
            auto *view=browser.activeView();browser.selectIds({model.entry(0).id});QSignalSpy activated(&browser,&FileBrowser::fileActivated);browser.renameSelected();
            QPointer<QWidget> editor;
            if(auto *line=view->findChild<QLineEdit *>()){line->setText("renamed.txt");editor=line;}
            else if(auto *wrapped=view->findChild<WrappedTextInput *>()){wrapped->setPlainText("renamed.txt");editor=wrapped;}
            QVERIFY(editor);QTest::keyPress(editor,Qt::Key_Return);if(editor)QTest::keyRelease(editor,Qt::Key_Return);
            QTRY_COMPARE(model.entry(0).name,QString("renamed.txt"));QCoreApplication::processEvents();QCOMPARE(activated.count(),0);QVERIFY(browser.directory().isEmpty());
        }
    }
    void renameEditorsRemainCenteredOnTheWholeRowAtEveryScale(){
        const int old=Theme::scalePercent();const auto restore=qScopeGuard([&]{Theme::setScalePercent(old);});
        for(int scale:{85,100,125,150,175,200})for(int zoom:{80,100,120,160})for(auto mode:{FileBrowser::Mode::Tree,FileBrowser::Mode::Details}){
            Theme::setScalePercent(scale);FileModel model;FileBrowser browser(&model);browser.setMode(mode);browser.resize(1000,700);browser.show();QVERIFY(QTest::qWaitForWindowExposed(&browser));
            browser.setZoom(zoom);auto *view=browser.activeView();view->doItemsLayout();const int column=view->property("fileNameColumn").toInt();const auto index=view->model()->index(0,column,view->rootIndex());QVERIFY(index.isValid());
            QStyleOptionViewItem option;option.widget=view;option.rect=view->visualRect(index);auto *delegate=view->itemDelegate();
            std::unique_ptr<QWidget> editor(delegate->createEditor(view->viewport(),option,index));QVERIFY(editor);delegate->setEditorData(editor.get(),index);delegate->updateEditorGeometry(editor.get(),option,index);
            QVERIFY2(qAbs(QRectF(editor->geometry()).center().y()-QRectF(option.rect).center().y())<=.5,
                qPrintable(QString("scale=%1 zoom=%2 row=%3 editor=%4").arg(scale).arg(zoom).arg(option.rect.y()).arg(editor->y())));
        }
    }
    void rightButtonMotionCannotInitiateAnyWidgetDragButContextClicksRemain(){
        class Receiver final:public QWidget {public:int rightMoves=0,leftMoves=0,presses=0,releases=0,menus=0;
            bool event(QEvent *event)override{
                if(event->type()==QEvent::MouseMove){if(static_cast<QMouseEvent *>(event)->buttons().testFlag(Qt::RightButton))++rightMoves;else ++leftMoves;}
                if(event->type()==QEvent::MouseButtonPress)++presses;if(event->type()==QEvent::MouseButtonRelease)++releases;
                if(event->type()==QEvent::ContextMenu)++menus;return QWidget::event(event);
            }
        } widget;
        widget.resize(200,100);widget.show();QVERIFY(QTest::qWaitForWindowExposed(&widget));
        const QPoint point(20,20);const auto global=widget.mapToGlobal(point);
        QMouseEvent press(QEvent::MouseButtonPress,point,global,Qt::RightButton,Qt::RightButton,Qt::NoModifier);QApplication::sendEvent(&widget,&press);
        QMouseEvent right(QEvent::MouseMove,point,global,Qt::NoButton,Qt::RightButton,Qt::NoModifier);QApplication::sendEvent(&widget,&right);
        QMouseEvent release(QEvent::MouseButtonRelease,point,global,Qt::RightButton,Qt::NoButton,Qt::NoModifier);QApplication::sendEvent(&widget,&release);
        QMouseEvent left(QEvent::MouseMove,point,global,Qt::NoButton,Qt::LeftButton,Qt::NoModifier);QApplication::sendEvent(&widget,&left);
        QContextMenuEvent menu(QContextMenuEvent::Mouse,point,global);QApplication::sendEvent(&widget,&menu);
        QCOMPARE(widget.rightMoves,0);QCOMPARE(widget.leftMoves,1);QCOMPARE(widget.presses,1);QCOMPARE(widget.releases,1);QCOMPARE(widget.menus,1);
    }
    void modifierKeysKeepTheActualRowHoverWithoutRequiringAnotherMouseMove(){
        for(auto mode:{FileBrowser::Mode::Details,FileBrowser::Mode::Tree,FileBrowser::Mode::Tiles}){
            FileModel model;FileBrowser browser(&model);browser.setMode(mode);browser.resize(1000,700);browser.show();QVERIFY(QTest::qWaitForWindowExposed(&browser));
            auto *view=browser.activeView();const int column=view->property("fileNameColumn").toInt();QTRY_VERIFY(view->model()->index(1,column,view->rootIndex()).isValid());QTRY_VERIFY(!view->visualRect(view->model()->index(1,column,view->rootIndex())).isEmpty());const auto point=view->visualRect(view->model()->index(1,column,view->rootIndex())).center();
            m_input.mouse(browser.windowHandle(),QEvent::MouseMove,view->viewport()->mapTo(&browser,point));
            const auto before=view->property("filePointerIndex").value<QPersistentModelIndex>();QVERIFY2(before.isValid(),qPrintable(QString("mode=%1 point=%2,%3 viewport=%4x%5").arg(int(mode)).arg(point.x()).arg(point.y()).arg(view->viewport()->width()).arg(view->viewport()->height())));
            QKeyEvent key(QEvent::KeyPress,Qt::Key_Control,Qt::ControlModifier);QApplication::sendEvent(view->viewport(),&key);
            QCOMPARE(view->property("filePointerIndex").value<QPersistentModelIndex>(),before);
        }
    }
    void repeatedLocalFolderMovesAndSamePositionDropsRetireEveryDragSession(){
        for(auto mode:{FileBrowser::Mode::Details,FileBrowser::Mode::Tree,FileBrowser::Mode::Tiles}){
            QTemporaryDir root;QDir directory(root.path());QVERIFY(directory.mkpath("source/nested"));QVERIFY(directory.mkdir("destination"));
            QFile file(root.filePath("source/nested/item.txt"));QVERIFY(file.open(QIODevice::WriteOnly));file.write("fixture");file.close();
            FileBrowser browser;browser.resize(1000,700);browser.setMode(mode);browser.show();QVERIFY(QTest::qWaitForWindowExposed(&browser));QVERIFY(browser.navigate(root.path()));
            auto *local=browser.localFiles();QTRY_VERIFY(local->isDirectoryLoaded(root.path()));
            QSignalSpy completed(local,&LocalFiles::operationFinished),handedOff(FileOperations::instance(),&FileOperations::transferHandedOff);
            browser.selectIds({root.filePath("destination")});QTRY_COMPARE(browser.selectedIds().size(),1);
            auto *view=browser.activeView();auto target=view->selectionModel()->selectedRows(0).value(0);QVERIFY(target.isValid());
            if(auto *tree=qobject_cast<QTreeView *>(view)){
                browser.selectIds({root.filePath("source")});const auto origin=view->selectionModel()->selectedRows(0).value(0);
                tree->expand(origin);QTRY_VERIFY(local->isDirectoryLoaded(root.filePath("source")));
                browser.selectIds({root.filePath("destination")});target=view->selectionModel()->selectedRows(0).value(0);
            }
            QMimeData first;first.setUrls({QUrl::fromLocalFile(root.filePath("source"))});const auto point=view->visualRect(target).center();
            QDragEnterEvent enter(point,Qt::MoveAction,&first,Qt::LeftButton,Qt::NoModifier);QApplication::sendEvent(view->viewport(),&enter);QVERIFY(enter.isAccepted());
            QDropEvent drop(point,Qt::MoveAction,&first,Qt::LeftButton,Qt::NoModifier);QApplication::sendEvent(view->viewport(),&drop);QVERIFY(drop.isAccepted());
            QTRY_VERIFY(completed.size()+handedOff.size()==1);if(!completed.isEmpty())QVERIFY(completed.last()[0].toBool());else QTRY_VERIFY_WITH_TIMEOUT(QFileInfo::exists(root.filePath("destination/source/nested/item.txt")),15000);QVERIFY(!SmoothScroll::dragActive(view));
            QVERIFY(browser.navigate(root.filePath("destination")));QTRY_VERIFY(local->isDirectoryLoaded(browser.directory()));
            browser.selectIds({root.filePath("destination/source")});QTRY_COMPARE(browser.selectedIds().size(),1);
            view=browser.activeView();target=view->selectionModel()->selectedRows(0).value(0);QVERIFY(target.isValid());
            const auto same=view->visualRect(target).center();
            for(int repeat=0;repeat<24;++repeat){
                QMimeData second;second.setUrls({QUrl::fromLocalFile(root.filePath("destination/source"))});
                QDragEnterEvent again(same,Qt::MoveAction,&second,Qt::LeftButton,Qt::NoModifier);QApplication::sendEvent(view->viewport(),&again);QVERIFY(again.isAccepted());
                QDragMoveEvent move(same,Qt::MoveAction,&second,Qt::LeftButton,Qt::NoModifier);QApplication::sendEvent(view->viewport(),&move);QVERIFY(!move.isAccepted());
                QDropEvent invalid(same,Qt::MoveAction,&second,Qt::LeftButton,Qt::NoModifier);QApplication::sendEvent(view->viewport(),&invalid);QVERIFY(!invalid.isAccepted());
                QDragLeaveEvent leave;QApplication::sendEvent(view->viewport(),&leave);QCoreApplication::processEvents();
                QVERIFY(!SmoothScroll::dragActive(view));QVERIFY(!browser.findChild<QWidget *>("fileTransferPreview"));
            }
            QCOMPARE(completed.size()+handedOff.size(),1);QCOMPARE(FileOperations::instance()->pendingCount(),0);
        }
    }
    void initTestCase(){QVERIFY(RuntimePaths::initialize(m_root.path(),false));}
    void repeatedBandPressDoesNotRetainThePreviousHover(){
        for(int mode=0;mode<3;++mode){
            QStandardItemModel model(6,2);model.setProperty("fileNameColumn",0);
            for(int row=0;row<6;++row)for(int column=0;column<2;++column){
                model.setData(model.index(row,column),column==0?QString("Item %1").arg(row):QString());
                model.setData(model.index(row,column),QString::number(row),FileModel::IdentityRole);
                model.setData(model.index(row,column),column==0?FileModel::Name:FileModel::Size,FileModel::ColumnKindRole);
            }
            std::unique_ptr<QAbstractItemView> view(mode==0?static_cast<QAbstractItemView *>(new FileTable(&model)):mode==1?static_cast<QAbstractItemView *>(new FileTree(&model)):static_cast<QAbstractItemView *>(new FileTiles(&model)));
            view->resize(900,650);view->show();QVERIFY(QTest::qWaitForWindowExposed(view.get()));view->doItemsLayout();
            const auto first=view->model()->index(0,0);const auto last=view->model()->index(3,0);
            const auto blankPoint=[&](const QModelIndex &target){
                for(int y=3;y<view->viewport()->height();y+=3)for(int x=view->viewport()->width()-4;x>=3;x-=3){
                    const QPoint point(x,y);const auto index=view->indexAt(point);
                    if(index.siblingAtColumn(0)==target&&!FileDelegate::contentHit(view.get(),point)&&
                       !FileDelegate::selectionIndicatorRect(view.get(),index).contains(point))return point;
                }
                return QPoint(-1,-1);
            };
            const auto start=blankPoint(first),end=blankPoint(last);
            QCOMPARE(view->indexAt(start).row(),first.row());QCOMPARE(view->indexAt(end).row(),last.row());
            QVERIFY2(!FileDelegate::contentHit(view.get(),end),qPrintable(QString("Blank start required in mode %1").arg(mode)));
            mouse(view.get(),QEvent::MouseMove,start);
            QVERIFY(FileDelegate::isHovered(view.get(),first));
            mouse(view.get(),QEvent::MouseButtonPress,start,Qt::LeftButton,Qt::LeftButton);
            QVERIFY2(FileDelegate::isHovered(view.get(),first),"Pressing empty row space must preserve its current hover face");
            mouse(view.get(),QEvent::MouseMove,end,Qt::NoButton,Qt::LeftButton);
            mouse(view.get(),QEvent::MouseButtonRelease,end,Qt::LeftButton);
            QVERIFY2(!FileDelegate::isHovered(view.get(),first,true),"Release must retire the first band's old hover record");
            mouse(view.get(),QEvent::MouseButtonPress,end,Qt::LeftButton,Qt::LeftButton);
            QVERIFY2(!FileDelegate::isHovered(view.get(),first,true),"A repeated stationary band press must not retain the old native or projected hover");
            mouse(view.get(),QEvent::MouseButtonRelease,end,Qt::LeftButton);
            QVERIFY2(!FileDelegate::isHovered(view.get(),first,true),"The second release must not restore an old hover record");
            verifySelectionBandRetiresAtDragHandoff(view.get(),start,end,[this](auto... args){mouse(args...);});
        }
    }
    void applicationContextChoicesControlTheExistingMenuCommands(){
        QTemporaryDir data,files;const auto restore=qScopeGuard([&]{RuntimePaths::initialize(m_root.path(),false);});QVERIFY(RuntimePaths::initialize(data.path(),false));
        QVERIFY(QDir(files.path()).mkdir("Child"));FilesPage page(nullptr,nullptr,true);page.resize(1000,600);page.show();QVERIFY(QTest::qWaitForWindowExposed(&page));
        auto *browser=page.browser();QVERIFY(browser->navigate(files.path()));QTRY_VERIFY(browser->settleRestoration());browser->selectIds({files.filePath("Child")});
        FileShellCommands preferences;auto *view=browser->activeView();
        for(bool enabled:{false,true}){
            for(const auto &name:QStringList{"copyPaths","openInNewWindow"})QVERIFY(preferences.setChosen(FileShellCommands::applicationCommandId(name),enabled));
            bool inspected=false;MenuShowProbe probe;probe.owner=&page;probe.shown=[&](QMenu *menu){QMetaObject::invokeMethod(menu,[&,menu]{
                const auto close=qScopeGuard([&]{menu->close();});bool copy=false,open=false;
                for(auto *action:menu->actions()){const auto id=action->property("menuRowId").toString();copy|=id=="copyPathsMenuSnapshot";open|=id=="openInNewWindow";}
                QCOMPARE(copy,enabled);QCOMPARE(open,enabled);inspected=true;
            },Qt::QueuedConnection);};qApp->installEventFilter(&probe);
            const auto row=view->model()->index(0,0,view->rootIndex());browser->moreRequested(view->viewport()->mapToGlobal(view->visualRect(row).center()));
            QTRY_VERIFY_WITH_TIMEOUT(inspected,15000);
        }
    }
    void treeHeaderCollapseIsAnOrdinaryCommandAndClearsRetainedExpansion(){
        QTemporaryDir files;QVERIFY(QDir(files.path()).mkpath("Parent/Child"));FileBrowser browser;browser.resize(1000,600);browser.setMode(FileBrowser::Mode::Tree);browser.show();QVERIFY(QTest::qWaitForWindowExposed(&browser));
        QVERIFY(browser.navigate(files.path()));auto state=browser.state();state.expanded={files.filePath("Parent"),files.filePath("Parent/Child")};browser.restoreState(state);QTRY_VERIFY(browser.settleRestoration());
        auto *tree=qobject_cast<FileTree *>(browser.activeView());QVERIFY(tree);auto *header=tree->header();bool invoked=false;
        MenuShowProbe probe;probe.owner=header;probe.menuName="fileColumnsMenu";probe.shown=[&](QMenu *menu){QMetaObject::invokeMethod(menu,[&,menu]{
            const auto close=qScopeGuard([&]{menu->close();});auto *command=menu->findChild<QAction *>("collapseAllTreeItems");QVERIFY(command);QVERIFY(!command->isCheckable());command->trigger();invoked=true;
        },Qt::QueuedConnection);};qApp->installEventFilter(&probe);
        QContextMenuEvent context(QContextMenuEvent::Mouse,QPoint(20,10),header->viewport()->mapToGlobal(QPoint(20,10)));QApplication::sendEvent(header->viewport(),&context);QVERIFY(invoked);
        QVERIFY(browser.state().expanded.isEmpty());browser.setMode(FileBrowser::Mode::Details);browser.setMode(FileBrowser::Mode::Tree);QTRY_VERIFY(browser.settleRestoration());QVERIFY(browser.state().expanded.isEmpty());
    }
    void legacyOpenWithAppearsOnceAcrossColdContextDiscovery(){
        QTemporaryDir data,files;const auto restore=qScopeGuard([&]{RuntimePaths::initialize(m_root.path(),false);});QVERIFY(RuntimePaths::initialize(data.path(),false));
        const QStringList group{QString::fromUtf16(u"\u6253\u5f00\u65b9\u5f0f")};const auto id=FileShellCommands::commandId("@group",group,{});
        const auto key="fileBrowser/systemCommands/"+QSysInfo::kernelType();
        QVERIFY(RuntimePaths::setUserData(key,QVariantMap{{id,QVariantMap{{"id",id},{"title",group.first()},{"groupPath",group}}}}));
        QVERIFY(RuntimePaths::setUserData(key+"/openWithInitialized",true));
        // A folder provides the owned system-manager choice on Windows without
        // launching an application or changing any association.
        const auto path=files.filePath("Child");QVERIFY(QDir().mkpath(path));
        FilesPage page(nullptr,nullptr,true);page.resize(1100,700);page.show();QVERIFY(QTest::qWaitForWindowExposed(&page));auto *browser=page.browser();QVERIFY(browser->navigate(files.path()));
        QTRY_VERIFY(browser->settleRestoration());auto *view=browser->activeView();QTRY_COMPARE(view->model()->rowCount(view->rootIndex()),1);
        browser->selectIds({path});auto *shell=page.findChild<FileShellCommands *>();QVERIFY(shell);shell->setContext(files.path(),{path});QVERIFY(!shell->ready());
        bool inspected=false,pendingSeen=false;MenuShowProbe probe;probe.owner=&page;
        probe.shown=[&](QMenu *menu){
            QVariantMap expected;for(const auto &value:shell->chosenRows())if(value.toMap().value("id")==id)expected=value.toMap();
            for(auto *candidate:menu->findChildren<QAbstractButton *>())if(auto *button=dynamic_cast<ActionButton *>(candidate);button&&button->text()==group.first())pendingSeen=button->commandPending()==expected.value("pending").toBool()&&button->isEnabled()==expected.value("enabled",true).toBool()&&!button->labelRevealOnHover();
            QMetaObject::invokeMethod(menu,[&,menu]{
            const auto close=qScopeGuard([menu]{menu->close();});QTRY_VERIFY_WITH_TIMEOUT(shell->ready(),15000);
            QVERIFY2(pendingSeen,"The first frame must reflect current command admission without label reveal; pending groups may open their loading submenu");
            int count=0;for(auto *action:menu->actions())if(action->isVisible()&&action->data().toString()==id)++count;
#ifdef Q_OS_WIN
            QCOMPARE(count,1);
#else
            QVERIFY(count<=1);
#endif
            inspected=true;
        },Qt::QueuedConnection);};qApp->installEventFilter(&probe);
        browser->moreRequested(view->viewport()->mapToGlobal(view->visualRect(view->model()->index(0,0,view->rootIndex())).center()));
        QTRY_VERIFY_WITH_TIMEOUT(inspected,15000);qApp->removeEventFilter(&probe);
    }
    void nativeContextCommandsConvergeFromTheSharedPendingPresentation(){
        QTemporaryDir data,files;const auto restore=qScopeGuard([&]{RuntimePaths::initialize(m_root.path(),false);});QVERIFY(RuntimePaths::initialize(data.path(),false));
        QVERIFY(QDir(files.path()).mkdir("First"));QVERIFY(QDir(files.path()).mkdir("Second"));
        FilesPage page(nullptr,nullptr,true);page.resize(1100,700);page.show();QVERIFY(QTest::qWaitForWindowExposed(&page));auto *browser=page.browser();QVERIFY(browser->navigate(files.path()));
        QTRY_VERIFY(browser->settleRestoration());auto *view=browser->activeView();QTRY_COMPARE(view->model()->rowCount(view->rootIndex()),2);browser->selectIds({files.filePath("First")});
        auto *shell=page.findChild<FileShellCommands *>();QVERIFY(shell);auto *command=page.findChild<QAction *>("systemMenuAction");QVERIFY(command);command->trigger();QTRY_VERIFY_WITH_TIMEOUT(shell->ready()&&shell->context().value("paths").toStringList()==QStringList{files.filePath("First")},15000);auto *firstMenu=page.findChild<QMenu *>("systemCommandsMenu");QVERIFY(firstMenu);firstMenu->close();
        QVariantMap offered;for(const auto &value:FileShellCommands::menuRows(shell->currentRows())){const auto row=value.toMap();if(row.value("children").toList().isEmpty()&&row.value("enabled").toBool()){offered=row;break;}}
        if(offered.isEmpty())QSKIP("This desktop has no third-party context command");QVERIFY(shell->setChosen(offered,true));
        browser->selectIds({files.filePath("Second")});QModelIndex selected;
        for(int row=0;row<2;++row){const auto index=view->model()->index(row,0,view->rootIndex());if(index.data(FileModel::IdentityRole)==files.filePath("Second"))selected=index;}QVERIFY(selected.isValid());
        bool inspected=false;MenuShowProbe probe;probe.owner=&page;const auto id=offered.value("id").toString();
        const auto attachedActions=[](QMenu *root){
            QList<QAction *> result;
            const auto collect=[&](auto &&self,QMenu *menu)->void{
                for(auto *action:menu->actions()){result.append(action);if(action->menu())self(self,action->menu());}
            };
            collect(collect,root);return result;
        };
        probe.shown=[&](QMenu *menu){
            bool inspectionQueued=false;const auto closeOnFailure=qScopeGuard([&]{if(!inspectionQueued)menu->close();});
            for(const auto *name:{"linkMenuSnapshot","cutMenuSnapshot","deleteMenuSnapshot","copyPathsMenuSnapshot"}){
                auto *local=menu->findChild<QAction *>(name);QVERIFY(local);QVERIFY(local->isEnabled());
            }
            bool pending=false;for(const auto &value:shell->chosenRows())pending|=value.toMap().value("pending").toBool();bool pendingPresented=false;
            for(auto *candidate:menu->findChildren<QAbstractButton *>())if(auto *button=dynamic_cast<ActionButton *>(candidate);button&&button->commandPending()){
                pendingPresented=true;bool navigable=false;for(auto *action:attachedActions(menu))navigable|=action->menu()&&action->text()==button->text();
                QVERIFY(!button->isEnabled()||navigable);QVERIFY(!button->labelRevealOnHover());
            }
            if(pending)QVERIFY2(pendingPresented,"Unresolved saved commands must use the shared non-fading pending presentation");
            QMetaObject::invokeMethod(menu,[&,menu]{
                const auto close=qScopeGuard([menu]{menu->close();});
                QTRY_VERIFY_WITH_TIMEOUT(shell->ready()||shell->failed(),15000);
                QCOMPARE(shell->context().value("paths").toStringList(),QStringList{files.filePath("Second")});
                QAction *command=nullptr;int matches=0;
                for(auto *candidate:attachedActions(menu))if((candidate->data().toString()==id||candidate->property("menuRowId").toString()==id)&&!candidate->menu()&&candidate->isVisible()){command=candidate;++matches;}
                bool expected=false;for(const auto &row:shell->chosenRows())if(row.toMap().value("id")==id)expected=row.toMap().value("enabled").toBool();
                QVERIFY(matches<=1);if(command)QCOMPARE(command->isEnabled(),expected);
                for(auto *action:attachedActions(menu))if(action->isVisible()){
                    QVERIFY(!action->property("sharedCommandPending").toBool());
                    if(auto *entry=qobject_cast<QWidgetAction *>(action);entry&&entry->defaultWidget()){
                        const auto buttons=entry->defaultWidget()->findChildren<QAbstractButton *>();
                        if(action->property("sharedCommandRow").toBool())QVERIFY(!buttons.isEmpty());
                        for(auto *candidate:buttons)if(auto *button=dynamic_cast<ActionButton *>(candidate)){
                            QVERIFY(!button->commandPending());
                            if(action==command)QCOMPARE(button->isEnabled(),expected);
                        }
                    }
                }
                int flips=0;const auto tracked=command?connect(command,&QAction::changed,&probe,[&,command,expected]{if(command->isEnabled()!=expected)++flips;}):QMetaObject::Connection();
                const auto disconnect=qScopeGuard([tracked]{QObject::disconnect(tracked);});QTest::qWait(80);QCOMPARE(flips,0);inspected=true;
            },Qt::QueuedConnection);inspectionQueued=true;
        };qApp->installEventFilter(&probe);
        browser->moreRequested(view->viewport()->mapToGlobal(view->visualRect(selected).center()));QTRY_VERIFY_WITH_TIMEOUT(inspected,15000);
    }
    void snapshotSelectionImmediatelyEnablesThePublicCommands(){
        QTemporaryDir files,data;const auto restore=qScopeGuard([&]{RuntimePaths::initialize(m_root.path(),false);});QVERIFY(RuntimePaths::initialize(data.path(),false));
        QVERIFY(QDir(files.path()).mkdir("Child"));FileBrowser source;QVERIFY(source.navigate(files.path()));
        QTRY_VERIFY(source.settleRestoration());const auto state=source.retirementState();QVERIFY(state.rows);
        FilesPage page(nullptr,nullptr,true);auto *browser=page.browser();browser->restoreState(state);
        auto *view=browser->activeView();const auto first=view->model()->index(0,0,view->rootIndex());QVERIFY(first.isValid());
        view->selectionModel()->select(first,QItemSelectionModel::ClearAndSelect|QItemSelectionModel::Rows);
        QCOMPARE(browser->selectedIds().size(),1);
        for(const auto &name:QStringList{"linkAction","cutAction","deleteAction","copyPathsAction","propertiesAction"}){
            auto *command=page.findChild<QAction *>(name);QVERIFY(command);QVERIFY2(command->isEnabled(),qPrintable(name));
        }
    }
    void contextCommandsUseTheCurrentMultiOrSingleSelection(){
        QTemporaryDir files;for(const auto &name:QStringList{"One","Two","Three"})QVERIFY(QDir(files.path()).mkdir(name));
        FilesPage page(nullptr,nullptr,true);page.resize(1100,700);page.show();QVERIFY(QTest::qWaitForWindowExposed(&page));
        auto *browser=page.browser();QVERIFY(browser->navigate(files.path()));QTRY_VERIFY(browser->settleRestoration());auto *view=browser->activeView();QTRY_COMPARE(view->model()->rowCount(view->rootIndex()),3);
        for(int count:{3,1,2,1}){
            QStringList paths;for(int row=0;row<count;++row)paths.append(view->model()->index(row,0,view->rootIndex()).data(FileModel::IdentityRole).toString());browser->selectIds(paths);
            // Actions are a presentation cache, never the menu's selection authority.
            for(const auto &name:QStringList{"linkAction","cutAction","deleteAction","copyPathsAction"})page.findChild<QAction *>(name)->setEnabled(false);
            bool inspected=false;MenuShowProbe probe;probe.owner=&page;probe.shown=[&](QMenu *menu){QMetaObject::invokeMethod(menu,[&,menu]{
                const auto close=qScopeGuard([menu]{menu->close();});
                for(const auto &name:QStringList{"linkMenuSnapshot","cutMenuSnapshot","deleteMenuSnapshot","copyPathsMenuSnapshot"}){
                    auto *action=menu->findChild<QAction *>(name);QVERIFY(action);QVERIFY2(action->isEnabled(),qPrintable(name));
                }inspected=true;
            },Qt::QueuedConnection);};qApp->installEventFilter(&probe);
            browser->moreRequested(view->viewport()->mapToGlobal(view->visualRect(view->model()->index(0,0,view->rootIndex())).center()));QTRY_VERIFY_WITH_TIMEOUT(inspected,15000);
        }
    }
    void nameOrderingMatchesTheNativeShellInBothDirections(){
#ifdef Q_OS_WIN
        QTemporaryDir files;const QStringList names{"Folder2","Folder10",QString::fromUtf16(u"\u8d44\u6599"),"file2.txt","file10.txt",QString::fromUtf16(u"\u8c37\u6b4c.txt")};
        for(int i=0;i<names.size();++i){if(i<3)QVERIFY(QDir(files.path()).mkdir(names[i]));else {QFile file(files.filePath(names[i]));QVERIFY(file.open(QIODevice::WriteOnly));file.write("x");}}
        const auto initialized=CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED);QVERIFY(SUCCEEDED(initialized)||initialized==RPC_E_CHANGED_MODE);
        const auto uninitialize=qScopeGuard([&]{if(SUCCEEDED(initialized))CoUninitialize();});
        PIDLIST_ABSOLUTE absolute=nullptr;const auto directory=QDir::toNativeSeparators(files.path());QVERIFY(SUCCEEDED(SHParseDisplayName(reinterpret_cast<LPCWSTR>(directory.utf16()),nullptr,&absolute,0,nullptr)));
        const auto freeAbsolute=qScopeGuard([&]{CoTaskMemFree(absolute);});Microsoft::WRL::ComPtr<IShellFolder> folder;
        QVERIFY(SUCCEEDED(SHBindToObject(nullptr,absolute,nullptr,IID_PPV_ARGS(&folder))));
        QList<PIDLIST_RELATIVE> children;const auto freeChildren=qScopeGuard([&]{for(auto *pidl:children)CoTaskMemFree(pidl);});
        for(const auto &name:names){PIDLIST_RELATIVE child=nullptr;QVERIFY(SUCCEEDED(folder->ParseDisplayName(nullptr,nullptr,const_cast<LPWSTR>(reinterpret_cast<LPCWSTR>(name.utf16())),nullptr,&child,nullptr)));children.append(child);}
        QList<int> expected;for(int i=0;i<names.size();++i)expected.append(i);
        std::stable_sort(expected.begin(),expected.end(),[&](int a,int b){return short(HRESULT_CODE(folder->CompareIDs(0,children[a],children[b])))<0;});
        QStandardItemModel source(names.size(),1);source.setProperty("fileNameColumn",0);
        for(int i=0;i<names.size();++i){const auto index=source.index(i,0);source.setData(index,names[i]);source.setData(index,i<3,FileModel::FolderRole);source.setData(index,FileModel::Name,FileModel::ColumnKindRole);source.setData(index,names[i],FileModel::IdentityRole);}
        FileViewFilter filter;filter.setSourceModel(&source);
        for(const auto order:{Qt::AscendingOrder,Qt::DescendingOrder}){filter.sort(0,order);for(int row=0;row<names.size();++row)QCOMPARE(filter.index(row,0).data().toString(),names[expected[order==Qt::AscendingOrder?row:names.size()-1-row]]);}
#endif
    }
    void browserHeadersOfferPersistentColumnVisibility(){
        for(auto mode:{FileBrowser::Mode::Details,FileBrowser::Mode::Tree}){
            FileBrowser browser;browser.resize(1100,650);browser.setMode(mode);browser.show();QVERIFY(QTest::qWaitForWindowExposed(&browser));
            auto *header=mode==FileBrowser::Mode::Tree?qobject_cast<QTreeView *>(browser.activeView())->header():qobject_cast<QTableView *>(browser.activeView())->horizontalHeader();QVERIFY(header->isSectionHidden(2));
            bool inspected=false;QMetaObject::invokeMethod(&browser,[&]{
                auto *menu=qobject_cast<QMenu *>(QApplication::activePopupWidget());QVERIFY(menu);auto *choices=menu->findChild<QListView *>();QVERIFY(choices);QCOMPARE(choices->model()->rowCount(),4);
                const auto type=choices->model()->index(2,0);QCOMPARE(type.data(Qt::CheckStateRole).toInt(),int(Qt::Unchecked));choices->clicked(type);QVERIFY(!header->isSectionHidden(2));menu->close();inspected=true;
            },Qt::QueuedConnection);
            QContextMenuEvent event(QContextMenuEvent::Mouse,QPoint(20,10),header->viewport()->mapToGlobal(QPoint(20,10)));QApplication::sendEvent(header->viewport(),&event);QVERIFY(inspected);
            const auto saved=FileTable::saveColumns(header);header->hideSection(2);FileTable::restoreColumns(header,saved);QVERIFY(!header->isSectionHidden(2));QVERIFY(header->property("fileColumnVisibilityConfigured").toBool());
        }
    }
    void browserFilterWidthGrowsWithItsTextWithinTheSharedBounds(){
        FileBrowser browser;browser.resize(1100,650);browser.show();QVERIFY(QTest::qWaitForWindowExposed(&browser));
        auto *search=browser.findChild<QLineEdit *>("browserSearch");QVERIFY(search);QCOMPARE(search->width(),Theme::dp(120));
        int previous=search->width();bool grew=false;
        for(int length=1;length<=50;++length){search->setText(QString(length,'W'));QCoreApplication::processEvents();
            QVERIFY(search->width()>=previous);QVERIFY(search->width()<=Theme::dp(180));grew|=search->width()>previous;previous=search->width();}
        QVERIFY(grew);QCOMPARE(search->width(),Theme::dp(180));search->clear();QCoreApplication::processEvents();QCOMPARE(search->width(),Theme::dp(120));
    }
    void persistedBrowserLocationRestoresExpandedMetadataWithoutRows(){
        QTemporaryDir data,files;const auto restore=qScopeGuard([&]{RuntimePaths::initialize(m_root.path(),false);});
        QVERIFY(RuntimePaths::initialize(data.path(),false));QVERIFY(QDir(files.path()).mkpath("Parent/Child"));
        {
            FileBrowser browser(nullptr,nullptr,FileBrowser::Presentation::Browser,nullptr,true);browser.resize(1000,650);browser.show();QVERIFY(QTest::qWaitForWindowExposed(&browser));
            QVERIFY(browser.navigate(files.path()));auto state=browser.state();state.mode=FileBrowser::Mode::Tree;state.expanded={files.filePath("Parent"),files.filePath("Parent/Child")};browser.restoreState(state);QTRY_VERIFY(browser.settleRestoration());
        }
        bool okay=false;const auto stored=RuntimePaths::userData("fileBrowser/location",&okay).toMap();QVERIFY(okay);QVERIFY(!stored.contains("rows"));QCOMPARE(stored.value("directory").toString(),files.path());
        FileBrowser reopened(nullptr,nullptr,FileBrowser::Presentation::Browser,nullptr,true);reopened.resize(1000,650);reopened.show();QVERIFY(QTest::qWaitForWindowExposed(&reopened));QTRY_VERIFY(reopened.settleRestoration());
        QCOMPARE(reopened.directory(),files.path());QVERIFY(reopened.state().expanded.contains(files.filePath("Parent/Child")));QVERIFY(!reopened.state().rows);
        QVERIFY(!RuntimePaths::settings().value("fileBrowser/location").toByteArray().contains(files.path().toUtf8()));
    }
    void mixedKindsUseTheRequestedColumnWithoutAFolderPrefix(){
        QStandardItemModel source(2,4);source.setProperty("fileNameColumn",0);
        const int kinds[]{FileModel::Name,FileModel::Size,-1,FileModel::Modified};
        for(int column=0;column<4;++column)source.setHeaderData(column,Qt::Horizontal,kinds[column],FileModel::ColumnKindRole);
        for(int column=0;column<4;++column)for(int row=0;row<2;++row){const auto index=source.index(row,column);
            source.setData(index,row==0?QString("Z-folder"):QString("A-file.txt"),FileModel::IdentityRole);source.setData(index,row==0,FileModel::FolderRole);
            source.setData(index,kinds[column],FileModel::ColumnKindRole);source.setData(index,row?100:0,FileModel::BytesRole);source.setData(index,QDateTime(QDate(row?2024:2020,1,1),QTime()),FileModel::ModifiedTimeRole);
            source.setData(index,column==2?(row?QString("a-type"):QString("z-type")):(row?QString("A-file.txt"):QString("Z-folder")));
        }
        FileViewFilter filter;filter.setSourceModel(&source);
        filter.sort(0,Qt::AscendingOrder);QCOMPARE(filter.index(0,0).data(FileModel::IdentityRole).toString(),QString("Z-folder"));
        filter.sort(2,Qt::AscendingOrder);QCOMPARE(filter.index(0,0).data(FileModel::IdentityRole).toString(),QString("A-file.txt"));
        for(int column:{1,3}){filter.sort(column,Qt::DescendingOrder);QCOMPARE(filter.index(0,0).data(FileModel::IdentityRole).toString(),QString("A-file.txt"));}
    }
    void nameColumnGroupsTypesButOtherColumnsUseOnlyTheirValues(){
        QStandardItemModel source(6,4);source.setProperty("fileNameColumn",0);
        const QStringList names{"Z-folder","alpha.txt","a.zip","A-folder","beta.txt","z.zip"};
        const QStringList types{"Folder","TXT","ZIP","Folder","TXT","ZIP"};const int kinds[]{FileModel::Name,FileModel::Size,-1,FileModel::Modified};
        for(int column=0;column<4;++column)source.setHeaderData(column,Qt::Horizontal,kinds[column],FileModel::ColumnKindRole);
        for(int row=0;row<6;++row)for(int column=0;column<4;++column){const auto index=source.index(row,column);
            source.setData(index,column==0?names[row]:column==2?types[row]:QString::number(row));source.setData(index,kinds[column],FileModel::ColumnKindRole);
            source.setData(index,row==0||row==3,FileModel::FolderRole);source.setData(index,names[row],FileModel::IdentityRole);source.setData(index,row,FileModel::BytesRole);
            source.setData(index,QDateTime(QDate(2020+row,1,1),QTime()),FileModel::ModifiedTimeRole);
        }
        FileViewFilter filter;filter.setSourceModel(&source);filter.sort(0,Qt::AscendingOrder);
        const QStringList grouped{"A-folder","Z-folder","alpha.txt","beta.txt","a.zip","z.zip"};
        for(int row=0;row<6;++row)QCOMPARE(filter.index(row,0).data().toString(),grouped[row]);
        filter.sort(0,Qt::DescendingOrder);for(int row=0;row<6;++row)QCOMPARE(filter.index(row,0).data().toString(),grouped[5-row]);
        for(int column:{1,3})for(const auto order:{Qt::AscendingOrder,Qt::DescendingOrder}){
            filter.sort(column,order);for(int row=0;row<6;++row)QCOMPARE(filter.index(row,0).data().toString(),names[order==Qt::AscendingOrder?row:5-row]);
        }
    }
    void eachHeaderClickSortsAndResetsTheViewportIncludingDoubleClickSequences(){
        FileModel source;QVERIFY(source.removeRows(0,source.rowCount()));for(int i=0;i<150;++i)source.addFolder(QString("Folder %1").arg(i));
        FileBrowser browser(&source);browser.resize(950,600);browser.show();QVERIFY(QTest::qWaitForWindowExposed(&browser));
        for(auto mode:{FileBrowser::Mode::Details,FileBrowser::Mode::Tree}){
            browser.setMode(mode);auto *view=browser.activeView();QHeaderView *header=nullptr;
            if(auto *table=qobject_cast<FileTable *>(view))header=table->horizontalHeader();if(auto *tree=qobject_cast<FileTree *>(view))header=tree->header();QVERIFY(header);
            const int column=view->property("fileNameColumn").toInt();const QPoint point(header->sectionViewportPosition(column)+header->sectionSize(column)/2,header->height()/2);
            browser.sort(column,Qt::AscendingOrder);
            for(auto press:{QEvent::MouseButtonPress,QEvent::MouseButtonDblClick,QEvent::MouseButtonPress}){
                QTRY_VERIFY(view->verticalScrollBar()->maximum()>0);view->verticalScrollBar()->setValue(view->verticalScrollBar()->maximum()/2);const auto before=header->sortIndicatorOrder();
                QMouseEvent down(press,QPointF(point),QPointF(header->viewport()->mapToGlobal(point)),Qt::LeftButton,Qt::LeftButton,Qt::NoModifier);QApplication::sendEvent(header->viewport(),&down);
                QMouseEvent up(QEvent::MouseButtonRelease,QPointF(point),QPointF(header->viewport()->mapToGlobal(point)),Qt::LeftButton,Qt::NoButton,Qt::NoModifier);QApplication::sendEvent(header->viewport(),&up);
                QVERIFY(header->sortIndicatorOrder()!=before);QCOMPARE(view->verticalScrollBar()->value(),0);
            }
        }
    }
    void independentDirectoryUsesTheSameFullBrowserPage(){
        QTemporaryDir files;QVERIFY(QDir(files.path()).mkdir("Folder"));
        QWidget host;host.resize(1000,700);host.show();QVERIFY(QTest::qWaitForWindowExposed(&host));
        FileBrowser::State state;state.mode=FileBrowser::Mode::Tree;state.directory=files.path();state.treeZoom=130;
        FilesPage::openDirectory(&host,state);FilesPage *page=nullptr;
        for(auto *window:QApplication::topLevelWidgets())if(window!=&host)if(auto *found=window->findChild<FilesPage *>())page=found;
        QVERIFY(page);auto *browser=page->browser();QVERIFY(browser->localFiles());QCOMPARE(browser->directory(),state.directory);QCOMPARE(browser->state().treeZoom,130);
        for(auto mode:{FileBrowser::Mode::Details,FileBrowser::Mode::Tree,FileBrowser::Mode::Tiles}){browser->setMode(mode);QTRY_VERIFY(browser->settleRestoration());QCOMPARE(browser->activeView()->model()->rowCount(browser->activeView()->rootIndex()),1);}
        QPointer<FileBrowser> retired=browser;QVERIFY(ChildWindowHost::forOwner(&host)->closeChildren());QTRY_VERIFY(retired.isNull());
    }
    void bookmarkContextOpensANewWindowThroughTheSharedBrowser(){
        QTemporaryDir data,files;const auto restore=qScopeGuard([&]{RuntimePaths::initialize(m_root.path(),false);});QVERIFY(RuntimePaths::initialize(data.path(),false));
        QVERIFY(QDir(files.path()).mkdir("Folder"));const auto path=files.filePath("Folder");
        QVERIFY(FileBookmarks::instance()->add({{path,"New window target",true}}));
        FilesPage host(nullptr,nullptr,true);host.resize(1100,700);host.show();QVERIFY(QTest::qWaitForWindowExposed(&host));
        QWidget anchor(&host);anchor.setGeometry(20,20,30,30);
        QPointer<AppMenu> menu=showFileBookmarksMenu(&host,&anchor,{},[&](const QString &target,bool folder){host.browser()->openInNewWindowRequested(target,folder);});
        QVERIFY(QTest::qWaitForWindowExposed(menu));auto *view=menu->findChild<QListView *>();QVERIFY(view);
        QModelIndex target;for(int i=0;i<view->model()->rowCount();++i){const auto index=view->model()->index(i,0);if(index.data(Qt::UserRole).toMap().value("name")=="New window target")target=index;}
        QVERIFY(target.isValid());view->scrollTo(target);QCoreApplication::processEvents();
        bool chosen=false;MenuShowProbe probe;probe.owner=menu;
        probe.shown=[&](QMenu *options){QMetaObject::invokeMethod(options,[&,options]{
            auto *command=options->findChild<QAction *>("openInNewWindow");QVERIFY(command);QCOMPARE(command->property("glyph").toString(),QString("restore"));
            options->setActiveAction(command);QTest::keyClick(options,Qt::Key_Return);chosen=true;
        },Qt::QueuedConnection);};qApp->installEventFilter(&probe);
        view->customContextMenuRequested(view->visualRect(target).center());QVERIFY(chosen);
        FilesPage *child=nullptr;QTRY_VERIFY(([&]{for(auto *window:QApplication::topLevelWidgets())if(window!=&host)if(auto *page=window->findChild<FilesPage *>();page&&page!=&host)child=page;return child!=nullptr;})());
        QCOMPARE(child->browser()->directory().compare(path,Qt::CaseInsensitive),0);QVERIFY(child->browser()->localFiles());QVERIFY(ChildWindowHost::forOwner(&host)->closeChildren());
    }
    void computerFavoritesAreProtectedAndShareVolumeMetadata(){
        QTemporaryDir data;const auto restore=qScopeGuard([&]{RuntimePaths::initialize(m_root.path(),false);});QVERIFY(RuntimePaths::initialize(data.path(),false));
        auto *store=FileBookmarks::instance();auto rows=store->rows();int computer=-1,quick=-1;
        for(int i=0;i<rows.size();++i){const auto id=rows[i].toMap().value("id").toString();if(id=="system-computer")computer=i;else if(id=="system-quick")quick=i;}
        QVERIFY(computer>=0&&quick>computer);QVERIFY(!store->remove("system-computer"));QVERIFY(store->toggle("system-computer"));
        QWidget host,anchor(&host);host.resize(900,700);anchor.setGeometry(20,20,40,30);host.show();QVERIFY(QTest::qWaitForWindowExposed(&host));
        auto *menu=showFileBookmarksMenu(&host,&anchor,{});QVERIFY(QTest::qWaitForWindowExposed(menu));auto *view=dynamic_cast<MenuList *>(menu->findChild<QListView *>());QVERIFY(view);
        LocalFiles files;QTRY_VERIFY_WITH_TIMEOUT(files.isDirectoryLoaded(QString()),10000);bool volume=false;
        for(int row=0;row<view->model()->rowCount();++row){const auto index=view->model()->index(row,0);const auto entry=index.data(Qt::UserRole).toMap();
            if(!entry.value("protected").toBool())continue;QVERIFY(!store->remove(entry.value("id").toString()));
            view->scrollTo(index);view->activate(index);auto *editor=view->indexWidget(index);QVERIFY(editor);QVERIFY(!editor->findChild<QAbstractButton *>("removeBookmark"));
            if(entry.value("parent")=="system-computer"){
                auto *name=editor->findChild<QLabel *>("bookmarkName");QVERIFY(name);QCOMPARE(name->text(),entry.value("name").toString());
                const auto path=entry.value("path").toString();QTRY_VERIFY(index.data(Qt::UserRole).toMap().value("volumeTotal").toLongLong()>0);
                const auto capacity=FileVolumes::instance()->capacity(path);QCOMPARE(index.data(Qt::UserRole).toMap().value("volumeTotal").toLongLong(),capacity.first);
                const auto native=files.index(path);QVERIFY(native.isValid());QCOMPARE(native.data(FileModel::VolumeTotalRole).toLongLong(),capacity.first);volume=true;
            }
        }
        QVERIFY(volume);QVERIFY(menu->grab().save(QCoreApplication::applicationDirPath()+"/favorites-protected-volumes.png"));menu->close();
    }
    void fileDragWheelAndEdgeScrollShareAllViewModes(){
        for(auto mode:{FileBrowser::Mode::Details,FileBrowser::Mode::Tree,FileBrowser::Mode::Tiles}){
            FileModel model;QVERIFY(model.removeRows(0,model.rowCount()));
            for(int i=0;i<300;++i)model.addFolder(QString("Folder %1").arg(i,3,10,QChar('0')));
            FileBrowser browser(&model);browser.setMode(mode);browser.resize(900,550);browser.show();
            QVERIFY(QTest::qWaitForWindowExposed(&browser));auto *view=browser.activeView();auto *viewport=view->viewport();
            auto *bar=view->verticalScrollBar();QTRY_VERIFY(bar->maximum()>100);
            const auto item=view->model()->index(0,view->property("fileNameColumn").toInt());
            auto mime=std::unique_ptr<QMimeData>(view->model()->mimeData({item}));QVERIFY(mime);
            const QPoint middle=viewport->rect().center();
            QDragEnterEvent enter(middle,Qt::MoveAction,mime.get(),Qt::LeftButton,Qt::NoModifier);QApplication::sendEvent(viewport,&enter);
            QDragMoveEvent move(middle,Qt::MoveAction,mime.get(),Qt::LeftButton,Qt::NoModifier);QApplication::sendEvent(viewport,&move);
            QWheelEvent wheel(QPointF(middle),QPointF(viewport->mapToGlobal(middle)),QPoint(),QPoint(0,-120),Qt::LeftButton,Qt::NoModifier,Qt::NoScrollPhase,false);
            QApplication::sendEvent(viewport,&wheel);QTRY_VERIFY2(bar->value()>0,"Wheel input must scroll the active file drag");
#ifdef Q_OS_WIN
            const auto nativePoint=viewport->mapToGlobal(middle);const int nativeBefore=bar->value();
            const auto hwnd=reinterpret_cast<HWND>(browser.winId());
            QVERIFY(PostMessageW(hwnd,WM_MOUSEWHEEL,MAKEWPARAM(MK_LBUTTON,WORD(SHORT(-WHEEL_DELTA))),MAKELPARAM(nativePoint.x(),nativePoint.y())));
            MSG nativeMessage{};QVERIFY(PeekMessageW(&nativeMessage,hwnd,WM_MOUSEWHEEL,WM_MOUSEWHEEL,PM_REMOVE));
            QVERIFY2(bar->value()>nativeBefore,"A native drag loop may consume a wheel message without dispatching it through Qt");
#endif
            QTest::qWait(250);const int before=bar->value();const QPoint bottom(viewport->width()/2,viewport->height()-2);
            QDragMoveEvent edge(bottom,Qt::MoveAction,mime.get(),Qt::LeftButton,Qt::NoModifier);QApplication::sendEvent(viewport,&edge);
            QTRY_VERIFY2(bar->value()>before,"Holding a file drag at the edge must reuse native auto-scroll");
            const int continuousStart=bar->value();QTest::qWait(250);
            QVERIFY2(bar->value()-continuousStart>=Theme::dp(80),"An edge drag must sustain useful continuous speed, not creep by one pixel per native tick");
            const int repeatedStart=bar->value();
            for(int step=0;step<3;++step){
                const auto global=viewport->mapToGlobal(bottom);
                QWheelEvent repeated(QPointF(browser.mapFromGlobal(global)),QPointF(global),QPoint(),QPoint(0,-120),Qt::LeftButton,Qt::NoModifier,Qt::NoScrollPhase,false);
                QApplication::sendEvent(browser.windowHandle(),&repeated);QTest::qWait(60);
            }
            QVERIFY2(bar->value()-repeatedStart>=3*Theme::dp(Theme::wheelStep)-2,qPrintable(QString("Every drag wheel tick must survive edge scrolling: mode=%1 start=%2 end=%3 active=%4").arg(int(mode)).arg(repeatedStart).arg(bar->value()).arg(SmoothScroll::dragActive(view))));
            auto *footer=browser.findChild<QWidget *>("browserFooter");QVERIFY(footer);
            const QPoint outside=footer->mapFromGlobal(viewport->mapToGlobal(QPoint(viewport->width()/2,viewport->height()+3)));
            QDragLeaveEvent leave;QApplication::sendEvent(viewport,&leave);
            QDragEnterEvent outerEnter(outside,Qt::CopyAction,mime.get(),Qt::LeftButton,Qt::ControlModifier);QApplication::sendEvent(footer,&outerEnter);
            QDragMoveEvent outerMove(outside,Qt::CopyAction,mime.get(),Qt::LeftButton,Qt::ControlModifier);QApplication::sendEvent(footer,&outerMove);
            const int outsideBefore=bar->value();
            QTRY_VERIFY2(bar->value()>outsideBefore,"The existing browser chrome must continue edge scrolling outside the viewport");
            QCOMPARE(SelectionBand::dropTargetRect(view),viewport->rect().adjusted(3,3,-3,-3));
            auto *outline=viewport->findChild<QWidget *>("sharedDropTarget",Qt::FindDirectChildrenOnly);QVERIFY(outline);
            for(int frame=0;frame<8;++frame){QTest::qWait(20);QCOMPARE(outline->geometry(),viewport->rect());QCOMPARE(SelectionBand::dropTargetRect(view),viewport->rect().adjusted(3,3,-3,-3));}
            QDragLeaveEvent outerLeave;QApplication::sendEvent(footer,&outerLeave);
            QCoreApplication::processEvents();
            QVERIFY(!SmoothScroll::dragActive(view));
#ifdef Q_OS_WIN
            QVERIFY(!view->findChild<QObject *>("nativeDragWheel"));
#endif
            const int stopped=bar->value();QTest::qWait(200);QCOMPARE(bar->value(),stopped);
        }
    }
    void projectedRowsNeverInheritTheWholeViewsHoverOrSelectionState(){
        FileModel source;QVERIFY(source.removeRows(0,source.rowCount()));for(int i=0;i<100;++i)source.addFolder(QString("Folder %1").arg(i));
        FileBrowser browser(&source);browser.resize(900,550);browser.show();QVERIFY(QTest::qWaitForWindowExposed(&browser));
        for(auto mode:{FileBrowser::Mode::Details,FileBrowser::Mode::Tree,FileBrowser::Mode::Tiles}){
            browser.setMode(mode);auto *view=browser.activeView();auto *probe=new ProjectedStateProbe(view);view->setItemDelegate(probe);
            QTRY_VERIFY(view->verticalScrollBar()->maximum()>0);view->verticalScrollBar()->setValue(view->verticalScrollBar()->maximum()/2);QCoreApplication::processEvents();
            browser.clearSelection();view->setAttribute(Qt::WA_UnderMouse,true);
            auto *mask=view->findChild<QWidget *>("fileViewportFadeBottom");QVERIFY(mask);probe->seen.clear();
            QImage layer(mask->size(),QImage::Format_ARGB32_Premultiplied);layer.fill(Qt::transparent);mask->render(&layer,QPoint(),QRegion(),QWidget::RenderFlags());QVERIFY(probe->seen.isEmpty());
            QHeaderView *header=nullptr;if(auto *tree=qobject_cast<FileTree *>(view))header=tree->header();if(auto *table=qobject_cast<FileTable *>(view))header=table->horizontalHeader();
            if(header){probe->seen.clear();QImage image(header->viewport()->size(),QImage::Format_ARGB32_Premultiplied);image.fill(Qt::transparent);QPainter painter(&image);FileViewportFade::paintHeader(painter,image.rect(),header);painter.end();QVERIFY(probe->seen.isEmpty());}
            view->setAttribute(Qt::WA_UnderMouse,false);
        }
    }
    void externalFileDragScrollsEveryViewWithoutCommitting(){
        QTemporaryDir files;QVERIFY(QDir(files.path()).mkdir("View"));
        for(int i=0;i<120;++i)QVERIFY(QDir(files.filePath("View")).mkdir(QString("Folder %1").arg(i)));
        QFile input(files.filePath("outside.txt"));QVERIFY(input.open(QIODevice::WriteOnly));input.write("outside");input.close();
        for(auto mode:{FileBrowser::Mode::Details,FileBrowser::Mode::Tree,FileBrowser::Mode::Tiles}){
            FileBrowser browser;browser.setMode(mode);browser.resize(900,550);browser.show();QVERIFY(QTest::qWaitForWindowExposed(&browser));
            QVERIFY(browser.navigate(files.filePath("View")));QTRY_VERIFY(browser.settleRestoration());auto *view=browser.activeView();QVERIFY(view);auto *viewport=view->viewport();auto *bar=view->verticalScrollBar();
            QTRY_VERIFY(bar->maximum()>100);QMimeData mime;mime.setUrls({QUrl::fromLocalFile(input.fileName())});
            const auto point=viewport->rect().center();QDragEnterEvent enter(point,Qt::CopyAction,&mime,Qt::LeftButton,Qt::NoModifier);QApplication::sendEvent(viewport,&enter);QVERIFY(enter.isAccepted());
            QWheelEvent wheel(QPointF(point),QPointF(viewport->mapToGlobal(point)),QPoint(),QPoint(0,-120),Qt::LeftButton,Qt::NoModifier,Qt::NoScrollPhase,false);
            QApplication::sendEvent(viewport,&wheel);QTRY_VERIFY(bar->value()>0);QTest::qWait(250);
            const int before=bar->value();const QPoint edge(viewport->width()/2,viewport->height()-2);
            QDragMoveEvent move(edge,Qt::CopyAction,&mime,Qt::LeftButton,Qt::NoModifier);QApplication::sendEvent(viewport,&move);QTRY_VERIFY(bar->value()>before);
            QDragLeaveEvent leave;QApplication::sendEvent(viewport,&leave);QVERIFY(!SmoothScroll::dragActive(view));const int stopped=bar->value();QTest::qWait(180);QCOMPARE(bar->value(),stopped);
            QVERIFY(QFileInfo::exists(input.fileName()));QVERIFY(!QFileInfo::exists(files.filePath("View/outside.txt")));
        }
    }
    void browserHeaderUsesTheSharedSystemMenuCommandInsteadOfCreate(){
        FilesPage page(nullptr,nullptr,true);page.resize(1100,700);page.show();QVERIFY(QTest::qWaitForWindowExposed(&page));
        auto *command=page.findChild<QAction *>("systemMenuAction");QVERIFY(command);
        QCOMPARE(command->text(),QString::fromUtf16(u"\u83dc\u5355"));
        QCOMPARE(command->property("glyph").toString(),QString("plus"));
        auto *button=page.findChild<QAbstractButton *>("systemMenuActionButton");QVERIFY(button);QVERIFY(button->isVisible());
        QVERIFY(!page.findChild<QAbstractButton *>("createActionButton"));
        QVERIFY(page.findChild<QAction *>("createAction"));
    }
    void publicMenuGlyphUsesThreeLinesInsteadOfTheUnknownIconFallback(){
        QVERIFY(Icons::names().contains("menu"));QImage image(20,20,QImage::Format_ARGB32_Premultiplied);image.fill(Qt::transparent);
        {QPainter painter(&image);Icons::paint(painter,image.rect(),"menu",Qt::black);}
        int bands=0;bool previous=false;for(int y=0;y<20;++y){const bool ink=image.pixelColor(10,y).alpha()>20;if(ink&&!previous)++bands;previous=ink;}QCOMPARE(bands,3);
    }
    void computerCapacityDefaultColumnFitsItsCaption(){
        FileBrowser browser;browser.resize(1000,650);browser.show();QVERIFY(QTest::qWaitForWindowExposed(&browser));
        auto *tree=qobject_cast<FileTree *>(browser.activeView());QVERIFY(tree);QVERIFY(tree->property("fileComputerRoot").toBool());
        FileTable::fitColumns(tree->header(),tree->viewport()->width());
        QVERIFY(tree->header()->sectionSize(1)>=FileDelegate::volumeCaptionWidth(100));
        QVERIFY(tree->header()->sectionViewportPosition(3)+tree->header()->sectionSize(3)<=tree->viewport()->width()+1);
    }
    void systemMenuUsesTheVirtualPublicRowsAndPersistsChecksWithoutRebuilding(){
        QTemporaryDir directory;FilesPage page(nullptr,nullptr,true);page.resize(1100,700);page.show();QVERIFY(QTest::qWaitForWindowExposed(&page));
        QVERIFY(page.browser()->navigate(directory.path()));
        auto *shell=page.findChild<FileShellCommands *>();QVERIFY(shell);
        page.findChild<QAction *>("systemMenuAction")->trigger();QTRY_VERIFY_WITH_TIMEOUT(shell->context().value("directory").toString()==directory.path()&&shell->ready(),15000);
        auto *menu=page.findChild<QMenu *>("systemCommandsMenu");QVERIFY(menu);QTRY_VERIFY(menu->isVisible());
        auto *view=menu->findChild<QListView *>("systemCommandsList");QVERIFY(dynamic_cast<MenuList *>(view));
        for(const auto &row:shell->rows())QVERIFY(!FileShellCommands::builtIn(row.toMap()));
        if(view->model()->rowCount()){
            const auto index=view->model()->index(0,0);const auto id=index.data(Qt::UserRole).toMap().value("id").toString();
            auto *model=view->model();const auto size=menu->size();const bool before=shell->isChosen(id);
            QTest::mouseClick(view->viewport(),Qt::LeftButton,Qt::NoModifier,view->visualRect(index).center());
            QCOMPARE(shell->isChosen(id),!before);QCOMPARE(view->model(),model);QCOMPARE(menu->size(),size);QVERIFY(!view->indexWidget(index));
            QTest::mouseClick(view->viewport(),Qt::LeftButton,Qt::NoModifier,view->visualRect(index).center());QCOMPARE(shell->isChosen(id),before);
        }
        menu->close();
    }
    void openOnHoverPreferenceUsesThePanoramaSubmenu(){
        QTemporaryDir data,files;const auto restore=qScopeGuard([&]{RuntimePaths::initialize(m_root.path(),false);});QVERIFY(RuntimePaths::initialize(data.path(),false));
        FilesPage page(nullptr,nullptr,true);page.resize(1100,700);page.show();QVERIFY(QTest::qWaitForWindowExposed(&page));
        QVERIFY(page.browser()->navigate(files.path()));auto *shell=page.findChild<FileShellCommands *>();QVERIFY(shell);QVERIFY(!shell->showOpenOnHover());
        auto *fileView=page.browser()->activeView();QVERIFY(!fileView->property("fileRowOpenAction").toBool());
        page.findChild<QAction *>("systemMenuAction")->trigger();QTRY_VERIFY_WITH_TIMEOUT(shell->catalogueReady(),15000);
        auto *menu=page.findChild<QMenu *>("systemCommandsMenu");QVERIFY(menu);QTRY_VERIFY(menu->isVisible());
        auto *view=dynamic_cast<MenuList *>(menu->findChild<QListView *>("systemCommandsList"));QVERIFY(view);QModelIndex target;
        for(int i=0;i<view->model()->rowCount();++i){const auto index=view->model()->index(i,0);if(index.data(Qt::UserRole).toMap().value("id").toString()==FileShellCommands::applicationCommandId("openInNewWindow"))target=index;}
        QVERIFY(target.isValid());QVERIFY(target.data(MenuList::SubmenuRole).toBool());view->scrollTo(target);QCoreApplication::processEvents();
        m_input.mouse(menu->windowHandle(),QEvent::MouseMove,view->viewport()->mapTo(menu,view->visualRect(target).center()));
        QMenu *child=nullptr;QTRY_VERIFY((child=menu->findChild<QMenu *>("systemCommandsSubmenu"))&&child->isVisible());
        auto *option=child->findChild<MenuList *>("openInNewWindowOnHover");QVERIFY(option);const auto choice=option->model()->index(0,0);
        QCOMPARE(choice.data(Qt::CheckStateRole).toInt(),int(Qt::Unchecked));
        QTest::mouseClick(option->viewport(),Qt::LeftButton,Qt::NoModifier,option->visualRect(choice).center());
        QCOMPARE(choice.data(Qt::CheckStateRole).toInt(),int(Qt::Checked));QVERIFY(shell->showOpenOnHover());QVERIFY(fileView->property("fileRowOpenAction").toBool());
        FileShellCommands another;QVERIFY(another.showOpenOnHover());QVERIFY(another.setShowOpenOnHover(false));
        QVERIFY(!shell->showOpenOnHover());QVERIFY(!fileView->property("fileRowOpenAction").toBool());QCOMPARE(choice.data(Qt::CheckStateRole).toInt(),int(Qt::Unchecked));menu->close();
    }
    void sharedCommandMenuKeepsLargeInventoriesVirtualAndStable(){
        QStandardItemModel model;
        for(int i=0;i<10000;++i){auto *item=new QStandardItem(QString("Command %1").arg(i));item->setData(Qt::Unchecked,Qt::CheckStateRole);model.appendRow(item);}
        AppMenu menu;auto *view=new MenuList(&menu);view->setVisibleRowLimit(9);view->setCommandModel(&model);menu.addContentWidget(view);
        menu.popup(QPoint(60,60));QVERIFY(QTest::qWaitForWindowExposed(&menu));
        const auto initial=menu.size();const auto index=model.index(0,0);const auto rectangle=view->visualRect(index);
        QTest::mouseMove(view->viewport(),rectangle.center());
        model.setData(index,Qt::Checked,Qt::CheckStateRole);QCoreApplication::processEvents();
        QCOMPARE(menu.size(),initial);QVERIFY(!view->indexWidget(index));
        QVERIFY(view->viewport()->findChildren<QWidget *>().size()<8);
        view->scrollTo(model.index(9999,0));QCoreApplication::processEvents();
        QVERIFY(!view->indexWidget(model.index(9999,0)));QVERIFY(view->viewport()->findChildren<QWidget *>().size()<8);
        menu.close();
    }
    void systemMenuPreservesNativeSubmenusAndParentOnlyChecks(){
        QTemporaryDir directory;FilesPage page(nullptr,nullptr,true);page.resize(1100,700);page.show();QVERIFY(QTest::qWaitForWindowExposed(&page));
        QVERIFY(page.browser()->navigate(directory.path()));auto *shell=page.findChild<FileShellCommands *>();QVERIFY(shell);
        page.findChild<QAction *>("systemMenuAction")->trigger();QTRY_VERIFY_WITH_TIMEOUT(shell->context().value("directory").toString()==directory.path()&&shell->ready(),15000);auto *menu=page.findChild<QMenu *>("systemCommandsMenu");QVERIFY(menu);QTRY_VERIFY(menu->isVisible());
        auto *view=dynamic_cast<MenuList *>(menu->findChild<QListView *>("systemCommandsList"));QVERIFY(view);QModelIndex group;
        for(int row=0;row<view->model()->rowCount();++row){const auto index=view->model()->index(row,0);
            QVERIFY(!index.data().toString().contains(QChar(0x203a)));if(index.data(MenuList::SubmenuRole).toBool()&&!index.data(Qt::UserRole).toMap().value("applicationCommand").toBool())group=index;}
        if(!group.isValid()){menu->close();return;} // Public Linux associations need not expose a submenu.
        view->scrollTo(group);QCoreApplication::processEvents();const auto point=view->visualRect(group).center();
        m_input.mouse(menu->windowHandle(),QEvent::MouseMove,view->viewport()->mapTo(menu,point));
        QMenu *child=nullptr;QTRY_VERIFY((child=menu->findChild<QMenu *>("systemCommandsSubmenu"))&&child->isVisible());QVERIFY(menu->isVisible());
        for(auto *action:child->actions())QVERIFY(!action->isCheckable());
        const auto evidence=qEnvironmentVariable("FRAME_FILE_MENU_EVIDENCE");if(!evidence.isEmpty()){
            QDir().mkpath(evidence);QVERIFY(menu->grab().save(QDir(evidence).filePath("native-menu-root.png")));QVERIFY(child->grab().save(QDir(evidence).filePath("native-menu-child.png")));
        }
        const auto first=child->actions().first();
        m_input.mouse(child->windowHandle(),QEvent::MouseMove,child->actionGeometry(first).center());
        QCoreApplication::processEvents();QVERIFY(menu->isVisible());QVERIFY(child->isVisible());menu->close();
    }
    void menuEnsureVisibleDoesNotPutTheTargetUnderScrollArrows(){
        QStandardItemModel model;for(int i=0;i<30;++i)model.appendRow(new QStandardItem(QString("Command %1").arg(i)));
        AppMenu menu;auto *view=new MenuList(&menu);view->setVisibleRowLimit(9);view->setCommandModel(&model);menu.addContentWidget(view);menu.popup(QPoint(60,60));QVERIFY(QTest::qWaitForWindowExposed(&menu));
        auto *top=view->findChild<QWidget *>("menuScrollTop"),*bottom=view->findChild<QWidget *>("menuScrollBottom");QVERIFY(top);QVERIFY(bottom);
        for(int row:{8,10,1,29,0}){
            const auto index=model.index(row,0);view->scrollTo(index);const auto rectangle=view->visualRect(index);
            QVERIFY2(rectangle.top()>=(top->isVisible()?top->height():0),qPrintable(QString("top row %1").arg(row)));
            QVERIFY2(rectangle.bottom()<view->viewport()->height()-(bottom->isVisible()?bottom->height():0),qPrintable(QString("bottom row %1").arg(row)));
            QSignalSpy clicked(view,&QAbstractItemView::clicked);QTest::mouseClick(view->viewport(),Qt::LeftButton,Qt::NoModifier,rectangle.center());QCOMPARE(clicked.count(),1);
        }
        menu.close();
    }
    void sharedTreeHeaderSortsWithoutAPageSpecificController(){
        QStandardItemModel source(3,4);source.setProperty("fileNameColumn",0);
        const QStringList names{"z.txt","a.zip","m.7z"};const int sizes[]{10,30,20};
        const int kinds[]{FileModel::Name,FileModel::Size,-1,FileModel::Modified};
        for(int column=0;column<4;++column)source.setHeaderData(column,Qt::Horizontal,kinds[column],FileModel::ColumnKindRole);
        for(int row=0;row<3;++row)for(int column=0;column<4;++column){
            const auto index=source.index(row,column);source.setData(index,column==0?names[row]:column==2?names[row].section('.',-1):QString::number(sizes[row]));
            source.setData(index,kinds[column],FileModel::ColumnKindRole);source.setData(index,sizes[row],FileModel::BytesRole);
            source.setData(index,QDateTime(QDate(2020+sizes[row],1,1),QTime()),FileModel::ModifiedTimeRole);
            source.setData(index,names[row],FileModel::IdentityRole);source.setData(index,false,FileModel::FolderRole);
        }
        FileViewFilter filter;filter.setProperty("fileNameColumn",0);filter.setSourceModel(&source);
        FileTree tree(&filter);tree.resize(850,500);tree.show();QVERIFY(QTest::qWaitForWindowExposed(&tree));
        for(int column:{1,2,3,0}){
            const QPoint point(tree.header()->sectionViewportPosition(column)+tree.header()->sectionSize(column)/2,tree.header()->height()/2);
            QTest::mouseClick(tree.header()->viewport(),Qt::LeftButton,Qt::NoModifier,point);
            QCOMPARE(filter.sortColumn(),column);const auto order=filter.sortOrder();
            const auto verify=[&]{QStringList expected=column==0||column==2?QStringList{"m.7z","z.txt","a.zip"}:QStringList{"z.txt","m.7z","a.zip"};
                if(filter.sortOrder()==Qt::DescendingOrder)std::reverse(expected.begin(),expected.end());QStringList actual;for(int row=0;row<3;++row)actual.append(filter.index(row,0).data().toString());QCOMPARE(actual,expected);};verify();
            QTest::mouseClick(tree.header()->viewport(),Qt::LeftButton,Qt::NoModifier,point);
            QCOMPARE(filter.sortColumn(),column);QVERIFY(filter.sortOrder()!=order);verify();
        }
    }
    void bookmarkPopupMeasuresContentAndShowsRealOverflowEdges(){
        QTemporaryDir data;const auto restore=qScopeGuard([&]{RuntimePaths::initialize(m_root.path(),false);});QVERIFY(RuntimePaths::initialize(data.path(),false));
        QList<FileBookmarks::Entry> items;for(int i=0;i<20;++i)items.append({data.filePath(QString::number(i)),QString("Item %1").arg(i),true});QVERIFY(FileBookmarks::instance()->add(items));
        QWidget host;host.resize(900,700);QWidget anchor(&host);anchor.setGeometry(20,20,32,32);host.show();QVERIFY(QTest::qWaitForWindowExposed(&host));
        auto *menu=showFileBookmarksMenu(&host,&anchor,{});QVERIFY(QTest::qWaitForWindowExposed(menu));auto *view=menu->findChild<QListView *>();QVERIFY(view);
        QVERIFY(menu->width()<Theme::dp(320));QVERIFY(view->height()>=8*Theme::menuRowHeight());
        auto *bar=view->verticalScrollBar();QTRY_VERIFY(bar->maximum()>0);auto *top=view->findChild<QWidget *>("menuScrollTop"),*bottom=view->findChild<QWidget *>("menuScrollBottom");QVERIFY(top);QVERIFY(bottom);
        QTRY_VERIFY(bottom->isVisible());bar->setValue(bar->maximum()/2);QTRY_VERIFY(top->isVisible());QVERIFY(bottom->isVisible());
        const auto image=bottom->grab().toImage();const qreal ratio=image.devicePixelRatio();const auto reference=image.pixelColor(qRound(5*ratio),image.height()/2);int contrast=0;
        for(int y=0;y<image.height();++y)for(int x=qMax(0,image.width()/2-qRound(8*ratio));x<qMin(image.width(),image.width()/2+qRound(8*ratio));++x){const auto pixel=image.pixelColor(x,y);contrast=qMax(contrast,qAbs(pixel.red()-reference.red())+qAbs(pixel.green()-reference.green())+qAbs(pixel.blue()-reference.blue()));}
        QVERIFY2(contrast>60,"Overflow arrows must actually paint inside the real popup, not merely exist as widgets");
        const auto evidence=qEnvironmentVariable("FRAME_BOOKMARK_EVIDENCE_DIR");if(!evidence.isEmpty()){QVERIFY(QDir().mkpath(evidence));QVERIFY(menu->grab().save(QDir(evidence).filePath("overflow.png")));}menu->close();
    }
    void lastBookmarkGroupDisclosureKeepsWorkingAfterOverflowAppears(){
        QTemporaryDir data;const auto restore=qScopeGuard([&]{RuntimePaths::initialize(m_root.path(),false);});QVERIFY(RuntimePaths::initialize(data.path(),false));
        auto *store=FileBookmarks::instance();QVERIFY(store->addGroup("Earlier"));QVERIFY(store->addGroup("Last"));
        QString lastId;for(const auto &entry:store->userGroups())if(entry.toMap().value("name")=="Last")lastId=entry.toMap().value("id").toString();QVERIFY(!lastId.isEmpty());
        QList<FileBookmarks::Entry> entries;for(int i=0;i<20;++i)entries.append({data.filePath(QString::number(i)),QString("Child %1").arg(i),true});QVERIFY(store->addToGroup(entries,lastId));QVERIFY(store->toggle(lastId));
        QWidget host;host.resize(900,700);QWidget anchor(&host);anchor.setGeometry(20,20,32,32);host.show();QVERIFY(QTest::qWaitForWindowExposed(&host));
        auto *menu=showFileBookmarksMenu(&host,&anchor,{});auto *view=menu->findChild<QListView *>();QVERIFY(view);
        QPersistentModelIndex last,earlier;for(int row=0;row<view->model()->rowCount();++row){const auto index=view->model()->index(row,0);if(index.data().toString()=="Last")last=index;if(index.data().toString()=="Earlier")earlier=index;}
        QVERIFY(last.isValid());view->setCurrentIndex(earlier);view->scrollTo(last,QAbstractItemView::PositionAtBottom);QCoreApplication::processEvents();
        const auto point=QPoint(view->visualRect(last).left()+AppMenu::contentInset()+Theme::dp(14),view->visualRect(last).center().y());
        for(int click=0;click<6;++click){
            const auto local=view->viewport()->mapTo(menu,point);m_input.mouse(menu->windowHandle(),QEvent::MouseMove,local);
            m_input.mouse(menu->windowHandle(),QEvent::MouseButtonPress,local,Qt::LeftButton,Qt::LeftButton);
            m_input.mouse(menu->windowHandle(),QEvent::MouseButtonRelease,local,Qt::LeftButton,{});
            QCOMPARE(last.data(Qt::UserRole).toMap().value("expanded").toBool(),click%2==0);QCoreApplication::processEvents();
        }
        menu->close();
    }
    void bookmarkGroupSingleClicksToggleWithoutStartingRename(){
        QTemporaryDir data;const auto restore=qScopeGuard([&]{RuntimePaths::initialize(m_root.path(),false);});QVERIFY(RuntimePaths::initialize(data.path(),false));
        auto *store=FileBookmarks::instance();QVERIFY(store->addGroup("Toggle group"));
        const auto id=store->userGroups().first().toMap().value("id").toString();QVERIFY(store->addToGroup({{data.path(),"Owned child",true}},id));
        QWidget host;host.resize(900,700);QWidget anchor(&host);anchor.setGeometry(20,20,32,32);host.show();QVERIFY(QTest::qWaitForWindowExposed(&host));
        auto *menu=showFileBookmarksMenu(&host,&anchor,{});auto *view=menu->findChild<QListView *>();QVERIFY(view);QPersistentModelIndex group;
        for(int row=0;row<view->model()->rowCount();++row){const auto index=view->model()->index(row,0);if(index.data().toString()=="Toggle group")group=index;}QVERIFY(group.isValid());
        const bool expanded=group.data(Qt::UserRole).toMap().value("expanded").toBool();QSignalSpy changes(store,&FileBookmarks::changed);
        const auto childShown=[&]{for(int row=0;row<view->model()->rowCount();++row)if(view->model()->index(row,0).data().toString()=="Owned child")return true;return false;};
        QCOMPARE(childShown(),expanded);
        for(int click=0;click<2;++click){
            view->scrollTo(group);QCoreApplication::processEvents();const auto point=view->viewport()->mapTo(menu,view->visualRect(group).center());
            m_input.mouse(menu->windowHandle(),QEvent::MouseMove,point);m_input.mouse(menu->windowHandle(),QEvent::MouseButtonPress,point,Qt::LeftButton,Qt::LeftButton);m_input.mouse(menu->windowHandle(),QEvent::MouseButtonRelease,point,Qt::LeftButton,{});
            QCOMPARE(group.data(Qt::UserRole).toMap().value("expanded").toBool(),click?expanded:!expanded);
            QCOMPARE(childShown(),click?expanded:!expanded);
            QCOMPARE(changes.count(),click+1);QVERIFY(!menu->findChild<QLineEdit *>("bookmarkRename"));QVERIFY(menu->isVisible());
            QTest::qWait(QApplication::doubleClickInterval()+20);
        }
        auto *row=view->indexWidget(group);QVERIFY(row);auto *arrow=row->findChild<QAbstractButton *>("toggleBookmarkGroup");QVERIFY(arrow);
        const auto arrowPoint=arrow->mapTo(menu,arrow->rect().center());
        m_input.mouse(menu->windowHandle(),QEvent::MouseMove,arrowPoint);
        QCoreApplication::processEvents();
        class ViewportPaint final:public QObject {
        public: bool painted=false;
            bool eventFilter(QObject *,QEvent *event)override{
                if(event->type()==QEvent::Paint)painted=true;
                return false;
            }
        } paint;
        view->viewport()->installEventFilter(&paint);
        changes.clear();
#ifdef Q_OS_WIN
        const auto pixel=arrowPoint*menu->devicePixelRatioF();
        const auto handle=reinterpret_cast<HWND>(menu->winId());
        const auto packed=MAKELPARAM(pixel.x(),pixel.y());
        QVERIFY(PostMessageW(handle,WM_LBUTTONDOWN,MK_LBUTTON,packed));
        QVERIFY(PostMessageW(handle,WM_LBUTTONUP,0,packed));
#else
        m_input.mouse(menu->windowHandle(),QEvent::MouseButtonPress,arrowPoint,Qt::LeftButton,Qt::LeftButton);
        m_input.mouse(menu->windowHandle(),QEvent::MouseButtonRelease,arrowPoint,Qt::LeftButton,{});
#endif
        QTRY_COMPARE(changes.count(),1);
        QCOMPARE(childShown(),!expanded);
        QTRY_VERIFY(paint.painted);
        QTest::mouseDClick(view->viewport(),Qt::LeftButton,Qt::NoModifier,view->visualRect(group).center());
        QTest::mouseRelease(view->viewport(),Qt::LeftButton,Qt::NoModifier,view->visualRect(group).center());
        QVERIFY(!menu->findChild<QLineEdit *>("bookmarkRename"));clickBookmarkRename(view,group);
        QVERIFY(menu->findChild<QLineEdit *>("bookmarkRename"));QVERIFY(menu->isVisible());menu->close();
    }
    void bookmarkAliasCanSwitchRowsWithoutCommittingTheOldEditor(){
        QTemporaryDir data;const auto restore=qScopeGuard([&]{RuntimePaths::initialize(m_root.path(),false);});QVERIFY(RuntimePaths::initialize(data.path(),false));
        auto *store=FileBookmarks::instance();QVERIFY(store->addGroup("First group"));QVERIFY(store->addGroup("Second group"));
        QWidget host;host.resize(900,700);QWidget anchor(&host);anchor.setGeometry(20,20,32,32);host.show();QVERIFY(QTest::qWaitForWindowExposed(&host));
        auto *menu=showFileBookmarksMenu(&host,&anchor,{});auto *view=menu->findChild<QListView *>();QVERIFY(view);
        const auto find=[view](const QString &name){for(int row=0;row<view->model()->rowCount();++row){const auto index=view->model()->index(row,0);if(index.data().toString()==name)return index;}return QModelIndex();};
        const auto alias=[&](const QModelIndex &index){
            view->scrollTo(index);QCoreApplication::processEvents();
            QMetaObject::invokeMethod(menu,[&]{auto *options=qobject_cast<QMenu *>(QApplication::activePopupWidget());QVERIFY(options&&options!=menu);const auto close=qScopeGuard([&]{options->close();});auto *shared=dynamic_cast<MenuList *>(view);QVERIFY(shared->selectionPainted(index));for(int row=0;row<view->model()->rowCount();++row)QVERIFY(!shared->pointerOver(view->model()->index(row,0)));for(auto *button:options->findChildren<QAbstractButton *>())if(button->isVisible()&&button->isEnabled()){button->click();return;}QFAIL("Alias command button is absent");},Qt::QueuedConnection);
            view->customContextMenuRequested(view->visualRect(index).center());
        };
        alias(find("First group"));auto *first=menu->findChild<QLineEdit *>("bookmarkRename");QVERIFY(first);first->setText("Uncommitted");
        alias(find("Second group"));QCoreApplication::sendPostedEvents(nullptr,QEvent::DeferredDelete);
        auto *second=menu->findChild<QLineEdit *>("bookmarkRename");QVERIFY(second);QCOMPARE(second->text(),QString("Second group"));QVERIFY(find("First group").isValid());
        QCOMPARE(menu->findChildren<QLineEdit *>("bookmarkRename").size(),1);QVERIFY(menu->isVisible());menu->close();
    }
    void bookmarkOutsideClickAppliesRenameWithoutOpeningTheClickedEntry(){
        QTemporaryDir data;const auto restore=qScopeGuard([&]{RuntimePaths::initialize(m_root.path(),false);});QVERIFY(RuntimePaths::initialize(data.path(),false));
        auto *store=FileBookmarks::instance();QVERIFY(store->addGroup("Editing group"));QVERIFY(store->add({{data.path(),"Destination",true}}));
        QWidget host;host.resize(900,700);QWidget anchor(&host);anchor.setGeometry(20,20,32,32);host.show();QVERIFY(QTest::qWaitForWindowExposed(&host));
        int opened=0;auto *menu=showFileBookmarksMenu(&host,&anchor,[&](const QString &,bool){++opened;});auto *view=menu->findChild<QListView *>();QVERIFY(view);
        const auto find=[view](const QString &name){for(int row=0;row<view->model()->rowCount();++row){const auto index=view->model()->index(row,0);if(index.data().toString()==name)return index;}return QModelIndex();};
        const auto group=find("Editing group"),destination=find("Destination");QVERIFY(group.isValid());QVERIFY(destination.isValid());
        view->scrollTo(group);clickBookmarkRename(view,group);
        QPointer<QLineEdit> input=menu->findChild<QLineEdit *>("bookmarkRename");QVERIFY(input);input->setText("Applied outside");
        view->scrollTo(destination);QCoreApplication::processEvents();
        const QPoint point=view->viewport()->mapTo(menu,view->visualRect(destination).center());
        m_input.mouse(menu->windowHandle(),QEvent::MouseButtonPress,point,Qt::LeftButton,Qt::LeftButton);
        m_input.mouse(menu->windowHandle(),QEvent::MouseButtonRelease,point,Qt::LeftButton,{});
        QTRY_VERIFY(!input||!input->isVisible());QVERIFY(find("Applied outside").isValid());QCOMPARE(opened,0);QVERIFY(menu->isVisible());
        menu->close();
    }
    void bookmarkDropsOnlyAdmitGroupsOrExplicitInsertionPositions(){
        QTemporaryDir data,files;const auto restore=qScopeGuard([&]{RuntimePaths::initialize(m_root.path(),false);});QVERIFY(RuntimePaths::initialize(data.path(),false));
        QVERIFY(QDir(files.path()).mkdir("First"));QVERIFY(QDir(files.path()).mkdir("Second"));
        auto *store=FileBookmarks::instance();QVERIFY(store->add({{files.filePath("First"),"First",true},{files.filePath("Second"),"Second",true}}));QVERIFY(store->addGroup("Target"));
        QWidget host;host.resize(900,600);QWidget anchor(&host);anchor.setGeometry(20,20,32,32);host.show();QVERIFY(QTest::qWaitForWindowExposed(&host));
        auto *menu=showFileBookmarksMenu(&host,&anchor,{});auto *view=menu->findChild<QListView *>();QVERIFY(view);auto *model=view->model();
        const auto find=[model](const QString &name){for(int row=0;row<model->rowCount();++row){const auto index=model->index(row,0);if(index.data().toString()==name)return index;}return QModelIndex();};
        const auto first=find("First"),second=find("Second"),group=find("Target");QVERIFY(first.isValid());QVERIFY(second.isValid());QVERIFY(group.isValid());
        std::unique_ptr<QMimeData> mime(model->mimeData({first}));
        QVERIFY(!second.flags().testFlag(Qt::ItemIsDropEnabled));QVERIFY(group.flags().testFlag(Qt::ItemIsDropEnabled));
        QVERIFY(!model->canDropMimeData(mime.get(),Qt::MoveAction,-1,-1,second));QVERIFY(!model->dropMimeData(mime.get(),Qt::MoveAction,-1,-1,second));
        QVERIFY(model->canDropMimeData(mime.get(),Qt::MoveAction,-1,-1,group));QVERIFY(model->dropMimeData(mime.get(),Qt::MoveAction,-1,-1,group));
        QCOMPARE(find("First").data(Qt::UserRole).toMap().value("depth").toInt(),1);
        const auto ownChild=find("First"),sourceGroup=find("Target");std::unique_ptr<QMimeData> groupMime(model->mimeData({sourceGroup}));const auto before=store->rows();
        QVERIFY(!model->canDropMimeData(groupMime.get(),Qt::MoveAction,ownChild.row(),0,{}));QVERIFY(!model->dropMimeData(groupMime.get(),Qt::MoveAction,ownChild.row(),0,{}));
        QVERIFY(!store->move(sourceGroup.data(Qt::UserRole).toMap().value("id").toString(),{},ownChild.data(Qt::UserRole).toMap().value("id").toString()));QCOMPARE(store->rows(),before);
        QVERIFY(QFileInfo(files.filePath("First")).isDir());QVERIFY(!QFileInfo::exists(files.filePath("Second/First")));menu->close();
    }
    void unchangedBookmarkConfirmationKeepsThePopupAndDoesNotRewrite(){
        QTemporaryDir data;const auto restore=qScopeGuard([&]{RuntimePaths::initialize(m_root.path(),false);});QVERIFY(RuntimePaths::initialize(data.path(),false));
        QWidget host;host.resize(900,600);QWidget anchor(&host);anchor.setGeometry(20,20,32,32);host.show();QVERIFY(QTest::qWaitForWindowExposed(&host));
        auto *menu=showFileBookmarksMenu(&host,&anchor,{});auto *view=menu->findChild<QListView *>();QVERIFY(view);QModelIndex group;
        for(int row=0;row<view->model()->rowCount();++row){const auto index=view->model()->index(row,0);if(index.data(Qt::UserRole).toMap().value("id")=="system-quick")group=index;}
        QVERIFY(group.isValid());view->scrollTo(group);clickBookmarkRename(view,group);
        QPointer<QLineEdit> input=menu->findChild<QLineEdit *>("bookmarkRename");QVERIFY(input);auto *confirm=input->findChild<QAbstractButton *>();QVERIFY(confirm);
        QSignalSpy changed(FileBookmarks::instance(),&FileBookmarks::changed);
        m_input.mouse(menu->windowHandle(),QEvent::MouseButtonPress,confirm->mapTo(menu,confirm->rect().center()),Qt::LeftButton,Qt::LeftButton);
        m_input.mouse(menu->windowHandle(),QEvent::MouseButtonRelease,confirm->mapTo(menu,confirm->rect().center()),Qt::LeftButton,{});
        QTRY_VERIFY(!input||!input->isVisible());QVERIFY(menu->isVisible());QCOMPARE(changed.count(),0);menu->close();
    }
    void bookmarkGroupRenameUsesTheSharedInlineFieldAndKeepsItsEditor(){
        QTemporaryDir data;const auto restore=qScopeGuard([&]{RuntimePaths::initialize(m_root.path(),false);});QVERIFY(RuntimePaths::initialize(data.path(),false));
        QVERIFY(FileBookmarks::instance()->addGroup("Inline group"));
        QWidget host;host.resize(900,600);QWidget anchor(&host);anchor.setGeometry(30,20,32,32);host.show();QVERIFY(QTest::qWaitForWindowExposed(&host));
        auto *menu=showFileBookmarksMenu(&host,&anchor,{});QVERIFY(menu);auto *view=dynamic_cast<MenuList *>(menu->findChild<QListView *>());QVERIFY(view);
        QModelIndex group;for(int row=0;row<view->model()->rowCount();++row){const auto index=view->model()->index(row,0);if(index.data().toString()=="Inline group")group=index;}
        QVERIFY(group.isValid());view->scrollTo(group);
        clickBookmarkRename(view,group);
        auto *input=dynamic_cast<TextInput *>(menu->findChild<QLineEdit *>("bookmarkRename"));QVERIFY2(input,"Group rename must stay inline, not open a separate dialog");
        QVERIFY(!host.findChild<AppDialog *>("sharedDialogOverlay"));input->setText("Renamed inline");
        view->reconcilePointer(host.mapToGlobal(QPoint(850,550)));QVERIFY(input->isVisible());
        QTest::keyClick(input,Qt::Key_Return);QCOMPARE(group.data().toString(),QString("Renamed inline"));QVERIFY(menu->isVisible());
        menu->close();
    }
    void bookmarkHeaderAddsTheCurrentDirectoryWithoutChangingSelection(){
        QTemporaryDir data,files;const auto restore=qScopeGuard([&]{RuntimePaths::initialize(m_root.path(),false);});QVERIFY(RuntimePaths::initialize(data.path(),false));
        QVERIFY(QDir(files.path()).mkdir("Child"));FileBrowser browser;browser.resize(1000,600);browser.show();QVERIFY(QTest::qWaitForWindowExposed(&browser));QVERIFY(browser.navigate(files.path()));
        QTRY_VERIFY(browser.localFiles()->isDirectoryLoaded(files.path()));browser.selectIds({files.filePath("Child")});
        auto *toggle=browser.findChild<QAction *>("browserBookmarks");QVERIFY(toggle);toggle->trigger();
        auto *menu=browser.findChild<QMenu *>("fileBookmarksMenu");QVERIFY(menu);QVERIFY(QTest::qWaitForWindowExposed(menu));
        auto *button=menu->findChild<QAbstractButton *>("bookmarkCurrentDirectory");auto *add=menu->findChild<QAbstractButton *>("addBookmarkGroup");QVERIFY(button&&add);QVERIFY(button->isEnabled());
        auto *row=dynamic_cast<WrapLayout *>(button->parentWidget()->layout());QVERIFY(row);QCOMPARE(row->itemSpacing(),Theme::dp(4));
        QCOMPARE(button->width(),button->height());
        QVERIFY(menu->grab().save(QCoreApplication::applicationDirPath()+"/bookmarks-header-collapsed.png"));
        const auto hover=button->rect().center();QMouseEvent movement(QEvent::MouseMove,hover,button->mapToGlobal(hover),Qt::NoButton,Qt::NoButton,Qt::NoModifier);QApplication::sendEvent(button,&movement);
        QTRY_VERIFY(button->width()>button->height());
        QTRY_COMPARE(button->width(),dynamic_cast<ActionButton *>(button)->expandedPresentationSize().width());QTRY_VERIFY((QCoreApplication::sendPostedEvents(nullptr,QEvent::DeferredDelete),button->findChildren<QVariantAnimation *>().isEmpty()));
        QCOMPARE(button->geometry().top(),add->geometry().top());QVERIFY(!button->geometry().intersects(add->geometry()));
        auto *quick=menu->findChild<QAbstractButton *>("toggleQuickAccess");QVERIFY(quick);QVERIFY(!button->geometry().intersects(quick->geometry()));
        QCOMPARE(quick->geometry().top(),add->geometry().top());QCOMPARE(quick->geometry().right(),quick->parentWidget()->rect().right());
        QVERIFY(menu->grab().save(QCoreApplication::applicationDirPath()+"/bookmarks-header-expanded.png"));
        QCOMPARE(button->geometry().top(),add->geometry().top());button->click();QCOMPARE(browser.selectedIds(),QStringList{files.filePath("Child")});QVERIFY(menu->isVisible());
        bool found=false;for(const auto &item:FileBookmarks::instance()->entries())if(QFileInfo(item.path)==QFileInfo(files.path()))found=true;QVERIFY(found);
        menu->close();QCoreApplication::sendPostedEvents(nullptr,QEvent::DeferredDelete);QVERIFY(browser.navigate({}));toggle->trigger();
        menu=browser.findChild<QMenu *>("fileBookmarksMenu");QVERIFY(menu);button=menu->findChild<QAbstractButton *>("bookmarkCurrentDirectory");QVERIFY(button);QVERIFY(!button->isEnabled());menu->close();
    }
    void bookmarkInlineRenameKeepsTheInputMethodFocusAndComposition(){
        QTemporaryDir data;const auto restore=qScopeGuard([&]{RuntimePaths::initialize(m_root.path(),false);});QVERIFY(RuntimePaths::initialize(data.path(),false));
        QVERIFY(FileBookmarks::instance()->addGroup("Group"));QWidget host;QAbstractButton *anchor=new QPushButton("Bookmarks",&host);host.resize(700,600);host.show();QVERIFY(QTest::qWaitForWindowExposed(&host));
        QPointer<QMenu> menu=showFileBookmarksMenu(&host,anchor,{});QVERIFY(QTest::qWaitForWindowExposed(menu));auto *view=menu->findChild<QListView *>();QVERIFY(view);QModelIndex group;
        for(int row=0;row<view->model()->rowCount();++row)if(view->model()->index(row,0).data().toString()=="Group")group=view->model()->index(row,0);
        QVERIFY(group.isValid());clickBookmarkRename(view,group);
        auto *input=menu->findChild<QLineEdit *>("bookmarkRename");QVERIFY(input);
        QTRY_VERIFY(QGuiApplication::focusObject()==input);QVERIFY(input->inputMethodQuery(Qt::ImEnabled).toBool());
        QInputMethodEvent preedit(QString::fromUtf16(u"\u4e2d"),{});QApplication::sendEvent(QGuiApplication::focusObject(),&preedit);QVERIFY(menu->isVisible());
        QTest::keyClick(input,Qt::Key_Return);QVERIFY(menu->findChild<QLineEdit *>("bookmarkRename")==input);QCOMPARE(group.data().toString(),QString("Group"));
        QTest::keyClick(input,Qt::Key_Escape);QVERIFY(menu->findChild<QLineEdit *>("bookmarkRename")==input);QVERIFY(menu->isVisible());
        const auto candidatePoint=menu->mapFromGlobal(input->mapToGlobal(QPoint(input->width()/2,input->height()+8)));
        QTest::mousePress(menu->windowHandle(),Qt::LeftButton,Qt::NoModifier,candidatePoint);QCoreApplication::processEvents();
        QVERIFY2(menu->findChild<QLineEdit *>("bookmarkRename")==input,"An IME candidate press delivered through a popup grab must not submit the inline editor");
        QCOMPARE(QGuiApplication::focusObject(),input);
        QVERIFY(!input->property("submittingInlineEdit").toBool());
        QInputMethodEvent commit;commit.setCommitString(QString::fromUtf16(u"\u4e2d\u6587"));QApplication::sendEvent(QGuiApplication::focusObject(),&commit);QCOMPARE(input->text(),QString::fromUtf16(u"\u4e2d\u6587"));
        QTest::mouseRelease(menu->windowHandle(),Qt::LeftButton,Qt::NoModifier,candidatePoint);QCoreApplication::processEvents();QVERIFY(menu->findChild<QLineEdit *>("bookmarkRename")==input);
        const QPointer<QLineEdit> editing=input;bool undoClicked=false,undoTriggered=false;
        QMetaObject::invokeMethod(input,[&]{
            auto *context=qobject_cast<QMenu *>(QApplication::activePopupWidget());QVERIFY(context);QVERIFY(context!=menu);
            QVERIFY(QTest::qWaitForWindowExposed(context));
            auto *undo=context->actions().first();QVERIFY(undo->isEnabled());undoClicked=true;
            connect(undo,&QAction::triggered,this,[&]{undoTriggered=true;});
            const auto rect=context->actionGeometry(undo);const QPoint commandPoint(rect.left()+4,rect.center().y());
            QTest::mouseMove(context->windowHandle(),commandPoint);
            QTest::mouseClick(context->windowHandle(),Qt::LeftButton,Qt::NoModifier,commandPoint);
        },Qt::QueuedConnection);
        QContextMenuEvent context(QContextMenuEvent::Mouse,input->rect().center(),input->mapToGlobal(input->rect().center()));QApplication::sendEvent(input,&context);
        QTRY_VERIFY(undoClicked);QTRY_VERIFY(undoTriggered);QVERIFY(editing);QVERIFY(menu&&menu->isVisible());QTRY_COMPARE(input->text(),QString("Group"));
        QTest::keySequence(input,QKeySequence::Redo);QCOMPARE(input->text(),QString::fromUtf16(u"\u4e2d\u6587"));
        QTest::keyClick(input,Qt::Key_Return);QTRY_COMPARE(group.data().toString(),QString::fromUtf16(u"\u4e2d\u6587"));menu->close();
    }
    void fileRenameCompositionDoesNotCommitInAnyView_data(){
        QTest::addColumn<int>("mode");for(int mode=0;mode<3;++mode)QTest::newRow(qPrintable(QString::number(mode)))<<mode;
    }
    void fileRenameCompositionDoesNotCommitInAnyView(){
        QFETCH(int,mode);FileModel model;FileBrowser browser(&model);browser.setMode(FileBrowser::Mode(mode));browser.resize(1000,650);browser.show();QVERIFY(QTest::qWaitForWindowExposed(&browser));
        const auto id=model.entry(0).id;browser.selectIds({id});browser.renameSelected();auto *view=browser.activeView();
        auto *line=view->findChild<QLineEdit *>();auto *wrapped=view->findChild<QPlainTextEdit *>();QPointer<QWidget> editor=line?static_cast<QWidget *>(line):static_cast<QWidget *>(wrapped);QVERIFY(editor);
        if(line)line->selectAll();else wrapped->selectAll();
        QInputMethodEvent preedit(QString::fromUtf16(u"\u4e2d"),{});QApplication::sendEvent(editor,&preedit);
        QTest::keyClick(editor,Qt::Key_Return);QCoreApplication::processEvents();QVERIFY(editor&&editor->isVisible());
        QTest::keyClick(editor,Qt::Key_Escape);QCoreApplication::processEvents();QVERIFY(editor&&editor->isVisible());
        QInputMethodEvent commit;commit.setCommitString(QString::fromUtf16(u"\u4e2d\u6587"));QApplication::sendEvent(editor,&commit);
        QTest::keyClick(editor,Qt::Key_Return);QTRY_COMPARE(model.entry(0).name,QString::fromUtf16(u"\u4e2d\u6587"));
    }
    void loadedWindowsDirectoriesUseNativeCaseInsensitiveIdentity(){
#ifndef Q_OS_WIN
        QSKIP("Case-sensitive platforms must not merge distinct filesystem names");
#else
        QTemporaryDir files;LocalFiles model;model.setRootPath(files.path());QTRY_VERIFY(model.isDirectoryLoaded(files.path()));
        QVERIFY(model.isDirectoryLoaded(files.path().toUpper()));
#endif
    }
    void hiddenHistoryButtonsAreNotInstantiated(){
        QTemporaryDir data;const auto restore=qScopeGuard([&]{RuntimePaths::initialize(m_root.path(),false);});QVERIFY(RuntimePaths::initialize(data.path(),false));
        {auto settings=RuntimePaths::settings();settings.setValue("fileBrowser/hideHistoryButtons",true);settings.sync();}
        FileBrowser browser;QVERIFY(!browser.findChild<QAction *>("browserBack"));QVERIFY(!browser.findChild<QAction *>("browserForward"));
        QVERIFY(browser.findChild<QAction *>("browserUp"));
    }
    void toolbarBlankContextTogglesAndReleasesHistoryControls(){
        QTemporaryDir data;const auto restore=qScopeGuard([&]{RuntimePaths::initialize(m_root.path(),false);});QVERIFY(RuntimePaths::initialize(data.path(),false));
        FileBrowser browser;browser.resize(1000,650);browser.show();QVERIFY(QTest::qWaitForWindowExposed(&browser));
        auto *back=browser.findChild<QAction *>("browserBack");QVERIFY(back);
        auto *forward=browser.findChild<QAction *>("browserForward");QVERIFY(forward);
        const auto buttonFor=[&](QAction *action)->QAbstractButton *{
            if(action)for(auto *button:browser.findChildren<QAbstractButton *>())if(button->accessibleName()==action->toolTip())return button;
            return nullptr;
        };
        auto *target=buttonFor(back);QVERIFY(target);
        for(bool hidden:{true,false}){
            bool invoked=false;QMetaObject::invokeMethod(&browser,[&]{
                auto *menu=qobject_cast<QMenu *>(QApplication::activePopupWidget());QVERIFY(menu);
                auto *toggle=menu->findChild<QAction *>("hideHistoryButtons");QVERIFY(toggle);QCOMPARE(toggle->isChecked(),!hidden);invoked=true;toggle->trigger();menu->close();
            },Qt::QueuedConnection);
            if(!hidden)target=buttonFor(browser.findChild<QAction *>("browserUp"));QVERIFY(target);
            QContextMenuEvent context(QContextMenuEvent::Mouse,target->rect().center(),target->mapToGlobal(target->rect().center()));QApplication::sendEvent(target,&context);
            QTRY_VERIFY(invoked);QCOMPARE(!browser.findChild<QAction *>("browserBack"),hidden);QCOMPARE(!browser.findChild<QAction *>("browserForward"),hidden);
            QCOMPARE(RuntimePaths::settings().value("fileBrowser/hideHistoryButtons",false).toBool(),hidden);
        }
        target=buttonFor(browser.findChild<QAction *>("browserForward"));QVERIFY(target);
        QContextMenuEvent forwardContext(QContextMenuEvent::Mouse,target->rect().center(),target->mapToGlobal(target->rect().center()));QApplication::sendEvent(target,&forwardContext);
        auto *menu=qobject_cast<QMenu *>(QApplication::activePopupWidget());QVERIFY(menu);QVERIFY(menu->findChild<QAction *>("hideHistoryButtons"));menu->close();
        auto *space=browser.findChild<QWidget *>("breadcrumbEditSpace");QVERIFY(space);
        QContextMenuEvent outside(QContextMenuEvent::Mouse,space->rect().center(),space->mapToGlobal(space->rect().center()));QApplication::sendEvent(space,&outside);
        QVERIFY(!QApplication::activePopupWidget());
    }
    void disabledHistoryButtonsStillOpenNavigationSettings(){
        QTemporaryDir data;const auto restore=qScopeGuard([&]{RuntimePaths::initialize(m_root.path(),false);});QVERIFY(RuntimePaths::initialize(data.path(),false));
        FileBrowser browser;browser.resize(1000,650);browser.show();QVERIFY(QTest::qWaitForWindowExposed(&browser));
        for(const char *name:{"browserBack","browserForward"}){
            auto *action=browser.findChild<QAction *>(name);QVERIFY(action);QVERIFY(!action->isEnabled());
            QAbstractButton *target=nullptr;
            for(auto *button:browser.findChildren<QAbstractButton *>())if(button->accessibleName()==action->toolTip())target=button;
            QVERIFY(target);QVERIFY(!target->isEnabled());
            QTest::mouseClick(target,Qt::RightButton,Qt::NoModifier,target->rect().center());
            QTRY_VERIFY(QApplication::activePopupWidget());
            auto *menu=qobject_cast<QMenu *>(QApplication::activePopupWidget());QVERIFY(menu);QVERIFY(menu->findChild<QAction *>("hideHistoryButtons"));menu->close();
            QTest::mouseClick(target,Qt::LeftButton,Qt::NoModifier,target->rect().center());
            QVERIFY(!QApplication::activePopupWidget());QVERIFY(!action->isEnabled());
        }
    }
    void bookmarkHeaderHidesAndRestoresTheCompleteQuickAccessGroup(){
        QTemporaryDir data;const auto restore=qScopeGuard([&]{RuntimePaths::initialize(m_root.path(),false);});QVERIFY(RuntimePaths::initialize(data.path(),false));
        auto *store=FileBookmarks::instance();QVERIFY(store->add({{data.path(),"User favorite",true}}));
        QWidget host;auto *anchor=new QPushButton("Bookmarks",&host);host.resize(1000,700);host.show();QVERIFY(QTest::qWaitForWindowExposed(&host));
        auto *menu=showFileBookmarksMenu(&host,anchor,{});QVERIFY(QTest::qWaitForWindowExposed(menu));
        auto *button=menu->findChild<QAbstractButton *>("toggleQuickAccess");QVERIFY(button);QVERIFY(store->quickAccessEnabled());
        QVERIFY(button->text().isEmpty());QVERIFY(!button->toolTip().isEmpty());QCOMPARE(button->width(),button->height());
        QTRY_COMPARE(button->geometry().right(),button->parentWidget()->rect().right());
        button->click();QVERIFY(!store->quickAccessEnabled());QVERIFY(menu->isVisible());
        const auto has=[store](const QString &id){for(const auto &item:store->rows())if(item.toMap().value("id")==id)return true;return false;};
        QVERIFY(!has("system-quick"));QCOMPARE(store->entries().size(),1);
        menu->close();QCoreApplication::sendPostedEvents(nullptr,QEvent::DeferredDelete);menu=showFileBookmarksMenu(&host,anchor,{});QVERIFY(QTest::qWaitForWindowExposed(menu));
        button=menu->findChild<QAbstractButton *>("toggleQuickAccess");QVERIFY(button);QVERIFY(!store->quickAccessEnabled());button->click();QVERIFY(has("system-quick"));
        QVERIFY(store->toggle("system-quick"));QVERIFY(has("system-downloads"));QVERIFY(store->remove("system-downloads"));QVERIFY(!has("system-downloads"));
        QVERIFY(store->remove("system-quick"));QVERIFY(!store->quickAccessEnabled());QVERIFY(!has("system-quick"));button->click();QVERIFY(store->quickAccessEnabled());QVERIFY(has("system-quick"));
        if(!has("system-downloads"))QVERIFY(store->toggle("system-quick"));
        for(const auto &item:RuntimePaths::bookmarkLocations()){const auto row=item.toMap();if(row.value("parent")=="system-quick")QVERIFY2(has(row.value("id").toString()),qPrintable(row.value("id").toString()));}
        QCOMPARE(store->entries().size(),1);QVERIFY(menu->isVisible());menu->close();
    }
    void legacyQuickAccessAdoptsNativeOrderWithoutOverwritingLaterDrags(){
        QTemporaryDir data;const auto restore=qScopeGuard([&]{RuntimePaths::initialize(m_root.path(),false);});QVERIFY(RuntimePaths::initialize(data.path(),false));
        const auto defaults=RuntimePaths::bookmarkLocations();QHash<QString,QVariantMap> native;
        for(const auto &item:defaults){const auto row=item.toMap();native.insert(row.value("id").toString(),row);}
        auto group=native.value("system-quick");group.insert("expanded",true);QVariantList old{group};
        for(const auto &id:QStringList{"system-downloads","system-documents","system-pictures","system-videos","system-desktop","system-music"})
            if(native.contains(id))old.append(native.value(id));
        QVERIFY(RuntimePaths::setUserData("fileBrowser/bookmarks",QVariantMap{{"version",2},{"systemOrder",1},{"entries",old}}));
        auto *store=FileBookmarks::instance();
        const auto children=[&]{QStringList result;for(const auto &item:store->rows()){const auto row=item.toMap();if(row.value("parent")=="system-quick")result.append(row.value("id").toString());}return result;};
        QStringList expected;for(const auto &item:defaults){const auto row=item.toMap();if(row.value("parent")=="system-quick")expected.append(row.value("id").toString());}
        QCOMPARE(children(),expected);
        QVERIFY(store->move("system-music","system-quick","system-desktop"));
        expected.removeAll("system-music");expected.prepend("system-music");QCOMPARE(children(),expected);QCOMPARE(children(),expected);
    }
    void systemLocationsDoNotCountAsPersonalBookmarks(){
        QTemporaryDir data;
        const auto restore=qScopeGuard([&]{RuntimePaths::initialize(m_root.path(),false);});
        QVERIFY(RuntimePaths::initialize(data.path(),false));
        auto *store=FileBookmarks::instance();
        QString path;
        for(const auto &entry:RuntimePaths::bookmarkLocations()){
            const auto row=entry.toMap();
            if(row.value("parent")=="system-computer"&&row.value("kind")=="link"){path=row.value("path").toString();break;}
        }
        QVERIFY(!path.isEmpty());
        QVERIFY(!store->contains(path));
        QVERIFY(store->add({{path,"Owned bookmark",true}}));
        QVERIFY(store->contains(path));
        QVERIFY(store->remove(path));
        QVERIFY(!store->contains(path));
        QVERIFY(store->entries().isEmpty());
    }
    void nativeStarsAreVisibleBeforeAnyMenuIsOpened(){
        QTemporaryDir data,files;const auto restore=qScopeGuard([&]{RuntimePaths::initialize(m_root.path(),false);});QVERIFY(RuntimePaths::initialize(data.path(),false));
        const auto path=files.filePath("marked.txt");QFile file(path);QVERIFY(file.open(QIODevice::WriteOnly));file.close();auto identity=QDir::cleanPath(path);
#ifdef Q_OS_WIN
        identity=identity.toCaseFolded();
#endif
        QVERIFY(RuntimePaths::setUserData("fileBrowser/bookmarks",QVariantMap{{"version",2},{"entries",QVariantList{}},{"stars",QStringList{identity}}}));
        FileBrowser browser;QVERIFY(browser.navigate(files.path()));QTRY_VERIFY(browser.localFiles()->isDirectoryLoaded(files.path()));
        QVERIFY(browser.localFiles()->index(path).data(FileModel::StarredRole).toBool());
    }
    void aBookmarkedCurrentDirectoryHasAFilledGoldNavigationStar(){
        QTemporaryDir data,files;const auto restore=qScopeGuard([&]{RuntimePaths::initialize(m_root.path(),false);});QVERIFY(RuntimePaths::initialize(data.path(),false));
        QVERIFY(FileBookmarks::instance()->addToGroup({{files.path(),"Current directory",true}}));
        FileBrowser browser;browser.resize(1000,650);browser.show();QVERIFY(QTest::qWaitForWindowExposed(&browser));QVERIFY(browser.navigate(files.path()));
        auto *button=browser.findChild<QAbstractButton *>("browserBookmarksButton");
        QVERIFY(button);const auto image=button->grab().toImage();int gold=0;
        for(int y=0;y<image.height();++y)for(int x=0;x<image.width();++x){const auto c=image.pixelColor(x,y);if(c.red()>160&&c.green()>95&&c.green()<220&&c.blue()<90)++gold;}
        QVERIFY2(gold>20,"Bookmarked current locations require a visible filled gold star");
    }
    void twoSingleClicksOnTheSameRowUseOnlyTheNativeEditDelay(){
        for(auto mode:{FileBrowser::Mode::Details,FileBrowser::Mode::Tree,FileBrowser::Mode::Tiles}){
            FileModel model;FileBrowser browser(&model);browser.setMode(mode);browser.resize(1100,700);browser.show();QVERIFY(QTest::qWaitForWindowExposed(&browser));
            auto *view=browser.activeView();const auto index=view->model()->index(0,view->property("fileNameColumn").toInt(),view->rootIndex());
            const auto text=FileDelegate::nameTextRect(view,index);QVERIFY(text.width()>30);const auto point=text.center();
            QTest::mouseClick(view->viewport(),Qt::LeftButton,Qt::NoModifier,point);QTest::qWait(20);
            const auto shifted=point+QPoint(Theme::dp(8),0);mouse(view,QEvent::MouseMove,shifted);
            QTest::mouseClick(view->viewport(),Qt::LeftButton,Qt::NoModifier,shifted);
            QTRY_VERIFY_WITH_TIMEOUT(view->findChild<QLineEdit *>()||view->findChild<QPlainTextEdit *>(),QApplication::doubleClickInterval()+1000);
        }
    }
    void firstBookmarkCreatesOneUserGroupAndReusesIt(){
        QTemporaryDir data,files;const auto restore=qScopeGuard([&]{RuntimePaths::initialize(m_root.path(),false);});QVERIFY(RuntimePaths::initialize(data.path(),false));
        QVERIFY(QDir(files.path()).mkdir("First"));QVERIFY(QDir(files.path()).mkdir("Second"));
        FileBrowser browser;browser.resize(1000,600);browser.show();QVERIFY(QTest::qWaitForWindowExposed(&browser));QVERIFY(browser.navigate(files.path()));
        QTRY_VERIFY(browser.settleRestoration());QTRY_COMPARE(browser.activeView()->model()->rowCount(browser.activeView()->rootIndex()),2);
        browser.selectIds({files.filePath("First")});browser.bookmarkSelection();
        auto *store=FileBookmarks::instance();auto groups=store->property("userGroups").toList();QCOMPARE(groups.size(),1);
        const auto group=groups.first().toMap();QCOMPARE(group.value("name").toString(),QString::fromUtf16(u"\u6211\u7684\u6536\u85cf"));QVERIFY(!group.value("system").toBool());
        browser.selectIds({files.filePath("Second")});browser.bookmarkSelection();QCOMPARE(store->property("userGroups").toList().size(),1);
        int matches=0;for(const auto &item:store->rows()){const auto row=item.toMap();if(row.value("parent")==group.value("id"))++matches;}QCOMPARE(matches,2);
    }
    void sortingTiesUseNamesAtEveryHierarchyLevelInEveryMode(){
        FileModel model;QVERIFY(model.removeRows(0,model.rowCount()));const auto zulu=model.addFolder("Zulu"),alpha=model.addFolder("Alpha");
        const auto childZ=model.addFolder("Zulu child",zulu),childA=model.addFolder("Alpha child",zulu);
        FileBrowser browser(&model);browser.resize(1000,600);browser.show();QVERIFY(QTest::qWaitForWindowExposed(&browser));
        for(auto mode:{FileBrowser::Mode::Details,FileBrowser::Mode::Tree,FileBrowser::Mode::Tiles}){
            browser.setMode(mode);auto *view=browser.activeView();
            for(int column:{int(FileModel::Size),int(FileModel::Modified),int(FileModel::Sharing),int(FileModel::Name)})
                for(auto order:{Qt::AscendingOrder,Qt::DescendingOrder}){
                    browser.sort(FileModel::Name,order==Qt::AscendingOrder?Qt::DescendingOrder:Qt::AscendingOrder);
                    browser.sort(column,order);const auto root=view->rootIndex();
                    QCOMPARE(view->model()->index(0,0,root).data(FileModel::IdentityRole).toString(),order==Qt::AscendingOrder?alpha:zulu);
                    if(mode==FileBrowser::Mode::Tree){
                        QModelIndex parent;for(int row=0;row<view->model()->rowCount(root);++row){const auto index=view->model()->index(row,0,root);if(index.data(FileModel::IdentityRole)==zulu)parent=index;}
                        QVERIFY(parent.isValid());static_cast<QTreeView *>(view)->expand(parent);
                        QCOMPARE(view->model()->index(0,0,parent).data(FileModel::IdentityRole).toString(),order==Qt::AscendingOrder?childA:childZ);
                    }
                }
        }
    }
    void deepTreeHeaderUnderlayKeepsItsLeadingBranchBackgroundContinuous(){
        FileModel model;const auto parent=model.addFolder("Parent"),child=model.addFolder("Child",parent);QStringList ids;
        for(int i=0;i<80;++i)ids.append(model.addFolder(QString("Folder %1").arg(i),child));
        FileBrowser browser(&model);browser.setMode(FileBrowser::Mode::Tree);browser.resize(900,500);browser.show();QVERIFY(QTest::qWaitForWindowExposed(&browser));
        auto *tree=qobject_cast<QTreeView *>(browser.activeView());QVERIFY(tree);tree->expandAll();browser.selectIds(ids);
        auto *bar=tree->verticalScrollBar();QTRY_VERIFY(bar->maximum()>0);bar->setValue(bar->maximum()/2);
        const auto first=tree->indexAt(QPoint(tree->viewport()->width()/2,0));const auto row=tree->visualRect(first);bar->setValue(bar->value()+row.top()+row.height()/2);
        const auto image=tree->header()->viewport()->grab().toImage();const auto dpr=image.devicePixelRatio();const int y=qRound((tree->header()->viewport()->height()-3)*dpr);
        const auto leading=image.pixelColor(qRound(5*dpr),y),name=image.pixelColor(qRound(300*dpr),y);
        QVERIFY2(qAbs(leading.red()-name.red())+qAbs(leading.green()-name.green())+qAbs(leading.blue()-name.blue())<6,
            "The tree indentation/checkbox strip must not leave an opaque header rectangle");
        // selectIds may scroll to the endpoint during the grab; sample inside the range.
        bar->setValue(bar->maximum()/2);
        auto *mask=tree->findChild<QWidget *>("fileViewportFadeBottom");QVERIFY(mask&&mask->isVisible());
        const auto bottom=browser.grab().toImage();const auto scale=bottom.devicePixelRatio();
        const auto origin=mask->mapTo(&browser,QPoint());const auto a=bottom.pixelColor(qRound((origin.x()+tree->indentation())*scale),qRound((origin.y()+2)*scale)),b=bottom.pixelColor(qRound((origin.x()+300)*scale),qRound((origin.y()+2)*scale));
        QVERIFY2(qAbs(a.red()-b.red())+qAbs(a.green()-b.green())+qAbs(a.blue()-b.blue())<6,
            qPrintable(QString("Footer branch and name backgrounds differ: %1 / %2").arg(a.name(),b.name())));
    }
    void footerBackgroundClicksSelectProjectedRowsWithoutScrolling(){
        FileModel model;for(int i=0;i<80;++i)model.addFolder(QString("Folder %1").arg(i));
        for(auto mode:{FileBrowser::Mode::Details,FileBrowser::Mode::Tree,FileBrowser::Mode::Tiles}){
            FileBrowser browser(&model);browser.resize(1000,500);browser.setMode(mode);browser.show();QVERIFY(QTest::qWaitForWindowExposed(&browser));
            auto *view=browser.activeView();auto *bar=view->verticalScrollBar();QTRY_VERIFY(bar->maximum()>0);bar->setValue(bar->maximum()/2);
            auto *footer=browser.findChild<QWidget *>("browserFooter");QVERIFY(footer);QPoint point;QModelIndex target;
            for(int y=0;y<footer->height()&&!target.isValid();++y){
                const QPoint candidate(footer->width()/3,y);const auto projected=view->viewport()->mapFromGlobal(footer->mapToGlobal(candidate));
                const auto index=view->indexAt(projected);if(index.isValid()){target=index;point=candidate;}
            }
            QVERIFY2(target.isValid(),"Fixture must place a native row behind the footer background");
            const int scroll=bar->value();const auto name=target.data(FileModel::IdentityRole).toString();
            const auto projected=view->viewport()->mapFromGlobal(footer->mapToGlobal(point));
            QVERIFY(SelectionBand::clickProjected(view,target,projected,Qt::NoModifier));
            QCOMPARE(browser.selectedIds(),QStringList{name});view->selectionModel()->clearSelection();
            m_input.mouse(browser.windowHandle(),QEvent::MouseMove,view->viewport()->mapTo(&browser,view->viewport()->rect().center()));
            m_input.mouse(browser.windowHandle(),QEvent::MouseMove,footer->mapTo(&browser,point));
            QTRY_COMPARE(view->property("projectedHoverFileIdentity").toString(),name);QVERIFY(browser.selectedIds().isEmpty());
            auto *control=browser.findChild<QAbstractButton *>("segment-0");QVERIFY(control);
            m_input.mouse(browser.windowHandle(),QEvent::MouseMove,control->mapTo(&browser,control->rect().center()));
            QTRY_VERIFY(view->property("projectedHoverFileIdentity").toString().isEmpty());QVERIFY(browser.selectedIds().isEmpty());
            QWidget cover(&browser);cover.setGeometry(QRect(footer->mapTo(&browser,point)-QPoint(5,5),QSize(30,30)));cover.show();cover.raise();
            m_input.mouse(browser.windowHandle(),QEvent::MouseMove,footer->mapTo(&browser,point));QTRY_VERIFY(view->property("projectedHoverFileIdentity").toString().isEmpty());
            m_input.mouse(browser.windowHandle(),QEvent::MouseButtonPress,footer->mapTo(&browser,point),Qt::LeftButton,Qt::LeftButton);
            m_input.mouse(browser.windowHandle(),QEvent::MouseButtonRelease,footer->mapTo(&browser,point),Qt::LeftButton,{});QVERIFY(browser.selectedIds().isEmpty());
            cover.hide();m_input.mouse(browser.windowHandle(),QEvent::MouseMove,footer->mapTo(&browser,point));QTRY_COMPARE(view->property("projectedHoverFileIdentity").toString(),name);
            m_input.mouse(browser.windowHandle(),QEvent::MouseButtonPress,footer->mapTo(&browser,point),Qt::LeftButton,Qt::LeftButton);
            m_input.mouse(browser.windowHandle(),QEvent::MouseButtonRelease,footer->mapTo(&browser,point),Qt::LeftButton,{});
            QCOMPARE(browser.selectedIds(),QStringList{name});QCOMPARE(bar->value(),scroll);
            QVERIFY(view->viewport()->findChildren<QLineEdit *>().isEmpty());
        }
    }
    void creationUsesRealTemplatesAndNeverOverwritesOrEscapes(){
        QTemporaryDir files;const auto options=FileCreation::defaults();QCOMPARE(options.size(),2);
        QVERIFY(FileCreation::create(options[0],files.path(),"Folder").isEmpty());
        QVERIFY(FileCreation::create(options[1],files.path(),"Document.txt").isEmpty());
        QFile source(files.filePath("source.docx"));QVERIFY(source.open(QIODevice::WriteOnly));QCOMPARE(source.write("template-bytes"),qint64(14));source.close();
        FileCreation::Type type{"docx","DOCX",".docx",source.fileName()};
        QVERIFY(FileCreation::create(type,files.path(),"New.docx").isEmpty());
        QFile created(files.filePath("New.docx"));QVERIFY(created.open(QIODevice::ReadOnly));QCOMPARE(created.readAll(),QByteArray("template-bytes"));created.close();
        QVERIFY(!FileCreation::create(options[1],files.path(),"New.docx").isEmpty());
        QVERIFY(!FileCreation::create(options[1],files.path(),"../outside.txt").isEmpty());
        QSignalSpy completed(FileOperations::instance(),&FileOperations::finished);
        const auto job=FileOperations::instance()->create(options[1],files.path(),"Queued.txt");QVERIFY(job);
        QTRY_COMPARE(completed.count(),1);QCOMPARE(completed.first()[0].toULongLong(),job);QVERIFY(completed.first()[1].toBool());
        QVERIFY(QFileInfo::exists(files.filePath("Queued.txt")));
    }
    void fileChromeFadesStayInsideOriginalBandsAndRetireOnHide(){
        QTest::failOnWarning(QRegularExpression(".*parent must be in parent hierarchy.*"));
        FileModel model;QStringList ids;for(int i=0;i<80;++i)ids.append(model.addFolder(QString("Folder %1").arg(i)));
        for(auto mode:{FileBrowser::Mode::Details,FileBrowser::Mode::Tree,FileBrowser::Mode::Tiles}){
            FileBrowser browser(&model);browser.resize(800,450);browser.setMode(mode);browser.show();QVERIFY(QTest::qWaitForWindowExposed(&browser));
            auto *view=browser.activeView();auto *bar=view->verticalScrollBar();QTRY_VERIFY(bar->maximum()>0);
            browser.selectIds(ids);
            auto *footer=browser.findChild<QWidget *>("browserFooter");QVERIFY(footer);
            const auto footerGeometry=footer->geometry();
            bar->setValue(bar->maximum()/2);
            if(mode!=FileBrowser::Mode::Tiles){
                const auto first=mode==FileBrowser::Mode::Tree?qobject_cast<QTreeView *>(view)->indexAt(QPoint(view->viewport()->width()/2,0)):
                    view->model()->index(qobject_cast<QTableView *>(view)->rowAt(0),1,view->rootIndex());
                const auto row=view->visualRect(first);bar->setValue(bar->value()+row.center().y()-(mode==FileBrowser::Mode::Tree?qobject_cast<QTreeView *>(view)->header():qobject_cast<QTableView *>(view)->horizontalHeader())->height()+3);
            }
            auto *backdrop=view->findChild<QWidget *>("fileViewportFadeBottom",Qt::FindDirectChildrenOnly);
            QVERIFY(backdrop&&backdrop->isVisible());
            QVERIFY(backdrop->testAttribute(Qt::WA_TransparentForMouseEvents));
            QCOMPARE(footer->geometry(),footerGeometry);
            QCOMPARE(backdrop->y(),view->property("fileBodySlot").toRect().height());
            QCOMPARE(backdrop->mapToGlobal(backdrop->rect().bottomLeft()).y(),footer->mapToGlobal(footer->rect().bottomLeft()).y());
            QVERIFY(!view->viewport()->findChild<QWidget *>("fileScrollFadeTop"));QVERIFY(!view->viewport()->findChild<QWidget *>("fileScrollFadeBottom"));
            if(mode!=FileBrowser::Mode::Tiles){
                auto *header=mode==FileBrowser::Mode::Tree?qobject_cast<QTreeView *>(view)->header():qobject_cast<QTableView *>(view)->horizontalHeader();
                const auto image=browser.grab(QRect(header->viewport()->mapTo(&browser,QPoint()),header->viewport()->size())).toImage();const auto dpr=image.devicePixelRatio();
                const auto pixel=image.pixelColor(qRound(header->viewport()->width()*.3*dpr),qRound((header->viewport()->height()-3)*dpr));
                const int contrast=qAbs(pixel.red()-Theme::surface.red())+qAbs(pixel.green()-Theme::surface.green())+qAbs(pixel.blue()-Theme::surface.blue());
                // The two scanlines can straddle a native inter-row gap. Sample
                // the middle after centering a selected row on that scanline.
                const int midY=header->height()/2;
                const auto midIndex=view->indexAt(QPoint(header->width()/3,midY));QVERIFY(midIndex.isValid()&&view->selectionModel()->isSelected(midIndex));
                bar->setValue(bar->value()+view->visualRect(midIndex).center().y()-midY);
                const auto middleFrame=browser.grab(QRect(header->viewport()->mapTo(&browser,QPoint()),header->viewport()->size())).toImage();
                const auto middle=middleFrame.pixelColor(qRound(header->viewport()->width()*.3*dpr),qRound(midY*dpr));
                QVERIFY2(qAbs(middle.red()-Theme::surface.red())+qAbs(middle.green()-Theme::surface.green())+qAbs(middle.blue()-Theme::surface.blue())>5,
                    "The fade must use the original header height, not a narrow added edge strip");
                QVERIFY2(contrast>20,"Selected rows must actually show through the original header background");
            }
            const auto directory=qEnvironmentVariable("FRAME_CHROME_EVIDENCE_DIR");
            if(!directory.isEmpty()){QVERIFY(QDir().mkpath(directory));QVERIFY(browser.grab().save(QDir(directory).filePath(QString("chrome-%1.png").arg(int(mode)))));}
            browser.hide();QTRY_VERIFY(!backdrop->isVisible());
        }
    }
    void backgroundMenuOmitsItemCommandsAndCopiesCurrentDirectory(){
        QTemporaryDir files;QVERIFY(QDir(files.path()).mkdir("Selected"));
        FilesPage page(nullptr,nullptr,true);page.resize(1100,700);page.show();QVERIFY(QTest::qWaitForWindowExposed(&page));
        auto *browser=page.browser();QVERIFY(browser->navigate(files.path()));auto *view=browser->activeView();
        QTRY_COMPARE(view->model()->rowCount(view->rootIndex()),1);browser->selectIds({files.filePath("Selected")});bool inspected=false;
        auto *shell=page.findChild<FileShellCommands *>();QVERIFY(shell);shell->setContext(files.path(),{});QTRY_VERIFY_WITH_TIMEOUT(shell->ready()||shell->failed(),15000);
        MenuShowProbe probe;probe.owner=&page;probe.shown=[&](QMenu *menu){QMetaObject::invokeMethod(menu,[&,menu]{
            const auto close=qScopeGuard([menu]{menu->close();});
            QVERIFY(!menu->findChild<QMenu *>("archiveContextMenu"));QVERIFY(!menu->findChild<QAction *>("renameMenuSnapshot"));QVERIFY(!menu->findChild<QAction *>("bookmarkMenuSnapshot"));
            auto *copy=menu->findChild<QAction *>("copyPathsMenuSnapshot");QVERIFY(copy);QVERIFY(copy->isEnabled());copy->trigger();
            QCOMPARE(QApplication::clipboard()->text(),QDir::toNativeSeparators(files.path()));inspected=true;
        },Qt::QueuedConnection);};qApp->installEventFilter(&probe);
        browser->moreRequested(view->viewport()->mapToGlobal(QPoint(view->viewport()->width()/2,view->viewport()->height()-10)));QTRY_VERIFY_WITH_TIMEOUT(inspected,15000);
    }
    void backgroundPropertiesUsesCurrentDirectoryWithoutASelection(){
        QTemporaryDir files;QVERIFY(QDir(files.path()).mkdir("Child"));
        FilesPage page(nullptr,nullptr,true);page.resize(1100,700);page.show();QVERIFY(QTest::qWaitForWindowExposed(&page));
        auto *browser=page.browser();QVERIFY(browser->navigate(files.path()));auto *view=browser->activeView();
        QTRY_COMPARE(view->model()->rowCount(view->rootIndex()),1);QVERIFY(browser->selectedIds().isEmpty());bool inspected=false;
        auto *shell=page.findChild<FileShellCommands *>();QVERIFY(shell);shell->setContext(files.path(),{});QTRY_VERIFY_WITH_TIMEOUT(shell->ready()||shell->failed(),15000);
        QMetaObject::invokeMethod(&page,[&]{
            auto *menu=qobject_cast<QMenu *>(QApplication::activePopupWidget());QVERIFY(menu);
            auto *properties=menu->findChild<QAction *>("propertiesMenuSnapshot");QVERIFY(properties);QVERIFY(properties->isEnabled());
            menu->close();properties->trigger();inspected=true;
        },Qt::QueuedConnection);
        browser->moreRequested(view->viewport()->mapToGlobal(QPoint(view->viewport()->width()/2,view->viewport()->height()-10)));QVERIFY(inspected);
        auto *properties=dynamic_cast<FilePropertiesPage *>(page.findChild<QWidget *>("filePropertiesPage"));QVERIFY(properties);
        auto *name=properties->findChild<SelectableLabel *>("propertiesName");QVERIFY(name);
        QCOMPARE(name->property("selectionName").toString(),QFileInfo(files.path()).fileName());
        QTRY_VERIFY(properties->property("statisticsComplete").toBool());
        QCOMPARE(properties->findChild<SelectableLabel *>("propertiesFolders")->text(),QString("1"));
    }
    void treeCreationMenuTargetsTheSelectedSiblingDirectory(){
        QTemporaryDir files;QVERIFY(QDir(files.path()).mkpath("Parent/Child"));
        FilesPage page(nullptr,nullptr,true);page.resize(1100,700);page.show();QVERIFY(QTest::qWaitForWindowExposed(&page));
        auto *browser=page.browser();QVERIFY(browser->navigate(files.filePath("Parent")));browser->setMode(FileBrowser::Mode::Tree);
        QTRY_VERIFY(browser->settleRestoration());QTRY_COMPARE(browser->activeView()->model()->rowCount(browser->activeView()->rootIndex()),1);
        browser->selectIds({files.filePath("Parent/Child")});bool inspected=false;
        auto *shell=page.findChild<FileShellCommands *>();QVERIFY(shell);shell->setContext(files.filePath("Parent"),{});QTRY_VERIFY_WITH_TIMEOUT(shell->ready()||shell->failed(),15000);
        MenuShowProbe probe;probe.owner=&page;probe.shown=[&](QMenu *menu){QMetaObject::invokeMethod(menu,[&,menu]{
            const auto close=qScopeGuard([menu]{menu->close();});
            auto *create=menu->findChild<QMenu *>("fileNewMenu");QVERIFY(create);
            QVERIFY(create->menuAction()->isEnabled());
            QCOMPARE(create->title(),QString::fromUtf16(u"\u65b0\u5efa\u5230\u540c\u7ea7"));QVERIFY(!create->menuAction()->icon().isNull());
            QVERIFY(menu->toolTipsVisible());
            QVERIFY(create->title().contains(QString::fromUtf16(u"\u540c\u7ea7")));
            QVERIFY(create->menuAction()->toolTip().contains(QDir::toNativeSeparators(files.filePath("Parent"))));
            auto *folder=create->findChild<QAction *>("createType-folder");QVERIFY(folder);
            QVERIFY(create->findChild<QAction *>("createType-txt"));
            menu->close();folder->trigger();inspected=true;
        },Qt::QueuedConnection);};qApp->installEventFilter(&probe);
        browser->moreRequested(page.mapToGlobal(QPoint(100,150)));QTRY_VERIFY_WITH_TIMEOUT(inspected,15000);
        auto *dialog=page.findChild<AppDialog *>("sharedDialogOverlay");QVERIFY(dialog);
        dialog->editor()->setText("Sibling");dialog->accept();
        QTRY_VERIFY(QFileInfo(files.filePath("Parent/Sibling")).isDir());
        QVERIFY(!QFileInfo::exists(files.filePath("Parent/Child/Sibling")));
    }
    void sharedProgressPainterPreservesNormalAndWarningColors(){
        const bool previous=Theme::dark;const auto restore=qScopeGuard([&]{Theme::setDark(previous);});
        for(bool dark:{false,true})for(bool warning:{false,true})for(bool selected:{false,true}){
            Theme::setDark(dark);QImage image(160,24,QImage::Format_ARGB32_Premultiplied);image.fill(Qt::transparent);
            {QPainter painter(&image);TaskProgress::paint(painter,QRectF(image.rect()),50,100,warning,selected);}
            const auto base=warning?Theme::dangerColor():Theme::accent;
            const auto early=image.pixelColor(20,12),late=image.pixelColor(65,12);
            QVERIFY(qGray(early.rgb())>=qGray(base.rgb()));
            QVERIFY(qGray(late.rgb())>qGray(early.rgb()));
            QVERIFY(qGray(late.rgb())<qGray(base.lighter(155).rgb()));
            QCOMPARE(image.pixelColor(130,12).rgba(),(selected?Theme::progressTrackColor().darker(dark?130:110):Theme::progressTrackColor()).rgba());
        }
    }
    void computerVolumesExposeCachedSystemCapacityWithoutDecoratingFolders(){
        LocalFiles model;
        const int totalRole=model.roleNames().key("volumeTotalBytes",-1);
        const int availableRole=model.roleNames().key("volumeAvailableBytes",-1);
        QVERIFY2(totalRole>=Qt::UserRole&&availableRole>=Qt::UserRole,"System volume capacity roles are missing");
        const auto storage=QStorageInfo::root();QTRY_VERIFY_WITH_TIMEOUT(model.isDirectoryLoaded(QString()),10000);
        QTRY_VERIFY(model.index(storage.rootPath()).isValid());const auto root=model.index(storage.rootPath());
        model.reloadDirectory(QString());
        QTRY_VERIFY(root.data(totalRole).toLongLong()>0);
        QCOMPARE(root.data(totalRole).toLongLong(),storage.bytesTotal());
        QVERIFY(root.data(availableRole).toLongLong()>=0);
        QVERIFY(root.data(availableRole).toLongLong()<=root.data(totalRole).toLongLong());
        QTemporaryDir directory;model.setRootPath(directory.path());QTRY_VERIFY_WITH_TIMEOUT(model.isDirectoryLoaded(directory.path()),10000);
        const auto ordinary=model.index(directory.path());QVERIFY(ordinary.isValid());QVERIFY(!ordinary.data(totalRole).isValid());
    }
    void computerCapacityPaintsInBothRowViewsAndSurvivesSnapshots(){
        const auto path=QDir::cleanPath(QStorageInfo::root().rootPath());
        for(auto mode:{FileBrowser::Mode::Details,FileBrowser::Mode::Tree}){
            FileBrowser browser;browser.resize(1100,650);browser.setMode(mode);browser.show();
            QVERIFY(QTest::qWaitForWindowExposed(&browser));auto *view=browser.activeView();
            const auto volume=[&]{
                for(int row=0;row<view->model()->rowCount(view->rootIndex());++row){
                    const auto index=view->model()->index(row,0,view->rootIndex());
                    if(QDir::cleanPath(index.data(FileModel::PathRole).toString()).compare(path,Qt::CaseInsensitive)==0)return index;
                }return QModelIndex();
            };
            QTRY_VERIFY(volume().isValid());QTRY_VERIFY(volume().data(FileModel::VolumeTotalRole).toLongLong()>0);
            QVERIFY(view->property("fileComputerRoot").toBool());
            const auto total=volume().data(FileModel::VolumeTotalRole);
            auto *local=browser.findChild<LocalFiles *>();QVERIFY(local);
            const auto rows=LocalFileSnapshot::capture(local,QString(),{});
            QVERIFY(rows);LocalFileSnapshot snapshot(rows,local,nullptr);
            QCOMPARE(snapshot.indexForPath(volume().data(FileModel::PathRole).toString()).data(FileModel::VolumeTotalRole),total);
            const auto directory=qEnvironmentVariable("FRAME_VOLUME_EVIDENCE_DIR");
            if(!directory.isEmpty()){
                QVERIFY(QDir().mkpath(directory));QVERIFY(browser.grab().save(QDir(directory).filePath(mode==FileBrowser::Mode::Details?"volume-list.png":"volume-tree.png")));
            }
        }
    }
    void selectedFolderDoubleClickNeverOpensRename(){
        QTemporaryDir files;QVERIFY(QDir(files.path()).mkdir("Child"));
        for(auto mode:{FileBrowser::Mode::Details,FileBrowser::Mode::Tree,FileBrowser::Mode::Tiles}){
            FileBrowser browser;browser.setMode(mode);browser.resize(1000,650);browser.show();
            QVERIFY(QTest::qWaitForWindowExposed(&browser));QVERIFY(browser.navigate(files.path()));
            QTRY_VERIFY(browser.settleRestoration());auto *view=browser.activeView();QTRY_COMPARE(view->model()->rowCount(view->rootIndex()),1);
            const auto index=view->model()->index(0,0,view->rootIndex());
            const auto name=FileDelegate::nameTextRect(view,index);const QPoint point(name.left()+3,name.center().y());
            const auto send=[&](QEvent::Type type,Qt::MouseButtons buttons){
                m_input.mouse(browser.windowHandle(),type,view->viewport()->mapTo(&browser,point),Qt::LeftButton,buttons);
            };
            send(QEvent::MouseButtonPress,Qt::LeftButton);send(QEvent::MouseButtonRelease,{});
            QTest::qWait(QApplication::doubleClickInterval()+40);
            send(QEvent::MouseButtonPress,Qt::LeftButton);send(QEvent::MouseButtonRelease,{});
            QVERIFY2(!view->viewport()->findChild<QLineEdit *>(),"The first release of a possible double click must not start editing");
            QVERIFY(!view->viewport()->findChild<WrappedTextInput *>());
            QMouseEvent twice(QEvent::MouseButtonDblClick,QPointF(point),QPointF(view->viewport()->mapToGlobal(point)),Qt::LeftButton,Qt::LeftButton,Qt::NoModifier);
            QMouseEvent release(QEvent::MouseButtonRelease,QPointF(point),QPointF(view->viewport()->mapToGlobal(point)),Qt::LeftButton,Qt::NoButton,Qt::NoModifier);
            QApplication::sendEvent(view->viewport(),&twice);QApplication::sendEvent(view->viewport(),&release);
            QTRY_COMPARE(browser.directory(),files.filePath("Child"));
            QTest::qWait(QApplication::doubleClickInterval()+40);
            QVERIFY(!view->viewport()->findChild<QLineEdit *>());QVERIFY(!view->viewport()->findChild<WrappedTextInput *>());
        }
    }
    void auxiliaryMouseButtonsUseBrowserHistoryOnce(){
        QTemporaryDir files;QVERIFY(QDir(files.path()).mkpath("Parent/Child"));
        for(auto mode:{FileBrowser::Mode::Details,FileBrowser::Mode::Tree,FileBrowser::Mode::Tiles}){
            FileBrowser browser;browser.setMode(mode);browser.resize(1000,650);browser.show();
            QVERIFY(QTest::qWaitForWindowExposed(&browser));QVERIFY(browser.navigate(files.path()));
            QVERIFY(browser.navigate(files.filePath("Parent")));QVERIFY(browser.navigate(files.filePath("Parent/Child")));
            const auto click=[&](Qt::MouseButton button){
                auto *viewport=browser.activeView()->viewport();const QPoint point(20,20);
                for(auto type:{QEvent::MouseButtonPress,QEvent::MouseButtonRelease}){
                    QMouseEvent event(type,QPointF(point),QPointF(viewport->mapToGlobal(point)),button,
                                      type==QEvent::MouseButtonPress?Qt::MouseButtons(button):Qt::MouseButtons(),Qt::NoModifier);
                    QApplication::sendEvent(viewport,&event);
                }
            };
            click(Qt::BackButton);QCOMPARE(browser.directory(),files.filePath("Parent"));
            click(Qt::BackButton);QCOMPARE(browser.directory(),files.path());
            click(Qt::ForwardButton);QCOMPARE(browser.directory(),files.filePath("Parent"));
            click(Qt::ForwardButton);QCOMPARE(browser.directory(),files.filePath("Parent/Child"));
            click(Qt::ForwardButton);QCOMPARE(browser.directory(),files.filePath("Parent/Child"));
        }
    }
    void treeIndentationDropResolvesAncestorsForPreviewAndCommit(){
        for(bool rtl:{false,true})for(int zoom:{80,160}){
            FileModel model;const auto outer=model.addFolder("Outer"),middle=model.addFolder("Middle",outer),
                inner=model.addFolder("Inner",middle),dragged=model.addFolder("Dragged",inner);
            FileBrowser browser(&model);browser.setMode(FileBrowser::Mode::Tree);browser.resize(1100,700);
            browser.setLayoutDirection(rtl?Qt::RightToLeft:Qt::LeftToRight);browser.show();QVERIFY(QTest::qWaitForWindowExposed(&browser));
            auto *tree=static_cast<FileTree *>(browser.activeView());tree->setZoom(zoom);
            const auto find=[&](const QString &id){
                std::function<QModelIndex(QModelIndex)> visit=[&](QModelIndex parent)->QModelIndex{
                    for(int row=0;row<tree->model()->rowCount(parent);++row){const auto i=tree->model()->index(row,0,parent);
                        if(i.data(FileModel::IdentityRole).toString()==id)return i;const auto child=visit(i);if(child.isValid())return child;}
                    return {};
                };return visit({});
            };
            for(const auto &id:{outer,middle,inner})tree->setExpanded(find(id),true);
            tree->doItemsLayout();const auto item=find(dragged),name=item.siblingAtColumn(FileModel::Name);
            auto internal=std::unique_ptr<QMimeData>(tree->model()->mimeData({name}));
            const auto *mime=internal.get();
            const auto cell=tree->visualRect(name);
            for(int steps:{2,3}){
                const QPoint point(rtl?cell.right()+1+(steps-1)*tree->indentation():cell.left()-1-(steps-1)*tree->indentation(),cell.center().y());
                QDragEnterEvent enter(point,Qt::MoveAction,mime,Qt::LeftButton,Qt::NoModifier);QApplication::sendEvent(tree->viewport(),&enter);
                QDragMoveEvent move(point,Qt::MoveAction,mime,Qt::LeftButton,Qt::NoModifier);QApplication::sendEvent(tree->viewport(),&move);
                QVERIFY(move.isAccepted());
                QVERIFY(enter.isAccepted());const auto target=steps==2?find(middle):find(outer);
                QRect expected=tree->visualRect(target.siblingAtColumn(FileModel::Name));expected.setBottom(tree->visualRect(name).bottom());expected.setLeft(0);expected.setWidth(tree->viewport()->width());
                QCOMPARE(SelectionBand::dropTargetRect(tree),expected);
                QDragLeaveEvent leave;QApplication::sendEvent(tree->viewport(),&leave);
            }
            const QPoint point(rtl?cell.right()+1+tree->indentation():cell.left()-1-tree->indentation(),cell.center().y());
            QDragEnterEvent enter(point,Qt::MoveAction,mime,Qt::LeftButton,Qt::NoModifier);QApplication::sendEvent(tree->viewport(),&enter);
            QDropEvent drop(QPointF(point),Qt::MoveAction,mime,Qt::LeftButton,Qt::NoModifier);QApplication::sendEvent(tree->viewport(),&drop);
            QVERIFY(drop.isAccepted());QCOMPARE(model.entry(model.rowForId(dragged)).parentId,middle);
        }
    }
    void externalTreeOutdentUsesTheSameCommittedDirectory(){
        for(bool rtl:{false,true})for(int zoom:{80,160}){
            QTemporaryDir files;QDir root(files.path());QVERIFY(root.mkpath("View/Outer/Middle/Inner/Child"));
            QFile source(root.filePath("external.txt"));QVERIFY(source.open(QIODevice::WriteOnly));source.write("data");source.close();
            FileBrowser browser;browser.setMode(FileBrowser::Mode::Tree);browser.resize(1100,700);
            browser.setLayoutDirection(rtl?Qt::RightToLeft:Qt::LeftToRight);browser.show();QVERIFY(QTest::qWaitForWindowExposed(&browser));
            QVERIFY(browser.navigate(root.filePath("View")));auto *tree=static_cast<FileTree *>(browser.activeView());tree->setZoom(zoom);
            const auto find=[&](const QString &path){
                std::function<QModelIndex(QModelIndex)> visit=[&](QModelIndex parent)->QModelIndex{
                    for(int row=0;row<tree->model()->rowCount(parent);++row){const auto i=tree->model()->index(row,0,parent);
                        if(i.data(FileModel::IdentityRole).toString()==path)return i;const auto child=visit(i);if(child.isValid())return child;}
                    return {};
                };return visit(tree->rootIndex());
            };
            for(const auto &path:{"View/Outer","View/Outer/Middle","View/Outer/Middle/Inner"}){
                QTRY_VERIFY(find(root.filePath(path)).isValid());tree->setExpanded(find(root.filePath(path)),true);
            }
            const auto path=root.filePath("View/Outer/Middle/Inner/Child");QTRY_VERIFY(find(path).isValid());tree->doItemsLayout();
            QMimeData mime;mime.setUrls({QUrl::fromLocalFile(source.fileName())});
            tree->header()->setStretchLastSection(false);
            for(int column=0;column<tree->header()->count();++column)if(!tree->isColumnHidden(column))tree->setColumnWidth(column,120);
            tree->doItemsLayout();
            const auto cell=tree->visualRect(find(path));
            for(int steps:{1,2,3,20}){
                const QPoint point(rtl?cell.right()+1+(steps-1)*tree->indentation():cell.left()-1-(steps-1)*tree->indentation(),cell.center().y());
                // Keep the actual pointer in the viewport; large distances clamp to the browser root.
                const QPoint inside(qBound(0,point.x(),tree->viewport()->width()-1),point.y());
                QDragEnterEvent enter(inside,Qt::CopyAction,&mime,Qt::LeftButton,Qt::ControlModifier);QApplication::sendEvent(tree->viewport(),&enter);
                QDragMoveEvent move(inside,Qt::CopyAction,&mime,Qt::LeftButton,Qt::ControlModifier);QApplication::sendEvent(tree->viewport(),&move);
                QVERIFY(move.isAccepted());
                QVERIFY(enter.isAccepted());const QStringList targets{"View/Outer/Middle/Inner","View/Outer/Middle","View/Outer"};
                const auto target=steps<=targets.size()?find(root.filePath(targets.at(steps-1))):tree->rootIndex();
                QRect expected=target==tree->rootIndex()?tree->viewport()->rect().adjusted(3,3,-3,-3):tree->visualRect(target);
                if(target!=tree->rootIndex())expected.setBottom(cell.bottom());
                if(target!=tree->rootIndex()){expected.setLeft(0);expected.setWidth(tree->viewport()->width());}
                QCOMPARE(SelectionBand::dropTargetRect(tree),expected);
                QDragLeaveEvent leave;QApplication::sendEvent(tree->viewport(),&leave);
            }
            const QPoint point(rtl?cell.right()+1:cell.left()-1,cell.center().y());
            QDragEnterEvent enter(point,Qt::CopyAction,&mime,Qt::LeftButton,Qt::ControlModifier);QApplication::sendEvent(tree->viewport(),&enter);
            QDropEvent drop(QPointF(point),Qt::CopyAction,&mime,Qt::LeftButton,Qt::ControlModifier);QApplication::sendEvent(tree->viewport(),&drop);
            QVERIFY(drop.isAccepted());QTRY_VERIFY(QFileInfo::exists(root.filePath("View/Outer/Middle/Inner/external.txt")));
            QFile inwardSource(root.filePath("inward.txt"));QVERIFY(inwardSource.open(QIODevice::WriteOnly));inwardSource.close();
            QMimeData inwardMime;inwardMime.setUrls({QUrl::fromLocalFile(inwardSource.fileName())});
            verifyTreeInwardDrop(tree,find(root.filePath("View/Outer/Middle/Inner")),inwardMime,
                                 root.filePath("View/Outer/Middle/Inner/inward.txt"));
            QVERIFY(QFileInfo::exists(source.fileName()));
        }
    }
    void emptyMetadataHasNoPhantomDragPadding(){
        for(bool tree:{false,true})for(int zoom:{80,100,160}){
            QStandardItemModel model(2,4);model.setProperty("fileNameColumn",0);
            const int kinds[]={FileModel::Name,FileModel::Size,-1,FileModel::Modified};
            for(int column=0;column<4;++column){
                model.setHeaderData(column,Qt::Horizontal,kinds[column],FileModel::ColumnKindRole);
                model.setHeaderData(column,Qt::Horizontal,QString("Column %1").arg(column));
                for(int row=0;row<2;++row){
                    model.setData(model.index(row,column),kinds[column],FileModel::ColumnKindRole);
                    model.setData(model.index(row,column),QString("row-%1").arg(row),FileModel::IdentityRole);
                }
            }
            model.setData(model.index(0,0),"Folder");model.setData(model.index(1,0),"File");
            std::unique_ptr<QAbstractItemView> view(tree?static_cast<QAbstractItemView *>(new FileTree(&model)):
                                                       static_cast<QAbstractItemView *>(new FileTable(&model)));
            if(tree)static_cast<FileTree *>(view.get())->setZoom(zoom);else static_cast<FileTable *>(view.get())->setZoom(zoom);
            view->resize(1100,650);view->show();QVERIFY(QTest::qWaitForWindowExposed(view.get()));
            m_input.activate(view->windowHandle());view->doItemsLayout();
            for(int column=1;column<4;++column){
                const auto index=view->model()->index(0,column);QVERIFY(index.data().toString().isEmpty());
                const auto cell=view->visualRect(index);const QPoint point(cell.left()+Theme::dp(10*zoom/100.)+Theme::dp(2),cell.center().y());
                QVERIFY2(!FileDelegate::contentHit(view.get(),point),"Empty text cannot gain a drag target from text padding, in any metadata column");
                mouse(view.get(),QEvent::MouseMove,point+QPoint(1,0));mouse(view.get(),QEvent::MouseMove,point);
                QCOMPARE(view->viewport()->cursor().shape(),Qt::ArrowCursor);
                mouse(view.get(),QEvent::MouseButtonPress,point,Qt::LeftButton,Qt::LeftButton);
                mouse(view.get(),QEvent::MouseMove,point+QPoint(25,25),Qt::NoButton,Qt::LeftButton);
                QVERIFY(view->viewport()->findChild<QWidget *>("sharedSelectionBand"));
                const auto name=FileDelegate::nameTextRect(view.get(),view->model()->index(0,0));
                const QPoint onText(name.left()+Theme::dp(2),name.center().y());
                QVERIFY(FileDelegate::contentHit(view.get(),onText));
                mouse(view.get(),QEvent::MouseMove,onText,Qt::NoButton,Qt::LeftButton);
                QCOMPARE(view->viewport()->cursor().shape(),Qt::ArrowCursor);
                mouse(view.get(),QEvent::MouseButtonRelease,onText,Qt::LeftButton);
                QVERIFY(!view->viewport()->findChild<QWidget *>("sharedSelectionBand"));
                model.setData(model.index(0,column),"   ");
                QVERIFY(!FileDelegate::contentHit(view.get(),point));
                model.setData(model.index(0,column),"64 KiB");
                QVERIFY(FileDelegate::contentHit(view.get(),point));
                mouse(view.get(),QEvent::MouseMove,point);QCOMPARE(view->viewport()->cursor().shape(),Qt::OpenHandCursor);
                QEvent leave(QEvent::Leave);QApplication::sendEvent(view->viewport(),&leave);
                QCOMPARE(view->viewport()->cursor().shape(),Qt::ArrowCursor);
            }
        }
    }
};
#include "helpers/widget_test_entry.h"
FRAME_WIDGET_TEST_MAIN(FileHitTests)
#include "file_hit_test.moc"
