#pragma once
#include <QTreeView>

class FileTree final : public QTreeView {
  Q_OBJECT
public:
  explicit FileTree(QAbstractItemModel *model, QWidget *parent = nullptr);
  void setZoom(int percent);
  void collapseAllItems();
  void restoreItemExpanded(const QModelIndex &index,bool expanded);
  void restoreCollapsedState();
  void completeUserExpansion(const QModelIndex &index);
  bool expansionTransactionActive()const{return m_expansionTransaction;}
  int disclosureAnimationDuration()const;
  bool disclosureAnimationRunning()const;
  bool paintDisclosureAnimation(QPainter *,const QRect &) const;
  bool paintingDisclosureSnapshot(const QPainter *) const;
  void paintProjectedBranches(QPainter *painter,const QRect &rect,const QModelIndex &index) const { drawBranches(painter,rect,index); }
signals:
  void allItemsCollapsed();
  void disclosureAnimationStarted();
  void disclosureAnimationFinished();
protected:
  void paintEvent(QPaintEvent *) override;
  void drawBranches(QPainter *, const QRect &, const QModelIndex &) const override;
  void resizeEvent(QResizeEvent *) override;
  void startDrag(Qt::DropActions actions) override;
  void mouseMoveEvent(QMouseEvent *) override;
  void mousePressEvent(QMouseEvent *) override;
  void leaveEvent(QEvent *) override;
private:
  bool m_expansionTransaction=false;
  void restoreUserAnimation();
  void setHovered(const QModelIndex &index);
};
