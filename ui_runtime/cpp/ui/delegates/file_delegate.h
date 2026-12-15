#pragma once
#include <QStyledItemDelegate>
#include <QPointer>
#include <QList>
#include <QPersistentModelIndex>
#include "../controls/file_drag_source.h"
class QAbstractItemView;
class QTreeView;
class SystemFileIcons;
class QAbstractItemModel;

class FileDelegate final : public QStyledItemDelegate {
public:
  // Opt-in cell metadata; ordinary file rename behavior is unchanged.
  enum EditorRole { EditorOptionsRole=Qt::UserRole+70, EditorMaxLengthRole, EditorPlaceholderRole, EditorLiveCommitRole };
  static constexpr int StatusColorRole=Qt::UserRole+90;
  static constexpr int StatusStateRole=Qt::UserRole+91;
  static constexpr int TileMinimumZoom=60,TileMaximumZoom=400;
  struct TileMetrics { QSize item,grid; int artwork,padding,gap,check,fontHeight; QFont font; };
  class TilePaintScope {
  public:
    TilePaintScope(const QAbstractItemView *view,int zoom);
    ~TilePaintScope();
    TilePaintScope(const TilePaintScope &)=delete;
    TilePaintScope &operator=(const TilePaintScope &)=delete;
  private:
    friend class FileDelegate;
    static thread_local const TilePaintScope *s_active;
    const QAbstractItemView *m_view;
    const int m_zoom;
    const TileMetrics m_metrics;
    const TilePaintScope *m_previous;
    mutable qint64 m_setupNs=0,m_artworkNs=0,m_artworkLookupNs=0,m_textNs=0,m_finishNs=0;
  };
  static int rowArtworkInset(const QModelIndex &,int zoom=100);
  static TileMetrics tileMetrics(int zoom);
  static QSize tileCellSize(const QString &name,int zoom);
  static int tileLabelHeight(const QString &name,int zoom);
  static QSize tileCellSizeForHeight(int textHeight,int zoom);
  static QString displayName(const QAbstractItemView *view,const QModelIndex &index);
  explicit FileDelegate(QObject *parent=nullptr);
  // Reconcile the bounded visible demand after a retained projection has
  // settled, without waiting for its first paint event.
  void prepareVisibleArtwork();
  quint64 visibleArtworkScanCount()const{return m_visibleArtworkScanCount;}
  static QRect inlineActionRect(const QRect &cell,int action,int zoom=100);
  static QRect tileContentRect(const QRect &cell);
  static QRect itemContentRect(const QAbstractItemView *view,const QModelIndex &index);
  static QRect nameTextRect(const QAbstractItemView *view,const QModelIndex &index);
  struct NameSlots {QRect text,open,extract,expand,star;};
  static NameSlots nameSlots(const QAbstractItemView *,const QModelIndex &);
  static QFont rowFont(int zoom=100);
  static QString volumeCaption(qint64 available,qint64 total);
  static int volumeCaptionWidth(int zoom=100);
  static void paintVolume(QPainter &p,const QRect &text,qint64 available,qint64 total,int zoom,bool emphasized);
  static bool isHovered(const QAbstractItemView *,const QModelIndex &,bool nativeHovered=false);
  static bool contentHit(const QAbstractItemView *view,QPoint point);
  static QRect selectionIndicatorRect(const QAbstractItemView *view,const QModelIndex &index);
  static QRect disclosureRect(const QTreeView *view,const QRect &branch);
  static QRect disclosureRect(const QTreeView *view,const QModelIndex &index);
  static void paintSelection(QPainter &,const QAbstractItemView *,const QModelIndex &,bool selected,bool hovered);
  static void paintSelection(QPainter &,const QRect &,bool selected,bool hovered);
  QWidget *createEditor(QWidget *, const QStyleOptionViewItem &, const QModelIndex &) const override;
  void setEditorData(QWidget *,const QModelIndex &) const override;
  void setModelData(QWidget *,QAbstractItemModel *,const QModelIndex &) const override;
  void updateEditorGeometry(QWidget *,const QStyleOptionViewItem &,const QModelIndex &) const override;
  bool editorEvent(QEvent *,QAbstractItemModel *,const QStyleOptionViewItem &,const QModelIndex &) override;
  static void startDrag(QAbstractItemView *view, Qt::DropActions actions);
  static QPixmap dragPreview(QAbstractItemView *view);
  static QPixmap dragPreview(const QStringList &labels,const QList<bool> &folders);
  static QSize dragPreviewSize(int count);
  void paint(QPainter *p, const QStyleOptionViewItem &option,
             const QModelIndex &index) const override;
  QSize sizeHint(const QStyleOptionViewItem &option,
                 const QModelIndex &index) const override;
protected:
  bool eventFilter(QObject *,QEvent *) override;
private:
  void scheduleVisibleArtwork();
  void updateVisibleArtwork(bool prepareHidden=false);
  void watchArtworkModel();
  bool m_visibleArtworkQueued=false;
  bool m_preparingHiddenArtwork=false;
  quint64 m_visibleArtworkScanCount=0;
  QPointer<SystemFileIcons> m_iconOwner;
  QPointer<QAbstractItemModel> m_artworkModel;
  QPersistentModelIndex m_artworkRoot;
  int m_artworkZoom=-1;
  qreal m_artworkDpr=0;
  QList<QMetaObject::Connection> m_artworkModelConnections;
  static TileMetrics tileMetricsForView(const QAbstractItemView *,int zoom);
  mutable QPointer<QWidget> m_cellEditor;
  mutable QPersistentModelIndex m_cellEditorIndex;
};
