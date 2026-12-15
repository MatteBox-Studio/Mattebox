#include "file_drop.h"
#include "action_button.h"
#include "selectable_label.h"
#include "selection_band.h"
#include "surface.h"
#include "popup_surface.h"
#include "smooth_scroll.h"
#include "../models/file_model.h"
#include "../delegates/file_delegate.h"
#include "../theme/theme.h"
#include <QAbstractItemView>
#include <QApplication>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QFileInfo>
#include <QMimeData>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QListView>
#include <QTreeView>
#include <QGuiApplication>
#include <QScreen>
#include <QScrollBar>
#include <QVBoxLayout>
#include <QtMath>
#include <limits>

FileDrop::FileDrop(QWidget *target, QAbstractItemModel *model, Target resolve, QAbstractItemView *view,std::function<void(bool)> nativeDragState)
    : QObject(target), m_target(target), m_view(view), m_resolve(std::move(resolve)),m_nativeDragState(std::move(nativeDragState)) {
  setObjectName("fileDropOwner"); target->setAcceptDrops(true); target->installEventFilter(this);
  if (view) {
    view->installEventFilter(this);
    if(auto *host=view->parentWidget()){host->setAcceptDrops(true);host->installEventFilter(this);}
    for(auto *bar:{view->verticalScrollBar(),view->horizontalScrollBar()})connect(bar,&QScrollBar::valueChanged,this,[this]{if(m_mime)updatePreview();});
  }
  setModel(model);
}
void FileDrop::setModel(QAbstractItemModel *model) {
  if(m_model==model)return;
  clear();
  if(m_model)disconnect(m_model,nullptr,this,nullptr);
  m_model=model;
  if(!model)return;
  connect(model,&QAbstractItemModel::modelReset,this,&FileDrop::clear);
  const auto changed=[this]{m_cachedValid=false;if(m_mime)updatePreview();};
  connect(model,&QAbstractItemModel::dataChanged,this,changed);
  connect(model,&QAbstractItemModel::rowsInserted,this,changed);
  connect(model,&QAbstractItemModel::rowsRemoved,this,changed);
}
FileDrop::~FileDrop() { clear(); }
Qt::DropAction FileDrop::completedAction(Qt::DropAction action){
#ifdef Q_OS_WIN
  // The destination owns the queued move. Tell the native source not to
  // delete its original while the transfer worker is still using it.
  if(action==Qt::MoveAction)return Qt::TargetMoveAction;
#endif
  return action;
}
void FileDrop::showExternalPreview(QPoint point,const QString &destination,bool copy,bool accepted,int count){
  m_count=count;showPreview(point,destination,copy,accepted);
}
void FileDrop::clear() {
  if(m_view&&m_watchingDrag&&m_nativeDragState)m_nativeDragState(false);
  if(m_view)SmoothScroll::setDragActive(m_view,false);
  if(m_watchingDrag){qApp->removeEventFilter(this);m_watchingDrag=false;}
  disconnect(m_mimeDestroyed);m_mimeDestroyed={};
  delete m_panel; m_panel = nullptr; m_label = nullptr; m_count = 0;
  m_mime=nullptr; m_action=Qt::IgnoreAction;
  m_cachedValid=false;m_cachedMime=nullptr;m_cachedTarget=QModelIndex();
  if (m_view && m_target) SelectionBand::clearDropTarget(m_view);
  if (auto *button = dynamic_cast<ActionButton *>(m_target.data())) button->setPopupActive(false);
}
void FileDrop::showPreview(QPoint point, const QString &destination, bool copy, bool accepted) {
  if (!m_panel) {
    m_panel = new Surface(Surface::Kind::Toolbar, m_target->window()); m_panel->setObjectName("fileTransferPreview");
    Surface::setNotificationElevation(m_panel);
    m_panel->setWindowFlags(Qt::ToolTip | Qt::FramelessWindowHint | Qt::WindowTransparentForInput | Qt::WindowDoesNotAcceptFocus);
    PopupSurface::prepare(m_panel,PopupSurface::Input::Passive);
    m_panel->setAttribute(Qt::WA_ShowWithoutActivating);
    const int shadow=Surface::elevationShadowInset();
    auto *layout = new QVBoxLayout(m_panel); layout->setContentsMargins(Theme::dp(12)+shadow,Theme::dp(10)+shadow,Theme::dp(12)+shadow,Theme::dp(10)+shadow+Surface::elevationShadowOffset());
    m_label = new SelectableLabel(m_panel); m_label->setWordWrap(true); layout->addWidget(m_label);
  }
  QString title = accepted ? QString::fromUtf16(copy ? u"\u590d\u5236\u5230 " : u"\u79fb\u52a8\u5230 ") + destination
                           : QString::fromUtf16(u"\u4e0d\u80fd\u653e\u5165\u6b64\u4f4d\u7f6e");
  QStringList lines{title};
  m_label->setFont(Theme::font(Theme::auxiliaryFontPixels())); m_label->setText(lines.join('\n'));
  auto *screen = QGuiApplication::screenAt(point); if (!screen) screen = m_target->screen(); const auto available = screen->availableGeometry();
  const int shadow=Surface::elevationShadowInset();
  m_panel->setFixedWidth(qMin(Theme::dp(290)+2*(shadow-Theme::tipShadowSpread()),available.width()));
  const int height = qMin(available.height(),m_label->heightForWidth(qMax(1,m_panel->width()-Theme::dp(24)-2*shadow)) + Theme::dp(24)+2*shadow+Surface::elevationShadowOffset());
  m_panel->setFixedHeight(qMax(Theme::dp(48),height));
  const QRect ghost(point-QPoint(Theme::dp(16),Theme::dp(16)),FileDelegate::dragPreviewSize(m_count));
  const int gap=Theme::dp(8);const auto size=m_panel->size();
  const QList<QPoint> candidates{{ghost.left(),ghost.top()-gap-size.height()},
      {ghost.right()+gap,ghost.top()},{ghost.left()-gap-size.width(),ghost.top()},
      {ghost.left(),ghost.bottom()+gap}};
  int bestArea=std::numeric_limits<int>::max();QPoint best;
  for(auto candidate:candidates){
    candidate.setX(qBound(available.left(),candidate.x(),available.right()+1-size.width()));
    candidate.setY(qBound(available.top(),candidate.y(),available.bottom()+1-size.height()));
    const auto overlap=QRect(candidate,size).intersected(ghost);
    const int area=overlap.width()*overlap.height();
    if(area<bestArea){bestArea=area;best=candidate;}
  }
  point=best;
  m_panel->move(point); m_panel->show(); m_panel->raise();
}
QModelIndex FileDrop::resolveTarget(QPoint point) const{
  if(m_view&&!m_view->viewport()->rect().contains(point))return m_view->rootIndex();
  auto *tree=qobject_cast<QTreeView *>(m_view.data());
  if(!tree)return m_resolve(point);
  const int column=tree->treePosition();
  auto row=tree->indexAt(QPoint(tree->columnViewportPosition(column)+tree->columnWidth(column)/2,point.y()));
  if(!row.isValid())return m_resolve(point);
  row=row.siblingAtColumn(column);
  const auto rect=tree->visualRect(row);
  const int outward=tree->isRightToLeft()?point.x()-rect.right():rect.left()-point.x();
  const int indent=qMax(1,tree->indentation());
  const bool folder=row.data(FileModel::FolderRole).toBool();
  if(outward<=0)return folder?row.siblingAtColumn(0):row.parent();
  // The first strip belongs to the direct parent. Only farther strips walk
  // to its ancestors; starting one level up skips the innermost parent.
  auto target=row.parent();
  int steps=(outward-1)/indent;
  const auto root=tree->rootIndex().siblingAtColumn(0);
  while(steps--&&target.isValid()&&target.siblingAtColumn(0)!=root)target=target.parent();
  return target.siblingAtColumn(0);
}
void FileDrop::updatePreview(){
  if(!m_mime||!m_model||!m_target)return;
  const auto index=resolveTarget(m_position);
  const bool accepted=admitted(m_mime,m_action,index);
  const int nameColumn=m_model->property("fileNameColumn").isValid()?m_model->property("fileNameColumn").toInt():FileModel::Name;
  const auto destination=index.isValid()?index.siblingAtColumn(nameColumn).data().toString():QString::fromUtf16(u"\u6839\u76ee\u5f55");
  showPreview(m_target->mapToGlobal(m_position),destination,m_action==Qt::CopyAction,accepted);
  if(m_view){
    const auto destination=index.siblingAtColumn(nameColumn);
    QRect area=destination.isValid()&&destination!=m_view->rootIndex().siblingAtColumn(nameColumn)?m_view->visualRect(destination):QRect();
    if(auto *tree=qobject_cast<QTreeView *>(m_view.data());tree&&destination.isValid()&&destination!=tree->rootIndex().siblingAtColumn(nameColumn)){
      // A directory target owns its visible subtree, not only its caption row.
      const auto first=area.bottom()<0?tree->indexAt(QPoint(tree->viewport()->width()/2,0)):tree->indexBelow(destination);
      for(auto next=first;next.isValid();next=tree->indexBelow(next)){
        auto parent=next.parent();while(parent.isValid()&&parent.siblingAtColumn(0)!=destination.siblingAtColumn(0))parent=parent.parent();
        if(!parent.isValid())break;
        const auto child=tree->visualRect(next);area.setBottom(child.bottom());
        if(child.bottom()>=tree->viewport()->height())break;
      }
      area=area.intersected(tree->viewport()->rect());
    }
    if(area.isEmpty())area=m_view->viewport()->rect().adjusted(3,3,-3,-3);
    else if(!qobject_cast<QListView *>(m_view)){area.setLeft(0);area.setWidth(m_view->viewport()->width());}
    if(accepted)SelectionBand::showDropTarget(m_view,area);else SelectionBand::clearDropTarget(m_view);
  }
  if(auto *button=dynamic_cast<ActionButton *>(m_target.data()))button->setPopupActive(accepted);
}
bool FileDrop::admitted(const QMimeData *mime,Qt::DropAction action,const QModelIndex &target,bool commit){
  if(commit||!m_cachedValid||m_cachedMime!=mime||m_cachedTarget!=target||m_cachedAction!=action){
    m_cachedAccepted=m_model->canDropMimeData(mime,action,-1,-1,target);
    m_cachedMime=const_cast<QMimeData *>(mime);m_cachedTarget=target;m_cachedAction=action;m_cachedValid=true;
  }
  return m_cachedAccepted;
}
bool FileDrop::eventFilter(QObject *object, QEvent *event) {
  if(m_forwardingDrag)return false;
  if(m_view&&!m_view->acceptDrops()&&(event->type()==QEvent::DragEnter||event->type()==QEvent::DragMove||event->type()==QEvent::Drop)){
    clear();event->ignore();return true;
  }
  if((object==m_target||object==m_view)&&(event->type()==QEvent::Hide||event->type()==QEvent::WindowDeactivate)){clear();return false;}
  if(m_view&&m_view->isVisible()&&object==m_view->parentWidget()&&event->type()==QEvent::DragEnter&&!m_mime){
    auto *drop=static_cast<QDropEvent *>(event);auto *host=m_view->parentWidget();
    const auto point=m_target->mapFromGlobal(host->mapToGlobal(drop->position().toPoint()));
    QDragEnterEvent enter(point,drop->possibleActions(),drop->mimeData(),drop->buttons(),drop->modifiers());
    eventFilter(m_target,&enter);if(!enter.isAccepted()){drop->ignore();return true;}
  }
  if(m_watchingDrag&&m_view&&m_mime&&object!=m_target){
    auto *widget=qobject_cast<QWidget *>(object);auto *host=m_view->parentWidget();
    if(widget&&host&&(widget==host||host->isAncestorOf(widget))){
      if(event->type()==QEvent::DragEnter||event->type()==QEvent::DragMove||event->type()==QEvent::Drop){
        auto *drop=static_cast<QDropEvent *>(event);const auto point=m_target->mapFromGlobal(widget->mapToGlobal(drop->position().toPoint()));
        if(event->type()==QEvent::Drop){
          QDropEvent projected(QPointF(point),drop->possibleActions(),drop->mimeData(),drop->buttons(),drop->modifiers());
          eventFilter(m_target,&projected);drop->setDropAction(projected.dropAction());drop->setAccepted(projected.isAccepted());return true;
        }
        // Chrome adjoining the viewport keeps Qt's existing edge-scroll clock.
        if(event->type()==QEvent::DragEnter){
          QDragEnterEvent enter(point,drop->possibleActions(),drop->mimeData(),drop->buttons(),drop->modifiers());
          m_forwardingDrag=true;QApplication::sendEvent(m_target,&enter);m_forwardingDrag=false;
          if(m_nativeDragState)m_nativeDragState(true);
        }
        QDragMoveEvent projected(point,drop->possibleActions(),drop->mimeData(),drop->buttons(),drop->modifiers());
        m_forwardingDrag=true;QApplication::sendEvent(m_target,&projected);m_forwardingDrag=false;
        m_position=point;SmoothScroll::setDragPosition(m_view,point);updatePreview();drop->acceptProposedAction();return true;
      }
      if(event->type()==QEvent::DragLeave){
        clear();return false;
      }
    }
  }
  if(event->type()==QEvent::DragLeave&&object==m_target){
    clear();
    return false;
  }
  if (object != m_target || !m_model) return false;
  if (event->type() != QEvent::DragEnter && event->type() != QEvent::DragMove && event->type() != QEvent::Drop) return false;
  auto *drop = static_cast<QDropEvent *>(event);
  if(event->type()==QEvent::DragEnter){
    bool supported=false;for(const auto &format:m_model->mimeTypes())supported|=drop->mimeData()->hasFormat(format);
    if(!supported){drop->ignore();return true;}
  }
  if(m_view&&event->type()!=QEvent::Drop){
    // Let Qt maintain drag state and edge auto-scroll, then publish our shared target admission.
    QPointer<FileDrop> alive(this);m_forwardingDrag=true;
    QApplication::sendEvent(m_target,event);
    if(!alive)return true;
    m_forwardingDrag=false;
  }
  if (event->type() == QEvent::DragEnter || m_count == 0) {
    m_count = 0;
    if (drop->mimeData()->hasUrls()) {
      const auto urls = drop->mimeData()->urls(); m_count = urls.size();
    } else {
      const auto ids = QJsonDocument::fromJson(drop->mimeData()->data("application/x-frame-file-identities")).object().value("ids").toArray();
      m_count = ids.size();
    }
  }
  const auto index = resolveTarget(drop->position().toPoint());
  const auto action = drop->modifiers().testFlag(Qt::ControlModifier) ||
      (m_model->supportedDropActions()==Qt::CopyAction&&drop->possibleActions().testFlag(Qt::CopyAction))
      ? Qt::CopyAction : drop->proposedAction();
  const bool accepted = admitted(drop->mimeData(),action,index,event->type()==QEvent::Drop);
  if (event->type() == QEvent::Drop) {
    QPointer<FileDrop> guard(this);
    const bool result = accepted && m_model->dropMimeData(drop->mimeData(),action,-1,-1,index);
    if (result) { drop->setDropAction(completedAction(action)); drop->accept(); } else drop->ignore();
    if (guard) { guard->clear(); emit guard->completed(result); } return true;
  }
  if(m_mime!=drop->mimeData()){
    disconnect(m_mimeDestroyed);m_mime=const_cast<QMimeData *>(drop->mimeData());
    m_mimeDestroyed=connect(m_mime,&QObject::destroyed,this,&FileDrop::clear);
  }
  if(m_view&&!m_watchingDrag){
    m_watchingDrag=true;qApp->installEventFilter(this);
    if(m_nativeDragState)m_nativeDragState(false);
    SmoothScroll::setDragActive(m_view,true);
    if(m_nativeDragState)m_nativeDragState(true);
  }
  m_position=drop->position().toPoint();m_action=action;updatePreview();
  if(m_view)SmoothScroll::setDragPosition(m_view,m_position);
  if(event->type()==QEvent::DragEnter){
    // Entering over the source itself is not a valid drop, but still starts a
    // navigable drag session. Admission remains destination-specific on move/drop.
    if(m_nativeDragState)m_nativeDragState(true);drop->acceptProposedAction();
  }else if (accepted) { drop->setDropAction(action); drop->accept(); } else drop->ignore();
  return true;
}
