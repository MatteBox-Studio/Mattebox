#include "files_page.h"
#include "runtime/file_shell_commands.h"
#include "../controls/action_button.h"
#include "../controls/check_box.h"
#include "runtime/runtime_paths.h"
#include "../controls/app_menu.h"
#include "../controls/app_toast.h"
#include "../controls/menu_list.h"
#include "../models/local_files.h"
#include "../windows/window_folder_tabs.h"
#include "../theme/theme.h"
#include "../theme/icons.h"
#include <QAbstractListModel>
#include <QVBoxLayout>
#include <QLabel>
#include <QPointer>
#include <QSet>
#include <QSignalBlocker>
#include <QScopedValueRollback>
#include <QScrollBar>
#include <QStandardItemModel>
#include <QDir>
#include <QFileInfo>
#ifdef Q_OS_WIN
#include <windows.h>
#endif

namespace {
QString label(const QVariantMap &row){
    return row.value("displayTitle",row.value("title")).toString();
}
QList<QAction *> appendCommands(AppMenu *menu,const QVariantList &rows,const std::function<void(QAction *,const QVariantMap &)> &configure){
    QList<QAction *> actions;
    for(const auto &value:rows){const auto row=value.toMap();const auto children=row.value("children").toList();
        QAction *action=nullptr;
        if(children.isEmpty()&&row.value("groupPath").toStringList().isEmpty())action=menu->addAction(label(row));
        else {auto *child=menu->addSubMenu(label(row));action=child->menuAction();appendCommands(child,children,configure);
            if(children.isEmpty()&&row.value("pending").toBool()){auto *loading=child->addAction(QString::fromUtf16(u"\u6b63\u5728\u8bfb\u53d6\u53ef\u7528\u547d\u4ee4\u2026"));loading->setObjectName("pendingNativeCommands");loading->setEnabled(false);child->presentCommand(loading);}}
        const bool openWith=row.value("openWith").toBool()&&!row.value("groupPath").toStringList().isEmpty();
        action->setIcon(Icons::shellCommandIcon(row));
        action->setProperty("reserveMenuIconSlot",true);
        if(openWith)action->setProperty("glyph","more");
        else if(row.value("applicationCommand").toBool())action->setProperty("glyph",row.value("glyph"));
        action->setProperty("openWithCommand",openWith);
        ActionButton::setCommandPending(action,row.value("pending").toBool());
        action->setData(row.value("id"));action->setEnabled(row.value("enabled",true).toBool());
        action=menu->presentCommand(action);
        if(configure)configure(action,row);actions.append(action);
    }
    return actions;
}
bool mergeCommandChildren(AppMenu *menu,const QVariantList &rows,const std::function<void(QAction *,const QVariantMap &)> &configure){
    bool changed=false;
    for(const auto &value:rows){
        const auto row=value.toMap();const auto id=row.value("id").toString();QAction *existing=nullptr;
        for(auto *action:menu->actions())if(action->property("menuRowId").toString()==id){existing=action;break;}
        if(!existing){appendCommands(menu,{row},configure);changed=true;continue;}
        if(!row.value("openWith").toBool()){
            const auto icon=Icons::nativeMenuIcon(row);
            if(!icon.isNull()){menu->updateCommandArtwork(id,icon);}
        }
        // Pending branches own their asynchronous resolver; it replaces the
        // placeholder and publishes the complete current branch itself.
        if(auto *child=dynamic_cast<AppMenu *>(existing->menu())){
            if(child->findChild<QAction *>("pendingNativeCommands"))continue;
            if(mergeCommandChildren(child,row.value("children").toList(),configure)){child->refreshContentLayout();changed=true;}
        }
    }
    return changed;
}
QVariantList selectableRows(FileShellCommands *owner,bool includeSpecial){
    QVariantList common,special;
    for(const auto &value:owner->choices(includeSpecial)){
        auto row=value.toMap();
        if(row.value("id").toString()==FileShellCommands::applicationCommandId("openInNewWindow"))
            row.insert("children",QVariantList{QVariantMap{{"id","@open-on-hover"},{"title",QString::fromUtf16(u"\u60ac\u505c\u6761\u76ee\u65f6\u663e\u793a\u6309\u94ae")}}});
        if(row.value("applicationCommand").toBool()||row.value("openWith").toBool()||row.value("commonChoice").toBool())common.append(row);
        else special.append(row);
    }
    if(!special.isEmpty()){common.append(QVariantMap{{"id","@special-command-separator"},{"separator",true}});common.append(special);}
    return common;
}
class CommandModel final:public QAbstractListModel {
    FileShellCommands *m_owner;
    QVariantList m_rows,m_commonSnapshot,m_fullSnapshot;
    bool m_includeSpecial=false;
    bool m_hasSnapshot=false;
    bool m_completeSnapshot=false;
    void refreshArtwork(QVariantList &snapshot,const QVariantList &current){
        QHash<QString,QVariantMap> byId;for(const auto &value:current){const auto row=value.toMap();byId.insert(row.value("id").toString(),row);}
        for(auto &value:snapshot){auto row=value.toMap();const auto fresh=byId.value(row.value("id").toString());
            auto artwork=fresh;FileShellCommands::fillMissingArtwork(artwork,row);
            for(const auto *key:{"icon","themeIcons","parentIcons"})if(artwork.contains(key))row.insert(key,artwork.value(key));
            value=row;
        }
    }
    void reconcileRows(){
        const auto next=m_includeSpecial?m_fullSnapshot:m_commonSnapshot;QSet<QString> ids;
        for(const auto &value:next)ids.insert(value.toMap().value("id").toString());
        for(int row=m_rows.size()-1;row>=0;--row)if(!ids.contains(m_rows[row].toMap().value("id").toString())){beginRemoveRows({},row,row);m_rows.removeAt(row);endRemoveRows();}
        for(int row=0;row<next.size();++row){
            int found=row;while(found<m_rows.size()&&m_rows[found].toMap().value("id")!=next[row].toMap().value("id"))++found;
            if(found==m_rows.size()){beginInsertRows({},row,row);m_rows.insert(row,next[row]);endInsertRows();}
            else if(found!=row){beginMoveRows({},found,found,{},row);m_rows.move(found,row);endMoveRows();}
            if(m_rows[row]!=next[row]){m_rows[row]=next[row];emit dataChanged(index(row),index(row));}
        }
        if(!m_rows.isEmpty())emit dataChanged(index(0),index(m_rows.size()-1),{Qt::CheckStateRole});
    }
public:
    CommandModel(FileShellCommands *owner,QObject *parent,bool includeSpecial):QAbstractListModel(parent),m_owner(owner),m_includeSpecial(includeSpecial){
        connect(owner,&FileShellCommands::changed,this,[this]{
            if((!m_hasSnapshot&&m_owner->catalogueMetadataReady())||(!m_completeSnapshot&&m_owner->catalogueReady()))capture();
            else if(m_hasSnapshot){refreshArtwork(m_commonSnapshot,selectableRows(m_owner,false));refreshArtwork(m_fullSnapshot,selectableRows(m_owner,true));reconcile();}
        });
        if(owner->catalogueReady()||owner->catalogueMetadataReady())capture();
    }
    void capture(){m_commonSnapshot=selectableRows(m_owner,false);m_fullSnapshot=selectableRows(m_owner,true);m_hasSnapshot=true;m_completeSnapshot=m_owner->catalogueReady();reconcile();}
    void reconcile(){if(auto *view=qobject_cast<MenuList *>(parent()))view->withPreservedScroll([this]{reconcileRows();});else reconcileRows();}
    void setIncludeSpecial(bool enabled){if(enabled!=m_includeSpecial){m_includeSpecial=enabled;reconcile();}}
    Qt::ItemFlags flags(const QModelIndex &index)const override{
        if(!index.isValid())return Qt::NoItemFlags;const auto row=index.data(Qt::UserRole).toMap();
        if(row.value("separator").toBool())return Qt::NoItemFlags;
        return row.value("available").toBool()||m_owner->isChosen(row.value("id").toString())?Qt::ItemIsEnabled|Qt::ItemIsSelectable:Qt::NoItemFlags;
    }
    int rowCount(const QModelIndex &parent={})const override{return parent.isValid()?0:m_rows.size();}
    QVariant data(const QModelIndex &index,int role)const override{
        if(!index.isValid()||index.row()<0||index.row()>=m_rows.size())return {};
        const auto row=m_rows[index.row()].toMap();
        if(role==MenuList::SeparatorRole)return row.value("separator").toBool();
        if(row.value("separator").toBool())return {};
        if(role==Qt::DisplayRole)return label(row);
        if(role==Qt::DecorationRole)return Icons::shellCommandIcon(row);
        if(role==MenuList::SubmenuRole)return !row.value("children").toList().isEmpty();
        if(role==Qt::UserRole)return row;
        if(role==Qt::CheckStateRole)return m_owner->isChosen(row.value("id").toString())?Qt::Checked:Qt::Unchecked;
        return {};
    }
    bool toggle(const QModelIndex &index){
        const auto choice=index.data(Qt::UserRole).toMap();const auto id=choice.value("id").toString();
        return index.isValid()&&m_owner->setChosen(choice,!m_owner->isChosen(id));
    }
};
}
void FilesPage::syncSystemContext(){
    // A live context menu owns its captured selection until dismissal;
    // queued ordinary selection updates cannot replace it.
    if(m_pendingShellMenu)return;
    if(m_contextPreparation)return;
    if(m_shell){const auto paths=m_browser->selectedIds();m_shell->setContext(m_browser->directory(),paths,m_browser->folderFlags(paths));}
}
void FilesPage::showSystemMenu(){
    if(!m_shell)return;
    if(auto *existing=findChild<QMenu *>("systemCommandsMenu")){existing->close();existing->deleteLater();return;}
    syncSystemContext();
    m_shell->refreshCatalog();
    auto *anchor=ActionButton::currentTrigger();if(!anchor)anchor=static_cast<ActionButton *>(findChild<QAbstractButton *>("systemMenuActionButton"));
    if(!anchor)return;
    auto *menu=new AppMenu(this);menu->setObjectName("systemCommandsMenu");menu->setToggleAnchor(anchor);
    auto *body=new QWidget(menu);auto *layout=AppMenu::contentLayout(body);layout->setSpacing(0);
    auto *hint=new QLabel(QString::fromUtf16(u"\u52fe\u9009\u540e\u663e\u793a\u5230\u53f3\u952e\u83dc\u5355\u4e2d"),body);hint->setObjectName("systemCommandsHint");hint->setFont(Theme::font(Theme::auxiliaryFontPixels()));hint->setWordWrap(true);
    hint->setContentsMargins(Theme::dp(4),Theme::dp(4),Theme::dp(4),Theme::dp(6));layout->addWidget(hint);
    auto *special=new CheckBox(QString::fromUtf16(u"\u663e\u793a\u4e13\u7528\u6587\u4ef6\u7c7b\u578b\u547d\u4ee4"),body);special->setObjectName("includeSpecialShellCommands");
    special->setChecked(RuntimePaths::userData("fileBrowser/includeSpecialShellCommands").toBool());layout->addWidget(special);
    auto *view=new MenuList(body);view->setObjectName("systemCommandsList");
    auto *model=new CommandModel(m_shell,view,special->isChecked());view->setCommandModel(model,false);layout->addWidget(view);
    auto *empty=new QLabel(QString::fromUtf16(u"\u6ca1\u6709\u5176\u4ed6\u7cfb\u7edf\u83dc\u5355\u9879"),body);empty->setFont(Theme::font(Theme::bodyFontPixels()));layout->addWidget(empty);
    menu->addContentWidget(body);
    connect(view,&QAbstractItemView::clicked,menu,[this,model](const QModelIndex &index){if(!model->toggle(index))AppToast::show(this,QString::fromUtf16(u"\u65e0\u6cd5\u4fdd\u5b58\u83dc\u5355\u8bbe\u7f6e"),AppToast::Level::Error);});
    struct Preview {QPointer<AppMenu> menu;QPersistentModelIndex row,requested;bool changing=false,queued=false;};
    auto preview=std::make_shared<Preview>();
    const auto requestPreview=[this,menu,view,preview](const QModelIndex &index){
        if(preview->changing)return;
        preview->requested=index;
        if(preview->queued)return;
        preview->queued=true;
        QMetaObject::invokeMethod(menu,[this,menu,view,preview]{
        preview->queued=false;
        if(!menu->isVisible()||menu->property("dismissed").toBool())return;
        const QScopedValueRollback<bool> transition(preview->changing,true);
        const auto index=preview->requested;
        if(index.isValid()&&preview->row==index&&preview->menu&&preview->menu->isVisible())return;
        const auto retired=preview->menu;preview->menu.clear();preview->row=QPersistentModelIndex();
        if(retired){retired->close();retired->deleteLater();}
        if(!index.isValid()||view->verticalScrollBar()->isSliderDown()||!view->pointerOver(index))return;
        const auto children=index.data(Qt::UserRole).toMap().value("children").toList();if(children.isEmpty())return;
        auto *child=new AppMenu(menu);preview->menu=child;preview->row=index;child->setObjectName("systemCommandsSubmenu");
        if(children.first().toMap().value("id").toString()=="@open-on-hover"){
            auto *choices=new MenuList(child);choices->setObjectName("openInNewWindowOnHover");
            auto *options=new QStandardItemModel(choices);auto *option=new QStandardItem(children.first().toMap().value("title").toString());
            option->setCheckable(true);option->setCheckState(m_shell->showOpenOnHover()?Qt::Checked:Qt::Unchecked);options->appendRow(option);
            choices->setCommandModel(options,false);child->addContentWidget(choices);
            connect(m_shell,&FileShellCommands::changed,child,[this,option]{option->setCheckState(m_shell->showOpenOnHover()?Qt::Checked:Qt::Unchecked);});
            connect(choices,&QAbstractItemView::clicked,child,[this,option](const QModelIndex &){
                const bool checked=option->checkState()!=Qt::Checked;
                if(m_shell->setShowOpenOnHover(checked))option->setCheckState(checked?Qt::Checked:Qt::Unchecked);
                else AppToast::show(this,QString::fromUtf16(u"\u65e0\u6cd5\u4fdd\u5b58\u83dc\u5355\u8bbe\u7f6e"),AppToast::Level::Error);
            });
        }else appendCommands(child,children,{});
        const QPersistentModelIndex row(index);
        child->setContentAnchor(view->viewport(),[view,row]{return view->visualRect(row);});
        child->popup(view->viewport()->mapToGlobal(view->visualRect(index).topRight()));
        },Qt::QueuedConnection);
    };
    connect(view->verticalScrollBar(),&QScrollBar::sliderPressed,menu,[requestPreview]{requestPreview({});});
    connect(view,&MenuList::pointerEntered,menu,[view,requestPreview](const QModelIndex &index){
        if(!view->verticalScrollBar()->isSliderDown())requestPreview(index);
    });
    connect(menu,&QMenu::aboutToHide,menu,[menu]{menu->setProperty("dismissed",true);menu->deleteLater();});
    const QPointer<QWidget> target=anchor;
    const auto present=[this,menu,view,empty,target]{
        if(menu->property("dismissed").toBool()||!target)return;
        empty->setText(QString::fromUtf16(!m_shell->catalogueReady()&&!m_shell->catalogueFailed()?u"\u6b63\u5728\u8bfb\u53d6\u53ef\u7528\u547d\u4ee4\u2026":m_shell->catalogueFailed()&&!m_shell->catalogueReady()?u"\u65e0\u6cd5\u8bfb\u53d6\u7cfb\u7edf\u83dc\u5355\uff0c\u8bf7\u91cd\u65b0\u6253\u5f00":u"\u6ca1\u6709\u5176\u4ed6\u7cfb\u7edf\u83dc\u5355\u9879"));
        const bool populated=view->model()->rowCount()>0;view->setVisible(populated);empty->setVisible(!populated);view->updateGeometry();
        if(menu->isVisible()){view->withPreservedScroll([menu]{menu->refreshContentLayout();});return;}
        if(!isVisible()||!window()->isActiveWindow()){menu->deleteLater();return;}
        menu->popup(target->mapToGlobal(QPoint(0,target->height())));
    };
    connect(special,&QCheckBox::toggled,menu,[this,special,model,present,preview,view](bool checked){
        if(!RuntimePaths::setUserData("fileBrowser/includeSpecialShellCommands",checked)){const QSignalBlocker blocked(special);special->setChecked(!checked);AppToast::show(this,QString::fromUtf16(u"\u65e0\u6cd5\u4fdd\u5b58\u83dc\u5355\u8bbe\u7f6e"),AppToast::Level::Error);return;}
        const auto retired=preview->menu;preview->menu.clear();preview->row=QPersistentModelIndex();
        if(retired){retired->close();retired->deleteLater();}
        view->withPreservedScroll([&]{model->setIncludeSpecial(checked);present();});
    });
    connect(m_shell,&FileShellCommands::changed,menu,present);present();m_shell->refresh();
}
void FilesPage::configureSystemCommand(QAction *command,const QVariantMap &row,const QVariantMap &context){
    if(!row.value("openWith").toBool()){
        const auto id=row.value("id").toString();
        const QPointer<QAction> action=command;
        const auto updateArtwork=[this,action,id,context]{
            if(!action||m_shell->context()!=context)return;
            const auto artwork=m_shell->commandArtwork(id);
            const auto icon=Icons::nativeMenuIcon(artwork);
            if(!icon.isNull())action->setIcon(icon);
        };
        connect(m_shell,&FileShellCommands::changed,command,updateArtwork);
        updateArtwork();
    }
    if(auto *child=dynamic_cast<AppMenu *>(command->menu())){
        if(row.value("pending").toBool()){
            const QPointer<FilesPage> owner=this;const QPointer<AppMenu> target=child;const QPointer<QAction> action=command;const auto id=row.value("id").toString();
            const auto group=row.value("groupPath").toStringList();
            if(!row.value("openWith").toBool()&&!group.isEmpty()){
                struct Intent {std::shared_ptr<std::atomic_bool> cancel;quint64 generation=0;bool opened=false,complete=false;};
                const auto intent=std::make_shared<Intent>();
                const auto request=[owner,target,action,context,id,group,intent](bool speculative){
                 if(!owner||!target||intent->complete||owner->m_shell->context()!=context)return;
                 if(!speculative)intent->opened=true;
                 if(intent->cancel)return;
                const auto generation=++intent->generation;
                const auto started=FileShellCommands::resolveSubmenu(context,group,target,[owner,target,action,context,id,intent,generation](QVariantList resolved){
                if(!owner||!target||generation!=intent->generation||owner->m_shell->context()!=context)return;
                intent->cancel.reset();
                QVariantList children;for(const auto &value:FileShellCommands::menuRows(resolved))if(value.toMap().value("id").toString()==id){children=value.toMap().value("children").toList();break;}
                 if(children.isEmpty()&&!intent->opened){target->setProperty("nativeSubmenuRequested",false);return;}
                intent->complete=true;
                target->clear();appendCommands(target,children,[owner,context](QAction *next,const QVariantMap &data){if(owner)owner->configureSystemCommand(next,data,context);});
                if(children.isEmpty()){auto *empty=target->addAction(QString::fromUtf16(u"\u6b64\u547d\u4ee4\u5f53\u524d\u4e0d\u53ef\u7528"));empty->setEnabled(false);target->presentCommand(empty);}
                if(action)ActionButton::setCommandPending(action,false);target->refreshContentLayout();
                },speculative);
                 if(started){intent->cancel=started;target->setProperty("nativeSubmenuRequested",true);}
                };
                connect(child,&QMenu::aboutToShow,child,[request]{request(false);});
                request(true);
            }
            else m_shell->whenContextReady(child,[owner,target,action,context,id](bool current){
                if(!owner||!target||!current||owner->m_shell->context()!=context)return;
                QVariantList children;for(const auto &value:FileShellCommands::menuRows(owner->m_shell->chosenRows()))if(value.toMap().value("id").toString()==id){children=value.toMap().value("children").toList();break;}
                target->clear();appendCommands(target,children,[owner,context](QAction *next,const QVariantMap &data){if(owner)owner->configureSystemCommand(next,data,context);});
                if(children.isEmpty()){auto *empty=target->addAction(QString::fromUtf16(u"\u6b64\u547d\u4ee4\u5f53\u524d\u4e0d\u53ef\u7528"));empty->setEnabled(false);target->presentCommand(empty);}
                if(action)ActionButton::setCommandPending(action,false);target->refreshContentLayout();
            },true);
        }
        return;
    }
    const auto verb=row.value("verb").toString().toLower();const bool topology=verb=="disconnect"||verb=="unmount"||verb=="eject";
    connect(command,&QAction::triggered,this,[this,context,id=row.value("id").toString(),topology,verb,staticSource=row.value("staticSource").toMap()]{
        const QPointer<FilesPage> owner=this;
#ifdef Q_OS_WIN
        const auto paths=context.value("paths").toStringList();
        if(verb=="opencontaining"&&paths.size()==1&&QFileInfo(paths.first()).suffix().compare("lnk",Qt::CaseInsensitive)==0){
            FileShellCommands::shortcutProperties(paths.first(),{},this,[owner](QVariantMap receipt){
                if(!owner)return;auto target=receipt.value("target").toString();
                if(receipt.value("ok").toBool()&&!target.isEmpty()){
                    wchar_t expanded[32768]{};const DWORD count=ExpandEnvironmentStringsW(reinterpret_cast<LPCWSTR>(target.utf16()),expanded,32768);
                    if(count&&count<=32768)target=QString::fromWCharArray(expanded);
                    if(QDir::isRelativePath(target))target=QDir(receipt.value("working").toString()).absoluteFilePath(target);
                    target=QDir::cleanPath(target);FileShellCommands::inspectEntry(target,owner,[owner,target](QVariantMap item){
                        if(!owner)return;if(!item.value("exists").toBool()){AppToast::show(owner,QString::fromUtf16(u"\u65e0\u6cd5\u627e\u5230\u5feb\u6377\u65b9\u5f0f\u76ee\u6807"),AppToast::Level::Error);return;}
                        auto *tabs=WindowFolderTabs::forBrowser(owner->browser());
                        if(!tabs||!tabs->open(QFileInfo(target).absolutePath(),{target}))AppToast::show(owner,QString::fromUtf16(u"\u65e0\u6cd5\u6253\u5f00\u66f4\u591a\u9875\u7b7e\uff0c\u8bf7\u5148\u5173\u95ed\u90e8\u5206\u9875\u7b7e"),AppToast::Level::Error);
                    });return;
                }
                AppToast::show(owner,QString::fromUtf16(u"\u65e0\u6cd5\u627e\u5230\u5feb\u6377\u65b9\u5f0f\u76ee\u6807"),AppToast::Level::Error);
            });return;
        }
#endif
        FileShellCommands::invoke(context,id,quintptr(window()->winId()),[owner,topology](const QVariantMap &result){
            const bool ok=result.value("ok").toBool();
            if(ok&&topology&&!result.value("cancelled").toBool())FileVolumes::instance()->notifyTopologyChanged();
            if(owner&&!ok){auto message=QString::fromUtf16(u"\u6b64\u7cfb\u7edf\u547d\u4ee4\u5f53\u524d\u65e0\u6cd5\u6267\u884c");
                const auto detail=result.value("nativeMessage").toString();const auto status=result.value("nativeStatus").toString();
                if(!detail.isEmpty())message+=QStringLiteral(": ")+detail;else if(!status.isEmpty())message+=QStringLiteral(" (")+status+QLatin1Char(')');
                AppToast::show(owner,message,AppToast::Level::Error);}
        },staticSource);
    });
}
bool FilesPage::addSystemCommands(AppMenu *menu,const QString &directory,const QStringList &paths,bool openWithOnly){
    m_shell->setContext(directory,paths,m_browser->folderFlags(paths));QVariantList rows;
    for(const auto &value:FileShellCommands::menuRows(m_shell->chosenRows())){
        const bool openWith=value.toMap().value("openWith").toBool();
        if(openWith==openWithOnly)rows.append(value);
    }
    const auto context=m_shell->context();const auto diagnosticKey=openWithOnly?"shellOpenWithDiagnostic":"shellCommandsDiagnostic";
    if(!menu->property(diagnosticKey).toBool()){
        menu->setProperty(diagnosticKey,true);const auto flags=context.value("folders").toList();int folders=0;for(const auto &flag:flags)if(flag.toBool())++folders;
        qInfo()<<"shell-menu-snapshot"<<"slot"<<(openWithOnly?"open-with":"commands")<<"selection-count"<<paths.size()<<"folder-count"<<folders<<"root-ready"<<m_shell->rootReady()<<"ready"<<m_shell->ready()<<"rows"<<rows.size();
        for(qsizetype i=0;i<qMin(qsizetype(64),rows.size());++i){const auto row=rows[i].toMap();
            qInfo()<<"shell-menu-row"<<"id"<<row.value("id").toString()<<"title"<<row.value("title").toString().left(128)<<"source"<<(row.contains("staticSource")?"static-source":row.value("contextAdmitted").toBool()?"native-context":row.value("pending").toBool()?"saved-pending":"other")<<"pending"<<row.value("pending").toBool()<<"icon"<<(!row.value("icon").toString().isEmpty())<<"themes"<<(!row.value("themeIcons").toStringList().isEmpty());
        }
    }
    bool hasNewRoot=false;for(const auto &value:rows){const auto id=value.toMap().value("id").toString();bool found=false;
        for(auto *action:menu->actions())if(action->property("menuRowId").toString()==id){found=true;break;}if(!found){hasNewRoot=true;break;}}
    if(hasNewRoot&&!openWithOnly)menu->addSeparator();
    const auto configure=[this,context](QAction *command,const QVariantMap &row){configureSystemCommand(command,row,context);};
    return mergeCommandChildren(menu,rows,configure);
}
