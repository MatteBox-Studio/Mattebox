#include "directory_events.h"
#include <QDir>
#include <QFile>
#include <QHash>
#include <QSet>
#ifdef Q_OS_WIN
#include "directory_events_windows.h"
#elif defined(Q_OS_LINUX)
#include <sys/inotify.h>
#include <unistd.h>
#include <cerrno>
#include <QSocketNotifier>
#include <array>
#include <cstring>
#else
#include <QFileSystemWatcher>
#endif

struct DirectoryEvents::State {
#ifdef Q_OS_WIN
    std::unique_ptr<WindowsDirectoryEvents> windows;
#elif defined(Q_OS_LINUX)
    int fd=-1;bool unsupported=false;QSocketNotifier *notifier=nullptr;QHash<QString,int> paths;QHash<int,QStringList> names;QHash<QString,QSet<QString>> interests;
#else
    QFileSystemWatcher *watcher=nullptr;
#endif
};
DirectoryEvents::DirectoryEvents(QObject *parent):QObject(parent),m_state(std::make_unique<State>()){
#ifdef Q_OS_WIN
    m_state->windows=std::make_unique<WindowsDirectoryEvents>(this,[this](const QString &path){emit directoryChanged(path);},
        [this](const QString &path){emit subscriptionLost(path);emit directoryChanged(path);});
#endif
}
DirectoryEvents::~DirectoryEvents(){
    for(const auto &path:directories())removePath(path);
#ifdef Q_OS_LINUX
    delete m_state->notifier;if(m_state->fd>=0)::close(m_state->fd);
#endif
}
QStringList DirectoryEvents::directories()const{
#ifdef Q_OS_WIN
    return m_state->windows->directories();
#elif defined(Q_OS_LINUX)
    return m_state->paths.keys();
#else
    return m_state->watcher?m_state->watcher->directories():QStringList();
#endif
}
bool DirectoryEvents::lastAdmissionUnsupported()const{
#ifdef Q_OS_WIN
    return m_state->windows->lastAdmissionUnsupported();
#elif defined(Q_OS_LINUX)
    return m_state->unsupported;
#else
    return false;
#endif
}
bool DirectoryEvents::addPath(const QString &path,const QStringList &childNames){
    auto filtered=childNames;qsizetype units=0;bool valid=true;
    for(const auto &name:filtered){units+=name.size();if(name.isEmpty()||name=="."||name==".."||name.contains('/')||name.contains('\\')||name.contains(QChar::Null))valid=false;}
    // Invalid or oversized interest sets fail open to the existing broad
    // watcher; no native change may be lost because a filter was rejected.
    if(!valid||filtered.size()>256||units>32768)filtered.clear();
#ifdef Q_OS_WIN
    return m_state->windows->addPath(path,filtered);
#elif defined(Q_OS_LINUX)
    m_state->unsupported=false;
    if(m_state->paths.contains(path))return true;
    if(m_state->fd<0){
        m_state->fd=inotify_init1(IN_NONBLOCK|IN_CLOEXEC);if(m_state->fd<0){m_state->unsupported=errno==ENOSYS||errno==EOPNOTSUPP;return false;}
        m_state->notifier=new QSocketNotifier(m_state->fd,QSocketNotifier::Read,this);
        connect(m_state->notifier,&QSocketNotifier::activated,this,[this]{
            alignas(inotify_event) std::array<char,16384> buffer{};QSet<QString> changed,lost;
            for(;;){
                const auto length=::read(m_state->fd,buffer.data(),buffer.size());if(length<=0)break;
                size_t offset=0;
                while(offset+sizeof(inotify_event)<=size_t(length)){
                    inotify_event event{};std::memcpy(&event,buffer.data()+offset,sizeof(event));
                    const size_t extent=sizeof(event)+event.len;if(extent>size_t(length)-offset)break;offset+=extent;
                    if(event.mask&IN_Q_OVERFLOW){for(const auto &name:m_state->paths.keys())changed.insert(name);continue;}
                    const auto names=m_state->names.value(event.wd);if(names.isEmpty())continue;
                    const bool unknown=event.len==0||(event.mask&(IN_IGNORED|IN_DELETE_SELF|IN_MOVE_SELF));
                    const auto child=unknown?QString():QFile::decodeName(buffer.data()+offset-event.len).section(QChar::Null,0,0);
                    for(const auto &name:names){const auto interested=m_state->interests.value(name);
                        if(unknown||interested.isEmpty()||interested.contains(child))changed.insert(name);}
                    if(event.mask&IN_IGNORED){m_state->names.remove(event.wd);for(const auto &name:names){m_state->paths.remove(name);m_state->interests.remove(name);lost.insert(name);}}
                }
            }
            for(const auto &path:lost)emit subscriptionLost(path);
            for(const auto &path:changed)emit directoryChanged(path);
        });
    }
    const auto encoded=QFile::encodeName(path);
    const auto id=inotify_add_watch(m_state->fd,encoded.constData(),IN_ATTRIB|IN_MODIFY|IN_CLOSE_WRITE|IN_MOVE|IN_CREATE|IN_DELETE|IN_DELETE_SELF|IN_MOVE_SELF);
    if(id<0){m_state->unsupported=errno==ENOSYS||errno==EOPNOTSUPP;return false;}m_state->paths.insert(path,id);m_state->names[id].append(path);
    if(!filtered.isEmpty())m_state->interests.insert(path,QSet<QString>(filtered.cbegin(),filtered.cend()));return true;
#else
    Q_UNUSED(filtered)
    if(!m_state->watcher){m_state->watcher=new QFileSystemWatcher(this);
        connect(m_state->watcher,&QFileSystemWatcher::directoryChanged,this,[this](const QString &path){
            if(!m_state->watcher->directories().contains(path))emit subscriptionLost(path);
            emit directoryChanged(path);
        });
    }
    return m_state->watcher->directories().contains(path)||m_state->watcher->addPath(path);
#endif
}
void DirectoryEvents::removePath(const QString &path){
#ifdef Q_OS_WIN
    m_state->windows->removePath(path);
#elif defined(Q_OS_LINUX)
    const auto entry=m_state->paths.find(path);if(entry==m_state->paths.end())return;
    const auto id=entry.value();m_state->paths.erase(entry);m_state->interests.remove(path);m_state->names[id].removeAll(path);
    if(m_state->names[id].isEmpty()){m_state->names.remove(id);inotify_rm_watch(m_state->fd,id);}
#else
    if(m_state->watcher)m_state->watcher->removePath(path);
#endif
}
