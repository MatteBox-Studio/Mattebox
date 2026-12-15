#include "native_file_operation_host.h"
#include "background_process.h"
#include "generated_application_info.h"
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>

namespace {
QJsonObject encode(const NativeFileOperations::Request &request){
    QJsonObject row;
    row.insert("sources",QJsonArray::fromStringList(request.sources));row.insert("directory",request.directory);
    row.insert("copy",request.copy);row.insert("interactive",request.interactive);row.insert("recordUndo",request.recordUndo);
    row.insert("owner",QString::number(request.owner));row.insert("action",int(request.action));
    row.insert("confirmedDeletion",request.confirmedDeletion);row.insert("diagnosticId",QString::number(request.diagnosticId));
    return row;
}
bool decode(const QJsonObject &row,NativeFileOperations::Request *request){
    if(!request||!row.value("sources").isArray()||!row.value("directory").isString())return false;
    QStringList sources;for(const auto &value:row.value("sources").toArray()){if(!value.isString())return false;sources.append(value.toString());}
    bool ownerOk=false,idOk=false;
    const auto owner=row.value("owner").toString().toULongLong(&ownerOk);
    const auto id=row.value("diagnosticId").toString().toULongLong(&idOk);
    if(!row.value("action").isDouble())return false;
    const auto action=row.value("action").toInt();
    if(!ownerOk||!idOk||action<int(NativeFileOperations::Action::Transfer)||action>int(NativeFileOperations::Action::Delete))return false;
    request->sources=std::move(sources);request->directory=row.value("directory").toString();request->copy=row.value("copy").toBool(true);
    request->interactive=row.value("interactive").toBool(true);request->recordUndo=row.value("recordUndo").toBool(true);
    request->owner=quintptr(owner);request->action=NativeFileOperations::Action(action);
    request->confirmedDeletion=row.value("confirmedDeletion").toBool();request->diagnosticId=id;return true;
}
QJsonObject encodeResult(const NativeFileOperations::Result &result){
    QJsonObject row;row.insert("cancelled",result.cancelled);row.insert("completed",result.completed);row.insert("provider",result.provider);
    row.insert("error",result.error.value());row.insert("outputs",QJsonArray::fromStringList(result.outputs));
    QJsonArray failures;for(const auto &failure:result.failures)failures.append(QJsonObject{{"path",failure.path},{"status",failure.nativeStatus}});
    row.insert("failures",failures);row.insert("failuresTruncated",result.failuresTruncated);
    row.insert("completedRoots",QJsonArray::fromStringList(result.completedRoots));row.insert("completedRootsTruncated",result.completedRootsTruncated);
    return row;
}
bool decodeResult(const QJsonObject &row,NativeFileOperations::Result *result){
    if(!result||!row.value("cancelled").isBool()||!row.value("completed").isDouble()||!row.value("error").isDouble())return false;
    if(!row.value("failures").isArray()||!row.value("failuresTruncated").isBool()||
       !row.value("completedRoots").isArray()||!row.value("completedRootsTruncated").isBool())return false;
    constexpr qsizetype maxItems=32,maxCharacters=64*1024;
    const auto failureRows=row.value("failures").toArray(),completedRows=row.value("completedRoots").toArray();
    if(failureRows.size()>maxItems||completedRows.size()>maxItems)return false;
    QList<NativeFileOperations::Result::ItemFailure> failures;QStringList completed;qsizetype failureCharacters=0,completedCharacters=0;
    for(const auto &value:failureRows){
        if(!value.isObject())return false;const auto failure=value.toObject();
        if(!failure.value("path").isString()||!failure.value("status").isDouble())return false;
        const auto path=failure.value("path").toString();const auto status=failure.value("status").toInt();
        if(path.isEmpty()||path.size()>32767||failureCharacters+path.size()>maxCharacters||status>=0)return false;
        failures.append({path,status});failureCharacters+=path.size();
    }
    for(const auto &value:completedRows){
        if(!value.isString())return false;const auto path=value.toString();
        if(path.isEmpty()||path.size()>32767||completedCharacters+path.size()>maxCharacters)return false;
        completed.append(path);completedCharacters+=path.size();
    }
    result->cancelled=row.value("cancelled").toBool();result->completed=row.value("completed").toInt();result->provider=row.value("provider").toString();
    const auto error=row.value("error").toInt();if(error)result->error={error,std::system_category()};
    for(const auto &value:row.value("outputs").toArray())if(value.isString())result->outputs.append(value.toString());
    result->failures=std::move(failures);result->failuresTruncated=row.value("failuresTruncated").toBool();
    result->completedRoots=std::move(completed);result->completedRootsTruncated=row.value("completedRootsTruncated").toBool();
    return true;
}
}

NativeFileOperations::Result NativeFileOperationHost::transfer(const NativeFileOperations::Request &request,const std::function<bool()> &cancelled){
    NativeFileOperations::Result result;
    if(cancelled&&cancelled()){result.cancelled=true;return result;}
    QProcess process;BackgroundProcess::prepareNativeDialog(process);
    process.setProcessChannelMode(QProcess::SeparateChannels);
#ifdef Q_OS_WIN
    const auto program=QDir(QCoreApplication::applicationDirPath()).filePath(QString::fromLatin1(ApplicationInfo::product)+".exe");
#else
    const auto program=QCoreApplication::applicationFilePath();
#endif
    process.start(program,{"--native-file-operation-host"});
    if(!process.waitForStarted(5000)){result.error=std::make_error_code(std::errc::operation_not_supported);return result;}
    auto frame=QJsonDocument(encode(request)).toJson(QJsonDocument::Compact);frame.append('\n');process.write(frame);process.closeWriteChannel();
    QByteArray diagnostics;
    const auto relay=[&]{
        diagnostics.append(process.readAllStandardError());
        for(;;){const auto end=diagnostics.indexOf('\n');if(end<0)break;
            const auto line=diagnostics.left(end).trimmed();diagnostics.remove(0,end+1);
            if(line.startsWith("native-file-operation-phase "))qInfo().noquote()<<line;
        }
        if(diagnostics.size()>8192)diagnostics.clear();
    };
    while(process.state()!=QProcess::NotRunning&&!process.waitForFinished(50)){
        relay();
        if(cancelled&&cancelled()){process.kill();process.waitForFinished(5000);result.cancelled=true;return result;}
    }
    relay();
    if(process.exitStatus()!=QProcess::NormalExit||process.exitCode()!=0){result.error=std::make_error_code(std::errc::operation_canceled);return result;}
    const auto document=QJsonDocument::fromJson(process.readAllStandardOutput());
    if(!document.isObject()||!decodeResult(document.object(),&result))result.error=std::make_error_code(std::errc::protocol_error);
    return result;
}

int NativeFileOperationHost::run(int argc,char **argv){
    QCoreApplication app(argc,argv);QFile input;
    if(!input.open(stdin,QIODevice::ReadOnly))return 2;
    const auto document=QJsonDocument::fromJson(input.read(1024*1024));NativeFileOperations::Request request;
    if(!document.isObject()||!decode(document.object(),&request))return 2;
    QFile output;if(!output.open(stdout,QIODevice::WriteOnly))return 2;
    const auto result=NativeFileOperations::transfer(request);
    output.write(QJsonDocument(encodeResult(result)).toJson(QJsonDocument::Compact));return output.flush()?0:2;
}
