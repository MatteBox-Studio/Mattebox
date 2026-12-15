// 第1轮全面检查探针（界面与交互深挖）：真主窗口 + 真桥 + 真实照片素材。
// 新角度：键盘焦点流/Tab 顺序、连点快速切换、拖拽中途改尺寸/切面板、
// 右键菜单边缘翻转、tooltip、置灰控件、长中文标签、小窗口、
// 极端面板宽度+节点面板高度组合。十一节点三档宽度溢出、查看器/时间线/
// 工具栏/菜单/弹窗/数字拖拽一并真点。打印 CHECK PASS/FAIL，失败退出码非 0。
// 用法：MatteboxRound1Probe --material <序列文件夹> --shots <目录>
//       --work <工程目录> [--app-dir <仓库根>]
#include "runtime/mattebox_bridge_client.h"
#include "runtime/runtime_paths.h"
#include "ui/controls/option_select.h"
#include "ui/controls/scale_slider.h"
#include "ui/controls/scroll_style.h"
#include "ui/controls/segmented_control.h"
#include "ui/nodes/node_canvas.h"
#include "ui/nodes/node_runner.h"
#include "ui/nodes/node_workspace.h"
#include "ui/pages/mattebox_compare_viewer.h"
#include "ui/pages/mattebox_page_switch.h"
#include "ui/pages/mattebox_timeline_bar.h"
#include "ui/theme/theme.h"
#include "ui/theme/theme_appearance.h"
#include "ui/windows/mattebox_main_window.h"

#include <QAbstractButton>
#include <QAction>
#include <QApplication>
#include "helpers/widget_test_entry.h"
#include <QComboBox>
#include <QDir>
#include <QEventLoop>
#include <QGuiApplication>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QMouseEvent>
#include <QScreen>
#include <QSlider>
#include <QSpinBox>
#include <QSplitter>
#include <QTimer>
#include <QWheelEvent>
#include <cstdio>

using namespace mattebox::nodes;

namespace {
int failures = 0;
void check(const QString &name, bool ok)
{
    std::printf("CHECK %s %s\n", ok ? "PASS" : "FAIL", qPrintable(name));
    std::fflush(stdout);
    if (!ok)
        ++failures;
}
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
void pump(int ms = 60)
{
    QEventLoop loop;
    QTimer::singleShot(ms, &loop, &QEventLoop::quit);
    loop.exec();
    QApplication::processEvents();
}
// 真实按键路径：经 notify 投递，QShortcut 才会触发。
void sendKey(QWidget *target, int key,
             Qt::KeyboardModifiers mods = Qt::NoModifier,
             const QString &text = QString())
{
    QWidget *focus = QApplication::focusWidget();
    QWidget *dest = target ? target : (focus ? focus : nullptr);
    if (!dest)
        return;
    QKeyEvent press(QEvent::KeyPress, key, mods, text);
    QApplication::instance()->notify(dest, &press);
    QKeyEvent release(QEvent::KeyRelease, key, mods, text);
    QApplication::instance()->notify(dest, &release);
    QApplication::processEvents();
}
void sendMouse(QWidget *target, QEvent::Type type, const QPoint &pos,
               Qt::MouseButton button = Qt::LeftButton,
               Qt::KeyboardModifiers mods = Qt::NoModifier)
{
    const Qt::MouseButtons buttons =
        type == QEvent::MouseButtonRelease
            ? Qt::MouseButtons(Qt::NoButton)
            : Qt::MouseButtons(button);
    QMouseEvent event(type, QPointF(pos),
                      QPointF(target->mapToGlobal(pos)), button, buttons,
                      mods);
    QCoreApplication::sendEvent(target, &event);
    QApplication::processEvents();
}
void clickAt(QWidget *target, const QPoint &pos,
             Qt::MouseButton button = Qt::LeftButton,
             Qt::KeyboardModifiers mods = Qt::NoModifier)
{
    sendMouse(target, QEvent::MouseButtonPress, pos, button, mods);
    sendMouse(target, QEvent::MouseButtonRelease, pos, button, mods);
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
        std::printf("usage: --material <dir> --shots <dir> --work <dir>\n");
        return 2;
    }
    QDir().mkpath(shotDir);
    QDir().mkpath(workDir);
    app.setOrganizationName(QStringLiteral("MatteBoxDev"));
    app.setApplicationName(QStringLiteral("Round1Probe"));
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
    window.activateWindow();
    window.setFocus();
    app.setActiveWindow(&window);
    pump(400);
    std::printf("window active=%d focus=%p\n", int(window.isActiveWindow()),
                static_cast<void *>(QApplication::focusWidget()));
    NodeWorkspace *workspace = window.workspace();
    GraphModel *model = workspace->model();
    NodeRunner *runner = workspace->runner();
    workspace->setProjectBaseDir(workDir);
    auto *viewer = window.findChild<PageShared::CompareViewer *>();
    auto *timeline = window.findChild<PageShared::TimelineBar *>();
    check("viewer-timeline-exist", viewer && timeline);

