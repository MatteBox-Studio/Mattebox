#include "frameless_window.h"
#include "title_bar.h"
#include "corner_clip.h"
#include "window_shadow_paint.h"
#include "window_services.h"
#include "window_shadow_policy.h"
#include "native_resize_fill_win.h"
#include "../runtime/runtime_paths.h"
#include "../runtime/linux_desktop_environment.h"
#include "../ui/theme/theme.h"
#include "../ui/theme/application_branding.h"
#include "../ui/theme/theme_transition.h"
#include "../ui/theme/theme_appearance.h"
#include <QAbstractButton>
#include <QApplication>
#include <QBackingStore>
#include <QCloseEvent>
#include <QChildEvent>
#include <QDir>
#include <QDebug>
#include <QPainter>
#include <QPainterPath>
#include <QRegion>
#include <QScreen>
#include <QScopedValueRollback>
#include <QSettings>
#include <QCursor>
#include <QShortcut>
#include <QAction>
#include <QContextMenuEvent>
#include <QMenu>
#include <QStandardPaths>
#include <utility>
#ifdef Q_OS_WIN
#include <dwmapi.h>
#include <windows.h>
#include <commctrl.h>
#include "resize_growth_fill_win.h"
#ifdef _MSC_VER
#pragma comment(lib,"comctl32.lib")
#endif
#endif
#include "linux_helpers.h"
#include "linux_csd_state.h"
#ifdef Expose
// Xlib's event macro must not replace the qualified Qt event enumerator.
#undef Expose
#endif

void initializeAssets() {
    static const bool initialized=[] { Q_INIT_RESOURCE(window_assets);return true; }();
    Q_UNUSED(initialized)
}
namespace {
bool envFlag(const char *name) {
    const auto value=qgetenv(name).trimmed().toLower();
    return value=="1"||value=="true"||value=="yes";
}
#ifdef Q_OS_WIN
LRESULT CALLBACK retainClientOnResize(HWND hwnd,UINT message,WPARAM wp,LPARAM lp,UINT_PTR id,DWORD_PTR data){
    if(message==WM_NCDESTROY)RemoveWindowSubclass(hwnd,retainClientOnResize,id);
    if(message!=WM_NCCALCSIZE||!wp||!lp||!*reinterpret_cast<const bool *>(data))
        return DefSubclassProc(hwnd,message,wp,lp);
    auto *params=reinterpret_cast<NCCALCSIZE_PARAMS *>(lp);
    const RECT previous=params->rgrc[2];
    const auto result=DefSubclassProc(hwnd,message,wp,lp);
    const RECT next=params->rgrc[0];
    if(next.right-next.left==previous.right-previous.left&&next.bottom-next.top==previous.bottom-previous.top)return result;
    RECT retained{};
    if(!resizeRetainedClient(previous,next,retained))return result;
    params->rgrc[1]=params->rgrc[2]=retained;
    return WVR_VALIDRECTS;
}
QColor nativeWindowContentColor(){
    const QImage field=Theme::backgroundField.textureImage();
    return systemShadowContentColor(field,Theme::background);
}
COLORREF nativeWindowBorderColor(){
    const QColor color=compositeNativeBorderColor(Theme::windowOutlineColor(),nativeWindowContentColor());
    return RGB(color.red(),color.green(),color.blue());
}
COLORREF systemResizeSurfaceColor(const QColor &content){
    return RGB(content.red(),content.green(),content.blue());
}
// Keep DWM's opaque frame under the application contour throughout a resize.
COLORREF systemFrameStroke(bool flat,bool composed,COLORREF outline,const QColor &content){
    if(flat)return COLORREF(0xfffffffe);
    return composed?systemResizeSurfaceColor(content):outline;
}
bool admitSystemShadow(HWND hwnd,bool allowUnsupportedAttributes,bool *nativeBorder){
    if(!hwnd)return false;
    BOOL composition=FALSE;DWORD rendering=0,corners=2,actualCorners=0;const COLORREF border=systemResizeSurfaceColor(nativeWindowContentColor());
    const MARGINS margins={1,1,1,1};
    const HRESULT compositionResult=DwmIsCompositionEnabled(&composition);
    const HRESULT renderingResult=DwmSetWindowAttribute(hwnd,2,&rendering,sizeof(rendering));
    const HRESULT cornerResult=DwmSetWindowAttribute(hwnd,33,&corners,sizeof(corners));
    const HRESULT borderResult=DwmSetWindowAttribute(hwnd,34,&border,sizeof(border));
    if(nativeBorder)*nativeBorder=SUCCEEDED(borderResult);
    const HRESULT queryResult=DwmGetWindowAttribute(hwnd,33,&actualCorners,sizeof(actualCorners));
    const HRESULT marginResult=DwmExtendFrameIntoClientArea(hwnd,&margins);
    const bool modern=SUCCEEDED(cornerResult)&&SUCCEEDED(borderResult)&&SUCCEEDED(queryResult)&&actualCorners==corners;
    const bool admitted=SUCCEEDED(compositionResult)&&composition&&SUCCEEDED(renderingResult)
        &&SUCCEEDED(marginResult)&&(modern||allowUnsupportedAttributes);
    qInfo().nospace()<<"window-shadow-admission composition=0x"<<Qt::hex<<quint32(compositionResult)
        <<" rendering=0x"<<quint32(renderingResult)<<" corner=0x"<<quint32(cornerResult)
        <<" border=0x"<<quint32(borderResult)<<" corner-query=0x"<<quint32(queryResult)
        <<" margins=0x"<<quint32(marginResult)<<Qt::dec<<" composition-enabled="<<bool(composition)
        <<" corner-value="<<actualCorners<<" allow-unsupported="<<allowUnsupportedAttributes<<" admitted="<<admitted;
    return admitted;
}
#endif
void logWindowState(const char *stage,QWidget *window){
    // State transitions are rare; keep automatic diagnostics out of paint/move paths.
    auto *store=window->backingStore();
    auto *body=window->findChild<QWidget *>("sharedWindowBody");
    QDebug line=qInfo();
    line<<"widgets-window-state"<<stage<<"state"<<window->windowState()
        <<"qt-visible"<<window->isVisible()<<"qt-hidden"<<window->isHidden()
        <<"qwindow-visible"<<(window->windowHandle()&&window->windowHandle()->isVisible())
        <<"body-visible"<<(body&&body->isVisible())
        <<"client"<<window->rect()<<"geometry"<<window->geometry()
        <<"frame"<<window->frameGeometry()<<"dpr"<<window->devicePixelRatioF()
        <<"qwindow"<<(window->windowHandle()?window->windowHandle()->size():QSize())
        <<"backing"<<(store?store->size():QSize())
        <<"body"<<(body?body->geometry():QRect())
        <<"available"<<(window->screen()?window->screen()->availableGeometry():QRect());
#ifdef Q_OS_WIN
    const HWND hwnd=reinterpret_cast<HWND>(window->internalWinId());
    if(!hwnd)return;
    RECT frame={},client={};POINT origin={};
    GetWindowRect(hwnd,&frame);GetClientRect(hwnd,&client);ClientToScreen(hwnd,&origin);
    MONITORINFO monitor={};monitor.cbSize=sizeof(monitor);
    GetMonitorInfoW(MonitorFromWindow(hwnd,MONITOR_DEFAULTTONEAREST),&monitor);
    WINDOWPLACEMENT placement={};placement.length=sizeof(placement);GetWindowPlacement(hwnd,&placement);
    line<<"native"<<QRect(frame.left,frame.top,frame.right-frame.left,frame.bottom-frame.top)
        <<"native-client"<<QRect(origin.x,origin.y,client.right,client.bottom)
        <<"work"<<QRect(monitor.rcWork.left,monitor.rcWork.top,
            monitor.rcWork.right-monitor.rcWork.left,monitor.rcWork.bottom-monitor.rcWork.top)
        <<"dpi"<<GetDpiForWindow(hwnd)<<"zoomed"<<bool(IsZoomed(hwnd))<<"hwnd-visible"<<bool(IsWindowVisible(hwnd))
        <<"placement"<<placement.showCmd<<"style"<<Qt::hex<<GetWindowLongPtrW(hwnd,GWL_STYLE)
        <<"exstyle"<<GetWindowLongPtrW(hwnd,GWL_EXSTYLE);
#endif
}
#ifdef Q_OS_WIN
void traceWindowState(const char *stage,QWidget *window,const MSG *message=nullptr){
    static const bool enabled=qEnvironmentVariableIsSet("WIDGETS_TRACE_FRAMES");
    if(!enabled)return;
    const HWND hwnd=reinterpret_cast<HWND>(window->internalWinId());
    if(!hwnd)return;
    RECT frame={};GetWindowRect(hwnd,&frame);
    MONITORINFO monitor={};monitor.cbSize=sizeof(monitor);
    GetMonitorInfoW(MonitorFromWindow(hwnd,MONITOR_DEFAULTTONEAREST),&monitor);
    WINDOWPLACEMENT placement={};placement.length=sizeof(placement);GetWindowPlacement(hwnd,&placement);
    qInfo()<<"widgets-native-state"<<stage<<"message"<<(message?message->message:0)
        <<"qt"<<window->geometry()<<"qt-frame"<<window->frameGeometry()
        <<"dpr"<<window->devicePixelRatioF()<<"dpi"<<GetDpiForWindow(hwnd)
        <<"native"<<QRect(frame.left,frame.top,frame.right-frame.left,frame.bottom-frame.top)
        <<"work"<<QRect(monitor.rcWork.left,monitor.rcWork.top,
            monitor.rcWork.right-monitor.rcWork.left,monitor.rcWork.bottom-monitor.rcWork.top)
        <<"qt-state"<<window->windowState()<<"zoomed"<<bool(IsZoomed(hwnd))
        <<"placement"<<placement.showCmd<<"min"<<window->minimumSize()<<"max"<<window->maximumSize();
    if(message&&(message->message==WM_WINDOWPOSCHANGING||message->message==WM_WINDOWPOSCHANGED)&&message->lParam){
        const auto *position=reinterpret_cast<const WINDOWPOS *>(message->lParam);
        qInfo()<<"widgets-native-position"<<position->x<<position->y<<position->cx<<position->cy<<Qt::hex<<position->flags
            <<"insert-after"<<reinterpret_cast<quintptr>(position->hwndInsertAfter);
    }
}
#endif
}

