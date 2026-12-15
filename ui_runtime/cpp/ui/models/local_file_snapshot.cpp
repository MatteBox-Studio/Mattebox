#include "local_file_snapshot.h"
#include "../controls/file_tree.h"
#include "local_files.h"
#include "file_model.h"
#include "runtime/file_bookmarks.h"
#include "runtime/file_locations.h"
#include <QDir>
#include <QMimeData>
#include <QJsonDocument>
#include <QJsonArray>
#include <QJsonObject>
#include <QPersistentModelIndex>
#include <QtEndian>
#include <QUrl>
#include <functional>
#include <algorithm>
#include <utility>

struct LocalFileSnapshotCapture::State {
  QPointer<LocalFiles> source;QString directory;QSet<QString> identities;QStringList directories;
  QList<QPersistentModelIndex> ancestors;QList<QVariantMap> ancestorMetadata;QStringList ancestorPaths;int ancestor=0,directoryIndex=0,row=0;
  quint64 lease=0;bool valid=true,header=true;QByteArray pending;qsizetype offset=0;
  bool capturesChildren(const QModelIndex &parent)const{
    return !source||identities.contains(LocalFiles::pathIdentity(source->filePath(parent)));
  }
  bool removesAnchor(const QModelIndex &parent,int first,int last)const{
    if(!source)return true;const auto root=LocalFiles::pathIdentity(directory);if(root.isEmpty())return false;
    for(int row=first;row<=last;++row){const auto path=LocalFiles::pathIdentity(source->filePath(source->index(row,0,parent)));
      if(!path.isEmpty()&&(root==path||root.startsWith(path.endsWith('/')?path:path+'/')))return true;}
    return false;
  }
  bool affectsData(const QModelIndex &first,const QModelIndex &last)const{
    if(capturesChildren(first.parent()))return true;
    for(int i=0;i<ancestors.size();++i){const auto &ancestor=ancestors.at(i);
      if(ancestor.isValid()&&ancestor.parent()==first.parent()&&ancestor.row()>=first.row()&&ancestor.row()<=last.row()&&
         (source->filePath(ancestor)!=ancestorPaths.at(i)||source->cachedEntryMetadata(ancestor)!=ancestorMetadata.at(i)))return true;}
    return false;
  }
  bool record(const QVariantMap &value){
    const auto bytes=QJsonDocument::fromVariant(value).toJson(QJsonDocument::Compact);
    // Native directory receipts have a 4 MiB frame bound; JSON escaping can
    // expand one record. The bound is per record, never a directory row cap.
    if(bytes.isEmpty()||bytes.size()>8*1024*1024)return false;
    pending.resize(4);qToBigEndian(quint32(bytes.size()),reinterpret_cast<uchar *>(pending.data()));pending.append(bytes);offset=0;return true;
  }
  bool entry(const QModelIndex &index){
    if(!source||!index.isValid())return false;const auto item=index.siblingAtColumn(0);
    const auto path=source->filePath(item);auto metadata=source->cachedEntryMetadata(item);
    const auto display=source->data(item,Qt::DisplayRole).toString();if(!display.isEmpty())metadata.insert("displayName",display);
    if(!item.parent().isValid()){metadata.insert("listedRoot",source->isListedRoot(item));metadata.insert("path",path);}
    return record({{"path",path},{"parent",source->filePath(item.parent())},{"metadata",metadata},
                   {"complete",identities.contains(LocalFiles::pathIdentity(path))}});
  }
};
LocalFileSnapshotCapture::LocalFileSnapshotCapture(QObject *owner):QObject(owner),m_capture(std::make_unique<State>()){}
LocalFileSnapshotCapture::~LocalFileSnapshotCapture(){if(m_capture->source&&m_capture->lease)m_capture->source->releaseSnapshotDirectories(m_capture->lease);}
bool LocalFileSnapshotCapture::uses(const LocalFiles *source)const{return m_capture->source==source;}
bool LocalFileSnapshotCapture::invalidated()const{return !m_capture->valid;}
LocalFiles *LocalFileSnapshotCapture::source()const{return m_capture->source.data();}
bool LocalFileSnapshotCapture::restart(){
  auto &state=*m_capture;auto *source=state.source.data();
  if(!source||source->structuralChangeInProgress())return false;
  for(const auto &path:std::as_const(state.directories)){
    if(!source->isDirectoryLoaded(path))return false;
    const auto index=source->index(path);if(!path.isEmpty()&&!index.isValid())return false;
    if(LocalFiles::pathIdentity(path)!=LocalFiles::pathIdentity(state.directory)&&
       !state.identities.contains(LocalFiles::pathIdentity(source->filePath(index.parent()))))return false;
  }
  QList<QPersistentModelIndex> ancestors;QStringList paths;QList<QVariantMap> metadata;
  for(auto index=source->index(state.directory);index.isValid();index=index.parent()){
    if(ancestors.size()>=64)return false;ancestors.prepend(QPersistentModelIndex(index.siblingAtColumn(0)));
  }
  for(const auto &index:std::as_const(ancestors)){paths.append(source->filePath(index));metadata.append(source->cachedEntryMetadata(index));}
  state.ancestors=std::move(ancestors);state.ancestorPaths=std::move(paths);state.ancestorMetadata=std::move(metadata);
  state.ancestor=state.directoryIndex=state.row=0;state.valid=true;state.header=true;state.pending.clear();state.offset=0;
  return true;
}
LocalFileSnapshotCapture *LocalFileSnapshotCapture::create(LocalFiles *source,const QString &directory,const QSet<QString> &expanded,QObject *owner,const char **reason){
  const auto reject=[reason](const char *value)->LocalFileSnapshotCapture *{if(reason)*reason=value;return nullptr;};if(reason)*reason="none";
  if(!source||!owner)return reject("invalid-owner");auto capture=std::unique_ptr<LocalFileSnapshotCapture>(new LocalFileSnapshotCapture(owner));auto &state=*capture->m_capture;
  state.source=source;state.directory=directory;QSet<QString> retained=expanded;const auto rootIdentity=LocalFiles::pathIdentity(directory);
  for(const auto &path:expanded){auto cursor=source->index(path);if(!cursor.isValid())return reject("missing-index");int depth=0;
    while(LocalFiles::pathIdentity(source->filePath(cursor))!=rootIdentity){if(++depth>64)return reject("ancestor-depth");
      cursor=cursor.parent();const auto parentPath=source->filePath(cursor);const auto parentIdentity=LocalFiles::pathIdentity(parentPath);
      if(parentIdentity==rootIdentity)break;if(!cursor.isValid())return reject("outside-root");retained.insert(parentPath);}}
  auto paths=retained.values();paths.prepend(directory);
  for(const auto &path:std::as_const(paths)){const auto identity=LocalFiles::pathIdentity(path);
    if(!state.identities.contains(identity)){state.identities.insert(identity);state.directories.append(path);}}
  std::sort(state.directories.begin(),state.directories.end(),[](const QString &a,const QString &b){return a.size()==b.size()?a<b:a.size()<b.size();});
  for(const auto &path:std::as_const(state.directories)){
    if(!source->isDirectoryLoaded(path))return reject("directory-not-loaded");const auto index=source->index(path);if(!path.isEmpty()&&!index.isValid())return reject("missing-index");
    if(LocalFiles::pathIdentity(path)!=LocalFiles::pathIdentity(directory)){
      const auto parent=LocalFiles::pathIdentity(source->filePath(index.parent()));if(!state.identities.contains(parent))return reject("missing-expanded-parent");
    }
  }
  for(auto index=source->index(directory);index.isValid();index=index.parent()){
    if(state.ancestors.size()>=64)return reject("ancestor-depth");state.ancestors.prepend(QPersistentModelIndex(index.siblingAtColumn(0)));
  }
  for(const auto &index:std::as_const(state.ancestors)){state.ancestorPaths.append(source->filePath(index));state.ancestorMetadata.append(source->cachedEntryMetadata(index));}
  state.lease=source->retainSnapshotDirectories(directory,retained,capture.get());if(!state.lease)return reject("lease-refused");
  QObject::connect(source,&QAbstractItemModel::rowsAboutToBeInserted,capture.get(),[pointer=capture.get()](const QModelIndex &parent,int,int){if(pointer->m_capture->capturesChildren(parent))pointer->m_capture->valid=false;});
  QObject::connect(source,&QAbstractItemModel::rowsAboutToBeRemoved,capture.get(),[pointer=capture.get()](const QModelIndex &parent,int first,int last){
    if(pointer->m_capture->capturesChildren(parent)||pointer->m_capture->removesAnchor(parent,first,last))pointer->m_capture->valid=false;
  });
  QObject::connect(source,&QAbstractItemModel::modelAboutToBeReset,capture.get(),[pointer=capture.get()]{pointer->m_capture->valid=false;});
  QObject::connect(source,&QAbstractItemModel::layoutAboutToBeChanged,capture.get(),[pointer=capture.get()](const QList<QPersistentModelIndex> &parents,QAbstractItemModel::LayoutChangeHint){
    if(parents.isEmpty()){pointer->m_capture->valid=false;return;}
    for(const auto &parent:parents)if(pointer->m_capture->capturesChildren(parent)){pointer->m_capture->valid=false;return;}
  });
  QObject::connect(source,&QAbstractItemModel::dataChanged,capture.get(),[pointer=capture.get()](const QModelIndex &first,const QModelIndex &last,const QList<int> &roles){
    if(!roles.isEmpty()&&std::all_of(roles.cbegin(),roles.cend(),[](int role){return role==Qt::DecorationRole||role==FileModel::StarredRole||role==FileModel::EntryVisibleRole||role==FileModel::DeferredChildrenRole;}))return;
    if(pointer->m_capture->affectsData(first,last))pointer->m_capture->valid=false;
  });
  return capture.release();
}
FolderTabCache::ChunkResult LocalFileSnapshotCapture::next(QByteArray *chunk){
  auto &state=*m_capture;if(!chunk||!state.valid||!state.source)return FolderTabCache::ChunkResult::Error;chunk->clear();
  int examined=0;while(chunk->size()<FolderTabCache::maximumChunkBytes){
    if(state.offset<state.pending.size()){
      const auto amount=qMin(qsizetype(FolderTabCache::maximumChunkBytes)-chunk->size(),state.pending.size()-state.offset);
      chunk->append(state.pending.constData()+state.offset,amount);state.offset+=amount;if(state.offset<state.pending.size())break;
      state.pending.clear();state.offset=0;continue;
    }
    if(state.header){state.header=false;if(!state.record({{"schema",2},{"directory",state.directory}}))return FolderTabCache::ChunkResult::Error;continue;}
    if(state.ancestor<state.ancestors.size()){
      if(!state.entry(state.ancestors.at(state.ancestor++)))return FolderTabCache::ChunkResult::Error;
      if(++examined>=128)break;continue;
    }
    if(state.directoryIndex>=state.directories.size())break;
    const auto directory=state.directories.at(state.directoryIndex);const auto parent=state.source->index(directory);
    if(!state.source->isDirectoryLoaded(directory)||(!directory.isEmpty()&&!parent.isValid()))return FolderTabCache::ChunkResult::Error;
    if(state.row>=state.source->rowCount(parent)){++state.directoryIndex;state.row=0;continue;}
    const auto index=state.source->index(state.row++,0,parent);if(state.source->entryVisible(index)&&!state.entry(index))return FolderTabCache::ChunkResult::Error;
    if(++examined>=128){if(chunk->isEmpty()&&state.pending.isEmpty()&&!state.record({{"skip",true}}))return FolderTabCache::ChunkResult::Error;break;}
  }
  if(chunk->isEmpty()&&!state.pending.isEmpty())return next(chunk);
  return chunk->isEmpty()?FolderTabCache::ChunkResult::End:FolderTabCache::ChunkResult::Data;
}

