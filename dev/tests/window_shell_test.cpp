#include <QtTest>
#include <QAbstractButton>
#include <QLabel>
#include <QAbstractNativeEventFilter>
#include <QScreen>
#include <QTemporaryDir>
#include <QScopeGuard>
#include <QPainter>
#include <QRegularExpression>
#include <QSettings>
#include <QProcess>
#include <QAction>
#include <algorithm>
#include "runtime/runtime_paths.h"
#include "ui/theme/theme.h"
#include "windowing/frameless_window.h"
#include "windowing/title_bar.h"
#include "windowing/window_services.h"
#include "windowing/window_shadow_policy.h"
#include "windowing/native_resize_fill_win.h"
#include "ui/controls/popup_surface.h"
#include "ui/theme/theme_appearance.h"
#include "windowing/corner_clip.h"
#ifdef FRAMELESS_NATIVE_HAS_X11_SHAPE
#include "windowing/linux_helpers.h"
#endif
#ifdef Q_OS_WIN
#include <windows.h>
#include <shellapi.h>
#include "windowing/resize_growth_fill_win.h"
#include <QBackingStore>
#include <QtGui/qpa/qplatformbackingstore.h>

// Override only this test executable's shell query, never the desktop taskbar.
class ScopedAppbarQuery final {
public:
    explicit ScopedAppbarQuery(int edge):m_edge(edge){
        auto *base=reinterpret_cast<BYTE *>(GetModuleHandleW(nullptr));
        const auto *dos=reinterpret_cast<const IMAGE_DOS_HEADER *>(base);
        const auto *nt=reinterpret_cast<const IMAGE_NT_HEADERS *>(base+dos->e_lfanew);
        const auto directory=nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
        if(!directory.VirtualAddress)return;
        auto *library=reinterpret_cast<IMAGE_IMPORT_DESCRIPTOR *>(base+directory.VirtualAddress);
        for(;library->Name;++library){
            if(_stricmp(reinterpret_cast<const char *>(base+library->Name),"shell32.dll"))continue;
            if(!library->OriginalFirstThunk)return;
            auto *names=reinterpret_cast<IMAGE_THUNK_DATA *>(base+library->OriginalFirstThunk);
            auto *addresses=reinterpret_cast<IMAGE_THUNK_DATA *>(base+library->FirstThunk);
            for(;names->u1.AddressOfData;++names,++addresses){
                if(IMAGE_SNAP_BY_ORDINAL(names->u1.Ordinal))continue;
                const auto *entry=reinterpret_cast<const IMAGE_IMPORT_BY_NAME *>(base+names->u1.AddressOfData);
                if(strcmp(reinterpret_cast<const char *>(entry->Name),"SHAppBarMessage"))continue;
                DWORD protection=0;
                auto **slot=reinterpret_cast<void **>(&addresses->u1.Function);
                if(!VirtualProtect(slot,sizeof(void *),PAGE_READWRITE,&protection))return;
                m_previous=reinterpret_cast<decltype(&SHAppBarMessage)>(*slot);
                s_active=this;
                InterlockedExchangePointer(slot,reinterpret_cast<void *>(&query));
                DWORD ignored=0;VirtualProtect(slot,sizeof(void *),protection,&ignored);
                m_slot=slot;return;
            }
        }
    }
    ~ScopedAppbarQuery(){
        if(!m_slot)return;
        DWORD protection=0;
        if(!VirtualProtect(m_slot,sizeof(void *),PAGE_READWRITE,&protection))qFatal("Cannot restore test import");
        InterlockedExchangePointer(m_slot,reinterpret_cast<void *>(m_previous));
        DWORD ignored=0;VirtualProtect(m_slot,sizeof(void *),protection,&ignored);
        s_active=nullptr;
    }
    bool installed()const{return m_slot!=nullptr;}
    int stateQueries=0;
    int edgeQueries=0;
private:
    static ULONG_PTR WINAPI query(DWORD message,PAPPBARDATA data){
        auto &self=*s_active;
        if(message==ABM_GETSTATE){++self.stateQueries;return self.m_edge<0?0:ABS_AUTOHIDE;}
        if(message==ABM_GETAUTOHIDEBAREX){
            ++self.edgeQueries;return int(data->uEdge)==self.m_edge?1:0;
        }
        return self.m_previous(message,data);
    }
    inline static ScopedAppbarQuery *s_active=nullptr;
    int m_edge;
    void **m_slot=nullptr;
    decltype(&SHAppBarMessage) m_previous=nullptr;
};
#endif

