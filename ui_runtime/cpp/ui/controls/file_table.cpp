#include "file_table.h"
#include "file_tree.h"
#include "item_view_accessibility.h"
#include "selection_band.h"
#include "action_button.h"
#include "wrap_layout.h"
#include "surface.h"
#include "../delegates/file_delegate.h"
#include "../theme/icons.h"
#include "../theme/theme.h"
#include "../theme/localized_text.h"
#include "../theme/pixel_paint.h"
#include "../models/file_hierarchy.h"
#include "../models/local_files.h"
#include "../models/local_file_snapshot.h"
#include "file_drop.h"
#include "file_viewport_fade.h"
#include "app_menu.h"
#include "menu_list.h"
#include <QStandardItemModel>
#include <QContextMenuEvent>
#include <QHeaderView>
#include <QMouseEvent>
#include <QPainter>
#include <QScrollBar>
#include <QDataStream>
#include <QSignalBlocker>
#include <QScopedValueRollback>
#include <QPaintEvent>
#include <QLayout>
#include <QShowEvent>
#include <QHideEvent>

namespace {
bool selectionColumn(const QAbstractItemModel *model,int column){
  if(!model||column<0)return false;
  const auto kind=model->headerData(column,Qt::Horizontal,FileModel::ColumnKindRole);
  return kind.isValid()&&kind.toInt()==FileModel::Selection;
}
class DirectoryFilter final : public FileViewFilter {
public:
  explicit DirectoryFilter(QObject *parent) : FileViewFilter(parent) { setRecursiveFilteringEnabled(false); }
  QString directory;
  void refreshDirectory() { invalidateFilter(); }
  bool canDropMimeData(const QMimeData *data,Qt::DropAction action,int row,int column,const QModelIndex &parent) const override {
    if(auto *source=dynamic_cast<FileModel *>(sourceModel());source&&!parent.isValid())return source->canDropMimeData(data,action,row,column,source->index(source->rowForId(directory),0));
    return FileViewFilter::canDropMimeData(data,action,row,column,parent);
  }
  bool dropMimeData(const QMimeData *data,Qt::DropAction action,int row,int column,const QModelIndex &parent) override {
    if(auto *source=dynamic_cast<FileModel *>(sourceModel());source&&!parent.isValid())return source->dropMimeData(data,action,row,column,source->index(source->rowForId(directory),0));
    return FileViewFilter::dropMimeData(data,action,row,column,parent);
  }
protected:
  bool filterAcceptsRow(int row, const QModelIndex &parent) const override {
    if (dynamic_cast<FileModel *>(sourceModel()) && sourceModel()->index(row, 0, parent).data(FileModel::ParentRole).toString() != directory) return false;
    return FileViewFilter::filterAcceptsRow(row, parent);
  }
};
class FileHeader final : public QHeaderView {
  bool m_adjustingRecords=false;
  int columnMinimum(int column)const{
    return qMax(minimumSectionSize(),property("fileCommandColumn").isValid()&&property("fileCommandColumn").toInt()==column?property("fileCommandMinimumWidth").toInt():0);
  }
public:
  explicit FileHeader(QWidget *parent) : QHeaderView(Qt::Horizontal, parent) {
    FileViewportFade::watchHeader(this);
    setAutoFillBackground(false);viewport()->setAutoFillBackground(false);
    viewport()->setAttribute(Qt::WA_OpaquePaintEvent,false);
    FileTable::setHeaderDesignHeight(this,0);
    setMinimumSectionSize(Theme::dp(24));
    connect(Theme::notifier(),&Theme::Notifier::scaleChanged,this,[this](int){
      FileTable::setHeaderDesignHeight(this,property("fileHeaderDesignHeight").toInt());setMinimumSectionSize(Theme::dp(24));
    });
    setSectionsClickable(true);
    setSectionResizeMode(QHeaderView::Interactive);
    setStretchLastSection(true);
    setFont(Theme::font(Theme::bodyFontPixels(),Theme::commandTextWeight));
    connect(this,&QHeaderView::sectionResized,this,[this](int changed){
      if(property("fittingFileColumns").toBool()||!property("fileColumnsReady").toBool())return;
      if(m_adjustingRecords)return;
      if(sectionSize(changed)<columnMinimum(changed)){const QScopedValueRollback<bool> guard(m_adjustingRecords,true);resizeSection(changed,columnMinimum(changed));}
      const auto *view=qobject_cast<QAbstractItemView *>(parentWidget());
      if(view&&view->property("fileContent").isValid()&&!view->property("fileContent").toBool()){
        if(m_adjustingRecords)return;const QScopedValueRollback<bool> guard(m_adjustingRecords,true);
        int last=-1;for(int i=0;i<count();++i)if(!isSectionHidden(i))last=i;
        int flexible=last;
        if(changed==last){flexible=-1;for(int i=last-1;i>=0;--i)if(!isSectionHidden(i)){flexible=i;break;}}
        if(flexible>=0){
          int others=0;for(int i=0;i<count();++i)if(i!=changed&&i!=flexible&&!isSectionHidden(i))others+=sectionSize(i);
          const int room=qMax(columnMinimum(changed)+columnMinimum(flexible),view->viewport()->width()-others);
          const int width=qBound(columnMinimum(changed),sectionSize(changed),room-columnMinimum(flexible));
          resizeSection(changed,width);resizeSection(flexible,room-width);
        }

      }
      int last=-1;for(int i=0;i<count();++i)if(!isSectionHidden(i))last=i;
      if(stretchLastSection()&&changed==last)return;
      const auto flexible=[this,view](int i){return !isSectionHidden(i)&&((view&&view->property("fileContent").isValid()&&!view->property("fileContent").toBool())||!selectionColumn(model(),i));};
      auto widths=property("filePreferredWidths").toList();
      if(widths.size()!=count())return;
      if(view&&view->property("fileContent").isValid()&&!view->property("fileContent").toBool()){for(int i=0;i<count();++i)widths[i]=sectionSize(i);}
      else widths[changed]=sectionSize(changed);
      int total=0;
      for(int i=0;i<count();++i)if(flexible(i))total+=widths[i].toInt();
      if(total<=0||!flexible(changed))return;
      QVariantList ratios;
      for(int i=0;i<count();++i)ratios.append(!flexible(i)?0.:qreal(widths[i].toInt())/total);
      setProperty("filePreferredWidths",widths);
      setProperty("fileColumnRatios",ratios);
    });
  }

protected:
  void showEvent(QShowEvent *event)override{
    QHeaderView::showEvent(event);
    // A newly constructed tab is laid out with a provisional viewport before
    // it becomes visible. Commit the saved ratios against the final viewport
    // in this same show dispatch, so the first painted frame cannot expose the
    // provisional widths. This is geometry-only and never waits for entries,
    // icons, thumbnails, or any directory receipt.
    const auto *view=qobject_cast<QAbstractItemView *>(parentWidget());
    FileTable::fitColumns(this,view?view->viewport()->width():viewport()->width());
  }
  void contextMenuEvent(QContextMenuEvent *event)override{
    if(!model())return;AppMenu menu(this);menu.setObjectName("fileColumnsMenu");
    if(auto *tree=qobject_cast<FileTree *>(parentWidget())){
      auto *collapse=menu.addAction(QString::fromUtf16(u"\u5168\u90e8\u6298\u53e0"));collapse->setObjectName("collapseAllTreeItems");
      connect(collapse,&QAction::triggered,tree,&FileTree::collapseAllItems);menu.presentCommand(collapse);menu.addSeparator();
    }
    auto *choices=new MenuList(&menu);auto *columns=new QStandardItemModel(choices);
    for(int i=0;i<count();++i){
      if(selectionColumn(model(),i))continue;
      auto *item=new QStandardItem(UiText::text(model()->headerData(i,Qt::Horizontal).toString()));
      item->setData(i,Qt::UserRole);item->setData(isSectionHidden(i)?Qt::Unchecked:Qt::Checked,Qt::CheckStateRole);columns->appendRow(item);
    }
    choices->setCommandModel(columns);menu.addContentWidget(choices);
    connect(choices,&QAbstractItemView::clicked,&menu,[this,columns](const QModelIndex &index){
      const int column=index.data(Qt::UserRole).toInt();const bool hidden=!isSectionHidden(column);
      if(hidden&&count()-hiddenSectionCount()<=1)return;
      setSectionHidden(column,hidden);setProperty("fileColumnVisibilityConfigured",true);
      columns->setData(index,hidden?Qt::Unchecked:Qt::Checked,Qt::CheckStateRole);
      FileTable::fitColumns(this,viewport()->width());
    });menu.exec(event->globalPos());event->accept();
  }
  void mouseDoubleClickEvent(QMouseEvent *event)override{
    const int x=event->position().toPoint().x(),section=logicalIndexAt(x);
    const int grip=qMax(1,style()->pixelMetric(QStyle::PM_HeaderGripMargin,nullptr,this));
    const bool handle=section>=0&&(qAbs(x-sectionViewportPosition(section))<=grip||qAbs(x-sectionViewportPosition(section)-sectionSize(section))<=grip);
    if(handle)QHeaderView::mouseDoubleClickEvent(event);else QHeaderView::mousePressEvent(event);
  }
  void paintEvent(QPaintEvent *event) override {
    QHeaderView::paintEvent(event);
    QRegion unused=event->region();
    for(int column=0;column<count();++column)
      if(!isSectionHidden(column))unused-=QRect(sectionViewportPosition(column),0,sectionSize(column),viewport()->height());
    if(!unused.isEmpty()){
      QPainter painter(viewport());painter.setClipRegion(unused);painter.setRenderHint(QPainter::SmoothPixmapTransform);
      FileViewportFade::paintHeader(painter,unused.boundingRect(),this);
    }
  }
  void mousePressEvent(QMouseEvent *event) override {
    const int column=logicalIndexAt(event->position().toPoint());
    if(selectionColumn(model(),column)&&event->position().x()<sectionViewportPosition(column)+sectionSize(column)-Theme::dp(4)){
      event->ignore();return;
    }
    QHeaderView::mousePressEvent(event);
  }
  void paintSection(QPainter *p, const QRect &rect, int column) const override {
    p->save();
    p->setClipRect(rect,Qt::IntersectClip);
    p->setRenderHint(QPainter::SmoothPixmapTransform);
    FileViewportFade::paintHeader(*p,rect,const_cast<FileHeader *>(this));
    if(visualIndex(column)<count()-1){
      const qreal half=Theme::headerResizeGripHeight()/2.;
      PixelPaint::separator(*p,QPointF(rect.right(),rect.center().y()-half),
          QPointF(rect.right(),rect.center().y()+half),Theme::headerResizeGripColor());
    }
    if (selectionColumn(model(),column)) {
      p->restore();
      return;
    }
    const auto d=[](qreal value){return Theme::dp(value);};
    const auto *view=qobject_cast<const QAbstractItemView *>(parentWidget());
    const bool firstVisible=column==logicalIndexAt(0);
    const int padding=d(view&&view->property("cardListPresentation").toBool()&&firstVisible?20:10);
    QString label = model()->headerData(column, Qt::Horizontal).toString();
    p->setFont(font());
    p->setPen(view&&view->property("cardListPresentation").toBool()?Theme::secondaryTextColor():Theme::text);
    QRect textRect = rect.adjusted(padding, 0, -20, 0);
    p->drawText(textRect, Qt::AlignVCenter | Qt::AlignLeft, label);
    int x = rect.left() + padding +
            QFontMetrics(font()).horizontalAdvance(label) + 14;
    const QRectF arrow(qreal(x-7),rect.center().y()-7.,14,14);
    p->save();
    if(sortIndicatorSection()==column&&sortIndicatorOrder()==Qt::AscendingOrder){
      p->translate(arrow.center());p->rotate(180);p->translate(-arrow.center());
    }
    Icons::paint(*p,arrow,"chevron");p->restore();
    p->restore();
  }
};
} // namespace
QHeaderView *FileTable::createHeader(QWidget *parent) { return new FileHeader(parent); }
void FileTable::watchSorting(QAbstractItemView *view){
  ItemViewAccessibility::bind(view);
  auto *proxy=dynamic_cast<FileViewFilter *>(view->model());if(!proxy||view->findChild<QObject *>("fileSortViewportOwner",Qt::FindDirectChildrenOnly))return;
  auto *owner=new QObject(view);owner->setObjectName("fileSortViewportOwner");
  QObject::connect(proxy,&FileViewFilter::sortingApplied,owner,[view]{view->doItemsLayout();view->verticalScrollBar()->setValue(0);view->horizontalScrollBar()->setValue(0);});
}
void FileTable::setHeaderDesignHeight(QHeaderView *header,int height){
  header->setProperty("fileHeaderDesignHeight",qMax(0,height));
  header->setFixedHeight(height>0?Theme::dp(height):Theme::headerHeight());
}
QByteArray FileTable::saveColumns(QHeaderView *header){
  QVariantList ratios;int fixed=0,last=-1;
  for(int i=0;i<header->count();++i)if(!header->isSectionHidden(i)){
    if(selectionColumn(header->model(),i))fixed+=header->sectionSize(i);
    else last=i;
  }
  const int budget=qMax(1,header->viewport()->width()-fixed);int used=0;
  for(int i=0;i<header->count();++i){
    const bool flexible=!header->isSectionHidden(i)&&!selectionColumn(header->model(),i);
    const int width=!flexible?0:i==last?qMax(0,budget-used):header->sectionSize(i);
    ratios.append(qreal(width)/budget);used+=width;
  }
  if(header->isVisible()&&!header->window()->isMinimized()){
    header->setProperty("fileSavedColumnRatios",ratios);
  }else{
    // A hidden reconstruction has only provisional geometry, not presented widths.
    auto saved=header->property("fileSavedColumnRatios").toList();
    if(saved.size()!=header->count())saved=header->property("fileColumnRatios").toList();
    if(saved.size()==header->count())ratios=saved;
  }
  QByteArray state;QDataStream stream(&state,QIODevice::WriteOnly);
  stream<<header->saveState()<<ratios<<header->property("fileColumnVisibilityConfigured").toBool();return state;
}
void FileTable::restoreColumns(QHeaderView *header,const QByteArray &state){
  if(state.isEmpty())return;
  QDataStream stream(state);QByteArray native;QVariantList ratios;stream>>native>>ratios;
  if(stream.status()!=QDataStream::Ok)return;
  QSignalBlocker blocker(header);
  if(header->restoreState(native)){
    bool configured=false;if(!stream.atEnd())stream>>configured;header->setProperty("fileColumnVisibilityConfigured",configured);
    header->setProperty("fileColumnRatios",ratios);
    header->setProperty("fileSavedColumnRatios",ratios);
  }
}
void FileTable::fitColumns(QHeaderView *header,int available){
  header->setProperty("fittingFileColumns",true);
  auto ratios=header->property("fileColumnRatios").toList();
  const auto *owner=qobject_cast<QAbstractItemView *>(header->parentWidget());
  const bool records=owner&&owner->property("fileContent").isValid()&&!owner->property("fileContent").toBool();
  const bool local=header->count()==4;
  if(ratios.size()!=header->count()){
    ratios.clear();
    for(int i=0;i<header->count();++i){
      const auto weight=header->model()->headerData(i,Qt::Horizontal,FileModel::ColumnWeightRole);
      ratios.append(header->isSectionHidden(i)?0.:weight.isValid()?qMax(0.,weight.toDouble()):records?1.:!local&&i==0?0.:local?(i==0?.50:i==1?.14:i==2?.13:.23):(i==1?.48:i==2?.20:i==3?.13:.19));
    }
  }
  QList<int> columns,minimums;QList<qreal> flex;
  int minimumTotal=0,fixedWidth=0;qreal totalWeight=0;
  const QFontMetrics metrics(header->font());
  for(int i=0;i<header->count();++i)if(!header->isSectionHidden(i)){
    columns.append(i);totalWeight+=qMax(0.,ratios[i].toDouble());
    const int kind=header->model()->headerData(i,Qt::Horizontal,FileModel::ColumnKindRole).toInt();
    int minimum=qMax(Theme::dp(60),metrics.horizontalAdvance(header->model()->headerData(i,Qt::Horizontal).toString())+Theme::dp(30));
    if(!records&&kind==FileModel::Name)minimum=qMax(minimum,Theme::dp(130));
    if(!records&&!local){
      if(!records&&kind==FileModel::Name)minimum=qMax(minimum,Theme::dp(240));
      else if(kind==FileModel::Modified)minimum=qMax(minimum,Theme::dp(145));
      else if(kind==FileModel::Size)minimum=qMax(minimum,Theme::dp(95));
      else if(kind==FileModel::Sharing)minimum=qMax(minimum,Theme::dp(110));
    }
    if(!records&&kind==FileModel::Selection){minimum=Theme::tableSelectionWidth();fixedWidth+=minimum;}
    if(!records&&local&&kind==FileModel::Modified)minimum=qMax(minimum,metrics.horizontalAdvance("2026-10-24 23:59")+Theme::dp(24));
    if(!records&&local&&kind==FileModel::Size&&!header->property("fileSavedColumnRatios").isValid()){
      const auto *view=qobject_cast<QAbstractItemView *>(header->parentWidget());
      if(view&&view->property("fileComputerRoot").toBool())minimum=qMax(minimum,FileDelegate::volumeCaptionWidth(view->property("fileZoom").toInt()));
    }
    const auto authoredMinimum=header->model()->headerData(i,Qt::Horizontal,FileModel::ColumnMinimumWidthRole);
    if(authoredMinimum.isValid())minimum=qMax(1,Theme::dp(authoredMinimum.toDouble()));
    if(header->property("fileCommandColumn").isValid()&&header->property("fileCommandColumn").toInt()==i)minimum=qMax(minimum,header->property("fileCommandMinimumWidth").toInt());
    minimums.append(minimum);minimumTotal+=minimum;
  }
  if(columns.isEmpty()){header->setProperty("fittingFileColumns",false);return;}
  const int visibleCount=int(columns.size());
  available=qMax(0,available);
  // Sample metadata has sharing and inline commands with intrinsic readable
  // widths; retain its existing horizontal-scroll contract at narrow sizes.
  if(!records&&!local)available=qMax(available,minimumTotal);
  if(header->property("fileCommandMinimumWidth").toInt()>0)available=qMax(available,minimumTotal);
  if(minimumTotal>available){
    // Preserve a readable date as long as physically possible; other cells elide.
    const int floor=qMax(1,qMin(Theme::dp(24),available/visibleCount));minimumTotal=0;
    for(int j=0;j<visibleCount;++j){
      minimums[j]=!records&&local&&columns[j]==3?qMax(floor,qMin(minimums[j],available-floor*(visibleCount-1))):floor;
      minimumTotal+=minimums[j];
    }
    header->setMinimumSectionSize(floor);
  }else header->setMinimumSectionSize(Theme::dp(24));
  qreal totalFlex=0;
  for(int j=0;j<columns.size();++j){const qreal value=qMax(0.,(available-fixedWidth)*ratios[columns[j]].toDouble()/qMax(.0001,totalWeight)-minimums[j]);flex.append(value);totalFlex+=value;}
  int remaining=qMax(0,available-minimumTotal);
  for(int j=0;j<visibleCount;++j){
    const int extra=j==visibleCount-1?remaining:qBound(0,totalFlex>0?qRound(remaining*flex[j]/totalFlex):remaining/(visibleCount-j),remaining);
    header->resizeSection(columns[j],minimums[j]+extra);remaining-=extra;totalFlex-=flex[j];
  }
  QVariantList widths;for(int i=0;i<header->count();++i)widths.append(header->sectionSize(i));
  header->setProperty("filePreferredWidths",widths);
  header->setProperty("fileColumnRatios",ratios);header->setProperty("fileColumnsReady",true);header->setProperty("fittingFileColumns",false);
}
void FileTable::setZoom(int percent) {
  percent=qBound(80,percent,160);
  setProperty("fileZoom",percent);
  const int base=property("fileContent").isValid()&&!property("fileContent").toBool()?Theme::actionHeight()+Theme::dp(8):Theme::rowHeight();
  verticalHeader()->setDefaultSectionSize(qRound(base*percent/100.));
  updateCardListLastRow();
  doItemsLayout(); positionInlineControls(); viewport()->update();
}
void FileTable::setDirectory(const QString &id) {
  if(auto *snapshot=dynamic_cast<LocalFileSnapshot *>(m_proxy->sourceModel())){
    QSet<QString> ancestors;auto index=snapshot->indexForPath(id);
    auto *filter=static_cast<DirectoryFilter *>(m_proxy);filter->setRootUnavailable(!id.isEmpty()&&!index.isValid());
    while(index.isValid()){ancestors.insert(index.data(FileModel::IdentityRole).toString());index=index.parent();}
    filter->keepAncestors(ancestors);const auto mapped=m_proxy->mapFromSource(snapshot->indexForPath(id));if(!id.isEmpty()&&!mapped.isValid())filter->setRootUnavailable(true);
    setRootIndex(mapped);return;
  }
  if (auto *local = qobject_cast<LocalFiles *>(m_proxy->sourceModel())) {
    if(!id.isEmpty()&&!local->index(id).isValid())local->setRootPath(id);
    QSet<QString> ancestors;auto index=local->index(id);
    auto *filter=static_cast<DirectoryFilter *>(m_proxy);filter->setRootUnavailable(!id.isEmpty()&&!index.isValid());
    while(index.isValid()){ancestors.insert(index.data(FileModel::IdentityRole).toString());index=index.parent();}
    filter->keepAncestors(ancestors);const auto mapped=m_proxy->mapFromSource(id.isEmpty() ? QModelIndex() : local->index(id));if(!id.isEmpty()&&!mapped.isValid())filter->setRootUnavailable(true);
    setRootIndex(mapped);
    if(!id.isEmpty()){const auto native=local->index(id);if(native.isValid())local->fetchMore(native);else local->prepareLocation(id,this);}
  } else {
    auto *filter = static_cast<DirectoryFilter *>(m_proxy);filter->setRootUnavailable(false); filter->directory = id; filter->refreshDirectory();
  }
}
void FileTable::setNameFilter(const QString &query, bool regex) { static_cast<DirectoryFilter *>(m_proxy)->setQuery(query, regex); }
void FileTable::setStarredOnly(bool enabled) { static_cast<DirectoryFilter *>(m_proxy)->setStarredOnly(enabled); }
bool FileTable::setConstraints(int type, const QString &from, const QString &to) { return static_cast<DirectoryFilter *>(m_proxy)->setConstraints(type,from,to); }
void FileTable::setSuppressedChildrenRoot(const QString &root){static_cast<DirectoryFilter *>(m_proxy)->setSuppressedChildrenRoot(root);}