    // 凑齐十一种节点并真跑导入（真实照片进查看器）。
    const QStringList types = {
        QStringLiteral("loader"), QStringLiteral("select"),
        QStringLiteral("matte"), QStringLiteral("corridorkey"),
        QStringLiteral("refine"),
        QStringLiteral("export"), QStringLiteral("colorCorrector"),
        QStringLiteral("ocioColorSpace"), QStringLiteral("gamut"),
        QStringLiteral("colorSpace"), QStringLiteral("merge")};
    QHash<QString, QString> idByType;
    for (const NodeInstance &node : model->nodes())
        idByType.insert(node.typeId, node.id);
    int extra = 0;
    for (const QString &typeId : types)
        if (!idByType.contains(typeId))
            idByType.insert(typeId, model->addNode(
                                        typeId, {200.0 + extra++ * 300, 560}));
    const QString loaderId = idByType.value(QStringLiteral("loader"));
    model->setParam(loaderId, QStringLiteral("path"), material);
    workspace->selectNode(loaderId);
    runner->runNode(loaderId);
    for (int i = 0; i < 120 && runner->isRunning(); ++i)
        pump(250);
    check("loader-done", model->node(loaderId)->state == NodeState::Done);
    workspace->canvas()->fitView();
    pump(300);
    saveGrab(&window, shotDir + QStringLiteral("/round1-overview.png"));

    // ---- 参数面板分隔条定位 ----
    QSplitter *hSplitter = nullptr;
    QSplitter *vSplitter = nullptr;
    for (QSplitter *candidate : window.findChildren<QSplitter *>()) {
        if (candidate->orientation() == Qt::Horizontal
            && candidate->count() == 2
            && candidate->widget(1)->minimumWidth() > 0)
            hSplitter = candidate;
        if (candidate->orientation() == Qt::Vertical
            && candidate->count() >= 2)
            vSplitter = candidate;
    }
    check("splitters-exist", hSplitter && vSplitter);
    if (!hSplitter)
        return 1;
    QWidget *panel = hSplitter->widget(1);
    auto setPanelWidth = [&](int w) {
        hSplitter->setSizes(
            {hSplitter->width() - w - hSplitter->handleWidth(), w});
        QApplication::processEvents();
    };
    auto overflowCount = [&]() {
        int bad = 0;
        for (QWidget *child : panel->findChildren<QWidget *>()) {
            if (!child->isVisible()
                || child->objectName().startsWith(
                       QStringLiteral("sharedSurface")))
                continue;
            const QRect r(child->mapTo(panel, QPoint(0, 0)), child->size());
            if (r.right() > panel->width() + 2 || r.left() < -2) {
                ++bad;
                std::printf("OVERFLOW %s rect=%d,%d %dx%d panel=%d\n",
                            qPrintable(child->metaObject()->className()),
                            r.x(), r.y(), r.width(), r.height(),
                            panel->width());
            }
        }
        return bad;
    };

    // ---- 十一节点 × 三档宽度：溢出检查 + 最窄逐个截图 ----
    const int minW = panel->minimumWidth();
    const int maxW = panel->maximumWidth();
    const int defaultW = Theme::dp(300);
    for (const auto &width : QList<QPair<QString, int>>{
             {QStringLiteral("min"), minW},
             {QStringLiteral("default"), defaultW},
             {QStringLiteral("max"), maxW}}) {
        setPanelWidth(width.second);
        for (const QString &typeId : types) {
            workspace->selectNode(idByType.value(typeId));
            pump(30);
            check(typeId + QStringLiteral("-") + width.first
                      + QStringLiteral("-no-overflow"),
                  overflowCount() == 0);
            if (width.first == QStringLiteral("min"))
                saveGrab(&window, shotDir + QStringLiteral("/round1-min-")
                                      + typeId + QStringLiteral(".png"));
        }
    }
    setPanelWidth(maxW);
    workspace->selectNode(idByType.value(QStringLiteral("colorCorrector")));
    pump(100);
    saveGrab(&window, shotDir + QStringLiteral("/round1-max-color.png"));
    setPanelWidth(defaultW);

    // ---- 快速连切节点 60 次：面板跟得上、参数不串 ----
    model->setParam(idByType.value(QStringLiteral("colorCorrector")),
                    QStringLiteral("master_gain"), 1.37);
    for (int i = 0; i < 60; ++i)
        workspace->selectNode(idByType.value(types.at(i % types.size())));
    pump(200);
    workspace->selectNode(idByType.value(QStringLiteral("colorCorrector")));
    pump(100);
    check("rapid-switch-param-intact",
          qAbs(model->node(idByType.value(QStringLiteral("colorCorrector")))
                   ->params.value(QStringLiteral("master_gain"))
                   .toDouble()
               - 1.37)
              < 0.001);
    check("rapid-switch-panel-matches",
          workspace->selectedNodeId()
              == idByType.value(QStringLiteral("colorCorrector")));

