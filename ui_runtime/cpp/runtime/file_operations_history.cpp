#include "file_operations.h"
#include "file_operation_history.h"
#include "native_file_operations.h"
#include <QDir>
#include <QMutexLocker>
#include <QFile>
#include <QFileInfo>
#include <QRunnable>
#include <QUuid>
#ifdef Q_OS_WIN
#include <windows.h>
#endif

namespace {
QString conflict(){return QString::fromUtf16(u"\u65e0\u6cd5\u64a4\u9500\u6216\u91cd\u505a\uff1a\u6587\u4ef6\u5df2\u53d8\u5316\u6216\u539f\u4f4d\u7f6e\u5df2\u88ab\u5360\u7528");}
bool exists(const QString &path){const QFileInfo info(path);return info.exists()||info.isSymLink();}
void visibility(const QString &path,bool hidden){
#ifdef Q_OS_WIN
    const auto name=QDir::toNativeSeparators(path);const auto attributes=GetFileAttributesW(reinterpret_cast<LPCWSTR>(name.utf16()));
    if(attributes!=INVALID_FILE_ATTRIBUTES)SetFileAttributesW(reinterpret_cast<LPCWSTR>(name.utf16()),hidden?attributes|FILE_ATTRIBUTE_HIDDEN:attributes&~DWORD(FILE_ATTRIBUTE_HIDDEN));
#else
    Q_UNUSED(path);Q_UNUSED(hidden);
#endif
}
}
bool FileHistory::isStorageName(const QString &name){
    for(const auto *prefix:{".crf-history-",".crf-replaced-",".crf-transfer-"}){
        const auto start=QString::fromLatin1(prefix);
        if(name.startsWith(start)&&name.size()==start.size()+36&&!QUuid(name.mid(start.size())).isNull())return true;
    }
    return false;
}
void FileHistory::moved(FileOperationTransaction *transaction,const QString &before,const QString &after,bool storedAfter){
    if(!transaction||before==after)return;
    FileOperationChange change;change.before=before;change.after=after;change.afterIsStorage=storedAfter;change.hidden=QFileInfo(after).isHidden();
    transaction->changes.append(change);
    if(storedAfter){transaction->storage.append(after);transaction->storageLocations.insert(after,FileHistoryStorage::capture(after));visibility(after,true);}
}
void FileHistory::created(FileOperationTransaction *transaction,const QString &path){
    if(!transaction)return;
    FileOperationChange change;change.before=QFileInfo(path).absoluteDir().filePath(".crf-history-"+QUuid::createUuid().toString(QUuid::WithoutBraces));
    change.after=path;change.beforeIsStorage=true;change.hidden=QFileInfo(path).isHidden();
    transaction->changes.append(change);transaction->storage.append(change.before);
    transaction->storageLocations.insert(change.before,FileHistoryStorage::capture(change.before,path));
}
void FileHistory::removedDirectory(FileOperationTransaction *transaction,const QString &path){
    if(!transaction)return;FileOperationChange change;change.kind=FileOperationChange::RemovedDirectory;change.before=path;transaction->changes.append(change);
}
void FileHistory::recycled(FileOperationTransaction *transaction,const FileTrash::Receipt &receipt){
    if(!transaction||!receipt.restorable())return;FileOperationChange change;change.kind=FileOperationChange::Trash;change.trash=receipt;transaction->changes.append(change);
}
QStringList FileHistory::changedDirectories(const FileOperationTransaction &transaction){
    if(!transaction.nativeDirectory.isEmpty())return transaction.nativeChanged;
    QSet<QString> paths;
    for(const auto &change:transaction.changes){
        if(change.kind==FileOperationChange::Trash){paths.insert(QFileInfo(change.trash.original).absolutePath());continue;}
        if(!change.before.isEmpty()&&!change.beforeIsStorage)paths.insert(QFileInfo(change.before).absolutePath());
        if(!change.after.isEmpty()&&!change.afterIsStorage)paths.insert(QFileInfo(change.after).absolutePath());
    }return paths.values();
}
QString FileHistory::replay(FileOperationTransaction &transaction,bool undo,const std::function<QString(const QString &,const QString &)> &move){
    const auto apply=[&](FileOperationChange &change,bool backwards)->QString{
        if(change.kind==FileOperationChange::Trash){
            if(backwards)return FileTrash::restore(change.trash);
            FileTrash::Receipt next;const auto error=FileTrash::move(change.trash.original,next);if(error.isEmpty())change.trash=next;return error;
        }
        if(change.kind==FileOperationChange::RemovedDirectory){
            if(backwards)return !exists(change.before)&&QDir().mkdir(change.before)?QString():conflict();
            return QDir().rmdir(change.before)?QString():conflict();
        }
        const bool fromStorage=backwards?change.afterIsStorage:change.beforeIsStorage,toStorage=backwards?change.beforeIsStorage:change.afterIsStorage;
        const auto &fromKey=backwards?change.after:change.before;const auto &toKey=backwards?change.before:change.after;
        const auto from=fromStorage?transaction.storageLocations.value(fromKey).verifiedLocation():fromKey;
        const auto to=toStorage?transaction.storageLocations.value(toKey).location():toKey;
        if(from.isEmpty()||to.isEmpty()||!exists(from)||exists(to))return conflict();
        const auto error=move(from,to);if(error.isEmpty()){
            if(toStorage)transaction.storageLocations[toKey].refreshIdentity();
            visibility(to,toStorage||change.hidden);
        }return error;
    };
    QList<int> applied;
    for(int step=0;step<transaction.changes.size();++step){
        const int index=undo?transaction.changes.size()-1-step:step;const auto error=apply(transaction.changes[index],undo);
        if(!error.isEmpty()){
            bool rolledBack=true;for(auto entry=applied.crbegin();entry!=applied.crend();++entry)rolledBack&=apply(transaction.changes[*entry],!undo).isEmpty();
            return rolledBack?error:error+QString::fromUtf16(u"\n\u90e8\u5206\u6587\u4ef6\u5df2\u5904\u7406\uff0c\u8bf7\u68c0\u67e5\u539f\u4f4d\u7f6e\u548c\u76ee\u6807\u4f4d\u7f6e");
        }
        applied.append(index);
    }
    transaction.changes.removeIf([](const auto &change){return change.kind==FileOperationChange::Trash&&!change.trash.restorable();});
    return {};
}
void FileHistory::cleanup(const FileOperationTransaction &transaction){
    for(const auto &key:transaction.storage){
        const auto path=transaction.storageLocations.value(key).verifiedLocation();
        const QFileInfo item(path);if(path.isEmpty()||!item.isAbsolute()||!isStorageName(item.fileName()))continue;
        if(item.isDir()&&!item.isSymLink())QDir(path).removeRecursively();else QFile::remove(path);
    }
}