FileTable::FileTable(FileModel *source, QWidget *parent)
    : FileTable(static_cast<QAbstractItemModel *>(source), parent) {}
FileTable::FileTable(QAbstractItemModel *source, QWidget *parent)
    : QTableView(parent), m_proxy(new DirectoryFilter(this)) {
  setObjectName("fileTable");
  setProperty("scaleManaged",true);
  setAccessibleName(UiText::text("Files"));
  m_proxy->setSourceModel(source);
  const auto transfers=source->mimeTypes();
  const bool files=source->property("fileNameColumn").isValid()||transfers.contains("text/uri-list")||transfers.contains("application/x-frame-file-identities");
  setProperty("fileContent",files);
  const bool local = source->property("fileNameColumn").isValid()&&source->property("fileNameColumn").toInt()==0;
  setProperty("fileInlineActions",files&&!local);
  m_proxy->setProperty("fileNameColumn",local||!files ? 0 : FileModel::Name);
  setProperty("fileNameColumn", local||!files ? 0 : FileModel::Name);
  if (local) { setProperty("fileViewKind", "details"); setProperty("fileZoom", 100); }
  m_proxy->setSortCaseSensitivity(Qt::CaseInsensitive);
  setModel(m_proxy);
  setItemDelegate(new FileDelegate(this));
  setHorizontalHeader(createHeader(this));
  if(!files)horizontalHeader()->setStretchLastSection(false);
  const auto selectionKind=source->headerData(FileModel::Selection,Qt::Horizontal,FileModel::ColumnKindRole);
  if (selectionKind.isValid()&&selectionKind.toInt()==FileModel::Selection)
    horizontalHeader()->setSectionResizeMode(FileModel::Selection,QHeaderView::Fixed);
  horizontalHeader()->setSortIndicator(-1,Qt::AscendingOrder);
  setSortingEnabled(true);
  verticalHeader()->hide();
  verticalHeader()->setDefaultSectionSize(files?Theme::rowHeight():Theme::actionHeight()+Theme::dp(8));
  connect(Theme::notifier(),&Theme::Notifier::scaleChanged,this,[this](int){
    setZoom(property("fileZoom").isValid()?property("fileZoom").toInt():100);
  });
  verticalHeader()->setSectionResizeMode(QHeaderView::Fixed);
  setSelectionBehavior(SelectRows);
  setSelectionMode(ExtendedSelection);
  new SelectionBand(this,[this](const QModelIndex &index,EditTrigger trigger){
    return state()!=EditingState&&edit(index,trigger,nullptr);
  },[this](QMouseEvent *event){
    if(event->type()==QEvent::MouseButtonPress)QTableView::mousePressEvent(event);
    else QTableView::mouseReleaseEvent(event);
  },false);
  setShowGrid(false);
  setFrameShape(QFrame::NoFrame);
  setAutoFillBackground(false);viewport()->setAutoFillBackground(false);
  viewport()->setAttribute(Qt::WA_OpaquePaintEvent);
  setMouseTracking(true);
  setAlternatingRowColors(false);
  if(files){
    setDefaultDropAction(Qt::MoveAction); setDropIndicatorShown(false);
    new FileDrop(viewport(),m_proxy,[this](QPoint point) {
      const auto index = indexAt(point);
      if(index.isValid()&&index.data(FileModel::FolderRole).toBool())return index.siblingAtColumn(0);
      if(auto *source=dynamic_cast<FileModel *>(m_proxy->sourceModel()))return m_proxy->mapFromSource(source->index(source->rowForId(static_cast<DirectoryFilter *>(m_proxy)->directory),0));
      return rootIndex();
    },this,[this](bool active){if(!active)stopAutoScroll();setState(active?DraggingState:NoState);});
  }else setDragDropMode(NoDragDrop);
  watchSorting(this);
  setHorizontalScrollMode(ScrollPerPixel);
  setVerticalScrollMode(ScrollPerPixel);
  setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
  viewport()->setProperty("hoverRow", -1);
  setProperty("hoverRow", -1);
  setProperty("inlineActionRow",-1);viewport()->setProperty("inlineActionRow",-1);
  for(int action=0;action<2;++action){
    if (local||!files) break;
    auto *command=new QAction(this);
    command->setObjectName(action==0?"inlineMoreAction":"inlineShareAction");
    command->setToolTip(UiText::text(action==0?"More actions":"Share"));
    auto *button=new ActionButton(command,action==0?"more":"share",28,viewport(),
        ActionButton::Appearance::Plain,ActionButton::Density::Compact);
    m_inlineButtons[action]=button;button->hide();
    connect(command,&QAction::triggered,this,[this,action,button]{
      if(!m_inlineIndex.isValid()||!selectionModel()->isSelected(m_inlineIndex))return;
      if(action==0)emit moreRequested(button->mapToGlobal(button->rect().center()));
      else emit shareRequested();
    });
  }
  for(auto *bar:{horizontalScrollBar(),verticalScrollBar()})
    connect(bar,&QScrollBar::valueChanged,this,[this]{positionInlineControls();});
  connect(horizontalHeader(),&QHeaderView::sectionResized,this,[this]{positionInlineControls();});
  connect(m_proxy,&QAbstractItemModel::layoutChanged,this,[this]{positionInlineControls();});
  connect(m_proxy,&QAbstractItemModel::rowsRemoved,this,[this]{positionInlineControls();});
  connect(m_proxy,&QAbstractItemModel::rowsInserted,this,[this]{positionInlineControls();});
  connect(m_proxy,&QAbstractItemModel::modelReset,this,[this]{positionInlineControls();});
  connect(m_proxy,&QAbstractItemModel::rowsRemoved,this,[this]{updateCardListLastRow();});
  connect(m_proxy,&QAbstractItemModel::rowsInserted,this,[this]{updateCardListLastRow();});
  connect(m_proxy,&QAbstractItemModel::modelReset,this,[this]{updateCardListLastRow();});
  connect(Theme::notifier(),&Theme::Notifier::scaleChanged,this,[this]{positionInlineControls();});
  connect(Theme::notifier(),&Theme::Notifier::scaleChanged,this,[this]{if(m_addButton){positionAddAction();updateGeometries();}});
  connect(selectionModel(), &QItemSelectionModel::selectionChanged, this,
          [this] {
            emit selectionCountChanged(selectionModel()->selectedRows().size());
            if (!m_inlineButtons[0]) return;
            if(m_inlineIndex.isValid()&&selectionModel()->isSelected(m_inlineIndex))positionInlineControls();
            else activateInlineControls(selectionModel()->selectedRows(FileModel::Name).value(0));
          });
  setContextMenuPolicy(Qt::CustomContextMenu);
  connect(this, &QWidget::customContextMenuRequested, this,
          [this](QPoint point) {
            auto index = indexAt(point);
            if (index.isValid() &&
                !selectionModel()->isRowSelected(index.row(), index.parent()))
              selectRow(index.row());
            emit moreRequested(viewport()->mapToGlobal(point));
          });
  SelectionBand::setFileManagerInteraction(this,files);
}
QList<int> FileTable::selectedSourceRows() const {
  QList<int> result;
  for (const auto &index : selectionModel()->selectedRows(property("fileNameColumn").toInt()))
    result.append(m_proxy->mapToSource(index).row());
  std::sort(result.begin(), result.end());
  return result;
}
FileTable::~FileTable(){
  // QWidget retires its viewport before its QObject children (including an
  // owned QAction). Retire this observer before that child destruction starts.
  disconnect(m_addActionDestroyed);
}
void FileTable::selectSourceRow(int row) {
  auto index = m_proxy->mapFromSource(m_proxy->sourceModel()->index(row, 0, m_proxy->mapToSource(rootIndex())));
  if (index.isValid()) {
    selectRow(index.row());
    setCurrentIndex(index);
  }
}
void FileTable::renameSelected() {
  auto rows = selectionModel()->selectedRows(property("fileNameColumn").toInt());
  if (rows.size() != 1)
    return;
  setCurrentIndex(rows.first());
  edit(rows.first());
}
void FileTable::startDrag(Qt::DropActions actions) { if(dragEnabled())FileDelegate::startDrag(this, actions); }
void FileTable::paintEvent(QPaintEvent *event){
  if(property("cardListPresentation").toBool()){
    // The backing store already contains the parent Surface, including its outline.
    QTableView::paintEvent(event);
    return;
  }
  QRegion uncovered=event->region();
  for(int row=qMax(0,rowAt(0));row<model()->rowCount(rootIndex());++row){
    const int top=rowViewportPosition(row),height=rowHeight(row);
    if(top>=viewport()->height())break;
    bool cellsErase=true;
    for(int column=0;column<model()->columnCount()&&cellsErase;++column)
      if(!isColumnHidden(column))cellsErase=dynamic_cast<const FileDelegate *>(itemDelegateForIndex(model()->index(row,column,rootIndex())))!=nullptr;
    if(top+height>0&&cellsErase)uncovered-=QRect(-horizontalHeader()->offset(),top,horizontalHeader()->length(),height);
  }
  if(!uncovered.isEmpty()){
    QPainter p(viewport());p.setClipRegion(uncovered);p.setRenderHint(QPainter::SmoothPixmapTransform);
    Surface::paintBackground(p,uncovered.boundingRect(),viewport());
  }
  QTableView::paintEvent(event);
}
void FileTable::scrollContentsBy(int dx,int dy){
  QTableView::scrollContentsBy(dx,dy);
  // Native viewport scrolling also translates its child widgets. Re-anchor the
  // optional floating command after that translation, using the same geometry.
  positionAddAction();
  // The field is root-anchored, so copied scroll pixels cannot be retained.
  viewport()->update();
  if(dx)horizontalHeader()->viewport()->update();
}
void FileTable::resizeEvent(QResizeEvent *event) {
  horizontalHeader()->setProperty("fittingFileColumns",true);
  QTableView::resizeEvent(event);
  fitColumns(horizontalHeader(),viewport()->width());
  positionInlineControls();
  positionAddAction();
}
void FileTable::showEvent(QShowEvent *event){QTableView::showEvent(event);positionRowCommands();}
void FileTable::setPresentation(Presentation presentation){
  const bool cardList=presentation==Presentation::CardList;
  setProperty("cardListPresentation",cardList);
  updateCardListLastRow();
  horizontalHeader()->viewport()->setAttribute(Qt::WA_OpaquePaintEvent,!cardList);
  horizontalHeader()->viewport()->setAutoFillBackground(false);
  setPalette(Theme::palette(this));viewport()->setPalette(Theme::palette(viewport()));
  setHeaderDesignHeight(horizontalHeader(),cardList?28:0);
  viewport()->setAttribute(Qt::WA_OpaquePaintEvent,!cardList);
  viewport()->update();
  horizontalHeader()->viewport()->update();
}
int FileTable::cardListBottomInset() const{return property("cardListPresentation").toBool()&&model()&&model()->rowCount(rootIndex())>0?Theme::dp(Surface::SettingsVerticalInset):0;}
QRect FileTable::rowContentRect(const QModelIndex &index,QRect cell) const{
  if(property("cardListPresentation").toBool()&&index.isValid()&&index.row()==model()->rowCount(index.parent())-1)
    cell.setHeight(qMax(0,cell.height()-cardListBottomInset()));
  return cell;
}
void FileTable::updateCardListLastRow(){
  if(!verticalHeader()||!model())return;
  const int count=model()->rowCount(rootIndex());const int base=verticalHeader()->defaultSectionSize();
  const int previous=property("cardListExtendedRow").toInt()-1;
  if(previous>=0&&previous<count)verticalHeader()->resizeSection(previous,base);
  const int last=cardListBottomInset()>0?count-1:-1;
  if(last>=0)verticalHeader()->resizeSection(last,base+cardListBottomInset());
  setProperty("cardListExtendedRow",last+1);
}
void FileTable::hideEvent(QHideEvent *event){QTableView::hideEvent(event);positionRowCommands();}
int FileTable::addActionClearance() const {return m_addButton?Theme::dp(42+12*2):0;}
void FileTable::setAddAction(QAction *action){
  disconnect(m_addActionDestroyed);
  delete m_addButton;m_addButton=nullptr;
  if(action){
    m_addButton=new ActionButton(action,"plus",0,viewport(),ActionButton::Appearance::Primary);
    m_addButton->setObjectName("tableFloatingAdd");m_addButton->setIconOnly(true);m_addButton->setGlyphScale(125);
    positionAddAction();m_addButton->show();
    m_addActionDestroyed=connect(action,&QObject::destroyed,this,[this]{setAddAction(nullptr);});
  }
  updateGeometries();
}
void FileTable::positionAddAction(){
  if(!m_addButton)return;const int side=Theme::dp(42),margin=Theme::dp(12);
  m_addButton->setFixedSize(side,side);m_addButton->move(qMax(0,viewport()->width()-side-margin),qMax(0,viewport()->height()-side-margin));m_addButton->raise();
}
void FileTable::updateGeometries(){
  if(m_updatingGeometries)return;m_updatingGeometries=true;
  const int previous=verticalScrollBar()->value();
  QTableView::updateGeometries();
  if(m_addButton){
    verticalScrollBar()->setRange(0,qMax(0,verticalHeader()->length()+addActionClearance()-viewport()->height()));
    verticalScrollBar()->setPageStep(viewport()->height());verticalScrollBar()->setValue(qMin(previous,verticalScrollBar()->maximum()));positionAddAction();
  }
  m_updatingGeometries=false;
}
void FileTable::scrollTo(const QModelIndex &index,ScrollHint hint){
  QTableView::scrollTo(index,hint);if(!m_addButton||!index.isValid())return;
  const auto cell=visualRect(index);const int bottom=viewport()->height()-addActionClearance();
  if(cell.bottom()>bottom)verticalScrollBar()->setValue(verticalScrollBar()->value()+cell.bottom()-bottom);
}
void FileTable::activateInlineControls(const QModelIndex &index){
  m_inlineIndex=QPersistentModelIndex(index.isValid()?index.siblingAtColumn(FileModel::Name):QModelIndex());
  positionInlineControls();
}
void FileTable::positionInlineControls(){
  positionRowCommands();
  if(horizontalHeader()->property("fittingFileColumns").toBool()||!m_inlineButtons[0])return;
  const QRect cell=visualRect(m_inlineIndex);
  const int row=m_inlineIndex.isValid()&&selectionModel()->isSelected(m_inlineIndex)&&cell.intersects(viewport()->rect())?m_inlineIndex.row():-1;
  if(row!=m_inlineRow){
    const int previous=m_inlineRow;m_inlineRow=row;
    setProperty("inlineActionRow",row);viewport()->setProperty("inlineActionRow",row);
    if(previous>=0)viewport()->update(visualRect(model()->index(previous,FileModel::Name)));
    viewport()->update(cell);
  }
  for(int action=0;action<2;++action){
    auto *button=m_inlineButtons[action];
    if(row>=0){
      const int zoom=property("fileZoom").isValid()?property("fileZoom").toInt():100;
      const auto slot=FileDelegate::inlineActionRect(cell,action,zoom);
      button->setGlyphScale(zoom);button->setFixedSize(slot.size());button->move(slot.topLeft());button->show();button->raise();
    }
    else button->hide();
  }
}
void FileTable::setRowCommands(int column,RowCommandFactory factory,bool preserveLabels){
  m_preserveCommandLabels=preserveLabels;
  horizontalHeader()->setProperty("fileCommandColumn",factory?QVariant(column):QVariant());
  horizontalHeader()->setProperty("fileCommandMinimumWidth",QVariant());
  m_rowCommandFactory=std::move(factory);m_rowCommandSource=m_proxy->sourceModel();m_rowCommandColumn=column;positionRowCommands();
}
void FileTable::positionRowCommands(){
  if(m_rowCommandPending||(!m_rowCommandFactory&&m_rowCommands.isEmpty()))return;
  m_rowCommandPending=true;
  QMetaObject::invokeMethod(this,[this]{m_rowCommandPending=false;applyRowCommands();},Qt::QueuedConnection);
}
void FileTable::applyRowCommands(){
  if(m_rowCommandFactory&&(!m_rowCommandSource||m_rowCommandSource!=m_proxy->sourceModel())){
    m_rowCommandFactory={};m_rowCommandSource.clear();m_preserveCommandLabels=false;
    horizontalHeader()->setProperty("fileCommandColumn",QVariant());horizontalHeader()->setProperty("fileCommandMinimumWidth",QVariant());
  }
  QList<QPersistentModelIndex> visible;
  if(isVisible()&&!window()->isMinimized()&&m_rowCommandFactory&&m_rowCommandSource&&m_rowCommandSource==m_proxy->sourceModel()&&m_rowCommandColumn>=0&&m_rowCommandColumn<model()->columnCount(rootIndex())&&!isColumnHidden(m_rowCommandColumn)){
    // Visit actual visible rows, including partial rows, without scanning a
    // large model or any hidden row range. Qt owns the viewport geometry.
    for(int y=0;y<viewport()->height();){
      const int row=rowAt(y);if(row<0)break;
      visible.append(model()->index(row,m_rowCommandColumn,rootIndex()));
      y=qMax(y+1,rowViewportPosition(row)+rowHeight(row));
    }
  }
  for(int i=m_rowCommands.size()-1;i>=0;--i)if(!m_rowCommands[i].widget||!visible.contains(m_rowCommands[i].index)){
    auto item=m_rowCommands.takeAt(i);
    if(item.widget){
      item.widget->hide();
      auto *trigger=ActionButton::currentTrigger();
      if(trigger&&(trigger==item.widget||item.widget->isAncestorOf(trigger)))item.widget->deleteLater();else delete item.widget.data();
    }
  }
  for(const auto &index:visible){
    QWidget *widget=nullptr;
    for(const auto &entry:m_rowCommands)if(entry.index==index){widget=entry.widget;break;}
    if(!widget){
      widget=m_rowCommandFactory(index,viewport());if(!widget)continue;
      if(m_preserveCommandLabels)if(auto *flow=dynamic_cast<WrapLayout *>(widget->layout()))flow->setKeepLabelsVisible(true);
      if(widget->layout()){
        widget->layout()->setAlignment((widget->layout()->alignment()&Qt::AlignHorizontal_Mask)|Qt::AlignVCenter);
        const int zoom=property("fileZoom").isValid()?property("fileZoom").toInt():100;
        const int inset=FileDelegate::rowArtworkInset(QModelIndex(index).siblingAtColumn(0),zoom);
        widget->layout()->setContentsMargins(inset,0,inset,0);
      }
      widget->setProperty("fileCellCommands",true);widget->setAutoFillBackground(false);
      if(m_preserveCommandLabels)for(auto *button:widget->findChildren<QAbstractButton *>())
        if(auto *action=dynamic_cast<ActionButton *>(button))action->setPresentationChanged([owner=QPointer<FileTable>(this)]{if(owner)owner->positionRowCommands();});
      widget->setMinimumSize(0,0);if(widget->layout())widget->layout()->setSizeConstraint(QLayout::SetNoConstraint);
      m_rowCommands.append({index,widget});
    }
  }
  for(const auto &entry:m_rowCommands)if(entry.widget&&entry.widget->layout()){
    const int zoom=property("fileZoom").isValid()?property("fileZoom").toInt():100;
    const int inset=FileDelegate::rowArtworkInset(QModelIndex(entry.index).siblingAtColumn(0),zoom);
    entry.widget->layout()->setContentsMargins(inset,0,inset,0);
  }
  if(m_rowCommandFactory&&!visible.isEmpty()){
    int minimum=0;for(const auto &entry:m_rowCommands)if(entry.widget){
      const auto *flow=dynamic_cast<WrapLayout *>(entry.widget->layout());
      minimum=qMax(minimum,flow?flow->maximumCommandWidth():entry.widget->sizeHint().width());
    }
    if(horizontalHeader()->property("fileCommandMinimumWidth").toInt()!=minimum){
      horizontalHeader()->setProperty("fileCommandMinimumWidth",minimum);
      fitColumns(horizontalHeader(),viewport()->width());
    }
  }
  for(const auto &entry:m_rowCommands)if(entry.widget){
    const auto cell=rowContentRect(entry.index,visualRect(entry.index));const int height=qMin(cell.height(),entry.widget->sizeHint().height());
    const QRect geometry(cell.left(),cell.top()+(cell.height()-height)/2,cell.width(),height);
    entry.widget->setMaximumSize(cell.width(),height);entry.widget->setGeometry(geometry);if(entry.widget->layout())entry.widget->layout()->activate();entry.widget->show();
  }
}
void FileTable::mouseMoveEvent(QMouseEvent *event) {
  const auto index=indexAt(event->position().toPoint());
  const int row=index.row();
  if(index.isValid()&&selectionModel()->isSelected(index))activateInlineControls(index);
  setHoveredRow(row);
  QTableView::mouseMoveEvent(event);
}
void FileTable::leaveEvent(QEvent *event) {
  setHoveredRow(-1);
  QTableView::leaveEvent(event);
}
bool FileTable::viewportEvent(QEvent *event) {
  if(event->type()==QEvent::Leave){
    setHoveredRow(-1);
  }
  return QTableView::viewportEvent(event);
}
void FileTable::setHoveredRow(int row){
  const int previous=property("hoverRow").toInt();if(previous==row)return;
  setProperty("hoverRow",row);viewport()->setProperty("hoverRow",row);
  QRegion dirty;
  for(int value:{previous,row})if(value>=0&&value<model()->rowCount())
    dirty+=QRect(0,rowViewportPosition(value),viewport()->width(),rowHeight(value));
  if(!dirty.isEmpty())viewport()->update(dirty);
}