    // ---- 页签快速连点 + 工具栏连点 ----
    {
        SegmentedControl *tabs = nullptr;
        for (SegmentedControl *candidate :
             window.findChildren<SegmentedControl *>())
            if (candidate->isVisible()
                && candidate->mapTo(&window, QPoint(0, 0)).x() > 1200)
                tabs = candidate;
        check("color-tabs-exist", tabs != nullptr);
        if (tabs) {
            for (int round = 0; round < 3; ++round)
                for (int i = 0; i < 6; ++i)
                    if (auto *button = tabs->findChild<QAbstractButton *>(
                            QStringLiteral("segment-")
                            + QString::number(i)))
                        button->click();
            pump(600);
            saveGrab(&window,
                     shotDir + QStringLiteral("/round1-tabs-rapid.png"));
            check("tabs-rapid-no-overflow", overflowCount() == 0);
        }
    }

    // ---- 键盘焦点流：Tab 遍历参数面板 ----
    workspace->selectNode(idByType.value(QStringLiteral("refine")));
    pump(150);
    workspace->focusParamPanel();
    pump(100);
    {
        QList<QWidget *> chain;
        QWidget *first = QApplication::focusWidget();
        for (int i = 0; i < 48; ++i) {
            QWidget *focus = QApplication::focusWidget();
            if (!focus)
                break;
            if (chain.contains(focus) && i > 4)
                break;
            chain.append(focus);
            std::printf("TAB %d %s name=%s pos=%d,%d enabled=%d "
                        "visible=%d\n",
                        i, focus->metaObject()->className(),
                        qPrintable(focus->objectName()),
                        focus->mapTo(&window, QPoint(0, 0)).x(),
                        focus->mapTo(&window, QPoint(0, 0)).y(),
                        int(focus->isEnabled()), int(focus->isVisible()));
            sendKey(focus, Qt::Key_Tab);
            pump(20);
        }
        bool allUsable = !chain.isEmpty();
        for (QWidget *w : chain)
            if (!w->isVisible() || !w->isEnabled())
                allUsable = false;
        check("tab-chain-usable", allUsable);
        check("tab-chain-length", chain.size() >= 6);
        // Shift+Tab 能往回走。
        QWidget *before = QApplication::focusWidget();
        sendKey(before, Qt::Key_Backtab, Qt::ShiftModifier);
        pump(30);
        check("shift-tab-moves-back",
              QApplication::focusWidget() != before
                  && QApplication::focusWidget() != nullptr);
        Q_UNUSED(first)
    }

    // ---- 焦点控件键盘不被全局快捷键抢 ----
    // 开关：空格应切换开关，不是播放/暂停。
    workspace->selectNode(idByType.value(QStringLiteral("matte")));
    pump(150);
    {
        PageShared::Switch *sw = nullptr;
        for (const QString &typeId : types) {
            workspace->selectNode(idByType.value(typeId));
            pump(60);
            for (PageShared::Switch *candidate :
                 panel->findChildren<PageShared::Switch *>())
                if (candidate->isVisible() && candidate->isEnabled())
                    sw = candidate;
            if (sw) {
                std::printf("switch found on %s\n", qPrintable(typeId));
                break;
            }
        }
        check("switch-exists", sw != nullptr);
        if (sw) {
            const bool beforeChecked = sw->isChecked();
            const bool beforePlaying = timeline->isPlaying();
            sw->setFocus(Qt::TabFocusReason);
            pump(30);
            sendKey(sw, Qt::Key_Space, Qt::NoModifier,
                    QStringLiteral(" "));
            pump(80);
            std::printf("switch space checked %d->%d playing %d->%d\n",
                        int(beforeChecked), int(sw->isChecked()),
                        int(beforePlaying), int(timeline->isPlaying()));
            check("switch-space-toggles",
                  sw->isChecked() != beforeChecked);
            check("switch-space-not-play",
                  timeline->isPlaying() == beforePlaying);
            // 切回来恢复原状。
            sendKey(sw, Qt::Key_Space, Qt::NoModifier,
                    QStringLiteral(" "));
            pump(50);
        }
    }
    // 滑条：左右键应调滑条值，不是逐帧。
    workspace->selectNode(loaderId);
    pump(150);
    {
        timeline->setFrame(3);
        QSlider *slider = nullptr;
        for (QSlider *candidate : panel->findChildren<QSlider *>())
            if (candidate->isVisible() && candidate->isEnabled()) {
                slider = candidate;
                break;
            }
        if (!slider)
            for (ScaleSlider *candidate :
                 panel->findChildren<ScaleSlider *>())
                if (candidate->isVisible() && candidate->isEnabled()) {
                    slider = candidate;
                    break;
                }
        check("slider-exists", slider != nullptr);
        if (slider) {
            const int beforeValue = slider->value();
            const int beforeFrame = timeline->frame();
            slider->setFocus(Qt::TabFocusReason);
            pump(30);
            sendKey(slider, Qt::Key_Right);
            pump(80);
            std::printf("slider right value %d->%d frame %d->%d\n",
                        beforeValue, slider->value(), beforeFrame,
                        timeline->frame());
            check("slider-arrow-adjusts", slider->value() != beforeValue);
            check("slider-arrow-not-frame",
                  timeline->frame() == beforeFrame);
            sendKey(slider, Qt::Key_Left);
            pump(50);
        }
    }
    // 下拉：空格/方向键归下拉，不播放不逐帧；字母键不切通道。
    workspace->selectNode(idByType.value(QStringLiteral("export")));
    pump(150);
    {
        QComboBox *combo = nullptr;
        for (QComboBox *candidate : panel->findChildren<QComboBox *>())
            if (candidate->isVisible() && candidate->isEnabled()
                && dynamic_cast<OptionSelect *>(candidate)) {
                combo = candidate;
                break;
            }
        check("combo-exists", combo != nullptr);
        if (combo && viewer) {
            const int beforeChannel = viewer->channel();
            const bool beforePlaying = timeline->isPlaying();
            combo->setFocus(Qt::TabFocusReason);
            pump(30);
            sendKey(combo, Qt::Key_R, Qt::NoModifier,
                    QStringLiteral("r"));
            pump(80);
            check("combo-letter-not-channel",
                  viewer->channel() == beforeChannel);
            check("combo-letter-not-play",
                  timeline->isPlaying() == beforePlaying);
        }
    }
    // 数字框：左右键移光标不逐帧，空格不播放。
    {
        workspace->selectNode(idByType.value(QStringLiteral("merge")));
        pump(150);
        QSpinBox *spin = nullptr;
        for (QSpinBox *candidate : panel->findChildren<QSpinBox *>())
            if (candidate->isVisible() && candidate->isEnabled()) {
                spin = candidate;
                break;
            }
        check("spin-exists", spin != nullptr);
        if (spin) {
            timeline->setFrame(3);
            pump(60);
            const int frameBefore = timeline->frame();
            spin->setFocus(Qt::TabFocusReason);
            pump(30);
            QWidget *focus = QApplication::focusWidget();
            sendKey(focus, Qt::Key_Right);
            pump(60);
            check("spin-arrow-not-frame", timeline->frame() == frameBefore);
        }
    }

