#pragma once
#include "../models/local_file_snapshot.h"
#include "../models/local_files.h"
#include "../models/file_model.h"
#include "file_tiles.h"
#include "runtime/first_screen_codec.h"
#include <QAbstractItemView>
#include <QTreeView>
#include <QTableView>
#include <QJsonDocument>
#include <QDir>
#include <algorithm>

// One bounded metadata value in the existing encrypted location transaction.
// At most 256 KiB of decoded metadata including ancestors and scroll context. No directory
// scan, filesystem lookup, raster, watcher, timer or retained widget is added.
// Decode returns partial presentation data; live identity receipts must verify
// it after first presentation. Caller/source updates retain normal value semantics.
namespace FileStartupSnapshot {
constexpr int snapshotByteLimit=FirstScreenCodec::MaximumBytes;
constexpr int maximumRows=snapshotByteLimit/64; // Conservative minimum metadata per row.
FRAME_SCREEN_INLINE QByteArray encodeTabSnapshot(const QVariantMap &snapshot){return FirstScreenCodec::encode(snapshot);}
inline QVariantMap decodeTabSnapshot(const QByteArray &stored){return FirstScreenCodec::decode(stored);}
FRAME_SCREEN_INLINE QVariantMap capture(LocalFiles *source,QAbstractItemView *view,const QString &directory,int tileZoom,bool completeSmallDirectory=false){
    FRAME_SCREEN_SCOPE(profileCapture,Capture);
    if(!source||!view||!view->model()||!source->isDirectoryLoaded(directory))return {};
    QModelIndexList visible;
    if(auto *tiles=qobject_cast<FileTiles *>(view)){
        const auto cell=FileTiles::minimumCellForWidth(tiles->viewport()->width(),tileZoom);
        const qint64 columns=tiles->viewport()->width()/qMax(1,cell.width())+2;
        const qint64 lines=tiles->viewport()->height()/qMax(1,cell.height())+2;
        if(columns*lines>maximumRows)return {};
        visible=tiles->visibleIndexes(tiles->viewport()->rect());
        if(!visible.isEmpty()){
            int first=visible.first().row(),last=first;
            for(const auto &index:visible){first=qMin(first,index.row());last=qMax(last,index.row());}
            const int columns=FileTiles::columnsForWidth(tiles->viewport()->width(),tileZoom);
            first=qMax(0,(first/columns-1)*columns);
            last=qMin(view->model()->rowCount(view->rootIndex())-1,(last/columns+2)*columns-1);
            if(last-first+1>maximumRows)return {};
            visible.clear();
            for(int row=first;row<=last;++row)visible.append(view->model()->index(row,0,view->rootIndex()));
        }
    }
    else if(auto *table=qobject_cast<QTableView *>(view)){
        const int first=table->rowAt(0),last=table->rowAt(table->viewport()->height()-1);
        if(first>=0)for(int row=first;row<view->model()->rowCount(view->rootIndex())&&row<=first+maximumRows;++row){
            if(last>=0&&row>last)break;
            const auto index=view->model()->index(row,0,view->rootIndex());
            if(view->visualRect(index).intersects(view->viewport()->rect()))visible.append(index);
        }
        if(!visible.isEmpty()){
            const auto first=visible.first(),last=visible.last();
            if(first.row()>0)visible.prepend(view->model()->index(first.row()-1,0,view->rootIndex()));
            if(last.row()+1<view->model()->rowCount(view->rootIndex()))visible.append(view->model()->index(last.row()+1,0,view->rootIndex()));
        }
    }else if(auto *tree=qobject_cast<QTreeView *>(view)){
        QModelIndex first;
        for(int y=0;y<tree->viewport()->height()&&!first.isValid();y+=qMax(1,tree->fontMetrics().height()/2))
            first=tree->indexAt(QPoint(1,y));
        for(auto index=first;index.isValid()&&visible.size()<=maximumRows;index=tree->indexBelow(index)){
            const auto rect=tree->visualRect(index);if(rect.top()>=tree->viewport()->height())break;
            if(rect.intersects(tree->viewport()->rect()))visible.append(index);
        }
        if(!visible.isEmpty()){
            const auto before=tree->indexAbove(visible.first()),after=tree->indexBelow(visible.last());
            if(before.isValid())visible.prepend(before);
            if(after.isValid())visible.append(after);
        }
    }
    if(visible.isEmpty()||visible.size()>maximumRows)return {};
    QVariantList entries;QSet<QString> seen;int bytes=0;bool valid=true;
    const auto append=[&](auto &&self,QModelIndex index,int depth)->void{
        if(!index.isValid()||!valid)return;
        const auto path=source->filePath(index),identity=LocalFiles::pathIdentity(path);
        if(seen.contains(identity))return;
        if(depth>64){valid=false;return;}self(self,index.parent(),depth+1);
        if(!valid)return;
        auto metadata=source->cachedEntryMetadata(index);
        metadata.insert("path",path);metadata.insert("parentPath",source->filePath(index.parent()));
        metadata.insert("displayName",index.data(Qt::DisplayRole));
        metadata.insert("listedRoot",source->isListedRoot(index));
        const int cost=QJsonDocument::fromVariant(metadata).toJson(QJsonDocument::Compact).size()+1;
        if(entries.size()>=maximumRows||cost>snapshotByteLimit-bytes){valid=false;return;}
        bytes+=cost;entries.append(metadata);seen.insert(identity);
    };
    append(append,source->index(directory),0);
    for(const auto &index:visible)append(append,source->index(index.data(FileModel::IdentityRole).toString()),0);
    if(!valid)return {};
    bool complete=source->isDirectoryLoaded(directory);const auto root=directory.isEmpty()?QModelIndex():source->index(directory);
    const int count=source->rowCount(root);if(count>maximumRows)complete=false;
    for(int row=0;complete&&row<count;++row)complete=seen.contains(LocalFiles::pathIdentity(source->filePath(source->index(row,0,root))));
    const QVariantMap result{{"schema",1},{"directory",directory},{"rows",entries},{"completeDirectory",complete},{"directoryRows",count}};
    const auto baseline=QJsonDocument::fromVariant(result).toJson(QJsonDocument::Compact);
    if(baseline.size()>snapshotByteLimit)return {};
    // Legacy first-screen records remain bounded and are not refreshed for a
    // tab that already owns an authenticated full-snapshot token.
    if(completeSmallDirectory&&!complete&&count>=0&&count<=32){
        for(int row=0;valid&&row<count;++row)append(append,source->index(row,0,root),0);
        if(valid){
            QVariantMap candidate{{"schema",1},{"directory",directory},{"rows",entries},{"completeDirectory",true},{"directoryRows",count}};
            const auto encoded=encodeTabSnapshot(candidate);
            if(!encoded.isEmpty()&&encoded.size()<=baseline.size())return candidate;
        }
    }
    return result;
}
inline LocalFileSnapshot::Rows decode(const QVariantMap &record,const QString &directory){
    const auto savedDirectory=record.value("directory").toString();
    if(record.value("schema").toInt()!=1||savedDirectory.isEmpty()!=directory.isEmpty()||
       LocalFiles::pathIdentity(savedDirectory)!=LocalFiles::pathIdentity(directory)||
       QJsonDocument::fromVariant(record).toJson(QJsonDocument::Compact).size()>snapshotByteLimit)return {};
    const auto entries=record.value("rows").toList();if(entries.isEmpty()||entries.size()>maximumRows)return {};
    auto rows=std::make_shared<LocalFileRows>();rows->directory=directory;rows->startupPreview=true;rows->partialStartupPreview=true;
    QSet<QString> parents;
    for(const auto &value:entries){
        const auto metadata=value.toMap();LocalFileRows::Row row;
        row.path=metadata.value("path").toString();row.parentPath=metadata.value("parentPath").toString();
        row.editName=metadata.value("name").toString();const auto identity=LocalFiles::pathIdentity(row.path);
        if(metadata.value("folder").metaType().id()!=QMetaType::Bool||!QDir::isAbsolutePath(row.path)||row.path.contains(QChar::Null)||row.path.size()>32768||
           row.editName.isEmpty()||row.editName.contains(QChar::Null)||rows->paths.contains(identity))return {};
        if(!row.parentPath.isEmpty()&&(!QDir::isAbsolutePath(row.parentPath)||!rows->paths.contains(LocalFiles::pathIdentity(row.parentPath))))return {};
        row.folder=metadata.value("folder").toBool();row.hasChildren=row.folder;
        if(row.parentPath.isEmpty()&&!row.folder)return {};
        if(!row.parentPath.isEmpty()){
            if(row.editName=="."||row.editName==".."||row.editName.contains('/')||row.editName.contains('\\')||
               LocalFiles::pathIdentity(QDir(row.parentPath).filePath(row.editName))!=identity)return {};
            if(!rows->rows[rows->paths.value(LocalFiles::pathIdentity(row.parentPath))].folder)return {};
        }
        row.bytes=metadata.value("bytes").toLongLong();const auto modified=metadata.value("modified").toLongLong();
        if(modified)row.modified=QDateTime::fromMSecsSinceEpoch(modified);
        row.provisional=metadata.value("provisional").toBool();row.visible=row.parentPath.isEmpty()?metadata.value("listedRoot").toBool():LocalFiles::entryVisible(row.parentPath,row.editName,row.folder,metadata.value("hidden").toBool());
        for(int column=0;column<4;++column)row.display[column]=LocalFiles::displayMetadata(metadata,column);
        const int at=rows->rows.size();row.parent=rows->paths.value(LocalFiles::pathIdentity(row.parentPath),-1);
        if(row.parent<0)rows->roots.append(at);else rows->rows[row.parent].children.append(at);
        rows->paths.insert(identity,at);rows->startupMetadata.insert(identity,metadata);parents.insert(LocalFiles::pathIdentity(row.parentPath));rows->rows.append(std::move(row));
    }
    if(!directory.isEmpty()&&!rows->paths.contains(LocalFiles::pathIdentity(directory)))return {};
    if(record.value("completeDirectory").toBool()){
        const int expected=record.value("directoryRows",-1).toInt();int actual=0;
        for(const auto &row:rows->rows)if(LocalFiles::pathIdentity(row.parentPath)==LocalFiles::pathIdentity(directory))++actual;
        rows->completeStartupDirectory=expected>=0&&expected==actual;
    }
    const auto scope=LocalFiles::pathIdentity(directory);
    const auto prefix=scope.endsWith('/')?scope:scope+'/';
    for(auto &row:rows->rows){
        const auto identity=LocalFiles::pathIdentity(row.path);
        // Ancestors only connect the saved directory to the model root.
        // Their saved children never constitute a directory listing.
        row.childrenComplete=(scope.isEmpty()||identity==scope||identity.startsWith(prefix))&&parents.contains(identity);
    }
    if(record.contains("completePaths")){
        QSet<QString> complete;for(const auto &path:record.value("completePaths").toList())complete.insert(LocalFiles::pathIdentity(path.toString()));
        for(auto &row:rows->rows)row.childrenComplete=row.folder&&complete.contains(LocalFiles::pathIdentity(row.path));
    }
    return rows;
}
inline LocalFileSnapshot::Rows decodeBound(const QVariantMap &record,const QString &directory,const QString &token,const QByteArray &viewKey,const QSet<QString> &expanded,const QString &anchor){
    if(token.isEmpty()||!record.contains("completePaths")||!record.value("completeDirectory").toBool()||
       record.value("snapshotToken").toString()!=token||record.value("tabViewKey").toByteArray()!=viewKey)return {};
    const auto rows=decode(record,directory);return rows&&rows->completeStartupDirectory&&LocalFileSnapshot::completeForPresentation(rows,directory,expanded,anchor)?rows:LocalFileSnapshot::Rows{};
}
inline QByteArray compactFromRows(const LocalFileSnapshot::Rows &rows,const QString &directory,const QSet<QString> &expanded,const QString &anchor,const QString &token,const QByteArray &viewKey,int encodedLimit){
    if(!LocalFileSnapshot::completeForPresentation(rows,directory,expanded,anchor)||rows->rows.size()>maximumRows)return {};
    QVariantList entries,completePaths;int rootRows=0;const auto root=LocalFiles::pathIdentity(directory);
    for(const auto &row:rows->rows){const auto identity=LocalFiles::pathIdentity(row.path);auto metadata=rows->startupMetadata.value(identity);
        if(metadata.isEmpty())return {};metadata.insert("path",row.path);metadata.insert("parentPath",row.parentPath);metadata.insert("displayName",row.display[0]);metadata.insert("listedRoot",row.visible);
        entries.append(metadata);if(LocalFiles::pathIdentity(row.parentPath)==root)++rootRows;if(row.folder&&row.childrenComplete)completePaths.append(row.path);
    }
    const QVariantMap document{{"schema",1},{"directory",directory},{"rows",entries},{"completeDirectory",true},{"directoryRows",rootRows},{"completePaths",completePaths},{"snapshotToken",token},{"tabViewKey",QString::fromLatin1(viewKey)}};
    const auto encoded=encodeTabSnapshot(document);if(encoded.isEmpty()||encoded.size()>encodedLimit||!decodeBound(document,directory,token,viewKey,expanded,anchor))return {};
    return encoded;
}
}
