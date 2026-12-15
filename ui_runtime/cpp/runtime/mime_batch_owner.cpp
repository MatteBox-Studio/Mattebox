#include "mime_batch_owner.h"
#include "background_process.h"
#include "generated_application_info.h"
#include <QCoreApplication>
#include <QDir>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QTimer>
#include <utility>

namespace {
constexpr qsizetype MaxFrame = 1024 * 1024;
constexpr qsizetype MaxQueued = 4 * MaxFrame;
constexpr int MaxNames = 4096;
constexpr int MaxRequests = 16;
bool parseReply(const QByteArray &bytes,int count,QList<int> *flags,QByteArray *identity,QStringList *watch){
    QJsonParseError error;const auto doc=QJsonDocument::fromJson(bytes,&error);const auto values=doc.object().value("flags");
    const auto watched=doc.object().value("watchDirectories");*identity=doc.object().value("providerIdentity").toString().toLatin1();
    bool okay=error.error==QJsonParseError::NoError&&doc.isObject()&&values.isArray()&&values.toArray().size()==count&&
        identity->size()==64&&watched.isArray()&&watched.toArray().size()<=256;
    for(const auto &entry:watched.toArray()){
        if(!entry.isString()||entry.toString().isEmpty()||entry.toString().size()>32768||entry.toString().contains(QChar::Null)){okay=false;break;}
        watch->append(entry.toString());
    }
    for(const auto c:*identity)if(!((c>='0'&&c<='9')||(c>='a'&&c<='f')))okay=false;
    for(const auto &value:values.toArray()){
        if(!value.isDouble()||value.toDouble()!=value.toInt()||value.toInt()<0||value.toInt()>7){okay=false;break;}
        flags->append(value.toInt());
    }
    return okay;
}
}

MimeBatchOwner *MimeBatchOwner::instance(){
    static QPointer<MimeBatchOwner> owner;
    if(!owner&&qApp){
        QString name=QString::fromLatin1(ApplicationInfo::product);
#ifdef Q_OS_WIN
        name+=".exe";
#endif
        owner=new MimeBatchOwner(QDir(QCoreApplication::applicationDirPath()).filePath(name),qApp,{"--mime-classifier-host"});
    }
    return owner;
}

MimeBatchOwner::MimeBatchOwner(QString executable, QObject *parent,QStringList arguments,int timeoutMs)
    : QObject(parent), m_executable(std::move(executable)),m_arguments(std::move(arguments)),m_timeoutMs(qMax(1,timeoutMs)) {
    m_deadline=new QTimer(this);m_deadline->setSingleShot(true);
    connect(m_deadline,&QTimer::timeout,this,[this]{abort();});
}

MimeBatchOwner::~MimeBatchOwner() {
    m_pending.clear();
    m_active.completion = {};
    if (m_process) {
        m_process->disconnect(this);
        m_process->kill();
        m_process->waitForFinished(5000);
    }
}

bool MimeBatchOwner::submit(QStringList names, QObject *owner, Completion completion) {
    if(!completion)return false;
    return submitVerified(std::move(names),owner,[completion=std::move(completion)](bool ok,QList<int> flags,QByteArray){completion(ok,std::move(flags));});
}

bool MimeBatchOwner::submitVerified(QStringList names, QObject *owner, VerifiedCompletion completion) {
    if(!completion)return false;
    return submitDetailed(std::move(names),owner,[completion=std::move(completion)](bool ok,QList<int> flags,QByteArray identity,QStringList){completion(ok,std::move(flags),std::move(identity));});
}

bool MimeBatchOwner::submitDetailed(QStringList names, QObject *owner, DetailedCompletion completion) {
    return enqueue(std::move(names),owner,{},std::move(completion),false);
}
bool MimeBatchOwner::submitSession(QStringList names,QObject *owner,DetailedCompletion prepared,DetailedCompletion completion){
    if(!prepared)return false;return enqueue(std::move(names),owner,std::move(prepared),std::move(completion),true);
}
bool MimeBatchOwner::enqueue(QStringList names,QObject *owner,DetailedCompletion prepared,DetailedCompletion completion,bool session){
    if (!owner || !completion || names.size() > MaxNames || pendingCount() >= MaxRequests)
        return false;
    QByteArray input("[");
    for (const auto &name : std::as_const(names)) {
        if (name.size() > 32768 || name.contains(QChar::Null)) return false;
        const auto encoded=QJsonDocument(QJsonArray{name}).toJson(QJsonDocument::Compact);
        const auto extra=encoded.size()-2+(input.size()>1?1:0);
        if(extra>MaxFrame-1-input.size())return false;
        if(input.size()>1)input.append(',');input.append(encoded.constData()+1,encoded.size()-2);
    }
    input.append(']');
    if (input.size() > MaxFrame || input.size() > MaxQueued - m_pendingBytes) return false;
    m_pendingBytes += input.size();
    m_pending.append({owner, std::move(input), int(names.size()), m_generation, std::move(completion),std::move(prepared),session});
    if (!m_ownerConnections.contains(owner))
        m_ownerConnections.insert(owner, connect(owner, &QObject::destroyed, this, [this, owner] { cancelOwner(owner); }));
    pump();
    return true;
}

bool MimeBatchOwner::confirmSession(){
    if(!m_process||!m_active.session||!m_sessionReady||m_sessionConfirmed||m_aborting)return false;
    m_sessionConfirmed=true;if(m_process->write("verify\n",7)!=7){abort();return false;}
    m_process->closeWriteChannel();return true;
}

int MimeBatchOwner::pendingCount() const { return int(m_pending.size()) + int(m_process != nullptr); }

void MimeBatchOwner::invalidate(){
    if(++m_generation==0)++m_generation;
    if(m_process)abort();
}

