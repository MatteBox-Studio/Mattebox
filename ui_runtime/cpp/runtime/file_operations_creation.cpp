#include "file_operations.h"
#include "file_operation_history.h"
#include "file_shell_commands.h"
#include "runtime_paths.h"
#include <QDir>
#include <QPointer>
#include <QRunnable>

void FileOperations::refreshCreationTypes(){
    if(m_shuttingDown||m_discoveringCreationTypes)return;m_discoveringCreationTypes=true;
    const auto cancel=m_creationCancelled=std::make_shared<std::atomic_bool>(false);
    const auto templates=RuntimePaths::userTemplatesDirectory();
    m_pool.start(QRunnable::create([this,templates,cancel]{
        const auto reply=FileShellCommands::readCreationTypesInWorker(templates,cancel);
        const auto rows=reply.value("types").toList();
        bool valid=reply.value("ok").toBool()&&rows.size()>=2&&rows.size()<=128;
        QVector<FileCreation::Type> types;qsizetype dataBytes=0;
        for(const auto &value:rows){
            const auto row=value.toMap();FileCreation::Type type;
            type.id=row.value("id").toString();type.label=row.value("label").toString();
            type.suffix=row.value("suffix").toString();type.source=row.value("source").toString();
            const auto encoded=row.value("data").toString();
            if(encoded.size()>350000){valid=false;break;}
            type.data=QByteArray::fromBase64(encoded.toLatin1());type.folder=row.value("folder").toBool();
            dataBytes+=type.data.size();
            if(type.id.size()>128||type.label.size()>512||type.suffix.size()>32||type.source.size()>32768||
                type.data.size()>256*1024||dataBytes>4*1024*1024){valid=false;break;}
            types.append(std::move(type));
        }
        QMetaObject::invokeMethod(this,[this,valid,cancel,types=std::move(types)]{
            if(valid&&!cancel->load())m_creationTypes=types;m_discoveringCreationTypes=false;
            if(m_creationCancelled==cancel)m_creationCancelled.reset();
        },Qt::QueuedConnection);
    }));
}
quint64 FileOperations::create(const FileCreation::Type &type,const QString &directory,const QString &name,QObject *requester){
    if(m_pending.size()>=32||m_historyBusy)return 0;
    const auto id=++m_next;m_pending.insert(id);
    runMutation({QDir(directory).filePath(name)},[this,id,type,directory,name,owner=QPointer<QObject>(requester)]{
        const auto error=FileCreation::create(type,directory,name);
        const auto history=makeHistory();if(error.isEmpty())FileHistory::created(history.get(),QDir(directory).filePath(name));
        const auto changed=FileHistory::changedDirectories(*history);
        QMetaObject::invokeMethod(this,[this,id,error,history,changed,owner,path=QDir(directory).filePath(name)]{
            m_pending.remove(id);recordHistory(history);notifyChangedDirectories(changed,id);reportFinished(id,error.isEmpty(),error.isEmpty()?QString::fromUtf16(u"\u65b0\u5efa\u6210\u529f"):error);
            if(owner)emit transferOutputsReady(owner,error.isEmpty()?QStringList{path}:QStringList{},id);
        },Qt::QueuedConnection);
    });return id;
}