struct LocalFileSnapshotChunkDecoder::State {
  explicit State(QString value):directory(std::move(value)),rows(std::make_shared<LocalFileRows>()){
    rows->directory=directory;rows->startupPreview=true;
  }
  QString directory;QByteArray pending;quint32 expected=0;bool valid=true,header=false,finished=false;
  std::shared_ptr<LocalFileRows> rows;
  bool record(const QVariantMap &fields){
    if(!header){header=true;return fields.value("schema").toInt()==2&&
      LocalFiles::pathIdentity(fields.value("directory").toString())==LocalFiles::pathIdentity(directory);}
    if(fields.size()==1&&fields.value("skip").toBool())return true;
    LocalFileRows::Row row;const auto metadata=fields.value("metadata").toMap();
    row.path=fields.value("path").toString();row.parentPath=fields.value("parent").toString();row.editName=metadata.value("name").toString();
    const auto identity=LocalFiles::pathIdentity(row.path),parent=LocalFiles::pathIdentity(row.parentPath);
    if(identity.isEmpty()||!QDir::isAbsolutePath(row.path)||row.path.contains(QChar::Null)||row.path.size()>32768||
       row.editName.isEmpty()||row.editName.contains(QChar::Null)||rows->paths.contains(identity)||
       metadata.value("folder").metaType().id()!=QMetaType::Bool||fields.value("complete").metaType().id()!=QMetaType::Bool)return false;
    const auto scope=LocalFiles::pathIdentity(directory),scopePrefix=scope.endsWith('/')?scope:scope+'/';
    const auto prefix=identity.endsWith('/')?identity:identity+'/';
    if(!scope.isEmpty()&&identity!=scope&&!identity.startsWith(scopePrefix)&&!scope.startsWith(prefix))return false;
    if(!row.parentPath.isEmpty()){
      const auto found=rows->paths.constFind(parent);if(found==rows->paths.cend()||!rows->rows.at(*found).folder)return false;
      if(row.editName=="."||row.editName==".."||row.editName.contains('/')||row.editName.contains('\\')||
         LocalFiles::pathIdentity(QDir(row.parentPath).filePath(row.editName))!=identity)return false;
      row.parent=*found;
    }
    row.folder=metadata.value("folder").toBool();row.provisional=metadata.value("provisional").toBool();row.visible=row.parentPath.isEmpty()?metadata.value("listedRoot").toBool():LocalFiles::entryVisible(row.parentPath,row.editName,row.folder,metadata.value("hidden").toBool());row.hasChildren=row.folder;
    row.childrenComplete=fields.value("complete").toBool();if(row.childrenComplete&&!row.folder)return false;
    row.bytes=metadata.value("bytes").toLongLong();const auto modified=metadata.value("modified").toLongLong();if(modified)row.modified=QDateTime::fromMSecsSinceEpoch(modified);
    for(int column=0;column<4;++column)row.display[column]=LocalFiles::displayMetadata(metadata,column);const int at=rows->rows.size();rows->paths.insert(identity,at);
    if(row.parent<0)rows->roots.append(at);else rows->rows[row.parent].children.append(at);
    rows->startupMetadata.insert(identity,metadata);rows->rows.append(std::move(row));return true;
  }
};
LocalFileSnapshotChunkDecoder::LocalFileSnapshotChunkDecoder(const QString &directory):m_decoder(std::make_unique<State>(directory)){}
LocalFileSnapshotChunkDecoder::~LocalFileSnapshotChunkDecoder()=default;
bool LocalFileSnapshotChunkDecoder::append(const QByteArray &chunk){
  auto &state=*m_decoder;if(!state.valid||state.finished||chunk.isEmpty()||chunk.size()>FolderTabCache::maximumChunkBytes)return false;
  if(chunk.startsWith("CRFS1")){
    // Previously persisted snapshots used one authenticated, compressed JSON
    // record. Decode it through the same row validator as current snapshots.
    if(state.header||state.expected||!state.pending.isEmpty()||chunk.size()<9){state.valid=false;return false;}
    const auto size=qFromBigEndian<quint32>(reinterpret_cast<const uchar *>(chunk.constData()+5));
    if(!size||size>4*1024*1024){state.valid=false;return false;}
    const auto plain=qUncompress(chunk.mid(5));if(plain.size()!=size){state.valid=false;return false;}
    QJsonParseError error;const auto document=QJsonDocument::fromJson(plain,&error);
    if(error.error!=QJsonParseError::NoError||!document.isObject()){state.valid=false;return false;}
    const auto record=document.object();const auto schema=record.value("schema"),directory=record.value("directory"),entries=record.value("rows");
    if(schema.toInt()!=1||!directory.isString()||!entries.isArray()||entries.toArray().size()>2048||
       !state.record({{"schema",2},{"directory",directory.toString()}})){state.valid=false;return false;}
    const auto scope=LocalFiles::pathIdentity(state.directory);
    const auto scopePrefix=scope.endsWith('/')?scope:scope+'/';
    for(const auto &entry:entries.toArray()){
      if(!entry.isObject()){state.valid=false;return false;}
      auto fields=entry.toObject().toVariantMap();const auto path=fields.value("path").toString();
      if(path.isEmpty()||!QDir::isAbsolutePath(path)||path.contains(QChar::Null)||path.size()>32768){state.valid=false;return false;}
      const auto identity=LocalFiles::pathIdentity(path),prefix=identity.endsWith('/')?identity:identity+'/';
      if(identity!=scope&&!identity.startsWith(scopePrefix)&&!scope.startsWith(prefix))continue;
      // Legacy captures could include siblings of an ancestor.  Once those
      // out-of-scope rows are omitted, ancestor listings are no longer complete.
      if(identity!=scope&&scope.startsWith(prefix)){
        if(fields.value("complete").metaType().id()!=QMetaType::Bool){state.valid=false;return false;}
        fields.insert("complete",false);
      }
      if(!state.record(fields)){state.valid=false;return false;}
    }
    return true;
  }
  state.pending.append(chunk);qsizetype consumed=0;
  while(true){
    if(!state.expected){
      if(state.pending.size()-consumed<4)break;state.expected=qFromBigEndian<quint32>(reinterpret_cast<const uchar *>(state.pending.constData()+consumed));consumed+=4;
      if(!state.expected||state.expected>8*1024*1024){state.valid=false;return false;}
    }
    if(state.pending.size()-consumed<state.expected)break;
    QJsonParseError error;const auto doc=QJsonDocument::fromJson(QByteArray(state.pending.constData()+consumed,state.expected),&error);
    consumed+=state.expected;state.expected=0;
    if(error.error!=QJsonParseError::NoError||!doc.isObject()||!state.record(doc.object().toVariantMap())){state.valid=false;return false;}
  }
  if(consumed)state.pending.remove(0,consumed);return true;
}
LocalFileSnapshot::Rows LocalFileSnapshotChunkDecoder::finish(){
  auto &state=*m_decoder;if(!state.valid||state.finished||!state.header||state.expected||!state.pending.isEmpty())return {};
  state.finished=true;
  if(!state.directory.isEmpty()){
    const auto root=state.rows->paths.constFind(LocalFiles::pathIdentity(state.directory));
    if(root==state.rows->paths.cend()||!state.rows->rows.at(*root).childrenComplete)return {};
  }
  return std::move(state.rows);
}

