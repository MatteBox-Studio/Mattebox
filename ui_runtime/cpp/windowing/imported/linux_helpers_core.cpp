#ifdef FRAMELESS_NATIVE_HAS_X11_SHAPE
#include <QtCore/QRegularExpression>
#include <QtCore/QSettings>
#include <QtCore/QDir>
#include <QtCore/QDebug>
#include <QtGui/QGuiApplication>
#include <QtGui/QScreen>
#include <QtGui/qguiapplication_platform.h>
#include <cmath>
#include "../linux_helpers.h"
Display *sharedXDisplay() {
    // Offscreen/minimal/Wayland winId values are not X11 resource IDs, even
    // when DISPLAY happens to be inherited from a desktop session. All native
    // callers, including region cleanup, must share this backend boundary.
    if (QGuiApplication::platformName().compare(QStringLiteral("xcb"), Qt::CaseInsensitive) != 0)
        return nullptr;
    static Display *display = nullptr;
    static bool initialized = false;
    if (!initialized) {
        initialized = true;
        display = XOpenDisplay(nullptr);
    }
    return display;
}

bool x11CompositorRunning() {
    // 查到真结果后缓存：合成器开关不会在软件跑着的时候变。但
    // sharedXDisplay() 给空时不能缓存——那可能只是 QApplication
    // 还没建好/平台还没定（实测：过早调用把“有合成器”缓存死，
    // 无合成器下弹窗圆角黑底怎么裁都裁不掉）。不是 X11
    // （Wayland 自带合成）时每次都按“有合成器”算，不缓存。
    static int cached = -1;
    if (cached >= 0)
        return cached != 0;
    Display *display = sharedXDisplay();
    if (!display)
        return true;
    const QString name =
        QStringLiteral("_NET_WM_CM_S%1").arg(DefaultScreen(display));
    const Atom selection =
        XInternAtom(display, name.toLatin1().constData(), True);
    cached = (selection != None &&
              XGetSelectionOwner(display, selection) != None) ? 1 : 0;
    return cached != 0;
}

bool canUseX11Shape() {
    Display *display = sharedXDisplay();
    if (!display)
        return false;
    int eventBase = 0;
    int errorBase = 0;
    return QGuiApplication::platformName().compare(QStringLiteral("xcb"), Qt::CaseInsensitive) == 0
           && XShapeQueryExtension(display, &eventBase, &errorBase);
}

qreal normalizedDpr(qreal dpr) {
    return qMax<qreal>(1.0, dpr > 0.0 ? dpr : 1.0);
}

int nativeCornerRadiusPx(int radius, qreal dpr) {
    if (radius <= 0)
        return 0;
    return qMax(1, int(std::lround(qreal(radius) * normalizedDpr(dpr))));
}

int nativePx(int value, qreal dpr) {
    if (value <= 0)
        return 0;
    return qMax(1, int(std::lround(qreal(value) * normalizedDpr(dpr))));
}

QSize nativeSizePx(const QSize &size, qreal dpr) {
    if (!size.isValid())
        return {};
    const qreal scale = normalizedDpr(dpr);
    return QSize(qMax(1, int(std::lround(qreal(size.width()) * scale))),
                 qMax(1, int(std::lround(qreal(size.height()) * scale))));
}

QSize x11WindowSizePx(Display *display, Window window) {
    if (!display || !window)
        return {};
    XWindowAttributes attrs = {};
    if (XGetWindowAttributes(display, window, &attrs) && attrs.width > 0 && attrs.height > 0)
        return QSize(attrs.width, attrs.height);
    return {};
}

bool dprTraceEnabled() {
    return qEnvironmentVariableIsSet("QROUNDEDFRAME_DPR_TRACE");
}

qreal readXftDpiDpr(Display *display) {
    if (!display)
        return 0.0;
    char *resourceManager = XResourceManagerString(display);
    if (!resourceManager)
        return 0.0;
    const QString text = QString::fromLocal8Bit(resourceManager);
    const QRegularExpression re(QStringLiteral(R"(^\s*Xft\.dpi:\s*([0-9]+(?:\.[0-9]+)?))"),
                                QRegularExpression::MultilineOption);
    const QRegularExpressionMatch match = re.match(text);
    if (!match.hasMatch())
        return 0.0;
    bool ok = false;
    const qreal dpi = match.captured(1).toDouble(&ok);
    if (!ok || dpi <= 0.0)
        return 0.0;
    return qMax<qreal>(1.0, dpi / 96.0);
}

