#include "ui/controls/file_browser.h"
#include "ui/controls/file_tree.h"
#include "ui/controls/file_tiles.h"
#include "ui/controls/tile_thumbnails.h"
#include "helpers/thumbnail_memory_evidence.h"
#include "helpers/native_duplicate_confirmation.h"
#include "ui/controls/file_table.h"
#include "ui/controls/path_bar.h"
#include "ui/controls/selection_band.h"
#include "ui/controls/scale_slider.h"
#include "ui/controls/segmented_control.h"
#include "ui/controls/check_box.h"
#include "ui/controls/action_button.h"
#include "ui/pages/component_library_page.h"
#include "ui/pages/files_page.h"
#include "ui/pages/file_properties_page.h"
#include "ui/windows/child_window_host.h"
#include "runtime/file_statistics.h"
#include "runtime/file_bookmarks.h"
#include "runtime/file_shell_commands.h"
#include "runtime/runtime_paths.h"
#include "ui/controls/file_bookmarks_menu.h"
#include "ui/controls/menu_list.h"
#include "ui/controls/app_menu.h"
#include "helpers/menu_show_probe.h"
#include "ui/controls/surface.h"
#include <QMenu>
#include <QScrollArea>
#include <QWheelEvent>
#include <QHeaderView>
#include <QHelpEvent>
#include <QLabel>
#include <QRubberBand>
#include "ui/controls/scroll_style.h"
#include "ui/controls/text_input.h"
#include "ui/controls/wrapped_text_input.h"
#include "ui/models/file_hierarchy.h"
#include "ui/models/local_files.h"
#include "ui/delegates/file_delegate.h"
#include "ui/windows/template_window.h"
#include "runtime/file_operations.h"
#include "runtime/file_locations.h"
#include "runtime/process_stats_backend.h"
#include "ui/theme/theme.h"
#include "ui/theme/theme_appearance.h"
#include "ui/theme/pixel_paint.h"
#include <QPainter>
#include <QTextBlock>
#include <QTextLayout>
#include <QJsonObject>
#include <qpa/qplatformdrag.h>
#include "imported/runtime_smoke_input.h"
#include <QAbstractItemModelTester>
#include <QAbstractButton>
#include <QApplication>
#include <QScopeGuard>
#include <QClipboard>
#include "ui/controls/app_dialog.h"
#include <QDir>
#include <QDropEvent>
#include <QDragEnterEvent>
#include <QDragMoveEvent>
#include "ui/controls/selectable_label.h"
#include <QElapsedTimer>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QMimeData>
#include <QScrollBar>
#include <QSignalSpy>
#include <QStandardItemModel>
#include <QTemporaryDir>
#include <QtTest>
#include "helpers/directory_failure_presentation.h"
#include <filesystem>
#ifdef Q_OS_WIN
#include <windows.h>
#endif
#include "helpers/system_properties_ui_probe.h"
#include "helpers/system_properties_dbus_probe.h"
#include "helpers/property_first_frame_probe.h"
#include "helpers/rename_arrow_probe.h"

