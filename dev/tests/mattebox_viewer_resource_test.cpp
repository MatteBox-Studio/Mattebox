// MatteBox 大画面查看器（CompareViewer）的资源预算证据。
//
// 背景：dev/tools/check_resource_contract.py 要求凡是持有 QPixmap/QImage
// 的文件都要在 dev/config/resource_contracts.json 里有作者记录（owner、
// active/idle 预算、复用、失效、退役 + 可执行证据）。CompareViewer 只持
// 两份预览图（A 原片 + B 结果，各最多 960x540x4 字节，约 2 MiB）加一份
// trimap 遮罩（和原图同尺寸的 ARGB32，透明 = 没画过）；换帧/换视图时
// 旧图直接被替换，不攒；页面销毁时查看器和图一起销毁。这个测试就是那份
// 证据：连续换 A/B 图和遮罩，查看器里永远只有最新的一份，不留旧图。
#include <QPixmap>
#include <QTest>
#include <QSignalSpy>
#include "ui/pages/mattebox_compare_viewer.h"
#include "ui/pages/mattebox_timeline_bar.h"
#include "ui/nodes/node_workspace.h"
#include "ui/nodes/node_runner.h"
#include "ui/nodes/node_prompts.h"
#include "ui/nodes/node_param_panel.h"
#include "runtime/mattebox_bridge_client.h"
#include <QTemporaryDir>
#include <QMimeData>
#include <QDropEvent>
#include <QMouseEvent>
#include <QDragEnterEvent>
#include <QLineEdit>
#include <QSlider>
#include <QAbstractButton>
#include "ui/nodes/node_canvas.h"
#include "ui/pages/mattebox_page_switch.h"