class WindowShellTest final : public QObject {
    Q_OBJECT
private:
    static void prepare(FramelessWindow &window, QPoint position = {180,180}) {
        window.setWindowTitle("Widgets window contract");
        window.setContent(new QLabel("Native Widgets window"));
        window.resize(500,340);window.move(position);
        window.showSavedState();
    }
private slots:
    void nativeSizingReleaseReconcilesQtWindowHover(){
#ifndef Q_OS_WIN
        QSKIP("Windows native sizing messages");
#else
        FramelessWindow window;auto *content=new QWidget;
        auto *first=new QWidget(content);auto *second=new QWidget(content);
        first->setGeometry(30,30,90,60);second->setGeometry(180,30,90,60);
        first->setMouseTracking(true);second->setMouseTracking(true);
        PopupSurface::trackHover(first);PopupSurface::trackHover(second);
        window.setContent(content);window.resize(500,340);window.move(180,180);window.showSavedState();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        const QPoint firstGlobal=first->mapToGlobal(first->rect().center());
        const QPoint secondGlobal=second->mapToGlobal(second->rect().center());
        QTest::mouseMove(window.windowHandle(),first->mapTo(&window,first->rect().center()));
        QVERIFY(PopupSurface::pointerOver(first,firstGlobal));
        const HWND hwnd=reinterpret_cast<HWND>(window.winId());
        SendMessageW(hwnd,WM_ENTERSIZEMOVE,0,0);
        QVERIFY(!PopupSurface::pointerOver(first,firstGlobal));
        SendMessageW(hwnd,WM_EXITSIZEMOVE,0,0);
        QVERIFY(!PopupSurface::pointerOver(first,firstGlobal));
        QTest::mouseMove(window.windowHandle(),second->mapTo(&window,second->rect().center()));
        QVERIFY(PopupSurface::pointerOver(second,secondGlobal));
        QVERIFY(!PopupSurface::pointerOver(first,secondGlobal));
        QTest::mouseMove(window.windowHandle(),first->mapTo(&window,first->rect().center()));
        QVERIFY(PopupSurface::pointerOver(first,firstGlobal));
        QVERIFY(!PopupSurface::pointerOver(second,firstGlobal));
#endif
    }
    void nativeCornerOutlineSharesTheOwnerSurface(){
        QWidget owner;
        owner.resize(401,303);
        CornerClip clip(&owner,false,true);
        owner.show();QVERIFY(QTest::qWaitForWindowExposed(&owner));
        const QColor background(12,25,39);
        for(const QSize size:{QSize(401,303),QSize(414,318),QSize(399,300)}){
            owner.resize(size);clip.synchronize(owner.rect(),8);
            QVERIFY(!clip.testAttribute(Qt::WA_NativeWindow));
            QCOMPARE(clip.internalWinId(),WId(0));
            QImage frame(size,QImage::Format_ARGB32_Premultiplied);
            frame.fill(background);
            QPainter painter(&frame);
            clip.render(&painter,QPoint(),QRegion(),QWidget::RenderFlags{});
            painter.end();
            const int x=size.width()/2,y=size.height()/2;
            for(const QPoint edge:{QPoint(0,y),QPoint(size.width()-1,y),QPoint(x,0),QPoint(x,size.height()-1)})
                QVERIFY(frame.pixelColor(edge)!=background);
            QCOMPARE(frame.pixelColor(0,0),background);
            QCOMPARE(frame.pixelColor(x,y),background);
        }
    }
    void topLeftGrowthKeepsStationaryContentAtScreenCoordinates(){
#ifdef Q_OS_WIN
        const RECT previous{415,63,1454,1136},next{342,22,1454,1136};
        RECT retained{};
        QVERIFY(resizeRetainedClient(previous,next,retained));
        QCOMPARE(retained.left,416L);QCOMPARE(retained.top,64L);
        QCOMPARE(retained.right,1453L);QCOMPARE(retained.bottom,1135L);
        const RECT disjoint{-500,-500,-400,-400};
        QVERIFY(!resizeRetainedClient(previous,disjoint,retained));
#else
        QSKIP("Windows valid client rectangles");
#endif
    }
    void opaqueBackingStoreAcknowledgesMatchingClient(){
#ifdef Q_OS_WIN
        QWidget host;host.resize(400,260);host.show();
        QVERIFY(QTest::qWaitForWindowExposed(&host));QCoreApplication::processEvents();
        HWND hwnd=reinterpret_cast<HWND>(host.winId());RECT r{};POINT origin{};
        QVERIFY(GetClientRect(hwnd,&r));QVERIFY(ClientToScreen(hwnd,&origin));
        const QRect target(origin.x,origin.y,r.right,r.bottom);
        const QRegion required(QRect(20,20,16,16));
        auto *window=host.windowHandle();
        window->setProperty("_frameGrowthRegion",QVariant::fromValue(required));
        window->setProperty("_frameGrowthClient",target.translated(1,0));
        host.repaint();QCOMPARE(window->property("_frameGrowthRegion").value<QRegion>(),required);
        window->setProperty("_frameGrowthClient",target);
        host.repaint(QRect(100,100,10,10));QCOMPARE(window->property("_frameGrowthRegion").value<QRegion>(),required);
        host.repaint();QTRY_VERIFY(window->property("_frameGrowthRegion").value<QRegion>().isEmpty());
#else
        QSKIP("Windows opaque backing-store receipt");
#endif
    }
    void compositionFillCoversOnlyGrowth(){
#ifdef Q_OS_WIN
        const QRect previous(551,343,912,793), next(220,128,1243,1008);
        const auto growth=ResizeGrowthFill::exposedSurface(previous,next);
        QVERIFY(growth.contains(QPoint(next.width()-2,400)));
        QVERIFY(growth.contains(QPoint(400,next.height()-2)));
        QVERIFY(!growth.contains(QPoint(2,400)));
        QVERIFY(!growth.contains(QPoint(next.width()-1,400)));
        QVERIFY(ResizeGrowthFill::exposedSurface(previous,previous.translated(-100,20)).isEmpty());
#endif
#ifdef Q_OS_WIN
        QWidget host;
        host.resize(460,320);host.show();QVERIFY(QTest::qWaitForWindowExposed(&host));
        auto hwnd=reinterpret_cast<HWND>(host.winId());
        auto fill=ResizeGrowthFill::create(hwnd);QVERIFY(fill);
        for(const QSize size:{QSize(830,260),QSize(280,790),QSize(451,357)}){
            const auto old=host.geometry();
            host.resize(size);
            const auto next=host.geometry();
            QCOMPARE(fill->show(old,next,RGB(26,26,27)),next.width()>old.width()||next.height()>old.height());
            QCoreApplication::processEvents();
            fill->hide();
        }
#else
        QSKIP("Windows compositor surface");
#endif
    }
    void systemShadowNativeFillPreservesOpaqueAlpha(){
#ifndef Q_OS_WIN
        QSKIP("Windows GDI resize surface");
#else
        HDC dc=CreateCompatibleDC(nullptr);QVERIFY(dc);
        BITMAPINFO info{};info.bmiHeader.biSize=sizeof(BITMAPINFOHEADER);
        info.bmiHeader.biWidth=4;info.bmiHeader.biHeight=-3;
        info.bmiHeader.biPlanes=1;info.bmiHeader.biBitCount=32;info.bmiHeader.biCompression=BI_RGB;
        void *raw=nullptr;HBITMAP bitmap=CreateDIBSection(dc,&info,DIB_RGB_COLORS,&raw,nullptr,0);
        QVERIFY(bitmap);QVERIFY(raw);HGDIOBJ old=SelectObject(dc,bitmap);QVERIFY(old);
        const auto cleanup=qScopeGuard([&]{SelectObject(dc,old);DeleteObject(bitmap);DeleteDC(dc);});
        auto *pixels=static_cast<DWORD *>(raw);std::fill(pixels,pixels+12,0x7f123456u);
        const RECT rectangle{1,1,4,3};
        QVERIFY(fillNativeResizeRect(dc,rectangle,RGB(53,71,89)));
        for(int y=0;y<3;++y)for(int x=0;x<4;++x)
            QCOMPARE(pixels[y*4+x],y>=1&&x>=1?DWORD(0xff354759u):DWORD(0x7f123456u));
#endif
    }
    void developerOverrideUsesSystemShadowOnWindows(){
#ifndef Q_OS_WIN
        QSKIP("Windows system-shadow override");
#else
        const auto root=qEnvironmentVariable("FRAME_SHADOW_OVERRIDE_ROOT");
        if(root.isEmpty()){
            QTemporaryDir directory;QVERIFY(directory.isValid());QProcess child;auto environment=QProcessEnvironment::systemEnvironment();environment.insert("FRAME_SHADOW_OVERRIDE_ROOT",directory.path());child.setProcessEnvironment(environment);
            child.start(QCoreApplication::applicationFilePath(),{"developerOverrideUsesSystemShadowOnWindows"});QVERIFY(child.waitForStarted(5000));QVERIFY(child.waitForFinished(30000));QVERIFY2(child.exitStatus()==QProcess::NormalExit&&child.exitCode()==0,child.readAllStandardOutput()+child.readAllStandardError());return;
        }
        QVERIFY(RuntimePaths::initialize(root,false));
        RuntimePaths::settings().setValue("developer/systemNativeShadow",true);
        FramelessWindow first;QVERIFY(first.customChrome());QVERIFY(!first.externalWindowShadow());
        prepare(first);QVERIFY(QTest::qWaitForWindowExposed(&first));
        auto *clip=dynamic_cast<CornerClip *>(first.findChild<QWidget *>("roundedCornerClip"));
        QCOMPARE(clip==nullptr,first.nativeSystemBorder());
        if(clip)QCOMPARE(clip->radius(),0);
        else{
            const HWND hwnd=reinterpret_cast<HWND>(first.winId());
            RECT bounds{};QVERIFY(GetWindowRect(hwnd,&bounds));
            SendMessageW(hwnd,WM_ENTERSIZEMOVE,0,0);
            SendMessageW(hwnd,WM_SIZING,WMSZ_BOTTOMRIGHT,reinterpret_cast<LPARAM>(&bounds));
            QVERIFY(!first.findChild<QWidget *>("roundedCornerClip"));
            SendMessageW(hwnd,WM_EXITSIZEMOVE,0,0);
            first.toggleFullScreen();QTRY_VERIFY(first.isFullScreen());
            QVERIFY(GetWindowRect(hwnd,&bounds));InflateRect(&bounds,-50,-50);
            SendMessageW(hwnd,WM_ENTERSIZEMOVE,0,0);
            QTest::ignoreMessage(QtInfoMsg,QRegularExpression("window-native-perimeter flat false moving true.*"));
            SendMessageW(hwnd,WM_MOVING,0,reinterpret_cast<LPARAM>(&bounds));
            SendMessageW(hwnd,WM_EXITSIZEMOVE,0,0);
            first.toggleFullScreen();QTRY_VERIFY(!first.isFullScreen());
            QVERIFY(!first.findChild<QWidget *>("roundedCornerClip"));
        }
        RuntimePaths::settings().setValue("developer/systemNativeShadow",false);
        FramelessWindow second;QVERIFY(second.customChrome());QVERIFY(!second.externalWindowShadow());
#endif
    }
    void systemShadowNativeResizePixelProbe(){
#ifndef Q_OS_WIN
        QSKIP("Windows native resize probe");
#else
        const bool previousDark=Theme::dark;
        const auto restoreTheme=qScopeGuard([&]{Theme::setDark(previousDark);});
        for(const bool dark:{false,true}){
        Theme::setDark(dark);
        for(const bool activeSizeMove:{false,true}){
        FramelessWindow window;prepare(window);QVERIFY(QTest::qWaitForWindowExposed(&window));
        if(window.externalWindowShadow())QSKIP("Requires system-shadow selection in this process");
        HWND hwnd=reinterpret_cast<HWND>(window.winId());RECT initial={};QVERIFY(GetWindowRect(hwnd,&initial));
        if(activeSizeMove)SendMessageW(hwnd,WM_ENTERSIZEMOVE,0,0);
        const auto finishSizeMove=qScopeGuard([&]{if(activeSizeMove)SendMessageW(hwnd,WM_EXITSIZEMOVE,0,0);});
        const int width=initial.right-initial.left,height=initial.bottom-initial.top;
        const QColor fill=systemShadowContentColor(Theme::backgroundField.textureImage(),Theme::background);
        const COLORREF expectedFill=RGB(fill.red(),fill.green(),fill.blue());
        const auto isContentColor=[&](COLORREF actual){
            return qAbs(int(GetRValue(actual))-int(GetRValue(expectedFill)))<=2
                &&qAbs(int(GetGValue(actual))-int(GetGValue(expectedFill)))<=2
                &&qAbs(int(GetBValue(actual))-int(GetBValue(expectedFill)))<=2;
        };
        const auto sample=[&](const char *stage){
            RECT client={};QVERIFY(GetClientRect(hwnd,&client));HDC dc=GetDC(hwnd);QVERIFY(dc);
            const auto inside=GetPixel(dc,client.right/2,client.bottom/2);
            const auto right=GetPixel(dc,qMax(0,int(client.right)-8),client.bottom/2);
            const auto bottom=GetPixel(dc,client.right/2,qMax(0,int(client.bottom)-8));
            const auto outerRight=GetPixel(dc,qMax(0,int(client.right)-1),client.bottom/2);
            const auto outerBottom=GetPixel(dc,client.right/2,qMax(0,int(client.bottom)-1));
            ReleaseDC(hwnd,dc);
            qInfo().nospace()<<"system-shadow-resize-probe stage="<<stage<<" client="<<client.right<<"x"<<client.bottom
                <<" qt="<<window.size()<<" inside=0x"<<Qt::hex<<quint32(inside)<<" right=0x"<<quint32(right)<<" bottom=0x"<<quint32(bottom)
                <<" outer-right=0x"<<quint32(outerRight)<<" outer-bottom=0x"<<quint32(outerBottom);
        };
        sample("initial");HDC originalDc=GetDC(hwnd);QVERIFY(originalDc);
        const COLORREF originalInside=GetPixel(originalDc,80,200);
        const COLORREF originalRightOutline=GetPixel(originalDc,width-1,200);
        const COLORREF originalBottomOutline=GetPixel(originalDc,80,height-1);ReleaseDC(hwnd,originalDc);
        QVERIFY(SetWindowPos(hwnd,nullptr,initial.left,initial.top,width+80,height+60,SWP_NOZORDER|SWP_NOACTIVATE));
        sample("grow-before-events");
        RECT expanded={};QVERIFY(GetClientRect(hwnd,&expanded));HDC dc=GetDC(hwnd);QVERIFY(dc);
        const COLORREF right=GetPixel(dc,expanded.right-8,expanded.bottom/2);
        const COLORREF bottom=GetPixel(dc,expanded.right/2,expanded.bottom-8);
        const COLORREF rightInsideOutline=GetPixel(dc,expanded.right-2,expanded.bottom/2);
        const COLORREF bottomInsideOutline=GetPixel(dc,expanded.right/2,expanded.bottom-2);
        const COLORREF bottomRightInsideOutline=GetPixel(dc,expanded.right-2,expanded.bottom-2);
        const COLORREF newRightOutline=GetPixel(dc,expanded.right-1,200);
        const COLORREF newBottomOutline=GetPixel(dc,80,expanded.bottom-1);
        const COLORREF oldRightOutline=GetPixel(dc,width-1,200);
        const COLORREF oldBottomOutline=GetPixel(dc,80,height-1);
        const COLORREF retainedInside=GetPixel(dc,80,200);ReleaseDC(hwnd,dc);
        QCOMPARE(right,expectedFill);QCOMPARE(bottom,expectedFill);
        if(!activeSizeMove)QCOMPARE(retainedInside,originalInside);
        QCOMPARE(rightInsideOutline,expectedFill);QCOMPARE(bottomInsideOutline,expectedFill);
        QCOMPARE(bottomRightInsideOutline,expectedFill);
        if(!window.nativeSystemBorder()){
            QCOMPARE(newRightOutline,originalRightOutline);QCOMPARE(newBottomOutline,originalBottomOutline);
            if(activeSizeMove){QVERIFY(isContentColor(oldRightOutline));QVERIFY(isContentColor(oldBottomOutline));}
            else{QCOMPARE(oldRightOutline,expectedFill);QCOMPARE(oldBottomOutline,expectedFill);}
        }
        QCoreApplication::processEvents();sample("grow-after-events");
        dc=GetDC(hwnd);QVERIFY(dc);const COLORREF beforeTopLeft=GetPixel(dc,80,200);
        const COLORREF originalLeftOutline=GetPixel(dc,0,200);
        const COLORREF originalTopOutline=GetPixel(dc,200,0);ReleaseDC(hwnd,dc);
        QVERIFY(SetWindowPos(hwnd,nullptr,initial.left-80,initial.top-60,width+160,height+120,SWP_NOZORDER|SWP_NOACTIVATE));
        sample("top-left-before-events");QVERIFY(GetClientRect(hwnd,&expanded));dc=GetDC(hwnd);QVERIFY(dc);
        const COLORREF leftGrowRight=GetPixel(dc,8,expanded.bottom/2);
        const COLORREF topGrowBottom=GetPixel(dc,expanded.right/2,8);
        const COLORREF leftInsideOutline=GetPixel(dc,1,expanded.bottom/2);
        const COLORREF topInsideOutline=GetPixel(dc,expanded.right/2,1);
        const COLORREF topLeftInsideOutline=GetPixel(dc,1,1);
        const COLORREF newLeftOutline=GetPixel(dc,0,260);
        const COLORREF newTopOutline=GetPixel(dc,280,0);
        const COLORREF oldLeftOutline=GetPixel(dc,80,260);
        const COLORREF oldTopOutline=GetPixel(dc,280,60);
        const COLORREF retainedTopLeft=GetPixel(dc,160,260);ReleaseDC(hwnd,dc);
        QCOMPARE(leftGrowRight,expectedFill);QCOMPARE(topGrowBottom,expectedFill);
        if(!activeSizeMove)QCOMPARE(retainedTopLeft,beforeTopLeft);
        QCOMPARE(leftInsideOutline,expectedFill);QCOMPARE(topInsideOutline,expectedFill);
        QCOMPARE(topLeftInsideOutline,expectedFill);
        if(!window.nativeSystemBorder()){
            QCOMPARE(newLeftOutline,originalLeftOutline);QCOMPARE(newTopOutline,originalTopOutline);
            if(activeSizeMove){QVERIFY(isContentColor(oldLeftOutline));QVERIFY(isContentColor(oldTopOutline));}
            else{QCOMPARE(oldLeftOutline,expectedFill);QCOMPARE(oldTopOutline,expectedFill);}
        }
        QCoreApplication::processEvents();sample("top-left-after-events");
        }
        }
#endif
    }
    void systemShadowGrowthUsesAdjacentContentColor(){
#ifndef Q_OS_WIN
        QSKIP("Windows native resize probe");
#else
        for(int edge=0;edge<4;++edge){
        FramelessWindow window;
        auto *content=new QWidget;
        QPalette palette=content->palette();palette.setColor(QPalette::Window,QColor(53,71,89));
        content->setPalette(palette);content->setAutoFillBackground(true);
        window.setContent(content);window.resize(500,340);window.move(180,180);window.showSavedState();
        QVERIFY(QTest::qWaitForWindowExposed(&window));QCoreApplication::processEvents();
        if(window.externalWindowShadow())QSKIP("Requires system-shadow selection in this process");
        HWND hwnd=reinterpret_cast<HWND>(window.winId());RECT initial={};QVERIFY(GetWindowRect(hwnd,&initial));
        RECT client={};QVERIFY(GetClientRect(hwnd,&client));HDC dc=GetDC(hwnd);QVERIFY(dc);
        const int w=client.right,h=client.bottom;
        const POINT oldPoint[]={{2,h/2},{w-3,h/2},{w/2,2},{w/2,h-3}};
        const COLORREF expected=GetPixel(dc,oldPoint[edge].x,oldPoint[edge].y);
        // Also inspect the opposite edge after left/top growth: a preserved
        // frame and a newly painted edge must not leave a background hole.
        const COLORREF exposedExpected=GetPixel(dc,edge<2?w-3:w/2,edge<2?h/2:h-3);
        ReleaseDC(hwnd,dc);
        if(edge!=2)QCOMPARE(expected,RGB(53,71,89));
        const int x=initial.left-(edge==0?80:0),y=initial.top-(edge==2?80:0);
        QVERIFY(SetWindowPos(hwnd,nullptr,x,y,initial.right-initial.left+(edge<2?80:0),
            initial.bottom-initial.top+(edge>=2?80:0),SWP_NOZORDER|SWP_NOACTIVATE));
        QVERIFY(GetClientRect(hwnd,&client));dc=GetDC(hwnd);QVERIFY(dc);
        const POINT newPoint[]={{8,client.bottom/2},{client.right-8,client.bottom/2},
            {client.right/2,8},{client.right/2,client.bottom-8}};
        const COLORREF actual=GetPixel(dc,newPoint[edge].x,newPoint[edge].y);
        const COLORREF exposed=GetPixel(dc,edge<2?client.right-8:client.right/2,
            edge<2?client.bottom/2:client.bottom-8);
        ReleaseDC(hwnd,dc);
        QCOMPARE(actual,expected);
        QCOMPARE(exposed,exposedExpected);
        }
#endif
    }
    void systemShadowResizeKeepsOutlineDuringThemeTransition(){
#ifndef Q_OS_WIN
        QSKIP("Windows native resize probe");
#else
        const bool previous=Theme::dark;
        const auto restore=qScopeGuard([&]{ThemeAppearance::instance()->endTransition();Theme::setDark(previous);});
        Theme::setDark(false);
        FramelessWindow window;prepare(window);QVERIFY(QTest::qWaitForWindowExposed(&window));
        if(window.externalWindowShadow()||window.nativeSystemBorder())QSKIP("Requires fallback contour");
        const auto color=[] {return compositeNativeBorderColor(Theme::windowOutlineColor(),
            systemShadowContentColor(Theme::backgroundField.textureImage(),Theme::background));};
        const QColor start=color();auto *appearance=ThemeAppearance::instance();appearance->beginTransition();
        Theme::setDark(true);const QColor end=color();appearance->setTransitionProgress(.5);
        const auto middle=[](int a,int b){return qRound(a+(b-a)*.5);};
        const COLORREF expected=RGB(middle(start.red(),end.red()),middle(start.green(),end.green()),middle(start.blue(),end.blue()));
        HWND hwnd=reinterpret_cast<HWND>(window.winId());RECT rect={};QVERIFY(GetWindowRect(hwnd,&rect));
        QVERIFY(SetWindowPos(hwnd,nullptr,rect.left,rect.top,rect.right-rect.left+80,rect.bottom-rect.top+60,
                             SWP_NOZORDER|SWP_NOACTIVATE));
        RECT client={};QVERIFY(GetClientRect(hwnd,&client));HDC dc=GetDC(hwnd);QVERIFY(dc);
        const COLORREF actual=GetPixel(dc,client.right-1,client.bottom/2);ReleaseDC(hwnd,dc);
        QCOMPARE(actual,expected);
#endif
    }
    void systemShadowLeftResizeAlignmentProbe(){
#ifndef Q_OS_WIN
        QSKIP("Windows native resize probe");
#else
        class Pattern final:public QWidget {
            void paintEvent(QPaintEvent *) override {
                QPainter painter(this);
                for(int y=0;y<height();y+=16)for(int x=0;x<width();x+=16)
                    painter.fillRect(x,y,16,16,QColor((x*7+y*3)%220+20,(x*3+y*5)%220+20,(x+y*7)%220+20));
            }
        };
        FramelessWindow window;window.setContent(new Pattern);window.resize(500,340);window.move(180,180);window.showSavedState();
        QVERIFY(QTest::qWaitForWindowExposed(&window));QCoreApplication::processEvents();
        if(window.externalWindowShadow())QSKIP("Requires system-shadow selection in this process");
        HWND hwnd=reinterpret_cast<HWND>(window.winId());RECT initial={};QVERIFY(GetWindowRect(hwnd,&initial));
        QVector<QPoint> points;QVector<COLORREF> before;HDC dc=GetDC(hwnd);QVERIFY(dc);
        for(int y=120;y<350;y+=32)for(int x=120;x<500;x+=32){points.append({x,y});before.append(GetPixel(dc,x,y));}
        ReleaseDC(hwnd,dc);
        const QSize logicalBefore=window.size();const qreal dpr=window.devicePixelRatioF();
        SendMessageW(hwnd,WM_ENTERSIZEMOVE,0,0);
        const auto exitSizeMove=qScopeGuard([&]{SendMessageW(hwnd,WM_EXITSIZEMOVE,0,0);});
        QVERIFY(SetWindowPos(hwnd,nullptr,initial.left-80,initial.top-60,initial.right-initial.left+80,
            initial.bottom-initial.top+60,SWP_NOZORDER|SWP_NOACTIVATE));
        dc=GetDC(hwnd);QVERIFY(dc);int localDifferences=0,screenDifferences=0;
        for(qsizetype i=0;i<points.size();++i){const QPoint point=points[i];
            localDifferences+=GetPixel(dc,point.x(),point.y())!=before[i];
            screenDifferences+=GetPixel(dc,point.x()+80,point.y()+60)!=before[i];
        }
        ReleaseDC(hwnd,dc);
        qInfo()<<"system-shadow-resize-alignment samples"<<points.size()<<"local-differences"<<localDifferences
            <<"screen-differences"<<screenDifferences<<"qt-size-before-events"<<window.size();
        QCOMPARE(window.size(),logicalBefore+QSize(qRound(80/dpr),qRound(60/dpr)));
        QCOMPARE(localDifferences,0);
        QVERIFY(GetWindowRect(hwnd,&initial));before.clear();dc=GetDC(hwnd);QVERIFY(dc);
        for(const QPoint &point:points)before.append(GetPixel(dc,point.x(),point.y()));ReleaseDC(hwnd,dc);
        const QSize beforeRightGrow=window.size();
        QVERIFY(SetWindowPos(hwnd,nullptr,initial.left,initial.top,initial.right-initial.left+80,
            initial.bottom-initial.top+60,SWP_NOZORDER|SWP_NOACTIVATE));
        QCOMPARE(window.size(),beforeRightGrow+QSize(qRound(80/dpr),qRound(60/dpr)));
        dc=GetDC(hwnd);QVERIFY(dc);localDifferences=0;
        for(qsizetype i=0;i<points.size();++i)localDifferences+=GetPixel(dc,points[i].x(),points[i].y())!=before[i];
        ReleaseDC(hwnd,dc);QCOMPARE(localDifferences,0);
        QVERIFY(GetWindowRect(hwnd,&initial));
        QVERIFY(SetWindowPos(hwnd,nullptr,initial.left,initial.top,initial.right-initial.left-80,
            initial.bottom-initial.top-60,SWP_NOZORDER|SWP_NOACTIVATE));
        QCOMPARE(window.size(),beforeRightGrow);
#endif
    }
    void nativeBorderColorMatchesQtComposition(){
        for(const auto &background:{QColor(248,250,252),QColor(24,30,36)})
            for(const auto &outline:{QColor(16,110,190,57),QColor(102,102,102,191),QColor(3,200,80,0),QColor(3,200,80,255)}){
                QImage reference(1,1,QImage::Format_ARGB32_Premultiplied);reference.fill(background);
                QPainter painter(&reference);painter.fillRect(reference.rect(),outline);painter.end();
                QCOMPARE(compositeNativeBorderColor(outline,background),reference.pixelColor(0,0));
            }
    }
    void systemShadowFillSkipsTheAuthoredOutline(){
        QImage field(5,3,QImage::Format_ARGB32_Premultiplied);
        field.fill(QColor(10,20,30));
        for(int x=0;x<field.width();++x)field.setPixelColor(x,0,QColor(1,2,3));
        QCOMPARE(systemShadowContentColor(field,QColor(90,91,92)),QColor(10,20,30));
        QCOMPARE(systemShadowContentColor({},QColor(90,91,92)),QColor(90,91,92));
        QVERIFY(compositeNativeBorderColor(QColor(220,230,240,128),systemShadowContentColor(field,{}))
            !=systemShadowContentColor(field,{}));
    }
    void systemShadowCapabilityMatrix(){
        WindowShadowCapabilities facts;
        QVERIFY(!systemShadowCandidate(facts));
        QVERIFY(!useSystemWindowShadow(facts));
        facts.windows11=true;facts.dwmComposition=true;
        QVERIFY(systemShadowCandidate(facts));
        QVERIFY(useSystemWindowShadow(facts));
        facts.displayFallback=true;QVERIFY(!systemShadowCandidate(facts));QVERIFY(!useSystemWindowShadow(facts));
        facts.assumeSystem=true;QVERIFY(systemShadowCandidate(facts));QVERIFY(useSystemWindowShadow(facts));
        facts.forceCustom=true;QVERIFY(!useSystemWindowShadow(facts));
        facts.forceSystem=true;QVERIFY(!useSystemWindowShadow(facts));
        facts.forceCustom=false;facts.assumeSystem=false;QVERIFY(useSystemWindowShadow(facts));
        facts.forceSystem=false;facts.displayFallback=false;
        facts.remoteSession=true;QVERIFY(!useSystemWindowShadow(facts));
        facts.remoteSession=false;facts.dwmComposition=false;QVERIFY(!useSystemWindowShadow(facts));
        facts.dwmComposition=true;facts.windows11=false;QVERIFY(!useSystemWindowShadow(facts));
    }
    void cancelledNativeSizeMoveReleasesSharedPointerOwnership(){
#ifndef Q_OS_WIN
        QSKIP("Windows native size/move cancellation");
#else
        FramelessWindow window;window.resize(640,480);window.showSavedState();QVERIFY(QTest::qWaitForWindowExposed(&window));
        QSignalSpy interaction(window.titleBar(),&TitleBar::nativeInteractionChanged);const auto hwnd=reinterpret_cast<HWND>(window.winId());
        SendMessageW(hwnd,WM_ENTERSIZEMOVE,0,0);QTRY_VERIFY(!interaction.isEmpty());QCOMPARE(interaction.last().at(0).toBool(),true);
        SendMessageW(hwnd,WM_CANCELMODE,0,0);QTRY_VERIFY(!interaction.last().at(0).toBool());
        const auto count=interaction.size();SendMessageW(hwnd,WM_EXITSIZEMOVE,0,0);QCOMPARE(interaction.size(),count);
#endif
    }
    void nativeExposureRepublishesShadowWithoutMovingWindow(){
#ifndef Q_OS_WIN
        QSKIP("Windows external shadow presentation contract");
#else
        FramelessWindow window;prepare(window);QVERIFY(QTest::qWaitForWindowExposed(&window));
        window.repaint();QCoreApplication::processEvents();
        HWND shadow=FindWindowExW(nullptr,nullptr,L"FramelessNativeShadowWindow",nullptr);QVERIFY(shadow);
        QTRY_VERIFY(IsWindowVisible(shadow));
        const auto position=window.pos();
        WindowServices::instance()->shadows.setNativeShadow(window.windowHandle(),false,QUrl("qrc:/ui_runtime/resources/window_shadow.png"),38,Theme::windowShadowOpacity(),Theme::windowCornerRadius,Theme::background);
        QVERIFY(!IsWindowVisible(shadow));
        ShowWindow(reinterpret_cast<HWND>(window.winId()),SW_HIDE);
        QTRY_VERIFY(!window.windowHandle()->isExposed());
        ShowWindow(reinterpret_cast<HWND>(window.winId()),SW_SHOWNOACTIVATE);
        QTRY_VERIFY(window.windowHandle()->isExposed());
        QTRY_VERIFY(window.windowHandle()->property("_frameBackingStoreSubmittedSize").toSize().isValid());
        QTRY_VERIFY(IsWindowVisible(shadow));QCOMPARE(window.pos(),position);
#endif
    }
    void minimizeRetiresTheIndependentShadowBeforeNativeTransition(){
#ifndef Q_OS_WIN
        QSKIP("Windows external shadow transition");
#else
        FramelessWindow window;prepare(window);QVERIFY(QTest::qWaitForWindowExposed(&window));
        window.repaint();QCoreApplication::processEvents();
        HWND shadow=FindWindowExW(nullptr,nullptr,L"FramelessNativeShadowWindow",nullptr);QVERIFY(shadow);
        QTRY_VERIFY(IsWindowVisible(shadow));window.showMinimized();
        QVERIFY2(!IsWindow(shadow),"A separately fading shadow must not remain at the old rectangle or follow the minimized target behind another application");
        window.restoreFromMinimized();QTRY_VERIFY_WITH_TIMEOUT(!window.isMinimized(),3000);
        shadow=FindWindowExW(nullptr,nullptr,L"FramelessNativeShadowWindow",nullptr);QVERIFY(shadow);
        QTRY_VERIFY_WITH_TIMEOUT(IsWindowVisible(shadow),3000);
#endif
    }
    void maximizedAlphaRasterKeepsWholeClient_data(){
        QTest::addColumn<int>("edge");
        QTest::addColumn<int>("entry");
        const QStringList edges={"taskbar-visible","autohide-bottom","autohide-top","autohide-left","autohide-right"};
        const QList<int> values={-1,3,1,0,2};
        const QStringList entries={"slot","button","system-command","caption-double-click"};
        for(int edge=0;edge<edges.size();++edge)for(int entry=0;entry<entries.size();++entry)
            QTest::newRow(qPrintable(edges[edge]+"-"+entries[entry]))<<values[edge]<<entry;
    }
    void maximizedAlphaRasterKeepsWholeClient(){
#ifndef Q_OS_WIN
        QSKIP("Win32 taskbar/client geometry contract");
#else
        QFETCH(int,edge);QFETCH(int,entry);
        ScopedAppbarQuery appbar(edge);QVERIFY(appbar.installed());
        FramelessWindow window;prepare(window);QVERIFY(QTest::qWaitForWindowExposed(&window));
        QTest::failOnWarning(QRegularExpression("UpdateLayeredWindowIndirect failed.*"));
        const HWND hwnd=reinterpret_cast<HWND>(window.winId());
        RECT normal={};QVERIFY(GetWindowRect(hwnd,&normal));
        if(entry==0)window.showMaximized();
        else if(entry==1)QTest::mouseClick(window.titleBar()->maximizeButton,Qt::LeftButton);
        else if(entry==2)SendMessageW(hwnd,WM_SYSCOMMAND,SC_MAXIMIZE,0);
        else SendMessageW(hwnd,WM_NCLBUTTONDBLCLK,HTCAPTION,MAKELPARAM(normal.left+60,normal.top+12));
        QTRY_VERIFY(window.isMaximized());QVERIFY(IsZoomed(hwnd));
        RECT frame={},client={};QVERIFY(GetWindowRect(hwnd,&frame));QVERIFY(GetClientRect(hwnd,&client));
        const QSize nativeSize(frame.right-frame.left,frame.bottom-frame.top);
        QCOMPARE(QSize(client.right,client.bottom),nativeSize);
        POINT origin={};QVERIFY(ClientToScreen(hwnd,&origin));
        QCOMPARE(origin.x,frame.left);QCOMPARE(origin.y,frame.top);
        const auto dpr=window.devicePixelRatioF();
        QVERIFY(qAbs(window.width()*dpr-nativeSize.width())<=1);
        QVERIFY(qAbs(window.height()*dpr-nativeSize.height())<=1);
        QVERIFY(!window.grab().isNull());
        QCOMPARE(window.backingStore()->size(),window.size());
        MONITORINFO monitor={};monitor.cbSize=sizeof(monitor);
        QVERIFY(GetMonitorInfoW(MonitorFromWindow(hwnd,MONITOR_DEFAULTTONEAREST),&monitor));
        auto *body=window.findChild<QWidget *>("sharedWindowBody");QVERIFY(body);
        QVERIFY(qAbs(body->width()*dpr-(monitor.rcWork.right-monitor.rcWork.left))<=1);
        QVERIFY(qAbs(body->height()*dpr-(monitor.rcWork.bottom-monitor.rcWork.top))<=1);
        window.showMinimized();QTRY_VERIFY(window.isMinimized());
        window.restoreFromMinimized();QTRY_VERIFY(window.isMaximized()&&!window.isMinimized());
        QVERIFY(GetWindowRect(hwnd,&frame));QVERIFY(GetClientRect(hwnd,&client));
        QCOMPARE(QSize(client.right,client.bottom),QSize(frame.right-frame.left,frame.bottom-frame.top));
        window.showNormal();QTRY_VERIFY(!window.isMaximized());
        RECT restored={};QVERIFY(GetWindowRect(hwnd,&restored));
        QCOMPARE(restored.left,normal.left);QCOMPARE(restored.top,normal.top);
        QCOMPARE(restored.right,normal.right);QCOMPARE(restored.bottom,normal.bottom);
#endif
    }
    void fullscreenAndOpaqueHostsRetainTaskbarPolicy_data(){
        QTest::addColumn<int>("edge");
        for(int edge=0;edge<4;++edge)QTest::newRow(qPrintable(QString::number(edge)))<<edge;
    }
    void fullscreenAndOpaqueHostsRetainTaskbarPolicy(){
#ifndef Q_OS_WIN
        QSKIP("Win32 taskbar/client geometry contract");
#else
        QFETCH(int,edge);
        ScopedAppbarQuery appbar(edge);QVERIFY(appbar.installed());
        FramelessWindow window;prepare(window);QVERIFY(QTest::qWaitForWindowExposed(&window));
        window.toggleFullScreen();QTRY_VERIFY(window.isFullScreen());
        const HWND fullscreen=reinterpret_cast<HWND>(window.winId());
        NCCALCSIZE_PARAMS calculated={};QVERIFY(GetWindowRect(fullscreen,&calculated.rgrc[0]));
        const RECT before=calculated.rgrc[0];
        SendMessageW(fullscreen,WM_NCCALCSIZE,TRUE,reinterpret_cast<LPARAM>(&calculated));
        QVERIFY(appbar.stateQueries>0);QVERIFY(appbar.edgeQueries>0);
        const RECT after=calculated.rgrc[0];
        QCOMPARE(after.left-before.left,edge==ABE_LEFT?2:0);
        QCOMPARE(after.top-before.top,edge==ABE_TOP?2:0);
        QCOMPARE(before.right-after.right,edge==ABE_RIGHT?2:0);
        QCOMPARE(before.bottom-after.bottom,edge==ABE_BOTTOM?2:0);
        window.toggleFullScreen();QTRY_VERIFY(!window.isFullScreen());
        appbar.stateQueries=0;appbar.edgeQueries=0;
        QWidget opaque;
        auto *title=new QWidget(&opaque);title->setGeometry(0,0,500,40);
        QWK::WidgetWindowAgent agent;agent.setup(&opaque);agent.setTitleBar(title);
        opaque.resize(500,340);opaque.show();QVERIFY(QTest::qWaitForWindowExposed(&opaque));
        opaque.showMaximized();QTRY_VERIFY(opaque.isMaximized());
        QVERIFY(appbar.stateQueries>0);QVERIFY(appbar.edgeQueries>0);
#endif
    }
    void windowStateDiagnosticsNeedNoTraceFlag(){
        const auto previous=qgetenv("WIDGETS_TRACE_FRAMES");
        qunsetenv("WIDGETS_TRACE_FRAMES");
        const auto restore=qScopeGuard([&]{
            if(previous.isNull())qunsetenv("WIDGETS_TRACE_FRAMES");
            else qputenv("WIDGETS_TRACE_FRAMES",previous);
        });
        FramelessWindow window;prepare(window);
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        QTest::ignoreMessage(QtInfoMsg,QRegularExpression("widgets-window-state state-request.*client.*backing.*"));
        QTest::ignoreMessage(QtInfoMsg,QRegularExpression("widgets-window-state state-result.*client.*backing.*"));
        window.showMaximized();QTRY_VERIFY(window.isMaximized());
        QTest::ignoreMessage(QtInfoMsg,QRegularExpression("widgets-window-state state-request.*client.*backing.*"));
        QTest::ignoreMessage(QtInfoMsg,QRegularExpression("widgets-window-state state-result.*client.*backing.*"));
        window.showNormal();QTRY_VERIFY(!window.isMaximized());
    }
    void layeredFlushClipsWin11NegativeDirtyRegion(){
#ifndef Q_OS_WIN
        QSKIP("Windows layered raster backend dirty-region contract");
#else
        FramelessWindow window;prepare(window);QVERIFY(QTest::qWaitForWindowExposed(&window));
        QVERIFY(!window.grab().isNull());
        auto *store=window.backingStore();QVERIFY(store);QVERIFY(store->handle());
        QTest::failOnWarning(QRegularExpression("UpdateLayeredWindowIndirect failed.*"));
        const HWND hwnd=reinterpret_cast<HWND>(window.winId());
        RECT before={};QVERIFY(GetWindowRect(hwnd,&before));
        for(const QRect &dirty:{QRect(9,-7,1920,1216),QRect(-16,0,400,240),
                               QRect(0,0,5000,5000),QRect(-100,-100,1,1)})
            store->handle()->flush(window.windowHandle(),QRegion(dirty),QPoint());
        RECT after={};QVERIFY(GetWindowRect(hwnd,&after));
        QCOMPARE(after.left,before.left);QCOMPARE(after.top,before.top);
        QCOMPARE(after.right,before.right);QCOMPARE(after.bottom,before.bottom);
#endif
    }
    void x11VisibleFrameHasEightResizeTargets(){
#ifndef FRAMELESS_NATIVE_HAS_X11_SHAPE
        QSKIP("X11 frame hit targets");
#else
        if(QGuiApplication::platformName()!="xcb")QSKIP("Requires native X11");
        FramelessWindow window;prepare(window);
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        auto *handle=window.windowHandle();QVERIFY(handle);
        const int inset=window.shadowInset();
        QCOMPARE(handle->property("qwk-frame-margins").value<QMargins>(),QMargins(inset,inset,inset,inset));
        const QRect body=window.rect().marginsRemoved(QMargins(inset,inset,inset,inset));
        const int left=body.left()+2,right=body.right()-2,top=body.top()+2,bottom=body.bottom()-2;
        const QList<QPair<QPoint,decltype(Qt::SizeHorCursor)>> targets={
            {{left,body.center().y()},Qt::SizeHorCursor},{{right,body.center().y()},Qt::SizeHorCursor},
            {{body.center().x(),top},Qt::SizeVerCursor},{{body.center().x(),bottom},Qt::SizeVerCursor},
            {{left,top},Qt::SizeFDiagCursor},{{right,bottom},Qt::SizeFDiagCursor},
            {{right,top},Qt::SizeBDiagCursor},{{left,bottom},Qt::SizeBDiagCursor}};
        for(const auto &target:targets){
            QTest::mouseMove(handle,body.center());
            QTest::mouseMove(handle,target.first);
            QTRY_COMPARE(window.cursor().shape(),target.second);
        }
#endif
    }
    void x11InputRegionTracksTheWholeVisibleClient(){
#ifndef FRAMELESS_NATIVE_HAS_X11_SHAPE
        QSKIP("X11 input shape contract");
#else
        if(QGuiApplication::platformName()!="xcb")QSKIP("Requires native X11");
        FramelessWindow window;prepare(window);QVERIFY(window.customChrome());
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        auto *display=sharedXDisplay();QVERIFY(display);
        for(const QSize size:{QSize(940,620),QSize(1100,730),QSize(760,530)}){
            window.resize(size);
            QTRY_COMPARE(x11WindowSizePx(display,window.winId()),nativeSizePx(window.size(),window.devicePixelRatioF()));
            const int margin=nativePx(window.shadowInset(),window.devicePixelRatioF());
            const QSize pixels=nativeSizePx(window.size(),window.devicePixelRatioF());
            int count=0,order=0;auto *rectangles=XShapeGetRectangles(display,window.winId(),ShapeInput,&count,&order);
            QRegion actual;
            for(int i=0;i<count;++i)actual+=QRect(rectangles[i].x,rectangles[i].y,rectangles[i].width,rectangles[i].height);
            if(rectangles)XFree(rectangles);
            QCOMPARE(actual,QRegion(QRect(margin,margin,pixels.width()-2*margin,pixels.height()-2*margin)));
        }
#endif
    }
    void linuxDesktopSelectionMatchesSupportedReferenceTokens(){
#ifndef Q_OS_LINUX
        QSKIP("Linux desktop selection");
#else
        if(QGuiApplication::platformName()!="xcb")QSKIP("Requires native X11");
        const QList<QByteArray> keys={"FRAMELESS_FORCE_CUSTOM_CHROME","FRAMELESS_FORCE_SYSTEM_CHROME","XDG_SESSION_TYPE",
            "XDG_CURRENT_DESKTOP","XDG_SESSION_DESKTOP","DESKTOP_SESSION","WINDOW_MANAGER","FRAMELESS_LINUX_CUSTOM_CHROME_WM"};
        QMap<QByteArray,QByteArray> saved;for(const auto &key:keys){saved[key]=qgetenv(key);qunsetenv(key);}
        const auto restore=qScopeGuard([&]{for(const auto &key:keys){if(saved[key].isNull())qunsetenv(key);else qputenv(key,saved[key]);}});
        qputenv("XDG_SESSION_TYPE","x11");
        for(const char *key:{"XDG_CURRENT_DESKTOP","XDG_SESSION_DESKTOP","DESKTOP_SESSION","WINDOW_MANAGER"}){
            for(const char *desktop:{"GNOME","X-Cinnamon","MATE","XFCE","KDE","plasma"}){
                qputenv(key,desktop);FramelessWindow window;QVERIFY2(window.customChrome(),desktop);
            }
            qunsetenv(key);
        }
        qputenv("XDG_CURRENT_DESKTOP","unknown");{FramelessWindow window;QVERIFY(!window.customChrome());}
        qputenv("FRAMELESS_LINUX_CUSTOM_CHROME_WM","other;unknown");{FramelessWindow window;QVERIFY(window.customChrome());}
        qputenv("XDG_SESSION_TYPE","wayland");{FramelessWindow window;QVERIFY(!window.customChrome());}
        qputenv("FRAMELESS_FORCE_CUSTOM_CHROME","1");{FramelessWindow window;QVERIFY(window.customChrome());}
        qputenv("FRAMELESS_FORCE_SYSTEM_CHROME","1");{FramelessWindow window;QVERIFY(!window.customChrome());}
#endif
    }
    void projectWindowsBackendIsLoaded(){
#ifndef Q_OS_WIN
        QSKIP("Windows platform plugin provenance");
#else
        const HMODULE module=GetModuleHandleW(L"qwindows.dll");QVERIFY(module);
        wchar_t path[32768]={};QVERIFY(GetModuleFileNameW(module,path,32768));
        QCOMPARE(QFileInfo(QString::fromWCharArray(path)).canonicalFilePath(),
                 QFileInfo(QCoreApplication::applicationDirPath()+"/platforms/qwindows.dll").canonicalFilePath());
#endif
    }
    void repaintPreservesNativePositionAtFractionalDpi(){
#ifndef Q_OS_WIN
        QSKIP("Windows layered presentation position contract");
#else
        FramelessWindow window;prepare(window);QVERIFY(QTest::qWaitForWindowExposed(&window));
        const HWND hwnd=reinterpret_cast<HWND>(window.winId());
        for(int offset=0;offset<15;++offset){
            const int x=302+offset,y=202+offset;
            QVERIFY(SetWindowPos(hwnd,nullptr,x,y,0,0,SWP_NOSIZE|SWP_NOZORDER|SWP_NOACTIVATE));
            RECT moved={};QVERIFY(GetWindowRect(hwnd,&moved));QCOMPARE(moved.left,LONG(x));QCOMPARE(moved.top,LONG(y));
            window.titleBar()->maximizeButton->update();window.update();
            QEvent request(QEvent::UpdateRequest);QCoreApplication::sendEvent(&window,&request);
            QCoreApplication::processEvents();
            RECT painted={};QVERIFY(GetWindowRect(hwnd,&painted));
            QCOMPARE(painted.left,moved.left);QCOMPARE(painted.top,moved.top);
        }
#endif
    }
    void windowsApplicationDoesNotAllocateConsole(){
#ifndef Q_OS_WIN
        QSKIP("PE subsystem is Windows-specific");
#else
        QFile file(QCoreApplication::applicationDirPath()+"/CRoundedFrame.exe");
        QVERIFY(file.open(QIODevice::ReadOnly));
        IMAGE_DOS_HEADER dos={};
        QCOMPARE(file.read(reinterpret_cast<char *>(&dos),sizeof(dos)),qint64(sizeof(dos)));
        QCOMPARE(dos.e_magic,WORD(IMAGE_DOS_SIGNATURE));QVERIFY(dos.e_lfanew>0);
        QVERIFY(file.seek(dos.e_lfanew));DWORD signature=0;
        QCOMPARE(file.read(reinterpret_cast<char *>(&signature),sizeof(signature)),qint64(sizeof(signature)));
        QCOMPARE(signature,DWORD(IMAGE_NT_SIGNATURE));
        QVERIFY(file.seek(dos.e_lfanew+sizeof(DWORD)+sizeof(IMAGE_FILE_HEADER)+offsetof(IMAGE_OPTIONAL_HEADER,Subsystem)));
        WORD subsystem=0;
        QCOMPARE(file.read(reinterpret_cast<char *>(&subsystem),sizeof(subsystem)),qint64(sizeof(subsystem)));
        QCOMPARE(subsystem,WORD(IMAGE_SUBSYSTEM_WINDOWS_GUI));
#endif
    }
    void nativePixelResizeInvalidatesBeforePartialUpdate(){
#ifndef Q_OS_WIN
        QSKIP("Windows native pixel versus logical resize contract");
#else
        class RecordingWindow final:public FramelessWindow {
        public:
            QRegion painted;
        protected:
            void paintEvent(QPaintEvent *event) override {
                painted+=event->region();FramelessWindow::paintEvent(event);
            }
        } window;
        prepare(window);QVERIFY(QTest::qWaitForWindowExposed(&window));
        auto *body=window.findChild<QWidget *>("sharedWindowBody");QVERIFY(body);
        body->setMaximumSize(200,120);QCoreApplication::processEvents();
        // Isolate the contract: native pixels change before Qt receives a
        // logical resize. Real mouse/DPI presentation is checked separately.
        class PendingNativeResize final:public QAbstractNativeEventFilter {
        public:
            HWND target=nullptr;
            bool nativeEventFilter(const QByteArray &,void *message,qintptr *result) override {
                const auto *msg=static_cast<MSG *>(message);
                if(msg&&msg->hwnd==target&&(msg->message==WM_WINDOWPOSCHANGED||msg->message==WM_SIZE)){
                    *result=0;return true;
                }
                return false;
            }
        } pending;
        pending.target=reinterpret_cast<HWND>(window.winId());
        RECT original={};QVERIFY(GetWindowRect(pending.target,&original));
        qApp->installNativeEventFilter(&pending);
        const BOOL changed=SetWindowPos(pending.target,nullptr,0,0,
            original.right-original.left-1,original.bottom-original.top,
            SWP_NOMOVE|SWP_NOZORDER|SWP_NOACTIVATE);
        qApp->removeNativeEventFilter(&pending);QVERIFY(changed);
        window.painted=QRegion();window.update(QRect(12,12,2,2));
        QEvent update(QEvent::UpdateRequest);QCoreApplication::sendEvent(&window,&update);
        QVERIFY2(window.painted.contains(QPoint(window.width()-20,window.height()-20)),
            "Native resize was submitted with only a partial widget repaint");
#endif
    }
    void sharedWindowOutlineFollowsTheme(){
        const bool previous=Theme::dark;
        for(bool dark:{false,true}){
            Theme::setDark(dark);FramelessWindow window;prepare(window);
            if(!window.customChrome())continue;
            QVERIFY(QTest::qWaitForWindowExposed(&window));
            if(!window.externalWindowShadow()&&window.nativeSystemBorder())continue;
            auto *body=window.findChild<QWidget *>("sharedWindowBody");QVERIFY(body);
            const QImage image=window.grab(body->geometry()).toImage();
            const QColor edge=image.pixelColor(image.width()/2,0);
            if(dark){
                QImage expected(1,1,QImage::Format_ARGB32_Premultiplied);expected.fill(image.pixelColor(image.width()/2,1));
                {QPainter p(&expected);p.fillRect(expected.rect(),Theme::windowOutlineColor());}
                QCOMPARE(edge,expected.pixelColor(0,0));
            }
            else {
                QImage expected(1,1,QImage::Format_ARGB32_Premultiplied);expected.fill(image.pixelColor(image.width()/2,1));
                {QPainter p(&expected);p.fillRect(expected.rect(),Theme::windowOutlineColor());}
                QCOMPARE(edge,expected.pixelColor(0,0));
            }
            const QColor corner=image.pixelColor(0,0);
            if(window.shadowInset()>0){
                QVERIFY(corner.alpha()>0&&corner.alpha()<255);
                QCOMPARE(corner.red(),0);QCOMPARE(corner.green(),0);QCOMPARE(corner.blue(),0);
            }else if(window.externalWindowShadow())QCOMPARE(corner.alpha(),0);
        }
        Theme::setDark(previous);
    }
    void savedMaximizedStartupShowsWidgetAndPaintsContent(){
        const QString key=QStringLiteral("restart-visible-contract");
        auto settings=RuntimePaths::windowSettings();settings.remove(key);
        const auto cleanup=qScopeGuard([&]{settings.remove(key);});
        const QRect normal(70,80,640,480);
        settings.setValue(key+"/normalGeometry",normal);settings.setValue(key+"/state",int(Qt::WindowMaximized));settings.sync();
        struct PaintedContent final : QWidget {
            int paints=0;
            void paintEvent(QPaintEvent *) override {++paints;QPainter painter(this);painter.fillRect(rect(),QColor("#249763"));}
        };
        for(int cycle=0;cycle<2;++cycle){
            FramelessWindow window;auto *content=new PaintedContent;window.setContent(content);
            window.setStateKey(key);window.showSavedState();
            QVERIFY(QTest::qWaitForWindowExposed(&window));
            QVERIFY2(window.isVisible(),"Native maximization must also complete QWidget visibility");
            QVERIFY(content->isVisible());QTRY_VERIFY(content->paints>0);
            QVERIFY(window.isMaximized());
            const auto image=window.grab().toImage();const auto point=content->mapTo(&window,content->rect().center())*image.devicePixelRatio();
            QCOMPARE(image.pixelColor(point),QColor("#249763"));
            window.showNormal();QTRY_VERIFY(!window.isMaximized());QCOMPARE(window.size(),normal.size());
            window.showMaximized();QTRY_VERIFY(window.isMaximized());window.close();
        }
    }
    void maximizeRestoreMinimizeAndRestartMatrix(){
#ifndef Q_OS_WIN
        QSKIP("Native Windows state and placement matrix");
#else
        QTemporaryDir directory;QVERIFY(directory.isValid());
        const QByteArray previous=qgetenv("WIDGETS_DRIVE_STATE_DIR");
        qputenv("WIDGETS_DRIVE_STATE_DIR",directory.path().toUtf8());
        const auto restoreEnvironment=qScopeGuard([&]{
            if(previous.isNull())qunsetenv("WIDGETS_DRIVE_STATE_DIR");
            else qputenv("WIDGETS_DRIVE_STATE_DIR",previous);
        });
        for(int entry=0;entry<3;++entry){
            const QString key=QStringLiteral("state-matrix-%1").arg(entry);
            RECT original={};
            const auto transition=[entry](FramelessWindow &window,bool maximize){
                HWND hwnd=reinterpret_cast<HWND>(window.winId());
                if(entry==0)QTest::mouseClick(window.titleBar()->maximizeButton,Qt::LeftButton);
                else if(entry==1){
                    const QPoint point=window.titleBar()->mapToGlobal(QPoint(100,20));
                    SendMessageW(hwnd,WM_NCLBUTTONDBLCLK,HTCAPTION,MAKELPARAM(point.x(),point.y()));
                }else PostMessageW(hwnd,WM_SYSCOMMAND,maximize?SC_MAXIMIZE:SC_RESTORE,0);
            };
            {
                FramelessWindow window;window.setStateKey(key);prepare(window);
                QVERIFY(QTest::qWaitForWindowExposed(&window));
                HWND hwnd=reinterpret_cast<HWND>(window.winId());GetWindowRect(hwnd,&original);
                for(int cycle=0;cycle<2;++cycle){
                    transition(window,true);QTRY_VERIFY(window.isMaximized());QTRY_VERIFY(IsZoomed(hwnd));
                    WINDOWPLACEMENT placement={};placement.length=sizeof(placement);
                    QVERIFY(GetWindowPlacement(hwnd,&placement));
                    QCOMPARE(placement.rcNormalPosition.right-placement.rcNormalPosition.left,original.right-original.left);
                    QCOMPARE(placement.rcNormalPosition.bottom-placement.rcNormalPosition.top,original.bottom-original.top);
                    window.showMinimized();QTRY_VERIFY(IsIconic(hwnd));QTRY_VERIFY(window.isMinimized());
                    window.restoreFromMinimized();QTRY_VERIFY(!IsIconic(hwnd));QTRY_VERIFY(IsZoomed(hwnd));
                    QTRY_VERIFY(window.isMaximized()&&!window.isMinimized());
                    transition(window,false);QTRY_VERIFY(!window.isMaximized());QTRY_VERIFY(!IsZoomed(hwnd));
                    RECT normal={};GetWindowRect(hwnd,&normal);
                    QCOMPARE(normal.right-normal.left,original.right-original.left);
                    QCOMPARE(normal.bottom-normal.top,original.bottom-original.top);
                }
                transition(window,true);QTRY_VERIFY(IsZoomed(hwnd));window.close();
            }
            {
                FramelessWindow window;window.setStateKey(key);window.showSavedState();
                QVERIFY(QTest::qWaitForWindowExposed(&window));
                QVERIFY(window.isVisible());
                HWND hwnd=reinterpret_cast<HWND>(window.winId());
                QTRY_VERIFY(window.isMaximized());QTRY_VERIFY(IsZoomed(hwnd));
                window.toggleMaximized();QTRY_VERIFY(!window.isMaximized());QTRY_VERIFY(!IsZoomed(hwnd));
                RECT normal={};GetWindowRect(hwnd,&normal);
                QCOMPARE(normal.right-normal.left,original.right-original.left);
                QCOMPARE(normal.bottom-normal.top,original.bottom-original.top);
                window.showMinimized();QTRY_VERIFY(IsIconic(hwnd));
                window.restoreFromMinimized();QTRY_VERIFY(!IsIconic(hwnd));QVERIFY(!window.isMaximized());
                window.close();
            }
            {
                FramelessWindow window;window.setStateKey(key);window.showSavedState();
                QVERIFY(QTest::qWaitForWindowExposed(&window));QVERIFY(!window.isMaximized());
                RECT normal={};GetWindowRect(reinterpret_cast<HWND>(window.winId()),&normal);
                QCOMPARE(normal.right-normal.left,original.right-original.left);
                QCOMPARE(normal.bottom-normal.top,original.bottom-original.top);window.close();
            }
        }
#endif
    }
    void hostBackgroundDoesNotDependOnChildCoverage() {
        FramelessWindow window;prepare(window);
        if(!window.customChrome())QSKIP("Custom backing-store surface");
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        auto *body=window.findChild<QWidget *>("sharedWindowBody");QVERIFY(body);
        QVERIFY(!body->autoFillBackground());
        body->setMaximumSize(300,180);window.resize(620,420);
        QCoreApplication::processEvents();
        const QImage image=window.grab().toImage();
        const int x=qRound((window.width()-window.shadowInset()-10)*window.devicePixelRatioF());
        QCOMPARE(image.pixelColor(x,image.height()/2).alpha(),255);
    }
    void nativeMaximizeKeepsWidgetGeometryInSync() {
#ifndef Q_OS_WIN
        QSKIP("Win32 native state transition");
#else
        FramelessWindow window;prepare(window);
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        HWND hwnd=reinterpret_cast<HWND>(window.winId());
        for(int i=0;i<3;++i){
            PostMessageW(hwnd,WM_SYSCOMMAND,SC_MAXIMIZE,0);
            QTRY_VERIFY(window.isMaximized());
            QTRY_VERIFY(IsZoomed(hwnd));
            RECT client={};GetClientRect(hwnd,&client);
            QTRY_COMPARE(qRound(window.width()*window.devicePixelRatioF()),client.right);
            QTRY_COMPARE(qRound(window.height()*window.devicePixelRatioF()),client.bottom);
            auto *body=window.findChild<QWidget *>("sharedWindowBody");QVERIFY(body);
            QTRY_COMPARE(body->geometry(),window.contentsRect().marginsRemoved(window.layout()->contentsMargins()));
            const QImage image=window.grab().toImage();
            QCOMPARE(image.pixelColor(image.width()-2,image.height()/2).alpha(),255);
            PostMessageW(hwnd,WM_SYSCOMMAND,SC_RESTORE,0);
            QTRY_VERIFY(!window.isMaximized());
        }
#endif
    }
    void allCornersHaveFractionalAlpha() {
        FramelessWindow window;prepare(window);
        if(!window.customChrome())QSKIP("Custom alpha chrome contract");
        window.resize(501,341);
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        auto *body=window.findChild<QWidget *>("sharedWindowBody");QVERIFY(body);
        auto *clip=dynamic_cast<CornerClip *>(window.findChild<QWidget *>("roundedCornerClip"));QVERIFY(clip);
        QCOMPARE(Theme::windowCornerRadius,10);QCOMPARE(clip->radius(),Theme::windowCornerRadius);
        const QImage image=window.grab(body->geometry()).toImage().convertToFormat(QImage::Format_ARGB32);
        const QString capture=qEnvironmentVariable("WIDGETS_CORNER_CAPTURE");
        if(!capture.isEmpty())QVERIFY(image.save(capture));
        for(const QPoint point:{QPoint(0,0),QPoint(image.width()-1,0),
                                QPoint(0,image.height()-1),QPoint(image.width()-1,image.height()-1)}){
            const QColor pixel=image.pixelColor(point);
            if(window.shadowInset()>0){
                QVERIFY2(pixel.alpha()>0&&pixel.alpha()<255,"Inline shadow must survive below the rounded content notch");
                QCOMPARE(pixel.red(),0);QCOMPARE(pixel.green(),0);QCOMPARE(pixel.blue(),0);
            }else QCOMPARE(pixel.alpha(),0);
        }
        QCOMPARE(qAlpha(image.pixel(image.width()/2,image.height()/2)),255);
        const int edge=qCeil(12*window.devicePixelRatioF());
        for(const QPoint corner:{QPoint(0,0),QPoint(image.width()-edge,0),
                                  QPoint(0,image.height()-edge),QPoint(image.width()-edge,image.height()-edge)}){
            bool partial=false;
            for(int y=0;y<edge;++y)for(int x=0;x<edge;++x){
                const int alpha=qAlpha(image.pixel(corner+QPoint(x,y)));
                partial|=alpha>0&&alpha<255;
            }
            QVERIFY2(partial,"Rounded edge has no antialiased alpha coverage");
        }
    }
    void titleButtonsUseSharedWindowState() {
        FramelessWindow window;
        prepare(window);
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        QCOMPARE(window.titleBar()->pinButton->size(),QSize(32,32));
        QCOMPARE(window.titleBar()->themeButton->size(),QSize(32,32));
#ifdef Q_OS_WIN
        RECT original={};GetWindowRect(reinterpret_cast<HWND>(window.winId()),&original);
#endif
        QTest::mouseClick(window.titleBar()->maximizeButton,Qt::LeftButton);
        QTRY_VERIFY(window.isMaximized());
        window.showMinimized();QTRY_VERIFY(window.isMinimized());
        window.restoreFromMinimized();QTRY_VERIFY(window.isMaximized()&&!window.isMinimized());
        window.toggleMaximized();QTRY_VERIFY(!window.isMaximized());
#ifdef Q_OS_WIN
        RECT restored={};GetWindowRect(reinterpret_cast<HWND>(window.winId()),&restored);
        QCOMPARE(restored.left,original.left);QCOMPARE(restored.top,original.top);
        QCOMPARE(restored.right,original.right);QCOMPARE(restored.bottom,original.bottom);
#endif
        window.toggleFullScreen();QTRY_VERIFY(window.isFullScreen());
        window.toggleFullScreen();QTRY_VERIFY(!window.isFullScreen());
        window.close();
    }
    void maximizeDoesNotExposeOutsideWorkArea() {
#ifndef Q_OS_WIN
        QSKIP("Win32 physical client/work-area contract; Linux desktop is separately checked");
#else
        FramelessWindow window;prepare(window);QVERIFY(QTest::qWaitForWindowExposed(&window));
        window.showMaximized();QTRY_VERIFY(window.isMaximized());QTest::qWait(100);
        HWND hwnd=reinterpret_cast<HWND>(window.winId());
          QVERIFY(IsZoomed(hwnd));
          RECT client={},frame={};GetClientRect(hwnd,&client);GetWindowRect(hwnd,&frame);
        MONITORINFO monitor={};monitor.cbSize=sizeof(monitor);
        QVERIFY(GetMonitorInfoW(MonitorFromWindow(hwnd,MONITOR_DEFAULTTONEAREST),&monitor));
          QCOMPARE(client.right,frame.right-frame.left);QCOMPARE(client.bottom,frame.bottom-frame.top);
          auto *body=window.findChild<QWidget *>("sharedWindowBody");QVERIFY(body);
          const qreal dpr=window.devicePixelRatioF();
          QVERIFY(qAbs(frame.left+body->x()*dpr-monitor.rcWork.left)<=1);
          QVERIFY(qAbs(frame.top+body->y()*dpr-monitor.rcWork.top)<=1);
          QVERIFY2(qAbs(body->width()*dpr-(monitor.rcWork.right-monitor.rcWork.left))<=1,
            qPrintable(QString("dpr=%1 widget=%2x%3 body=%4,%5 %6x%7 frame=%8,%9 %10x%11 work=%12,%13 %14x%15")
              .arg(dpr).arg(window.width()).arg(window.height()).arg(body->x()).arg(body->y())
              .arg(body->width()).arg(body->height()).arg(frame.left).arg(frame.top)
              .arg(frame.right-frame.left).arg(frame.bottom-frame.top).arg(monitor.rcWork.left).arg(monitor.rcWork.top)
              .arg(monitor.rcWork.right-monitor.rcWork.left).arg(monitor.rcWork.bottom-monitor.rcWork.top)));
          QVERIFY(qAbs(body->height()*dpr-(monitor.rcWork.bottom-monitor.rcWork.top))<=1);
#endif
    }
    void cornersRemainDuringLiveResize() {
#ifndef Q_OS_WIN
        QSKIP("Windows live-resize alpha contract");
#else
        FramelessWindow window;prepare(window);QVERIFY(QTest::qWaitForWindowExposed(&window));
        HWND hwnd=reinterpret_cast<HWND>(window.winId());
        QCOMPARE(window.grab().toImage().pixelColor(0,0).alpha(),0);
        SendMessageW(hwnd,WM_ENTERSIZEMOVE,0,0);
        window.resize(610,410);QCoreApplication::processEvents();
        QCOMPARE(window.grab().toImage().pixelColor(0,0).alpha(),0);
        SendMessageW(hwnd,WM_EXITSIZEMOVE,0,0);
        window.showMaximized();QTRY_VERIFY(window.isMaximized());
        QCOMPARE(window.grab().toImage().pixelColor(0,0).alpha(),255);
        window.showNormal();QTRY_VERIFY(!window.isMaximized());
        QCOMPARE(window.grab().toImage().pixelColor(0,0).alpha(),0);
#endif
    }
    void nativeEraseDoesNotOverwriteWidgetContents() {
#ifndef Q_OS_WIN
        QSKIP("Win32 backing-store contract");
#else
        FramelessWindow window;
        auto *content=new QWidget;
        content->setAutoFillBackground(true);
        QPalette palette=content->palette();
        palette.setColor(QPalette::Window,QColor(20,180,70));
        content->setPalette(palette);
        window.setContent(content);window.resize(500,340);window.showSavedState();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        QTest::qWait(100);
        HWND hwnd=reinterpret_cast<HWND>(window.winId());
        const QPoint center=content->mapTo(&window,content->rect().center());
        const qreal dpr=window.devicePixelRatioF();
        HDC dc=GetDC(hwnd);
        const int x=qRound(center.x()*dpr), y=qRound(center.y()*dpr);
        const COLORREF before=GetPixel(dc,x,y);
        SendMessageW(hwnd,WM_ERASEBKGND,reinterpret_cast<WPARAM>(dc),0);
        QCOMPARE(GetPixel(dc,x,y),before);
        ReleaseDC(hwnd,dc);
#endif
    }
    void resizingDoesNotRecursivelyRecalculateClient() {
#ifndef Q_OS_WIN
        QSKIP("Win32 synchronous region reentrancy contract");
#else
        struct Counter : QAbstractNativeEventFilter {
            int calculations=0;
            bool nativeEventFilter(const QByteArray &,void *message,qintptr *) override {
                if(static_cast<MSG *>(message)->message==WM_NCCALCSIZE)++calculations;
                return false;
            }
        } counter;
        FramelessWindow window;prepare(window);
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        qApp->installNativeEventFilter(&counter);
        window.resize(620,420);
        QCoreApplication::processEvents();
        qApp->removeNativeEventFilter(&counter);
        QVERIFY2(counter.calculations<16,qPrintable(QString::number(counter.calculations)));
#endif
    }
    void childDimensionExemptionPrecedesTheOverlapRatio(){
        QWindow parent,child;
        parent.setGeometry(100,100,800,600);
        child.setGeometry(110,110,600,400);
        QVERIFY(WindowHierarchy::childIsMostlyInsideParent(&child,&parent));
        for(const auto size:{QSize(801,400),QSize(600,601),QSize(801,601)}){
            child.setGeometry(QRect(QPoint(100,100),size));
            QVERIFY(!WindowHierarchy::childIsMostlyInsideParent(&child,&parent));
        }
        child.setGeometry(parent.geometry());
        QVERIFY(WindowHierarchy::childIsMostlyInsideParent(&child,&parent));
        child.setGeometry(900,800,600,400);
        QVERIFY(!WindowHierarchy::childIsMostlyInsideParent(&child,&parent));
    }
    void hierarchyPreservesExplicitTopmostBands_data(){
        QTest::addColumn<bool>("parentPinned");QTest::addColumn<bool>("childPinned");QTest::addColumn<bool>("attached");
        for(bool parent:{false,true})for(bool child:{false,true})for(bool attached:{false,true})
            QTest::newRow(qPrintable(QString("parent-%1-child-%2-attached-%3").arg(parent).arg(child).arg(attached)))<<parent<<child<<attached;
    }
    void hierarchyPreservesExplicitTopmostBands(){
#ifndef Q_OS_WIN
        QSKIP("Windows topmost stack-band policy; X11 retains its existing EWMH policy");
#else
        QFETCH(bool,parentPinned);QFETCH(bool,childPinned);QFETCH(bool,attached);
        FramelessWindow parent;prepare(parent,{100,100});
        FramelessWindow child(&parent);prepare(child,attached?QPoint(120,120):QPoint(900,600));
        QVERIFY(QTest::qWaitForWindowExposed(&parent));QVERIFY(QTest::qWaitForWindowExposed(&child));
        parent.setPinned(parentPinned);
        QCOMPARE(bool(GetWindowLongPtrW(reinterpret_cast<HWND>(parent.winId()),GWL_EXSTYLE)&WS_EX_TOPMOST),parentPinned);
        child.setPinned(childPinned);
        const HWND root=reinterpret_cast<HWND>(parent.winId()),peer=reinterpret_cast<HWND>(child.winId());
        const auto pinned=[](HWND hwnd){return bool(GetWindowLongPtrW(hwnd,GWL_EXSTYLE)&WS_EX_TOPMOST);};
        const auto above=[](HWND upper,HWND lower){for(auto hwnd=upper;hwnd;hwnd=GetWindow(hwnd,GW_HWNDNEXT))if(hwnd==lower)return true;return false;};
        QCOMPARE(pinned(root),parentPinned);QCOMPARE(pinned(peer),childPinned);
        auto *filter=static_cast<QAbstractNativeEventFilter *>(&WindowServices::instance()->hierarchy);
        for(int cycle=0;cycle<3;++cycle)for(HWND target:{root,peer})for(UINT message:{UINT(WM_LBUTTONDOWN),UINT(WM_SYSCOMMAND)}){
            MSG native={};native.hwnd=target;native.message=message;native.wParam=message==WM_SYSCOMMAND?SC_RESTORE:0;
            qintptr result=0;filter->nativeEventFilter("windows_generic_MSG",&native,&result);
            QCOMPARE(pinned(root),parentPinned);QCOMPARE(pinned(peer),childPinned);
            QCOMPARE(parent.titleBar()->pinButton->isChecked(),parentPinned);QCOMPARE(child.titleBar()->pinButton->isChecked(),childPinned);
            if(parentPinned!=childPinned)QVERIFY(above(childPinned?peer:root,childPinned?root:peer));
        }
        // Explicit unpin must also win over an attached child's pin.
        parent.setPinned(false);child.setPinned(false);
        QVERIFY(!pinned(root));QVERIFY(!pinned(peer));
#endif
    }
    void detachedChildCanReclaimFrontAfterAnInProcessDropActivation(){
#ifndef Q_OS_WIN
        QSKIP("Windows in-process native activation routing");
#else
        FramelessWindow parent;prepare(parent,{100,100});FramelessWindow child(&parent);prepare(child,{900,600});
        QVERIFY(QTest::qWaitForWindowExposed(&parent));QVERIFY(QTest::qWaitForWindowExposed(&child));
        QVERIFY(!WindowHierarchy::childIsMostlyInsideParent(child.windowHandle(),parent.windowHandle()));
        const auto above=[](HWND upper,HWND lower){for(auto hwnd=upper;hwnd;hwnd=GetWindow(hwnd,GW_HWNDNEXT))if(hwnd==lower)return true;return false;};
        const auto root=reinterpret_cast<HWND>(parent.winId()),peer=reinterpret_cast<HWND>(child.winId());
        auto *filter=static_cast<QAbstractNativeEventFilter *>(&WindowServices::instance()->hierarchy);
        for(const auto message:{UINT(WM_MOUSEACTIVATE),UINT(WM_LBUTTONDOWN),UINT(WM_NCLBUTTONDOWN)}){
            QVERIFY(SetWindowPos(root,HWND_TOP,0,0,0,0,SWP_NOMOVE|SWP_NOSIZE|SWP_NOACTIVATE));QVERIFY(above(root,peer));
            MSG native{};native.hwnd=peer;native.message=message;qintptr result=0;filter->nativeEventFilter("windows_generic_MSG",&native,&result);
            QVERIFY2(above(peer,root),"A clicked detached child must not stay trapped behind its drag target until another focus cycle");
        }
#endif
    }
    void activatingANestedBranchDoesNotRaiseItsAncestors_data(){
        QTest::addColumn<int>("depth");QTest::addColumn<bool>("attached");
        for(int depth:{1,2,4})for(bool attached:{false,true})
            QTest::newRow(qPrintable(QString("depth-%1-attached-%2").arg(depth).arg(attached)))<<depth<<attached;
    }
    void activatingANestedBranchDoesNotRaiseItsAncestors(){
#ifndef Q_OS_WIN
        QSKIP("Windows native cross-application promotion; retain X11 transient policy");
#else
        QFETCH(int,depth);QFETCH(bool,attached);
        FramelessWindow root;prepare(root,{100,100});
        QList<FramelessWindow *> ancestors{&root};
        for(int level=1;level<=depth;++level){
            auto *child=new FramelessWindow(ancestors.last());
            prepare(*child,attached?QPoint(100+level*10,100+level*10):QPoint(800+level*30,500+level*30));
            ancestors.append(child);
        }
        QWidget unrelated;unrelated.resize(250,150);unrelated.show();
        QVERIFY(QTest::qWaitForWindowExposed(&unrelated));
        const auto above=[](HWND upper,HWND lower){for(auto hwnd=upper;hwnd;hwnd=GetWindow(hwnd,GW_HWNDNEXT))if(hwnd==lower)return true;return false;};
        const auto other=reinterpret_cast<HWND>(unrelated.winId());
        auto *filter=static_cast<QAbstractNativeEventFilter *>(&WindowServices::instance()->hierarchy);
        const auto target=reinterpret_cast<HWND>(ancestors.last()->winId());
        for(int cycle=0;cycle<3;++cycle){
            QVERIFY(SetWindowPos(other,HWND_TOP,0,0,0,0,SWP_NOMOVE|SWP_NOSIZE|SWP_NOACTIVATE));
            QVERIFY(SetWindowPos(target,HWND_TOP,0,0,0,0,SWP_NOMOVE|SWP_NOSIZE|SWP_NOACTIVATE));
            MSG native{};native.hwnd=target;native.message=WM_SYSCOMMAND;native.wParam=SC_RESTORE;
            qintptr result=0;filter->nativeEventFilter("windows_generic_MSG",&native,&result);
            QVERIFY(above(target,other));
            for(int index=0;index<depth;++index)
                QVERIFY2(above(other,reinterpret_cast<HWND>(ancestors[index]->winId())),"Activating a nested independent branch raised an ancestor across an unrelated window");
        }
#endif
    }
    void hierarchyThresholdAndDestruction() {
        FramelessWindow root;prepare(root,{120,120});
        auto *child=new FramelessWindow(&root);prepare(*child,{150,150});
        QTRY_VERIFY(WindowHierarchy::childIsMostlyInsideParent(child->windowHandle(),root.windowHandle()));
        child->move(900,700);QCoreApplication::processEvents();
        // X11 placement is acknowledged asynchronously by the window manager.
        QTRY_VERIFY(!WindowHierarchy::childIsMostlyInsideParent(child->windowHandle(),root.windowHandle()));
        QPointer<QWindow> native=child->windowHandle();delete child;
        QVERIFY(native.isNull());
    }
    void repeatedNativeWindowDestructionReleasesHelpers() {
        for(int i=0;i<4;++i){
            auto *window=new FramelessWindow;prepare(*window);
            QVERIFY(QTest::qWaitForWindowExposed(window));
            QPointer<QWindow> native=window->windowHandle();delete window;
            QVERIFY(native.isNull());
        }
    }
    void systemChromeNeverCallsAnUninitializedCustomAgent(){
#ifndef Q_OS_WIN
        QSKIP("Windows system-chrome owner contract");
#else
        const auto old=qgetenv("FRAMELESS_FORCE_SYSTEM_CHROME");
        const auto restore=qScopeGuard([&]{if(old.isNull())qunsetenv("FRAMELESS_FORCE_SYSTEM_CHROME");else qputenv("FRAMELESS_FORCE_SYSTEM_CHROME",old);});
        qputenv("FRAMELESS_FORCE_SYSTEM_CHROME","1");FramelessWindow window;QVERIFY(!window.customChrome());
        QAction action(&window);bool opened=false;
        window.setTitleMenuAction(&action,[&](QWidget *,QAction *actual,QPoint){opened=actual==&action;return static_cast<QMenu *>(nullptr);});
        window.showTitleSystemMenu({});QVERIFY(opened);
        window.setTitleMenuAction(nullptr,{});
#endif
    }
};
QTEST_MAIN(WindowShellTest)
#include "window_shell_test.moc"
