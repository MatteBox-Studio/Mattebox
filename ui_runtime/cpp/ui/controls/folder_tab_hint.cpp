#include "folder_tab_hint.h"
#include "notice_tip.h"
#include "file_tiles.h"
#include "../models/file_model.h"
#include "../delegates/file_delegate.h"
#include "../theme/theme.h"
#include <QAbstractItemView>
#include <QTreeView>
#include <QTableView>
#include <QScrollBar>
#include <QPersistentModelIndex>
#include <QEvent>
#include <limits>
#include <QScopedValueRollback>

namespace {
class HintOwner final:public QObject {
    QAbstractItemView *m_view;
    BrowserHints::Kind m_kind;
    QPointer<NoticeTip> m_tip;
    QPersistentModelIndex m_root;
    std::function<QRect(const QModelIndex &)> m_geometry;
    bool m_dirty=true,m_refreshing=false;
    void invalidate(){m_dirty=true;m_view->viewport()->update();}
    void refresh(){
        if(m_refreshing)return;const QScopedValueRollback<bool> guard(m_refreshing,true);
        auto *state=BrowserHints::instance();if(state->completed(m_kind)){if(m_tip)m_tip->setRequested(false,"folder-tab",{});deleteLater();return;}
        if(!state->shouldShow(m_kind)||!m_view->isVisible())return;
        m_dirty=false;m_root=m_view->rootIndex();const auto bounds=m_view->viewport()->rect();QRect anchor;qint64 distance=std::numeric_limits<qint64>::max();
        const auto consider=[&](QModelIndex index){
            const bool menu=m_kind==BrowserHints::Kind::MenuTabs;const auto row=menu?index.data(Qt::UserRole).toMap():QVariantMap();
            if(menu?(!row.value("folder").toBool()||row.value("kind")=="group"):(!m_root.isValid()||!index.data(FileModel::FolderRole).toBool()))return;
            if(!menu)index=index.siblingAtColumn(m_view->property("fileNameColumn").toInt());
            auto rectangle=m_view->visualRect(index);if(!rectangle.intersects(bounds))return;
            if(menu&&m_geometry)rectangle=m_geometry(index);
            if(!menu){if(qobject_cast<FileTiles *>(m_view))rectangle=FileDelegate::itemContentRect(m_view,index);else{rectangle=FileDelegate::nameTextRect(m_view,index);const auto font=FileDelegate::rowFont(m_view->property("fileZoom").toInt());rectangle.setWidth(qMin(rectangle.width(),QFontMetrics(font,m_view).horizontalAdvance(FileDelegate::displayName(m_view,index))));}}
            rectangle=rectangle.intersected(bounds);if(rectangle.isEmpty())return;const auto delta=rectangle.center()-bounds.center();const qint64 score=qint64(delta.x())*delta.x()+qint64(delta.y())*delta.y();if(score<distance){distance=score;anchor=rectangle;}
        };
        if(auto *tiles=qobject_cast<FileTiles *>(m_view)){for(const auto &index:tiles->visibleIndexes(bounds))consider(index);}
        else {auto *tree=qobject_cast<QTreeView *>(m_view);auto index=m_view->indexAt(QPoint(bounds.center().x(),0));
            if(auto *table=qobject_cast<QTableView *>(m_view)){const int row=table->rowAt(0);if(row>=0)index=table->model()->index(row,m_view->property("fileNameColumn").toInt(),table->rootIndex());}
            if(!index.isValid())for(int y=1;y<bounds.height()&&!index.isValid();++y)index=m_view->indexAt(QPoint(bounds.center().x(),y));
            for(int demand=0;index.isValid()&&demand<=bounds.height()+1;++demand){if(m_view->visualRect(index).top()>bounds.bottom())break;consider(index);index=tree?tree->indexBelow(index):m_view->model()->index(index.row()+1,index.column(),index.parent());}
        }
        if(anchor.isEmpty()){if(m_tip)m_tip->setRequested(false,"folder-tab",{});return;}
        if(!m_tip){m_tip=new NoticeTip(m_view->viewport());m_tip->setObjectName(m_kind==BrowserHints::Kind::MenuTabs?"menuFolderTabHint":"viewFolderTabHint");m_tip->setDismissible(false);m_tip->setInformational(true);if(m_kind==BrowserHints::Kind::MenuTabs)m_tip->setPlacementBounds(m_view->window());}
        using P=AppToolTip::Placement;const auto delta=anchor.center()-bounds.center();const int margin=Theme::dp(48);
        auto placement=delta.y()<-margin?P::Below:delta.y()>margin?P::Above:delta.x()<0?P::Right:P::Left;
        const auto message=QString::fromUtf16(u"\u9f20\u6807\u4e2d\u952e\u6253\u5f00\u65b0\u5206\u9875");
        if(m_kind==BrowserHints::Kind::MenuTabs){const int width=QFontMetrics(Theme::font(Theme::bodyFontPixels()),m_view).horizontalAdvance(message)+Theme::dp(40);placement=bounds.right()-anchor.right()>=width?P::Right:anchor.left()-bounds.left()>=width?P::Left:delta.y()<0?P::Below:P::Above;}
        m_tip->setAnchorRect(anchor);m_tip->setPlacement(placement);m_tip->setRequested(true,"folder-tab",message);
    }
public:
    HintOwner(QAbstractItemView *view,BrowserHints::Kind kind,std::function<QRect(const QModelIndex &)> geometry):QObject(view),m_view(view),m_kind(kind),m_geometry(std::move(geometry)){
        setObjectName("folderTabHintOwner");view->installEventFilter(this);view->viewport()->installEventFilter(this);
        connect(BrowserHints::instance(),&BrowserHints::changed,this,[this]{invalidate();refresh();});
        connect(view->verticalScrollBar(),&QScrollBar::valueChanged,this,[this]{invalidate();});connect(view->horizontalScrollBar(),&QScrollBar::valueChanged,this,[this]{invalidate();});
        connect(view->verticalScrollBar(),&QScrollBar::rangeChanged,this,[this]{invalidate();refresh();});connect(view->horizontalScrollBar(),&QScrollBar::rangeChanged,this,[this]{invalidate();refresh();});
        auto *model=view->model();connect(model,&QAbstractItemModel::modelReset,this,[this]{invalidate();});connect(model,&QAbstractItemModel::layoutChanged,this,[this]{invalidate();});connect(model,&QAbstractItemModel::rowsInserted,this,[this]{invalidate();});connect(model,&QAbstractItemModel::rowsRemoved,this,[this]{invalidate();});
        connect(model,&QAbstractItemModel::dataChanged,this,[this](const QModelIndex &,const QModelIndex &,const QList<int> &roles){if(roles.isEmpty()||roles.contains(FileModel::FolderRole)||roles.contains(Qt::UserRole)||roles.contains(Qt::DisplayRole))invalidate();});
    }
    ~HintOwner()override{delete m_tip.data();}
protected:
    bool eventFilter(QObject *object,QEvent *event)override{
        if(event->type()==QEvent::Resize||event->type()==QEvent::Show||event->type()==QEvent::LayoutRequest)invalidate();
        if(event->type()==QEvent::Hide&&m_tip)m_tip->setRequested(false,"folder-tab",{});
        if(object==m_view->viewport()&&event->type()==QEvent::Paint&&(m_dirty||m_root!=m_view->rootIndex()))refresh();
        return QObject::eventFilter(object,event);
    }
};
}
void FolderTabHint::install(QAbstractItemView *view,BrowserHints::Kind kind,std::function<QRect(const QModelIndex &)> geometry){
    if(!view||!view->model()||BrowserHints::instance()->completed(kind)||view->findChild<QObject *>("folderTabHintOwner",Qt::FindDirectChildrenOnly))return;
    new HintOwner(view,kind,std::move(geometry));
}
