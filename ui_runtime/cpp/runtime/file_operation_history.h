#pragma once
#include "file_trash.h"
#include "file_history_storage.h"
#include <QHash>
#include <QList>
#include <QStringList>
#include <functional>

struct FileOperationChange {
    enum Kind { Move,RemovedDirectory,Trash } kind=Move;
    QString before,after;
    bool beforeIsStorage=false,afterIsStorage=false,hidden=false;
    FileTrash::Receipt trash;
};
struct FileOperationTransaction {
    QString nativeDirectory;
    QStringList nativeChanged;
    QList<FileOperationChange> changes;
    QStringList storage;
    QHash<QString,FileHistoryStorage> storageLocations;
};
namespace FileHistory {
bool isStorageName(const QString &name);
void moved(FileOperationTransaction *,const QString &before,const QString &after,bool storedAfter=false);
void created(FileOperationTransaction *,const QString &path);
void removedDirectory(FileOperationTransaction *,const QString &path);
void recycled(FileOperationTransaction *,const FileTrash::Receipt &receipt);
QStringList changedDirectories(const FileOperationTransaction &);
QString replay(FileOperationTransaction &,bool undo,const std::function<QString(const QString &,const QString &)> &move);
void cleanup(const FileOperationTransaction &);
}
