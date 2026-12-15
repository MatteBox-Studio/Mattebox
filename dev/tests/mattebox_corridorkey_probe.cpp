// CorridorKey 节点探针：真桥 + 真主窗口截图验证（不进产品）。
// 导入(真跑) -> 粗选(人工 mask 输出) -> CorridorKey(缺权重诚实
// 报错) -> 导出连线；再开模型管理截抠像卡。用法同 NodeMainDemo。
#include "runtime/mattebox_bridge_client.h"
#include "runtime/runtime_paths.h"
#include "ui/controls/scroll_style.h"
#include "ui/nodes/node_canvas.h"
#include "ui/nodes/node_runner.h"
#include "ui/nodes/node_workspace.h"
#include "ui/theme/theme.h"
#include "ui/theme/theme_appearance.h"
#include "ui/windows/mattebox_main_window.h"

#include <QAction>
#include <QApplication>
#include "helpers/widget_test_entry.h"
#include <QDir>
#include <QGuiApplication>
#include <QImage>
#include <QJsonArray>
#include <QJsonObject>
#include <QScreen>
#include <QThread>
#include <cstdio>

using namespace mattebox::nodes;

namespace {
QString argValue(const QStringList &args, const QString &name)
{
    const int i = args.indexOf(name);
    return i >= 0 && i + 1 < args.size() ? args.at(i + 1) : QString();
}
void pump(int ms)
{
    for (int t = 0; t < ms; t += 20) {
        QApplication::processEvents();
        QThread::msleep(20);
    }
    QApplication::processEvents();
}
bool grab(QWidget *w, const QString &path)
{
    QApplication::processEvents();
    w->repaint();
    QApplication::processEvents();
    const bool ok = w->grab().save(path);
    std::printf("%s %s\n", ok ? "saved" : "FAILED", qPrintable(path));
    return ok;
}
int failures = 0;
void check(const char *name, bool ok)
{
    std::printf("CHECK %s %s\n", ok ? "PASS" : "FAIL", name);
    if (!ok)
        ++failures;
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
    QDir().mkpath(shotDir);
    QDir().mkpath(workDir);
    app.setOrganizationName(QStringLiteral("MatteBoxDev"));
    app.setApplicationName(QStringLiteral("CorridorKeyProbe"));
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
    pump(600);

    // 清掉默认图，手动搭 导入->粗选->CorridorKey->导出。
    while (!model->nodes().isEmpty())
        model->removeNodes({model->nodes().first().id}, false);
    const QString loader = model->addNode(QStringLiteral("loader"),
                                          {0, 0});
    const QString select = model->addNode(QStringLiteral("select"),
                                          {320, 0});
    const QString ck = model->addNode(QStringLiteral("corridorkey"),
                                      {640, 0});
    const QString exporter = model->addNode(QStringLiteral("export"),
                                            {960, 0});
    std::printf("node ids loader=%s select=%s ck=%s export=%s\n",
                qPrintable(loader), qPrintable(select), qPrintable(ck),
                qPrintable(exporter));
    check("nodes-added", !loader.isEmpty() && !select.isEmpty()
                             && !ck.isEmpty() && !exporter.isEmpty());
    check("wire-loader-select",
          model->connectNodes(loader, QStringLiteral("image"), select,
                              QStringLiteral("image"))
              .isEmpty() == false);
    check("wire-loader-ck",
          model->connectNodes(loader, QStringLiteral("image"), ck,
                              QStringLiteral("image"))
              .isEmpty() == false);
    check("wire-select-ck",
          model->connectNodes(select, QStringLiteral("mask"), ck,
                              QStringLiteral("mask"))
              .isEmpty() == false);
    check("wire-ck-export-fg",
          model->connectNodes(ck, QStringLiteral("fg"), exporter,
                              QStringLiteral("fg"))
              .isEmpty() == false);
    check("wire-ck-export-alpha",
          model->connectNodes(ck, QStringLiteral("alpha"), exporter,
                              QStringLiteral("alpha"))
              .isEmpty() == false);
    model->setParam(loader, QStringLiteral("path"), material);
    workspace->selectNode(loader);
    runner->runNode(loader);
    for (int i = 0; i < 240 && runner->isRunning(); ++i)
        pump(250);
    const NodeInstance *loaderNode = model->node(loader);
    check("loader-done",
          loaderNode && loaderNode->state == NodeState::Done);
    const QJsonObject imageEntry =
        loaderNode->outputs.value(QStringLiteral("image")).toObject();
    const QJsonArray imageFiles =
        imageEntry.value(QStringLiteral("files")).toArray();
    check("loader-frames", !imageFiles.isEmpty());

    // 粗选人工 mask 输出（SAM 依赖本机没装）：同尺寸白椭圆粗蒙版，
    // 只为验证 CorridorKey 接线/缺权重路径，不冒充跟踪结果。
    const QString maskDir = QDir(workDir).filePath(QStringLiteral("mask"));
    QDir().mkpath(maskDir);
    QJsonArray maskFiles;
    for (int i = 0; i < imageFiles.size(); ++i) {
        QImage frame(imageFiles.at(i).toString());
        QImage mask(frame.size(), QImage::Format_Grayscale8);
        mask.fill(0);
        for (int y = 0; y < mask.height(); ++y)
            for (int x = 0; x < mask.width(); ++x) {
                const double dx = (x - mask.width() / 2.0)
                    / (mask.width() * 0.28);
                const double dy = (y - mask.height() / 2.0)
                    / (mask.height() * 0.38);
                if (dx * dx + dy * dy < 1.0)
                    mask.setPixel(x, y, qRgb(255, 255, 255));
            }
        const QString path = QDir(maskDir).filePath(
            QStringLiteral("mask_%1.png").arg(i, 4, 10, QLatin1Char('0')));
        mask.save(path);
        maskFiles.append(path);
    }
    model->setNodeOutputs(
        select,
        QJsonObject{{QStringLiteral("mask"),
                     QJsonObject{
                         {QStringLiteral("dir"), maskDir},
                         {QStringLiteral("pattern"),
                          QStringLiteral("mask_%04d.png")},
                         {QStringLiteral("files"), maskFiles},
                         {QStringLiteral("frame_count"),
                          int(maskFiles.size())}}}});
    model->setNodeState(select, NodeState::Done);

    workspace->canvas()->fitView();
    workspace->selectNode(ck);
    pump(600);
    grab(&window, shotDir + QStringLiteral("/corridorkey-graph.png"));
    grab(&window, shotDir + QStringLiteral("/corridorkey-params.png"));

    // 缺权重真跑：必须中文诚实报错，不假成功。
    runner->runNode(ck);
    for (int i = 0; i < 240 && runner->isRunning(); ++i)
        pump(250);
    const NodeInstance *ckNode = model->node(ck);
    std::printf("ck state=%d err=%s\n", ckNode ? int(ckNode->state) : -1,
                ckNode ? qPrintable(ckNode->lastError) : "");
    check("ck-missing-model-honest-fail",
          ckNode && ckNode->state != NodeState::Done
              && ckNode->lastError.contains(QStringLiteral("模型管理")));
    pump(400);
    grab(&window,
         shotDir + QStringLiteral("/corridorkey-missing-model.png"));

    // 模型管理：抠像卡含 CorridorKey 绿/蓝两行。
    QAction *modelsAction = nullptr;
    for (QAction *action : window.findChildren<QAction *>())
        if (action->text() == QStringLiteral("打开模型管理"))
            modelsAction = action;
    check("model-manager-action", modelsAction != nullptr);
    if (modelsAction) {
        modelsAction->trigger();
        pump(1500);
        if (QScreen *scr = QGuiApplication::primaryScreen())
            scr->grabWindow(0).save(
                shotDir + QStringLiteral("/corridorkey-model-manager.png"));
        std::printf("saved model manager\n");
    }
    std::printf("probe done failures=%d\n", failures);
    std::fflush(stdout);
    for (QWidget *top : QApplication::topLevelWidgets())
        top->close();
    pump(300);
    bridge.stop();
    return failures ? 1 : 0;
}