void MimeBatchOwner::pump() {
    if (m_process || m_completing) return;
    while (!m_pending.isEmpty() && !m_pending.first().owner) {
        m_pendingBytes -= m_pending.first().input.size();
        m_pending.removeFirst();
    }
    if (m_pending.isEmpty()) return;
    m_active = m_pending.takeFirst();
    m_pendingBytes -= m_active.input.size();
    if(m_active.generation!=m_generation){
        auto obsolete=std::move(m_active);m_active={};
        QPointer<MimeBatchOwner> guard(this);m_completing=true;
        if(obsolete.owner&&obsolete.completion)obsolete.completion(false,{},{},{});
        if(!guard)return;m_completing=false;
        if(obsolete.owner)releaseOwnerIfIdle(obsolete.owner.data());
        pump();return;
    }
    m_output.clear();
    m_sessionReady=false;m_sessionConfirmed=false;m_sessionFlags.clear();m_sessionIdentity.clear();m_sessionWatch.clear();
    m_process = new QProcess(this);
    BackgroundProcess::prepare(*m_process);
    m_process->setProcessChannelMode(QProcess::SeparateChannels);
    m_process->setStandardErrorFile(QProcess::nullDevice());
    connect(m_process, &QProcess::started, this, [this] {
        if(m_active.session)m_active.input.append('\n');
        if (!m_process || m_process->write(m_active.input) != m_active.input.size()) {
            abort();
            return;
        }
        m_active.input.clear();
        if(!m_active.session)m_process->closeWriteChannel();
    });
    connect(m_process, &QProcess::readyReadStandardOutput, this, [this] {
        if (!consume()) abort();
    });
    connect(m_process, &QProcess::errorOccurred, this, [this](QProcess::ProcessError) { abort(); });
    connect(m_process, qOverload<int, QProcess::ExitStatus>(&QProcess::finished), this,
            [this](int code, QProcess::ExitStatus status) {
                const bool valid = !m_aborting && consume();
                finish(valid && status == QProcess::NormalExit && code == 0);
            });
    auto arguments=m_arguments;if(m_active.session&&(arguments.isEmpty()||arguments==QStringList{"--mime-classifier-host"}))arguments={"--mime-classifier-session"};
    m_deadline->start(m_timeoutMs);m_process->start(m_executable,arguments);
}

bool MimeBatchOwner::consume() {
    if (!m_process) return false;
    while (m_process && m_process->bytesAvailable() > 0) {
        const auto chunk = m_process->read(qMin<qint64>(16 * 1024, m_process->bytesAvailable()));
        if (chunk.isEmpty()) return true;
        if (chunk.size() > MaxFrame - m_output.size()) return false;
        m_output += chunk;
    }
    if(m_active.session&&!m_sessionReady){
        const auto end=m_output.indexOf('\n');if(end>=0){
            const auto frame=m_output.left(end);m_output.remove(0,end+1);
            if(!parseReply(frame,m_active.count,&m_sessionFlags,&m_sessionIdentity,&m_sessionWatch))return false;
            m_sessionReady=true;const QPointer<MimeBatchOwner> guard(this);
            if(m_active.owner&&m_active.prepared)m_active.prepared(true,m_sessionFlags,m_sessionIdentity,m_sessionWatch);
            if(!guard)return true;
        }
    }
    return true;
}

void MimeBatchOwner::abort() {
    if (!m_process || m_completing) return;
    m_aborting = true;
    if (m_process->state() == QProcess::NotRunning) finish(false);
    else m_process->kill();
}

void MimeBatchOwner::finish(bool success) {
    if (!m_process || m_completing) return;
    m_completing = true;m_deadline->stop();success=success&&m_active.generation==m_generation;
    auto *process = std::exchange(m_process, nullptr);
    process->disconnect(this);
    process->deleteLater();
    QList<int> flags;
    QByteArray identity;
    QStringList watchDirectories;
    if(success&&m_active.session){
        QJsonParseError error;const auto final=QJsonDocument::fromJson(m_output.trimmed(),&error);
        success=m_sessionReady&&m_sessionConfirmed&&error.error==QJsonParseError::NoError&&final.isObject()&&final.object().value("ok").toBool();
        if(success){flags=std::move(m_sessionFlags);identity=std::move(m_sessionIdentity);watchDirectories=std::move(m_sessionWatch);}
    }else if(success)success=parseReply(m_output,m_active.count,&flags,&identity,&watchDirectories);
    m_output.clear();
    auto completed = std::move(m_active);
    m_active = {};
    m_aborting = false;
    QPointer<MimeBatchOwner> guard(this);
    if (completed.owner && completed.completion) completed.completion(success, success ? flags : QList<int>(),success?identity:QByteArray(),success?watchDirectories:QStringList());
    if (!guard) return;
    m_completing = false;
    if (completed.owner) releaseOwnerIfIdle(completed.owner.data());
    pump();
}

void MimeBatchOwner::cancelOwner(QObject *owner) {
    m_ownerConnections.remove(owner);
    for (auto it = m_pending.begin(); it != m_pending.end();) {
        if (!it->owner || it->owner.data() == owner) {
            m_pendingBytes -= it->input.size();
            it = m_pending.erase(it);
        } else ++it;
    }
    if (m_process && (!m_active.owner || m_active.owner.data() == owner)) {
        m_active.completion = {};
        m_active.prepared = {};
        abort();
    }
}

void MimeBatchOwner::releaseOwnerIfIdle(QObject *owner) {
    if (!owner) return;
    if (m_active.owner == owner) return;
    for (const auto &request : std::as_const(m_pending)) if (request.owner == owner) return;
    disconnect(m_ownerConnections.take(owner));
}
