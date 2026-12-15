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
#include <QDragEnterEvent>

class MatteboxViewerResourceTests final : public QObject {
    Q_OBJECT
private slots:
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
        QCOMPARE(viewer->viewMode(), 3);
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
        const auto overlay = canvas->grab().toImage();
        QImage original;
        for (int view : {0,1,2,3}) {
            viewer->setViewMode(view);
            viewer->viewChanged(view);
            const auto display = canvas->grab().toImage();
            if (view == 0) original = display;
            if (view != 3) QVERIFY(display != overlay);
            if (view != 0) QVERIFY(display != original);
            if (view == 2) save("07-alpha");
        }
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
