#pragma once
#include <QObject>
#include <QPointer>
#include <QSize>
#include <QStringList>
#include <atomic>
#include <functional>
#include <memory>

struct FileStatisticsResult {
  quint64 files=0,folders=0,bytes=0,allocated=0,errors=0;
  QStringList errorDetails;
  QSize imageSize;
  bool mixedImageSizes=false;
  quint64 unknownImageSizes=0;
  bool complete=false,cancelled=false;
};
Q_DECLARE_METATYPE(FileStatisticsResult)

class FileStatistics final : public QObject {
  Q_OBJECT
public:
  explicit FileStatistics(QObject *parent=nullptr);
  ~FileStatistics() override;
  void start(QStringList paths);
  void cancel();
  static void classifyImageNames(const QStringList &,QObject *,std::function<void(bool,bool)>);
  static FileStatisticsResult scan(const QStringList &,const std::atomic_bool &,
      const std::function<void(const FileStatisticsResult &)> &progress={});
signals:
  void changed(const FileStatisticsResult &);
  void imageClassification(bool known,bool allImages);
private:
  void launch();
  std::shared_ptr<std::atomic_bool> m_cancel;
  QPointer<QObject> m_classification;
  QStringList m_pending;
  quint64 m_generation=0;
  bool m_running=false,m_hasPending=false,m_pendingReady=false,m_pendingImages=false;
};
