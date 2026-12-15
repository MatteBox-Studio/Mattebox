#include "files_page.h"
#include "../windows/window_folder_tabs.h"
#include "../../windowing/frameless_window.h"
#include "file_properties_page.h"
#include "archive_files_page.h"
#include "runtime/file_archive.h"
#include "../controls/app_menu.h"
#include "../controls/action_button.h"
#include "../controls/file_table.h"
#include "../controls/file_browser.h"
#include "../controls/file_row_actions.h"
#include "../models/local_files.h"
#include "runtime/file_manager_integration.h"
#include <QApplication>
#include <QAbstractItemView>
#include <algorithm>
#include "../delegates/file_delegate.h"
#include "../controls/surface.h"
#include "page_edge_layout.h"
#include "../controls/separator.h"
#include "../controls/page_title.h"
#include "../controls/wrap_layout.h"
#include "../controls/app_dialog.h"
#include "../controls/app_toast.h"
#include "../models/file_model.h"
#include "../theme/theme.h"
#include "../theme/icons.h"
#include "../theme/localized_text.h"
#include "generated_application_info.h"
#include "runtime/file_operations.h"
#include "runtime/file_types.h"
#include "runtime/file_bookmarks.h"
#include "runtime/file_locations.h"
#include "runtime/browser_hints.h"
#include "../windows/child_window_host.h"
#include "runtime/file_shell_commands.h"
#include <QtWidgets>
#include <QElapsedTimer>

