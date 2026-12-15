#include "native_file_operations.h"
#include "background_process.h"
#include "native_file_move_proof.h"
#include "native_file_operation_status.h"
#include "linux_desktop_transfer.h"
#include <QDir>
#include <QDebug>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QHash>
#include <QMap>
#include <cstdio>
#include <utility>
#include <QSet>
#include <QJsonArray>
#include <QJsonDocument>
#include <QProcess>
#include <QStandardPaths>
#include <QUrl>
#ifdef Q_OS_WIN
#include <qt_windows.h>
#include <shlobj.h>
#include <sherrors.h>
#include <winnetwk.h>
#include <wrl/client.h>
#include <wrl/implements.h>
#endif

namespace {
using NativeFileOperations::Result;
#ifdef Q_OS_WIN
using Microsoft::WRL::ComPtr;
QString receiptKey(QString path){
    path=QDir::fromNativeSeparators(path);
    if(path.startsWith("//?/UNC/",Qt::CaseInsensitive))path="//"+path.mid(8);
    else if(path.startsWith("//?/"))path=path.mid(4);
    return QDir::cleanPath(path).toCaseFolded();
}
struct Apartment {
    HRESULT status=CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED);
    ~Apartment(){if(SUCCEEDED(status))CoUninitialize();}
};
std::error_code failure(HRESULT status){
    if(SUCCEEDED(status))return {};
    return {int(HRESULT_FACILITY(status)==FACILITY_WIN32?HRESULT_CODE(status):status),std::system_category()};
}
class Sink final:public Microsoft::WRL::RuntimeClass<Microsoft::WRL::RuntimeClassFlags<Microsoft::WRL::ClassicCom>,IFileOperationProgressSink> {
public:
    std::function<bool()> stop;HRESULT result=S_OK;
    std::function<void(const QString &,const QByteArray &)> recycled;
    // One transient index of accepted roots; recursive Shell child callbacks
    // must not become independent undo entries. Released with this STA job.
    QHash<QString,QString> deleteRoots;
    QSet<QString> deletedRoots;
    QSet<QString> recursiveRoots;
    // Roots whose callbacks may precede completion of descendant work.
    QSet<QString> uncertainRoots;
    QHash<IShellItem *,QString> pendingDeleteRoots;
    QList<QPair<QString,QString>> outputs;
    QSet<QString> transferRoots,transferredRoots;
    QSet<QString> mergedRoots,skippedRoots;
    QHash<QString,QString> originalTransferRoots;
    QHash<IShellItem *,QString> pendingTransfers;
    QList<NativeFileOperations::Result::ItemFailure> failures;
    qsizetype failureCharacters=0;
    bool failuresTruncated=false;
    quint64 diagnosticId=0;
    int deleteStarts=0,deleteEnds=0,progressUpdates=0;
    int progressBucket=-1;
    bool moving=false,deleting=false,userCancelled=false;
    void failed(HRESULT status){if(NativeFileOperations::Status::userCancelled(status))userCancelled=true;if(FAILED(status)&&(SUCCEEDED(result)||result==COPYENGINE_E_REQUIRES_ELEVATION))result=status;}
    void itemFailure(const QString &path,HRESULT status){
        if(!FAILED(status)||NativeFileOperations::Status::userCancelled(status)||path.isEmpty())return;
        const auto key=receiptKey(path);
        const auto display=deleteRoots.value(key,originalTransferRoots.value(key,path));
        constexpr qsizetype maxItems=32,maxCharacters=64*1024;
        if(failures.size()>=maxItems||display.size()>32767||failureCharacters+display.size()>maxCharacters){failuresTruncated=true;return;}
        failures.append({display,int(status)});failureCharacters+=display.size();
    }
    HRESULT check(){return stop&&stop()?HRESULT_FROM_WIN32(ERROR_CANCELLED):S_OK;}
    static QString itemPath(IShellItem *item){
        if(!item)return {};
        PWSTR name=nullptr;
        QString path;
        if(SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH,&name))&&name)path=QDir::fromNativeSeparators(QString::fromWCharArray(name));
        if(name)CoTaskMemFree(name);
        return path;
    }
    static QString itemKey(IShellItem *item){const auto path=itemPath(item);return path.isEmpty()?QString():receiptKey(path);}
    HRESULT beginTransfer(IShellItem *source){
        const auto status=check();
        if(SUCCEEDED(status)){
            const auto key=itemKey(source);
            if(transferRoots.contains(key))pendingTransfers.insert(source,key);
        }
        return status;
    }
    HRESULT receipt(IShellItem *source,HRESULT status,IShellItem *created){
        auto key=pendingTransfers.take(source);
        const auto sourceKey=itemKey(source);
        if(qEnvironmentVariableIsSet("FRAME_NATIVE_FILE_OPERATION_TRACE"))qInfo()<<"native-transfer-receipt"<<key<<itemKey(source)<<status<<(created?itemKey(created):QString());
        if(FAILED(status)){
            itemFailure(itemPath(source),status);
            // Preserve the first actionable child failure, not just the
            // requested top-level directory, for interrupted tree moves.
            if(SUCCEEDED(result)||result==COPYENGINE_E_REQUIRES_ELEVATION)
                qWarning()<<"native-transfer-item-error"<<"id"<<diagnosticId<<"status"<<qint64(status)<<"path"<<itemKey(source);
            failed(status);return NativeFileOperations::Status::callbackResult(status);
        }
        if(key.isEmpty())key=sourceKey;
        if(status==COPYENGINE_S_MERGE&&transferRoots.contains(key)){
            mergedRoots.insert(key);
            if(created&&outputs.size()<64)outputs.append({key,itemPath(created)});
            return S_OK;
        }
        if(status==COPYENGINE_S_USER_IGNORED){
            for(const auto &root:transferRoots)
                if(sourceKey.isEmpty()||sourceKey==root||sourceKey.startsWith(root+'/'))skippedRoots.insert(root);
            return S_OK;
        }
        if(status!=S_OK&&status!=COPYENGINE_S_ALREADY_DONE&&status!=COPYENGINE_S_DONT_PROCESS_CHILDREN)return S_OK;
        if(moving&&!created)return S_OK;
        if(status==COPYENGINE_S_DONT_PROCESS_CHILDREN&&
           (!moving||!created||key.isEmpty()||!NativeFileOperations::MoveProof::missing(key)))return S_OK;
        if(!transferRoots.contains(key)||transferredRoots.contains(key))return S_OK;
        transferredRoots.insert(key);
        if(created&&outputs.size()<64){
            PWSTR name=nullptr;
            if(SUCCEEDED(created->GetDisplayName(SIGDN_FILESYSPATH,&name))&&name)
                outputs.append({key,QDir::fromNativeSeparators(QString::fromWCharArray(name))});
            if(name)CoTaskMemFree(name);
        }
        return S_OK;
    }
    IFACEMETHODIMP StartOperations()override{return check();}
    IFACEMETHODIMP FinishOperations(HRESULT status)override{failed(status);return S_OK;}
    IFACEMETHODIMP PreRenameItem(DWORD,IShellItem *,LPCWSTR)override{return check();}
    IFACEMETHODIMP PostRenameItem(DWORD,IShellItem *,LPCWSTR,HRESULT,IShellItem *)override{return S_OK;}
    IFACEMETHODIMP PreMoveItem(DWORD,IShellItem *source,IShellItem *,LPCWSTR)override{return beginTransfer(source);}
    IFACEMETHODIMP PostMoveItem(DWORD,IShellItem *source,IShellItem *,LPCWSTR,HRESULT status,IShellItem *created)override{return receipt(source,status,created);}
    IFACEMETHODIMP PreCopyItem(DWORD,IShellItem *source,IShellItem *,LPCWSTR)override{return beginTransfer(source);}
    IFACEMETHODIMP PostCopyItem(DWORD,IShellItem *source,IShellItem *,LPCWSTR,HRESULT status,IShellItem *created)override{return receipt(source,status,created);}
    IFACEMETHODIMP PreDeleteItem(DWORD,IShellItem *source)override{
        const auto status=check();
        if(FAILED(status))return status;
        PWSTR name=nullptr;
        if(SUCCEEDED(source->GetDisplayName(SIGDN_FILESYSPATH,&name))&&name){
            const auto identity=receiptKey(QString::fromWCharArray(name));
            if(deleteStarts++<32)qInfo()<<"native-delete-start"<<"id"<<diagnosticId<<"path"<<identity;
            if(deleteRoots.contains(identity))pendingDeleteRoots.insert(source,identity);
        }
        if(name)CoTaskMemFree(name);
        return status;
    }
    IFACEMETHODIMP PostDeleteItem(DWORD,IShellItem *source,HRESULT status,IShellItem *created)override{
        auto identity=pendingDeleteRoots.take(source);
        if(deleteEnds++<32)qInfo()<<"native-delete-end"<<"id"<<diagnosticId<<"status"<<qint64(status)<<"path"<<identity;
        if(FAILED(status)){itemFailure(itemPath(source),status);failed(status);return NativeFileOperations::Status::callbackResult(status);}
        if(status!=S_OK&&status!=COPYENGINE_S_ALREADY_DONE&&status!=COPYENGINE_S_DONT_PROCESS_CHILDREN)return S_OK;
        if(identity.isEmpty()){
            PWSTR name=nullptr;
            if(SUCCEEDED(source->GetDisplayName(SIGDN_FILESYSPATH,&name))&&name)
                identity=receiptKey(QString::fromWCharArray(name));
            if(name)CoTaskMemFree(name);
        }
        const auto root=deleteRoots.constFind(identity);
        if(root!=deleteRoots.cend()){
            if(status!=S_OK&&!NativeFileOperations::definitelyMissing(root.value()))return S_OK;
            deletedRoots.insert(identity);
            PIDLIST_ABSOLUTE id=nullptr;
            if(recycled&&created&&SUCCEEDED(SHGetIDListFromObject(created,&id))&&id){
                const auto size=ILGetSize(id);
                if(size>=2&&size<=65536)recycled(root.value(),QByteArray(reinterpret_cast<const char *>(id),int(size)));
            }
            if(id)CoTaskMemFree(id);
        }
        return S_OK;
    }
    IFACEMETHODIMP PreNewItem(DWORD,IShellItem *,LPCWSTR)override{return check();}
    IFACEMETHODIMP PostNewItem(DWORD,IShellItem *,LPCWSTR,LPCWSTR,DWORD,HRESULT,IShellItem *)override{return S_OK;}
    IFACEMETHODIMP UpdateProgress(UINT total,UINT completed)override{
        ++progressUpdates;
        const int bucket=total?int(qMin<quint64>(4,quint64(completed)*4/total)):0;
        if(deleting&&bucket>progressBucket){progressBucket=bucket;
            qInfo()<<"native-delete-progress"<<"id"<<diagnosticId<<"completed"<<completed<<"total"<<total;}
        return check();
    }
    IFACEMETHODIMP ResetTimer()override{return S_OK;}
    IFACEMETHODIMP PauseTimer()override{return S_OK;}
    IFACEMETHODIMP ResumeTimer()override{return S_OK;}
};
// Resolve existing mappings in this worker's user session before the Shell
// binds transfer items. A shell broker may not see that session's letters.
class TransferPaths {
public:
    explicit TransferPaths(std::function<void(const char *,const char *,int)> phase={}):m_phase(std::move(phase)){}
    QString shellPath(const QString &path) {
        const auto clean=QDir::fromNativeSeparators(path);
        if(clean.size()<3||clean.at(1)!=':'||clean.at(2)!='/')return path;
        const auto letter=clean.at(0).toUpper();
        if(letter<'A'||letter>'Z')return path;
        auto mapping=m_mappings.constFind(letter);
        if(mapping==m_mappings.cend()){
            const wchar_t drive[]{wchar_t(letter.unicode()),L':',L'\0'};
            wchar_t remote[2048]{};
            DWORD length=DWORD(std::size(remote));
            QString target;
            const int index=m_mappings.size();if(m_phase)m_phase("drive-mapping","begin",index);
            const auto status=WNetGetConnectionW(drive,remote,&length);
            if(m_phase)m_phase("drive-mapping","end",index);
            if(status==NO_ERROR){
                const auto unc=QDir::fromNativeSeparators(QString::fromWCharArray(remote));
                if(unc.startsWith("//"))target=unc;
            }
            mapping=m_mappings.insert(letter,target);
        }
        if(mapping->isEmpty())return path;
        return *mapping+clean.mid(2);
    }
private:
    QHash<QChar,QString> m_mappings;
    std::function<void(const char *,const char *,int)> m_phase;
};
HRESULT item(const QString &path,IShellItem **result){
    const auto native=QDir::toNativeSeparators(path);
    return SHCreateItemFromParsingName(reinterpret_cast<LPCWSTR>(native.utf16()),nullptr,IID_PPV_ARGS(result));
}
#endif
#ifdef Q_OS_LINUX
Result desktopTransfer(const NativeFileOperations::Request &request,const std::function<bool()> &){
    Result result;
    const auto facts=LinuxDesktopEnvironment::current();auto family=facts.family();
    if(family==LinuxDesktopEnvironment::Family::Kde){
        QString program;for(const auto *name:{"kioclient6","kioclient5","kioclient"})if(!(program=QStandardPaths::findExecutable(name)).isEmpty())break;
        if(program.isEmpty()){result.error=std::make_error_code(std::errc::operation_not_supported);return result;}
        QProcess process;BackgroundProcess::prepare(process);
        process.start(program,LinuxDesktopTransfer::kioArguments(request.copy,request.sources,request.directory));
        if(LinuxDesktopTransfer::kioOutcome(process.waitForStarted(5000))==LinuxDesktopTransfer::KioOutcome::NotStarted){result.error=std::make_error_code(std::errc::operation_not_supported);return result;}
        while(process.state()!=QProcess::NotRunning&&!process.waitForFinished(50)){}
        if(process.exitStatus()!=QProcess::NormalExit||process.exitCode()!=0){
            // The interactive client owns error and conflict UI and merges
            // user cancellation and failure into the same exit code. A
            // started process therefore has no reliable item outcome here.
            qWarning()<<"native-file-operation-kio-unknown"<<"exit-status"<<process.exitStatus()<<"exit-code"<<process.exitCode();
        }
        // The CLI supplies no per-item receipts; do not claim completion.
        result.provider="KIO";result.handedOff=true;return result;
    }
    const auto program=QStandardPaths::findExecutable("gdbus");
    if(program.isEmpty()){result.error=std::make_error_code(std::errc::operation_not_supported);return result;}
    if(family==LinuxDesktopEnvironment::Family::Unknown){
        QProcess names;BackgroundProcess::prepare(names);
        names.start(program,{"call","--session","--dest","org.freedesktop.DBus","--object-path","/org/freedesktop/DBus","--method","org.freedesktop.DBus.ListNames"});
        if(names.waitForStarted(2000)&&names.waitForFinished(2000)&&names.exitStatus()==QProcess::NormalExit&&names.exitCode()==0){
            const auto output=QString::fromUtf8(names.readAllStandardOutput());int found=0;
            for(const auto candidate:{LinuxDesktopEnvironment::Family::Xfce,LinuxDesktopEnvironment::Family::Cinnamon}){
                const auto name=LinuxDesktopTransfer::endpoint(candidate).service;
                if(output.contains('\''+name+'\'')){family=candidate;++found;}
            }
            if(found!=1)family=LinuxDesktopEnvironment::Family::Unknown;
        }
    }
    const auto endpoint=LinuxDesktopTransfer::endpoint(family);
    if(endpoint.service.isEmpty()){result.error=std::make_error_code(std::errc::operation_not_supported);return result;}
    // Probe only the provider selected by the shared desktop facts. Introspection
    // may activate that provider, but never starts a competing file manager.
    QProcess probe;BackgroundProcess::prepare(probe);
    probe.start(program,{"introspect","--session","--dest",endpoint.service,"--object-path",endpoint.object});
    if(!probe.waitForStarted(2000)||!probe.waitForFinished(3000)||probe.exitStatus()!=QProcess::NormalExit||probe.exitCode()!=0){result.error=std::make_error_code(std::errc::operation_not_supported);return result;}
    const auto introspection=probe.readAllStandardOutput();const auto method=(request.copy?endpoint.copy:endpoint.move).toUtf8()+'(';
    if(!introspection.contains(("interface "+endpoint.interfaceName).toUtf8())||!introspection.contains(method)){result.error=std::make_error_code(std::errc::operation_not_supported);return result;}
    QProcess process;BackgroundProcess::prepare(process);
    process.start(program,LinuxDesktopTransfer::arguments(endpoint,request.copy,request.sources,request.directory,qEnvironmentVariable("DISPLAY"),qEnvironmentVariable("DESKTOP_STARTUP_ID")));
    if(!process.waitForStarted(5000)){result.error=std::make_error_code(std::errc::operation_not_supported);return result;}
    // The native desktop owns cancellation once it accepts the dispatch.
    // Do not kill the client and report the real file operation as cancelled.
    while(process.state()!=QProcess::NotRunning&&!process.waitForFinished(50)){}
    if(process.exitStatus()!=QProcess::NormalExit||process.exitCode()!=0){result.error=std::make_error_code(std::errc::operation_not_supported);return result;}
    result.provider=endpoint.service;result.handedOff=true;return result;
}
#endif
}
NativeFileOperations::Result NativeFileOperations::transfer(const Request &request,const std::function<bool()> &cancelled){
    Result result;
    if(cancelled&&cancelled()){result.cancelled=true;return result;}
    const bool deleting=request.action!=Action::Transfer;
    if(request.sources.isEmpty()||request.sources.size()>10000||(!deleting&&!QDir::isAbsolutePath(request.directory))||request.directory.contains(QChar::Null)){
        result.error=std::make_error_code(std::errc::invalid_argument);return result;
    }
    for(const auto &path:request.sources)if(!QDir::isAbsolutePath(path)||path.contains(QChar::Null)||(deleting&&QDir(path).isRoot())){
        result.error=std::make_error_code(std::errc::invalid_argument);return result;
    }
#ifdef Q_OS_WIN
    Apartment apartment;HRESULT status=apartment.status;ComPtr<IFileOperation> operation;ComPtr<IShellItem> destination;
    QElapsedTimer phaseClock;phaseClock.start();
    const auto phase=[&](const char *stage,const char *state,int index=-1){
        // This helper is a GUI-subsystem executable on Windows. Qt's default
        // message handler can route qInfo to the debugger instead of the
        // QProcess stderr pipe, which loses a blocked phase until termination.
        // Emit only structured ASCII (never paths) and flush before the call.
        std::fprintf(stderr,"native-file-operation-phase id=%llu stage=%s state=%s index=%d elapsed-ms=%lld\n",
                     qulonglong(request.diagnosticId),stage,state,index,phaseClock.elapsed());
        std::fflush(stderr);
    };
    if(SUCCEEDED(status))status=CoCreateInstance(CLSID_FileOperation,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(operation.GetAddressOf()));
    DWORD flags=FOF_NOCONFIRMMKDIR;
    if(request.action==Action::Recycle){
        flags|=FOFX_RECYCLEONDELETE;
        if(!request.confirmedDeletion)flags|=FOF_WANTNUKEWARNING;
    }
    if(deleting&&request.confirmedDeletion)flags|=FOF_NOCONFIRMATION;
    if(request.recordUndo)flags|=FOFX_ADDUNDORECORD;
    if(request.interactive)flags|=FOFX_SHOWELEVATIONPROMPT|FOFX_REQUIREELEVATION;
    if(!request.interactive)flags|=FOF_SILENT|FOF_NOCONFIRMATION|FOF_NOERRORUI|FOFX_EARLYFAILURE;
    TransferPaths paths(phase);
    const auto target=deleting?QString():paths.shellPath(request.directory);
    QHash<QString,NativeFileOperations::MoveProof> moveProofs;
    bool duplicate=!deleting&&request.copy;
    for(const auto &path:request.sources){
        if(!duplicate)break;
        duplicate=receiptKey(QFileInfo(paths.shellPath(path)).absolutePath())==receiptKey(target);
    }
    if(duplicate)flags|=FOF_RENAMEONCOLLISION;
    if(SUCCEEDED(status))status=operation->SetOperationFlags(flags);
    if(SUCCEEDED(status)&&request.owner)status=operation->SetOwnerWindow(reinterpret_cast<HWND>(request.owner));
    if(SUCCEEDED(status)&&!deleting){phase("destination-item","begin");status=item(target,destination.GetAddressOf());phase("destination-item","end");}
    auto sink=Microsoft::WRL::Make<Sink>();sink->moving=!deleting&&!request.copy;sink->deleting=deleting;sink->stop=cancelled;sink->recycled=request.recycled;sink->diagnosticId=request.diagnosticId;DWORD cookie=0;bool advised=false;
    QStringList sources=request.sources;
    {
        QMap<QString,QString> ordered;
        for(const auto &source:sources)ordered.insert(receiptKey(paths.shellPath(source)),QDir::cleanPath(source));
        sources=ordered.values();
    }
    if(SUCCEEDED(status)){status=operation->Advise(sink.Get(),&cookie);advised=SUCCEEDED(status);}
    int sourceIndex=0;for(const auto &path:sources){
        if(FAILED(status))break;const int index=sourceIndex++;const bool traced=index<32;
        const auto resolved=QDir::cleanPath(paths.shellPath(path));ComPtr<IShellItem> source;
        if(traced)phase("source-item","begin",index);status=item(resolved,source.GetAddressOf());if(traced)phase("source-item","end",index);
        if(SUCCEEDED(status)){
            auto key=Sink::itemKey(source.Get());if(key.isEmpty())key=receiptKey(resolved);
            bool covered=deleting?sink->deleteRoots.contains(key):sink->transferRoots.contains(key);auto parent=key;
            while(!covered&&parent.lastIndexOf('/')>0){parent.truncate(parent.lastIndexOf('/'));covered=sink->recursiveRoots.contains(parent);}
            if(covered)continue;
            const auto native=QDir::toNativeSeparators(resolved);WIN32_FILE_ATTRIBUTE_DATA metadata{};
            if(traced)phase("attributes","begin",index);
            const bool haveMetadata=GetFileAttributesExW(reinterpret_cast<LPCWSTR>(native.utf16()),GetFileExInfoStandard,&metadata);
            if(traced)phase("attributes","end",index);
            const auto attributes=haveMetadata?metadata.dwFileAttributes:INVALID_FILE_ATTRIBUTES;
            if(deleting&&sink->deleteRoots.size()<32)qInfo()<<"native-delete-attributes"<<"id"<<request.diagnosticId
                <<"path"<<resolved<<"available"<<haveMetadata<<"attributes"<<attributes
                <<"bytes"<<((quint64(metadata.nFileSizeHigh)<<32)|metadata.nFileSizeLow);
            if(attributes!=INVALID_FILE_ATTRIBUTES&&(attributes&FILE_ATTRIBUTE_DIRECTORY)&&!(attributes&FILE_ATTRIBUTE_REPARSE_POINT))sink->recursiveRoots.insert(key);
            else if(attributes==INVALID_FILE_ATTRIBUTES||(attributes&FILE_ATTRIBUTE_REPARSE_POINT))sink->uncertainRoots.insert(key);
            if(deleting){
                sink->deleteRoots.insert(key,path);
            }else{
                sink->transferRoots.insert(key);
                sink->originalTransferRoots.insert(key,path);
                if(!request.copy){if(traced)phase("move-proof","begin",index);const auto destination=QDir(target).filePath(QFileInfo(resolved).fileName());
                    moveProofs.insert(key,haveMetadata?NativeFileOperations::MoveProof::capture(resolved,destination,metadata):NativeFileOperations::MoveProof::capture(resolved,destination));
                    if(traced)phase("move-proof","end",index);}
            }
        }
        if(SUCCEEDED(status))status=deleting?operation->DeleteItem(source.Get(),nullptr):
            request.copy?operation->CopyItem(source.Get(),destination.Get(),nullptr,nullptr):operation->MoveItem(source.Get(),destination.Get(),nullptr,nullptr);
        if(FAILED(status))sink->itemFailure(path,status);
    }
    if(SUCCEEDED(status)){phase("perform","begin");status=operation->PerformOperations();phase("perform","end");}
    BOOL aborted=FALSE;const HRESULT abortStatus=operation?operation->GetAnyOperationsAborted(&aborted):E_POINTER;
    qInfo()<<"native-file-operation-engine"<<"id"<<request.diagnosticId<<"perform"<<qint64(status)<<"item"<<qint64(sink->result)
           <<"roots"<<(deleting?sink->deleteRoots.size():sink->transferRoots.size())
           <<"receipts"<<(deleting?sink->deletedRoots.size():sink->transferredRoots.size())
           <<"outputs"<<sink->outputs.size()<<"progress-updates"<<sink->progressUpdates
           <<"abort-status"<<qint64(abortStatus)<<"aborted"<<bool(aborted);
    status=NativeFileOperations::Status::operationStatus(status,abortStatus);
    if(advised)operation->Unadvise(cookie);
    // Merge callbacks announce the root before its descendants. Admit the
    // receipt only after the engine has finished without errors or skips.
    if(SUCCEEDED(status)&&SUCCEEDED(sink->result)&&!aborted&&!sink->userCancelled)
        for(const auto &root:sink->mergedRoots)
            if(!sink->skippedRoots.contains(root)&&
               (request.copy||NativeFileOperations::MoveProof::missing(root)))
                sink->transferredRoots.insert(root);
    for(const auto &root:sink->skippedRoots)sink->transferredRoots.remove(root);
    if(deleting&&SUCCEEDED(status)&&(SUCCEEDED(sink->result)||sink->result==COPYENGINE_E_REQUIRES_ELEVATION)&&!aborted){
        for(auto root=sink->deleteRoots.cbegin();root!=sink->deleteRoots.cend();++root){
            if(sink->deletedRoots.contains(root.key()))continue;
            bool underAlias=false;auto parent=root.key();
            while(parent.lastIndexOf('/')>0){parent.truncate(parent.lastIndexOf('/'));if(sink->deleteRoots.contains(parent)&&!sink->recursiveRoots.contains(parent)){underAlias=true;break;}}
            if(!underAlias&&NativeFileOperations::definitelyMissing(root.value()))sink->deletedRoots.insert(root.key());
        }
    }
    // Providers may report a directory as NOT_HANDLED before completing its
    // descendants, or leave a pre-elevation receipt. Reconcile at the final
    // engine boundary, never at that intermediate directory callback.
    if(!deleting&&!request.copy){
        for(auto proof=moveProofs.cbegin();proof!=moveProofs.cend();++proof){
            bool alias=false;auto parent=proof.key();
            while(parent.lastIndexOf('/')>0){parent.truncate(parent.lastIndexOf('/'));if(sink->transferRoots.contains(parent)&&!sink->recursiveRoots.contains(parent)){alias=true;break;}}
            const bool elevated=NativeFileOperations::Status::canReconcileElevation(status,sink->result,bool(aborted),sink->userCancelled);
            if(!sink->transferredRoots.contains(proof.key())&&(proof->completed(status,sink->result,bool(aborted),alias)||
               (elevated&&proof->completed(status,S_OK,false,alias)))){
                sink->transferredRoots.insert(proof.key());
                // A native collision choice may use a different output name.
                // Only a strict matching target is a safe reveal hint.
                if(sink->outputs.size()<64)sink->outputs.append({proof.key(),proof->target});
            }
        }
    }
    // Shell can acknowledge a directory before its descendants finish. On a
    // partial or cancelled job such a receipt is not a completed root.
    const bool incomplete=FAILED(status)||FAILED(sink->result)||aborted||sink->userCancelled;
    if(incomplete){
        const bool elevated=NativeFileOperations::Status::canReconcileElevation(status,sink->result,bool(aborted),sink->userCancelled);
        const auto retire=[&](const QSet<QString> &roots){for(const auto &key:roots){
            bool proven=false;
            if(elevated&&deleting){const auto root=sink->deleteRoots.constFind(key);proven=root!=sink->deleteRoots.cend()&&NativeFileOperations::definitelyMissing(root.value());}
            else if(elevated&&!request.copy){
                const auto proof=moveProofs.constFind(key);bool alias=false;auto parent=key;
                while(parent.lastIndexOf('/')>0){parent.truncate(parent.lastIndexOf('/'));if(sink->transferRoots.contains(parent)&&!sink->recursiveRoots.contains(parent)){alias=true;break;}}
                proven=proof!=moveProofs.cend()&&proof->completed(status,S_OK,false,alias);
            }
            if(NativeFileOperations::Status::acceptDirectoryReceipt(status,sink->result,bool(aborted),sink->userCancelled,proven))continue;
            if(deleting)sink->deletedRoots.remove(key);else sink->transferredRoots.remove(key);
        }};
        retire(sink->recursiveRoots);retire(sink->uncertainRoots);
    }
    result.completed=deleting?sink->deletedRoots.size():sink->transferredRoots.size();
    result.provider="IFileOperation";
    constexpr qsizetype maxReceiptItems=32,maxReceiptCharacters=64*1024;
    qsizetype completedCharacters=0;
    const auto &completedKeys=deleting?sink->deletedRoots:sink->transferredRoots;
    for(const auto &key:completedKeys){
        const QString path=deleting?sink->deleteRoots.value(key):sink->originalTransferRoots.value(key);
        if(path.isEmpty()||path.size()>32767||result.completedRoots.size()>=maxReceiptItems||completedCharacters+path.size()>maxReceiptCharacters){result.completedRootsTruncated=true;continue;}
        result.completedRoots.append(path);completedCharacters+=path.size();
    }
    for(const auto &entry:sink->outputs){
        if(!sink->transferredRoots.contains(entry.first))continue;
        const auto &output=entry.second;
        const auto relative=QDir(target).relativeFilePath(output);
        if(!relative.isEmpty()&&relative!="."&&relative!=".."&&!relative.startsWith("../")&&!QDir::isAbsolutePath(relative))
            result.outputs.append(QDir(request.directory).filePath(relative));
    }
    // A completed receipt for every requested root takes precedence over a
    // later aggregate error. Partial completion still reports its error.
    const auto rootCount=deleting?sink->deleteRoots.size():sink->transferRoots.size();
    if(rootCount>0&&result.completed==rootCount){
        status=S_OK;
        sink->result=S_OK;
        aborted=FALSE;
        sink->userCancelled=false;
    }
    // A late request cannot retroactively cancel a completed system operation.
    result.cancelled=aborted||sink->userCancelled||NativeFileOperations::Status::userCancelled(status)||NativeFileOperations::Status::userCancelled(sink->result);
    if(!result.cancelled)result.error=failure(FAILED(status)?status:sink->result);
    if(!result.cancelled&&!result.error&&result.completed!=rootCount)
        result.error=failure(HRESULT_FROM_WIN32(ERROR_PARTIAL_COPY));
    if(result.error){result.failures=std::move(sink->failures);result.failuresTruncated=sink->failuresTruncated;}
    if(result.error)qWarning()<<"native-file-operation-result"
        <<"perform"<<qint64(status)<<"item"<<qint64(sink->result)
        <<"completed"<<result.completed<<"requested"<<request.sources.size()
        <<"acceptedRoots"<<rootCount
        <<"aborted"<<bool(aborted);
    return result;
#elif defined(Q_OS_LINUX)
    if(deleting){result.error=std::make_error_code(std::errc::operation_not_supported);return result;}
    return desktopTransfer(request,cancelled);
#else
    result.error=std::make_error_code(std::errc::operation_not_supported);return result;
#endif
}
NativeFileOperations::Result NativeFileOperations::history(const QString &directory,bool undo,quintptr owner){
    Result result;
#ifdef Q_OS_WIN
    Apartment apartment;ComPtr<IShellItem> location;ComPtr<IShellFolder> folder;ComPtr<IContextMenu> menu;
    HRESULT status=apartment.status;
    if(SUCCEEDED(status))status=item(directory,location.GetAddressOf());
    if(SUCCEEDED(status))status=location->BindToHandler(nullptr,BHID_SFObject,IID_PPV_ARGS(folder.GetAddressOf()));
    if(FAILED(status))status=SHGetDesktopFolder(folder.GetAddressOf());
    if(SUCCEEDED(status))status=folder->CreateViewObject(reinterpret_cast<HWND>(owner),IID_PPV_ARGS(menu.GetAddressOf()));
    HMENU native=CreatePopupMenu();UINT selected=0;
    if(!native&&SUCCEEDED(status))status=E_OUTOFMEMORY;
    if(SUCCEEDED(status)&&native)status=menu->QueryContextMenu(native,0,1,0x7fff,CMF_NORMAL);
    if(SUCCEEDED(status)&&native){
        for(int i=0;i<GetMenuItemCount(native);++i){MENUITEMINFOW info{};info.cbSize=sizeof(info);info.fMask=MIIM_ID|MIIM_STATE;
            if(!GetMenuItemInfoW(native,UINT(i),TRUE,&info)||info.wID<1||(info.fState&(MFS_DISABLED|MFS_GRAYED)))continue;
            wchar_t verb[256]{};if(SUCCEEDED(menu->GetCommandString(info.wID-1,GCS_VERBW,nullptr,reinterpret_cast<char *>(verb),256))&&
                QString::fromWCharArray(verb).compare(undo?"undo":"redo",Qt::CaseInsensitive)==0){selected=info.wID;break;}
        }
        if(selected){CMINVOKECOMMANDINFO invoke{};invoke.cbSize=sizeof(invoke);invoke.hwnd=reinterpret_cast<HWND>(owner);
            invoke.lpVerb=MAKEINTRESOURCEA(selected-1);invoke.nShow=SW_SHOWNORMAL;status=menu->InvokeCommand(&invoke);
        }else status=HRESULT_FROM_WIN32(ERROR_NOT_SUPPORTED);
    }
    if(native)DestroyMenu(native);result.error=failure(status);result.provider="IContextMenu";
#else
    Q_UNUSED(directory);Q_UNUSED(undo);Q_UNUSED(owner);result.error=std::make_error_code(std::errc::operation_not_supported);
#endif
    return result;
}
