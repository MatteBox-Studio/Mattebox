#pragma once
#include <shared_mutex>
#include <cstdint>
#include <QByteArray>
#include <QString>
#ifdef FRAME_RUNTIME_TESTS
#include <functional>
#endif
namespace RuntimePathsInternal {
std::shared_mutex &rootMutex();
std::uint64_t rootEpoch();
// One authenticated read transaction. The caller must stage every result and
// publish only after stillValid() succeeds.
class TemporaryCacheReadContext final {
public:
    TemporaryCacheReadContext();
    ~TemporaryCacheReadContext();
    TemporaryCacheReadContext(const TemporaryCacheReadContext &)=delete;
    TemporaryCacheReadContext &operator=(const TemporaryCacheReadContext &)=delete;
    QByteArray open(const QByteArray &envelope) const;
    bool stillValid() const;
private:
    QByteArray m_key;
    QString m_root;
    std::uint64_t m_epoch=0;
};
#ifdef FRAME_RUNTIME_TESTS
void withStorageMutexForTest(const std::function<void()> &operation);
void setTemporaryCacheKeyReadHookForTest(void (*hook)());
#endif
}
