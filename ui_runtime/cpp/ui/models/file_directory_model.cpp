#include "file_directory_model.h"
#include "file_model.h"
#include <QScopedValueRollback>
#include <QScopeGuard>
#include "runtime/file_locations.h"
#include <QDir>
#include <QSet>
#include <QVariantList>
#include <algorithm>
#include <functional>
#include <utility>

struct FileDirectoryModel::Node {
    Node():loaded(false),pending(false),listedRoot(false),partial(false),media(0),stagedMedia(0){}
    QString path;QVariantMap metadata,error;Node *parent=nullptr;QVector<Node *> children;
    int row=0;bool loaded:1,pending:1,listedRoot:1,partial:1;quint8 media:4,stagedMedia:4;
    // Eight bytes per cached node; retired with the existing node owner.
    // Older parent reads cannot erase a newer explicit directory admission.
    quint64 readGeneration=0;
};
FileDirectoryModel::FileDirectoryModel(QObject *parent):QAbstractItemModel(parent),m_root(std::make_unique<Node>()){
    m_root->metadata={{"folder",true},{"kind","computer"}};setProperty("fileNameColumn",0);
    const auto changed=[this]{if(++m_mediaRevision==0)++m_mediaRevision;};
    connect(this,&QAbstractItemModel::rowsAboutToBeInserted,this,changed);
    connect(this,&QAbstractItemModel::rowsAboutToBeRemoved,this,changed);
    connect(this,&QAbstractItemModel::modelAboutToBeReset,this,changed);
    connect(this,&QAbstractItemModel::layoutAboutToBeChanged,this,changed);
    connect(this,&QAbstractItemModel::dataChanged,this,[changed](const QModelIndex &,const QModelIndex &,const QList<int> &roles){
        if(roles.isEmpty()||roles.contains(Qt::DisplayRole)||roles.contains(Qt::EditRole)||roles.contains(FileModel::FolderRole))changed();
    });
}
FileDirectoryModel::~FileDirectoryModel()=default;
QString FileDirectoryModel::directoryIdentity(QString path){
    if(path.isEmpty())return {};
    path=QDir::cleanPath(QDir::fromNativeSeparators(path));
#ifdef Q_OS_WIN
    if(path.size()==2&&path[1]==':')path+='/';path=path.toCaseFolded();
#endif
    return path;
}
FileDirectoryModel::Node *FileDirectoryModel::node(const QModelIndex &index)const{
    return index.isValid()&&index.model()==this?static_cast<Node *>(index.internalPointer()):m_root.get();
}
QModelIndex FileDirectoryModel::modelIndex(Node *entry,int column)const{
    return entry&&entry!=m_root.get()&&column>=0&&column<4?createIndex(entry->row,column,entry):QModelIndex();
}
QModelIndex FileDirectoryModel::index(int row,int column,const QModelIndex &parent)const{
    if(row<0||column<0||column>=4||(parent.isValid()&&parent.column()!=0))return {};
    const auto *entry=node(parent);return row<entry->children.size()?modelIndex(entry->children[row],column):QModelIndex();
}
QModelIndex FileDirectoryModel::index(const QString &path,int column)const{return modelIndex(m_nodes.value(directoryIdentity(path)).get(),column);}
QModelIndex FileDirectoryModel::parent(const QModelIndex &index)const{return index.isValid()?modelIndex(node(index)->parent):QModelIndex();}
int FileDirectoryModel::rowCount(const QModelIndex &parent)const{return parent.isValid()&&parent.column()!=0?0:node(parent)->children.size();}
bool FileDirectoryModel::hasChildren(const QModelIndex &parent)const{
    if(parent.isValid()&&parent.column()!=0)return false;
    const auto *entry=node(parent);return entry->metadata.value("folder").toBool()&&(!entry->loaded||!entry->children.isEmpty());
}
bool FileDirectoryModel::canFetchMore(const QModelIndex &parent)const{
    if(parent.isValid()&&parent.column()!=0)return false;
    const auto *entry=node(parent);return entry->metadata.value("folder").toBool()&&!entry->loaded&&!entry->pending&&entry->error.isEmpty();
}
void FileDirectoryModel::fetchMore(const QModelIndex &parent){if(canFetchMore(parent))requestDirectory(filePath(parent));}
QString FileDirectoryModel::filePath(const QModelIndex &index)const{return index.isValid()?node(index)->path:QString();}
QString FileDirectoryModel::fileName(const QModelIndex &index)const{return node(index)->metadata.value("name").toString();}
bool FileDirectoryModel::isDir(const QModelIndex &index)const{return node(index)->metadata.value("folder").toBool();}
qint64 FileDirectoryModel::size(const QModelIndex &index)const{return node(index)->metadata.value("bytes",-1).toLongLong();}
QVariantMap FileDirectoryModel::cachedEntryMetadata(const QModelIndex &index)const{return node(index)->metadata;}
QVariant FileDirectoryModel::metadataValue(const QModelIndex &index,const QString &key,const QVariant &fallback)const{
    const auto *entry=node(index);return key==QStringLiteral("listedRoot")?QVariant(entry->listedRoot):entry->metadata.value(key,fallback);
}
bool FileDirectoryModel::isListedRoot(const QModelIndex &index)const{return node(index)->listedRoot;}
QVariantMap FileDirectoryModel::entryMetadata(const QModelIndex &index)const{
    auto result=node(index)->metadata;result.insert("listedRoot",node(index)->listedRoot);return result;
}
QVariant FileDirectoryModel::data(const QModelIndex &index,int role)const{
    if(!index.isValid())return {};
    if(role==FileModel::MediaClassificationRole){const auto value=node(index)->media;return value?QVariant(int(value)-1):QVariant();}
    if(role==Qt::DisplayRole||role==Qt::EditRole)return index.column()==0?QVariant(fileName(index)):QVariant();
    if(role==Qt::ToolTipRole)return filePath(index);
    return {};
}
void FileDirectoryModel::clearStagedMedia(){for(const auto &entry:std::as_const(m_nodes))entry->stagedMedia=0;}
bool FileDirectoryModel::stageMedia(const QModelIndex &index,int flags,quint64 revision){
    if(revision!=m_mediaRevision||!index.isValid()||index.model()!=this||flags<0||flags>7)return false;
    node(index)->stagedMedia=quint8(flags+1);return true;
}
bool FileDirectoryModel::commitStagedMedia(quint64 revision){
    if(revision!=m_mediaRevision)return false;
    for(const auto &entry:std::as_const(m_nodes))if(entry->stagedMedia){entry->media=entry->stagedMedia;entry->stagedMedia=0;}
    return true;
}
Qt::ItemFlags FileDirectoryModel::flags(const QModelIndex &index)const{
    if(!index.isValid())return capabilities(false,false,false,false,m_readOnly,0);
    const auto *entry=node(index);return capabilities(true,isDir(index),entry->parent!=m_root.get(),entry->metadata.value("provisional").toBool(),m_readOnly,index.column());
}
Qt::ItemFlags FileDirectoryModel::capabilities(bool valid,bool folder,bool hasParent,bool provisional,bool readOnly,int column){
    if(!valid)return Qt::ItemIsDropEnabled;auto result=Qt::ItemIsEnabled|Qt::ItemIsSelectable|Qt::ItemIsDragEnabled;
    if(!folder)result|=Qt::ItemNeverHasChildren;if(!readOnly&&column==0){if(folder)result|=Qt::ItemIsDropEnabled;if(hasParent&&!provisional)result|=Qt::ItemIsEditable;}return result;
}
FileDirectoryModel::Node *FileDirectoryModel::append(Node *parent,QString path,QVariantMap metadata){
    auto entry=std::make_shared<Node>();entry->parent=parent;entry->path=std::move(path);entry->metadata=std::move(metadata);entry->row=parent->children.size();
    auto *pointer=entry.get();m_nodes.insert(directoryIdentity(entry->path),std::move(entry));parent->children.append(pointer);return pointer;
}
FileDirectoryModel::Node *FileDirectoryModel::ensureDirectory(const QString &address){
    const auto finished=qScopeGuard([this]{if(!m_structuralChange)emit structuralChangeFinished();});
    const QScopedValueRollback<bool> changing(m_structuralChange,true);
    if(address.isEmpty())return m_root.get();
    auto path=QDir::cleanPath(QDir::fromNativeSeparators(address));if(auto existing=m_nodes.value(directoryIdentity(path)))return existing.get();
    QString root,rest;
#ifdef Q_OS_WIN
    if(path.size()>=2&&path[1]==':'){root=path.left(2)+"/";rest=path.mid(2);while(rest.startsWith('/'))rest.remove(0,1);}
    else if(path.startsWith("//")){const auto server=path.mid(2).section('/',0,0);if(server.isEmpty())return nullptr;root="//"+server;rest=path.mid(root.size());while(rest.startsWith('/'))rest.remove(0,1);}
    else return nullptr;
#else
    if(!path.startsWith('/'))return nullptr;root="/";rest=path.mid(1);
#endif
    Node *parent=m_root.get();QString current=root;
    auto add=[&](const QString &part){
        const auto key=directoryIdentity(current);if(auto known=m_nodes.value(key)){parent=known.get();return;}
        const int row=parent->children.size();beginInsertRows(modelIndex(parent),row,row);
        parent=append(parent,current,{{"name",part},{"folder",true},{"kind","anchor"},{"provisional",true}});endInsertRows();
    };
    add(root);
    for(const auto &part:rest.split('/',Qt::SkipEmptyParts)){current=QDir(current).filePath(part);add(part);}
    return parent;
}
QModelIndex FileDirectoryModel::setRootPath(const QString &path){
    const auto generation=++m_rootGeneration;
    if(m_structuralChange){QMetaObject::invokeMethod(this,[this,path,generation]{if(generation==m_rootGeneration)setRootPath(path);},Qt::QueuedConnection);return index(path);}
    auto *entry=ensureDirectory(path);if(!entry)return {};m_rootPath=entry->path;
    if(!entry->loaded&&!entry->pending&&entry->error.isEmpty())requestDirectory(entry->path);return modelIndex(entry);
}
void FileDirectoryModel::markDirectoryPending(const QString &path,quint64 readGeneration){if(auto *entry=ensureDirectory(path)){entry->pending=true;entry->readGeneration=qMax(entry->readGeneration,readGeneration);}}
void FileDirectoryModel::clearDirectoryPending(const QString &path){auto *entry=path.isEmpty()?m_root.get():m_nodes.value(directoryIdentity(path)).get();if(entry)entry->pending=false;}
void FileDirectoryModel::discardProvisionalDirectory(const QString &path,const QString &retainedPath){
    const auto finished=qScopeGuard([this]{if(!m_structuralChange)emit structuralChangeFinished();});
    const QScopedValueRollback<bool> changing(m_structuralChange,true);
    auto entry=m_nodes.value(directoryIdentity(path));
    while(entry&&entry->metadata.value("provisional").toBool()&&directoryIdentity(entry->path)!=directoryIdentity(retainedPath)){
        auto *parent=entry->parent;const int row=entry->row;
        beginRemoveRows(modelIndex(parent),row,row);parent->children.removeAt(row);
        for(int i=row;i<parent->children.size();++i)parent->children[i]->row=i;
        erase(entry.get());endRemoveRows();
        if(parent==m_root.get()||!parent->children.isEmpty())break;
        entry=m_nodes.value(directoryIdentity(parent->path));
    }
}
void FileDirectoryModel::clearDirectoryError(const QString &path){auto *entry=path.isEmpty()?m_root.get():m_nodes.value(directoryIdentity(path)).get();if(entry)entry->error.clear();}
bool FileDirectoryModel::directoryLoadedFromCache(const QString &path)const{
    const auto *entry=path.isEmpty()?m_root.get():m_nodes.value(directoryIdentity(path)).get();return entry&&entry->loaded;
}
bool FileDirectoryModel::directoryPending(const QString &path)const{
    const auto *entry=path.isEmpty()?m_root.get():m_nodes.value(directoryIdentity(path)).get();return entry&&entry->pending;
}
QVariantMap FileDirectoryModel::directoryError(const QString &path)const{
    const auto *entry=path.isEmpty()?m_root.get():m_nodes.value(directoryIdentity(path)).get();return entry?entry->error:QVariantMap();
}
QStringList FileDirectoryModel::loadedDirectoryPaths()const{
    QStringList result;if(m_root->loaded)result.append(QString());for(const auto &entry:m_nodes)if(entry->loaded)result.append(entry->path);return result;
}
void FileDirectoryModel::erase(Node *entry){
    QVector<Node *> pending{entry};
    while(!pending.isEmpty()){auto *current=pending.takeLast();pending.append(current->children);m_nodes.remove(directoryIdentity(current->path));}
}
void FileDirectoryModel::retainDirectories(const QStringList &paths){
    const auto finished=qScopeGuard([this]{if(!m_structuralChange)emit structuralChangeFinished();});
    const QScopedValueRollback<bool> changing(m_structuralChange,true);
    const QScopedValueRollback<bool> retiring(m_cacheRetirement,true);
    QSet<Node *> active{m_root.get()},anchors{m_root.get()};
    for(const auto &path:paths){
        auto *entry=path.isEmpty()?m_root.get():m_nodes.value(directoryIdentity(path)).get();
        if(!entry)continue;active.insert(entry);
        for(auto *ancestor=entry;ancestor;ancestor=ancestor->parent)anchors.insert(ancestor);
    }
    QVector<Node *> pending{m_root.get()};
    while(!pending.isEmpty()){
        auto *entry=pending.takeLast();
        // Active directories retain their immediate rows. Other ancestors need
        // only navigation anchors; closed branches retain no descendant tree.
        const bool complete=active.contains(entry);
        for(int last=entry->children.size()-1;last>=0;){
            const auto removable=[&](Node *child){
                return !complete&&!anchors.contains(child);
            };
            if(!removable(entry->children[last])){pending.append(entry->children[last]);--last;continue;}
            int first=last;while(first>0&&removable(entry->children[first-1]))--first;
            beginRemoveRows(modelIndex(entry),first,last);
            const auto removed=entry->children.mid(first,last-first+1);entry->children.remove(first,last-first+1);
            for(int row=first;row<entry->children.size();++row)entry->children[row]->row=row;
            for(auto *child:removed)erase(child);entry->loaded=false;endRemoveRows();last=first-1;
        }
    }
}
bool FileDirectoryModel::renameCachedEntry(const QString &before,const QString &after,int mediaFlags){
    const auto entry=m_nodes.value(directoryIdentity(before));if(!entry)return false;
    const auto existing=m_nodes.value(directoryIdentity(after));if(existing&&existing!=entry)return false;
    const auto name=QDir::fromNativeSeparators(after).section('/',-1);if(name.isEmpty())return false;
    std::function<void(Node *,const QString &)> rebase=[&](Node *node,const QString &path){
        auto owned=m_nodes.take(directoryIdentity(node->path));node->path=path;node->metadata.insert("path",path);
        m_nodes.insert(directoryIdentity(path),std::move(owned));
        for(auto *child:node->children)rebase(child,QDir(path).filePath(child->metadata.value("name").toString()));
    };
    const auto root=directoryIdentity(m_rootPath),old=directoryIdentity(before);
    if(root==old||root.startsWith(old+'/'))m_rootPath=after+m_rootPath.mid(before.size());
    rebase(entry.get(),after);entry->metadata.insert("name",name);entry->metadata.remove("displayName");
    entry->media=mediaFlags>=0&&mediaFlags<=7&&!entry->metadata.value("folder").toBool()?quint8(mediaFlags+1):0;entry->stagedMedia=0;
    emit dataChanged(modelIndex(entry.get()),modelIndex(entry.get(),3));return true;
}
bool FileDirectoryModel::applyDirectory(const QString &path,const QVariantMap &snapshot){
    const auto finished=qScopeGuard([this]{if(!m_structuralChange)emit structuralChangeFinished();});
    const QScopedValueRollback<bool> changing(m_structuralChange,true);
    auto *parent=snapshot.value("ok").toBool()?ensureDirectory(path):path.isEmpty()?m_root.get():m_nodes.value(directoryIdentity(path)).get();
    if(!parent){emit directoryReadFailed(path,snapshot);return false;}parent->pending=false;
    if(!snapshot.value("ok").toBool()){
        const bool repeated=!parent->error.isEmpty()&&parent->error.value("stage")==snapshot.value("stage")&&parent->error.value("nativeStatus")==snapshot.value("nativeStatus");
        parent->error=snapshot;if(!repeated)emit directoryReadFailed(path,snapshot);return false;
    }
    const auto displayPath=FileLocations::localAddress(snapshot.value("path",path).toString(),{});
    const bool trustedPresentation=snapshot.value("presentationPathTrusted",true).toBool();
    if(trustedPresentation&&!path.isEmpty()&&directoryIdentity(displayPath)==directoryIdentity(path)&&parent->path!=displayPath){
        const auto oldPath=parent->path;
        const auto rebase=[&](auto &&self,Node *entry)->void{
            entry->path=displayPath+entry->path.mid(oldPath.size());
            entry->metadata.insert("path",entry->path);
            for(auto *child:entry->children)self(self,child);
        };
        rebase(rebase,parent);
        parent->metadata.insert("name",displayPath.endsWith('/')?displayPath:QDir::fromNativeSeparators(displayPath).section('/',-1));
        if(directoryIdentity(m_rootPath)==directoryIdentity(displayPath))m_rootPath=displayPath;
    }
    const auto rows=snapshot.value("entries").toList();const bool hasMedia=snapshot.contains("mediaClassification");
    const bool compareContent=parent->loaded&&!snapshot.value("cachedSnapshot").toBool();bool contentChanged=false;
    const auto media=hasMedia?snapshot.value("mediaClassification").toByteArray():QByteArray();
    if(hasMedia&&media.size()!=rows.size()){parent->error={{"ok",false},{"stage","media-schema"}};emit directoryReadFailed(path,parent->error);return false;}
    struct PendingEntry {QVariantMap metadata;quint8 media=0;};
    QHash<QString,PendingEntry> next;QStringList order;
    for(qsizetype row=0;row<rows.size();++row){
        auto metadata=rows[row].toMap();const auto name=metadata.value("name").toString();
        const quint8 mediaValue=hasMedia?quint8(media[row]):quint8(0);
        if(mediaValue>8||(hasMedia&&(metadata.value("folder").toBool()?(mediaValue!=0):(mediaValue==0)))){parent->error={{"ok",false},{"stage","media-schema"}};emit directoryReadFailed(path,parent->error);return false;}
        if(name.isEmpty()||name=="."||name==".."||name.contains(QChar::Null)||!metadata.contains("folder")||
           (parent!=m_root.get()&&(name.contains('/')||name.contains('\\')))){
            parent->error={{"ok",false},{"stage","receipt-schema"},{"readGeneration",snapshot.value("readGeneration")}};emit directoryReadFailed(path,parent->error);return false;
        }
        const auto full=FileLocations::directoryEntryPath(trustedPresentation?path:parent->path,metadata);
        if(full.isEmpty()||!QDir::isAbsolutePath(full)){
            parent->error={{"ok",false},{"stage","receipt-schema"},{"readGeneration",snapshot.value("readGeneration")}};emit directoryReadFailed(path,parent->error);return false;
        }
        const auto key=directoryIdentity(full);if(next.contains(key)){
            parent->error={{"ok",false},{"stage","receipt-duplicate"},{"readGeneration",snapshot.value("readGeneration")}};emit directoryReadFailed(path,parent->error);return false;
        }
        if(metadata.value("path").toString()!=full)metadata.insert("path",full);
        if(!metadata.contains("provisional")||metadata.value("provisional").toBool())metadata.insert("provisional",false);
        next.insert(key,{std::move(metadata),mediaValue});order.append(key);
    }
    const bool complete=snapshot.value("complete",true).toBool(),admissionChanged=complete&&!parent->loaded;
    const auto readGeneration=snapshot.value("readGeneration").toULongLong();
    parent->readGeneration=qMax(parent->readGeneration,readGeneration);
    if(complete&&parent!=m_root.get()){
        QVector<Node *> retained,removed;
        const auto root=directoryIdentity(m_rootPath);
        for(auto *child:parent->children){const auto key=directoryIdentity(child->path);
            const bool anchor=(!root.isEmpty()&&(root==key||root.startsWith(key.endsWith('/')?key:key+'/')))||isRetainedAnchor(child->path);
            (next.contains(key)||anchor||(readGeneration&&child->readGeneration>readGeneration)?retained:removed).append(child);
        }
        if(!removed.isEmpty()){
            if(compareContent)contentChanged=true;
            auto reordered=retained;reordered.append(removed);
            if(reordered!=parent->children){
                const QList<QPersistentModelIndex> parents{modelIndex(parent)};
                emit layoutAboutToBeChanged(parents,QAbstractItemModel::VerticalSortHint);
                const auto old=persistentIndexList();parent->children=std::move(reordered);
                for(int i=0;i<parent->children.size();++i)parent->children[i]->row=i;
                QModelIndexList fresh;fresh.reserve(old.size());for(const auto &entry:old)fresh.append(modelIndex(node(entry),entry.column()));
                changePersistentIndexList(old,fresh);emit layoutChanged(parents,QAbstractItemModel::VerticalSortHint);
            }
            beginRemoveRows(modelIndex(parent),retained.size(),parent->children.size()-1);
            parent->children=std::move(retained);for(auto *child:removed)erase(child);endRemoveRows();
        }
    }
    for(auto *child:parent->children){
        const auto key=directoryIdentity(child->path);
        const bool previousRoot=child->listedRoot;if(complete&&parent==m_root.get())child->listedRoot=next.contains(key);
        if(next.contains(key)){
            auto pending=next.take(key);auto metadata=std::move(pending.metadata);const auto mediaValue=pending.media;
            if(snapshot.value("cachedSnapshot").toBool()&&child->metadata.value("provisional").toBool())metadata.insert("provisional",true);
            if(parent!=m_root.get()&&readGeneration&&child->readGeneration>readGeneration)continue;
            if(!metadata.value("folder").toBool()&&!child->children.isEmpty()){
                beginRemoveRows(modelIndex(child),0,child->children.size()-1);
                const auto removed=std::exchange(child->children,{});for(auto *descendant:removed)erase(descendant);endRemoveRows();
                child->loaded=false;child->pending=false;child->error.clear();
            }
            const bool mediaChanged=hasMedia&&child->media!=mediaValue;
            if(compareContent&&child->metadata.value("displayName",child->metadata.value("name"))!=metadata.value("displayName",metadata.value("name")))contentChanged=true;
            if(compareContent)for(const auto key:{"name","folder","bytes","modified","hidden"})
                if(child->metadata.value(key)!=metadata.value(key)){contentChanged=true;break;}
            if(child->metadata!=metadata||previousRoot!=child->listedRoot||mediaChanged){
                if(child->metadata.value("name")!=metadata.value("name")||child->metadata.value("displayName")!=metadata.value("displayName"))child->media=child->stagedMedia=0;
                if(hasMedia)child->media=mediaValue;
                child->metadata=metadata;child->path=metadata.value("path").toString();emit dataChanged(modelIndex(child),modelIndex(child,3));}
        }else if(complete&&parent==m_root.get())emit dataChanged(modelIndex(child),modelIndex(child,3));
        else if(complete&&!next.contains(key)){
            const auto root=directoryIdentity(m_rootPath);
            if(((!root.isEmpty()&&(root==key||root.startsWith(key.endsWith('/')?key:key+'/')))||isRetainedAnchor(child->path))&&!child->metadata.value("provisional").toBool()){
                child->metadata.insert("provisional",true);emit dataChanged(modelIndex(child),modelIndex(child,3));
            }
        }
    }
    if(!next.isEmpty()){
        if(compareContent&&!parent->partial)contentChanged=true;
        const int first=parent->children.size();beginInsertRows(modelIndex(parent),first,first+next.size()-1);
        for(const auto &key:order)if(next.contains(key)){
            auto pending=next.take(key);auto metadata=std::move(pending.metadata);
            auto *child=append(parent,metadata.value("path").toString(),metadata);if(hasMedia)child->media=pending.media;child->listedRoot=parent==m_root.get()&&metadata.value("listedRoot",complete).toBool();
        }
        endInsertRows();
    }
    if(contentChanged)emit confirmedDirectoryContentChanged(parent->path);
    if(complete){
        parent->partial=snapshot.value("cachedSnapshot").toBool()&&snapshot.value("cachedPartial").toBool();
        const bool provisionalChanged=parent->metadata.value("provisional").toBool()&&!snapshot.value("cachedSnapshot").toBool();
        parent->loaded=true;if(!snapshot.value("cachedSnapshot").toBool()){parent->error.clear();parent->metadata.insert("provisional",false);}
        // Completion changes the directory row's visibility/deferred-child data,
        // not just its children. Standard proxies must see that publication
        // before the custom directory-ready notification restores the view.
        if(parent!=m_root.get())emit dataChanged(modelIndex(parent),modelIndex(parent,3),provisionalChanged?QList<int>{}:QList<int>{FileModel::EntryVisibleRole,FileModel::DeferredChildrenRole});
        // Existing child admission also depends on the parent's completed state.
        // Rows inserted during a partial receipt were deliberately rejected by
        // projections; publish their changed dependency through Qt's model API.
        if(admissionChanged&&!parent->children.isEmpty())emit dataChanged(modelIndex(parent->children.first()),modelIndex(parent->children.last(),3),{FileModel::EntryVisibleRole,FileModel::DeferredChildrenRole});
        emit directoryLoaded(parent->path);
    }return true;
}
