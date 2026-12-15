#pragma once
#include "local_file_snapshot.h"
#include <QObject>
#include <QPointer>
#include <atomic>
#include <functional>
#include <memory>

// A bounded, disk-independent consumer of the existing GUI-thread producer.
// Completion is delivered on the producer's thread only after a complete,
// still-valid capture. The caller owns freshness generations and memory budget.
class LiveSnapshotCapture final : public QObject {
public:
  using Completion=std::function<void(bool,LocalFileSnapshot::Rows,qint64)>;
  static LiveSnapshotCapture *start(LocalFiles *source,const QString &directory,
      const QSet<QString> &expanded,QObject *owner,qint64 maximumBytes,
      Completion completion,const char **reason=nullptr);
  // One pending wake per owner; false means shutdown, invalid owner or queue full.
  static bool whenAvailable(QObject *owner,std::function<void()> wake);
  bool uses(const LocalFiles *source)const;
  ~LiveSnapshotCapture() override;
private:
  explicit LiveSnapshotCapture(QObject *owner,qint64 maximumBytes,Completion completion);
  void next();
  void decoded(bool okay,bool end,LocalFileSnapshot::Rows rows);
  void fail();
  void deliver(bool okay,LocalFileSnapshot::Rows rows);
  QPointer<LocalFileSnapshotCapture> m_producer;
  std::shared_ptr<LocalFileSnapshotChunkDecoder> m_decoder;
  std::shared_ptr<std::atomic_bool> m_cancelled;
  Completion m_completion;
  qint64 m_maximumBytes=0,m_bytes=0;
  bool m_finished=false;
  bool m_slotOwned=true;
};