class FileBrowserTests final : public QObject {
  Q_OBJECT
  RuntimeSmokeInput m_input{false};
  static QWidget *nameEditor(QWidget *viewport){
    if(auto *wrapped=viewport->findChild<WrappedTextInput *>())return wrapped;
    return viewport->findChild<QLineEdit *>();
  }
  static void setNameEditorText(QWidget *editor,const QString &value){
    if(auto *wrapped=qobject_cast<WrappedTextInput *>(editor))wrapped->setPlainText(value);
    else qobject_cast<QLineEdit *>(editor)->setText(value);
  }
  static void createFile(const QString &path, const QByteArray &bytes = "fixture") {
    QFile file(path); QVERIFY(file.open(QIODevice::WriteOnly)); QCOMPARE(file.write(bytes), bytes.size());
  }
  void click(QWidget *widget, QPoint local, Qt::KeyboardModifiers modifiers = {}) {
    auto *window = widget->window(); m_input.activate(window->windowHandle());
    const auto point = widget->mapTo(window, local);
    m_input.mouse(window->windowHandle(), QEvent::MouseMove, point);
    m_input.mouse(window->windowHandle(), QEvent::MouseButtonPress, point, Qt::LeftButton, Qt::LeftButton, modifiers);
    m_input.mouse(window->windowHandle(), QEvent::MouseButtonRelease, point, Qt::LeftButton, {}, modifiers);
  }
  static bool dragAt(QWidget *widget, const QMimeData *data, QPoint local, bool drop = false, Qt::KeyboardModifiers modifiers = {}) {
    auto *window=widget->window()->windowHandle();
    const auto point=QHighDpi::toNativeLocalPosition(widget->mapTo(widget->window(),local),window);
    const Qt::DropActions actions = modifiers.testFlag(Qt::ControlModifier) ? Qt::CopyAction : Qt::MoveAction;
    if(drop) return QWindowSystemInterface::handleDrop(window,data,point,actions,Qt::LeftButton,modifiers).isAccepted();
    return QWindowSystemInterface::handleDrag(window,data,point,actions,Qt::LeftButton,modifiers).isAccepted();
  }
private slots:
  void propertyFirstFrameUsesConfirmedSelectionType(){PropertyFirstFrameProbe::run();}
  void systemPropertiesButtonShowsNativeSheet(){SystemPropertiesUiProbe::run();}
  void systemPropertiesUsesFileManagerInterface(){SystemPropertiesDbusProbe::run();}
  void bookmarksPersistDeduplicateAndRecycleVisibleCommands(){
    QTemporaryDir preferences;const auto organization=QCoreApplication::organizationName(),application=QCoreApplication::applicationName();const auto format=QSettings::defaultFormat();
    QCoreApplication::setOrganizationName("CRoundedFrameTests");QCoreApplication::setApplicationName("Bookmarks");
    QSettings::setDefaultFormat(QSettings::IniFormat);QSettings::setPath(QSettings::IniFormat,QSettings::UserScope,preferences.path());
    const auto restoreEnvironment=qScopeGuard([&]{QSettings::setDefaultFormat(format);QCoreApplication::setOrganizationName(organization);QCoreApplication::setApplicationName(application);});
    const auto oldRoot=RuntimePaths::applicationRoot();QTemporaryDir isolated;
    const auto restore=qScopeGuard([&]{RuntimePaths::initialize(oldRoot,false);});QVERIFY(RuntimePaths::initialize(isolated.path(),false));
    QTemporaryDir temporary;QDir root(temporary.path());QVERIFY(root.mkpath("folder"));createFile(root.filePath("one.txt"));
    FileBookmarks store;QVERIFY(store.add({{root.filePath("folder"),"folder",true},{root.filePath("one.txt"),"one.txt",false}}));
    QVERIFY(store.add({{root.filePath("folder"),"folder",true}}));QCOMPARE(FileBookmarks().entries().size(),2);
    FileBrowser browser;browser.resize(1000,650);browser.show();QVERIFY(QTest::qWaitForWindowExposed(&browser));QVERIFY(browser.navigate(root.path()));
    auto *star=browser.findChild<QAbstractButton *>("browserBookmarksButton");QVERIFY(star);
    auto *navigation=star->parentWidget()->layout();QVERIFY(navigation);
    if(navigation->indexOf(star)<0){QVERIFY(navigation->itemAt(0));navigation=navigation->itemAt(0)->layout();QVERIFY(navigation);}
    QVERIFY(navigation->indexOf(star)>0);auto *refresh=navigation->itemAt(navigation->indexOf(star)-1)->widget();QVERIFY(refresh);QVERIFY(refresh->x()<star->x());
    QCOMPARE(refresh->nextInFocusChain(),star);
    QVERIFY(star->text().isEmpty());QVERIFY(!star->toolTip().isEmpty());
    QSignalSpy activated(&browser,&FileBrowser::fileActivated);QElapsedTimer coldMenu;coldMenu.start();star->click();
    auto *menu=dynamic_cast<AppMenu *>(browser.findChild<QMenu *>("fileBookmarksMenu"));QVERIFY(menu);auto *view=dynamic_cast<MenuList *>(menu->findChild<QListView *>());QVERIFY(view);QCOMPARE(view->model()->rowCount(),store.rows().size());
    const auto bookmarkIndex=[](QAbstractItemModel *model,const QString &path){
      for(int row=0;row<model->rowCount();++row){const auto index=model->index(row,0);if(index.data(Qt::UserRole).toMap().value("path").toString().compare(path,Qt::CaseInsensitive)==0)return index;}return QModelIndex();
    };
    const auto opened=coldMenu.elapsed();QVERIFY(!menu->grab().isNull());qInfo("bookmarks cold-open-ms=%lld first-render-ms=%lld",static_cast<long long>(opened),static_cast<long long>(coldMenu.elapsed()));
    const auto fileIndex=bookmarkIndex(view->model(),root.filePath("one.txt"));QVERIFY(fileIndex.isValid());view->scrollTo(fileIndex);QTest::mouseClick(view->viewport(),Qt::LeftButton,Qt::NoModifier,view->visualRect(fileIndex).center());QTRY_COMPARE(activated.count(),1);
    QCoreApplication::sendPostedEvents(nullptr,QEvent::DeferredDelete);
    star->click();menu=dynamic_cast<AppMenu *>(browser.findChild<QMenu *>("fileBookmarksMenu"));QVERIFY(menu);view=dynamic_cast<MenuList *>(menu->findChild<QListView *>());QVERIFY(view);
    const auto folderIndex=bookmarkIndex(view->model(),root.filePath("folder"));QVERIFY(folderIndex.isValid());view->scrollTo(folderIndex);QTest::mouseClick(view->viewport(),Qt::LeftButton,Qt::NoModifier,view->visualRect(folderIndex).center());
    QTRY_COMPARE(browser.directory().toCaseFolded(),root.filePath("folder").toCaseFolded());QVERIFY(browser.navigate(root.path()));
    QCoreApplication::sendPostedEvents(nullptr,QEvent::DeferredDelete);
    QList<FileBookmarks::Entry> many;for(int i=0;i<1000;++i)many.append({root.filePath(QString::number(i)),QString::number(i),false});
    QVERIFY(FileBookmarks::instance()->add(many));
    star->click();menu=dynamic_cast<AppMenu *>(browser.findChild<QMenu *>("fileBookmarksMenu"));QVERIFY(menu);view=dynamic_cast<MenuList *>(menu->findChild<QListView *>());QVERIFY(view);QCOMPARE(view->model()->rowCount(),FileBookmarks::instance()->rows().size());
    const auto removing=bookmarkIndex(view->model(),root.filePath("folder"));QVERIFY(removing.isValid());view->scrollTo(removing);
    const auto hoverRow=[](MenuList *list,const QModelIndex &index){const auto point=list->visualRect(index).intersected(list->viewport()->rect()).center();QMouseEvent move(QEvent::MouseMove,point,list->viewport()->mapToGlobal(point),Qt::NoButton,Qt::NoButton,Qt::NoModifier);QApplication::sendEvent(list->viewport(),&move);};
    hoverRow(view,removing);
    QAbstractButton *remove=nullptr;QTRY_VERIFY((remove=menu->findChild<QAbstractButton *>("removeBookmark"))&&remove->isVisible());remove->click();
    auto *confirmation=dynamic_cast<ActionButton *>(remove);QVERIFY(confirmation&&confirmation->confirmationArmed());QVERIFY(!browser.findChild<AppDialog *>("sharedDialogOverlay"));QCOMPARE(FileBookmarks::instance()->entries().size(),1002);
    confirmation->click();QTRY_COMPARE(FileBookmarks::instance()->entries().size(),1001);QVERIFY(QFileInfo(root.filePath("folder")).isDir());
    QCoreApplication::sendPostedEvents(nullptr,QEvent::DeferredDelete);
    QVERIFY(menu->isVisible());view=dynamic_cast<MenuList *>(menu->findChild<QListView *>());QVERIFY(view);
    view->scrollToBottom();QCoreApplication::processEvents();
    hoverRow(view,view->model()->index(view->model()->rowCount()-1,0));
    QCoreApplication::sendPostedEvents(nullptr,QEvent::DeferredDelete);
    QVERIFY(menu->findChildren<QWidget *>("bookmarkRowEditor").size()<=1);QVERIFY(menu->findChildren<QAbstractButton *>("removeBookmark").size()<=1);
    QPointer<AppMenu> retired(menu);menu->close();QTRY_VERIFY(retired.isNull());
  }
  void nestedFileDropOutlineUsesTheResolvedParentForBothMimeKinds(){
    QTemporaryDir temporary;QDir root(temporary.path());QVERIFY(root.mkpath("view/Target"));
    createFile(root.filePath("view/Target/existing.txt"));createFile(root.filePath("outside.txt"));createFile(root.filePath("view/inside.txt"));
    FileBrowser browser;browser.resize(1000,650);browser.show();QVERIFY(QTest::qWaitForWindowExposed(&browser));QVERIFY(browser.navigate(root.filePath("view")));
    auto *local=browser.localFiles();QTRY_VERIFY(local->isDirectoryLoaded(root.filePath("view")));
    auto *tree=static_cast<FileTree *>(browser.activeView());auto *proxy=qobject_cast<QSortFilterProxyModel *>(tree->model());QVERIFY(proxy);
    tree->setExpanded(proxy->mapFromSource(local->index(root.filePath("view/Target"))),true);
    QTRY_VERIFY(local->isDirectoryLoaded(root.filePath("view/Target")));
    for(bool external:{true,false}){
      QMimeData urls;urls.setUrls({QUrl::fromLocalFile(root.filePath("outside.txt"))});
      std::unique_ptr<QMimeData> internal(local->mimeData({local->index(root.filePath("view/inside.txt"))}));
      const auto *data=external?&urls:internal.get();
      const auto parent=proxy->mapFromSource(local->index(root.filePath("view/Target")));
      const auto child=proxy->mapFromSource(local->index(root.filePath("view/Target/existing.txt")));tree->doItemsLayout();
      const auto point=tree->visualRect(child).center();QDragEnterEvent enter(point,Qt::CopyAction,data,Qt::LeftButton,Qt::ControlModifier);
      QApplication::sendEvent(tree->viewport(),&enter);QVERIFY(enter.isAccepted());
      QRect expected=tree->visualRect(parent);expected.setBottom(tree->visualRect(child).bottom());expected.setLeft(0);expected.setWidth(tree->viewport()->width());
      QCOMPARE(SelectionBand::dropTargetRect(tree),expected);
      auto *hint=browser.findChild<QWidget *>("fileTransferPreview");QVERIFY(hint);QVERIFY(hint->findChild<SelectableLabel *>()->text().contains("Target"));
      QDragLeaveEvent leave;QApplication::sendEvent(tree->viewport(),&leave);QVERIFY(SelectionBand::dropTargetRect(tree).isEmpty());
    }
  }
  void leafTreeRowsDoNotReserveADisclosureSlot(){
    FileModel source;const auto folder=source.addFolder("Parent");source.addFolder("Child",folder);FileHierarchy hierarchy(&source);FileTree tree(&hierarchy);
    tree.resize(1000,550);tree.show();QVERIFY(QTest::qWaitForWindowExposed(&tree));
    const auto file=hierarchy.indexForId(source.entry(0).id,FileModel::Name),branch=hierarchy.indexForId(folder,FileModel::Name);
    QVERIFY(!hierarchy.hasChildren(file.siblingAtColumn(0)));QVERIFY(hierarchy.hasChildren(branch.siblingAtColumn(0)));
    for(int zoom:{80,100,160}){
      tree.setZoom(zoom);QCoreApplication::processEvents();
      const auto leaf=FileDelegate::nameTextRect(&tree,file),parent=FileDelegate::nameTextRect(&tree,branch);
      QCOMPARE(leaf.left()-tree.visualRect(file).left(),parent.left()-tree.visualRect(branch).left());
      const auto leafCheck=FileDelegate::selectionIndicatorRect(&tree,file),branchCheck=FileDelegate::selectionIndicatorRect(&tree,branch);
      QCOMPARE(leafCheck.left()-tree.visualRect(file).left(),branchCheck.left()-tree.visualRect(branch).left()+tree.indentation());
      QVERIFY(leafCheck.right()<leaf.left()-Theme::dp(22*zoom/100.));
      QVERIFY(FileDelegate::disclosureRect(&tree,file).isEmpty());
      tree.clearSelection();click(tree.viewport(),leafCheck.center());QVERIFY(tree.selectionModel()->isSelected(file));
      const auto circle=tree.viewport()->grab(leafCheck).toImage();int ink=0;
      for(int y=0;y<circle.height();++y)for(int x=0;x<circle.width();++x)if(circle.pixelColor(x,y)==Theme::accent)++ink;
      QVERIFY(ink>circle.width()*circle.height()/6);
      if(zoom==100)QVERIFY(tree.grab().save(QCoreApplication::applicationDirPath()+"/tree-sibling-alignment.png"));
      QVERIFY(FileDelegate::contentHit(&tree,QPoint(leaf.left()+2,leaf.center().y())));
    }
  }
  void propertySingleFolderCountsContentsNotTheContainer(){
    QTemporaryDir temporary;QDir root(temporary.path());QVERIFY(root.mkdir("Sub"));createFile(root.filePath("one"));
    std::atomic_bool stop(false);const auto result=FileStatistics::scan({root.path()},stop);
    QCOMPARE(result.files,quint64(1));QCOMPARE(result.folders,quint64(1));QCOMPARE(result.errors,quint64(0));
  }
  void propertyLockedFileStillHasDirectoryMetadata(){
#ifdef Q_OS_WIN
    QTemporaryDir temporary;const auto path=temporary.filePath("locked");createFile(path,"1234567");
    const HANDLE file=CreateFileW(reinterpret_cast<LPCWSTR>(path.utf16()),GENERIC_READ|GENERIC_WRITE,0,nullptr,OPEN_EXISTING,0,nullptr);
    QVERIFY(file!=INVALID_HANDLE_VALUE);const auto close=qScopeGuard([&]{CloseHandle(file);});
    wchar_t volume[MAX_PATH];QVERIFY(GetVolumePathNameW(reinterpret_cast<LPCWSTR>(path.utf16()),volume,MAX_PATH));
    DWORD sectors,bytes,free,total;QVERIFY(GetDiskFreeSpaceW(volume,&sectors,&bytes,&free,&total));
    std::atomic_bool stop(false);const auto result=FileStatistics::scan({path},stop);
    QCOMPARE(result.files,quint64(1));QCOMPARE(result.bytes,quint64(7));QCOMPARE(result.errors,quint64(0));
    QCOMPARE(result.allocated,quint64(sectors)*bytes);
#else
    QSKIP("Windows exclusive sharing and Explorer cluster rounding contract");
#endif
  }
  void propertiesCountSelectedRootsOnceAndUsePlatformAllocation(){
    QTemporaryDir temporary;QDir root(temporary.path());QVERIFY(root.mkpath("Parent/Sub"));
    createFile(root.filePath("Parent/one"),"1");createFile(root.filePath("Parent/Sub/two"),"22");createFile(root.filePath("outside"),"333");
    std::atomic_bool stop(false);
    const auto result=FileStatistics::scan({root.filePath("Parent"),root.filePath("Parent/one"),root.filePath("Parent"),root.filePath("outside")},stop);
    QCOMPARE(result.files,quint64(3));QCOMPARE(result.folders,quint64(2));QCOMPARE(result.bytes,quint64(6));
    QVERIFY(result.complete);QCOMPARE(result.errors,quint64(0));
    const auto one=FileStatistics::scan({root.filePath("Parent/one")},stop);QCOMPARE(one.bytes,quint64(1));QVERIFY(one.allocated!=one.bytes);
    stop=true;const auto cancelled=FileStatistics::scan({temporary.path()},stop);QVERIFY(cancelled.cancelled);QCOMPARE(cancelled.files,quint64(0));
    stop=false;const auto missing=FileStatistics::scan({root.filePath("missing")},stop);QCOMPARE(missing.errors,quint64(1));QCOMPARE(missing.errorDetails.size(),1);
  }
  void propertyScanDoesNotFollowDirectoryLinks(){
    QTemporaryDir temporary;createFile(temporary.filePath("one"));std::error_code error;
    const auto native=[](const QString &path){return std::filesystem::u8path(path.toUtf8().constData());};
    std::filesystem::create_directory_symlink(native(temporary.path()),native(temporary.filePath("loop")),error);
    if(error){
#ifdef Q_OS_WIN
      const auto drive=qEnvironmentVariable("SystemDrive");
      for(const auto &path:{drive+"/Users/All Users",drive+"/Documents and Settings"})if(QFileInfo(path).isJunction()){
        std::atomic_bool stop(false);const auto result=FileStatistics::scan({path},stop);
        QCOMPARE(result.files,quint64(0));QCOMPARE(result.folders,quint64(0));QCOMPARE(result.errors,quint64(0));return;
      }
#endif
      QSKIP("Native directory-link fixture is unavailable on this host");
    }
    std::atomic_bool stop(false);const auto result=FileStatistics::scan({temporary.path()},stop);
    QVERIFY(result.complete);QCOMPARE(result.errors,quint64(0));QVERIFY(result.files<=2);QVERIFY(result.folders<=2);
  }
  void propertyRequestsCoalesceToTheNewestSelection(){
    QTemporaryDir temporary;createFile(temporary.filePath("one"),"123");FileStatistics statistics;
    QSignalSpy results(&statistics,&FileStatistics::changed);
    for(int i=0;i<500;++i)statistics.start({temporary.filePath("missing")});
    statistics.start({temporary.filePath("one")});
    QTRY_VERIFY(!results.isEmpty()&&qvariant_cast<FileStatisticsResult>(results.last().first()).complete);
    const auto result=qvariant_cast<FileStatisticsResult>(results.last().first());
    QCOMPARE(result.files,quint64(1));QCOMPARE(result.bytes,quint64(3));QCOMPARE(result.errors,quint64(0));
  }
  void imageClassificationRetiresCancelledLargeSelection(){
    QStringList paths;for(int i=0;i<300;++i)paths.append(QString("photo-%1.png").arg(i));
    auto *owner=new QObject;bool called=false;
    FileStatistics::classifyImageNames(paths,owner,[&](bool,bool){called=true;});
    QVERIFY(!called);delete owner;QCoreApplication::processEvents();QVERIFY(!called);
    QObject next;bool finished=false,known=false,images=false;
    FileStatistics::classifyImageNames(paths,&next,[&](bool k,bool i){known=k;images=i;finished=true;});
    QTRY_VERIFY(finished);QVERIFY(known);QVERIFY(images);
  }
  void propertyErrorsAreBoundedAndShownOnlyOnce(){
    QTemporaryDir temporary;QStringList paths;for(int i=0;i<50;++i)paths.append(temporary.filePath(QString::number(i)));
    std::atomic_bool stop(false);const auto result=FileStatistics::scan(paths,stop);QCOMPARE(result.errors,quint64(50));QCOMPARE(result.errorDetails.size(),8);
    FilePropertiesPage page;page.setPaths(paths);page.resize(400,300);page.show();QVERIFY(QTest::qWaitForWindowExposed(&page));
    QTRY_VERIFY(page.property("statisticsComplete").toBool());
    QVERIFY(!page.findChild<QLabel *>("propertiesStatus"));QVERIFY(!page.findChild<QLabel *>("propertiesSize")->toolTip().isEmpty());
    for(const auto &name:{"propertiesFiles","propertiesFolders","propertiesSize","propertiesAllocated"})QVERIFY(!page.findChild<QLabel *>(name)->text().contains(QChar(0xff08)));
    auto *selected=page.findChild<QLabel *>("propertiesName");QVERIFY(selected->property("selectionName").toString().contains("50"));QVERIFY(selected->text().size()<100);
  }
  void nativePropertiesUsesSharedDialogAndRetiresOnClose(){
    QTemporaryDir temporary;createFile(temporary.filePath("one.txt"),"123");createFile(temporary.filePath("two.txt"),"45");
    QTemporaryDir settings;QVERIFY(settings.isValid());
    const auto previous=qgetenv("WIDGETS_DRIVE_STATE_DIR");
    qputenv("WIDGETS_DRIVE_STATE_DIR",settings.path().toUtf8());
    const auto restore=qScopeGuard([&]{if(previous.isNull())qunsetenv("WIDGETS_DRIVE_STATE_DIR");else qputenv("WIDGETS_DRIVE_STATE_DIR",previous);});
    for(auto mode:{FileBrowser::Mode::Details,FileBrowser::Mode::Tree,FileBrowser::Mode::Tiles}){
      FilesPage page(nullptr,nullptr,true);page.resize(1100,700);page.show();QVERIFY(QTest::qWaitForWindowExposed(&page));
      auto *browser=page.browser();browser->setMode(mode);QVERIFY(browser->navigate(temporary.path()));
      QTRY_VERIFY(browser->settleRestoration());QTRY_COMPARE(browser->activeView()->model()->rowCount(browser->activeView()->rootIndex()),2);
      browser->selectIds({temporary.filePath("one.txt"),temporary.filePath("two.txt")});
      auto *action=page.findChild<QAction *>("propertiesAction");QVERIFY(action);QVERIFY(action->isEnabled());action->trigger();
      auto *window=page.findChild<AppDialog *>();QVERIFY(window);
      auto *systemButton=window->findChild<QAbstractButton *>("propertiesSystemButton");QVERIFY(systemButton);QVERIFY(systemButton->isVisible());
      auto *acceptButton=window->findChild<QAbstractButton *>("dialogAcceptButton");QVERIFY(acceptButton);QVERIFY(systemButton->parentWidget()==acceptButton->parentWidget());QVERIFY(systemButton->geometry().center().x()<acceptButton->geometry().center().x());QCOMPARE(systemButton->geometry().left(),systemButton->parentWidget()->contentsRect().left());
      const auto initialPanelSize=window->findChild<QWidget *>("sharedDialogPanel")->size();
      QCOMPARE(ChildWindowHost::forOwner(&page)->windowCount(),0);
      auto *content=window->findChild<QWidget *>("filePropertiesPage");QVERIFY(content);QPointer<QWidget> alive(content);
      QTRY_VERIFY(content->property("statisticsComplete").toBool());
      QCOMPARE(content->findChild<QLabel *>("propertiesFiles")->text(),QString("2"));
      QCOMPARE(content->findChild<QLabel *>("propertiesFolders")->text(),QString("0"));
      auto *name=content->findChild<QLabel *>("propertiesName");QVERIFY(name);QVERIFY(name->property("selectionName").toString().contains("one.txt"));QVERIFY(name->property("selectionName").toString().contains("two.txt"));
      QVERIFY(!content->findChild<QLabel *>("propertiesStatus"));
      QVERIFY(content->findChild<QLabel *>("propertiesSize")->text().contains("5"));
      auto *panel=window->findChild<QWidget *>("sharedDialogPanel");QVERIFY(panel);QVERIFY(panel->width()<=Theme::dp(430));
      QCOMPARE(panel->size(),initialPanelSize);
      for(auto *value:content->findChildren<QLabel *>())if(value->isVisible())QVERIFY(content->rect().contains(value->geometry()));
      QVERIFY(window->grab().save(QCoreApplication::applicationDirPath()+"/file-properties-"+QString::number(int(mode))+".png"));
      window->close();QTRY_VERIFY(alive.isNull());
    }
  }
  void propertyFormWrapsLongValuesAtLargeFont(){
    const int previous=Theme::scalePercent();const auto restore=qScopeGuard([&]{Theme::setScalePercent(previous);});
    for(int scale:{100,150,200}){
      Theme::setScalePercent(scale);QWidget host;host.resize(1200,900);host.show();QVERIFY(QTest::qWaitForWindowExposed(&host));
      auto *content=new FilePropertiesPage;auto *dialog=AppDialog::content(&host,"Properties",content);auto &page=*content;
      FileStatisticsResult result;result.files=123456789;result.folders=12345;
      result.bytes=result.allocated=quint64(1)<<63;result.complete=true;
      page.findChild<FileStatistics *>()->changed(result);QCoreApplication::processEvents();
      QCoreApplication::processEvents();
      for(auto *label:page.findChildren<QLabel *>()){
        if(!label->isVisible())continue;
        QVERIFY(page.rect().contains(label->geometry()));
        if(label->wordWrap())QVERIFY(label->height()>=label->heightForWidth(label->width()));
      }
      QVERIFY(page.grab().save(QCoreApplication::applicationDirPath()+"/file-properties-font-"+QString::number(scale)+".png"));
      QPointer<QWidget> retired(content);dialog->close();QTRY_VERIFY(retired.isNull());
    }
  }
  void propertyNativeProgramFilesReadOnlyEvidence(){
#ifdef Q_OS_WIN
    const QString root=qEnvironmentVariable("ProgramFiles(x86)");if(!QFileInfo(root).isDir())QSKIP("ProgramFiles(x86) is not present");
    std::atomic_bool stop(false);QElapsedTimer timer;timer.start();const auto value=FileStatistics::scan({root},stop);
    QJsonObject result{{"root",root},{"files",qint64(value.files)},{"folders",qint64(value.folders)},{"bytes",QString::number(value.bytes)},
      {"allocated",QString::number(value.allocated)},{"errors",qint64(value.errors)},{"elapsedMs",timer.elapsed()},{"errorDetails",QJsonArray::fromStringList(value.errorDetails)}};
    QFile file(QCoreApplication::applicationDirPath()+"/file-statistics-native.json");QVERIFY(file.open(QIODevice::WriteOnly));file.write(QJsonDocument(result).toJson());
    QVERIFY(value.complete);QVERIFY(value.files>0);
#else
    QSKIP("Read-only Windows installed-directory evidence");
#endif
  }
  void unchangedNativeNamesAreSuccessfulNoOps(){
    QTemporaryDir files;createFile(files.filePath("unchanged.txt"));QVERIFY(QDir(files.path()).mkdir("Folder"));
    LocalFiles local;local.setRootPath(files.path());QTRY_VERIFY(local.isDirectoryLoaded(files.path()));
    QSignalSpy rejected(&local,&LocalFiles::operationRejected),renamed(&local,&LocalFiles::fileRenamed);
    for(const auto &path:{files.filePath("unchanged.txt"),files.filePath("Folder"),QDir::rootPath()}){
      const auto index=local.index(path);QVERIFY(index.isValid());
      QVERIFY(local.setData(index,index.data(Qt::EditRole),Qt::EditRole));
    }
    QCOMPARE(rejected.count(),0);QCOMPARE(renamed.count(),0);
  }
  void rowWhitespaceDoubleClickNavigatesInAllModes(){
    QTemporaryDir files;const auto folder=files.filePath("Child");QVERIFY(QDir(files.path()).mkdir("Child"));
    for(auto mode:{FileBrowser::Mode::Details,FileBrowser::Mode::Tree,FileBrowser::Mode::Tiles}){
      FileBrowser browser;browser.setMode(mode);browser.resize(1100,700);browser.show();QVERIFY(QTest::qWaitForWindowExposed(&browser));
      QVERIFY(browser.navigate(files.path()));QTRY_VERIFY(browser.settleRestoration());auto *view=browser.activeView();QTRY_COMPARE(view->model()->rowCount(view->rootIndex()),1);
      const auto index=view->model()->index(0,0,view->rootIndex());const auto rect=view->visualRect(index);
      const auto point=mode==FileBrowser::Mode::Tiles?FileDelegate::itemContentRect(view,index).bottomRight()-QPoint(3,3):QPoint(view->viewport()->width()-12,rect.center().y());
      click(view->viewport(),point);
      QMouseEvent twice(QEvent::MouseButtonDblClick,point,view->viewport()->mapToGlobal(point),Qt::LeftButton,Qt::LeftButton,Qt::NoModifier);
      QMouseEvent release(QEvent::MouseButtonRelease,point,view->viewport()->mapToGlobal(point),Qt::LeftButton,Qt::NoButton,Qt::NoModifier);
      QApplication::sendEvent(view->viewport(),&twice);QApplication::sendEvent(view->viewport(),&release);
      QTRY_COMPARE(browser.directory(),folder);
    }
  }
  void bandSelectionNeedsASeparateSingleClickBeforeRename(){
    QTemporaryDir files;createFile(files.filePath("one.txt"));createFile(files.filePath("two.txt"));
    for(auto mode:{FileBrowser::Mode::Details,FileBrowser::Mode::Tree,FileBrowser::Mode::Tiles}){
      FileBrowser browser;browser.setMode(mode);browser.resize(1100,700);browser.show();QVERIFY(QTest::qWaitForWindowExposed(&browser));
      QVERIFY(browser.navigate(files.path()));QTRY_VERIFY(browser.settleRestoration());auto *view=browser.activeView();QTRY_COMPARE(view->model()->rowCount(view->rootIndex()),2);
      QCOMPARE(view->editTriggers(),QAbstractItemView::EditTriggers(QAbstractItemView::EditKeyPressed));
       auto *viewport=view->viewport();const auto *footer=browser.findChild<QWidget *>("browserFooter");
       const int overlay=footer?qMax(0,footer->height()):0;const QPoint start(viewport->width()-Theme::dp(8),qMax(2,viewport->height()-overlay-Theme::dp(8))),end(2,2);
      m_input.activate(browser.windowHandle());
      m_input.mouse(browser.windowHandle(),QEvent::MouseMove,viewport->mapTo(&browser,start));
      m_input.mouse(browser.windowHandle(),QEvent::MouseButtonPress,viewport->mapTo(&browser,start),Qt::LeftButton,Qt::LeftButton);
      m_input.mouse(browser.windowHandle(),QEvent::MouseMove,viewport->mapTo(&browser,end),Qt::NoButton,Qt::LeftButton);
      m_input.mouse(browser.windowHandle(),QEvent::MouseButtonRelease,viewport->mapTo(&browser,end),Qt::LeftButton,{});
      QVERIFY2(browser.selectedIds().size()==2,qPrintable(QString("mode=%1 view=%2 viewport=%3 selected=%4").arg(int(mode)).arg(view->metaObject()->className()).arg(viewport->objectName()).arg(browser.selectedIds().size())));
      const auto index=view->model()->index(0,0,view->rootIndex());const auto name=FileDelegate::nameTextRect(view,index);
      click(viewport,QPoint(name.left()+3,name.center().y()));QTest::qWait(QApplication::doubleClickInterval()+50);
      QVERIFY2(!nameEditor(viewport),"A band-selected item needs an explicit single click before rename can be armed");
      const auto other=mode==FileBrowser::Mode::Tiles?FileDelegate::itemContentRect(view,index).bottomRight()-QPoint(3,3):QPoint(viewport->width()-15,name.center().y());
      click(viewport,other);QTRY_VERIFY(nameEditor(viewport));
      QTest::keyClick(nameEditor(viewport),Qt::Key_Escape);QTRY_VERIFY(!nameEditor(viewport));
      QTest::keyClick(view,Qt::Key_F2);QTRY_VERIFY(nameEditor(viewport));
      QTest::keyClick(nameEditor(viewport),Qt::Key_Escape);
    }
  }
  void unchangedNameEditorsAlignWithTextAndCloseWithoutFailure(){
    for(auto mode:{FileBrowser::Mode::Details,FileBrowser::Mode::Tree,FileBrowser::Mode::Tiles}){
      QTemporaryDir files;createFile(files.filePath("unchanged.txt"));
      FileBrowser browser;browser.setMode(mode);browser.resize(1100,700);browser.show();QVERIFY(QTest::qWaitForWindowExposed(&browser));
      QVERIFY(browser.navigate(files.path()));QTRY_VERIFY(browser.settleRestoration());auto *view=browser.activeView();QTRY_COMPARE(view->model()->rowCount(view->rootIndex()),1);
      const auto index=view->model()->index(0,0,view->rootIndex());browser.selectIds({files.filePath("unchanged.txt")});
      QSignalSpy rejected(browser.localFiles(),&LocalFiles::operationRejected),renamed(browser.localFiles(),&LocalFiles::fileRenamed);
      view->edit(index);QTRY_VERIFY(nameEditor(view->viewport()));
      auto *editor=nameEditor(view->viewport());
      QCOMPARE(editor->geometry().left(),FileDelegate::nameTextRect(view,index).left());
      QVERIFY(editor->geometry().left()>view->visualRect(index).left());
      QCOMPARE(FileDelegate::rowFont(view->property("fileZoom").toInt()).weight(),QFont::Normal);
      QVERIFY(browser.grab().save(QCoreApplication::applicationDirPath()+"/rename-editor-"+QString::number(int(mode))+".png"));
      auto *search=browser.findChild<QLineEdit *>("browserSearch");QVERIFY(search);click(search,search->rect().center());
      QTRY_VERIFY(!nameEditor(view->viewport()));
      QCOMPARE(rejected.count(),0);QCOMPARE(renamed.count(),0);QVERIFY(QFileInfo::exists(files.filePath("unchanged.txt")));
    }
  }
  void tileRenameEditorIncludesInputPaddingAtEveryZoom(){
    QTemporaryDir files;createFile(files.filePath("unchanged.jpg"));
    FileBrowser browser;browser.setMode(FileBrowser::Mode::Tiles);browser.resize(1100,700);browser.show();
    QVERIFY(QTest::qWaitForWindowExposed(&browser));QVERIFY(browser.navigate(files.path()));QTRY_VERIFY(browser.settleRestoration());
    QTRY_VERIFY(browser.settleRestoration());auto *view=browser.activeView();QTRY_COMPARE(view->model()->rowCount(view->rootIndex()),1);
    auto *tiles=dynamic_cast<FileTiles *>(view);QVERIFY(tiles);
    for(int zoom:{60,100,150,200}){
      tiles->setZoom(zoom);QCoreApplication::processEvents();
      const auto index=view->model()->index(0,0,view->rootIndex());view->edit(index);
      QTRY_VERIFY(view->viewport()->findChild<WrappedTextInput *>());
      auto *editor=view->viewport()->findChild<WrappedTextInput *>();
      QTextLayout expected(editor->toPlainText(),editor->font());
      QTextOption wrap;wrap.setWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);expected.setTextOption(wrap);
      expected.beginLayout();qreal contentHeight=0;
      while(true){auto line=expected.createLine();if(!line.isValid())break;
        line.setLineWidth(editor->width()-2*editor->document()->documentMargin());contentHeight+=line.height();}
      expected.endLayout();
      QVERIFY2(editor->height()>=qCeil(contentHeight+2*editor->document()->documentMargin()),"First editor geometry must include every wrapped line, before a paint or a keystroke");
      QCOMPARE(editor->x(),FileDelegate::nameTextRect(view,index).left());
      QVERIFY(editor->height()>=editor->fontMetrics().height()+2*editor->document()->documentMargin());
      QCOMPARE(editor->width(),FileDelegate::nameTextRect(view,index).width());
      const int shortHeight=editor->height();editor->setPlainText(QString(120,'W')+".jpg");QCoreApplication::processEvents();
      QVERIFY(editor->height()>shortHeight);QVERIFY(editor->geometry().right()<=view->visualRect(index).right());
      QTest::keyClick(editor,Qt::Key_Escape);QTRY_VERIFY(!nameEditor(view->viewport()));
    }
  }
  void reentryHasRowsBeforeAnyFilesystemEventIsDispatched(){
    QTemporaryDir directory;QDir root(directory.path());QVERIFY(root.mkdir("Child"));
    for(const auto &location:{root.path(),QString()})for(const auto mode:{FileBrowser::Mode::Details,FileBrowser::Mode::Tree,FileBrowser::Mode::Tiles}){
      TemplateWindow window;window.resize(1000,650);window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));
      auto *browser=window.findChild<FileBrowser *>();QVERIFY(browser->navigate(location));
      auto state=browser->state();state.mode=mode;browser->restoreState(state);QTRY_VERIFY(browser->settleRestoration());
      const auto count=browser->activeView()->model()->rowCount(browser->activeView()->rootIndex());QVERIFY(count>0);
      window.setPresentationActive(false);window.preparePresentation();
      browser=window.findChild<FileBrowser *>();QVERIFY(browser);
      QPointer<QAbstractItemView> originalView=browser->activeView();
      QVERIFY(!browser->state().rows);
      QAbstractItemModelTester tester(browser->localFiles(),QAbstractItemModelTester::FailureReportingMode::QtTest);
      QCOMPARE(browser->activeView()->model()->rowCount(browser->activeView()->rootIndex()),count);
      QVERIFY(browser->activeView()->updatesEnabled());
      const auto chromeGeometry=[browser]{
        QList<QRect> result{browser->activeView()->geometry()};
        for(const auto &name:{"pathBar","browserSearch","browserStatus","browserModes"}){
          auto *widget=browser->findChild<QWidget *>(name);
          if(widget)result.append(QRect(widget->mapTo(browser,QPoint()),widget->size()));
        }
        for(auto *button:browser->findChild<PathBar *>()->findChildren<QAbstractButton *>())
          result.append(QRect(button->mapTo(browser,QPoint()),button->size()));
        return result;
      };
      const auto initialChrome=chromeGeometry();
      QPointer<QAbstractButton> originalSegment=browser->findChild<PathBar *>()->findChild<QAbstractButton *>();
      {
        QSignalBlocker held(browser->localFiles());QTest::qWait(150);
        QCOMPARE(browser->activeView()->model()->rowCount(browser->activeView()->rootIndex()),count);
        QVERIFY(browser->activeView()->updatesEnabled());
        QCOMPARE(chromeGeometry(),initialChrome);
      }
      QVERIFY(QMetaObject::invokeMethod(browser->localFiles(),"directoryLoaded",Qt::DirectConnection,Q_ARG(QString,location)));
      QTRY_VERIFY(browser->settleRestoration());
      QCOMPARE(browser->activeView(),originalView.data());QVERIFY(!browser->state().rows);
      QVERIFY(originalSegment);QCOMPARE(chromeGeometry(),initialChrome);
      QCOMPARE(browser->activeView()->model()->rowCount(browser->activeView()->rootIndex()),count);
    }
  }
  void pendingRestorationCanNavigateToAnAlreadyLoadedRoot(){
    QTemporaryDir directory;FileBrowser browser;auto state=browser.state();state.directory=directory.path();
    QTRY_VERIFY(browser.localFiles()->isDirectoryLoaded(QString()));
    browser.restoreState(state);QVERIFY(browser.activeView()->updatesEnabled());
    QVERIFY(browser.navigate(QString()));QVERIFY(browser.activeView()->updatesEnabled());
  }
  void pendingViewAlwaysPaintsItsSurfaceAcrossModes(){
    QTemporaryDir directory;QVERIFY(QDir(directory.path()).mkdir("Child"));
    for(auto mode:{FileBrowser::Mode::Details,FileBrowser::Mode::Tree,FileBrowser::Mode::Tiles}){
      TemplateWindow window;window.resize(1000,650);window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));
      auto *browser=window.findChild<FileBrowser *>();auto state=browser->state();state.mode=mode;state.directory=directory.path();state.rows.reset();
      browser->restoreState(state);
      QVERIFY(browser->activeView()->updatesEnabled());QVERIFY(browser->activeView()->viewport()->updatesEnabled());
      const auto pixels=window.grab().toImage();auto *viewport=browser->activeView()->viewport();
      const QPoint origin=viewport->mapTo(&window,QPoint());
      for(int y:{1,2,3})for(int x:{1,2,3}){
        const auto point=origin+QPoint(viewport->width()*x/4,viewport->height()*y/4);
        QCOMPARE(pixels.pixelColor(qRound(point.x()*pixels.devicePixelRatio()),qRound(point.y()*pixels.devicePixelRatio())).alpha(),255);
      }
      QTRY_VERIFY(browser->settleRestoration());window.showPage(SideNavigation::ComponentLibrary);window.showPage(SideNavigation::FilesPage);
      browser=window.findChild<FileBrowser *>();QVERIFY(browser->activeView()->updatesEnabled());
    }
  }
  void applyingPreferencesRetainsTheLiveView(){
    FileBrowser browser;QPointer<QAbstractItemView> view=browser.activeView();QVERIFY(view);
    browser.enablePreferences();QVERIFY2(view,"Applying saved zoom/columns must not destroy and rebuild a live view");
    QCOMPARE(browser.activeView(),view.data());
  }
  void pageReentryDoesNotPaintAnIncompleteTree(){
    QTemporaryDir temporary;QDir root(temporary.path());QVERIFY(root.mkpath("Parent/Child"));
    for(int i=0;i<180;++i)QVERIFY(root.mkdir(QString("Parent/Child/Folder-%1").arg(i)));
    TemplateWindow window;window.resize(1000,650);window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));
    auto *browser=window.findChild<FileBrowser *>();QVERIFY(browser->navigate(root.path()));
    auto state=browser->state();state.mode=FileBrowser::Mode::Tree;
    state.expanded={root.filePath("Parent"),root.filePath("Parent/Child")};browser->restoreState(state);
    QTRY_VERIFY(browser->settleRestoration());
    browser->activeView()->verticalScrollBar()->setValue(75);
    const auto saved=browser->state();QVERIFY(saved.scroll.y()>0);
    for(int cycle=0;cycle<3;++cycle){
      QPointer<FileBrowser> retired=browser;window.showPage(SideNavigation::ComponentLibrary);QVERIFY(retired.isNull());
      window.showPage(SideNavigation::FilesPage);browser=window.findChild<FileBrowser *>();QVERIFY(browser);
      auto *view=browser->activeView();QVERIFY(view);
      QVERIFY(browser->localFiles()->isDirectoryLoaded(root.filePath("Parent/Child")));
      QVERIFY2(view->updatesEnabled(),"Retained row metadata must populate the first frame without waiting for enumeration");
      struct FirstPaint final:QObject{
        FileBrowser *browser=nullptr;QString child;bool painted=false,incomplete=false;QPoint scroll;QList<int> columns;
        bool eventFilter(QObject *,QEvent *event) override{
          if(event->type()==QEvent::Paint){const bool first=!painted;painted=true;
            auto *model=browser->activeView()->model();
            const auto matches=model->match(model->index(0,0),FileModel::IdentityRole,child,1,Qt::MatchExactly|Qt::MatchRecursive);
            incomplete|=matches.isEmpty()||model->rowCount(matches.first())!=180||browser->activeView()->rootIndex().data(FileModel::IdentityRole).toString()!=browser->directory();
            if(auto *tree=qobject_cast<FileTree *>(browser->activeView());tree&&!matches.isEmpty())incomplete|=!tree->isExpanded(matches.first());
            if(first){scroll={browser->activeView()->horizontalScrollBar()->value(),browser->activeView()->verticalScrollBar()->value()};
            if(auto *tree=qobject_cast<FileTree *>(browser->activeView()))for(int i=0;i<tree->header()->count();++i)columns.append(tree->header()->sectionSize(i));}}
          return false;
        }
      } observer;
      observer.browser=browser;observer.child=root.filePath("Parent/Child");view->viewport()->installEventFilter(&observer);
      QTRY_VERIFY(view->updatesEnabled());QTRY_VERIFY(observer.painted);QVERIFY(!observer.incomplete);
      QCOMPARE(observer.scroll,saved.scroll);QCOMPARE(browser->state().expanded,saved.expanded);
      window.grab();QCoreApplication::processEvents();QCOMPARE(browser->state().scroll,saved.scroll);
      QTRY_VERIFY(browser->settleRestoration());view->viewport()->repaint();QVERIFY(!observer.incomplete);QCOMPARE(browser->activeView(),view);
      const auto *tree=qobject_cast<FileTree *>(view);for(int i=0;i<tree->header()->count();++i)QCOMPARE(tree->header()->sectionSize(i),observer.columns[i]);
    }
  }
  void retainedTreeUserCollapseSupersedesBackgroundRestoration(){
    QTemporaryDir temporary;QDir root(temporary.path());QVERIFY(root.mkpath("Parent/Child/Nested"));
    FileBrowser original;original.resize(900,600);original.show();
    QVERIFY(original.navigate(root.path()));auto state=original.state();state.mode=FileBrowser::Mode::Tree;
    const auto parent=root.filePath("Parent");state.expanded={parent,root.filePath("Parent/Child")};
    original.restoreState(state);QTRY_VERIFY(original.settleRestoration());state=original.retirementState();QVERIFY(state.rows);
    FileBrowser restored(nullptr,nullptr,FileBrowser::Presentation::Browser,&state);
    restored.resize(900,600);auto *tree=qobject_cast<FileTree *>(restored.activeView());QVERIFY(tree);
    const auto matches=tree->model()->match(tree->model()->index(0,0),FileModel::IdentityRole,parent,1,Qt::MatchExactly|Qt::MatchRecursive);
    QVERIFY(!matches.isEmpty());QVERIFY(tree->isExpanded(matches.first()));
    // Exercise the retained first frame before native enumeration can finish.
    tree->collapse(matches.first());QVERIFY(!restored.state().expanded.contains(parent));
    restored.show();QTRY_VERIFY(restored.settleRestoration());
    for(int cycle=0;cycle<3;++cycle){
      restored.hide();restored.show();QVERIFY(restored.settleRestoration());
      const auto current=tree->model()->match(tree->model()->index(0,0),FileModel::IdentityRole,parent,1,Qt::MatchExactly|Qt::MatchRecursive);
      QVERIFY(!current.isEmpty());QVERIFY(!tree->isExpanded(current.first()));
      QVERIFY(!restored.state().expanded.contains(parent));
    }
  }
  void retainedTreeResetPublishesTheRestoredHierarchy(){
    QTemporaryDir temporary;QDir root(temporary.path());QVERIFY(root.mkpath("Parent/Child/Nested"));
    FileBrowser original;original.resize(900,600);original.show();
    QVERIFY(original.navigate(root.path()));auto state=original.state();state.mode=FileBrowser::Mode::Tree;
    state.expanded={root.filePath("Parent"),root.filePath("Parent/Child")};original.restoreState(state);
    QTRY_VERIFY(original.settleRestoration());state=original.retirementState();QVERIFY(state.rows);
    FileBrowser restored(nullptr,nullptr,FileBrowser::Presentation::Browser,&state);
    restored.resize(900,600);auto *tree=qobject_cast<FileTree *>(restored.activeView());QVERIFY(tree);
    int resets=0;bool incomplete=false;QObject resetObservation;
    connect(tree->model(),&QAbstractItemModel::modelReset,&resetObservation,[&]{
      ++resets;
      for(const auto &path:state.expanded){
        const auto matches=tree->model()->match(tree->model()->index(0,0),FileModel::IdentityRole,path,1,Qt::MatchExactly|Qt::MatchRecursive);
        if(matches.isEmpty()||!tree->isExpanded(matches.first()))incomplete=true;
      }
    });
    restored.show();QTRY_VERIFY(restored.settleRestoration());QVERIFY(!restored.state().rows);QCOMPARE(resets,0);
    for(const auto &path:state.expanded){
      const auto matches=tree->model()->match(tree->model()->index(0,0),FileModel::IdentityRole,path,1,Qt::MatchExactly|Qt::MatchRecursive);
      QVERIFY(!matches.isEmpty());QVERIFY(tree->isExpanded(matches.first()));
    }
    QVERIFY2(!incomplete,"Snapshot handoff must not publish a collapsed tree before restoring its expansion state");
  }
  void nativeOperationPublishesExactlyOneApplicationReceipt(){
    QTemporaryDir temporary;const auto path=temporary.filePath("fixture.txt");createFile(path);
    TemplateWindow window;window.resize(1100,700);window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));
    auto *browser=window.findChild<FileBrowser *>();QVERIFY(browser->navigate(temporary.path()));
    QTRY_VERIFY(browser->localFiles()->isDirectoryLoaded(temporary.path()));
    QSignalSpy finished(browser->localFiles(),&LocalFiles::operationFinished);
    const auto surfaces=[&]{return window.findChildren<QWidget *>("sharedToastSurface");};
    const auto verifyToasts=[&]{
      QHash<QString,int> expected;for(const auto &receipt:finished)++expected[receipt[1].toString()];
      const auto rows=surfaces();QCOMPARE(rows.size(),qMin(3,expected.size()));
      for(int i=0;i<rows.size();++i){auto *label=rows[i]->findChild<QLabel *>("sharedToastText");QVERIFY(label);
        const int count=expected.take(label->text());QVERIFY(count>0);auto *repeat=rows[i]->findChild<QLabel *>("sharedToastRepeat");
        if(count>1){QVERIFY(repeat);QCOMPARE(repeat->text(),QString("x %1").arg(count));}else QVERIFY(!repeat);
        for(int j=0;j<i;++j)QVERIFY(!rows[i]->geometry().intersects(rows[j]->geometry()));
      }
    };
    browser->localFiles()->removePermanently({path});QTRY_COMPARE(finished.size(),1);
    verifyToasts();
    QDir root(temporary.path());QVERIFY(root.mkdir("copied"));QVERIFY(root.mkdir("moved"));
    const auto source=temporary.filePath("transfer.txt");createFile(source);
    QMimeData data;data.setUrls({QUrl::fromLocalFile(source)});
    auto *local=browser->localFiles();
    QSignalSpy handedOff(FileOperations::instance(),&FileOperations::transferHandedOff);
    local->prepareLocation(root.path(),local);QTRY_VERIFY(local->index(root.filePath("copied")).isValid());
    QVERIFY(local->dropMimeData(&data,Qt::CopyAction,-1,-1,local->index(root.filePath("copied"))));QTRY_COMPARE(finished.size()+handedOff.size(),2);
    QTRY_VERIFY(QFileInfo::exists(root.filePath("copied/transfer.txt")));verifyToasts();
    QVERIFY(local->dropMimeData(&data,Qt::MoveAction,-1,-1,local->index(root.filePath("moved"))));QTRY_COMPARE(finished.size()+handedOff.size(),3);
    QTRY_VERIFY(QFileInfo::exists(root.filePath("moved/transfer.txt"))&&!QFileInfo::exists(source));verifyToasts();
    browser->localFiles()->removePermanently({path});QTRY_COMPARE(finished.size()+handedOff.size(),4);
    verifyToasts();
    QVERIFY(!local->dropMimeData(&data,Qt::CopyAction,-1,-1,{}));QCOMPARE(finished.size()+handedOff.size(),5);
    verifyToasts();
    const auto retained=temporary.filePath("after-page-exit.txt");createFile(retained);
    window.showPage(SideNavigation::ItemsPage);
    QSignalSpy completion(FileOperations::instance(),&FileOperations::finished);
    FileOperations::instance()->removePermanently({retained});QTRY_COMPARE(completion.size(),1);
    const auto completedMessage=finished.first()[1].toString();int completedCount=1;for(const auto &receipt:finished)if(receipt[1].toString()==completedMessage)++completedCount;
    QLabel *repeat=nullptr;for(auto *surface:surfaces())if(auto *label=surface->findChild<QLabel *>("sharedToastText");label&&label->text()==completedMessage)repeat=surface->findChild<QLabel *>("sharedToastRepeat");
    QVERIFY(repeat);QCOMPARE(repeat->text(),QString("x %1").arg(completedCount));
  }
  void nativeDeleteRequiresConfirmationInEveryView(){
    QTemporaryDir temporary;
    TemplateWindow window;window.resize(1100,700);window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));
    auto &page=*window.findChild<FilesPage *>();auto *browser=page.browser();QVERIFY(browser->navigate(temporary.path()));
    for(auto mode:{FileBrowser::Mode::Details,FileBrowser::Mode::Tree,FileBrowser::Mode::Tiles}){
      const auto path=temporary.filePath(QString("delete-%1.txt").arg(int(mode)));createFile(path);
      QTRY_VERIFY(browser->localFiles()->index(path).isValid());browser->setMode(mode);
      auto *proxy=qobject_cast<QSortFilterProxyModel *>(browser->activeView()->model());QVERIFY(proxy);
      QTRY_VERIFY(proxy->mapFromSource(browser->localFiles()->index(path)).isValid());
      browser->selectIds({path});auto *remove=page.findChild<QAction *>("deleteAction");QVERIFY(remove->isEnabled());
      remove->trigger();auto *dialog=window.findChild<AppDialog *>("sharedDialogOverlay");QVERIFY(dialog);
      if(!FileOperations::recycleBinEnabled()){
        bool permanent=false;for(auto *label:dialog->findChildren<QLabel *>())permanent|=label->text().contains(QString::fromUtf16(u"\u6c38\u4e45\u5220\u9664"));
        QVERIFY(permanent);
      }
      dialog->findChild<QAbstractButton *>("dialogCancelButton")->click();
      QCoreApplication::sendPostedEvents(nullptr,QEvent::DeferredDelete);QVERIFY(QFileInfo::exists(path));
      QSignalSpy finished(browser->localFiles(),&LocalFiles::operationFinished);
      remove->trigger();dialog=window.findChild<AppDialog *>("sharedDialogOverlay");QVERIFY(dialog);
      dialog->findChild<QAbstractButton *>("dialogAcceptButton")->click();
      QTRY_COMPARE_WITH_TIMEOUT(finished.size(),1,15000);QVERIFY2(finished.first()[0].toBool(),qPrintable(finished.first()[1].toString()));
      QVERIFY(!QFileInfo::exists(path));QCOMPARE(window.findChildren<QWidget *>("sharedToastSurface").size(),1);
      QCoreApplication::sendPostedEvents(nullptr,QEvent::DeferredDelete);
    }
  }
  void recycleBinWorkerAcceptsFilesAndDirectories(){
    QTemporaryDir temporary;QVERIFY(temporary.isValid());QDir root(temporary.path());
    createFile(root.filePath("discard.txt"));QVERIFY(root.mkdir("discard-folder"));
    createFile(root.filePath("discard-folder/nested.txt"));
    auto *operations=FileOperations::instance();QSignalSpy finished(operations,&FileOperations::finished);
    QVERIFY(operations->trash({root.filePath("discard.txt"),root.filePath("discard-folder")}));
    QTRY_COMPARE_WITH_TIMEOUT(finished.size(),1,15000);
    if(!FileOperations::recycleBinEnabled()){
      QVERIFY(!finished.first()[1].toBool());
      QVERIFY(finished.first()[2].toString().contains(QString::fromUtf16(u"\u7cfb\u7edf\u653f\u7b56")));
      QVERIFY(QFileInfo::exists(root.filePath("discard.txt")));
      QVERIFY(QFileInfo::exists(root.filePath("discard-folder/nested.txt")));
      return;
    }
    QVERIFY2(finished.first()[1].toBool(),qPrintable(finished.first()[2].toString()));
    QVERIFY(!QFileInfo::exists(root.filePath("discard.txt")));
    QVERIFY(!QFileInfo::exists(root.filePath("discard-folder")));
  }
  void nativeContextMenusShareCommandPresentationInEveryView(){
    QTemporaryDir temporary;createFile(temporary.filePath("copy.txt"));
    QVERIFY(QDir(temporary.path()).mkdir("folder with spaces"));
    FilesPage page(nullptr,nullptr,true);page.resize(1100,700);page.show();QVERIFY(QTest::qWaitForWindowExposed(&page));
    auto *browser=page.browser();QVERIFY(browser->navigate(temporary.path()));
    QTRY_VERIFY(browser->settleRestoration());QTRY_COMPARE(browser->activeView()->model()->rowCount(browser->activeView()->rootIndex()),2);
    for(auto mode:{FileBrowser::Mode::Details,FileBrowser::Mode::Tree,FileBrowser::Mode::Tiles}){
      browser->setMode(mode);browser->selectIds({temporary.filePath("copy.txt")});
      browser->selectIds({temporary.filePath("copy.txt"),temporary.filePath("folder with spaces")});
      bool inspected=false;
      MenuShowProbe probe;probe.owner=&page;probe.shown=[&](QMenu *menu){QMetaObject::invokeMethod(menu,[&,menu]{
        const auto closing=qScopeGuard([menu]{menu->close();});
        for(const auto &pair:{qMakePair("linkMenuSnapshotButton","pasteMenuSnapshotButton"),qMakePair("cutMenuSnapshotButton","deleteMenuSnapshotButton")}){
          auto *left=menu->findChild<QAbstractButton *>(pair.first),*right=menu->findChild<QAbstractButton *>(pair.second);QVERIFY(left&&right);
          QCOMPARE(left->parentWidget(),right->parentWidget());QCOMPARE(left->y(),right->y());QVERIFY(!left->geometry().intersects(right->geometry()));
        }
        for(const auto *removed:{"copyMenuSnapshot","moveMenuSnapshot","detailsMenuSnapshot"})QVERIFY(!menu->findChild<QAction *>(removed));
        for(const auto *kept:{"linkMenuSnapshot","cutMenuSnapshot","copyPathsMenuSnapshot","deleteMenuSnapshot"})QVERIFY(menu->findChild<QAction *>(kept));
        QVERIFY(!menu->findChild<QAction *>("renameMenuSnapshot"));
        QVERIFY(dynamic_cast<AppMenu *>(menu->findChild<QMenu *>("archiveContextMenu")));
        for(const auto *command:{"archiveOpen","archiveExtract","archiveExtractHere","archiveExtractNamed","archiveTest"})QVERIFY(!menu->findChild<QAction *>(command));
        for(const auto *command:{"archiveCreate","archiveCreate7z","archiveCreateZip"})QVERIFY(menu->findChild<QAction *>(command));
        inspected=true;menu->close();
      },Qt::QueuedConnection);};qApp->installEventFilter(&probe);
      auto *view=browser->activeView();view->doItemsLayout();
      const auto hit=view->model()->index(0,0,view->rootIndex());QVERIFY(hit.isValid());
      const auto point=view->viewport()->mapToGlobal(view->visualRect(hit).center());QVERIFY(view->indexAt(view->viewport()->mapFromGlobal(point)).isValid());
      browser->moreRequested(point);QTRY_VERIFY_WITH_TIMEOUT(inspected,15000);
    }
  }
  void everyDisclosurePressReleaseTogglesWithoutStartingDrag(){
    FileModel model;const auto parent=model.addFolder("Parent");model.addFolder("Child",parent);
    FileBrowser browser(&model);browser.setMode(FileBrowser::Mode::Tree);browser.resize(1000,650);browser.show();
    QVERIFY(QTest::qWaitForWindowExposed(&browser));auto *tree=qobject_cast<FileTree *>(browser.activeView());QVERIFY(tree);
    QModelIndex index;for(int row=0;row<tree->model()->rowCount();++row){const auto candidate=tree->model()->index(row,FileModel::Name);if(candidate.data(FileModel::IdentityRole).toString()==parent)index=candidate;}
    QVERIFY(index.isValid());index=index.siblingAtColumn(0);
    const auto point=FileDelegate::disclosureRect(tree,index).center();
    for(int step=0;step<12;++step){
      QMouseEvent press(step%2?QEvent::MouseButtonDblClick:QEvent::MouseButtonPress,point,tree->viewport()->mapToGlobal(point),Qt::LeftButton,Qt::LeftButton,Qt::NoModifier);
      QMouseEvent release(QEvent::MouseButtonRelease,point,tree->viewport()->mapToGlobal(point),Qt::LeftButton,Qt::NoButton,Qt::NoModifier);
      QApplication::sendEvent(tree->viewport(),&press);QApplication::sendEvent(tree->viewport(),&release);
      QCOMPARE(tree->isExpanded(index),step%2==0);
      QVERIFY(tree->viewport()->cursor().shape()!=Qt::ClosedHandCursor);
      QVERIFY(!tree->viewport()->findChild<QWidget *>("sharedSelectionBand"));
    }
  }
  void selectedNameSecondClickRenamesInAllViews(){
    verifySecondClickRenameInAllViews([this](QWidget *view,QPoint point){click(view,point);},nameEditor,setNameEditorText);
  }
  void renameVerticalArrowsStayInsideEditor(){verifyRenameVerticalArrows(nameEditor,setNameEditorText);}
  void nativeSelectedNameSecondClickCommitsFilesystemRename(){
    for(auto mode:{FileBrowser::Mode::Details,FileBrowser::Mode::Tree,FileBrowser::Mode::Tiles}){
      QTemporaryDir files;createFile(files.filePath("before-name.txt"));
      FileBrowser browser;browser.setMode(mode);browser.resize(1100,700);browser.show();
      QVERIFY(QTest::qWaitForWindowExposed(&browser));QVERIFY(browser.navigate(files.path()));
      QTRY_VERIFY(browser.settleRestoration());auto *view=browser.activeView();QTRY_COMPARE(view->model()->rowCount(view->rootIndex()),1);
      const auto index=view->model()->index(0,0,view->rootIndex());const auto cell=view->visualRect(index);
      const auto metrics=FileDelegate::tileMetrics(view->property("fileZoom").toInt());
      const QPoint point=mode==FileBrowser::Mode::Tiles?QPoint(cell.center().x(),cell.top()+metrics.artwork+metrics.padding+metrics.gap+5):QPoint(cell.left()+Theme::dp(90),cell.center().y());
      click(view->viewport(),point);QTest::qWait(QApplication::doubleClickInterval()+30);click(view->viewport(),point);
      QTRY_VERIFY_WITH_TIMEOUT(nameEditor(view->viewport())!=nullptr,2000);
      auto *editor=nameEditor(view->viewport());
      setNameEditorText(editor,"after-name.txt");QTest::keyClick(editor,Qt::Key_Return);
      QTRY_VERIFY(QFileInfo::exists(files.filePath("after-name.txt")));QVERIFY(!QFileInfo::exists(files.filePath("before-name.txt")));
    }
  }
  void asynchronousDirectoryNeverPublishesPartialChildBatches(){
    QTemporaryDir directory;QVERIFY(directory.isValid());
    QVERIFY(QDir(directory.path()).mkdir("Parent"));
    for(int row=0;row<800;++row)QVERIFY(QDir(directory.filePath("Parent")).mkdir(QString("Folder-%1").arg(row)));
    createFile(directory.filePath("Parent/size.bin"),QByteArray(1024*1024,'x'));
    FileBrowser browser;browser.resize(1000,650);browser.show();QVERIFY(QTest::qWaitForWindowExposed(&browser));
    QVERIFY(browser.navigate(directory.path()));auto *local=browser.localFiles();
    QTRY_VERIFY(local->isDirectoryLoaded(directory.path()));
    auto *tree=qobject_cast<FileTree *>(browser.activeView());QVERIFY(tree);
    QPersistentModelIndex parent=tree->model()->index(0,0,tree->rootIndex());QVERIFY(parent.isValid());
    bool partial=false,published=false;int batches=0,lateLayouts=0;
    connect(local,&FileDirectoryModel::directoryLoaded,&browser,[&](const QString &path){if(path==directory.filePath("Parent"))published=true;});
    connect(local,&QAbstractItemModel::layoutChanged,&browser,[&]{if(published)++lateLayouts;});
    connect(local,&QAbstractItemModel::rowsInserted,&browser,[&](const QModelIndex &sourceParent,int,int){
      if(local->filePath(sourceParent)!=directory.filePath("Parent"))return;
      ++batches;
      if(!local->isDirectoryLoaded(directory.filePath("Parent"))&&tree->model()->rowCount(parent)>0)partial=true;
    });
    tree->expand(parent);
    QTRY_VERIFY(local->isDirectoryLoaded(directory.filePath("Parent")));
    QTRY_COMPARE(tree->model()->rowCount(parent),801);QVERIFY(batches>0);
    QVERIFY2(!partial,"The view exposed an incomplete directory before directoryLoaded");
    QTest::qWait(40);
    QCOMPARE(lateLayouts,0);
  }
  void tileZoomChangesArtworkNotOnlyGridAndRespectsPaintClip(){
    FileModel model;FileBrowser browser(&model);browser.setMode(FileBrowser::Mode::Tiles);
    browser.resize(1000,650);browser.show();QVERIFY(QTest::qWaitForWindowExposed(&browser));
    for(int scale:{85,100,125,150,200}){
      Theme::setScalePercent(scale);
      const auto minimum=FileDelegate::tileMetrics(60),large=FileDelegate::tileMetrics(200);
      QVERIFY(large.artwork>minimum.artwork);QVERIFY(large.font.pointSizeF()>minimum.font.pointSizeF());
      auto *slider=browser.findChild<QSlider *>("browserZoom");QVERIFY(slider);QVERIFY(slider->hasTracking());
      slider->setSliderDown(true);
      for(int zoom=61;zoom<=200;++zoom){
        slider->setSliderPosition(zoom);
        QCOMPARE(browser.activeView()->property("fileZoom").toInt(),zoom);
        const auto font=FileDelegate::tileMetrics(zoom).font;
        QVERIFY(font.pointSizeF()>FileDelegate::tileMetrics(zoom-1).font.pointSizeF());
        QCOMPARE(font.hintingPreference(),Theme::font(12).hintingPreference());
      }
      slider->setSliderDown(false);
      QCOMPARE(slider->maximum(),FileDelegate::TileMaximumZoom);
      browser.setZoom(FileDelegate::TileMaximumZoom);
      const auto saved=browser.retirementState();QCOMPARE(saved.tileZoom,FileDelegate::TileMaximumZoom);
      browser.setMode(FileBrowser::Mode::Tree);browser.setMode(FileBrowser::Mode::Tiles);
      QCOMPARE(browser.activeView()->property("fileZoom").toInt(),FileDelegate::TileMaximumZoom);
      browser.restoreState(saved);QCOMPARE(browser.activeView()->property("fileZoom").toInt(),FileDelegate::TileMaximumZoom);
      QVERIFY(large.grid.width()<=Theme::dp(130));
      browser.setZoom(200);auto *view=qobject_cast<FileTiles *>(browser.activeView());QVERIFY(view);
      QVERIFY(!view->gridSize().isValid());QCOMPARE(view->property("fileTileCellWidth").toInt(),FileTiles::minimumCellForWidth(view->viewport()->width(),200).width());
      auto index=view->model()->index(0,view->modelColumn());QVERIFY(index.isValid());
      const auto body=FileDelegate::itemContentRect(view,index);
      QVERIFY(body.height()>=large.artwork+2*large.padding+large.gap+QFontMetrics(large.font).height());
      QImage image(500,300,QImage::Format_ARGB32_Premultiplied);const QColor sentinel(251,0,179);image.fill(sentinel);
      QPainter painter(&image);const QRect clip(80,50,7,7);painter.setClipRect(clip);
      QStyleOptionViewItem option;option.widget=view;option.rect=QRect(0,0,300,200);
      option.state=QStyle::State_Selected;FileDelegate delegate;delegate.paint(&painter,option,index);painter.end();
      for(int y=0;y<image.height();++y)for(int x=0;x<image.width();++x)if(!clip.contains(x,y))QCOMPARE(image.pixelColor(x,y),sentinel);
    }
    for(auto mode:{FileBrowser::Mode::Details,FileBrowser::Mode::Tree}){
      browser.setMode(mode);auto *view=browser.activeView();
      for(int column=0;column<view->model()->columnCount();++column){
        const auto index=view->model()->index(0,column);QVERIFY(index.isValid());
        QImage image(500,120,QImage::Format_ARGB32_Premultiplied);const QColor sentinel(251,0,179);image.fill(sentinel);
        QPainter painter(&image);const QRect damage(80,20,7,7);painter.setClipRect(damage);
        QStyleOptionViewItem option;option.widget=view;option.rect=QRect(0,0,300,80);option.state=QStyle::State_Selected;
        FileDelegate delegate;delegate.paint(&painter,option,index);painter.end();
        for(int y=0;y<image.height();++y)for(int x=0;x<image.width();++x)if(!damage.contains(x,y))QCOMPARE(image.pixelColor(x,y),sentinel);
      }
    }
    Theme::setScalePercent(100);
  }
  void userRefreshWaitsForEnumerationAndAggregatesReceipts(){
    QTemporaryDir dir;QVERIFY(dir.isValid());createFile(dir.filePath("before.txt"));
    FileBrowser browser;browser.resize(1000,600);browser.show();QVERIFY(QTest::qWaitForWindowExposed(&browser));
    QVERIFY(browser.navigate(dir.path()));auto *files=browser.localFiles();
    QTRY_VERIFY(files->isDirectoryLoaded(dir.path()));
    QVERIFY(!browser.findChild<QObject *>("sharedCommandToast"));
    files->setWatchingEnabled(false);
    const auto rootBefore=files->rootPath();
    createFile(dir.filePath("after.txt"));
    QSignalSpy completed(files,&LocalFiles::directoryReloaded);
    QList<QList<QVariant>> requested;
    connect(files,&LocalFiles::directoryReloaded,&browser,[&](const QString &path,bool ok,int count){if(count)requested.append({path,ok,count});});
    auto *action=browser.findChild<QAction *>("browserRefresh");QVERIFY(action);
    action->trigger();action->trigger();action->trigger();
    QVERIFY(!browser.findChild<QObject *>("sharedCommandToast"));
    QTRY_COMPARE(requested.size(),1);QCOMPARE(requested.at(0).at(1).toBool(),true);QCOMPARE(requested.at(0).at(2).toInt(),3);
    QTRY_COMPARE(files->rowCount(files->index(dir.path())),2);
    QCOMPARE(files->rootPath(),rootBefore);
    QVERIFY(!browser.findChild<QLabel *>("sharedToastRepeat"));
    QPointer<QObject> toast=browser.findChild<QObject *>("sharedCommandToast");browser.refresh();
    QCOMPARE(browser.findChild<QObject *>("sharedCommandToast"),toast.data());
    files->reloadDirectory(dir.filePath("missing"));QTRY_COMPARE(requested.size(),2);QCOMPARE(requested.last().at(1).toBool(),false);
  }
  void delayedRefreshFailureIsReplacedBySuccess(){
    QTemporaryDir directory;FileBrowser browser;browser.resize(900,600);browser.show();QVERIFY(QTest::qWaitForWindowExposed(&browser));
    QVERIFY(browser.navigate(directory.path()));auto *files=browser.localFiles();QTRY_VERIFY(files->isDirectoryLoaded(directory.path()));
    const auto path=directory.path();emit files->directoryReadStarted(path);
    auto *stack=browser.findChild<QObject *>("sharedToastStack",Qt::FindDirectChildrenOnly);QVERIFY(stack);
    QElapsedTimer deadline;deadline.start();
    QPointer<QWidget> toast;QTRY_VERIFY((toast=browser.findChild<QWidget *>("sharedToastSurface"))&&toast->isVisible());
    QVERIFY(deadline.elapsed()>=900);QVERIFY(deadline.elapsed()<3000);
    QPointer<QLabel> text=toast->findChild<QLabel *>("sharedToastText");QVERIFY(text);
    QCOMPARE(text->text(),QString::fromUtf16(u"\u6682\u65f6\u65e0\u6cd5\u8bbf\u95ee\u6b64\u4f4d\u7f6e\uff0c\u6b63\u5728\u7ee7\u7eed\u5c1d\u8bd5"));
    emit files->directoryReloaded(path,true,1);
    QTRY_VERIFY(text&&text->text()==QString::fromUtf16(u"\u5237\u65b0\u6210\u529f"));
    QCOMPARE(browser.findChildren<QWidget *>("sharedToastSurface").size(),1);QVERIFY(!toast->findChild<QLabel *>("sharedToastRepeat"));
  }
  void ordinaryTreeEnumerationDoesNotAnnounceRefreshSuccess(){
    QTemporaryDir directory;QVERIFY(QDir(directory.path()).mkpath("child"));FileBrowser browser;browser.resize(900,600);browser.show();QVERIFY(QTest::qWaitForWindowExposed(&browser));
    QVERIFY(browser.navigate(directory.path()));auto *files=browser.localFiles();QTRY_VERIFY(files->isDirectoryLoaded(directory.path()));
    const auto child=directory.filePath("child");emit files->directoryReadStarted(child);emit files->directoryReloaded(child,true,1);
    QTest::qWait(1200);QVERIFY(!browser.findChild<QObject *>("sharedCommandToast"));
  }
  void failedTreeDisclosureReportsOnce(){verifyFailedTreeDisclosureReportsOnce();}
  void directoryReceiptCannotDowngradeKnownPathSpelling(){verifyDirectoryReceiptPreservesPathSpelling();}
  void completedDirectoryReadCancelsItsDelayedFailure(){
    QTemporaryDir directory;FileBrowser browser;browser.resize(900,600);browser.show();QVERIFY(QTest::qWaitForWindowExposed(&browser));
    auto *files=browser.localFiles();emit files->directoryReadStarted(directory.path());
    emit files->directoryReloaded(directory.path(),true,0);
    QTest::qWait(1200);QVERIFY(!browser.findChild<QObject *>("sharedCommandToast"));
  }
  void passiveDirectoryFailureIsSilentAndExplicitFailuresStillAggregate(){verifyPassiveAndExplicitDirectoryFailures();}
  void unchangedDirectoryRefreshStillCompletesAndReportsSuccess(){
    QTemporaryDir directory;FileBrowser browser;browser.resize(1000,650);browser.show();QVERIFY(QTest::qWaitForWindowExposed(&browser));
    auto path=directory.path();
#ifdef Q_OS_WIN
    path=path.toCaseFolded();
#endif
    QVERIFY(browser.navigate(path));auto *local=browser.localFiles();QTRY_VERIFY(local->isDirectoryLoaded(path));
    QList<QList<QVariant>> done;connect(local,&LocalFiles::directoryReloaded,&browser,[&](const QString &path,bool ok,int count){if(count)done.append({path,ok,count});});auto *action=browser.findChild<QAction *>("browserRefresh");QVERIFY(action);
    QAbstractButton *button=nullptr;for(auto *candidate:browser.findChildren<QAbstractButton *>())if(candidate->toolTip()==action->toolTip())button=candidate;QVERIFY(button);
    for(auto mode:{FileBrowser::Mode::Tree,FileBrowser::Mode::Details,FileBrowser::Mode::Tiles}){
      browser.setMode(mode);const int before=done.size();click(button,button->rect().center());QTRY_COMPARE(done.size(),before+1);
      QVERIFY(done.last().at(1).toBool());auto *toast=browser.findChild<QWidget *>("sharedToastSurface");QVERIFY(toast);QVERIFY(toast->isVisible());
      QCOMPARE(toast->findChild<QLabel *>("sharedToastText")->text(),QString::fromUtf16(u"\u5237\u65b0\u6210\u529f"));
    }
    QVERIFY(browser.navigate({}));const int before=done.size();action->trigger();QTRY_COMPARE(done.size(),before+1);QVERIFY(browser.findChild<QObject *>("sharedCommandToast"));
  }
  void detailsAdaptersUseIdenticalSelectedRowGaps(){
    QTemporaryDir temporary;QVERIFY(temporary.isValid());createFile(temporary.filePath("a.zip"));createFile(temporary.filePath("b.zip"));
    FileModel sample;LocalFiles local;
    FileTable example(&sample),real(static_cast<QAbstractItemModel *>(&local));
    example.resize(1000,500);real.resize(1000,500);example.show();real.show();
    QVERIFY(QTest::qWaitForWindowExposed(&example));QVERIFY(QTest::qWaitForWindowExposed(&real));
    real.setDirectory(temporary.path());QTRY_COMPARE(real.model()->rowCount(real.rootIndex()),2);
    for(auto *view:{&example,&real}){
      view->selectAll();QCoreApplication::processEvents();
      const auto actual=view->viewport()->grab().toImage();const auto ratio=actual.devicePixelRatio();
      QImage expected(actual.size(),QImage::Format_ARGB32_Premultiplied);expected.setDevicePixelRatio(ratio);expected.fill(Theme::surface);
      {QPainter p(&expected);for(int row=0;row<2;++row){const auto cell=view->visualRect(view->model()->index(row,view==&example?1:0,view->rootIndex()));PixelPaint::menuRow(p,QRectF(0,cell.top(),view->viewport()->width(),cell.height()),true,false);}}
      for(int row=0;row<2;++row){const auto cell=view->visualRect(view->model()->index(row,view==&example?1:0,view->rootIndex()));for(int y:{cell.top(),cell.bottom()}){const QPoint point(qRound(view->viewport()->width()/2.*ratio),qRound(y*ratio));QCOMPARE(actual.pixelColor(point),expected.pixelColor(point));}}
    }
  }
  void sortCommandOnlyOccupiesHeaderlessViews(){
    FileBrowser browser;auto *action=new QAction("SortAlternative",&browser);browser.addCommand(action,false,FileBrowser::CommandRole::HeaderAlternative);
    browser.resize(1100,650);browser.show();QVERIFY(QTest::qWaitForWindowExposed(&browser));
    QAbstractButton *button=nullptr;for(auto *candidate:browser.findChildren<QAbstractButton *>())if(candidate->text()==action->text())button=candidate;
    QVERIFY(button);
    for(auto mode:{FileBrowser::Mode::Details,FileBrowser::Mode::Tree,FileBrowser::Mode::Tiles,FileBrowser::Mode::Details}){browser.setMode(mode);QCoreApplication::processEvents();QCOMPARE(button->isVisible(),mode==FileBrowser::Mode::Tiles);}
  }
  void browserStateNeverInsertsAStatusRow(){
    QTemporaryDir temporary;QVERIFY(temporary.isValid());QVERIFY(QDir(temporary.path()).mkpath("Folder"));
    FileBrowser browser;browser.resize(1100,650);browser.show();QVERIFY(QTest::qWaitForWindowExposed(&browser));
    QVERIFY(!browser.findChild<QWidget *>("browserEmpty"));
    QVERIFY(browser.navigate(temporary.path()));const auto top=browser.activeView()->y();
    QTRY_VERIFY(browser.localFiles()->isDirectoryLoaded(temporary.path()));QCOMPARE(browser.activeView()->y(),top);
    QVERIFY(browser.setFilter("no-such-name"));QCoreApplication::processEvents();QCOMPARE(browser.activeView()->y(),top);
    QVERIFY(browser.setFilter({}));QCoreApplication::processEvents();QCOMPARE(browser.activeView()->y(),top);
  }
  void localColumnBudgetKeepsTypeCompactAndDateVisible(){
    QTemporaryDir directory;FileBrowser::State initial;initial.directory=directory.path();
    FileBrowser browser(nullptr,nullptr,FileBrowser::Presentation::Browser,&initial);browser.resize(1000,650);browser.show();QVERIFY(QTest::qWaitForWindowExposed(&browser));
    for(auto mode:{FileBrowser::Mode::Details,FileBrowser::Mode::Tree}){
      browser.setMode(mode);auto *view=browser.activeView();
      auto *header=mode==FileBrowser::Mode::Tree?static_cast<FileTree *>(view)->header():static_cast<FileTable *>(view)->horizontalHeader();
      QVERIFY(header->isSectionHidden(2));header->showSection(2);header->setProperty("fileColumnRatios",QVariantList{.50,.14,.13,.23});
      FileTable::fitColumns(header,view->viewport()->width());
      QVERIFY(header->sectionSize(2)<=Theme::dp(150));
      const auto ratios=header->property("fileColumnRatios").toList();
      QCOMPARE(ratios,QVariantList({.50,.14,.13,.23}));
      header->setProperty("fileColumnRatios",QVariantList{.8,.1,.09,.01});
      for(int width:{900,650,440}){
        browser.resize(width,650);QCoreApplication::processEvents();
        FileTable::fitColumns(header,view->viewport()->width());
        QVERIFY(header->length()<=view->viewport()->width());
        QVERIFY(header->sectionSize(3)>=QFontMetrics(header->font()).horizontalAdvance("2026-10-24 23:59")+Theme::dp(16));
      }
    }
  }
  void treeCheckPrecedesNativeDisclosureAndKeyboardStillExpands(){
    FileModel source;const auto folder=source.addFolder("Folder");source.addFolder("Nested",folder);
    FileBrowser browser(&source);browser.setMode(FileBrowser::Mode::Tree);browser.resize(1100,650);browser.show();QVERIFY(QTest::qWaitForWindowExposed(&browser));
    auto *tree=static_cast<FileTree *>(browser.activeView());auto *projection=dynamic_cast<FileHierarchy *>(browser.findChild<QAbstractItemModel *>("fileHierarchy"));
    const auto index=static_cast<QSortFilterProxyModel *>(tree->model())->mapFromSource(projection->indexForId(folder));
    const auto cell=tree->visualRect(index);const auto check=FileDelegate::selectionIndicatorRect(tree,index);
    QVERIFY(check.right()<cell.left());
    click(tree->viewport(),check.center());QCOMPARE(browser.selectedIds(),QStringList{folder});QVERIFY(!tree->isExpanded(index.siblingAtColumn(0)));
    click(tree->viewport(),QPoint(cell.left()+tree->indentation()/2,cell.center().y()));QVERIFY(tree->isExpanded(index.siblingAtColumn(0)));QCOMPARE(browser.selectedIds(),QStringList{folder});
    tree->setCurrentIndex(index);tree->setFocus();QTest::keyClick(tree,Qt::Key_Left);QVERIFY(!tree->isExpanded(index.siblingAtColumn(0)));
    QTest::keyClick(tree,Qt::Key_Right);QVERIFY(tree->isExpanded(index.siblingAtColumn(0)));
  }
  void rowWhitespaceClickKeepsNativeModifiersWithoutStartingABand(){
    QTemporaryDir temporary;QVERIFY(temporary.isValid());for(const auto &name:{"a.txt","b.txt","c.txt"})createFile(temporary.filePath(name));
    FileBrowser browser;browser.resize(1100,650);browser.show();QVERIFY(QTest::qWaitForWindowExposed(&browser));QVERIFY(browser.navigate(temporary.path()));
    QTRY_COMPARE(browser.localFiles()->rowCount(browser.localFiles()->index(temporary.path())),3);
    for(auto mode:{FileBrowser::Mode::Details,FileBrowser::Mode::Tree,FileBrowser::Mode::Tiles}){
      browser.setMode(mode);browser.clearSelection();auto *view=browser.activeView();QCoreApplication::processEvents();
      const auto point=[&](int row){const auto index=view->model()->index(row,0,view->rootIndex());const auto rect=view->visualRect(index);return mode==FileBrowser::Mode::Tiles?FileDelegate::itemContentRect(view,index).center():QPoint(FileDelegate::nameTextRect(view,index).center().x(),rect.center().y());};
      QSignalSpy clicked(view,&QAbstractItemView::clicked);
      click(view->viewport(),point(0));QCOMPARE(browser.selectedIds().size(),1);QCOMPARE(clicked.size(),1);
      QVERIFY(!view->viewport()->findChild<QWidget *>("sharedSelectionBand"));
      click(view->viewport(),point(1),Qt::ControlModifier);QCOMPARE(browser.selectedIds().size(),2);
      click(view->viewport(),point(0),Qt::ControlModifier);QCOMPARE(browser.selectedIds().size(),1);
      browser.clearSelection();click(view->viewport(),point(0));click(view->viewport(),point(2),Qt::ShiftModifier);QCOMPARE(browser.selectedIds().size(),3);
      const auto body=view->property("fileBodySlot").toRect();const int bottom=view->viewport()->mapFrom(view,QPoint(0,body.height())).y();
      const QPoint blank(view->viewport()->width()-Theme::dp(20),bottom-Theme::dp(12));QVERIFY(!view->indexAt(blank).isValid());
      click(view->viewport(),blank);QVERIFY(browser.selectedIds().isEmpty());
    }
  }
  void listArtworkAndHitSlotsShareZoom(){
    FileModel source;FileTable table(&source);table.resize(1100,600);table.show();
    QVERIFY(QTest::qWaitForWindowExposed(&table));
    QList<int> heights;
    for(int zoom:{80,160}){
      table.setZoom(zoom);QCoreApplication::processEvents();
      const auto cell=table.visualRect(table.model()->index(0,FileModel::Name));
      const auto image=table.viewport()->grab().toImage();const auto ratio=image.devicePixelRatio();
      QImage background(image.size(),QImage::Format_ARGB32_Premultiplied);background.setDevicePixelRatio(ratio);background.fill(Qt::transparent);
      {QPainter painter(&background);Surface::paintBackground(painter,table.viewport()->rect(),table.viewport());}
      const auto area=QRect(cell.left(),cell.top(),Theme::dp(45)*zoom/100,cell.height());
      QRect artwork;
      for(int y=qRound((area.top()+Theme::dp(2))*ratio);y<qRound((area.bottom()-Theme::dp(2))*ratio);++y)
        for(int x=qRound(area.left()*ratio);x<qRound((area.right()+1)*ratio);++x){
          const auto color=image.pixelColor(x,y),base=background.pixelColor(x,y);
          if(qAbs(color.red()-base.red())+qAbs(color.green()-base.green())+qAbs(color.blue()-base.blue())>24)artwork|=QRect(x,y,1,1);
        }
      QVERIFY(!artwork.isEmpty());heights.append(artwork.height());
      const auto slot=FileDelegate::inlineActionRect(cell,0,zoom);
      QCOMPARE(slot.width(),Theme::dp(28*zoom/100.));
      QCOMPARE(FileDelegate::selectionIndicatorRect(&table,table.model()->index(0,FileModel::Selection)).width(),Theme::dp(20*zoom/100.));
    }
    QVERIFY(heights[1]>=heights[0]*1.8);
  }
  void expandedEmptyNameIsPresentationOnlyAndIgnoresFilters(){
    FileModel source;const auto id=source.addFolder("Empty");FileHierarchy hierarchy(&source);
    FileViewFilter filter;filter.setSourceModel(&hierarchy);FileTree tree(&filter);
    tree.resize(900,500);tree.show();QVERIFY(QTest::qWaitForWindowExposed(&tree));
    const auto index=filter.mapFromSource(hierarchy.indexForId(id));
    tree.setExpanded(index.siblingAtColumn(0),true);
    QCOMPARE(FileDelegate::displayName(&tree,index),QString("Empty")+QString::fromUtf16(u"\uff08\u7a7a\uff09"));
    QCOMPARE(index.data().toString(),QString("Empty"));
    const auto disclosure=FileDelegate::disclosureRect(&tree,index);QVERIFY(!disclosure.isEmpty());
    QVERIFY(FileDelegate::contentHit(&tree,disclosure.center()));
    m_input.activate(tree.windowHandle());
    m_input.mouse(tree.windowHandle(),QEvent::MouseMove,tree.viewport()->mapTo(&tree,disclosure.center()));
    QCOMPARE(tree.viewport()->cursor().shape(),Qt::PointingHandCursor);
    tree.setExpanded(index.siblingAtColumn(0),false);
    QCOMPARE(FileDelegate::displayName(&tree,index),QString("Empty"));
    QCOMPARE(FileDelegate::selectionIndicatorRect(&tree,index).width(),Theme::dp(16));
    const auto parent=source.addFolder("Parent");source.addFolder("HiddenChild",parent);
    QVERIFY(filter.setQuery("Parent"));
    const auto filtered=filter.mapFromSource(hierarchy.indexForId(parent));
    tree.setExpanded(filtered.siblingAtColumn(0),true);
    QVERIFY(tree.isExpanded(filtered.siblingAtColumn(0)));
    QCOMPARE(filter.rowCount(filtered.siblingAtColumn(0)),0);
    QCOMPARE(FileDelegate::displayName(&tree,filtered),QString("Parent"));
  }
  void searchAccessoryAndToolbarHaveBoundedGeometry() {
    FileModel source;FileBrowser browser(&source);browser.resize(1200,700);browser.show();
    QVERIFY(QTest::qWaitForWindowExposed(&browser));
    auto *search=browser.findChild<QLineEdit *>("browserSearch");QVERIFY(search);
    auto *button=search->findChild<QAbstractButton *>("browserFilterButton");QVERIFY(button);
    QVERIFY(search->rect().contains(button->geometry()));
    QVERIFY(search->textMargins().right()>=button->width());
    QVERIFY(button->text().isEmpty());
    auto *fields=search->parentWidget();
    QVERIFY(fields->height()<=Theme::actionHeight()+Theme::dp(8));
    QCOMPARE(browser.activeView()->y()-fields->geometry().bottom()-1,Theme::dp(4));
    auto *footer=browser.findChild<SegmentedControl *>("browserModes")->parentWidget()->parentWidget();
    QCOMPARE(footer->y()-browser.activeView()->property("fileBodySlot").toRect().bottom()-1,Theme::dp(4));
    click(button,button->rect().center());
    QTRY_VERIFY(browser.findChild<QMenu *>()&&browser.findChild<QMenu *>()->isVisible());
  }
  void breadcrumbModelHandoffPreservesButtonsAndScroll() {
    QStandardItemModel snapshot,native;
    for(auto *model:{&snapshot,&native}) {
      for(int i=0;i<12;++i){
        auto *item=new QStandardItem("Directory"+QString::number(i));
        item->setData("stable-directory"+QString::number(i),FileModel::IdentityRole);model->appendRow(item);
      }
    }
    const auto ancestors=[](QStandardItemModel &model){QModelIndexList result;for(int i=0;i<model.rowCount();++i)result.append(model.index(i,0));return result;};
    PathBar path;path.setFixedWidth(220);path.resize(220,Theme::actionHeight());
    path.setPath(&snapshot,ancestors(snapshot),"Computer");path.show();
    QVERIFY(QTest::qWaitForWindowExposed(&path));QCoreApplication::processEvents();
    auto *scroll=path.findChild<QScrollArea *>("breadcrumbScroll");QVERIFY(scroll);
    QTRY_VERIFY(scroll->horizontalScrollBar()->maximum()>0);
    scroll->horizontalScrollBar()->setValue(7);
    QPointer<QAbstractButton> button=path.findChild<QAbstractButton *>("pathSegment-stable-directory0");QVERIFY(button);
    const QRect geometry=button->geometry();
    path.setPath(&native,ancestors(native),"Computer");
    QVERIFY2(button,"An unchanged address must not recreate its controls on model handoff");
    QCOMPARE(button->geometry(),geometry);QCOMPARE(scroll->horizontalScrollBar()->value(),7);
    QCoreApplication::processEvents();QCOMPARE(button->geometry(),geometry);
    QCOMPARE(scroll->horizontalScrollBar()->value(),7);
    path.hide();path.show();path.settleLayout();
    const auto restored=button->mapTo(&path,QPoint());
    const int offset=scroll->horizontalScrollBar()->value();
    QCoreApplication::processEvents();QCOMPARE(button->mapTo(&path,QPoint()),restored);
    QCOMPARE(scroll->horizontalScrollBar()->value(),offset);
    for(int width:{350,180,400}){
      path.setFixedWidth(width);path.settleLayout();
      const auto position=button->mapTo(&path,QPoint());
      QCoreApplication::processEvents();QCOMPARE(button->mapTo(&path,QPoint()),position);
    }
  }
  void breadcrumbEditorAndWheelShareOneAddressRow() {
    QTemporaryDir temporary;QVERIFY(temporary.isValid());QDir root(temporary.path());
    const QString relative="LongParentDirectory/SecondLongDirectory/ThirdLongDirectory/FinalDirectory";QVERIFY(root.mkpath(relative));
    FileBrowser browser;browser.resize(1050,650);browser.show();QVERIFY(QTest::qWaitForWindowExposed(&browser));QVERIFY(browser.navigate(root.filePath(relative)));
    auto *path=browser.findChild<PathBar *>();QVERIFY(path);auto *editor=path->editor();QVERIFY(!editor->isVisible());
    auto *scroll=path->findChild<QScrollArea *>("breadcrumbScroll");QVERIFY(scroll);QCoreApplication::processEvents();
    for(auto *button:path->findChildren<QAbstractButton *>()){
      QVERIFY(button->toolTip().isEmpty());
      QHelpEvent help(QEvent::ToolTip,button->rect().center(),button->mapToGlobal(button->rect().center()));
      QVERIFY(QApplication::sendEvent(button,&help));
    }
    QTRY_VERIFY(scroll->horizontalScrollBar()->maximum()>0);scroll->horizontalScrollBar()->setValue(0);
    auto *editSpace=path->findChild<QWidget *>("breadcrumbEditSpace");QVERIFY(editSpace);
    QCOMPARE(editSpace->width(),Theme::dp(24));QVERIFY(editSpace->isVisible());
    click(editSpace,editSpace->rect().center());QVERIFY(editor->isVisible());QVERIFY(!editSpace->isVisible());
    path->setEditing(false);QVERIFY(editSpace->isVisible());
    const QPoint local(10,10);QWheelEvent wheel(local,scroll->viewport()->mapToGlobal(local),{},QPoint(0,-120),{},Qt::NoModifier,Qt::NoScrollPhase,false);
    QApplication::sendEvent(scroll->viewport(),&wheel);QTRY_VERIFY(scroll->horizontalScrollBar()->value()>0);
    QVERIFY(!path->findChild<QAbstractButton *>("pathEditButton"));
    browser.activeView()->setFocus();QTest::keyClick(browser.activeView(),Qt::Key_L,Qt::ControlModifier);QVERIFY(editor->isVisible());QVERIFY(!scroll->isVisible());
    QCOMPARE(QDir::fromNativeSeparators(editor->text()),root.filePath(relative));QCOMPARE(editor->selectedText(),editor->text());
    editor->setText("missing");QTest::keyClick(editor,Qt::Key_Escape);QVERIFY(!editor->isVisible());QVERIFY(scroll->isVisible());
    browser.activeView()->setFocus();QTest::keyClick(browser.activeView(),Qt::Key_L,Qt::ControlModifier);QCOMPARE(QDir::fromNativeSeparators(editor->text()),root.filePath(relative));
    editor->setText(root.path());QTest::keyClick(editor,Qt::Key_Return);QTRY_COMPARE(browser.directory(),root.path());QVERIFY(!editor->isVisible());
    QVERIFY(browser.navigate({}));QCoreApplication::processEvents();auto *last=path->findChild<QAbstractButton *>("pathSegment-");QVERIFY(last);
    const QPoint blank=last->mapTo(scroll->viewport(),QPoint(last->width()+10,last->height()/2));QVERIFY(scroll->viewport()->rect().contains(blank));
    click(scroll->viewport(),blank);QVERIFY(editor->isVisible());QCOMPARE(editor->selectedText(),editor->text());
  }
  void circularSelectionUsesPaintedVisibleItemsInEveryMode() {
    QTemporaryDir temporary;QVERIFY(temporary.isValid());createFile(temporary.filePath("a.txt"));createFile(temporary.filePath("b.txt"));
    FileBrowser browser;browser.resize(1100,650);browser.show();QVERIFY(QTest::qWaitForWindowExposed(&browser));QVERIFY(browser.navigate(temporary.path()));
    QTRY_COMPARE(browser.localFiles()->rowCount(browser.localFiles()->index(temporary.path())),2);
    for(auto mode:{FileBrowser::Mode::Details,FileBrowser::Mode::Tree,FileBrowser::Mode::Tiles}){
      browser.setMode(mode);browser.clearSelection();auto *view=browser.activeView();QCoreApplication::processEvents();
      const auto first=view->model()->index(0,0,view->rootIndex()),second=view->model()->index(1,0,view->rootIndex());
      const auto a=FileDelegate::selectionIndicatorRect(view,first),b=FileDelegate::selectionIndicatorRect(view,second);QVERIFY(!a.isEmpty());QVERIFY(!b.isEmpty());
      click(view->viewport(),a.center());QCOMPARE(browser.selectedIds().size(),1);
      click(view->viewport(),b.center());QCOMPARE(browser.selectedIds().size(),2);
      click(view->viewport(),a.center());QCOMPARE(browser.selectedIds().size(),1);
      QVERIFY(view->viewport()->findChildren<QCheckBox *>().isEmpty());
      QVERIFY(view->viewport()->findChildren<QWidget *>().size()<20);
      const auto raster=view->viewport()->grab().toImage();const QPoint point(qRound(b.center().x()*raster.devicePixelRatio()),qRound((b.top()+4)*raster.devicePixelRatio()));
      const auto color=raster.pixelColor(point);
      QVERIFY(qAbs(color.red()-Theme::accent.red())<=1&&qAbs(color.green()-Theme::accent.green())<=1&&qAbs(color.blue()-Theme::accent.blue())<=1);
    }
  }
  void directoryFiltersNeverReplaceCurrentRoot() {
    QTemporaryDir temporary;QVERIFY(temporary.isValid());QDir root(temporary.path());QVERIFY(root.mkpath("Parent/Folder"));createFile(root.filePath("Parent/keep.txt"));createFile(root.filePath("Parent/other.bin"));
    FileBrowser browser;browser.resize(1100,700);browser.show();QVERIFY(QTest::qWaitForWindowExposed(&browser));QVERIFY(browser.navigate(root.filePath("Parent")));
    QTRY_COMPARE(browser.localFiles()->rowCount(browser.localFiles()->index(root.filePath("Parent"))),3);
    for(auto mode:{FileBrowser::Mode::Details,FileBrowser::Mode::Tree,FileBrowser::Mode::Tiles}){
      browser.setMode(mode);QVERIFY(browser.setFilter("keep"));QPointer<QAbstractItemView> view;
      QTRY_COMPARE((view=browser.activeView())->model()->rowCount(view->rootIndex()),1);
      QCOMPARE(browser.directory(),root.filePath("Parent"));
      if(mode==FileBrowser::Mode::Tree)QVERIFY(!view->rootIndex().isValid());
      else QCOMPARE(view->rootIndex().data(FileModel::IdentityRole).toString(),root.filePath("Parent"));
      QCOMPARE(view->model()->index(0,0,view->rootIndex()).data(FileModel::IdentityRole).toString(),root.filePath("Parent/keep.txt"));
      QVERIFY(browser.setFilter({},false));QVERIFY(browser.setConstraints(2,{},{}));QTRY_COMPARE((view=browser.activeView())->model()->rowCount(view->rootIndex()),1);
      QVERIFY(browser.setConstraints(0,{},{}));
    }
    auto *address=browser.findChild<QLineEdit *>("browserAddress");QVERIFY(dynamic_cast<TextInput *>(address));
    address->setText("Folder");QTest::keyClick(address,Qt::Key_Return);QTRY_COMPARE(browser.directory(),root.filePath("Parent/Folder"));
    address->setText(QUrl::fromLocalFile(root.filePath("Parent")).toString());QTest::keyClick(address,Qt::Key_Return);QTRY_COMPARE(browser.directory(),root.filePath("Parent"));
    address->setText(root.filePath("missing"));QTest::keyClick(address,Qt::Key_Return);QTRY_COMPARE(browser.directory(),root.filePath("missing"));
  }
  void selectionModifiersExpansionAndEdgeScrollShareOwner() {
    FileModel source;const auto folder=source.addFolder("Folder"),nested=source.addFolder("Nested",folder);
    FileBrowser browser(&source);browser.resize(1000,650);browser.setMode(FileBrowser::Mode::Tree);browser.show();QVERIFY(QTest::qWaitForWindowExposed(&browser));
    auto *tree=qobject_cast<FileTree *>(browser.activeView());auto *projection=dynamic_cast<FileHierarchy *>(browser.findChild<QAbstractItemModel *>("fileHierarchy"));
    auto *proxy=qobject_cast<QSortFilterProxyModel *>(tree->model());QVERIFY(proxy);const auto parent=proxy->mapFromSource(projection->indexForId(folder,0));
    QVERIFY(!proxy->flags(parent).testFlag(Qt::ItemNeverHasChildren));
    tree->setExpanded(parent,true);QVERIFY(tree->isExpanded(parent));
    const auto child=proxy->mapFromSource(projection->indexForId(nested,FileModel::Name));QVERIFY(tree->visualRect(child).isValid());
    const auto id=source.entry(0).id;browser.selectIds({id,folder});
    const auto hit=tree->visualRect(proxy->mapFromSource(projection->indexForId(folder))).topLeft()+QPoint(35,12);
    const auto point=tree->viewport()->mapTo(&browser,hit);
    m_input.mouse(browser.windowHandle(),QEvent::MouseButtonPress,point,Qt::LeftButton,Qt::LeftButton);QCOMPARE(browser.selectedIds().size(),2);
    m_input.mouse(browser.windowHandle(),QEvent::MouseButtonRelease,point,Qt::LeftButton,{});
    QVector<FileEntry> many;for(int i=0;i<200;++i)many.append({QString("file-%1").arg(i),"Today",{},1,false});source.appendBatch(many);
    browser.setMode(FileBrowser::Mode::Tiles);auto *view=browser.activeView();QCoreApplication::processEvents();
    view->verticalScrollBar()->setValue(0);
    m_input.activate(browser.windowHandle());
    const auto firstCell=view->visualRect(view->model()->index(0,FileModel::Name));
    const QPoint a=view->viewport()->mapTo(&browser,firstCell.bottomRight()-QPoint(2,2));
    const int bodyBottom=view->viewport()->mapFrom(view,QPoint(0,view->property("fileBodySlot").toRect().height())).y();
    const QPoint b=view->viewport()->mapTo(&browser,QPoint(10,bodyBottom-2));
    QCOMPARE(browser.childAt(a),view->viewport());QCOMPARE(browser.childAt(b),view->viewport());
    m_input.mouse(browser.windowHandle(),QEvent::MouseButtonPress,a,Qt::LeftButton,Qt::LeftButton);
    m_input.mouse(browser.windowHandle(),QEvent::MouseMove,b,Qt::NoButton,Qt::LeftButton);
    QVERIFY(view->viewport()->findChild<QWidget *>("sharedSelectionBand"));
    QTRY_VERIFY(view->verticalScrollBar()->value()>0);QVERIFY(browser.selectedIds().size()>1);
    m_input.mouse(browser.windowHandle(),QEvent::MouseButtonRelease,b,Qt::LeftButton,{});
    QVERIFY(!view->viewport()->findChild<QWidget *>("sharedSelectionBand"));
    const int scroll=view->verticalScrollBar()->value();QTest::qWait(80);QCOMPARE(view->verticalScrollBar()->value(),scroll);
  }
  void staleContextSnapshotCannotOperateOnReplacementRow() {
    FileModel source;FilesPage page(nullptr,&source);page.resize(1100,700);page.show();QVERIFY(QTest::qWaitForWindowExposed(&page));
    auto *browser=page.browser();browser->selectIds({source.entry(0).id});
    QMetaObject::invokeMethod(&page,[&]{
      auto *menu=qobject_cast<QMenu *>(QApplication::activePopupWidget());QVERIFY(menu);
      auto *remove=menu->findChild<QAction *>("deleteMenuSnapshot");QVERIFY(remove);
      QVERIFY(source.removeRow(0));remove->trigger();menu->close();
    },Qt::QueuedConnection);
    browser->moreRequested(page.mapToGlobal(QPoint(100,150)));
    QCOMPARE(source.rowCount(),2);
  }
  void tilesRemainResponsiveWithoutPerItemWidgets() {
    FileModel source;QVector<FileEntry> many;for(int i=0;i<1000;++i)many.append({QString("document-%1.txt").arg(i),"Today",{},1,false});source.appendBatch(many);
    FileHierarchy hierarchy(&source);FileTiles tiles(&hierarchy);tiles.show();QVERIFY(QTest::qWaitForWindowExposed(&tiles));
    for(int width:{420,800,1200})for(int zoom:{60,100,200,FileDelegate::TileMaximumZoom}){
      tiles.resize(width,450);tiles.setZoom(zoom);QCoreApplication::processEvents();
      QVERIFY(!tiles.gridSize().isValid());QVERIFY(tiles.property("fileTileCellWidth").toInt()>0);
      const auto first=tiles.visualRect(hierarchy.index(0,FileModel::Name)),second=tiles.visualRect(hierarchy.index(1,FileModel::Name));
      QVERIFY(!first.intersects(second));QVERIFY(tiles.viewport()->findChildren<QWidget *>().size()<20);
      tiles.scrollToBottom();QCoreApplication::processEvents();QVERIFY(tiles.viewport()->findChildren<QWidget *>().size()<20);
    }
  }
  void blanksAreBandsAndCancellationReclaimsThem() {
    FileModel source;source.setData(source.index(0,FileModel::Name),"short.txt",Qt::EditRole);
    FileBrowser browser(&source);browser.resize(1150,700);browser.show();QVERIFY(QTest::qWaitForWindowExposed(&browser));
    for(auto mode:{FileBrowser::Mode::Details,FileBrowser::Mode::Tree,FileBrowser::Mode::Tiles}){
      browser.setMode(mode);auto *view=browser.activeView();QCoreApplication::processEvents();
      const auto index=view->model()->index(0,FileModel::Name);const auto cell=view->visualRect(index);
      const QPoint blank=mode==FileBrowser::Mode::Tiles?cell.bottomRight()-QPoint(1,1):QPoint(cell.right()-2,cell.center().y());
      QVERIFY(!FileDelegate::contentHit(view,blank));
      const auto a=view->viewport()->mapTo(&browser,blank),b=a+QPoint(-30,30);
      m_input.mouse(browser.windowHandle(),QEvent::MouseButtonPress,a,Qt::LeftButton,Qt::LeftButton);
      m_input.mouse(browser.windowHandle(),QEvent::MouseMove,b,Qt::NoButton,Qt::LeftButton);
      QVERIFY(view->viewport()->findChild<QWidget *>("sharedSelectionBand"));
      QVERIFY(!browser.findChild<QWidget *>("fileTransferPreview"));
      QTest::keyClick(view,Qt::Key_Escape);
      QVERIFY(!view->viewport()->findChild<QWidget *>("sharedSelectionBand"));
      m_input.mouse(browser.windowHandle(),QEvent::MouseButtonRelease,b,Qt::LeftButton,{});
      m_input.mouse(browser.windowHandle(),QEvent::MouseMove,b+QPoint(10,10));
      QVERIFY(!view->viewport()->findChild<QWidget *>("sharedSelectionBand"));
      for(auto *band:view->findChildren<QRubberBand *>())QVERIFY(!band->isVisible());
    }
  }
  void filterDraftAndCompactHomeUseOneRow() {
    TemplateWindow window;window.resize(1200,800);window.showSavedState();QVERIFY(QTest::qWaitForWindowExposed(&window));
    auto *browser=window.findChild<FileBrowser *>();QVERIFY(browser);
    QVERIFY(!window.findChild<QWidget *>("pageHeader"));
    auto *open=browser->findChild<QAction *>("browserFilterAction");QVERIFY(open);open->trigger();
    auto *regex=browser->findChild<QCheckBox *>("browserRegex");QVERIFY(dynamic_cast<CheckBox *>(regex));QVERIFY(regex->isVisible());
    regex->setChecked(true);QVERIFY(!browser->state().regex);
    auto *apply=browser->findChild<QAction *>("browserFilterApply");auto *clear=browser->findChild<QAction *>("browserFilterClear");QVERIFY(apply);QVERIFY(clear);
    QList<QAbstractButton *> buttons;for(auto *button:browser->findChildren<QAbstractButton *>())if(button->text()==apply->text()||button->text()==clear->text())buttons.append(button);
    QCOMPARE(buttons.size(),2);QCOMPARE(buttons[0]->mapToGlobal(QPoint()).y(),buttons[1]->mapToGlobal(QPoint()).y());
    apply->trigger();QVERIFY(browser->state().regex);QCoreApplication::sendPostedEvents(nullptr,QEvent::DeferredDelete);
    QVERIFY(!browser->findChild<QCheckBox *>("browserRegex"));
    open->trigger();regex=browser->findChild<QCheckBox *>("browserRegex");QVERIFY(regex);regex->setChecked(false);
    auto *popup=qobject_cast<QWidget *>(regex->window());popup->close();QCoreApplication::sendPostedEvents(nullptr,QEvent::DeferredDelete);
    QVERIFY(browser->state().regex);
    auto *sort=window.findChild<QAction *>("sortAction");auto *commands=window.findChild<QAction *>("systemMenuAction");QVERIFY(sort);QVERIFY(commands);
    QAbstractButton *sortButton=nullptr,*menuButton=nullptr;
    for(auto *button:browser->findChildren<QAbstractButton *>()){if(button->text()==sort->text())sortButton=button;if(button->text()==commands->text())menuButton=button;}
    QVERIFY(sortButton);QVERIFY(menuButton);QCOMPARE(sortButton->parentWidget(),menuButton->parentWidget());
  }
  void galleryIncludesIconTextAndContentSizedSegments() {
    ComponentLibraryPage page(nullptr,0);page.resize(1000,700);page.show();QVERIFY(QTest::qWaitForWindowExposed(&page));
    QSet<QString> variants;for(auto *button:page.findChildren<QAbstractButton *>())if(button->property("catalogVariant").isValid())variants.insert(button->property("catalogVariant").toString());
    QCOMPARE(variants,QSet<QString>({"icon-text-plain","icon-text-primary","icon-text-outline","icon-text-border-only","icon-text-danger","selection-clear","hover-label-reveal","inline-confirmation","outline-only","two-line-trailing-command","secondary-secret-text","multiple-trailing-commands"}));
    page.setCurrentCategory(1);QCoreApplication::processEvents();auto *segments=page.findChild<SegmentedControl *>();QVERIFY(segments);
    auto *first=segments->findChild<QAbstractButton *>("segment-0"),*second=segments->findChild<QAbstractButton *>("segment-1");QVERIFY(first);QVERIFY(second);
    QCOMPARE(second->x(),first->geometry().right()+1);
    QCOMPARE(segments->layout()->contentsMargins(),QMargins(Theme::dp(3),Theme::dp(3),Theme::dp(3),Theme::dp(3)));
    QCOMPARE(first->width(),QFontMetrics(first->font()).horizontalAdvance(first->text())+2*Theme::dp(5));
    QCOMPARE(first->height(),Theme::dp(24));
    QCOMPARE(segments->width(),segments->sizeHint().width());
    QVERIFY(segments->width()<segments->parentWidget()->width());
  }
  void treeHoverIncludesDisclosureAndAllColumns() {
    FileModel source;const auto folder=source.addFolder("Folder");source.addFolder("Nested",folder);FileBrowser browser(&source);browser.setMode(FileBrowser::Mode::Tree);browser.resize(1100,650);browser.show();QVERIFY(QTest::qWaitForWindowExposed(&browser));
    auto *tree=qobject_cast<FileTree *>(browser.activeView());auto *projection=dynamic_cast<FileHierarchy *>(browser.findChild<QAbstractItemModel *>("fileHierarchy"));
    const auto index=static_cast<QSortFilterProxyModel *>(tree->model())->mapFromSource(projection->indexForId(folder));
    const auto cell=tree->visualRect(index);const QPoint sample(cell.left()-1,cell.center().y());
    m_input.mouse(browser.windowHandle(),QEvent::MouseMove,QPoint(2,browser.height()-2));QCoreApplication::processEvents();
    const auto before=tree->viewport()->grab().toImage();
    const auto point=tree->viewport()->mapTo(&browser,cell.center());m_input.mouse(browser.windowHandle(),QEvent::MouseMove,point);
    QCoreApplication::processEvents();const auto after=tree->viewport()->grab().toImage();
    QCOMPARE(tree->property("hoverFileIdentity").toString(),index.data(FileModel::IdentityRole).toString());
    const qreal dpr=after.devicePixelRatio();const QPoint pixel(qRound(sample.x()*dpr),qRound(sample.y()*dpr));
    QVERIFY(before.pixelColor(pixel)!=after.pixelColor(pixel));
    const QPoint draggable(cell.left()+Theme::dp(30),cell.center().y());
    m_input.mouse(browser.windowHandle(),QEvent::MouseMove,tree->viewport()->mapTo(&browser,draggable));
    QCOMPARE(tree->viewport()->cursor().shape(),Qt::OpenHandCursor);
    m_input.mouse(browser.windowHandle(),QEvent::MouseMove,tree->viewport()->mapTo(&browser,FileDelegate::selectionIndicatorRect(tree,index).center()));
    QCOMPARE(tree->viewport()->cursor().shape(),Qt::PointingHandCursor);
  }
  void dropScrollReprojectsAndNoDetachedShadowRemains() {
    FileModel source;QString destination;for(int i=0;i<80;++i){const auto id=source.addFolder(QString("Folder-%1").arg(i));if(!i)destination=id;}
    FileBrowser browser(&source);browser.setMode(FileBrowser::Mode::Tree);browser.resize(1100,650);browser.show();QVERIFY(QTest::qWaitForWindowExposed(&browser));
    auto *view=browser.activeView();const int baseline=browser.findChildren<QWidget *>("sharedSurfaceShadow").size();
    auto *projection=dynamic_cast<FileHierarchy *>(browser.findChild<QAbstractItemModel *>("fileHierarchy"));QVERIFY(projection);
    std::unique_ptr<QMimeData> data(projection->mimeData({projection->indexForId(source.entry(0).id)}));
    auto *proxy=qobject_cast<QSortFilterProxyModel *>(view->model());QVERIFY(proxy);
    const auto target=proxy->mapFromSource(projection->indexForId(destination,FileModel::Name));
    const auto point=FileDelegate::nameTextRect(view,target).center();QVERIFY(view->viewport()->rect().contains(point));
    QDragEnterEvent enter(point,Qt::MoveAction,data.get(),Qt::LeftButton,{});QApplication::sendEvent(view->viewport(),&enter);QVERIFY(enter.isAccepted());
    auto *preview=browser.findChild<QWidget *>("fileTransferPreview");QVERIFY(preview);auto *text=preview->findChild<SelectableLabel *>();const auto before=text->text();
    QVERIFY(!before.contains('\n'));
    const QRect ghost(view->viewport()->mapToGlobal(point)-QPoint(Theme::dp(16),Theme::dp(16)),FileDelegate::dragPreviewSize(1));
    QVERIFY(!preview->geometry().intersects(ghost));
    view->verticalScrollBar()->setValue(Theme::dp(160));QCoreApplication::processEvents();QVERIFY(text->text()!=before);
    QCOMPARE(browser.findChildren<QWidget *>("sharedSurfaceShadow").size(),baseline);
    QDragLeaveEvent leave;QApplication::sendEvent(view->viewport(),&leave);QVERIFY(!browser.findChild<QWidget *>("fileTransferPreview"));
    QCOMPARE(browser.findChildren<QWidget *>("sharedSurfaceShadow").size(),baseline);
  }
  void sameFolderCopyRenameAndDirectoryStates() {
    QTemporaryDir temporary;QVERIFY(temporary.isValid());QDir root(temporary.path());createFile(root.filePath("item.txt"));
    FileBrowser browser;browser.resize(1100,650);browser.show();QVERIFY(QTest::qWaitForWindowExposed(&browser));QVERIFY(browser.navigate(root.path()));auto *local=browser.localFiles();
    QTRY_VERIFY(local->isDirectoryLoaded(root.path()));
    QMimeData data;data.setUrls({QUrl::fromLocalFile(root.filePath("item.txt"))});
    QVERIFY(!local->canDropMimeData(&data,Qt::MoveAction,-1,-1,local->index(root.path())));
    QVERIFY(local->canDropMimeData(&data,Qt::CopyAction,-1,-1,local->index(root.path())));
    QSignalSpy done(local,&LocalFiles::operationFinished),handedOff(FileOperations::instance(),&FileOperations::transferHandedOff);QVERIFY(local->dropMimeData(&data,Qt::CopyAction,-1,-1,local->index(root.path())));QTRY_COMPARE(done.size()+handedOff.size(),1);if(!done.isEmpty())QVERIFY(done[0][0].toBool());
#ifdef Q_OS_LINUX
    if(root.entryList(QDir::Files).size()==1)chooseOwnedThunarDuplicateName();
#endif
    QTRY_COMPARE_WITH_TIMEOUT(root.entryList(QDir::Files).size(),2,10000);
    auto copies=root.entryList(QDir::Files);QVERIFY(copies.removeOne("item.txt"));QCOMPARE(copies.size(),1);QFile copy(root.filePath(copies.first())),original(root.filePath("item.txt"));QVERIFY(copy.open(QIODevice::ReadOnly));QVERIFY(original.open(QIODevice::ReadOnly));QCOMPARE(copy.readAll(),QByteArray("fixture"));QCOMPARE(original.readAll(),QByteArray("fixture"));copy.close();original.close();
    QVERIFY(!local->setData(local->index(root.filePath("item.txt")),"../bad",Qt::EditRole));
    QVERIFY(local->setData(local->index(root.filePath("item.txt")),"renamed.txt",Qt::EditRole));QTRY_VERIFY(QFileInfo::exists(root.filePath("renamed.txt")));
    QVERIFY(browser.setConstraints(2,{},{}));QTRY_COMPARE(browser.activeView()->model()->rowCount(browser.activeView()->rootIndex()),0);
    QVERIFY(!browser.findChild<QWidget *>("browserEmpty"));
    QTRY_COMPARE(FileOperations::instance()->pendingCount(),0);
  }
  void tiledBandHasOneOwnerAndEndsOnRelease() {
    FileModel source; FileHierarchy hierarchy(&source); FileTiles tiles(&hierarchy);
    tiles.resize(800,400); tiles.show(); QVERIFY(QTest::qWaitForWindowExposed(&tiles));
    QVERIFY(!tiles.isSelectionRectVisible());
    auto *viewport=tiles.viewport();
    const QPoint start(tiles.width()-20,tiles.height()-30), end(40,40);
    m_input.mouse(tiles.windowHandle(),QEvent::MouseButtonPress,viewport->mapTo(&tiles,start),Qt::LeftButton,Qt::LeftButton);
    m_input.mouse(tiles.windowHandle(),QEvent::MouseMove,viewport->mapTo(&tiles,end),Qt::NoButton,Qt::LeftButton);
    QVERIFY(viewport->findChild<QWidget *>("sharedSelectionBand"));
    m_input.mouse(tiles.windowHandle(),QEvent::MouseButtonRelease,viewport->mapTo(&tiles,end),Qt::LeftButton,{});
    m_input.mouse(tiles.windowHandle(),QEvent::MouseMove,viewport->mapTo(&tiles,QPoint(300,220)));
    QVERIFY(!viewport->findChild<QWidget *>("sharedSelectionBand"));
    for(auto *band:tiles.findChildren<QRubberBand *>()) QVERIFY(!band->isVisible());
  }
  void treeColumnsAndSortSurviveModeChanges() {
    FileModel source; FileBrowser browser(&source); browser.resize(1200,700);
    browser.setMode(FileBrowser::Mode::Tree); browser.show(); QVERIFY(QTest::qWaitForWindowExposed(&browser));
    auto *tree=qobject_cast<FileTree *>(browser.activeView()); QVERIFY(tree);
    QVERIFY(tree->header()->sectionsClickable());
    click(tree->header()->viewport(),QPoint(tree->header()->sectionViewportPosition(FileModel::Size)+Theme::dp(20),tree->header()->height()/2));
    QCOMPARE(tree->header()->sortIndicatorSection(),int(FileModel::Size));
    tree->header()->resizeSection(FileModel::Name,600);
    const auto before=tree->header()->saveState();
    browser.sort(FileModel::Size,Qt::DescendingOrder);
    browser.setMode(FileBrowser::Mode::Tiles); browser.setMode(FileBrowser::Mode::Tree);
    tree=qobject_cast<FileTree *>(browser.activeView());
    QCOMPARE(tree->header()->sectionSize(FileModel::Name),600);
    browser.resize(1300,700); QCoreApplication::processEvents();
    QVERIFY(tree->header()->sectionSize(FileModel::Name)>600);
    QCOMPARE(tree->header()->sortIndicatorSection(),int(FileModel::Size));
    Q_UNUSED(before);
  }
  void systemMenuCommandUsesAnOrdinaryPublicButton(){
    TemplateWindow window;window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));
    auto *button=dynamic_cast<ActionButton *>(window.findChild<QAbstractButton *>("systemMenuActionButton"));QVERIFY(button);
    QVERIFY(!button->labelRevealOnHover());QCOMPARE(button->width(),button->expandedPresentationSize().width());QCOMPARE(button->text(),QString::fromUtf16(u"\u83dc\u5355"));
  }
  void uncachedExpandedTreeDoesNotGateTabPreparation() {
    QTemporaryDir root;
    QVERIFY(root.isValid());
    QVERIFY(QDir(root.path()).mkdir("branch"));
    FileBrowser browser;
    auto state=browser.state();
    state.directory=root.path();
    state.mode=FileBrowser::Mode::Tree;
    state.rows.reset();
    state.expanded={root.filePath("branch")};
    QVERIFY(!browser.localFiles()->isDirectoryLoaded(state.directory));
    bool committed=false;
    QObject lifetime;
    browser.prepareTabState(state,&lifetime,[&](FileBrowser::TabPreparation result){
      committed=result==FileBrowser::TabPreparation::Ready;
    });
    QVERIFY(committed);
  }
  void detailsSharesInternalDropAdmission() {
    FileModel source; const auto folder=source.addFolder("Target");
    FileBrowser browser(&source); browser.resize(1000,700); browser.show(); QVERIFY(QTest::qWaitForWindowExposed(&browser));
    auto *view=browser.activeView(); const auto file=source.entry(0).id;
    auto *proxy=qobject_cast<QSortFilterProxyModel *>(view->model()); QVERIFY(proxy);
    const auto target=proxy->mapFromSource(source.index(source.rowForId(folder),FileModel::Name));
    const auto origin=proxy->mapFromSource(source.index(source.rowForId(file),FileModel::Name));
    std::unique_ptr<QMimeData> data(proxy->mimeData({origin}));
    QVERIFY(proxy->canDropMimeData(data.get(),Qt::MoveAction,-1,-1,target));
    QVERIFY(dragAt(view->viewport(),data.get(),view->visualRect(target).center()));
    QVERIFY(dragAt(view->viewport(),data.get(),view->visualRect(target).center(),true));
    QCOMPARE(source.entry(source.rowForId(file)).parentId,folder);
  }
  void initTestCase() { QVERIFY(ScrollStyle::install()); Theme::initializePreferences(); ThemeAppearance::instance()->initialize(); qApp->setFont(Theme::font()); qApp->setPalette(Theme::palette()); }
  void hierarchyIdentityAndTransfers() {
    FileModel source; FileHierarchy hierarchy(&source);
    QAbstractItemModelTester tester(&hierarchy, QAbstractItemModelTester::FailureReportingMode::QtTest);
    const auto folder = source.addFolder("Folder"); const auto child = source.addFolder("Nested", folder);
    const auto id = source.entry(0).id;
    QVERIFY(source.transfer({id}, child, false));
    QCOMPARE(hierarchy.indexForId(id).parent().data(FileModel::IdentityRole).toString(), child);
    QVERIFY(!source.transfer({folder}, child, false));
    QVERIFY(!source.transfer({child}, child, true));
    std::unique_ptr<QMimeData> overlap(hierarchy.mimeData({hierarchy.indexForId(folder),hierarchy.indexForId(child)}));
    QVERIFY(!hierarchy.canDropMimeData(overlap.get(),Qt::MoveAction,-1,-1,{}));
    QVERIFY(hierarchy.canDropMimeData(overlap.get(),Qt::CopyAction,-1,-1,{}));
    const int before = source.rowCount(); QVERIFY(source.transfer({folder, child}, {}, true));
    QCOMPARE(source.rowCount(), before + 3);
    source.toggleStarred(source.rowForId(folder));
    QVERIFY(hierarchy.indexForId(folder).data(FileModel::StarredRole).toBool());
    const int row = source.rowForId(folder); QVERIFY(source.removeRow(row));
    QVERIFY(!hierarchy.indexForId(child).isValid()); QVERIFY(!hierarchy.indexForId(id).isValid());
  }
  void modeNavigationAndFilter() {
    FileModel source; const auto folder = source.addFolder("Folder"); const auto child = source.addFolder("Nested", folder);
    FileBrowser browser(&source); browser.resize(1000, 650); browser.show(); QVERIFY(QTest::qWaitForWindowExposed(&browser));
    const auto id = source.entry(0).id; browser.selectIds({id});
    for (auto mode : {FileBrowser::Mode::Tree, FileBrowser::Mode::Tiles, FileBrowser::Mode::Details}) {
      QPointer<QAbstractItemView> old = browser.activeView(); browser.setMode(mode); QVERIFY(old.isNull());
      QTRY_VERIFY(browser.activeView()->isVisible());
      auto *zoom=browser.findChild<ScaleSlider *>("browserZoom");
      auto *segments=browser.findChild<SegmentedControl *>();
      QVERIFY(zoom->isVisible()); QVERIFY(segments->isVisible());
      QVERIFY(zoom->mapTo(&browser,zoom->rect().topRight()).x()<segments->mapTo(&browser,QPoint()).x());
      browser.setZoom(120); QCOMPARE(browser.activeView()->property("fileZoom").toInt(),120);
      browser.setZoom(100);
      QCOMPARE(browser.selectedIds(), QStringList{id});
      QCOMPARE(browser.findChildren<QAbstractItemView *>(QString(), Qt::FindDirectChildrenOnly).size(), 1);
    }
    QVERIFY(browser.navigate(folder)); QVERIFY(browser.navigate(child)); browser.back(); QCOMPARE(browser.directory(),folder);
    browser.forward(); QCOMPARE(browser.directory(),child); browser.up(); QCOMPARE(browser.directory(),folder);
    QVERIFY(browser.navigate({})); QVERIFY(browser.setFilter("Nested"));
    browser.setMode(FileBrowser::Mode::Tree); QVERIFY(browser.activeView()->model()->rowCount() > 0);
    QVERIFY(!browser.setFilter("[",true)); QVERIFY(browser.setFilter({},false));
    browser.setZoom(140); browser.setMode(FileBrowser::Mode::Tiles); browser.setZoom(75);
    browser.setMode(FileBrowser::Mode::Tree); QCOMPARE(browser.findChild<ScaleSlider *>("browserZoom")->value(),140);
    const auto state = browser.state(); FileBrowser restored(&source); restored.restoreState(state);
    QCOMPARE(restored.mode(),browser.mode()); QCOMPARE(restored.directory(),browser.directory());
  }
  void segmentedKeyboardAndExclusiveSelection() {
    SegmentedControl segments({"List","Tree","Tiles"}); segments.show();
    QVERIFY(QTest::qWaitForWindowExposed(&segments));
    QSignalSpy changed(&segments,&SegmentedControl::activated);
    auto *first=segments.findChild<QAbstractButton *>("segment-0"); QVERIFY(first);
    QTest::keyClick(first,Qt::Key_Right); QCOMPARE(segments.currentIndex(),1);
    QTest::keyClick(first,Qt::Key_End); QCOMPARE(segments.currentIndex(),2);
    QTest::keyClick(first,Qt::Key_Home); QCOMPARE(segments.currentIndex(),0);
    QCOMPARE(changed.size(),3);
    int checked=0; for(auto *action:segments.findChildren<QAction *>()) checked+=action->isChecked();
    QCOMPARE(checked,1);
  }
  void breadcrumbDropAndScopeAdmission() {
    FileModel source; const auto parent = source.addFolder("Parent"); const auto child = source.addFolder("Child", parent);
    const auto file = source.entry(0).id; QVERIFY(source.transfer({file}, child, false));
    FileBrowser browser(&source); browser.resize(1100,700); browser.show(); QVERIFY(QTest::qWaitForWindowExposed(&browser));
    QVERIFY(browser.navigate(child));
    auto *projection = dynamic_cast<FileHierarchy *>(browser.findChild<QAbstractItemModel *>("fileHierarchy")); QVERIFY(projection);
    std::unique_ptr<QMimeData> data(projection->mimeData({projection->indexForId(file)}));
    QPointer<QAbstractButton> button = browser.findChild<QAbstractButton *>("pathSegment-" + parent); QVERIFY(button);
    QTRY_VERIFY(button->isVisible()); QCoreApplication::processEvents();
    auto *hit = browser.childAt(button->mapTo(&browser,button->rect().center()));
    QVERIFY2(hit == button,qPrintable(hit ? hit->objectName() : QString("no breadcrumb hit")));
    QVERIFY(dragAt(button,data.get(),button->rect().center()));
    QVERIFY(dragAt(button,data.get(),button->rect().center(),true));
    QCOMPARE(source.entry(source.rowForId(file)).parentId,parent); QCOMPARE(browser.directory(),child);
    FileModel another; FileHierarchy foreign(&another);
    QVERIFY(!foreign.canDropMimeData(data.get(),Qt::MoveAction,-1,-1,{}));
    QCoreApplication::processEvents(); button=browser.findChild<QAbstractButton *>("pathSegment-" + parent); QVERIFY(button);
    QTRY_VERIFY(button->isVisible());
    QVERIFY2(browser.rect().contains(button->mapTo(&browser,button->rect().center())),"Breadcrumb target is outside the browser");
    QSignalSpy navigated(browser.findChild<PathBar *>(),&PathBar::navigateRequested);
    click(button,button->rect().center());
    QTRY_COMPARE(browser.directory(),parent); QCOMPARE(navigated.size(),1);
    std::unique_ptr<QMimeData> cycle(projection->mimeData({projection->indexForId(parent)}));
    QVERIFY(!projection->canDropMimeData(cycle.get(),Qt::MoveAction,-1,-1,projection->indexForId(child,0)));
  }
  void filterConstraintsAndSelection() {
    FileModel source; const auto folder = source.addFolder("Folder");
    FileEntry dated{"dated.pdf", "Today", {}, 512, false}; dated.modifiedAt = QDateTime(QDate(2026,10,24),QTime(12,0));
    source.append(dated);
    FileBrowser browser(&source); browser.resize(1000,700); browser.show(); QVERIFY(QTest::qWaitForWindowExposed(&browser));
    browser.setMode(FileBrowser::Mode::Tiles);
    QVERIFY(browser.setConstraints(2,{},{})); QCOMPARE(browser.activeView()->model()->rowCount(),1);
    QVERIFY(browser.setConstraints(1,"2026-10-24","2026-10-24")); QCOMPARE(browser.activeView()->model()->rowCount(),4);
    QVERIFY(!browser.setConstraints(0,"2026-10-25","2026-10-24"));
    QVERIFY(browser.setConstraints(0,{},{})); QVERIFY(browser.setFilter("\\.pdf$",true)); QCOMPARE(browser.activeView()->model()->rowCount(),1);
    QVERIFY(browser.setFilter({},false));
    auto *tiles=qobject_cast<FileTiles *>(browser.activeView()); QVERIFY(tiles);
    QCoreApplication::processEvents();
    const auto first=tiles->model()->index(0,FileModel::Name), second=tiles->model()->index(1,FileModel::Name);
    click(tiles->viewport(),tiles->visualRect(first).center()); QCOMPARE(browser.selectedIds().size(),1);
    click(tiles->viewport(),tiles->visualRect(second).center(),Qt::ControlModifier); QCOMPARE(browser.selectedIds().size(),2);
    const auto image=FileDelegate::dragPreview(tiles); QVERIFY(!image.isNull()); QVERIFY(image.height()<=Theme::dp(36)*6);
    const auto start=tiles->visualRect(first).bottomRight()-QPoint(1,1); QVERIFY(!tiles->indexAt(start).isValid());
    auto *window=tiles->window(); const auto a=tiles->viewport()->mapTo(window,start), b=tiles->viewport()->mapTo(window,tiles->visualRect(first).center());
    m_input.mouse(window->windowHandle(),QEvent::MouseButtonPress,a,Qt::LeftButton,Qt::LeftButton);
    m_input.mouse(window->windowHandle(),QEvent::MouseMove,b,Qt::NoButton,Qt::LeftButton);
    QVERIFY(tiles->viewport()->findChild<QWidget *>("sharedSelectionBand"));
    QVERIFY(!browser.selectedIds().isEmpty());
    m_input.mouse(window->windowHandle(),QEvent::MouseButtonRelease,b,Qt::LeftButton,{});
    QVERIFY(!tiles->viewport()->findChild<QWidget *>("sharedSelectionBand"));
    QVector<FileEntry> many; for(int row=0;row<10000;++row) many.append({QString("file-%1.txt").arg(row),"Today",{},100,false});
    source.appendBatch(many); QCoreApplication::processEvents();
    QVERIFY(tiles->viewport()->findChildren<QWidget *>().size()<20);
    tiles->scrollToBottom(); QCoreApplication::processEvents(); QVERIFY(tiles->viewport()->findChildren<QWidget *>().size()<20);
    Q_UNUSED(folder);
  }
  void localDisksAndAsyncFileOperations() {
    QTemporaryDir temporary; QVERIFY(temporary.isValid()); QDir root(temporary.path());
    QVERIFY(root.mkdir("destination")); QVERIFY(root.mkpath("folder/nested"));
    createFile(root.filePath("file.txt")); createFile(root.filePath("folder/nested/deep.txt"));
    FileBrowser browser; browser.resize(1050,700); browser.show(); QVERIFY(QTest::qWaitForWindowExposed(&browser));
    QVERIFY(browser.localFiles()); QCOMPARE(browser.mode(),FileBrowser::Mode::Tree);
    QTRY_VERIFY(browser.activeView()->model()->rowCount() >= QDir::drives().size());
    QVERIFY(browser.navigate(root.path())); auto *local = browser.localFiles();
    QTRY_COMPARE(local->rowCount(local->index(root.path())),3);
    browser.setMode(FileBrowser::Mode::Tiles); browser.selectIds({root.filePath("file.txt")}); QCOMPARE(browser.selectedIds().size(),1);
    QMimeData data; data.setUrls({QUrl::fromLocalFile(root.filePath("file.txt"))});
    QSignalSpy completed(local,&LocalFiles::operationFinished),handedOff(FileOperations::instance(),&FileOperations::transferHandedOff);
    QElapsedTimer elapsed; elapsed.start(); QVERIFY(local->dropMimeData(&data,Qt::MoveAction,-1,-1,local->index(root.filePath("destination"))));
    QVERIFY(elapsed.elapsed()<250); QTRY_VERIFY(completed.size()+handedOff.size()>0); if(!completed.isEmpty())QVERIFY(completed.last()[0].toBool());
    QTRY_VERIFY(QFileInfo::exists(root.filePath("destination/file.txt"))&&!QFileInfo::exists(root.filePath("file.txt")));
    QMimeData folder; folder.setUrls({QUrl::fromLocalFile(root.filePath("folder"))});
    QVERIFY(!local->canDropMimeData(&folder,Qt::MoveAction,-1,-1,local->index(root.filePath("folder/nested"))));
    QVERIFY(local->dropMimeData(&folder,Qt::CopyAction,-1,-1,local->index(root.filePath("destination"))));
    QTRY_COMPARE_WITH_TIMEOUT(completed.size()+handedOff.size(),2,15000); if(completed.size()>1)QVERIFY(completed.last()[0].toBool());
    QTRY_VERIFY(QFileInfo::exists(root.filePath("destination/folder/nested/deep.txt")));
    QVERIFY(local->canDropMimeData(&folder,Qt::CopyAction,-1,-1,local->index(root.filePath("destination"))));
    QTRY_COMPARE(FileOperations::instance()->pendingCount(),0);
  }
  void externalDropPreviewUpdatesAndReleases() {
    QTemporaryDir temporary; QVERIFY(temporary.isValid()); QDir root(temporary.path());
    QVERIFY(root.mkpath("view/First")); QVERIFY(root.mkpath("view/Second")); createFile(root.filePath("external.txt"));
    FileBrowser browser; browser.resize(1100,760); browser.show(); QVERIFY(QTest::qWaitForWindowExposed(&browser));
    QVERIFY(browser.navigate(root.filePath("view"))); auto *local = browser.localFiles();
    QTRY_COMPARE(local->rowCount(local->index(root.filePath("view"))),2);
    QMimeData external; external.setUrls({QUrl::fromLocalFile(root.filePath("external.txt"))});
    for (auto mode : {FileBrowser::Mode::Tree,FileBrowser::Mode::Tiles,FileBrowser::Mode::Details}) {
      browser.setMode(mode); auto *view = browser.activeView(); QCoreApplication::processEvents();
      auto *proxy = qobject_cast<QSortFilterProxyModel *>(view->model()); QVERIFY(proxy);
      const auto first = proxy->mapFromSource(local->index(root.filePath("view/First")));
      const auto second = proxy->mapFromSource(local->index(root.filePath("view/Second")));
      const auto a = view->visualRect(first).center(), b = view->visualRect(second).center();
      QDragEnterEvent enter(a,Qt::CopyAction|Qt::MoveAction,&external,Qt::LeftButton,Qt::ControlModifier);
      QApplication::sendEvent(view->viewport(),&enter); QVERIFY(enter.isAccepted());
      QPointer<QWidget> preview=browser.findChild<QWidget *>("fileTransferPreview"); QVERIFY(preview); QVERIFY(preview->isVisible());
      auto *text = preview->findChild<SelectableLabel *>(); QVERIFY(text); QVERIFY2(text->text().contains("First"),qPrintable(QString::number(int(mode))+":"+text->text()));
      QDragMoveEvent move(b,Qt::CopyAction|Qt::MoveAction,&external,Qt::LeftButton,Qt::ControlModifier);
      QApplication::sendEvent(view->viewport(),&move); QVERIFY(move.isAccepted()); QVERIFY(text->text().contains("Second"));
      QVERIFY(view->viewport()->findChild<QWidget *>("sharedDropTarget"));
      QVERIFY(preview->screen()->availableGeometry().contains(preview->geometry()));
      QDragLeaveEvent leave; QApplication::sendEvent(view->viewport(),&leave); QVERIFY(preview.isNull());
      QVERIFY(!view->viewport()->findChild<QWidget *>("sharedDropTarget"));
    }
    // External drop actually copies into the hovered folder through the same worker.
    auto *view = browser.activeView(); auto *proxy = qobject_cast<QSortFilterProxyModel *>(view->model());
    const auto target = proxy->mapFromSource(local->index(root.filePath("view/Second"))); const auto point = view->visualRect(target).center();
    QDragEnterEvent enter(point,Qt::CopyAction,&external,Qt::LeftButton,Qt::ControlModifier); QApplication::sendEvent(view->viewport(),&enter);
    QSignalSpy finished(local,&LocalFiles::operationFinished),handedOff(FileOperations::instance(),&FileOperations::transferHandedOff);
    QDropEvent drop(point,Qt::CopyAction,&external,Qt::LeftButton,Qt::ControlModifier); QApplication::sendEvent(view->viewport(),&drop); QVERIFY(drop.isAccepted());
    QTRY_COMPARE(finished.size()+handedOff.size(),1); if(!finished.isEmpty())QVERIFY(finished.last()[0].toBool());
    QTRY_VERIFY(QFileInfo::exists(root.filePath("view/Second/external.txt"))); QVERIFY(QFileInfo::exists(root.filePath("external.txt")));
    QVERIFY(!browser.findChild<QWidget *>("fileTransferPreview")); QTRY_COMPARE(FileOperations::instance()->pendingCount(),0);
  }
  void realHomeThemesAndReclamation() {
    QTemporaryDir temporary; QVERIFY(temporary.isValid()); QDir root(temporary.path());
    QVERIFY(root.mkpath("Documents/Nested")); createFile(root.filePath("Readme.txt"));
    const bool previous = Theme::dark; const int scale = Theme::scalePercent();
    const auto restore = qScopeGuard([&] { Theme::setDark(previous); Theme::setScalePercent(scale); });
    TemplateWindow window; window.resize(1100,800); window.showSavedState(); QVERIFY(QTest::qWaitForWindowExposed(&window));
    QJsonArray evidence; ProcessStatsBackend stats;
    for (bool night : {false,true}) for (int percent : {85,100,150,200}) {
      Theme::setDark(night); Theme::setScalePercent(percent);
      auto *browser = window.findChild<FileBrowser *>(); QVERIFY(browser); QVERIFY(browser->localFiles());
      QVERIFY(browser->navigate(root.path()));
      QTRY_COMPARE(browser->localFiles()->rowCount(browser->localFiles()->index(root.path())),2);
      for (auto mode : {FileBrowser::Mode::Tree, FileBrowser::Mode::Tiles, FileBrowser::Mode::Details}) {
        browser->setMode(mode); window.repaint(); QCoreApplication::processEvents();
        QVERIFY(browser->activeView()->isVisible());
        QVERIFY(browser->activeView()->viewport()->width()>0); QVERIFY(browser->activeView()->viewport()->height()>0);
        if (percent==100) QVERIFY(window.grab().save(QCoreApplication::applicationDirPath()+QString("/file-browser-%1-%2.png").arg(night?"night":"day").arg(int(mode))));
      }
      browser->setMode(FileBrowser::Mode::Tree); browser->selectIds({root.filePath("Documents")});
      const auto count = window.findChildren<QObject *>().size();
      auto memory = stats.sample(false,true,false); memory["objects"] = count; memory["scale"] = percent; memory["night"] = night; evidence.append(QJsonObject::fromVariantMap(memory));
      QPointer<FileBrowser> retired(browser); QPointer<LocalFiles> retiredModel(browser->localFiles());
      window.showPage(2); QVERIFY(retired.isNull()); QTRY_VERIFY_WITH_TIMEOUT(retiredModel.isNull(),10000);
      window.showPage(0); browser=window.findChild<FileBrowser *>(); QVERIFY(browser); QCOMPARE(browser->mode(),FileBrowser::Mode::Tree);
      QCOMPARE(browser->directory(),root.path());
      QTRY_COMPARE(browser->selectedIds(),QStringList{root.filePath("Documents")});
      QVERIFY(window.findChildren<QObject *>().size()<=count+20);
    }
    QFile output(QCoreApplication::applicationDirPath()+"/file-browser-memory.json"); QVERIFY(output.open(QIODevice::WriteOnly)); output.write(QJsonDocument(evidence).toJson());
  }
};
#include "helpers/widget_test_entry.h"
FRAME_WIDGET_TEST_MAIN(FileBrowserTests)
#include "file_browser_test.moc"
