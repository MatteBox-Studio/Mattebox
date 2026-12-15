// 节点画布自检（第二阶段）：真发鼠标/键盘事件验交互，不只看界面。
// 覆盖：跟手放置/Esc 取消、拖线连接与连错中文提示、框选/Ctrl 切换、
// 删节点桥接、复制粘贴内部连线、Alt 加折点/Delete、建框/Delete 只删框、
// 拉中点断线、拖节点碰线插入、悬浮面板开始信号、滚轮档位缩放。
#include "ui/nodes/node_canvas.h"
#include "ui/nodes/node_geometry.h"

#include <QMouseEvent>
#include <QSignalSpy>
#include <QtTest>

using namespace mattebox::nodes;

class MatteboxNodeCanvasTests : public QObject {
    Q_OBJECT
private:
    GraphModel m_model;
    NodeCanvas *m_canvas = nullptr;

    void sendMouse(QEvent::Type type, const QPointF &widgetPos,
                   Qt::MouseButton button, Qt::MouseButtons buttons,
                   Qt::KeyboardModifiers modifiers = Qt::NoModifier)
    {
        QMouseEvent event(type, widgetPos,
                          m_canvas->mapToGlobal(widgetPos.toPoint()), button,
                          buttons, modifiers);
        QCoreApplication::sendEvent(m_canvas, &event);
    }
    void clickScene(const QPointF &scenePos,
                    Qt::KeyboardModifiers modifiers = Qt::NoModifier)
    {
        const QPointF pos = m_canvas->sceneToWidget(scenePos);
        sendMouse(QEvent::MouseButtonPress, pos, Qt::LeftButton,
                  Qt::LeftButton, modifiers);
        sendMouse(QEvent::MouseButtonRelease, pos, Qt::LeftButton,
                  Qt::NoButton, modifiers);
    }
    void dragScene(const QPointF &from, const QPointF &to,
                   Qt::KeyboardModifiers modifiers = Qt::NoModifier)
    {
        sendMouse(QEvent::MouseButtonPress, m_canvas->sceneToWidget(from),
                  Qt::LeftButton, Qt::LeftButton, modifiers);
        sendMouse(QEvent::MouseMove,
                  m_canvas->sceneToWidget((from + to) / 2), Qt::NoButton,
                  Qt::LeftButton, modifiers);
        sendMouse(QEvent::MouseMove, m_canvas->sceneToWidget(to),
                  Qt::NoButton, Qt::LeftButton, modifiers);
        sendMouse(QEvent::MouseButtonRelease, m_canvas->sceneToWidget(to),
                  Qt::LeftButton, Qt::NoButton, modifiers);
    }
    QPointF portScene(const QString &nodeId, const QString &portId,
                      bool input)
    {
        return geometry::portPos(*m_model.node(nodeId), portId, input);
    }

private slots:
    void init()
    {
        m_model.clear();
        m_canvas = new NodeCanvas;
        m_canvas->setModel(&m_model);
        m_canvas->resize(1600, 900);
        m_canvas->show();
        QVERIFY(QTest::qWaitForWindowExposed(m_canvas));
        m_canvas->setZoomPercent(100);
    }
    void cleanup() { delete m_canvas; }

    void placementAndCancel()
    {
        m_canvas->beginPlacement(QStringLiteral("loader"));
        QVERIFY(m_canvas->isPlacing());
        clickScene({300, 300});
        QCOMPARE(m_model.nodes().size(), 2); // loader + 自动补 export
        QVERIFY(!m_canvas->isPlacing());
        m_canvas->beginPlacement(QStringLiteral("matte"));
        QTest::keyClick(m_canvas, Qt::Key_Escape);
        QVERIFY(!m_canvas->isPlacing());
        QCOMPARE(m_model.nodes().size(), 2);
    }

    void dragWireConnectAndTypeError()
    {
        const QString loader =
            m_model.addNode(QStringLiteral("loader"), {100, 100});
        const QString select =
            m_model.addNode(QStringLiteral("select"), {500, 100});
        const QString exportNode =
            m_model.addNode(QStringLiteral("export"), {500, 400});
        // 拖 loader.image 输出 → select.image 输入。
        dragScene(portScene(loader, QStringLiteral("image"), false),
                  portScene(select, QStringLiteral("image"), true));
        QCOMPARE(m_model.connections().size(), 1);
        // 连错：select.mask（蒙版）→ export.fg（前景）应被拦 + 中文提示。
        QSignalSpy statusSpy(m_canvas, &NodeCanvas::statusMessage);
        dragScene(portScene(select, QStringLiteral("mask"), false),
                  portScene(exportNode, QStringLiteral("fg"), true));
        QCOMPARE(m_model.connections().size(), 1);
        QVERIFY(statusSpy.count() >= 1);
        QVERIFY(statusSpy.last().first().toString().contains(
            QStringLiteral("没有颜色")));
    }

