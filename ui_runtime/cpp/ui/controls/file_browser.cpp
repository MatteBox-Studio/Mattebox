#include "file_browser.h"
#include <QElapsedTimer>
#include <utility>
#include "file_document_preview.h"
#include "file_drag_source.h"
#include "folder_tab_hint.h"
#include "file_startup_snapshot.h"
#include "file_row_actions.h"
#include "../delegates/file_delegate.h"
#include "../../runtime/file_types.h"
#include "../../runtime/mime_classification_service.h"
#include "runtime/file_locations.h"
#include "runtime/file_manager_integration.h"
#include "runtime/file_shell_commands.h"
#include "../models/system_file_icons.h"
#include "file_viewport_fade.h"
#include "smooth_scroll.h"
#include <QScopedValueRollback>
#include "action_button.h"
#include "app_menu.h"
#include "app_toast.h"
#include "app_dialog.h"
#include "file_bookmarks_menu.h"
#include "runtime/file_bookmarks.h"
#include "runtime/file_archive.h"
#include "check_box.h"
#include "file_table.h"
#include "file_tree.h"
#include "file_tiles.h"
#include "tile_thumbnails.h"
#include "selection_band.h"
#include "path_bar.h"
#include "option_select.h"
#include "scale_slider.h"
#include "segmented_control.h"
#include "selectable_label.h"
#include "text_input.h"
#include "wrap_layout.h"
#include "../models/file_hierarchy.h"
#include "../models/file_presentation_candidates.h"
#include "../models/local_files.h"
#include <QDir>
#include "../theme/theme.h"
#include "generated_application_info.h"
#include "../../runtime/runtime_paths.h"
#include "../../runtime/file_operations.h"
#include "file_busy_resolution.h"
#include <QHeaderView>
#include <QContextMenuEvent>
#include <QCoreApplication>
#include <QApplication>
#include <QKeyEvent>
#include <QScrollBar>
#include <QSignalBlocker>
#include <QVBoxLayout>
#include <QRegularExpression>
#include <QKeySequence>
#include <QPlainTextEdit>
#include <QTextEdit>
#include <QUrl>
#include <algorithm>
#include <limits>
#include "../models/file_star_results.h"
#include "../windows/file_shell_registration.h"

namespace { QString labelText(const char16_t *value) { return QString::fromUtf16(value); } }
QString FileBrowser::fileReadFailureMessage(const QString &path,const QVariantMap &receipt)const{
  return m_local?m_local->readFailureMessage(path,receipt):FileLocations::readFailureMessage(path,receipt);
}
void FileBrowser::State::rebasePaths(const QString &before,const QString &after){
  const auto replace=[&](QString &path){path=FileLocations::rebasePath(path,before,after);};
  replace(directory);replace(scrollIdentity);for(auto &id:selection)replace(id);
  QSet<QString> updated;for(auto id:expanded){replace(id);updated.insert(id);}expanded=std::move(updated);
  updated.clear();for(auto id:otherExpanded){replace(id);updated.insert(id);}otherExpanded=std::move(updated);
  for(auto &location:history){replace(location.directory);replace(location.scrollIdentity);for(auto &id:location.selection)replace(id);QSet<QString> paths;for(auto id:location.expanded){replace(id);paths.insert(id);}location.expanded=std::move(paths);}
  rows=LocalFileSnapshot::rebaseRows(rows,before,after);
  tabPresentation.clear();
}
FileBrowser::FileBrowser(FileModel *model, QWidget *parent,Presentation presentation,const State *initialState,bool preferences)
    :FileBrowser(model,nullptr,parent,presentation,initialState,preferences){}
