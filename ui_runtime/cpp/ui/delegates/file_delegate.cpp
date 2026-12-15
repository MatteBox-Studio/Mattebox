#include "file_delegate.h"
#include "../controls/status_badge.h"
#include "../controls/file_viewport_fade.h"
#include <QElapsedTimer>
#include <QDebug>
#include "../controls/item_attention.h"
#include "../controls/popup_surface.h"
#include "../controls/scroll_style.h"
#include "../models/file_model.h"
#include "../models/local_files.h"
#include "../models/system_file_icons.h"
#include "runtime/file_archive.h"
#include <QAbstractProxyModel>
#include "../theme/icons.h"
#include "../theme/theme.h"
#include "../theme/pixel_paint.h"
#include "../controls/surface.h"
#include "../controls/file_tiles.h"
#include "../controls/file_tree.h"
#include "../controls/file_table.h"
#include "../controls/task_progress.h"
#include "../controls/text_input.h"
#include "../controls/option_select.h"
#include "../controls/wrapped_text_input.h"
#include <QTextLayout>
#include <QTextCursor>
#include <QDrag>
#include <QApplication>
#include <QMouseEvent>
#include <QPointer>
#include <memory>
#include <QMimeData>
#include <QAbstractItemView>
#include <QTreeView>
#include <QTableView>
#include <QHeaderView>
#include <QScrollBar>
#include <QListView>
#include <QPainter>
#include <QPainterPath>
#include <QMargins>
#include <QLocale>

bool FileDelegate::eventFilter(QObject *object,QEvent *event){
  auto *view=qobject_cast<QAbstractItemView *>(parent());
  if(view&&(object==view||object==view->viewport()||object==view->window())){
    if((event->type()==QEvent::Hide||event->type()==QEvent::Destroy)&&m_iconOwner){
      m_preparingHiddenArtwork=false;m_iconOwner->setVisibleWanted(view,{});
    }
    else if(event->type()==QEvent::Paint)watchArtworkModel();
    else if(event->type()==QEvent::Show||event->type()==QEvent::Resize||event->type()==QEvent::WindowStateChange){
      if(event->type()==QEvent::Show||view->window()->isMinimized())m_preparingHiddenArtwork=false;
      scheduleVisibleArtwork();
    }
    return false;
  }
  if(PopupSurface::consumeCompositionKey(qobject_cast<QWidget *>(object),event))return true;
  return QStyledItemDelegate::eventFilter(object,event);
}
FileDelegate::FileDelegate(QObject *parent):QStyledItemDelegate(parent){
  if(auto *view=qobject_cast<QAbstractItemView *>(parent)){
    m_iconOwner=SystemFileIcons::instance();
    view->installEventFilter(this);view->viewport()->installEventFilter(this);view->window()->installEventFilter(this);
    for(auto *bar:{view->verticalScrollBar(),view->horizontalScrollBar()}){
      connect(bar,&QScrollBar::valueChanged,this,[this]{scheduleVisibleArtwork();});
      connect(bar,&QScrollBar::rangeChanged,this,[this]{scheduleVisibleArtwork();});
    }
    if(auto *tree=qobject_cast<QTreeView *>(view)){
      connect(tree,&QTreeView::expanded,this,[this]{scheduleVisibleArtwork();});
      connect(tree,&QTreeView::collapsed,this,[this]{scheduleVisibleArtwork();});
    }
    watchArtworkModel();
    connect(view,&QObject::destroyed,m_iconOwner,[icons=m_iconOwner,view]{if(icons)icons->setVisibleWanted(view,{});});
    connect(m_iconOwner,&SystemFileIcons::changed,view->viewport(),[view,delegate=QPointer<FileDelegate>(this)]{
    if(!delegate||(!view->isVisible()&&!delegate->m_preparingHiddenArtwork)||view->window()->isMinimized())return;
    if(delegate)delegate->scheduleVisibleArtwork();
    if(!view->isVisible())return;
    view->viewport()->update();
    FileViewportFade::invalidateHeader(view);
    });
  }
}

void FileDelegate::watchArtworkModel(){
  auto *view=qobject_cast<QAbstractItemView *>(parent());if(!view)return;
  const auto root=view->rootIndex();const int zoom=view->property("fileZoom").toInt();const auto dpr=view->viewport()->devicePixelRatioF();
  if(m_artworkModel==view->model()){
    if(m_artworkRoot!=root||m_artworkZoom!=zoom||m_artworkDpr!=dpr){m_artworkRoot=root;m_artworkZoom=zoom;m_artworkDpr=dpr;scheduleVisibleArtwork();}
    return;
  }
  for(const auto &connection:m_artworkModelConnections)disconnect(connection);m_artworkModelConnections.clear();m_artworkModel=view->model();
  m_artworkRoot=root;m_artworkZoom=zoom;m_artworkDpr=dpr;
  if(m_artworkModel){auto *model=m_artworkModel.data();
    m_artworkModelConnections.append(connect(model,&QAbstractItemModel::modelReset,this,[this]{scheduleVisibleArtwork();}));
    m_artworkModelConnections.append(connect(model,&QAbstractItemModel::layoutChanged,this,[this]{scheduleVisibleArtwork();}));
    m_artworkModelConnections.append(connect(model,&QAbstractItemModel::rowsInserted,this,[this]{scheduleVisibleArtwork();}));
    m_artworkModelConnections.append(connect(model,&QAbstractItemModel::rowsRemoved,this,[this]{scheduleVisibleArtwork();}));
    m_artworkModelConnections.append(connect(model,&QAbstractItemModel::rowsMoved,this,[this]{scheduleVisibleArtwork();}));
    m_artworkModelConnections.append(connect(model,&QAbstractItemModel::dataChanged,this,[this](const QModelIndex &,const QModelIndex &,const QList<int> &roles){
      if(roles.isEmpty()||roles.contains(FileModel::PathRole)||roles.contains(FileModel::IdentityRole)||roles.contains(FileModel::FolderRole)||roles.contains(FileModel::ModifiedTimeRole))scheduleVisibleArtwork();}));
  }
  scheduleVisibleArtwork();
}

