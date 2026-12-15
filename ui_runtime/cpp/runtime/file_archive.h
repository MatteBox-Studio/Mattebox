#pragma once
#include <QDateTime>
#include <QByteArray>
#include <QMetaType>
#include <QStringList>
#include <QVector>
#include <atomic>
#include <functional>
#include <memory>
#include "archive_process.h"

namespace FileArchive {
enum class Operation { List, Extract, Test, Create7z, CreateZip };
enum class ExtractionLayout { IntoDirectory,AlongsideEachArchive };
enum class Status { Success, PasswordRequired, WrongPassword, ConfirmOverwrite, Cancelled, Failed };
struct Entry { QString path; quint64 size=0; QDateTime modified; bool directory=false; bool link=false,hardLink=false;QString linkTarget; };
struct Request {
    Operation operation=Operation::List;
    ExtractionLayout extractionLayout=ExtractionLayout::IntoDirectory;
    QStringList sources;
    QStringList members;
    QStringList excludedDirectories;
    QStringList additionalSources;
    QString destination,format;
    QByteArray password;
    std::shared_ptr<void> destinationLease;
    bool overwrite=false;
    int compression=5;
    quint64 volumeBytes=0;
    std::function<void(int)> progress;
    std::function<void(const ArchiveProcess::Progress &)> progressDetails;
    std::shared_ptr<std::atomic_bool> pause;
};
struct Result {
    Status status=Status::Failed;
    QString message;
    QString recoveryDirectory;
    QStringList recoveryDirectories;
    QVector<Entry> entries;
    QStringList skippedLinks;
    QStringList changedDirectories;
    QStringList outputPaths;
    quint64 files=0,folders=0,bytes=0,packedBytes=0;
};
Result perform(const Request &,const std::function<bool()> &cancelled={});
Result readMember(const Request &,const QString &member,QByteArray *bytes,const std::function<bool()> &cancelled={});
QVector<Entry> selectedEntries(const QVector<Entry> &,const QStringList &members,bool *valid=nullptr);
QString toolPath();
bool openOriginalCompressionDialog(const QStringList &sources,const QString &destination);
QString namedDestination(const QString &path);
bool readableName(const QString &path,bool directory=false);
bool sourceExcluded(const QString &path,const QStringList &directories);
}
Q_DECLARE_METATYPE(FileArchive::Result)