    // ---- 查看器 A/B/擦除/通道/缩放 + F4 全屏 + Esc ----
    workspace->selectNode(loaderId);
    pump(150);
    workspace->canvas()->setFocus();
    sendKey(workspace->canvas(), Qt::Key_2, Qt::NoModifier,
            QStringLiteral("2"));
    pump(80);
    check("viewer-key-b", viewer && viewer->viewMode() == 3);
    sendKey(workspace->canvas(), Qt::Key_1, Qt::NoModifier,
            QStringLiteral("1"));
    pump(80);
    check("viewer-key-a", viewer && viewer->viewMode() == 0);
    sendKey(workspace->canvas(), Qt::Key_Slash, Qt::NoModifier,
            QStringLiteral("/"));
    pump(80);
    const int wipeMode = viewer ? viewer->mode() : -1;
    sendKey(workspace->canvas(), Qt::Key_Slash, Qt::NoModifier,
            QStringLiteral("/"));
    pump(80);
    check("viewer-wipe-toggle", viewer && viewer->mode() != wipeMode);
    sendKey(workspace->canvas(), Qt::Key_R, Qt::NoModifier,
            QStringLiteral("r"));
    pump(60);
    check("viewer-channel-r", viewer && viewer->channel() == 1);
    sendKey(workspace->canvas(), Qt::Key_C, Qt::NoModifier,
            QStringLiteral("c"));
    pump(60);
    check("viewer-channel-c", viewer && viewer->channel() == 0);
    sendKey(workspace->canvas(), Qt::Key_Equal, Qt::NoModifier,
            QStringLiteral("="));
    pump(60);
    saveGrab(&window, shotDir + QStringLiteral("/round1-viewer-zoom.png"));
    sendKey(&window, Qt::Key_F4);
    pump(250);
    check("f4-fullscreen", workspace->isFullscreen());
    saveGrab(&window,
             shotDir + QStringLiteral("/round1-fullscreen.png"));
    sendKey(QApplication::focusWidget(), Qt::Key_Escape);
    pump(250);
    std::printf("esc in fullscreen -> fullscreen=%d\n",
                int(workspace->isFullscreen()));
    check("esc-exits-fullscreen", !workspace->isFullscreen());
    if (workspace->isFullscreen()) {
        sendKey(&window, Qt::Key_F4);
        pump(200);
    }

