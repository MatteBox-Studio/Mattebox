#include "file_star_results.h"
#include "local_files.h"
#include "file_model.h"
#include "file_hierarchy.h"
#include "runtime/file_bookmarks.h"
#include "runtime/file_shell_commands.h"
#include "runtime/file_locations.h"
#include "runtime/directory_monitor.h"
#include "runtime/file_directory_snapshot.h"
#include <QFileInfo>
#include <QScopedValueRollback>
#include <QCoreApplication>
#include <QPointer>
#include <QCache>
#include <QJsonDocument>
#include <utility>

namespace {
struct QueryRegistry {
    QHash<QByteArray,std::weak_ptr<FileStarResults>> queries;
    QCache<QByteArray,std::shared_ptr<FileStarResults>> retained{4096};
};
QueryRegistry &queries(){static QueryRegistry value;return value;}
std::shared_ptr<LocalFiles> matchedSource(const QString &scope){
    auto source=std::make_shared<LocalFiles>(nullptr,LocalFiles::DirectoryAdmission{},LocalFiles::ReadPolicy::ReceiptsOnly);
    source->setWatchingEnabled(false);source->watchDirectory(scope);return source;
}
}
QVariantMap FileStarResults::scanInHelper(const QVariantMap &request,std::function<bool(QVariantMap)> frame){
    const auto scope=request.value("directory").toString();const auto revision=request.value("revision").toList();
    FileViewFilter predicate;if(!predicate.setQuery(revision.value(0).toString(),revision.value(1).toBool())||
        !predicate.setConstraints(revision.value(2).toInt(),revision.value(3).toString(),revision.value(4).toString()))return {{"ok",false},{"stage","predicate"}};
    const auto stars=request.value("starredPaths").toStringList();QSet<QString> starred;
    for(const auto &path:stars)starred.insert(LocalFiles::pathIdentity(path));
    QStringList queue{scope},directories;QSet<QString> seen{LocalFiles::pathIdentity(scope)};QVariantList batches;int matches=0,failures=0;
    for(int cursor=0;cursor<queue.size();++cursor){
        const auto directory=queue[cursor];const auto receipt=FileDirectorySnapshot::read(directory,false);
        if(!receipt.value("ok").toBool()){if(!cursor)return receipt;++failures;continue;}
        directories.append(directory);QVariantList accepted;const int before=matches;
        for(const auto &value:receipt.value("entries").toList()){
            auto metadata=value.toMap();const auto path=FileLocations::directoryEntryPath(directory,metadata);const bool folder=metadata.value("folder").toBool();
            if(path.isEmpty()||!LocalFiles::entryVisible(directory,metadata.value("name").toString(),folder,metadata.value("hidden").toBool()))continue;
            const auto key=LocalFiles::pathIdentity(path);
            if(folder&&!metadata.value("link").toBool()&&seen.size()<4096&&!seen.contains(key)){seen.insert(key);queue.append(path);}
            if(revision.value(5).toBool()&&!starred.contains(key))continue;
            if(matches<16384&&predicate.matchesMetadata(metadata,directory,path,false)){metadata.insert("path",path);accepted.append(std::move(metadata));++matches;}
            if(frame&&accepted.size()>=256){
                if(!frame({{"phase","batch"},{"directory",directory},{"entries",std::move(accepted)},{"complete",false}}))return {{"ok",false},{"stage","stream"}};
                accepted.clear();
            }
        }
        if(!accepted.isEmpty()||(frame&&matches>before)){
            QVariantMap batch{{"directory",directory},{"entries",std::move(accepted)}};
            if(frame){batch.insert("phase","batch");if(!frame(std::move(batch)))return {{"ok",false},{"stage","stream"}};}
            else batches.append(std::move(batch));
        }
        if(matches>=16384)break;
    }
    return {{"ok",true},{"batches",std::move(batches)},{"directories",directories},{"failedDirectories",failures}};
}
std::shared_ptr<FileStarResults> FileStarResults::sharedQuery(const QString &scope,const QVariantList &revision,FileViewFilter *filter){
    auto &registry=queries();const auto root=LocalFiles::pathIdentity(scope);
    static QPointer<QCoreApplication> application;
    if(application!=qApp){application=qApp;QObject::connect(qApp,&QCoreApplication::aboutToQuit,qApp,[]{queries().retained.clear();});QObject::connect(qApp,&QObject::destroyed,[]{queries().retained.clear();});}
    const auto key=QJsonDocument::fromVariant(QVariantList{root,revision}).toJson(QJsonDocument::Compact);
    if(auto existing=registry.queries.value(key).lock())return existing;
    for(auto i=registry.queries.begin();i!=registry.queries.end();)if(i.value().expired())i=registry.queries.erase(i);else ++i;
    auto source=matchedSource(scope);
    auto result=std::make_shared<FileStarResults>(source.get(),scope,nullptr,filter);
    result->m_sharedSource=source;result->m_sharedKey=key;registry.queries.insert(key,result);
    result->setFilterRevision(revision);return result;
}
QModelIndex FileStarResults::nativeIndex(const QString &path,int column)const{return m_local->index(path,column);}
qsizetype FileStarResults::retainedCost()const{
    qsizetype bytes=4096+sizeof(*this)+m_sharedKey.size()+m_root.children.size()*(sizeof(Node)+64);
    for(const auto &path:m_parents)bytes+=128+path.size()*2;
    for(const auto &path:m_local->loadedDirectoryPaths()){
        bytes+=256+path.size()*2;
        const auto parent=m_local->index(path);
        for(int row=0;row<m_local->rowCount(parent);++row){const auto entry=m_local->index(row,0,parent);bytes+=2048+m_local->filePath(entry).size()*2+m_local->fileName(entry).size()*2;}
    }
    return bytes;
}
void FileStarResults::retainCompletedQuery(){
    if(m_sharedKey.isEmpty()||!m_idleRetentionAllowed)return;auto self=weak_from_this().lock();if(!self)return;
    auto &cache=queries().retained;QList<std::shared_ptr<FileStarResults>> scopeQueries;
    for(const auto &key:cache.keys())if(auto *entry=cache.object(key);entry&&(*entry)->m_sharedSource==m_sharedSource){
        if(key!=m_sharedKey)scopeQueries.append(*entry);cache.remove(key);
    }
    scopeQueries.append(std::move(self));
    for(const auto &query:scopeQueries){const auto bytes=query->retainedCost();if(bytes<=4*1024*1024)cache.insert(query->m_sharedKey,new std::shared_ptr<FileStarResults>(query),int((bytes+1023)/1024));}
}
void FileStarResults::releaseIdleRetention(){m_idleRetentionAllowed=false;if(!m_sharedKey.isEmpty())queries().retained.remove(m_sharedKey);}

