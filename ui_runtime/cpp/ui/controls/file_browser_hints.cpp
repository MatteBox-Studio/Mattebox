#include "file_browser.h"
#include "notice_tip.h"
#include "runtime/browser_hints.h"
#include "runtime/file_bookmarks.h"
#include "runtime/file_types.h"
#include "runtime/mime_classification_service.h"
#include "runtime/runtime_paths.h"
#include "item_attention.h"
#include "smooth_scroll.h"
#include "../models/local_files.h"
#include "../models/local_file_snapshot.h"
#include "../models/file_model.h"
#include "../models/file_hierarchy.h"
#include "text_input.h"
#include <QAbstractItemView>
#include <QTreeView>
#include <QDir>
#include <QFileInfo>
#include <QMenu>

void FileBrowser::enableToolbarHint(){
    if(m_toolbarHint||!m_local||!m_navigationButtons)return;
    auto *state=BrowserHints::instance();
    m_toolbarHint=new NoticeTip(m_navigationButtons);m_toolbarHint->setObjectName("browserToolbarHint");
    m_toolbarHint->setPlacement(AppToolTip::Placement::Below);m_toolbarHint->setDismissible(false);m_toolbarHint->setInformational(true);
    const auto refresh=[this,state]{m_toolbarHint->setRequested(state->shouldShow(),"browser-toolbar-context",QString::fromUtf16(u"\u4e0a\u65b9\u53ef\u53f3\u952e\u83dc\u5355"));};
    connect(state,&BrowserHints::changed,this,refresh);connect(this,&FileBrowser::toolbarMenuOpened,state,[state]{if(!state->complete())qWarning("Cannot persist toolbar hint completion");});refresh();
}
void FileBrowser::enableStarSearchHint(){
    if(!m_local||!m_search)return;
    auto *state=BrowserHints::instance();auto *stars=FileBookmarks::instance();
    auto *hint=new NoticeTip(m_search);hint->setObjectName("browserStarSearchHint");
    hint->setPlacement(AppToolTip::Placement::Below);hint->setDismissible(false);hint->setInformational(true);
    const auto refresh=[this,state,stars,hint]{
        const bool eligible=state->shouldShow(BrowserHints::Kind::StarSearch)&&m_view&&!m_pendingRestoration&&!m_navigationInFlight&&
            stars->hasStarredPathMatching([this](const QString &path){
                auto index=viewIndex(path);if(!index.isValid())return false;
                const auto root=m_view->rootIndex();if(index==root)return false;
                while(index.isValid()&&index!=root)index=index.parent();
                return index==root;
            });
        hint->setRequested(eligible,"browser-star-search",QString::fromUtf16(u"\u53ef\u8f93\u5165 * \u53f7\u641c\u7d22\u661f\u6807"));
    };
    connect(state,&BrowserHints::changed,this,refresh);
    connect(stars,&FileBookmarks::starsChanged,this,refresh);
    connect(this,&FileBrowser::restorationReady,this,refresh);
    connect(this,&FileBrowser::presentationPrepared,this,refresh);
    connect(this,&FileBrowser::directoryChanged,this,refresh,Qt::QueuedConnection);
    connect(m_local,&QAbstractItemModel::rowsInserted,this,refresh);
    connect(m_local,&QAbstractItemModel::modelReset,this,refresh);
    connect(m_search,&QLineEdit::textChanged,this,refresh);
    connect(m_search,&QLineEdit::textEdited,this,[state](const QString &text){
        if(FileViewFilter::isStarQuery(text)&&!state->completed(BrowserHints::Kind::StarSearch)&&!state->complete(BrowserHints::Kind::StarSearch))
            qWarning("Cannot persist star-search hint completion");
    });
    refresh();
}
void FileBrowser::noteViewportIntent(){
    m_preserveUnavailableViewport=false;
    m_hasUnavailableState=false;m_unavailableState={};
    m_userViewportIntent=true;
    ++m_viewportIntentGeneration;
    emit viewportIntentChanged();
    // A queued structure commit may have captured the previous scroll target.
    // A newer user gesture owns the viewport, even if that commit is pending.
    m_structureAnchorValid=false;
    m_structureAnchorAwaitingReceipt=false;
    SmoothScroll::cancelProgrammaticScroll(activeView());
}
bool FileBrowser::revealChangedItems(const QStringList &paths,std::function<void()> completion){
    return revealChangedItemsForIntent(paths,std::move(completion),m_viewportIntentGeneration,m_navigationRequest);
}
void FileBrowser::routeTransferResult(quint64 job,ChangedItemsPresenter presenter){
    if(job&&(m_transferPresenters.contains(job)||m_transferPresenters.size()<32))
        m_transferPresenters.insert(job,std::move(presenter));
}
void FileBrowser::revealOnPresentedDirectory(const QString &directory,const QStringList &paths){
    if(!m_local||paths.isEmpty())return;
    delete m_pendingPresentedReveal.data();
    auto *request=new QObject(this);m_pendingPresentedReveal=request;
    const auto items=paths.mid(0,64);
    for(const auto &path:items)if(path.size()>32768){delete request;return;}
    const auto navigation=m_navigationRequest;
    connect(this,&FileBrowser::navigationRequested,request,&QObject::deleteLater);
    connect(this,&FileBrowser::tabScreenReady,request,[this,request,directory,items,navigation]{
        if(m_pendingPresentedReveal!=request)return;
        m_pendingPresentedReveal.clear();request->deleteLater();
        if(navigation==m_navigationRequest&&sameLocation(directory,m_state.directory))revealChangedItems(items);
    },Qt::ConnectionType(Qt::QueuedConnection|Qt::SingleShotConnection));
    requestPresentationReceipt();
}
FileBrowser::ChangedItemsPresenter FileBrowser::captureChangedItemsPresenter(bool selectResult){
    const QPointer<FileBrowser> owner=this;
    return [owner,intent=m_viewportIntentGeneration,navigation=m_navigationRequest,selectResult](const QStringList &paths,std::function<void()> completion){
        return owner&&owner->revealChangedItemsForIntent(paths,std::move(completion),intent,navigation,selectResult);
    };
}
bool FileBrowser::revealChangedItemsForIntent(const QStringList &paths,std::function<void()> completion,quint64 intent,quint64 navigation,bool selectResult){
    if(!m_local)return false;
    QStringList identities;for(const auto &path:paths){const auto key=LocalFiles::pathIdentity(path);if(!identities.contains(key))identities.append(key);if(identities.size()==64)break;}
    QStringList directories{m_state.directory};for(const auto &path:identities){const auto parent=QFileInfo(path).absolutePath();if(!directories.contains(parent))directories.append(parent);}
    return m_local->whenDirectoriesSynchronized(directories,this,[this,identities,intent,navigation,selectResult,completion=std::move(completion)]{
        if(navigation!=m_navigationRequest){if(completion)completion();return;}
        // A live tab projection can publish after LocalFiles' receipt. Keep
        // one presentation request on that view until its model publishes.
        const QPointer<QAbstractItemView> view=activeView();
        if(m_pendingResultAttention)delete m_pendingResultAttention.data();
        const QPointer<FileBrowser> owner=this;
        const auto resolve=[this,owner,identities,navigation,view](bool &waiting){
            QModelIndexList targets;
            if(!owner||navigation!=m_navigationRequest||!view||view!=activeView()||!view->isVisible())return targets;
            view->doItemsLayout();
            const bool mayWait=activeTabProjection()&&m_state.query.isEmpty()&&!m_state.filterType&&
                !m_state.starredOnly&&m_state.dateFrom.isEmpty()&&m_state.dateTo.isEmpty();
            if(!m_state.directory.isEmpty())for(const auto &output:identities){
                const QDir directory(m_state.directory);const auto relative=directory.relativeFilePath(output);
                if(relative=="."||relative==".."||relative.startsWith("../")||QDir::isAbsolutePath(relative))continue;
                auto index=viewIndex(directory.filePath(relative.section('/',0,0)));
                if(auto *tree=qobject_cast<QTreeView *>(view.data())){
                    auto path=output;
                    while(!sameLocation(path,m_state.directory)){
                        const auto candidate=viewIndex(path);
                        if(candidate.isValid()&&!view->visualRect(candidate).isEmpty()){
                            // An expanded ancestor is not a result if its child
                            // is still waiting for the retained model to publish.
                            if(mayWait&&path!=output&&tree->isExpanded(candidate.siblingAtColumn(0))&&
                               !viewIndex(output).isValid()&&m_local->index(output).isValid())waiting=true;
                            index=candidate;break;
                        }
                        const auto parent=QDir::cleanPath(QDir(path).filePath(".."));if(parent==path)break;path=parent;
                    }
                }
                if(index.isValid()&&index!=view->rootIndex()&&!targets.contains(index))targets.append(index);
                if(mayWait&&!index.isValid()&&m_local->index(output).isValid())waiting=true;
            }
            return targets;
        };
        const auto present=[this,resolve,intent,view,selectResult,identities]{
            commitStructureChange();
            bool waiting=false;
            const auto targets=resolve(waiting);
            if(waiting)return false;
            if(selectResult&&intent==m_viewportIntentGeneration&&identities.size()==1&&targets.size()==1){
                const auto path=targets.first().data(FileModel::IdentityRole).toString();
                if(sameLocation(path,identities.first()))selectIds({path});
            }
            if(view&&!targets.isEmpty())ItemAttention::reveal(view,targets,intent==m_viewportIntentGeneration,[resolve]{
                bool waiting=false;
                return resolve(waiting);
            });
            return true;
        };
        if(!present()&&view){
            auto *pending=new QObject(view);m_pendingResultAttention=pending;
            pending->setObjectName("pendingResultAttention");
            connect(this,&FileBrowser::navigationRequested,pending,&QObject::deleteLater);
            connect(this,&FileBrowser::viewChanged,pending,&QObject::deleteLater);
            connect(view->model(),&QAbstractItemModel::modelReset,pending,[this,pending,navigation,present]{
                // Resolve after the view has restored its root and expansion,
                // including when the proxy has just switched to LocalFiles.
                if(m_pendingResultAttention!=pending)return;
                if(navigation!=m_navigationRequest||present()){
                    m_pendingResultAttention.clear();
                    pending->deleteLater();
                }
            },Qt::QueuedConnection);
        }
        if(completion)completion();
    });
}