    // ---- 节点图操作：框选/复制粘贴/撤销重做/删除/插入/对齐/折点 ----
    {
        NodeCanvas *canvas = workspace->canvas();
        canvas->fitView();
        pump(150);
        const int nodeCount = model->nodes().size();
        canvas->setSelectedNodes({loaderId});
        canvas->setFocus();
        sendKey(canvas, Qt::Key_C, Qt::ControlModifier);
        sendKey(canvas, Qt::Key_V, Qt::ControlModifier);
        pump(150);
        check("canvas-copy-paste", model->nodes().size() == nodeCount + 1);
        sendKey(canvas, Qt::Key_Z, Qt::ControlModifier);
        pump(100);
        check("canvas-undo", model->nodes().size() == nodeCount);
        sendKey(canvas, Qt::Key_Y, Qt::ControlModifier);
        pump(100);
        check("canvas-redo", model->nodes().size() == nodeCount + 1);
        sendKey(canvas, Qt::Key_Z, Qt::ControlModifier);
        pump(100);
        // 全选 + 对齐网格不崩、位置落网格。
        sendKey(canvas, Qt::Key_A, Qt::ControlModifier);
        pump(80);
        check("canvas-select-all",
              canvas->selectedNodes().size() == model->nodes().size());
        canvas->lineUpToGrid();
        pump(100);
        saveGrab(&window,
                 shotDir + QStringLiteral("/round1-canvas-ops.png"));
        sendKey(canvas, Qt::Key_Escape);
        pump(60);
        check("canvas-esc-clears-selection",
              canvas->selectedNodes().isEmpty());
    }

    // ---- 长中文节点名：画布截断不溢出、tooltip 全名 ----
    {
        const QString longName = QStringLiteral(
            "这是一个非常非常长的中文节点名字用来测试画布和参数面板"
            "在最窄宽度下会不会裁切重叠或者撑爆布局1234567890");
        const QString selectId = idByType.value(QStringLiteral("select"));
        const QString oldName = model->node(selectId)->name;
        check("rename-long", model->renameNode(selectId, longName));
        workspace->selectNode(selectId);
        setPanelWidth(minW);
        workspace->canvas()->fitView();
        pump(200);
        saveGrab(&window,
                 shotDir + QStringLiteral("/round1-long-name.png"));
        check("long-name-no-overflow", overflowCount() == 0);
        model->renameNode(selectId, oldName);
        setPanelWidth(defaultW);
    }

    // ---- 右键菜单边缘翻转：画布右下角 + 左上角 ----
    for (const QPoint &pos :
         {QPoint(workspace->canvas()->width() - 6,
                 workspace->canvas()->height() - 6),
          QPoint(6, 6)}) {
        NodeCanvas *canvas = workspace->canvas();
        bool menuInside = false;
        bool menuSeen = false;
        QTimer::singleShot(700, &app, [&] {
            if (QWidget *popup = QApplication::activePopupWidget()) {
                menuSeen = true;
                const QRect screen =
                    QGuiApplication::primaryScreen()->geometry();
                menuInside = screen.adjusted(-40, -40, 40, 40)
                                 .contains(popup->geometry()); // 含阴影边距
                std::printf("menu rect %d,%d %dx%d screen %dx%d\n",
                            popup->x(), popup->y(), popup->width(),
                            popup->height(), screen.width(),
                            screen.height());
                if (QScreen *scr = QGuiApplication::primaryScreen()) {
                    const QPixmap pix = scr->grabWindow(0);
                    pix.save(shotDir
                             + (pos.x() > 100
                                    ? QStringLiteral(
                                          "/round1-menu-bottomright.png")
                                    : QStringLiteral(
                                          "/round1-menu-topleft.png")));
                }
                QKeyEvent esc(QEvent::KeyPress, Qt::Key_Escape,
                              Qt::NoModifier);
                QCoreApplication::sendEvent(popup, &esc);
            }
        });
        clickAt(canvas, pos, Qt::RightButton);
        pump(200);
        check(pos.x() > 100 ? QStringLiteral("menu-bottomright-inside")
                            : QStringLiteral("menu-topleft-inside"),
              menuSeen && menuInside);
    }

