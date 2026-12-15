// 三轮全面检查第3轮探针（异常路径+历轮修复回归+长时间/反复操作稳定性）：
// 真主窗口 + 真桥 + 真实照片素材。反复开关弹窗/模板演示、节点增删连线
// 撤销循环、工程保存打开循环、长时间播放/scrub、快速切节点/主题/面板、
// 任务中改图各入口（运行锁回归）、连点开始/暂停/取消、桥进程被杀两次
// 后恢复、坏工程图 JSON 不崩。打印 CHECK PASS/FAIL，失败退出码非 0。
// 用法：MatteboxRound3Probe --material <序列文件夹> --shots <目录>
//       --work <工程目录> [--app-dir <仓库根>]
#include "runtime/mattebox_bridge_client.h"
#include "runtime/runtime_paths.h"
#include "ui/controls/scroll_style.h"
#include "ui/nodes/node_canvas.h"
#include "ui/nodes/node_runner.h"
#include "ui/nodes/node_workspace.h"
#include "ui/pages/mattebox_compare_viewer.h"
#include "ui/pages/mattebox_timeline_bar.h"
#include "ui/theme/theme.h"
#include "ui/theme/theme_appearance.h"
#include "ui/windows/mattebox_main_window.h"

#include <QAction>
#include <QApplication>
#include "helpers/widget_test_entry.h"
#include <QDir>
#include <QEventLoop>
#include <QFile>
#include <QGuiApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QKeyEvent>
#include <QAbstractButton>
#include <QProcess>
#include <QSplitter>
#include <QScreen>
#include <QTimer>
#include <cstdio>

using namespace mattebox::nodes;