QString FileBrowser::adjacentImage(const QString &id,int direction)const{
  if(!m_view||!direction)return {};
  const auto current=viewIndex(id);if(!current.isValid())return {};
  const auto parent=current.parent();auto *model=m_view->model();const int count=model->rowCount(parent);
  const auto directory=LocalFiles::pathIdentity(QFileInfo(id).absolutePath());
  for(int offset=1;offset<count;++offset){
    const int row=(current.row()+(direction>0?offset:-offset)+count)%count;
    const auto index=model->index(row,current.column(),parent);const auto path=index.data(FileModel::IdentityRole).toString();
    if(index.data(FileModel::FolderRole).toBool()||LocalFiles::pathIdentity(QFileInfo(path).absolutePath())!=directory)continue;
    int flags=0;const bool known=FileTypes::knownImageName(path)||MimeClassificationService::instance()->lookup(path,&flags);
    if(!known)return {};
    const bool image=FileTypes::knownImageName(path)||(flags&1);
    if(image)return path;
  }
  return {};
}
void FileBrowser::requestAdjacentImage(const QString &id,int direction,QObject *lifetime,std::function<void(bool,QString)> complete)const{
  if(!lifetime||!complete)return;
  if(!m_view||!direction){complete(true,{});return;}
  const QPersistentModelIndex current(viewIndex(id));if(!current.isValid()){complete(true,{});return;}
  struct State:QObject {using QObject::QObject;QPointer<FileBrowser> browser;QPersistentModelIndex current;QString id,directory;int direction=0,offset=1,count=0;quint64 generation=0;std::function<void(bool,QString)> done;std::function<void()> step;};
  auto *state=new State(lifetime);state->browser=const_cast<FileBrowser *>(this);state->current=current;state->id=id;state->direction=direction;
  state->directory=LocalFiles::pathIdentity(QFileInfo(id).absolutePath());state->count=m_view->model()->rowCount(current.parent());
  auto *service=MimeClassificationService::instance();state->generation=service->providerGeneration();state->done=std::move(complete);
  const auto finish=[guard=QPointer<State>(state)](bool okay,QString path){if(!guard)return;auto done=std::move(guard->done);guard->deleteLater();if(done)done(okay,std::move(path));};
  state->step=[guard=QPointer<State>(state),service,finish]{
    if(!guard)return;auto *browser=guard->browser.data();
    if(!browser||!browser->m_view||!guard->current.isValid()||guard->current.model()!=browser->m_view->model()||
       guard->current.data(FileModel::IdentityRole).toString()!=guard->id||
       browser->m_view->model()->rowCount(guard->current.parent())!=guard->count||guard->generation!=service->providerGeneration()){finish(false,{});return;}
    QStringList candidates,unknown;QList<int> flags;qsizetype bytes=0;auto *model=browser->m_view->model();
    while(guard->offset<guard->count&&candidates.size()<128){
      const int row=(guard->current.row()+(guard->direction>0?guard->offset:-guard->offset)+guard->count)%guard->count;
      const auto index=model->index(row,guard->current.column(),guard->current.parent());const auto path=index.data(FileModel::IdentityRole).toString();
      if(index.data(FileModel::FolderRole).toBool()||LocalFiles::pathIdentity(QFileInfo(path).absolutePath())!=guard->directory){++guard->offset;continue;}
      int value=0;const bool known=FileTypes::knownImageName(path)||(service->lookup(path,&value));if(FileTypes::knownImageName(path))value|=1;
      if(!known){const auto cost=path.size()*2;if(!unknown.isEmpty()&&bytes+cost>512*1024)break;if(cost>512*1024){finish(false,{});return;}unknown.append(path);bytes+=cost;}
      candidates.append(path);flags.append(known?value:-1);++guard->offset;if(known&&(value&1))break;
    }
    const auto resolve=[guard,finish,candidates,flags](bool okay,QList<int> values){
      if(!guard)return;if(!okay){finish(false,{});return;}int next=0;
      for(int i=0;i<candidates.size();++i){const int value=flags[i]<0?values.value(next++,-1):flags[i];if(value<0){finish(false,{});return;}if(value&1){finish(true,candidates[i]);return;}}
      if(guard->offset>=guard->count){finish(true,{});return;}
      QMetaObject::invokeMethod(guard,[guard]{if(guard)guard->step();},Qt::QueuedConnection);
    };
    if(unknown.isEmpty()){resolve(true,{});return;}
    const bool accepted=service->request(unknown,guard,[guard,service,resolve,count=unknown.size()](bool okay,QList<int> values){
      if(!guard)return;const bool valid=okay&&values.size()==count&&guard->generation==service->providerGeneration();resolve(valid,std::move(values));
    });
    if(!accepted)finish(false,{});
  };
  state->step();
}