void FramelessWindow::registerTitleCommand(QWidget *widget){
    if(m_customChrome)m_agent->setHitTestVisible(widget,true);
}
bool FramelessWindow::isTitleCaption(QPoint globalPosition) const{
    if(!m_customChrome||!m_titleBar->isVisible())return false;
    const QPoint local=m_titleBar->mapFromGlobal(globalPosition);
    if(!m_titleBar->rect().contains(local))return false;
    for(auto *child=m_titleBar->childAt(local);child&&child!=m_titleBar;child=child->parentWidget())
        if(m_agent->isHitTestVisible(child)||qobject_cast<QAbstractButton *>(child))return false;
    return true;
}
void FramelessWindow::rememberTitleMoveAnchor(QPointF pressGlobal){
#ifdef Q_OS_WIN
    m_titleMoveAnchorY=(isMaximized()||WindowServices::instance()->shadows.isSnapped(windowHandle()))
        ?pressGlobal.y()-m_titleBar->mapToGlobal(QPoint()).y():-1;
#else
    Q_UNUSED(pressGlobal);
#endif
}
bool FramelessWindow::beginTitleCommandMove(QPoint pressGlobal){
    if(!windowHandle())return false;
    rememberTitleMoveAnchor(pressGlobal);
#ifdef Q_OS_WIN
    // Deferred native dragging must retain the original press anchor, not the threshold-crossing point.
    if(!isMaximized()&&!isFullScreen()&&!WindowServices::instance()->shadows.isSnapped(windowHandle())){
        const QPoint pending=QCursor::pos()-pressGlobal;
        if(!pending.isNull())windowHandle()->setPosition(windowHandle()->position()+pending);
    }
#else
    Q_UNUSED(pressGlobal)
#endif
    if(auto *grabber=QWidget::mouseGrabber())grabber->releaseMouse();
    bool handled=false;
    if(auto *handler=windowHandle()->property("qwk-system-move-handler").value<QObject *>())
        QMetaObject::invokeMethod(handler,"startSystemMove",Qt::DirectConnection,Q_RETURN_ARG(bool,handled));
    return handled||windowHandle()->startSystemMove();
}
void FramelessWindow::setTitleMenuAction(QAction *action,TitleMenuFactory factory){
    m_titleMenuAction=factory?action:nullptr;m_titleMenuFactory=std::move(factory);
    m_titleBar->installEventFilter(this);
#ifdef Q_OS_WIN
    // The system-chrome path deliberately never sets up QWindowKit.  Title
    // tabs can still own an application popup, but only a configured custom
    // chrome agent may receive custom native-menu attributes.
    if(m_customChrome)m_agent->setWindowAttribute(QStringLiteral("no-system-menu"),m_titleMenuAction!=nullptr);
#endif
}
void FramelessWindow::showTitleSystemMenu(QPoint globalPosition){
    if(m_titleMenuAction){
        const QPointer<FramelessWindow> alive(this);
        if(m_titlePopup)m_titlePopup->close();
        if(!alive)return;
        const auto factory=m_titleMenuFactory;
        auto *menu=factory(this,m_titleMenuAction,globalPosition);
        if(alive)m_titlePopup=menu;
        return;
    }
    if(m_customChrome)m_agent->showSystemMenu(globalPosition);
}
FramelessWindow::FramelessWindow(QWidget *logicalParent)
    : QWidget(nullptr, Qt::Window), m_agent(new QWK::WidgetWindowAgent(this)),
      m_native(new NativeWidgetHostAgent(this)), m_titleBar(new TitleBar(this)),
      m_body(new QWidget(this)), m_outer(new QVBoxLayout(this)),
      m_bodyLayout(new QVBoxLayout(m_body)), m_logicalParent(logicalParent) {
    initializeAssets();
    ApplicationBranding::watchWindow(this);
    const bool forceCustom=envFlag("FRAMELESS_FORCE_CUSTOM_CHROME");
    const bool forceSystem=envFlag("FRAMELESS_FORCE_SYSTEM_CHROME");
#ifdef Q_OS_WIN
    m_customChrome=forceCustom||!forceSystem;
    const auto &shadowFacts=windowShadowCapabilities();
    static const bool developerSystemShadow=RuntimePaths::settings().value("developer/systemNativeShadow",false).toBool();
    m_externalShadow=m_customChrome&&!developerSystemShadow&&!useSystemWindowShadow(shadowFacts);
    if(m_customChrome){
        setWindowFlag(Qt::FramelessWindowHint);
        if(!m_externalShadow){
            const HWND candidate=reinterpret_cast<HWND>(winId());
            if(!admitSystemShadow(candidate,developerSystemShadow,&m_nativeSystemBorder)){
                qWarning("window-shadow system admission failed; using external shadow");
                destroy(true,true);
        DwmFlush();m_externalShadow=true;
            }
        }
        if(m_externalShadow)setAttribute(Qt::WA_TranslucentBackground);
        if(!m_externalShadow)connect(ThemeAppearance::instance(),&ThemeAppearance::changed,this,[this]{
            if(!m_registeredWindow||!internalWinId())return;
            if(ThemeAppearance::instance()->transitionActive())return;
            m_nativeResizeFill=nativeWindowContentColor();m_native->setShellBackgroundColor(m_nativeResizeFill);
            const COLORREF border=nativeWindowBorderColor();
            m_nativeResizeOutline=QColor(GetRValue(border),GetGValue(border),GetBValue(border));
            if(m_composedResizeOutline)m_growthFill->outline(border,true,Theme::windowCornerRadius*devicePixelRatioF());
            const COLORREF surface=systemFrameStroke(m_flatNativeFrame,m_composedResizeOutline,border,m_nativeResizeFill);
            const HRESULT status=DwmSetWindowAttribute(reinterpret_cast<HWND>(internalWinId()),34,&surface,sizeof(surface));
            if(FAILED(status))qWarning("window-native-border theme update failed status=0x%08lx",static_cast<unsigned long>(status));
        });
        if(!m_externalShadow){
            const auto start=std::make_shared<COLORREF>(nativeWindowBorderColor());
            const auto contentStart=std::make_shared<QColor>(nativeWindowContentColor());
            connect(ThemeAppearance::instance(),&ThemeAppearance::transitionStarted,this,[this,start,contentStart]{
                *start=nativeWindowBorderColor();*contentStart=nativeWindowContentColor();
            });
            connect(ThemeAppearance::instance(),&ThemeAppearance::transitionProgress,this,[this,start,contentStart](qreal progress){
                if(!m_registeredWindow||!internalWinId())return;
                const COLORREF target=nativeWindowBorderColor();
                const auto blend=[progress](int from,int to){return qRound(from+(to-from)*progress);};
                const COLORREF border=RGB(blend(GetRValue(*start),GetRValue(target)),blend(GetGValue(*start),GetGValue(target)),blend(GetBValue(*start),GetBValue(target)));
                m_nativeResizeOutline=QColor(GetRValue(border),GetGValue(border),GetBValue(border));
                const QColor contentTarget=nativeWindowContentColor();
                m_nativeResizeFill=QColor(blend(contentStart->red(),contentTarget.red()),
                    blend(contentStart->green(),contentTarget.green()),blend(contentStart->blue(),contentTarget.blue()));
                m_native->setShellBackgroundColor(m_nativeResizeFill);
                if(m_composedResizeOutline)m_growthFill->outline(border,true,Theme::windowCornerRadius*devicePixelRatioF());
            const COLORREF surface=systemFrameStroke(m_flatNativeFrame,m_composedResizeOutline,border,m_nativeResizeFill);
                DwmSetWindowAttribute(reinterpret_cast<HWND>(internalWinId()),34,&surface,sizeof(surface));
            });
        }
        qInfo()<<"window-shadow-policy"<<(m_externalShadow?"custom-external":"system")
               <<"windows11"<<shadowFacts.windows11<<"display-fallback"<<shadowFacts.displayFallback
               <<"dwm"<<shadowFacts.dwmComposition<<"developer-force-system"<<developerSystemShadow
               <<"system-candidate"<<systemShadowCandidate(shadowFacts)<<"remote-session"<<shadowFacts.remoteSession
               <<"displays"<<shadowFacts.displays;
    }
#else
    const auto desktop=LinuxDesktopEnvironment::current();
    QString session=qEnvironmentVariable("XDG_SESSION_TYPE").trimmed().toLower();
    if(session.isEmpty())session=!qEnvironmentVariable("WAYLAND_DISPLAY").trimmed().isEmpty()?"wayland":"x11";
    const bool x11=QGuiApplication::platformName()=="xcb"&&session=="x11";
    const bool supported=desktop.supportsCustomChrome(qEnvironmentVariable("FRAMELESS_LINUX_CUSTOM_CHROME_WM"));
    m_customChrome=!forceSystem&&(forceCustom||(x11&&supported));
    if(logicalParent)setParent(logicalParent,Qt::Window);
    if(m_customChrome)setAttribute(Qt::WA_TranslucentBackground);
#endif
    setAttribute(Qt::WA_DontCreateNativeAncestors);
    m_outer->setSpacing(0);m_outer->setContentsMargins(0,0,0,0);m_outer->addWidget(m_body);
    m_body->setObjectName("sharedWindowBody");m_body->setAutoFillBackground(false);m_body->setPalette(Theme::palette());
    connect(m_titleBar,&TitleBar::commandWidgetAdded,this,&FramelessWindow::registerTitleCommand);
    connect(m_titleBar,&TitleBar::windowMoveRequested,this,&FramelessWindow::beginTitleCommandMove);
    connect(m_titleBar,&TitleBar::windowMaximizeRequested,this,&FramelessWindow::toggleMaximized);
    connect(m_titleBar,&TitleBar::windowSystemMenuRequested,this,&FramelessWindow::showTitleSystemMenu);
    m_bodyLayout->setSpacing(0);m_bodyLayout->setContentsMargins(0,0,0,0);m_bodyLayout->addWidget(m_titleBar);
    if(m_customChrome){
#ifdef Q_OS_WIN
        if(!m_nativeSystemBorder)m_cornerClip=new CornerClip(this);
#else
        m_cornerClip=new CornerClip(this);
#endif
    }
    // Chrome input stays with QWindowKit. The imported host owns native
    // geometry, system commands, clipping and state synchronization.
    if(m_customChrome){
        // QWidget's QWindow must exist before QWindowKit captures its host.
        // WinIdChange during initial creation can precede a usable windowHandle.
        winId();
        m_agent->setup(this);m_agent->setTitleBar(m_titleBar);
        m_agent->setSystemButton(QWK::WindowAgentBase::Minimize,m_titleBar->minimizeButton);
        m_agent->setSystemButton(QWK::WindowAgentBase::Maximize,m_titleBar->maximizeButton);
        m_agent->setSystemButton(QWK::WindowAgentBase::Close,m_titleBar->closeButton);
        m_agent->setHitTestVisible(m_titleBar->pinButton,true);
        m_agent->setHitTestVisible(m_titleBar->themeButton,true);
        m_agent->setHitTestVisible(m_titleBar->paletteButton,true);
    }
    // 标题栏永远可见，不再按边框模式整条藏掉（CC 2026-12-12：
    // 模型管理黑框、标题栏和关闭/最小化/最大化按钮都没了）。
    // 以前非自定义边框路径把标题栏 hide()，指望系统边框提供
    // 标题和按钮；没有窗口管理器、系统边框没画出来或被环境
    // 吃掉时，窗口就只剩内容和一圈黑底，用户连关都关不掉。
    // 窗口内标题栏是唯一保证：标题文字 + 三按钮在任何平台、
    // 任何边框模式下都在。系统边框还在时最多多一条标题，
    // 不会丢功能。
    connect(this,&QWidget::windowTitleChanged,m_titleBar,&TitleBar::setTitle);
    connect(m_titleBar->minimizeButton,&QAbstractButton::clicked,this,&FramelessWindow::showMinimized);
    connect(m_titleBar->maximizeButton,&QAbstractButton::clicked,this,&FramelessWindow::toggleMaximized);
    connect(m_titleBar->closeButton,&QAbstractButton::clicked,this,&QWidget::close);
    connect(m_titleBar->pinButton,&QAbstractButton::toggled,this,&FramelessWindow::setPinned);
    connect(m_titleBar->themeButton,&QAbstractButton::clicked,this,[this]{Theme::toggleWithFade(this);});
    auto *fullscreen=new QShortcut(QKeySequence(Qt::Key_F11),this);
    connect(fullscreen,&QShortcut::activated,this,&FramelessWindow::toggleFullScreen);
    connect(m_native,&NativeWidgetHostAgent::nativeSizeMoveStarted,m_titleBar,[this]{m_titleBar->setNativeInteractionActive(true);});
    connect(m_native,&NativeWidgetHostAgent::nativeSizeMoveFinished,this,[this]{m_titleBar->setNativeInteractionActive(false);syncShell();});
    connect(m_native,&NativeWidgetHostAgent::windowPositionChanged,this,&FramelessWindow::syncPresentedShadowStack);
    connect(&WindowServices::instance()->hierarchy,&WindowHierarchy::shadowSyncRequested,this,[this](QWindow *window){
        if(window==m_registeredWindow&&m_presentedSize==size())syncShadowPresentation();
    });
    setPalette(Theme::palette());
}

