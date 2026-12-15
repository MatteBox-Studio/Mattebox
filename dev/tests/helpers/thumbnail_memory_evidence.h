#pragma once
#include "runtime/process_stats_backend.h"
#include "runtime/mapped_raster.h"
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QElapsedTimer>
#include <QSaveFile>
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <thread>

// Test-only OS sampling. Maxima are observed samples, not cache-byte estimates
// or an assertion that every transient allocation between samples was captured.
class ThumbnailMemoryEvidence final {
public:
  explicit ThumbnailMemoryEvidence(int retainedSampleLimit=4096):m_sampleLimit(qMax(0,retainedSampleLimit)) {
    m_clock.start();
    m_thread=std::thread([this] {
      std::unique_lock<std::mutex> lock(m_mutex);
      while(!m_stopping) {
        sample();
        m_wakeup.wait_for(lock,std::chrono::milliseconds(5),[this] {return m_stopping;});
      }
    });
  }
  ~ThumbnailMemoryEvidence() {stop();}
  void mark(const QString &stage,int cycle) {
    std::lock_guard<std::mutex> lock(m_mutex);
    m_stage=stage;m_cycle=cycle;sample();
  }
  bool write(const QString &path) {
    stop();
    const QJsonObject evidence{{"source","ProcessStatsBackend OS process memoryDetails"},
      {"units","MiB"},{"requestedSampleIntervalMs",5},{"maxObservedGapNs",m_maxGap},
      {"peakSemantics","maximum OS sample observed during lifecycle, not exact continuous high-water mark"},
      {"observedMaxima",m_peaks},{"samples",m_samples},{"omittedSamples",m_omitted}};
    QSaveFile file(path);
    if(!file.open(QIODevice::WriteOnly))return false;
    const auto bytes=QJsonDocument(evidence).toJson();
    return file.write(bytes)==bytes.size()&&file.commit();
  }
private:
  void stop() {
    {std::lock_guard<std::mutex> lock(m_mutex);m_stopping=true;}
    m_wakeup.notify_all();
    if(m_thread.joinable())m_thread.join();
  }
  void sample() {
    const auto now=m_clock.nsecsElapsed();
    if(m_last>=0)m_maxGap=qMax(m_maxGap,now-m_last);
    m_last=now;
    auto values=m_stats.sample(false,true,false).value("memoryDetails").toMap();
    const qint64 pageRevealBytes=MappedRaster::liveBytes(MappedRaster::Domain::PageReveal);
    values.insert("pageRevealBytes",pageRevealBytes);
    for(const auto &key:{QStringLiteral("private"),QStringLiteral("ws_private"),QStringLiteral("uss"),QStringLiteral("rss")}) {
      if(values.contains(key))m_peaks.insert(key,qMax(m_peaks.value(key).toDouble(),values.value(key).toDouble()));
      if(pageRevealBytes>0&&values.contains(key)){
        const auto revealKey=QStringLiteral("page_reveal_")+key;
        m_peaks.insert(revealKey,qMax(m_peaks.value(revealKey).toDouble(),values.value(key).toDouble()));
      }
    }
    m_peaks.insert("page_reveal_bytes",qMax(m_peaks.value("page_reveal_bytes").toDouble(),double(pageRevealBytes)));
    values.insert("stage",m_stage);values.insert("cycle",m_cycle);values.insert("elapsedNs",now);
    if(m_samples.size()<m_sampleLimit)m_samples.append(QJsonObject::fromVariantMap(values));else ++m_omitted;
  }
  ProcessStatsBackend m_stats;
  QElapsedTimer m_clock;
  std::mutex m_mutex;
  std::condition_variable m_wakeup;
  std::thread m_thread;
  bool m_stopping=false;
  QString m_stage="before_view";
  int m_cycle=-1,m_omitted=0;
  int m_sampleLimit=4096;
  qint64 m_last=-1,m_maxGap=0;
  QJsonObject m_peaks;
  QJsonArray m_samples;
};