    void rubberBandAndCtrlToggle()
    {
        const QString a = m_model.addNode(QStringLiteral("loader"), {100, 100});
        const QString b = m_model.addNode(QStringLiteral("select"), {500, 100});
        m_model.addNode(QStringLiteral("export"), {1000, 600});
        dragScene({50, 50}, {800, 350}); // 框选相交
        QCOMPARE(m_canvas->selectedNodes().size(), 2);
        clickScene(geometry::nodeRect(*m_model.node(a)).center(),
                   Qt::ControlModifier);
        QCOMPARE(m_canvas->selectedNodes(), QStringList{b});
        clickScene({50, 700}); // 单击空白清选
        QVERIFY(m_canvas->selectedNodes().isEmpty());
    }

    void deleteNodeBridges()
    {
        const QString loader =
            m_model.addNode(QStringLiteral("loader"), {100, 100});
        const QString cc =
            m_model.addNode(QStringLiteral("colorCorrector"), {500, 100});
        const QString gamut =
            m_model.addNode(QStringLiteral("gamut"), {900, 100});
        m_model.connectNodes(loader, QStringLiteral("image"), cc,
                             QStringLiteral("image"));
        m_model.connectNodes(cc, QStringLiteral("image"), gamut,
                             QStringLiteral("image"));
        m_canvas->setSelectedNodes({cc});
        QTest::keyClick(m_canvas, Qt::Key_Delete);
        QCOMPARE(m_model.nodes().size(), 2);
        QCOMPARE(m_model.connections().size(), 1); // loader→gamut 桥接
        QCOMPARE(m_model.connections().first().fromNode, loader);
        QCOMPARE(m_model.connections().first().toNode, gamut);
    }

    void copyPasteKeepsInternalConnections()
    {
        const QString loader =
            m_model.addNode(QStringLiteral("loader"), {100, 100});
        const QString select =
            m_model.addNode(QStringLiteral("select"), {500, 100});
        m_model.connectNodes(loader, QStringLiteral("image"), select,
                             QStringLiteral("image"));
        m_canvas->setSelectedNodes({loader, select});
        m_canvas->copySelection();
        // 鼠标移到空白处粘贴。
        sendMouse(QEvent::MouseMove, m_canvas->sceneToWidget({200, 500}),
                  Qt::NoButton, Qt::NoButton);
        m_canvas->pasteAtMouse();
        QCOMPARE(m_model.nodes().size(), 4);
        QCOMPARE(m_model.connections().size(), 2); // 内部连线恢复
        QCOMPARE(m_canvas->selectedNodes().size(), 2);
    }

    void waypointAddAndDelete()
    {
        const QString loader =
            m_model.addNode(QStringLiteral("loader"), {100, 100});
        const QString select =
            m_model.addNode(QStringLiteral("select"), {700, 100});
        const QString conn = m_model.connectNodes(
            loader, QStringLiteral("image"), select, QStringLiteral("image"));
        // Alt+点击连线中点附近加折点。
        const QPointF mid = (portScene(loader, QStringLiteral("image"), false)
                             + portScene(select, QStringLiteral("image"),
                                         true))
            / 2;
        clickScene(mid, Qt::AltModifier);
        QCOMPARE(m_model.connection(conn)->waypoints.size(), 1);
        QTest::keyClick(m_canvas, Qt::Key_Delete); // 选中折点删除
        QCOMPARE(m_model.connection(conn)->waypoints.size(), 0);
    }

    void frameCreateAndDeleteOnlyFrame()
    {
        const QString a = m_model.addNode(QStringLiteral("loader"), {100, 100});
        const QString b = m_model.addNode(QStringLiteral("select"), {500, 100});
        m_canvas->setSelectedNodes({a, b});
        m_canvas->createFrameFromSelection();
        QCOMPARE(m_model.frames().size(), 1);
        // 点框标题选中框，Delete 只删框。
        const QRectF title =
            geometry::frameTitleRect(m_model, m_model.frames().first());
        clickScene(title.center());
        QTest::keyClick(m_canvas, Qt::Key_Delete);
        QCOMPARE(m_model.frames().size(), 0);
        QCOMPARE(m_model.nodes().size(), 2);
    }

