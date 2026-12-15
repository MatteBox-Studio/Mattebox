#include "directory_fallback.h"
#include "file_shell_commands.h"
#include <QDir>
#include <QPointer>
#include <QSet>
#include <QTimer>
#include <algorithm>

namespace {
QString identity(QString path){
    path=QDir::cleanPath(QDir::fromNativeSeparators(path));
#ifdef Q_OS_WIN
    path=path.toCaseFolded();
#endif
    return path;
}
}
DirectoryFallback::DirectoryFallback(QObject *parent):QObject(parent),m_timer(new QTimer(this)){
    m_timer->setObjectName("unsupportedDirectoryFallback");m_timer->setSingleShot(true);
    connect(m_timer,&QTimer::timeout,this,&DirectoryFallback::poll);
}
DirectoryFallback::~DirectoryFallback(){cancel();if(m_laneRetained)FileShellCommands::releaseDirectoryFingerprintLane(this);}
void DirectoryFallback::cancel(){++m_generation;for(const auto &job:m_jobs)if(job)job->store(true);m_jobs.clear();}
void DirectoryFallback::invalidate(const QString &path){m_signatures.remove(identity(path));}
void DirectoryFallback::setPaths(QStringList paths){
    paths.removeAll(QString());paths.removeDuplicates();std::sort(paths.begin(),paths.end());if(paths==m_paths)return;
    m_timer->stop();cancel();m_paths=std::move(paths);m_cursor=0;
    QSet<QString> retained;for(const auto &path:m_paths)retained.insert(identity(path));
    for(auto it=m_signatures.begin();it!=m_signatures.end();)if(!retained.contains(it.key()))it=m_signatures.erase(it);else ++it;
    if(m_paths.isEmpty()){m_timer->stop();cancel();m_signatures.clear();m_cursor=0;if(m_laneRetained){FileShellCommands::releaseDirectoryFingerprintLane(this);m_laneRetained=false;}return;}
    if(!m_laneRetained){FileShellCommands::retainDirectoryFingerprintLane(this);m_laneRetained=true;}
    m_timer->start(0);
}
void DirectoryFallback::poll(){
    if(m_paths.isEmpty()||!m_jobs.isEmpty())return;m_cursor=0;pump();
}
void DirectoryFallback::pump(){
    while(m_jobs.size()<2&&m_cursor<m_paths.size()){
      const auto path=m_paths.at(m_cursor++);const auto generation=m_generation;const QPointer<DirectoryFallback> owner=this;
      m_jobs.insert(path,FileShellCommands::fingerprintDirectory(path,this,[owner,path,generation](QVariantMap result){
        if(!owner||generation!=owner->m_generation)return;owner->m_jobs.remove(path);
        if(result.value("ok").toBool()){
            const auto key=identity(path); const auto digest=result.value("digest").toByteArray();
            const bool changed=!owner->m_signatures.contains(key)||owner->m_signatures.value(key)!=digest;
            owner->m_signatures.insert(key,digest);
            if(changed){emit owner->changed(path);if(!owner)return;}
        }else owner->invalidate(path);
        if(!owner||generation!=owner->m_generation)return;owner->pump();
      }));
    }
    if(m_jobs.isEmpty()&&m_cursor>=m_paths.size()&&!m_paths.isEmpty())m_timer->start(2000);
}
