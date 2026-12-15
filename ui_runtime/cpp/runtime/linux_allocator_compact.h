#pragma once

#include <QtGlobal>

#ifdef Q_OS_LINUX
#include "native_lifecycle_backend.h"
#include <QObject>
#include <QSocketNotifier>
#include <QScopeGuard>
#include <QtGlobal>
#include <cstdint>
#include <cstdio>
#include <functional>
#include <memory>
#include <new>
#include <pthread.h>
#include <sys/eventfd.h>
#include <unistd.h>
#include <fcntl.h>

// One Linux allocator operation. A detached worker holds only a function
// pointer and a duplicated eventfd; it never holds this QObject or Qt state.
// Retiring the owner cannot wait for an allocator lock or call a dead receiver.
class LinuxAllocatorCompact final : public QObject {
public:
    using Operation = void (*)();
    struct Receipt {bool sampled=false;quint64 dirtyKiB=0,cleanKiB=0;};
    explicit LinuxAllocatorCompact(QObject *parent=nullptr,Operation operation=NativeLifecycle::compactAllocator)
        :QObject(parent),m_operation(operation){}
    ~LinuxAllocatorCompact() override {retire();}
    bool running()const{return m_fd>=0;}
    bool start(std::function<void(Receipt)> finished){
        if(running()||!m_operation||!finished)return false;
        const int fd=eventfd(0,EFD_CLOEXEC|EFD_NONBLOCK);if(fd<0)return false;
        const int workerFd=fcntl(fd,F_DUPFD_CLOEXEC,0);if(workerFd<0){close(fd);return false;}
        auto job=std::unique_ptr<Job>(new(std::nothrow) Job{workerFd,m_operation});
        if(!job){close(workerFd);close(fd);return false;}
        pthread_attr_t attr;if(pthread_attr_init(&attr)!=0){close(workerFd);close(fd);return false;}
        const auto attrCleanup=qScopeGuard([&]{pthread_attr_destroy(&attr);});
        if(pthread_attr_setdetachstate(&attr,PTHREAD_CREATE_DETACHED)!=0||
           pthread_attr_setstacksize(&attr,256*1024)!=0){close(workerFd);close(fd);return false;}
        m_fd=fd;m_finished=std::move(finished);m_notifier=new QSocketNotifier(fd,QSocketNotifier::Read,this);
        connect(m_notifier,&QSocketNotifier::activated,this,[this]{
            eventfd_t value=0;if(eventfd_read(m_fd,&value)!=0)return;
            Receipt receipt;if(value>=2){value-=2;receipt.sampled=true;receipt.dirtyKiB=value>>31;receipt.cleanKiB=value&0x7fffffff;}
            auto complete=std::move(m_finished);retire();if(complete)complete(receipt);
        });
        auto *payload=job.release();pthread_t thread{};
        if(pthread_create(&thread,&attr,&run,payload)!=0){delete payload;retire();close(workerFd);return false;}
        return true;
    }
private:
    struct Job {int fd;Operation operation;};
    static void *run(void *raw){
        std::unique_ptr<Job> job(static_cast<Job *>(raw));job->operation();
        // Sample this process after trim without Qt objects or borrowed state.
        // A missing procfs receipt remains explicitly unavailable.
        quint64 dirty=0,clean=0;bool foundDirty=false,foundClean=false;
        if(auto *file=std::fopen("/proc/self/smaps_rollup","re")){
            char line[256];while(std::fgets(line,sizeof(line),file)){
                unsigned long long value=0;
                if(std::sscanf(line,"Private_Dirty: %llu kB",&value)==1){dirty=value;foundDirty=true;}
                else if(std::sscanf(line,"Private_Clean: %llu kB",&value)==1){clean=value;foundClean=true;}
            }std::fclose(file);
        }
        const bool sampled=foundDirty&&foundClean&&dirty<0x7fffffff&&clean<0x7fffffff;
        const eventfd_t result=sampled?eventfd_t(((dirty<<31)|clean)+2):1;
        (void)eventfd_write(job->fd,result);close(job->fd);return nullptr;
    }
    void retire(){
        m_finished={};if(m_notifier){m_notifier->setEnabled(false);m_notifier->deleteLater();m_notifier=nullptr;}
        if(m_fd>=0){close(m_fd);m_fd=-1;}
    }
    Operation m_operation=nullptr;
    int m_fd=-1;
    QSocketNotifier *m_notifier=nullptr;
    std::function<void(Receipt)> m_finished;
};
#endif
