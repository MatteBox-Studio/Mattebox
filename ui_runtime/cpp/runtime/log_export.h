#pragma once
#include <QObject>
#include <QStringList>
#include <cstddef>
#include <cstdint>
class QThread;
class QFile;

class LogExport final : public QObject {
    Q_OBJECT
public:
    using QObject::QObject;
    ~LogExport() override;
    bool start(const QString &destination,const QStringList &roots);
    bool startAutomatic(const QString &directory,const QStringList &roots);
signals:
    void finished(const QString &path,const QString &error);
private:
    bool startExport(const QString &destination,const QStringList &roots,bool automatic);
    friend class TitleMenuTest;
    struct Snapshot {QFile *file;qint64 size;bool failed=false;};
    static size_t readSnapshot(void *,std::uint64_t,void *,size_t);
    QThread *m_worker=nullptr;
};
