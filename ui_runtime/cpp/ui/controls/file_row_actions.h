#pragma once
#include <QObject>
#include <QPersistentModelIndex>
#include <QPointer>
#include <functional>
class QAbstractItemView;
class QWidget;
class FileDocumentPreview;
class QTimer;
class QVariantAnimation;

// One viewport owner, with commands and model bindings only while presented.
class FileRowActions final:public QObject {
public:
  using Open=std::function<void(const QString &,bool)>;
  using Extract=std::function<void(const QString &)>;
  FileRowActions(QAbstractItemView *,Open,Extract,FileDocumentPreview *preview=nullptr);
  ~FileRowActions()override;
  void setOpenOnHover(bool enabled);
protected:
  bool eventFilter(QObject *,QEvent *)override;
private:
  void present(const QModelIndex &);
  void position();
  void clear();
  void watchPointer();
  void revealOpenCommand();
  QAbstractItemView *m_view;
  QPointer<QWidget> m_viewport;
  QPointer<QWidget> m_panel;
  QPersistentModelIndex m_index;
  QList<QMetaObject::Connection> m_bindings;
  QList<QMetaObject::Connection> m_pointerBindings;
  Open m_open;
  Extract m_extract;
  QPointer<FileDocumentPreview> m_preview;
  QTimer *m_openDelay=nullptr;
  QPointer<QVariantAnimation> m_openFade;
  int m_openSlot=-1;
};
