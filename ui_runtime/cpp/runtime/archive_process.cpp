#include "archive_process.h"
#include "background_process.h"
#include "update/native_io.h"
#include "update/signature.h"
#include <QDir>
#include <QDirIterator>
#include <QFileInfo>
#include <QElapsedTimer>
#include <QProcess>
#include <QRegularExpression>
#include <QScopeGuard>
#ifdef Q_OS_WIN
#include <qt_windows.h>
#elif defined(Q_OS_LINUX)
#include <signal.h>
#endif

namespace {
#ifdef Q_OS_WIN
using ProcessControl = LONG (NTAPI *)(HANDLE);
ProcessControl processControl(const char *name){
    return reinterpret_cast<ProcessControl>(GetProcAddress(GetModuleHandleW(L"ntdll.dll"),name));
}
#endif
}

bool ArchiveProcess::supportsPause(){
#ifdef Q_OS_WIN
    return processControl("NtSuspendProcess")&&processControl("NtResumeProcess");
#elif defined(Q_OS_LINUX)
    return true;
#else
    return false;
#endif
}

bool ArchiveProcess::verifyTool(const QString &tool,const char *sha256,const char *companion,const char *companionSha256,
                                const std::function<bool()> &cancelled){
    const auto verify=[&](const QString &name,const char *expected){
        if(!expected||QByteArray(expected).size()!=64)return false;
        const auto path=std::filesystem::u8path(name.toUtf8().constData());
        return NativeUpdate::plainPath(path)&&std::filesystem::is_regular_file(NativeUpdate::accessPath(path))&&
            UpdateSignature::sha256File(NativeUpdate::accessPath(path),{},cancelled)==expected;
    };
    if(!verify(tool,sha256))return false;
    const auto name=QString::fromLatin1(companion?companion:"");
    if(name.isEmpty())return !companionSha256||!*companionSha256;
    if(name=="."||name==".."||QFileInfo(name).fileName()!=name)return false;
    return verify(QFileInfo(tool).dir().filePath(name),companionSha256);
}

bool ArchiveProcess::readRecords(const QByteArray &output,const std::function<bool(const QMap<QString,QString> &)> &accept){
    const auto text=QString::fromUtf8(output);if(text.toUtf8()!=output)return false;
    QMap<QString,QString> fields;
    for(auto line:text.split('\n')+QStringList{QString()}){
        if(line.endsWith('\r'))line.chop(1);
        if(line.trimmed()=="Enter password:"||line.trimmed()=="Enter password (will not be echoed):")continue;
        if(line.isEmpty()){
            if(!fields.isEmpty()&&!accept(fields))return false;
            fields.clear();continue;
        }
        const auto at=line.indexOf(" = ");if(at<=0||fields.contains(line.left(at)))return false;
        fields.insert(line.left(at),line.mid(at+3));
    }
    return true;
}

