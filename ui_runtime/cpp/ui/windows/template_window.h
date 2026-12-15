#pragma once
#include "../../windowing/frameless_window.h"
#include "../controls/side_navigation.h"
#include "../controls/file_browser.h"
#include <memory>
#include <functional>
namespace Ui {
class TemplateWindow;
}
class SideNavigation;
class StarfieldWidget;
class QScrollArea;
class QLayout;
class FileModel;
class FileReveal;
class WindowFolderTabs;
namespace UpdateProtocol {class UpdateController;}

class TemplateWindow final : public FramelessWindow {
public:
  enum class FilesSource { Local, Samples };
  // An injected file-reveal service transfers ownership to this window.
  explicit TemplateWindow(QWidget *parent = nullptr,FileReveal *fileReveal=nullptr,UpdateProtocol::UpdateController *updates=nullptr, FilesSource source = FilesSource::Local);
  ~TemplateWindow() override;
  void showPage(int page);
  void setFilesSource(FilesSource source);
  void restoreNavigation();
  void openExternalLocation(const QString &directory,const QStringList &selection={});
  void setPresentationActive(bool active);
  void preparePresentation();
  void prepareExit(std::function<void()> done);
  void cancelExitPreparation();
  void showSavedState();
  void whenPresentationPrepared(std::function<void()> ready);
  int currentPage() const { return m_page; }
protected:
  bool event(QEvent *) override;

private:
  std::unique_ptr<Ui::TemplateWindow> m_ui;
  SideNavigation *m_navigation=nullptr;
  UpdateProtocol::UpdateController *m_updates=nullptr;
  QScrollArea *m_viewport=nullptr;
  QList<QPointer<QLayout>> m_pageEdgeLayouts;
  WindowFolderTabs *m_folderTabs=nullptr;
  FileModel *m_files=nullptr;
  FileModel *m_itemsFiles=nullptr;
  int m_page=-1;
  int m_libraryCategory=0;
  QPoint m_pageScroll[SideNavigation::PageCount];
  FileBrowser::State m_fileState;
  FileBrowser::State m_itemsState;
  bool m_hasFileState = false;
  bool m_hasItemsState = false;
  FilesSource m_filesSource;
  bool m_restoreScroll=false;
  bool m_presented=false;
  QPointer<QObject> m_pendingPresentation;
  bool m_rememberPage=false,m_presentationSuspended=false;
  QPointer<StarfieldWidget> m_itemsStars;
  QPointer<QWidget> m_itemsLogin;
  QList<QPointer<QWidget>> m_itemsOpaqueWidgets;
  bool m_enteringItems=false;
  void releasePage();
  void navigateToPage(int page);
};
