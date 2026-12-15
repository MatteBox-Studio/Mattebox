#pragma once
#include <QString>
#include <QStringList>
#include <QByteArray>
#include <QList>
#include <functional>
#include <system_error>

// Platform services own transfer I/O, collision policy, dialogs and undo data.
// This adapter retains no file contents and never invents a backup/stage path.
namespace NativeFileOperations {
enum class Action { Transfer, Recycle, Delete };
struct Request {
    QStringList sources;
    QString directory;
    bool copy=true,interactive=true,recordUndo=true;
    quintptr owner=0;
    Action action=Action::Transfer;
    std::function<void(const QString &,const QByteArray &)> recycled;
    bool confirmedDeletion=false;
    quint64 diagnosticId=0;
};
struct Result {
    struct ItemFailure { QString path; int nativeStatus=0; };
    std::error_code error;
    bool cancelled=false,handedOff=false;
    int completed=0;
    QString provider;
    QStringList outputs;
    // Bounded, structured Shell receipts. A truncated list is never a proof
    // that every affected item is known or safe to retry.
    QList<ItemFailure> failures;
    QStringList completedRoots;
    bool failuresTruncated=false,completedRootsTruncated=false;
    bool ok()const{return !error&&!cancelled;}
};
Result transfer(const Request &,const std::function<bool()> &cancelled={});
Result history(const QString &directory,bool undo,quintptr owner=0);
}
