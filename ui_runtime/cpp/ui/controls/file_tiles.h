#pragma once
#include <QListView>
#include <QImage>
#include <QPersistentModelIndex>
class TileThumbnails;

class FileTiles final : public QListView {
  Q_OBJECT
public:
  explicit FileTiles(QAbstractItemModel *model, QWidget *parent = nullptr);
  void setZoom(int percent);
  void retryThumbnailClassification();
  void setModel(QAbstractItemModel *) override;
  void setRootIndex(const QModelIndex &) override;
  void doItemsLayout() override;
  int labelHeight(const QModelIndex &) const;
  QSize cellSize(const QModelIndex &) const;
  static QSize minimumCellForWidth(int viewportWidth,int zoom);
  static int columnsForWidth(int viewportWidth,int zoom);
  QModelIndexList visibleIndexes(const QRect &area)const;
  QModelIndex lastVisibleRowIndex()const;
  QModelIndex indexAt(const QPoint &point) const override;
  QImage thumbnail(const QModelIndex &index,int physicalSide) const;
  bool backgroundPreparedForItems() const {return m_backgroundPrepared;}
protected:
  void paintEvent(QPaintEvent *) override;
  void resizeEvent(QResizeEvent *) override;
  void startDrag(Qt::DropActions actions) override;
  void hideEvent(QHideEvent *) override;
  void showEvent(QShowEvent *) override;
private:
  bool m_backgroundPrepared=false;
  bool m_thumbnailTransition=false;
  void refreshGrid();
  void synchronizeThumbnailDemand();
  void observeLabels();
  void releaseLabels();
  // Exact text-layout scalar reuse, never fonts, text or rasters: <=2 bytes per
  // current root row up to100000 rows (200KiB). Larger roots measure on demand.
  // Width-only resize keeps artwork/text width identical. Model/root/zoom/theme
  // changes invalidate; hidden views disconnect observers and release storage.
  mutable QVector<quint16> m_labelHeights;
  QList<QMetaObject::Connection> m_labelObservers;
  TileThumbnails *m_thumbnails=nullptr;
  QPersistentModelIndex m_thumbnailRoot;
  const QAbstractItemModel *m_thumbnailModel=nullptr;
  QRect m_thumbnailViewport;
  QSize m_thumbnailGrid;
  QSize m_minimumCell;
  int m_labelFontHeight=1,m_rowBody=0,m_rowGrid=0,m_rowGap=0,m_defaultCellWidth=0;
  int m_gridZoom=-1;
  int m_thumbnailCount=-1;
};