FramelessWindow::~FramelessWindow(){
#ifdef Q_OS_WIN
    if(internalWinId())RemoveWindowSubclass(reinterpret_cast<HWND>(internalWinId()),retainClientOnResize,1);
#endif

    if(m_registeredWindow){
        WindowServices::instance()->hierarchy.unregisterWindow(m_registeredWindow);
        WindowServices::instance()->shadows.destroyNativeShadow(m_registeredWindow);
    }
}
void FramelessWindow::setContent(QWidget *content){
    if(m_content==content)return;
    if(m_content){m_bodyLayout->removeWidget(m_content);delete m_content.data();}
    m_content=content;
    if(content)m_bodyLayout->addWidget(content,1);
}
void FramelessWindow::setInitialSize(QSize preferred){
    m_initialPlacementPending=true;
    if(auto *availableScreen=screen()){
        const QSize available=availableScreen->availableGeometry().size();
        preferred.setWidth(qMin(preferred.width(),qMax(minimumWidth(),available.width()*7/10)));
        preferred.setHeight(qMin(preferred.height(),qMax(minimumHeight(),available.height()*4/5)));
    }
    resize(preferred);
}
void FramelessWindow::setStateKey(const QString &key,QSize restoreMinimum){
    m_stateKey=key;
    if(key.isEmpty())return;
    auto settings=RuntimePaths::windowSettings();settings.beginGroup(key);
    QRect normal=settings.value("normalGeometry").toRect();
    m_savedState=static_cast<Qt::WindowStates>(settings.value("state",0).toInt())&~Qt::WindowMinimized;
    if(normal.isValid()){
        normal.setSize(normal.size().expandedTo(restoreMinimum));
        // 恢复几何必须把标题栏留在屏幕内（CC 2026-12-12 模型
        // 管理标题栏没了）：以前只查“和某个屏幕相交”，保存位置
        // 顶边在屏幕上方、或窗口比工作区还高时照样恢复，标题
        // 栏和三按钮被推出屏幕外，只剩内容和黑框。现在按窗口
        // 中心所在屏幕的工作区钳制：尺寸不超过工作区，顶边不
        // 高于工作区顶，左右至少留一段标题栏可抓。
        QScreen *target=nullptr;
        for(auto *screen:QGuiApplication::screens())
            if(screen->availableGeometry().contains(normal.center())){target=screen;break;}
        if(!target)
            for(auto *screen:QGuiApplication::screens())
                if(screen->availableGeometry().intersects(normal)){target=screen;break;}
        if(!target)target=QGuiApplication::primaryScreen();
        if(target){
            const QRect available=target->availableGeometry();
            normal.setSize(normal.size().boundedTo(available.size()));
            const int grab=120;
            normal.moveLeft(qBound(available.left()-normal.width()+grab,
                                   normal.left(),available.right()-grab));
            normal.moveTop(qBound(available.top(),normal.top(),
                                  qMax(available.top(),available.bottom()-60)));
        }
        setGeometry(normal);
        m_normalPlacement=normal;
    }
}
void FramelessWindow::prepareSavedPresentationGeometry(){
    if(isVisible() || !m_customChrome || !m_savedState.testFlag(Qt::WindowMaximized)
        || m_savedState.testFlag(Qt::WindowFullScreen) || m_preparationNormalGeometry.isValid())return;
    const auto *targetScreen=screen();
    if(!targetScreen)return;
    const QSize contentSize=targetScreen->availableGeometry().size();
    if(!contentSize.isValid())return;
    // The maximized shell lays out content inside the monitor work area.
    // Prepare that same layout while hidden, then let USER maximize from
    // the original placement so it owns the real HWND bounds and restore.
    m_preparationNormalGeometry=geometry();
    const int inset=shadowInset();
    resize(contentSize+QSize(2*inset,2*inset));
    m_outer->activate();
}
void FramelessWindow::showSavedState(){
    if(m_preparationNormalGeometry.isValid()){
        const QRect original=m_preparationNormalGeometry;
        m_preparationNormalGeometry={};
        setGeometry(original);
    }
    if(m_initialPlacementPending&&!m_normalPlacement.isValid()){
        if(auto *availableScreen=screen()){
            const QRect available=availableScreen->availableGeometry();
            move(available.x()+(available.width()-width())/2,available.y()+(available.height()-height())/2);
        }
    }
    m_initialPlacementPending=false;
    ensureNativeWindow();
    if(m_savedState.testFlag(Qt::WindowFullScreen))applyWindowState(Qt::WindowFullScreen);
    else if(m_savedState.testFlag(Qt::WindowMaximized))applyWindowState(Qt::WindowMaximized);
    else show();
}
void FramelessWindow::saveState(){
    if(m_stateKey.isEmpty())return;
    auto settings=RuntimePaths::windowSettings();settings.beginGroup(m_stateKey);
    QRect normal=isMaximized()||isFullScreen()||isMinimized()
        ?(m_normalPlacement.isValid()?m_normalPlacement:normalGeometry()):geometry();
    if(normal.isValid())settings.setValue("normalGeometry",normal);
    settings.setValue("state",int(windowState()&~Qt::WindowMinimized));
}
void FramelessWindow::toggleMaximized(){
    applyWindowState(isMaximized()?Qt::WindowNoState:Qt::WindowMaximized);
}
void FramelessWindow::showMaximized(){applyWindowState(Qt::WindowMaximized);}
void FramelessWindow::showNormal(){
    if(isMaximized()||isMinimized()||isFullScreen())applyWindowState(Qt::WindowNoState);
    else QWidget::showNormal();
}
void FramelessWindow::applyWindowState(Qt::WindowStates state){
    logWindowState("state-request",this);
    const auto diagnostics=qScopeGuard([this]{logWindowState("state-result",this);});
    QScopedValueRollback<bool> guard(m_stateTransition,true);
    if(!isMaximized()&&!isMinimized()&&!isFullScreen()&&state!=Qt::WindowNoState)
        m_normalPlacement=geometry();
    if(qEnvironmentVariableIsSet("WIDGETS_TRACE_FRAMES"))qInfo()<<"widgets-state-request"<<windowState()<<state;
#ifdef Q_OS_WIN
    if(state==Qt::WindowMaximized){
        traceWindowState("before-native-maximize",this);
        // Qt can emulate maximization for translucent frameless widgets by
        // changing geometry alone. Native caption dragging needs WS_MAXIMIZE
        // and the original WINDOWPLACEMENT, not a normal work-area-sized HWND.
        // QWidget defers hidden geometry commits until show. Commit through
        // its QWindow first so native placement does not retain the constructor
        // default when starting directly in a saved maximized state.
        if(!isVisible()&&windowHandle())windowHandle()->setGeometry(geometry());
        ShowWindow(reinterpret_cast<HWND>(winId()),SW_MAXIMIZE);
        traceWindowState("after-native-maximize",this);
        setWindowState(Qt::WindowMaximized);
        // Native ShowWindow does not clear QWidget's hidden flag or show its
        // child tree. Complete Qt visibility only after maximized geometry is set.
        setVisible(true);
        traceWindowState("after-qt-maximize",this);
        syncShell();
        update();
        return;
    }
    // Windows retains maximized WINDOWPLACEMENT across minimization. Restore
    // that placement through its native transition; Qt receives the resulting
    // size/state notifications. All application state entry points share this owner.
    if(state==Qt::WindowNoState&&(isMaximized()||isMinimized())){
        ShowWindow(reinterpret_cast<HWND>(winId()),SW_RESTORE);
        setWindowState(Qt::WindowNoState);
        if(m_normalPlacement.isValid())setGeometry(m_normalPlacement);
        setVisible(true);
        syncShell();update();
        return;
    }
#endif
    setWindowState(state);setVisible(true);
    if(state==Qt::WindowNoState&&m_normalPlacement.isValid())setGeometry(m_normalPlacement);
    if(qEnvironmentVariableIsSet("WIDGETS_TRACE_FRAMES"))qInfo()<<"widgets-state-result"<<windowState();
}
bool FramelessWindow::nativeEvent(const QByteArray &type,void *message,qintptr *result){
#ifdef Q_OS_WIN
    auto *msg=static_cast<MSG *>(message);
    if(msg&&msg->hwnd==reinterpret_cast<HWND>(internalWinId())){
        if(m_nativeSystemBorder){
            if(msg->message==WM_WINDOWPOSCHANGED&&m_composedResizeOutline){
                RECT client{};
                if(GetClientRect(msg->hwnd,&client))m_growthFill->clientSize(QSize(client.right,client.bottom));
            }
            if(msg->message==WM_SIZING&&msg->lParam&&!m_flatNativeFrame){
                RECT current{};
                const bool hasCurrent=GetWindowRect(msg->hwnd,&current)!=FALSE;
                const QRect previous(current.left,current.top,current.right-current.left,current.bottom-current.top);
                m_nativeLiveResize=true;
                const auto &next=*reinterpret_cast<const RECT *>(msg->lParam);
                m_growthProposedRect=QRect(next.left,next.top,next.right-next.left,next.bottom-next.top);
                if(m_growthFill&&hasCurrent){
                    m_growthFillVisible=m_growthFill->show(previous,m_growthProposedRect,systemResizeSurfaceColor(m_nativeResizeFill));
                    if(m_growthFillVisible){
                        const auto exposed=ResizeGrowthFill::exposedSurface(previous,m_growthProposedRect);
                        m_registeredWindow->setProperty("_frameGrowthRegion",QVariant::fromValue(exposed));
                        m_registeredWindow->setProperty("_frameGrowthClient",m_growthProposedRect);
                        ++m_nativeResizeStatistics[10];
                    }else m_registeredWindow->setProperty("_frameGrowthClient",QVariant{});
                }
            }else if(msg->message==WM_EXITSIZEMOVE||msg->message==WM_CANCELMODE||
                     msg->message==WM_CLOSE||(msg->message==WM_SHOWWINDOW&&!msg->wParam)){
                if(m_growthFillVisible)m_growthFill->hide();
                if(m_nativeLiveResize&&m_registeredWindow)m_registeredWindow->setProperty("_frameGrowthClient",QVariant{});
                m_nativeLiveResize=false;m_growthFillVisible=false;m_growthProposedRect={};
            }

            if(msg->message==WM_MOVING&&msg->lParam){
                m_nativeMoveInProgress=true;
                if(m_flatNativeFrame){
                    const RECT &next=*reinterpret_cast<const RECT *>(msg->lParam);
                    MONITORINFO monitor={sizeof(MONITORINFO)};
                    if(GetMonitorInfoW(MonitorFromRect(&next,MONITOR_DEFAULTTONEAREST),&monitor)){
                        const RECT &area=isFullScreen()?monitor.rcMonitor:monitor.rcWork;
                        if(next.left>area.left||next.top>area.top||next.right<area.right||next.bottom<area.bottom)
                            setNativeFrameFlat(false);
                    }
                }
            }else if(msg->message==WM_SIZE&&msg->wParam==SIZE_RESTORED&&!isFullScreen()){
                setNativeFrameFlat(false);
            }else if(msg->message==WM_EXITSIZEMOVE||msg->message==WM_CANCELMODE){
                m_nativeMoveInProgress=false;
            }
        }
        if(msg->message==WM_SIZING&&!m_resizingArrangedWindow){
            using Query=BOOL(WINAPI *)(HWND);
            static const auto arranged=reinterpret_cast<Query>(GetProcAddress(GetModuleHandleW(L"user32.dll"),"IsWindowArranged"));
            RECT current={};
            if(arranged&&arranged(msg->hwnd)&&GetWindowRect(msg->hwnd,&current)){
                m_resizingArrangedWindow=true;
                m_arrangedResizeOrigin=QRect(current.left,current.top,current.right-current.left,current.bottom-current.top);
            }
        }else if(msg->message==WM_EXITSIZEMOVE&&m_resizingArrangedWindow){
            m_resizingArrangedWindow=false;m_titleMoveAnchorY=-1;RECT current={};WINDOWPLACEMENT placement={sizeof(WINDOWPLACEMENT)};
            const auto monitor=MonitorFromWindow(msg->hwnd,MONITOR_DEFAULTTONEAREST);MONITORINFO info={sizeof(MONITORINFO)};
            if(GetWindowRect(msg->hwnd,&current)&&GetWindowPlacement(msg->hwnd,&placement)&&GetMonitorInfoW(monitor,&info)){
                const int tolerance=qMax(2,qRound(devicePixelRatioF()*8));
                const auto &origin=m_arrangedResizeOrigin;
                const bool left=origin.left()<=info.rcWork.left+tolerance&&current.left>origin.left()+1;
                const bool top=origin.top()<=info.rcWork.top+tolerance&&current.top>origin.top()+1;
                const bool right=origin.x()+origin.width()>=info.rcWork.right-tolerance&&current.right<origin.x()+origin.width()-1;
                const bool bottom=origin.y()+origin.height()>=info.rcWork.bottom-tolerance&&current.bottom<origin.y()+origin.height()-1;
                if(left||top||right||bottom){
                OffsetRect(&current,info.rcMonitor.left-info.rcWork.left,info.rcMonitor.top-info.rcWork.top);
                placement.rcNormalPosition=current;placement.showCmd=SW_SHOWNORMAL;
                if(SetWindowPlacement(msg->hwnd,&placement)){ShowWindow(msg->hwnd,SW_RESTORE);syncShell();update();}
                }
            }
        }else if(msg->message==WM_CANCELMODE){m_resizingArrangedWindow=false;m_titleMoveAnchorY=-1;
        }else if(msg->message==WM_NCLBUTTONDOWN){
            m_titleMoveAnchorY=-1;
            if(msg->wParam==HTCAPTION){
                RECT frame={};GetWindowRect(msg->hwnd,&frame);
                const qreal ratio=devicePixelRatioF();
                const QPointF press=QPointF(mapToGlobal(QPoint()))+QPointF(
                    (short(LOWORD(msg->lParam))-frame.left)/ratio,
                    (short(HIWORD(msg->lParam))-frame.top)/ratio);
                rememberTitleMoveAnchor(press);
            }
        }else if(msg->message==WM_MOVING&&msg->lParam&&m_titleMoveAnchorY>=0&&!IsZoomed(msg->hwnd)){
            // Windows' restored caption metrics do not describe our client-side
            // title bar. Keep the original visible-title anchor for every entry.
            auto *frame=reinterpret_cast<RECT *>(msg->lParam);
            const LONG height=frame->bottom-frame->top;
            frame->top=msg->pt.y-qRound((m_titleMoveAnchorY+shadowInset())*devicePixelRatioF());
            frame->bottom=frame->top+height;*result=TRUE;return true;
        }else if(msg->message==WM_EXITSIZEMOVE||msg->message==WM_CANCELMODE||
                 msg->message==WM_LBUTTONUP||msg->message==WM_NCLBUTTONUP){
            m_titleMoveAnchorY=-1;
        }
    }
    if(msg&&msg->hwnd==reinterpret_cast<HWND>(internalWinId())&&m_titleMenuAction){
        if(msg->message==WM_NCRBUTTONUP&&msg->wParam==HTCAPTION){
            RECT bounds={};GetWindowRect(msg->hwnd,&bounds);
            const QPoint physical(short(LOWORD(msg->lParam))-bounds.left,short(HIWORD(msg->lParam))-bounds.top);
            const qreal ratio=devicePixelRatioF();
            showTitleSystemMenu(mapToGlobal(QPoint(qRound(physical.x()/ratio),qRound(physical.y()/ratio))));
            *result=0;return true;
        }
        if(msg->message==WM_RBUTTONUP){
            const qreal ratio=devicePixelRatioF();
            const auto position=mapToGlobal(QPoint(qRound(short(LOWORD(msg->lParam))/ratio),qRound(short(HIWORD(msg->lParam))/ratio)));
            if(isTitleCaption(position)){showTitleSystemMenu(position);*result=0;return true;}
        }
        if(msg->message==WM_SYSCOMMAND&&((msg->wParam&0xfff0)==SC_MOUSEMENU||
           ((msg->wParam&0xfff0)==SC_KEYMENU&&msg->lParam==VK_SPACE))){
            showTitleSystemMenu(m_titleBar->mapToGlobal(QPoint(0,m_titleBar->height())));
            *result=0;return true;
        }
    }
    if(msg&&msg->message==WM_SHOWWINDOW&&msg->wParam&&m_customChrome)
        requestPresentationFrame();
    if(msg&&m_customChrome&&!m_externalShadow&&m_registeredWindow&&isVisible()
        &&msg->hwnd==reinterpret_cast<HWND>(internalWinId())&&msg->lParam){
        if(msg->message==WM_WINDOWPOSCHANGING){
            const auto *position=reinterpret_cast<const WINDOWPOS *>(msg->lParam);RECT client={};POINT origin={};

            if(m_nativeResizeStatisticsActive&&!(position->flags&SWP_NOSIZE))++m_nativeResizeStatistics[0];
            m_nativeClientBeforeResize=(!(position->flags&SWP_NOSIZE)&&GetClientRect(msg->hwnd,&client)&&ClientToScreen(msg->hwnd,&origin))
                ?QRect(origin.x,origin.y,client.right-client.left,client.bottom-client.top):QRect();
            m_nativeResizeEdgeColors.fill(CLR_INVALID);
            if(m_nativeClientBeforeResize.width()>5&&m_nativeClientBeforeResize.height()>5){
                RECT frame{};
                if(GetWindowRect(msg->hwnd,&frame)){
                    const int x=(position->flags&SWP_NOMOVE)?frame.left:position->x;
                    const int y=(position->flags&SWP_NOMOVE)?frame.top:position->y;
                    const bool growsRightInClient=m_nativeSystemBorder&&position->cx>frame.right-frame.left;
                    const bool growsDownInClient=m_nativeSystemBorder&&position->cy>frame.bottom-frame.top;
                    const bool edges[]={x<frame.left,x+position->cx>frame.right||growsRightInClient,
                        y<frame.top,y+position->cy>frame.bottom||growsDownInClient};
                    if(edges[0]||edges[1]||edges[2]||edges[3])if(HDC dc=GetDC(msg->hwnd)){
                        const int w=m_nativeClientBeforeResize.width(),h=m_nativeClientBeforeResize.height();
                        const POINT points[]={{2,h/2},{w-3,h/2},{w/2,2},{w/2,h-3}};
                        for(int i=0;i<4;++i)if(edges[i]){
                            m_nativeResizeEdgeColors[i]=quint32(GetPixel(dc,points[i].x,points[i].y));
                            if(m_nativeResizeStatisticsActive&&m_nativeResizeEdgeColors[i]!=CLR_INVALID)
                                m_nativeResizeObservedEdgeColors[i]=m_nativeResizeEdgeColors[i];
                        }
                        ReleaseDC(msg->hwnd,dc);
                    }
                }
            }
        }else if(msg->message==WM_WINDOWPOSCHANGED){
            const QRect previous=std::exchange(m_nativeClientBeforeResize,QRect());
            const auto *position=reinterpret_cast<const WINDOWPOS *>(msg->lParam);
            if(m_nativeResizeStatisticsActive&&!(position->flags&SWP_NOSIZE))++m_nativeResizeStatistics[1];
            RECT client={};POINT origin={};
            if(!(position->flags&SWP_NOSIZE)&&previous.isValid()&&m_nativeResizeFill.isValid()
                &&GetClientRect(msg->hwnd,&client)&&ClientToScreen(msg->hwnd,&origin)){
                const int w=client.right-client.left,h=client.bottom-client.top;
                const QRect current(origin.x,origin.y,w,h);
                const qreal ratio=devicePixelRatioF();
                // A native one-pixel resize can round to the existing QWidget
                // size and therefore emit no Qt resize/repaint. Refresh only
                // the existing clipped outline before the native commit returns.
                if(!m_nativeSystemBorder&&m_cornerClip&&!m_nativeOutlineRepainting
                    &&current.size()!=previous.size()&&ratio>0
                    &&QSize(qRound(w/ratio),qRound(h/ratio))==size()){
                    QScopedValueRollback<bool> guard(m_nativeOutlineRepainting,true);
                    m_cornerClip->repaint();
                }
                QRect overlap=current.intersected(previous);
                if(m_nativeSystemBorder&&m_nativeLiveResize)
                    overlap=previous.adjusted(1,1,-1,-1).intersected(current.adjusted(1,1,-1,-1));
                if(m_nativeResizeStatisticsActive&&(w>previous.width()||h>previous.height())){
                    ++m_nativeResizeStatistics[2];
                    if(overlap.isEmpty())++m_nativeResizeStatistics[7];
                }
                if(w>2&&h>2&&(w>previous.width()||h>previous.height())&&!overlap.isEmpty()){
                    if(HDC dc=GetDC(msg->hwnd)){
                        // With a compositor-owned border the entire client belongs to
                        // the content, including its last physical row and column.
                        const int inset=1;
                        const int xEnd=w-inset,yEnd=h-inset;
                        const int left=qBound(inset,overlap.left()-origin.x,xEnd),top=qBound(inset,overlap.top()-origin.y,yEnd);
                        const int right=qBound(inset,overlap.right()+1-origin.x,xEnd),bottom=qBound(inset,overlap.bottom()+1-origin.y,yEnd);
                        const RECT bands[]={{inset,inset,xEnd,top},{inset,bottom,xEnd,yEnd},{inset,top,left,bottom},{right,top,xEnd,bottom}};
                        const int bandEdges[]={2,3,0,1};
                        const COLORREF fallback=RGB(m_nativeResizeFill.red(),m_nativeResizeFill.green(),m_nativeResizeFill.blue());
                        const auto edgeColor=[&](int edge){const auto color=m_nativeResizeEdgeColors[edge];
                            return color==CLR_INVALID?fallback:COLORREF(color);};
                        const auto paint=[&](const RECT &rect,COLORREF color){
                            if(m_nativeResizeStatisticsActive)++m_nativeResizeStatistics[4];
                            if(!fillNativeResizeRect(dc,rect,color)){
                                if(m_nativeResizeStatisticsActive)++m_nativeResizeStatistics[5];
                                static bool loggedFailure=false;
                                if(!loggedFailure){
                                    loggedFailure=true;
                                    qWarning("window-resize opaque transfer failed; using GDI brush fallback");
                                }
                                const COLORREF old=SetDCBrushColor(dc,color);
                                FillRect(dc,&rect,static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
                                SetDCBrushColor(dc,old);
                            }
                        };
                        for(int i=0;i<4;++i)if(bands[i].left<bands[i].right&&bands[i].top<bands[i].bottom){
                            paint(bands[i],edgeColor(bandEdges[i]));
                        }
                        if(!m_nativeSystemBorder){
                            // Without a DWM-owned contour, the existing Qt outline
                            // still belongs to the old client bounds until repaint.
                            // Retire its displaced pixels and draw the same opaque
                            // composite at the new physical edge for this interval.
                            const QRect inner(1,1,w-2,h-2);
                            const QRect old(previous.x()-origin.x,previous.y()-origin.y,previous.width(),previous.height());
                            const QRect displaced[]={
                                QRect(old.left(),old.top(),1,old.height()),QRect(old.right(),old.top(),1,old.height()),
                                QRect(old.left(),old.top(),old.width(),1),QRect(old.left(),old.bottom(),old.width(),1)};
                            for(int i=0;i<4;++i){
                                const QRect clipped=displaced[i].intersected(inner);
                                if(!clipped.isEmpty()){
                                    const RECT rect={clipped.left(),clipped.top(),clipped.right()+1,clipped.bottom()+1};
                                    paint(rect,edgeColor(i));
                                }
                            }
                            const COLORREF outlineColor=RGB(m_nativeResizeOutline.red(),m_nativeResizeOutline.green(),m_nativeResizeOutline.blue());
                            const RECT outline[]={{0,0,w,1},{0,h-1,w,h},{0,1,1,h-1},{w-1,1,w,h-1}};
                            for(const auto &edge:outline)paint(edge,outlineColor);
                        }
                        ReleaseDC(msg->hwnd,dc);
                    }else if(m_nativeResizeStatisticsActive)++m_nativeResizeStatistics[3];
                }
            }else if(m_nativeResizeStatisticsActive&&!(position->flags&SWP_NOSIZE))++m_nativeResizeStatistics[6];
        }
    }
    if(msg&&(msg->message==WM_WINDOWPOSCHANGING||msg->message==WM_WINDOWPOSCHANGED||
             msg->message==WM_SIZE||msg->message==WM_SYSCOMMAND))traceWindowState("native-event",this,msg);
    static const bool traceNative=qEnvironmentVariableIsSet("WIDGETS_TRACE_FRAMES");
    if(msg&&m_customChrome&&!m_externalShadow&&msg->hwnd==reinterpret_cast<HWND>(internalWinId())){
        if(msg->message==WM_ENTERSIZEMOVE){
            m_resizeDiagnosticMessages=0;m_nativeResizeEdgeColors.fill(CLR_INVALID);
            m_nativeResizeObservedEdgeColors.fill(CLR_INVALID);m_nativeResizeStatistics.fill(0);
            m_nativeResizeStatisticsActive=true;
        }
        if(msg->message==WM_CANCELMODE){
            m_nativeResizeStatisticsActive=false;
        }
        if(m_nativeResizeStatisticsActive&&msg->message==WM_PAINT)++m_nativeResizeStatistics[8];
        if(m_nativeResizeStatisticsActive&&msg->message==WM_ERASEBKGND)++m_nativeResizeStatistics[9];
        if(msg->message==WM_ENTERSIZEMOVE||msg->message==WM_EXITSIZEMOVE){
            RECT client={};GetClientRect(msg->hwnd,&client);
            COLORREF actualBorder=0;const HRESULT status=DwmGetWindowAttribute(msg->hwnd,34,&actualBorder,sizeof(actualBorder));
            const QColor content=nativeWindowContentColor();const COLORREF requested=m_flatNativeFrame?COLORREF(0xfffffffe):nativeWindowBorderColor();
            qInfo().nospace()<<"window-resize-colors phase="<<(msg->message==WM_ENTERSIZEMOVE?"begin":"end")
                <<" client="<<(client.right-client.left)<<"x"<<(client.bottom-client.top)
                <<" qt="<<width()<<"x"<<height()<<" content="<<content.name(QColor::HexRgb)
                <<" requested-border=0x"<<Qt::hex<<quint32(requested)<<" actual-border=0x"<<quint32(actualBorder)
                <<" border-status=0x"<<quint32(status)<<Qt::dec<<" trace="<<traceNative;
            if(msg->message==WM_EXITSIZEMOVE)
                qInfo().nospace()<<"window-resize-edge-samples left=0x"<<Qt::hex<<m_nativeResizeEdgeColors[0]
                    <<" right=0x"<<m_nativeResizeEdgeColors[1]<<" top=0x"<<m_nativeResizeEdgeColors[2]
                    <<" bottom=0x"<<m_nativeResizeEdgeColors[3]<<Qt::dec;
            if(msg->message==WM_EXITSIZEMOVE){
                m_nativeResizeStatisticsActive=false;
                qInfo().nospace()<<"window-resize-summary changing="<<m_nativeResizeStatistics[0]
                    <<" changed="<<m_nativeResizeStatistics[1]<<" growth="<<m_nativeResizeStatistics[2]
                    <<" dc-failed="<<m_nativeResizeStatistics[3]<<" rects="<<m_nativeResizeStatistics[4]
                    <<" transfer-failed="<<m_nativeResizeStatistics[5]<<" geometry-skipped="<<m_nativeResizeStatistics[6]
                    <<" overlap-empty="<<m_nativeResizeStatistics[7]<<" paint="<<m_nativeResizeStatistics[8]
                    <<" fill-commits="<<m_nativeResizeStatistics[10]<<" fill-receipts="<<m_nativeResizeStatistics[11]<<" erase="<<m_nativeResizeStatistics[9]<<" observed-left=0x"<<Qt::hex<<m_nativeResizeObservedEdgeColors[0]
                    <<" observed-right=0x"<<m_nativeResizeObservedEdgeColors[1]<<" observed-top=0x"<<m_nativeResizeObservedEdgeColors[2]
                    <<" observed-bottom=0x"<<m_nativeResizeObservedEdgeColors[3]<<Qt::dec;
            }
        }
        if(traceNative&&m_resizeDiagnosticMessages<64&&(msg->message==WM_SIZING||msg->message==WM_WINDOWPOSCHANGED||
            msg->message==WM_SIZE||msg->message==WM_ERASEBKGND||msg->message==WM_PAINT)){
            ++m_resizeDiagnosticMessages;
            RECT client={};GetClientRect(msg->hwnd,&client);
            qInfo()<<"window-resize-message"<<m_resizeDiagnosticMessages<<Qt::hex<<msg->message<<Qt::dec
                <<"client"<<client.right-client.left<<client.bottom-client.top<<"qt"<<size()
                <<"backing-store"<<(backingStore()?backingStore()->size():QSize());
        }
    }
    if(traceNative&&msg&&(msg->message==WM_LBUTTONDOWN||msg->message==WM_NCLBUTTONDOWN||msg->message==WM_NCLBUTTONDBLCLK
        ||msg->message==WM_ENTERSIZEMOVE||msg->message==WM_EXITSIZEMOVE||msg->message==WM_CAPTURECHANGED))
        qInfo()<<"widgets-native-gesture"<<Qt::hex<<msg->message<<msg->wParam<<msg->lParam;
    if(msg&&msg->message==WM_WINDOWPOSCHANGED&&msg->lParam&&m_customChrome&&m_registeredWindow
        &&msg->hwnd==reinterpret_cast<HWND>(internalWinId())){
        const auto *position=reinterpret_cast<const WINDOWPOS *>(msg->lParam);
        if(!(position->flags&SWP_NOZORDER))WindowServices::instance()->shadows.stackNativeShadow(m_registeredWindow);
        if((position->flags&SWP_NOSIZE)&&!(position->flags&SWP_NOMOVE)&&isVisible()&&!isMinimized())
            WindowServices::instance()->shadows.syncNativeShadowPosition(m_registeredWindow);
        if(!(position->flags&SWP_NOSIZE)&&isVisible()&&!isMinimized()&&!isMaximized()&&!isFullScreen()){
            WindowServices::instance()->shadows.contractNativeShadowToCommittedBounds(m_registeredWindow);
            RECT client={};if(GetClientRect(msg->hwnd,&client)&&QSize(client.right-client.left,client.bottom-client.top)!=m_presentedNativeSize){
                m_presentedNativeSize={};m_registeredWindow->setProperty("_frameBackingStoreSubmittedSize",QVariant{});
            }
        }
    }
    if(msg&&m_customChrome&&m_registeredWindow&&msg->hwnd==reinterpret_cast<HWND>(internalWinId())
        &&((msg->message==WM_ACTIVATE&&LOWORD(msg->wParam)!=WA_INACTIVE)||(msg->message==WM_NCACTIVATE&&msg->wParam)))
        WindowServices::instance()->shadows.stackNativeShadow(m_registeredWindow);
    if(!m_stateTransition&&msg&&msg->message==WM_SYSCOMMAND&&msg->hwnd==reinterpret_cast<HWND>(internalWinId())){
        const auto command=msg->wParam&0xfff0;
        if(command==SC_MINIMIZE)prepareSuspension();
        if(command==SC_MAXIMIZE&&!isMaximized()){applyWindowState(Qt::WindowMaximized);*result=0;return true;}
        if(command==SC_RESTORE&&isMaximized()&&!isMinimized()){applyWindowState(Qt::WindowNoState);*result=0;return true;}
    }
#endif
    return QWidget::nativeEvent(type,message,result);
}
void FramelessWindow::restoreFromMinimized(){
    // Reconcile QWidget state before mapping a hidden tray window. Mapping
    // with the old Minimized bit can send the HWND straight back to the taskbar.
    const auto restored=windowState()&~Qt::WindowMinimized;
#ifdef Q_OS_WIN
    HWND hwnd=reinterpret_cast<HWND>(internalWinId());
    const bool iconic=hwnd&&IsIconic(hwnd);
    if(!isMinimized()&&!iconic)return;
    QScopedValueRollback<bool> guard(m_stateTransition,true);
    if(isHidden()&&iconic)QWidget::showMinimized();
    if(hwnd&&IsIconic(hwnd)){
        SendMessageW(hwnd,WM_SYSCOMMAND,SC_RESTORE,0);
        if(isVisible()&&!isMinimized()&&!IsIconic(hwnd))return;
    }
#else
    if(!isMinimized())return;
    if(isHidden())setWindowState(restored);
#endif
    applyWindowState(restored);
}
void FramelessWindow::prepareSuspension(){
    if(m_suspensionPrepared||!isVisible()||isMinimized())return;
    m_suspensionPrepared=true;
    emit presentationAboutToSuspend();
    if(!isMaximized()&&!isFullScreen())m_normalPlacement=geometry();
    m_titleBar->resetTransientState();
    // The shell caches the last submitted surface, not the next queued repaint.
    m_titleBar->repaint();
#ifdef Q_OS_WIN
    if(m_registeredWindow)WindowServices::instance()->shadows.destroyNativeShadow(m_registeredWindow);
    BOOL composition=FALSE;
    if(SUCCEEDED(DwmIsCompositionEnabled(&composition))&&composition)DwmFlush();
#endif
}
void FramelessWindow::hideToTray(){
    prepareSuspension();
#ifdef Q_OS_WIN
    if(m_nativeSystemBorder){
        const BOOL disabled=FALSE;
        const auto status=DwmSetWindowAttribute(reinterpret_cast<HWND>(internalWinId()),
            DWMWA_TRANSITIONS_FORCEDISABLED,&disabled,sizeof(disabled));
        qInfo()<<"window-hide-to-tray"<<"transitions-status"<<Qt::hex<<quint32(status);
    }
#endif
    hide();
}
void FramelessWindow::showPreparedFromTray(){
#ifdef Q_OS_WIN
    const HWND hwnd=reinterpret_cast<HWND>(internalWinId());
    BOOL cloak=TRUE;
    const bool cloaked=m_nativeSystemBorder&&hwnd&&SUCCEEDED(DwmSetWindowAttribute(hwnd,DWMWA_CLOAK,&cloak,sizeof(cloak)));
#endif
    show();
#ifdef Q_OS_WIN
    if(cloaked){
        repaint();
        if(auto *store=backingStore();store&&store->size()==size()&&m_registeredWindow){
            store->flush(QRegion(rect()),m_registeredWindow);
            GdiFlush();
        }
        DwmFlush();
        cloak=FALSE;
        const auto status=DwmSetWindowAttribute(hwnd,DWMWA_CLOAK,&cloak,sizeof(cloak));
        qInfo()<<"window-tray-first-frame"<<"uncloak-status"<<Qt::hex<<quint32(status);
    }
#endif
}
void FramelessWindow::showMinimized(){
    prepareSuspension();ensureNativeWindow();
    // A native-owned independent child keeps Qt's established destination
    // semantics; the shell command otherwise animates toward its owner.
    if(m_registeredWindow&&m_registeredWindow->transientParent()){QWidget::showMinimized();return;}
    if(!m_native->showMinimizedNative())QWidget::showMinimized();
}
void FramelessWindow::requestPresentationFrame(){
    if(m_presentationFrameQueued)return;
    m_presentationFrameQueued=true;
    QMetaObject::invokeMethod(this,[this]{
        m_presentationFrameQueued=false;
        if(isVisible()&&!isMinimized()&&updatesEnabled()&&windowHandle()){
            // Qt retains dirty regions while unmapped. UpdateLater can regard
            // them as already pending; UpdateNow must commit after exposure.
            if(windowHandle()->isExposed())repaint();
#ifdef Q_OS_WIN
            else if(IsWindowVisible(reinterpret_cast<HWND>(internalWinId())))
                // A remapped layered HWND can retain valid native pixels but
                // no WM_PAINT region. Let QPA observe the new exposure first.
                InvalidateRect(reinterpret_cast<HWND>(internalWinId()),nullptr,FALSE);
#endif
        }
    },Qt::QueuedConnection);
}
void FramelessWindow::toggleFullScreen(){
    if(isFullScreen())applyWindowState(m_beforeFullScreen);
    else{m_beforeFullScreen=windowState()&~Qt::WindowMinimized;applyWindowState(Qt::WindowFullScreen);}
}
void FramelessWindow::setPinned(bool pinned){
    if(m_pinned==pinned)return;
    m_pinned=pinned;m_titleBar->setPinned(pinned);ensureNativeWindow();
#ifdef Q_OS_WIN
    WindowServices::instance()->hierarchy.setNativeTopmost(m_registeredWindow,pinned);
#elif defined(FRAMELESS_NATIVE_HAS_X11_SHAPE)
    if(auto *display=sharedXDisplay()){
        XEvent event={};event.xclient.type=ClientMessage;event.xclient.window=winId();event.xclient.message_type=XInternAtom(display,"_NET_WM_STATE",False);event.xclient.format=32;
        event.xclient.data.l[0]=pinned?1:0;event.xclient.data.l[1]=XInternAtom(display,"_NET_WM_STATE_ABOVE",False);event.xclient.data.l[3]=1;
        XSendEvent(display,DefaultRootWindow(display),False,SubstructureNotifyMask|SubstructureRedirectMask,&event);XFlush(display);
    }
#endif
    if(m_presentedSize==size())syncShadowPresentation();
}
int FramelessWindow::shadowInset() const{
#ifdef Q_OS_WIN
    return 0;
#else
    if(!m_customChrome||isMaximized()||isFullScreen())return 0;
#if defined(FRAMELESS_NATIVE_HAS_X11_SHAPE)
    // 没合成器时（Xvfb、无合成器的 X11）半透明阴影没地方合成：
    // 以前留着 38px inset 不画阴影、整窗填底色，结果弹窗外面围着
    // 一圈实心深色黑框（CC 2026-12-11 两次截图指出）。现在 inset
    // 直接给 0，窗口就等于内容本身大小，边缘就是内容边缘，后面
    // 主窗口正常露出来。真实 Linux 桌面有合成器，阴影照常；
    // Windows 上 inset 本来就是 0，不受影响。
    if(!x11CompositorRunning())return 0;
#endif
    return 38;
#endif
}
void FramelessWindow::ensureNativeWindow(){
    if(m_registeredWindow)return;
    winId();
    m_registeredWindow=windowHandle();
    if(!m_registeredWindow)return;
    m_registeredWindow->installEventFilter(this);
#ifdef Q_OS_WIN
    if(m_externalShadow)m_registeredWindow->setProperty("_frameTrackBackingStoreSubmit",true);
    else if(m_customChrome)m_registeredWindow->setProperty("_frameSynchronizeSystemResize",true);
#endif
    QWindow *parent=m_logicalParent?m_logicalParent->windowHandle():nullptr;
    WindowServices::instance()->hierarchy.registerWindow(m_registeredWindow,parent);
    connect(m_registeredWindow,&QWindow::screenChanged,this,[this](QScreen *){syncShell();});
#ifdef FRAMELESS_NATIVE_HAS_X11_SHAPE
    if(m_customChrome&&QGuiApplication::platformName()=="xcb"){
        m_linuxCsd=new LinuxCsdState(m_registeredWindow,this);
        m_registeredWindow->setProperty("qwk-system-move-handler",QVariant::fromValue<QObject *>(m_linuxCsd));
        connect(m_linuxCsd,&LinuxCsdState::nativeSystemMoveActiveChanged,this,[this]{m_titleBar->setNativeInteractionActive(m_linuxCsd->active());syncShell();});
        connect(m_linuxCsd,&LinuxCsdState::nativeSystemMoveFinished,this,[this]{syncShell();});
    }
#endif
#ifdef Q_OS_WIN
    m_nativeResizeFill=nativeWindowContentColor();m_native->setShellBackgroundColor(m_nativeResizeFill);
    const COLORREF resizeOutline=nativeWindowBorderColor();
    m_nativeResizeOutline=QColor(GetRValue(resizeOutline),GetGValue(resizeOutline),GetBValue(resizeOutline));
    // Keep native geometry synchronization, but do not hard-clip alpha edges.
    m_native->setCornerRadius(0);m_native->setTitleBarHeight(m_titleBar->height());m_native->setCustomShadowEnabled(m_externalShadow);
    m_native->setHostHwnd(QString::number(quintptr(winId())));m_native->setFilterEnabled(m_customChrome);
    HWND hwnd=reinterpret_cast<HWND>(winId());
    if(qEnvironmentVariableIsSet("WIDGETS_TRACE_FRAMES"))qInfo()<<"widgets-native-surface"<<m_registeredWindow->surfaceType()<<Qt::hex<<GetWindowLongPtrW(hwnd,GWL_EXSTYLE);
    if(m_nativeSystemBorder&&!SetWindowSubclass(hwnd,retainClientOnResize,1,reinterpret_cast<DWORD_PTR>(&m_nativeLiveResize)))
        qWarning("window-resize valid-rect hook unavailable");
    const DWORD policy=2;DwmSetWindowAttribute(hwnd,2,&policy,sizeof(policy));
    const MARGINS margins=m_externalShadow?MARGINS{0,0,0,0}:MARGINS{1,1,1,1};DwmExtendFrameIntoClientArea(hwnd,&margins);
    const DWORD corners=m_externalShadow?1:2;DwmSetWindowAttribute(hwnd,33,&corners,sizeof(corners));
    if(m_nativeSystemBorder){
        m_growthFill=ResizeGrowthFill::create(hwnd);
        syncNativeContour();
    }else{
        const COLORREF border=m_customChrome&&!m_externalShadow?resizeOutline:COLORREF(0xfffffffe);
        DwmSetWindowAttribute(hwnd,34,&border,sizeof(border));
    }
#endif
}
#ifdef Q_OS_WIN
void FramelessWindow::syncNativeContour(){
    const HWND hwnd=reinterpret_cast<HWND>(internalWinId());
    const auto outline=nativeWindowBorderColor();
    m_composedResizeOutline=m_growthFill&&!m_flatNativeFrame&&
        m_growthFill->outline(outline,true,Theme::windowCornerRadius*devicePixelRatioF());
    const COLORREF border=systemFrameStroke(m_flatNativeFrame,m_composedResizeOutline,outline,m_nativeResizeFill);
    if(FAILED(DwmSetWindowAttribute(hwnd,34,&border,sizeof(border))))m_composedResizeOutline=false;
    if(m_growthFill&&!m_composedResizeOutline)m_growthFill->outline(0,false);
}
void FramelessWindow::setNativeFrameFlat(bool flat){
    if(!m_nativeSystemBorder||flat==m_flatNativeFrame)return;
    const HWND hwnd=reinterpret_cast<HWND>(internalWinId());
    const int extent=flat?0:1;
    const MARGINS margins={extent,extent,extent,extent};
    if(flat&&m_growthFillVisible){m_growthFill->hide();m_growthFillVisible=false;}
    m_flatNativeFrame=flat;
    const auto marginsStatus=DwmExtendFrameIntoClientArea(hwnd,&margins);
    syncNativeContour();
    qInfo()<<"window-native-perimeter"<<"flat"<<flat<<"moving"<<m_nativeMoveInProgress
           <<"margins-status"<<Qt::hex<<quint32(marginsStatus)<<"composed-contour"<<m_composedResizeOutline;
}
#endif
void FramelessWindow::syncShell(){
    if(m_syncing)return;QScopedValueRollback<bool> guard(m_syncing,true);
    ensureNativeWindow();
    int inset=shadowInset();m_outer->setContentsMargins(inset,inset,inset,inset);
    if(m_registeredWindow)m_registeredWindow->setProperty("qwk-frame-margins",QVariant::fromValue(QMargins(inset,inset,inset,inset)));
    m_titleBar->setMaximized(isMaximized());
#ifdef Q_OS_WIN
    if(m_nativeSystemBorder&&!m_nativeMoveInProgress)
        setNativeFrameFlat(isFullScreen()||IsZoomed(reinterpret_cast<HWND>(internalWinId())));
    if(m_customChrome&&m_externalShadow&&isMaximized()&&!isMinimized()&&!isFullScreen()){
        HWND hwnd=reinterpret_cast<HWND>(winId());
        RECT frame={};MONITORINFO monitor={};monitor.cbSize=sizeof(monitor);
        if(!IsIconic(hwnd)&&GetWindowRect(hwnd,&frame)&&GetMonitorInfoW(MonitorFromWindow(hwnd,MONITOR_DEFAULTTONEAREST),&monitor)){
            // Native maximization retains invisible resize handles outside the
            // work area. Keep the alpha backing store whole-HWND, but place the
            // content inside the visible work area instead of clipping its UI.
            const qreal dpr=devicePixelRatioF();const RECT &work=monitor.rcWork;
            m_outer->setContentsMargins(qMax(0,qRound((work.left-frame.left)/dpr)),
                qMax(0,qRound((work.top-frame.top)/dpr)),
                qMax(0,qRound((frame.right-work.right)/dpr)),
                qMax(0,qRound((frame.bottom-work.bottom)/dpr)));
        }
    }
    m_native->setMaximized(isMaximized());m_native->setFullScreen(isFullScreen());
    auto &shadows=WindowServices::instance()->shadows;
    bool snapped=m_registeredWindow&&shadows.isSnapped(m_registeredWindow);
    m_native->setSnapped(snapped);
    syncShadowPresentation();
#elif defined(FRAMELESS_NATIVE_HAS_X11_SHAPE)
    if(m_customChrome&&m_registeredWindow){
        if(m_linuxCsd)m_linuxCsd->setGtkFrameExtents(inset,inset,inset,inset);
        else setGtkFrameExtentsForWindow(m_registeredWindow,QMargins(inset,inset,inset,inset),devicePixelRatioF());
        setX11NormalWindowTypeForDesktop(m_registeredWindow);
        if(auto *display=sharedXDisplay()){
            // Qt's resize is not necessarily committed when a second X11
            // connection reads server geometry. Shape coordinates follow the
            // same logical geometry being submitted, not that stale snapshot.
            const auto actual=nativeSizePx(size(),devicePixelRatioF());
            const int margin=nativePx(inset,devicePixelRatioF());
            XRectangle input=makeRect(margin,margin,qMax(0,actual.width()-margin*2),qMax(0,actual.height()-margin*2));
            if(canUseX11Shape())XShapeCombineRectangles(display,winId(),ShapeInput,0,0,&input,1,ShapeSet,Unsorted);
            XFlush(display);
        }
    }
#endif
    // Insets and the final corner/outline pass must describe the same frame.
    // Do not leave layout activation queued until after a state-change paint.
    m_outer->activate();
    updateBodyMask();
#ifndef Q_OS_WIN
    update(); // Inline shadows belong to this widget's backing store.
#endif
}
void FramelessWindow::syncPresentedShadowStack(){
#ifdef Q_OS_WIN
    if(!m_registeredWindow||m_presentedSize!=size())return;
    RECT client={};
    // Stack-only commits reuse the cached layer, never speculative resize pixels.
    if(GetClientRect(reinterpret_cast<HWND>(internalWinId()),&client)
        &&QSize(client.right-client.left,client.bottom-client.top)==m_presentedNativeSize)
        WindowServices::instance()->shadows.stackNativeShadow(m_registeredWindow);
#endif
}
void FramelessWindow::commitPresentedFrame(QSize logicalSize,QSize nativeSize){
#ifdef Q_OS_WIN
    if(logicalSize!=size())return;
    if(nativeSize.isValid()){
        RECT current={};
        if(!GetClientRect(reinterpret_cast<HWND>(internalWinId()),&current)
            ||QSize(current.right-current.left,current.bottom-current.top)!=nativeSize)return;
        m_presentedNativeSize=nativeSize;
    }
    m_presentedSize=logicalSize;syncShadowPresentation();
#else
    Q_UNUSED(logicalSize);Q_UNUSED(nativeSize);
#endif
}
void FramelessWindow::syncShadowPresentation(){
#ifdef Q_OS_WIN
    if(!m_externalShadow||!m_registeredWindow)return;
    auto &shadows=WindowServices::instance()->shadows;
    if(m_suspensionPrepared){
        // The native shadow owner handles the minimize transition and retires
        // its layer after the system-duration fade, including hide-to-tray.
        m_presentedNativeSize={};
        m_registeredWindow->setProperty("_frameBackingStoreSubmittedSize",QVariant{});return;
    }
    if(!isVisible()||isMinimized()){
        // Retire the separate layer at the same presentation boundary for
        // taskbar and tray paths. A restored frame gets one fresh opening fade.
        shadows.destroyNativeShadow(m_registeredWindow);m_presentedNativeSize={};
        m_registeredWindow->setProperty("_frameBackingStoreSubmittedSize",QVariant{});return;
    }
    const bool eligible=!isMaximized()&&!isFullScreen()&&!shadows.isSnapped(m_registeredWindow);
    if(eligible){
        // Enabling and disabling share the same settlement owner. A normal
        // window may publish only geometry whose content has already committed;
        // mapping or a sizing proposal must never show the shadow first.
        RECT client={};
        if(!updatesEnabled()||m_presentedSize!=size()
            ||!GetClientRect(reinterpret_cast<HWND>(internalWinId()),&client)
            ||QSize(client.right-client.left,client.bottom-client.top)!=m_presentedNativeSize)return;
    }
    shadows.setNativeShadow(m_registeredWindow,eligible,
        QUrl("qrc:/ui_runtime/resources/window_shadow.png"),38,Theme::windowShadowOpacity(),Theme::windowCornerRadius,Theme::background);
    // Native sizing proposals are not presented frames. The Widgets owner
    // explicitly publishes shadow geometry after its backing store is flushed.
    shadows.setNativeShadowSyncSuspended(m_registeredWindow,true);
#endif
}
bool FramelessWindow::event(QEvent *event){
    const bool trace=Theme::frameDiagnosticsEnabled();
    const bool frame=event->type()==QEvent::UpdateRequest;
#ifdef Q_OS_WIN
    QSize nativeSize;
    if(frame&&m_externalShadow&&isVisible()&&!isMinimized()){
        RECT client={};
        if(GetClientRect(reinterpret_cast<HWND>(internalWinId()),&client)){
            nativeSize=QSize(client.right-client.left,client.bottom-client.top);
            // Fractional DPI can change the native surface without a QWidget
            // resize. A viewport-only update must not seed the resized layer.
            if(nativeSize!=m_presentedNativeSize)update();
        }
    }
#endif
    QElapsedTimer elapsed;
    if(trace){
        if(event->type()==QEvent::Resize)m_resizeLatency.start();
        if(frame)elapsed.start();
    }
    const bool result=QWidget::event(event);

    const qint64 contentNs=trace&&frame?elapsed.nsecsElapsed():0;
#ifdef Q_OS_WIN
    if(frame&&m_registeredWindow&&m_presentedSize!=size()&&backingStore()&&backingStore()->size()==size()){
        // Qt can flush the final native size before its logical resize event.
        // Reconcile that same receipt after the matching backing-store frame;
        // an unchanged property value will not emit another notification.
        const auto submitted=m_registeredWindow->property("_frameBackingStoreSubmittedSize").toSize();
        if(submitted.isValid())commitPresentedFrame(size(),submitted);
    }
    if(event->type()==QEvent::Move&&m_presentedSize==size()){
        syncShadowPresentation();
    }else if(event->type()==QEvent::WindowActivate&&m_presentedSize==size()){
        syncPresentedShadowStack();
    }
#endif
    if(trace&&frame)qInfo().nospace()<<"widgets-frame size="<<width()<<"x"<<height()
        <<" body="<<m_body->geometry()<<" title="<<m_titleBar->geometry()
        <<" qwindow="<<windowHandle()->size()
        <<" backing="<<(backingStore()?backingStore()->size():QSize())
        <<" content_ms="<<contentNs/1.e6<<" total_ms="<<elapsed.nsecsElapsed()/1.e6
        <<" resize_latency_ms="<<(m_resizeLatency.isValid()?m_resizeLatency.nsecsElapsed()/1.e6:-1);
#ifdef Q_OS_WIN
    if(trace&&frame){
        RECT client={};
        if(GetClientRect(reinterpret_cast<HWND>(internalWinId()),&client))
            qInfo()<<"widgets-frame-native current"<<QSize(client.right-client.left,client.bottom-client.top)
                <<"submitted"<<(m_registeredWindow?m_registeredWindow->property("_frameBackingStoreSubmittedSize").toSize():QSize())<<"committed"<<m_presentedNativeSize;
    }
#endif
    if(frame)m_resizeLatency.invalidate();
    return result;
}
void FramelessWindow::updateBodyMask(){
    bool rounded=m_customChrome&&!isMaximized()&&!isFullScreen();
#ifdef Q_OS_WIN
    if(!m_externalShadow&&!m_nativeSystemBorder)rounded=false;
#endif
#ifdef FRAMELESS_NATIVE_HAS_X11_SHAPE
    if(m_linuxCsd&&m_linuxCsd->fromMaximized())rounded=true;
#endif
    m_body->clearMask();
#if !defined(Q_OS_WIN) && defined(FRAMELESS_NATIVE_HAS_X11_SHAPE)
    // 没合成器时圆角外 alpha=0 的像素在屏幕上是黑的（弹窗四角黑三角，
    // CC 2026-12-11 红圈指出）。把窗口本身裁成圆角形状，圆角外根本
    // 不属于这个窗口，后面主窗口正常露出来。有合成器/Windows 不裁，
    // 阴影和透明照常。
    if(rounded&&!x11CompositorRunning()){
        QPainterPath outline;
        const QRect body=rect().marginsRemoved(m_outer->contentsMargins());
        outline.addRoundedRect(QRectF(body),Theme::windowCornerRadius,Theme::windowCornerRadius);
        const QRegion mask(outline.toFillPolygon().toPolygon());
        if(this->mask()!=mask)setMask(mask);
    }else if(!mask().isEmpty())clearMask();
#endif
    if(m_cornerClip)m_cornerClip->synchronize(rect().marginsRemoved(m_outer->contentsMargins()),rounded?Theme::windowCornerRadius:0,shadowInset());
}
void FramelessWindow::childEvent(QChildEvent *event){
    QWidget::childEvent(event);
    if(event->polished()&&event->child()->isWidgetType())event->child()->installEventFilter(this);
}
bool FramelessWindow::eventFilter(QObject *object,QEvent *event){
    if(object==m_titleBar&&event->type()==QEvent::ContextMenu&&m_titleMenuAction){
        showTitleSystemMenu(static_cast<QContextMenuEvent *>(event)->globalPos());
        return true;
    }
#ifdef Q_OS_WIN
    if(object==m_registeredWindow&&m_growthFillVisible&&event->type()==QEvent::DynamicPropertyChange&&
       static_cast<QDynamicPropertyChangeEvent *>(event)->propertyName()=="_frameGrowthRegion"&&
       m_registeredWindow->property("_frameGrowthRegion").value<QRegion>().isEmpty()){
        m_growthFill->hide();m_growthFillVisible=false;
        m_registeredWindow->setProperty("_frameGrowthClient",QVariant{});
        ++m_nativeResizeStatistics[11];
    }

    if(object==m_registeredWindow&&event->type()==QEvent::DynamicPropertyChange&&
       static_cast<QDynamicPropertyChangeEvent *>(event)->propertyName()=="_frameBackingStoreSubmittedSize"){
        const auto submitted=object->property("_frameBackingStoreSubmittedSize").toSize();
        if(submitted.isValid()&&isVisible()&&!isMinimized())commitPresentedFrame(size(),submitted);
    }
#endif
    // Let QWidgetWindow finish mapping before submitting the restored frame.
    if(object==m_registeredWindow&&event->type()==QEvent::Expose){
        const bool exposed=m_registeredWindow->isExposed();
#ifdef Q_OS_WIN
        if(!exposed){
            m_presentedNativeSize={};
            m_registeredWindow->setProperty("_frameBackingStoreSubmittedSize",QVariant{});
        }
#endif
        if(exposed&&!m_exposureMapped)requestPresentationFrame();
        m_exposureMapped=exposed;
    }
    const bool trace=Theme::frameDiagnosticsEnabled();
    if(trace&&object==m_body&&event->type()==QEvent::Paint)m_contentPaintTime.start();
    if(object==m_body&&(event->type()==QEvent::Resize||event->type()==QEvent::Move))updateBodyMask();
    if(object==m_cornerClip&&event->type()==QEvent::Paint&&m_contentPaintTime.isValid()){
        qInfo().nospace()<<"widgets-content size="<<width()<<"x"<<height()
            <<" paint_ms="<<m_contentPaintTime.nsecsElapsed()/1.e6;
        m_contentPaintTime.invalidate();
    }
    // Transient theme overlays may be raised later; alpha clipping remains the
    // final pass without owning input or creating another native surface.
    if(m_cornerClip&&object!=m_cornerClip&&(event->type()==QEvent::Show||event->type()==QEvent::ZOrderChange))
        m_cornerClip->raise();
    return QWidget::eventFilter(object,event);
}
void FramelessWindow::paintEvent(QPaintEvent *){
    if(m_resourceSettlementPending&&!m_resourceSettlementQueued&&windowHandle()&&windowHandle()->isExposed()){
        m_resourceSettlementQueued=true;
        // Exposure may paint without UpdateRequest; retire only after a real
        // paint unwinds and its owning backing-store dispatch has completed.
        QMetaObject::invokeMethod(this,[this]{
            m_resourceSettlementQueued=false;
            if(m_resourceSettlementPending){m_resourceSettlementPending=false;emit resourceSettlementReady();}
        },Qt::QueuedConnection);
    }
    const bool trace=Theme::frameDiagnosticsEnabled();
    if(trace)m_contentPaintTime.start();
    QPainter p(this);
    p.setRenderHint(QPainter::SmoothPixmapTransform);
#ifdef Q_OS_WIN
    Theme::paintField(p,rect(),this);
#else
    const int inset=shadowInset();
    // 没合成器时 shadowInset() 已经是 0（见上），这里 inset>0 只剩
    // 有合成器的情况，阴影照常画。
    if(inset>0){
        WindowShadowPaint::paint(p,QRectF(rect()),inset,Theme::windowCornerRadius);
    }
    Theme::paintField(p,rect().adjusted(inset,inset,-inset,-inset),this);
#endif
}
void FramelessWindow::showEvent(QShowEvent *event){
    m_suspensionPrepared=false;
    QWidget::showEvent(event);syncShell();logWindowState("shown",this);
#ifdef Q_OS_WIN
    if(m_customChrome&&!m_externalShadow){
        const HWND hwnd=reinterpret_cast<HWND>(internalWinId());
        DWORD corner=0;COLORREF border=0;BOOL composition=FALSE;RECT visible={};
        const HRESULT cornerResult=DwmGetWindowAttribute(hwnd,33,&corner,sizeof(corner));
        const HRESULT borderResult=DwmGetWindowAttribute(hwnd,34,&border,sizeof(border));
        const HRESULT boundsResult=DwmGetWindowAttribute(hwnd,9,&visible,sizeof(visible));
        const HRESULT compositionResult=DwmIsCompositionEnabled(&composition);
        qInfo().nospace()<<"window-shadow-system-shown corner-status=0x"<<Qt::hex<<quint32(cornerResult)
            <<" border-status=0x"<<quint32(borderResult)<<" border-color=0x"<<quint32(border)
            <<" bounds-status=0x"<<quint32(boundsResult)<<" composition-status=0x"<<quint32(compositionResult)
            <<" style=0x"<<quintptr(GetWindowLongPtrW(hwnd,GWL_STYLE))<<" exstyle=0x"<<quintptr(GetWindowLongPtrW(hwnd,GWL_EXSTYLE))
            <<Qt::dec<<" corner-value="<<corner<<" composition-enabled="<<bool(composition)
            <<" extended-bounds="<<QRect(visible.left,visible.top,visible.right-visible.left,visible.bottom-visible.top)
            <<" pixels-verified=false";
    }
#endif
}
void FramelessWindow::hideEvent(QHideEvent *event){
    m_titleMoveAnchorY=-1;QWidget::hideEvent(event);syncShell();}
void FramelessWindow::resizeEvent(QResizeEvent *event){
    QWidget::resizeEvent(event);syncShell();
    // A translucent backing store cannot preserve the opaque-child exclusion
    // regions of its previous size. Invalidate the complete widget hierarchy.
    update();
}
void FramelessWindow::changeEvent(QEvent *event){
    if(event->type()==QEvent::WindowStateChange&&!isMinimized())m_suspensionPrepared=false;
    QWidget::changeEvent(event);
#ifdef Q_OS_WIN
    if(event->type()==QEvent::WindowStateChange&&!isMinimized()&&isVisible()&&m_registeredWindow){
        // A hidden tray window can submit its restored backing store while Qt
        // still reports Minimized. Reconcile that actual receipt when the
        // state catches up; repeating the same size does not emit a property
        // change, so waiting for another receipt can leave the shadow absent.
        const auto submitted=m_registeredWindow->property("_frameBackingStoreSubmittedSize").toSize();
        if(submitted.isValid())commitPresentedFrame(size(),submitted);
    }
#endif
    if(event->type()==QEvent::WindowStateChange||event->type()==QEvent::ScreenChangeInternal||event->type()==QEvent::DevicePixelRatioChange||event->type()==QEvent::PaletteChange)syncShell();
    if(event->type()==QEvent::WindowStateChange||event->type()==QEvent::ScreenChangeInternal||event->type()==QEvent::DevicePixelRatioChange)
        logWindowState("state-notification",this);
}
void FramelessWindow::closeEvent(QCloseEvent *event){
    prepareSuspension();
    saveState();
    if(m_registeredWindow)WindowServices::instance()->shadows.destroyNativeShadow(m_registeredWindow);
    QWidget::closeEvent(event);
#ifdef Q_OS_WIN
    if(event->isAccepted()&&m_nativeSystemBorder&&isVisible()&&!isMinimized()
       &&(testAttribute(Qt::WA_DeleteOnClose)||property("applicationCloseManaged").toBool())){
        // The close decision is final for these hosts. Retire the HWND while
        // its custom frame procedure still owns it and before Qt hides it.
        const HWND hwnd=reinterpret_cast<HWND>(internalWinId());
        const BOOL disableTransitions=FALSE;
        const HRESULT status=DwmSetWindowAttribute(hwnd,DWMWA_TRANSITIONS_FORCEDISABLED,
                                                  &disableTransitions,sizeof(disableTransitions));
        qInfo()<<"window-native-close"<<objectName()<<"transitions-status"<<Qt::hex<<quint32(status);
        destroy(true,true);
        DwmFlush();
    }
#endif
    if(event->isAccepted())emit windowCloseAccepted();
}
