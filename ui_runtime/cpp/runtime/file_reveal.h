#pragma once
#include <QObject>
#include <QVariantMap>
#include <functional>

class FileReveal final : public QObject {
    Q_OBJECT
public:
    using SelectionHandler=std::function<bool(const QString &)>;
    using DirectoryHandler=std::function<bool(const QString &)>;
    using InspectHandler=std::function<void(const QString &,QObject *,std::function<void(QVariantMap)>)>;
    explicit FileReveal(QObject *parent=nullptr,SelectionHandler handler={},DirectoryHandler directoryHandler={},InspectHandler inspectHandler={});
    // The result means that a syntactically valid request was admitted.
    // Completion, including an unavailable path, is reported asynchronously.
    bool reveal(const QString &path);
    static bool selectInHelper(const QString &path);
signals:
    void completed(const QString &path,bool selected,bool opened);
private:
    void deliver(const QString &path,bool selected,bool opened);
    void finish(const QString &path,bool selected);
    void openDirectory(const QString &path,std::function<void(bool)> complete);
    SelectionHandler m_handler;
    DirectoryHandler m_directoryHandler;
    InspectHandler m_inspectHandler;
    int m_pending=0;
};
