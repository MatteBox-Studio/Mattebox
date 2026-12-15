#include <QGraphicsOpacityEffect>
#include <QPainter>
#include "runtime/mapped_raster.h"
#include "../controls/starfield_login.h"
#include "../controls/starfield_widget.h"
#include "template_window.h"
#include "../pages/page_edge_layout.h"
#include "window_folder_tabs.h"
#include "application_window_policy.h"
#include "generated_application_info.h"
#include "../pages/files_page.h"
#include "../pages/archive_files_page.h"
#include "../pages/layout_settings_page.h"
#include "../pages/about_page.h"
#include "../pages/console_page.h"
#include "../pages/component_library_page.h"
#include "../controls/side_navigation.h"
#include "../controls/navigation_splitter.h"
#include "../controls/surface.h"
#include "../controls/file_table.h"
#include "../controls/file_viewport_fade.h"
#include "../models/file_model.h"
#include "runtime/file_operations.h"
#include "runtime/update/update_presentation.h"
#include "runtime/file_locations.h"
#include "../controls/app_toast.h"
#include "../theme/theme.h"
#include "../theme/icons.h"
#include "../../windowing/title_bar.h"
#include "ui_template_window.h"
#include <QScrollArea>
#include <QScrollBar>
#include <QHeaderView>
#include <QEvent>
#include <QSplitter>
#include "../controls/title_menu_bar.h"
#include "../controls/action_button.h"
#include "../controls/color_palette_popup.h"
#include "../controls/title_status.h"
#include "../controls/app_menu.h"
#include "../theme/theme_appearance.h"
#include "../../runtime/log_export.h"
#include "../../runtime/file_reveal.h"
#include "../../runtime/runtime_paths.h"
#include "../../runtime/desktop_shortcut_service.h"
#include "../../runtime/file_image_cache_store.h"
#include "../../runtime/file_thumbnail_cache.h"
#include "../controls/app_toast.h"
#include "../controls/app_dialog.h"
#include "../controls/check_box.h"
#include "../controls/selectable_label.h"
#include "child_window_host.h"
#include "../../runtime/performance_policy.h"
#include "../../runtime/update/update_controller.h"
#include <QCoreApplication>
#include <QStandardPaths>
#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QFileDialog>
#include <QDesktopServices>
#include <QThreadPool>
#include <QVBoxLayout>
#include <QPointer>
#include <QElapsedTimer>

namespace {
// The demo destination stays visually fixed during its short crossfade. Keep
// the effect's own mapped source raster so a starfield update cannot recapture it.
class PageRevealEffect final : public QGraphicsOpacityEffect {
public:
  explicit PageRevealEffect(QWidget *page)
      :QGraphicsOpacityEffect(page),m_page(page),m_frame(capture(page)),
       m_size(page->size()),m_palette(page->palette().cacheKey()),m_dpr(page->devicePixelRatioF()){}
protected:
  void draw(QPainter *painter) override {
    if(opacity()<=0)return;
    const auto transform=painter->worldTransform();
    const auto palette=m_page->palette().cacheKey();
    const qreal dpr=painter->device()->devicePixelRatioF();
    if(m_frame.isNull()||m_size!=m_page->size()||(m_deviceCoordinates&&m_transform!=transform)||
       m_palette!=palette||m_dpr!=dpr){
      m_frame=capture(m_page);m_offset={};m_deviceCoordinates=false;
      m_size=m_page->size();m_transform=transform;m_palette=palette;m_dpr=dpr;
    }
    painter->save();
    if(m_deviceCoordinates)painter->setWorldTransform(QTransform());
    const qreal remaining=1.-opacity();
    const qreal scale=1.-.14*remaining;
    const QPointF center=QPointF(m_offset)+QRectF(QPointF(),m_frame.deviceIndependentSize()).center();
    painter->setRenderHint(QPainter::SmoothPixmapTransform);
    painter->translate(center);painter->scale(scale,scale);painter->translate(-center);
    painter->setOpacity(painter->opacity()*opacity());
    painter->drawImage(m_offset,m_frame);painter->restore();
  }
private:
  static QImage capture(QWidget *page){
    const qreal dpr=page->devicePixelRatioF();
    const QSize pixels=qCeil(page->width()*dpr)>0&&qCeil(page->height()*dpr)>0?
        QSize(qCeil(page->width()*dpr),qCeil(page->height()*dpr)):QSize();
    auto image=MappedRaster::allocate(pixels,QImage::Format_ARGB32_Premultiplied,64ll*1024*1024,MappedRaster::Domain::PageReveal);
    if(image.isNull())image=QImage(pixels,QImage::Format_ARGB32_Premultiplied);
    if(image.isNull())return {};
    image.setDevicePixelRatio(dpr);image.fill(Qt::transparent);
    QPainter painter(&image);page->render(&painter);return image;
  }
  QWidget *m_page;
  QImage m_frame;
  QPoint m_offset;
  QSize m_size;
  QTransform m_transform;
  qint64 m_palette=0;
  qreal m_dpr=0.;
  bool m_deviceCoordinates=false;
};
}

