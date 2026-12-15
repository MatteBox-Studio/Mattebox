#include "../../../ui_runtime/cpp/runtime/directory_monitor.h"
#include <QMetaObject>
#include <QCoreApplication>
#include <QVariant>

// Isolated service tests exercise admission and invalidation; native monitor
// behavior is covered by file_operation_history_contract.
DirectoryMonitor::DirectoryMonitor(QObject *parent):QObject(parent){}
DirectoryMonitor::~DirectoryMonitor()=default;
void DirectoryMonitor::setPaths(QStringList paths){m_requestedPaths=std::move(paths);m_admissionPending=qApp->property("mimeTestHoldMonitor").toBool();
    if(!m_admissionPending)QMetaObject::invokeMethod(this,[this]{emit settled();},Qt::QueuedConnection);}
QStringList DirectoryMonitor::registeredPaths()const{
    auto paths=m_requestedPaths;if(qApp->property("mimeTestMissingMonitor").toBool()&&!paths.isEmpty())paths.removeLast();return paths;
}
bool DirectoryMonitor::isSettled()const{return !m_admissionPending;}