    // ---- 拖拽中途改尺寸/切面板：节点拖动 + 数字拖拽 ----
    {
        NodeCanvas *canvas = workspace->canvas();
        canvas->fitView();
        pump(150);
        const NodeInstance *loader = model->node(loaderId);
        const QPointF startScene = loader->position;
        const QPoint nodePos =
            canvas->sceneToWidget(startScene + QPointF(60, 20)).toPoint();
        sendMouse(canvas, QEvent::MouseButtonPress, nodePos);
        sendMouse(canvas, QEvent::MouseMove, nodePos + QPoint(80, 30),
                  Qt::LeftButton);
        // 拖动中途改窗口尺寸再继续拖、松手。
        window.resize(1600, 900);
        pump(120);
        sendMouse(canvas, QEvent::MouseMove, nodePos + QPoint(120, 50),
                  Qt::LeftButton);
        sendMouse(canvas, QEvent::MouseButtonRelease,
                  nodePos + QPoint(120, 50));
        pump(150);
        std::printf("node drag pos %.0f,%.0f -> %.0f,%.0f canvas %dx%d "
                    "zoom %.2f nodePos %d,%d\n",
                    startScene.x(), startScene.y(),
                    model->node(loaderId)->position.x(),
                    model->node(loaderId)->position.y(), canvas->width(),
                    canvas->height(), canvas->zoom(), nodePos.x(),
                    nodePos.y());
        check("node-drag-resize-midway",
              model->node(loaderId)->position != startScene);
        window.resize(1920, 1080);
        pump(200);
        // Esc 中途取消连线拖拽不留半成品线。
        const int connCount = model->connections().size();
        sendKey(canvas, Qt::Key_Escape);
        pump(60);
        check("esc-no-phantom-connection",
              model->connections().size() == connCount);
    }
    {
        // 数字拖拽中途隐藏参数面板再松手：不崩、值有确定结果。
        workspace->selectNode(loaderId);
        pump(150);
        model->setParam(loaderId, QStringLiteral("fps"), 25.0);
        workspace->selectNode(idByType.value(QStringLiteral("merge")));
        pump(60);
        workspace->selectNode(loaderId);
        pump(120);
        QLabel *fpsLabel = nullptr;
        for (QLabel *label : panel->findChildren<QLabel *>())
            if (label->isVisible()
                && label->text() == QStringLiteral("25.00"))
                fpsLabel = label;
        check("number-drag-label", fpsLabel != nullptr);
        if (fpsLabel) {
            const QPoint c(fpsLabel->width() / 2, fpsLabel->height() / 2);
            sendMouse(fpsLabel, QEvent::MouseButtonPress, c);
            sendMouse(fpsLabel, QEvent::MouseMove, c + QPoint(40, 0));
            workspace->setParamPanelVisible(false);
            pump(100);
            sendMouse(fpsLabel, QEvent::MouseButtonRelease,
                      c + QPoint(40, 0));
            workspace->setParamPanelVisible(true);
            pump(150);
            const double fps = model->node(loaderId)
                                   ->params.value(QStringLiteral("fps"))
                                   .toDouble();
            std::printf("fps after hide-mid-drag %.3f\n", fps);
            check("number-drag-hide-midway",
                  qAbs(fps - 25.20) < 0.001 || qAbs(fps - 25.0) < 0.001);
            model->setParam(loaderId, QStringLiteral("fps"), 25.0);
        }
    }

    // ---- 极端组合：小窗口 + 参数最宽 + 节点面板拉高 ----
    {
        window.resize(1100, 700);
        pump(200);
        setPanelWidth(maxW);
        if (vSplitter && vSplitter->count() >= 2) {
            QList<int> sizes = vSplitter->sizes();
            int total = 0;
            for (int s : sizes)
                total += s;
            if (sizes.size() >= 3)
                vSplitter->setSizes({total / 4, total / 2,
                                     total - total / 4 - total / 2});
        }
        pump(600);
        std::printf("extreme canvas %dx%d zoom %.2f window %dx%d\n",
                    workspace->canvas()->width(),
                    workspace->canvas()->height(),
                    workspace->canvas()->zoom(), window.width(),
                    window.height());
        saveGrab(&window,
                 shotDir + QStringLiteral("/round1-extreme-small.png"));
        check("extreme-timeline-visible",
              timeline->isVisible() && timeline->height() > 20);
        check("extreme-viewer-visible",
              viewer->isVisible() && viewer->width() > 100
                  && viewer->height() > 50);
        check("extreme-panel-no-overflow", overflowCount() == 0);
        window.resize(1920, 1080);
        setPanelWidth(defaultW);
        pump(600); // 自动适配防抖 250ms
        std::printf("canvas zoom after restore %.2f canvas %dx%d\n",
                    workspace->canvas()->zoom(),
                    workspace->canvas()->width(),
                    workspace->canvas()->height());
        check("canvas-refit-on-grow",
              workspace->canvas()->zoom() > 0.20);
        saveGrab(&window,
                 shotDir + QStringLiteral("/round1-restored.png"));
    }

    // ---- 深浅主题 ----
    Theme::setDark(false);
    workspace->selectNode(idByType.value(QStringLiteral("refine")));
    setPanelWidth(minW);
    pump(300);
    saveGrab(&window, shotDir + QStringLiteral("/round1-light-min.png"));
    check("light-min-no-overflow", overflowCount() == 0);
    Theme::setDark(true);
    setPanelWidth(defaultW);
    pump(200);

    // ---- 置灰控件：有 tooltip、Tab 跳过 ----
    {
        int disabledWithTip = 0;
        int disabledTotal = 0;
        for (QWidget *child : window.findChildren<QWidget *>()) {
            if (child->isVisible() && !child->isEnabled()
                && (child->focusPolicy() & Qt::TabFocus)) {
                ++disabledTotal;
                if (!child->toolTip().isEmpty())
                    ++disabledWithTip;
            }
        }
        std::printf("disabled focusable %d with tooltip %d\n",
                    disabledTotal, disabledWithTip);
        check("disabled-have-tooltip",
              disabledTotal == 0 || disabledWithTip > 0);
    }