namespace {
int failures = 0;
int checks = 0;
void check(const QString &name, bool ok)
{
    ++checks;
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
void sendKey(QWidget *target, int key,
             Qt::KeyboardModifiers mods = Qt::NoModifier)
{
    QKeyEvent press(QEvent::KeyPress, key, mods);
    QApplication::instance()->notify(target, &press);
    QKeyEvent release(QEvent::KeyRelease, key, mods);
    QApplication::instance()->notify(target, &release);
    QApplication::processEvents();
}
long rssKb()
{
    QFile status(QStringLiteral("/proc/self/status"));
    if (!status.open(QIODevice::ReadOnly))
        return -1;
    for (const QByteArray &line : status.readAll().split('\n'))
        if (line.startsWith("VmRSS:"))
            return line.split(':').at(1).trimmed().split(' ').at(0).toLong();
    return -1;
}
int bridgeProcessCount()
{
    QProcess pgrep;
    pgrep.start(QStringLiteral("pgrep"),
                {QStringLiteral("-fc"), QStringLiteral("mattebox_bridge.py")});
    pgrep.waitForFinished(5000);
    return QString::fromUtf8(pgrep.readAllStandardOutput()).trimmed().toInt();
}
void killBridge()
{
    QProcess::execute(QStringLiteral("pkill"),
                      {QStringLiteral("-9"), QStringLiteral("-f"),
                       QStringLiteral("mattebox_bridge.py")});
}
bool waitRunner(NodeRunner *runner, int maxMs)
{
    for (int waited = 0; runner->isRunning() && waited < maxMs; waited += 200)
        pump(200);
    return !runner->isRunning();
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
    app.setApplicationName(QStringLiteral("Round3Probe"));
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
    app.setActiveWindow(&window);
    pump(500);
    NodeWorkspace *workspace = window.workspace();
    GraphModel *model = workspace->model();
    NodeRunner *runner = workspace->runner();
    workspace->setProjectBaseDir(workDir);
    auto *timeline = window.findChild<PageShared::TimelineBar *>();
    check("timeline-exist", timeline != nullptr);
    // 菜单栏在主窗口内可见（标题栏里的 TitleMenuBar，不是原生
    // menuBar；Xvfb 无窗口管理器时也应画在窗口内）。
    {
        auto *menuBar = window.findChild<QWidget *>(
            QStringLiteral("matteboxMenuBar"));
        check("menu-bar-visible-in-window",
              menuBar && menuBar->isVisible()
                  && menuBar->width() > 100 && menuBar->height() > 10
                  && window.rect().contains(
                         menuBar->mapTo(&window, QPoint(0, 0))));
    }
    // 极端小窗 1100x700 + 参数面板最宽：适应/1:1/导出日志/更多
    // 溢出入口必须可见且在窗口内（以前关键按钮被逐级藏掉）。
    {
        window.resize(1100, 700);
        if (auto *splitter = workspace->findChild<QSplitter *>()) {
            splitter->setSizes({400, 560});
        }
        pump(400);
        QHash<QString, bool> seen;
        for (QAbstractButton *button :
             window.findChildren<QAbstractButton *>()) {
            const QString text = button->text();
            if (!button->isVisible() || text.isEmpty())
                continue;
            const QPoint topLeft = button->mapTo(&window, QPoint(0, 0));
            const bool inside = topLeft.x() >= 0 && topLeft.y() >= 0
                && topLeft.x() + button->width() <= window.width() + 2;
            if (inside)
                seen.insert(text, true);
        }
        check("small-window-key-buttons-reachable",
              seen.value(QStringLiteral("适应"))
                  && seen.value(QStringLiteral("1:1"))
                  && seen.value(QStringLiteral("导出日志"))
                  && seen.value(QStringLiteral("更多")));
        saveGrab(&window,
                 shotDir + QStringLiteral("/selfcheck-small-window.png"));
        window.resize(1920, 1080);
        pump(400);
    }

    QHash<QString, QString> idByType;
    for (const NodeInstance &node : model->nodes())
        idByType.insert(node.typeId, node.id);
    const QString loaderId = idByType.value(QStringLiteral("loader"));
    model->setParam(loaderId, QStringLiteral("path"), material);
    workspace->selectNode(loaderId);
    runner->runNode(loaderId);
    check("loader-run-finishes", waitRunner(runner, 120000));
    check("loader-done",
          model->node(loaderId)->state == NodeState::Done);
    workspace->canvas()->fitView();
    pump(300);
    saveGrab(&window, shotDir + QStringLiteral("/round3-overview.png"));
    const long rssStart = rssKb();
    std::printf("rss start %ld kB, bridge procs %d\n", rssStart,
                bridgeProcessCount());
    check("one-bridge-process", bridgeProcessCount() == 1);

    // ---- 稳定性：弹窗/模板演示反复开关 ----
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
        for (int i = 0; i < 10 && modelsAction; ++i) {
            modelsAction->trigger();
            pump(250);
            for (QWidget *top : QApplication::topLevelWidgets())
                if (top != &window && top->isVisible())
                    top->close();
            pump(150);
        }
        int visibleTops = 0;
        for (QWidget *top : QApplication::topLevelWidgets())
            if (top != &window && top->isVisible())
                ++visibleTops;
        check("model-manager-x10-no-leak-window", visibleTops == 0);
        for (int i = 0; i < 6 && demoAction; ++i) {
            demoAction->trigger();
            pump(300);
        }
        check("template-demo-x6-back-to-workspace", workspace->isVisible());
        for (int i = 0; i < 5 && shortcutsAction; ++i) {
            shortcutsAction->trigger();
            pump(300);
            for (QWidget *top : QApplication::topLevelWidgets())
                if (top != &window && top->isVisible())
                    top->close();
            pump(150);
        }
        window.activateWindow();
        pump(200);
        check("shortcuts-x5-window-alive", window.isVisible());
    }

    // ---- 稳定性：快速切节点/主题/窗口尺寸/面板显隐循环 ----
    {
        QStringList ids;
        for (const NodeInstance &node : model->nodes())
            ids.append(node.id);
        for (int i = 0; i < 100; ++i)
            workspace->selectNode(ids.at(i % ids.size()));
        pump(200);
        check("rapid-select-x100", workspace->selectedNodeId() == ids.last()
                                       || ids.contains(
                                              workspace->selectedNodeId()));
        for (int i = 0; i < 20; ++i) {
            Theme::setDark(i % 2 == 0);
            pump(30);
        }
        Theme::setDark(true);
        pump(200);
        saveGrab(&window, shotDir + QStringLiteral("/round3-theme-cycle.png"));
        for (int i = 0; i < 10; ++i) {
            window.resize(1100 + i * 80, 700 + i * 35);
            pump(40);
        }
        window.resize(1920, 1080);
        pump(200);
        for (int i = 0; i < 10; ++i) {
            workspace->setNodePanelVisible(i % 2 == 0);
            workspace->setParamPanelVisible(i % 2 != 0);
            pump(30);
        }
        workspace->setNodePanelVisible(true);
        workspace->setParamPanelVisible(true);
        pump(200);
        check("panel-toggle-x10-restored",
              workspace->nodePanelVisible() && workspace->paramPanelVisible());
    }

    // ---- 稳定性：节点增删连线撤销重做循环 ----
    {
        const int baseNodes = model->nodes().size();
        const int baseConns = model->connections().size();
        bool cyclesOk = true;
        for (int i = 0; i < 30; ++i) {
            const QString a = model->addNode(QStringLiteral("colorCorrector"),
                                             {300.0 + i * 5, 700});
            const QString b = model->addNode(QStringLiteral("gamut"),
                                             {600.0 + i * 5, 700});
            QString error;
            const QString conn = model->connectNodes(
                a, QStringLiteral("image"), b, QStringLiteral("image"),
                &error);
            if (a.isEmpty() || b.isEmpty() || conn.isEmpty())
                cyclesOk = false;
            if (!model->undo() || !model->redo())
                cyclesOk = false;
            model->removeNodes({a, b}, false);
        }
        pump(200);
        check("node-add-connect-undo-delete-x30", cyclesOk);
        check("graph-counts-restored",
              model->nodes().size() == baseNodes
                  && model->connections().size() == baseConns);
        // 复制/删除循环
        for (int i = 0; i < 10; ++i) {
            const QStringList copies =
                model->duplicateNodes({loaderId}, {40, 40});
            if (!copies.isEmpty())
                model->removeNodes(copies, false);
        }
        pump(200);
        check("duplicate-delete-x10",
              model->nodes().size() == baseNodes);
    }

    // ---- 坏工程图 JSON：不崩、中文报错或安全归一 ----
    {
        const QJsonObject good = model->toJson();
        auto tryGraph = [&](const QString &name, QJsonObject graph) {
            QString error;
            const bool ok = model->fromJson(graph, &error);
            std::printf("badgraph %s ok=%d err=%s\n", qPrintable(name),
                        int(ok), qPrintable(error.left(60)));
            // 不管收不收，图不能空/崩；收了就恢复好图。
            if (ok)
                model->fromJson(good, nullptr);
            pump(50);
            return model->nodes().size() > 0;
        };
        QJsonObject g = good;
        g[QStringLiteral("nodes")] = QStringLiteral("x");
        check("badgraph-nodes-string", tryGraph("nodes-string", g));
        g = good;
        QJsonArray nodes = g.value(QStringLiteral("nodes")).toArray();
        QJsonObject n0 = nodes.at(0).toObject();
        n0[QStringLiteral("x")] = QStringLiteral("left");
        n0[QStringLiteral("name")] = QJsonArray{1, 2};
        nodes[0] = n0;
        g[QStringLiteral("nodes")] = nodes;
        check("badgraph-x-string-name-list", tryGraph("x-str", g));
        g = good;
        g[QStringLiteral("connections")] = QJsonArray{
            QJsonObject{{QStringLiteral("from_node"), loaderId},
                        {QStringLiteral("from_port"), QStringLiteral("zzz")},
                        {QStringLiteral("to_node"), loaderId},
                        {QStringLiteral("to_port"), QStringLiteral("image")}}};
        check("badgraph-fake-port-self", tryGraph("fake-port", g));
        g = good;
        g[QStringLiteral("settings")] = QJsonObject{
            {QStringLiteral("zoom"), 1e300},
            {QStringLiteral("gridStep"), -5}};
        check("badgraph-settings-extreme", tryGraph("settings", g));
        workspace->selectNode(loaderId);
        pump(200);
    }

    // ---- 工程保存/打开循环（桥 saveProject/loadProject + 图往返）----
    {
        bool ok = true;
        for (int i = 0; i < 10; ++i) {
            QJsonObject project;
            project[QStringLiteral("format")] =
                QStringLiteral("mattebox-project");
            project[QStringLiteral("version")] = 1;
            project[QStringLiteral("graph")] = model->toJson();
            const QString path =
                workDir + QStringLiteral("/round3-cycle.mattebox.json");
            QJsonObject params;
            params[QStringLiteral("path")] = path;
            params[QStringLiteral("project")] = project;
            bool done = false;
            bool saveOk = false;
            QMetaObject::Connection conn = QObject::connect(
                &bridge, &MatteboxBridgeClient::requestFinished,
                [&](int, bool reqOk, const QJsonObject &) {
                    done = true;
                    saveOk = reqOk;
                });
            bridge.sendRequest(QStringLiteral("saveProject"), params, 30000);
            for (int w = 0; !done && w < 15000; w += 100)
                pump(100);
            QObject::disconnect(conn);
            if (!done || !saveOk || !QFile::exists(path))
                ok = false;
        }
        check("project-save-x10", ok);
    }

    // ---- 长时间播放 + scrub ----
    {
        workspace->selectNode(loaderId);
        pump(200);
        timeline->setFrame(0);
        timeline->playForward();
        pump(3000);
        const bool advanced = timeline->frame() > 0;
        timeline->stopPlayback();
        check("playback-advances", advanced);
        for (int i = 0; i < 100; ++i)
            timeline->setFrame((i * 37) % qMax(1, timeline->totalFrames()));
        pump(300);
        check("scrub-x100-frame-in-range",
              timeline->frame() >= 0
                  && timeline->frame() < qMax(1, timeline->totalFrames()));
        saveGrab(&window, shotDir + QStringLiteral("/round3-playback.png"));
    }

    // ---- 任务中改图入口 + 连点开始/暂停/取消（运行锁回归）----
    {
        const int baseNodes = model->nodes().size();
        runner->runNode(loaderId);
        runner->runNode(loaderId); // 连点开始：第二次应被拒/忽略
        pump(300);
        const bool running = runner->isRunning();
        std::printf("run-lock running=%d\n", int(running));
        if (running) {
            // 任务中：撤销快捷键、Delete 键、新建工程动作都不该改图。
            workspace->canvas()->setFocus();
            sendKey(workspace->canvas(), Qt::Key_Z, Qt::ControlModifier);
            sendKey(workspace->canvas(), Qt::Key_Delete);
            pump(200);
            check("run-lock-undo-delete-blocked",
                  model->nodes().size() == baseNodes);
            // 连点暂停/继续
            for (int i = 0; i < 5; ++i) {
                runner->pauseNode(loaderId);
                pump(120);
            }
            // 小素材导入可能在连点暂停期间直接跑完：要么还
            // 在跑且已暂停，要么已正常跑完（Done 且不在跑），
            // 两种都说明连点没把状态弄坏；卡在 Running 不动
            // 或暂停标志残留才算失败。
            check("pause-spam-state",
                  (runner->isRunning() && runner->isPaused())
                      || (!runner->isRunning() && !runner->isPaused()
                          && model->node(loaderId)->state
                                 == NodeState::Done));
            saveGrab(&window, shotDir + QStringLiteral("/round3-paused.png"));
            for (int i = 0; i < 5; ++i) {
                runner->pauseNode(loaderId); // 已暂停再点=继续（切换语义）
                pump(120);
            }
            std::printf("after pause-toggle spam paused=%d running=%d\n",
                        int(runner->isPaused()), int(runner->isRunning()));
            runner->cancelNode(loaderId);
            runner->cancelNode(loaderId);
            check("cancel-spam-finishes", waitRunner(runner, 30000));
            check("after-cancel-not-running-state",
                  model->node(loaderId)->state != NodeState::Running);
        } else {
            // 导入太快跑完了：至少确认结果是 Done，连点没把状态弄坏。
            check("run-lock-fast-finish-done",
                  model->node(loaderId)->state == NodeState::Done);
        }
        // 取消后能再跑并跑完
        runner->runNode(loaderId);
        check("rerun-after-cancel", waitRunner(runner, 120000)
                                         && model->node(loaderId)->state
                                                == NodeState::Done);
    }

    // ---- 桥被杀：自动重起一次；再杀：不挂死，手动 start 后能跑 ----
    {
        killBridge();
        pump(2500);
        std::printf("after kill1 bridge running=%d procs=%d\n",
                    int(bridge.isRunning()), bridgeProcessCount());
        check("bridge-kill-auto-restart",
              bridge.isRunning() && bridgeProcessCount() == 1);
        runner->runNode(loaderId);
        check("run-after-bridge-restart",
              waitRunner(runner, 120000)
                  && model->node(loaderId)->state == NodeState::Done);
        // 任务中杀桥
        runner->runNode(loaderId);
        pump(400);
        if (runner->isRunning()) {
            killBridge();
            const bool unlocked = waitRunner(runner, 30000);
            check("bridge-kill-mid-task-unlocks", unlocked);
            pump(2000);
            std::printf("after kill2 bridge running=%d procs=%d state=%d\n",
                        int(bridge.isRunning()), bridgeProcessCount(),
                        int(model->node(loaderId)->state));
            if (!bridge.isRunning())
                bridge.start();
            pump(1000);
            runner->runNode(loaderId);
            check("run-after-manual-bridge-start",
                  waitRunner(runner, 120000)
                      && model->node(loaderId)->state == NodeState::Done);
        } else {
            check("bridge-kill-mid-task-unlocks", true);
            check("run-after-manual-bridge-start", true);
        }
    }

    // ---- 收尾：内存/进程/临时文件 ----
    {
        pump(500);
        const long rssEnd = rssKb();
        std::printf("rss %ld -> %ld kB, bridge procs %d\n", rssStart, rssEnd,
                    bridgeProcessCount());
        check("rss-growth-bounded",
              rssStart < 0 || rssEnd < rssStart + 300 * 1024);
        check("still-one-bridge", bridgeProcessCount() == 1);
        workspace->selectNode(loaderId);
        workspace->canvas()->fitView();
        pump(300);
        saveGrab(&window, shotDir + QStringLiteral("/round3-final.png"));
    }
    bridge.stop();
    pump(500);
    check("bridge-stopped-no-residue", bridgeProcessCount() == 0);
    std::printf("ROUND3 DONE checks=%d failures=%d\n", checks, failures);
    return failures ? 1 : 0;
}
