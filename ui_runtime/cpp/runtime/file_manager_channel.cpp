#include "file_manager_channel.h"
#include "file_locations.h"
#include "update/process_barrier.h"
#include <QLocalServer>
#include <QCoreApplication>
#include <QLocalSocket>
#include <QCryptographicHash>
#include <QDir>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonArray>
#include <QStandardPaths>
#include <QPointer>
#include <utility>
#ifdef Q_OS_WIN
#include <qt_windows.h>
#endif

namespace {
constexpr qsizetype maximumMessage=64*1024;
bool decode(const QByteArray &bytes,FileManagerIntegration::BrowseIntent &intent){
    const auto document=QJsonDocument::fromJson(bytes);if(!document.isObject())return false;
    const auto object=document.object();if(object.value("activate").toBool()){intent.requested=false;return true;}
    if(!object.value("directory").isString()||!object.value("selection").isArray())return false;
    const auto directory=object.value("directory").toString();const auto selections=object.value("selection").toArray();
    if(directory.size()>32768||directory.contains(QChar::Null)||selections.size()>256)return false;
    const auto location=FileLocations::browserLocation(directory);if(!location.valid)return false;
    intent.requested=true;intent.directory=location.directory;
    using Intent=FileManagerIntegration::BrowseIntent;
    const int route=object.value("route").toInt(),bootstrap=object.value("bootstrap").toInt();
    if(route>=0&&route<=int(Intent::Route::BootstrapSelection))intent.route=Intent::Route(route);
    if(bootstrap>=0&&bootstrap<=int(Intent::Bootstrap::Failed))intent.bootstrap=Intent::Bootstrap(bootstrap);
    intent.senderPid=object.value("senderPid").toString().toULongLong();
    const int bootstrapElapsedMs=object.value("bootstrapElapsedMs").toInt(-1);
    if(bootstrapElapsedMs>=0&&bootstrapElapsedMs<=10000)intent.bootstrapElapsedMs=bootstrapElapsedMs;
    for(const auto &entry:selections){
        if(!entry.isString())return false;const auto path=entry.toString();
        if(path.size()>32768||path.contains(QChar::Null)||!QDir::isAbsolutePath(path)||!FileManagerIntegration::sameDirectory(QFileInfo(path).absolutePath(),intent.directory))return false;
        intent.selection.append(path);
    }
    return true;
}
}
FileManagerChannel::FileManagerChannel(const QString &root,QObject *parent):QObject(parent),m_server(new QLocalServer(this)){
    m_root=QDir::cleanPath(QFileInfo(root).absoluteFilePath());
    auto identity=QDir::cleanPath(QFileInfo(root).absoluteFilePath());
#ifdef Q_OS_WIN
    identity=identity.toCaseFolded();
#endif
    const auto key=(identity+QChar::Null+QStandardPaths::writableLocation(QStandardPaths::HomeLocation)).toUtf8();
    m_name="CRoundedFrame-browser-"+QString::fromLatin1(QCryptographicHash::hash(key,QCryptographicHash::Sha256).toHex().left(32));
    m_server->setSocketOptions(QLocalServer::UserAccessOption);m_server->setMaxPendingConnections(8);
    connect(m_server,&QLocalServer::newConnection,this,[this]{
        while(auto *peer=m_server->nextPendingConnection()){
            if(m_peers.size()>=8){peer->abort();peer->deleteLater();continue;}
            m_peers.insert(peer);peer->setReadBufferSize(maximumMessage+1);
            connect(peer,&QLocalSocket::disconnected,this,[this,peer]{m_peers.remove(peer);peer->deleteLater();});
            connect(peer,&QLocalSocket::readyRead,this,[this,peer]{
                if(peer->property("browserRequestConsumed").toBool())return;
                const auto bytes=peer->peek(maximumMessage+1);const auto end=bytes.indexOf('\n');
                if(end<0&&bytes.size()<=maximumMessage)return;
                FileManagerIntegration::BrowseIntent intent;
                if(end<0||end>maximumMessage||!decode(bytes.left(end),intent)||(!m_handler&&m_pending.size()>=8)){
                    peer->write("REJECT\n");peer->disconnectFromServer();return;
                }
                peer->setProperty("browserRequestConsumed",true);peer->readAll();peer->write("OK\n");peer->flush();peer->disconnectFromServer();
                if(m_handler)m_handler(intent);else m_pending.append(intent);
            });
        }
    });
}
FileManagerChannel::Delivery FileManagerChannel::forward(const FileManagerIntegration::BrowseIntent &intent,int timeout)const{
    const auto object=intent.requested?QJsonObject{{"directory",intent.directory},{"selection",QJsonArray::fromStringList(intent.selection)},
        {"route",int(intent.route)},{"bootstrap",int(intent.bootstrap)},{"senderPid",QString::number(QCoreApplication::applicationPid())},
        {"bootstrapElapsedMs",intent.bootstrapElapsedMs}}:QJsonObject{{"activate",true}};
    const auto bytes=QJsonDocument(object).toJson(QJsonDocument::Compact)+'\n';
    if(bytes.size()>maximumMessage)return Delivery::Busy;
    QLocalSocket peer;peer.connectToServer(m_name);
    if(!peer.waitForConnected(timeout))return peer.error()==QLocalSocket::ServerNotFoundError||peer.error()==QLocalSocket::ConnectionRefusedError?Delivery::Absent:Delivery::Busy;
#ifdef Q_OS_WIN
    // Only Windows decides whether this Shell launch may transfer foreground
    // rights. Resolve the receiver from the connected pipe, not the payload.
    ULONG serverPid=0;
    if(GetNamedPipeServerProcessId(reinterpret_cast<HANDLE>(peer.socketDescriptor()),&serverPid)&&serverPid)
        AllowSetForegroundWindow(serverPid);
#endif
    if(peer.write(bytes)!=bytes.size()||(!peer.waitForBytesWritten(timeout)&&peer.bytesToWrite()))return Delivery::Busy;
    if(!peer.bytesAvailable()&&!peer.waitForReadyRead(timeout))return Delivery::Busy;
    return peer.readLine(16)=="OK\n"?Delivery::Accepted:Delivery::Busy;
}
void FileManagerChannel::logAdmission(const FileManagerIntegration::BrowseIntent &intent,bool forwarded){
    if(!intent.requested)return;
    using Route=FileManagerIntegration::BrowseIntent::Route;
    const char *route="unspecified";
    switch(intent.route){
    case Route::FolderVerb:route="folder-verb";break;
    case Route::Browse:route="browse";break;
    case Route::Selection:route="select";break;
    case Route::BootstrapSelection:route="bootstrap-selection";break;
    case Route::Unspecified:break;
    }
    using Bootstrap=FileManagerIntegration::BrowseIntent::Bootstrap;
    qInfo("external-folder-entry stage=admit source=%s delivery=%s sender=%llu bootstrap=%s selection=%lld bootstrap-elapsed-ms=%d",route,
        forwarded?"forwarded":"cold",qulonglong(forwarded?intent.senderPid:QCoreApplication::applicationPid()),
        intent.bootstrap==Bootstrap::Ready?"ready":intent.bootstrap==Bootstrap::Failed?"failed":"not-requested",qlonglong(intent.selection.size()),intent.bootstrapElapsedMs);
}
bool FileManagerChannel::listen(){
    if(m_server->listen(m_name))return true;
    if(m_server->serverError()!=QAbstractSocket::AddressInUseError)return false;
    QLocalSocket peer;peer.connectToServer(m_name);
    if(peer.waitForConnected(100)||peer.error()!=QLocalSocket::ConnectionRefusedError)return false;
    return QLocalServer::removeServer(m_name)&&m_server->listen(m_name);
}
void FileManagerChannel::setHandler(std::function<void(const FileManagerIntegration::BrowseIntent &)> handler){
    m_handler=std::move(handler);const auto pending=std::exchange(m_pending,{});
    if(m_handler)for(const auto &intent:pending)m_handler(intent);
}
bool FileManagerChannel::listenForUpdateExit(std::function<void()> handler){
    if(m_exitServer)return m_exitServer->isListening();
    const auto pid=NativeUpdate::currentProcessId();std::string error;
    const auto birth=NativeUpdate::processBirth(pid,&error);if(birth.empty())return false;
    m_exitServer=new QLocalServer(this);m_exitServer->setSocketOptions(QLocalServer::UserAccessOption);
    m_exitServer->setMaxPendingConnections(8);
    connect(m_exitServer,&QLocalServer::newConnection,this,[this,handler=std::move(handler)]{
        while(auto *peer=m_exitServer->nextPendingConnection()){
            if(m_peers.size()>=8){peer->abort();peer->deleteLater();continue;}
            m_peers.insert(peer);peer->setReadBufferSize(33);
            connect(peer,&QLocalSocket::disconnected,this,[this,peer]{m_peers.remove(peer);peer->deleteLater();});
            connect(peer,&QLocalSocket::readyRead,this,[this,peer,handler]{
                const auto bytes=peer->peek(33);if(!bytes.contains('\n')&&bytes.size()<=32)return;
                const bool accepted=bytes=="quit\n";peer->readAll();peer->disconnectFromServer();
                if(accepted&&!m_exitRequested){m_exitRequested=true;QMetaObject::invokeMethod(this,handler,Qt::QueuedConnection);}
            });
        }
    });
    return m_exitServer->listen(QString::fromStdString(NativeUpdate::runtimeExitEndpoint(
        std::filesystem::u8path(m_root.toUtf8().constData()),pid,birth)));
}

FileManagerChannelService::FileManagerChannelService(const QString &root):m_channel(new FileManagerChannel(root)){
    m_channel->moveToThread(&m_thread);
    QObject::connect(&m_thread,&QThread::finished,m_channel,&QObject::deleteLater);
    m_thread.start();
}
FileManagerChannelService::~FileManagerChannelService(){m_thread.quit();m_thread.wait();}
bool FileManagerChannelService::listen(){
    bool okay=false;
    QMetaObject::invokeMethod(m_channel,[this,&okay]{okay=m_channel->listen();},Qt::BlockingQueuedConnection);
    return okay;
}
void FileManagerChannelService::setHandler(QObject *receiver,std::function<void(const FileManagerIntegration::BrowseIntent &)> handler){
    const QPointer<QObject> target=receiver;
    QMetaObject::invokeMethod(m_channel,[channel=m_channel,target,handler=std::move(handler)]{
        channel->setHandler([target,handler](const FileManagerIntegration::BrowseIntent &intent){
            if(target)QMetaObject::invokeMethod(target,[target,handler,intent]{if(target&&handler)handler(intent);},Qt::QueuedConnection);
        });
    },Qt::QueuedConnection);
}