FilesPage::FilesPage(QWidget *parent,FileModel *model, bool localFiles,Presentation presentation,const FileBrowser::State *initialState,bool preferences)
    : QWidget(parent), m_model(localFiles ? nullptr : model?model:new FileModel(this)),
      m_browser(new FileBrowser(m_model, this,presentation==Presentation::Items?FileBrowser::Presentation::Table:FileBrowser::Presentation::Browser,initialState,preferences)) {
  if(presentation==Presentation::Items)m_browser->setHeaderDesignHeight(61);
  setObjectName("filesPage");
  setMinimumSize(0,350);
  setAutoFillBackground(false);
  setPalette(Theme::palette());
  action("share", "Share", "share", [this] { shareSelection(); });
  action(
      "link", "Copy link", "link", [this] { copyLinks(); }, QKeySequence::Copy);
  action(
      "delete", "Delete", "trash", [this] { removeSelection(); },
      QKeySequence::Delete);
  action("download", "Download", "download", [this] { downloadSelection(); });
  action("duplicate", "Duplicate", "duplicate",
         [this] { duplicateSelection(); });
  action("move", "Move to", "folder", [this] {
    if (m_browser->localFiles()) {
      const auto paths = m_browser->selectedIds();
      AppDialog::selectPaths(this,AppDialog::FileSelection::Directory,UiText::text("Move to"),m_browser->directory(),{},
          [local=QPointer<LocalFiles>(m_browser->localFiles()),paths](const QStringList &chosen){if(!local||chosen.isEmpty())return;
              QMimeData data;QList<QUrl> urls;for(const auto &path:paths)urls.append(QUrl::fromLocalFile(path));data.setUrls(urls);
              local->dropMimeData(&data,Qt::MoveAction,-1,-1,local->index(chosen.first()));});return;
    }
    if (currentSourceRow() < 0)
      return;
    AppDialog::message(this, UiText::text("Move to"),
                             UiText::text("This visual demo does not move remote files."));
  });
  action("copy", "Copy to", "copy", [this] { duplicateSelection(); });
  action("more", "", "more", [this] { showMenu(QCursor::pos()); });
  m_actions["more"]->setToolTip("More actions");
  action("details", "Details", "details", [this] { showDetails(); });
  action(
      "rename", "Rename", "", [this] { renameSelection(); },
      QKeySequence(Qt::Key_F2));
  action("clear", "1 selected", "close-action", [this] { m_browser->clearSelection(); });
  action("create", "Create or upload", "plus", [this] { createMenu(); });
  if (m_browser->localFiles()) {
    m_shell=new FileShellCommands(this);
    connect(m_shell,&FileShellCommands::changed,this,[this]{
      for(auto *object:m_browser->findChildren<QObject *>())if(auto *row=dynamic_cast<FileRowActions *>(object))row->setOpenOnHover(m_shell->showOpenOnHover());
    });
    action("systemMenu",QString::fromUtf16(u"\u83dc\u5355"),"plus",[this]{showSystemMenu();});
    action("copyPaths",QString::fromUtf16(u"\u590d\u5236\u8def\u5f84"),"link",[this]{
      const auto paths=m_browser->selectedIds();if(paths.isEmpty())return;
      QApplication::clipboard()->setText(FileOperations::clipboardPaths(paths));
      AppToast::show(m_browser,QString::fromUtf16(u"\u8def\u5f84\u590d\u5236\u6210\u529f"),AppToast::Level::Success);
    });
    action("bookmark",QString::fromUtf16(u"\u52a0\u6536\u85cf"),{},[this]{m_browser->bookmarkSelection();});
    action("properties",QString::fromUtf16(u"\u5c5e\u6027"),"details",[this]{
      const auto paths=m_browser->selectedIds();if(paths.isEmpty())return;
      auto *files=m_browser->localFiles();bool confirmedImages=files;
      if(files)for(const auto &path:paths){const auto index=files->index(path);
        const auto metadata=index.isValid()?files->cachedEntryMetadata(index):QVariantMap{};
        if(metadata.value("regularFile").metaType().id()!=QMetaType::Bool||!metadata.value("regularFile").toBool()||!FileTypes::knownImageName(path)){confirmedImages=false;break;}}
      FilePropertiesPage::open(this,paths,confirmedImages);
    },QKeySequence(Qt::ALT|Qt::Key_Return));
    m_actions["create"]->setText(UiText::text("New folder"));
    m_actions["link"]->setText(UiText::text("Copy"));
    m_actions["link"]->setProperty("glyph","copy");
    action("cut", "Cut", "cut", [this] {
      copySelection(true);
    },QKeySequence::Cut);
    action("paste", "Paste", "paste", [this] {
      if (auto *data = QApplication::clipboard()->mimeData()) {
        const bool cut=data->hasFormat("application/x-frame-cut");
        const auto destination=!cut&&m_treePasteClipboard.data()==data?m_treePasteTarget:m_browser->directory();
        m_browser->localFiles()->pasteClipboard(data,cut?Qt::MoveAction:Qt::CopyAction,destination,nullptr,nullptr);
      }
    },QKeySequence::Paste);
    connect(QApplication::clipboard(),&QClipboard::dataChanged,this,[this]{
      // Windows also posts this notification for the copy we just published.
      if(!m_treePasteTarget.isEmpty()&&QApplication::clipboard()->mimeData()!=m_treePasteClipboard.data())
        clearTreePasteTarget();
    });
    connect(m_browser,&FileBrowser::navigationRequested,this,&FilesPage::clearTreePasteTarget);
    connect(m_browser,&FileBrowser::directoryChanged,this,&FilesPage::clearTreePasteTarget);
    connect(m_browser,&FileBrowser::viewChanged,this,&FilesPage::clearTreePasteTarget);
  }
  auto *root = new QVBoxLayout(this);
  root->setContentsMargins(0, 0, 0, 0);
  root->setSpacing(0);
  if(auto *header=buildHeader())root->addWidget(header);
  if(!m_browser->localFiles()){root->addWidget(buildToolbar());root->addSpacing(7);}
  auto *tableHost = new QWidget(this);
  tableHost->setProperty("scaleManaged",true);
  auto *outer = new QVBoxLayout(tableHost);
  const auto tableMetrics=[outer](int){const auto gutter=Theme::dp(Theme::pageGutter);outer->setContentsMargins(gutter,0,gutter,gutter);PageEdgeLayout::registerLayout(outer,gutter);};
  connect(Theme::notifier(),&Theme::Notifier::scaleChanged,tableHost,tableMetrics);tableMetrics(Theme::scalePercent());
  outer->setSpacing(0);
  auto *surface = new Surface(Surface::Kind::Table, tableHost);
  if(m_browser->localFiles())surface->setNightGradientEnabled(false);
  auto *inner = surface->ensureContentLayout();
  if(m_browser->localFiles())surface->setContentInset(Theme::controlSpacing-2);
  inner->addWidget(m_browser);
  outer->addWidget(surface);
  root->addWidget(tableHost, 1);
  connect(m_browser, &FileBrowser::selectionCountChanged, this,
          &FilesPage::updateSelection);
  connect(m_browser,&FileBrowser::contextMenuPreparing,this,[this](QPoint point){
    auto *view=m_browser->activeView();if(!m_shell||!view||m_pendingShellMenu)return;
    const auto index=view->indexAt(view->viewport()->mapFromGlobal(point));QStringList paths;
    if(index.isValid())paths=view->selectionModel()->isRowSelected(index.row(),index.parent())?m_browser->selectedIds():QStringList{index.data(FileModel::IdentityRole).toString()};
    m_shell->setContext(m_browser->directory(),paths,m_browser->folderFlags(paths),true);
  });
  connect(m_browser, &FileBrowser::moreRequested, this, &FilesPage::showMenu);
  connect(m_browser, &FileBrowser::openInNewWindowRequested, this, &FilesPage::openInNewWindow);
  connect(m_browser,&FileBrowser::openInNewTabRequested,this,[this](const QString &path,FileBrowser::TabOrigin origin){
    if(auto *tabs=WindowFolderTabs::forBrowser(m_browser)){
      const QPointer<FilesPage> owner=this;tabs->setDetachHandler([owner](const FileBrowser::State &state,std::function<void(bool)> complete){if(owner)openDirectory(owner,state,std::move(complete),true);else complete(false);});
      m_browser->prepareNewTab(path,this,[this,owner,tabs,origin,path](bool ready){
        if(!owner||!tabs)return;
        if(!ready){AppToast::show(this,QString::fromUtf16(u"\u65e0\u6cd5\u8bfb\u53d6\u6b64\u4f4d\u7f6e"),AppToast::Level::Error);return;}
        if(!tabs->open(path)){AppToast::show(this,QString::fromUtf16(u"\u65e0\u6cd5\u6253\u5f00\u66f4\u591a\u9875\u7b7e\uff0c\u8bf7\u5148\u5173\u95ed\u90e8\u5206\u9875\u7b7e"),AppToast::Level::Error);return;}
        if(!BrowserHints::instance()->complete(origin==FileBrowser::TabOrigin::View?BrowserHints::Kind::ViewTabs:BrowserHints::Kind::MenuTabs))qWarning("Cannot persist folder-tab hint completion");
      });
    }
  });
  connect(m_browser,&FileBrowser::extractNamedRequested,this,[this](const QStringList &paths){ArchiveFilesPage::extractNamed(this,paths);});
  connect(m_browser, &FileBrowser::shareRequested, this,
          &FilesPage::shareSelection);
  connect(m_browser, &FileBrowser::fileActivated, this, [this](const QString &id) {
    if(!m_browser->localFiles())showDetails();
    else if(FileArchive::readableName(id))ArchiveFilesPage::open(this,id);
    else {
      const QPointer<FilesPage> owner=this;
      FileShellCommands::openDefault(id,this,[owner](bool success){
        if(owner&&!success)AppToast::show(owner,QString::fromUtf16(u"\u65e0\u6cd5\u6253\u5f00\u6587\u4ef6"),AppToast::Level::Error);
      });
    }
  });
  if (!initialState && m_model && m_model->rowCount() > 2) m_browser->selectIds({m_model->entry(2).id});
  if (m_browser->localFiles()) {
    m_actions["share"]->setVisible(false); m_actions["link"]->setText(UiText::text("Copy"));
    m_actions["download"]->setVisible(false);
  }
  updateSelection(m_browser->selectedIds().size());
  Theme::bindDesignMetrics(this);
}

