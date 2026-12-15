#include "file_operations.h"
#include <QMetaObject>
#include <QRunnable>
#include <QFileInfo>
#include <QElapsedTimer>

quint64 FileOperations::archive(const FileArchive::Request &request,bool reportProgress){
    if(request.sources.isEmpty()||m_pending.size()>=32||m_historyBusy)return 0;
    const auto id=++m_next;
    QElapsedTimer elapsed;elapsed.start();
    qInfo("archive-operation id=%llu stage=admitted kind=%d inputs=%lld",qulonglong(id),int(request.operation),qlonglong(request.sources.size()));
    auto cancelled=std::make_shared<std::atomic_bool>(false);
    m_pending.insert(id);m_archiveCancelled.insert(id,cancelled);
    QStringList paths;
    if(request.operation==FileArchive::Operation::Extract){
        if(request.extractionLayout==FileArchive::ExtractionLayout::AlongsideEachArchive){for(const auto &source:request.sources)paths.append(FileArchive::namedDestination(source));}
        else paths.append(request.destination);
    }else if(request.operation==FileArchive::Operation::Create7z||request.operation==FileArchive::Operation::CreateZip)
        paths.append(request.volumeBytes?QFileInfo(request.destination).absolutePath():request.destination);
    auto job=request;
    if(reportProgress&&(request.operation==FileArchive::Operation::Create7z||request.operation==FileArchive::Operation::CreateZip)){
        if(ArchiveProcess::supportsPause()){
            job.pause=std::make_shared<std::atomic_bool>(false);
            m_archivePauses.insert(id,job.pause);
        }
        job.progressDetails=[this,id](const ArchiveProcess::Progress &details){
            QMetaObject::invokeMethod(this,[this,id,details]{
                if(m_archiveCancelled.contains(id))emit archiveProgressDetails(id,details);
            },Qt::QueuedConnection);
        };
    }
    if(reportProgress)job.progress=[this,id](int percent){
        QMetaObject::invokeMethod(this,[this,id,percent]{
            if(m_archiveCancelled.contains(id))emit archiveProgress(id,percent);
        },Qt::QueuedConnection);
    };
    runMutation(paths,[this,id,job=std::move(job),cancelled,elapsed]{
        const auto result=FileArchive::perform(job,[cancelled]{return cancelled->load();});
        QMetaObject::invokeMethod(this,[this,id,result,elapsed]{
            qInfo("archive-operation id=%llu stage=finished status=%d outputs=%lld elapsed-ms=%lld",qulonglong(id),int(result.status),qlonglong(result.outputPaths.size()),qlonglong(elapsed.elapsed()));
            m_pending.remove(id);m_archiveCancelled.remove(id);m_archivePauses.remove(id);
            notifyChangedDirectories(result.changedDirectories,id);emit archiveFinished(id,result);
        },Qt::QueuedConnection);
    },request.sources);
    return id;
}
void FileOperations::cancelArchive(quint64 id){
    if(auto cancelled=m_archiveCancelled.value(id))cancelled->store(true);
}
bool FileOperations::setArchivePaused(quint64 id,bool paused){
    const auto control=m_archivePauses.value(id);
    if(!control)return false;
    control->store(paused);
    return true;
}
