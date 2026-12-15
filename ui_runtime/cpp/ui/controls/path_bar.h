#pragma once
#include <QWidget>
#include <QPersistentModelIndex>
#include <QPointer>
class QAbstractItemModel;
class QHBoxLayout;
class QScrollArea;
class TextInput;
class ActionButton;
class QAction;
class AppMenu;

// Identity-bound navigation and drop destinations; no cloud/provider decisions.
class PathBar final : public QWidget {
  Q_OBJECT
public:
  explicit PathBar(QWidget *parent = nullptr);
  void setPath(QAbstractItemModel *model, const QModelIndexList &ancestors, const QString &rootLabel);
  void setEditing(bool editing);
  void setAddressBookmarksEnabled(bool enabled);
  void setAddress(const QString &address);
  void settleLayout();
  TextInput *editor() const {return m_editor;}
  QSize sizeHint() const override;
  QSize minimumSizeHint() const override;
signals:
  void navigateRequested(const QString &id);
  void transferFinished(bool accepted);
  void addressSubmitted(const QString &address);
  void openInNewWindowRequested(const QString &address,bool folder);
  void openInNewTabRequested(const QString &address);
  void openInSystemFileManagerRequested(const QString &address);
protected:
  bool event(QEvent *) override;
  bool eventFilter(QObject *,QEvent *) override;
  void resizeEvent(QResizeEvent *) override;
  void showEvent(QShowEvent *) override;
private:
  QHBoxLayout *m_layout;
  QPointer<QAbstractItemModel> m_model;
  QMetaObject::Connection m_labelBinding;
  QHash<QObject *, QPersistentModelIndex> m_targets;
  QPointer<QObject> m_middlePress;
  QStringList m_ids, m_labels;
  QScrollArea *m_scroll;
  TextInput *m_editor;
  QWidget *m_editSpace;
  QString m_address;
  bool m_revealTail=false;
  bool m_addressBookmarksEnabled=true;
  QPointer<QAction> m_addressAction;
  QPointer<ActionButton> m_addressMore;
  QPointer<AppMenu> m_addressMenu;
  QPointer<AppMenu> m_segmentMenu;
  void syncAddressAccessory();
  void showAddressBookmarks();
  void appendBookmarkCommands(AppMenu *menu,const QString &path,const QString &name);
  void refreshLabels();
};
