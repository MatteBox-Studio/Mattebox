#pragma once

#ifndef Q_OS_WIN
#include "runtime_paths.h"
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QLibrary>
#include <QLocale>
#include <QMimeDatabase>
#include <QProcess>
#include <QRegularExpression>
#include <QScopeGuard>
#include <QSet>
#include <QXmlStreamReader>
#include <climits>

// Thunar's UCA configuration is a desktop-specific provider, not the GIO
// application association database. Read it only inside the Shell helper.
namespace ThunarCustomActions {
struct Action {QString name, command, patterns, icon, uniqueId, range;QSet<QString> kinds;};
inline QList<Action> read(){
    QString config;for(const auto &directory:RuntimePaths::systemConfigDirectories()){
        const auto candidate=QDir(directory).filePath(QStringLiteral("Thunar/uca.xml"));if(QFileInfo(candidate).isFile()){config=candidate;break;}
    }
    QFile file(config);if(config.isEmpty()||!file.open(QIODevice::ReadOnly)||file.size()>1024*1024)return {};
    QXmlStreamReader xml(&file);QList<Action> result;Action action;bool inside=false;int nameRank=-1;
    const auto languages=QLocale().uiLanguages();
    while(!xml.atEnd()&&result.size()<256){xml.readNext();
        if(xml.isStartElement()){
            const auto tag=xml.name().toString();
            if(tag=="action"){action={};inside=true;nameRank=-1;continue;}if(!inside)continue;
            if(tag=="directories"||tag=="audio-files"||tag=="image-files"||tag=="other-files"||tag=="text-files"||tag=="video-files"){action.kinds.insert(tag);continue;}
            if(tag=="name"){
                auto lang=xml.attributes().value("http://www.w3.org/XML/1998/namespace","lang").toString().replace('_','-');
                int rank=lang.isEmpty()?0:-1;for(int i=0;i<languages.size();++i)if(languages[i].compare(lang,Qt::CaseInsensitive)==0){rank=languages.size()-i+1;break;}
                const auto text=xml.readElementText();if(rank>nameRank){action.name=text;nameRank=rank;}continue;
            }
            if(tag=="command")action.command=xml.readElementText();else if(tag=="patterns")action.patterns=xml.readElementText();
            else if(tag=="icon")action.icon=xml.readElementText();else if(tag=="unique-id")action.uniqueId=xml.readElementText();else if(tag=="range")action.range=xml.readElementText();
        }else if(xml.isEndElement()&&xml.name()==QLatin1String("action")){
            if(!action.name.isEmpty()&&!action.command.isEmpty()&&!action.kinds.isEmpty())result.append(action);inside=false;
        }
    }
    return xml.hasError()?QList<Action>{}:result;
}
inline QString identity(const Action &action){
    const auto stable=action.uniqueId.isEmpty()?action.command:action.uniqueId;
    return QStringLiteral("thunar-uca:")+QString::fromLatin1(QCryptographicHash::hash(stable.toUtf8(),QCryptographicHash::Sha256).toHex());
}
inline bool applies(const Action &action,const QStringList &paths){
    if(paths.isEmpty())return false;
    if(!action.range.isEmpty()){
        static const QRegularExpression range(QStringLiteral("^(\\d+)(?:-(\\d*))?$"));const auto match=range.match(action.range.trimmed());
        if(!match.hasMatch())return false;const auto minimum=match.captured(1).toInt();const auto maximum=match.captured(2).isEmpty()?(action.range.contains('-')?INT_MAX:minimum):match.captured(2).toInt();
        if(paths.size()<minimum||paths.size()>maximum)return false;
    }
    const auto patterns=action.patterns.isEmpty()?QStringList{QStringLiteral("*")}:action.patterns.split(';',Qt::SkipEmptyParts);
    QMimeDatabase mime;
    for(const auto &path:paths){const QFileInfo info(path);if(!QDir::match(patterns,info.fileName()))return false;
        QString kind;if(info.isDir())kind="directories";else {const auto type=mime.mimeTypeForFile(path,QMimeDatabase::MatchExtension).name();
            if(type.startsWith("text/"))kind="text-files";else if(type.startsWith("image/"))kind="image-files";else if(type.startsWith("audio/"))kind="audio-files";else if(type.startsWith("video/"))kind="video-files";else kind="other-files";}
        if(!action.kinds.contains(kind))return false;
    }return true;
}
inline bool launch(const Action &action,const QStringList &paths,const QString &directory){
    QLibrary glib("libglib-2.0.so.0");const auto quote=reinterpret_cast<char *(*)(const char *)>(glib.resolve("g_shell_quote"));
    const auto parse=reinterpret_cast<int (*)(const char *,int *,char ***,void **)>(glib.resolve("g_shell_parse_argv"));
    const auto freeString=reinterpret_cast<void (*)(void *)>(glib.resolve("g_free"));const auto freeArray=reinterpret_cast<void (*)(char **)>(glib.resolve("g_strfreev"));const auto freeError=reinterpret_cast<void (*)(void *)>(glib.resolve("g_error_free"));
    if(!quote||!parse||!freeString||!freeArray||!freeError)return false;
    const auto quoted=[&](const QString &value){char *raw=quote(value.toUtf8().constData());const auto result=QString::fromUtf8(raw);freeString(raw);return result;};
    QString command;for(int i=0;i<action.command.size();++i){const auto c=action.command[i];if(c!='%'||i+1>=action.command.size()){command+=c;continue;}
        const auto field=action.command[++i];if(field=='%'){command+='%';continue;}
        const bool many=field=='F'||field=='D'||field=='N';if(field!='f'&&field!='F'&&field!='d'&&field!='D'&&field!='n'&&field!='N')return false;
        QStringList values;for(const auto &path:paths){const QFileInfo info(path);values.append(quoted(field.toLower()=='d'?info.absolutePath():field.toLower()=='n'?info.fileName():path));if(!many)break;}command+=values.join(' ');
    }
    int argc=0;char **argv=nullptr;void *error=nullptr;const bool okay=parse(command.toUtf8().constData(),&argc,&argv,&error)!=0;
    if(error)freeError(error);if(!okay||argc<1){if(argv)freeArray(argv);return false;}
    const auto release=qScopeGuard([&]{freeArray(argv);});QStringList args;for(int i=1;i<argc;++i)args.append(QString::fromUtf8(argv[i]));
    return QProcess::startDetached(QString::fromUtf8(argv[0]),args,directory);
}
}
#endif
