#include "file_row_actions.h"
#include "action_button.h"
#include "selection_band.h"
#include "popup_surface.h"
#include "file_document_preview.h"
#include "../delegates/file_delegate.h"
#include "../models/file_model.h"
#include "../models/local_files.h"
#include "runtime/file_archive.h"
#include "runtime/file_shell_commands.h"
#include "runtime/runtime_paths.h"
#include "../theme/theme.h"
#include <QAbstractItemView>
#include <QAction>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QMouseEvent>
#include <QEnterEvent>
#include <QChildEvent>
#include <QScrollBar>
#include <QTableView>
#include <QTreeView>
#include <QTimer>
#include <QVariantAnimation>

FileRowActions::FileRowActions(QAbstractItemView *view,Open open,Extract extract,FileDocumentPreview *preview)
  :QObject(view),m_view(view),m_viewport(view->viewport()),m_open(std::move(open)),m_extract(std::move(extract)),m_preview(preview){
  const auto preferences=RuntimePaths::userData("fileBrowser/applicationCommands").toMap();
  view->setProperty("fileRowOpenAction",bool(m_open)&&preferences.value(FileShellCommands::applicationCommandId("openInNewWindowOnHover"),false).toBool());
  view->setProperty("fileRowExtractAction",bool(m_extract));
  view->setProperty("fileRowPreviewAction",bool(m_preview));
  setObjectName("fileRowActions");view->installEventFilter(this);view->viewport()->installEventFilter(this);
  if(view->isVisible())watchPointer();
}
FileRowActions::~FileRowActions(){for(const auto &binding:m_pointerBindings)disconnect(binding);m_pointerBindings.clear();clear();}
void FileRowActions::setOpenOnHover(bool enabled){
  enabled=enabled&&bool(m_open);
  if(m_view->property("fileRowOpenAction").toBool()==enabled)return;
  clear();m_view->setProperty("fileRowOpenAction",enabled);m_viewport->update();
}
void FileRowActions::watchPointer(){
  if(!m_pointerBindings.isEmpty())return;
  if(auto *pointer=m_view->findChild<SelectionBand *>(QString(),Qt::FindDirectChildrenOnly)){
    m_pointerBindings.append(connect(pointer,&SelectionBand::pointerHoverChanged,this,[this,pointer](const QModelIndex &index){if(pointer->dragging())clear();else if(!pointer->pointerPressed())present(index);}));
    m_pointerBindings.append(connect(pointer,&SelectionBand::gestureFinished,this,[this,pointer]{if(!pointer->pointerPressed())present(pointer->hoveredIndex());}));
  }
}
void FileRowActions::clear(){
  if(m_openDelay)m_openDelay->stop();
  if(m_openFade){m_openFade->stop();m_openFade->deleteLater();m_openFade.clear();}
  m_openSlot=-1;
  const auto retired=m_panel;m_panel.clear();
  for(const auto &binding:m_bindings)disconnect(binding);m_bindings.clear();
  m_view->setProperty("fileRowActionIdentity",{});m_index=QModelIndex();
  m_view->setProperty("fileRowPreviewObstruction",{});
  if(retired){
    // Qt's enter/leave dispatcher still owns raw widget pointers until this
    // delivery returns. Retire input/bindings now; destruction follows dispatch.
    retired->setEnabled(false);retired->hide();retired->deleteLater();
  }
  if(m_viewport)m_viewport->update();
}
void FileRowActions::present(const QModelIndex &source){
  if(!PopupSurface::acceptsPointer(m_viewport,PopupSurface::pointerPosition())){clear();return;}
  const int column=m_view->property("fileNameColumn").toInt();
  const auto index=source.siblingAtColumn(column);
  if(!index.isValid()||m_view->indexWidget(index)){clear();return;}
  const auto path=index.data(FileModel::IdentityRole).toString();if(path.isEmpty())return;
  const auto shape=path+'|'+QString::number(index.data(FileModel::FolderRole).toBool());
  if(index==m_index&&m_panel&&m_panel->property("commandShape").toString()==shape){position();return;}
  clear();
  m_index=index;m_view->setProperty("fileRowActionIdentity",path);
  m_view->setProperty("fileRowPreviewObstruction",m_preview?m_preview->visibleBoundsFor(m_viewport):QRect());
  const auto placement=FileDelegate::nameSlots(m_view,index);
  if(placement.open.isEmpty()&&placement.extract.isEmpty()&&placement.expand.isEmpty()){clear();return;}
  auto *panel=new QWidget(m_view->viewport());m_panel=panel;panel->setObjectName("fileRowCommands");
  panel->setProperty("commandShape",shape);panel->installEventFilter(this);
  auto *layout=new QHBoxLayout(panel);layout->setContentsMargins(0,0,0,0);layout->setSpacing(0);
  const QSize commandSize=!placement.open.isEmpty()?placement.open.size():
      !placement.extract.isEmpty()?placement.extract.size():placement.expand.size();
  const auto add=[&](const char *name,const QString &title,const char *glyph,auto callback){
    auto *action=new QAction(panel);action->setObjectName(name);action->setToolTip(title);
    auto *button=new ActionButton(action,glyph,28,panel,ActionButton::Appearance::Plain,ActionButton::Density::Compact);
    button->setOnInteractiveRow(true);button->setFixedSize(commandSize);
    if(layout->count())layout->addSpacing(Theme::dp(4));
    layout->addWidget(button);
    button->installEventFilter(this);
    m_bindings.append(connect(action,&QAction::triggered,this,callback));
    return action;
  };
  if(!placement.extract.isEmpty())add("rowExtractNamed",QString::fromUtf16(u"\u63d0\u53d6\u5230\u540c\u540d\u6587\u4ef6\u5939"),"download",[this]{
    if(m_index.isValid()&&m_extract)m_extract(m_index.data(FileModel::IdentityRole).toString());
  });
  if(!placement.expand.isEmpty()&&index.data(FileModel::FolderRole).toBool()){
    auto *tree=qobject_cast<QTreeView *>(m_view);
    const bool expanded=tree->isExpanded(m_index);
    auto *action=add("rowToggleExpanded",QString::fromUtf16(expanded?u"\u6298\u53e0\u6587\u4ef6\u5939":u"\u5c55\u5f00\u6587\u4ef6\u5939"),expanded?"chevron-down":"chevron-left",[this,tree]{
      if(m_index.isValid())tree->setExpanded(m_index,!tree->isExpanded(m_index));
    });
    auto *button=static_cast<ActionButton *>(layout->itemAt(layout->count()-1)->widget());
    const auto synchronize=[this,tree,action,button](const QModelIndex &changed){
      if(changed.siblingAtColumn(0)!=QModelIndex(m_index).siblingAtColumn(0))return;
      const bool expanded=tree->isExpanded(m_index);button->setGlyph(expanded?"chevron-down":"chevron-left");
      action->setToolTip(QString::fromUtf16(expanded?u"\u6298\u53e0\u6587\u4ef6\u5939":u"\u5c55\u5f00\u6587\u4ef6\u5939"));
      position();
    };
    m_bindings.append(connect(tree,&QTreeView::expanded,this,synchronize));
    m_bindings.append(connect(tree,&QTreeView::collapsed,this,synchronize));
  }
  else if(!placement.expand.isEmpty()&&m_preview){
    const auto active=[this]{
      return m_preview&&m_preview->expanded()&&m_index.isValid()&&
          LocalFiles::pathIdentity(m_preview->displayedPath())==LocalFiles::pathIdentity(m_index.data(FileModel::IdentityRole).toString());
    };
    auto *action=add("rowTogglePreview",QString(),active()?"chevron-right":"chevron-left",[this]{
      if(m_index.isValid()&&m_preview)m_preview->togglePath(m_index.data(FileModel::IdentityRole).toString());
    });
    auto *button=static_cast<ActionButton *>(layout->itemAt(layout->count()-1)->widget());
    const auto synchronize=[active,action,button]{
      const bool open=active();button->setGlyph(open?"chevron-right":"chevron-left");
      action->setToolTip(QString::fromUtf16(open?u"\u5173\u95ed\u9884\u89c8":u"\u5c55\u5f00\u9884\u89c8"));
    };
    synchronize();m_bindings.append(connect(m_preview.data(),&FileDocumentPreview::stateChanged,this,[this,synchronize]{synchronize();position();}));
  }
  if(!placement.open.isEmpty()){
    if(layout->count())layout->addSpacing(Theme::dp(4));
    m_openSlot=layout->count();layout->addSpacing(commandSize.width());
  }
  const auto reposition=[this]{position();};
  for(auto *bar:{m_view->horizontalScrollBar(),m_view->verticalScrollBar()})m_bindings.append(connect(bar,&QScrollBar::valueChanged,this,reposition));
  QHeaderView *header=nullptr;
  if(auto *tree=qobject_cast<QTreeView *>(m_view))header=tree->header();
  if(auto *table=qobject_cast<QTableView *>(m_view))header=table->horizontalHeader();
  if(header)m_bindings.append(connect(header,&QHeaderView::sectionResized,this,reposition));
  m_bindings.append(connect(Theme::notifier(),&Theme::Notifier::scaleChanged,this,[this]{clear();}));
  auto *model=m_view->model();
  m_bindings.append(connect(model,&QAbstractItemModel::layoutChanged,this,reposition));
  m_bindings.append(connect(model,&QAbstractItemModel::dataChanged,this,[this]{present(m_index);}));
  m_bindings.append(connect(model,&QAbstractItemModel::rowsAboutToBeRemoved,this,[this](const QModelIndex &parent,int first,int last){
    for(QModelIndex index=m_index;index.isValid();index=index.parent())if(index.parent()==parent&&index.row()>=first&&index.row()<=last){clear();break;}
  }));
  m_bindings.append(connect(model,&QAbstractItemModel::modelAboutToBeReset,this,[this]{clear();}));
  position();
  if(m_panel&&m_openSlot>=0){
    if(!m_openDelay){
      m_openDelay=new QTimer(this);m_openDelay->setSingleShot(true);m_openDelay->setTimerType(Qt::PreciseTimer);m_openDelay->setInterval(600);
      connect(m_openDelay,&QTimer::timeout,this,&FileRowActions::revealOpenCommand);
    }
    m_openDelay->start();
  }
  m_view->viewport()->update();
}
void FileRowActions::revealOpenCommand(){
  if(!m_panel||!m_index.isValid()||m_openSlot<0||!m_open)return;
  auto *layout=qobject_cast<QHBoxLayout *>(m_panel->layout());if(!layout)return;
  auto *placeholder=layout->takeAt(m_openSlot);if(!placeholder)return;delete placeholder;
  const auto placement=FileDelegate::nameSlots(m_view,m_index);if(placement.open.isEmpty()){clear();return;}
  auto *action=new QAction(m_panel);action->setObjectName("rowOpenInNewWindow");
  action->setToolTip(QString::fromUtf16(u"\u5728\u65b0\u7a97\u53e3\u6253\u5f00"));
  auto *button=new ActionButton(action,"restore",28,m_panel,ActionButton::Appearance::Plain,ActionButton::Density::Compact);
  button->setOnInteractiveRow(true);button->setFixedSize(placement.open.size());button->setPresentationOpacity(0);
  layout->insertWidget(m_openSlot,button);button->installEventFilter(this);
  m_bindings.append(connect(action,&QAction::triggered,this,[this]{
    if(m_index.isValid()&&m_open)m_open(m_index.data(FileModel::IdentityRole).toString(),m_index.data(FileModel::FolderRole).toBool());
  }));
  auto *fade=new QVariantAnimation(button);m_openFade=fade;fade->setDuration(140);fade->setStartValue(0.);fade->setEndValue(1.);
  connect(fade,&QVariantAnimation::valueChanged,button,[button](const QVariant &value){button->setPresentationOpacity(value.toReal());});
  connect(fade,&QVariantAnimation::finished,button,[this,fade]{if(m_openFade==fade)m_openFade.clear();fade->deleteLater();});
  button->show();fade->start();position();
}
void FileRowActions::position(){
  if(!m_panel||!m_index.isValid())return;
  m_view->setProperty("fileRowPreviewObstruction",m_preview?m_preview->visibleBoundsFor(m_viewport):QRect());
  const auto placement=FileDelegate::nameSlots(m_view,m_index);
  QRect bounds;
  for(const auto &slot:{placement.open,placement.extract,placement.expand})if(!slot.isEmpty())bounds=bounds.isEmpty()?slot:bounds.united(slot);
  if(bounds.isEmpty()||!m_view->viewport()->rect().contains(bounds)){clear();return;}
  m_panel->setGeometry(bounds);m_panel->show();m_panel->raise();
}
bool FileRowActions::eventFilter(QObject *object,QEvent *event){
  const auto type=event->type();
  if(m_panel&&object!=m_view&&object!=m_viewport){
    auto *widget=qobject_cast<QWidget *>(object);
    if(widget&&(widget==m_panel||m_panel->isAncestorOf(widget))){
      if(type==QEvent::MouseButtonPress)if(auto *button=qobject_cast<QAbstractButton *>(widget))
        SelectionBand::commandPressed(m_view,button,static_cast<QMouseEvent *>(event));
      if(type==QEvent::Enter)SelectionBand::trackPointer(m_view,m_view->viewport()->mapFromGlobal(static_cast<QEnterEvent *>(event)->globalPosition().toPoint()));
      else if(type==QEvent::MouseMove||type==QEvent::MouseButtonPress||type==QEvent::MouseButtonRelease)
        SelectionBand::trackPointer(m_view,m_view->viewport()->mapFromGlobal(static_cast<QMouseEvent *>(event)->globalPosition().toPoint()));
    }
    return false;
  }
  if(object!=m_view&&object!=m_viewport)return false;
  if(type==QEvent::Show)watchPointer();
  if(type==QEvent::Hide){for(const auto &binding:m_pointerBindings)disconnect(binding);m_pointerBindings.clear();}
  if(type==QEvent::Hide||type==QEvent::WindowDeactivate||type==QEvent::KeyPress){clear();return false;}
  if(object!=m_viewport)return false;
  if(type==QEvent::ChildPolished&&m_index.isValid()&&m_view->indexWidget(m_index)==static_cast<QChildEvent *>(event)->child()){clear();return false;}
  if(type==QEvent::MouseMove){auto *mouse=static_cast<QMouseEvent *>(event);if(mouse->buttons()==Qt::NoButton){const auto point=mouse->position().toPoint();SelectionBand::trackPointer(m_view,point);present(m_view->indexAt(point));}}
  else if(type==QEvent::Resize)position();
  return false;
}
