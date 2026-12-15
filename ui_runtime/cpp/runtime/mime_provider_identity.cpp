#include "mime_provider_identity.h"
#include "runtime_paths.h"
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#if QT_VERSION >= QT_VERSION_CHECK(6,8,0)
#include <QDirListing>
#else
#include <QDirIterator>
#endif
#include <QFile>
#include <QFileInfo>
#include <QSet>
#include <QtGlobal>
#ifdef Q_OS_WIN
#include <windows.h>
#else
#include <dlfcn.h>
#endif

namespace {
constexpr qint64 MaxBytes = 64 * 1024 * 1024;
constexpr int MaxFiles = 4096;
void field(QCryptographicHash &hash,const QByteArray &value){
    hash.addData(QByteArray::number(value.size()));hash.addData(QByteArray(":"));hash.addData(value);
}
bool file(QCryptographicHash &hash,const QString &path,qint64 &remaining,int &count){
    field(hash,path.toUtf8());QFile input(path);if(!input.exists()){field(hash,"missing");return true;}
    if(!QFileInfo(path).isFile())return false;
    if(++count>MaxFiles||!input.open(QIODevice::ReadOnly)||input.size()<0||input.size()>remaining)return false;
    const auto expected=input.size();field(hash,QByteArray::number(expected));qint64 read=0;
    while(read<expected){const auto block=input.read(qMin<qint64>(65536,expected-read));
        if(block.isEmpty())return false;read+=block.size();remaining-=block.size();hash.addData(block);}
    return input.error()==QFileDevice::NoError&&input.size()==expected&&input.read(1).isEmpty();
}
}
QStringList mimeProviderRoots(){
    QStringList roots;for(const auto &base:RuntimePaths::systemDataDirectories())
        roots.append(QDir(base).filePath("mime"));
    // Qt always considers this resource provider after filesystem providers.
    roots.append(QStringLiteral(":/qt-project.org/qmime"));
    return roots;
}
QStringList mimeProviderWatchDirectories(const QStringList &roots){
    QStringList watched;
    for(const auto &root:roots){
        if(root.startsWith(QLatin1StringView(":/")))continue;
        for(const auto &candidate:{QFileInfo(root).absolutePath(),root,QDir(root).filePath("packages")}){
            auto path=QDir::cleanPath(candidate);
            while(!QFileInfo(path).isDir()){
                const auto parent=QFileInfo(path).absolutePath();if(parent==path||parent.isEmpty())return {};path=parent;
            }
            if(!watched.contains(path))watched.append(path);
            if(watched.size()>256)return {};
        }
    }
    return watched;
}
QHash<QString,QStringList> mimeProviderWatchInterests(const QStringList &roots,const QStringList &watched){
    const auto identity=[](QString path){path=QDir::cleanPath(QDir::fromNativeSeparators(path));
#ifdef Q_OS_WIN
        path=path.toCaseFolded();
#endif
        return path;};
    QHash<QString,QStringList> result;
    for(const auto &directory:watched){const auto base=identity(directory),prefix=base.endsWith('/')?base:base+'/';
        QSet<QString> names;bool all=false,known=false;
        for(const auto &raw:roots){if(raw.startsWith(QLatin1StringView(":/")))continue;const auto root=identity(raw),packages=identity(QDir(raw).filePath("packages"));
            // Qt and platform providers may use additional root files (for
            // example non-cache databases). Keep real provider directories
            // broad; only narrow ancestors used to detect their creation.
            if(base==packages||base==root){known=true;all=true;break;}
            if(root.startsWith(prefix)){known=true;names.insert(root.mid(prefix.size()).section('/',0,0));}
        }
        // Unknown mappings must retain the original broad subscription.
        if(known&&!all&&!names.isEmpty()){auto values=names.values();values.sort();result.insert(directory,values);}
    }return result;
}
QString mimeProviderCoreLibrary(){
#ifdef Q_OS_WIN
    auto module=GetModuleHandleW(L"Qt6Core.dll");if(!module)return {};
    wchar_t path[32768];const DWORD n=GetModuleFileNameW(module,path,32768);
    return n&&n<32768?QString::fromWCharArray(path,int(n)):QString();
#else
    Dl_info info{};return dladdr(reinterpret_cast<const void *>(&qVersion),&info)&&info.dli_fname?QFile::decodeName(info.dli_fname):QString();
#endif
}
QByteArray mimeProviderIdentity(const QStringList &roots,const QString &coreLibrary,const QByteArray &cacheSetting){
    if(coreLibrary.isEmpty()||!QFileInfo(coreLibrary).isFile()||roots.size()>256)return {};
    qsizetype rootCharacters=0;for(const auto &root:roots){rootCharacters+=root.size();if(root.size()>32768||rootCharacters>1024*1024)return {};}
    QCryptographicHash hash(QCryptographicHash::Sha256);
    field(hash,"crf-mime-provider-v1");field(hash,qVersion());field(hash,cacheSetting);
    qint64 remaining=MaxBytes;int count=0;if(!file(hash,coreLibrary,remaining,count))return {};
    for(const auto &root:roots){
        field(hash,root.toUtf8());const QFileInfo directory(root);field(hash,directory.isDir()?"present":"missing");
        if(!directory.isDir())continue;if(!directory.isReadable())return {};
        if(!file(hash,QDir(root).filePath("mime.cache"),remaining,count)||!file(hash,QDir(root).filePath("types"),remaining,count))return {};
        const auto packages=QDir(root).filePath("packages");const QFileInfo packageInfo(packages);
        field(hash,packageInfo.isDir()?"present":"missing");if(packageInfo.isDir()&&!packageInfo.isReadable())return {};
#if QT_VERSION >= QT_VERSION_CHECK(6,8,0)
        for(const auto &entry:QDirListing(packages,QDirListing::IteratorFlag::FilesOnly|QDirListing::IteratorFlag::ResolveSymlinks))
            if(!file(hash,entry.filePath(),remaining,count))return {};
#else
        QDirIterator entries(packages,QDir::Files);
        while(entries.hasNext())if(!file(hash,entries.next(),remaining,count))return {};
#endif
    }
    return hash.result().toHex();
}