QAction *FilesPage::action(const QString &name, const QString &label,
                           const QString &icon,
                           const std::function<void()> &handler,
                           const QKeySequence &shortcut) {
  auto *a = new QAction(UiText::text(label), this);
  a->setObjectName(name + "Action");
  a->setProperty("glyph", icon);
  a->setToolTip(UiText::text(label));
  if (!shortcut.isEmpty()) {
    a->setShortcut(shortcut);
    a->setShortcutContext(Qt::WidgetWithChildrenShortcut);
  }
  addAction(a);
  connect(a, &QAction::triggered, this, handler);
  m_actions.insert(name, a);
  return a;
}

QWidget *FilesPage::buildHeader() {
  if (m_browser->localFiles()) {
    auto *sort = action("sort", "Sort", "sort", [this] {
      auto *menu = new AppMenu(this); const auto state = m_browser->state();
      const QStringList labels{UiText::text("Name"),UiText::text("File size"),UiText::text("Modified")};
      const int columns[]{0,1,3};
      for (int entry=0;entry<3;++entry) {
        auto *command = menu->addAction(labels[entry]); command->setCheckable(true); command->setChecked(state.sortColumn==columns[entry]);
        connect(command,&QAction::triggered,this,[this,column=columns[entry],state] { m_browser->sort(column,state.sortOrder); });
      }
      menu->addSeparator();
      for (auto order : {Qt::AscendingOrder,Qt::DescendingOrder}) {
        auto *command = menu->addAction(order == Qt::AscendingOrder ? QString::fromUtf16(u"\u5347\u5e8f") : QString::fromUtf16(u"\u964d\u5e8f"));
        command->setCheckable(true); command->setChecked(state.sortOrder==order);
        connect(command,&QAction::triggered,this,[this,state,order] { m_browser->sort(qMax(0,state.sortColumn),order); });
      }
      auto *anchor = ActionButton::currentTrigger(); if (anchor) menu->setToggleAnchor(anchor);
      connect(menu,&QMenu::aboutToHide,menu,&QObject::deleteLater); menu->popup(anchor ? anchor->mapToGlobal(QPoint(0,anchor->height())) : mapToGlobal(QPoint()));
    });
    sort->setText(QString::fromUtf16(u"\u6392\u5e8f"));
    m_browser->addCommand(sort,false,FileBrowser::CommandRole::HeaderAlternative);
    m_browser->addCommand(m_actions["systemMenu"],true);return nullptr;
  }
  auto *header = new QWidget(this);header->setObjectName("pageHeader");
  auto *flow = new WrapLayout(header,WrapLayout::Purpose::Commands);
  flow->setContentsMargins(Theme::pageGutter,Theme::pageTopGutter,Theme::pageGutter,Theme::pageTopGutter);
  auto *identity = new QWidget(header);
  auto *layout = new QHBoxLayout(identity);
  layout->setContentsMargins(0, 0, 0, 0);
  layout->setSpacing(Theme::controlSpacing);
  auto *apps = action("apps", "", "apps", [this] {
    AppMenu menu(this);
    menu.addAction(QString::fromLatin1(ApplicationInfo::product));
    menu.addAction("Files");
    menu.addAction("Shared");
    menu.exec(QCursor::pos());
  });
  apps->setToolTip("Apps");
  layout->addWidget(new ActionButton(apps, "apps", 40, header));
  auto *brand = new PageTitle(QString::fromLatin1(ApplicationInfo::product), header);
  brand->setObjectName("headerBrand");
  brand->setProperty("themeTextRole","brand");
  layout->addWidget(brand);
  auto *folder = action("folder", "", "chevron", [this] {
    AppMenu menu(this);
    menu.addAction("Files");menu.addAction("Shared");menu.addAction("Recent");
    menu.exec(QCursor::pos());
  });
  folder->setToolTip("Folder");
  layout->addWidget(new ActionButton(folder, "chevron", 26, header));
  auto *members = action("members", "", "people", [this] { shareSelection(); });
  members->setToolTip("Manage sharing");
  layout->addWidget(new ActionButton(members, "people", 32, header));
  flow->addWidget(identity);
  auto *commands = new QWidget(header);
  commands->setProperty("wrapRightAligned", true);
  layout = new QHBoxLayout(commands);
  layout->setContentsMargins(0, 0, 0, 0);
  layout->setSpacing(Theme::controlSpacing);
  auto *createButton=new ActionButton(m_actions["create"], "plus", 192, header,
                                     ActionButton::Appearance::Primary);
  layout->addWidget(createButton);
  auto *separator = new Separator(Qt::Vertical, header);
  separator->setObjectName("headerCommandsDivider");
  separator->setFixedSize(1, 25);
  layout->addWidget(separator, 0, Qt::AlignVCenter);
  auto *devices = action("devices", "", "devices", [this] {
    AppMenu menu(this);
    const QStringList names{UiText::text("List view"), QString::fromUtf16(u"\u6811\u72b6\u89c6\u56fe"), QString::fromUtf16(u"\u5e73\u94fa\u89c6\u56fe")};
    for (int mode = 0; mode < names.size(); ++mode) {
      auto *entry = menu.addAction(names[mode]); entry->setCheckable(true); entry->setChecked(int(m_browser->mode()) == mode);
      connect(entry, &QAction::triggered, this, [this, mode] { m_browser->setMode(static_cast<FileBrowser::Mode>(mode)); });
    }
    menu.exec(QCursor::pos());
  });
  devices->setToolTip("View");
  layout->addWidget(new ActionButton(devices, "devices", 55, header));
  auto *help = action("help", "", "help", [this] {
    AppDialog::message(this, QString::fromLatin1(ApplicationInfo::product),
                             UiText::text("Qt Widgets desktop demonstration."));
  });
  help->setToolTip("Help");
  auto *helpButton = new ActionButton(help, "help", 50, header);
  helpButton->setProperty("subtle", true);
  helpButton->setProperty("labelPixels", Theme::headingFontPixels());
  layout->addWidget(helpButton);
  auto *signin = action("signin", "Sign in", "", [this] {
    AppDialog::message(this, UiText::text("Sign in"),
                             UiText::text("This standalone visual demo does not connect to "
                             "Microsoft or collect credentials."));
  });
  auto *signButton = new ActionButton(signin, "", 65, header);
  signButton->setProperty("subtle", true);
  signButton->setProperty("labelPixels", Theme::bodyFontPixels());
  layout->addWidget(signButton);
  auto *account =
      action("account", "", "account", [signin] { signin->trigger(); });
  account->setToolTip("Account");
  layout->addWidget(new ActionButton(account, "account", 43, header));
  flow->addWidget(commands);
  return header;
}

