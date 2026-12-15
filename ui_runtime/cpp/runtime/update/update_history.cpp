#include "update_installation.h"
#include "runtime/background_process.h"
#include "launcher_service.h"
#include "native_io.h"
#include "job_lifecycle.h"
#include "stable_launcher.h"
#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QProcess>
#include <QScopeGuard>
#include <QUuid>
#include <QThread>

namespace UpdateProtocol {
namespace fs=std::filesystem;
namespace {
fs::path native(const QString &value){return fs::u8path(value.toUtf8().constData());}
NativeUpdate::InstallIdentity identity(const UpdateOptions &options){
    return {options.product.toStdString(),options.installed.profile.toStdString(),{options.publicKeyDer.begin(),options.publicKeyDer.end()}};
}
QString failure(){return QString::fromUtf16(u"\u7248\u672c\u8bb0\u5f55\u6682\u65f6\u65e0\u6cd5\u4fee\u6539\uff0c\u8bf7\u7a0d\u540e\u91cd\u8bd5");}
}
bool recordPublicIdentity(const UpdateOptions &options,const Release &verified,const QString &header,bool present){
    if(options.installRoot.isEmpty())return false;
    const auto admitted=present?header:(options.internalCode.isEmpty()?verified.releaseId:QString());
    if(admitted.size()!=64)return false;
    for(auto ch:admitted)if(!(ch>='0'&&ch<='9')&&!(ch>='a'&&ch<='f'))return false;
    const auto root=native(options.installRoot);const auto id=identity(options);std::string error;
    NativeUpdate::Package installed;
    if(!NativeUpdate::loadInstalledPackage(root,id.publicKey,id.product,id.profile,&installed,&error)
        ||installed.releaseId!=admitted.toStdString())return false;
    NativeUpdate::InstallLock lock(NativeUpdate::updateDirectory(root));
    return lock.acquired()&&NativeUpdate::VersionHistory(root,id).markPublic(installed.releaseId,&error);
}
bool UpdateController::historyOperation(std::function<bool(NativeUpdate::VersionHistory &,std::string *)> mutation){
    if(m_destroying||m_thread||m_pendingUpdate||m_historyRefreshPending)return false;
    if(m_cleanupThread){
        // History commands share the cleanup lock; retain one accepted command, not a lost click.
        m_historyRefreshPending=true;m_pendingHistoryMutation=std::move(mutation);
        m_history.busy=true;emit historyChanged();return true;
    }
    if(m_options.installRoot.isEmpty()){
        m_history={};m_history.loaded=true;emit historyChanged();return false;
    }
    m_history.busy=true;m_history.error.clear();
    const auto options=m_options;const auto previous=m_snapshot;const auto inventory=m_history;
    const auto completed=std::make_shared<HistorySnapshot>();const auto saved=std::make_shared<bool>(false);
    start([options,previous,inventory,mutation,completed,saved](const auto &cancelled){
        HistorySnapshot result=inventory;result.supported=true;result.busy=false;
        std::string error;
        try {
            const auto root=native(options.installRoot);
            NativeUpdate::InstallLock lock(NativeUpdate::updateDirectory(root));
            if(!lock.acquired())error="Installation is busy";
            else if(!cancelled->load()){
                NativeUpdate::VersionHistory history(root,identity(options));
                if(mutation)*saved=mutation(history,&error);
                auto versions=history.entries(&error);
                if(error.empty()){result.versions=std::move(versions);result.retention=history.retention();result.loaded=true;}
            }
        }catch(const std::exception &exception){error=exception.what();}
        if(!error.empty()){qWarning("Version history operation: %s",error.c_str());result.error=failure();}
        *completed=std::move(result);
        return previous;
    },false,WorkerRole::History);
    connect(m_thread,&QThread::finished,this,[this,completed,saved]{
        if(m_destroying)return;
        m_history=*completed;
        // Drain before notifying observers: a reentrant menu refresh cannot
        // steal admission from the foreground command we already accepted.
        drainBackgroundWork();
        emit historyChanged();
        if(!m_history.error.isEmpty())emit historyError(m_history.error);
        if(*saved){emit historySaved();startCleanup();}
    });
    // The worker and completion connection must exist before reentrant observers
    // can request a foreground command from historyChanged.
    emit historyChanged();
    return true;
}
bool UpdateController::refreshHistory(){
    if(m_destroying)return false;
    if(m_history.busy)return true;
    return historyOperation();
}
bool UpdateController::setHistoryRetention(int limit){
    if(limit==m_history.retention)return false;
    return historyOperation([limit](auto &history,auto *error){return history.setRetention(limit,error);});
}
bool UpdateController::setHistoryPinned(const QString &id,bool pinned){
    return historyOperation([id,pinned](auto &history,auto *error){return history.pin(id.toStdString(),pinned,error);});
}
bool UpdateController::deleteHistoryVersion(const QString &id){
    return historyOperation([id](auto &history,auto *error){return history.remove(id.toStdString(),error);});
}
bool UpdateController::requestHistorySwitch(const QString &id){
    if(m_destroying||m_options.installRoot.isEmpty()||updateOperationActive()||m_snapshot.state==UpdateSnapshot::State::Ready
        ||!m_snapshot.verifiedArchive.isEmpty()||hasPendingDownload()){
        emit historyError(QString::fromUtf16(u"\u8bf7\u5148\u5b8c\u6210\u6216\u53d6\u6d88\u5f53\u524d\u66f4\u65b0\uff0c\u518d\u5207\u6362\u7248\u672c"));return false;
    }
    const auto options=m_options;const auto previous=m_snapshot;
    start([this,options,previous,id](const auto &cancelled){
        const auto result=prepareHistorySwitch(options,previous,id,cancelled);
        if(result.state!=UpdateSnapshot::State::Preparing&&!result.error.isEmpty())
            QMetaObject::invokeMethod(this,[this,result]{emit historyError(result.error);},Qt::QueuedConnection);
        return result;
    });
    return true;
}
UpdateSnapshot prepareHistorySwitch(const UpdateOptions &options,const UpdateSnapshot &previous,const QString &versionId,
                                    const std::shared_ptr<std::atomic_bool> &cancelled){
    auto result=previous;
    const auto fail=[&](const QString &message){result.error=message;return result;};
    if(options.installRoot.isEmpty())return fail(failure());
    const auto root=native(options.installRoot);const auto id=identity(options);
    const auto jobId=QUuid::createUuid().toString(QUuid::Id128).toStdString();
    const auto job=NativeUpdate::updateJobsDirectory(root)/jobId;
    auto cleanup=qScopeGuard([&]{NativeUpdate::removeOwnedTree(job,nullptr);});
    NativeUpdate::Package target;std::string error;
    const auto worker=job/(id.profile.rfind("win-",0)==0?"worker.exe":"worker");
    {
        NativeUpdate::InstallLock lock(NativeUpdate::updateDirectory(root));
        if(!lock.acquired())return fail(failure());
        NativeUpdate::VersionHistory history(root,id);const auto selected=history.target(versionId.toStdString(),&error);
        if(!selected)return fail(failure());target=*selected;
        if(!NativeUpdate::rememberStableLauncher(root,id,&error)||!NativeUpdate::makeDirectory(job,&error))return fail(failure());
        const auto launcher=root/(id.product+(id.profile.rfind("win-",0)==0?".exe":""));
        std::error_code code;fs::copy_file(NativeUpdate::accessPath(launcher),NativeUpdate::accessPath(worker),fs::copy_options::none,code);
        if(code||!NativeUpdate::syncFile(worker,&error))return fail(failure());
        const auto snapshot=NativeUpdate::updateDirectory(root)/"version-history/snapshots"/native(versionId);
        std::string manifest,signature;
        if(!NativeUpdate::readBounded(snapshot/"runtime/update.manifest",16*1024*1024,&manifest,&error)
            ||!NativeUpdate::readBounded(snapshot/"runtime/update.signature",16384,&signature,&error)
            ||!NativeUpdate::durableWrite(job/"manifest",manifest,&error)||!NativeUpdate::durableWrite(job/"signature",signature,&error)
            ||!NativeUpdate::durableWrite(job/"history-target",versionId.toStdString()+'\n',&error)
            ||!NativeUpdate::durableWrite(job/"presentation","1\n",&error))return fail(failure());
    }
    QProcess probe;BackgroundProcess::prepare(probe);probe.start(QString::fromUtf8(worker.u8string().c_str()),{"--history-protocol"});
    if(!probe.waitForStarted(5000)||!probe.waitForFinished(5000)||probe.exitCode()!=0
        ||probe.readAllStandardOutput().trimmed()!=QByteArray::fromStdString(id.product+":history/1")){
        probe.kill();probe.waitForFinished(5000);
        return fail(QString::fromUtf16(u"\u542f\u52a8\u5668\u6682\u4e0d\u652f\u6301\u7248\u672c\u5207\u6362\uff0c\u5f53\u524d\u7a0b\u5e8f\u672a\u5173\u95ed"));
    }
    if(cancelled->load())return fail(QString::fromUtf16(u"\u5df2\u53d6\u6d88\u7248\u672c\u5207\u6362"));
    if(!prepareUserDataHandoff(options.installRoot))return fail(failure());
    if(!NativeUpdate::startUpdateWorker(worker,root,jobId,target.manifestId,&error,NativeUpdate::WorkerOperation::History))return fail(failure());
    cleanup.dismiss();result.handoffJobId=QString::fromStdString(jobId);
    result.handoffManifestId=QString::fromStdString(target.manifestId);
    result.state=UpdateSnapshot::State::Preparing;result.error.clear();return result;
}
}
