// 节点画布 dev 演示/自检入口（第二阶段）：单独跑画布验证交互，
// 不进产品（第三阶段主窗口整合后可保留作画布回归演示）。
//
// 用法：
//   MatteboxNodeCanvasDemo                交互演示（默认图）
//   MatteboxNodeCanvasDemo --screenshots <目录>
//       Xvfb 下自动截：全貌/连线折点/右键菜单/框/运行中进度，存目录后退出
// 默认图：loader→select→matte→refine→export，含双输入口连线
// （matte 素材+蒙版、refine 素材+蒙版、export 前景+Alpha）。
#include "ui/nodes/node_canvas.h"
#include "ui/nodes/node_geometry.h"

#include <QApplication>
#include "helpers/widget_test_entry.h"
#include <QDir>
#include <QGuiApplication>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QScreen>
#include <QTimer>
#include <cstdio>

using namespace mattebox::nodes;

namespace {

struct Demo {
    GraphModel model;
    NodeCanvas *canvas = nullptr;
    QString loader, select, matte, refine, exportNode;
    QString frameId;
    QString longConnection; // loader→refine 长线（折点演示）
};

void buildDefaultGraph(Demo &demo)
{
    GraphModel &model = demo.model;
    demo.loader = model.addNode(QStringLiteral("loader"), {40, 180});
    demo.select = model.addNode(QStringLiteral("select"), {380, 60});
    demo.matte = model.addNode(QStringLiteral("matte"), {720, 180});
    demo.refine = model.addNode(QStringLiteral("refine"), {1060, 180});
    demo.exportNode = model.addNode(QStringLiteral("export"), {1400, 180});
    model.connectNodes(demo.loader, QStringLiteral("image"), demo.select,
                       QStringLiteral("image"));
    model.connectNodes(demo.loader, QStringLiteral("image"), demo.matte,
                       QStringLiteral("image"));
    model.connectNodes(demo.select, QStringLiteral("mask"), demo.matte,
                       QStringLiteral("mask"));
    demo.longConnection = model.connectNodes(
        demo.loader, QStringLiteral("image"), demo.refine,
        QStringLiteral("image"));
    model.connectNodes(demo.matte, QStringLiteral("alpha"), demo.refine,
                       QStringLiteral("mask"));
    model.connectNodes(demo.refine, QStringLiteral("fg"), demo.exportNode,
                       QStringLiteral("fg"));
    model.connectNodes(demo.refine, QStringLiteral("alpha"),
                       demo.exportNode, QStringLiteral("alpha"));
    // 模拟状态外观：算完/运行中进度/脏/未算。
    model.setNodeState(demo.loader, NodeState::Done);
    model.setNodeState(demo.select, NodeState::Done);
    model.setNodeState(demo.matte, NodeState::Running);
    model.setNodeProgress(demo.matte, 62);
    model.setNodeState(demo.refine, NodeState::Dirty);
    model.setNodeState(demo.exportNode, NodeState::Idle);
    QString error;
    demo.frameId = model.addFrame({demo.select, demo.matte},
                                  QStringLiteral("粗选+抠像"), &error);
}

void sendMouse(QWidget *widget, QEvent::Type type, const QPointF &pos,
               Qt::MouseButton button, Qt::MouseButtons buttons)
{
    QMouseEvent event(type, pos, widget->mapToGlobal(pos.toPoint()), button,
                      buttons, Qt::NoModifier);
    QCoreApplication::sendEvent(widget, &event);
}

bool saveGrab(QWidget *widget, const QString &path)
{
    const QPixmap pixmap = widget->grab();
    const bool ok = pixmap.save(path);
    std::printf("%s %s (%dx%d)\n", ok ? "saved" : "FAILED",
                qPrintable(path), pixmap.width(), pixmap.height());
    return ok;
}

} // namespace