QWidget *FilesPage::buildToolbar() {
  auto *slot = new QWidget(this);
  slot->setProperty("scaleManaged",true);
  auto *outer = new QVBoxLayout(slot);
  const auto toolbarMetrics=[outer](int){const auto gutter=Theme::dp(Theme::pageGutter);outer->setContentsMargins(gutter,Theme::dp(6),gutter,0);PageEdgeLayout::registerLayout(outer,gutter);};
  connect(Theme::notifier(),&Theme::Notifier::scaleChanged,slot,toolbarMetrics);toolbarMetrics(Theme::scalePercent());
  outer->setSpacing(0);
  auto *surface = new Surface(Surface::Kind::Toolbar, slot);
  outer->addWidget(surface);
  auto *layout = new WrapLayout(surface,WrapLayout::Purpose::Commands);
  surface->setProperty("scaleManaged",true);
  const auto metrics=[surface,layout](int){
    layout->setContentsMargins(Theme::dp(8),Theme::dp(6),Theme::dp(8),Theme::dp(6)+surface->shadowInset());
    layout->invalidate();surface->updateGeometry();
  };
  connect(Theme::notifier(),&Theme::Notifier::scaleChanged,surface,metrics);
  metrics(Theme::scalePercent());
  const QStringList commands = m_browser->localFiles() ? QStringList{"link","cut","paste","copy","move","rename","delete","more"} : QStringList{
      "share", "link", "delete", "download", "duplicate", "copy", "more"};
  for (const auto &command : commands) {
    auto *a = m_actions[command];
    layout->addWidget(new ActionButton(a, a->property("glyph").toString(),
                                       0, surface));
  }
  m_selectionButton =
      new ActionButton(m_actions["clear"], "close-action", 0, surface,
                       ActionButton::Appearance::Outline);
  layout->addWidget(m_selectionButton);
  layout->addWidget(
      new ActionButton(m_actions["details"], "details", 0, surface));
  return slot;
}

