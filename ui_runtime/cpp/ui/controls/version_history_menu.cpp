#include "version_history_menu.h"
#include "app_menu.h"
#include "app_dialog.h"
#include "action_button.h"
#include "number_input.h"
#include "menu_list.h"
#include "../theme/icons.h"
#include "../theme/pixel_paint.h"
#include "runtime/update/update_controller.h"
#include <QAbstractListModel>
#include <QDateTime>
#include <QFontMetricsF>
#include <QHBoxLayout>
#include <QLabel>
#include <QItemSelectionModel>
#include <QListView>
#include <QPointer>
#include <QScrollBar>
#include <QSignalBlocker>
#include <QStyledItemDelegate>
#include <QStyleOptionViewItem>
#include <QVBoxLayout>
#include <QWidgetAction>
#include <algorithm>

namespace {
using Version=NativeUpdate::HistoryVersion;
QString text(const char16_t *value){return QString::fromUtf16(value);}
QString versionName(const Version &version){
    auto name=QString::fromStdString(version.name);if(!name.startsWith('v'))name.prepend('v');return name;
}
QString savedAt(const Version &version){return QDateTime::fromMSecsSinceEpoch(version.savedAt).toString("MM-dd hh:mm");}
QString pinHint(const Version &version){return version.pinned?
    text(u"\u53d6\u6d88\u56fa\u5b9a\uff1a\u5141\u8bb8\u81ea\u52a8\u6e05\u7406\u6b64\u7248\u672c"):
    text(u"\u56fa\u5b9a\u7248\u672c\uff1a\u81ea\u52a8\u6e05\u7406\u65f6\u4fdd\u7559\uff0c\u4ecd\u53ef\u624b\u52a8\u5220\u9664");}
void paintSelection(QPainter &p,const QRect &slot,const QString &label,bool checked=true){
    PixelPaint::menuCheck(p,slot,slot,Theme::font(Theme::bodyFontPixels()),label,true,checked);
}
struct RowMetrics {
    int inset=0,gap=Theme::dp(Theme::controlSpacing),check=Theme::menuCheckSlot(),pin=Theme::dp(28);
    int remove=ActionButton::paddedTextWidth(text(u"\u5220\u9664"),Theme::font(Theme::bodyFontPixels(),Theme::commandTextWeight));
    int date=qCeil(QFontMetricsF(Theme::font(Theme::auxiliaryFontPixels())).horizontalAdvance("00-00 00:00"));
    int height=Theme::menuRowHeight();
    int reserved()const{return 2*inset+check+Theme::menuCheckTextPadding()+pin+remove+date+3*gap;}
    struct Geometry {QRect mark,label,saved,pinButton,removeButton;};
    Geometry geometry(const QRect &row)const{
        const int end=row.x()+row.width()-inset;
        const QRect removeRect(end-remove,row.y(),remove,row.height());
        const QRect pinRect(removeRect.x()-gap-pin,row.y(),pin,row.height());
        const QRect dateRect(pinRect.x()-gap-date,row.y(),date,row.height());
        const int labelX=row.x()+inset+check+Theme::menuCheckTextPadding();
        return {{row.x()+inset,row.y(),check,row.height()},
            {labelX,row.y(),qMax(0,dateRect.x()-gap-labelX),row.height()},dateRect,pinRect,removeRect};
    }
};
class HistoryModel final:public QAbstractListModel {
public:
    using QAbstractListModel::QAbstractListModel;
    std::vector<Version> versions;
    bool assign(const std::vector<Version> &value){
        bool same=versions.size()==value.size();
        if(same)for(std::size_t row=0;row<value.size();++row)if(versions[row].id!=value[row].id){same=false;break;}
        if(!same){beginResetModel();versions=value;endResetModel();return true;}
        for(std::size_t row=0;row<value.size();++row){
            const auto &before=versions[row];const auto &after=value[row];
            if(before.name==after.name&&before.releaseId==after.releaseId&&before.savedAt==after.savedAt&&before.pinned==after.pinned)continue;
            versions[row]=after;emit dataChanged(index(int(row)),index(int(row)));
        }
        return false;
    }
    int rowCount(const QModelIndex &parent={})const override{return parent.isValid()?0:int(versions.size());}
    QVariant data(const QModelIndex &index,int role)const override{
        if(!index.isValid()||index.row()<0||index.row()>=rowCount())return {};
        const auto &item=versions[std::size_t(index.row())];
        if(role==Qt::DisplayRole){
            return versionName(item);
        }
        if(role==Qt::ToolTipRole)return versionName(item)+' '+savedAt(item);
        return {};
    }
    Qt::ItemFlags flags(const QModelIndex &index)const override{
        return index.isValid()?Qt::ItemIsEnabled|Qt::ItemIsSelectable|Qt::ItemIsEditable:Qt::NoItemFlags;
    }
};
class SelectionMark final:public QWidget {
public:
    SelectionMark(MenuList *view,const QModelIndex &index,QString label,QWidget *parent):
        QWidget(parent),m_view(view),m_selection(view->selectionModel()),m_index(index),m_label(std::move(label)){
        setObjectName("historySelectionMark");setFixedWidth(Theme::menuCheckSlot());setAttribute(Qt::WA_TransparentForMouseEvents);
        connect(m_selection,&QItemSelectionModel::selectionChanged,this,[this]{update();});
    }
protected:
    void paintEvent(QPaintEvent *)override{
        if(!m_selection||!m_index.isValid())return;
        const bool selected=m_selection->isSelected(m_index);
        if(!selected&&(!m_view||!m_view->pointerOver(m_index)))return;QPainter painter(this);
        paintSelection(painter,rect(),m_label,selected);
    }
private:
    QPointer<MenuList> m_view;
    QPointer<QItemSelectionModel> m_selection;
    QPersistentModelIndex m_index;
    QString m_label;
};
class HistoryDelegate final:public QStyledItemDelegate {
public:
    HistoryDelegate(MenuList *view,HistoryModel *model):QStyledItemDelegate(view),m_view(view),m_model(model){}
    std::function<void(const Version &,bool)> command;
    QSize sizeHint(const QStyleOptionViewItem &,const QModelIndex &index)const override{
        const RowMetrics metrics;const QFontMetricsF font(Theme::font(Theme::bodyFontPixels()));
        return {metrics.reserved()+qCeil(font.horizontalAdvance(index.data().toString())),metrics.height};
    }
    void paint(QPainter *p,const QStyleOptionViewItem &option,const QModelIndex &index)const override{
        const auto &item=m_model->versions[std::size_t(index.row())];
        p->save();p->setClipRect(option.rect);p->setFont(Theme::font(Theme::bodyFontPixels()));p->setPen(Theme::text);
        const bool selected=option.state&QStyle::State_Selected;
        PixelPaint::menuRow(*p,Theme::menuRowBounds(option.rect),selected,m_view->pointerOver(index),PixelPaint::RowSpacing::Menu);
        if(m_view->isPersistentEditorOpen(index)){p->restore();return;}
        const RowMetrics metrics;
        const auto geometry=metrics.geometry(option.rect);
        if(selected||m_view->pointerOver(index))paintSelection(*p,geometry.mark,index.data().toString(),selected);
        const auto center=geometry.pinButton.center();
        Icons::paint(*p,QRect(center.x()-Theme::dp(9),center.y()-Theme::dp(9),Theme::dp(18),Theme::dp(18)),item.pinned?"pin-filled":"pin",Theme::text);
        const QRect removeBounds(geometry.removeButton.left(),geometry.removeButton.center().y()-Theme::dp(28)/2,geometry.removeButton.width(),Theme::dp(28));
        const auto fill=ActionButton::paintFlat(*p,removeBounds,ActionButton::Appearance::Danger,!m_view->property("historyBusy").toBool());
        p->setPen(Theme::filledButtonTextColor(fill));
        p->drawText(removeBounds,Qt::AlignCenter,text(u"\u5220\u9664"));
        p->setFont(Theme::font(Theme::auxiliaryFontPixels()));p->setPen(Theme::disabledTextColor());
        p->drawText(geometry.saved,Qt::AlignCenter,savedAt(item));
        p->setFont(Theme::font(Theme::bodyFontPixels()));p->setPen(Theme::text);
        const auto label=geometry.label;
        p->drawText(label,Qt::AlignVCenter|Qt::AlignLeft,QFontMetrics(p->font()).elidedText(index.data().toString(),Qt::ElideRight,label.width()));p->restore();
    }
    QWidget *createEditor(QWidget *parent,const QStyleOptionViewItem &,const QModelIndex &index)const override{
        auto *row=new QWidget(parent);row->setObjectName("versionHistoryRowEditor");
        const auto item=m_model->versions[std::size_t(index.row())];
        new SelectionMark(m_view,index,index.data().toString(),row);
        auto *label=new QLabel(index.data().toString(),row);label->setFont(Theme::font(Theme::bodyFontPixels()));
        label->setObjectName("historyVersionLabel");label->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
        label->setAttribute(Qt::WA_TransparentForMouseEvents);label->setAccessibleName(index.data().toString());
        label->setToolTip(index.data(Qt::ToolTipRole).toString());
        auto *date=new QLabel(savedAt(item),row);date->setObjectName("historySavedAt");date->setFont(Theme::font(Theme::auxiliaryFontPixels()));
        date->setSizePolicy(QSizePolicy::Fixed,QSizePolicy::Preferred);
        auto datePalette=Theme::palette(row);datePalette.setColor(QPalette::WindowText,Theme::disabledTextColor());date->setPalette(datePalette);
        date->setAlignment(Qt::AlignCenter);date->setAttribute(Qt::WA_TransparentForMouseEvents);
        auto *pin=new QAction(row);pin->setObjectName("historyPinAction");pin->setToolTip(pinHint(item));
        auto *pinButton=new ActionButton(pin,item.pinned?"pin-filled":"pin",30,row,ActionButton::Appearance::Plain,ActionButton::Density::Compact);
        pinButton->setObjectName("pinHistoryVersion");pinButton->setAccessibleName(pin->toolTip());
        auto *remove=new QAction(text(u"\u5220\u9664"),row);remove->setObjectName("historyDeleteAction");remove->setToolTip(text(u"\u5220\u9664\u6b64\u5386\u53f2\u7248\u672c"));
        auto *removeButton=new ActionButton(remove,{},48,row,ActionButton::Appearance::Danger,ActionButton::Density::Compact);
        removeButton->setObjectName("deleteHistoryVersion");
        removeButton->setProperty("labelPixels",Theme::bodyFontPixels());
        const QPersistentModelIndex target=index;
        QObject::connect(pin,&QAction::triggered,row,[this,target]{if(target.isValid()&&command)command(m_model->versions[std::size_t(target.row())],false);});
        QObject::connect(remove,&QAction::triggered,row,[this,target]{if(target.isValid()&&command)command(m_model->versions[std::size_t(target.row())],true);});
        pin->setEnabled(!m_view->property("historyBusy").toBool());remove->setEnabled(pin->isEnabled());
        return row;
    }
    void setEditorData(QWidget *editor,const QModelIndex &index)const override{
        const auto &item=m_model->versions[std::size_t(index.row())];
        auto *pin=editor->findChild<QAction *>("historyPinAction");pin->setToolTip(pinHint(item));
        auto *button=dynamic_cast<ActionButton *>(editor->findChild<QAbstractButton *>("pinHistoryVersion"));
        button->setGlyph(item.pinned?"pin-filled":"pin");button->setAccessibleName(pin->toolTip());button->setProperty("historyPinned",item.pinned);
        editor->findChild<QLabel *>("historySavedAt")->setText(savedAt(item));
        auto *label=editor->findChild<QLabel *>("historyVersionLabel");
        label->setAccessibleName(index.data().toString());label->setToolTip(index.data(Qt::ToolTipRole).toString());
        label->setText(QFontMetrics(label->font()).elidedText(index.data().toString(),Qt::ElideRight,qMax(0,editor->width()-RowMetrics().reserved())));
    }
    void setModelData(QWidget *,QAbstractItemModel *,const QModelIndex &)const override{}
    void updateEditorGeometry(QWidget *editor,const QStyleOptionViewItem &option,const QModelIndex &index)const override{
        editor->setGeometry(option.rect.intersected(m_view->viewport()->rect()));
        const auto geometry=RowMetrics().geometry(editor->rect());
        editor->findChild<QWidget *>("historySelectionMark")->setGeometry(geometry.mark);
        editor->findChild<QLabel *>("historyVersionLabel")->setGeometry(geometry.label);
        editor->findChild<QLabel *>("historySavedAt")->setGeometry(geometry.saved);
        const auto place=[&](const char *name,QRect area){
            auto *button=editor->findChild<QAbstractButton *>(name);const int height=button->sizeHint().height();
            area.setTop(area.top()+(area.height()-height)/2);area.setHeight(height);button->setGeometry(area);
        };
        place("pinHistoryVersion",geometry.pinButton);place("deleteHistoryVersion",geometry.removeButton);
        if(auto *label=editor->findChild<QLabel *>("historyVersionLabel")){
            label->setText(QFontMetrics(label->font()).elidedText(index.data().toString(),Qt::ElideRight,qMax(0,option.rect.width()-RowMetrics().reserved())));
        }
    }
private:
    MenuList *m_view;
    HistoryModel *m_model;
};
class HistoryMenuOwner final:public QObject {
public:
    HistoryMenuOwner(QWidget *host,QWidget *anchor,UpdateProtocol::UpdateController *controller):
        QObject(host),m_host(host),m_anchor(anchor),m_controller(controller){
        m_menu=new AppMenu(host);setParent(m_menu);m_menu->setObjectName("applicationVersionHistoryMenu");m_menu->setToggleAnchor(anchor);
        connect(m_menu,&QMenu::aboutToHide,m_menu,&QObject::deleteLater);
        auto *body=new QWidget(m_menu);auto *layout=AppMenu::contentLayout(body,AppMenu::ContentLayout::Form);
        m_message=new QLabel(body);m_message->setObjectName("historyStatus");m_message->setWordWrap(true);m_message->setFont(Theme::font(Theme::bodyFontPixels()));layout->addWidget(m_message);
        m_view=new MenuList(body);m_view->setObjectName("versionHistoryList");m_model=new HistoryModel(m_view);m_view->setModel(m_model);
        auto *delegate=new HistoryDelegate(m_view,m_model);m_view->setItemDelegate(delegate);layout->addWidget(m_view);
        m_emptySpace=new QWidget(body);m_emptySpace->setObjectName("historyEmptySpace");
        m_emptySpace->setFixedHeight(Theme::dp(2*Theme::controlSpacing));layout->addWidget(m_emptySpace);
        delegate->command=[this](const auto &item,bool remove){
            if(!m_controller)return;
            if(!remove){m_controller->setHistoryPinned(QString::fromStdString(item.id),!item.pinned);return;}
            const QPointer<UpdateProtocol::UpdateController> owner=m_controller;const QPointer<QWidget> host=m_host;
            m_menu->close();if(!host)return;
            AppDialog::confirm(host->window(),text(u"\u5220\u9664\u5386\u53f2\u7248\u672c"),
                text(u"\u786e\u5b9a\u5220\u9664 ")+versionName(item)+text(u" \uff1f\u5f53\u524d\u7a0b\u5e8f\u548c\u7528\u6237\u8bbe\u7f6e\u4e0d\u4f1a\u53d7\u5f71\u54cd\u3002"),
                [owner,item]{if(owner)owner->deleteHistoryVersion(QString::fromStdString(item.id));});
        };
        auto *footer=new QHBoxLayout;footer->setContentsMargins(0,0,0,0);footer->setSpacing(Theme::dp(Theme::controlSpacing));
        auto *label=new QLabel(text(u"\u989d\u5916\u4fdd\u7559\u6700\u591a"),body);label->setObjectName("historyRetentionLabel");label->setFont(Theme::font(Theme::settingsFontPixels()));footer->addWidget(label);
        m_limit=new NumberInput(body);m_limit->setObjectName("historyRetention");m_limit->setRange(1,10);m_limit->setFixedWidth(Theme::dp(54));
        m_limit->setToolTip(text(u"\u4e0d\u5305\u62ec\u6b63\u5728\u4f7f\u7528\u7684\u7248\u672c\uff1b\u56fa\u5b9a\u7248\u672c\u4e0d\u4f1a\u88ab\u81ea\u52a8\u5220\u9664"));footer->addWidget(m_limit);
        auto *unit=new QLabel(text(u"\u7248"),body);unit->setObjectName("historyRetentionUnit");
        footer->addWidget(unit);footer->addStretch();
        m_start=new QAction(text(u"\u5f00\u59cb\u5207\u6362"),body);
        auto *start=new ActionButton(m_start,{},0,body,ActionButton::Appearance::Primary);
        m_startButton=start;
        start->setObjectName("startHistorySwitch");footer->addWidget(start);layout->addLayout(footer);
        m_menu->addContentWidget(body);
        connect(m_limit,&QSpinBox::editingFinished,this,[this]{if(m_controller)m_controller->setHistoryRetention(m_limit->value());});
        connect(m_view->selectionModel(),&QItemSelectionModel::currentChanged,this,[this](const QModelIndex &index){
            if(index.isValid())m_selected=QString::fromStdString(m_model->versions[std::size_t(index.row())].id);
            else m_selected.clear();updateStart();m_view->activate(index);
        });
        connect(m_start,&QAction::triggered,this,[this]{
            if(m_selected.isEmpty()||!m_controller||!m_host)return;
            const auto id=m_selected;const auto label=m_view->currentIndex().data().toString();
            const QPointer<UpdateProtocol::UpdateController> owner=m_controller;const QPointer<QWidget> host=m_host;
            m_menu->close();if(!host)return;
            AppDialog::confirm(host->window(),text(u"\u5207\u6362\u7248\u672c"),
                text(u"\u5173\u95ed\u8f6f\u4ef6\u5e76\u5207\u6362\u5230 ")+label+text(u"\uff1f\u7528\u6237\u8bbe\u7f6e\u4f1a\u4fdd\u7559\u3002"),
                [owner,id]{if(owner)owner->requestHistorySwitch(id);});
        });
        connect(controller,&UpdateProtocol::UpdateController::historyChanged,this,[this]{refresh();});
        connect(controller,&UpdateProtocol::UpdateController::changed,this,[this]{
            updateStart();if(m_controller&&m_waiting&&!m_controller->snapshot().busy){m_waiting=false;m_controller->refreshHistory();}
        });
        m_waiting=!controller->refreshHistory()&&controller->snapshot().busy;
        refresh();
    }
private:
    void updateStart(){
        const auto history=m_controller?m_controller->historySnapshot():UpdateProtocol::HistorySnapshot{};
        const bool busy=!m_controller||m_controller->snapshot().busy||(history.busy&&!history.loaded);
        m_menu->setContentBusy(history.loaded&&history.busy&&!busy);
        m_start->setEnabled(!busy&&!m_selected.isEmpty());m_view->setProperty("historyBusy",busy);
        m_startButton->setActivityRunning(!history.loaded&&history.error.isEmpty());
        for(const auto &name:{"historyPinAction","historyDeleteAction"})for(auto *action:m_view->findChildren<QAction *>(name))action->setEnabled(!busy);
        m_limit->setEnabled(m_controller&&history.supported&&!busy);
    }
    void refresh(){
        if(!m_controller)return;const auto snapshot=m_controller->historySnapshot();const auto selected=m_selected;
        const bool reset=m_model->assign(snapshot.versions);
        if(reset)for(int row=0;row<m_model->rowCount();++row)if(QString::fromStdString(m_model->versions[std::size_t(row)].id)==selected)
            m_view->selectionModel()->setCurrentIndex(m_model->index(row),QItemSelectionModel::ClearAndSelect);
        const bool pending=!snapshot.loaded&&snapshot.error.isEmpty();m_view->setPending(pending);
        m_message->setText(pending||!snapshot.versions.empty()?QString():!snapshot.error.isEmpty()?snapshot.error:text(u"\u6682\u65e0\u53ef\u5207\u6362\u7248\u672c"));
        m_message->setVisible(!m_message->text().isEmpty());m_view->setVisible(pending||!snapshot.versions.empty());
        m_emptySpace->setVisible(!pending&&snapshot.versions.empty());
        if(reset)m_view->updateGeometry();
        const QSignalBlocker blocker(m_limit);m_limit->setValue(snapshot.retention);updateStart();
        m_menu->refreshContentLayout();
        if(m_firstPopupPending&&!pending){
            m_firstPopupPending=false;
            if(m_host&&m_host->isVisible()&&m_anchor&&m_anchor->isVisible())
                m_menu->popup(m_anchor->mapToGlobal(QPoint(0,m_anchor->height())));
            else m_menu->deleteLater();
        }
    }
    QPointer<QWidget> m_host;
    QPointer<QWidget> m_anchor;
    QPointer<UpdateProtocol::UpdateController> m_controller;
    AppMenu *m_menu;
    MenuList *m_view;
    HistoryModel *m_model;
    QLabel *m_message;
    QWidget *m_emptySpace;
    NumberInput *m_limit;
    QAction *m_start;
    ActionButton *m_startButton;
    QString m_selected;
    bool m_waiting=false;
    bool m_firstPopupPending=true;
};
}
void showVersionHistoryMenu(QWidget *host,QWidget *anchor,UpdateProtocol::UpdateController *controller){
    if(!host||!anchor||!controller)return;
    if(auto *previous=host->findChild<QMenu *>("applicationVersionHistoryMenu")){
        previous->close();previous->deleteLater();return;
    }
    new HistoryMenuOwner(host,anchor,controller);
}