ArchiveProcess::Result ArchiveProcess::run(const QString &tool, QStringList arguments,
    const QByteArray &password, QByteArray *output, QString *error,
    const std::function<bool()> &cancelled, const Options &options) {
    // Passwords travel only through the child's private stdin, never argv/logs.
    if (password.size()>1024 || password.contains('\0') || password.contains('\r') || password.contains('\n')) {
        *error="Invalid archive password input";return Result::Failed;
    }
    if(options.details)arguments.replaceInStrings(QRegularExpression("^-bso0$"),"-bso1");
    const QStringList switches{"-sccUTF-8","-scsUTF-8",(options.progress||options.details)?"-bsp1":"-bsp0","-mmt2"};
    auto at=arguments.indexOf("--");if(at<0)at=arguments.size();
    for(const auto &option:switches)arguments.insert(at++,option);
    QProcess process;process.setProcessChannelMode(QProcess::MergedChannels);
    if(!options.workingDirectory.isEmpty())process.setWorkingDirectory(options.workingDirectory);
    BackgroundProcess::prepare(process);
    process.start(tool,arguments);
    auto reap=qScopeGuard([&]{if(process.state()!=QProcess::NotRunning){process.kill();process.waitForFinished(5000);}});
    if(!process.waitForStarted(5000)){*error="Cannot start bundled archive tool";return Result::Failed;}
    if(!password.isEmpty())for(int line=0;line<options.passwordLines;++line)process.write(password+'\n');
    process.closeWriteChannel();QElapsedTimer deadline;deadline.start();
    Progress details;
    qint64 pausedAt=0,pausedTime=0,lastDetails=-500;
#ifdef Q_OS_WIN
    const auto suspend=options.pause?processControl("NtSuspendProcess"):nullptr;
    const auto resume=options.pause?processControl("NtResumeProcess"):nullptr;
    const auto childPid=process.processId();
    const HANDLE child=suspend&&resume&&childPid>0?OpenProcess(PROCESS_SUSPEND_RESUME,FALSE,DWORD(childPid)):nullptr;
    const auto closeHandle=qScopeGuard([&]{if(child)CloseHandle(child);});
    details.canPause=child!=nullptr;
#elif defined(Q_OS_LINUX)
    details.canPause=bool(options.pause);
#endif
    QByteArray detailTail;
    const auto publishDetails=[&](bool force){
        if(!options.details)return;
        const auto now=deadline.elapsed();
        if(!force&&now-lastDetails<500)return;
        lastDetails=now;
        details.activeMilliseconds=(details.paused?pausedAt:now)-pausedTime;
        if(!options.stagingOutput.isEmpty()&&!details.paused){
            const QFileInfo file(options.stagingOutput);
            if(file.isFile())details.outputBytes=file.size();
            else {
                QDirIterator parts(file.absolutePath(),{file.fileName()+".*"},QDir::Files);
                qint64 bytes=0;
                int count=0;
                while(count<9999&&parts.hasNext()){
                    parts.next();
                    bytes+=parts.fileInfo().size();
                    ++count;
                }
                if(count)details.outputBytes=bytes;
            }
        }
        options.details(details);
    };
    QByteArray tail;
    int lastPercent=-1;
    const auto readOutput=[&]{
        auto chunk=process.readAll();
        if(options.details&&!chunk.isEmpty()){
            static const QRegularExpression totals(R"(^\s*(?:Add new data to archive: )?(?:\d+ folders?, )?(\d+) files?, (\d+) bytes\b)");
            static const QRegularExpression item(R"(^\s*(\d{1,3})%(?:\s+(\d+))?(?:\s+\+\s+(.+))?\s*$)");
            static const QRegularExpression finishedFiles(R"(^Files read from disk: (\d+)\s*$)");
            detailTail+=chunk;
            qsizetype start=0;
            for(qsizetype i=0;i<detailTail.size();++i){
                const char end=detailTail[i];
                if(end!='\r'&&end!='\n'&&end!='\b')continue;
                if(i>start&&i-start<=4096){
                    const auto line=QString::fromUtf8(detailTail.mid(start,i-start));
                    if(const auto match=totals.match(line);match.hasMatch()){
                        details.files=match.captured(1).toLongLong();details.inputBytes=match.captured(2).toLongLong();
                    }else if(const auto match=item.match(line);match.hasMatch()){
                        details.percent=qBound(0,match.captured(1).toInt(),100);
                        if(!match.captured(2).isEmpty())details.filesProcessed=match.captured(2).toLongLong();
                        if(!match.captured(3).isEmpty())details.item=match.captured(3).left(1024);
                    }else if(const auto match=finishedFiles.match(line);match.hasMatch()){
                        details.filesProcessed=match.captured(1).toLongLong();
                    }
                }
                start=i+1;
            }
            detailTail.remove(0,start);
            if(detailTail.size()>4096)detailTail.clear();
        }
        if(options.progress&&!chunk.isEmpty()){
            static const QRegularExpression percent(R"((?:^|[\r\n\x08 ])(\d{1,3})%)");
            const auto scan=tail+chunk;
            auto matches=percent.globalMatch(QString::fromLatin1(scan));
            while(matches.hasNext()){
                const int value=qMin(100,matches.next().captured(1).toInt());
                if(value>lastPercent){lastPercent=value;options.progress(value);}
            }
            tail=scan.right(6);
        }
        output->append(chunk);
    };
    while(process.state()!=QProcess::NotRunning){
        if(details.canPause&&options.pause->load()!=details.paused){
            const bool pause=options.pause->load();
#ifdef Q_OS_WIN
            const bool changed=(pause?suspend(child):resume(child))>=0;
#elif defined(Q_OS_LINUX)
            const auto pid=process.processId();
            const bool changed=pid>0&&::kill(pid_t(pid),pause?SIGSTOP:SIGCONT)==0;
#else
            const bool changed=false;
#endif
            if(changed){
                if(pause)pausedAt=deadline.elapsed();else pausedTime+=deadline.elapsed()-pausedAt;
                details.paused=pause;
            }else if(!details.paused)details.canPause=false;
            else {*error="Cannot resume bundled archive tool";return Result::Failed;}
            publishDetails(true);
        }
        process.waitForReadyRead(50);readOutput();
        if(!details.paused)publishDetails(false);
        if(quint64(output->size())>options.outputLimit || (options.timeoutMs>0&&deadline.elapsed()>options.timeoutMs) || (cancelled&&cancelled())){
            *error="Archive operation cancelled or exceeded output/time bounds";return Result::Failed;
        }
    }
    readOutput();
    details.canPause=false;
    publishDetails(true);
    if(quint64(output->size())>options.outputLimit){*error="Archive output exceeds bound";return Result::Failed;}
    if(process.exitStatus()==QProcess::NormalExit&&process.exitCode()==0)return Result::Success;
    if(options.allowWarnings&&process.exitStatus()==QProcess::NormalExit&&process.exitCode()==1){
        qWarning("Archive creation completed with a nonfatal warning; validating output headers");return Result::Success;
    }
    if(output->contains("Wrong password")||output->contains("Can not open encrypted archive")||
       (password.isEmpty()&&output->contains("Enter password"))){
        *error="Archive password is required or incorrect";
        return password.isEmpty()?Result::PasswordRequired:Result::WrongPassword;
    }
    *error="Archive operation failed (exit "+QString::number(process.exitCode())+')';return Result::Failed;
}