LocalFileSnapshot::Rows LocalFileSnapshot::fromMetadata(LocalFiles *source,const QString &directory,const QVariantList &entries){
  auto rows=std::make_shared<LocalFileRows>();rows->directory=directory;
  for(int column=0;column<4;++column)rows->headers[column].insert(FileModel::ColumnKindRole,source->headerData(column,Qt::Horizontal,FileModel::ColumnKindRole));
  for(const auto &value:entries){
    const auto metadata=value.toMap();LocalFileRows::Row row;
    row.path=metadata.value("path").toString();row.parentPath=directory;row.editName=metadata.value("name").toString();
    row.folder=metadata.value("folder").toBool();row.provisional=metadata.value("provisional").toBool();row.bytes=metadata.value("bytes").toLongLong();
    const auto modified=metadata.value("modified").toLongLong();if(modified)row.modified=QDateTime::fromMSecsSinceEpoch(modified);
    row.visible=LocalFiles::entryVisible(directory,row.editName,row.folder,metadata.value("hidden").toBool());
    for(int column=0;column<4;++column)row.display[column]=LocalFiles::displayMetadata(metadata,column);
    const int at=rows->rows.size();rows->paths.insert(LocalFiles::pathIdentity(row.path),at);rows->roots.append(at);rows->rows.append(std::move(row));
  }
  return rows;
}
qint64 LocalFileSnapshot::captureTextBytes(const LocalFileRows::Row &row){
  qint64 bytes=2*qint64(row.path.size()+row.parentPath.size()+row.editName.size());
  for(const auto &value:row.display)bytes+=2*qint64(value.size());
  return bytes;
}
LocalFileSnapshot::Rows LocalFileSnapshot::capture(LocalFiles *source,const QString &directory,const QSet<QString> &expanded,qint64 budget){
  if(!source||!source->isDirectoryLoaded(directory))return {};
  auto directories=expanded;directories.insert(directory);
  if(budget>=0){
    // Count candidates without formatting row metadata. This also bounds work
    // for hidden rows that wouldn't contribute to the retained byte estimate.
    qint64 candidates=0;
    for(const auto &path:directories){
      if(!source->isDirectoryLoaded(path))continue;
      const auto index=path.isEmpty()?QModelIndex():source->index(path);
      if(!path.isEmpty()&&!index.isValid())continue;
      candidates+=source->rowCount(index)+1;
      if(captureCost(candidates,0)>budget)return {};
    }
  }
  auto rows=std::make_shared<LocalFileRows>();rows->directory=directory;
  const QList<int> roles{Qt::DisplayRole,Qt::EditRole,FileModel::IdentityRole,FileModel::ParentRole,
    FileModel::PathRole,FileModel::FolderRole,FileModel::BytesRole,FileModel::ModifiedTimeRole,
    FileModel::SharedRole,FileModel::StarredRole,FileModel::ColumnKindRole};
  for(int column=0;column<4;++column)for(const int role:roles)rows->headers[column].insert(role,source->headerData(column,Qt::Horizontal,role));
  qint64 rawBytes=0;
  bool exceeded=false;
  std::function<int(QModelIndex)> append=[&](QModelIndex index)->int{
    if(!index.isValid())return -1;
    index=index.siblingAtColumn(0);const auto path=index.data(FileModel::IdentityRole).toString();
    const auto identity=LocalFiles::pathIdentity(path);
    if(rows->paths.contains(identity))return rows->paths.value(identity);
    const int parent=append(index.parent()),position=rows->rows.size();
    if(exceeded)return -1;
    LocalFileRows::Row row;row.parent=parent;
    row.path=path;row.parentPath=index.parent().data(FileModel::IdentityRole).toString();
    row.editName=index.data(Qt::EditRole).toString();
    row.bytes=index.data(FileModel::BytesRole).toLongLong();row.folder=index.data(FileModel::FolderRole).toBool();row.visible=source->entryVisible(index);
    // Ancestor roots only establish model identity when viewing a normal
    // directory; they are not visible volume rows and must not start a full
    // capacity-probe wave while a tab snapshot is captured.
    const auto capacity=FileVolumes::instance()->capacity(path,directory.isEmpty());
    row.volumeTotal=capacity.first;row.volumeAvailable=capacity.second;
    row.modified=index.data(FileModel::ModifiedTimeRole).toDateTime();row.hasChildren=source->hasChildren(index);row.provisional=source->cachedEntryMetadata(index).value("provisional").toBool();
    for(int column=0;column<4;++column){row.display[column]=index.siblingAtColumn(column).data().toString();row.flags[column]=source->flags(index.siblingAtColumn(column));}
    if(budget>=0){
      rawBytes+=captureTextBytes(row);
      if(captureCost(position+1,rawBytes)>budget){exceeded=true;return -1;}
    }
    rows->rows.append(std::move(row));rows->paths.insert(identity,position);
    if(parent<0)rows->roots.append(position);else rows->rows[parent].children.append(position);
    return position;
  };
  auto ordered=directories.values();std::sort(ordered.begin(),ordered.end(),[](const QString &a,const QString &b){return a.size()<b.size();});
  for(const auto &path:ordered){
    if(!source->isDirectoryLoaded(path))continue;
    const auto parent=path.isEmpty()?QModelIndex():source->index(path);append(parent);
    if(exceeded)return {};
    if(!path.isEmpty()&&!parent.isValid())continue;
    for(int row=0,count=source->rowCount(parent);row<count;++row){
      const auto entry=source->index(row,0,parent);
      if(source->entryVisible(entry))append(entry);
      if(exceeded)return {};
    }
    if(parent.isValid()){const auto key=LocalFiles::pathIdentity(path);if(rows->paths.contains(key))rows->rows[rows->paths.value(key)].childrenComplete=true;}
  }
  return rows;
}
bool LocalFileSnapshot::completeForPresentation(const Rows &rows,const QString &directory,const QSet<QString> &expanded,const QString &scrollIdentity){
  if(!rows||LocalFiles::pathIdentity(rows->directory)!=LocalFiles::pathIdentity(directory))return false;
  const auto complete=[&](const QString &path){
    const auto found=rows->paths.constFind(LocalFiles::pathIdentity(path));
    return found!=rows->paths.cend()&&rows->rows.at(*found).folder&&rows->rows.at(*found).childrenComplete;
  };
  if(!directory.isEmpty()&&!complete(directory))return false;
  for(const auto &path:expanded)if(!complete(path))return false;
  return scrollIdentity.isEmpty()||rows->paths.contains(LocalFiles::pathIdentity(scrollIdentity));
}
LocalFileSnapshot::Rows LocalFileSnapshot::rebaseRows(const Rows &source,const QString &before,const QString &after){
  if(!source)return source;
  const auto directory=FileLocations::rebasePath(source->directory,before,after);
  const auto identity=LocalFiles::pathIdentity(before);
  if(directory==source->directory&&!source->paths.contains(identity))return source;
  auto rows=std::make_shared<LocalFileRows>(*source);rows->directory=directory;rows->paths.clear();
  for(int position=0;position<rows->rows.size();++position){
    auto &row=rows->rows[position];const bool renamed=LocalFiles::pathIdentity(row.path)==identity;
    row.path=FileLocations::rebasePath(row.path,before,after);row.parentPath=FileLocations::rebasePath(row.parentPath,before,after);
    if(renamed){row.editName=QDir::fromNativeSeparators(after).section('/',-1);row.display[0]=row.editName;}
    rows->paths.insert(LocalFiles::pathIdentity(row.path),position);
  }
  return rows;
}
LocalFileSnapshot::LocalFileSnapshot(Rows rows,LocalFiles *source,QObject *parent)
  :QAbstractItemModel(parent),m_rows(std::move(rows)){setProperty("fileNameColumn",0);bindNative(source);}