    // ---- 弹窗：模型管理/快捷键设置/模板演示快速开关 ----
    {
        QAction *modelsAction = nullptr;
        QAction *demoAction = nullptr;
        QAction *shortcutsAction = nullptr;
        for (QAction *action : window.findChildren<QAction *>()) {
            if (action->text() == QStringLiteral("打开模型管理"))
                modelsAction = action;
            if (action->text() == QStringLiteral("模板演示"))
                demoAction = action;
            if (action->text().contains(QStringLiteral("快捷键")))
                shortcutsAction = action;
        }
        check("dialog-actions-exist",
              modelsAction && demoAction && shortcutsAction);
        if (modelsAction) {
            for (int i = 0; i < 3; ++i) {
                modelsAction->trigger();
                pump(400);
            }
            if (QScreen *scr = QGuiApplication::primaryScreen())
                scr->grabWindow(0).save(
                    shotDir
                    + QStringLiteral("/round1-model-manager.png"));
            sendKey(&window, Qt::Key_Escape);
            pump(300);
            saveGrab(&window, shotDir
                                  + QStringLiteral(
                                        "/round1-after-model-esc.png"));
        }
        if (shortcutsAction) {
            shortcutsAction->trigger();
            pump(500);
            if (QScreen *scr = QGuiApplication::primaryScreen())
                scr->grabWindow(0).save(
                    shotDir + QStringLiteral("/round1-shortcuts.png"));
            sendKey(&window, Qt::Key_Escape);
            pump(300);
        }
        if (demoAction) {
            demoAction->trigger();
            pump(500);
            saveGrab(&window, shotDir
                                  + QStringLiteral(
                                        "/round1-template-demo.png"));
            demoAction->trigger();
            pump(400);
            check("template-demo-back", workspace->isVisible());
        }
    }

    // 关掉子窗口（模型管理/快捷键），免得叠在后面截图上。
    for (QWidget *top : QApplication::topLevelWidgets())
        if (top != &window && top->isVisible())
            top->close();
    pump(400);
    window.activateWindow();
    pump(200);

    // ---- 时间线：逐帧/跳10/入出点打字/播放暂停 ----
    {
        workspace->selectNode(loaderId);
        window.activateWindow();
        app.setActiveWindow(&window);
        pump(200);
        timeline->setFrame(0);
        std::printf("timeline total=%d frame=%d active=%d\n",
                    timeline->totalFrames(), timeline->frame(),
                    int(window.isActiveWindow()));
        workspace->canvas()->setFocus();
        sendKey(workspace->canvas(), Qt::Key_Right);
        pump(60);
        check("timeline-next-frame", timeline->frame() == 1);
        sendKey(workspace->canvas(), Qt::Key_Left);
        pump(60);
        check("timeline-prev-frame", timeline->frame() == 0);
        sendKey(workspace->canvas(), Qt::Key_Space, Qt::NoModifier,
                QStringLiteral(" "));
        pump(120);
        const bool playing = timeline->isPlaying();
        sendKey(workspace->canvas(), Qt::Key_Space, Qt::NoModifier,
                QStringLiteral(" "));
        pump(120);
        check("timeline-space-play-pause",
              playing && !timeline->isPlaying());
        saveGrab(&window,
                 shotDir + QStringLiteral("/round1-timeline.png"));
    }

    // ---- tooltip：悬停节点出提示（截图核对）----
    {
        NodeCanvas *canvas = workspace->canvas();
        canvas->fitView();
        pump(150);
        const QPoint nodePos =
            canvas->sceneToWidget(
                      model->node(loaderId)->position + QPointF(60, 20))
                .toPoint();
        QHelpEvent help(QEvent::ToolTip, nodePos,
                        canvas->mapToGlobal(nodePos));
        QCoreApplication::sendEvent(canvas, &help);
        pump(400);
        if (QScreen *scr = QGuiApplication::primaryScreen())
            scr->grabWindow(0).save(
                shotDir + QStringLiteral("/round1-tooltip.png"));
        sendKey(canvas, Qt::Key_Escape);
        pump(100);
    }