TemplateWindow::TemplateWindow(QWidget *parent,FileReveal *fileReveal,UpdateProtocol::UpdateController *updates, FilesSource source)
    : FramelessWindow(parent), m_ui(std::make_unique<Ui::TemplateWindow>()), m_filesSource(source) {
  auto *shell = new QWidget;
  m_ui->setupUi(shell);
  setWindowTitle(QString::fromLatin1(ApplicationInfo::product));
  if(auto *caption=titleBar()->findChild<QLabel *>("captionTitle"))caption->hide();
  shell->setMinimumSize(0,0);
  m_navigation=new SideNavigation(shell);m_navigation->setCollapsed(true);
  m_updates=updates?updates:UpdateProtocol::UpdateController::instance();
  if(m_updates){
    connect(m_updates,&UpdateProtocol::UpdateController::changed,m_navigation,[this]{m_navigation->setUpdateSnapshot(m_updates->snapshot());});
    m_navigation->setUpdateSnapshot(m_updates->snapshot());
  }
  connect(FileOperations::instance(),&FileOperations::renamed,this,[this](const QString &before,const QString &after){
    if(m_hasFileState&&m_filesSource==FilesSource::Local)m_fileState.rebasePaths(before,after);
  });
  setMinimumSize(640+shadowInset()*2,278+shadowInset()*2);
  setInitialSize(QSize(989,
      Theme::dp(shell->height())+titleBar()->height()+shadowInset()*2));
  m_viewport=new QScrollArea(shell);m_viewport->setObjectName("pageViewport");
  m_viewport->setFrameShape(QFrame::NoFrame);m_viewport->setWidgetResizable(true);
  m_viewport->viewport()->setAutoFillBackground(false);
  auto *splitter = new NavigationSplitter(m_navigation,m_viewport,shell);
  auto *toggleNavigation=new QAction(this);toggleNavigation->setObjectName("toggleSideNavigation");
  titleBar()->addLeadingCommandButton(toggleNavigation);
  connect(toggleNavigation,&QAction::triggered,splitter,&NavigationSplitter::toggleNavigationVisible);
  const auto navigationState=[splitter,toggleNavigation]{
    const bool visible=splitter->navigationVisible();toggleNavigation->setIcon(Icons::glyph(visible?"chevron-left":"chevron-right"));
    toggleNavigation->setToolTip(QString::fromUtf16(visible?u"\u9690\u85cf\u4fa7\u680f":u"\u663e\u793a\u4fa7\u680f"));
  };
  connect(splitter,&NavigationSplitter::navigationVisibilityChanged,this,navigationState);
  connect(splitter,&NavigationSplitter::navigationEdgeChanged,this,[this]{for(const auto &layout:m_pageEdgeLayouts)if(layout)PageEdgeLayout::refresh(layout);});
  connect(Theme::notifier(),&Theme::Notifier::scaleChanged,this,navigationState);
  navigationState();
  m_ui->pageLayout->addWidget(splitter,1);
  if (source == FilesSource::Samples) m_files=new FileModel(this);
  connect(m_navigation,&SideNavigation::pageRequested,this,&TemplateWindow::navigateToPage);
  setContent(shell);showPage(0);
  connect(this,&FramelessWindow::presentationAboutToSuspend,this,[this]{
    if(auto *browser=findChild<FileBrowser *>())browser->checkpointPresentation();
  });
  connect(FileOperations::instance(),&FileOperations::finished,this,[this](quint64 id,bool ok,const QString &message) {
    if(m_filesSource==FilesSource::Local&&!FileOperations::instance()->hasFeedbackOwner(id))AppToast::show(this,message,ok?AppToast::Level::Success:AppToast::Level::Error);
  });
  auto *appearance=ThemeAppearance::instance();
  auto *palette=new ColorPalettePopup(this);
  titleBar()->paletteButton->setVisible(appearance->colorButtonVisible());
  connect(appearance,&ThemeAppearance::colorButtonVisibilityChanged,titleBar()->paletteButton,&QWidget::setVisible);
  connect(titleBar()->paletteButton,&QAbstractButton::clicked,palette,[this,palette]{palette->toggleNear(titleBar()->paletteButton);});
  titleBar()->paletteButton->setContextMenuPolicy(Qt::CustomContextMenu);
  connect(titleBar()->paletteButton,&QWidget::customContextMenuRequested,this,[this,appearance](QPoint position){
    AppMenu menu(titleBar());menu.addAction(QString::fromUtf16(u"\u9690\u85cf\u8c03\u8272\u6309\u94ae"),appearance,[appearance]{appearance->setColorButtonVisible(false);});
    menu.exec(titleBar()->paletteButton->mapToGlobal(position));
  });
  titleBar()->addStatusWidget(new TitleStatus(titleBar()));
  auto *menus=new TitleMenuBar(titleBar());titleBar()->addCommandWidget(menus);
  connect(menus,&TitleMenuBar::commandAdded,titleBar(),&TitleBar::commandWidgetAdded);
  const auto action=[this](const char *id,const char16_t *label){
    auto *item=new QAction(QString::fromUtf16(label),this);item->setObjectName(id);return item;
  };
  auto *notes=action("showReleaseNotes",u"\u66f4\u65b0\u65e5\u5fd7");
  auto *exportLogs=action("exportRuntimeLogs",u"\u5bfc\u51fa\u65e5\u5fd7");
  auto *exportOffline=action("exportOfflinePackage",u"\u5bfc\u51fa\u79bb\u7ebf\u5305");
  auto *importOffline=action("importOfflinePackage",u"\u5bfc\u5165\u79bb\u7ebf\u5305");
  auto *preferences=action("showPreferences",u"\u9996\u9009\u9879");
  auto *desktopShortcut=action("createDesktopShortcut",u"\u521b\u5efa\u684c\u9762\u56fe\u6807");
  auto *clearCaches=action("clearTemporaryCaches",u"\u6e05\u7406\u4e34\u65f6\u7f13\u5b58");
  auto *childSettings=action("openSettingsWindow",u"\u6253\u5f00\u72ec\u7acb\u5b50\u7a97\u53e3");
  auto *offlineSeparator=action("offlinePackageSeparator",u"");
  offlineSeparator->setSeparator(true);
  menus->addMenu("update",QString::fromUtf16(u"\u66f4\u65b0"),{notes,exportLogs,offlineSeparator,exportOffline,importOffline});
  menus->addMenu("settings",QString::fromUtf16(u"\u8bbe\u7f6e"),{preferences,childSettings,desktopShortcut,clearCaches});
  connect(childSettings,&QAction::triggered,this,[this]{
    ChildWindowHost::forOwner(this)->open("settings",QString::fromUtf16(u"\u8bbe\u7f6e"),[]{return new LayoutSettingsPage;});
  });
  PerformancePolicy::instance()->attachWindow(this);
  connect(desktopShortcut,&QAction::triggered,this,[shell]{
    const auto result=createApplicationDesktopShortcut(RuntimePaths::launchTarget(QCoreApplication::applicationFilePath()));
    AppToast::show(shell,result.value("message").toString());
  });
  connect(clearCaches,&QAction::triggered,this,[this]{
    auto *body=new QWidget;auto *layout=new QVBoxLayout(body);layout->setContentsMargins(0,0,0,0);layout->setSpacing(Theme::dp(8));
    auto *path=new SelectableLabel(QFileInfo(RuntimePaths::imageCacheDirectory()).absoluteDir().absolutePath(),body);path->setObjectName("temporaryCachePath");path->setWordWrap(true);layout->addWidget(path);
    auto *images=new CheckBox(QString::fromUtf16(u"\u7f29\u7565\u56fe\u7f13\u5b58\uff08\u6b63\u5728\u7edf\u8ba1\u2026\uff09"),body);
    auto *icons=new CheckBox(QString::fromUtf16(u"\u56fe\u6807\u7f13\u5b58\uff08\u6b63\u5728\u7edf\u8ba1\u2026\uff09"),body);
    images->setObjectName("clearThumbnailCache");icons->setObjectName("clearIconCache");images->setChecked(true);icons->setChecked(true);
    auto *options=AppDialog::optionGroup();options->addWidget(images);options->addWidget(icons);layout->addLayout(options);
    const QPointer<CheckBox> imageGuard(images),iconGuard(icons);
    QThreadPool::globalInstance()->start([imageGuard,iconGuard]{
      const auto imageBytes=FileImageCacheStore::bytes(FileImageCacheStore::Domain::Images),iconBytes=FileImageCacheStore::bytes(FileImageCacheStore::Domain::Icons);
      QMetaObject::invokeMethod(qApp,[imageGuard,iconGuard,imageBytes,iconBytes]{
        const auto size=[](qint64 bytes){return bytes<0?QString::fromUtf16(u"\u7edf\u8ba1\u5931\u8d25"):FileModel::formatSize(bytes);};
        if(imageGuard)imageGuard->setText(QString::fromUtf16(u"\u7f29\u7565\u56fe\u7f13\u5b58")+" ("+size(imageBytes)+')');
        if(iconGuard)iconGuard->setText(QString::fromUtf16(u"\u56fe\u6807\u7f13\u5b58")+" ("+size(iconBytes)+')');
      },Qt::QueuedConnection);
    });
    AppDialog::content(this,QString::fromUtf16(u"\u6e05\u7406\u4e34\u65f6\u7f13\u5b58"),body,[host=QPointer<TemplateWindow>(this),images,icons]{
      const bool clearImages=images->isChecked(),clearIcons=icons->isChecked();if(!clearImages&&!clearIcons)return;
      if(clearImages)FileThumbnailCache::clearMemory();
      QThreadPool::globalInstance()->start([host,clearImages,clearIcons]{
        bool ok=true;if(clearImages)ok=FileImageCacheStore::clear(FileImageCacheStore::Domain::Images)&&ok;
        if(clearIcons)ok=FileImageCacheStore::clear(FileImageCacheStore::Domain::Icons)&&ok;
        QMetaObject::invokeMethod(qApp,[host,ok]{if(host)AppToast::show(host,QString::fromUtf16(ok?u"\u4e34\u65f6\u7f13\u5b58\u5df2\u6e05\u7406":u"\u90e8\u5206\u4e34\u65f6\u7f13\u5b58\u6e05\u7406\u5931\u8d25"),ok?AppToast::Level::Success:AppToast::Level::Error);},Qt::QueuedConnection);
      });
    });
  });
  connect(menus,&TitleMenuBar::windowMoveRequested,this,&FramelessWindow::beginTitleCommandMove);
  connect(menus,&TitleMenuBar::popupActiveChanged,titleBar(),&TitleBar::setAuxiliaryHold);
  connect(notes,&QAction::triggered,this,[this]{navigateToPage(SideNavigation::AboutPage);});
  connect(preferences,&QAction::triggered,this,[this]{navigateToPage(SideNavigation::LayoutPage);});
  auto *exporter=new LogExport(this);
  auto *revealer=fileReveal?fileReveal:new FileReveal(this,[this](const QString &path){
    openExternalLocation(QFileInfo(path).absolutePath(),{path});
    return true;
  });
  revealer->setParent(this);
  connect(revealer,&FileReveal::completed,this,[shell](const QString &,bool selected,bool opened){
    if(!selected)AppToast::show(shell,QString::fromUtf16(opened?
        u"\u6587\u4ef6\u5df2\u5bfc\u51fa\uff0c\u5df2\u6253\u5f00\u76ee\u5f55\uff1b\u5f53\u524d\u6587\u4ef6\u7ba1\u7406\u5668\u4e0d\u652f\u6301\u81ea\u52a8\u9009\u4e2d":
        u"\u6587\u4ef6\u5df2\u5bfc\u51fa\uff0c\u81ea\u52a8\u5b9a\u4f4d\u5931\u8d25"));
  });
  if(m_updates){
    using State=UpdateProtocol::UpdateSnapshot::State;
    const auto refreshOfflineActions=[this,exportOffline,importOffline]{
      const auto snapshot=m_updates->snapshot();
      const bool canSelect=!snapshot.busy||(snapshot.state==State::Checking&&!snapshot.manualCheckActive);
      exportOffline->setEnabled(canSelect);
      importOffline->setEnabled(canSelect&&snapshot.state!=State::Preparing);
    };
    connect(m_updates,&UpdateProtocol::UpdateController::changed,this,refreshOfflineActions);
    refreshOfflineActions();
    connect(exportOffline,&QAction::triggered,this,[this,revealer]{
      ArchiveFilesPage::exportOffline(this,m_updates->productName(),[revealer](const QString &path){
        revealer->reveal(path);
      });
    });
    connect(importOffline,&QAction::triggered,this,[this]{
      AppDialog::fileImport(this,QString::fromUtf16(u"\u5bfc\u5165\u79bb\u7ebf\u5305"),
          QString::fromUtf16(u"\u5c06\u79bb\u7ebf\u5305\u62d6\u5230\u6b64\u5904\uff0c\u6216\u70b9\u51fb\u9009\u62e9\u6587\u4ef6"),{"crfoffline","7z"},[this](const QString &path){
      if(QFileInfo(path).suffix().compare("7z",Qt::CaseInsensitive)==0){
        AppDialog::confirm(this,QString::fromUtf16(u"\u5bfc\u5165\u79bb\u7ebf\u5305"),
          QString::fromUtf16(u"\u6821\u9a8c\u79bb\u7ebf\u5305\u540e\uff0c\u91cd\u542f\u5e76\u66f4\u65b0\u5f53\u524d\u5b89\u88c5\uff1f"),[this,path]{
            if(m_updates->applyPortableOffline(path))navigateToPage(SideNavigation::AboutPage);
            else
              AppToast::show(this,QString::fromUtf16(u"\u5f53\u524d\u65e0\u6cd5\u5e94\u7528\u79bb\u7ebf\u66f4\u65b0"),AppToast::Level::Error);
          });
      }else if(m_updates->importOffline(path))navigateToPage(SideNavigation::AboutPage);
      else AppToast::show(this,QString::fromUtf16(u"\u5f53\u524d\u65e0\u6cd5\u5bfc\u5165\u7b7e\u540d\u66f4\u65b0\u5305"),AppToast::Level::Error);
      });
    });
    connect(m_updates,&UpdateProtocol::UpdateController::offlineExportFinished,this,
            [this,revealer](const QString &path,const QString &error){
      if(error.isEmpty())revealer->reveal(path);
      else AppDialog::message(this,QString::fromUtf16(u"\u79bb\u7ebf\u5305\u5bfc\u51fa\u5931\u8d25"),UpdateProtocol::updateErrorMessage(error));
    });
  }else{
    exportOffline->setEnabled(false);
    importOffline->setEnabled(false);
  }
  connect(exportLogs,&QAction::triggered,this,[this,exporter,exportLogs]{
    if(exporter->startAutomatic(RuntimePaths::applicationRoot(),{RuntimePaths::logDirectory()}))
      exportLogs->setEnabled(false);
  });
  connect(exporter,&LogExport::finished,this,[this,exportLogs,revealer](const QString &path,const QString &error){
    exportLogs->setEnabled(true);
    if(error.isEmpty())revealer->reveal(path);
    else AppDialog::message(this,QString::fromUtf16(u"\u5bfc\u51fa\u5931\u8d25"),error);
  });
  m_folderTabs=new WindowFolderTabs(this,[this]{
    showPage(SideNavigation::FilesPage);setPresentationActive(true);
    auto *page=dynamic_cast<FilesPage *>(m_viewport->widget());return page?page->browser():nullptr;
  },true);
  m_folderTabs->setRevealHandler([this]{
    ApplicationWindowPolicy::reveal(this);
  });
  m_folderTabs->setDetachHandler([this](const FileBrowser::State &state,std::function<void(bool)> complete){FilesPage::openDirectory(this,state,std::move(complete),true);});
  if(source==FilesSource::Local)if(auto *page=dynamic_cast<FilesPage *>(m_viewport->widget()))m_folderTabs->bind(page->browser());
}
TemplateWindow::~TemplateWindow(){if(m_folderTabs)m_folderTabs->unbind();}
void TemplateWindow::prepareExit(std::function<void()> done){if(m_folderTabs)m_folderTabs->prepareExit(std::move(done));else if(done)done();}
void TemplateWindow::cancelExitPreparation(){if(m_folderTabs)m_folderTabs->cancelExitPreparation();}
void TemplateWindow::setFilesSource(FilesSource source) {
  if (m_filesSource == source) return;
  if(m_folderTabs)m_folderTabs->unbind();
  titleBar()->setPageTabsVisible(false);
  if(m_itemsStars)m_itemsStars->fadeAway();
  delete m_itemsLogin.data();
  m_itemsOpaqueWidgets.clear();
  m_enteringItems=false;
  delete m_viewport->takeWidget(); m_page = -1; m_filesSource = source;
  m_hasFileState = false; m_fileState = {};
  if (source == FilesSource::Samples && !m_files) m_files = new FileModel(this);
  if (source == FilesSource::Local) { delete m_files; m_files = nullptr; }
  showPage(0);
}
void TemplateWindow::navigateToPage(int page){
  if(page<0||page>=SideNavigation::PageCount)return;
  if(auto *splitter=qobject_cast<NavigationSplitter *>(m_navigation->parentWidget()))splitter->setNavigationVisible(true);
  showPage(page);
}
void TemplateWindow::showPage(int page){
  if(page<0||page>=SideNavigation::PageCount||(page==m_page&&m_viewport->widget()))return;
  QElapsedTimer stages;
  if(qEnvironmentVariableIsSet("FRAME_DIAG_PAGE_CPU"))stages.start();
  if(!m_enteringItems||m_viewport->widget())releasePage();
  const auto retired=stages.isValid()?stages.nsecsElapsed():0;
  m_page=page;m_navigation->setCurrentPage(page);
  if(m_rememberPage){
    auto settings=RuntimePaths::settings();settings.setValue("navigation/lastPage",SideNavigation::pageKey(page));settings.sync();
    if(settings.status()!=QSettings::NoError)AppToast::show(this,QString::fromUtf16(u"\u4fdd\u5b58\u4e0a\u6b21\u9875\u9762\u5931\u8d25"),AppToast::Level::Error);
  }
  if(m_presentationSuspended)return;
  if(page==SideNavigation::ItemsPage&&!m_enteringItems){
    delete m_itemsStars.data();
    auto *stars=new StarfieldWidget(this);
    m_itemsStars=stars;
    stars->setObjectName("itemsStarfieldOverlay");
    stars->setGeometry(rect());
    auto *background=new Surface(Surface::Kind::Background);
    background->setObjectName("itemsStarfieldPageBackground");
    m_viewport->setWidget(background);
    m_itemsLogin=createStarfieldLogin(stars);
    connect(stars,&StarfieldWidget::formFadeProgress,this,[this,stars,page](qreal progress){
      if(progress<1||m_itemsStars!=stars||m_page!=page)return;
      // The panel has reached zero opacity. Retire its input controls and
      // transient font references before the final page/starfield crossfade.
      delete m_itemsLogin.data();
    });
    connect(stars,&StarfieldWidget::warpStarted,this,[this,stars,page]{
      if(m_itemsStars!=stars||m_page!=page)return;
      delete m_viewport->takeWidget();
      m_enteringItems=true;
      showPage(page);
      auto *items=m_viewport->widget();
      for(auto *child:items->findChildren<QWidget *>()){
        if(!child->testAttribute(Qt::WA_OpaquePaintEvent))continue;
        child->setAttribute(Qt::WA_OpaquePaintEvent,false);
        m_itemsOpaqueWidgets.append(child);
      }
      auto *fade=new PageRevealEffect(items);
      fade->setOpacity(0);
      items->setGraphicsEffect(fade);
      connect(stars,&StarfieldWidget::warpProgress,fade,&QGraphicsOpacityEffect::setOpacity);
    });
    connect(stars,&StarfieldWidget::warpFinished,this,[this,stars,page]{
      if(m_itemsStars!=stars||m_page!=page)return;
      m_itemsStars.clear();
      delete m_itemsLogin.data();
      if(auto *items=m_viewport->widget())items->setGraphicsEffect(nullptr);
      for(const auto &child:m_itemsOpaqueWidgets)if(child)child->setAttribute(Qt::WA_OpaquePaintEvent);
      m_itemsOpaqueWidgets.clear();
      m_enteringItems=false;
    });
    stars->show();
    stars->raise();
    m_itemsLogin->show();
    m_itemsLogin->raise();
  }else if(page==SideNavigation::FilesPage||page==SideNavigation::ItemsPage){
    const bool items=page==SideNavigation::ItemsPage;
    if(items&&!m_itemsFiles)m_itemsFiles=new FileModel(this);
    const auto *initial=(items?m_hasItemsState:m_hasFileState)?(items?&m_itemsState:&m_fileState):nullptr;
    FileBrowser::State tabState;
    if(!items&&m_folderTabs&&m_filesSource==FilesSource::Local&&m_hasFileState&&m_folderTabs->count()>0){
      tabState=m_folderTabs->browserPageState();
      m_fileState=tabState;m_hasFileState=true;initial=&tabState;
    }
    auto *files=new FilesPage(nullptr,items?m_itemsFiles:m_files,!items&&m_filesSource == FilesSource::Local,
        items?FilesPage::Presentation::Items:FilesPage::Presentation::Browser,initial,!items&&m_rememberPage&&m_filesSource==FilesSource::Local);
    m_viewport->setWidget(files);
    if(!items&&m_folderTabs&&m_filesSource==FilesSource::Local)m_folderTabs->bind(files->browser());
    if(items)m_itemsState.rows.reset();else m_fileState.rows.reset();
  }else if(page==SideNavigation::ConsolePage)m_viewport->setWidget(new ConsolePage);
  else if(page==SideNavigation::LayoutPage)m_viewport->setWidget(new LayoutSettingsPage);
  else if(page==SideNavigation::AboutPage)m_viewport->setWidget(new AboutPage(nullptr,m_updates));
  else {
    auto *library=new ComponentLibraryPage(nullptr,m_libraryCategory);
    connect(library,&ComponentLibraryPage::contentReplaced,this,[this,library]{
      if(m_viewport->widget()==library)PerformancePolicy::instance()->afterFrame(this,"component-category-settled");
    });
    m_viewport->setWidget(library);
  }
  m_viewport->widget()->setAutoFillBackground(false);
  m_pageEdgeLayouts.clear();
  for(auto *layout:m_viewport->widget()->findChildren<QLayout *>())if(layout->property("pageEdgeGutter").isValid()){m_pageEdgeLayouts.append(layout);PageEdgeLayout::refresh(layout);}
  m_restoreScroll=true;
  const auto mounted=stages.isValid()?stages.nsecsElapsed():0;
  preparePresentation();
  if(stages.isValid())qInfo("page-cpu stages page=%d retire-ms=%.2f mount-ms=%.2f prepare-ms=%.2f",
                           page,retired/1e6,(mounted-retired)/1e6,(stages.nsecsElapsed()-mounted)/1e6);
  PerformancePolicy::instance()->afterFrame(this,"page-settled");
}
void TemplateWindow::releasePage(){
  if(!m_viewport->widget())return;
  if(m_itemsStars&&m_page==SideNavigation::ItemsPage)m_itemsStars->fadeAway();
  delete m_itemsLogin.data();
  m_itemsOpaqueWidgets.clear();
  m_enteringItems=false;
  if(auto *library=dynamic_cast<ComponentLibraryPage *>(m_viewport->widget()))m_libraryCategory=library->currentCategory();
  if(m_page>=0)m_pageScroll[m_page]={m_viewport->horizontalScrollBar()->value(),m_viewport->verticalScrollBar()->value()};
  if (auto *files = dynamic_cast<FilesPage *>(m_viewport->widget())) {
    if(m_page==SideNavigation::FilesPage&&m_folderTabs&&m_filesSource==FilesSource::Local){
      m_folderTabs->retireBrowserPage();m_hasFileState=true;m_fileState={};
    }
    if(m_page==SideNavigation::ItemsPage){m_itemsState=files->browser()->retirementState();m_hasItemsState=true;}
    else if(m_filesSource!=FilesSource::Local||!m_folderTabs){m_fileState = files->browser()->retirementState(); m_hasFileState = true;}
    if(Theme::frameDiagnosticsEnabled()){const auto &state=m_page==SideNavigation::ItemsPage?m_itemsState:m_fileState;const auto *view=files->browser()->activeView();qInfo()<<"browser-retirement-anchor"<<int(state.mode)<<state.scroll<<state.scrollIdentity<<state.scrollOffset<<(view?view->size():QSize());}
  }
  delete m_viewport->takeWidget();
  m_restoreScroll=false;
}
void TemplateWindow::restoreNavigation(){
  if(auto *splitter=findChild<NavigationSplitter *>())splitter->enablePreferences();
  const int page=SideNavigation::pageFromKey(RuntimePaths::settings().value("navigation/lastPage","files").toString());
  // The constructor's unpresented browser is a bootstrap view, not a user session.
  if(!m_rememberPage&&!m_presented&&!m_hasFileState&&m_page==SideNavigation::FilesPage){
    delete m_viewport->takeWidget();m_page=-1;
  }
  m_rememberPage=true;showPage(page);
  if(auto *files=dynamic_cast<FilesPage *>(m_viewport->widget());files&&m_filesSource==FilesSource::Local)files->browser()->enablePreferences();
  if(m_folderTabs&&m_filesSource==FilesSource::Local)m_folderTabs->enablePersistence();
}
void TemplateWindow::openExternalLocation(const QString &directory,const QStringList &selection){
  FileBrowser::State state;state.mode=FileBrowser::Mode::Tree;
  state.directory=directory;state.selection=selection;
  FilesPage::openDirectory(this,state);
}
void TemplateWindow::setPresentationActive(bool active){
  if(!active&&m_pendingPresentation){delete m_pendingPresentation.data();m_pendingPresentation.clear();}
  if(m_presentationSuspended==!active)return;
  m_presentationSuspended=!active;
  if(active)showPage(m_page);else releasePage();
}
void TemplateWindow::showSavedState(){
  ApplicationWindowPolicy::showSavedState(this);
}
void TemplateWindow::whenPresentationPrepared(std::function<void()> ready){
  if(!ready)return;
  if(m_pendingPresentation){delete m_pendingPresentation.data();m_pendingPresentation.clear();}
  preparePresentation();
  auto *files=dynamic_cast<FilesPage *>(m_viewport->widget());
  auto *browser=files?files->browser():nullptr;
  if(browser&&browser->presentationPending()){
    // The shared cached-presentation stage is distinct from native directory
    // verification. Every host-show route uses this same one-shot admission.
    auto *request=new QObject(this);m_pendingPresentation=request;
    auto retry=[this,request,ready=std::move(ready)]()mutable{
      if(m_pendingPresentation!=request)return;
      m_pendingPresentation.clear();request->deleteLater();whenPresentationPrepared(std::move(ready));
    };
    connect(browser,&FileBrowser::presentationPrepared,request,retry);
    connect(browser,&QObject::destroyed,request,[request,retry]()mutable{
      QMetaObject::invokeMethod(request,std::move(retry),Qt::QueuedConnection);
    });
    return;
  }
  ready();
}
void TemplateWindow::preparePresentation(){
  setPresentationActive(true);ensurePolished();
  const auto layOut = [](auto &&self, QWidget *widget, const QWidget *skip) -> void {
    if(widget==skip)return;
    if (auto *layout = widget->layout()) {
      layout->activate();
      layout->setGeometry(widget->rect());
    }
    if (auto *splitter = qobject_cast<QSplitter *>(widget)) splitter->refresh();
    for (auto *child : widget->findChildren<QWidget *>(QString(), Qt::FindDirectChildrenOnly))
      if (!child->isWindow() && !child->isHidden()) self(self, child, skip);
  };
  auto *page=m_viewport->widget();
  // The page receives its own pass once the enclosing scroll host has settled.
  layOut(layOut,this,page);
  if (page) {
    page->resize(m_viewport->maximumViewportSize());
    layOut(layOut,page,nullptr);
  }
  auto *files=dynamic_cast<FilesPage *>(page);
  if(files){
    files->browser()->settleRestoration();
    const bool items=m_page==SideNavigation::ItemsPage;
    if(m_restoreScroll&&(items?m_hasItemsState:m_hasFileState))files->browser()->restoreViewport(items?m_itemsState:m_fileState);
    files->browser()->prepareViewportPresentation();
  }
}
bool TemplateWindow::event(QEvent *event){
  if(event->type()==QEvent::Show)m_presented=true;
  if(event->type()==QEvent::UpdateRequest&&m_restoreScroll&&m_viewport){
    m_restoreScroll=false;
    m_viewport->horizontalScrollBar()->setValue(m_pageScroll[m_page].x());
    m_viewport->verticalScrollBar()->setValue(m_pageScroll[m_page].y());
  }
  return FramelessWindow::event(event);
}