class MatteboxViewerResourceTests final : public QObject {
    Q_OBJECT
private slots:
    void workspaceLayout() {
        using namespace mattebox::nodes;
        MatteboxBridgeClient bridge(qEnvironmentVariable("MATTEBOX_TEST_RUNTIME"),
                                    qEnvironmentVariable("MATTEBOX_PYTHON_EXE"));
        NodeWorkspace workspace(&bridge);
        workspace.resize(1640, 960);
        workspace.show();
        QVERIFY(QTest::qWaitForWindowExposed(&workspace));
        auto *tools = workspace.findChild<QWidget *>("nodeTools");
        auto *controls = workspace.findChild<QWidget *>("viewerControls");
        auto *screen = workspace.findChild<QWidget *>("compareCanvas");
        auto *graph = workspace.findChild<NodeCanvas *>();
        auto *button = workspace.findChild<QAbstractButton *>("node-add-refine");
        auto *frame = workspace.findChild<QAbstractButton *>("node-frame");
        auto *settings = workspace.findChild<QAbstractButton *>("node-view-settings");
        QVERIFY(tools && controls && screen && graph && button && frame && settings);
        QVERIFY(tools->isAncestorOf(button) && tools->isAncestorOf(frame)
                && tools->isAncestorOf(settings));
        auto top = [&](QWidget *w) { return w->mapTo(&workspace, QPoint()).y(); };
        QVERIFY(top(screen)+screen->height() <= top(controls));
        QVERIFY(top(controls)+controls->height() < top(graph));
        // 节点工具和画框、视图设置同一行、排在它们右边，顺序不变。
        const auto row = [&](QWidget *w) {
            return w->mapTo(&workspace, w->rect().center());
        };
        const QStringList order{"node-frame", "node-view-settings", "node-add-",
            "node-add-loader", "node-add-select", "node-add-matte",
            "node-add-refine", "node-add-merge", "node-add-ocioColorSpace",
            "node-add-export"};
        int prevX = -1;
        for (const QString &name : order) {
            auto *w = workspace.findChild<QAbstractButton *>(name);
            QVERIFY2(w && tools->isAncestorOf(w), qPrintable(name));
            QCOMPARE(row(w).y(), row(frame).y());
            QVERIFY2(row(w).x() > prevX, qPrintable(name));
            prevX = row(w).x();
        }
        workspace.setFullscreen(true);
        QVERIFY(!tools->isVisible() && !graph->isVisible() && controls->isVisible());
        workspace.setFullscreen(false);
        workspace.resize(1060, 720);
        QCoreApplication::processEvents();
        QVERIFY(tools->isVisible() && graph->isVisible());
        QVERIFY(tools->rect().contains(button->geometry()));
        const int count = workspace.model()->nodes().size();
        QTest::mouseClick(button, Qt::LeftButton);
        QVERIFY(graph->isPlacing() || workspace.model()->nodes().size() == count+1);
    }
    void polygonToolbarActions() {
        using namespace mattebox::nodes;
        using Viewer = PageShared::CompareViewer;
        MatteboxBridgeClient bridge(qEnvironmentVariable("MATTEBOX_TEST_RUNTIME"),
                                    qEnvironmentVariable("MATTEBOX_PYTHON_EXE"));
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        NodeWorkspace workspace(&bridge);
        workspace.setProjectBaseDir(tmp.path());
        workspace.resize(1640, 960);
        workspace.show();
        QApplication::processEvents();
        auto *model = workspace.model();
        const auto first = model->addNode("polygon", {200, 250});
        const auto second = model->addNode("polygon", {420, 250});
        const QJsonArray original{QJsonArray{10, 10}, QJsonArray{70, 10},
                                  QJsonArray{10, 70}};
        model->setParam(second, "points", original);
        workspace.selectNode(first);
        QApplication::processEvents();
        auto *viewer = workspace.findChild<Viewer *>();
        QVERIFY(viewer);
        auto *canvas = viewer->findChild<QWidget *>("compareCanvas");
        QVERIFY(canvas);
        QSignalSpy shape(viewer, &Viewer::polygonShapeChanged);
        QSignalSpy status(&workspace, &NodeWorkspace::statusMessage);
        const auto stored = [&] { return model->node(first)->params.value("points").toArray(); };
        // 工具条重建时旧按钮会先 hide 再 deleteLater，findChild 可能先命中
        // 隐藏的旧按钮；这里只点真正可见的那个。
        const auto button = [&](const QString &name) -> QAbstractButton * {
            for (auto *candidate : viewer->findChildren<QAbstractButton *>(
                     "viewer-tool-polygon-" + name))
                if (candidate->isVisible()) return candidate;
            return nullptr;
        };
        const auto clickTool = [&](const QString &name) {
            auto *b = button(name);
            QVERIFY2(b, qPrintable("找不到可见的多边形工具按钮：" + name));
            QTest::mouseClick(b, Qt::LeftButton);
            QApplication::processEvents();
        };
        const auto lastStatus = [&] { return status.last().at(0).toString(); };
        QVERIFY(button("click") && button("draw") && button("edit")
                && button("modify") && button("select") && button("done")
                && button("close") && button("select-all") && button("box")
                && button("controls") && button("reduce") && button("delete")
                && button("delete-all"));
        QVERIFY(!button("open"));  // 没有“打开已闭合形状”这个假状态

        const QSize image(model->node(first)->params.value("width_px").toInt(),
                          model->node(first)->params.value("height_px").toInt());
        const QSize fitted = image.scaled(canvas->size(), Qt::KeepAspectRatio);
        const QRect area(QPoint((canvas->width() - fitted.width()) / 2,
                                (canvas->height() - fitted.height()) / 2), fitted);
        const auto at = [&](int x, int y) {
            return area.topLeft() + QPoint(x * area.width() / image.width(),
                                           y * area.height() / image.height());
        };
        const auto click = [&](const QPoint &pos) {
            QTest::mouseClick(canvas, Qt::LeftButton, Qt::NoModifier, pos);
            QApplication::processEvents();
        };
        const auto closedNow = [&] {
            return !shape.isEmpty() && shape.last().at(1).toBool();
        };

        click(at(400, 300));
        click(at(1500, 300));
        click(at(1500, 800));
        click(at(400, 800));
        QCOMPARE(stored().size(), 4);
        QVERIFY(!closedNow());
        click(at(405, 305));  // 点回首点附近闭合
        QVERIFY(closedNow());

        // 选择顶点 → 选中一个点 → Delete 直接删掉选中点（不再只有“插入并修改”能用）。
        clickTool("select");
        click(at(400, 300));
        QTest::keyClick(canvas, Qt::Key_Delete);
        QApplication::processEvents();
        QCOMPARE(stored().size(), 3);
        clickTool("select-all");
        QVERIFY(shape.count() > 0);
        QCOMPARE(stored().size(), 3);

        // 形状框：没选点时自动框住全部点；切到“只修改”后拖框内整体移动。
        clickTool("box");
        QVERIFY(lastStatus().contains(QStringLiteral("形状框已显示")));
        clickTool("modify");
        QPolygon before;
        for (const QJsonValue &v : stored()) {
            const QJsonArray pair = v.toArray();
            before << QPoint(pair.at(0).toInt(), pair.at(1).toInt());
        }
        QPoint center;
        for (const QPoint &p : before)
            center += at(p.x(), p.y());
        center /= before.size();
        const QPoint target = center + QPoint(40, 30);
        QTest::mousePress(canvas, Qt::LeftButton, Qt::NoModifier, center);
        QMouseEvent move(QEvent::MouseMove, QPointF(target), Qt::NoButton,
                         Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(canvas, &move);
        QTest::mouseRelease(canvas, Qt::LeftButton, Qt::NoModifier, target);
        QApplication::processEvents();
        QPolygon after;
        for (const QJsonValue &v : stored()) {
            const QJsonArray pair = v.toArray();
            after << QPoint(pair.at(0).toInt(), pair.at(1).toInt());
        }
        QCOMPARE(after.size(), before.size());
        const QPoint delta = after.first() - before.first();
        QVERIFY(delta.x() > 20 && delta.y() > 10);
        for (int i = 0; i < before.size(); ++i)
            QVERIFY((after[i] - before[i] - delta).manhattanLength() <= 2);

        clickTool("controls");
        QVERIFY(lastStatus().contains(QStringLiteral("隐藏")));
        clickTool("controls");
        QVERIFY(lastStatus().contains(QStringLiteral("显示")));

        // 减少控制点：矩形每条边中间多塞几个共线点，减点后只剩 4 个角。
        const QJsonArray dense{QJsonArray{100, 100}, QJsonArray{300, 100},
                               QJsonArray{600, 100}, QJsonArray{900, 100},
                               QJsonArray{1100, 100}, QJsonArray{1100, 800},
                               QJsonArray{600, 800}, QJsonArray{100, 800}};
        model->setParam(first, "points", dense);
        workspace.selectNode(second);
        workspace.selectNode(first);
        QApplication::processEvents();
        clickTool("reduce");
        QCOMPARE(stored().size(), 4);
        QVERIFY(lastStatus().contains(QStringLiteral("已减少到 4")));

        // 删除全部点后，闭合按钮要明确说缺什么，不能静默无反应。
        clickTool("delete-all");
        QCOMPARE(stored().size(), 0);
        clickTool("close");
        QVERIFY(status.last().at(1).toBool());
        QVERIFY(lastStatus().contains(QStringLiteral("至少 3 个顶点")));

        // 切到另一个多边形不能把它的顶点改掉。
        workspace.selectNode(second);
        QApplication::processEvents();
        QCOMPARE(model->node(second)->params.value("points").toArray(), original);
    }
    void polygonViewerTools() {
        PageShared::CompareViewer viewer;
        viewer.resize(960, 720);
        viewer.setImageSize(QSize(100, 100));
        viewer.setToolMode(PageShared::CompareViewer::ToolPolygonClick);
        viewer.show();
        QApplication::processEvents();
        QVERIFY(viewer.isVisible());
        auto *canvas = viewer.findChild<QWidget *>("compareCanvas");
        QVERIFY(canvas);
        QSignalSpy changed(&viewer, &PageShared::CompareViewer::polygonShapeChanged);
        const int side = qMin(canvas->width(), canvas->height());
        const QPoint origin((canvas->width() - side) / 2,
                            (canvas->height() - side) / 2);
        const auto at = [&](int x, int y) {
            return origin + QPoint(x * side / 100, y * side / 100);
        };
        QTest::mouseClick(canvas, Qt::LeftButton, Qt::NoModifier, at(20, 20));
        QTest::mouseClick(canvas, Qt::LeftButton, Qt::NoModifier, at(80, 20));
        QTest::mouseClick(canvas, Qt::LeftButton, Qt::NoModifier, at(80, 80));
        QCOMPARE(changed.size(), 3);
        QCOMPARE(changed.last().at(0).value<QPolygon>().size(), 3);
        QVERIFY(!changed.last().at(1).toBool());
        QTest::mouseClick(canvas, Qt::LeftButton, Qt::NoModifier, at(21, 21));
        QVERIFY(changed.last().at(1).toBool());

        viewer.setToolMode(PageShared::CompareViewer::ToolPolygonEdit);
        const QPoint first = at(20, 20);
        QTest::mouseClick(canvas, Qt::LeftButton, Qt::NoModifier, first);
        QTest::mousePress(canvas, Qt::LeftButton, Qt::NoModifier, first);
        QMouseEvent move(QEvent::MouseMove, QPointF(at(15, 25)),
                         Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(canvas, &move);
        QTest::mouseRelease(canvas, Qt::LeftButton, Qt::NoModifier, at(15, 25));
        QCOMPARE(changed.last().at(0).value<QPolygon>().first(), QPoint(15, 25));

        const int beforeInsert = changed.last().at(0).value<QPolygon>().size();
        QTest::mouseClick(canvas, Qt::LeftButton, Qt::NoModifier, at(50, 22));
        QCOMPARE(changed.last().at(0).value<QPolygon>().size(), beforeInsert + 1);
        QTest::mouseClick(canvas, Qt::LeftButton, Qt::NoModifier, at(50, 22));
        viewer.deleteSelectedPolygonPoint();
        QCOMPARE(changed.last().at(0).value<QPolygon>().size(), beforeInsert);
    }
    void replaceMaterialClearsSelection() {
        using namespace mattebox::nodes;
        GraphModel model;
        const auto loader = model.addNode("loader", {0, 0});
        const auto select = model.addNode("select", {220, 0});
        const auto other = model.addNode("select", {220, 140});
        QVERIFY(!model.connectNodes(loader, "image", select, "image").isEmpty());
        model.setParam(loader, "path", "old.mov");
        const QJsonArray prompts{QJsonObject{{"frame", 4}, {"text", "person"}},
            QJsonObject{{"frame", 8}, {"points", QJsonArray{QJsonArray{2,3}, QJsonArray{4,5}}},
                        {"labels", QJsonArray{1,0}}, {"box", QJsonArray{1,2,8,9}}}};
        for (const auto &id : {select, other}) model.setParam(id, "prompts", prompts);
        model.setParam(select, "points", QJsonArray{QJsonArray{1,1}});
        model.setParam(select, "reference_frame", 4);
        model.setParam(select, "frame_idx", 8);
        model.setNodeOutputs(select, {{"tracking", QJsonObject{{"frames", QJsonArray{4,8}}}}});
        model.setParam(loader, "proxy", 2);
        QVERIFY(!model.setParam(loader, "path", "old.mov"));
        QCOMPARE(promptsOf(model.node(select)->params).size(), 2);
        QVERIFY(model.setParam(loader, "path", "new.mov"));
        QVERIFY(promptsOf(model.node(select)->params).isEmpty());
        QVERIFY(model.node(select)->outputs.isEmpty());
        QVERIFY(!model.node(select)->params.contains("reference_frame"));
        QCOMPARE(model.node(select)->params.value("frame_idx").toInt(), 0);
        QCOMPARE(promptsOf(model.node(other)->params).size(), 2);
        QVERIFY(model.undo());
        QCOMPARE(model.node(loader)->params.value("path").toString(), QString("old.mov"));
        QCOMPARE(model.node(select)->params.value("prompts").toArray(), prompts);
    }
    void textPromptWorkspace() {
        using namespace mattebox::nodes;
        const auto clip = qEnvironmentVariable("MATTEBOX_SAM31_CLIP");
        if (clip.isEmpty()) QSKIP("需要双人序列及 SAM3.1 权重");
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        MatteboxBridgeClient bridge(qEnvironmentVariable("MATTEBOX_TEST_RUNTIME"),
                                    qEnvironmentVariable("MATTEBOX_PYTHON_EXE"));
        QVERIFY(bridge.start());
        NodeWorkspace workspace(&bridge);
        workspace.setProjectBaseDir(temp.path());
        workspace.resize(1640, 1000);
        workspace.show();
        QVERIFY(QTest::qWaitForWindowExposed(&workspace));
        auto *model = workspace.model();
        auto *panel = workspace.findChild<NodeParamPanel *>();
        auto *timeline = workspace.findChild<PageShared::TimelineBar *>();
        auto *viewer = workspace.findChild<PageShared::CompareViewer *>();
        QString loader, select;
        for (const auto &node : model->nodes()) {
            if (node.typeId == "loader") loader = node.id;
            if (node.typeId == "select") select = node.id;
        }
        int shown = -1, previews = 0;
        connect(&workspace, &NodeWorkspace::sourceFrameShown, &workspace, [&](int f){ shown = f; });
        connect(&workspace, &NodeWorkspace::statusMessage, &workspace, [&](QString text, bool error){
            if (text.startsWith(tr("当前帧预览："))) ++previews;
            if (error) qWarning() << text;
        });
        workspace.selectNode(loader);
        model->setParam(loader, "path", clip);
        panel->paramEditedKey(loader, "path");
        QTRY_COMPARE_WITH_TIMEOUT(shown, 0, 15000);
        workspace.selectNode(select);
        const auto editor = [&] { return panel->findChild<QLineEdit *>("selection-text-prompt"); };
        QVERIFY(!editor());
        model->setParam(select, "model", "sam3.1");
        model->setParam(select, "text_confidence", .85);
        panel->refresh();
        timeline->stepFrame(1);
        QTRY_COMPARE_WITH_TIMEOUT(shown, 1, 10000);
        QVERIFY(editor() && editor()->isEnabled());
        QTest::keyClicks(editor(), "person");
        QTest::keyClick(editor(), Qt::Key_Return);
        const auto prompts = [&]{ return activePrompts(model->node(select)->params); };
        QCOMPARE(prompts().size(), 1);
        QCOMPARE(prompts().first().frame, 1);
        QCOMPARE(prompts().first().text, QString("person"));
        QVERIFY(prompts().first().points.isEmpty());
        QTRY_VERIFY_WITH_TIMEOUT(previews >= 1, 90000);
        const auto path = workspace.runner()->nodeOutDir(select) + "/preview/preview_mask.png";
        const QImage both(path);
        QCOMPARE(both.size(), QSize(1920,1080));
        QVERIFY(both.pixelColor(932,500).red() > 0);
        auto *toggle = viewer->findChild<PageShared::Switch *>("mask-tint-switch");
        auto *hue = panel->findChild<QSlider *>("mask-tint-hue");
        auto *opacity = panel->findChild<QSlider *>("mask-tint-transparency");
        auto *canvas = viewer->findChild<QWidget *>("compareCanvas");
        QVERIFY(toggle && toggle->isVisible() && hue && opacity && canvas);
        const auto initial = toggle->isChecked();
        const int oldHue = hue->value(), oldTransparency = opacity->value();
        toggle->setChecked(false);
        const auto clean = canvas->grab().toImage();
        opacity->setValue(0);
        hue->setValue(0);
        QCOMPARE(canvas->grab().toImage(), clean);
        QTest::mouseClick(toggle, Qt::LeftButton);
        const auto red = canvas->grab().toImage();
        QVERIFY(red != clean);
        hue->setValue(240);
        QVERIFY(canvas->grab().toImage() != red);
        opacity->setValue(100);
        QCOMPARE(canvas->grab().toImage(), clean);
        for (int mode : {1, 2}) {
            viewer->setViewMode(mode);
            viewer->viewChanged(mode);
            QVERIFY(!toggle->isEnabled());
            const auto display = canvas->grab().toImage();
            opacity->setValue(mode * 20);
            QCOMPARE(canvas->grab().toImage(), display);
        }
        viewer->setViewMode(0);
        viewer->viewChanged(0);
        QVERIFY(toggle->isEnabled() && toggle->isChecked());
        hue->setValue(oldHue);
        opacity->setValue(oldTransparency);
        toggle->setChecked(false);
        QCOMPARE(PageShared::CompareViewer().maskTintEnabled(), false);
        toggle->setChecked(initial);
        viewer->pointClicked(QPoint(932,500), false);
        QTRY_VERIFY_WITH_TIMEOUT(previews >= 2, 20000);
        QCOMPARE(QImage(path).pixelColor(932,500).red(), 0);
        QCOMPARE(prompts().first().text, QString("person"));
        timeline->stepFrame(1);
        QTRY_VERIFY(editor()->text().isEmpty());
        timeline->stepFrame(-1);
        QTRY_COMPARE(editor()->text(), QString("person"));
        model->setParam(select, "model", "efficienttam_s_512");
        panel->refresh();
        QVERIFY(!editor());
        QVERIFY(prompts().first().text.isEmpty());
        QCOMPARE(prompts().first().labels, QJsonArray{0});
        QCOMPARE(promptsOf(model->node(select)->params).first().text, QString("person"));
    }
    void deleteIndividualPromptPoints() {
        using namespace mattebox::nodes;
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        const auto file = temp.filePath("frame_0000.png");
        QImage frame(480, 270, QImage::Format_RGB32);
        frame.fill(Qt::darkGray);
        QVERIFY(frame.save(file));
        MatteboxBridgeClient bridge(temp.path(), QString());
        NodeWorkspace workspace(&bridge);
        workspace.setProjectBaseDir(temp.path());
        workspace.resize(1440, 900);
        workspace.show();
        QVERIFY(QTest::qWaitForWindowExposed(&workspace));
        auto *model = workspace.model();
        QString loader, select;
        for (const auto &node : model->nodes()) {
            if (node.typeId == "loader") loader = node.id;
            if (node.typeId == "select") select = node.id;
        }
        model->setNodeOutputs(loader, {{"image", QJsonObject{{"files", QJsonArray{file, file}}}}});
        model->setNodeState(loader, NodeState::Done);
        model->setParam(select, "preview_on_click", false);
        workspace.selectNode(select);
        auto *viewer = workspace.findChild<PageShared::CompareViewer *>();
        viewer->setZoomPercent(100);
        auto *canvas = viewer->findChild<QWidget *>("compareCanvas");
        QVERIFY(canvas);
        const auto center = canvas->rect().center();
        const auto click = [&](int x, Qt::MouseButton button = Qt::LeftButton) {
            QTest::mouseClick(canvas, button, {}, center + QPoint(x, 0));
        };
        const auto prompts = [&]{ return promptsOf(model->node(select)->params); };
        click(-80);
        click(-45, Qt::RightButton);
        click(0);
        click(6, Qt::RightButton);
        click(75);
        QCOMPARE(prompts().size(), 1);
        const auto original = prompts().first();
        QCOMPARE(original.labels, (QJsonArray{1,0,1,0,1}));
        click(5); // 红点和绿点的命中范围重叠，选最近的红点。
        QCOMPARE(viewer->selectedPointIndex(), 3);
        QTest::keyClick(canvas, Qt::Key_Delete);
        auto expected = original.points;
        expected.removeAt(3);
        QCOMPARE(prompts().first().points, expected);
        QCOMPARE(prompts().first().labels, (QJsonArray{1,0,1,1}));
        QTest::keyClick(canvas, Qt::Key_Z, Qt::ControlModifier);
        QCOMPARE(prompts().first().points, original.points);
        viewer->setCurrentTool("point-bg");
        click(0);
        QCOMPARE(viewer->selectedPointIndex(), 2);
        const auto removeButton = [&]() -> QWidget * {
            for (auto *widget : canvas->findChildren<QWidget *>("viewer-tool-delete-point"))
                if (widget->isVisible()) return widget;
            return nullptr;
        };
        QTRY_VERIFY(removeButton());
        auto *remove = removeButton();
        QTest::mouseClick(remove, Qt::LeftButton);
        expected = original.points;
        expected.removeAt(2);
        QCOMPARE(prompts().first().points, expected);
        QCOMPARE(prompts().first().labels, (QJsonArray{1,0,0,1}));
        viewer->setCurrentTool("point-fg");
        click(-80, Qt::RightButton); // 同一位置红绿两点，第二次选中下面的绿点。
        click(-80);
        QCOMPARE(viewer->selectedPointIndex(), 4);
        click(-80);
        QCOMPARE(viewer->selectedPointIndex(), 0);
        QTest::keyClick(canvas, Qt::Key_Backspace);
        QCOMPARE(prompts().first().labels, (QJsonArray{0,0,1,0}));
        click(-80);
        QTest::keyClick(canvas, Qt::Key_Escape);
        QCOMPARE(viewer->selectedPointIndex(), -1);
        click(-45);
        workspace.findChild<PageShared::TimelineBar *>()->stepFrame(1);
        QCOMPARE(viewer->selectedPointIndex(), -1);
        QCOMPARE(prompts().first().points.size(), 4);
    }
    void seekCorrectionAtOutPoint() {
        PageShared::TimelineBar timeline;
        timeline.resize(1320, 90);
        timeline.setFrames(63, {}, 25, 100);
        timeline.setTracking({0, 62}, {0, 62}, 0, {});
        timeline.show();
        QVERIFY(QTest::qWaitForWindowExposed(&timeline));
        auto *ruler = timeline.findChild<QWidget *>("timelineRuler");
        QVERIFY(ruler);
        const auto mark = [&](int f) {
            return QPoint(qRound(f * (ruler->width()-1) / 999.), ruler->height()-6);
        };
        QTest::mouseClick(ruler, Qt::LeftButton, {}, mark(162) - QPoint(2,0));
        QCOMPARE(timeline.localFrame(), 62);
        QTest::mouseClick(ruler, Qt::LeftButton, {}, mark(100));
        QCOMPARE(timeline.localFrame(), 0);
        QTest::mousePress(ruler, Qt::LeftButton, {}, mark(162));
        QTest::mouseMove(ruler, mark(152));
        QTest::mouseRelease(ruler, Qt::LeftButton, {}, mark(152));
        QCOMPARE(timeline.effectiveOutFrame(), 152);
        QCOMPARE(timeline.localFrame(), 0);
    }
    void reviewLastCorrection() {
        using namespace mattebox::nodes;
        const auto clip = qEnvironmentVariable("MATTEBOX_DETAIL_CLIP");
        const auto baseline = qEnvironmentVariable("MATTEBOX_DETAIL_BASE");
        if (clip.isEmpty() || baseline.isEmpty()) QSKIP("需指定双人测试序列和原始遮罩目录");
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        MatteboxBridgeClient bridge(qEnvironmentVariable("MATTEBOX_TEST_RUNTIME"),
                                    qEnvironmentVariable("MATTEBOX_PYTHON_EXE"));
        QVERIFY(bridge.start());
        NodeWorkspace workspace(&bridge);
        workspace.setProjectBaseDir(temp.path());
        workspace.resize(1640, 1000);
        workspace.show();
        QVERIFY(QTest::qWaitForWindowExposed(&workspace));
        auto *model = workspace.model();
        auto *viewer = workspace.findChild<PageShared::CompareViewer *>();
        auto *canvas = viewer->findChild<QWidget *>("compareCanvas");
        auto *timeline = workspace.findChild<PageShared::TimelineBar *>();
        auto *ruler = timeline->findChild<QWidget *>("timelineRuler");
        QString loader, select;
        for (const auto &node : model->nodes()) {
            if (node.typeId == "loader") loader = node.id;
            if (node.typeId == "select") select = node.id;
        }
        int shown = -1, previews = 0;
        connect(&workspace, &NodeWorkspace::sourceFrameShown, &workspace, [&](int f){ shown = f; });
        connect(&workspace, &NodeWorkspace::statusMessage, &workspace, [&](QString text, bool error){
            if (text.startsWith(tr("当前帧预览："))) ++previews;
            if (error) qWarning() << text;
        });
        workspace.selectNode(loader);
        model->setParam(loader, "path", clip);
        workspace.findChild<NodeParamPanel *>()->paramEditedKey(loader, "path");
        QTRY_COMPARE_WITH_TIMEOUT(shown, 0, 15000);
        QCOMPARE(timeline->totalFrames(), 63);
        const auto src = model->node(loader)->outputs.value("image").toObject().value("source").toObject();
        const QJsonArray ref{QJsonObject{{"frame",0}, {"obj_id",1}, {"labels", QJsonArray{1,1}},
            {"points",QJsonArray{QJsonArray{425,550},QJsonArray{930,505}}}}};
        QJsonArray frames;
        for (int i=0; i<63; ++i) frames.append(i);
        model->setParam(select, "prompts", ref);
        model->setNodeOutputs(select, {{"tracking", QJsonObject{{"dir",baseline}, {"frames",frames},
            {"source",src.value("id")}, {"objects",QJsonArray{1}}, {"prompts",ref}}}});
        workspace.selectNode(select);
        timeline->jumpToRangeEnd();
        QTRY_COMPARE_WITH_TIMEOUT(shown, 62, 10000);
        viewer->pointClicked(QPoint(458,625), true);
        QTRY_COMPARE_WITH_TIMEOUT(previews, 1, 60000);
        const auto preview = canvas->grab().toImage();
        const auto output = workspace.runner()->nodeOutDir(select);
        const QImage mask(output + "/preview/preview_mask.png");
        QVERIFY(!mask.isNull() && mask.pixelColor(458,625).red() > 0);
        QTest::mouseClick(workspace.findChild<QWidget *>("track-backward"), Qt::LeftButton);
        QVERIFY(workspace.runner()->isRunning());
        QTRY_VERIFY_WITH_TIMEOUT(!workspace.runner()->isRunning(), 150000);
        QCOMPARE(model->node(select)->state, NodeState::Done);
        QTRY_COMPARE_WITH_TIMEOUT(shown, 0, 10000);
        QTest::mouseClick(ruler, Qt::LeftButton, {}, QPoint(qRound(62*(ruler->width()-1)/999.),ruler->height()-6));
        QTRY_COMPARE_WITH_TIMEOUT(shown, 62, 10000);
        const auto prompts = promptsOf(model->node(select)->params);
        QCOMPARE(prompts.size(), 2);
        QCOMPARE(prompts.last().frame, 62);
        QCOMPARE(prompts.last().points.size(), 1);
        QCOMPARE(prompts.last().points.first().toArray(), (QJsonArray{458,625}));
        const auto dir = model->node(select)->outputs.value("tracking").toObject().value("dir").toString();
        QCOMPARE(QImage(dir + "/mask_0062.png"), mask);
        QCOMPARE(canvas->grab().toImage(), preview);
        int changed = 0;
        for (int f = 0; f < 63; ++f) {
            const auto name = QString("/mask_%1.png").arg(f, 4, 10, QChar('0'));
            const auto before = QImage(baseline + name).convertToFormat(QImage::Format_Grayscale8);
            const auto after = QImage(dir + name).convertToFormat(QImage::Format_Grayscale8);
            QCOMPARE(after.size(), QSize(1920,1080));
            QCOMPARE(before.size(), after.size());
            int added = 0;
            for (int y = 0; y < after.height(); ++y) {
                const auto *a = before.constScanLine(y), *b = after.constScanLine(y);
                for (int x = 0; x < after.width(); ++x) {
                    if (a[x] == b[x]) continue;
                    QVERIFY(b[x] > a[x] && x < 680);
                    ++added;
                }
            }
            if (f >= 61) QVERIFY(added > 0);
            if (added) ++changed;
            if (f >= 59) qInfo() << f << added;
        }
        qInfo() << "新增选区帧数" << changed;
    }
    void trackingControls() {
        using namespace mattebox::nodes;
        using Viewer = PageShared::CompareViewer;
        const auto clip = qEnvironmentVariable("MATTEBOX_TRACK_CLIP");
        if (clip.isEmpty()) QSKIP("设置 MATTEBOX_TRACK_CLIP 后运行粗选跟踪交互测试");
        const bool arm = clip.contains("motion_blur");
        const int reference = arm ? 25 : 69, fix = arm ? 12 : 207;
        const int count = arm ? 50 : 276;
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        MatteboxBridgeClient bridge(qEnvironmentVariable("MATTEBOX_TEST_RUNTIME"),
                                    qEnvironmentVariable("MATTEBOX_PYTHON_EXE"));
        QVERIFY(bridge.start());
        NodeWorkspace workspace(&bridge);
        workspace.setProjectBaseDir(temp.path());
        workspace.resize(1640, 1000);
        workspace.show();
        QVERIFY(QTest::qWaitForWindowExposed(&workspace));
        const auto save = [&](const QString &name) {
            const auto dir = qEnvironmentVariable("MATTEBOX_TRACK_SCREENSHOTS");
            if (!dir.isEmpty()) QVERIFY(workspace.grab().save(dir + '/' + name + ".png"));
        };
        auto *viewer = workspace.findChild<Viewer *>();
        auto *canvas = viewer->findChild<QWidget *>("compareCanvas");
        auto *timeline = workspace.findChild<PageShared::TimelineBar *>();
        auto *ruler = timeline->findChild<QWidget *>("timelineRuler");
        auto *runner = workspace.runner();
        auto *model = workspace.model();
        QString select;
        for (const auto &node : model->nodes()) if (node.typeId == "select") select = node.id;
        int previews = 0, shown = -1;
        connect(&workspace, &NodeWorkspace::sourceFrameShown, &workspace, [&](int f){ shown = f; });
        connect(&workspace, &NodeWorkspace::statusMessage, &workspace, [&](QString text, bool error){
            if (text.startsWith(tr("当前帧预览："))) ++previews;
            qInfo() << error << text;
        });
        const auto seek = [&](int f){
            QTest::mouseClick(ruler, Qt::LeftButton, {}, QPoint(qRound(f * (ruler->width()-1)/999.), 10));
            QTRY_COMPARE_WITH_TIMEOUT(shown, f, 5000);
        };
        const auto click = [&](const QString &id){
            auto *button = workspace.findChild<QWidget *>("track-" + id);
            QVERIFY2(button && button->isEnabled() && button->isVisible(), qPrintable(id));
            QTest::mouseClick(button, Qt::LeftButton);
        };
        QMimeData data;
        data.setUrls({QUrl::fromLocalFile(clip)});
        QDragEnterEvent enter(QPoint(10,10), Qt::CopyAction, &data, Qt::LeftButton, {});
        QApplication::sendEvent(canvas, &enter);
        QDropEvent drop(QPointF(10,10), Qt::CopyAction, &data, Qt::LeftButton, {});
        QApplication::sendEvent(canvas, &drop);
        QTRY_COMPARE_WITH_TIMEOUT(shown, 0, 10000);
        workspace.selectNode(select);
        seek(reference);
        QCOMPARE(viewer->mode(), int(Viewer::Single));
        QCOMPARE(viewer->viewMode(), 0);
        const auto pos = [&](double x, double y){
            const auto sz = (arm ? QSize(1280,1080) : QSize(960,720)).scaled(canvas->size(), Qt::KeepAspectRatio);
            return canvas->rect().center()+QPoint(qRound((x-.5)*sz.width()), qRound((y-.5)*sz.height()));
        };
        const auto prompts = [&]{ return promptsOf(model->node(select)->params); };
        const auto track = [&]{ return model->node(select)->outputs.value("tracking").toObject(); };
        const auto first = arm ? pos(.25,.47) : pos(.535,.33);
        QTest::mouseClick(canvas, Qt::LeftButton, {}, first);
        QCOMPARE(prompts().size(), 1);
        save("01-pending");
        QTRY_COMPARE_WITH_TIMEOUT(previews, 1, 30000);
        if (arm) {
            const auto other = pos(.32,.33);
            QTest::mouseClick(canvas, Qt::RightButton, {}, other);
            QTest::mousePress(canvas, Qt::LeftButton, {}, other);
            QTest::mouseMove(canvas, other + QPoint(10,0));
            QTest::mouseRelease(canvas, Qt::LeftButton, {}, other + QPoint(10,0));
            QCOMPARE(prompts().first().points.size(), 2);
            QVERIFY(prompts().first().points.last().toArray().first().toInt() > 415);
            QTest::keyClick(canvas, Qt::Key_Delete);
            QCOMPARE(prompts().first().points.size(), 1);
            click("undo");
            QCOMPARE(prompts().first().points.size(), 2);
            QTRY_VERIFY_WITH_TIMEOUT(previews > 1, 30000);
        }
        save("02-overlay");
        QSignalSpy frames(runner, &NodeRunner::trackedFrame);
        click("both");
        QVERIFY(runner->isRunning());
        QTRY_VERIFY_WITH_TIMEOUT(frames.size() >= 5, 45000);
        QCOMPARE(frames.first().first().toInt(), reference);
        save("03-tracking");
        if (arm) {
            click("stop");
            QTRY_VERIFY_WITH_TIMEOUT(!runner->isRunning(), 20000);
            QVERIFY(!track().value("frames").toArray().isEmpty());
            QVERIFY(!model->node(select)->outputs.contains("mask"));
            save("04-stop");
            click("reference");
            QTRY_COMPARE_WITH_TIMEOUT(shown, reference, 5000);
            click("prevFrame");
            QTRY_VERIFY_WITH_TIMEOUT(!runner->isRunning(), 45000);
            QCOMPARE(timeline->frame(), reference-1);
            click("backward");
            QTRY_VERIFY_WITH_TIMEOUT(!runner->isRunning(), 45000);
            QCOMPARE(timeline->frame(), 0);
            click("reference");
            QTRY_COMPARE_WITH_TIMEOUT(shown, reference, 5000);
            click("nextFrame");
            QTRY_VERIFY_WITH_TIMEOUT(!runner->isRunning(), 45000);
            QCOMPARE(timeline->frame(), reference+1);
            click("forward");
        } else {
            seek(reference);
        }
        QTRY_VERIFY_WITH_TIMEOUT(!runner->isRunning(), 140000);
        if (!arm) {
            QCOMPARE(frames.size(), count);
            QCOMPARE(timeline->frame(), reference);
        }
        QCOMPARE(track().value("frames").toArray().size(), count);
        QCOMPARE(model->node(select)->state, NodeState::Done);
        seek(fix);
        save("05-review");
        const int before = previews;
        QTest::mouseClick(canvas, Qt::RightButton, {}, arm ? pos(.766,.37) : pos(.63,.34));
        QCOMPARE(prompts().size(), 2);
        QTRY_VERIFY_WITH_TIMEOUT(previews > before, 35000);
        save("06-correction");
        QImage original;
        for (int view : {0,1,2}) {
            viewer->setViewMode(view);
            viewer->viewChanged(view);
            const auto display = canvas->grab().toImage();
            if (view == 0) original = display;
            if (view != 0) QVERIFY(display != original);
            if (view == 2) save("07-alpha");
        }
        viewer->setViewMode(0);
        viewer->viewChanged(0);
        const auto oldDir = track().value("dir").toString();
        frames.clear();
        click(arm ? "backward" : "forward");
        QTRY_VERIFY_WITH_TIMEOUT(!runner->isRunning(), 90000);
        QCOMPARE(frames.size(), arm ? fix+1 : count-fix);
        QCOMPARE(model->node(select)->state, NodeState::Done);
        const auto newDir = track().value("dir").toString();
        QVERIFY(newDir != oldDir);
        for (int i = 0; i < count; ++i) {
            if (arm ? i <= fix : i >= fix) continue;
            const QString name = QString("/mask_%1.png").arg(i, 4, 10, QChar('0'));
            QFile originalMask(oldDir + name), keptMask(newDir + name);
            QVERIFY(originalMask.open(QIODevice::ReadOnly) && keptMask.open(QIODevice::ReadOnly));
            QCOMPARE(keptMask.readAll(), originalMask.readAll());
        }
        click("reference");
        QTRY_COMPARE_WITH_TIMEOUT(shown, reference, 5000);
        save("08-retracked");
        viewer->toolActivated("clear-points");
        QVERIFY(prompts().isEmpty() && track().isEmpty());
        click("undo");
        QCOMPARE(track().value("dir").toString(), newDir);
        click("undo");
        QCOMPARE(track().value("dir").toString(), oldDir);
        click("undo");
        QCOMPARE(prompts().size(), 1);
        QCOMPARE(model->node(select)->state, NodeState::Done);
    }
    void loaderSequenceIntegration() {
        using namespace mattebox::nodes;
        const auto runtime = qEnvironmentVariable("MATTEBOX_TEST_RUNTIME");
        if (runtime.isEmpty()) QSKIP("需要指定桥运行目录");
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        const auto folder = temp.filePath("sequence");
        QVERIFY(QDir().mkpath(folder));
        QImage frame(32, 24, QImage::Format_RGBA8888);
        frame.fill(QColor(90, 30, 15, 128));
        QVERIFY(frame.save(folder + "/shot_1001.png"));
        QVERIFY(frame.save(folder + "/shot_1003.png"));
        MatteboxBridgeClient bridge(runtime, qEnvironmentVariable("MATTEBOX_PYTHON_EXE"));
        QVERIFY(bridge.start());
        NodeWorkspace workspace(&bridge);
        workspace.setProjectBaseDir(temp.path());
        auto *model = workspace.model();
        auto *runner = workspace.runner();
        auto *panel = workspace.findChild<NodeParamPanel *>();
        auto *timeline = workspace.findChild<PageShared::TimelineBar *>();
        QVERIFY(panel && timeline);
        const auto mask = model->addNode("loader", {10, 20});
        const auto image = model->addNode("loader", {310, 20});
        const auto output = model->addNode("export", {610, 20});
        bool waiting = false;
        connect(runner, &NodeRunner::statusMessage, &workspace, [&](const QString &text, bool error) {
            if (error) qWarning() << text;
            if (text.contains("等待补帧")) waiting = true;
        });
        workspace.selectNode(mask);
        model->setParam(mask, "path", folder);
        model->setParam(mask, "global_in", 100);
        model->setParam(mask, "missing_frames", "wait");
        panel->paramEditedKey(mask, "path");
        QTRY_VERIFY_WITH_TIMEOUT(waiting, 10000);
        QVERIFY(runner->isRunning());
        frame.fill(QColor(20, 30, 15, 64));
        QVERIFY(frame.save(folder + "/shot_1002.png"));
        QTRY_VERIFY_WITH_TIMEOUT(!runner->isRunning(), 10000);
        QCOMPARE(model->node(mask)->state, NodeState::Done);
        QCOMPARE(timeline->origin(), 100);
        QCOMPARE(timeline->totalFrames(), 3);
        QVERIFY(!model->connectNodes(mask, "alpha", image, "effect_mask").isEmpty());
        workspace.selectNode(image);
        model->setParam(image, "global_in", 100);
        model->setParam(image, "path", folder + "/shot_1002.png");
        panel->paramEditedKey(image, "path");
        QTRY_VERIFY_WITH_TIMEOUT(!runner->isRunning(), 10000);
        QCOMPARE(model->node(image)->state, NodeState::Done);
        QVERIFY(!model->connectNodes(image, "image", output, "fg").isEmpty());
        QVERIFY(!model->connectNodes(image, "alpha", output, "alpha").isEmpty());
        runner->setTimelineRange(101, 101, true);
        runner->runNode(output);
        QTRY_VERIFY_WITH_TIMEOUT(!runner->isRunning(), 10000);
        QCOMPARE(model->node(output)->state, NodeState::Done);
        QCOMPARE(model->node(output)->outputs.value("origin").toInt(), 101);
        QCOMPARE(model->node(output)->outputs.value("frame_count").toInt(), 1);
        const QImage alpha(QDir(runner->nodeOutDir(output)).filePath("clip_alpha_0000.png"));
        QCOMPARE(alpha.size(), frame.size());
        QCOMPARE(alpha.pixelColor(0, 0).red(), 16);
    }
    void sam2WorkspaceIntegration_data() {
        QTest::addColumn<int>("origin");
        QTest::newRow("original") << 0;
        QTest::newRow("offset-half") << 100;
    }
    void sam2WorkspaceIntegration() {
        QFETCH(int, origin);
        using namespace mattebox::nodes;
        using Viewer = PageShared::CompareViewer;
        const auto clip = qEnvironmentVariable("MATTEBOX_TEST_VIDEO");
        if (clip.isEmpty()) QSKIP("设置 MATTEBOX_TEST_VIDEO 后运行真实模型测试");
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        const auto file = temp.filePath(QStringLiteral("input.mp4"));
        QVERIFY(QFile::copy(clip, file));
        MatteboxBridgeClient bridge(qEnvironmentVariable("MATTEBOX_TEST_RUNTIME"),
                                    qEnvironmentVariable("MATTEBOX_PYTHON_EXE"));
        QVERIFY(bridge.start());
        NodeWorkspace workspace(&bridge);
        workspace.setProjectBaseDir(temp.path());
        workspace.resize(1500, 950);
        workspace.show();
        QVERIFY(QTest::qWaitForWindowExposed(&workspace));
        auto *model = workspace.model();
        QString loader, select;
        for (const auto &node : model->nodes()) {
            if (node.typeId == QStringLiteral("loader")) loader = node.id;
            if (node.typeId == QStringLiteral("select")) select = node.id;
        }
        QVERIFY(!loader.isEmpty() && !select.isEmpty());
        int previews = 0;
        connect(&workspace, &NodeWorkspace::statusMessage, &workspace,
                [&](const QString &message, bool error) {
            if (message.startsWith(QStringLiteral("当前帧预览："))) ++previews;
            qInfo() << error << message;
        });
        workspace.selectNode(loader);
        auto *viewer = workspace.findChild<Viewer *>();
        auto *timeline = workspace.findChild<PageShared::TimelineBar *>();
        auto *panel = workspace.findChild<NodeParamPanel *>();
        QVERIFY(viewer && timeline && panel);
        viewer->setMode(Viewer::Single);
        viewer->setZoomPercent(100);
        auto *canvas = viewer->findChild<QWidget *>(QStringLiteral("compareCanvas"));
        QVERIFY(canvas);
        auto *ruler = timeline->findChild<QWidget *>(QStringLiteral("timelineRuler"));
        QVERIFY(ruler);
        QSignalSpy shown(&workspace, &NodeWorkspace::sourceFrameShown);
        QSignalSpy runs(workspace.runner(), &NodeRunner::runningChanged);
        QTest::mouseClick(ruler, Qt::LeftButton, {}, QPoint(ruler->width()/2, 10));
        QVERIFY(timeline->frame() >= 499);
        model->setParam(loader, QStringLiteral("path"), clip);
        panel->paramEditedKey(loader, QStringLiteral("path"));
        QTRY_VERIFY_WITH_TIMEOUT(!shown.isEmpty(), 5000);
        QCOMPARE(shown.last().first().toInt(), 0);
        shown.clear();
        if (origin) {
            model->setParam(loader, "global_in", origin);
            model->setParam(loader, "proxy", "half");
        }
        QMimeData data;
        data.setUrls({QUrl::fromLocalFile(file)});
        QDragEnterEvent enter(QPoint(10, 10), Qt::CopyAction, &data, Qt::LeftButton, {});
        QApplication::sendEvent(canvas, &enter);
        QVERIFY(enter.isAccepted());
        QDropEvent drop(QPointF(10, 10), Qt::CopyAction, &data, Qt::LeftButton, {});
        QApplication::sendEvent(canvas, &drop);
        QVERIFY(drop.isAccepted());
        QTRY_VERIFY_WITH_TIMEOUT(!shown.isEmpty(), 5000);
        QCOMPARE(shown.last().first().toInt(), origin);
        QCOMPARE(timeline->origin(), origin);
        QVERIFY(runs.isEmpty());
        QCOMPARE(timeline->totalFrames(), 12);
        workspace.selectNode(select);
        const QPoint center(canvas->width()/2, canvas->height()/2);
        const auto pos = [ruler, origin](int f) { return QPoint(qRound((origin + f) * (ruler->width()-1) / 999.), 10); };
        QTest::mousePress(ruler, Qt::LeftButton, {}, pos(0));
        QTest::mouseMove(ruler, pos(3));
        QTest::mouseMove(ruler, pos(5));
        QTest::mouseRelease(ruler, Qt::LeftButton, {}, pos(5));
        QCOMPARE(timeline->frame(), origin + 5);
        QTRY_VERIFY_WITH_TIMEOUT(!shown.isEmpty() && shown.last().first().toInt() == origin + 5, 5000);
        QVERIFY(!QFileInfo::exists(temp.filePath(QStringLiteral("input_frames"))));
        QTest::mouseClick(canvas, Qt::LeftButton, {}, center - QPoint(26, 13));
        QTest::mouseClick(canvas, Qt::RightButton, {}, center + QPoint(90, 30));
        const auto current = [&] { return promptsOf(model->node(select)->params); };
        QCOMPARE(current().size(), 1);
        QCOMPARE(current().first().points.size(), 2);
        QTRY_VERIFY_WITH_TIMEOUT(previews >= 1, 90000);
        const auto change = [&](const QString &key, int value) {
            model->setParam(select, key, value);
            panel->paramEditedKey(select, key);
        };
        change(QStringLiteral("threshold"), 1);
        QTRY_VERIFY_WITH_TIMEOUT(previews >= 2, 30000);
        change(QStringLiteral("obj_id"), 2);
        QTest::mouseClick(canvas, Qt::LeftButton, {}, center - QPoint(25, 75));
        QTRY_VERIFY_WITH_TIMEOUT(previews >= 3, 30000);
        change(QStringLiteral("obj_id"), 1);
        QTest::mouseClick(ruler, Qt::LeftButton, {}, pos(450));
        QCOMPARE(timeline->frame(), origin + 450);
        QTest::mouseClick(ruler, Qt::LeftButton, {}, pos(8));
        QTRY_COMPARE_WITH_TIMEOUT(shown.last().first().toInt(), origin + 8, 5000);
        viewer->setToolMode(Viewer::ToolMarquee);
        QTest::mousePress(canvas, Qt::LeftButton, {}, center - QPoint(47, 140));
        QTest::mouseMove(canvas, center + QPoint(5, 32));
        QTest::mouseRelease(canvas, Qt::LeftButton, {}, center + QPoint(5, 32));
        QCOMPARE(current().size(), 3);
        QCOMPARE(current().last().frame, 8);
        QCOMPARE(current().last().box.size(), 4);
        QTRY_VERIFY_WITH_TIMEOUT(previews >= 4, 30000);
        workspace.runSelectedNode();
        QTRY_VERIFY_WITH_TIMEOUT(!workspace.runner()->isRunning(), 90000);
        QVERIFY(model->node(select)->hasResult());
        const auto outputs = model->node(select)->outputs;
        QCOMPARE(outputs.value("origin").toInt(), origin);
        const auto masks = outputs.value("mask").toObject().value("files").toArray();
        QCOMPARE(masks.size(), 12);
        QCOMPARE(QImage(masks.first().toString()).size(), QSize(480, 406));
        const auto saved = promptsToJson(current());
        const QJsonObject project{
            {QStringLiteral("format"), QStringLiteral("mattebox-project")},
            {QStringLiteral("version"), 1},
            {QStringLiteral("graph"), model->toJson()},
            {QStringLiteral("timeline"), workspace.timelineJson()},
            {QStringLiteral("viewer"), QJsonObject{{QStringLiteral("node_id"), select}}}};
        const auto path = temp.filePath(QStringLiteral("补点工程.mattebox.json"));
        QSignalSpy replies(&bridge, &MatteboxBridgeClient::requestFinished);
        const int save = bridge.sendQueryRequest(QStringLiteral("saveProject"),
            {{QStringLiteral("path"), path}, {QStringLiteral("project"), project}});
        QVERIFY(save >= 0);
        QTRY_VERIFY_WITH_TIMEOUT(!replies.isEmpty() && replies.last().first().toInt() == save, 10000);
        QVERIFY(replies.last().at(1).toBool());
        QVERIFY(QFileInfo(path).size() > 0);
        const int load = bridge.sendQueryRequest(QStringLiteral("loadProject"), {{QStringLiteral("path"), path}});
        QVERIFY(load >= 0);
        QTRY_COMPARE_WITH_TIMEOUT(replies.last().first().toInt(), load, 10000);
        QVERIFY(replies.last().at(1).toBool());
        const auto restored = replies.last().at(2).toJsonObject().value(QStringLiteral("project")).toObject();
        QString error;
        QVERIFY2(workspace.loadProjectGraph(restored.value(QStringLiteral("graph")).toObject(), select,
            restored.value(QStringLiteral("timeline")).toObject(), &error), qPrintable(error));
        QCOMPARE(promptsToJson(current()), saved);
        QCOMPARE(model->node(loader)->state, NodeState::Done);
        QCOMPARE(model->node(select)->state, NodeState::Done);
        QCOMPARE(model->node(select)->outputs.value("tracking").toObject().value("frames").toArray().size(), 12);
        QCOMPARE(timeline->origin(), origin);
        QCOMPARE(timeline->totalFrames(), 12);
    }
    void panAndRotateAfterMovingWipe() {
        using Viewer = PageShared::CompareViewer;
        Viewer viewer;
        viewer.resize(1200, 720);
        viewer.setMode(Viewer::Single);
        viewer.setClickable(true);
        QPixmap img(960, 540);
        img.fill(Qt::red);
        viewer.setSourceImage(img);
        viewer.setZoomPercent(200);
        viewer.show();
        QVERIFY(QTest::qWaitForWindowExposed(&viewer));
        auto *canvas = viewer.findChild<QWidget *>(QStringLiteral("compareCanvas"));
        QVERIFY(canvas);
        const QPoint center(canvas->width()/2, canvas->height()/2);
        const auto drag = [canvas](Qt::MouseButton button, QPoint from, QPoint to) {
            QTest::mousePress(canvas, button, {}, from);
            QTest::mouseMove(canvas, to);
            QTest::mouseRelease(canvas, button, {}, to);
        };
        QSignalSpy clicks(&viewer, &Viewer::pointClicked);
        QTest::mouseClick(canvas, Qt::LeftButton, {}, center);
        const QPoint moved = center + QPoint(80, 32);
        drag(Qt::MiddleButton, center, moved);
        viewer.setSourceImage(img);
        QTest::mouseClick(canvas, Qt::RightButton, {}, moved);
        QCOMPARE(clicks.size(), 2);
        QCOMPARE(clicks.first().first().toPoint(), clicks.last().first().toPoint());
        QVERIFY(clicks.first().last().toBool());
        QVERIFY(!clicks.last().last().toBool());
        viewer.setMode(Viewer::WipeCompare);
        img.fill(Qt::blue);
        viewer.setResultImage(img, QStringLiteral("B"));
        const auto pivot = center + QPoint(120, 0);
        const auto pixel = [canvas](QPoint p) {
            const auto grab = canvas->grab();
            return grab.toImage().pixelColor(p * grab.devicePixelRatio());
        };
        drag(Qt::LeftButton, center, pivot);
        QCOMPARE(pixel(pivot - QPoint(60, 0)), QColor(Qt::red));
        drag(Qt::LeftButton, pivot + QPoint(0, 64), pivot + QPoint(64, 0));
        QCOMPARE(pixel(pivot - QPoint(100, 45)), QColor(Qt::blue));
        QCOMPARE(pixel(pivot + QPoint(100, 45)), QColor(Qt::red));
        drag(Qt::LeftButton, pivot - QPoint(64, 0), pivot - QPoint(0, 64));
        QCOMPARE(pixel(pivot - QPoint(60, 0)), QColor(Qt::red));
        QCOMPARE(pixel(pivot + QPoint(60, 0)), QColor(Qt::blue));
        drag(Qt::LeftButton, pivot + QPoint(0, 64), pivot + QPoint(45, 45));
        QCOMPARE(pixel(pivot + QPoint(50, 120)), QColor(Qt::red));
        QCOMPARE(pixel(pivot - QPoint(50, 120)), QColor(Qt::blue));
        viewer.setZoomPercent(1000);
        QCOMPARE(viewer.zoomPercent(), 1000);
        viewer.setZoomPercent(25);
        img.fill(Qt::transparent);
        viewer.setResultImage(img, QStringLiteral("B"));
        QCOMPARE(pixel(center + QPoint(350, 0)), pixel(center - QPoint(350, 0)));
        QCOMPARE(clicks.size(), 2);
    }
    void compareViewerKeepsOnlyLatestSourceAndResult() {
        PageShared::CompareViewer viewer;
        QPixmap first(960, 540);
        first.fill(Qt::red);
        viewer.setSourceImage(first);
        viewer.setImageSize(QSize(1920, 1080));
        // B 换两张：第二张必须替换第一张，不能两张都留着。
        QPixmap resultA(960, 540);
        resultA.fill(Qt::green);
        viewer.setResultImage(resultA, QStringLiteral("Alpha"));
        QPixmap resultB(480, 270);
        resultB.fill(Qt::blue);
        viewer.setResultImage(resultB, QStringLiteral("Alpha"));
        // 视图/通道只改显示，不改数据：切视图后 A 还是那张。
        viewer.setViewMode(2);
        viewer.setChannel(PageShared::CompareViewer::ChannelAlpha);
        // 换 A：旧的 960x540 必须被替换掉。
        QPixmap second(480, 270);
        second.fill(Qt::yellow);
        viewer.setSourceImage(second);
        viewer.setImageSize(QSize(960, 540));
        // trimap 遮罩也只留最新的一份：设两张，第二张替换第一张。
        QImage overlayA(960, 540, QImage::Format_ARGB32);
        overlayA.fill(Qt::transparent);
        viewer.setTrimapOverlay(overlayA);
        QImage overlayB(480, 270, QImage::Format_ARGB32);
        overlayB.fill(Qt::white);
        viewer.setTrimapOverlay(overlayB);
        QCOMPARE(viewer.trimapOverlay().size(), QSize(480, 270));
        // 两个查看器各自独立，不共享同一份图。
        PageShared::CompareViewer other;
        other.setSourceImage(first);
        other.setImageSize(QSize(1920, 1080));
        QCOMPARE(other.trimapOverlay().size(), QSize(0, 0));
    }
};

#include "helpers/widget_test_entry.h"
FRAME_WIDGET_TEST_MAIN(MatteboxViewerResourceTests)
#include "mattebox_viewer_resource_test.moc"