FileStarResults::FileStarResults(LocalFiles *source,const QString &scope,QObject *parent,FileViewFilter *filter)
    :QAbstractProxyModel(parent),m_local(source),m_flat(filter!=nullptr),m_scope(scope){
    setObjectName("fileStarResults");setProperty("fileNameColumn",0);m_root.materialized=true;
    setProperty("fileMatchedRows",bool(filter));
    QAbstractProxyModel::setSourceModel(source);
    const auto sync=[this]{if(!m_flat)synchronizeAll(&m_root);};
    connect(source,&QAbstractItemModel::rowsInserted,this,sync);
    connect(source,&QAbstractItemModel::rowsRemoved,this,sync);
    connect(source,&QAbstractItemModel::layoutChanged,this,sync);
    connect(source,&QAbstractItemModel::dataChanged,this,sync);
    connect(source,&FileDirectoryModel::directoryLoaded,this,[this](const QString &path){
        if(!m_flat){synchronizeAll(&m_root);return;}
        Q_UNUSED(path);
    });
    connect(FileBookmarks::instance(),&FileBookmarks::starsChanged,this,[this]{updateCandidates();});
    connect(source,&QAbstractItemModel::modelAboutToBeReset,this,[this]{beginResetModel();m_root.children.clear();});
    connect(source,&QAbstractItemModel::modelReset,this,[this]{endResetModel();if(m_flat)updateCandidates();else synchronizeAll(&m_root);});
    if(!m_flat)updateCandidates();
}
FileStarResults::~FileStarResults(){for(const auto &cancel:m_readCancels)cancel->store(true);disconnect(m_local,nullptr,this,nullptr);for(const auto &path:m_pending)m_local->cancelLocationPreparation(path,this);}
FileStarResults::Node *FileStarResults::node(const QModelIndex &index)const{return index.isValid()?static_cast<Node *>(index.internalPointer()):const_cast<Node *>(&m_root);}
QModelIndex FileStarResults::modelIndex(Node *entry,int column)const{return entry&&entry!=&m_root?createIndex(entry->row,column,entry):QModelIndex();}
QModelIndex FileStarResults::index(int row,int column,const QModelIndex &parent)const{
    if(row<0||column<0||column>=columnCount()||(parent.isValid()&&parent.column()!=0))return {};
    const auto *entry=node(parent);return row<int(entry->children.size())?createIndex(row,column,entry->children[row].get()):QModelIndex();
}
QModelIndex FileStarResults::parent(const QModelIndex &index)const{return index.isValid()?modelIndex(node(index)->parent):QModelIndex();}
int FileStarResults::rowCount(const QModelIndex &parent)const{return parent.isValid()&&parent.column()!=0?0:int(node(parent)->children.size());}
int FileStarResults::columnCount(const QModelIndex &)const{return m_local->columnCount();}
QModelIndex FileStarResults::mapToSource(const QModelIndex &index)const{return index.isValid()?QModelIndex(node(index)->source).siblingAtColumn(index.column()):QModelIndex();}
FileStarResults::Node *FileStarResults::find(Node *parent,const QModelIndex &source)const{
    for(const auto &child:parent->children){if(child->source==source.siblingAtColumn(0))return child.get();}
    for(const auto &child:parent->children)if(auto *found=find(child.get(),source))return found;
    return nullptr;
}
QModelIndex FileStarResults::mapFromSource(const QModelIndex &source)const{return source.isValid()?modelIndex(find(const_cast<Node *>(&m_root),source),source.column()):QModelIndex();}
QVariant FileStarResults::data(const QModelIndex &index,int role)const{
    if(m_flat&&role==FileModel::DeferredChildrenRole)return false;
    if(index.isValid()&&role==FileModel::DeferredChildrenRole&&index.data(FileModel::FolderRole).toBool()&&!node(index)->materialized)return true;
    return m_local->data(mapToSource(index),role);
}
Qt::ItemFlags FileStarResults::flags(const QModelIndex &index)const{return m_local->flags(mapToSource(index));}
bool FileStarResults::setData(const QModelIndex &index,const QVariant &value,int role){return m_local->setData(mapToSource(index),value,role);}
QStringList FileStarResults::mimeTypes()const{return m_local->mimeTypes();}
QMimeData *FileStarResults::mimeData(const QModelIndexList &indices)const{QModelIndexList source;for(const auto &index:indices){const auto native=mapToSource(index);if(!source.contains(native))source.append(native);}return m_local->mimeData(source);}
bool FileStarResults::canDropMimeData(const QMimeData *data,Qt::DropAction action,int row,int column,const QModelIndex &parent)const{return m_local->canDropMimeData(data,action,row,column,parent.isValid()?mapToSource(parent):m_local->index(m_scope));}
bool FileStarResults::dropMimeData(const QMimeData *data,Qt::DropAction action,int row,int column,const QModelIndex &parent){return m_local->dropMimeData(data,action,row,column,parent.isValid()?mapToSource(parent):m_local->index(m_scope));}
Qt::DropActions FileStarResults::supportedDropActions()const{return m_local->supportedDropActions();}
bool FileStarResults::hasChildren(const QModelIndex &parent)const{
    if(!parent.isValid())return !m_root.children.empty();
    if(m_flat)return false;
    return parent.column()==0&&(rowCount(parent)>0||m_local->hasChildren(mapToSource(parent))||canFetchMore(parent));
}
bool FileStarResults::canFetchMore(const QModelIndex &parent)const{
    if(m_flat)return false;
    return parent.isValid()&&parent.column()==0&&parent.data(FileModel::FolderRole).toBool()&&(!node(parent)->materialized||m_local->canFetchMore(mapToSource(parent)));
}
void FileStarResults::fetchMore(const QModelIndex &parent){
    if(!canFetchMore(parent))return;auto *entry=node(parent);entry->materialized=true;
    const auto source=mapToSource(parent);if(m_local->canFetchMore(source))m_local->fetchMore(source);synchronize(entry);
}
void FileStarResults::refresh(QObject *owner,std::function<void(QVariantMap)> complete){
    if(!owner||!complete)return;
    m_refreshWaiters.removeIf([](const auto &waiter){return !waiter.owner;});
    if(m_refreshWaiters.size()>=32){complete({{"ok",false},{"stage","busy"}});return;}
    m_refreshWaiters.append({owner,std::move(complete)});updateCandidates();
}
void FileStarResults::completeRefresh(const QVariantMap &receipt){
    const auto waiters=std::exchange(m_refreshWaiters,{});const QPointer<FileStarResults> alive=this;
    for(const auto &waiter:waiters){if(waiter.owner&&waiter.complete)waiter.complete(receipt);if(!alive)return;}
}
void FileStarResults::updateCandidates(){
    for(const auto &cancel:m_readCancels)cancel->store(true);m_readCancels.clear();
    ++m_generation;for(const auto &path:m_pending)m_local->cancelLocationPreparation(path,this);
    m_pending.clear();m_active=0;m_paths.clear();m_queue.clear();m_parents.clear();
    m_readyMatches.clear();m_stagedMatches.clear();m_complete=false;
    if(m_flat){
        m_stagingSource=matchedSource(m_scope);
        m_incremental=m_root.children.empty();
        if(m_incremental){
            const auto retired=m_sharedSource;beginResetModel();m_sharedSource=m_stagingSource;m_local=m_sharedSource.get();
            QAbstractProxyModel::setSourceModel(m_local);endResetModel();
        }
        requestSearchDirectory(m_scope);return;
    }
    const auto identity=LocalFiles::pathIdentity(m_scope);const auto prefix=identity.endsWith('/')?identity:identity+'/';
    for(const auto &path:FileBookmarks::instance()->starredPaths()){
        const auto key=LocalFiles::pathIdentity(path);
        if(!m_scope.isEmpty()&&!key.startsWith(prefix))continue;
        m_paths.append(path);const auto parent=QFileInfo(path).path();
        if(!m_parents.contains(parent)){m_parents.insert(parent);if(!m_local->isDirectoryLoaded(parent))m_queue.append(parent);}
    }
    synchronizeAll(&m_root);pump();
}
void FileStarResults::pump(){
    if(m_flat){pumpFilter();return;}
    if(m_pumping)return;const QScopedValueRollback<bool> pumping(m_pumping,true);
    const auto generation=m_generation;
    while(m_active<2&&!m_queue.isEmpty()){
        const auto path=m_queue.takeFirst();++m_active;m_pending.insert(path);
        m_local->prepareLocation(path,this,[this,path,generation](const QString &){
            if(generation!=m_generation)return;--m_active;m_pending.remove(path);synchronizeAll(&m_root);pump();
        });
    }
}
void FileStarResults::setFilterRevision(const QVariantList &revision){
    if(!m_flat||m_filterRevision==revision)return;
    m_filterRevision=revision;updateCandidates();
}
void FileStarResults::queuePump(){
    if(m_pumpQueued)return;m_pumpQueued=true;
    QMetaObject::invokeMethod(this,[this]{m_pumpQueued=false;pump();},Qt::QueuedConnection);
}
void FileStarResults::requestSearchDirectory(const QString &directory){
    ++m_active;m_pending.insert(directory);const auto generation=m_generation;
    const QPointer<FileStarResults> owner=this;
    m_readCancels.insert(directory,FileShellCommands::searchDirectory(directory,m_filterRevision,FileBookmarks::instance()->starredPaths(),this,[owner,directory,generation](QVariantMap receipt){
        if(!owner||owner->m_generation!=generation)return;
        --owner->m_active;owner->m_pending.remove(directory);owner->m_readCancels.remove(directory);
        if(!receipt.value("ok").toBool()){
            qWarning()<<"recursive-search-failed"<<directory<<receipt.value("stage");owner->m_stagingSource.reset();owner->m_complete=true;owner->completeRefresh(receipt);return;
        }
        for(const auto &path:receipt.value("directories").toStringList())owner->m_parents.insert(path);
        for(const auto &value:receipt.value("batches").toList()){
            const auto batch=value.toMap();owner->m_readyMatches.append(MatchBatch{batch.value("directory").toString(),batch.value("entries").toList(),0});
        }
        owner->queuePump();
    },[owner,generation](QVariantMap batch){
        if(!owner||owner->m_generation!=generation)return;
        owner->m_readyMatches.append(MatchBatch{batch.value("directory").toString(),batch.value("entries").toList(),0,batch.value("complete",true).toBool()});
        owner->pumpFilter();
    }));
}
void FileStarResults::pumpFilter(){
    if(m_pumping)return;const QScopedValueRollback<bool> pumping(m_pumping,true);
    constexpr int rowBudget=256,matchBudget=16384;
    if(!m_readyMatches.isEmpty()){
        auto &batch=m_readyMatches.first();const int count=qMin(rowBudget,qMin(int(batch.entries.size())-batch.cursor,matchBudget-int(m_stagedMatches.size())));
        const auto rows=batch.entries.mid(batch.cursor,count);m_stagingSource->adoptSearchEntries(batch.directory,rows,false);
        const int first=m_stagedMatches.size();
        for(const auto &value:rows){const auto source=m_stagingSource->index(value.toMap().value("path").toString());if(source.isValid())m_stagedMatches.append(source);}
        if(m_incremental&&m_stagedMatches.size()>first){
            beginInsertRows({},first,m_stagedMatches.size()-1);
            for(int row=first;row<m_stagedMatches.size();++row){auto child=std::make_unique<Node>();child->source=m_stagedMatches[row];child->parent=&m_root;child->row=row;m_root.children.push_back(std::move(child));}
            endInsertRows();
        }
        batch.cursor+=count;
        if(batch.cursor>=batch.entries.size()||m_stagedMatches.size()>=matchBudget){
            if(batch.complete){
                const auto parent=m_stagingSource->index(batch.directory);QVariantList admitted;
                for(int row=0;row<m_stagingSource->rowCount(parent);++row)admitted.append(m_stagingSource->cachedEntryMetadata(m_stagingSource->index(row,0,parent)));
                m_stagingSource->adoptSearchEntries(batch.directory,admitted,true);
            }
            m_readyMatches.removeFirst();
        }
        if(m_stagedMatches.size()>=matchBudget){m_queue.clear();m_readyMatches.clear();}
    }
    while(m_active+m_readyMatches.size()<2&&!m_queue.isEmpty()&&m_stagedMatches.size()<matchBudget)requestSearchDirectory(m_queue.takeFirst());
    if(!m_readyMatches.isEmpty())queuePump();else publishMatches();
}
void FileStarResults::publishMatches(){
    if(m_complete||m_active||!m_readyMatches.isEmpty()||!m_queue.isEmpty())return;
    QHash<QString,QPersistentModelIndex> identities;QSet<QString> retained;
    for(const auto &source:m_stagedMatches)if(source.isValid()){identities.insert(LocalFiles::pathIdentity(m_stagingSource->filePath(source)),source);retained.insert(m_stagingSource->filePath(source.parent()));}
    bool same=identities.size()==m_root.children.size();
    if(same)for(const auto &child:m_root.children){const auto next=identities.value(LocalFiles::pathIdentity(m_local->filePath(child->source)));
        if(!next.isValid()||m_stagingSource->cachedEntryMetadata(next)!=m_local->cachedEntryMetadata(child->source)){same=false;break;}}
    if(!same){
        std::vector<std::unique_ptr<Node>> matches;matches.reserve(m_stagedMatches.size());
        for(const auto &source:m_stagedMatches)if(source.isValid()){
            auto child=std::make_unique<Node>();child->source=source;child->parent=&m_root;child->row=int(matches.size());matches.push_back(std::move(child));
        }
        const auto retired=m_sharedSource;beginResetModel();
        m_sharedSource=std::move(m_stagingSource);m_local=m_sharedSource.get();QAbstractProxyModel::setSourceModel(m_local);
        m_root.children=std::move(matches);endResetModel();
        m_local->releaseUnreferencedDirectories(retained);
    }
    m_stagingSource.reset();m_stagedMatches.clear();m_complete=true;
    if(m_sharedSource){
        if(!m_queryMonitor){m_queryMonitor=new DirectoryMonitor(this);connect(m_queryMonitor,&DirectoryMonitor::changed,this,[this](const QString &){
            if(weak_from_this().use_count()==1&&queries().retained.contains(m_sharedKey)){auto retiring=weak_from_this().lock();queries().retained.remove(m_sharedKey);return;}
            updateCandidates();});}
        m_queryMonitor->setPaths(m_parents.values());
    }
    retainCompletedQuery();completeRefresh({{"ok",true}});
}
void FileStarResults::synchronize(Node *parent){
    if(!parent->materialized)return;QModelIndexList expected;
    if(parent==&m_root){
        for(const auto &path:m_paths){const auto source=m_local->index(path);if(source.isValid()&&source.data(FileModel::StarredRole).toBool()&&m_local->entryVisible(source))expected.append(source);}
    }else if(parent->source.isValid())for(int row=0;row<m_local->rowCount(parent->source);++row)expected.append(m_local->index(row,0,parent->source));
    const auto destination=modelIndex(parent);
    for(int row=0;row<expected.size();++row){
        if(row<int(parent->children.size())&&parent->children[row]->source==expected[row])continue;
        int found=row+1;while(found<int(parent->children.size())&&parent->children[found]->source!=expected[row])++found;
        if(found<int(parent->children.size())){
            beginMoveRows(destination,found,found,destination,row);auto moved=std::move(parent->children[found]);parent->children.erase(parent->children.begin()+found);parent->children.insert(parent->children.begin()+row,std::move(moved));
            for(int i=row;i<int(parent->children.size());++i)parent->children[i]->row=i;endMoveRows();
        }else{
            beginInsertRows(destination,row,row);auto child=std::make_unique<Node>();child->source=expected[row];child->parent=parent;child->row=row;
            parent->children.insert(parent->children.begin()+row,std::move(child));for(int i=row;i<int(parent->children.size());++i)parent->children[i]->row=i;endInsertRows();
        }
    }
    if(int(parent->children.size())>expected.size()){
        beginRemoveRows(destination,expected.size(),int(parent->children.size())-1);parent->children.erase(parent->children.begin()+expected.size(),parent->children.end());endRemoveRows();
    }
}
void FileStarResults::synchronizeAll(Node *parent){
    synchronize(parent);for(const auto &child:parent->children)synchronizeAll(child.get());
    if(!parent->children.empty())emit dataChanged(modelIndex(parent->children.front().get()),modelIndex(parent->children.back().get(),columnCount()-1));
}
