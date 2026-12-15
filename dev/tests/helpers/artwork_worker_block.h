#pragma once

#include <QSemaphore>
#include <QObject>
#include <QThreadPool>
#include <memory>

// Test-only barrier for the shared artwork cache and shell execution lanes.
class ArtworkWorkerBlock final {
public:
    explicit ArtworkWorkerBlock(QObject *root)
        :m_shell(root?root->findChild<QThreadPool *>("systemArtworkWorkers"):nullptr),
         m_cache(root?root->findChild<QThreadPool *>("systemArtworkCacheWorker"):nullptr){}
    ~ArtworkWorkerBlock(){release();}
    bool valid()const{return m_shell&&m_cache;}
    bool start(){
        if(!m_shell||!m_cache||m_started)return false;
        m_started=true;
        const auto state=m_state;
        m_shell->start([state]{state->entered.release();state->resume.acquire();});
        m_cache->start([state]{state->entered.release();state->resume.acquire();});
        return state->entered.tryAcquire(2,5000);
    }
    void release(){
        if(!m_started)return;m_started=false;m_state->resume.release(2);
        m_shell->waitForDone(15000);m_cache->waitForDone(15000);
    }
private:
    QThreadPool *m_shell,*m_cache;
    struct State {QSemaphore entered,resume;};
    std::shared_ptr<State> m_state=std::make_shared<State>();
    bool m_started=false;
};
