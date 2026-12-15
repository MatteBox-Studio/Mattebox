#include "runtime/update/process_barrier.h"
#include <QCoreApplication>
#include <QLocalServer>
#include <QLocalSocket>
#include <QThread>
#include <cstdio>
#include <filesystem>

int main(int argc,char **argv){
    QCoreApplication application(argc,argv);
    const auto root=qEnvironmentVariable("FRAME_UPDATE_EXIT_ROOT");
    if(root.isEmpty())return 2;
    std::string error;const auto pid=NativeUpdate::currentProcessId();const auto birth=NativeUpdate::processBirth(pid,&error);
    if(birth.empty())return 3;
    QLocalServer server;server.setSocketOptions(QLocalServer::UserAccessOption);server.setMaxPendingConnections(2);
    QObject::connect(&server,&QLocalServer::newConnection,&application,[&]{
        while(auto *peer=server.nextPendingConnection()){
            peer->setParent(&application);
            QObject::connect(peer,&QLocalSocket::readyRead,&application,[&,peer]{
                if(peer->readAll()=="quit\n"){peer->disconnectFromServer();server.close();application.quit();}
            });
        }
    });
    if(!server.listen(QString::fromStdString(NativeUpdate::runtimeExitEndpoint(
        std::filesystem::u8path(root.toUtf8().constData()),pid,birth))))return 4;
    std::puts("READY");std::fflush(stdout);application.exec();
    if(qEnvironmentVariableIsSet("FRAME_UPDATE_EXIT_STALL_AFTER_SIGNAL"))QThread::msleep(60000);
    return 0;
}