int FilesPage::currentSourceRow() const {
  auto rows = m_browser->selectedSourceRows();
  return rows.isEmpty() ? -1 : rows.first();
}
void FilesPage::updateSelection(int count) {
  for (const QString &key : {"share", "link", "delete", "download", "duplicate",
                             "move", "copy", "more", "details", "rename"})
    m_actions[key]->setEnabled(count > 0);
  m_actions["rename"]->setEnabled(count == 1);
  if (m_browser->localFiles()) m_actions["share"]->setEnabled(false);
  if (m_actions.contains("cut")) m_actions["cut"]->setEnabled(count>0);
  if(m_actions.contains("properties"))m_actions["properties"]->setEnabled(count>0);
  if(m_actions.contains("bookmark"))m_actions["bookmark"]->setEnabled(count>0);
  if(m_actions.contains("copyPaths"))m_actions["copyPaths"]->setEnabled(count>0);
  if(m_selectionButton){m_selectionButton->setVisible(count > 0);m_selectionButton->setLabel(UiText::text("Selected %1 items").arg(count));}
}
void FilesPage::copyLinks() {
  if (m_browser->localFiles()) {
    copySelection(false);return;
  }
  QStringList links;
  for (int row : m_browser->selectedSourceRows())
    links.append(
        "https://onedrive.example/" +
        QString::fromLatin1(QUrl::toPercentEncoding(m_model->entry(row).name)));
  QApplication::clipboard()->setText(links.join('\n'));
}
void FilesPage::copySelection(bool cut){
  const auto paths=m_browser->selectedIds();if(paths.isEmpty())return;
  clearTreePasteTarget();
  auto *data=new QMimeData;QList<QUrl> urls;
  for(const auto &path:paths)urls.append(QUrl::fromLocalFile(path));
  data->setUrls(urls);if(cut)data->setData("application/x-frame-cut","1");
  const QPointer<QMimeData> copied=data;
  QApplication::clipboard()->setMimeData(data);
  auto *view=m_browser->activeView();
  if(!cut&&m_browser->mode()==FileBrowser::Mode::Tree&&view&&copied&&QApplication::clipboard()->mimeData()==copied.data()){
    const auto selected=view->selectionModel()->selectedRows(0);
    const auto parent=selected.value(0).parent();
    if(parent.isValid()&&parent!=view->rootIndex()&&std::all_of(selected.cbegin(),selected.cend(),[&](const QModelIndex &row){
      return row.parent()==parent;
    })){
      m_treePasteTarget=parent.data(FileModel::IdentityRole).toString();
      if(!m_treePasteTarget.isEmpty()){
        m_treePasteClipboard=copied;
        m_treePasteSelection=connect(view->selectionModel(),&QItemSelectionModel::selectionChanged,
                                     this,&FilesPage::clearTreePasteTarget);
      }
    }
  }
  AppToast::show(m_browser,QString::fromUtf16(cut?u"\u5df2\u526a\u5207 %1 \u9879":u"\u5df2\u590d\u5236 %1 \u9879").arg(paths.size()),AppToast::Level::Success);
}
void FilesPage::clearTreePasteTarget(){
  disconnect(m_treePasteSelection);
  m_treePasteSelection={};
  m_treePasteClipboard.clear();
  m_treePasteTarget.clear();
}
void FilesPage::removeSelection() {
  if (m_browser->localFiles()) {
    const auto paths = m_browser->selectedIds(); QPointer<FilesPage> page(this);
    if(paths.isEmpty())return;
    const bool permanent=!FileOperations::recycleBinEnabled();
    AppDialog::confirm(this, permanent?QString::fromUtf16(u"\u6c38\u4e45\u5220\u9664"):UiText::text("Delete"),
      QString::fromUtf16(permanent?u"\u7cfb\u7edf\u7b56\u7565\u5df2\u7981\u7528\u56de\u6536\u7ad9\u3002\u6c38\u4e45\u5220\u9664\u6240\u9009 %1 \u9879\uff1f\u6b64\u64cd\u4f5c\u65e0\u6cd5\u64a4\u9500\u3002":u"\u5c06\u6240\u9009 %1 \u9879\u79fb\u5165\u56de\u6536\u7ad9\uff1f\u65e0\u6cd5\u79fb\u5165\u56de\u6536\u7ad9\u7684\u9879\u76ee\u5c06\u88ab\u6c38\u4e45\u5220\u9664\u3002").arg(paths.size()), [page, paths,permanent] {
      if (!page) return;
      if(permanent)page->m_browser->localFiles()->removePermanently(paths);
      else page->m_browser->localFiles()->moveToTrash(paths);
    }); return;
  }
  const auto ids = m_browser->selectedIds();
  auto rows = m_browser->selectedSourceRows();
  std::sort(rows.begin(), rows.end(), std::greater<int>());
  for (const auto &id : ids) { const int row = m_model->rowForId(id); if (row >= 0) m_model->removeRow(row); }
  m_browser->clearSelection();
  if(!rows.isEmpty())AppToast::show(window(),QString::fromUtf16(u"\u5df2\u5220\u9664 %1 \u9879").arg(rows.size()),AppToast::Level::Success);
}
void FilesPage::duplicateSelection() {
  if (m_browser->localFiles()) {
    const auto paths = m_browser->selectedIds();
    AppDialog::selectPaths(this,AppDialog::FileSelection::Directory,UiText::text("Copy to"),m_browser->directory(),{},
        [local=QPointer<LocalFiles>(m_browser->localFiles()),paths](const QStringList &chosen){if(!local||chosen.isEmpty())return;
            QMimeData data;QList<QUrl> urls;for(const auto &path:paths)urls.append(QUrl::fromLocalFile(path));data.setUrls(urls);
            local->dropToDirectory(&data,Qt::CopyAction,chosen.first());});return;
  }
  auto rows = m_browser->selectedSourceRows();
  for (int row : rows)
    m_model->duplicate(row);
}
void FilesPage::shareSelection() {
  if (!m_model) return;
  for (int row : m_browser->selectedSourceRows())
    m_model->toggleShared(row);
}
void FilesPage::renameSelection() { m_browser->renameSelected(); }
void FilesPage::showDetails() {
  if (m_browser->localFiles()) {
    const auto paths = m_browser->selectedIds(); if (paths.isEmpty()) return;
    const auto bytes=m_browser->selectedMetadata(FileModel::BytesRole);
    AppDialog::message(this,UiText::text("Details"),paths.first()+"\n"+FileModel::formatSize(bytes.toLongLong()));return;
  }
  int row = currentSourceRow();
  if (row < 0)
    return;
  auto entry = m_model->entry(row);
  AppDialog::message(
      this, UiText::text("Details"),
      entry.name + "\n\n" + FileModel::formatSize(entry.bytes) + "\n" +
          UiText::text(entry.modified) + "\n" + UiText::text(entry.shared ? "Shared" : "Private"));
}
void FilesPage::downloadSelection() {
  int row = currentSourceRow();
  if (row < 0)
    return;
  auto entry = m_model->entry(row);
  if (entry.localPath.isEmpty()) {
    AppDialog::message(
        this, UiText::text("Download"),
        UiText::text("The reference rows are sample metadata, not remote files. Add a local "
        "file first to save a copy."));
    return;
  }
  AppDialog::selectPaths(this,AppDialog::FileSelection::SaveFile,UiText::text("Save a copy"),entry.name,{},
      [page=QPointer<FilesPage>(this),source=entry.localPath](const QStringList &chosen){
          if(page&&!chosen.isEmpty()&&!QFile::copy(source,chosen.first()))
              AppDialog::message(page,UiText::text("Download"),UiText::text("Could not save the copy. Existing files are not overwritten."));});
}
void FilesPage::openInNewWindow(const QString &path,bool folder){
  auto state=m_browser->newTabState(folder?path:QFileInfo(path).absolutePath());
  if(!folder){state.selection={path};state.history.first().selection=state.selection;}
  openDirectory(this,state);
}
void FilesPage::openDirectory(QWidget *host,const FileBrowser::State &requested,std::function<void(bool)> complete,bool distinct){
  if(!host){if(complete)complete(false);return;}
  const auto location=FileLocations::browserLocation(requested.directory);if(!location.valid){if(complete)complete(false);return;}
  if(location.nativePending){
    const QPointer<QWidget> owner=host;
    FileShellCommands::resolveBrowserLocation(location.directory,host,[owner,requested,complete=std::move(complete),distinct](QVariantMap receipt)mutable{
      if(!owner)return;
      if(receipt.value("systemNamespace").toBool()){FileShellCommands::openSystemNamespace(receipt.value("address").toString(),owner);if(complete)complete(false);return;}
      if(!receipt.value("ok").toBool()){AppToast::show(owner,QString::fromUtf16(u"\u65e0\u6cd5\u8bbf\u95ee\u6b64\u4f4d\u7f6e"),AppToast::Level::Error);if(complete)complete(false);return;}
      auto state=requested;state.directory=receipt.value("path").toString();state.rows.reset();
      state.history={{state.directory,state.selection,{}}};state.historyIndex=0;openDirectory(owner,state,std::move(complete),distinct);
    });return;
  }
  auto state=requested;
  state.tabProjection.clear();
  if(state.directory!=location.directory){state.directory=location.directory;state.history={{state.directory,state.selection,{}}};state.historyIndex=0;}
  bool created=false;const auto key=distinct?"browser-detached:"+QUuid::createUuid().toString(QUuid::WithoutBraces):"browser:"+state.directory;
  QElapsedTimer openClock;openClock.start();
  auto *window=ChildWindowHost::forOwner(host)->open(key,location.title,[state]{
    auto *page=new FilesPage(nullptr,nullptr,true,Presentation::Browser,&state,false);
    page->browser()->setShellWindowRegistrationEnabled(true);return page;
  },QSize(820,640),QSize(420,320),true,&created,distinct?QString("browser-detached"):QString());
  if(distinct)qInfo("folder-tab-detach-window stage=host result=%s created=%d elapsed-ms=%lld",window?"success":"failure",int(created),openClock.elapsed());
  if(window)if(auto *page=window->findChild<FilesPage *>()){
    auto *tabs=WindowFolderTabs::forBrowser(page->browser());
    if(created&&tabs&&distinct)tabs->adoptTransferredRows(state);
    if(tabs){const QPointer<FilesPage> owner=page;tabs->setDetachHandler([owner](const FileBrowser::State &state,std::function<void(bool)> done){if(owner)openDirectory(owner,state,std::move(done),true);else done(false);});}
    auto *main=ChildWindowHost::forOwner(host)->ownerWindow();
    if(tabs&&main)tabs->setMergeTarget(main->findChild<WindowFolderTabs *>("windowFolderTabs",Qt::FindDirectChildrenOnly));
  }
  if(window&&!created)if(auto *page=window->findChild<FilesPage *>()){
    page->browser()->openAddress(state.directory,state.selection);
  }
  if(window&&!distinct&&!state.selection.isEmpty())if(auto *page=window->findChild<FilesPage *>()){
    page->browser()->revealOnPresentedDirectory(state.directory,state.selection);
  }
  if(complete)complete(window!=nullptr);
}

