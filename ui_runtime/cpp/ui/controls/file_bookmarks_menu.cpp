#include "file_bookmarks_menu.h"
#include "folder_tab_hint.h"
#include "../theme/localized_text.h"
#include "popup_surface.h"
#include "menu_list.h"
#include "app_menu.h"
#include "action_button.h"
#include "wrap_layout.h"
#include "app_toast.h"
#include "app_dialog.h"
#include "text_input.h"
#include "runtime/file_bookmarks.h"
#include "runtime/file_shell_commands.h"
#include "runtime/file_operations.h"
#include <QApplication>
#include <QClipboard>
#include <QFileDialog>
#include <QFileInfo>
#include <QDir>
#include "../theme/theme.h"
#include "../theme/icons.h"
#include "../theme/pixel_paint.h"
#include "../models/system_file_icons.h"
#include "../models/local_files.h"
#include "../delegates/file_delegate.h"
#include <QAbstractListModel>
#include <QLabel>
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QStyledItemDelegate>
#include <QPointer>
#include <QSet>
#include <QItemSelectionModel>
#include <QMimeData>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonDocument>
#include <QJsonObject>
#include <QContextMenuEvent>
#include <QKeyEvent>

namespace {
QString text(const char16_t *value){return QString::fromUtf16(value);}
constexpr int removeGlyphScale=80;
constexpr int bookmarkCommandSpacing=4;
void retireRowAction(QAbstractButton *button){
    if(!button)return;button->hide();button->setEnabled(false);button->setObjectName("retiringBookmarkCommand");
    for(auto *action:button->findChildren<QAction *>())QObject::disconnect(action,nullptr,button,nullptr);
    button->deleteLater();
}
QRectF actionGlyphBounds(const QRect &slot,int scale){
    const qreal side=qRound(Theme::actionIconSize()*scale/100.);
    return QRectF(QRectF(slot).center()-QPointF(side/2,side/2),QSizeF(side,side));
}
struct Slots {
    QRect icon,label,remove,open,disclosure,capacity;
    explicit Slots(const QRect &row,int depth=0,bool volume=false,const QString &name={},bool canOpen=false,bool removable=true){
        const int inset=0,side=Theme::dp(22),button=Theme::dp(28),gap=Theme::dp(Theme::iconTextSpacing);
        disclosure={row.left()+inset+depth*Theme::treeIndentation(),row.center().y()-button/2,button,button};
        icon={disclosure.right()+1,row.center().y()-side/2,side,side};
        remove={row.right()+1-inset-button,row.center().y()-button/2,button,button};
        const int trailing=removable?remove.left():row.right()+1;
        if(canOpen)open={trailing-(removable?Theme::dp(bookmarkCommandSpacing):0)-button,row.center().y()-button/2,button,button};
        const int end=canOpen?open.left():trailing;
        label={icon.right()+1+gap,row.top(),qMax(0,end-gap-icon.right()-1-gap),row.height()};
        if(volume){const QFontMetrics metrics(Theme::font(Theme::bodyFontPixels()));label.setWidth(qMax(metrics.horizontalAdvance(name),metrics.boundingRect(name).width())+Theme::dp(2));capacity={label.right()+1+gap,row.top(),qMax(0,end-label.right()-2*gap),row.height()};}
    }
};
class RenameCancel final:public QObject {
    std::function<void()> m_cancel;
public:
    RenameCancel(TextInput *input,std::function<void()> cancel):QObject(input),m_cancel(std::move(cancel)){input->installEventFilter(this);}
protected:
    bool eventFilter(QObject *object,QEvent *event)override{
        if(event->type()==QEvent::KeyPress&&static_cast<QKeyEvent *>(event)->key()==Qt::Key_Escape){
            if(PopupSurface::consumeCompositionKey(static_cast<TextInput *>(object),event))return true;
            const auto cancel=m_cancel;cancel();return true;
        }
        return false;
    }
};
void beginRename(MenuList *view,const QModelIndex &index,QWidget *host,FileBookmarks *collection){
    const QPointer<FileBookmarks> store=collection;
    if(!index.isValid()||!host)return;view->scrollTo(index);view->holdEditor(index);
    auto *row=view->indexWidget(index);if(!row)return;
    if(auto *current=row->findChild<QLineEdit *>("bookmarkRename")){current->setFocus();current->selectAll();return;}
    const auto entry=index.data(Qt::UserRole).toMap();const auto id=entry.value("id").toString();
    for(auto *child:row->findChildren<QWidget *>(QString(),Qt::FindDirectChildrenOnly)){
        if(auto *button=qobject_cast<QAbstractButton *>(child))retireRowAction(button);else child->hide();
    }
    auto *input=new TextInput(row);input->setObjectName("bookmarkRename");input->setConsumeSubmitKeys();input->setMaxLength(128);input->setText(entry.value("name").toString());
    const Slots geometry(row->rect(),entry.value("depth").toInt());
    input->setGeometry(geometry.label.left(),0,geometry.remove.right()+1-geometry.label.left(),row->height());
    const QPointer<MenuList> liveView=view;const QPointer<QWidget> owner=host;const QPersistentModelIndex stable=index;
    const auto finish=[liveView,stable]{if(liveView)liveView->finishInlineEditor(stable);};
    const QPointer<TextInput> liveInput=input;
    const QPointer<QWidget> activeRow=row;
    const auto commit=[liveInput,liveView,stable,activeRow,owner,id,finish,store]{
        if(!store||!liveInput||!owner||!liveView||liveView->indexWidget(stable)!=activeRow)return;
        if(liveInput->property("submittingInlineEdit").toBool())return;
        liveInput->setProperty("submittingInlineEdit",true);
        if(!store->setAlias(id,liveInput->text())){if(liveInput)liveInput->setProperty("submittingInlineEdit",false);AppToast::show(owner,text(u"\u65e0\u6cd5\u4fdd\u5b58\u522b\u540d"),AppToast::Level::Error);return;}
        finish();
    };
    auto *confirm=new QAction(text(u"\u786e\u8ba4"),input);input->setTrailingAction(confirm,"check");
    QObject::connect(confirm,&QAction::triggered,input,commit);QObject::connect(input,&QLineEdit::returnPressed,input,commit);
    view->setInlineSubmission(input,commit);
    new RenameCancel(input,finish);input->show();input->setFocus(Qt::OtherFocusReason);input->selectAll();
}
class BookmarkModel final:public QAbstractListModel {
public:
    explicit BookmarkModel(FileBookmarks *collection,QObject *parent):QAbstractListModel(parent),store(collection){}
    QPointer<FileBookmarks> store;
    QVariantList rows;
    int rowCount(const QModelIndex &parent={})const override{return parent.isValid()?0:rows.size();}
    Qt::ItemFlags flags(const QModelIndex &index)const override{
        if(!index.isValid())return Qt::ItemIsDropEnabled;
        auto flags=Qt::ItemIsEnabled|Qt::ItemIsSelectable|Qt::ItemIsEditable|Qt::ItemIsDragEnabled;
        if(index.data(Qt::UserRole).toMap().value("kind")=="group")flags|=Qt::ItemIsDropEnabled;
        return flags;
    }
    QVariant data(const QModelIndex &index,int role)const override{
        if(!index.isValid()||index.row()<0||index.row()>=rows.size())return {};
        auto row=rows[index.row()].toMap();
        if(role==Qt::DisplayRole)return row.value("name");
        if(role==Qt::ToolTipRole)return row.value("path");
        if(role==Qt::UserRole){
            if(row.value("parent")=="system-computer"){
                const auto capacity=FileVolumes::instance()->capacity(row.value("path").toString());row.insert("volumeTotal",capacity.first);row.insert("volumeAvailable",capacity.second);
            }
            return row;
        }
        return {};
    }
    Qt::DropActions supportedDropActions()const override{return Qt::MoveAction;}
    QStringList mimeTypes()const override{return {"application/x-crf-bookmark"};}
    QMimeData *mimeData(const QModelIndexList &indexes)const override{
        auto *data=new QMimeData;
        if(store&&!indexes.isEmpty())data->setData(mimeTypes().first(),QJsonDocument(QJsonObject{{"collection",store->collectionId()},{"id",indexes.first().data(Qt::UserRole).toMap().value("id").toString()}}).toJson(QJsonDocument::Compact));return data;
    }
    bool canDropMimeData(const QMimeData *data,Qt::DropAction action,int row,int,const QModelIndex &parent)const override{
        if(action==Qt::IgnoreAction)return true;
        if(action!=Qt::MoveAction||!data||!data->hasFormat(mimeTypes().first())||row>rows.size())return false;
        const auto bytes=data->data(mimeTypes().first());if(bytes.isEmpty()||bytes.size()>1024||!store)return false;
        const auto payload=QJsonDocument::fromJson(bytes).object();if(payload.value("collection").toString()!=store->collectionId())return false;
        const auto id=payload.value("id").toString();if(id.isEmpty()||id.size()>128)return false;QVariantMap source;
        for(const auto &item:rows)if(item.toMap().value("id")==id){source=item.toMap();break;}
        if(source.isEmpty())return false;
        if(parent.isValid()){
            const auto target=parent.data(Qt::UserRole).toMap();
            return target.value("kind")=="group"&&source.value("kind")=="link"&&target.value("id")!=id;
        }
        if(row>=0&&row<rows.size()){
            const auto target=rows[row].toMap();if(target.value("id")==id)return false;
            if(source.value("kind")=="group"&&!target.value("parent").toString().isEmpty())return false;
        }
        return true;
    }
    bool dropMimeData(const QMimeData *data,Qt::DropAction action,int row,int,const QModelIndex &parent)override{
        if(action==Qt::IgnoreAction)return true;if(!canDropMimeData(data,action,row,0,parent))return false;
        const auto bytes=data->data(mimeTypes().first());
        const auto id=QJsonDocument::fromJson(bytes).object().value("id").toString();QString group,before;
        if(parent.isValid()){
            const auto target=parent.data(Qt::UserRole).toMap();group=(target.value("kind")=="group"?target.value("id"):target.value("parent")).toString();
        }else if(row>=0&&row<rows.size()){
            const auto target=rows[row].toMap();group=target.value("parent").toString();before=target.value("id").toString();
        }
        for(const auto &item:rows)if(item.toMap().value("id")==id&&item.toMap().value("kind")=="group"){
            if(parent.isValid())before=parent.data(Qt::UserRole).toMap().value("id").toString();group.clear();break;
        }
        return store&&store->move(id,group,before);
    }
    void reload(const QVariantList &next){
        QSet<QString> keys;
        for(const auto &entry:next)keys.insert(entry.toMap().value("id").toString());
        for(int row=rows.size()-1;row>=0;--row)if(!keys.contains(rows[row].toMap().value("id").toString())){
            beginRemoveRows({},row,row);rows.removeAt(row);endRemoveRows();
        }
        for(int row=0;row<next.size();++row){
            if(row>=rows.size()){beginInsertRows({},row,next.size()-1);for(int i=row;i<next.size();++i)rows.append(next[i]);endInsertRows();break;}
            if(rows[row].toMap().value("id")!=next[row].toMap().value("id")){
                int found=row+1;while(found<rows.size()&&rows[found].toMap().value("id")!=next[row].toMap().value("id"))++found;
                if(found<rows.size()){beginMoveRows({},found,found,{},row);rows.move(found,row);endMoveRows();}
                else {beginInsertRows({},row,row);rows.insert(row,next[row]);endInsertRows();}
            }
            if(rows[row]!=next[row]){rows[row]=next[row];emit dataChanged(index(row),index(row));}
        }
    }
};
class BookmarkDelegate final:public QStyledItemDelegate {
public:
    BookmarkDelegate(MenuList *view,BookmarkModel *model,QWidget *host,AppMenu *menu):QStyledItemDelegate(view),m_view(view),m_model(model),m_host(host),m_menu(menu){
        connect(view,&MenuList::pointerRowChanged,this,[this]{if(m_editor&&m_editorIndex.isValid())setEditorData(m_editor,m_editorIndex);});
    }
    void setOpenHandler(std::function<void(const QModelIndex &)> handler){m_open=std::move(handler);}
    void setRenameHandler(std::function<void(const QModelIndex &)> handler){m_rename=std::move(handler);}
    QSize sizeHint(const QStyleOptionViewItem &,const QModelIndex &index)const override{
        const auto entry=index.data(Qt::UserRole).toMap();const int name=QFontMetrics(Theme::font(Theme::bodyFontPixels())).horizontalAdvance(entry.value("name").toString());
        const int chrome=2*AppMenu::contentInset()+Theme::dp(28+22+28+2*Theme::iconTextSpacing+4*Theme::controlSpacing)+Theme::treeIndentation()*entry.value("depth").toInt();
        const int extra=m_open&&(entry.value("kind")!="group"||entry.value("id")=="system-computer")&&!entry.value("protected").toBool()?Theme::dp(28+Theme::iconTextSpacing):0;
        return {name+chrome+extra+(entry.value("parent")=="system-computer"?FileDelegate::volumeCaptionWidth()-Theme::dp(28):0),Theme::menuRowHeight()};
    }
    void paint(QPainter *p,const QStyleOptionViewItem &option,const QModelIndex &index)const override{
        p->save();p->setClipRect(option.rect);
        PixelPaint::menuRow(*p,Theme::menuRowBounds(option.rect),m_view->selectionPainted(index),m_view->pointerOver(index),PixelPaint::RowSpacing::Menu);
        const auto entry=index.data(Qt::UserRole).toMap();const Slots geometry(option.rect,entry.value("depth").toInt(),entry.value("parent")=="system-computer",entry.value("name").toString(),bool(m_open)&&(entry.value("kind")!="group"||entry.value("id")=="system-computer"),!entry.value("protected").toBool());
        const bool group=entry.value("kind")=="group";
        const auto path=group?(entry.value("id")=="system-computer"?QString("@computer"):QString()):entry.value("path").toString();
        const auto artwork=SystemFileIcons::instance()->request(path,group||entry.value("folder").toBool(),qCeil(geometry.icon.width()*p->device()->devicePixelRatioF()));
        if(artwork.isNull())Icons::file(*p,geometry.icon,group||entry.value("folder").toBool(),entry.value("name").toString());
        else {const auto size=QSizeF(artwork.size()).scaled(geometry.icon.size(),Qt::KeepAspectRatio);p->drawImage(QRectF(QRectF(geometry.icon).center()-QPointF(size.width()/2,size.height()/2),size),artwork);}
        if(!m_view->isPersistentEditorOpen(index)){
            p->setFont(Theme::font(Theme::bodyFontPixels()));p->setPen(Theme::text);
            p->drawText(geometry.label,Qt::AlignVCenter,p->fontMetrics().elidedText(entry.value("name").toString(),Qt::ElideMiddle,geometry.label.width()));
            if(group)Icons::paint(*p,geometry.disclosure.adjusted(Theme::dp(6),Theme::dp(6),-Theme::dp(6),-Theme::dp(6)),entry.value("expanded").toBool()?"chevron":"chevron-right");
            if(!geometry.open.isEmpty()&&(entry.value("parent")=="system-computer"||m_view->pointerOver(index)))Icons::paint(*p,actionGlyphBounds(geometry.open,100),"restore");
            if(!entry.value("protected").toBool()&&m_view->pointerOver(index))Icons::paint(*p,actionGlyphBounds(geometry.remove,removeGlyphScale),"close-action");
        }
        auto capacity=geometry.capacity;
        if(!capacity.isEmpty())if(auto *editor=m_view->indexWidget(index))if(auto *label=editor->findChild<QLabel *>("bookmarkName")){
            const int gap=Theme::dp(Theme::iconTextSpacing);int end=editor->width();
            for(auto *button:editor->findChildren<QAbstractButton *>(QString(),Qt::FindDirectChildrenOnly))if(button->isVisible()&&button->objectName()!="toggleBookmarkGroup")end=qMin(end,button->x());
            capacity=QRect(label->geometry().right()+1+gap,0,qMax(0,end-label->geometry().right()-1-2*gap),editor->height()).translated(option.rect.topLeft());
        }
        if(!capacity.isEmpty())FileDelegate::paintVolume(*p,capacity,entry.value("volumeAvailable").toLongLong(),entry.value("volumeTotal").toLongLong(),100,m_view->selectionPainted(index)||m_view->pointerOver(index));
        p->restore();
    }
    QWidget *createEditor(QWidget *parent,const QStyleOptionViewItem &,const QModelIndex &index)const override{
        auto *row=new QWidget(parent);row->setObjectName("bookmarkRowEditor");
        auto *label=new QLabel(row);label->setObjectName("bookmarkName");label->setFont(Theme::font(Theme::bodyFontPixels()));label->setAttribute(Qt::WA_TransparentForMouseEvents);label->setAlignment(Qt::AlignVCenter);
        label->setMinimumWidth(0);label->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
        auto *layout=new QHBoxLayout(row);layout->setContentsMargins(0,0,0,0);layout->setSpacing(Theme::dp(bookmarkCommandSpacing));layout->addWidget(label,1);layout->addStretch(0);
        const auto entry=m_model->rows[index.row()].toMap();const auto id=entry.value("id").toString();
        m_editor=row;m_editorIndex=index;const auto store=m_model->store;
        if(entry.value("kind")=="group"){
            auto *toggle=new QAction(row);auto *button=new ActionButton(toggle,entry.value("expanded").toBool()?"chevron":"chevron-right",0,row,ActionButton::Appearance::Plain,ActionButton::Density::Compact);
            toggle->setParent(button);
            button->setObjectName("toggleBookmarkGroup");
            connect(toggle,&QAction::triggered,row,[id,store]{if(store)store->toggle(id);});
        }
        return row;
    }
    void setEditorData(QWidget *editor,const QModelIndex &index)const override{
        const auto entry=index.data(Qt::UserRole).toMap();auto *label=editor->findChild<QLabel *>("bookmarkName");const Slots geometry(editor->rect(),entry.value("depth").toInt(),entry.value("parent")=="system-computer",entry.value("name").toString(),bool(m_open)&&(entry.value("kind")!="group"||entry.value("id")=="system-computer"),!entry.value("protected").toBool());
        if(auto *input=editor->findChild<QLineEdit *>("bookmarkRename")){
            input->setGeometry(geometry.label.left(),0,geometry.remove.right()+1-geometry.label.left(),editor->height());return;
        }
        auto *remove=editor->findChild<QAbstractButton *>("removeBookmark");
        const bool showRemove=!entry.value("protected").toBool()&&m_view->pointerOver(index);
        if(showRemove&&!remove){
            auto *action=new QAction(editor);action->setToolTip(text(u"\u79fb\u9664\u6536\u85cf"));
            auto *button=new ActionButton(action,"close-action",0,editor,ActionButton::Appearance::Plain,ActionButton::Density::Compact);action->setParent(button);remove=button;
            button->setObjectName("removeBookmark");button->setGlyphScale(removeGlyphScale);button->setOnInteractiveRow(true);
            button->setConfirmationText(text(u"\u786e\u8ba4\u5220\u9664"));editor->layout()->addWidget(button);
            const auto store=m_model->store;const QPointer<QWidget> host=m_host;const auto id=entry.value("id").toString();
            connect(action,&QAction::triggered,button,[id,host,store]{
                if(host&&store&&!store->remove(id))AppToast::show(host,text(u"\u65e0\u6cd5\u4fdd\u5b58\u6536\u85cf"),AppToast::Level::Error);
            });
        }else if(!showRemove&&remove){retireRowAction(remove);remove=nullptr;}
        if(remove)remove->show();
        auto *alias=editor->findChild<QAbstractButton *>("renameBookmark");
        const bool showAlias=bool(m_rename)&&entry.value("id")!="system-computer"&&entry.value("parent")!="system-computer"&&m_view->pointerOver(index);
        if(showAlias&&!alias){
            auto *action=new QAction(editor);action->setToolTip(text(u"\u8bbe\u7f6e\u522b\u540d"));
            auto *button=new ActionButton(action,"rename",0,editor,ActionButton::Appearance::Plain,ActionButton::Density::Compact);action->setParent(button);alias=button;
            button->setObjectName("renameBookmark");button->setOnInteractiveRow(true);
            auto *layout=static_cast<QHBoxLayout *>(editor->layout());layout->insertWidget(remove?layout->count()-1:layout->count(),button);
            const QPersistentModelIndex stable=index;const auto rename=m_rename;
            connect(action,&QAction::triggered,button,[stable,rename]{if(stable.isValid())rename(stable);});
        }else if(!showAlias&&alias){retireRowAction(alias);alias=nullptr;}
        if(alias)alias->show();
        auto *openButton=dynamic_cast<ActionButton *>(editor->findChild<QAbstractButton *>("openBookmarkInNewWindow"));
        const bool showOpen=m_open&&(entry.value("kind")!="group"||entry.value("id")=="system-computer")&&(entry.value("parent")=="system-computer"||m_view->pointerOver(index));
        if(showOpen&&!openButton){
            auto *action=new QAction(editor);action->setToolTip(text(u"\u5728\u65b0\u7a97\u53e3\u6253\u5f00"));
            openButton=new ActionButton(action,"restore",0,editor,ActionButton::Appearance::Plain,ActionButton::Density::Compact);action->setParent(openButton);
            openButton->setObjectName("openBookmarkInNewWindow");openButton->setOnInteractiveRow(true);
            auto *layout=static_cast<QHBoxLayout *>(editor->layout());layout->insertWidget(2,openButton);
            const QPersistentModelIndex stable=index;const auto open=m_open;
            connect(action,&QAction::triggered,openButton,[stable,open]{if(stable.isValid())open(stable);});
        }else if(!showOpen&&openButton){
            retireRowAction(openButton);openButton=nullptr;
        }
        if(openButton)openButton->show();
        label->setText(index.data().toString());
        auto *layout=static_cast<QHBoxLayout *>(editor->layout());layout->setContentsMargins(geometry.label.left(),0,0,0);layout->setSpacing(Theme::dp(bookmarkCommandSpacing));
        const bool volume=entry.value("parent")=="system-computer";label->setSizePolicy(volume?QSizePolicy::Preferred:QSizePolicy::Ignored,QSizePolicy::Preferred);label->setMaximumWidth(volume?geometry.label.width():QWIDGETSIZE_MAX);layout->setStretch(0,volume?0:1);layout->setStretch(1,volume?1:0);layout->activate();
        label->setText(label->fontMetrics().elidedText(index.data().toString(),Qt::ElideMiddle,label->width()));label->setToolTip(index.data(Qt::ToolTipRole).toString());
        if(auto *toggle=dynamic_cast<ActionButton *>(editor->findChild<QAbstractButton *>("toggleBookmarkGroup"))){toggle->setGeometry(geometry.disclosure);toggle->setGlyph(entry.value("expanded").toBool()?"chevron":"chevron-right");}
    }
    void setModelData(QWidget *,QAbstractItemModel *,const QModelIndex &)const override{}
    void updateEditorGeometry(QWidget *editor,const QStyleOptionViewItem &option,const QModelIndex &index)const override{
        const auto entry=index.data(Qt::UserRole).toMap();editor->setGeometry(option.rect);const Slots geometry(editor->rect(),entry.value("depth").toInt(),entry.value("parent")=="system-computer",entry.value("name").toString(),bool(m_open)&&(entry.value("kind")!="group"||entry.value("id")=="system-computer"),!entry.value("protected").toBool());
        setEditorData(editor,index);
    }
private:
    MenuList *m_view;BookmarkModel *m_model;
    QPointer<QWidget> m_host;QPointer<AppMenu> m_menu;
    std::function<void(const QModelIndex &)> m_open;
    std::function<void(const QModelIndex &)> m_rename;
    mutable QPointer<QWidget> m_editor;
    mutable QPersistentModelIndex m_editorIndex;
};
MenuList *buildBookmarkList(AppMenu *menu,QWidget *body,QVBoxLayout *layout,QWidget *host,FileBookmarks *collection,
    const std::function<void(const QString &,bool)> &activate,const std::function<void(const QString &,bool)> &openInNewWindow,
    BookmarkMenuOptions options,const QVariantList &rows){
    const QPointer<QWidget> owner=host;const QPointer<FileBookmarks> store=collection;
    auto *view=new MenuList(body);view->setObjectName("fileBookmarksList");
    if(options.visibleRows>0)view->setVisibleRowLimit(options.visibleRows);
    view->setDragDropMode(QAbstractItemView::InternalMove);view->setDefaultDropAction(Qt::MoveAction);view->setDropIndicatorShown(true);
    view->setSelectionPaintPolicy(MenuList::SelectionPaintPolicy::TransientPointer);
    auto *model=new BookmarkModel(store,view);view->setModel(model);auto *delegate=new BookmarkDelegate(view,model,host,menu);view->setItemDelegate(delegate);layout->addWidget(view);
    if(store->includesSystemLocations()){
      QObject::connect(FileVolumes::instance(),&FileVolumes::changed,model,[model,view](const QStringList &){
        if(!view->isVisible())return;for(int row=0;row<model->rowCount();++row)if(model->rows[row].toMap().value("parent")=="system-computer")emit model->dataChanged(model->index(row,0),model->index(row,0),{Qt::UserRole});
    });
      FileVolumes::instance()->refresh(false);
    }
    QObject::connect(SystemFileIcons::instance(),&SystemFileIcons::changed,view->viewport(),[view]{if(view->isVisible())view->viewport()->update();});
    QObject::connect(view->selectionModel(),&QItemSelectionModel::currentChanged,view,[view](const QModelIndex &index){view->activate(index);});
    const auto open=[menu,model,activate,openInNewWindow,tabOpen=options.openInNewTab,owner,store](const QModelIndex &index,int separate){
        const auto destination=separate==2?tabOpen:separate?openInNewWindow:activate;
        if(!menu->isVisible()||!index.isValid())return;const auto row=model->rows[index.row()].toMap();if(row.value("kind")=="group"){
            if(separate&&row.value("id")=="system-computer"&&owner&&destination){
                menu->close();destination({},true);
            }
            return;
        }
        const auto path=row.value("path").toString();menu->close();if(!owner)return;
        if(auto *previous=owner->findChild<QObject *>("bookmarkActivation",Qt::FindDirectChildrenOnly))delete previous;
        auto *operation=new QObject(owner);operation->setObjectName("bookmarkActivation");
        FileShellCommands::inspectEntry(path,operation,[owner,operation,row,path,destination,store](const QVariantMap &result){
            operation->deleteLater();if(!owner)return;
            if(result.value("ok").toBool()){if(destination)destination(path,result.value("folder").toBool());return;}
            const auto message=result.value("missing").toBool()?text(u"\u6b64\u4f4d\u7f6e\u5df2\u4e0d\u5b58\u5728\uff1a\n"):
                text(u"\u6682\u65f6\u65e0\u6cd5\u8bbf\u95ee\u6b64\u4f4d\u7f6e\uff0c\u8bf7\u68c0\u67e5\u8fde\u63a5\u6216\u8bbf\u95ee\u6743\u9650\uff1a\n");
            AppDialog::choice(owner,text(u"\u65e0\u6cd5\u6253\u5f00\u6b64\u4f4d\u7f6e"),message+QDir::toNativeSeparators(path),
                text(u"\u91cd\u65b0\u66ff\u6362"),[owner,row,store,destination]{if(!owner||!store)return;
                    const bool folder=row.value("folder").toBool();const auto title=text(u"\u91cd\u65b0\u66ff\u6362\u6536\u85cf");
                    AppDialog::selectPaths(owner,folder?AppDialog::FileSelection::Directory:AppDialog::FileSelection::OpenFile,title,{},{},
                        [owner,row,store,destination,folder](const QStringList &paths){if(!owner||!store||paths.isEmpty())return;const auto chosen=paths.first();
                    if(!store->replace(row.value("id").toString(),{chosen,QFileInfo(chosen).fileName(),folder})){
                        AppToast::show(owner,text(u"\u65e0\u6cd5\u4fdd\u5b58\u6536\u85cf"),AppToast::Level::Error);return;
                    }
                    FileShellCommands::inspectEntry(chosen,owner,[owner,chosen,destination](const QVariantMap &replacement){
                        if(!owner)return;
                        if(replacement.value("ok").toBool()){if(destination)destination(chosen,replacement.value("folder").toBool());}
                        else AppToast::show(owner,text(u"\u65e0\u6cd5\u8bbf\u95ee\u66ff\u6362\u540e\u7684\u6536\u85cf"),AppToast::Level::Error);
                    });
                    });
                },text(u"\u53d6\u6d88"),[]{});
        });
    };
    if(openInNewWindow)delegate->setOpenHandler([open](const QModelIndex &index){open(index,true);});
    const auto activateEntry=[open](const QModelIndex &index){open(index,false);};
    QObject::connect(view,&QAbstractItemView::clicked,menu,[store,activateEntry](const QModelIndex &index){
        if(!index.isValid())return;const auto entry=index.data(Qt::UserRole).toMap();
        if(entry.value("kind")=="group"){if(store)store->toggle(entry.value("id").toString());}
        else activateEntry(index);
    });
    QObject::connect(view,&QAbstractItemView::activated,menu,activateEntry);
    if(options.openInNewTab)FolderTabHint::install(view,BrowserHints::Kind::MenuTabs,[view](const QModelIndex &index){const auto row=index.data(Qt::UserRole).toMap();auto target=Slots(view->visualRect(index),row.value("depth").toInt(),row.value("parent")=="system-computer",row.value("name").toString()).label;target.setWidth(qMin(target.width(),QFontMetrics(Theme::font(Theme::bodyFontPixels()),view).horizontalAdvance(index.data().toString())));return target;});
    if(options.openInNewTab)QObject::connect(view,&MenuList::middleClicked,menu,[open](const QModelIndex &index){
        const auto row=index.data(Qt::UserRole).toMap();if(row.value("folder").toBool()||row.value("id")=="system-computer")open(index,2);
    });
    const auto rename=[view,owner,store](const QModelIndex &index){if(owner&&store)beginRename(view,index,owner,store);};
    if(options.aliases)delegate->setRenameHandler(rename);
    view->setContextMenuPolicy(Qt::CustomContextMenu);
    QObject::connect(view,&QWidget::customContextMenuRequested,menu,[view,menu,owner,rename,open,openInNewWindow,aliases=options.aliases](QPoint point){
        const QPersistentModelIndex index=view->indexAt(point);if(!index.isValid())return;
        const auto row=index.data(Qt::UserRole).toMap();
        const bool computer=row.value("id")=="system-computer";
        const bool allowAlias=!computer&&(aliases||row.value("kind")=="group");
        const auto path=row.value("path").toString();const bool allowCopy=row.value("kind")!="group"&&!path.isEmpty();
        if(!allowAlias&&!openInNewWindow&&!allowCopy)return;
        AppMenu options(menu);options.setDismissalGuard(view->viewport());QAction *alias=nullptr;if(allowAlias)alias=options.addAction(text(u"\u8bbe\u7f6e\u522b\u540d"));
        view->setContextTarget(index,&options);
        if(alias){alias->setIcon(Icons::glyph("rename"));alias->setProperty("glyph","rename");options.presentCommand(alias);}
        QAction *newWindow=nullptr;
        if(openInNewWindow&&(computer||row.value("kind")!="group")){
            newWindow=options.addAction(UiText::text("Open in new window"));newWindow->setObjectName("openInNewWindow");
            newWindow->setIcon(Icons::glyph("restore"));newWindow->setProperty("glyph","restore");options.presentCommand(newWindow);
        }
        QAction *copy=nullptr;if(allowCopy){copy=options.addAction(text(u"\u590d\u5236\u8def\u5f84"));copy->setObjectName("copyBookmarkPath");copy->setProperty("glyph","link");options.presentCommand(copy);}
        const auto chosen=options.exec(view->viewport()->mapToGlobal(point));
        if(!index.isValid())return;if(alias&&chosen==alias)rename(index);else if(newWindow&&chosen==newWindow)open(index,true);
        else if(copy&&chosen==copy&&owner){QApplication::clipboard()->setText(FileOperations::clipboardPaths({path}));AppToast::show(owner,text(u"\u8def\u5f84\u590d\u5236\u6210\u529f"),AppToast::Level::Success);}
    });
    model->reload(rows);if(options.inputAnchor)menu->setInputAnchor(options.inputAnchor);return view;
}

}
AppMenu *showFileBookmarksMenu(QWidget *host,QWidget *anchor,std::function<void(const QString &,bool)> activate,std::function<void(const QString &,bool)> openInNewWindow,std::function<void(const QString &)> bookmarkCurrent,FileBookmarks *collection,BookmarkMenuOptions options){
    const QPointer<FileBookmarks> store=collection?collection:FileBookmarks::instance();
    auto *menu=new AppMenu(host);QObject::connect(store,&QObject::destroyed,menu,&QWidget::close);menu->setObjectName("fileBookmarksMenu");menu->setToggleAnchor(anchor);
    QObject::connect(menu,&QMenu::aboutToHide,menu,&QObject::deleteLater);
    auto *body=new QWidget(menu);auto *layout=AppMenu::contentLayout(body);layout->setSpacing(0);
    QAction *addGroupAction=nullptr;
    auto *header=new QWidget(body);auto *commands=new WrapLayout(header,WrapLayout::Purpose::Commands);commands->setContentsMargins(0,0,0,0);commands->setDesignItemSpacing(bookmarkCommandSpacing);layout->addWidget(header);
    if(options.groups){addGroupAction=new QAction(body);addGroupAction->setToolTip(text(u"\u6dfb\u52a0\u5206\u7ec4"));
        auto *addGroup=new ActionButton(addGroupAction,"plus",0,header,ActionButton::Appearance::Plain);addGroup->setObjectName("addBookmarkGroup");commands->addWidget(addGroup);}
    auto *currentAction=new QAction(options.currentLabel.isEmpty()?text(u"\u6536\u85cf\u5f53\u524d\u9875\u9762"):options.currentLabel,header);currentAction->setEnabled(bool(bookmarkCurrent));
    auto *current=new ActionButton(currentAction,"star",0,header,ActionButton::Appearance::Plain);current->setObjectName("bookmarkCurrentDirectory");current->setLabelRevealOnHover(true);commands->addWidget(current);
    if(options.copyAddress){
        auto *action=new QAction(header);action->setToolTip(text(u"\u590d\u5236\u5730\u5740"));
        auto *copy=new ActionButton(action,"copy",0,header,ActionButton::Appearance::Plain);
        // The copy artwork fills its source canvas; paste has a 20% inset.
        // Match their visible ink while retaining the same command hit target.
        copy->setGlyphSlotEnabled(true);copy->setGlyphScale(80);
        copy->setObjectName("copyBookmarkAddress");copy->setProperty("wrapRightAligned",true);commands->addWidget(copy);
        QObject::connect(action,&QAction::triggered,menu,options.copyAddress);
    }
    if(options.pasteAddress){
        auto *action=new QAction(header);action->setToolTip(text(u"\u7c98\u8d34\u5e76\u8fdb\u5165"));
        auto *paste=new ActionButton(action,"paste",0,header,ActionButton::Appearance::Plain);
        paste->setObjectName("pasteBookmarkAddress");paste->setProperty("wrapRightAligned",true);commands->addWidget(paste);
        QObject::connect(action,&QAction::triggered,menu,options.pasteAddress);
    }
    QAction *quickAction=nullptr;
    if(store->includesSystemLocations()){
      quickAction=new QAction(header);quickAction->setToolTip(text(u"\u5feb\u901f\u8bbf\u95ee"));quickAction->setObjectName("toggleQuickAccessAction");quickAction->setCheckable(true);
      auto *quick=new ActionButton(quickAction,"more",0,header,ActionButton::Appearance::Plain);quick->setObjectName("toggleQuickAccess");quick->setProperty("wrapRightAligned",true);commands->addWidget(quick);
      QObject::connect(quickAction,&QAction::triggered,menu,[host,quickAction,store](bool enabled){
        if(!store->setQuickAccessEnabled(enabled)){
            quickAction->setChecked(store->quickAccessEnabled());
            AppToast::show(host,text(u"\u65e0\u6cd5\u4fdd\u5b58\u5feb\u901f\u8bbf\u95ee"),AppToast::Level::Error);
        }
      });
    }
    QObject::connect(currentAction,&QAction::triggered,menu,[menu,current,bookmarkCurrent,store,groupsEnabled=options.groups]{
        if(!bookmarkCurrent)return;if(!groupsEnabled||store->defaultPlacement()==FileBookmarks::DefaultPlacement::Ungrouped){bookmarkCurrent({});return;}const auto groups=store->userGroups();
        if(groups.size()<2){bookmarkCurrent({});return;}
        auto *choices=new AppMenu(menu);QObject::connect(choices,&QMenu::aboutToHide,choices,&QObject::deleteLater);
        for(const auto &item:groups){const auto group=item.toMap();auto *action=choices->addAction(group.value("name").toString());choices->presentCommand(action);
            QObject::connect(action,&QAction::triggered,menu,[bookmarkCurrent,id=group.value("id").toString()]{bookmarkCurrent(id);});}
        choices->popup(current->mapToGlobal(QPoint(0,current->height())));
    });
    const QPointer<QWidget> owner=host;
    const auto refresh=[menu,body,layout,owner,store,activate,openInNewWindow,options,quickAction]{
        const auto rows=store?store->rows():QVariantList{};const bool populated=!rows.isEmpty();
        auto *empty=body->findChild<QLabel *>("emptyBookmarksMessage");
        if(options.emptyMessage&&!populated&&!empty){empty=new QLabel(text(u"\u6682\u65e0\u6536\u85cf"),body);empty->setObjectName("emptyBookmarksMessage");empty->setFont(Theme::font(Theme::bodyFontPixels()));layout->insertWidget(0,empty);}
        else if(empty&&(populated||!options.emptyMessage)){layout->removeWidget(empty);empty->hide();empty->setObjectName("retiringEmptyBookmarkMessage");empty->deleteLater();empty=nullptr;}
        auto *view=body->findChild<MenuList *>("fileBookmarksList");
        if(populated&&!view)view=buildBookmarkList(menu,body,layout,owner,store,activate,openInNewWindow,options,rows);
        else if(view&&!populated){layout->removeWidget(view);view->hide();view->setObjectName("retiringBookmarkList");view->deleteLater();view=nullptr;if(options.inputAnchor)menu->setInputAnchor(options.inputAnchor);}
        else if(view)static_cast<BookmarkModel *>(view->model())->reload(rows);
        if(empty)empty->setVisible(!populated);if(view){view->show();view->updateGeometry();}
        if(options.inputAnchor)menu->setInputAnchor(options.inputAnchor);
        bool quickVisible=false;for(const auto &item:rows)if(item.toMap().value("id")=="system-quick"){quickVisible=true;break;}
        if(quickAction)quickAction->setChecked(quickVisible);
        if(menu->isVisible())menu->refreshContentLayout();
    };
    QObject::connect(store,&FileBookmarks::changed,menu,refresh);
    if(addGroupAction)QObject::connect(addGroupAction,&QAction::triggered,menu,[body,owner,store]{
        QSet<QString> before;for(const auto &item:store->userGroups())before.insert(item.toMap().value("id").toString());
        if(!store->addGroup(text(u"\u65b0\u5206\u7ec4"))){if(owner)AppToast::show(owner,text(u"\u65e0\u6cd5\u4fdd\u5b58\u5206\u7ec4"),AppToast::Level::Error);return;}
        auto *view=body->findChild<MenuList *>("fileBookmarksList");if(!view||!owner)return;
        for(int row=0;row<view->model()->rowCount();++row){const auto index=view->model()->index(row,0);const auto entry=index.data(Qt::UserRole).toMap();
            if(entry.value("kind")=="group"&&!entry.value("system").toBool()&&!before.contains(entry.value("id").toString())){beginRename(view,index,owner,store);break;}
        }
    });
    refresh();menu->addContentWidget(body);
    if(options.dropDownAnchor)menu->setDropDownAnchor(options.dropDownAnchor,true);
    if(options.inputAnchor)menu->setInputAnchor(options.inputAnchor);
    auto *placement=options.dropDownAnchor?options.dropDownAnchor:anchor;
    menu->popup(placement->mapToGlobal(QPoint(0,placement->height())));return menu;
}
