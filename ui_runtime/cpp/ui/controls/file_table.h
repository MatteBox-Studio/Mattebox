#pragma once
#include "../models/file_model.h"
#include <QSortFilterProxyModel>
#include <QTableView>
#include <QPersistentModelIndex>
#include <QPointer>
#include <functional>

class ActionButton;
class QAction;
class QHeaderView;

class FileTable final : public QTableView {
  Q_OBJECT
public:
   enum class Presentation { Standard, CardList };
  void setPresentation(Presentation presentation);
  int cardListBottomInset() const;
  QRect rowContentRect(const QModelIndex &index,QRect cell) const;
  explicit FileTable(FileModel *model, QWidget *parent = nullptr);
  explicit FileTable(QAbstractItemModel *model, QWidget *parent = nullptr);
  ~FileTable() override;
  static QHeaderView *createHeader(QWidget *parent);
  static void watchSorting(QAbstractItemView *view);
  static void setHeaderDesignHeight(QHeaderView *header,int height);
  static void fitColumns(QHeaderView *header,int available);
  static QByteArray saveColumns(QHeaderView *header);
  static void restoreColumns(QHeaderView *header,const QByteArray &state);
  void setDirectory(const QString &id);
  void setZoom(int percent);
  void setNameFilter(const QString &query, bool regex = false);
  void setStarredOnly(bool enabled);
  bool setConstraints(int type, const QString &from, const QString &to);
  void setSuppressedChildrenRoot(const QString &root);
  QList<int> selectedSourceRows() const;
  void selectSourceRow(int row);
  void renameSelected();
  // Optional shared floating command; reserves scrollable end clearance only.
  void setAddAction(QAction *action);
  int addActionClearance() const;
  using RowCommandFactory=std::function<QWidget *(const QModelIndex &,QWidget *)>;
  void setRowCommands(int column,RowCommandFactory factory,bool preserveLabels=false);
  void scrollTo(const QModelIndex &index,ScrollHint hint=EnsureVisible) override;
signals:
  void selectionCountChanged(int count);
  void moreRequested(QPoint globalPosition);
  void shareRequested();

protected:
  void paintEvent(QPaintEvent *event) override;
  void scrollContentsBy(int dx,int dy) override;
  bool viewportEvent(QEvent *event) override;
  void resizeEvent(QResizeEvent *event) override;
  void showEvent(QShowEvent *event) override;
  void hideEvent(QHideEvent *event) override;
  void mouseMoveEvent(QMouseEvent *event) override;
  void leaveEvent(QEvent *event) override;
  void startDrag(Qt::DropActions actions) override;
  void updateGeometries() override;

private:
  QSortFilterProxyModel *m_proxy;
  void activateInlineControls(const QModelIndex &index);
  void positionInlineControls();
  void setHoveredRow(int row);
  QPersistentModelIndex m_inlineIndex;
  ActionButton *m_inlineButtons[2]={nullptr,nullptr};
  int m_inlineRow=-1;
  ActionButton *m_addButton=nullptr;
  bool m_updatingGeometries=false;
  QMetaObject::Connection m_addActionDestroyed;
  void positionAddAction();
  void positionRowCommands();
  void applyRowCommands();
  void updateCardListLastRow();
  struct RowCommands {QPersistentModelIndex index;QPointer<QWidget> widget;};
  QList<RowCommands> m_rowCommands;
  RowCommandFactory m_rowCommandFactory;
  QPointer<QAbstractItemModel> m_rowCommandSource;
  int m_rowCommandColumn=-1;
  bool m_rowCommandPending=false;
  bool m_preserveCommandLabels=false;
};