void FileDelegate::scheduleVisibleArtwork(){
  if(m_visibleArtworkQueued)return;m_visibleArtworkQueued=true;
  QMetaObject::invokeMethod(this,[this]{if(!m_visibleArtworkQueued)return;m_visibleArtworkQueued=false;updateVisibleArtwork(m_preparingHiddenArtwork);},Qt::QueuedConnection);
}
void FileDelegate::prepareVisibleArtwork(){
  if(auto *view=qobject_cast<QAbstractItemView *>(parent()))m_preparingHiddenArtwork=!view->isVisible()&&!view->window()->isMinimized();
  watchArtworkModel();m_visibleArtworkQueued=false;updateVisibleArtwork(true);
}
void FileDelegate::updateVisibleArtwork(bool prepareHidden){
  auto *view=qobject_cast<QAbstractItemView *>(parent());if(!view)return;
  if(!m_iconOwner)return;
  if((!prepareHidden&&!view->isVisible())||view->window()->isMinimized()||!view->model()||view->viewport()->rect().isEmpty()){
    m_iconOwner->setVisibleWanted(view,{});return;
  }
  ++m_visibleArtworkScanCount;
  QModelIndexList indexes;const auto area=view->viewport()->rect();
  if(auto *tiles=qobject_cast<FileTiles *>(view))indexes=tiles->visibleIndexes(area);
  else if(auto *tree=qobject_cast<QTreeView *>(view)){
    const int column=tree->treePosition();const int x=qBound(0,tree->header()->sectionViewportPosition(column)+qMax(1,tree->header()->sectionSize(column)/2),area.right());
    QModelIndex index;for(int y=area.top();y<=area.bottom()&&!index.isValid();++y)index=tree->indexAt(QPoint(x,y));
    for(;index.isValid();index=tree->indexBelow(index)){const auto rect=tree->visualRect(index);if(rect.top()>area.bottom())break;if(rect.intersects(area))indexes.append(index);}
  }else if(auto *table=qobject_cast<QTableView *>(view)){
    int row=-1;for(int y=area.top();y<=area.bottom()&&row<0;++y)row=table->rowAt(y);
    const int column=view->property("fileNameColumn").isValid()?view->property("fileNameColumn").toInt():FileModel::Name;
    for(;row>=0&&row<table->model()->rowCount(table->rootIndex());++row){const int top=table->rowViewportPosition(row),height=table->rowHeight(row);
      if(top>area.bottom())break;if(top+height>area.top())indexes.append(table->model()->index(row,column,table->rootIndex()));}
  }
  const bool tiles=qobject_cast<FileTiles *>(view);const auto kind=view->property("fileViewKind").toString();
  const int zoom=view->property("fileZoom").isValid()?view->property("fileZoom").toInt():100;
  const int logical=tiles?tileMetrics(zoom).artwork:Theme::dp((kind=="details"?36:22)*zoom/100.);
  const int side=qCeil(logical*view->viewport()->devicePixelRatioF());QVariantList wanted;
  for(const auto &index:indexes){auto path=index.data(FileModel::PathRole).toString();if(path.isEmpty())continue;
    wanted.append(QVariantMap{{"path",path},{"folder",index.data(FileModel::FolderRole).toBool()},
      {"side",side},{"modified",index.data(FileModel::ModifiedTimeRole).toDateTime().toMSecsSinceEpoch()}});}
  m_iconOwner->setVisibleWanted(view,wanted);
}

namespace {
constexpr int actionSide=28,actionGap=4,actionRight=8;
bool separateSelectionSlot(const QModelIndex &index,const QString &purpose){
  const auto visible=index.data(FileModel::SelectionIndicatorVisibleRole);
  return (visible.isValid()&&!visible.toBool())||
      (purpose=="details"&&index.model()->headerData(0,Qt::Horizontal,FileModel::ColumnKindRole).toInt()==FileModel::Selection);
}
int layoutTileText(QTextLayout &layout,int width){
  QTextOption wrap;wrap.setWrapMode(QTextOption::WrapAnywhere);wrap.setAlignment(Qt::AlignHCenter);layout.setTextOption(wrap);
  layout.beginLayout();qreal height=0;
  for(int count=0;count<2;++count){auto line=layout.createLine();if(!line.isValid())break;
    line.setLineWidth(qMax(1,width));line.setPosition({0,height});height+=line.height();}
  layout.endLayout();return qCeil(height);
}
QMargins textInsets(int column,bool reserveActions){
  int left=Theme::dp(10),right=Theme::dp(12);
  if(column==FileModel::Name){
    left=Theme::tableNameTextInset();
    if(reserveActions)right=Theme::dp(actionSide)*2+Theme::dp(actionGap)+Theme::dp(actionRight)+Theme::dp(Theme::iconTextSpacing);
  }else if(column==FileModel::Sharing)left=Theme::dp(35);
  return {left,0,right,0};
}
struct CellLayout { QRectF artwork; QRect text; };
bool treeDisclosure(const QAbstractItemView *view,const QModelIndex &index){
  const auto *tree=qobject_cast<const QTreeView *>(view);const auto row=index.siblingAtColumn(0);
  return tree&&(tree->isExpanded(row)||index.model()->hasChildren(row));
}
QRect tileNameTextRect(const QRect &body,const FileDelegate::TileMetrics &metrics){
  return body.adjusted(metrics.padding,metrics.padding+metrics.artwork+metrics.gap,-metrics.padding,-metrics.padding);
}
CellLayout cellLayout(const QRect &body,const QString &purpose,int column,bool separateCheck,bool commands,bool selected,int zoom){
  const int side=Theme::dp((purpose=="details"?36:22)*zoom/100.);
  const QRectF artwork=column==FileModel::Sharing?
      QRectF(body.left()+Theme::dp(10*zoom/100.),body.center().y()-Theme::dp(11*zoom/100.),Theme::dp(22*zoom/100.),Theme::dp(22*zoom/100.)):
      QRectF(body.left()+Theme::dp((purpose=="tree"?22:separateCheck?6:34)*zoom/100.),body.center().y()-side/2.,side,side);
  const auto insets=textInsets(column,commands&&selected);
  const int leading=column==FileModel::Name?(separateCheck?qRound(insets.left()*zoom/100.):side+Theme::dp((purpose=="tree"?28:42)*zoom/100.)):column==FileModel::Sharing?Theme::dp(35*zoom/100.):Theme::dp(10*zoom/100.);
  const int trailing=commands&&column==FileModel::Name&&selected?qRound(insets.right()*zoom/100.):Theme::dp(6);
  return {artwork,body.adjusted(leading,0,-trailing,0)};
}
}

int FileDelegate::rowArtworkInset(const QModelIndex &index,int zoom){
  const bool separate=index.model()&&index.model()->headerData(0,Qt::Horizontal,FileModel::ColumnKindRole).toInt()==FileModel::Selection;
  const auto layout=cellLayout(QRect(0,0,1000,100),"details",FileModel::Name,separate,false,false,zoom);
  const auto scale=index.data(FileModel::ArtworkScaleRole);
  const qreal factor=scale.isValid()?qBound(25,scale.toInt(),100)/100.:1.;
  return qCeil(layout.artwork.left()+layout.artwork.width()*(1.-factor)/2.);
}