void FilesPage::openVerifiedDirectory(QWidget *host,const FileBrowser::State &requested,QObject *lifetime,std::function<void(bool)> complete){
  if(!host||!lifetime){if(complete)complete(false);return;}
  const auto location=FileLocations::browserLocation(requested.directory);
  if(!location.valid||location.nativePending){if(complete)complete(false);return;}
  auto state=requested;state.directory=location.directory;
  const QPointer<QWidget> owner=host;const QPointer<QObject> guard=lifetime;
  openDirectory(host,state,[owner,guard,state,complete=std::move(complete)](bool opened)mutable{
    if(!guard)return;
    if(!opened||!owner){complete(false);return;}
    auto *host=ChildWindowHost::forOwner(owner);FileBrowser *browser=nullptr;
    if(auto *window=host->find("browser:"+state.directory))if(auto *page=window->findChild<FilesPage *>())browser=page->browser();
    if(!browser||!browser->localFiles()){complete(false);return;}
    auto *transaction=new QObject(guard);const QPointer<FileBrowser> target=browser;
    const auto finish=[transaction=QPointer<QObject>(transaction),complete=std::move(complete)](bool okay){
      if(!transaction)return;
      if(transaction->property("finished").toBool())return;transaction->setProperty("finished",true);
      transaction->deleteLater();complete(okay);
    };
    const auto check=[target,state,finish](){
      if(!target){finish(false);return;}
      if(!FileManagerIntegration::sameDirectory(target->directory(),state.directory)){finish(false);return;}
      auto *local=target->localFiles();
      if(local->hasDirectoryLoadError(state.directory)&&!local->isDirectoryLoaded(state.directory)){finish(false);return;}
      if(!local->isDirectoryLoaded(state.directory)||target->presentationPending()||!target->isVisible())return;
      // selectedIds may intentionally expose pending navigation intent. A native
      // close receipt must instead prove the actual presented selection model.
      QStringList selected;auto *active=target->activeView();
      if(!active||!active->selectionModel())return;
      for(const auto &index:active->selectionModel()->selectedRows(0))selected.append(index.data(FileModel::IdentityRole).toString());
      if(selected.size()!=state.selection.size())return;
      for(const auto &path:state.selection)if(std::none_of(selected.cbegin(),selected.cend(),[&](const QString &actual){return FileManagerIntegration::sameDirectory(path,actual);}))return;
      auto *view=target->activeView();if(!view||(!state.directory.isEmpty()&&(!view->rootIndex().isValid()||!FileManagerIntegration::sameDirectory(view->rootIndex().data(FileModel::IdentityRole).toString(),state.directory))))return;
      finish(true);
    };
    connect(browser,&FileBrowser::tabScreenReady,transaction,check);
    connect(browser,&FileBrowser::restorationReady,transaction,[target]{if(target&&target->activeView())target->activeView()->viewport()->update();});
    connect(browser,&FileBrowser::presentationPrepared,transaction,[target]{if(target&&target->activeView())target->activeView()->viewport()->update();});
    connect(browser,&FileBrowser::selectionCountChanged,transaction,[target]{if(target&&target->activeView())target->activeView()->viewport()->update();});
    connect(browser->localFiles(),&LocalFiles::directoryLoadFailed,transaction,[check](const QString &){check();});
    connect(browser,&QObject::destroyed,transaction,[finish]{finish(false);});
    QMetaObject::invokeMethod(transaction,[target,state,finish]{
      if(!target||!FileManagerIntegration::sameDirectory(target->directory(),state.directory)||
          (target->localFiles()->hasDirectoryLoadError(state.directory)&&!target->localFiles()->isDirectoryLoaded(state.directory)))finish(false);
    },Qt::QueuedConnection);
    // The acknowledgment follows a real settled viewport paint, never creation.
    browser->requestPresentationReceipt();
  });
}

