#pragma once
#include <QObject>
#include <QPointer>
#include <QPersistentModelIndex>
#include <QPoint>
#include <functional>
class QWidget;
class QAbstractItemModel;
class QAbstractItemView;
class Surface;
class SelectableLabel;
class QMimeData;

// The same event projection admits native external URLs and internal model MIME.
class FileDrop final : public QObject {
  Q_OBJECT
public:
  using Target = std::function<QModelIndex(QPoint)>;
  FileDrop(QWidget *target, QAbstractItemModel *model, Target resolve,
           QAbstractItemView *view = nullptr,std::function<void(bool)> nativeDragState = {});
  ~FileDrop() override;
  void setModel(QAbstractItemModel *model);
  void showExternalPreview(QPoint point,const QString &destination,bool copy,bool accepted,int count);
  static Qt::DropAction completedAction(Qt::DropAction action);
  void clear();
signals:
  void completed(bool accepted);
protected:
  bool eventFilter(QObject *, QEvent *) override;
private:
  void showPreview(QPoint point, const QString &destination, bool copy, bool accepted);
  void updatePreview();
  QModelIndex resolveTarget(QPoint point) const;
  bool admitted(const QMimeData *,Qt::DropAction,const QModelIndex &,bool commit=false);
  QPointer<QWidget> m_target;
  QPointer<QAbstractItemModel> m_model;
  QPointer<QAbstractItemView> m_view;
  Target m_resolve;
  std::function<void(bool)> m_nativeDragState;
  QPointer<Surface> m_panel;
  SelectableLabel *m_label = nullptr;
  int m_count = 0;
  QPointer<QMimeData> m_mime;
  QPoint m_position;
  Qt::DropAction m_action=Qt::IgnoreAction;
  QPersistentModelIndex m_cachedTarget;
  QPointer<QMimeData> m_cachedMime;
  Qt::DropAction m_cachedAction=Qt::IgnoreAction;
  bool m_cachedValid=false,m_cachedAccepted=false;
  bool m_forwardingDrag=false;
  bool m_watchingDrag=false;
  QMetaObject::Connection m_mimeDestroyed;
};