QWidget *FileDelegate::createEditor(QWidget *parent, const QStyleOptionViewItem &, const QModelIndex &index) const {
  const auto choices=index.data(EditorOptionsRole).toStringList();
  if(!choices.isEmpty()){
    auto *editor=new OptionSelect(parent);editor->setObjectName("tableCellChoice");editor->addItems(choices);
    editor->setOnInteractiveRow(true);
    m_cellEditor=editor;m_cellEditorIndex=index;
    auto *self=const_cast<FileDelegate *>(this);
    connect(editor,&QComboBox::activated,self,[self,editor]{emit self->commitData(editor);emit self->closeEditor(editor);});
    return editor;
  }
  auto *view=qobject_cast<QAbstractItemView *>(parent->parentWidget());
  if(view&&view->property("fileViewKind").toString()=="tiles"){
    auto *editor=new WrappedTextInput(parent);auto *self=const_cast<FileDelegate *>(this);
    connect(editor,&WrappedTextInput::accepted,self,[self,editor]{emit self->commitData(editor);emit self->closeEditor(editor);});
    connect(editor,&WrappedTextInput::cancelled,self,[self,editor]{emit self->closeEditor(editor,QAbstractItemDelegate::RevertModelCache);});
    return editor;
  }
  auto *editor=new TextInput(parent);
  if(index.data(EditorMaxLengthRole).isValid())editor->setMaxLength(index.data(EditorMaxLengthRole).toInt());
  editor->setPlaceholderText(index.data(EditorPlaceholderRole).toString());
  editor->setConsumeSubmitKeys();
  if(index.data(EditorLiveCommitRole).toBool()){
    auto *self=const_cast<FileDelegate *>(this);
    connect(editor,&QLineEdit::textEdited,self,[self,editor]{emit self->commitData(editor);});
  }
  return editor;
}
bool FileDelegate::editorEvent(QEvent *event,QAbstractItemModel *model,const QStyleOptionViewItem &option,const QModelIndex &index){
  if(event->type()==QEvent::MouseButtonRelease&&!index.data(EditorOptionsRole).toStringList().isEmpty()
      &&index.flags().testFlag(Qt::ItemIsEditable)&&static_cast<QMouseEvent *>(event)->button()==Qt::LeftButton){
    if(auto *view=qobject_cast<QAbstractItemView *>(const_cast<QWidget *>(option.widget))){
      view->setCurrentIndex(index);view->edit(index);
      if(m_cellEditorIndex==index)if(auto *choice=dynamic_cast<OptionSelect *>(m_cellEditor.data()))choice->showPopup();
      return true;
    }
  }
  return QStyledItemDelegate::editorEvent(event,model,option,index);
}
QFont FileDelegate::rowFont(int zoom){return Theme::font(Theme::bodyFontPixels()*zoom/100.,QFont::Normal);}
QString FileDelegate::volumeCaption(qint64 available,qint64 total){
  return QString::fromUtf16(u"%1 \u53ef\u7528\uff0c\u5171 %2").arg(QLocale().formattedDataSize(available),QLocale().formattedDataSize(total));
}
void FileDelegate::paintVolume(QPainter &p,const QRect &text,qint64 available,qint64 total,int zoom,bool emphasized){
  if(total<=0)return;p.save();p.setFont(Theme::font(Theme::bodyFontPixels()*zoom/100.,QFont::Normal));p.setPen(Theme::text);
  const int gap=Theme::dp(1),line=p.fontMetrics().height();
  const QRectF rail(text.left(),text.center().y()-line/2.-gap,text.width(),Theme::dp(Theme::taskProgressTrackHeight));
  TaskProgress::paint(p,rail,total-available,total,double(available)/total<=.10,emphasized);
  const auto caption=volumeCaption(available,total);const QRect label(text.left(),qRound(rail.bottom())+gap,text.width(),line);
  p.drawText(label,Qt::AlignLeft|Qt::AlignVCenter,p.fontMetrics().elidedText(caption,Qt::ElideRight,label.width()));p.restore();
}
int FileDelegate::volumeCaptionWidth(int zoom){
  constexpr qint64 example=1073731086582;
  return QFontMetrics(Theme::font(Theme::bodyFontPixels()*zoom/100.,QFont::Normal)).horizontalAdvance(volumeCaption(example,example))+Theme::dp(16);
}
bool FileDelegate::isHovered(const QAbstractItemView *view,const QModelIndex &index,bool nativeHovered){
  if(!view)return nativeHovered;
  if(!PopupSurface::acceptsPointer(view->viewport(),PopupSurface::pointerPosition()))return false;
  const auto id=index.data(FileModel::IdentityRole).toString();
  if(!id.isEmpty()&&view->property("projectedHoverFileIdentity").toString()==id)return true;
  const auto pointer=view->property("filePointerIndex");
  if(pointer.isValid())return pointer.value<QPersistentModelIndex>()==index.siblingAtColumn(0);
  if(view->property("fileViewKind")=="tree")return !id.isEmpty()&&view->property("hoverFileIdentity").toString()==id;
  return view->property("hoverRow").isValid()?view->property("hoverRow").toInt()==index.row():nativeHovered;
}
void FileDelegate::setEditorData(QWidget *editor,const QModelIndex &index)const{
  if(auto *choice=dynamic_cast<OptionSelect *>(editor)){choice->setCurrentText(index.data(Qt::EditRole).toString());return;}
  if(auto *text=qobject_cast<QLineEdit *>(editor);text&&index.data(EditorMaxLengthRole).isValid()
      &&text->hasFocus()&&text->property("fileOriginalEditText").isValid()
      &&text->text()!=text->property("fileOriginalEditText").toString())return;
  const auto value=index.data(Qt::EditRole).toString();
  const auto dot=value.lastIndexOf(QLatin1Char('.'));
  const int length=!index.data(FileModel::FolderRole).toBool()&&dot>0&&dot<value.size()-1?int(dot):int(value.size());
  if(auto *text=qobject_cast<WrappedTextInput *>(editor)){
    text->setPlainText(value);text->setProperty("fileOriginalEditText",value);
    auto cursor=text->textCursor();cursor.setPosition(0);cursor.setPosition(length,QTextCursor::KeepAnchor);text->setTextCursor(cursor);return;
  }
  QStyledItemDelegate::setEditorData(editor,index);
  if(auto *text=qobject_cast<QLineEdit *>(editor)){text->setProperty("fileOriginalEditText",text->text());text->setProperty("fileInitialSelection",length);text->setSelection(0,length);}
}
void FileDelegate::setModelData(QWidget *editor,QAbstractItemModel *model,const QModelIndex &index)const{
  if(auto *choice=dynamic_cast<OptionSelect *>(editor)){model->setData(index,choice->currentText(),Qt::EditRole);return;}
  if(auto *text=qobject_cast<WrappedTextInput *>(editor)){
    const auto value=text->toPlainText();
    if(value!=text->property("fileOriginalEditText").toString())model->setData(index,value,Qt::EditRole);
    return;
  }
  if(auto *text=qobject_cast<QLineEdit *>(editor);text&&text->property("fileOriginalEditText").isValid()
      &&text->text()==text->property("fileOriginalEditText").toString())return;
  QStyledItemDelegate::setModelData(editor,model,index);
}
QRect FileDelegate::nameTextRect(const QAbstractItemView *view,const QModelIndex &index){
  const auto purpose=view->property("fileViewKind").toString();const int zoom=view->property("fileZoom").isValid()?view->property("fileZoom").toInt():100;
  if(purpose=="tiles"){
    const auto body=itemContentRect(view,index);const auto metrics=tileMetrics(zoom);
    return tileNameTextRect(body,metrics);
  }
  const bool separate=separateSelectionSlot(index,purpose);
  return cellLayout(view->visualRect(index),purpose.isEmpty()?"details":purpose,FileModel::Name,separate,
      view->property("fileInlineActions").toBool(),view->selectionModel()->isSelected(index),zoom).text;
}
void FileDelegate::updateEditorGeometry(QWidget *editor,const QStyleOptionViewItem &option,const QModelIndex &index)const{
  if(editor->property("fileCellCommands").toBool()){
    editor->setMinimumSize(0,0);editor->setMaximumSize(option.rect.size());editor->setGeometry(option.rect);return;
  }
  auto *view=qobject_cast<const QAbstractItemView *>(option.widget);
  if(!view)view=qobject_cast<const QAbstractItemView *>(editor->parentWidget()->parentWidget());
  if(!view){QStyledItemDelegate::updateEditorGeometry(editor,option,index);return;}
  if(view->property("fileViewKind").toString().isEmpty()){
    editor->setMinimumSize(0,0);editor->setGeometry(option.rect.adjusted(Theme::dp(2),0,-Theme::dp(2),0).intersected(view->viewport()->rect()));return;
  }
  if(index.data(EditorOptionsRole).isValid()||index.data(EditorMaxLengthRole).isValid()){
    const int vertical=index.data(EditorOptionsRole).toStringList().isEmpty()?0:Theme::dp(2);
    editor->setMinimumSize(0,0);editor->setGeometry(option.rect.adjusted(Theme::dp(2),vertical,-Theme::dp(2),-vertical).intersected(view->viewport()->rect()));return;
  }
  auto area=nameTextRect(view,index);const bool tiles=view->property("fileViewKind").toString()=="tiles";
  editor->setFont(tiles?tileMetrics(view->property("fileZoom").toInt()).font:rowFont(view->property("fileZoom").isValid()?view->property("fileZoom").toInt():100));
  if(auto *wrapped=qobject_cast<WrappedTextInput *>(editor)){
    area.setBottom(view->viewport()->rect().bottom());wrapped->setEditBounds(area);return;
  }
  const auto *input=qobject_cast<QLineEdit *>(editor);
  const auto margins=input?input->textMargins():QMargins();
  const int height=qMax(editor->sizeHint().height(),editor->fontMetrics().height()+margins.top()+margins.bottom());
  editor->setMinimumHeight(0);
  if(tiles)area.setHeight(height);
  else area=QStyle::alignedRect(view->layoutDirection(),Qt::AlignVCenter|Qt::AlignLeft,QSize(area.width(),height),area);
  editor->setGeometry(area);
}
QString FileDelegate::displayName(const QAbstractItemView *view,const QModelIndex &index){
  auto name=index.data().toString();
  const auto *tree=qobject_cast<const QTreeView *>(view);
  if(!tree||!index.data(FileModel::FolderRole).toBool()||!tree->isExpanded(index.siblingAtColumn(0)))return name;
  auto source=index.siblingAtColumn(0);
  while(auto *proxy=qobject_cast<const QAbstractProxyModel *>(source.model()))source=proxy->mapToSource(source);
  if(auto *local=qobject_cast<const LocalFiles *>(source.model());local&&!local->isDirectoryLoaded(source.data(FileModel::IdentityRole).toString()))return name;
  if(source.isValid()&&source.model()->rowCount(source)==0)name+=QString::fromUtf16(u"\uff08\u7a7a\uff09");
  return name;
}
FileDelegate::NameSlots FileDelegate::nameSlots(const QAbstractItemView *view,const QModelIndex &index){
  NameSlots result;result.text=nameTextRect(view,index);
  if(!view||!index.isValid()||view->property("fileViewKind")=="tiles")return result;
  const int zoom=view->property("fileZoom").isValid()?view->property("fileZoom").toInt():100;
  const int side=Theme::dp(28*zoom/100.),gap=Theme::dp(4),starSide=Theme::dp(16*zoom/100.);
  const auto identity=index.data(FileModel::IdentityRole).toString();
  const bool commands=!identity.isEmpty()&&view->property("fileRowActionIdentity").toString()==identity;
  const auto obstruction=view->property("fileRowPreviewObstruction").toRect();
  if(commands&&obstruction.intersects(result.text)){
    if(obstruction.left()<=result.text.left())return result;
    result.text.setRight(qMin(result.text.right(),obstruction.left()-1));
  }
  const bool open=commands&&view->property("fileRowOpenAction").toBool();
  const bool extract=commands&&view->property("fileRowExtractAction").toBool()
      &&!index.data(FileModel::FolderRole).toBool()&&FileArchive::readableName(identity);
  const bool folder=index.data(FileModel::FolderRole).toBool();
  const bool expand=commands&&((folder&&qobject_cast<const QTreeView *>(view))||(!folder&&view->property("fileRowPreviewAction").toBool()));
  const bool star=index.data(FileModel::StarredRole).toBool();
  const int count=int(open)+int(extract)+int(expand)+int(star);
  const int budget=(int(open)+int(extract)+int(expand))*side+int(star)*starSide+count*gap;
  if(count==0)return result;
  if(result.text.width()<budget+Theme::dp(12))return result;
  result.text.setWidth(result.text.width()-budget);
  int x=result.text.right()+1+gap;
  const auto slot=[&](int width){const QRect value(x,result.text.top()+(result.text.height()-width)/2,width,width);x+=width+gap;return value;};
  if(extract)result.extract=slot(side);
  if(expand)result.expand=slot(side);
  if(open)result.open=slot(side);
  if(star)result.star=slot(starSide);
  return result;
}
namespace {
void executeFileDrag(QAbstractItemView *view,QMimeData *data,const QPixmap &preview,Qt::DropActions actions,Qt::DropAction preferred){
  QPointer<QDrag> drag=FileDragSource::createNativeDrag(view,data,preview,{Theme::dp(16),Theme::dp(16)});
  FileDragSource::executeNativeDrag(drag,actions,preferred);
}
}
void FileDelegate::startDrag(QAbstractItemView *view, Qt::DropActions actions) {
  const auto buttons=QApplication::mouseButtons();
  if(!buttons.testFlag(Qt::LeftButton)||buttons.testFlag(Qt::MiddleButton))return;
  const auto indexes = view->selectionModel()->selectedIndexes(); if (indexes.isEmpty()) return;
  auto *source=view->model();while(auto *proxy=qobject_cast<QAbstractProxyModel *>(source))source=proxy->sourceModel();
  if(auto *provider=dynamic_cast<FileDragSource *>(source)){
    QStringList identities;for(const auto &index:view->selectionModel()->selectedRows(0))identities.append(index.data(FileModel::IdentityRole).toString());
    const QPointer<QAbstractItemView> owner=view;const auto preview=dragPreview(view);
    provider->prepareDragData(identities,[owner,identities,preview,actions](QMimeData *data){
      std::unique_ptr<QMimeData> payload(data);if(!owner||!data||!QApplication::mouseButtons().testFlag(Qt::LeftButton))return;
      QStringList current;for(const auto &index:owner->selectionModel()->selectedRows(0))current.append(index.data(FileModel::IdentityRole).toString());
      if(current!=identities)return;
      executeFileDrag(owner,payload.release(),preview,actions&Qt::CopyAction,Qt::CopyAction);
    });return;
  }
  auto *data = view->model()->mimeData(indexes); if (!data) return;
#ifdef Q_OS_WIN
  // Native OLE targets can negotiate a link effect independently of our own
  // copy/move receivers. Preserve the existing preferred action and leave
  // promised archive exports on their copy-only path above.
  if(data->hasUrls())actions|=Qt::LinkAction;
#endif
  executeFileDrag(view,data,dragPreview(view),actions,Qt::MoveAction);
}
QPixmap FileDelegate::dragPreview(QAbstractItemView *view) {
  const int nameColumn = view->property("fileNameColumn").isValid() ? view->property("fileNameColumn").toInt() : FileModel::Name;
  const auto rows = view->selectionModel()->selectedRows(nameColumn); const int count = qMin(6, int(rows.size()));
  QStringList labels;QList<bool> folders;for(int row=0;row<count;++row){labels.append(rows[row].data().toString());folders.append(rows[row].data(FileModel::FolderRole).toBool());}
  return dragPreview(labels,folders);
}
QPixmap FileDelegate::dragPreview(const QStringList &labels,const QList<bool> &folders){
  const int count=qMin(6,int(labels.size()));
  const auto size=dragPreviewSize(count);const int height=Theme::dp(36),width=size.width();
  QPixmap preview(size); preview.fill(Qt::transparent);
  QPainter painter(&preview);
  for (int row = 0; row < count; ++row) {
    PixelPaint::menuRow(painter, QRectF(0, row * height, width, height), true, false);
    Icons::file(painter, QRectF(Theme::dp(8), row * height + Theme::dp(5), Theme::dp(26), Theme::dp(26)), folders.value(row));
    painter.setFont(Theme::font(Theme::bodyFontPixels())); painter.setPen(Theme::text);
    painter.drawText(QRect(Theme::dp(42),row * height,width - Theme::dp(50),height), Qt::AlignVCenter,
        painter.fontMetrics().elidedText(labels[row], Qt::ElideRight, width - Theme::dp(50)));
  }
  painter.end(); return preview;
}
QSize FileDelegate::dragPreviewSize(int count){return {Theme::dp(300),Theme::dp(36)*qBound(1,count,6)};}
FileDelegate::TileMetrics FileDelegate::tileMetrics(int zoom){
  const int bounded=qBound(TileMinimumZoom,zoom,TileMaximumZoom);
  const qreal t=(qMin(bounded,200)-TileMinimumZoom)/140.;
  TileMetrics result;result.artwork=Theme::dp(40+56*t+qMax(0,bounded-200)*.48);result.padding=Theme::dp(8);
  result.gap=Theme::dp(4);result.check=Theme::dp(16+4*t);result.font=Theme::fontF(Theme::auxiliaryFontPixels()+3*t);
  result.fontHeight=QFontMetrics(result.font).height();
  result.item={result.artwork+2*result.padding+Theme::dp(6),result.artwork+2*result.padding+result.gap+2*result.fontHeight+Theme::dp(6)};
  const qreal spatial=qreal(bounded-TileMinimumZoom)/(TileMaximumZoom-TileMinimumZoom);
  result.grid=result.item+QSize(Theme::dp(4+6*t),Theme::dp(4+12*spatial));return result;
}
thread_local const FileDelegate::TilePaintScope *FileDelegate::TilePaintScope::s_active=nullptr;
FileDelegate::TilePaintScope::TilePaintScope(const QAbstractItemView *view,int zoom):m_view(view),m_zoom(zoom),m_metrics(tileMetrics(zoom)),m_previous(s_active){s_active=this;}
FileDelegate::TilePaintScope::~TilePaintScope(){
  s_active=m_previous;
  if(m_setupNs)qInfo()<<"tile-delegate-ns"<<m_setupNs<<m_artworkNs<<m_textNs<<m_finishNs<<m_artworkLookupNs;
}
FileDelegate::TileMetrics FileDelegate::tileMetricsForView(const QAbstractItemView *view,int zoom){
  const auto *scope=TilePaintScope::s_active;return scope&&scope->m_view==view&&scope->m_zoom==zoom?scope->m_metrics:tileMetrics(zoom);
}
int FileDelegate::tileLabelHeight(const QString &name,int zoom){
  const auto metrics=tileMetrics(zoom);QTextLayout text(name,metrics.font);
  return qMin(layoutTileText(text,metrics.artwork),2*metrics.fontHeight);
}
QSize FileDelegate::tileCellSize(const QString &name,int zoom){return tileCellSizeForHeight(tileLabelHeight(name,zoom),zoom);}
QSize FileDelegate::tileCellSizeForHeight(int textHeight,int zoom){
  const auto metrics=tileMetrics(zoom);textHeight=qBound(metrics.fontHeight,textHeight,2*metrics.fontHeight);
  const int bodyHeight=metrics.artwork+2*metrics.padding+metrics.gap+textHeight;
  const int free=qMax(Theme::dp(6),qRound((metrics.grid.height()-bodyHeight)/2.));
  return {metrics.grid.width(),bodyHeight+free};
}
QRect FileDelegate::tileContentRect(const QRect &cell) { return cell.adjusted(Theme::dp(3), Theme::dp(3), -Theme::dp(3), -Theme::dp(3)); }
namespace {
QRect tileBody(const QRect &cell,const QModelIndex &index,const FileDelegate::TileMetrics &metrics,const FileTiles *tiles,int zoom){
  auto body=FileDelegate::tileContentRect(cell);
  const int excess=qMax(0,body.width()-(metrics.item.width()-Theme::dp(6)));
  body.adjust(excess/2,0,-(excess-excess/2),0);
  const int lines=tiles?tiles->labelHeight(index):FileDelegate::tileLabelHeight(index.data().toString(),zoom);
  body.setHeight(qMin(body.height(),metrics.artwork+2*metrics.padding+metrics.gap+qMin(lines,2*metrics.fontHeight)));
  return body;
}
}
QRect FileDelegate::itemContentRect(const QAbstractItemView *view,const QModelIndex &index) {
  const int zoom=view->property("fileZoom").toInt();
  return tileBody(view->visualRect(index),index,tileMetricsForView(view,zoom),qobject_cast<const FileTiles *>(view),zoom);
}
bool FileDelegate::contentHit(const QAbstractItemView *view,QPoint point) {
  const auto index=view->indexAt(point); if(!index.isValid())return false;
  if(selectionIndicatorRect(view,index).contains(point))return true;
  if(qobject_cast<const QListView *>(view)){
    const auto metrics=tileMetrics(view->property("fileZoom").toInt());
    return itemContentRect(view,index).adjusted(metrics.padding,metrics.padding,-metrics.padding,-metrics.padding).contains(point);
  }
  const int kind=index.data(FileModel::ColumnKindRole).toInt();
  const auto cell=view->visualRect(index);
  if(auto *tree=qobject_cast<const QTreeView *>(view);tree&&disclosureRect(tree,index).contains(point))return true;
  if(kind==FileModel::Selection)return false;
  const int zoom=view->property("fileZoom").isValid()?view->property("fileZoom").toInt():100;
  auto purpose=view->property("fileViewKind").toString();if(purpose.isEmpty())purpose="details";
  const bool selected=view->selectionModel()->isSelected(index),commands=view->property("fileInlineActions").toBool();
  const bool separate=separateSelectionSlot(index,purpose);
  const auto layout=cellLayout(cell,purpose,kind,separate,commands,selected,zoom);
  if((kind==FileModel::Name||kind==FileModel::Sharing)&&layout.artwork.contains(point))return true;
  if(commands&&selected&&kind==FileModel::Name)for(int action=0;action<2;++action)if(inlineActionRect(cell,action,zoom).contains(point))return true;
  const auto value=kind==FileModel::Name?displayName(view,index):index.data().toString();
  if(value.trimmed().isEmpty())return false;
  const QFontMetrics metrics(rowFont(zoom));
  auto text=layout.text;text.setWidth(qMin(text.width(),metrics.horizontalAdvance(value)+Theme::dp(6)));
  return text.contains(point);
}
QRect FileDelegate::selectionIndicatorRect(const QAbstractItemView *view,const QModelIndex &index){
  if(!index.isValid()||(view->property("fileContent").isValid()&&!view->property("fileContent").toBool()))return {};
  const auto visible=index.data(FileModel::SelectionIndicatorVisibleRole);
  if(visible.isValid()&&!visible.toBool())return {};
  const auto kind=view->property("fileViewKind").toString();
  const qreal zoom=kind=="tiles"?1.:view->property("fileZoom").isValid()?view->property("fileZoom").toInt()/100.:1.;
  const int side=kind=="tiles"?tileMetrics(view->property("fileZoom").toInt()).check:Theme::dp((kind=="tree"?16:20)*zoom);
  if(kind=="tiles"){const auto body=itemContentRect(view,index);return {body.left()+Theme::dp(4),body.top()+Theme::dp(4),side,side};}
  const auto cell=view->visualRect(index);
  if(kind.isEmpty())return index.data(FileModel::ColumnKindRole).toInt()==FileModel::Selection?QRect(cell.center()-QPoint(side/2,side/2),QSize(side,side)):QRect();
  if(auto *tree=qobject_cast<const QTreeView *>(view)){
    if(index.data(FileModel::ColumnKindRole).toInt()!=FileModel::Name)return {};
    const int offset=treeDisclosure(view,index)?tree->indentation():0;
    const int x=tree->isRightToLeft()?cell.right()+1+offset-tree->indentation()+(tree->indentation()-side)/2:cell.left()-offset+(tree->indentation()-side)/2;
    return {x,cell.center().y()-side/2,side,side};
  }
  return index.data(FileModel::ColumnKindRole).toInt()==FileModel::Name?QRect(cell.left()+Theme::dp((kind=="tree"?2:6)*zoom),cell.center().y()-side/2,side,side):QRect();
}
QRect FileDelegate::disclosureRect(const QTreeView *view,const QRect &branch){return ScrollStyle::treeDisclosureRect(view,branch);}
QRect FileDelegate::disclosureRect(const QTreeView *view,const QModelIndex &index){
  if(!index.isValid()||!treeDisclosure(view,index))return {};
  const auto cell=view->visualRect(index.siblingAtColumn(view->treePosition()));
  return disclosureRect(view,QRect(view->isRightToLeft()?cell.right()+1:cell.left()-view->indentation(),cell.top(),view->indentation(),cell.height()));
}
void FileDelegate::paintSelection(QPainter &p,const QAbstractItemView *view,const QModelIndex &index,bool selected,bool hovered){
  if(!selected&&!hovered)return;
  paintSelection(p,selectionIndicatorRect(view,index),selected,hovered);
}
void FileDelegate::paintSelection(QPainter &p,const QRect &rect,bool selected,bool hovered){
  if(!selected&&!hovered)return;
  if(rect.isEmpty())return;
  PixelPaint::checkIndicator(p,rect,rect.width()/2.,selected,selected?Theme::accent:Theme::inputFillColor(),selected?Theme::accent:Theme::text,Qt::white);
}
QRect FileDelegate::inlineActionRect(const QRect &cell,int action,int zoom){
  const int side=Theme::dp(actionSide*zoom/100.),gap=Theme::dp(actionGap*zoom/100.),right=Theme::dp(actionRight*zoom/100.);
  return QRect(cell.right()+1-right-side-(1-action)*(side+gap),
      cell.top()+(cell.height()-side)/2,side,side);
}