qreal readKdeScaleFactorDpr() {
    const QString desktop = QStringList{
        QString::fromLocal8Bit(qgetenv("XDG_CURRENT_DESKTOP")),
        QString::fromLocal8Bit(qgetenv("XDG_SESSION_DESKTOP")),
        QString::fromLocal8Bit(qgetenv("DESKTOP_SESSION")),
    }.join(u';').toLower();
    if (!desktop.contains(QStringLiteral("kde")) && !desktop.contains(QStringLiteral("plasma")))
        return 0.0;
    const QString path = QDir::homePath() + QStringLiteral("/.config/kdeglobals");
    QSettings settings(path, QSettings::IniFormat);
    settings.beginGroup(QStringLiteral("KScreen"));
    const qreal scale = settings.value(QStringLiteral("ScaleFactor"), 0.0).toDouble();
    const QString screenScaleFactors = settings.value(QStringLiteral("ScreenScaleFactors")).toString();
    settings.endGroup();
    if (scale > 0.0)
        return qMax<qreal>(1.0, scale);
    const QStringList parts = screenScaleFactors.split(u';', Qt::SkipEmptyParts);
    for (const QString &part : parts) {
        const int equals = part.lastIndexOf(u'=');
        if (equals < 0)
            continue;
        bool ok = false;
        const qreal value = part.mid(equals + 1).toDouble(&ok);
        if (ok && value > 0.0)
            return qMax<qreal>(1.0, value);
    }
    return 0.0;
}

XRectangle makeRect(short x, short y, unsigned short width, unsigned short height) {
    XRectangle rect = {};
    rect.x = x;
    rect.y = y;
    rect.width = width;
    rect.height = height;
    return rect;
}

void setGtkFrameExtentsForWindow(QWindow *window, const QMargins &margins, qreal dpr) {
    Display *display = sharedXDisplay();
    if (!display || !window || QGuiApplication::platformName().compare(QStringLiteral("xcb"), Qt::CaseInsensitive) != 0)
        return;
    const Window xwindow = static_cast<Window>(window->winId());
    if (!xwindow)
        return;
    const Atom atom = XInternAtom(display, "_GTK_FRAME_EXTENTS", False);
    const long values[4] = {
        nativePx(margins.left(), dpr),
        nativePx(margins.right(), dpr),
        nativePx(margins.top(), dpr),
        nativePx(margins.bottom(), dpr),
    };
    XChangeProperty(display, xwindow, atom, XA_CARDINAL, 32, PropModeReplace,
                    reinterpret_cast<const unsigned char *>(values), 4);
    XFlush(display);
}

QString linuxDesktopText()
{
    const QString desktop = QStringList{
        QString::fromLocal8Bit(qgetenv("XDG_CURRENT_DESKTOP")),
        QString::fromLocal8Bit(qgetenv("XDG_SESSION_DESKTOP")),
        QString::fromLocal8Bit(qgetenv("DESKTOP_SESSION")),
    }.join(u';').toLower();
    return desktop;
}

bool desktopNeedsNormalWindowType()
{
    const QString desktop = linuxDesktopText();
    return desktop.contains(QStringLiteral("mate"))
        || desktop.contains(QStringLiteral("xfce"));
}

void setX11NormalWindowTypeForDesktop(QWindow *window) {
    if (!desktopNeedsNormalWindowType() || !window)
        return;
    Display *display = sharedXDisplay();
    if (!display || QGuiApplication::platformName().compare(QStringLiteral("xcb"), Qt::CaseInsensitive) != 0)
        return;
    const Window xwindow = static_cast<Window>(window->winId());
    if (!xwindow)
        return;
    const Atom windowType = XInternAtom(display, "_NET_WM_WINDOW_TYPE", False);
    const Atom normal = XInternAtom(display, "_NET_WM_WINDOW_TYPE_NORMAL", False);
    XChangeProperty(display, xwindow, windowType, XA_ATOM, 32, PropModeReplace,
                    reinterpret_cast<const unsigned char *>(&normal), 1);
    XFlush(display);
}

