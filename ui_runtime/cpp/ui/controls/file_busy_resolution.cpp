#include "file_busy_resolution.h"
#include "app_dialog.h"
#include "app_toast.h"
#include "../../runtime/file_lock_resolution.h"
#include "../../runtime/file_operations.h"
#include <QApplication>
#include <QDebug>
#include <QThreadPool>
#include <atomic>
#include <memory>

namespace {
std::atomic_int activeWorkers{0};
bool admitWorker(){int value=activeWorkers.load();while(value<2){if(activeWorkers.compare_exchange_weak(value,value+1))return true;}return false;}
QString text(const char16_t *value){return QString::fromUtf16(value);}
QString title(){return text(u"\u6587\u4ef6\u6b63\u5728\u4f7f\u7528");}
QString unavailable(){return text(u"\u65e0\u6cd5\u51c6\u786e\u786e\u8ba4\u5360\u7528\u7a0b\u5e8f\u6216\u5b89\u5168\u91cd\u8bd5\u6b64\u64cd\u4f5c\uff0c\u8bf7\u624b\u52a8\u5173\u95ed\u5360\u7528\u7a0b\u5e8f\u540e\u91cd\u8bd5\u3002");}
QString explanation(const QStringList &occupants){
    if(occupants.isEmpty())return unavailable();
    return unavailable()+text(u"\n\n\u4ee5\u4e0b\u7a0b\u5e8f\u53ef\u80fd\u6b63\u5728\u4f7f\u7528\u6b64\u6587\u4ef6\u6216\u6587\u4ef6\u5939\uff0c\u540d\u5355\u53ef\u80fd\u4e0d\u5b8c\u6574\uff1a\n")+occupants.join('\n');
}
}
FileBusyResolution::FileBusyResolution(QWidget *host):QObject(host),m_host(host){}
FileBusyResolution::~FileBusyResolution(){if(m_cancel)m_cancel->store(true);}
void FileBusyResolution::offer(quint64 id,const QVariantMap &receipt){
    auto *operations=FileOperations::instance();
    if(!m_host||m_pending){operations->discardNativeFailure(id);return;}
    const auto details=explanation(receipt.value("occupants").toStringList());
    qInfo()<<"file-busy-receipt"<<"id"<<id<<"retry-safe"<<receipt.value("retrySafe").toBool()<<"remaining"<<receipt.value("remainingRoots").toStringList().size();
    if(!receipt.value("retrySafe").toBool()){
        const auto reason=text(u"\u76ee\u5f55\u64cd\u4f5c\u53ef\u80fd\u5df2\u90e8\u5206\u5b8c\u6210\uff0c\u6216\u7cfb\u7edf\u672a\u8fd4\u56de\u5b8c\u6574\u5931\u8d25\u8303\u56f4\u53ca\u6587\u4ef6\u8eab\u4efd\uff0c\u65e0\u6cd5\u5b89\u5168\u786e\u5b9a\u672a\u5b8c\u6210\u9879\u3002\n\n");
        AppDialog::message(m_host,title(),reason+details);return;
    }
    if(!admitWorker()){operations->discardNativeFailure(id);AppToast::show(m_host,unavailable(),AppToast::Level::Error);return;}
    m_pending=id;m_cancel=std::make_shared<std::atomic_bool>(false);const auto cancelled=m_cancel;const auto path=receipt.value("failedPath").toString();
    const auto identity=receipt.value("sourceIdentity").toByteArray();
    const auto remaining=receipt.value("remainingRoots").toStringList();
    const bool read=receipt.value("action").toString()==QStringLiteral("copy");
    const QPointer<FileBusyResolution> guard(this);
    QThreadPool::globalInstance()->start([guard,path,identity,read,id,cancelled,details,remaining]{
        const auto response=FileLockResolution::inspectHosted(path,cancelled,read);const auto inspection=response.inspection;
        --activeWorkers;
        QMetaObject::invokeMethod(qApp,[guard,path,identity,read,id,inspection,response,cancelled,details,remaining]{
            if(!guard||!guard->m_host||guard->m_pending!=id)return;
            bool allAllowed=!inspection.processes.isEmpty();
            for(const auto &process:inspection.processes)if(!process.selectable)allAllowed=false;
            qInfo()<<"file-busy-inspection"<<"id"<<id<<"host-ok"<<response.ok<<"complete"<<inspection.complete
                   <<"identity-match"<<(inspection.stableIdentity==identity)<<"availability"<<int(response.availability)
                   <<"processes"<<inspection.processes.size()<<"all-allowed"<<allAllowed<<"remaining"<<remaining.size();
            if(remaining.isEmpty()||!response.ok||!inspection.complete||inspection.stableIdentity!=identity||
               response.availability!=FileLockResolution::Availability::Busy||
               !allAllowed){
                FileOperations::instance()->discardNativeFailure(id);guard->m_pending=0;
                QStringList names;for(const auto &process:inspection.processes)names.append(QStringLiteral("%1 (PID %2) %3").arg(process.name).arg(process.pid).arg(process.executable));
                const auto reason=!allAllowed&&!names.isEmpty()?text(u"\u90e8\u5206\u6253\u5f00\u6587\u4ef6\u7684\u7a0b\u5e8f\u53d7\u4fdd\u62a4\u6216\u8eab\u4efd\u65e0\u6cd5\u786e\u8ba4\uff0c\u4e0d\u80fd\u81ea\u52a8\u7ed3\u675f\uff1a\n")+names.join('\n')+QStringLiteral("\n\n"):QString();
                AppDialog::message(guard->m_host,title(),reason+details);return;
            }
            const auto processes=inspection.processes;QStringList names;
            for(const auto &process:processes)names.append(QStringLiteral("%1 (PID %2)\n%3").arg(process.name).arg(process.pid).arg(process.executable));
            const auto description=text(u"\u4ee5\u4e0b\u7a0b\u5e8f\u5df2\u6253\u5f00\u6587\u4ef6\u6216\u76ee\u5f55\uff0c\u53ef\u80fd\u6b63\u5728\u5360\u7528\uff1a\n%1\n\n\u786e\u8ba4\u540e\u5c06\u5f3a\u5236\u7ed3\u675f\u5217\u51fa\u7684\u6240\u6709\u7a0b\u5e8f\uff0c\u672a\u4fdd\u5b58\u7684\u5185\u5bb9\u53ef\u80fd\u4e22\u5931\u3002\u89e3\u9501\u540e\u5c06\u91cd\u8bd5\u4ee5\u4e0b\u672a\u5b8c\u6210\u9879\uff1b\u76ee\u5f55\u64cd\u4f5c\u4f1a\u5305\u542b\u5f53\u65f6\u7684\u5168\u90e8\u5b50\u9879\uff1a\n%2").arg(names.join("\n"),remaining.join("\n"));
            auto consumed=std::make_shared<bool>(false);
            auto *dialog=AppDialog::confirm(guard->m_host,title(),description,[guard,id,path,inspection,processes,read,consumed,cancelled]{
                if(!guard||guard->m_pending!=id)return;
                qInfo()<<"file-busy-confirmed"<<"id"<<id<<"processes"<<processes.size();
                *consumed=true;
                if(!admitWorker()){
                    FileOperations::instance()->discardNativeFailure(id);guard->m_pending=0;
                    AppToast::show(guard->m_host,unavailable(),AppToast::Level::Error);return;
                }
                QThreadPool::globalInstance()->start([guard,id,path,inspection,processes,read,cancelled]{
                    const auto response=FileLockResolution::terminateHosted(path,inspection,processes,read,cancelled);
                    const auto result=response.termination;const auto status=response.ok?response.availability:FileLockResolution::Availability::Unavailable;
                    qInfo()<<"file-busy-resolution"<<"id"<<id<<"host-ok"<<response.ok<<"terminated"<<result.terminated
                           <<"error"<<!result.error.isEmpty()<<"availability"<<int(status);
                    --activeWorkers;
                    QMetaObject::invokeMethod(qApp,[guard,id,result,status]{
                        if(!guard||!guard->m_host||guard->m_pending!=id)return;
                        guard->m_pending=0;
                        if(result.ok()&&status==FileLockResolution::Availability::Ready){
                            if(FileOperations::instance()->retryNativeFailure(id))return;
                        }
                        FileOperations::instance()->discardNativeFailure(id);
                        if(result.terminated>0)AppDialog::message(guard->m_host,title(),text(u"\u5df2\u7ed3\u675f %1 \u4e2a\u7a0b\u5e8f\uff0c\u4f46\u672a\u80fd\u786e\u8ba4\u6587\u4ef6\u5b8c\u5168\u89e3\u9501\uff0c\u64cd\u4f5c\u6ca1\u6709\u91cd\u8bd5\u3002").arg(result.terminated));
                        else AppDialog::message(guard->m_host,title(),text(u"\u65e0\u6cd5\u786e\u8ba4\u8f85\u52a9\u8fdb\u7a0b\u662f\u5426\u5df2\u7ed3\u675f\u6240\u5217\u7a0b\u5e8f\uff0c\u539f\u64cd\u4f5c\u672a\u91cd\u8bd5\u3002\u8bf7\u68c0\u67e5\u7a0b\u5e8f\u72b6\u6001\u540e\u518d\u8bd5\u3002"));
                    },Qt::QueuedConnection);
                });
            });
            QObject::connect(dialog,&QObject::destroyed,guard,[guard,id,consumed,cancelled]{
                if(guard&&guard->m_pending==id&&!*consumed){cancelled->store(true);FileOperations::instance()->discardNativeFailure(id);guard->m_pending=0;}
            });
        },Qt::QueuedConnection);
    });
}