void FileDelegate::paint(QPainter *p, const QStyleOptionViewItem &option,
                         const QModelIndex &index) const {
  static const bool trace=qEnvironmentVariableIsSet("WIDGETS_TRACE_TILE_COST");
  const auto *timing=trace?TilePaintScope::s_active:nullptr;
  QElapsedTimer clock;
  if(timing)clock.start();
  p->save();
  p->setClipRect(option.rect,Qt::IntersectClip);
  const auto *itemView=qobject_cast<const QAbstractItemView *>(option.widget);
  const QWidget *canvas=itemView?itemView->viewport():option.widget;
  const bool cardList=itemView&&itemView->property("cardListPresentation").toBool();
  QRectF cardInterior; qreal cardRadius=0;
  if(cardList){
    for(auto *ancestor=canvas?canvas->parentWidget():nullptr;ancestor;ancestor=ancestor->parentWidget())if(auto *surface=dynamic_cast<const Surface *>(ancestor)){
      const auto origin=canvas->mapTo(surface,QPoint());
      const qreal stroke=1./canvas->devicePixelRatioF();
      p->setRenderHint(QPainter::Antialiasing);
      cardInterior=surface->bodyRect().translated(-origin).adjusted(stroke,stroke,-stroke,-stroke);cardRadius=qMax(0.,surface->cornerRadius()-stroke);
      PixelPaint::clipRounded(*p,cardInterior,cardRadius);break;
    }
  }
  p->setRenderHint(QPainter::SmoothPixmapTransform);
  // Cell erasure must be opaque even at fractional device-pixel boundaries.
  // Antialiasing here leaks Qt's rectangular selection under the rounded fill.
  p->setRenderHint(QPainter::Antialiasing,false);
  const auto *tileOwner=qobject_cast<const FileTiles *>(option.widget);
  const auto *tree=qobject_cast<const FileTree *>(itemView);
  if(!cardList&&!(tree&&tree->paintingDisclosureSnapshot(p))&&(!tileOwner||!tileOwner->backgroundPreparedForItems()))Surface::paintBackground(*p,option.rect,canvas);
  p->setRenderHint(QPainter::Antialiasing);
  const int listZoom=option.widget&&option.widget->property("fileZoom").isValid()?option.widget->property("fileZoom").toInt():100;
  const bool selected = option.state.testFlag(QStyle::State_Selected);
  QString viewKind = option.widget ? option.widget->property("fileViewKind").toString() : QString();
  if(viewKind.isEmpty())viewKind="details";
  {
    const bool records=option.widget&&option.widget->property("fileContent").isValid()&&!option.widget->property("fileContent").toBool();
    const int column = records?int(FileModel::Modified):index.data(FileModel::ColumnKindRole).toInt();
    const bool tiles = viewKind == "tiles";
    const bool hovered=isHovered(itemView,index,option.state.testFlag(QStyle::State_MouseOver));
    const auto tile=tiles?tileMetricsForView(itemView,listZoom):TileMetrics{};
    QRect body=tiles&&tileOwner?tileBody(tileOwner->visualRect(index),index,tile,tileOwner,listZoom):tiles&&itemView?itemContentRect(itemView,index):tiles?tileContentRect(option.rect):option.rect;
    const auto *cardOwner=qobject_cast<const FileTable *>(itemView);
    if(cardOwner)body=cardOwner->rowContentRect(index,body);
    const bool controlRow=records&&(!index.siblingAtColumn(0).data(EditorOptionsRole).toStringList().isEmpty()||
        !index.siblingAtColumn(index.model()->columnCount(index.parent())-1).data(EditorOptionsRole).toStringList().isEmpty());
    if (selected || hovered){
      const QRectF rowBounds=tiles?QRectF(body):QRectF(0,body.top(),canvas?canvas->width():body.right(),body.height());
      PixelPaint::menuRow(*p,rowBounds,selected,hovered,cardList?PixelPaint::RowSpacing::Record:controlRow?PixelPaint::RowSpacing::Control:PixelPaint::RowSpacing::File);
    }
    if(!index.data(EditorOptionsRole).toStringList().isEmpty()){
      p->setFont(Theme::font(Theme::settingsFontPixels()));
      OptionSelect::paintField(*p,QRectF(body.adjusted(Theme::dp(2),Theme::dp(2),-Theme::dp(2),-Theme::dp(2))),index.data().toString(),hovered,false,selected);
      p->restore();return;
    }
    ItemAttention::paint(*p,itemView,index,tiles?QRectF(body):QRectF(0,body.top(),canvas?canvas->width():body.right(),body.height()));
    if(viewKind=="details"&&!selected&&!hovered&&!(cardList&&index.row()==index.model()->rowCount(index.parent())-1))PixelPaint::separator(*p,QPointF(body.left(),body.bottom()),QPointF(body.right()+1,body.bottom()),Theme::divider);
    if(viewKind=="tree"&&column==FileModel::Name&&treeDisclosure(itemView,index)){
      const auto *tree=qobject_cast<const QTreeView *>(itemView);const auto slot=disclosureRect(tree,index);
      const QRectF bounds(slot);const auto center=bounds.center();const int inset=Theme::dp(hovered?1:3);
      p->save();if(!tree->isExpanded(index.siblingAtColumn(0))){p->translate(center);p->rotate(-90);p->translate(-center);}
      Icons::paint(*p,bounds.adjusted(inset,inset,-inset,-inset),"chevron");p->restore();
    }
    const int zoom = listZoom;
    const bool separateCheck=separateSelectionSlot(index,viewKind);
    const bool inlineCommands=option.widget&&option.widget->property("fileInlineActions").toBool();
    const auto layout=tiles?CellLayout{}:cellLayout(body,viewKind,column,separateCheck,inlineCommands,selected,zoom);
    const int side = tiles ? tile.artwork : Theme::dp((viewKind=="details"?36:22)*zoom/100.);
    const QRectF artwork = tiles ? QRectF(body.left() + (body.width() - side) / 2., body.top()+tile.padding, side, side)
        : layout.artwork;
    if(timing)timing->m_setupNs+=clock.nsecsElapsed();
    if(timing)clock.start();
    QImage thumbnail;
    if(tiles&&tileOwner)thumbnail=tileOwner->thumbnail(index,qCeil(side*p->device()->devicePixelRatioF()));
    const auto explicitArtwork=index.data(FileModel::ArtworkRole).toString();
    const auto explicitIcon=qvariant_cast<QIcon>(index.data(Qt::DecorationRole));
    const auto statusColor=index.data(StatusColorRole).value<QColor>();
    if(!statusColor.isValid()&&explicitArtwork.isEmpty()&&explicitIcon.isNull()&&thumbnail.isNull()&&(tiles||column==FileModel::Name)&&itemView){
      auto path=index.data(FileModel::PathRole).toString();
      if(path.isEmpty()&&!records)path=index.data().toString();
      if(!path.isEmpty())thumbnail=SystemFileIcons::instance()->request(path,index.data(FileModel::FolderRole).toBool(),qCeil(side*p->device()->devicePixelRatioF()),itemView->isVisible()&&!itemView->window()->isMinimized(),index.data(FileModel::ModifiedTimeRole).toDateTime().toMSecsSinceEpoch(),const_cast<QAbstractItemView *>(itemView));
    }
    if(timing)timing->m_artworkLookupNs+=clock.nsecsElapsed();
    if(statusColor.isValid()&&!tiles&&!records&&column==FileModel::Name){
      const qreal side=Theme::dp(9);PixelPaint::circleSurface(*p,QRectF(artwork.center().x()-side/2,artwork.center().y()-side/2,side,side),statusColor,Qt::transparent);
    } else if((!explicitArtwork.isEmpty()||!explicitIcon.isNull())&&(tiles||column==FileModel::Name)){
      const auto scale=index.data(FileModel::ArtworkScaleRole);
      const qreal factor=scale.isValid()?qBound(25,scale.toInt(),100)/100.:1.;
      const auto size=artwork.size()*factor;
      const QRectF bounds(artwork.center()-QPointF(size.width()/2,size.height()/2),size);
      if(!Theme::dark&&index.data(FileModel::ArtworkShadowRole).toBool())
        PixelPaint::artworkShadow(*p,bounds,explicitIcon);
      if(!explicitIcon.isNull())explicitIcon.paint(p,bounds.toRect(),Qt::AlignCenter,option.state.testFlag(QStyle::State_Enabled)?QIcon::Normal:QIcon::Disabled);
      else Icons::paint(*p,bounds,explicitArtwork,Theme::text,const_cast<QAbstractItemView *>(itemView));
    }
    else if(!thumbnail.isNull()) {
      const auto size=QSizeF(thumbnail.size()).scaled(artwork.size(),Qt::KeepAspectRatio);
      p->drawImage(QRectF(artwork.center()-QPointF(size.width()/2,size.height()/2),size),thumbnail);
    } else if (tiles || column == FileModel::Name)
      Icons::file(*p, artwork, index.data(FileModel::FolderRole).toBool(), index.data().toString(),const_cast<QAbstractItemView *>(itemView));
    if(timing)timing->m_artworkNs+=clock.nsecsElapsed();
    if(timing)clock.start();
    auto textFont=tiles?tile.font:rowFont(zoom);
    const auto explicitFont=index.data(Qt::FontRole);
    if(explicitFont.canConvert<QFont>())textFont=qvariant_cast<QFont>(explicitFont);
    if(records&&statusColor.isValid())textFont.setWeight(QFont::DemiBold);
    p->setFont(textFont);
    const auto foreground=index.data(Qt::ForegroundRole);
    p->setPen(foreground.canConvert<QBrush>()?qvariant_cast<QBrush>(foreground).color():(column==FileModel::Name?Theme::strongText:Theme::text));
    if(!tiles&&column==FileModel::Sharing)Icons::paint(*p,layout.artwork,"people");
    QRect text = tiles?tileNameTextRect(body,tile):layout.text;
    const auto *cardTable=qobject_cast<const QTableView *>(itemView);
    if(cardTable&&cardTable->property("cardListPresentation").toBool()&&index.column()==cardTable->horizontalHeader()->logicalIndexAt(0)){
      const int inset=Theme::dp(20);text=body.adjusted(inset,0,-inset,0);
    }
    if(records&&statusColor.isValid()){
      if(index.data(StatusStateRole).isValid()){
        const auto size=StatusBadge::measure(index.data().toString());
        const QRectF badge(text.left(),text.center().y()-size.height()/2.,size.width(),size.height());
        StatusBadge::paint(*p,badge,index.data().toString(),index.data(StatusStateRole).toBool()?StatusBadge::State::Offline:StatusBadge::State::Online);
        p->restore();return;
      }
      const qreal side=Theme::statusDotSize();PixelPaint::circleSurface(*p,QRectF(text.left(),text.center().y()-side/2,side,side),statusColor,Qt::transparent);
      text.setLeft(text.left()+Theme::dp(14));
    }
    if(!tiles&&column==FileModel::Name&&itemView){
      const auto placement=nameSlots(itemView,index);text=placement.text;
      if(!placement.star.isEmpty())Icons::paint(*p,placement.star,"star-filled",Theme::starColor());
    }
    if(tiles&&index.data(FileModel::StarredRole).toBool()){
      const int side=Theme::dp(16*zoom/100.);const QRect marker(text.right()-side+1,text.center().y()-side/2,side,side);
      Icons::paint(*p,marker,"star-filled",Theme::starColor());text.setRight(marker.left()-Theme::dp(Theme::iconTextSpacing));
    }
    const bool volumeCell=!tiles&&column==FileModel::Size&&itemView&&itemView->property("fileComputerRoot").toBool();
    const qint64 volumeTotal=volumeCell?index.data(FileModel::VolumeTotalRole).toLongLong():0;
    if(volumeTotal>0){
      const qint64 available=index.data(FileModel::VolumeAvailableRole).toLongLong();
      paintVolume(*p,text,available,volumeTotal,zoom,selected||hovered);
    } else if (tiles) {
      QTextLayout layout(index.data().toString(),p->font());
      // endLayout otherwise discards shaping data before the immediate draw.
      // Retain it only for this stack-local label.
      layout.setCacheEnabled(true);
      layoutTileText(layout,text.width());
      p->save();p->setClipRect(text, Qt::IntersectClip); layout.draw(p, text.topLeft());p->restore();
    } else {
      const auto requestedAlignment=records?index.data(Qt::TextAlignmentRole):QVariant();
      const auto alignment=requestedAlignment.isValid()?Qt::Alignment(requestedAlignment.toInt()):Qt::AlignVCenter|Qt::AlignLeft;
      p->drawText(text,alignment,p->fontMetrics().elidedText(column==FileModel::Name&&itemView?displayName(itemView,index):index.data().toString(),Qt::ElideRight,qMax(0,text.width())));
    }
    if(timing)timing->m_textNs+=clock.nsecsElapsed();
    if(timing)clock.start();
    if(inlineCommands&&column==FileModel::Name&&selected&&option.widget->property("inlineActionRow").toInt()!=index.row())for(int action=0;action<2;++action){const auto target=inlineActionRect(option.rect,action,zoom);const int inset=Theme::dp(5*zoom/100.);Icons::paint(*p,target.adjusted(inset,inset,-inset,-inset),action==0?"more":"share");}
    if(itemView&&(viewKind!="tree"||!treeDisclosure(itemView,index))&&(tiles||column==FileModel::Name||column==FileModel::Selection))paintSelection(*p,itemView,index,selected,hovered);
    if(!itemView&&column==FileModel::Selection){const int side=Theme::dp(20*zoom/100.);paintSelection(*p,QRect(body.center()-QPoint(side/2,side/2),QSize(side,side)),selected,hovered);}
    p->restore();
    if(timing)timing->m_finishNs+=clock.nsecsElapsed();
    return;
  }
}
QSize FileDelegate::sizeHint(const QStyleOptionViewItem &option,
                             const QModelIndex &index) const {
  if (option.widget && option.widget->property("fileViewKind").toString() == "tree") {
    const int zoom=option.widget->property("fileZoom").isValid()?option.widget->property("fileZoom").toInt():100;
    return {Theme::dp(100), qMax(Theme::dp(30) * zoom / 100,
                               QFontMetrics(rowFont(zoom)).height() + Theme::dp(8))};
  }
  if (option.widget && option.widget->property("fileViewKind").toString() == "tiles") {
    const auto *tiles=qobject_cast<const FileTiles *>(option.widget);
    auto cell=tiles?tiles->cellSize(index):tileCellSize(index.data().toString(),option.widget->property("fileZoom").toInt());
    const int width=option.widget->property("fileTileCellWidth").toInt();if(width>0)cell.setWidth(width);return cell;
  }
  if(index.column()==FileModel::Selection)return {Theme::tableSelectionWidth(),Theme::rowHeight()};
  // Reserve command placement without changing font weight or width on selection.
  const auto insets=textInsets(index.column(),true);
  return {QFontMetrics(rowFont()).horizontalAdvance(index.data().toString())+
          insets.left()+insets.right(),Theme::rowHeight()};
}