    void pullMidpointDisconnects()
    {
        const QString loader =
            m_model.addNode(QStringLiteral("loader"), {100, 100});
        const QString select =
            m_model.addNode(QStringLiteral("select"), {700, 100});
        m_model.connectNodes(loader, QStringLiteral("image"), select,
                             QStringLiteral("image"));
        const QPointF mid = (portScene(loader, QStringLiteral("image"), false)
                             + portScene(select, QStringLiteral("image"),
                                         true))
            / 2;
        dragScene(mid, mid + QPointF(0, 160)); // 拉中点 >90px 断
        QCOMPARE(m_model.connections().size(), 0);
    }

    void dragNodeOntoConnectionInserts()
    {
        const QString loader =
            m_model.addNode(QStringLiteral("loader"), {100, 100});
        const QString gamut =
            m_model.addNode(QStringLiteral("gamut"), {900, 100});
        m_model.connectNodes(loader, QStringLiteral("image"), gamut,
                             QStringLiteral("image"));
        const QString cc = m_model.addNode(
            QStringLiteral("colorCorrector"), {500, 500});
        // 拖 cc 标题栏到连线上（标题中心对准线中点）。
        const QRectF title = geometry::titleRect(*m_model.node(cc));
        const QPointF lineMid =
            (portScene(loader, QStringLiteral("image"), false)
             + portScene(gamut, QStringLiteral("image"), true))
            / 2;
        dragScene(title.center(), lineMid);
        QCOMPARE(m_model.connections().size(), 2);
        QVERIFY(!m_model.upstreamNodes(cc).isEmpty());
        QVERIFY(!m_model.downstreamNodes(cc).isEmpty());
    }

    void hoverPanelRunSignal()
    {
        const QString loader =
            m_model.addNode(QStringLiteral("loader"), {300, 300});
        m_canvas->setSelectedNodes({loader});
        QSignalSpy runSpy(m_canvas, &NodeCanvas::runNodeRequested);
        const QRectF rect = geometry::nodeRect(*m_model.node(loader));
        // 悬浮面板第一个按钮（开始）中心。
        clickScene({rect.right() - 79, rect.top() - 21});
        QCOMPARE(runSpy.count(), 1);
        QCOMPARE(runSpy.first().first().toString(), loader);
    }

    void wheelZoomSteps()
    {
        m_canvas->setZoomPercent(100);
        QWheelEvent wheel(QPointF(400, 300), m_canvas->mapToGlobal(QPoint(400, 300)),
                          QPoint(0, 0), QPoint(0, 120), Qt::NoButton,
                          Qt::NoModifier, Qt::NoScrollPhase, false);
        QCoreApplication::sendEvent(m_canvas, &wheel);
        QCOMPARE(qRound(m_canvas->zoom() * 100), 120);
        QWheelEvent wheelDown(QPointF(400, 300),
                              m_canvas->mapToGlobal(QPoint(400, 300)),
                              QPoint(0, 0), QPoint(0, -120), Qt::NoButton,
                              Qt::NoModifier, Qt::NoScrollPhase, false);
        QCoreApplication::sendEvent(m_canvas, &wheelDown);
        QCOMPARE(qRound(m_canvas->zoom() * 100), 100);
    }

    void insertAfterSelected()
    {
        const QString loader =
            m_model.addNode(QStringLiteral("loader"), {100, 100});
        m_canvas->setSelectedNodes({loader});
        // 顶部添加菜单同路径：beginPlacement 前的 insertAfter 由菜单触发，
        // 这里直接验画布公开行为——选中时 Shift+Space 搜索回车添加。
        // 搜索卡是弹窗，改用菜单等价路径验证图结果：
        // （insertAfterNode 是私有，借 showAddNodeMenu 需点菜单，故只验
        //  放置落线插入。）
        const QString select =
            m_model.addNode(QStringLiteral("select"), {700, 100});
        m_model.connectNodes(loader, QStringLiteral("image"), select,
                             QStringLiteral("image"));
        m_canvas->beginPlacement(QStringLiteral("colorCorrector"));
        const QPointF mid = (portScene(loader, QStringLiteral("image"), false)
                             + portScene(select, QStringLiteral("image"),
                                         true))
            / 2;
        sendMouse(QEvent::MouseMove, m_canvas->sceneToWidget(mid),
                  Qt::NoButton, Qt::NoButton);
        clickScene(mid); // 落连线自动插入
        QCOMPARE(m_model.nodes().size(), 3);
        QCOMPARE(m_model.connections().size(), 2);
    }
};

#include "helpers/widget_test_entry.h"
FRAME_WIDGET_TEST_MAIN(MatteboxNodeCanvasTests)
#include "mattebox_node_canvas_test.moc"
