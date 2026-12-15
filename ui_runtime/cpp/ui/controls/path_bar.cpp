#include "path_bar.h"
#include "runtime/file_shell_commands.h"
#include <QMetaMethod>
#include "../theme/localized_text.h"
#include "action_button.h"
#include "file_drop.h"
#include "text_input.h"
#include "smooth_scroll.h"
#include "file_bookmarks_menu.h"
#include "app_menu.h"
#include "app_toast.h"
#include "runtime/file_bookmarks.h"
#include "runtime/file_locations.h"
#include "runtime/file_operations.h"
#include "../models/file_model.h"
#include "../theme/theme.h"
#include "../theme/icons.h"
#include <QAbstractItemModel>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QHBoxLayout>
#include <QScrollArea>
#include <QScrollBar>
#include <QKeyEvent>
#include <QFocusEvent>
#include <QMouseEvent>
#include <QContextMenuEvent>
#include <QDir>
#include <QFileInfo>
#include <QAction>
#include <QApplication>
#include <QClipboard>
#include <QMimeData>
#include <QUrl>

PathBar::PathBar(QWidget *parent) : QWidget(parent) {
  setObjectName("pathBar"); setProperty("scaleManaged", true);
  setFocusPolicy(Qt::StrongFocus);
  auto *outer = new QHBoxLayout(this); outer->setContentsMargins(0, 0, 0, 0);outer->setSpacing(0);
  auto *scroll = new QScrollArea(this);m_scroll=scroll;scroll->setObjectName("breadcrumbScroll");scroll->setFrameShape(QFrame::NoFrame); scroll->setWidgetResizable(true);
  scroll->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff); scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);SmoothScroll::install(scroll,Qt::Horizontal);
  auto *content = new QWidget; m_layout = new QHBoxLayout(content); m_layout->setContentsMargins(0, 0, 0, 0); m_layout->setSpacing(0);
  scroll->setWidget(content); content->setAutoFillBackground(false); scroll->viewport()->setAutoFillBackground(false); outer->addWidget(scroll,1);
  m_editSpace=new QWidget(this);m_editSpace->setObjectName("breadcrumbEditSpace");m_editSpace->setCursor(Qt::IBeamCursor);m_editSpace->installEventFilter(this);outer->addWidget(m_editSpace);
  content->installEventFilter(this);scroll->viewport()->installEventFilter(this);
  m_editor=new TextInput(this);m_editor->setObjectName("browserAddress");m_editor->hide();m_editor->installEventFilter(this);outer->addWidget(m_editor,1);
  m_editor->setConsumeSubmitKeys();
  m_editor->setContextMenuExtension([this](AppMenu *menu){
    const auto text=m_editor->text().trimmed();
    if(!m_addressBookmarksEnabled||text.isEmpty()||FileLocations::terminalCommand(text))return;
    const auto path=FileLocations::localAddress(text,m_address);
    if(path.isEmpty()||!QDir::isAbsolutePath(path))return;
    auto name=QFileInfo(path).fileName();if(name.isEmpty())name=QDir::toNativeSeparators(path);
    menu->addSeparator();appendBookmarkCommands(menu,path,name);
  });
  connect(m_editor,&QLineEdit::returnPressed,this,[this]{emit addressSubmitted(m_editor->text());});
  const auto metrics = [this] { setFixedHeight(Theme::actionHeight());m_editSpace->setFixedWidth(Theme::dp(24));updateGeometry(); };
  connect(Theme::notifier(), &Theme::Notifier::scaleChanged, this, metrics); metrics();
}
void PathBar::setAddressBookmarksEnabled(bool enabled){m_addressBookmarksEnabled=enabled;syncAddressAccessory();}
void PathBar::appendBookmarkCommands(AppMenu *menu,const QString &path,const QString &name){
  const auto bookmark=[this,path,name](const QString &group){
    const bool saved=FileBookmarks::instance()->addToGroup({{path,name,true}},group);
    AppToast::show(this,saved?QString::fromUtf16(u"\u5df2\u52a0\u5165\u6536\u85cf"):QString::fromUtf16(u"\u65e0\u6cd5\u4fdd\u5b58\u6536\u85cf"),saved?AppToast::Level::Success:AppToast::Level::Error);
  };
  const auto groups=FileBookmarks::instance()->userGroups();
  if(groups.isEmpty()){
    auto *add=menu->addAction(QString::fromUtf16(u"\u52a0\u6536\u85cf"));add->setObjectName("addressBarAddBookmark");add->setProperty("glyph","star");add->setIcon(Icons::glyph("star"));menu->presentCommand(add);
    connect(add,&QAction::triggered,this,[bookmark]{bookmark({});});
  }else{
    auto *destinations=menu->addSubMenu(QString::fromUtf16(u"\u52a0\u6536\u85cf"));destinations->setObjectName("addressBarBookmarkDestinations");destinations->menuAction()->setProperty("glyph","star");destinations->menuAction()->setIcon(Icons::glyph("star"));menu->presentCommand(destinations->menuAction());
    for(const auto &value:groups){const auto group=value.toMap();const auto id=group.value("id").toString();auto *add=destinations->addAction(group.value("name").toString());add->setData(id);add->setProperty("glyph","folder-artwork");add->setIcon(Icons::glyph("folder-artwork"));destinations->presentCommand(add);connect(add,&QAction::triggered,this,[bookmark,id]{bookmark(id);});}
  }
}
void PathBar::syncAddressAccessory(){
  const bool needed=m_addressBookmarksEnabled&&m_editor->isVisible();
  if(!needed){
    if(m_addressMenu)m_addressMenu->close();
    if(m_addressAction){const auto action=m_addressAction;m_addressAction.clear();disconnect(action,nullptr,this,nullptr);m_editor->setTrailingAction(nullptr,{});action->deleteLater();}
    m_addressMore.clear();return;
  }
  if(m_addressAction)return;
  m_addressAction=new QAction(QString::fromUtf16(u"\u5730\u5740\u6536\u85cf"),m_editor);
  m_addressAction->setObjectName("addressBookmarksAction");
  m_addressMore=m_editor->setTrailingAction(m_addressAction,"more");m_addressMore->setObjectName("addressBookmarksButton");m_addressMore->setToolTipsEnabled(false);
  connect(m_addressAction,&QAction::triggered,this,&PathBar::showAddressBookmarks);
}
void PathBar::showAddressBookmarks(){
  if(!m_addressMore)return;if(m_addressMenu&&m_addressMenu->isVisible()){m_addressMenu->close();return;}
  const QPointer<PathBar> owner=this;BookmarkMenuOptions options;options.groups=true;options.emptyMessage=false;
  options.openInNewTab=[owner](const QString &path,bool folder){if(owner&&folder)emit owner->openInNewTabRequested(path);};
  options.dropDownAnchor=m_editor;options.inputAnchor=m_editor;options.visibleRows=6;options.aliases=false;options.currentLabel=QString::fromUtf16(u"\u6536\u85cf\u5f53\u524d\u5730\u5740");
  options.copyAddress=[owner]{if(owner){QApplication::clipboard()->setText(owner->m_editor->text());AppToast::show(owner,QString::fromUtf16(u"\u8def\u5f84\u590d\u5236\u6210\u529f"),AppToast::Level::Success);}};
  options.pasteAddress=[owner]{
    if(!owner)return;
    const auto *data=QApplication::clipboard()->mimeData();
    if(!data)return;
    const auto urls=data->urls();
    auto path=urls.size()==1&&urls.first().isLocalFile()?urls.first().toLocalFile():data->text().trimmed();
    if(path.startsWith('"')&&path.endsWith('"')&&path.size()>1)path=path.mid(1,path.size()-2);
    if(urls.size()>1||path.isEmpty()||path.contains('\n')||path.contains('\r')||FileLocations::terminalCommand(path))return;
    owner->m_editor->setText(path);
    if(owner->m_addressMenu)owner->m_addressMenu->close();
    if(owner)emit owner->addressSubmitted(path);
  };
  m_addressMenu=showFileBookmarksMenu(this,m_addressMore,[owner](const QString &path,bool){
    if(!owner)return;owner->m_editor->setText(path);emit owner->addressSubmitted(path);
  },[owner](const QString &path,bool folder){if(owner)emit owner->openInNewWindowRequested(path,folder);},[owner](const QString &group){
    if(!owner)return;const auto path=FileLocations::localAddress(owner->m_editor->text(),owner->m_address);
    if(!FileBookmarks::addresses()->addToGroup({{path,QDir::toNativeSeparators(path),true}},group))
      AppToast::show(owner,QString::fromUtf16(u"\u65e0\u6cd5\u4fdd\u5b58\u5730\u5740\u6536\u85cf"),AppToast::Level::Error);
  },FileBookmarks::addresses(),options);
  if(m_addressMenu)m_addressMenu->setObjectName("addressBookmarksMenu");
}
QSize PathBar::sizeHint() const {return {Theme::dp(160),Theme::actionHeight()};}
QSize PathBar::minimumSizeHint() const {return {Theme::dp(80),Theme::actionHeight()};}
void PathBar::setEditing(bool editing){
  const bool entering=editing&&m_editor->isHidden();
  if(!editing&&m_editor->hasFocus())setFocus(Qt::OtherFocusReason);
  if(entering||!editing)m_editor->setText(m_address);
  m_editor->setVisible(editing);m_scroll->setVisible(!editing);
  m_editSpace->setVisible(!editing);
  if(editing){m_editor->setFocus(Qt::ShortcutFocusReason);m_editor->selectAll();}
  syncAddressAccessory();if(entering&&m_addressBookmarksEnabled)showAddressBookmarks();
}
void PathBar::setAddress(const QString &address){m_address=address;if(!m_editor->isVisible())m_editor->setText(address);}
void PathBar::settleLayout(){
  if(layout())layout()->activate();
  if(m_scroll->layout())m_scroll->layout()->activate();
  auto *content=m_scroll->widget();
  content->resize(qMax(m_scroll->viewport()->width(),m_layout->minimumSize().width()),m_scroll->viewport()->height());
  m_layout->setGeometry(content->rect());
  if(m_revealTail&&m_layout->count()>1&&isVisible()){
    m_scroll->ensureWidgetVisible(m_layout->itemAt(m_layout->count()-2)->widget(),0,0);
    m_revealTail=false;
  }
}
void PathBar::resizeEvent(QResizeEvent *event){QWidget::resizeEvent(event);settleLayout();}
void PathBar::showEvent(QShowEvent *event){QWidget::showEvent(event);syncAddressAccessory();settleLayout();}
bool PathBar::event(QEvent *event){
  if(event->type()==QEvent::ToolTip){event->accept();return true;}
  return QWidget::event(event);
}
bool PathBar::eventFilter(QObject *object,QEvent *event){
  if(m_targets.contains(object)&&(event->type()==QEvent::MouseButtonPress||event->type()==QEvent::MouseButtonRelease)){
    auto *mouse=static_cast<QMouseEvent *>(event);if(mouse->button()==Qt::MiddleButton){
      if(event->type()==QEvent::MouseButtonPress)m_middlePress=object;
      else {const bool same=m_middlePress==object;m_middlePress.clear();if(same)emit openInNewTabRequested(m_targets.value(object).data(FileModel::IdentityRole).toString());}
      event->accept();return true;
    }
  }
  if(event->type()==QEvent::ToolTip){event->accept();return true;}
  if(event->type()==QEvent::ContextMenu&&m_targets.contains(object)){
    if(m_segmentMenu)m_segmentMenu->close();
    const auto target=m_targets.value(object);const bool root=!target.isValid();
    auto *menu=new AppMenu(this);m_segmentMenu=menu;menu->setObjectName("breadcrumbContextMenu");
    auto *open=menu->addAction(UiText::text("Open in new window"));
    open->setObjectName("breadcrumbOpenInNewWindow");open->setProperty("glyph","restore");menu->presentCommand(open);
    connect(open,&QAction::triggered,this,[this,target,root]{
      if(root||target.isValid())emit openInNewWindowRequested(target.data(FileModel::IdentityRole).toString(),true);
    });
    const auto path=target.data(FileModel::IdentityRole).toString();
    if(!path.isEmpty()){
      auto *copy=menu->addAction(QString::fromUtf16(u"\u590d\u5236\u8def\u5f84"));
      copy->setObjectName("breadcrumbCopyPath");copy->setProperty("glyph","link");menu->presentCommand(copy);
      connect(copy,&QAction::triggered,this,[this,path]{
        QApplication::clipboard()->setText(FileOperations::clipboardPaths({path}));
        AppToast::show(this,QString::fromUtf16(u"\u8def\u5f84\u590d\u5236\u6210\u529f"),AppToast::Level::Success);
      });
    }
    if(isSignalConnected(QMetaMethod::fromSignal(&PathBar::openInSystemFileManagerRequested))){
      auto *system=menu->addAction(FileShellCommands::systemFileManagerLabel());
      system->setObjectName("breadcrumbOpenInSystemFileManager");
      system->setIcon(Icons::shellCommandIcon(FileShellCommands::systemFileManagerCommand()));
      if(system->icon().isNull())system->setProperty("glyph","folder-artwork");
      menu->presentCommand(system);
      connect(system,&QAction::triggered,this,[this,target,root,path]{
        if(root||target.isValid())emit openInSystemFileManagerRequested(path);
      });
    }
    if(!path.isEmpty()){
      const auto name=QModelIndex(target).siblingAtColumn(target.model()->property("fileNameColumn").isValid()?target.model()->property("fileNameColumn").toInt():FileModel::Name).data(Qt::DisplayRole).toString();
      if(m_addressBookmarksEnabled)appendBookmarkCommands(menu,path,name);
    }
    connect(menu,&QMenu::aboutToHide,menu,&QObject::deleteLater);
    menu->popup(static_cast<QContextMenuEvent *>(event)->globalPos());return true;
  }
  if((object==m_editSpace||object==m_scroll->widget()||object==m_scroll->viewport())&&event->type()==QEvent::MouseButtonPress&&static_cast<QMouseEvent *>(event)->button()==Qt::LeftButton){setEditing(true);return true;}
  if(object==m_editor){
    if(event->type()==QEvent::Hide||event->type()==QEvent::Show)syncAddressAccessory();
    if(event->type()==QEvent::KeyPress&&static_cast<QKeyEvent *>(event)->key()==Qt::Key_Escape){setEditing(false);return true;}
    if(event->type()==QEvent::FocusOut&&static_cast<QFocusEvent *>(event)->reason()!=Qt::PopupFocusReason&&
       (!m_addressMenu||!m_addressMenu->isVisible()))setEditing(false);
  }
  return QWidget::eventFilter(object,event);
}
void PathBar::setPath(QAbstractItemModel *model, const QModelIndexList &ancestors, const QString &rootLabel) {
  if(m_model!=model){
    disconnect(m_labelBinding);m_model=model;
    m_labelBinding=connect(model,&QAbstractItemModel::dataChanged,this,[this](const QModelIndex &,const QModelIndex &,const QList<int> &roles){
      if(roles.isEmpty()||roles.contains(Qt::DisplayRole))refreshLabels();
    });
  }
  QModelIndexList path{QModelIndex()}; path.append(ancestors);
  const int nameColumn = model->property("fileNameColumn").isValid() ? model->property("fileNameColumn").toInt() : FileModel::Name;
  QStringList ids, labels;
  for (const auto &index : path) {
    ids.append(index.data(FileModel::IdentityRole).toString());
    labels.append(index.isValid() ? index.siblingAtColumn(nameColumn).data().toString() : rootLabel);
  }
  if (ids==m_ids && m_targets.size()==path.size()) {
    m_model=model;
    for (int slot=0;slot<path.size();++slot) {
      auto *button=m_layout->itemAt(slot)->widget();
      m_targets[button]=QPersistentModelIndex(path[slot]);
      button->findChild<FileDrop *>()->setModel(model);
      if(labels.value(slot)!=m_labels.value(slot))button->findChild<QAction *>(QString(),Qt::FindDirectChildrenOnly)->setText(labels[slot]);
    }
    m_labels=labels;settleLayout();
    return;
  }
  m_model = model; m_targets.clear();
  m_ids=ids; m_labels=labels;
  while (auto *item = m_layout->takeAt(0)) { delete item->widget(); delete item; }
  for (const auto &index : path) {
    const int nameColumn = model->property("fileNameColumn").isValid() ? model->property("fileNameColumn").toInt() : FileModel::Name;
    auto *action = new QAction(index.isValid() ? index.siblingAtColumn(nameColumn).data().toString() : rootLabel, this);
    auto *button = new ActionButton(action, index.isValid() ? "chevron-right" : "folder", 0, this,
                                    ActionButton::Appearance::Plain, ActionButton::Density::Breadcrumb);
    button->installEventFilter(this);
    action->setParent(button);
    auto *drop = new FileDrop(button,model,[this,button](QPoint) { return QModelIndex(m_targets.value(button)); });
    connect(drop,&FileDrop::completed,this,&PathBar::transferFinished);
    const auto id = index.data(FileModel::IdentityRole).toString(); button->setObjectName("pathSegment-" + id);
    button->setToolTip({}); m_targets.insert(button, QPersistentModelIndex(index)); m_layout->addWidget(button);
    button->show();
    connect(action, &QAction::triggered, this, [this, id] { emit navigateRequested(id); });
  }
  m_layout->addStretch();
  m_revealTail=true;settleLayout();
}
void PathBar::refreshLabels(){
  if(!m_model)return;
  const int column=m_model->property("fileNameColumn").isValid()?m_model->property("fileNameColumn").toInt():FileModel::Name;
  bool changed=false;
  for(int slot=0;slot<m_labels.size();++slot){
    auto *button=m_layout->itemAt(slot)->widget();const auto index=m_targets.value(button);
    if(!index.isValid())continue;
    const auto label=QModelIndex(index).siblingAtColumn(column).data().toString();
    if(label==m_labels[slot])continue;
    m_labels[slot]=label;button->findChild<QAction *>(QString(),Qt::FindDirectChildrenOnly)->setText(label);changed=true;
  }
  if(changed)settleLayout();
}
