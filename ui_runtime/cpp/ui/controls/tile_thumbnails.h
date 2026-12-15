#pragma once
#include <QImage>
#include "runtime/file_thumbnail_cache.h"
#include <QObject>
#include <QSet>
#include <QHash>
#include <QVariantList>
#include <functional>
#include <memory>
#include <atomic>

// GUI-owned result cache; workers retain only value inputs and bounded QImages.
class TileThumbnails final : public QObject {
  Q_OBJECT
  Q_PROPERTY(qulonglong nativeHelperStarts READ nativeHelperStarts)
  Q_PROPERTY(qulonglong sourceDecodes READ sourceDecodes)
public:
  static constexpr qint64 ByteLimit=16*1024*1024;
  static constexpr int MinimumWorkerJobs=4,MaximumWorkerJobs=36;
  static constexpr int MaximumLocalRasterJobs=2;
  static constexpr int MaximumNativeHelpers=1;
  static constexpr qint64 LargeNativeSourceBytes=8*1024*1024;
  static constexpr int LargeNativeBatchLimit=4;
  static constexpr qint64 SourceRasterByteLimit=8*1024*1024;
  static QImage sourceRaster(QSize,QImage::Format);
  static QImage jpegScaledRaster(QSize source,QSize target,QImage::Format);
  static qint64 activeSourceRasterBytes();
  struct BudgetState {
    quint64 sequence=0;int limit=MinimumWorkerJobs;
    bool accept(quint64 next,int value){if(next<=sequence)return false;sequence=next;limit=value;return true;}
  };
  static int concurrencyForResources(int cores,double availableMb,double availableCommitMb,
      double totalMb,double idleFraction=-1,int active=0);
  static void prepareCachedPresentation(QObject *,QVariantList,const QString &directory,const QString &anchor,
      std::function<QVariantList(const QVariantList &)> select,std::function<void()> ready,
      FileThumbnailCache::ReadPolicy policy=FileThumbnailCache::ReadPolicy::VerifiedSource,QObject *budgetOwner=nullptr);
  static void releaseCachedPresentation(QObject *);
  static int workerLimit();
  static BudgetState workerBudget();
  // Preserve decoded previews across view replacement in this live workspace.
  static void retainWorkspace(QObject *owner);
  explicit TileThumbnails(QObject *parent=nullptr);
  ~TileThumbnails() override;
  QImage request(const QString &path,qint64 bytes,qint64 modified,int physicalSide);
  void clear();
  void retryClassification();
  void beginVisibleSet(int visibleCount=-1,bool retainInFlight=false);
  void finishVisibleSet();
  qint64 cachedBytes() const;
  int runningJobs() const { return m_localJobs+m_nativeJobs+((!m_localJobs&&!m_nativeJobs&&!m_nativeQueued.isEmpty())?1:0); }
  quint64 submittedJobs() const { return m_submitted; }
  quint64 completedJobs() const { return m_completed; }
  qint64 decodeNanoseconds() const { return m_decodeNanoseconds; }
  static int activeWorkerJobs();
  quint64 nativeHelperStarts()const{return m_nativeBatches;}
  quint64 sourceDecodes()const{return m_sourceDecodes;}
signals:
  void changed();
private:
  friend class TileThumbnailsTests;
  static void prepareCachedPresentationImpl(QObject *,QVariantList,const QString &,const QString &,
      std::function<QVariantList(const QVariantList &)>,std::function<void()>,FileThumbnailCache::ReadPolicy,QObject *,bool);
  struct NativeDemand {QString key,path;qint64 bytes;int side;};
  void scheduleNativePump();
  void scheduleTypeLookup(const QString &path);
  void pumpNativeBatches();
  static void wakeOwners();
  static void updateMemoryBudget();
  static void acceptWorkerBudget(quint64,int);
  static void scheduleBudgetProbe();
  static void updateBudgetObservation();
  QSet<QString> m_pending;
  QSet<QString> m_typePending,m_typeQueued,m_typeFailed;
  qsizetype m_typePendingBytes=0,m_typeFailedBytes=0;
  bool m_typePumpQueued=false,m_typeWaitingCapacity=false,m_typeBlockedOnFailure=false;
  // Negative decode results belong to this live view. Keeping them outside the
  // pixel LRU prevents cache pressure from turning a failed visible item into
  // an unbounded helper retry loop.
  QHash<QString,int> m_failedAttempts;
  QHash<QString,int> m_admitted;
  QHash<QString,NativeDemand> m_nativeQueued;
  QStringList m_nativeOrder;
  int m_localJobs=0,m_nativeJobs=0;
  bool m_nativePumpQueued=false;
  bool m_waitingForBudget=false;
  int m_reserved=0,m_transitionReserved=0,m_sideBudget=1024;
  quint64 m_generation=0;
  std::shared_ptr<std::atomic_bool> m_cancel=std::make_shared<std::atomic_bool>(false);
  std::shared_ptr<std::atomic_bool> m_nativeCancel=std::make_shared<std::atomic_bool>(false);
  quint64 m_submitted=0,m_completed=0;
  qint64 m_decodeNanoseconds=0;
  quint64 m_nativeBatches=0;
  quint64 m_sourceDecodes=0;
};
