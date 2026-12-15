#include "file_tree.h"
#include <QScopedValueRollback>
#include "item_attention.h"
#include "file_table.h"
#include "file_viewport_fade.h"
#include "selection_band.h"
#include "file_drop.h"
#include "surface.h"
#include "../delegates/file_delegate.h"
#include "../models/file_model.h"
#include "../theme/icons.h"
#include "../theme/theme.h"
#include "../theme/pixel_paint.h"
#include <QHeaderView>
#include <QPainter>
#include <QPaintEvent>
#include <QMouseEvent>
#include <QtWidgets/private/qtreeview_p.h>
#include <QtCore/private/qobject_p.h>

namespace {
QTreeViewPrivate *treePrivate(const FileTree *tree){return static_cast<QTreeViewPrivate *>(QObjectPrivate::get(const_cast<FileTree *>(tree)));}
}

void FileTree::collapseAllItems(){
  {const QScopedValueRollback<bool> transaction(m_expansionTransaction,true);QTreeView::collapseAll();}
  emit allItemsCollapsed();
}
void FileTree::restoreUserAnimation(){setAnimated(true);treePrivate(this)->animatedOperation.setDuration(60);}
void FileTree::restoreItemExpanded(const QModelIndex &index,bool expanded){
  const QScopedValueRollback<bool> transaction(m_expansionTransaction,true);setAnimated(false);setExpanded(index,expanded);restoreUserAnimation();
}
void FileTree::restoreCollapsedState(){const QScopedValueRollback<bool> transaction(m_expansionTransaction,true);setAnimated(false);QTreeView::collapseAll();restoreUserAnimation();}
void FileTree::completeUserExpansion(const QModelIndex &index){restoreUserAnimation();setExpanded(index,true);}
FileTree::FileTree(QAbstractItemModel *model, QWidget *parent) : QTreeView(parent) {
  setObjectName("fileTree"); setProperty("scaleManaged", true); setProperty("fileViewKind", "tree");
  setProperty("themeTransparentItemBase",true);setPalette(Theme::palette(this));
  setModel(model); setItemDelegate(new FileDelegate(this));
  setHeader(FileTable::createHeader(this));
  header()->setSectionsClickable(true);
  const int nameColumn = model->property("fileNameColumn").isValid() ? model->property("fileNameColumn").toInt() : FileModel::Name;
  setProperty("fileNameColumn", nameColumn);
  if (nameColumn != 0) setColumnHidden(FileModel::Selection, true);
  setTreePosition(nameColumn);
  setSortingEnabled(true);sortByColumn(nameColumn,Qt::AscendingOrder);
  setUniformRowHeights(true); setAnimated(true); setSelectionMode(ExtendedSelection); setSelectionBehavior(SelectRows);
  auto &motion=treePrivate(this)->animatedOperation;motion.setDuration(60);
  connect(&motion,&QVariantAnimation::stateChanged,this,[this](QAbstractAnimation::State now,QAbstractAnimation::State){if(now==QAbstractAnimation::Running)emit disclosureAnimationStarted();});
  connect(&motion,&QVariantAnimation::valueChanged,this,[this]{FileViewportFade::invalidateHeader(this);});
  connect(&motion,&QVariantAnimation::finished,this,&FileTree::disclosureAnimationFinished);
  setExpandsOnDoubleClick(false);
  setDragDropMode(DragDrop); setDefaultDropAction(Qt::MoveAction);
  setDropIndicatorShown(true); setAutoScroll(true);
  setMouseTracking(true); setFrameShape(QFrame::NoFrame);
  setAutoFillBackground(false); viewport()->setAutoFillBackground(false);
  viewport()->setAttribute(Qt::WA_OpaquePaintEvent);
  setVerticalScrollMode(ScrollPerPixel); setHorizontalScrollMode(ScrollPerPixel);
  setAllColumnsShowFocus(false); new SelectionBand(this,[this](const QModelIndex &index,EditTrigger trigger){
    return state()!=EditingState&&edit(index,trigger,nullptr);
  },[this](QMouseEvent *event){
    // Projected footer clicks select rows, never invoke tree decorations.
    if(event->type()==QEvent::MouseButtonPress)QAbstractItemView::mousePressEvent(event);
    else QAbstractItemView::mouseReleaseEvent(event);
  });
  setDropIndicatorShown(false);
  new FileDrop(viewport(),model,[this](QPoint point) {
    auto index = indexAt(point); if (index.isValid()) return (index.data(FileModel::FolderRole).toBool() ? index.siblingAtColumn(0) : index.parent());
    return rootIndex();
  },this,[this](bool active){if(!active)stopAutoScroll();setState(active?DraggingState:NoState);});
  FileTable::watchSorting(this);
  connect(Theme::notifier(), &Theme::Notifier::scaleChanged, this, [this] { setZoom(property("fileZoom").toInt()); });
  setZoom(100);
}
void FileTree::setZoom(int percent) {
  setProperty("fileZoom", qBound(80, percent, 160)); setIndentation(Theme::treeIndentation(property("fileZoom").toInt()));
  doItemsLayout(); viewport()->update();
}
void FileTree::startDrag(Qt::DropActions actions) { FileDelegate::startDrag(this, actions); }
int FileTree::disclosureAnimationDuration()const{return treePrivate(this)->animatedOperation.duration();}
bool FileTree::disclosureAnimationRunning()const{return treePrivate(this)->animatedOperation.state()==QAbstractAnimation::Running;}
bool FileTree::paintingDisclosureSnapshot(const QPainter *painter)const{return painter&&painter->device()!=viewport();}
bool FileTree::paintDisclosureAnimation(QPainter *painter,const QRect &wanted)const{
  const auto &motion=treePrivate(this)->animatedOperation;
  if(motion.state()!=QAbstractAnimation::Running)return false;
  const int start=motion.startValue().toInt(),end=motion.endValue().toInt(),current=motion.currentValue().toInt();
  if(wanted.bottom()<start)return false;
  const bool collapsing=motion.direction()==QVariantAnimation::Backward;
  const auto &top=collapsing?motion.before:motion.after;
  // A running clock does not guarantee a drawable transition (empty or
  // retiring snapshots). Paint the live rows for this band in that case.
  if(end<=start||motion.before.isNull()||motion.after.isNull()){
    const QRect band=wanted.intersected(QRect(wanted.left(),start,wanted.width(),wanted.bottom()-start+1));
    painter->save();painter->setClipRect(band,Qt::IntersectClip);
    drawTree(painter,QRegion(band));painter->restore();return true;
  }
  painter->save();painter->setClipRect(wanted.intersected(QRect(wanted.left(),start,wanted.width(),qMax(0,wanted.bottom()-start+1))),Qt::IntersectClip);
  // The emerging/disappearing children occupy only the opening. Siblings
  // below it already exist in the committed layout: draw their ordinary row
  // contents directly, on the viewport's pixel grid, instead of resampling
  // Qt's offscreen snapshot (whose raster origin differs at fractional DPI).
  painter->save();
  painter->setClipRect(QRect(wanted.left(),start,wanted.width(),qMax(0,current-start)),Qt::IntersectClip);
  painter->drawPixmap(QPointF(0,start-(end-current)),top);
  painter->restore();
  const QRect siblings=wanted.intersected(QRect(wanted.left(),current,wanted.width(),qMax(0,wanted.bottom()-current+1)));
  if(!siblings.isEmpty()){
    const int dy=current-(collapsing?start:end);
    const qreal scale=painter->deviceTransform().m22();
    const qreal aligned=scale>0?qRound(dy*scale)/scale:dy;
    painter->setClipRect(siblings,Qt::IntersectClip);
    painter->translate(0,aligned);
    drawTree(painter,QRegion(siblings.translated(0,-dy).adjusted(0,-1,0,1)));
  }
  painter->restore();return true;
}
void FileTree::paintEvent(QPaintEvent *event) {
  { QPainter painter(viewport()); painter.setClipRegion(event->region()); Surface::paintBackground(painter, event->rect(), viewport()); }
  if(!disclosureAnimationRunning()){QTreeView::paintEvent(event);return;}
  QPainter painter(viewport());painter.setClipRegion(event->region());
  const int start=treePrivate(this)->animatedOperation.top();
  const QRegion fixed=event->region().intersected(QRect(0,0,viewport()->width(),qMax(0,start)));
  if(!fixed.isEmpty()){painter.save();painter.setClipRegion(fixed,Qt::IntersectClip);drawTree(&painter,fixed);painter.restore();}
  paintDisclosureAnimation(&painter,event->rect());
}
void FileTree::drawBranches(QPainter *painter, const QRect &rect, const QModelIndex &index) const {
  painter->save(); painter->setClipRect(rect,Qt::IntersectClip);
  if(!paintingDisclosureSnapshot(painter))Surface::paintBackground(*painter,rect,viewport());
  const bool hovered=FileDelegate::isHovered(this,index);
  if (selectionModel()->isSelected(index)||hovered) PixelPaint::menuRow(*painter,QRectF(0,rect.top(),viewport()->width(),rect.height()),selectionModel()->isSelected(index),hovered);
  ItemAttention::paint(*painter,this,index,QRectF(0,rect.top(),viewport()->width(),rect.height()));
  if(!FileDelegate::disclosureRect(this,index).isEmpty())FileDelegate::paintSelection(*painter,this,index.siblingAtColumn(treePosition()),selectionModel()->isSelected(index),hovered);
  painter->restore();
}
void FileTree::setHovered(const QModelIndex &index){
  const auto id=index.data(FileModel::IdentityRole).toString();
  if(property("hoverFileIdentity").toString()==id)return;
  setProperty("hoverFileIdentity",id);viewport()->update();
}
void FileTree::mouseMoveEvent(QMouseEvent *event){setHovered(indexAt(event->position().toPoint()));QTreeView::mouseMoveEvent(event);}
void FileTree::mousePressEvent(QMouseEvent *event){
  if(event->button()==Qt::LeftButton)restoreUserAnimation();
  QTreeView::mousePressEvent(event);
}
void FileTree::leaveEvent(QEvent *event){setHovered({});QTreeView::leaveEvent(event);}
void FileTree::resizeEvent(QResizeEvent *event) {
  header()->setProperty("fittingFileColumns",true);
  QTreeView::resizeEvent(event);
  FileTable::fitColumns(header(),viewport()->width());
}
