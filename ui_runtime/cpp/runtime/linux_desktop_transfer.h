#pragma once
#include "linux_desktop_environment.h"
#include <QJsonArray>
#include <QJsonDocument>
#include <QUrl>

namespace LinuxDesktopTransfer {
struct Endpoint {QString service,object,interfaceName,copy,move;};
enum class KioOutcome { NotStarted, Unknown };
inline KioOutcome kioOutcome(bool started){return started?KioOutcome::Unknown:KioOutcome::NotStarted;}
inline QStringList kioArguments(bool copy,const QStringList &sources,const QString &destination){
    QStringList args{"--interactive",copy?QStringLiteral("copy"):QStringLiteral("move")};
    for(const auto &path:sources)args<<QUrl::fromLocalFile(path).toString(QUrl::FullyEncoded);
    args<<QUrl::fromLocalFile(destination).toString(QUrl::FullyEncoded);return args;
}
inline Endpoint endpoint(LinuxDesktopEnvironment::Family family){
    using LinuxDesktopEnvironment::Family;
    switch(family){
    case Family::Xfce:return {"org.xfce.FileManager","/org/xfce/FileManager","org.xfce.FileManager","CopyInto","MoveInto"};
    case Family::Cinnamon:return {"org.Nemo","/org/Nemo","org.Nemo.FileOperations","CopyURIs","MoveURIs"};
    default:return {};
    }
}
inline QString literal(QString value){value.replace('\\',"\\\\");value.replace('\'',"\\'");return '\''+value+'\'';}
inline QStringList arguments(const Endpoint &target,bool copy,const QStringList &sources,const QString &destination,const QString &display,const QString &startup){
    if(target.service.isEmpty())return {};
    QStringList uris;for(const auto &path:sources)uris.append(QUrl::fromLocalFile(path).toString(QUrl::FullyEncoded));
    const auto array=QString::fromUtf8(QJsonDocument(QJsonArray::fromStringList(uris)).toJson(QJsonDocument::Compact));
    const auto dest=literal(QUrl::fromLocalFile(destination).toString(QUrl::FullyEncoded));
    QStringList args{"call","--session","--dest",target.service,"--object-path",target.object,"--method",target.interfaceName+'.'+(copy?target.copy:target.move)};
    if(target.interfaceName=="org.xfce.FileManager")args<<literal("/")<<array<<dest<<literal(display)<<literal(startup);
    else args<<array<<dest;
    return args;
}
}