bool syncX11TransientOwner(QWindow *window, QWindow *desiredOwner) {
    Display *display = sharedXDisplay();
    if (!display || !window
        || QGuiApplication::platformName().compare(QStringLiteral("xcb"), Qt::CaseInsensitive) != 0) {
        return false;
    }
    const Window child = static_cast<Window>(window->winId());
    const Window owner = desiredOwner ? static_cast<Window>(desiredOwner->winId()) : None;
    if (!child)
        return false;

    Window currentOwner = None;
    const bool currentlyAttached = XGetTransientForHint(display, child, &currentOwner) != 0;
    if ((owner && currentlyAttached && currentOwner == owner)
        || (!owner && !currentlyAttached)) {
        return false;
    }

    if (owner) {
        XSetTransientForHint(display, child, owner);
    } else {
        const Atom transientFor = XInternAtom(display, "WM_TRANSIENT_FOR", False);
        XDeleteProperty(display, child, transientFor);
    }
    XSync(display, False);

    currentOwner = None;
    const bool attachedAfterSync = XGetTransientForHint(display, child, &currentOwner) != 0;
    return owner ? attachedAfterSync && currentOwner == owner : !attachedAfterSync;
}

bool stackX11WindowBelow(QWindow *window, QWindow *sibling) {
    Display *display = sharedXDisplay();
    if (!display || !window || !sibling
        || QGuiApplication::platformName().compare(QStringLiteral("xcb"), Qt::CaseInsensitive) != 0) {
        return false;
    }
    const Window child = static_cast<Window>(window->winId());
    const Window parent = static_cast<Window>(sibling->winId());
    if (!child || !parent || child == parent)
        return false;

    // XFWM keeps the former transient group order after WM_TRANSIENT_FOR is
    // removed. Re-enter the normal peer stack before placing the owner last.
    XLowerWindow(display, child);
    XSync(display, False);
    XRaiseWindow(display, child);
    XSync(display, False);
    XRaiseWindow(display, parent);
    XSync(display, False);
    return true;
}

bool sendNetWmMoveResize(QWindow *window) {
    auto *x11Application = qGuiApp ? qGuiApp->nativeInterface<QNativeInterface::QX11Application>() : nullptr;
    Display *display = x11Application ? x11Application->display() : nullptr;
    if (!display || !window
        || QGuiApplication::platformName().compare(QStringLiteral("xcb"), Qt::CaseInsensitive) != 0) {
        return false;
    }

    const Window xwindow = static_cast<Window>(window->winId());
    if (!xwindow)
        return false;

    Window rootReturn = 0;
    Window childReturn = 0;
    int rootX = 0;
    int rootY = 0;
    int winX = 0;
    int winY = 0;
    unsigned int mask = 0;
    if (!XQueryPointer(display, DefaultRootWindow(display), &rootReturn, &childReturn,
                       &rootX, &rootY, &winX, &winY, &mask)) {
        return false;
    }

    XEvent event = {};
    event.xclient.type = ClientMessage;
    event.xclient.window = xwindow;
    event.xclient.message_type = XInternAtom(display, "_NET_WM_MOVERESIZE", False);
    event.xclient.format = 32;
    event.xclient.data.l[0] = rootX;
    event.xclient.data.l[1] = rootY;
    event.xclient.data.l[2] = 8; // _NET_WM_MOVERESIZE_MOVE
    event.xclient.data.l[3] = 1; // left mouse button
    event.xclient.data.l[4] = 1; // normal application source

    XUngrabPointer(display, CurrentTime);
    const int sent = XSendEvent(display, DefaultRootWindow(display), False,
                                SubstructureRedirectMask | SubstructureNotifyMask, &event);
    XFlush(display);
    return sent != 0;
}


#endif
#ifndef FRAMELESS_NATIVE_HAS_X11_SHAPE
bool x11CompositorRunning() { return true; }
#endif
