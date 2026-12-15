// 标题栏/黑框回归探针（CC 2026-12-12：模型管理黑框、标题栏和
// 关闭/最小化/最大化按钮都没了）。真主窗口 -> 真开模型管理与
// 快捷键设置子窗口，断言标题栏可见、标题文字对、三按钮可见可点、
// 标题栏在窗口顶部且不被内容盖住；深/浅主题各截一张子窗口图。
// 用法：--shots <目录> --app-dir <仓库根>
#include "runtime/mattebox_bridge_client.h"
#include "runtime/runtime_paths.h"
#include "ui/controls/scroll_style.h"
#include "ui/theme/theme.h"
#include "ui/theme/theme_appearance.h"
#include "ui/nodes/graph_model.h"
#include "ui/nodes/node_workspace.h"
#include "ui/windows/mattebox_main_window.h"
#include "windowing/frameless_window.h"
#include "windowing/title_bar.h"

#include <QAbstractButton>
#include <QAction>
#include <QApplication>
#include "helpers/widget_test_entry.h"
#include <QDir>
#include <QElapsedTimer>
#include <QLabel>
#include <QThread>
#include <cstdio>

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
int failures = 0;
void check(const char *name, bool ok)
{
    std::printf("CHECK %s %s\n", ok ? "PASS" : "FAIL", name);
    if (!ok)
        ++failures;
}
FramelessWindow *findChildWindow(const QString &title)
{
    for (QWidget *top : QApplication::topLevelWidgets()) {
        auto *win = qobject_cast<FramelessWindow *>(top);
        if (win && win->isVisible() && win->windowTitle() == title)
            return win;
    }
    return nullptr;
}
void checkWindow(FramelessWindow *win, const char *tag)
{
    check(tag, win != nullptr);
    if (!win)
        return;
    TitleBar *bar = win->titleBar();
    std::printf("%s customChrome=%d shadowInset=%d win=%dx%d barGeom=%d,%d %dx%d barVisible=%d\n",
                tag, int(win->customChrome()), win->shadowInset(),
                win->width(), win->height(), bar->x(), bar->y(),
                bar->width(), bar->height(), int(bar->isVisible()));
    check("titlebar-visible", bar->isVisible() && bar->height() > 0);
    // 标题栏必须贴窗口内容顶部（允许阴影 inset），不能被挤出窗外。
    check("titlebar-at-top",
          bar->y() >= 0 && bar->y() <= win->shadowInset() + 2);
    auto *caption = bar->findChild<QLabel *>(QStringLiteral("captionTitle"));
    std::printf("%s caption=%s visible=%d\n", tag,
                caption ? qPrintable(caption->text()) : "(null)",
                caption ? int(caption->isVisible()) : 0);
    check("caption-text",
          caption && caption->isVisible()
              && caption->text() == win->windowTitle());
    for (QAbstractButton *btn :
         {bar->minimizeButton, bar->maximizeButton, bar->closeButton}) {
        std::printf("%s button %s visible=%d enabled=%d geom=%d,%d %dx%d\n",
                    tag, qPrintable(btn->objectName()),
                    int(btn->isVisible()), int(btn->isEnabled()), btn->x(),
                    btn->y(), btn->width(), btn->height());
        check("caption-button-visible",
              btn->isVisible() && btn->isEnabled() && btn->width() > 0);
    }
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
} // namespace

int main(int argc, char *argv[])
{
    QElapsedTimer startup;
    startup.start();
    QApplication app(argc, argv);
    const QStringList args = app.arguments();
    const QString shotDir = argValue(args, QStringLiteral("--shots"));
    QString appDir = argValue(args, QStringLiteral("--app-dir"));
    if (appDir.isEmpty())
        appDir = QDir::currentPath();
    QDir().mkpath(shotDir);
    app.setOrganizationName(QStringLiteral("MatteBoxDev"));
    app.setApplicationName(QStringLiteral("TitleBarProbe"));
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
    window.resize(1600, 1000);
    window.showSavedState();
    QApplication::processEvents();
    std::printf("PERF startup-to-window-ms %lld\n",
                (long long)startup.elapsed());
    pump(600);

    // 节点图操作流畅度：加 60 个节点 + 连线 + 撤销 60 次计时。
    {
        auto *model = window.workspace()->model();
        QElapsedTimer graphTimer;
        graphTimer.start();
        QStringList added;
        for (int i = 0; i < 60; ++i)
            added.append(model->addNode(
                QStringLiteral("colorCorrector"),
                QPointF(200.0 + (i % 10) * 220, 600.0 + (i / 10) * 160)));
        QApplication::processEvents();
        std::printf("PERF graph-add-60-nodes-ms %lld\n",
                    (long long)graphTimer.elapsed());
        graphTimer.restart();
        for (int i = 0; i < 60; ++i)
            model->undo();
        QApplication::processEvents();
        std::printf("PERF graph-undo-60-ms %lld\n",
                    (long long)graphTimer.elapsed());
        pump(300);
    }
    checkWindow(&window, "main-window");

    QAction *modelsAction = nullptr;
    QAction *shortcutsAction = nullptr;
    for (QAction *action : window.findChildren<QAction *>()) {
        if (action->text() == QStringLiteral("打开模型管理"))
            modelsAction = action;
        if (action->text().startsWith(QStringLiteral("快捷键设置")))
            shortcutsAction = action;
    }
    check("model-manager-action", modelsAction != nullptr);
    QElapsedTimer openTimer;
    openTimer.start();
    if (modelsAction)
        modelsAction->trigger();
    FramelessWindow *models = nullptr;
    for (int i = 0; i < 250 && !models; ++i) {
        QApplication::processEvents();
        models = findChildWindow(QStringLiteral("模型管理"));
        if (!models)
            QThread::msleep(20);
    }
    std::printf("PERF open-model-manager-ms %lld\n",
                (long long)openTimer.elapsed());
    pump(800);
    checkWindow(models, "model-manager");
    if (models)
        grab(models, shotDir + QStringLiteral("/titlebar-model-manager-dark.png"));

    // 浅色主题再截一张（黑框在浅色下最明显）。
    Theme::setDark(false);
    pump(600);
    if (models)
        grab(models, shotDir + QStringLiteral("/titlebar-model-manager-light.png"));
    checkWindow(models, "model-manager-light");
    Theme::setDark(true);
    pump(400);

    check("shortcuts-action", shortcutsAction != nullptr);
    if (shortcutsAction)
        shortcutsAction->trigger();
    pump(1000);
    FramelessWindow *shortcuts = findChildWindow(QStringLiteral("快捷键设置"));
    checkWindow(shortcuts, "shortcuts");
    if (shortcuts)
        grab(shortcuts, shotDir + QStringLiteral("/titlebar-shortcuts-dark.png"));

    std::printf("probe done failures=%d\n", failures);
    std::fflush(stdout);
    for (QWidget *top : QApplication::topLevelWidgets())
        top->close();
    pump(300);
    bridge.stop();
    return failures ? 1 : 0;
}
