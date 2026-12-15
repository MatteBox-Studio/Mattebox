#include "file_tiles.h"
#include "file_viewport_fade.h"
#include "tile_thumbnails.h"
#include "selection_band.h"
#include "file_drop.h"
#include "file_table.h"
#include "surface.h"
#include "../delegates/file_delegate.h"
#include "../models/file_model.h"
#include "../theme/theme.h"
#include <QPainter>
#include <QElapsedTimer>
#include <QDebug>
#include <QScopedValueRollback>
#include <QPaintEvent>
#include <QScrollBar>
#include <QShowEvent>
#include <QtMath>

FileTiles::FileTiles(QAbstractItemModel *model, QWidget *parent) : QListView(parent) {
  m_thumbnails=new TileThumbnails(this);
  connect(m_thumbnails,&TileThumbnails::changed,viewport(),[this]{
    viewport()->update();
  });
  // Content identity includes size and mtime. Unrelated metadata updates and
  // projection resets must not discard every already-visible raster.
  connect(model,&QAbstractItemModel::modelReset,m_thumbnails,[this]{
    m_thumbnails->beginVisibleSet(-1,true);
    m_thumbnailCount=-1;
  });
  setObjectName("fileTiles"); setProperty("scaleManaged", true); setProperty("fileViewKind", "tiles");
  setModel(model); setModelColumn(model->property("fileNameColumn").isValid() ? model->property("fileNameColumn").toInt() : FileModel::Name); setItemDelegate(new FileDelegate(this));
  setProperty("fileNameColumn", modelColumn());
  setViewMode(IconMode); setMovement(Static); setResizeMode(Fixed); setWrapping(true);
  setUniformItemSizes(false); setSelectionMode(ExtendedSelection); setSelectionBehavior(SelectRows);
  setDragDropMode(DragDrop); setDefaultDropAction(Qt::MoveAction);
  setDropIndicatorShown(true); setAutoScroll(true); setMouseTracking(true);
  setFrameShape(QFrame::NoFrame); setAutoFillBackground(false); viewport()->setAutoFillBackground(false);
  viewport()->setAttribute(Qt::WA_OpaquePaintEvent); setVerticalScrollMode(ScrollPerPixel);
  setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff); new SelectionBand(this,[this](const QModelIndex &index,EditTrigger trigger){
    return state()!=EditingState&&edit(index,trigger,nullptr);
  },[this](QMouseEvent *event){
    if(event->type()==QEvent::MouseButtonPress)QListView::mousePressEvent(event);
    else QListView::mouseReleaseEvent(event);
  });
  setDropIndicatorShown(false);
  new FileDrop(viewport(),model,[this](QPoint point) {
    const auto index = indexAt(point); return index.isValid() && index.data(FileModel::FolderRole).toBool() ? index.siblingAtColumn(0) : rootIndex();
  },this,[this](bool active){if(!active)stopAutoScroll();setState(active?DraggingState:NoState);});
  FileTable::watchSorting(this);
  connect(Theme::notifier(), &Theme::Notifier::scaleChanged, this, [this] { m_labelHeights.clear(); refreshGrid(); }); setZoom(100);
}
void FileTiles::setZoom(int percent) { if(property("fileZoom").toInt()!=qBound(FileDelegate::TileMinimumZoom,percent,FileDelegate::TileMaximumZoom))m_labelHeights.clear();setProperty("fileZoom", qBound(FileDelegate::TileMinimumZoom,percent,FileDelegate::TileMaximumZoom)); refreshGrid(); }
void FileTiles::retryThumbnailClassification(){m_thumbnails->retryClassification();}
void FileTiles::startDrag(Qt::DropActions actions) { FileDelegate::startDrag(this, actions); }
QImage FileTiles::thumbnail(const QModelIndex &index,int physicalSide) const {
  if(!isVisible()||!index.isValid()||index.data(FileModel::FolderRole).toBool()
      ||!visualRect(index).intersects(viewport()->rect()))return {};
  const_cast<FileTiles *>(this)->synchronizeThumbnailDemand();
  return m_thumbnails->request(index.data(FileModel::PathRole).toString(),
      index.data(FileModel::BytesRole).toLongLong(),
      index.data(FileModel::ModifiedTimeRole).toDateTime().toMSecsSinceEpoch(),physicalSide);
}
void FileTiles::releaseLabels(){for(const auto &connection:m_labelObservers)disconnect(connection);m_labelObservers.clear();m_labelHeights=QVector<quint16>();}
void FileTiles::observeLabels(){
  if(!isVisible()||!model()||!m_labelObservers.isEmpty())return;
  const auto clear=[this]{m_labelHeights.clear();};
  m_labelObservers.append(connect(model(),&QAbstractItemModel::modelAboutToBeReset,this,clear));
  m_labelObservers.append(connect(model(),&QAbstractItemModel::layoutAboutToBeChanged,this,clear));
  m_labelObservers.append(connect(model(),&QAbstractItemModel::modelReset,this,clear));
  m_labelObservers.append(connect(model(),&QAbstractItemModel::layoutChanged,this,clear));
  m_labelObservers.append(connect(model(),&QAbstractItemModel::rowsInserted,this,clear));
  m_labelObservers.append(connect(model(),&QAbstractItemModel::rowsRemoved,this,clear));
  m_labelObservers.append(connect(model(),&QAbstractItemModel::rowsMoved,this,clear));
  m_labelObservers.append(connect(model(),&QAbstractItemModel::dataChanged,this,[this](const QModelIndex &first,const QModelIndex &last,const QList<int> &roles){
    if(!roles.isEmpty()&&!roles.contains(Qt::DisplayRole)&&!roles.contains(Qt::SizeHintRole))return;
    if(first.parent()!=rootIndex())return;
    for(int row=qMax(0,first.row());row<=last.row()&&row<m_labelHeights.size();++row)m_labelHeights[row]=0;
  }));
}
void FileTiles::setModel(QAbstractItemModel *value){releaseLabels();QListView::setModel(value);observeLabels();}
void FileTiles::setRootIndex(const QModelIndex &value){m_labelHeights=QVector<quint16>();QListView::setRootIndex(value);}
void FileTiles::showEvent(QShowEvent *event){observeLabels();QListView::showEvent(event);}
void FileTiles::hideEvent(QHideEvent *event) {releaseLabels();m_thumbnails->clear();QListView::hideEvent(event);}
int FileTiles::labelHeight(const QModelIndex &index)const{
  const int count=model()?model()->rowCount(rootIndex()):0;
  const bool cache=isVisible()&&index.isValid()&&index.parent()==rootIndex()&&count<=100000;
  if(cache&&m_labelHeights.size()!=count)m_labelHeights=QVector<quint16>(count,0);
  if(cache&&m_labelHeights[index.row()])return m_labelHeights[index.row()]-1;
  const int height=FileDelegate::tileLabelHeight(index.data().toString(),property("fileZoom").toInt());
  if(cache&&height>=0&&height<65535)m_labelHeights[index.row()]=quint16(height+1);
  return height;
}
QSize FileTiles::cellSize(const QModelIndex &index)const{
  const int body=m_rowBody+qBound(m_labelFontHeight,labelHeight(index),2*m_labelFontHeight);
  return {m_defaultCellWidth,body+qMax(m_rowGap,qRound((m_rowGrid-body)/2.))};
}
int FileTiles::columnsForWidth(int viewportWidth,int zoom){
  return qMax(1,qMax(0,viewportWidth-1)/qMax(1,FileDelegate::tileMetrics(zoom).item.width()));
}
QSize FileTiles::minimumCellForWidth(int viewportWidth,int zoom){
  auto cell=FileDelegate::tileCellSize(QStringLiteral("x"),zoom);
  const int minimum=FileDelegate::tileMetrics(zoom).item.width();
  // QListView wraps at the inclusive right edge of its layout rectangle.
  // A cell sum equal to width crosses that edge by one coordinate unit.
  const int available=qMax(0,viewportWidth-1);
  const int columns=columnsForWidth(viewportWidth,zoom);
  cell.setWidth(qMax(minimum,available/columns));return cell;
}
void FileTiles::refreshGrid() {
  const int zoom=property("fileZoom").toInt();const auto metrics=FileDelegate::tileMetrics(zoom);
  // These operands depend on artwork/font scale, never the viewport width.
  m_labelFontHeight=metrics.fontHeight;m_rowBody=metrics.artwork+2*metrics.padding+metrics.gap;
  m_rowGrid=metrics.grid.height();m_rowGap=Theme::dp(6);m_defaultCellWidth=metrics.grid.width();
  const auto cell=minimumCellForWidth(viewport()->width(),zoom);
  const QSize artwork(metrics.artwork,metrics.artwork);
  if(m_minimumCell==cell&&m_gridZoom==zoom&&iconSize()==artwork)return;
  m_minimumCell=cell;m_gridZoom=zoom;setProperty("fileTileCellWidth",cell.width());
  if(gridSize().isValid())setGridSize(QSize());
  if(iconSize()!=artwork)setIconSize(artwork);
  doItemsLayout();viewport()->update();
}
QModelIndexList FileTiles::visibleIndexes(const QRect &requested)const{
  QModelIndexList result;const auto area=requested.intersected(viewport()->rect());
  if(area.isEmpty()||!model())return result;
  // Icon layout has variable label heights. Sample below the minimum cell span,
  // including clipped viewport edges, then visit each native identity once.
  const int dx=qMax(1,m_minimumCell.width()/2),dy=qMax(1,m_minimumCell.height()/2);
  QSet<QModelIndex> seen;
  for(int y=area.top();;y=qMin(area.bottom(),y+dy)){
    for(int x=area.left();;x=qMin(area.right(),x+dx)){
      const auto index=QListView::indexAt(QPoint(x,y));
      if(index.isValid()&&!seen.contains(index)){seen.insert(index);result.append(index);}
      if(x==area.right())break;
    }
    if(y==area.bottom())break;
  }
  return result;
}
QModelIndex FileTiles::lastVisibleRowIndex()const{
  const auto area=viewport()->rect();
  if(area.isEmpty()||!model())return {};
  const int dx=qMax(1,m_minimumCell.width()/2),dy=qMax(1,m_minimumCell.height()/2);
  QModelIndex first;
  int bestTop=area.top();
  // Walk the same sampling lattice from the bottom. An index reached at y
  // has top <= y, so rows above bestTop cannot win or tie.
  for(int y=area.bottom();y>=bestTop;){
    for(int x=area.left();;x=qMin(area.right(),x+dx)){
      const auto index=QListView::indexAt(QPoint(x,y));
      if(index.isValid()){
        const int top=visualRect(index).top();
        if(!first.isValid()||top>bestTop||(top==bestTop&&index.row()<first.row())){
          first=index;bestTop=top;
        }
      }
      if(x==area.right())break;
    }
    if(y==area.top())break;
    y=y==area.bottom()?area.top()+((area.height()-1)/dy)*dy:y-dy;
    if(y==area.bottom())y-=dy;
  }
  return first;
}
QModelIndex FileTiles::indexAt(const QPoint &point) const {
  const auto index = QListView::indexAt(point);
  return index.isValid() && FileDelegate::itemContentRect(this,index).contains(point) ? index : QModelIndex();
}
void FileTiles::resizeEvent(QResizeEvent *event) { QListView::resizeEvent(event); refreshGrid(); }
void FileTiles::doItemsLayout() {
  static const bool trace=qEnvironmentVariableIsSet("WIDGETS_TRACE_TILE_COST");
  QElapsedTimer clock;
  if(trace)clock.start();
  QListView::doItemsLayout();
  if(trace)qInfo()<<"tile-layout-ns"<<clock.nsecsElapsed();
}
void FileTiles::synchronizeThumbnailDemand(){
  const QRect visible(QPoint(horizontalScrollBar()->value(),verticalScrollBar()->value()),viewport()->size());
  const int count=model()->rowCount(rootIndex());
  if(m_thumbnailCount!=count||m_thumbnailRoot!=rootIndex()||m_thumbnailModel!=model()||m_thumbnailViewport!=visible||m_thumbnailGrid!=m_minimumCell) {
    const int capacity=columnsForWidth(viewport()->width(),property("fileZoom").toInt())*(qMax(1,(viewport()->height()+qMax(1,m_minimumCell.height())-1)/qMax(1,m_minimumCell.height()))+1);
    const bool sameDirectory=m_thumbnailRoot==rootIndex()&&m_thumbnailModel==model();
    m_thumbnails->beginVisibleSet(qMin(count,capacity),sameDirectory);m_thumbnailTransition=true;m_thumbnailCount=count;m_thumbnailRoot=rootIndex();m_thumbnailModel=model();
    m_thumbnailViewport=visible;m_thumbnailGrid=m_minimumCell;
  }
}
void FileTiles::paintEvent(QPaintEvent *event) {
  static const bool trace=qEnvironmentVariableIsSet("WIDGETS_TRACE_TILE_COST");
  QElapsedTimer clock;
  if(trace)clock.start();
  synchronizeThumbnailDemand();
  if(m_thumbnailTransition){
    const int side=qCeil(FileDelegate::tileMetrics(property("fileZoom").toInt()).artwork*viewport()->devicePixelRatioF());
    for(const auto &index:visibleIndexes(viewport()->rect()))thumbnail(index,side);
  }
  const auto demandNs=trace?clock.nsecsElapsed():0;
  { QPainter painter(viewport()); painter.setClipRegion(event->region()); Surface::paintBackground(painter, event->rect(), viewport()); }
  const auto backgroundEnd=trace?clock.nsecsElapsed():0;
  const QScopedValueRollback<bool> prepared(m_backgroundPrepared,!alternatingRowColors());
  const FileDelegate::TilePaintScope metrics(this,property("fileZoom").toInt());
  QListView::paintEvent(event);
  if(m_thumbnailTransition){m_thumbnailTransition=false;m_thumbnails->finishVisibleSet();}
  if(trace)qInfo()<<"tile-paint-ns"<<demandNs<<(backgroundEnd-demandNs)<<(clock.nsecsElapsed()-backgroundEnd);
}