void LocalFileSnapshot::bindNative(LocalFiles *source){
  m_native=source;
}
void LocalFileSnapshot::bindDisclosureGuard(FileTree *tree){
  if(m_disclosureGuard==tree)return;
  // Unbind before switching or retiring a presentation: unpublished rows are
  // no longer owned by that visible view and must not reset its successor.
  disconnect(m_disclosureFinished);disconnect(m_disclosureDestroyed);m_disclosureGuard=tree;
  if(tree){
    m_disclosureFinished=connect(tree,&FileTree::disclosureAnimationFinished,this,[this]{replaceRows(std::move(m_pendingRows));});
    m_disclosureDestroyed=connect(tree,&QObject::destroyed,this,[this]{m_disclosureGuard.clear();m_pendingRows.reset();});
  }else m_pendingRows.reset();
}
void LocalFileSnapshot::replaceRows(Rows rows){
  if(!rows)return;
  if(m_disclosureGuard&&m_disclosureGuard->disclosureAnimationRunning()){m_pendingRows=rows==m_rows?Rows{}:std::move(rows);return;}
  m_pendingRows.reset();if(rows==m_rows)return;
  beginResetModel();
  m_indexBase+=quintptr(m_rows->rows.size());
  m_rows=std::move(rows);m_media.clear();m_stagedMedia.clear();endResetModel();
}
void LocalFileSnapshot::replaceRenamedRows(Rows rows,const QString &before,const QString &after){
  if(!rows||rows==m_rows)return;
  if(!m_pendingRows&&(!m_disclosureGuard||!m_disclosureGuard->disclosureAnimationRunning())&&updateStableRows(rows,before,after))return;
  replaceRows(std::move(rows));
}
bool LocalFileSnapshot::updateStableRows(const Rows &rows,const QString &before,const QString &after){
  const auto previous=m_rows;
  if(previous->roots!=rows->roots||previous->rows.size()!=rows->rows.size()||
     (!m_native&&previous->headers!=rows->headers))return false;
  for(int i=0;i<rows->rows.size();++i){
    const auto &old=previous->rows[i],&next=rows->rows[i];
    const auto path=before.isEmpty()?old.path:FileLocations::rebasePath(old.path,before,after);
    if(old.parent!=next.parent||old.children!=next.children||old.folder!=next.folder||path!=next.path)return false;
  }
  m_rows=rows;
  m_pendingRows.reset();
  const QPointer<QAbstractItemModel> owner=this;
  for(int i=0;i<rows->rows.size();++i){
    const auto &row=rows->rows[i];
    const auto &old=previous->rows[i];
    if(old.path==row.path&&old.parentPath==row.parentPath&&old.display==row.display&&old.editName==row.editName&&
       old.modified==row.modified&&old.bytes==row.bytes&&old.visible==row.visible&&old.hasChildren==row.hasChildren&&
       old.childrenComplete==row.childrenComplete&&old.provisional==row.provisional&&old.flags==row.flags&&
       old.volumeTotal==row.volumeTotal&&old.volumeAvailable==row.volumeAvailable)continue;
    if(i<m_media.size()&&old.editName!=row.editName)m_media[i]=0;
    const auto index=indexForPath(row.path);
    if(index.isValid())emit dataChanged(index,index.siblingAtColumn(3));
    if(!owner||m_rows!=rows)break;
  }
  return true;
}
int LocalFileSnapshot::number(const QModelIndex &index)const{
  if(!index.isValid()||index.model()!=this||index.internalId()<=m_indexBase)return -1;
  const auto offset=index.internalId()-m_indexBase-1;
  return offset<quintptr(m_rows->rows.size())?int(offset):-1;
}
QModelIndex LocalFileSnapshot::index(int row,int column,const QModelIndex &parent)const{
  if(row<0||column<0||column>=4||(parent.isValid()&&parent.column()!=0))return {};
  const int p=number(parent);if(parent.isValid()&&p<0)return {};
  const auto &children=p<0?m_rows->roots:m_rows->rows[p].children;
  return row<children.size()?createIndex(row,column,m_indexBase+quintptr(children[row]+1)):QModelIndex();
}
QModelIndex LocalFileSnapshot::parent(const QModelIndex &index)const{
  const int n=number(index);if(n<0)return {};
  const int p=m_rows->rows[n].parent;if(p<0)return {};
  const int grand=m_rows->rows[p].parent;
  const auto &siblings=grand<0?m_rows->roots:m_rows->rows[grand].children;
  return createIndex(siblings.indexOf(p),0,m_indexBase+quintptr(p+1));
}
int LocalFileSnapshot::rowCount(const QModelIndex &parent)const{
  if(parent.isValid()&&parent.column()!=0)return 0;
  const int p=number(parent);if(parent.isValid()&&p<0)return 0;
  return p<0?m_rows->roots.size():m_rows->rows[p].children.size();
}
QVariant LocalFileSnapshot::data(const QModelIndex &index,int role)const{
  const int n=number(index);if(n<0)return {};
  const auto &row=m_rows->rows[n];
  // Names, timestamps, sizes and structure are published by replaceRows together.
  if(m_native&&row.folder&&(role==FileModel::VolumeTotalRole||role==FileModel::VolumeAvailableRole)){
    const auto item=m_native->index(row.path,index.column());
    if(item.isValid()&&!item.parent().isValid()&&m_native->isDirectoryLoaded(row.parentPath)&&m_native->isDir(item)&&!m_native->cachedEntryMetadata(item).value("provisional").toBool()){
      const auto value=m_native->data(item,role);if(value.isValid())return value;
    }
  }
  switch(role){
  case Qt::DisplayRole:return row.display[index.column()];
  case Qt::EditRole:return index.column()==0?row.editName:row.display[index.column()];
   case Qt::ToolTipRole:case FileModel::IdentityRole:case FileModel::PathRole:return row.path;
  case FileModel::ParentRole:return row.parentPath;
  case FileModel::BytesRole:return row.bytes;
  case FileModel::VolumeTotalRole:return row.volumeTotal>0?QVariant(row.volumeTotal):QVariant();
  case FileModel::VolumeAvailableRole:return row.volumeTotal>0?QVariant(row.volumeAvailable):QVariant();
  case FileModel::FolderRole:return row.folder;
  case FileModel::MediaClassificationRole:{const auto value=n<m_media.size()?quint8(m_media[n]):0;return value?QVariant(int(value)-1):QVariant();}
  case FileModel::EntryVisibleRole:return row.visible;
  case FileModel::DeferredChildrenRole:return row.hasChildren&&row.children.isEmpty();
  case FileModel::ModifiedTimeRole:return row.modified;
  case FileModel::StarredRole:return FileBookmarks::instance()->isStarred(row.path);
  case FileModel::SharedRole:return false;
  case FileModel::ColumnKindRole:return m_native?m_native->headerData(index.column(),Qt::Horizontal,role):m_rows->headers[index.column()].value(role);
  default:return {};
  }
}
void LocalFileSnapshot::clearStagedMedia(){m_stagedMedia.clear();}
bool LocalFileSnapshot::stageMedia(const QModelIndex &index,int flags,quint64 revision){
  if(revision!=1||!index.isValid()||index.model()!=this||flags<0||flags>7)return false;
  const int n=number(index);if(n<0)return false;
  if(m_stagedMedia.size()!=m_rows->rows.size())m_stagedMedia=QByteArray(m_rows->rows.size(),0);
  m_stagedMedia[n]=char(flags+1);return true;
}
bool LocalFileSnapshot::commitStagedMedia(quint64 revision){
  if(revision!=1)return false;if(m_stagedMedia.isEmpty())return true;
  if(m_stagedMedia.size()!=m_rows->rows.size())return false;
  m_media=std::move(m_stagedMedia);return true;
}
bool LocalFileSnapshot::hasChildren(const QModelIndex &parent)const{
  if(!parent.isValid())return !m_rows->roots.isEmpty();
  const int n=number(parent);return n>=0&&parent.column()==0&&m_rows->rows[n].hasChildren;
}
QVariant LocalFileSnapshot::headerData(int column,Qt::Orientation orientation,int role)const{
  if(m_native)return m_native->headerData(column,orientation,role);return orientation==Qt::Horizontal&&column>=0&&column<4?m_rows->headers[column].value(role):QVariant();
}
QModelIndex LocalFileSnapshot::indexForPath(const QString &path,int column)const{
   if(column<0||column>=4)return {};
  const auto found=m_rows->paths.constFind(LocalFiles::pathIdentity(path));if(found==m_rows->paths.cend())return {};
  const int n=found.value(),p=m_rows->rows[n].parent;
  const auto &siblings=p<0?m_rows->roots:m_rows->rows[p].children;
  return createIndex(siblings.indexOf(n),column,m_indexBase+quintptr(n+1));
}
QModelIndex LocalFileSnapshot::native(const QModelIndex &index)const{
  return m_native&&index.isValid()?m_native->index(index.data(FileModel::IdentityRole).toString(),index.column()):QModelIndex();
}
Qt::ItemFlags LocalFileSnapshot::flags(const QModelIndex &index)const{
  const int n=number(index);if(n<0)return Qt::NoItemFlags;const auto &row=m_rows->rows[n];return FileDirectoryModel::capabilities(true,row.folder,!row.parentPath.isEmpty(),row.provisional,!m_native||m_native->isReadOnly(),index.column());
}
bool LocalFileSnapshot::setData(const QModelIndex &index,const QVariant &value,int role){
  if(!m_native||role!=Qt::EditRole||!index.isValid()||index.model()!=this||index.column()!=0||!flags(index).testFlag(Qt::ItemIsEditable))return false;
  const auto &row=m_rows->rows[number(index)];return m_native->renamePath(row.path,row.editName,value.toString());
}
QStringList LocalFileSnapshot::mimeTypes()const{return {"text/uri-list"};}
QMimeData *LocalFileSnapshot::mimeData(const QModelIndexList &indexes)const{
  auto *data=new QMimeData;QList<QUrl> urls;QSet<QString> seen;
  for(const auto &index:indexes){const auto path=index.data(FileModel::IdentityRole).toString(),identity=LocalFiles::pathIdentity(path);if(!identity.isEmpty()&&!seen.contains(identity)){seen.insert(identity);urls.append(QUrl::fromLocalFile(path));}}
  data->setUrls(urls);return data;
}
bool LocalFileSnapshot::canDropMimeData(const QMimeData *data,Qt::DropAction action,int row,int column,const QModelIndex &parent)const{
  Q_UNUSED(row) Q_UNUSED(column) return m_native&&parent.isValid()&&parent.data(FileModel::FolderRole).toBool()&&m_native->canDropToDirectory(data,action,parent.data(FileModel::IdentityRole).toString());
}
bool LocalFileSnapshot::dropMimeData(const QMimeData *data,Qt::DropAction action,int row,int column,const QModelIndex &parent){
  Q_UNUSED(row) Q_UNUSED(column) return m_native&&parent.isValid()&&parent.data(FileModel::FolderRole).toBool()&&m_native->dropToDirectory(data,action,parent.data(FileModel::IdentityRole).toString());
}