int main(int argc, char *argv[])
{
    QApplication app(argc, argv);
    WidgetTestEnvironment::install(app);
    QApplication::setOrganizationName(QStringLiteral("MatteBoxDev"));
    QApplication::setApplicationName(QStringLiteral("NodeCanvasDemo"));
    const QStringList args = app.arguments();
    const int shotIndex = args.indexOf(QStringLiteral("--screenshots"));
    const QString shotDir =
        shotIndex >= 0 && shotIndex + 1 < args.size() ? args.at(shotIndex + 1)
                                                      : QString();

    Demo demo;
    buildDefaultGraph(demo);
    auto *canvas = new NodeCanvas;
    demo.canvas = canvas;
    canvas->setModel(&demo.model);
    canvas->setWindowTitle(QStringLiteral("MatteBox 节点画布演示（第二阶段）"));
    canvas->resize(1920, 1080);
    canvas->setViewerNodeId(demo.matte);
    canvas->setSelectedNodes({demo.matte});
    QObject::connect(canvas, &NodeCanvas::runNodeRequested,
                     [](const QString &id) {
                         std::printf("signal runNodeRequested %s\n",
                                     qPrintable(id));
                     });
    QObject::connect(canvas, &NodeCanvas::pauseNodeRequested,
                     [](const QString &id) {
                         std::printf("signal pauseNodeRequested %s\n",
                                     qPrintable(id));
                     });
    QObject::connect(canvas, &NodeCanvas::cancelNodeRequested,
                     [](const QString &id) {
                         std::printf("signal cancelNodeRequested %s\n",
                                     qPrintable(id));
                     });
    QObject::connect(canvas, &NodeCanvas::viewNodeRequested,
                     [](const QString &id) {
                         std::printf("signal viewNodeRequested %s\n",
                                     qPrintable(id));
                     });
    QObject::connect(canvas, &NodeCanvas::hidePanelRequested, [] {
        std::printf("signal hidePanelRequested\n");
    });
    canvas->show();
    QTimer::singleShot(200, canvas, [canvas] { canvas->fitView(); });

    if (shotDir.isEmpty())
        return app.exec();

    QDir().mkpath(shotDir);
    // 截图序列：每步间隔让绘制/菜单落定。
    QTimer::singleShot(600, &app, [&] {
        saveGrab(canvas, shotDir + QStringLiteral("/node-canvas-overview.png"));
        // 连线折点：给长线加两个折点并选中它（点中点）。
        demo.model.addWaypoint(demo.longConnection, 0, {560, 420});
        demo.model.addWaypoint(demo.longConnection, 1, {980, 420});
        canvas->setZoomPercent(60);
        canvas->update();
    });
    QTimer::singleShot(1100, &app, [&] {
        // 点长线中点选中（折点走线下半段）。
        const QPointF widgetPos = canvas->sceneToWidget(QPointF(770, 420));
        sendMouse(canvas, QEvent::MouseButtonPress, widgetPos,
                  Qt::LeftButton, Qt::LeftButton);
        sendMouse(canvas, QEvent::MouseButtonRelease, widgetPos,
                  Qt::LeftButton, Qt::NoButton);
        sendMouse(canvas, QEvent::MouseMove, widgetPos, Qt::NoButton,
                  Qt::NoButton);
    });
    QTimer::singleShot(1500, &app, [&] {
        saveGrab(canvas,
                 shotDir + QStringLiteral("/node-canvas-waypoints.png"));
        // 框：放大到框区域。
        canvas->setZoomPercent(100);
        // 把框移到画面中央：pan 修正（sceneToWidget 反推）。
        const QRectF frameRect = geometry::frameRect(
            demo.model, demo.model.frames().first());
        const QPointF center = canvas->sceneToWidget(frameRect.center());
        const QPointF delta =
            QPointF(canvas->width() / 2.0, canvas->height() / 2.0) - center;
        // 用中键平移模拟拖动画布到目标位置。
        sendMouse(canvas, QEvent::MouseButtonPress, QPointF(960, 540),
                  Qt::MiddleButton, Qt::MiddleButton);
        sendMouse(canvas, QEvent::MouseMove, QPointF(960, 540) + delta,
                  Qt::NoButton, Qt::MiddleButton);
        sendMouse(canvas, QEvent::MouseButtonRelease, QPointF(960, 540) + delta,
                  Qt::MiddleButton, Qt::NoButton);
    });
    QTimer::singleShot(2000, &app, [&] {
        saveGrab(canvas, shotDir + QStringLiteral("/node-canvas-frame.png"));
        // 运行中进度：放大 matte 并悬停出小面板。
        canvas->setZoomPercent(120);
        const NodeInstance *matte = demo.model.node(demo.matte);
        const QPointF center = canvas->sceneToWidget(
            geometry::nodeRect(*matte).center());
        const QPointF delta =
            QPointF(canvas->width() / 2.0, canvas->height() / 2.0) - center;
        sendMouse(canvas, QEvent::MouseButtonPress, QPointF(960, 540),
                  Qt::MiddleButton, Qt::MiddleButton);
        sendMouse(canvas, QEvent::MouseMove, QPointF(960, 540) + delta,
                  Qt::NoButton, Qt::MiddleButton);
        sendMouse(canvas, QEvent::MouseButtonRelease, QPointF(960, 540) + delta,
                  Qt::MiddleButton, Qt::NoButton);
        canvas->setSelectedNodes({demo.matte});
        sendMouse(canvas, QEvent::MouseMove,
                  canvas->sceneToWidget(geometry::nodeRect(*matte).center()),
                  Qt::NoButton, Qt::NoButton);
    });
    QTimer::singleShot(2500, &app, [&] {
        saveGrab(canvas,
                 shotDir + QStringLiteral("/node-canvas-running.png"));
        canvas->fitView();
    });
    QTimer::singleShot(3000, &app, [&] {
        // 右键菜单：空白处右键（菜单模态，定时器里抓屏再 Esc 关）。
        sendMouse(canvas, QEvent::MouseButtonPress, QPointF(700, 760),
                  Qt::RightButton, Qt::RightButton);
    });
    QTimer::singleShot(3600, &app, [&] {
        if (QScreen *screen = QGuiApplication::primaryScreen()) {
            const QPixmap pixmap = screen->grabWindow(0);
            const QString path =
                shotDir + QStringLiteral("/node-canvas-context-menu.png");
            std::printf("%s %s (%dx%d)\n",
                        pixmap.save(path) ? "saved" : "FAILED",
                        qPrintable(path), pixmap.width(), pixmap.height());
        }
        QKeyEvent escape(QEvent::KeyPress, Qt::Key_Escape, Qt::NoModifier);
        if (QWidget *popup = QApplication::activePopupWidget())
            QCoreApplication::sendEvent(popup, &escape);
        QTimer::singleShot(400, &app, &QCoreApplication::quit);
    });
    return app.exec();
}