std::shared_ptr<FileOperationTransaction> FileOperations::makeHistory(){
    auto entry=std::make_shared<FileOperationTransaction>();
    QMutexLocker lock(&m_historyRegistryMutex);
    m_historyRegistry.removeIf([](const auto &weak){return weak.expired();});
    m_historyRegistry.append(entry);return entry;
}
bool FileOperations::canUndo()const{return !m_historyBusy&&m_pending.isEmpty()&&!m_undo.isEmpty();}
bool FileOperations::canRedo()const{return !m_historyBusy&&m_pending.isEmpty()&&!m_redo.isEmpty();}
bool FileOperations::clearHistory(){
    if(m_historyBusy||!m_pending.isEmpty())return false;
    retireHistory(m_undo);retireHistory(m_redo);m_undo.clear();m_redo.clear();emit historyChanged();return true;
}
void FileOperations::retireHistory(const QList<std::shared_ptr<FileOperationTransaction>> &entries){
    QStringList storage;for(const auto &entry:entries)if(entry)storage.append(entry->storage);
    if(!storage.isEmpty()){++m_historyCleanup;runMutation(storage,[this,entries]{
        for(const auto &entry:entries)if(entry)FileHistory::cleanup(*entry);
        --m_historyCleanup;
    });}
}
void FileOperations::recordHistory(const std::shared_ptr<FileOperationTransaction> &entry){
    if(!entry||(entry->changes.isEmpty()&&entry->nativeDirectory.isEmpty()))return;
    retireHistory(m_redo);m_redo.clear();m_undo.append(entry);
    if(m_undo.size()>10){retireHistory({m_undo.first()});m_undo.removeFirst();}emit historyChanged();
}
quint64 FileOperations::undo(){return replayHistory(true);}
quint64 FileOperations::redo(){return replayHistory(false);}
quint64 FileOperations::replayHistory(bool backwards){
    if(backwards?!canUndo():!canRedo())return 0;
    const auto entry=(backwards?m_undo:m_redo).last();const auto id=++m_next;m_pending.insert(id);m_historyBusy=true;emit historyChanged();
    QStringList paths=entry->nativeChanged;for(const auto &change:entry->changes){paths<<change.before<<change.after<<change.trash.original<<change.trash.path;}
    runMutation(paths,[this,id,entry,backwards]{
        const auto changed=FileHistory::changedDirectories(*entry);
        QString error;
        if(!backwards&&!recycleBinEnabled())for(const auto &change:entry->changes)if(change.kind==FileOperationChange::Trash){error=QString::fromUtf16(u"\u56de\u6536\u7ad9\u5df2\u7981\u7528\uff0c\u672a\u91cd\u505a\u5220\u9664");break;}
        if(error.isEmpty()&&!entry->nativeDirectory.isEmpty()){
            const auto native=NativeFileOperations::history(entry->nativeDirectory,backwards);
            if(!native.ok())error=QString::fromUtf16(u"\u5f53\u524d\u7cfb\u7edf\u672a\u63d0\u4f9b\u53ef\u7528\u7684\u64a4\u9500\u6216\u91cd\u505a\u64cd\u4f5c");
        }else if(error.isEmpty())error=FileHistory::replay(*entry,backwards,[](const QString &from,const QString &to){return perform({from},QFileInfo(to).absolutePath(),Kind::Move,nullptr,QFileInfo(to).fileName());});
        QMetaObject::invokeMethod(this,[this,id,entry,backwards,error,changed]{
            m_pending.remove(id);m_historyBusy=false;
            if(error.isEmpty()){
                auto &from=backwards?m_undo:m_redo;auto &to=backwards?m_redo:m_undo;from.removeLast();
                if(!entry->changes.isEmpty()||!entry->nativeDirectory.isEmpty())to.append(entry);else retireHistory({entry});
            }
            notifyChangedDirectories(changed,id);emit historyChanged();reportFinished(id,error.isEmpty(),error.isEmpty()?QString::fromUtf16(backwards?u"\u5df2\u64a4\u9500":u"\u5df2\u91cd\u505a"):error);
        },Qt::QueuedConnection);
    });return id;
}
