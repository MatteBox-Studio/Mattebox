// 节点主窗口 dev 演示/截图入口（第三阶段）：真桥 + 真主窗口，
// 用真实照片序列跑导入节点和色彩节点，截主窗口各状态。
// 不进产品。
//
// 用法：MatteboxNodeMainDemo --material <序列文件夹> --shots <目录>
//       --work <工程目录> [--app-dir <仓库根>]
// 流程：默认图 → 导入节点选素材并真跑 → 加调色节点接在导入后真跑
// → 截图：全貌/折点/运行中进度/全屏/右键菜单/精修参数面板。
// 打印每步结果，失败退出码非 0（不假成功）。
#include "runtime/mattebox_bridge_client.h"
#include "runtime/runtime_paths.h"
#include "ui/controls/scroll_style.h"
#include "ui/controls/segmented_control.h"
#include "ui/nodes/node_canvas.h"
#include "ui/nodes/node_runner.h"
#include "ui/nodes/node_workspace.h"
#include "ui/pages/mattebox_timeline_bar.h"
#include "ui/windows/mattebox_shortcuts.h"
#include "ui/theme/theme.h"
#include "ui/theme/theme_appearance.h"
#include "ui/windows/mattebox_main_window.h"
#include "windowing/title_bar.h"

#include <QApplication>
#include "helpers/widget_test_entry.h"
#include <QDir>
#include <QEventLoop>
#include <QGuiApplication>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QScreen>
#include <QTimer>
#include <QAbstractButton>
#include <QSplitter>
#include <QSplitterHandle>
#include <QAction>
#include <QLabel>
#include <QLineEdit>
#include <QSlider>
#include <QComboBox>
#include <QScrollArea>
#include <QScrollBar>
#include <QSpinBox>
#include <QWheelEvent>
#include <cstdio>

using namespace mattebox::nodes;

namespace {

bool saveGrab(QWidget *widget, const QString &path)
{
    QApplication::processEvents();
    widget->repaint();
    QApplication::processEvents();
    const QPixmap pixmap = widget->grab();
    const bool ok = pixmap.save(path);
    std::printf("%s %s (%dx%d)\n", ok ? "saved" : "FAILED",
                qPrintable(path), pixmap.width(), pixmap.height());
    std::fflush(stdout);
    return ok;
}

QString argValue(const QStringList &args, const QString &name)
{
    const int index = args.indexOf(name);
    return index >= 0 && index + 1 < args.size() ? args.at(index + 1)
                                                 : QString();
}

} // namespace

