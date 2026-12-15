#include "file_path_request.h"
#include <QCoreApplication>
#include <QObject>
#include <QPointer>
#include <QRunnable>
#include <QThread>
#include <QThreadPool>

namespace {
class Request final:public QObject {
    FilePathRequest::Receipt m_receipt;
    FilePathRequest::Cancellation m_cancel;
    std::function<void()> m_retired;
    bool m_finished=false;
public:
    Request(QObject *owner,FilePathRequest::Cancellation cancel,FilePathRequest::Receipt receipt,std::function<void()> retired)
        :QObject(owner),m_receipt(std::move(receipt)),m_cancel(std::move(cancel)),m_retired(std::move(retired)){
        connect(QCoreApplication::instance(),&QCoreApplication::aboutToQuit,this,[this]{m_cancel->store(true);});
    }
    ~Request()override{m_cancel->store(true);}
    void abandon(){if(m_finished)return;m_finished=true;m_receipt={};auto retired=std::move(m_retired);deleteLater();if(retired)retired();}
    void finish(QVariantMap result){
        if(m_cancel->load()){abandon();return;}
        if(m_finished)return;m_finished=true;
        auto receipt=std::move(m_receipt);auto retired=std::move(m_retired);QPointer<Request> guard(this);deleteLater();
        if(receipt)receipt(std::move(result));if(guard&&retired)retired();
    }
};
}
FilePathRequest::Cancellation FilePathRequest::start(QThreadPool *pool,QObject *owner,Work work,Receipt receipt,std::function<void()> retired){
    auto cancel=std::make_shared<std::atomic_bool>(false);
    if(!pool||!owner||!work||!QCoreApplication::instance()||
       QThread::currentThread()!=QCoreApplication::instance()->thread()||QThread::currentThread()!=owner->thread()){
        cancel->store(true);if(owner&&(receipt||retired))QMetaObject::invokeMethod(owner,[guard=QPointer<QObject>(owner),receipt=std::move(receipt),retired=std::move(retired)]{
            if(receipt)receipt({{"ok",false},{"stage","request-owner"}});if(guard&&retired)retired();
        },Qt::QueuedConnection);
        return cancel;
    }
    const QPointer<Request> request=new Request(owner,cancel,std::move(receipt),std::move(retired));
    pool->start(QRunnable::create([request,cancel,work=std::move(work)]{
        QVariantMap result;
        if(!cancel->load())try{result=work(cancel);}catch(...){result={{"ok",false},{"stage","worker"}};}
        if(auto *application=QCoreApplication::instance())QMetaObject::invokeMethod(application,[request,result=std::move(result)]()mutable{
            if(request)request->finish(std::move(result));
        },Qt::QueuedConnection);
    }));
    return cancel;
}
