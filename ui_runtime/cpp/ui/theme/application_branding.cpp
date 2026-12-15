#include "application_branding.h"
#include "runtime/application_identity.h"
#include <QApplication>
#include <QEvent>
#include <QWidget>
#include <QWindow>
#include <QPointer>
#include <QPlatformSurfaceEvent>
#include <QImage>
#ifdef Q_OS_WIN
#include <windows.h>
#endif

void initializeBrandingResource(){Q_INIT_RESOURCE(application_branding);}
namespace {
#ifdef Q_OS_WIN
bool nativeIconMatches(HWND window,WPARAM size){
    const auto icon=reinterpret_cast<HICON>(SendMessageW(window,WM_GETICON,size,0));
    if(!icon)return false;
    const auto actual=QImage::fromHICON(icon).convertToFormat(QImage::Format_ARGB32_Premultiplied);
    if(actual.isNull())return false;
    const auto resource=static_cast<HICON>(LoadImageW(GetModuleHandleW(nullptr),MAKEINTRESOURCEW(101),IMAGE_ICON,actual.width(),actual.height(),LR_SHARED));
    const auto reference=QImage::fromHICON(resource).convertToFormat(QImage::Format_ARGB32_Premultiplied);
    if(reference.size()!=actual.size())return false;
    for(int y=0;y<actual.height();++y)for(int x=0;x<actual.width();++x){
        const auto a=actual.pixel(x,y),b=reference.pixel(x,y);
        if(qAbs(qRed(a)-qRed(b))>2||qAbs(qGreen(a)-qGreen(b))>2||qAbs(qBlue(a)-qBlue(b))>2||qAbs(qAlpha(a)-qAlpha(b))>2)return false;
    }
    return true;
}
#endif
class WindowIdentity final : public QObject {
public:
    explicit WindowIdentity(QWidget *window):QObject(window),m_window(window){window->installEventFilter(this);}
protected:
    bool eventFilter(QObject *watched,QEvent *event) override {
        if(watched==m_surface&&event->type()==QEvent::PlatformSurface&&
            static_cast<QPlatformSurfaceEvent *>(event)->surfaceEventType()==QPlatformSurfaceEvent::SurfaceAboutToBeDestroyed){
            ApplicationIdentity::clearWindowsWindow(std::uintptr_t(m_window->internalWinId()));
        }
        if(event->type()==QEvent::WinIdChange||event->type()==QEvent::Show){
            if(m_window->internalWinId()){
                if(m_surface!=m_window->windowHandle()){
                    if(m_surface)m_surface->removeEventFilter(this);
                    m_surface=m_window->windowHandle();if(m_surface)m_surface->installEventFilter(this);
                }
                const auto id=m_window->internalWinId();
                const bool applied=ApplicationIdentity::applyWindowsWindow(std::uintptr_t(id));
#ifdef Q_OS_WIN
                if(m_reported!=id){
                    m_reported=id;const auto native=reinterpret_cast<HWND>(id);
                    qInfo("window-identity applied=%d big-icon=%d small-icon=%d qt-icon=%d",applied,
                        SendMessageW(native,WM_GETICON,ICON_BIG,0)!=0,SendMessageW(native,WM_GETICON,ICON_SMALL,0)!=0,!m_window->windowIcon().isNull());
                    qInfo("window-identity-glyph big-matches=%d small-matches=%d",
                        nativeIconMatches(native,ICON_BIG),nativeIconMatches(native,ICON_SMALL));
                }
#else
                Q_UNUSED(applied);
#endif
            }
        }
        return false;
    }
private:
    QWidget *m_window;
    QPointer<QWindow> m_surface;
#ifdef Q_OS_WIN
    WId m_reported=0;
#endif
};
}
QIcon ApplicationBranding::icon(){
    initializeBrandingResource();QIcon result;
    for(int size:{16,24,32,48,64,128,256,512})result.addFile(QString(":/branding/application-%1.png").arg(size),QSize(size,size));
    return result;
}
void ApplicationBranding::initialize(){
    ApplicationIdentity::initializeProcess();QApplication::setWindowIcon(icon());
    setDesktopIdentity(false);
}
void ApplicationBranding::setDesktopIdentity(bool source){
    QGuiApplication::setDesktopFileName(QString::fromStdString(ApplicationIdentity::desktopId(source)));
}
void ApplicationBranding::watchWindow(QWidget *window){
    const auto shared=QApplication::windowIcon();window->setWindowIcon(shared.isNull()?icon():shared);new WindowIdentity(window);
}