    // ---- 框选 / 折点 / 擦除拖动 / 查看器滚轮 / 数字编辑 Tab ----
    {
        NodeCanvas *canvas = workspace->canvas();
        canvas->fitView();
        pump(200);
        // 框选：空白处拖框圈住多个节点。
        const QPoint boxStart(60, 60);
        sendMouse(canvas, QEvent::MouseButtonPress, boxStart);
        sendMouse(canvas, QEvent::MouseMove,
                  QPoint(canvas->width() - 80, canvas->height() - 40));
        sendMouse(canvas, QEvent::MouseButtonRelease,
                  QPoint(canvas->width() - 80, canvas->height() - 40));
        pump(150);
        std::printf("box select count=%d\n",
                    int(canvas->selectedNodes().size()));
        check("canvas-box-select", canvas->selectedNodes().size() >= 3);
        saveGrab(&window,
                 shotDir + QStringLiteral("/round1-box-select.png"));
        sendKey(canvas, Qt::Key_Escape);
        // 折点增删：给一条线加折点再撤销。
        if (!model->connections().isEmpty()) {
            const QString connId = model->connections().first().id;
            const int before = int(model->connections()
                                       .first()
                                       .waypoints.size());
            model->addWaypoint(connId, 0, {500, 500});
            pump(80);
            check("waypoint-add",
                  int(model->connections().first().waypoints.size())
                      == before + 1);
            model->undo();
            pump(80);
            check("waypoint-undo",
                  int(model->connections().first().waypoints.size())
                      == before);
        }
        // 查看器擦除拖动 + 滚轮缩放。
        workspace->selectNode(loaderId);
        pump(150);
        if (viewer) {
            viewer->setMode(PageShared::CompareViewer::WipeErase);
            const QPoint centre(viewer->width() / 2,
                                viewer->height() / 2);
            clickAt(viewer, centre);
            sendMouse(viewer, QEvent::MouseButtonPress, centre);
            sendMouse(viewer, QEvent::MouseMove,
                      centre + QPoint(160, 0));
            sendMouse(viewer, QEvent::MouseButtonRelease,
                      centre + QPoint(160, 0));
            pump(120);
            saveGrab(&window,
                     shotDir + QStringLiteral("/round1-wipe-drag.png"));
            const int zoomBefore = viewer->effectiveZoomPercent();
            QWheelEvent wheel(QPointF(centre),
                              QPointF(viewer->mapToGlobal(centre)),
                              QPoint(0, 0), QPoint(0, 240),
                              Qt::NoButton, Qt::NoModifier,
                              Qt::NoScrollPhase, false);
            QWidget *wheelTarget = viewer->childAt(centre);
            QCoreApplication::sendEvent(
                wheelTarget ? wheelTarget : viewer, &wheel);
            pump(120);
            std::printf("viewer wheel zoom %d->%d\n", zoomBefore,
                        viewer->effectiveZoomPercent());
            check("viewer-wheel-zoom",
                  viewer->effectiveZoomPercent() != zoomBefore);
            viewer->setZoomPercent(0);
            viewer->setMode(PageShared::CompareViewer::Single);
        }
        // 数字编辑中按 Tab：提交并把焦点移走，不留孤儿编辑框。
        model->setParam(loaderId, QStringLiteral("fps"), 25.0);
        workspace->selectNode(loaderId);
        pump(120);
        QLabel *fpsLabel = nullptr;
        for (QLabel *label : panel->findChildren<QLabel *>())
            if (label->isVisible()
                && label->text() == QStringLiteral("25.00"))
                fpsLabel = label;
        if (fpsLabel) {
            const QPoint c(fpsLabel->width() / 2, fpsLabel->height() / 2);
            clickAt(fpsLabel, c);
            pump(100);
            QLineEdit *editor = nullptr;
            for (QLineEdit *edit : panel->findChildren<QLineEdit *>())
                if (edit->isVisible()
                    && edit->text() == QStringLiteral("25.00"))
                    editor = edit;
            check("number-editor-opens", editor != nullptr);
            if (editor) {
                editor->setText(QStringLiteral("30"));
                sendKey(editor, Qt::Key_Tab);
                pump(150);
                const double fps = model->node(loaderId)
                                       ->params.value(
                                           QStringLiteral("fps"))
                                       .toDouble();
                std::printf("fps after editor Tab %.2f focus=%s\n", fps,
                            QApplication::focusWidget()
                                ? QApplication::focusWidget()
                                      ->metaObject()
                                      ->className()
                                : "null");
                check("number-editor-tab-commits",
                      qAbs(fps - 30.0) < 0.001);
                model->setParam(loaderId, QStringLiteral("fps"), 25.0);
            }
        }
    }

    // ---- 未保存确认框：新建工程触发，Esc/取消保留，防叠开 ----
    {
        QAction *newAction = nullptr;
        for (QAction *action : window.findChildren<QAction *>())
            if (action->text().contains(QStringLiteral("新建")))
                newAction = action;
        check("new-project-action", newAction != nullptr);
        if (newAction && window.isProjectModified()) {
            const int nodesBefore = model->nodes().size();
            newAction->trigger();
            newAction->trigger(); // 连点防叠开
            pump(500);
            if (QScreen *scr = QGuiApplication::primaryScreen())
                scr->grabWindow(0).save(
                    shotDir + QStringLiteral("/round1-confirm.png"));
            sendKey(&window, Qt::Key_Escape);
            pump(400);
            check("confirm-esc-keeps-project",
                  model->nodes().size() == nodesBefore);
            saveGrab(&window, shotDir
                                  + QStringLiteral(
                                        "/round1-after-confirm.png"));
        }
    }

    workspace->selectNode(loaderId);
    workspace->canvas()->fitView();
    pump(200);
    saveGrab(&window, shotDir + QStringLiteral("/round1-final.png"));
    std::printf("ROUND1 DONE failures=%d\n", failures);
    return failures ? 1 : 0;
}