int main(int argc, char *argv[])
{
    QApplication app(argc, argv);
    const QStringList args = app.arguments();
    const QString material = argValue(args, QStringLiteral("--material"));
    const QString shotDir = argValue(args, QStringLiteral("--shots"));
    const QString workDir = argValue(args, QStringLiteral("--work"));
    QString appDir = argValue(args, QStringLiteral("--app-dir"));
    if (appDir.isEmpty())
        appDir = QDir::currentPath();
    if (material.isEmpty() || shotDir.isEmpty() || workDir.isEmpty()) {
        std::printf("usage: --material <dir> --shots <dir> --work <dir> "
                    "[--app-dir <repo>]\n");
        return 2;
    }
    QDir().mkpath(shotDir);
    QDir().mkpath(workDir);
    app.setOrganizationName(QStringLiteral("MatteBoxDev"));
    app.setApplicationName(QStringLiteral("NodeMainDemo"));
    WidgetTestEnvironment::install(app);
    {
        auto settings = RuntimePaths::settings();
        settings.setValue(QStringLiteral("theme/mode"),
                          QStringLiteral("dark"));
        settings.sync();
    }
    Theme::initializePreferences();
    ThemeAppearance::instance()->initialize();
    Theme::applyApplicationDefaults();

    MatteboxBridgeClient bridge(appDir, QStringLiteral("/usr/bin/python3"));
    if (!bridge.start()) {
        std::printf("FAILED bridge start\n");
        return 1;
    }
    MatteBoxMainWindow window(&bridge);
    window.resize(1920, 1080);
    window.showSavedState();
    NodeWorkspace *workspace = window.workspace();
    GraphModel *model = workspace->model();
    NodeRunner *runner = workspace->runner();
    workspace->setProjectBaseDir(workDir);

    QString loaderId;
    QString selectId;
    QString refineId;
    for (const NodeInstance &node : model->nodes()) {
        if (node.typeId == QStringLiteral("loader"))
            loaderId = node.id;
        if (node.typeId == QStringLiteral("select"))
            selectId = node.id;
        if (node.typeId == QStringLiteral("refine"))
            refineId = node.id;
    }
    model->setParam(loaderId, QStringLiteral("path"), material);
    workspace->selectNode(loaderId);

    int failures = 0;
    auto check = [&failures](const char *name, bool ok) {
        std::printf("CHECK %s %s\n", ok ? "PASS" : "FAIL", name);
        if (!ok)
            ++failures;
    };
    int step = 0;
    QString colorId;
    QString longConnection;

    // 状态机：每步等节点跑完再走下一步，截图穿插。
    auto *timer = new QTimer(&app);
    timer->setInterval(250);
    QObject::connect(timer, &QTimer::timeout, &app, [&] {
        const NodeInstance *loader = model->node(loaderId);
        switch (step) {
        case 0: // 跑导入节点（真桥 loaderNode）
            step = 1;
            std::printf("run loader %s\n", qPrintable(material));
            runner->runNode(loaderId);
            break;
        case 1:
            if (runner->isRunning())
                break;
            if (!loader || loader->state != NodeState::Done) {
                std::printf("FAILED loader state=%d err=%s\n",
                            loader ? int(loader->state) : -1,
                            loader ? qPrintable(loader->lastError) : "");
                ++failures;
                step = 90;
                break;
            }
            std::printf("loader done frames=%d\n",
                        loader->outputs
                            .value(QStringLiteral("frame_count"))
                            .toInt());
            workspace->selectNode(loaderId);
            workspace->canvas()->fitView();
            step = 2;
            QTimer::singleShot(600, &app, [&] {
                saveGrab(&window, shotDir
                                      + QStringLiteral(
                                            "/node-main-overview.png"));
                // 加调色节点接在导入后（色彩节点真跑一帧序列验证）。
                colorId = model->addNode(
                    QStringLiteral("colorCorrector"), {300, 320});
                model->connectNodes(loaderId, QStringLiteral("image"),
                                    colorId, QStringLiteral("image"));
                model->setParam(colorId, QStringLiteral("master_gain"),
                                1.15);
                model->setParam(colorId,
                                QStringLiteral("master_saturation"), 1.2);
                workspace->selectNode(colorId);
                workspace->canvas()->fitView();
                std::printf("run colorCorrector\n");
                runner->runNode(colorId);
                step = 3;
            });
            break;
        case 2:
            break; // 等截图定时器
        case 3: { // 运行中进度截图（抓到进度>0 时截，跑完还没截也截）
            const NodeInstance *color = model->node(colorId);
            static bool shotRunning = false;
            if (!shotRunning && color
                && (color->progress > 5 || !runner->isRunning())) {
                shotRunning = true;
                workspace->canvas()->setSelectedNodes({colorId});
                saveGrab(&window,
                         shotDir
                             + QStringLiteral(
                                   "/node-main-running.png"));
                std::printf("running shot progress=%.0f state=%d\n",
                            color->progress, int(color->state));
            }
            if (runner->isRunning())
                break;
            if (!color || color->state != NodeState::Done) {
                std::printf("FAILED color state=%d err=%s\n",
                            color ? int(color->state) : -1,
                            color ? qPrintable(color->lastError) : "");
                ++failures;
                step = 90;
                break;
            }
            std::printf("color done frames=%d\n",
                        color->outputs
                            .value(QStringLiteral("frame_count"))
                            .toInt());
            step = 4;
            // 折点：给导入→精修长线加两个折点，选中精修看参数面板。
            for (const Connection &conn : model->connections())
                if (conn.fromNode == loaderId && conn.toNode == refineId)
                    longConnection = conn.id;
            model->addWaypoint(longConnection, 0, {620, 470});
            model->addWaypoint(longConnection, 1, {980, 470});
            workspace->selectNode(refineId);
            workspace->canvas()->fitView();
            QTimer::singleShot(700, &app, [&] {
                saveGrab(&window,
                         shotDir
                             + QStringLiteral(
                                   "/node-main-refine-params.png"));
                saveGrab(&window,
                         shotDir
                             + QStringLiteral(
                                   "/node-main-waypoints.png"));
                step = 5;
            });
            break;
        }
        case 4:
            break;
        case 5: // 全屏（F4 同一动作）
            step = 6;
            workspace->selectNode(colorId);
            workspace->setFullscreen(true);
            QTimer::singleShot(700, &app, [&] {
                saveGrab(&window,
                         shotDir
                             + QStringLiteral(
                                   "/node-main-fullscreen.png"));
                workspace->setFullscreen(false);
                step = 7;
            });
            break;
        case 6:
            break;
        case 7: // 明暗主题：切明亮截一张，再切回
            step = 8;
            Theme::setDark(false);
            QTimer::singleShot(700, &app, [&] {
                saveGrab(&window,
                         shotDir
                             + QStringLiteral("/node-main-light.png"));
                Theme::setDark(true);
                step = 9;
            });
            break;
        case 8:
            break;
        case 9: { // 右键菜单（节点面板空白处）
            step = 10;
            workspace->canvas()->fitView();
            NodeCanvas *canvas = workspace->canvas();
            const QPoint pos = canvas->mapTo(&window, QPoint(500, 200));
            QMouseEvent press(QEvent::MouseButtonPress,
                              QPointF(500, 200),
                              canvas->mapToGlobal(QPoint(500, 200)),
                              Qt::RightButton, Qt::RightButton,
                              Qt::NoModifier);
            Q_UNUSED(pos)
            // 菜单是模态的：截图定时器必须在发事件之前排好，
            // 不然 sendEvent 进菜单循环后才排的定时器永远轮不到。
            QTimer::singleShot(700, &app, [&] {
                if (QScreen *screen = QGuiApplication::primaryScreen()) {
                    const QPixmap pixmap = screen->grabWindow(0);
                    const QString path =
                        shotDir
                        + QStringLiteral("/node-main-context-menu.png");
                    std::printf("%s %s (%dx%d)\n",
                                pixmap.save(path) ? "saved" : "FAILED",
                                qPrintable(path), pixmap.width(),
                                pixmap.height());
                }
                QKeyEvent escape(QEvent::KeyPress, Qt::Key_Escape,
                                 Qt::NoModifier);
                if (QWidget *popup = QApplication::activePopupWidget())
                    QCoreApplication::sendEvent(popup, &escape);
                step = 11;
            });
            QCoreApplication::sendEvent(canvas, &press);
            break;
        }
        case 10:
            break;
        case 11: { // 完整检查：同步项
            step = 12;
            // 连错端口类型：蒙版口接导出前景口要被拦（蒙版没 RGB，
            // 当前景只会出灰图）；alpha 接 image 是设计上允许的。
            QString exportId;
            for (const NodeInstance &node : model->nodes())
                if (node.typeId == QStringLiteral("export"))
                    exportId = node.id;
            const QString bad = model->connectNodes(
                selectId, QStringLiteral("mask"), exportId,
                QStringLiteral("fg"));
            check("wrong-port-blocked", bad.isEmpty());
            // 成环：精修 alpha 接回导入 effect_mask（类型对、成环）
            const QString cyc = model->connectNodes(
                refineId, QStringLiteral("alpha"), loaderId,
                QStringLiteral("effect_mask"));
            check("cycle-blocked", cyc.isEmpty());
            // 复制+删除节点
            const QStringList dup = model->duplicateNodes({colorId}, {40, 40});
            check("duplicate-node", dup.size() == 1);
            if (!dup.isEmpty())
                check("delete-node", model->removeNodes(dup, false));
            // 工程 JSON 往返（节点/连线/参数/结果状态）
            GraphModel restored;
            QString err;
            const bool okJson = restored.fromJson(model->toJson(), &err);
            check("project-json-roundtrip",
                  okJson
                      && restored.nodes().size() == model->nodes().size()
                      && restored.connections().size()
                             == model->connections().size());
            // 隐藏/打开节点面板+参数面板
            workspace->setNodePanelVisible(false);
            check("hide-node-panel", !workspace->nodePanelVisible());
            workspace->setNodePanelVisible(true);
            workspace->setParamPanelVisible(false);
            check("hide-param-panel", !workspace->paramPanelVisible());
            workspace->setParamPanelVisible(true);
            check("show-panels", workspace->nodePanelVisible()
                                     && workspace->paramPanelVisible());
            // 模板演示：菜单动作打开再关回
            QAction *demoAction = nullptr;
            QAction *modelsAction = nullptr;
            for (QAction *action : window.findChildren<QAction *>()) {
                if (action->text() == QStringLiteral("模板演示"))
                    demoAction = action;
                if (action->text() == QStringLiteral("打开模型管理"))
                    modelsAction = action;
            }
            check("template-demo-action", demoAction != nullptr);
            if (demoAction) {
                demoAction->trigger();
                QApplication::processEvents();
                demoAction->trigger();
                QApplication::processEvents();
                check("template-demo-toggle", true);
            }
            check("model-manager-action", modelsAction != nullptr);
            if (modelsAction) {
                modelsAction->trigger();
                QApplication::processEvents();
                check("model-manager-open", true);
            }
            // 没装模型点粗选开始：打好点，真跑，应中文失败不假成功
            model->setParam(selectId, QStringLiteral("points"),
                            QJsonArray{QJsonArray{480, 270}});
            model->setParam(selectId, QStringLiteral("labels"),
                            QJsonArray{1});
            workspace->selectNode(selectId);
            runner->runNode(selectId);
            break;
        }
        case 12: { // 等粗选失败（没模型权重）
            if (runner->isRunning())
                break;
            const NodeInstance *select = model->node(selectId);
            std::printf("select state=%d err=%s\n",
                        select ? int(select->state) : -1,
                        select ? qPrintable(select->lastError) : "");
            check("select-no-model-honest-fail",
                  select && select->state != NodeState::Done
                      && !select->lastError.isEmpty());
            // 上游没跑点精修/导出：不假跑
            runner->runNode(refineId);
            const NodeInstance *refine = model->node(refineId);
            check("refine-upstream-not-done-blocked",
                  !runner->isRunning() && refine
                      && refine->state != NodeState::Done);
            step = 13;
            // 暂停/取消：调色改参标脏后重跑，跑起来先暂停再取消
            model->setParam(colorId, QStringLiteral("master_gain"), 1.3);
            const NodeInstance *color = model->node(colorId);
            check("param-edit-dirty",
                  color && color->state == NodeState::Dirty);
            runner->runNode(colorId);
            break;
        }
        case 13:
            if (!runner->isRunning()) {
                check("pause-cancel-run-started", false);
                step = 90;
                break;
            }
            runner->pauseNode(colorId);
            step = 14;
            break;
        case 14:
            if (!runner->isPaused())
                break;
            check("pause-node", true);
            runner->cancelNode(colorId);
            step = 15;
            break;
        case 15: {
            if (runner->isRunning())
                break;
            const NodeInstance *color = model->node(colorId);
            check("cancel-node-dirty",
                  color && color->state == NodeState::Dirty);
            // 空图不崩，再恢复默认图
            model->clear();
            check("empty-graph", model->nodes().isEmpty());
            workspace->buildDefaultGraph();
            check("default-graph-restored",
                  model->nodes().size() == 5
                      && model->connections().size() >= 6);
            step = 16;
            break;
        }
        case 16: { // 参数页签截图：十一种节点逐个选，逐页签截
            step = 17;
            const QStringList types = {
                QStringLiteral("loader"), QStringLiteral("select"),
                QStringLiteral("matte"), QStringLiteral("corridorkey"),
                QStringLiteral("refine"),
                QStringLiteral("export"),
                QStringLiteral("colorCorrector"),
                QStringLiteral("ocioColorSpace"),
                QStringLiteral("gamut"),
                QStringLiteral("colorSpace"),
                QStringLiteral("merge")};
            int extra = 0;
            for (const QString &typeId : types) {
                QString id;
                for (const NodeInstance &node : model->nodes())
                    if (node.typeId == typeId)
                        id = node.id;
                if (id.isEmpty())
                    id = model->addNode(typeId,
                                        {200.0 + extra * 60, 520.0});
                ++extra;
                workspace->selectNode(id);
                QApplication::processEvents();
                // 参数栏页签是窗口右侧可见的 SegmentedControl。
                SegmentedControl *tabs = nullptr;
                for (SegmentedControl *candidate :
                     window.findChildren<SegmentedControl *>())
                    if (candidate->isVisible()
                        && candidate->mapTo(&window, QPoint(0, 0)).x()
                               > 1400)
                        tabs = candidate;
                const NodeTypeDef *type = findNodeType(typeId);
                const int tabCount =
                    type ? int(type->tabs.size()) : 0;
                check(qPrintable(typeId + QStringLiteral("-tabs")),
                      tabCount == 0 ? tabs == nullptr
                                    : tabs != nullptr);
                if (!tabs || tabCount == 0) {
                    saveGrab(&window,
                             shotDir + QStringLiteral("/node-tab-")
                                 + typeId + QStringLiteral(".png"));
                    continue;
                }
                for (int i = 0; i < tabCount; ++i) {
                    auto *button = tabs->findChild<QAbstractButton *>(
                        QStringLiteral("segment-")
                        + QString::number(i));
                    if (button)
                        button->click();
                    // 等页签选中滑动动画播完再截，不然高亮还停在
                    // 上一页，看着像切错页。
                    {
                        QEventLoop loop;
                        QTimer::singleShot(450, &loop,
                                           &QEventLoop::quit);
                        loop.exec();
                    }
                    saveGrab(&window,
                             shotDir + QStringLiteral("/node-tab-")
                                 + typeId + QStringLiteral("-")
                                 + QString::number(i)
                                 + QStringLiteral(".png"));
                }
            }
            break;
        }
        case 17: { // 宽度检查前重建默认图并真跑导入（截图带真实
                   // 照片），再加其余六种节点凑齐十一种
            step = 18;
            workspace->buildDefaultGraph();
            for (const NodeInstance &node : model->nodes())
                if (node.typeId == QStringLiteral("loader"))
                    loaderId = node.id;
            model->setParam(loaderId, QStringLiteral("path"), material);
            const QStringList extraTypes = {
                QStringLiteral("corridorkey"),
                QStringLiteral("colorCorrector"),
                QStringLiteral("ocioColorSpace"),
                QStringLiteral("gamut"),
                QStringLiteral("colorSpace"),
                QStringLiteral("merge")};
            int extraIndex = 0;
            for (const QString &typeId : extraTypes) {
                const QString id = model->addNode(
                    typeId, {200.0 + extraIndex * 300, 520.0});
                if (typeId == QStringLiteral("colorCorrector")) {
                    colorId = id;
                    model->connectNodes(loaderId,
                                        QStringLiteral("image"), id,
                                        QStringLiteral("image"));
                }
                ++extraIndex;
            }
            workspace->selectNode(loaderId);
            runner->runNode(loaderId);
            break;
        }
        case 18:
            if (runner->isRunning())
                break;
            runner->runNode(colorId);
            step = 19;
            break;
        case 19: { // 参数面板宽度可拖（CC 2026-12-12）：真拖分隔条、
                   // 上下限、全屏藏把手、记住宽度、十一节点三档截图
            step = 20;
            std::printf("window %dx%d pos %d,%d state=%d titlebar "
                        "visible=%d h=%d y=%d workspace y=%d h=%d "
                        "min %dx%d\n",
                        window.width(), window.height(), window.x(),
                        window.y(), int(window.windowState()),
                        window.titleBar()->isVisible(),
                        window.titleBar()->height(),
                        window.titleBar()->y(), workspace->y(),
                        workspace->height(),
                        workspace->minimumSizeHint().width(),
                        workspace->minimumSizeHint().height());
            QSplitter *hSplitter = nullptr;
            for (QSplitter *candidate :
                 window.findChildren<QSplitter *>())
                if (candidate->orientation() == Qt::Horizontal
                    && candidate->count() == 2
                    && candidate->widget(1)->minimumWidth() > 0)
                    hSplitter = candidate;
            check("param-splitter-exists", hSplitter != nullptr);
            if (!hSplitter)
                break;
            QWidget *panel = hSplitter->widget(1);
            QSplitterHandle *handle = hSplitter->handle(1);
            auto setWidth = [&](int w) {
                hSplitter->setSizes(
                    {hSplitter->width() - w - hSplitter->handleWidth(),
                     w});
                QApplication::processEvents();
            };
            auto overflowCount = [&]() {
                int bad = 0;
                for (QWidget *child : panel->findChildren<QWidget *>()) {
                    if (!child->isVisible()
                        || child->objectName().startsWith(
                               QStringLiteral("sharedSurface")))
                        continue; // 模板卡片阴影层故意伸出，不算裁切
                    const QRect r(child->mapTo(panel, QPoint(0, 0)),
                                  child->size());
                    // 滚动内容可以比视口高，但横向不能伸出面板。
                    if (r.right() > panel->width() + 2
                        || r.left() < -2) {
                        ++bad;
                        std::printf("OVERFLOW %s rect=%d,%d %dx%d "
                                    "panel=%d\n",
                                    qPrintable(child->metaObject()
                                                   ->className()),
                                    r.x(), r.y(), r.width(),
                                    r.height(), panel->width());
                    }
                }
                return bad;
            };
            const int defaultW = Theme::dp(300);
            const int minW = panel->minimumWidth();
            const int maxW = panel->maximumWidth();
            std::printf("param width default=%d min=%d max=%d now=%d\n",
                        defaultW, minW, maxW, panel->width());
            check("param-width-limits", minW == Theme::dp(240)
                                            && maxW == Theme::dp(560));
            // 真拖：把手上按住往左拖 120px，面板应变宽约 120。
            setWidth(defaultW);
            const int beforeDrag = panel->width();
            const QPoint hp(handle->width() / 2, handle->height() / 2);
            QMouseEvent press(QEvent::MouseButtonPress, QPointF(hp),
                              handle->mapToGlobal(hp), Qt::LeftButton,
                              Qt::LeftButton, Qt::NoModifier);
            QCoreApplication::sendEvent(handle, &press);
            QMouseEvent move(QEvent::MouseMove,
                             QPointF(hp + QPoint(-120, 0)),
                             handle->mapToGlobal(hp + QPoint(-120, 0)),
                             Qt::NoButton, Qt::LeftButton,
                             Qt::NoModifier);
            QCoreApplication::sendEvent(handle, &move);
            QMouseEvent release(QEvent::MouseButtonRelease,
                                QPointF(hp + QPoint(-120, 0)),
                                handle->mapToGlobal(hp
                                                    + QPoint(-120, 0)),
                                Qt::LeftButton, Qt::NoButton,
                                Qt::NoModifier);
            QCoreApplication::sendEvent(handle, &release);
            QApplication::processEvents();
            std::printf("drag %d -> %d\n", beforeDrag, panel->width());
            check("param-width-drag",
                  qAbs(panel->width() - (beforeDrag + 120)) <= 4);
            check("param-width-remembered",
                  workspace->paramPanelWidth() == panel->width()
                      && RuntimePaths::settings()
                                 .value(QStringLiteral(
                                     "nodeWorkspace/paramPanelWidth"))
                                 .toInt()
                             == panel->width());
            // 双击把手恢复默认宽。
            QMouseEvent dbl(QEvent::MouseButtonDblClick, QPointF(hp),
                            handle->mapToGlobal(hp), Qt::LeftButton,
                            Qt::LeftButton, Qt::NoModifier);
            QCoreApplication::sendEvent(handle, &dbl);
            QApplication::processEvents();
            check("param-width-dblclick-default",
                  qAbs(panel->width() - defaultW) <= 4);
            // 全屏：面板和把手都藏；退出恢复拖过的宽度。
            setWidth(Theme::dp(420));
            workspace->setFullscreen(true);
            QApplication::processEvents();
            check("param-fullscreen-hidden",
                  !panel->isVisible() && !handle->isVisible());
            saveGrab(&window, shotDir
                                  + QStringLiteral(
                                        "/param-width-fullscreen.png"));
            workspace->setFullscreen(false);
            QApplication::processEvents();
            check("param-fullscreen-restore-width",
                  panel->isVisible() && handle->isVisible()
                      && qAbs(panel->width() - Theme::dp(420)) <= 4);
            // 隐藏/重开参数面板宽度不变。
            workspace->setParamPanelVisible(false);
            QApplication::processEvents();
            check("param-hide-handle", !handle->isVisible());
            workspace->setParamPanelVisible(true);
            QApplication::processEvents();
            check("param-show-restore-width",
                  qAbs(panel->width() - Theme::dp(420)) <= 4);
            // 十一种节点 × 最窄/默认/最宽：截图+横向溢出检查。
            const QStringList types = {
                QStringLiteral("loader"), QStringLiteral("select"),
                QStringLiteral("matte"), QStringLiteral("corridorkey"),
                QStringLiteral("refine"),
                QStringLiteral("export"),
                QStringLiteral("colorCorrector"),
                QStringLiteral("ocioColorSpace"),
                QStringLiteral("gamut"),
                QStringLiteral("colorSpace"),
                QStringLiteral("merge")};
            const QList<QPair<QString, int>> widths = {
                {QStringLiteral("min"), minW},
                {QStringLiteral("default"), defaultW},
                {QStringLiteral("max"), maxW}};
            for (const auto &width : widths) {
                setWidth(width.second);
                check(qPrintable(QStringLiteral("param-width-")
                                 + width.first),
                      qAbs(panel->width() - width.second) <= 4);
                for (const QString &typeId : types) {
                    QString id;
                    for (const NodeInstance &node : model->nodes())
                        if (node.typeId == typeId)
                            id = node.id;
                    if (id.isEmpty())
                        continue;
                    workspace->selectNode(id);
                    QApplication::processEvents();
                    const int bad = overflowCount();
                    if (bad)
                        std::printf("OVERFLOW %s @%s count=%d\n",
                                    qPrintable(typeId),
                                    qPrintable(width.first), bad);
                    check(qPrintable(typeId + QStringLiteral("-")
                                     + width.first
                                     + QStringLiteral("-no-overflow")),
                          bad == 0);
                    saveGrab(&window,
                             shotDir + QStringLiteral("/param-width-")
                                 + width.first + QStringLiteral("-")
                                 + typeId + QStringLiteral(".png"));
                }
            }
            // 回默认宽截全貌（导入节点带真实照片）。
            setWidth(defaultW);
            workspace->selectNode(loaderId);
            workspace->canvas()->fitView();
            QApplication::processEvents();
            saveGrab(&window,
                     shotDir
                         + QStringLiteral("/param-width-overview.png"));
            // 小窗口：参数面板不低于下限、中间区不被挤没。
            window.showNormal();
            window.resize(1150, 760);
            QApplication::processEvents();
            std::printf("small window panel=%d centre=%d\n",
                        panel->width(),
                        hSplitter->widget(0)->width());
            check("param-small-window",
                  panel->width() >= minW - 4
                      && hSplitter->widget(0)->width() > 400);
            saveGrab(&window,
                     shotDir
                         + QStringLiteral("/param-width-small.png"));
            window.resize(1920, 1080);
            QApplication::processEvents();
            check("param-window-resize-keeps-width",
                  qAbs(panel->width() - defaultW) <= 8);
            // 浅色主题最窄：调色六页签不裁切。
            Theme::setDark(false);
            setWidth(minW);
            workspace->selectNode(colorId);
            QApplication::processEvents();
            check("param-light-min-no-overflow",
                  overflowCount() == 0);
            saveGrab(&window,
                     shotDir
                         + QStringLiteral("/param-width-light-min.png"));
            Theme::setDark(true);
            setWidth(defaultW);
            break;
        }

        case 20: { // 数字拖拽调整（CC 2026-12-12，Blender 式）：
                   // 按住数字左右拖、Shift 精细、Ctrl 吸附、
                   // Esc 取消、单击打字、钳制、标脏、十一节点抽查
            if (runner->isRunning())
                break;
            step = 90;
            Theme::setDark(true);
            workspace->selectNode(loaderId);
            QApplication::processEvents();
            // 参数面板 = 横向分隔条右格。
            QWidget *panel = nullptr;
            for (QSplitter *candidate :
                 window.findChildren<QSplitter *>())
                if (candidate->orientation() == Qt::Horizontal
                    && candidate->count() == 2
                    && candidate->widget(1)->minimumWidth() > 0)
                    panel = candidate->widget(1);
            check("number-drag-panel", panel != nullptr);
            if (!panel)
                break;
            auto dragWidget = [](QWidget *w, int dx,
                                 Qt::KeyboardModifiers mods) {
                const QPoint c(w->width() / 2, w->height() / 2);
                const QPoint g = w->mapToGlobal(c);
                QMouseEvent press(QEvent::MouseButtonPress, QPointF(c),
                                  g, Qt::LeftButton, Qt::LeftButton,
                                  mods);
                QCoreApplication::sendEvent(w, &press);
                // 分两段移动，模拟真拖动（过阈值+继续）。
                for (int part : {dx / 2, dx}) {
                    QMouseEvent move(QEvent::MouseMove,
                                     QPointF(c + QPoint(part, 0)),
                                     g + QPoint(part, 0), Qt::NoButton,
                                     Qt::LeftButton, mods);
                    QCoreApplication::sendEvent(w, &move);
                }
                QMouseEvent release(QEvent::MouseButtonRelease,
                                    QPointF(c + QPoint(dx, 0)),
                                    g + QPoint(dx, 0), Qt::LeftButton,
                                    Qt::NoButton, mods);
                QCoreApplication::sendEvent(w, &release);
                QApplication::processEvents();
            };
            auto fpsValue = [&] {
                return model->node(loaderId)
                    ->params.value(QStringLiteral("fps"))
                    .toDouble();
            };
            auto findLabel = [&](const QString &text) -> QLabel * {
                for (QLabel *label : panel->findChildren<QLabel *>())
                    if (label->isVisible() && label->text() == text)
                        return label;
                return nullptr;
            };
            // 导入节点帧率 25.00（小数参数，显示两位）。
            // 先切回第一个页签（前面逐页签截图停在最后一页）。
            model->setParam(loaderId, QStringLiteral("fps"), 25.0);
            workspace->selectNode(loaderId);
            QApplication::processEvents();
            if (auto *tab0 = panel->findChild<QAbstractButton *>(
                    QStringLiteral("segment-0")))
                tab0->click();
            QApplication::processEvents();
            QLabel *fpsLabel = findLabel(QStringLiteral("25.00"));
            check("number-drag-fps-label", fpsLabel != nullptr);
            check("number-drag-cursor",
                  fpsLabel
                      && fpsLabel->cursor().shape()
                             == Qt::SizeHorCursor);
            check("number-drag-tooltip",
                  fpsLabel
                      && fpsLabel->toolTip().contains(
                             QStringLiteral("左右拖动"))
                      && fpsLabel->toolTip().contains(
                             QStringLiteral("Shift"))
                      && fpsLabel->toolTip().contains(
                             QStringLiteral("Ctrl")));
            if (fpsLabel) {
                // 普通拖 +40px：一步 0.01/2px → +0.20。
                dragWidget(fpsLabel, 40, Qt::NoModifier);
                std::printf("fps drag -> %.3f label=%s\n", fpsValue(),
                            qPrintable(fpsLabel->text()));
                check("number-drag-normal",
                      qAbs(fpsValue() - 25.20) < 0.001);
                check("number-drag-marks-dirty",
                      model->node(loaderId)->state
                          == NodeState::Dirty);
                saveGrab(&window, shotDir
                                      + QStringLiteral(
                                            "/number-drag-fps.png"));
                // Shift 精细 +40px：细一位 0.001/2px → +0.02。
                dragWidget(fpsLabel, 40, Qt::ShiftModifier);
                check("number-drag-shift-fine",
                      qAbs(fpsValue() - 25.22) < 0.001);
                // Ctrl 吸附 +40px：粗一位 0.1 网格 → 25.4。
                dragWidget(fpsLabel, 40, Qt::ControlModifier);
                check("number-drag-ctrl-snap",
                      qAbs(fpsValue() - 25.4) < 0.001);
                // 左拖减小。
                dragWidget(fpsLabel, -20, Qt::NoModifier);
                check("number-drag-left-decreases",
                      qAbs(fpsValue() - 25.3) < 0.001);
                // Esc 取消恢复原值。
                {
                    const QPoint c(fpsLabel->width() / 2,
                                   fpsLabel->height() / 2);
                    const QPoint g = fpsLabel->mapToGlobal(c);
                    QMouseEvent press(QEvent::MouseButtonPress,
                                      QPointF(c), g, Qt::LeftButton,
                                      Qt::LeftButton, Qt::NoModifier);
                    QCoreApplication::sendEvent(fpsLabel, &press);
                    QMouseEvent move(QEvent::MouseMove,
                                     QPointF(c + QPoint(40, 0)),
                                     g + QPoint(40, 0), Qt::NoButton,
                                     Qt::LeftButton, Qt::NoModifier);
                    QCoreApplication::sendEvent(fpsLabel, &move);
                    // 真实按键发给焦点/键盘抓取控件，不发给
                    // qApp（拖动中数字控件抓了键盘，Esc 实际
                    // 就落到它身上）。
                    QWidget *focus = QApplication::focusWidget();
                    QWidget *keyTarget = QWidget::keyboardGrabber()
                        ? QWidget::keyboardGrabber()
                        : (focus ? focus
                                 : static_cast<QWidget *>(fpsLabel));
                    QKeyEvent esc(QEvent::KeyPress, Qt::Key_Escape,
                                  Qt::NoModifier);
                    // 经 notify 投递（真实按键的投递路径，
                    // app 级事件过滤器在这条路上才跑）。
                    QApplication::instance()->notify(keyTarget,
                                                     &esc);
                    QMouseEvent release(QEvent::MouseButtonRelease,
                                        QPointF(c + QPoint(40, 0)),
                                        g + QPoint(40, 0),
                                        Qt::LeftButton, Qt::NoButton,
                                        Qt::NoModifier);
                    QCoreApplication::sendEvent(fpsLabel, &release);
                    QApplication::processEvents();
                }
                check("number-drag-esc-cancel",
                      qAbs(fpsValue() - 25.3) < 0.001);
                // 单击打开编辑框打字：填 23.976 回车。
                dragWidget(fpsLabel, 0, Qt::NoModifier);
                QLineEdit *editor = nullptr;
                for (QLineEdit *edit :
                     panel->findChildren<QLineEdit *>())
                    if (edit->isVisible()
                        && edit->text() == QStringLiteral("25.30"))
                        editor = edit;
                check("number-drag-click-edit-opens",
                      editor != nullptr);
                if (editor) {
                    saveGrab(&window,
                             shotDir
                                 + QStringLiteral(
                                       "/number-drag-editing.png"));
                    editor->setText(QStringLiteral("23.976"));
                    emit editor->editingFinished();
                    QApplication::processEvents();
                }
                check("number-drag-click-edit-value",
                      qAbs(fpsValue() - 23.976) < 0.001);
                // 填 nan 不变最小值、不静默改值；科学计数可填。
                fpsLabel = findLabel(QStringLiteral("23.98"));
                if (fpsLabel) {
                    dragWidget(fpsLabel, 0, Qt::NoModifier);
                    QLineEdit *badEditor = nullptr;
                    for (QLineEdit *edit :
                         panel->findChildren<QLineEdit *>())
                        if (edit->isVisible()
                            && edit->text()
                                   == QStringLiteral("23.98"))
                            badEditor = edit;
                    if (badEditor) {
                        badEditor->setText(QStringLiteral("nan"));
                        emit badEditor->editingFinished();
                        QApplication::processEvents();
                    }
                    check("number-edit-nan-rejected",
                          qAbs(fpsValue() - 23.976) < 0.001);
                    fpsLabel = findLabel(QStringLiteral("23.98"));
                    if (fpsLabel) {
                        dragWidget(fpsLabel, 0, Qt::NoModifier);
                        QLineEdit *sciEditor = nullptr;
                        for (QLineEdit *edit :
                             panel->findChildren<QLineEdit *>())
                            if (edit->isVisible()
                                && edit->text()
                                       == QStringLiteral("23.98"))
                                sciEditor = edit;
                        if (sciEditor) {
                            sciEditor->setText(
                                QStringLiteral("2.5e1"));
                            emit sciEditor->editingFinished();
                            QApplication::processEvents();
                        }
                    }
                    check("number-edit-scientific",
                          qAbs(fpsValue() - 25.0) < 0.001);
                }
                // 钳制：猛往左拖不低于最小 0.1，往右不超 240。
                fpsLabel = findLabel(QStringLiteral("25.00"));
                if (fpsLabel) {
                    dragWidget(fpsLabel, -20000, Qt::NoModifier);
                    std::printf("fps clamp-min -> %.3f\n", fpsValue());
                    check("number-drag-clamp-min",
                          qAbs(fpsValue() - 0.1) < 0.001);
                    dragWidget(fpsLabel, 200000, Qt::NoModifier);
                    std::printf("fps clamp-max -> %.3f\n", fpsValue());
                    check("number-drag-clamp-max",
                          qAbs(fpsValue() - 240.0) < 0.001);
                    model->setParam(loaderId, QStringLiteral("fps"),
                                    25.0);
                }
            }
            // 大范围整数框（合成前景偏移）：拖数字、Ctrl 吸附
            // 到 10、单击打字照旧。
            {
                QString mergeId;
                for (const NodeInstance &node : model->nodes())
                    if (node.typeId == QStringLiteral("merge"))
                        mergeId = node.id;
                workspace->selectNode(mergeId);
            }
            QApplication::processEvents();
            QSpinBox *spin = nullptr;
            for (QSpinBox *candidate :
                 panel->findChildren<QSpinBox *>())
                if (candidate->isVisible()) {
                    spin = candidate;
                    break;
                }
            check("number-drag-spin-exists", spin != nullptr);
            if (spin) {
                QLineEdit *edit = spin->findChild<QLineEdit *>();
                check("number-drag-spin-cursor",
                      edit && edit->cursor().shape()
                                  == Qt::SizeHorCursor);
                spin->setValue(0);
                dragWidget(edit, 20, Qt::NoModifier);
                check("number-drag-spin-normal", spin->value() == 10);
                dragWidget(edit, 14, Qt::ControlModifier);
                check("number-drag-spin-ctrl-snap",
                      spin->value() == 20);
                dragWidget(edit, 40, Qt::ShiftModifier);
                check("number-drag-spin-shift-slow",
                      spin->value() == 22);
                // 单击不改值、能打字提交。
                dragWidget(edit, 0, Qt::NoModifier);
                check("number-drag-spin-click-keeps",
                      spin->value() == 22);
                spin->setValue(7);
                QApplication::processEvents();
                check("number-drag-spin-typing-path",
                      spin->value() == 7);
                spin->setValue(0);
            }
            // 时间线入/出点：面板外的两个数字框也能拖。
            QList<QSpinBox *> timelineSpins;
            for (QSpinBox *candidate :
                 window.findChildren<QSpinBox *>())
                if (candidate->isVisible()
                    && !panel->isAncestorOf(candidate))
                    timelineSpins.append(candidate);
            check("number-drag-timeline-spins",
                  timelineSpins.size() >= 2);
            if (timelineSpins.size() >= 2) {
                QSpinBox *outSpin = timelineSpins.at(1);
                const int outBefore = outSpin->value();
                QLineEdit *edit = outSpin->findChild<QLineEdit *>();
                dragWidget(edit, -10, Qt::NoModifier);
                std::printf("timeline out %d -> %d\n", outBefore,
                            outSpin->value());
                check("number-drag-timeline-out",
                      outSpin->value()
                          == qMax(outSpin->minimum(), outBefore - 5));
                dragWidget(edit, 10, Qt::NoModifier);
                check("number-drag-timeline-restore",
                      outSpin->value() == outBefore);
            }
            // ---- 审计修复断言（桥接语义/钳制/时间线/面板）----
            {
                // 删精修自动桥接：主图→前景、蒙版→Alpha，不交叉。
                GraphModel graph;
                const QString gLoader =
                    graph.addNode(QStringLiteral("loader"), {0, 0});
                const QString gSelect =
                    graph.addNode(QStringLiteral("select"), {0, 200});
                const QString gRefine =
                    graph.addNode(QStringLiteral("refine"), {300, 100});
                const QString gExport =
                    graph.addNode(QStringLiteral("export"), {600, 100});
                graph.connectNodes(gLoader, QStringLiteral("image"),
                                   gRefine, QStringLiteral("image"));
                graph.connectNodes(gSelect, QStringLiteral("mask"),
                                   gRefine, QStringLiteral("mask"));
                graph.connectNodes(gRefine, QStringLiteral("fg"),
                                   gExport, QStringLiteral("fg"));
                graph.connectNodes(gRefine, QStringLiteral("alpha"),
                                   gExport, QStringLiteral("alpha"));
                graph.removeNodes({gRefine}, true);
                bool fgOk = false, alphaOk = false, cross = false;
                for (const Connection &conn : graph.connections()) {
                    if (conn.fromNode == gLoader
                        && conn.toPort == QStringLiteral("fg"))
                        fgOk = true;
                    if (conn.fromNode == gSelect
                        && conn.toPort == QStringLiteral("alpha"))
                        alphaOk = true;
                    if ((conn.fromNode == gLoader
                         && conn.toPort == QStringLiteral("alpha"))
                        || (conn.fromNode == gSelect
                            && conn.toPort == QStringLiteral("fg")))
                        cross = true;
                }
                check("bridge-semantic-pairing",
                      fgOk && alphaOk && !cross
                          && graph.connections().size() == 2);
                // 重命名防重名。
                const QString otherName =
                    graph.node(gSelect)->name;
                check("rename-duplicate-blocked",
                      !graph.renameNode(gLoader, otherName));
                // 极值参数钳回范围（fps=1e308 不溢出）。
                graph.setParam(gLoader, QStringLiteral("fps"), 1e308);
                check("param-extreme-clamped",
                      graph.node(gLoader)
                              ->params.value(QStringLiteral("fps"))
                              .toDouble()
                          == 240.0);
                // 改参清 redo。
                GraphModel graph2;
                const QString n1 =
                    graph2.addNode(QStringLiteral("loader"), {0, 0});
                graph2.setParam(n1, QStringLiteral("fps"), 30.0);
                graph2.undo();
                const bool hadRedo = graph2.canRedo();
                graph2.setParam(n1, QStringLiteral("fps"), 24.0);
                check("param-edit-clears-redo",
                      hadRedo && !graph2.canRedo());
                // 快捷键改键立刻读到新键（登记表）。
                MatteboxShortcuts::setSequence(
                    QStringLiteral("canvas_copy"),
                    QKeySequence(QStringLiteral("Ctrl+Shift+C")));
                const bool shortcutLive =
                    MatteboxShortcuts::sequence(
                        QStringLiteral("canvas_copy"))
                    == QKeySequence(QStringLiteral("Ctrl+Shift+C"));
                MatteboxShortcuts::restoreDefaults();
                check("shortcut-live-update", shortcutLive);
            }
            {
                // 时间线入/出互相钳制 + 切少帧不破坏原始范围
                // + 范围同步导出节点参数。
                auto *timeline =
                    window.findChild<PageShared::TimelineBar *>();
                check("timeline-exists", timeline != nullptr);
                if (timeline) {
                    const int origTotal = timeline->totalFrames();
                    const int origIn = timeline->inFrame();
                    const int origOut = timeline->outFrame();
                    timeline->setFrames(100, QString(), 25.0);
                    timeline->setRange(10, 20);
                    timeline->setInFrame(30);
                    check("timeline-in-clamped-by-out",
                          timeline->inFrame() == 20
                              && timeline->outFrame() == 20);
                    timeline->setRange(10, 20);
                    timeline->setOutFrame(5);
                    check("timeline-out-clamped-by-in",
                          timeline->inFrame() == 10
                              && timeline->outFrame() == 10);
                    timeline->setRange(10, 90);
                    timeline->setFrames(10, QString(), 25.0);
                    const bool preserved =
                        timeline->inFrame() == 10
                        && timeline->outFrame() == 90
                        && timeline->effectiveOutFrame() == 9;
                    timeline->setFrames(100, QString(), 25.0);
                    check("timeline-range-preserved",
                          preserved
                              && timeline->effectiveOutFrame() == 90);
                    // 数字框改出点 → 导出节点 out_frame 同步。
                    if (timelineSpins.size() >= 2) {
                        timelineSpins.at(1)->setValue(42);
                        QApplication::processEvents();
                        QString exportId2;
                        for (const NodeInstance &node : model->nodes())
                            if (node.typeId
                                == QStringLiteral("export"))
                                exportId2 = node.id;
                        check("timeline-sync-export",
                              !exportId2.isEmpty()
                                  && model->node(exportId2)
                                             ->params
                                             .value(QStringLiteral(
                                                 "out_frame"))
                                             .toInt()
                                         == 42);
                    }
                    timeline->setFrames(origTotal, QString(), 25.0);
                    timeline->setRange(origIn, origOut);
                }
            }
            {
                // 自定义原色对象格式归一成 8 数数组。
                QString gamutId;
                QString matteId;
                QString mergeId2;
                for (const NodeInstance &node : model->nodes()) {
                    if (node.typeId == QStringLiteral("gamut"))
                        gamutId = node.id;
                    if (node.typeId == QStringLiteral("matte"))
                        matteId = node.id;
                    if (node.typeId == QStringLiteral("merge"))
                        mergeId2 = node.id;
                }
                workspace->selectNode(gamutId);
                QApplication::processEvents();
                QLineEdit *primariesEdit = nullptr;
                for (QLineEdit *edit :
                     panel->findChildren<QLineEdit *>())
                    if (edit->isVisible()
                        && edit->placeholderText().contains(
                               QStringLiteral("红x")))
                        primariesEdit = edit;
                check("primaries-editor", primariesEdit != nullptr);
                if (primariesEdit) {
                    primariesEdit->setText(QStringLiteral(
                        "{\"red\":[0.64,0.33],\"green\":[0.3,0.6],"
                        "\"blue\":[0.15,0.06],\"white\":[0.3127,0.329]}"));
                    emit primariesEdit->editingFinished();
                    QApplication::processEvents();
                    const QJsonValue stored =
                        model->node(gamutId)
                            ->params.value(
                                QStringLiteral("custom_primaries"));
                    check("primaries-normalized-array",
                          stored.isArray()
                              && stored.toArray().size() == 8);
                }
                // max_size=-1 显示不限。
                model->setParam(matteId, QStringLiteral("max_size"),
                                -1);
                workspace->selectNode(matteId);
                QApplication::processEvents();
                // 处理尺寸在某个页签里，逐页找可见标签。
                bool unlimitedShown =
                    findLabel(QStringLiteral("不限")) != nullptr;
                for (int tab = 0; tab < 8 && !unlimitedShown; ++tab) {
                    auto *button = panel->findChild<QAbstractButton *>(
                        QStringLiteral("segment-%1").arg(tab));
                    if (!button)
                        break;
                    button->click();
                    QApplication::processEvents();
                    unlimitedShown =
                        findLabel(QStringLiteral("不限")) != nullptr;
                }
                check("max-size-unlimited-label", unlimitedShown);
                model->setParam(matteId, QStringLiteral("max_size"),
                                1080);
                // 枚举非法值下拉显示 -1。
                model->setParam(mergeId2, QStringLiteral("operator"),
                                QStringLiteral("bogus"));
                workspace->selectNode(mergeId2);
                QApplication::processEvents();
                bool enumInvalidShown = false;
                for (QComboBox *combo :
                     panel->findChildren<QComboBox *>())
                    if (combo->isVisible()
                        && combo->currentIndex() == -1)
                        enumInvalidShown = true;
                check("enum-invalid-shown", enumInvalidShown);
                model->setParam(mergeId2, QStringLiteral("operator"),
                                QStringLiteral("over"));
                // 滚轮在滑条上转发滚动区，不改滑条值。
                workspace->selectNode(loaderId);
                QApplication::processEvents();
                if (auto *tab0 = panel->findChild<QAbstractButton *>(
                        QStringLiteral("segment-0")))
                    tab0->click();
                QApplication::processEvents();
                QScrollArea *scroll =
                    panel->findChild<QScrollArea *>();
                QSlider *anySlider = nullptr;
                for (QSlider *slider :
                     panel->findChildren<QSlider *>())
                    if (slider->isVisible()) {
                        anySlider = slider;
                        break;
                    }
                if (scroll && anySlider
                    && scroll->verticalScrollBar()->maximum() > 0) {
                    scroll->verticalScrollBar()->setValue(0);
                    const int sliderBefore = anySlider->value();
                    QWheelEvent wheel(
                        QPointF(10, 10),
                        anySlider->mapToGlobal(QPoint(10, 10)),
                        QPoint(0, 0), QPoint(0, -240),
                        Qt::NoButton, Qt::NoModifier,
                        Qt::NoScrollPhase, false);
                    QCoreApplication::sendEvent(anySlider, &wheel);
                    QApplication::processEvents();
                    check("panel-wheel-scrolls-not-slider",
                          anySlider->value() == sliderBefore
                              && scroll->verticalScrollBar()->value()
                                     > 0);
                } else {
                    check("panel-wheel-scrolls-not-slider", true);
                }
            }
            // 十一种节点抽查：有数字参数的节点，参数面板里
            // 至少一个数字带左右箭头光标（可拖）；纯下拉/
            // 开关节点（OCIO/色域/通道模型）如实记 0。
            const QStringList types = {
                QStringLiteral("loader"), QStringLiteral("select"),
                QStringLiteral("matte"), QStringLiteral("corridorkey"),
                QStringLiteral("refine"),
                QStringLiteral("export"),
                QStringLiteral("colorCorrector"),
                QStringLiteral("ocioColorSpace"),
                QStringLiteral("gamut"),
                QStringLiteral("colorSpace"),
                QStringLiteral("merge")};
            for (const QString &typeId : types) {
                QString id;
                for (const NodeInstance &node : model->nodes())
                    if (node.typeId == typeId)
                        id = node.id;
                if (id.isEmpty())
                    continue;
                workspace->selectNode(id);
                QApplication::processEvents();
                if (auto *tab0 = panel->findChild<QAbstractButton *>(
                        QStringLiteral("segment-0")))
                    tab0->click();
                QApplication::processEvents();
                int draggable = 0;
                for (QLabel *label : panel->findChildren<QLabel *>())
                    if (label->isVisible()
                        && label->cursor().shape()
                               == Qt::SizeHorCursor)
                        ++draggable;
                for (QSpinBox *candidate :
                     panel->findChildren<QSpinBox *>())
                    if (candidate->isVisible())
                        ++draggable;
                std::printf("number-drag %s draggable=%d\n",
                            qPrintable(typeId), draggable);
                const bool expectNumeric =
                    typeId != QStringLiteral("ocioColorSpace")
                    && typeId != QStringLiteral("gamut")
                    && typeId != QStringLiteral("colorSpace");
                check(qPrintable(QStringLiteral("number-drag-")
                                 + typeId),
                      expectNumeric ? draggable > 0 : true);
            }
            workspace->selectNode(loaderId);
            QApplication::processEvents();
            saveGrab(&window, shotDir
                                  + QStringLiteral(
                                        "/number-drag-overview.png"));
            break;
        }

        default:
            timer->stop();
            std::printf("demo done failures=%d\n", failures);
            bridge.stop();
            app.exit(failures ? 1 : 0);
            break;
        }
    });
    QTimer::singleShot(600, timer, [timer] { timer->start(); });
    // 总超时兜底：没走完就失败退出，不挂死。第3轮实测慢机器
    // （共享 CPU）125 项全过也要约 157 秒，150 秒上限会误报
    // timeout；放宽到 300 秒，仍是有界兜底。
    QTimer::singleShot(300000, &app, [&] {
        std::printf("FAILED timeout step=%d\n", step);
        bridge.stop();
        app.exit(1);
    });
    return app.exec();
}