FileBrowser *FileBrowser::fromModel(QAbstractItemModel *records,QWidget *parent){return new FileBrowser(nullptr,records,parent,Presentation::Browser,nullptr,false);}
FileBrowser::FileBrowser(FileModel *model,QAbstractItemModel *records,QWidget *parent,Presentation presentation,const State *initialState,bool preferences)
    : QWidget(parent), m_model(model), m_hierarchy(model ? new FileHierarchy(model, this) : nullptr),
      m_records(records),m_filter(new FileViewFilter(this)), m_layout(new QVBoxLayout(this)) {
  setObjectName("fileBrowser"); setProperty("scaleManaged", true); m_layout->setContentsMargins(0, 0, 0, 0);
  TileThumbnails::retainWorkspace(this);
  if (!model&&!records) {
    LocalFiles::DirectoryAdmission admission;admission.preparePresentation=[this](const QString &directory,const QVariantList &rows,const QByteArray &media,QObject *owner,std::function<void()> ready){prepareCachedPresentation(directory,rows,owner,std::move(ready),media);};
    admission.prepareMedia=[this](const QString &directory,const QVariantList &rows,QObject *owner,std::function<void(bool,QByteArray)> done){return prepareMediaReceipt(directory,rows,owner,std::move(done));};
    admission.deferReceipt=[this](const QString &directory,std::function<void()> ready){if(!m_earlyVerificationPending||m_startupVerificationStarted||!sameLocation(directory,m_state.directory)||m_earlyVerificationReceipt)return false;m_earlyVerificationReceipt=std::move(ready);return true;};
    m_local = new LocalFiles(this,std::move(admission)); m_state.mode = Mode::Tree;
    connect(m_local,&FileDirectoryModel::directoryReadFailed,this,[this](const QString &path,const QVariantMap &receipt){
      const bool disclosure=m_pendingTreeDisclosures.contains(LocalFiles::pathIdentity(path));
      cancelTreeDisclosureIntent(path);
      if(m_local->isUserReload(path)&&!disclosure)return;
      const bool navigation=m_navigationInFlight&&sameLocation(path,m_navigationPending);if(!navigation&&!disclosure&&(m_retainedPresentation||m_startupPreview||m_retainedSnapshotPending))return;if(!navigation&&!disclosure&&receipt.value("requestClass",-1).toInt()==int(FileShellCommands::PathRequestClass::Speculative))return;
      if(!navigation&&!disclosure&&!(isVisible()&&sameLocation(path,m_state.directory)&&m_local->isConfirmedLocalMissing(path,receipt)))return;
      AppToast::show(this,fileReadFailureMessage(path,receipt),AppToast::Level::Error);
    });
     connect(m_local,&LocalFiles::transferBegan,this,[this](quint64 job){routeTransferResult(job,captureChangedItemsPresenter());});
     connect(m_local,&LocalFiles::creationBegan,this,[this](quint64 job){routeTransferResult(job,captureChangedItemsPresenter(true));});
    connect(FileOperations::instance(),&FileOperations::transferOutputsReady,this,
        [this](QObject *requester,const QStringList &paths,quint64 job){
          if(requester!=m_local)return;
          auto present=m_transferPresenters.take(job);
          if(!paths.isEmpty()){if(present)present(paths,{});else revealChangedItems(paths);}
        });
    // Capture before the proxy/view receive native structural notifications.
    connect(m_local,&QAbstractItemModel::rowsAboutToBeRemoved,this,[this](const QModelIndex &parent,int first,int last){
      beginStructureChange();
      // Restoring/pruning cached rows is not a user collapse or a confirmed
      // filesystem removal. Keep the requested expansion until admission ends.
      if(!m_local->cacheRetirementInProgress()&&!m_unavailableRestoration&&!m_restoring&&!m_pendingRestoration&&!m_navigationInFlight)
        for(int row=first;row<=last;++row)removeExpandedUnder(m_local->filePath(m_local->index(row,0,parent)));
    });
    connect(m_local,&QAbstractItemModel::rowsRemoved,this,&FileBrowser::endStructureChange);
    connect(m_local,&QAbstractItemModel::rowsAboutToBeInserted,this,&FileBrowser::beginStructureChange);
    connect(m_local,&QAbstractItemModel::rowsInserted,this,&FileBrowser::endStructureChange);
    connect(m_local,&QAbstractItemModel::layoutAboutToBeChanged,this,&FileBrowser::beginStructureChange);
    connect(m_local,&QAbstractItemModel::layoutChanged,this,&FileBrowser::endStructureChange);
  }
  if(records)m_state.mode=Mode::Tree;
  m_projection = records?records:model ? static_cast<QAbstractItemModel *>(m_hierarchy) : m_local;
  connect(m_projection, &QAbstractItemModel::modelAboutToBeReset, this, [this] {
    if (m_state.mode != Mode::Details) captureMutationState();
  });
  m_filter->setSourceModel(m_projection);
  if(presentation==Presentation::Browser){
  auto *navigation = new QWidget(this); auto *row = new QHBoxLayout(navigation);m_addressRow=row;row->setContentsMargins(0, 0, 0, 0);
  m_navigationButtons=new QWidget(navigation);m_navigationButtons->setObjectName("browserNavigationButtons");m_navigationButtons->installEventFilter(this);
  auto *buttons=new QHBoxLayout(m_navigationButtons);buttons->setContentsMargins(0,0,0,0);m_navigationRow=buttons;row->addWidget(m_navigationButtons);
  const auto command = [this, buttons](const QString &name, const QString &glyph, auto handler,bool available=true) {
    if(!available)return static_cast<QAction *>(nullptr);
    auto *action = new QAction(this); action->setToolTip(name);
    auto *button = new ActionButton(action, glyph, 30, this, ActionButton::Appearance::Plain, ActionButton::Density::Compact);
    button->installEventFilter(this);
    buttons->addWidget(button);button->setVisible(available);connect(action, &QAction::triggered, this, handler); return action;
  };
  rebuildHistoryButtons();
  m_up = command(labelText(u"\u4e0a\u4e00\u5c42"), "up", &FileBrowser::up); m_up->setObjectName("browserUp");
  auto *refresh=command(labelText(u"\u5237\u65b0"), "refresh", &FileBrowser::requestRefresh,!records);if(refresh)refresh->setObjectName("browserRefresh");
  if(m_local){
  auto *bookmarks=new QAction(this);bookmarks->setObjectName("browserBookmarks");bookmarks->setToolTip(labelText(u"\u6536\u85cf"));
  auto *bookmarkButton=new ActionButton(bookmarks,"star",30,navigation,ActionButton::Appearance::Plain,ActionButton::Density::Compact);
  m_bookmarkButton=bookmarkButton;connect(FileBookmarks::instance(),&FileBookmarks::changed,this,&FileBrowser::updateBookmarkIndicator);
  bookmarkButton->installEventFilter(this);
  buttons->addWidget(bookmarkButton);bookmarkButton->setVisible(m_local);
  connect(bookmarks,&QAction::triggered,this,[this,bookmarkButton]{
    if(m_bookmarksMenu&&m_bookmarksMenu->isVisible()){m_bookmarksMenu->close();return;}
    BookmarkMenuOptions options;options.openInNewTab=[this](const QString &path,bool folder){if(folder)emit openInNewTabRequested(path,TabOrigin::Bookmarks);};
    m_bookmarksMenu=showFileBookmarksMenu(this,bookmarkButton,[this](const QString &path,bool folder){
      if(folder)navigate(path);else emit fileActivated(path);
    },[this](const QString &path,bool folder){emit openInNewWindowRequested(path,folder);},
    m_state.directory.isEmpty()?std::function<void(const QString &)>():[this](const QString &group){bookmarkCurrentDirectory(group);},FileBookmarks::instance(),options);
  });
  }
  m_path = new PathBar(this); row->addWidget(m_path, 1);
  m_path->setAddressBookmarksEnabled(m_local);
  if(m_local)bindSystemDirectoryCommand();
  if(m_local)connect(m_path,&PathBar::openInNewWindowRequested,this,&FileBrowser::openInNewWindowRequested);
  if(m_local)connect(m_path,&PathBar::openInNewTabRequested,this,[this](const QString &path){emit openInNewTabRequested(path,TabOrigin::Address);});
  auto *fields = new QWidget(this); auto *fieldRow = new WrapLayout(fields, WrapLayout::Purpose::Commands);
  fields->setSizePolicy(QSizePolicy::Expanding,QSizePolicy::Fixed);
  navigation->setSizePolicy(QSizePolicy::Expanding,QSizePolicy::Fixed);
  m_fieldRow=fieldRow;
  m_address = m_path->editor();m_address->setPlaceholderText(labelText(u"\u8def\u5f84"));
  m_search = new TextInput(this); m_search->setObjectName("browserSearch"); m_search->setPlaceholderText(labelText(u"\u7b5b\u9009\u540d\u79f0"));
  fieldRow->addStretchWidget(navigation);fieldRow->addWidget(m_search);
  auto *advanced = new QAction(labelText(u"\u7b5b\u9009"), this);
  advanced->setObjectName("browserFilterAction");
  advanced->setToolTip(advanced->text());advanced->setText({});
  auto *advancedButton = m_search->setTrailingAction(advanced,"settings");
  m_clearFilterAction=new QAction(labelText(u"\u6e05\u9664"),this);m_clearFilterAction->setObjectName("browserFilterClearInline");m_clearFilterAction->setVisible(false);
  m_search->setClearAction(m_clearFilterAction);connect(m_clearFilterAction,&QAction::triggered,this,&FileBrowser::clearFilters);
  m_search->setAdaptiveWidth(120,180);
  advancedButton->setObjectName("browserFilterButton");
  connect(advanced, &QAction::triggered, this, [this, advancedButton] {
    if (m_filterMenu) { m_filterMenu->close(); return; }
    auto *menu = new AppMenu(this); m_filterMenu = menu; menu->setToggleAnchor(advancedButton);
    auto *content = new QWidget; auto *layout = AppMenu::contentLayout(content,AppMenu::ContentLayout::Form);
    auto *regex=new CheckBox(labelText(u"\u6b63\u5219"),content);regex->setObjectName("browserRegex");regex->setChecked(m_state.regex);layout->addWidget(regex);
    auto *star=new CheckBox(labelText(u"\u6536\u85cf"),content);star->setChecked(m_state.starredOnly);if(m_model)layout->addWidget(star);else delete star;
    auto *type=new OptionSelect(content);
    for(int kind=FileTypes::All;kind<FileTypes::Count;++kind)type->addItem(filterTypeText(kind),kind);
    type->setCurrentIndex(type->findData(m_state.filterType));layout->addWidget(type);
    auto *from = new TextInput(content); from->setPlaceholderText(labelText(u"\u8d77\u59cb\u65e5\u671f yyyy-MM-dd")); from->setText(m_state.dateFrom); layout->addWidget(from);
    auto *to = new TextInput(content); to->setPlaceholderText(labelText(u"\u7ed3\u675f\u65e5\u671f yyyy-MM-dd")); to->setText(m_state.dateTo); layout->addWidget(to);
    auto *buttons=new QWidget(content);auto *buttonRow=new QHBoxLayout(buttons);buttonRow->setContentsMargins(0,0,0,0);layout->addWidget(buttons);
    auto *apply = new QAction(labelText(u"\u5e94\u7528"),content);apply->setObjectName("browserFilterApply");buttonRow->addWidget(new ActionButton(apply,{},0,buttons,ActionButton::Appearance::Primary));
    auto *clear = new QAction(labelText(u"\u6e05\u9664"),content);clear->setObjectName("browserFilterClear");buttonRow->addWidget(new ActionButton(clear,{},0,buttons,ActionButton::Appearance::Outline));buttonRow->addStretch();
    connect(apply,&QAction::triggered,menu,[this,menu,type,from,to,regex,star] {
      FileViewFilter draft;
      const bool stars=m_local&&FileViewFilter::isStarQuery(m_search->text());
      if(!draft.setQuery(stars?QString():m_search->text(),!stars&&regex->isChecked())||!draft.setConstraints(type->currentData().toInt(),from->text(),to->text())){m_status->setText(draft.error());return;}
      applyFilters(m_search->text(),regex->isChecked(),type->currentData().toInt(),from->text(),to->text(),m_model&&star->isChecked());menu->close();
    });
    connect(clear,&QAction::triggered,menu,[this,menu] { clearFilters();menu->close(); });
    menu->addContentWidget(content); connect(menu,&QMenu::aboutToHide,menu,&QObject::deleteLater);
    menu->popup(advancedButton->mapToGlobal(QPoint(0,advancedButton->height())));
  });
  m_layout->addWidget(fields);
  // The viewport slot exists even before asynchronous restoration can create
  // its first view. A pending model must never collapse the footer upward.
  m_layout->addStretch(1);
  auto *footer = new QWidget(this);m_footer=footer;footer->setObjectName("browserFooter");auto *footerLayout = new WrapLayout(footer, WrapLayout::Purpose::Commands);
  m_status = new SelectableLabel(footer); m_status->setObjectName("browserStatus"); footerLayout->addWidget(m_status);
  if(m_local){auto *preview=new FileDocumentPreview(this,footer);footerLayout->addWidget(preview->footerSlot());}
  auto *controls = new QWidget(footer); controls->setProperty("wrapRightAligned", true);
  auto *controlRow = new QHBoxLayout(controls); controlRow->setContentsMargins(0, 0, 0, 0);
  m_zoom = new ScaleSlider(controls, ScaleSlider::Purpose::ViewZoom); m_zoom->setObjectName("browserZoom"); controlRow->addWidget(m_zoom);
  m_modes = new SegmentedControl({labelText(u"\u5217\u8868"), labelText(u"\u6811\u72b6"), labelText(u"\u5e73\u94fa")}, controls);
  m_modes->setObjectName("browserModes"); controlRow->addWidget(m_modes); footerLayout->addWidget(controls);m_layout->addWidget(footer);
  connect(m_modes, &SegmentedControl::activated, this, [this](int index) { setMode(static_cast<Mode>(index)); });
  connect(m_zoom, &QSlider::valueChanged, this, &FileBrowser::setZoom);
  connect(m_zoom,&QSlider::sliderReleased,this,&FileBrowser::savePreferences);
  connect(m_search, &QLineEdit::textChanged, this, [this](const QString &query) { setFilter(query, m_state.regex); });
  connect(m_path, &PathBar::addressSubmitted, this, [this](const QString &address){openAddress(address);});
  connect(m_path, &PathBar::navigateRequested, this, &FileBrowser::navigate);
  const auto shortcut=[this](const QKeySequence &keys,auto handler){auto *action=new QAction(this);action->setShortcut(keys);action->setShortcutContext(Qt::WidgetWithChildrenShortcut);addAction(action);connect(action,&QAction::triggered,this,handler);};
  shortcut(QKeySequence(Qt::CTRL|Qt::Key_L),[this]{m_path->setEditing(true);});
  shortcut(QKeySequence::Find,[this]{m_search->setFocus();m_search->selectAll();});
  if(!records)shortcut(QKeySequence::Refresh,[this]{requestRefresh();});
  if(m_local){
    const auto textEditing=[] {auto *focus=QApplication::focusWidget();return qobject_cast<QLineEdit *>(focus)||qobject_cast<QPlainTextEdit *>(focus)||qobject_cast<QTextEdit *>(focus);};
    shortcut(QKeySequence(Qt::CTRL|Qt::Key_Z),[this,textEditing]{if(!textEditing())m_local->undoOperation();});
    shortcut(QKeySequence(Qt::CTRL|Qt::SHIFT|Qt::Key_Z),[this,textEditing]{if(!textEditing())m_local->redoOperation();});
  }
  connect(m_path, &PathBar::transferFinished, this, [this](bool) { updateStatus(); });
  }
  connect(m_projection, &QAbstractItemModel::modelReset, this, [this] {
    if (m_state.mode != Mode::Details) queueRefresh(); else updateStatus();
  });
  if (model) {
    connect(model,&QAbstractItemModel::modelAboutToBeReset,this,[this] { if(m_state.mode == Mode::Details) captureMutationState(); });
    connect(model,&QAbstractItemModel::modelReset,this,[this] { if(m_state.mode == Mode::Details) queueRefresh(); });
  }
  if (m_local) {
    connect(m_local,&LocalFiles::directoryInvalidated,this,[this](const QString &path){
      if(m_navigationInFlight&&sameLocation(m_navigationPending,path))return;
      if(m_tabPreparationPending&&sameLocation(m_tabPreparationTarget,path))return;
      if(sameLocation(m_state.directory,path)){updateStatus();return;}
      // An unavailable root cannot establish whether any remembered child has
      // disappeared. Keep its expansion until the root is admitted again.
      if(m_unavailableRestoration||m_retainedPresentation)return;
      // A failed verification does not invalidate rows already admitted to the
      // model. Keep their expansion until a successful parent receipt removes
      // them, including when a retained network tree is temporarily offline.
      if(m_local->isDirectoryLoaded(path)&&m_local->hasDirectoryLoadError(path))return;
      removeExpandedUnder(path);
      m_local->watchDirectory(m_state.directory,m_state.mode==Mode::Tree?m_state.expanded:QSet<QString>{});m_local->releaseUnreferencedDirectories(retainedDirectories(),true);
    });
    connect(m_local,&LocalFiles::directoryReloaded,this,[this](const QString &path,bool success,int requests){
      const auto key=QStringLiteral("directory:")+LocalFiles::pathIdentity(path);
        const bool current=sameLocation(path,m_state.directory)&&!m_navigationInFlight;
        if(!success||!requests||!current)AppToast::dismiss(this,key);
        if(requests&&current)m_refreshSuccessPending=success&&isVisible();
        if(m_refreshSuccessPending&&requests&&current)m_refreshSuccessNavigation=m_navigationRequest;
       // Native rows publish mutations; reassignment would overwrite the live viewport checkpoint.
        if(current){if(requests)refresh();else updateStatus();publishRefreshSuccess();}
     });connect(m_local,&LocalFiles::directoryReadStarted,this,[this](const QString &path){
      if(!isVisible())return;const auto identity=LocalFiles::pathIdentity(path);bool disclosure=false;for(const auto &expanded:m_state.expanded)if(LocalFiles::pathIdentity(expanded)==identity){disclosure=true;break;}
      if(!sameLocation(path,m_state.directory)&&!(m_tabPreparationPending&&sameLocation(path,m_tabPreparationTarget))&&!disclosure)return;
      // A deadline stays generic until the real receipt replaces or dismisses it.
      AppToast::showAfter(this,QStringLiteral("directory:")+LocalFiles::pathIdentity(path),labelText(u"\u6682\u65f6\u65e0\u6cd5\u8bbf\u95ee\u6b64\u4f4d\u7f6e\uff0c\u6b63\u5728\u7ee7\u7eed\u5c1d\u8bd5"),AppToast::Level::Error,1000);});
    connect(m_local,&LocalFiles::directoryReloadFailed,this,[this](const QString &path,const QVariantMap &receipt,int requests){
      if(!isVisible())return;const auto identity=LocalFiles::pathIdentity(path);
      bool disclosure=false;for(const auto &expanded:m_state.expanded)if(LocalFiles::pathIdentity(expanded)==identity){disclosure=true;break;}
      const bool target=sameLocation(path,m_state.directory)||(m_tabPreparationPending&&sameLocation(path,m_tabPreparationTarget))||disclosure;
      if(m_navigationInFlight||!target)return;
      const auto message=fileReadFailureMessage(path,receipt);
      // The keyed notification is only the in-flight deadline. Terminal
      // failures return to the shared toast boundary so equal messages still
      // aggregate instead of accumulating as delayed per-path receipts.
      if(requests){AppToast::dismiss(this,QStringLiteral("directory:")+LocalFiles::pathIdentity(path));AppToast::show(this,message,AppToast::Level::Error);}
    });
    connect(m_local,&QAbstractItemModel::rowsRemoved,this,[this]{
      if(!validDirectory(m_state.directory))queueRefresh();
       else if(!m_pendingRestoration)m_local->watchDirectory(m_state.directory,m_state.mode==Mode::Tree?m_state.expanded:QSet<QString>{});
    });
    connect(m_local,&LocalFiles::fileRenamed,this,[this](const QString &parent,const QString &before,const QString &after){
      const auto oldPath=QDir(parent).filePath(before),newPath=QDir(parent).filePath(after);
      const auto previous=m_state.directory;
      if(!m_pendingRestoration&&!m_navigationInFlight)captureScrollPosition(m_state);
      const auto replace=[&](QString &path){path=FileLocations::rebasePath(path,oldPath,newPath);};
      m_state.rebasePaths(oldPath,newPath);m_structureAnchor.rebasePaths(oldPath,newPath);m_navigationOrigin.rebasePaths(oldPath,newPath);replace(m_navigationPending);
       if(m_tabProjectionActive&&m_snapshot&&m_state.rows)m_snapshot->replaceRenamedRows(m_state.rows,oldPath,newPath);
      // Cached nodes retain their identity. Rebinding an unchanged root would
      // replay navigation scroll and expansion over the user's live viewport.
      if(previous!=m_state.directory){m_state.tabCacheToken.clear();refresh(false);emit directoryChanged(m_state.directory);}
      else {updateNavigation();updateStatus();}
    });
    connect(this,&FileBrowser::restorationReady,this,&FileBrowser::verifyStartupPreview);
     connect(this,&FileBrowser::presentationPrepared,this,&FileBrowser::verifyStartupPreview);
     connect(this,&FileBrowser::restorationReady,this,&FileBrowser::publishRefreshSuccess);
     connect(this,&FileBrowser::presentationPrepared,this,&FileBrowser::publishRefreshSuccess);
    connect(m_local, &FileDirectoryModel::directoryLoaded, this, [this](const QString &path) {
      startupDirectoryVerified(path,true);
      if(m_unavailableRestoration&&sameLocation(path,m_state.directory)){
        m_pendingRestoration=true;
        QMetaObject::invokeMethod(this,[this,path]{
          if(!m_unavailableRestoration||!m_pendingRestoration||!sameLocation(path,m_state.directory)||!m_local)return;
          // Watcher reads started while the root was unavailable may still
          // deliver old failures. Retire those automatic child requests before
          // re-admitting the saved tree under the recovered root.
          m_local->watchDirectory(path,{});
          for(const auto &child:std::as_const(m_state.expanded)){
            m_local->cancelLocationPreparation(child,this);
            m_local->beginDirectoryRetry(child);
          }
          if(m_hasUnavailableState)m_state=m_unavailableState;
          m_unavailableRestoration=false;createView();
        },Qt::QueuedConnection);
      }
      if(sameLocation(path,m_state.directory)&&path!=m_state.directory){
        m_state.directory=path;
        if(m_state.historyIndex>=0&&m_state.historyIndex<m_state.history.size())m_state.history[m_state.historyIndex].directory=path;
        emit directoryChanged(path);
      }
      if(m_restorationAdmissionPending){createView();return;}
      if(sameLocation(path,m_state.directory)){updateNavigation();updateStatus();}
      // A live projection publishes directoryReady only after invalidating its
      // admission filter. Native loaded alone is too early to restore rows.
      // Retained snapshots have no such connection and still settle here.
      const auto *projection=m_view?qobject_cast<FileViewFilter *>(m_view->model()):nullptr;
      if(projection&&projection->sourceModel()==m_local)return;
      // Star projections synchronize their rows in response to the same
      // receipt, after this earlier connection. Finish disclosure once that
      // projection has consumed it so the requested row can be resolved.
      if(m_starResults)QMetaObject::invokeMethod(this,[this,path]{if(m_starResults)completeTreeDisclosureIntent(path);},Qt::QueuedConnection);
      if((m_snapshot||m_pendingRestoration)&&settleRestoration())emit restorationReady();
    });
     connect(m_local,&LocalFiles::directoryLoadFailed,this,[this](const QString &path,const QVariantMap &receipt){
       recordRestorationFailure(path,receipt);
      startupDirectoryVerified(path,false);
      if(sameLocation(path,m_state.directory)&&m_pendingRestoration){
        if(!m_hasUnavailableState){m_unavailableState=m_state;m_hasUnavailableState=true;}
        m_unavailableRestoration=true;m_preserveUnavailableViewport=true;
      }
       if(m_restorationAdmissionPending){createView();return;}
      if(sameLocation(path,m_state.directory))updateStatus();
      if((m_snapshot||m_pendingRestoration)&&settleRestoration())emit restorationReady();
    });
    connect(m_local,&LocalFiles::operationFinished,this,[this](bool ok,const QString &message){updateStatus();AppToast::show(this,message,ok?AppToast::Level::Success:AppToast::Level::Error);});
    auto *busyResolution=new FileBusyResolution(this);
    connect(FileOperations::instance(),&FileOperations::nativeFailure,this,[this,busyResolution](quint64 id,QObject *requester,const QVariantMap &receipt){
      if(requester==m_local)busyResolution->offer(id,receipt);
    });
    connect(m_local,&QAbstractItemModel::rowsInserted,this,[this]{
      if((m_snapshot||m_pendingRestoration)&&m_state.directory.isEmpty())QMetaObject::invokeMethod(this,[this]{
        if((m_snapshot||m_pendingRestoration)&&settleRestoration())emit restorationReady();
      },Qt::QueuedConnection);
    });
  }
  const auto metrics = [this] {
    m_layout->setSpacing(m_path?Theme::dp(Theme::controlSpacing/2):0);
    if(m_navigationRow)m_navigationRow->setSpacing(Theme::dp(Theme::controlSpacing/4));
    if(m_historyButtons)m_historyButtons->layout()->setSpacing(Theme::dp(Theme::controlSpacing/4));
    if(m_addressRow)m_addressRow->setSpacing(Theme::dp(Theme::controlSpacing));
    if(m_zoom)m_zoom->setFixedWidth(Theme::dp(96));
    if(m_status)m_status->setFont(Theme::font(Theme::auxiliaryFontPixels()));
  };
  connect(Theme::notifier(), &Theme::Notifier::scaleChanged, this, metrics); metrics();
  if(initialState)m_state=*initialState;
  else {m_state.history.append(Location{});m_state.historyIndex=0;}
  if(preferences&&m_local)loadPreferences(m_state,!initialState);
  if(initialState||(preferences&&m_local)){const auto initial=m_state;restoreState(initial);}
  else createView();
  m_preferences=preferences&&m_local;
  if(m_preferences)enableToolbarHint();
  if(m_local)enableStarSearchHint();
}
void FileBrowser::setShellWindowRegistrationEnabled(bool enabled){
  if(m_allowShellReuse==enabled)return;m_allowShellReuse=enabled;
#ifdef Q_OS_WIN
  if(enabled&&m_local)m_shellBinding=connect(FileManagerIntegration::notifier(),&FileManagerIntegration::Notifier::enabledChanged,this,[this](bool){updateShellRegistration();});
  else {disconnect(m_shellBinding);m_shellBinding={};}
#endif
  updateShellRegistration();
}
void FileBrowser::updateShellRegistration(){
#ifdef Q_OS_WIN
  const bool enabled=m_local&&m_allowShellReuse&&FileManagerIntegration::enabled();
  if(enabled&&!m_shellRegistration)m_shellRegistration=new FileShellRegistration(this);
  else if(!enabled){delete m_shellRegistration;m_shellRegistration=nullptr;}
#endif
}
void FileBrowser::openAddress(const QString &address,const QStringList &selection){
  if(m_local){
    if(m_locationJob)m_locationJob->store(true);const auto request=++m_locationRequest;
    if(FileLocations::terminalCommand(address)){
      if(FileLocations::openTerminal(address,m_state.directory))m_path->setEditing(false);
      else AppToast::show(this,labelText(u"\u65e0\u6cd5\u6253\u5f00\u7cfb\u7edf\u7ec8\u7aef"),AppToast::Level::Error);return;
    }
    const auto location=FileLocations::browserLocation(address);
    if(location.nativePending){
      const QPointer<FileBrowser> owner=this;
      m_locationJob=FileShellCommands::resolveBrowserLocation(location.directory,this,[owner,request,selection](QVariantMap receipt){
        if(!owner||owner->m_locationRequest!=request)return;
        if(receipt.value("ok").toBool())owner->openAddress(receipt.value("path").toString(),selection);
        else if(receipt.value("systemNamespace").toBool())FileShellCommands::openSystemNamespace(receipt.value("address").toString(),owner,[owner](bool okay){if(owner&&okay)owner->m_path->setEditing(false);});
        else owner->m_status->setText(labelText(u"\u65e0\u6cd5\u8bbf\u95ee\u6b64\u4f4d\u7f6e"));
      });return;
    }
    const auto path=location.valid?location.directory:FileLocations::localAddress(address,m_state.directory);
    if(!location.valid&&!address.trimmed().isEmpty()&&path.isEmpty()){m_status->setText(labelText(u"\u8def\u5f84\u4e0d\u5b58\u5728"));return;}
    if(!selection.isEmpty())clearRevealFilters();
    if(requestNavigation(path,selection))m_path->setEditing(false);return;
  }
  const auto parts=address.split('/',Qt::SkipEmptyParts);QModelIndex parent;
  for(const auto &part:parts){
    bool found=false;
    for(int row=0;row<m_projection->rowCount(parent);++row){
      const auto entry=m_projection->index(row,nameColumn(),parent);
      if(entry.data(FileModel::FolderRole).toBool()&&entry.data().toString()==part){parent=entry.siblingAtColumn(0);found=true;break;}
    }
    if(!found){m_status->setText(labelText(u"\u8def\u5f84\u4e0d\u5b58\u5728"));return;}
  }
  navigate(parent.data(FileModel::IdentityRole).toString());m_path->setEditing(false);
}
ActionButton *FileBrowser::addCommand(QAction *action,bool primary,CommandRole role){
  if(!m_fieldRow)return nullptr;
  auto *button=new ActionButton(action,action->property("glyph").toString(),0,this,primary?ActionButton::Appearance::Primary:ActionButton::Appearance::Plain,ActionButton::Density::Compact);
  m_fieldRow->addWidget(button);
  if(role==CommandRole::HeaderAlternative){m_headerAlternatives.append(button);button->setVisible(m_state.mode==Mode::Tiles);}
  return button;
}
void FileBrowser::startupDirectoryVerified(const QString &directory,bool success){
  FileThumbnailCache::revalidatePresentation(directory);
  if(!m_startupVerificationStarted)return;
  m_startupVerificationDirectories.remove(LocalFiles::pathIdentity(directory));
  if(sameLocation(directory,m_state.directory)){
    if(!success)m_startupVerificationDirectories.clear();
    else if(m_local){
      m_local->watchDirectory(m_state.directory,m_state.mode==Mode::Tree?m_state.expanded:QSet<QString>{});
      const auto pending=std::exchange(m_startupVerificationDirectories,{});
      for(const auto &child:std::as_const(m_state.expanded)){
        const auto identity=LocalFiles::pathIdentity(child);
        if(pending.contains(identity)){m_startupVerificationDirectories.insert(identity);m_local->reloadDirectory(child,false,true);}
      }
    }
  }
  if(m_startupVerificationDirectories.isEmpty()){m_startupPreview=false;m_retainedPresentation=false;m_startupVerificationStarted=false;}
}
void FileBrowser::verifyStartupPreview(){
  if((!m_startupPreview&&!m_retainedPresentation)||m_startupVerificationStarted||m_retainedSnapshotPending||!m_retainedFrameSeen||!m_local||!isVisible()||m_presentationInFlight||!m_view)return;
  m_startupVerificationStarted=true;
  const bool early=std::exchange(m_earlyVerificationPending,false);
  if(!early)m_local->reloadDirectory(m_state.directory,false,true,true);
  if(m_earlyVerificationReceipt){auto receipt=std::exchange(m_earlyVerificationReceipt,std::function<void()>{});receipt();}
}
FileBrowser::~FileBrowser(){TileThumbnails::releaseCachedPresentation(this);savePreferences();m_restoring=true;delete m_shellRegistration;m_shellRegistration=nullptr;releaseView();m_filter->setSourceModel(nullptr);if(!m_queryLease)delete m_starResults;m_queryLease.reset();m_starResults=nullptr;}
void FileBrowser::rebuildHistoryButtons(){
  delete m_historyButtons;m_historyButtons=nullptr;m_back=nullptr;m_forward=nullptr;
  if(!m_navigationRow||RuntimePaths::settings().value("fileBrowser/hideHistoryButtons",false).toBool())return;
  m_historyButtons=new QWidget(m_navigationRow->parentWidget());auto *row=new QHBoxLayout(m_historyButtons);row->setContentsMargins(0,0,0,0);row->setSpacing(Theme::dp(Theme::controlSpacing/4));
  m_historyButtons->installEventFilter(this);
  const auto command=[this,row](const char *name,const char16_t *title,const char *glyph,auto handler){
    auto *action=new QAction(m_historyButtons);action->setObjectName(name);action->setToolTip(labelText(title));
    auto *button=new ActionButton(action,glyph,30,m_historyButtons,ActionButton::Appearance::Plain,ActionButton::Density::Compact);button->installEventFilter(this);row->addWidget(button);
    connect(action,&QAction::triggered,this,handler);return action;
  };
  m_back=command("browserBack",u"\u540e\u9000","back",&FileBrowser::back);
  m_forward=command("browserForward",u"\u524d\u8fdb","forward",&FileBrowser::forward);
  m_navigationRow->insertWidget(0,m_historyButtons);
}
void FileBrowser::showToolbarMenu(QWidget *toolbar,const QPoint &point){
  auto *menu=new AppMenu(this);auto *hide=menu->addAction(labelText(u"\u9690\u85cf\u524d\u8fdb\u540e\u9000\u6309\u94ae"));hide->setObjectName("hideHistoryButtons");hide->setCheckable(true);
  hide->setChecked(RuntimePaths::settings().value("fileBrowser/hideHistoryButtons",false).toBool());
  connect(hide,&QAction::triggered,this,[this](bool checked){
    auto settings=RuntimePaths::settings();settings.setValue("fileBrowser/hideHistoryButtons",checked);settings.sync();
    if(settings.status()!=QSettings::NoError){AppToast::show(this,labelText(u"\u65e0\u6cd5\u4fdd\u5b58\u5de5\u5177\u6761\u8bbe\u7f6e"),AppToast::Level::Error);return;}
    rebuildHistoryButtons();updateNavigation();
  });
  auto *replace=menu->addAction(labelText(u"\u4ee3\u66ff\u7cfb\u7edf\u8d44\u6e90\u7ba1\u7406\u5668"));replace->setObjectName("replaceSystemFileManager");replace->setCheckable(true);replace->setChecked(FileManagerIntegration::enabled());
  connect(replace,&QAction::triggered,this,[this](bool checked){
    QString error;
    if(!FileManagerIntegration::setEnabled(checked,RuntimePaths::launchTarget(QCoreApplication::applicationFilePath()),&error)){
      qWarning("Default file manager change failed: %s",qPrintable(error));
      AppToast::show(this,labelText(u"\u65e0\u6cd5\u66f4\u6539\u9ed8\u8ba4\u6587\u4ef6\u5939\u6253\u5f00\u65b9\u5f0f"),AppToast::Level::Error);
    }
  });
  connect(menu,&QMenu::aboutToShow,this,&FileBrowser::toolbarMenuOpened);
  connect(menu,&QMenu::aboutToHide,menu,&QObject::deleteLater);menu->popup(toolbar?toolbar->mapToGlobal(point):point);
}
void FileBrowser::setHeaderDesignHeight(int height){
  m_headerDesignHeight=qMax(0,height);
  if(auto *table=qobject_cast<FileTable *>(m_view))FileTable::setHeaderDesignHeight(table->horizontalHeader(),m_headerDesignHeight);
  if(auto *tree=qobject_cast<FileTree *>(m_view))FileTable::setHeaderDesignHeight(tree->header(),m_headerDesignHeight);
}
void FileBrowser::enablePreferences(bool restoreLocation){
  if(m_preferences||!m_local)return;
  auto restored=state();const bool location=loadPreferences(restored,restoreLocation);
  if(location){restoreState(restored);m_preferences=true;enableToolbarHint();return;}
  m_state=restored;m_pendingRestoration=true;
  setZoom(m_state.mode==Mode::Tiles?m_state.tileZoom:m_state.treeZoom);
  restoreViewPreferences();sort(m_state.sortColumn,m_state.sortOrder);
  if(settleRestoration())emit restorationReady();
  m_preferences=true;
  enableToolbarHint();
}
bool FileBrowser::loadPreferences(State &restored,bool restoreLocation){
  auto settings=RuntimePaths::settings();
  restored.treeZoom=qBound(80,settings.value("fileBrowser/treeZoom",restored.treeZoom).toInt(),160);
  restored.tileZoom=qBound(FileDelegate::TileMinimumZoom,settings.value("fileBrowser/tileZoom",restored.tileZoom).toInt(),FileDelegate::TileMaximumZoom);
  restored.treeHeader=settings.value("fileBrowser/treeHeader",restored.treeHeader).toByteArray();
  restored.detailsHeader=settings.value("fileBrowser/detailsHeader",restored.detailsHeader).toByteArray();
  restored.computerTreeHeader=settings.value("fileBrowser/computerTreeHeader",restored.computerTreeHeader).toByteArray();
  restored.computerDetailsHeader=settings.value("fileBrowser/computerDetailsHeader",restored.computerDetailsHeader).toByteArray();
  if(!restoreLocation)return false;
  const auto saved=(m_locationRead?m_locationRead(&m_locationStorageOkay):RuntimePaths::userData("fileBrowser/location",&m_locationStorageOkay)).toMap();
  if(!m_locationStorageOkay||saved.isEmpty())return false;
  if(saved.value("schema").toInt()!=1){m_locationStorageOkay=false;return false;}
  const auto directory=saved.value("directory").toString();if(directory.size()>32768){m_locationStorageOkay=false;return false;}
  FileVolumes::instance()->restoreLabelHints(saved.value("volumeLabels").toMap());
  restored.directory=directory;restored.expanded.clear();
  for(const auto &path:saved.value("expanded").toStringList())if(!path.isEmpty()&&path.size()<=32768)restored.expanded.insert(path);
  restored.normalizeExpanded();
  restored.mode=static_cast<Mode>(qBound(0,saved.value("mode",int(restored.mode)).toInt(),2));
  restored.sortColumn=qBound(-1,saved.value("sortColumn",restored.sortColumn).toInt(),3);
  restored.sortOrder=saved.value("sortOrder").toInt()==int(Qt::DescendingOrder)?Qt::DescendingOrder:Qt::AscendingOrder;
  restored.scroll={qMax(0,saved.value("scrollX").toInt()),qMax(0,saved.value("scrollY").toInt())};
  restored.scrollIdentity=saved.value("scrollIdentity").toString();restored.scrollOffset=saved.value("scrollOffset").toInt();
  if(!saved.value("cacheStale").toBool())restored.rows=FileStartupSnapshot::decode(saved.value("firstScreen").toMap(),restored.directory);
  return true;
}
void FileBrowser::savePreferences(){
  if(!m_preferences)return;
  const auto current=state();auto settings=RuntimePaths::settings();
  if(settings.status()!=QSettings::NoError)return;
  const QVariantMap values{{"fileBrowser/treeZoom",current.treeZoom},{"fileBrowser/tileZoom",current.tileZoom},
      {"fileBrowser/treeHeader",current.treeHeader},{"fileBrowser/detailsHeader",current.detailsHeader},
      {"fileBrowser/computerTreeHeader",current.computerTreeHeader},{"fileBrowser/computerDetailsHeader",current.computerDetailsHeader}};
  bool changed=false;
  for(auto it=values.cbegin();it!=values.cend();++it)if(settings.value(it.key())!=it.value()){
    settings.setValue(it.key(),it.value());changed=true;
  }
  if(changed)settings.sync();
  if(m_locationStorageOkay){
    QStringList expanded=current.expanded.values();expanded.sort();
    QVariantMap location{{"schema",1},{"directory",current.directory},{"expanded",expanded},{"mode",int(current.mode)},
      {"sortColumn",current.sortColumn},{"sortOrder",int(current.sortOrder)},{"scrollX",current.scroll.x()},{"scrollY",current.scroll.y()},
      {"scrollIdentity",current.scrollIdentity},{"scrollOffset",current.scrollOffset},{"volumeLabels",FileVolumes::instance()->labelHints()}};
    bool okay=false;const auto previous=m_locationRead?m_locationRead(&okay):RuntimePaths::userData("fileBrowser/location",&okay);
    if(!m_pendingRestoration&&!m_navigationInFlight&&!m_presentationInFlight&&!m_startupPreview&&
       current.query.isEmpty()&&!current.starredOnly&&current.filterType==0&&current.dateFrom.isEmpty()&&current.dateTo.isEmpty()){
      const auto screen=FileStartupSnapshot::capture(m_local,m_view,current.directory,current.tileZoom);
      if(!screen.isEmpty())location.insert("firstScreen",screen);
    }else if(previous.toMap().value("directory").toString()==current.directory){
      const auto screen=previous.toMap().value("firstScreen");if(screen.isValid())location.insert("firstScreen",screen);
    }
    if(okay&&previous.toMap()!=location&&!(m_locationWrite?m_locationWrite(location):RuntimePaths::setUserData("fileBrowser/location",location)))qWarning("Browser location preferences could not be saved");
  }
}
void FileBrowser::checkpointPresentation(){
  if(!m_view||m_pendingRestoration||!isVisible()||window()->isMinimized())return;
  m_state=state();
  if(m_structureAnchorValid){
    m_structureAnchor.scroll=m_state.scroll;m_structureAnchor.scrollIdentity=m_state.scrollIdentity;
    m_structureAnchor.scrollOffset=m_state.scrollOffset;
  }
}
FileBrowser::State FileBrowser::retirementState(qint64 snapshotBudget) const {
  auto result=retainedState();
  if(m_local&&m_startupPreview&&m_view)
    result.rows=FileStartupSnapshot::decode(FileStartupSnapshot::capture(m_local,m_view,result.directory,result.tileZoom),result.directory);
  else if(m_local&&!m_snapshot&&!m_pendingRestoration&&!m_navigationInFlight)
    result.rows=LocalFileSnapshot::capture(m_local,result.directory,result.expanded,snapshotBudget);
  return result;
}
void FileBrowser::captureMutationState() {
  if(Theme::frameDiagnosticsEnabled())qInfo()<<"browser-selection-checkpoint"<<m_state.selection.size()<<selectedIds().size()<<m_pendingRestoration<<m_restoring<<m_structureDepth;
  if (!m_refreshQueued && !m_pendingRestoration && !m_navigationInFlight && m_view) {
    m_state.selection = selectedIds(); m_state.scroll = {m_view->horizontalScrollBar()->value(),m_view->verticalScrollBar()->value()};
  }
  m_restoring = true;
}
void FileBrowser::queueRefresh() {
  if (m_refreshQueued) return;
  m_refreshQueued = true;
  QMetaObject::invokeMethod(this,[this] {
    m_refreshQueued = false;
    if (!m_local&&!validDirectory(m_state.directory)) m_state.directory.clear();
    m_restoring = false; refresh();
  },Qt::QueuedConnection);
}
void FileBrowser::removeExpandedUnder(const QString &path){
  if(path.isEmpty())return;const auto parent=LocalFiles::pathIdentity(path);
  for(auto it=m_state.expanded.begin();it!=m_state.expanded.end();){const auto id=LocalFiles::pathIdentity(*it);
    if(id==parent||id.startsWith(parent+'/'))it=m_state.expanded.erase(it);else ++it;
  }
}
void FileBrowser::beginStructureChange(){
  if(m_structureDepth++||m_structureAnchorValid||!m_view)return;
  if(m_preserveUnavailableViewport||m_restoring||m_pendingRestoration||m_navigationInFlight||(m_snapshot&&!m_tabProjectionActive)||m_view->model()->property("fileSortInProgress").toBool())return;
  m_structureAnchor.directory=m_state.directory;captureScrollPosition(m_structureAnchor);m_structureAnchorValid=true;
}
void FileBrowser::endStructureChange(){
  if(!m_structureDepth||--m_structureDepth||!m_structureAnchorValid||m_structureCommitQueued)return;
  m_structureCommitQueued=true;const QPointer<QAbstractItemView> target=m_view;
  QMetaObject::invokeMethod(this,[this,target]{
    if(!target||target!=m_view)return;
    commitStructureChange();
  },Qt::QueuedConnection);
}
void FileBrowser::commitStructureChange(){
  if(m_structureDepth||!m_structureCommitQueued)return;
  m_structureCommitQueued=false;const bool valid=m_structureAnchorValid;
  m_structureAnchorValid=valid&&m_structureAnchorAwaitingReceipt;
  if(!valid||m_restoring||m_pendingRestoration||(m_snapshot&&!m_tabProjectionActive)||!sameLocation(m_structureAnchor.directory,m_state.directory))return;
  if(m_tabProjectionActive&&m_local&&!m_starResults&&!m_state.directory.isEmpty()){
    const auto root=m_view->rootIndex();
    if(!root.isValid()||!sameLocation(root.data(FileModel::IdentityRole).toString(),m_state.directory)){
      m_pendingRestoration=true;if(settleRestoration())emit restorationReady();return;
    }
  }
  const QScopedValueRollback<bool> restoring(m_restoring,true);
  SmoothScroll::preserveMotionDuring(m_view,[this]{
    m_view->doItemsLayout();
    m_state.scroll=m_structureAnchor.scroll;m_state.scrollIdentity=m_structureAnchor.scrollIdentity;m_state.scrollOffset=m_structureAnchor.scrollOffset;
    restoreScrollPosition();
  });
}
void FileBrowser::noteTreeDisclosureIntent(QTreeView *tree,const QModelIndex &index,bool awaitReceipt){
  noteViewportIntent();
  if(!tree||!index.isValid()||tree!=m_view)return;
  m_structureAnchor.directory=m_state.directory;
  m_structureAnchor.scroll={tree->horizontalScrollBar()->value(),tree->verticalScrollBar()->value()};
  m_structureAnchor.scrollIdentity=index.data(FileModel::IdentityRole).toString();
  m_structureAnchor.scrollOffset=tree->visualRect(index).top();
  m_structureAnchorValid=!m_structureAnchor.scrollIdentity.isEmpty();
  m_structureAnchorAwaitingReceipt=m_structureAnchorValid&&awaitReceipt;
  if(m_structureAnchorValid&&!m_structureAnchorAwaitingReceipt&&!m_structureCommitQueued){
    m_structureCommitQueued=true;const QPointer<QAbstractItemView> target=m_view;
    QMetaObject::invokeMethod(this,[this,target]{if(target&&target==m_view)commitStructureChange();},Qt::QueuedConnection);
  }
}
void FileBrowser::completeTreeDisclosureIntent(const QString &path){
  const auto identity=LocalFiles::pathIdentity(path);
  if(m_pendingTreeDisclosures.remove(identity))
    if(auto *tree=qobject_cast<FileTree *>(m_view)){
      const auto index=viewIndex(path);
      bool requested=false;for(const auto &expanded:m_state.expanded)if(LocalFiles::pathIdentity(expanded)==identity){requested=true;break;}
       if(index.isValid()&&requested){const QPointer<FileTree> owner=tree;const QPersistentModelIndex target=index.siblingAtColumn(0);
         QMetaObject::invokeMethod(tree,[owner,target]{if(owner&&target.isValid()){owner->doItemsLayout();owner->completeUserExpansion(target);}},Qt::QueuedConnection);}
    }
  if(!m_structureAnchorAwaitingReceipt||LocalFiles::pathIdentity(path)!=LocalFiles::pathIdentity(m_structureAnchor.scrollIdentity))return;
  m_structureAnchorAwaitingReceipt=false;
  if(!m_structureAnchorValid||m_structureCommitQueued)return;
  m_structureCommitQueued=true;const QPointer<QAbstractItemView> target=m_view;
  QMetaObject::invokeMethod(this,[this,target]{if(target&&target==m_view)commitStructureChange();},Qt::QueuedConnection);
}
void FileBrowser::cancelTreeDisclosureIntent(const QString &path){
  const auto identity=LocalFiles::pathIdentity(path);
  if(!m_pendingTreeDisclosures.contains(identity))return;
  m_pendingTreeDisclosures.remove(identity);
  for(auto it=m_state.expanded.begin();it!=m_state.expanded.end();)
    if(LocalFiles::pathIdentity(*it)==identity)it=m_state.expanded.erase(it);else ++it;
  completeTreeDisclosureIntent(path);
}
bool FileBrowser::settleRestoration(){
  if(!m_view||m_mediaFilterPreparation||m_mediaRestorePreparation||m_presentationInFlight||m_navigationInFlight||m_settlingRestoration||m_tabPreparationPending)return false;
  if(m_unavailableRestoration&&m_local&&m_local->isDirectoryLoaded(m_state.directory))return false;
  const QScopedValueRollback<bool> settling(m_settlingRestoration,true);
  // Presentation preparation is also called on an already live view. A
  // completed restoration is not an instruction to replay its old viewport.
  if(!m_pendingRestoration&&(!m_snapshot||m_tabProjectionActive))return true;
  const QScopedValueRollback<bool> restoring(m_restoring,true);
  const auto settle=[](auto &&self,QWidget *widget)->void {
    if(widget->layout())widget->layout()->activate();
    for(auto *child:widget->findChildren<QWidget *>(QString(),Qt::FindDirectChildrenOnly))
      if(!child->isWindow()&&!child->isHidden())self(self,child);
  };
  settle(settle,this);
  if(m_path)m_path->settleLayout();
  if(m_tabProjectionActive)return settleTabProjection();
  auto expanded=m_state.expanded.values();
  std::sort(expanded.begin(),expanded.end(),[](const QString &one,const QString &two){return one.size()==two.size()?one<two:one.size()<two.size();});
  const bool retainedQuery=m_starResults&&m_starResults->flatResults()&&m_starResults->complete();
  const auto rootIdentity=LocalFiles::pathIdentity(m_state.directory);
  // A retained frame is already a complete presentation receipt.  Verify its
  // root before admitting any saved child reads; otherwise one disconnected
  // tab fans out into every expanded descendant and starves unrelated work.
  const bool retainedRootVerification=m_local&&m_retainedPresentation&&
    (!m_startupVerificationStarted||m_startupVerificationDirectories.contains(rootIdentity));
  bool pending=m_local&&!retainedQuery&&!m_local->isDirectoryLoaded(m_state.directory)&&!m_local->hasDirectoryLoadError(m_state.directory);
  if(m_local&&!m_state.directory.isEmpty()&&!retainedRootVerification){
    const auto root=m_local->index(m_state.directory);
    if(root.isValid()){if(m_local->canFetchMore(root))m_local->fetchMore(root);}
    else if(!m_local->hasDirectoryLoadError(m_state.directory))m_local->prepareLocation(m_state.directory,this);
  }
  const bool rootReady=!m_local||m_local->isDirectoryLoaded(m_state.directory),unavailableRoot=m_local&&m_local->hasDirectoryLoadError(m_state.directory)&&!rootReady;
  if(!retainedQuery&&!unavailableRoot&&rootReady)if(auto *tree=qobject_cast<FileTree *>(m_view))for(const auto &id:expanded){
     if(m_local&&restorationBranchFailed(id))continue;
    if(m_local&&!m_local->isDirectoryLoaded(id)&&!m_local->hasDirectoryLoadError(id)&&!retainedRootVerification)m_local->prepareLocation(id,this,{},true);
    if(m_local&&!m_local->isDirectoryLoaded(id)){
      // Verification may suppress native fan-out, never structural admission.
      pending=true;
      continue;
    }
    const auto index=viewIndex(id).siblingAtColumn(0);
    if(!index.isValid())continue;
    tree->restoreItemExpanded(index,true);
  }
  if(pending&&!m_snapshot)return false;
  if(m_treeRestoreMasked){m_treeRestoreMasked=false;refresh(false);logTreeRestore(unavailableRoot?"unavailable":"ready");}
  if(m_snapshot&&!pending){
    m_state=state();m_state.rows.reset();auto *retired=m_snapshot;m_snapshot=nullptr;
    m_pendingRestoration=true;m_projection=m_local;m_filter->setSourceModel(m_projection);
    if(auto *table=qobject_cast<FileTable *>(m_view))static_cast<QSortFilterProxyModel *>(table->model())->setSourceModel(m_projection);
    refresh(false);restoreViewPreferences();sort(m_state.sortColumn,m_state.sortOrder);
    m_settlingRestoration=false;const bool ready=settleRestoration();delete retired;return ready;
  }
  if(m_snapshot&&!m_pendingRestoration)return false;
  m_view->doItemsLayout();
  restoreSelection();
  restoreScrollPosition();
   m_pendingRestoration=false;m_failedRestorationBranches.clear();if(m_ensureSelectionVisible)restoreSelection();return !m_snapshot;
}
void FileBrowser::prepareCachedPresentation(const QString &directory,const QVariantList &rows,QObject *owner,std::function<void()> ready,const QByteArray &media){
  std::shared_ptr<QElapsedTimer> trace;if(qEnvironmentVariableIsSet("FRAME_PROFILE_PRESENTATION_STAGES")){trace=std::make_shared<QElapsedTimer>();trace->start();}
  const QPointer<FileBrowser> browser=this;
  SystemFileIcons::instance()->whenCacheReady(owner,[this,browser,directory,rows,media=QByteArray(media),owner,trace,ready=std::move(ready)]()mutable{
  if(!browser)return;
  if(trace)qInfo("presentation-stage cache-ready key=%llu ms=%lld rows=%d",qulonglong(qHash(directory)),trace->elapsed(),int(rows.size()));
  const auto preparation=m_tabPreparations.constFind(LocalFiles::pathIdentity(directory));
  const State requested=preparation==m_tabPreparations.cend()?m_state:preparation.value();
  const bool activeMedia=requested.filterType==FileTypes::Images||requested.filterType==FileTypes::Videos||requested.filterType==FileTypes::Audio;
  if(activeMedia&&media.isEmpty()&&m_local&&m_local->isDirectoryLoaded(directory)){
    media=QByteArray(rows.size(),0);
    for(int i=0;i<rows.size();++i){const auto row=rows[i].toMap();if(row.value("folder").toBool())continue;
      const auto path=row.value("path").toString().isEmpty()?QDir(directory).filePath(row.value("name").toString()):row.value("path").toString();
      const auto value=m_local->index(path).data(FileModel::MediaClassificationRole);
      if(!value.isValid()){media.clear();break;}media[i]=char(value.toInt()+1);
    }
  }
  const bool projected=sameLocation(directory,m_state.directory)||(m_navigationInFlight&&sameLocation(directory,m_navigationPending))||
    preparation!=m_tabPreparations.cend()||(m_starResults&&m_starResults->retainedDirectories().contains(directory));
  QVariantList artwork;
  if(m_local&&projected&&!rows.isEmpty()){
    FilePresentationCandidates::Options options;options.directory=directory;options.query=requested.query;options.scrollIdentity=requested.scrollIdentity;options.media=media;
    options.dateFrom=requested.dateFrom;options.dateTo=requested.dateTo;options.mode=int(requested.mode);options.zoom=requested.tileZoom;
    options.sortColumn=requested.sortColumn;options.sortOrder=requested.sortOrder;options.filterType=requested.filterType;options.regex=requested.regex;options.starredOnly=requested.starredOnly;
    options.viewport=m_view?(m_view->isVisible()?m_view->viewport()->size():m_view->maximumViewportSize()):size();
    artwork=FilePresentationCandidates::select(m_local,rows,options);
    if(requested.mode==Mode::Tree&&!requested.expanded.isEmpty()&&sameLocation(directory,m_state.directory)){
      m_filter->sort(requested.sortColumn,requested.sortOrder);
      const auto root=viewIndex(directory);
      const auto anchor=viewIndex(requested.scrollIdentity);
      const auto visible=FilePresentationCandidates::selectVisibleTree(m_filter,root,anchor,requested.expanded,options.viewport.height());
      if(!visible.isEmpty())artwork=visible;
    }
    const int logicalSide=requested.mode==Mode::Tiles?FileDelegate::tileMetrics(requested.tileZoom).artwork:
      Theme::dp((requested.mode==Mode::Details?36:22)*requested.treeZoom/100.);
    const int physicalSide=qCeil(logicalSide*devicePixelRatioF());
    for(auto &value:artwork){auto item=value.toMap();item.insert("side",physicalSide);value=item;}
  }
  const QPointer<QObject> recipient=owner;const auto continueWithoutArtwork=ready;
  const bool artworkAdmitted=SystemFileIcons::instance()->preparePresentation(artwork,owner,[browser,directory]{return browser&&(browser->sameLocation(directory,browser->m_state.directory)||
      (browser->m_navigationInFlight&&browser->sameLocation(directory,browser->m_navigationPending))||
      browser->m_tabPreparations.contains(LocalFiles::pathIdentity(directory))||
      (browser->m_starResults&&browser->m_starResults->retainedDirectories().contains(directory)));},[this,browser,directory,rows,media,owner,requested,trace,ready=std::move(ready)]()mutable{
  if(!browser)return;
  if(trace)qInfo("presentation-stage artwork-ready key=%llu ms=%lld",qulonglong(qHash(directory)),trace->elapsed());
  const bool current=sameLocation(directory,m_state.directory)||(m_navigationInFlight&&sameLocation(directory,m_navigationPending))||m_tabPreparations.contains(LocalFiles::pathIdentity(directory))||
    (m_starResults&&m_starResults->retainedDirectories().contains(directory));
  if(requested.mode!=Mode::Tiles||!m_local||!current){ready();return;}
  bool preview=false;QSet<QString> extensions;
  for(const auto &value:rows){const auto row=value.toMap();if(row.value("folder").toBool())continue;
    const auto name=row.value("name").toString();
    extensions.insert(name.mid(name.lastIndexOf('.')+1).toLower());
    int flags=0;auto *types=MimeClassificationService::instance();
    if(FileTypes::knownImageName(name)||FileTypes::knownVideoName(name)||
       (!FileTypes::definitelyNotMedia(name)&&(!types||!types->lookup(name,&flags)||(flags&3)))||extensions.size()>=128){preview=true;break;}
  }
  if(!preview){ready();return;}
  const auto budgetEpoch=++m_presentationBudgetEpoch;m_presentationBudgetReadyEpoch=0;m_presentationBudgetViewport=nullptr;
  m_presentationBudgetVisible.clear();
    const bool retained=m_retainedPresentation||requested.retainedRowsPrepared;
    auto prepared=[this,browser,directory,retained,budgetEpoch,trace,ready=std::move(ready)]()mutable{
      if(!browser)return;
      if(trace)qInfo("presentation-stage thumbnails-ready key=%llu ms=%lld",qulonglong(qHash(directory)),trace->elapsed());
      if(retained&&!m_startupVerificationDirectories.contains(LocalFiles::pathIdentity(directory)))FileThumbnailCache::revalidatePresentation(directory);
      if(budgetEpoch==m_presentationBudgetEpoch)m_presentationBudgetReadyEpoch=budgetEpoch;
      ready();
    };
    TileThumbnails::prepareCachedPresentation(owner,rows,directory,requested.scrollIdentity,
      [this,browser,directory,requested,rows,media](const QVariantList &cached){
        QVariantList selected;if(!browser||requested.mode!=Mode::Tiles||!m_local||cached.isEmpty())return selected;QHash<QString,QVariantMap> cachedInfo;
        for(const auto &value:cached){const auto row=value.toMap();cachedInfo.insert(LocalFiles::pathIdentity(row.value("path").toString()),row);}
        const auto metadata=LocalFileSnapshot::fromMetadata(m_local,directory,cached);
        LocalFileSnapshot source(metadata,m_local,nullptr);FileViewFilter filter;
        const bool mediaFilter=requested.filterType==FileTypes::Images||requested.filterType==FileTypes::Videos||requested.filterType==FileTypes::Audio;
        if(mediaFilter){
          if(media.size()!=rows.size())return selected;QHash<QString,int> classified;
          for(int i=0;i<rows.size();++i){const auto row=rows[i].toMap();if(row.value("folder").toBool())continue;
            const auto value=quint8(media.at(i));if(value<1||value>8)return selected;
            const auto path=row.value("path").toString().isEmpty()?QDir(directory).filePath(row.value("name").toString()):row.value("path").toString();
            const auto identity=LocalFiles::pathIdentity(path);if(cachedInfo.contains(identity))classified.insert(identity,int(value)-1);
          }
          for(const auto &value:cached){const auto row=value.toMap();if(row.value("folder").toBool())continue;
            const auto path=row.value("path").toString();const auto found=classified.constFind(LocalFiles::pathIdentity(path));
            if(found==classified.cend()||!source.stageMedia(source.indexForPath(path),*found,source.mediaRevision()))return selected;
          }
          if(!source.commitStagedMedia(source.mediaRevision()))return selected;
        }
        filter.setSourceModel(&source);filter.setQuery(FileViewFilter::isStarQuery(requested.query)?QString():requested.query,requested.regex);
        filter.setStarredOnly(requested.starredOnly||FileViewFilter::isStarQuery(requested.query));
        filter.setConstraints(requested.filterType,requested.dateFrom,requested.dateTo);
        if(requested.sortColumn>=0)filter.sort(requested.sortColumn,requested.sortOrder);
        const auto viewport=m_view?(m_view->isVisible()?m_view->viewport()->size():m_view->maximumViewportSize()):size();
        const auto cell=FileTiles::minimumCellForWidth(viewport.width(),requested.tileZoom);
        const int columns=FileTiles::columnsForWidth(viewport.width(),requested.tileZoom);
        // A hidden view has not resolved its scrollbar and final row clipping.
        // Cover two further complete rows so the hidden-view estimate remains
        // valid after the native scrollbar and saved anchor settle together.
        const int visibleRows=qMax(1,(viewport.height()+cell.height()-1)/qMax(1,cell.height()));
        const int count=columns*(visibleRows+3);
        int side=64;const int physical=qCeil(FileDelegate::tileMetrics(requested.tileZoom).artwork*devicePixelRatioF());
        while(side<physical&&side<1024)side*=2;
        int cap=64;for(int candidate:{128,256,512,1024})if(qint64(candidate)*candidate*4*qMax(1,count)<=TileThumbnails::ByteLimit)cap=candidate;
        side=qMin(side,cap);int anchor=0;
        for(int row=0;row<filter.rowCount();++row)if(LocalFiles::pathIdentity(filter.index(row,0).data(FileModel::IdentityRole).toString())==LocalFiles::pathIdentity(requested.scrollIdentity)){anchor=row;break;}
        // The saved anchor is sampled at the horizontal centre of the view.
        // Native scrolling clamps it when too few rows remain below; derive
        // that clamped first row and retain one preceding row for clipping.
        const int totalRows=(filter.rowCount()+columns-1)/columns;
        int firstRow=qMin(anchor/columns,qMax(0,totalRows-visibleRows));
        firstRow=qMax(0,firstRow-1);
        anchor=firstRow*columns;
        const int budgetEntries=int(FileThumbnailCache::PresentationMemoryLimit/1024)/
          FileThumbnailCache::entryCostKiB(QString(),qint64(side)*side*4);
        const int limit=qMin(qMax(count,budgetEntries),filter.rowCount());
        anchor=qMin(anchor,qMax(0,filter.rowCount()-limit));
        QSet<QString> admitted;
        const auto appendIndex=[&](const QModelIndex &index){const auto path=index.data(FileModel::PathRole).toString();
          if(admitted.contains(path))return;admitted.insert(path);
          const auto info=cachedInfo.value(LocalFiles::pathIdentity(path));selected.append(QVariantMap{{"path",path},{"bytes",index.data(FileModel::BytesRole)},
            {"modified",index.data(FileModel::ModifiedTimeRole).toDateTime().toMSecsSinceEpoch()},
            {"previewSide",FileTypes::nativeImageReader(path)?qMin(side,256):side},{"cacheSide",info.value("cacheSide")},{"cacheStamp",info.value("cacheStamp")}});
        };
        // Once the real view exists, its laid-out visible identities are the
        // presentation demand. A model ordinal estimate must not replace them.
        if(!m_pendingRestoration&&sameLocation(directory,m_state.directory))
          if(auto *tiles=qobject_cast<FileTiles *>(m_view))
            for(const auto &index:tiles->visibleIndexes(tiles->viewport()->rect()))
              if(selected.size()<limit&&!index.data(FileModel::FolderRole).toBool())appendIndex(index);
        for(int row=anchor;row<filter.rowCount()&&selected.size()<limit;++row)appendIndex(filter.index(row,0));
        return selected;
      },std::move(prepared),retained?FileThumbnailCache::ReadPolicy::RetainedPresentation:FileThumbnailCache::ReadPolicy::VerifiedSource,this);
  },(m_retainedPresentation&&!m_state.tabCacheToken.isEmpty()&&sameLocation(directory,m_state.directory))||requested.retainedRowsPrepared);
  if(!artworkAdmitted&&browser&&recipient&&continueWithoutArtwork)continueWithoutArtwork();
  });
}
void FileBrowser::setMode(Mode mode) {
  if (m_state.mode == mode) return;
  m_reuseNavigationView=false;
  m_state = state(); m_state.mode = mode; m_state.scroll = {};m_state.scrollIdentity.clear();m_state.scrollOffset=0;createView();updateStatus();
}
void FileBrowser::releaseView(){
  m_middleFolder=QPersistentModelIndex();
  m_pendingTreeDisclosures.clear();
  if(m_tabProjectionActive&&m_snapshot)m_snapshot->bindDisclosureGuard(nullptr);
  auto *retired=m_view;m_view=nullptr;if(!retired)return;
  delete m_viewSubscriptions;m_viewSubscriptions=nullptr;
  const QPointer<FileBrowser> alive(this);const bool wasRestoring=m_restoring;m_restoring=true;
  retired->removeEventFilter(this);retired->viewport()->removeEventFilter(this);
  for(auto *object:retired->findChildren<QObject *>())disconnect(object,nullptr,this,nullptr);
  for(auto *object:retired->children())if(auto *commands=dynamic_cast<FileRowActions *>(object))delete commands;
  for(auto *object:retired->children())if(auto *pointer=qobject_cast<SelectionBand *>(object))delete pointer;
  disconnect(retired,nullptr,this,nullptr);
  m_layout->removeWidget(retired);
  m_layout->setStretch(m_layout->count()-2,1);
  if(!FileDragSource::retireViewAfterDrag(retired))delete retired;
  if(alive)m_restoring=wasRestoring;
}
void FileBrowser::prepareViewportPresentation(){
  if(layout())layout()->activate();
  if(!m_view||m_presentationInFlight||m_decorationInFlight||!m_local||!m_local->isDirectoryLoaded(m_state.directory))return;
  // The hidden layout can reflow after restoration. Resolve the saved
  // anchor against the same layout used to select the preloaded pictures.
  if(m_retainedPresentation&&!m_retainedFrameSeen)restoreViewport(m_state);
  const auto extent=m_view->isVisible()?m_view->viewport()->size():m_view->maximumViewportSize();
  const QSize pixels(qCeil(extent.width()*devicePixelRatioF()),qCeil(extent.height()*devicePixelRatioF()));
  if(extent==m_cachedPresentationExtent&&pixels==m_cachedPresentationPixels)return;
  m_cachedPresentationExtent=extent;m_cachedPresentationPixels=pixels;
  const auto revision=++m_presentationRevision;const auto navigation=m_navigationRequest;
  // Viewport artwork is decoration for an already committed structural view.
  // It must not reopen the tab/restoration admission barrier after the tab's
  // stable rows, expansion state and viewport identity have been published.
  m_decorationInFlight=true;
  const auto rows=m_local->cachedDirectoryEntries(m_state.directory);
  prepareCachedPresentation(m_state.directory,rows,this,[this,revision,navigation]{
    if(revision!=m_presentationRevision)return;
    m_decorationInFlight=false;
    if(navigation!=m_navigationRequest){m_cachedPresentationExtent={};m_cachedPresentationPixels={};}
    if(m_view){m_presentationBudgetViewport=m_view->viewport();m_view->viewport()->update();}
    if(!m_presentationInFlight)emit presentationPrepared();
  });
}
void FileBrowser::createView(){
  const auto revision=++m_presentationRevision;
  const auto preparedKey=LocalFiles::pathIdentity(m_state.directory);
  const bool preparedTab=m_preparedTabs.contains(preparedKey)&&tabPreparationMatches(m_state.directory,m_state);
  // A selected tab already owns a stable structural receipt. Publish it before
  // process-wide icon cache warm-up; artwork is decoration and may repaint the
  // committed view later without owning the tab identity transaction.
   if(preparedTab||m_tabProjectionActive){m_preparedTabs.remove(preparedKey);m_restorationAdmissionPending=false;m_presentationInFlight=false;
    commitPreparedView();emit presentationPrepared();prepareViewportPresentation();return;}
  // Keep the first populated frame atomic without coupling directory receipts to artwork.
   if(m_local&&!SystemFileIcons::instance()->cacheReady()){
    m_presentationInFlight=true;
    SystemFileIcons::instance()->whenCacheReady(this,[this,revision]{if(revision==m_presentationRevision)createView();});
     return;
   }
   m_restorationAdmissionPending=!prepareRestorationDirectories();
   if(m_restorationAdmissionPending){m_presentationInFlight=true;return;}
  m_cachedPresentationExtent=m_view?m_view->viewport()->size():size();
  m_cachedPresentationPixels={qCeil(m_cachedPresentationExtent.width()*devicePixelRatioF()),qCeil(m_cachedPresentationExtent.height()*devicePixelRatioF())};
  if(!m_local||!m_local->isDirectoryLoaded(m_state.directory)){
    m_presentationInFlight=false;commitPreparedView();emit presentationPrepared();return;
  }
  m_presentationInFlight=true;const auto requested=m_state;const auto navigation=m_navigationRequest;
  const auto rows=m_local->cachedDirectoryEntries(m_state.directory);
  prepareCachedPresentation(m_state.directory,rows,this,[this,revision,requested,navigation]{
    if(revision!=m_presentationRevision)return;
    if(navigation!=m_navigationRequest||requested.mode!=m_state.mode||requested.query!=m_state.query||
       requested.sortColumn!=m_state.sortColumn||requested.sortOrder!=m_state.sortOrder||
        requested.tileZoom!=m_state.tileZoom||requested.treeZoom!=m_state.treeZoom||requested.filterType!=m_state.filterType||
       requested.dateFrom!=m_state.dateFrom||requested.dateTo!=m_state.dateTo||requested.starredOnly!=m_state.starredOnly){createView();return;}
    const bool restoring=m_pendingRestoration;m_presentationInFlight=false;commitPreparedView();
    if(m_view)m_presentationBudgetViewport=m_view->viewport();
    if(!restoring&&settleRestoration())emit restorationReady();
    emit presentationPrepared();
  });
}
void FileBrowser::commitPreparedView() {
  m_cachedPresentationExtent={};
  m_cachedPresentationPixels={};
  m_structureDepth=0;
  m_structureAnchorValid=false;m_structureAnchorAwaitingReceipt=false;m_structureCommitQueued=false;
  if(m_reuseNavigationView&&m_view){
    m_reuseNavigationView=false;
    const QScopedValueRollback<bool> restoring(m_restoring,true);
    auto *tree=qobject_cast<FileTree *>(m_view);
    // Reusing a tree used to start an asynchronous collapse animation while
    // the outgoing tab was still visible.  Replace expansion state in this
    // synchronous commit with animation disabled; the event loop cannot paint
    // an intermediate collapsed frame inside this transaction.
    if(tree)tree->restoreCollapsedState();
    updateStarProjection();
    if(auto *table=qobject_cast<FileTable *>(m_view)){auto *proxy=qobject_cast<QSortFilterProxyModel *>(table->model());if(proxy&&proxy->sourceModel()!=m_projection)proxy->setSourceModel(m_projection);}
    if(tree)tree->setZoom(m_state.treeZoom);
    if(auto *table=qobject_cast<FileTable *>(m_view))table->setZoom(m_state.treeZoom);
    if(auto *tiles=qobject_cast<FileTiles *>(m_view))tiles->setZoom(m_state.tileZoom);
    sort(m_state.sortColumn,m_state.sortOrder);
    refresh(false);
    restoreViewPreferences();
    if(settleRestoration())emit restorationReady();
    m_view->viewport()->update();return;
  }
  m_reuseNavigationView=false;
  m_restoring = true;releaseView();
  updateStarProjection();
  if (m_state.mode == Mode::Details) {
    auto *table = m_model ? new FileTable(m_model, this) : new FileTable(m_projection, this); table->setDirectory(m_state.directory);table->setSuppressedChildrenRoot(m_state.tabRootRemoved?m_state.directory:QString()); m_view = table;
    table->setZoom(m_state.treeZoom);
    connect(table, &FileTable::moreRequested, this, &FileBrowser::moreRequested);
    connect(table, &FileTable::shareRequested, this, &FileBrowser::shareRequested);
  } else if (m_state.mode == Mode::Tree) {
    auto *tree = new FileTree(m_filter, this); m_view = tree;
    if(m_tabProjectionActive&&m_snapshot)m_snapshot->bindDisclosureGuard(tree);
    // Programmatic restoration is scoped by m_restoring. Native user intent
    // remains authoritative while retained rows await background revalidation.
    connect(tree, &QTreeView::expanded, this, [this,tree](const QModelIndex &index) {
      if(m_restoring||tree->expansionTransactionActive())return;
      const auto id=index.data(FileModel::IdentityRole).toString();const bool awaiting=m_local&&!m_local->isDirectoryLoaded(id);
      noteTreeDisclosureIntent(tree,index,awaiting);m_state.expanded.insert(id);
      if(awaiting){m_pendingTreeDisclosures.insert(LocalFiles::pathIdentity(id));tree->restoreItemExpanded(index.siblingAtColumn(0),false);}
      if(m_local){const bool rootPending=m_retainedPresentation&&m_startupVerificationDirectories.contains(LocalFiles::pathIdentity(m_state.directory));
        m_local->watchDirectory(m_state.directory,rootPending?QSet<QString>{}:m_state.expanded);}
      if(m_local&&awaiting)m_local->reloadDirectory(id,true,true);
      emit tabTreeDisclosureChanged(id);
    });
    connect(tree, &QTreeView::collapsed, this, [this,tree](const QModelIndex &index) { if(!m_restoring&&!tree->expansionTransactionActive()&&(!m_local||!m_local->cacheRetirementInProgress())){const auto id=index.data(FileModel::IdentityRole).toString();noteTreeDisclosureIntent(tree,index,false);m_state.forgetExpandedUnder(id);if(m_local){const bool rootPending=m_retainedPresentation&&m_startupVerificationDirectories.contains(LocalFiles::pathIdentity(m_state.directory));m_local->watchDirectory(m_state.directory,rootPending?QSet<QString>{}:m_state.expanded);m_local->releaseUnreferencedDirectories(retainedDirectories(),true);}emit tabTreeDisclosureChanged(id);} });
    connect(tree,&FileTree::allItemsCollapsed,this,[this]{
      if(!m_restoring)noteViewportIntent();
      m_state.forgetExpandedUnder(m_state.directory);if(m_local){m_local->watchDirectory(m_state.directory,{});m_local->releaseUnreferencedDirectories(retainedDirectories(),true);}
      checkpointPresentation();savePreferences();
    });
    tree->setZoom(m_state.treeZoom);
  } else {
    auto *tiles = new FileTiles(m_filter, this); tiles->setZoom(m_state.tileZoom); m_view = tiles;
  }
  const bool expansionActions=m_records&&m_records->property("fileTreeRowExpansionActions").toBool();
  if((m_local||expansionActions)&&m_state.mode!=Mode::Tiles)new FileRowActions(m_view,
    m_local?FileRowActions::Open([this](const QString &path,bool folder){emit openInNewWindowRequested(path,folder);}):FileRowActions::Open{},
    m_local?FileRowActions::Extract([this](const QString &path){
      const auto selected=selectedIds();const auto candidates=selected.contains(path)?selected:QStringList{path};QStringList archives;
      for(const auto &candidate:candidates)if(FileArchive::readableName(candidate)&&!identityIndex(candidate).data(FileModel::FolderRole).toBool())archives.append(candidate);
      if(!archives.isEmpty())emit extractNamedRequested(archives);
    }):FileRowActions::Extract{},m_local?findChild<FileDocumentPreview *>("fileDocumentPreview",Qt::FindDirectChildrenOnly):nullptr);
  const int slot=m_fieldRow?m_layout->indexOf(m_fieldRow->parentWidget())+1:0;
  m_layout->setStretch(m_layout->count()-2,0);m_view->setMinimumHeight(Theme::dp(220));FileViewportFade::insertView(m_layout,slot,m_view,m_footer);
  if(m_records&&m_records->property("fileReadOnly").toBool()){
    m_view->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_view->setDragDropMode(m_records->property("fileExportSupported").toBool()?QAbstractItemView::DragOnly:QAbstractItemView::NoDragDrop);
    m_view->setAcceptDrops(false);
  }
  if(m_modes)m_modes->setVisible(!m_records||!m_records->property("fileFixedView").toBool());
  m_viewSubscriptions=new QObject(m_view);
  m_viewSubscriptions->setObjectName("fileBrowserViewSubscriptions");
  bindTabScreenTracking();
  const auto updateCurrentStatus=[this]{updateStatus();};
  auto *currentModel=m_view->model();
  connect(currentModel,&QAbstractItemModel::dataChanged,m_viewSubscriptions,updateCurrentStatus);
  connect(currentModel,&QAbstractItemModel::rowsInserted,m_viewSubscriptions,updateCurrentStatus);
  connect(currentModel,&QAbstractItemModel::rowsRemoved,m_viewSubscriptions,updateCurrentStatus);
  connect(currentModel,&QAbstractItemModel::modelReset,m_viewSubscriptions,updateCurrentStatus);
  FileViewportFade::bindFooter(m_footer,m_view);
  if(m_footer)m_footer->installEventFilter(this);
  for(auto &button:m_headerAlternatives)if(button)button->setVisible(m_state.mode==Mode::Tiles);
  m_view->installEventFilter(this); m_view->viewport()->installEventFilter(this);
  FileDragSource::watchInactiveDrag(m_view);
  connect(m_view->selectionModel(), &QItemSelectionModel::selectionChanged, this, [this] {
    if(Theme::frameDiagnosticsEnabled())qInfo()<<"browser-selection-model-change"<<m_state.selection.size()<<selectedIds().size()<<m_pendingRestoration<<m_restoring<<m_structureDepth;
    if (!m_unavailableRestoration&&!m_restoring&&!m_pendingRestoration) {const auto selected=selectedIds();if(m_navigationInFlight)m_navigationOrigin.selection=selected;else m_state.selection=selected;updateStatus();emit selectionCountChanged(selected.size());}
  });
  if(auto *gesture=m_view->findChild<SelectionBand *>())connect(gesture,&SelectionBand::gestureFinished,this,[this]{
    if(m_unavailableRestoration)return;
    if(Theme::frameDiagnosticsEnabled())qInfo()<<"browser-selection-gesture"<<m_state.selection.size()<<selectedIds().size()<<m_pendingRestoration<<m_restoring;
    // A completed user gesture supersedes a retained selection snapshot.
    // Publish even if no row changed on release: consumers deliberately avoid
    // expensive native context work while a selection gesture is in flight.
    m_state.selection=selectedIds();updateStatus();emit selectionCountChanged(m_state.selection.size());
  });
  const auto rememberScroll=[this]{
    if(!m_unavailableRestoration&&!m_preserveUnavailableViewport&&!m_restoring&&(!m_retainedPresentation||m_retainedFrameSeen)&&(!m_pendingRestoration||m_userViewportIntent)&&!m_navigationInFlight&&!m_structureDepth&&!m_structureAnchorValid&&!m_structureCommitQueued&&isVisible()&&!window()->isMinimized())
      captureScrollPosition(m_state);
  };
  SmoothScroll::observeUserIntent(m_view,m_viewSubscriptions,[this]{
    if(m_unavailableRestoration)return;
    noteViewportIntent();
    if(m_pendingRestoration&&!m_restoring)captureScrollPosition(m_state);
  });
  connect(m_view->horizontalScrollBar(),&QScrollBar::valueChanged,this,rememberScroll);
  connect(m_view->verticalScrollBar(),&QScrollBar::valueChanged,this,rememberScroll);
  if(m_local){
    const QPointer<QAbstractItemView> subscribedView=m_view;
    if(auto *projection=qobject_cast<FileViewFilter *>(m_view->model()))connect(projection,&FileViewFilter::directoryReady,m_viewSubscriptions,[this,subscribedView](const QString &path){
      if(!subscribedView||subscribedView!=m_view)return;
      m_tabScreenDirty=true;
      completeTreeDisclosureIntent(path);
      if(LocalFiles::pathIdentity(path)==LocalFiles::pathIdentity(m_state.directory)){
        const auto intendedRoot=m_starResults?QModelIndex():viewIndex(m_state.directory);
        if(m_pendingRestoration||(m_state.mode!=Mode::Details&&m_view->rootIndex()!=intendedRoot))refresh(false);
        else restoreSelection();
      }
      if(m_pendingRestoration&&settleRestoration())emit restorationReady();
      if(subscribedView&&subscribedView==m_view)subscribedView->viewport()->update();
    });
    const auto begin=[this]{beginStructureChange();};
    const auto end=[this]{endStructureChange();};
    auto *model=m_view->model();
    connect(model,&QAbstractItemModel::layoutAboutToBeChanged,m_viewSubscriptions,begin);connect(model,&QAbstractItemModel::layoutChanged,m_viewSubscriptions,end);
    connect(model,&QAbstractItemModel::rowsAboutToBeInserted,m_viewSubscriptions,begin);connect(model,&QAbstractItemModel::rowsInserted,m_viewSubscriptions,end);
    connect(model,&QAbstractItemModel::rowsAboutToBeRemoved,m_viewSubscriptions,begin);connect(model,&QAbstractItemModel::rowsRemoved,m_viewSubscriptions,end);
  }
  connect(m_view, &QAbstractItemView::doubleClicked, this, [this](const QModelIndex &index) {
    const auto id = index.data(FileModel::IdentityRole).toString();
    if (index.data(FileModel::FolderRole).toBool()) navigate(id); else emit fileActivated(id);
  });
  if (m_state.mode != Mode::Details) {
    m_view->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(m_view, &QWidget::customContextMenuRequested, this, [this](const QPoint &point) {
      const auto index = m_view->indexAt(point);
      if (index.isValid() && !m_view->selectionModel()->isSelected(index)) selectIds({index.data(FileModel::IdentityRole).toString()});
      emit moreRequested(m_view->viewport()->mapToGlobal(point));
    });
    if (auto *tree = qobject_cast<FileTree *>(m_view)) connect(tree->header(), &QHeaderView::sortIndicatorChanged, this, [this](int column,Qt::SortOrder order) {
      m_state.sortColumn=column;m_state.sortOrder=order;
    });
  }
  // Qt resets its root and expansion table when the projection changes. Restore
  // them in the same dispatch, after the view's reset slot, not on a later paint.
  const QPointer<QAbstractItemView> resetView=m_view;
  connect(m_view->model(),&QAbstractItemModel::modelReset,m_viewSubscriptions,[this,resetView]{
    if(!resetView||resetView!=m_view)return;
    refresh(false);if(!resetView||resetView!=m_view)return;
    resetView->doItemsLayout();restoreScrollPosition();
    scheduleProjectionRootRecovery(resetView);
  });
  sort(m_state.sortColumn, m_state.sortOrder);
  refresh(false);
  restoreViewPreferences();
  QHeaderView *header=nullptr;
  if(auto *tree=qobject_cast<FileTree *>(m_view))header=tree->header();
  if(auto *table=qobject_cast<FileTable *>(m_view))header=table->horizontalHeader();
  if(header)header->viewport()->installEventFilter(this);
  setHeaderDesignHeight(m_headerDesignHeight);
  sort(m_state.sortColumn,m_state.sortOrder);
  m_view->show();
  m_restoring=false;
  if(m_pendingRestoration&&settleRestoration())emit restorationReady();
  if(m_local)FolderTabHint::install(m_view,BrowserHints::Kind::ViewTabs);
  emit viewChanged();
}
void FileBrowser::restoreViewPreferences(){
  QHeaderView *header=nullptr;QByteArray columns;
  const bool computer=m_local&&m_state.directory.isEmpty();
  if(auto *tree=qobject_cast<FileTree *>(m_view)){header=tree->header();columns=computer?m_state.computerTreeHeader:m_state.treeHeader;}
  if(auto *table=qobject_cast<FileTable *>(m_view)){header=table->horizontalHeader();columns=computer?m_state.computerDetailsHeader:m_state.detailsHeader;}
  if(header){
    if(columns.isEmpty()){
      header->setProperty("fileColumnRatios",QVariant());header->setProperty("fileSavedColumnRatios",QVariant());
      header->setProperty("fileColumnVisibilityConfigured",false);
    }
    FileTable::restoreColumns(header,columns);
    if((m_local||m_records)&&header->count()==4&&!header->property("fileColumnVisibilityConfigured").toBool())header->hideSection(2);
    FileTable::fitColumns(header,m_view->viewport()->width());}
}
QStringList FileBrowser::selectedIds() const {
  QStringList result;
  if (m_view) for (const auto &index : m_view->selectionModel()->selectedRows(nameColumn())) {const auto id=index.data(FileModel::IdentityRole).toString();if(!result.contains(id))result.append(id);}
  return result;
}
QList<bool> FileBrowser::folderFlags(const QStringList &ids) const {
  QList<bool> result;result.reserve(ids.size());
  for(const auto &id:ids)result.append(identityIndex(id).data(FileModel::FolderRole).toBool());
  return result;
}
QList<int> FileBrowser::selectedSourceRows() const {
  QList<int> rows; for (const auto &id : selectedIds()) { const int row = m_model ? m_model->rowForId(id) : identityIndex(id).row(); if (row >= 0) rows.append(row); }
  std::sort(rows.begin(), rows.end()); return rows;
}
void FileBrowser::selectIds(const QStringList &ids,bool ensureVisible) {
  if(m_local&&!m_snapshot&&!m_pendingRestoration&&!m_navigationInFlight&&
      std::any_of(ids.cbegin(),ids.cend(),[this](const QString &id){return !m_local->index(id).isValid();})){
    requestNavigation(m_state.directory,ids);return;
  }
  if(Theme::frameDiagnosticsEnabled())qInfo()<<"browser-selection-request"<<ids.size()<<m_pendingRestoration<<m_restoring;
  m_state.selection=ids;m_ensureSelectionVisible=ensureVisible;restoreSelection();updateStatus();emit selectionCountChanged(selectedIds().size());
}
void FileBrowser::clearRevealFilters(){clearFilters();}
void FileBrowser::revealSelection(const QStringList &ids,bool ensureVisible){
  clearRevealFilters();
  const bool missing=m_local&&std::any_of(ids.cbegin(),ids.cend(),[this](const QString &id){return !m_local->index(id).isValid();});
  selectIds(ids,ensureVisible||missing);
}
void FileBrowser::restoreSelection() {
  if(m_navigationInFlight)return;
  if (selectedIds() == m_state.selection&&!m_ensureSelectionVisible) return;
  const QScopedValueRollback<bool> restoring(m_restoring,true);m_view->clearSelection();
  const bool autoScroll = m_view->hasAutoScroll(); m_view->setAutoScroll(false);
  const auto root = m_view->rootIndex();
  for (const auto &id : std::as_const(m_state.selection)) {
    const auto index = viewIndex(id);
    if (!index.isValid() || (m_state.mode != Mode::Tree && index.parent() != root)) continue;
    m_view->selectionModel()->select(index, QItemSelectionModel::Select | QItemSelectionModel::Rows);
    { QSignalBlocker current(m_view->selectionModel()); m_view->selectionModel()->setCurrentIndex(index, QItemSelectionModel::NoUpdate); }
  }
  m_view->setAutoScroll(autoScroll);
  if(m_ensureSelectionVisible&&!m_pendingRestoration&&!m_state.selection.isEmpty()){
    // In particular QTableView defers its row/header geometry after insertion.
    // Resolve that layout before scrollTo computes and clamps the new range.
    m_view->doItemsLayout();
    const auto index=viewIndex(m_state.selection.first());if(index.isValid()){m_view->scrollTo(index,QAbstractItemView::EnsureVisible);m_ensureSelectionVisible=false;}
  }
  m_view->viewport()->update();
}
void FileBrowser::clearSelection() { selectIds({}); }
void FileBrowser::renameSelected() {
  const auto ids = selectedIds(); if (ids.size() != 1) return;
  m_view->setCurrentIndex(viewIndex(ids.first())); m_view->edit(m_view->currentIndex());
}
bool FileBrowser::navigate(const QString &id) {
  return requestNavigation(id);
}
void FileBrowser::cancelPendingNavigation(){
  if(!m_navigationInFlight)return;
  ++m_navigationRequest;const auto pending=m_navigationPending;
  m_navigationInFlight=false;m_navigationPending.clear();m_state=m_navigationOrigin;m_navigationOrigin={};
  if(m_local)m_local->cancelLocationPreparation(pending,this);
  emit directoryChanged(m_state.directory);refresh(false);
}
bool FileBrowser::requestNavigation(const QString &id,const QStringList &selection,int historyPosition){
  if(!validDirectory(id))return false;
  if(m_local&&(m_navigationInFlight||!sameLocation(m_state.directory,id)))m_local->setFallbackVisible(false);
  if(m_mediaRestorePreparation)delete m_mediaRestorePreparation.data();m_mediaRestorePreparation.clear();m_mediaRestoreFlags.clear();m_mediaRestoreReady=false;
  if(m_mediaFilterPreparation)delete m_mediaFilterPreparation.data();m_mediaFilterPreparation.clear();
  emit navigationRequested();
  noteViewportIntent();
  if(m_locationJob)m_locationJob->store(true);++m_locationRequest;const auto request=++m_navigationRequest;
  const auto origin=m_navigationInFlight?m_navigationOrigin:state();
  if(m_local&&m_navigationInFlight)m_local->cancelLocationPreparation(m_navigationPending,this);
  m_navigationInFlight=false;m_navigationPending.clear();
  const bool missingSelection=m_local&&std::any_of(selection.cbegin(),selection.cend(),[this](const QString &path){return !m_local->index(path).isValid();});
  if(m_local&&(!m_local->isDirectoryLoaded(id)||missingSelection)){
    m_navigationInFlight=true;m_navigationPending=id;m_navigationOrigin=origin;
    commitNavigation(id,selection,historyPosition);
    const QPointer<FileBrowser> owner=this;
    m_local->prepareLocation(id,this,[owner,request,id](const QString &accepted){
      if(!owner||owner->m_navigationRequest!=request)return;
      const bool okay=(!accepted.isEmpty()||id.isEmpty())&&owner->m_local->isDirectoryLoaded(accepted);
      if(!okay)qWarning().noquote()<<"navigation-admission-failed accepted="<<!accepted.isEmpty()<<"requestedRoot="<<id.isEmpty()
          <<"requested="<<QDir::toNativeSeparators(id)<<"origin="<<QDir::toNativeSeparators(owner->m_navigationOrigin.directory);
      owner->m_navigationInFlight=false;owner->m_navigationPending.clear();
      if(!okay){owner->m_state=owner->m_navigationOrigin;emit owner->directoryChanged(owner->m_state.directory);}
      const bool sameDirectory=owner->sameLocation(owner->m_navigationOrigin.directory,owner->m_state.directory);
      owner->m_navigationOrigin={};
      if(sameDirectory){owner->restoreSelection();owner->updateNavigation();owner->updateStatus();emit owner->selectionCountChanged(owner->selectedIds().size());}
      else owner->restoreNavigationPresentation();
      if(!okay)owner->m_status->setText(labelText(u"\u65e0\u6cd5\u8bbf\u95ee\u6b64\u4f4d\u7f6e"));
    });return true;
  }
  if(m_local&&m_state.mode==Mode::Tiles&&!sameLocation(m_state.directory,id)){
    m_navigationInFlight=true;m_navigationPending=id;m_navigationOrigin=origin;
    prepareCachedPresentation(id,m_local->cachedDirectoryEntries(id),this,[this,request,id,selection,historyPosition]{
      if(request!=m_navigationRequest)return;
      m_navigationInFlight=false;m_navigationPending.clear();m_navigationOrigin={};commitNavigation(id,selection,historyPosition);
    });return true;
  }
  m_navigationOrigin={};commitNavigation(id,selection,historyPosition);return true;
}
void FileBrowser::commitNavigation(const QString &id,const QStringList &selection,int historyPosition){
  ensureHistoryOrigin();
  if(sameLocation(m_state.directory,id)){if(!selection.isEmpty())selectIds(selection,true);if(!m_navigationInFlight)verifyEnteredDirectory();return;}
  if(m_local&&!id.isEmpty()&&!m_local->index(id).isValid())m_local->setRootPath(id);
  // History records each published navigation intent; the origin is only rollback state.
  const auto current=state();
  m_state.treeHeader=current.treeHeader;m_state.detailsHeader=current.detailsHeader;
  m_state.computerTreeHeader=current.computerTreeHeader;m_state.computerDetailsHeader=current.computerDetailsHeader;
  if(m_state.historyIndex>=0&&m_state.historyIndex<m_state.history.size())m_state.history[m_state.historyIndex]={current.directory,current.selection,current.scroll,current.scrollIdentity,current.scrollOffset,current.expanded};
  if(historyPosition>=0&&historyPosition<m_state.history.size()){
    const auto location=m_state.history[historyPosition];m_state.historyIndex=historyPosition;m_state.selection=location.selection;m_state.scroll=location.scroll;
    m_state.scrollIdentity=location.scrollIdentity;m_state.scrollOffset=location.scrollOffset;m_state.expanded=location.expanded;
  }else{
    while(m_state.history.size()>m_state.historyIndex+1)m_state.history.removeLast();
    m_state.history.append({id,selection,{}});if(m_state.history.size()>100)m_state.history.removeFirst();
    m_state.historyIndex=m_state.history.size()-1;m_state.selection=selection;m_state.scroll={};m_state.scrollIdentity.clear();m_state.scrollOffset=0;m_state.expanded=current.expanded;
  }
  if(!sameLocation(m_state.directory,id))m_state.tabCacheToken.clear();
  m_state.directory=id;m_state.normalizeExpanded();
  if(!selection.isEmpty())m_ensureSelectionVisible=true;
  emit directoryChanged(id);
  if(m_navigationInFlight||(!m_local&&!m_snapshot))refresh();
  else {restoreNavigationPresentation();verifyEnteredDirectory();}
}
void FileBrowser::ensureHistoryOrigin(){
  const Location origin{m_state.directory,m_state.selection,m_state.scroll,m_state.scrollIdentity,m_state.scrollOffset,m_state.expanded};
  if(m_state.historyIndex<0||m_state.historyIndex>=m_state.history.size()){
    m_state.history={origin};m_state.historyIndex=0;
  }else if(!sameLocation(m_state.history[m_state.historyIndex].directory,m_state.directory))m_state.history[m_state.historyIndex]=origin;
}
void FileBrowser::visitHistory(int position) {
  if(position<0||position>=m_state.history.size())return;
  requestNavigation(m_state.history[position].directory,{},position);
}
void FileBrowser::back() { visitHistory(m_state.historyIndex - 1); }
void FileBrowser::forward() { visitHistory(m_state.historyIndex + 1); }
void FileBrowser::up() { if (!m_state.directory.isEmpty()) navigate(parentDirectory(m_state.directory)); }
void FileBrowser::setZoom(int percent) {
  if (m_state.mode == Mode::Tiles) { m_state.tileZoom = qBound(FileDelegate::TileMinimumZoom,percent,FileDelegate::TileMaximumZoom); if (auto *tiles = qobject_cast<FileTiles *>(m_view)) tiles->setZoom(m_state.tileZoom); }
  else { m_state.treeZoom = qBound(80, percent, 160); if (auto *tree = qobject_cast<FileTree *>(m_view)) tree->setZoom(m_state.treeZoom); if (auto *table = qobject_cast<FileTable *>(m_view)) table->setZoom(m_state.treeZoom); }
  if(m_zoom){QSignalBlocker blocker(m_zoom);m_zoom->setValue(m_state.mode==Mode::Tiles?m_state.tileZoom:m_state.treeZoom);}
  if(!m_zoom||!m_zoom->isSliderDown())savePreferences();
}
void FileBrowser::sort(int column, Qt::SortOrder order) {
  m_state.sortColumn = column; m_state.sortOrder = order;
  if (auto *table = qobject_cast<FileTable *>(m_view)) table->sortByColumn(column, order);
  else if(auto *tree=qobject_cast<FileTree *>(m_view))tree->sortByColumn(column,order);
  else m_filter->sort(column,order);
}
void FileBrowser::requestRefresh(){
  if(auto *tiles=qobject_cast<FileTiles *>(m_view))tiles->retryThumbnailClassification();
  SystemFileIcons::instance()->invalidate();
  if(m_local)FileOperations::instance()->refreshCreationTypes();
  if(m_starResults&&m_starResults->flatResults()){
    const QPointer<FileStarResults> query=m_starResults;
    m_starResults->refresh(this,[this,query](const QVariantMap &receipt){
      if(!query||m_starResults!=query||!sameLocation(query->scope(),m_state.directory))return;
      const bool okay=receipt.value("ok").toBool();
      AppToast::show(this,okay?labelText(u"\u5237\u65b0\u6210\u529f"):fileReadFailureMessage(query->scope(),receipt),okay?AppToast::Level::Success:AppToast::Level::Error);
    });
  }
  else if(m_local)m_local->reloadDirectory(m_state.directory);
  else {refresh();AppToast::show(this,labelText(u"\u5237\u65b0\u6210\u529f"),AppToast::Level::Success);}
}
void FileBrowser::refresh(bool settle) {
  if (!m_view || m_presentationInFlight) return;
  if(!m_navigationInFlight&&m_starResults&&!sameLocation(m_starResults->scope(),m_state.directory)){createView();return;}
  const auto &display=m_navigationInFlight?m_navigationOrigin:m_state;
  if(m_local&&(!m_retainedPresentation||m_startupVerificationStarted)){
    const bool rootPending=m_retainedPresentation&&m_startupVerificationDirectories.contains(LocalFiles::pathIdentity(display.directory));
    m_local->watchDirectory(display.directory,display.mode==Mode::Tree&&!rootPending?display.expanded:QSet<QString>{});
  }
  if(m_local)m_local->setFallbackVisible(isVisible()&&!m_navigationInFlight&&!m_tabPreparationPending&&sameLocation(m_local->watchedDirectory(),m_state.directory));
  m_view->setProperty("fileComputerRoot",m_local&&display.directory.isEmpty());
  const QScopedValueRollback<bool> restoring(m_restoring,true);
  if (auto *table = qobject_cast<FileTable *>(m_view)) { table->setDirectory(display.directory); table->setNameFilter(m_starResults?QString():m_state.query, !m_starResults&&m_state.regex); table->setStarredOnly(!m_starResults&&m_state.starredOnly); table->setConstraints(m_state.filterType,m_state.dateFrom,m_state.dateTo); }
  else {
    const auto source = m_starResults?QModelIndex():identityIndex(display.directory);
    const bool missingRoot=m_local&&!m_starResults&&!display.directory.isEmpty()&&!source.isValid();m_filter->setRootUnavailable(missingRoot||m_treeRestoreMasked);
    QSet<QString> ancestors; auto ancestor = source;
    while (ancestor.isValid()) { ancestors.insert(ancestor.data(FileModel::IdentityRole).toString()); ancestor = ancestor.parent(); }
    m_filter->keepAncestors(ancestors);
    if(source.isValid()&&source.model()!=m_filter->sourceModel()){m_filter->setRootUnavailable(true);m_view->setRootIndex({});return;}
    const auto root=m_filter->mapFromSource(source);if(m_local&&!m_starResults&&!display.directory.isEmpty()&&!root.isValid())m_filter->setRootUnavailable(true);m_view->setRootIndex(root);
    if(m_local&&!display.directory.isEmpty()){
      const auto native=m_local->index(display.directory);
      // An invalid index denotes the Computer root to QAbstractItemModel.
      // A missing non-root location must not fetch or expose that root.
      if(native.isValid()&&m_local->canFetchMore(native))m_local->fetchMore(native);
    }
  }
  const auto expanded=display.expanded;
  if (auto *tree = qobject_cast<FileTree *>(m_view)) for (const auto &id : expanded)if(!m_pendingTreeDisclosures.contains(LocalFiles::pathIdentity(id)))tree->restoreItemExpanded(viewIndex(id).siblingAtColumn(0),true);
  m_view->horizontalScrollBar()->setValue(display.scroll.x()); m_view->verticalScrollBar()->setValue(display.scroll.y());
  restoreSelection(); updateNavigation(); updateStatus();
  emit selectionCountChanged(selectedIds().size());
  if(settle&&m_pendingRestoration&&settleRestoration())emit restorationReady();
  if(m_local&&!m_pendingRestoration&&!m_navigationInFlight)m_local->releaseUnreferencedDirectories(retainedDirectories(),true);
}
void FileBrowser::bookmarkSelection(const QString &group){
  if(!m_local)return;QList<FileBookmarks::Entry> entries;
  for(const auto &path:selectedIds()){
    const auto index=identityIndex(path,nameColumn());if(index.isValid())entries.append({path,index.data().toString(),index.data(FileModel::FolderRole).toBool()});
  }
  if(entries.isEmpty())return;
  const bool saved=FileBookmarks::instance()->addToGroup(entries,group);
  AppToast::show(this,saved?labelText(u"\u5df2\u52a0\u5165\u6536\u85cf"):labelText(u"\u65e0\u6cd5\u4fdd\u5b58\u6536\u85cf"),saved?AppToast::Level::Success:AppToast::Level::Error);
}
void FileBrowser::bookmarkCurrentDirectory(const QString &group){
  if(!m_local||m_state.directory.isEmpty())return;
  const auto index=identityIndex(m_state.directory,nameColumn());if(!index.isValid())return;
  const bool saved=FileBookmarks::instance()->addToGroup({{m_state.directory,index.data().toString(),true}},group);
  AppToast::show(this,saved?labelText(u"\u5df2\u52a0\u5165\u6536\u85cf"):labelText(u"\u65e0\u6cd5\u4fdd\u5b58\u6536\u85cf"),saved?AppToast::Level::Success:AppToast::Level::Error);
}
void FileBrowser::starSelection(bool starred){
  if(!m_local)return;const bool saved=FileBookmarks::instance()->setStarred(selectedIds(),starred);
  AppToast::show(this,saved?labelText(starred?u"\u5df2\u6253\u661f\u6807":u"\u5df2\u53d6\u6d88\u661f\u6807"):labelText(u"\u65e0\u6cd5\u4fdd\u5b58\u661f\u6807"),saved?AppToast::Level::Success:AppToast::Level::Error);
}
void FileBrowser::updateBookmarkIndicator(){
  if(!m_bookmarkButton||m_presentationInFlight)return;const bool saved=m_local&&FileBookmarks::instance()->contains(m_state.directory);
  m_bookmarkButton->setGlyph(saved?"star-filled":"star");m_bookmarkButton->setProperty("glyphColor",saved?QVariant(Theme::starColor()):QVariant());m_bookmarkButton->update();
}
void FileBrowser::updateNavigation() {
  if(!m_path||m_presentationInFlight)return;
  updateBookmarkIndicator();
  QModelIndexList path; QStringList names; auto index = m_local?m_local->index(m_state.directory):identityIndex(m_state.directory);
  while (index.isValid()) { path.prepend(index); names.prepend(index.siblingAtColumn(nameColumn()).data().toString()); index = index.parent(); }
  auto *pathModel=m_local?static_cast<QAbstractItemModel *>(m_local):m_projection;
  const auto root=pathModel->property("fileRootLabel").toString();
  if(!m_local||!m_navigationInFlight)
    m_path->setPath(pathModel, path, m_local ? labelText(u"\u6b64\u7535\u8111") : root.isEmpty()?QString::fromLatin1(ApplicationInfo::product):root);
  m_path->setAddress(m_local ? QDir::toNativeSeparators(m_state.directory) : "/" + names.join('/'));
  if(m_back)m_back->setEnabled(m_state.historyIndex > 0);
  if(m_forward)m_forward->setEnabled(m_state.historyIndex + 1 < m_state.history.size());m_up->setEnabled(!m_state.directory.isEmpty());
  m_modes->setCurrentIndex(static_cast<int>(m_state.mode));
  { QSignalBlocker blocker(m_zoom); m_zoom->setRange(m_state.mode == Mode::Tiles ? FileDelegate::TileMinimumZoom : 80, m_state.mode == Mode::Tiles ? FileDelegate::TileMaximumZoom : 160);
    m_zoom->setValue(m_state.mode == Mode::Tiles ? m_state.tileZoom : m_state.treeZoom); }
  m_zoom->setVisible(true);
}
void FileBrowser::updateStatus() {
  if(!m_status)return;
  if(m_local&&m_local->hasDirectoryLoadError(m_state.directory)){
    m_status->setText(labelText(u"\u65e0\u6cd5\u8bbf\u95ee\u6b64\u4f4d\u7f6e"));return;
  }
  if(m_startupPreview){
    m_status->setText(labelText(u"\u6b63\u5728\u6838\u5b9e\u6b64\u4f4d\u7f6e"));return;
  }
  if(m_treeRestoreMasked||(m_local&&!m_local->isDirectoryLoaded(m_state.directory)&&m_local->directoryPending(m_state.directory))){
    m_status->setText(labelText(u"\u6b63\u5728\u8bfb\u53d6\u6b64\u4f4d\u7f6e"));return;
  }
  const int count = m_view ? m_view->model()->rowCount(m_view->rootIndex()) : 0;
  const auto ids=selectedIds();
  auto status=labelText(u"%1 \u9879\uff0c\u5df2\u9009 %2 \u9879").arg(count).arg(ids.size());
  if(!m_navigationInFlight&&m_view&&!ids.isEmpty()){
    const auto rows=m_view->selectionModel()->selectedRows(nameColumn());
    qint64 total=0;bool known=rows.size()==ids.size();
    for(const auto &row:rows){
      bool valid=false;const auto size=row.data(FileModel::BytesRole).toLongLong(&valid);
      if(row.data(FileModel::FolderRole).toBool()||!valid||size<0||size>std::numeric_limits<qint64>::max()-total){known=false;break;}
      total+=size;
    }
    if(known)status+=labelText(u"\uff0c")+FileModel::formatSize(total);
  }
  m_status->setText(status);
}
bool FileBrowser::eventFilter(QObject *object, QEvent *event) {
  trackTabScreenEvent(object,event);
  if(event->type()==QEvent::Hide&&m_earlyVerificationPending&&m_view&&object==m_view){const auto navigation=m_navigationRequest;
    QMetaObject::invokeMethod(this,[this,navigation]{if(navigation!=m_navigationRequest||!m_earlyVerificationPending||isVisible())return;
      m_earlyVerificationPending=false;if(m_earlyVerificationReceipt){auto receipt=std::exchange(m_earlyVerificationReceipt,std::function<void()>{});receipt();}},Qt::QueuedConnection);}
  if(m_local&&m_view&&object==m_view->viewport()&&(event->type()==QEvent::MouseButtonPress||event->type()==QEvent::MouseButtonDblClick||event->type()==QEvent::MouseButtonRelease)){
    auto *mouse=static_cast<QMouseEvent *>(event);if(mouse->button()==Qt::MiddleButton){
      const auto index=m_view->indexAt(mouse->position().toPoint());
      if(event->type()!=QEvent::MouseButtonRelease)m_middleFolder=index.data(FileModel::FolderRole).toBool()?index:QModelIndex();
      else {const auto pressed=m_middleFolder;m_middleFolder=QPersistentModelIndex();if(pressed.isValid()&&pressed==index)emit openInNewTabRequested(pressed.data(FileModel::IdentityRole).toString());}
      event->accept();return true;
    }
  }
  if(event->type()==QEvent::Show&&(m_startupPreview||m_retainedPresentation)&&m_view&&(object==m_view||object==m_view->viewport()))
    QMetaObject::invokeMethod(this,&FileBrowser::verifyStartupPreview,Qt::QueuedConnection);
  if(m_view&&object==m_view->viewport()&&event->type()==QEvent::MouseButtonPress){
    const auto *mouse=static_cast<QMouseEvent *>(event);if(mouse->button()==Qt::RightButton)emit contextMenuPreparing(mouse->globalPosition().toPoint());
  }
  const bool pointerOrKey=event->type()==QEvent::MouseButtonPress||event->type()==QEvent::KeyPress||event->type()==QEvent::ShortcutOverride;
  if(m_navigationInFlight&&pointerOrKey&&m_view&&(object==m_view||object==m_view->viewport())){
    bool rowInput=false;
    if(event->type()==QEvent::MouseButtonPress){const auto button=static_cast<QMouseEvent *>(event)->button();rowInput=button==Qt::LeftButton||button==Qt::RightButton;}
    else if(event->type()==QEvent::KeyPress||event->type()==QEvent::ShortcutOverride){
      const auto *key=static_cast<QKeyEvent *>(event);const bool focusShortcut=(key->modifiers()&Qt::ControlModifier)&&(key->key()==Qt::Key_L||key->key()==Qt::Key_F);
      rowInput=!(key->modifiers()&Qt::AltModifier)&&!key->matches(QKeySequence::Back)&&!key->matches(QKeySequence::Forward)&&!focusShortcut;
    }
    if(rowInput)cancelPendingNavigation();
  }
  if(event->type()==QEvent::MouseButtonPress){
    auto *target=qobject_cast<QWidget *>(object);auto *mouse=static_cast<QMouseEvent *>(event);
    // Disabled commands propagate mouse input to the navigation group, but
    // do not synthesize a context-menu event. Settings remain available there.
    if(mouse->button()==Qt::RightButton&&m_navigationButtons&&target&&
       (target==m_navigationButtons||m_navigationButtons->isAncestorOf(target))){
      showToolbarMenu(nullptr,mouse->globalPosition().toPoint());event->accept();return true;
    }
  }
  if(event->type()==QEvent::ContextMenu){
    auto *target=qobject_cast<QWidget *>(object);
    if(m_navigationButtons&&target&&(target==m_navigationButtons||m_navigationButtons->isAncestorOf(target))){
      auto *context=static_cast<QContextMenuEvent *>(event);showToolbarMenu(nullptr,context->globalPos());event->accept();return true;
    }
  }
  // A queued layout commit can otherwise run after Qt has already painted a
  // native insertion. Retain the anchor before any viewport/chrome frame too.
  if(event->type()==QEvent::Paint){
    commitStructureChange();
    if(m_view&&object==m_view->viewport()&&object==m_presentationBudgetViewport&&!m_presentationBudgetReleaseQueued&&
       m_presentationBudgetReadyEpoch==m_presentationBudgetEpoch&&FileThumbnailCache::preparedMemoryBytes(this)>0){
      QSet<QString> visible;
      if(auto *tiles=qobject_cast<FileTiles *>(m_view))for(const auto &index:tiles->visibleIndexes(tiles->viewport()->rect()))
        if(!index.data(FileModel::FolderRole).toBool())visible.insert(index.data(FileModel::IdentityRole).toString());
      const bool stable=visible.isEmpty()||visible==m_presentationBudgetVisible;
      m_presentationBudgetVisible=std::move(visible);
      if(!stable)m_presentationBudgetViewport->update();
      else {
        const auto budgetEpoch=m_presentationBudgetEpoch;
        m_presentationBudgetReleaseQueued=true;
        QMetaObject::invokeMethod(this,[this,budgetEpoch]{
          m_presentationBudgetReleaseQueued=false;
          if(budgetEpoch!=m_presentationBudgetEpoch||m_presentationBudgetReadyEpoch!=budgetEpoch)return;
          m_presentationBudgetReadyEpoch=0;m_presentationBudgetViewport=nullptr;m_presentationBudgetVisible.clear();
          TileThumbnails::releaseCachedPresentation(this);
        },Qt::QueuedConnection);
      }
    }
    if(m_retainedPresentation&&!m_retainedFrameSeen&&!m_presentationInFlight&&m_view&&object==m_view->viewport()){
      // Initial Qt layout may adjust scrollbar ranges while showing the view.
      // Complete the retained anchor transaction before its first real paint;
      // layout-induced scrollbar changes are not a new user scroll request.
      const QScopedValueRollback<bool> restoring(m_restoring,true);
      m_view->doItemsLayout();restoreScrollPosition();
      const auto navigation=m_navigationRequest;const QPointer<QAbstractItemView> view=m_view;
      QMetaObject::invokeMethod(this,[this,navigation,view]{if(navigation==m_navigationRequest&&view&&view==m_view){m_retainedFrameSeen=true;const QPointer<FileBrowser> guard(this);emit retainedFrameReady();if(guard)verifyStartupPreview();}},Qt::QueuedConnection);
    }
  }
  if(event->type()==QEvent::MouseButtonPress||event->type()==QEvent::MouseButtonRelease){
    auto *mouse=static_cast<QMouseEvent *>(event);
    if(mouse->button()==Qt::BackButton||mouse->button()==Qt::ForwardButton){
      if(event->type()==QEvent::MouseButtonRelease)mouseReleaseEvent(mouse);
      return true;
    }
  }
  if(event->type()==QEvent::MouseButtonRelease&&qobject_cast<QHeaderView *>(object->parent()))
    QMetaObject::invokeMethod(this,&FileBrowser::savePreferences,Qt::QueuedConnection);
  if (event->type() == QEvent::KeyPress) {
    auto *key = static_cast<QKeyEvent *>(event);
    if(m_view&&(object==m_view||object==m_view->viewport())&&(key->key()==Qt::Key_Menu||(key->key()==Qt::Key_F10&&(key->modifiers()&Qt::ShiftModifier)))){
      const auto index=m_view->currentIndex();const auto point=index.isValid()?m_view->visualRect(index).center():QPoint(m_view->viewport()->width()/2,m_view->viewport()->height()-1);
      emit contextMenuPreparing(m_view->viewport()->mapToGlobal(point));
    }
    if (key->modifiers() & Qt::AltModifier) {
      if (key->key() == Qt::Key_Left) { back(); return true; }
      if (key->key() == Qt::Key_Right) { forward(); return true; }
      if (key->key() == Qt::Key_Up) { up(); return true; }
    }
    if (key->key() == Qt::Key_Escape) { clearSelection(); return false; }
    if (key->key() == Qt::Key_Return || key->key() == Qt::Key_Enter) {
      const auto index = m_view->currentIndex(); const auto id = index.data(FileModel::IdentityRole).toString();
      if (index.isValid()) { if (index.data(FileModel::FolderRole).toBool()) navigate(id); else emit fileActivated(id); return true; }
    }
  }
  return false;
}
void FileBrowser::mousePressEvent(QMouseEvent *event){
  if(event->button()==Qt::BackButton||event->button()==Qt::ForwardButton){event->accept();return;}
  QWidget::mousePressEvent(event);
}
void FileBrowser::mouseReleaseEvent(QMouseEvent *event){
  if(event->button()==Qt::BackButton||event->button()==Qt::ForwardButton){
    event->accept();if(event->button()==Qt::BackButton)back();else forward();return;
  }
  QWidget::mouseReleaseEvent(event);
}
bool FileBrowser::sameLocation(const QString &one,const QString &two)const{
  if(one.isEmpty()||two.isEmpty())return one==two;
  return m_local?LocalFiles::pathIdentity(one)==LocalFiles::pathIdentity(two):one==two;
}
QModelIndex FileBrowser::identityIndex(const QString &id, int column) const {
  if (id.isEmpty()) return {};
  if(m_starResults&&m_starResults->flatResults())return m_starResults->nativeIndex(id,column);
  if(m_snapshot)return m_snapshot->indexForPath(id,column);
  if(m_records){if(id.isEmpty())return {};const auto matches=m_records->match(m_records->index(0,column),FileModel::IdentityRole,id,1,Qt::MatchExactly|Qt::MatchRecursive);return matches.isEmpty()?QModelIndex():matches.first();}
  return m_local ? m_local->index(id, column) : m_hierarchy->indexForId(id, column);
}
bool FileBrowser::validDirectory(const QString &id) const {
  if (id.isEmpty()) return true;
  if(m_local){if(m_local->directoryMissing(id))return false;const auto known=m_local->index(id);return known.isValid()?m_local->isDir(known):!id.contains(QChar::Null)&&QDir::isAbsolutePath(id);}
  return identityIndex(id).data(FileModel::FolderRole).toBool();
}
QString FileBrowser::parentDirectory(const QString &id) const {
  if (m_local) return identityIndex(id).parent().data(FileModel::IdentityRole).toString();
  return identityIndex(id).parent().data(FileModel::IdentityRole).toString();
}