void FilesPage::showMenu(QPoint point) {
  QElapsedTimer clock;clock.start();const auto requestedAt=clock.msecsSinceReference();
  qInfo()<<"file-context-menu requested-at"<<requestedAt<<"replaces-waiting"<<bool(m_contextPreparation)
      <<"already-open"<<bool(m_pendingShellMenu)<<"root-ready"<<(m_shell&&m_shell->rootReady());
  if(m_pendingShellMenu)return;
  delete m_contextPreparation.data();m_contextPreparation.clear();
  auto *requestedView=m_browser->activeView();if(!requestedView)return;
  const auto requestedIndex=requestedView->indexAt(requestedView->viewport()->mapFromGlobal(point));
  const auto requestedDirectory=m_browser->directory();auto requestedPaths=requestedIndex.isValid()?m_browser->selectedIds():QStringList{};requestedPaths.sort();
  if(m_shell){
    m_shell->setContext(requestedDirectory,requestedPaths,m_browser->folderFlags(requestedPaths));
  }
  showPreparedMenu(point,requestedAt);
}
void FilesPage::showPreparedMenu(QPoint point,qint64 requestedAt){
  if(m_pendingShellMenu||!m_browser->activeView())return;
  AppMenu menu(this);m_pendingShellMenu=&menu;
  menu.setProperty("contextRequestStarted",requestedAt);
  QElapsedTimer clock;clock.start();qInfo()<<"file-context-menu prepared-ms"<<clock.msecsSinceReference()-requestedAt;
  const int selected=m_browser->selectedIds().size();
  if(m_actions.value("link")&&m_actions["link"]->isEnabled()!=(selected>0))
    qWarning("file-command-state-resynchronized selected=%d mode=%d",selected,int(m_browser->mode()));
  updateSelection(selected);
  menu.setObjectName("fileContextMenu");
  menu.setMinimumContentWidth(188);
  auto *view = m_browser->activeView();
  const QPoint local=view->viewport()->mapFromGlobal(point);
  const auto index=view->indexAt(local);
  const bool background=!index.isValid();
  if(index.isValid()&&index.column()==FileModel::Name && qobject_cast<FileTable *>(view)){
    const QRect trigger=FileDelegate::inlineActionRect(view->visualRect(index),0);
    if(trigger.contains(local))menu.setToggleAnchor(view->viewport(),trigger);
  }
  const auto identities=m_browser->selectedIds();const auto directory=m_browser->directory();
  // A visible popup owns one complete selection/context snapshot.
  if(m_shell){const auto paths=background?QStringList{}:identities;m_shell->setContext(directory,paths,m_browser->folderFlags(paths));}
  const auto restoreContext=[this,identities,directory,requestedAt](bool needsSelection){
    const bool sameDirectory=LocalFiles::pathIdentity(m_browser->directory())==LocalFiles::pathIdentity(directory);
    if(!sameDirectory||m_browser->presentationPending()||m_browser->treeRowsAwaitingRestoration()){
      qInfo("file-context-command request=%lld result=context-retired selection=%lld",requestedAt,static_cast<long long>(identities.size()));
      return false;
    }
    if(!needsSelection)return true;
    if(m_browser->selectVisibleCommandTargets(identities))return true;
    qInfo("file-context-command request=%lld result=targets-retired selection=%lld",requestedAt,static_cast<long long>(identities.size()));
    AppToast::show(m_browser,tr("The selection changed. Open the menu again."),AppToast::Level::Warning);
    return false;
  };
  const auto add=[this,&menu,restoreContext,requestedAt](const QString &name)->QAction *{
    auto *original=m_actions.value(name);if(!original||!original->isVisible())return nullptr;
    auto *command=menu.addAction(original->text());command->setObjectName(name+"MenuSnapshot");command->setEnabled(original->isEnabled());
    command->setProperty("glyph",original->property("glyph"));command->setIcon(Icons::glyph(original->property("glyph").toString()));
    if(name=="delete")command->setProperty("destructiveCommand",true);
    connect(command,&QAction::triggered,this,[original,restoreContext,requestedAt,name]{
      if(!restoreContext(name!="paste"&&name!="create"))return;
      if(!original->isEnabled()){
        qInfo("file-context-command request=%lld result=disabled",requestedAt);
        return;
      }
      qInfo("file-context-command request=%lld result=dispatched",requestedAt);
      original->trigger();
    });
    return command;
  };
  if(m_browser->localFiles()){
    auto *copy=add("link"),*paste=add("paste");menu.addActionPair(copy,paste);
    auto *cut=add("cut"),*remove=add("delete");menu.addActionPair(cut,remove);
  }
  const QStringList commands=m_browser->localFiles()?QStringList{"copyPaths"}:
      QStringList{"share","link","copy","move","delete","details","paste","create"};
  for(const auto &name:commands){
    if(m_browser->localFiles()&&m_shell&&!m_shell->isChosen(FileShellCommands::applicationCommandId(name)))continue;
    if(m_browser->localFiles()&&background&&name=="copyPaths"){
      auto *command=menu.addAction(m_actions["copyPaths"]->text());command->setObjectName("copyPathsMenuSnapshot");command->setEnabled(!directory.isEmpty());
       command->setIcon(Icons::glyph("link"));
      connect(command,&QAction::triggered,this,[this,directory]{
        QApplication::clipboard()->setText(FileOperations::clipboardPaths({directory}));
        AppToast::show(m_browser,QString::fromUtf16(u"\u8def\u5f84\u590d\u5236\u6210\u529f"),AppToast::Level::Success);
      });
      command->setProperty("glyph","link");menu.presentCommand(command);
    }else if(auto *command=add(name))menu.presentCommand(command);
  }
  if(m_browser->localFiles()){
    QString destination=directory;const bool siblings=m_browser->mode()==FileBrowser::Mode::Tree&&!identities.isEmpty();
    if(siblings){
      auto current=index;
      if(!current.isValid()||!identities.contains(current.data(FileModel::IdentityRole).toString()))current=view->currentIndex();
      if(!current.isValid()||!identities.contains(current.data(FileModel::IdentityRole).toString()))current=view->selectionModel()->selectedRows(0).value(0);
      // The published model already owns the parent identity. QFileInfo root
      // classification can enter a disconnected filesystem during menu setup.
      auto *files=m_browser->localFiles();
      destination=files->filePath(files->index(current.data(FileModel::IdentityRole).toString()).parent());
    }
    QSet<QString> directories;for(const auto &row:view->selectionModel()->selectedRows(0))
      if(row.data(FileModel::FolderRole).toBool())directories.insert(row.data(FileModel::IdentityRole).toString());
    if(!background){
      if(!m_shell||m_shell->isChosen(FileShellCommands::applicationCommandId("openInNewWindow"))){
      auto *open=menu.addAction(UiText::text("Open in new window"));open->setObjectName("openInNewWindow");open->setIcon(Icons::glyph("restore"));open->setProperty("glyph","restore");menu.presentCommand(open);
      auto target=index;
      if(!target.isValid())target=view->selectionModel()->selectedRows(0).value(0);
      const auto path=target.data(FileModel::IdentityRole).toString();const bool folder=target.data(FileModel::FolderRole).toBool();
      open->setEnabled(!path.isEmpty());
      connect(open,&QAction::triggered,this,[this,path,folder]{openInNewWindow(path,folder);});
      }
      if(m_shell)addSystemCommands(&menu,directory,identities,true);
      menu.addSeparator();
      const auto groups=FileBookmarks::instance()->userGroups();
      QAction *bookmarkCommand=nullptr;
      if(groups.size()>1){
        auto *bookmarks=menu.addSubMenu(m_actions["bookmark"]->text());bookmarks->setObjectName("bookmarkDestinationMenu");
        bookmarks->menuAction()->setObjectName("bookmarkMenuSnapshot");
        bookmarkCommand=bookmarks->menuAction();
        for(const auto &item:groups){const auto group=item.toMap();const auto id=group.value("id").toString();
          auto *command=bookmarks->addAction(group.value("name").toString());command->setData(id);
          command->setIcon(Icons::glyph("folder-artwork"));
          command->setProperty("glyph","folder-artwork");bookmarks->presentCommand(command);
           connect(command,&QAction::triggered,this,[this,restoreContext,id]{
             if(restoreContext(true))m_browser->bookmarkSelection(id);
          });
        }
      }else bookmarkCommand=add("bookmark");
      bool marked=!identities.isEmpty();for(const auto &id:identities)marked=marked&&FileBookmarks::instance()->isStarred(id);
      auto *star=menu.addAction(QString::fromUtf16(marked?u"\u53d6\u6d88\u661f\u6807":u"\u52a0\u661f\u6807"));star->setObjectName("starMenuSnapshot");star->setProperty("glyph","star");star->setIcon(Icons::glyph("star"));
      if(bookmarkCommand)menu.addActionPair(star,bookmarkCommand);else menu.presentCommand(star);
       connect(star,&QAction::triggered,this,[this,restoreContext,marked]{if(restoreContext(true))m_browser->starSelection(!marked);});
      addCreationMenu(&menu,destination,siblings);
      ArchiveFilesPage::addCommands(&menu,this,identities,directories);
    }
    if(background){
      addCreationMenu(&menu,destination,siblings);
      auto *command=menu.addAction(m_actions["properties"]->text());command->setObjectName("propertiesMenuSnapshot");command->setEnabled(!directory.isEmpty());
      command->setIcon(Icons::glyph("details"));command->setProperty("glyph","details");
      menu.presentCommand(command);
      connect(command,&QAction::triggered,this,[this,directory]{FilePropertiesPage::open(this,{directory});});
    }else if(auto *command=add("properties"))menu.presentCommand(command);
  }
  if(m_shell)addSystemCommands(&menu,directory,background?QStringList{}:identities,false);
  if(m_shell){
    // A visible native-context popup owns its root snapshot. Late Shell stages
    // may complete shared discovery for the next popup, but must never insert
    // a root command into this one: that makes applicability and ordering race
    // with provider timing. Pending child menus retain their own resolver.
    const auto context=m_shell->context();
    connect(m_shell,&FileShellCommands::changed,&menu,[this,&menu,context]{
      if(!m_shell||m_shell->context()!=context||!menu.isVisible())return;
      qInfo()<<"shell-menu-root-freeze"<<"reason"<<"late-context-receipt";
    });
  }
  if(m_browser->localFiles()){
    const auto order=FileShellCommands::menuOrder(menu.rowOrder());
    FileShellCommands::saveMenuOrder(order);
    menu.setRowOrder(order,[this](const QStringList &visible){
      if(!FileShellCommands::saveMenuOrder(visible))AppToast::show(this,QString::fromUtf16(u"\u65e0\u6cd5\u4fdd\u5b58\u83dc\u5355\u8bbe\u7f6e"),AppToast::Level::Error);
    });
  }
  qInfo()<<"file-context-menu popup-ms"<<clock.msecsSinceReference()-requestedAt;
  menu.exec(point);
  // Keep the just-used popup context alive. The next popup or the panorama
  // explicitly admits its current selection; switching here would cancel an
  // unfinished background-menu query before it can populate the shared cache.
  m_pendingShellMenu=nullptr;
}
void FilesPage::createMenu() {
  if (m_browser->localFiles()) { createFolder(); return; }
  AppMenu menu(this);
  menu.addAction("Upload files", this, [this] {
    if (!m_model) return;
    AppDialog::selectPaths(this,AppDialog::FileSelection::OpenFiles,UiText::text("Add local files"),{},{},
      [page=QPointer<FilesPage>(this)](const QStringList &paths){if(!page||!page->m_model)return;for(const auto &path:paths){
      QFileInfo info(path);
      FileEntry entry{info.fileName(), "Just now", path, info.size(), false}; entry.parentId = page->m_browser->directory(); page->m_model->append(entry);
    }});
  });
  menu.addAction("New folder", this, &FilesPage::createFolder);
  menu.exec(QCursor::pos());
}
void FilesPage::createFolder() {
    if(m_browser->localFiles()){createLocal(FileCreation::defaults().first(),m_browser->directory());return;}
    QPointer<FilesPage> page=this;
    AppDialog::input(this,UiText::text("New folder"),UiText::text("Name"),[page](const QString &name){
      if(page){
        if (auto *local = page->m_browser->localFiles()) {
          local->createEntry(FileCreation::defaults().first(),page->m_browser->directory(),name);return;
        } else page->m_model->addFolder(name, page->m_browser->directory());
        AppToast::show(page->window(),QString::fromUtf16(u"\u6587\u4ef6\u5939\u5df2\u521b\u5efa"),AppToast::Level::Success);}
    });
}
