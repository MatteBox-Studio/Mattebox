#pragma once
#include <QWidget>
#include "../controls/file_browser.h"

class QAction;
class FileModel;
class FileTable;
class FileBrowser;
class ActionButton;
class AppMenu;
class FileShellCommands;
class QMimeData;
namespace FileCreation {struct Type;}

class FilesPage final : public QWidget {
  Q_OBJECT
public:
  enum class Presentation { Browser, Items };
  explicit FilesPage(QWidget *parent = nullptr,FileModel *model = nullptr, bool localFiles = false,Presentation presentation=Presentation::Browser,
                     const FileBrowser::State *initialState=nullptr,bool preferences=false);
  FileBrowser *browser() const { return m_browser; }
  static void openDirectory(QWidget *host,const FileBrowser::State &state,std::function<void(bool)> complete={},bool distinct=false);
  static void openVerifiedDirectory(QWidget *host,const FileBrowser::State &state,QObject *lifetime,std::function<void(bool)> complete);

private:
  friend class FileShellPipelineTests;
  QAction *action(const QString &name, const QString &label,
                  const QString &icon, const std::function<void()> &handler,
                  const QKeySequence &shortcut = {});
  QWidget *buildHeader();
  QWidget *buildToolbar();
  void updateSelection(int count);
  int currentSourceRow() const;
  void showMenu(QPoint point);
  void openInNewWindow(const QString &path,bool folder);
  void createMenu();
  void createFolder();
  void showSystemMenu();
  void showPreparedMenu(QPoint,qint64 requestedAt);
  void syncSystemContext();
  bool addSystemCommands(AppMenu *,const QString &,const QStringList &,bool openWithOnly);
  void configureSystemCommand(QAction *,const QVariantMap &,const QVariantMap &context);
  void addCreationMenu(AppMenu *,const QString &directory,bool siblings);
  void createLocal(const FileCreation::Type &,const QString &directory);
  void copyLinks();
  void copySelection(bool cut);
  void clearTreePasteTarget();
  void removeSelection();
  void duplicateSelection();
  void shareSelection();
  void renameSelection();
  void showDetails();
  void downloadSelection();
  FileModel *m_model;
  FileBrowser *m_browser;
  QHash<QString, QAction *> m_actions;
  ActionButton *m_selectionButton = nullptr;
  FileShellCommands *m_shell=nullptr;
  QPointer<QObject> m_pendingShellMenu;
  QPointer<QObject> m_contextPreparation;
  QString m_treePasteTarget;
  QPointer<QMimeData> m_treePasteClipboard;
  QMetaObject::Connection m_treePasteSelection;
};
