#pragma once
#include <QString>
#include <QVector>
#include <QByteArray>
#include <QtGlobal>
#include <atomic>
#include <memory>

// Synchronous building blocks; callers run all filesystem and process work on
// a bounded background lane. A process is identified by PID and creation time.
namespace FileLockResolution {
struct Process {
    quint32 pid=0;
    quint64 creation=0;
    QString executable;
    QString name;
    bool selectable=false;
};
struct Inspection {
    QVector<Process> processes;
    quint64 volume=0;
    QByteArray fileId;
    QByteArray stableIdentity;
    QString error;
    bool complete=false;
};
struct Termination {
    int terminated=0;
    QString error;
    bool ok() const{return error.isEmpty();}
};
enum class Availability { Ready, Busy, Changed, Unavailable };
Inspection inspect(const QString &path);
Termination terminateSelected(const QString &path,const Inspection &original,const QVector<Process> &approved,bool requireRead=false);
// Open only; never marks, renames or deletes the object. For copy operations
// requireRead probes read sharing, otherwise it probes DELETE access.
Availability probeAccess(const QString &path,const Inspection &original,bool requireRead);
struct HostResult {Inspection inspection;Termination termination;Availability availability=Availability::Unavailable;bool ok=false;};
HostResult inspectHosted(const QString &path,const std::shared_ptr<std::atomic_bool> &cancelled,bool requireRead=false);
HostResult terminateHosted(const QString &path,const Inspection &original,const QVector<Process> &approved,bool requireRead,const std::shared_ptr<std::atomic_bool> &cancelled);
int runHost(int argc,char **argv);
}
