#include "mime_classifier_host.h"
#include "mime_provider_identity.h"
#include "file_types.h"
#include <QCoreApplication>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QElapsedTimer>
#include <cstdio>
#ifdef Q_OS_WIN
#include <fcntl.h>
#include <io.h>
#endif

int runMimeClassifierHost(int argc,char **argv){
    QCoreApplication app(argc,argv);
#ifdef Q_OS_WIN
    if(_setmode(_fileno(stdin),_O_BINARY)==-1)return 1;
#endif
    QByteArray bytes;char chunk[16384];
    while(!std::feof(stdin)){
        const auto count=std::fread(chunk,1,sizeof(chunk),stdin);if(count)bytes.append(chunk,qsizetype(count));
        if(bytes.size()>1024*1024)return 2;if(std::ferror(stdin))return 1;
    }
    QJsonParseError error;const auto document=QJsonDocument::fromJson(bytes,&error);
    if(error.error!=QJsonParseError::NoError||!document.isArray()||document.array().size()>4096)return 3;
    const auto roots=mimeProviderRoots();const auto watchDirectories=mimeProviderWatchDirectories(roots);
    const auto before=mimeProviderIdentity(roots,mimeProviderCoreLibrary(),qgetenv("QT_NO_MIME_CACHE"));
    if(before.isEmpty())return 6;
    QElapsedTimer timer;timer.start();QJsonArray flags;
    for(const auto &value:document.array()){
        if(!value.isString()||value.toString().size()>32768||value.toString().contains(QChar::Null))return 4;
        const auto name=value.toString();int result=0;
        if(FileTypes::accepts(FileTypes::Images,name,false))result|=1;
        if(FileTypes::accepts(FileTypes::Videos,name,false))result|=2;
        if(FileTypes::accepts(FileTypes::Audio,name,false))result|=4;
        flags.append(result);
    }
    const auto elapsed=timer.nsecsElapsed();const auto after=mimeProviderIdentity(mimeProviderRoots(),mimeProviderCoreLibrary(),qgetenv("QT_NO_MIME_CACHE"));
    if(before!=after||watchDirectories!=mimeProviderWatchDirectories(mimeProviderRoots()))return 7;
    const auto response=QJsonDocument(QJsonObject{{"flags",flags},{"elapsedNs",elapsed},{"providerIdentity",QString::fromLatin1(before)},
        {"watchDirectories",QJsonArray::fromStringList(watchDirectories)}}).toJson(QJsonDocument::Compact);
    return std::fwrite(response.constData(),1,size_t(response.size()),stdout)==size_t(response.size())?0:5;
}

int runMimeClassifierSession(int argc,char **argv){
    QCoreApplication app(argc,argv);
#ifdef Q_OS_WIN
    if(_setmode(_fileno(stdin),_O_BINARY)==-1||_setmode(_fileno(stdout),_O_BINARY)==-1)return 1;
#endif
    QFile input;if(!input.open(stdin,QIODevice::ReadOnly))return 1;
    const auto bytes=input.readLine(1024*1024+2);if(bytes.size()>1024*1024+1||!bytes.endsWith('\n'))return 2;
    QJsonParseError error;const auto document=QJsonDocument::fromJson(bytes,&error);
    if(error.error!=QJsonParseError::NoError||!document.isArray()||document.array().size()>4096)return 3;
    const auto roots=mimeProviderRoots(),watch=mimeProviderWatchDirectories(roots);
    const auto before=mimeProviderIdentity(roots,mimeProviderCoreLibrary(),qgetenv("QT_NO_MIME_CACHE"));if(before.isEmpty())return 6;
    QJsonArray flags;for(const auto &value:document.array()){
        if(!value.isString()||value.toString().size()>32768||value.toString().contains(QChar::Null))return 4;
        const auto name=value.toString();int result=0;
        if(FileTypes::accepts(FileTypes::Images,name,false))result|=1;
        if(FileTypes::accepts(FileTypes::Videos,name,false))result|=2;
        if(FileTypes::accepts(FileTypes::Audio,name,false))result|=4;
        flags.append(result);
    }
    if(before!=mimeProviderIdentity(mimeProviderRoots(),mimeProviderCoreLibrary(),qgetenv("QT_NO_MIME_CACHE"))||watch!=mimeProviderWatchDirectories(mimeProviderRoots()))return 7;
    const auto first=QJsonDocument(QJsonObject{{"flags",flags},{"providerIdentity",QString::fromLatin1(before)},
        {"watchDirectories",QJsonArray::fromStringList(watch)}}).toJson(QJsonDocument::Compact)+'\n';
    if(std::fwrite(first.constData(),1,size_t(first.size()),stdout)!=size_t(first.size())||std::fflush(stdout))return 8;
    if(input.readLine(32)!="verify\n")return 9;
    const auto current=mimeProviderIdentity(mimeProviderRoots(),mimeProviderCoreLibrary(),qgetenv("QT_NO_MIME_CACHE"));
    const bool valid=current==before&&watch==mimeProviderWatchDirectories(mimeProviderRoots());
    return std::fputs(valid?"{\"ok\":true}\n":"{\"ok\":false}\n",stdout)>=0&&std::fflush(stdout)==0&&valid?0:10;
}
