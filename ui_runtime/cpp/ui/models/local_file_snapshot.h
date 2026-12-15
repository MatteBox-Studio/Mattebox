#pragma once
#include <QAbstractItemModel>
#include <QPointer>
#include <QSet>
#include <QDateTime>
#include <QVariantMap>
#include <array>
#include <memory>
#include "runtime/folder_tab_cache.h"
class LocalFiles;
class FileTree;

// One GUI-thread producer reads only loaded metadata in bounded batches. The
// owner cancels by destroying it; LocalFiles keeps the source directories alive
// through the capture lease until destruction.
class LocalFileSnapshotCapture final:public QObject {
public:
  static LocalFileSnapshotCapture *create(LocalFiles *,const QString &,const QSet<QString> &,QObject *owner,const char **reason=nullptr);
  ~LocalFileSnapshotCapture()override;
  FolderTabCache::ChunkResult next(QByteArray *chunk);
  bool uses(const LocalFiles *)const;
  bool invalidated()const;
  LocalFiles *source()const;
  bool restart();
private:
  struct State;
  explicit LocalFileSnapshotCapture(QObject *owner);
  std::unique_ptr<State> m_capture;
};

// Only plain row metadata survives page retirement, never watchers or widgets.
struct LocalFileRows {
  struct Row {
    int parent=-1;QVector<int> children;
    QString path,parentPath,editName;std::array<QString,4> display;
    QDateTime modified;qint64 bytes=0;bool folder=false,hasChildren=false,visible=true,childrenComplete=false,provisional=false;
    qint64 volumeTotal=0,volumeAvailable=0;
    std::array<Qt::ItemFlags,4> flags;
  };
  QString directory;
  bool startupPreview=false; // Bounded persisted screen, always revalidated after display.
  bool partialStartupPreview=false; // Visible-row preview; child listings may omit off-screen rows.
  bool completeStartupDirectory=false; // All direct rows were present at capture.
  QHash<QString,QVariantMap> startupMetadata; // Populated only by the bounded persisted-screen codec.
  QVector<Row> rows;
  QVector<int> roots;
  QHash<QString,int> paths;
  std::array<QMap<int,QVariant>,4> headers;
};
class LocalFileSnapshot final : public QAbstractItemModel {
public:
  using Rows=std::shared_ptr<const LocalFileRows>;
  static Rows fromMetadata(LocalFiles *,const QString &,const QVariantList &);
  static Rows capture(LocalFiles *,const QString &,const QSet<QString> &,qint64 budget=-1);
  static qint64 captureTextBytes(const LocalFileRows::Row &);
  static constexpr qint64 captureCost(qint64 rowCount,qint64 rawBytes){return sizeof(LocalFileRows)+rawBytes*8+rowCount*1024;}
  static Rows rebaseRows(const Rows &,const QString &before,const QString &after);
  // A tab presentation is publishable only when every persisted disclosure
  // owns a complete child group in the same authenticated snapshot.
  static bool completeForPresentation(const Rows &,const QString &directory,const QSet<QString> &expanded,const QString &scrollIdentity={});
  LocalFileSnapshot(Rows,LocalFiles *,QObject *parent);
  void bindNative(LocalFiles *source);
  void replaceRows(Rows rows);
  void replaceRenamedRows(Rows rows,const QString &before,const QString &after);
  void bindDisclosureGuard(FileTree *tree);
  Rows rows()const{return m_rows;}
  QModelIndex index(int,int,const QModelIndex &parent={}) const override;
  QModelIndex parent(const QModelIndex &) const override;
  int rowCount(const QModelIndex &parent={}) const override;
  int columnCount(const QModelIndex & = {}) const override {return 4;}
  bool hasChildren(const QModelIndex &parent={}) const override;
  QVariant data(const QModelIndex &,int role=Qt::DisplayRole) const override;
  QVariant headerData(int,Qt::Orientation,int role=Qt::DisplayRole) const override;
  Qt::ItemFlags flags(const QModelIndex &) const override;
  bool setData(const QModelIndex &,const QVariant &,int) override;
  QStringList mimeTypes() const override;
  QMimeData *mimeData(const QModelIndexList &) const override;
  bool canDropMimeData(const QMimeData *,Qt::DropAction,int,int,const QModelIndex &) const override;
  bool dropMimeData(const QMimeData *,Qt::DropAction,int,int,const QModelIndex &) override;
  Qt::DropActions supportedDropActions() const override {return Qt::MoveAction|Qt::CopyAction;}
  QModelIndex indexForPath(const QString &,int column=0) const;
  quint64 mediaRevision()const{return 1;}
  void clearStagedMedia();
  bool stageMedia(const QModelIndex &,int flags,quint64 revision);
  bool commitStagedMedia(quint64 revision);
  QByteArray committedMedia()const{return m_media;}
private:
  bool updateStableRows(const Rows &rows,const QString &before,const QString &after);
  int number(const QModelIndex &) const;
  QModelIndex native(const QModelIndex &) const;
  Rows m_rows;
  quintptr m_indexBase=0;
  Rows m_pendingRows;
  QPointer<FileTree> m_disclosureGuard;
  QMetaObject::Connection m_disclosureFinished,m_disclosureDestroyed;
  QPointer<LocalFiles> m_native;
  QByteArray m_media,m_stagedMedia;
};

// The cache worker feeds authenticated blocks here and publishes the result
// only after both this parser and the encrypted stream finish successfully.
class LocalFileSnapshotChunkDecoder final {
public:
  explicit LocalFileSnapshotChunkDecoder(const QString &directory);
  ~LocalFileSnapshotChunkDecoder();
  bool append(const QByteArray &chunk);
  LocalFileSnapshot::Rows finish();
private:
  struct State;
  std::unique_ptr<State> m_decoder;
};
