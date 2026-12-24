// MatteBox 主窗口实现（壳/菜单/全屏/模板演示）。见头文件。

#include "mattebox_main_window.h"

#include "../controls/action_button.h"
#include "../controls/app_dialog.h"
#include "../controls/app_toast.h"
#include "../controls/color_palette_popup.h"
#include "../controls/title_menu_bar.h"
#include "../controls/title_status.h"
#include "../nodes/node_canvas.h"
#include "../nodes/node_workspace.h"
#include "../pages/files_page.h"
#include "../pages/mattebox_page_utils.h"
#include "../../runtime/mattebox_bridge_client.h"
#include "../../runtime/mattebox_error_log.h"
#include "../theme/icons.h"
#include "../theme/theme.h"
#include "../theme/theme_appearance.h"
#include "../../windowing/title_bar.h"
#include "child_window_host.h"
#include "mattebox_model_manager.h"
#include "mattebox_shortcuts.h"

#include <QAbstractButton>
#include <QAbstractSpinBox>
#include <QApplication>
#include <QLineEdit>
#include <QAction>
#include <QCloseEvent>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QLabel>
#include <QScreen>
#include <QShortcut>
#include <QStackedWidget>
#include "../controls/task_schedule.h"
#include <QVBoxLayout>

using mattebox::nodes::NodeWorkspace;

MatteBoxMainWindow::MatteBoxMainWindow(MatteboxBridgeClient *bridge,
                                       QWidget *parent)
    : FramelessWindow(parent), m_bridge(bridge)
{
    setMinimumSize(1100, 620);
    setInitialSize(QSize(1560, 920));

    m_workspace = new NodeWorkspace(bridge, this);
    // 默认图搭建过程不进撤销历史：刚打开软件按撤销不该把
    // 默认流程一步步拆掉。
    m_workspace->model()->clearUndoHistory();
    m_stack = new QStackedWidget(this);
    m_stack->addWidget(m_workspace);
    // 菜单兜底行：Linux 非自定义边框（Xvfb/不支持的桌面）时模板
    // 把标题栏整个藏掉，菜单放标题栏里就跟着没了（审计实测主
    // 窗口无菜单栏）。这时菜单改放内容区顶部一行，照样可见可点；
    // Windows 自定义边框时标题栏在，兜底行保持隐藏。
    auto *contentWrapper = new QWidget(this);
    auto *contentLayout = new QVBoxLayout(contentWrapper);
    contentLayout->setContentsMargins(0, 0, 0, 0);
    contentLayout->setSpacing(0);
    m_menuFallbackLayout = new QVBoxLayout();
    m_menuFallbackLayout->setContentsMargins(8, 4, 8, 0);
    contentLayout->addLayout(m_menuFallbackLayout);
    contentLayout->addWidget(m_stack, 1);
    // 模板演示页默认不建（懒加载）、不显示：菜单打开时才建，
    // 关回节点界面时销毁内容（模板规矩，不缓存隐藏窗口树）。
    setContent(contentWrapper);

    connect(m_workspace, &NodeWorkspace::graphEdited, this,
            &MatteBoxMainWindow::markModified);
    connect(m_workspace, &NodeWorkspace::openModelManagerRequested,
            this, &MatteBoxMainWindow::openModelManagerWindow);
    connect(m_workspace, &NodeWorkspace::fullscreenRequested, this,
            [this] { setFullscreen(!m_workspace->isFullscreen()); });
    connect(m_bridge, &MatteboxBridgeClient::bridgeError, this,
            &MatteBoxMainWindow::onBridgeError);
    connect(m_bridge, &MatteboxBridgeClient::requestFinished, this,
            &MatteBoxMainWindow::onProjectRequestFinished);
    // 模型下载完立刻刷新参数栏模型下拉（装完自动刷新规矩）。
    connect(m_bridge, &MatteboxBridgeClient::modelInstalledChanged,
            this, [this](const QString &) { refreshModels(); });
    connect(m_bridge, &MatteboxBridgeClient::taskRunningChanged, this,
            [this](bool running) {
                if (!running)
                    refreshModels();
            });

    // 明暗主题：标题栏调色板按钮（模板 ThemeAppearance）。
    auto *appearance = ThemeAppearance::instance();
    auto *palette = new ColorPalettePopup(this);
    titleBar()->paletteButton->setVisible(
        appearance->colorButtonVisible());
    connect(appearance,
            &ThemeAppearance::colorButtonVisibilityChanged,
            titleBar()->paletteButton, &QWidget::setVisible);
    connect(titleBar()->paletteButton, &QAbstractButton::clicked,
            palette, [this, palette] {
                palette->toggleNear(titleBar()->paletteButton);
            });
    titleBar()->addStatusWidget(new TitleStatus(titleBar()));

    buildMenus();
    installShortcuts();
    updateTitle();
    refreshModels();

    // 自动保存：改图后 5 秒防抖写 .autosave（设计文档定了的真功能）。
    m_autosaveTimer = new UiSchedule(this, [this] { writeAutosave(); });
}

void MatteBoxMainWindow::buildMenus()
{
    auto *menus = new TitleMenuBar(titleBar());
    menus->setObjectName(QStringLiteral("matteboxMenuBar"));
    if (titleBar()->isHidden()) {
        // 标题栏被藏（Linux 系统边框）：菜单放内容区兜底行。
        menus->setParent(this);
        m_menuFallbackLayout->addWidget(menus);
    } else {
        titleBar()->addCommandWidget(menus);
    }
    connect(menus, &TitleMenuBar::commandAdded, titleBar(),
            &TitleBar::commandWidgetAdded);
    const auto menuAction = [this](const char *id, const QString &label,
                                   const QString &tip = QString()) {
        auto *item = new QAction(label, this);
        item->setObjectName(QString::fromLatin1(id));
        if (!tip.isEmpty())
            item->setToolTip(tip);
        return item;
    };
    // 菜单项带快捷键提示：标签后加制表符+键名，菜单行把键名
    // 显示在右侧（和节点画布右键菜单同一写法）。键名从快捷键
    // 登记表读，用户改过键这里跟着变；清空了就不显示。
    const auto withShortcut = [](const QString &label,
                                 const char *shortcutId) {
        const QKeySequence seq = MatteboxShortcuts::sequence(
            QString::fromLatin1(shortcutId));
        return seq.isEmpty()
            ? label
            : label + QLatin1Char('\t')
                  + seq.toString(QKeySequence::NativeText);
    };
    // 文件：工程存读（Fusion 式 Ctrl+N/O/S）+ 退出。
    auto *newProjectAction = menuAction(
        "newProject", withShortcut(tr("新建工程"), "new_project"),
        tr("新建默认节点流程（导入→粗选→抠像→精修→导出）。Ctrl+N"));
    auto *openProjectAction = menuAction(
        "openProject", withShortcut(tr("打开工程…"), "open"),
        tr("打开 .mattebox.json 工程文件，恢复节点图/参数/结果状态。Ctrl+O"));
    auto *saveProjectAction = menuAction(
        "saveProject", withShortcut(tr("保存工程"), "save"),
        tr("保存节点图/参数/结果状态。Ctrl+S"));
    auto *saveAsAction = menuAction("saveProjectAs", tr("另存为…"));
    auto *cleanAction = menuAction(
        "cleanIntermediate", tr("清理中间结果…"),
        tr("列各节点中间结果大小，勾选后进回收站；工程与最终导出保留。"));
    auto *quitApp = menuAction("quitApp", tr("退出"));
    menus->addMenu("file", tr("文件"),
                   {newProjectAction, openProjectAction,
                    saveProjectAction, saveAsAction, cleanAction, quitApp});
    connect(newProjectAction, &QAction::triggered, this,
            &MatteBoxMainWindow::newProject);
    connect(openProjectAction, &QAction::triggered, this,
            &MatteBoxMainWindow::openProject);
    connect(saveProjectAction, &QAction::triggered, this,
            [this] { saveProject(false); });
    connect(saveAsAction, &QAction::triggered, this,
            [this] { saveProject(true); });
    connect(cleanAction, &QAction::triggered, this,
            [this] { m_workspace->cleanIntermediateResults(); });
    connect(quitApp, &QAction::triggered, this, &QWidget::close);

    // 编辑：节点图撤销/重做 + 快捷键设置。
    auto *undoAction = menuAction(
        "undoGraph", withShortcut(tr("撤销"), "undo"),
        tr("撤销上一步改图（节点面板里 Ctrl+Z）。"));
    auto *redoAction = menuAction(
        "redoGraph", withShortcut(tr("重做"), "redo"),
        tr("重做（节点面板里 Ctrl+Y）。"));
    auto *shortcutSettings =
        menuAction("shortcutSettings", tr("快捷键设置…"));
    menus->addMenu("edit", tr("编辑"),
                   {undoAction, redoAction, shortcutSettings});
    // 任务运行中菜单撤销/重做同样拦：画布键盘路径有运行锁，
    // 菜单这条以前漏了，跑着撤销会把图改回上一步。
    const auto guardUndoRedo = [this] {
        if (!m_workspace->canvas()->editingLocked())
            return false;
        m_workspace->showStatus(
            tr("任务运行中：先暂停/取消或等它跑完，再撤销/重做。"),
            true);
        return true;
    };
    connect(undoAction, &QAction::triggered, this, [this, guardUndoRedo] {
        if (guardUndoRedo())
            return;
        if (m_workspace->model()->undo()) {
            m_workspace->canvas()->setSelectedNodes({});
            markModified();
            m_workspace->showStatus(tr("已撤销一步改图。"));
        } else {
            m_workspace->showStatus(tr("没有可撤销的了。"));
        }
    });
    connect(redoAction, &QAction::triggered, this, [this, guardUndoRedo] {
        if (guardUndoRedo())
            return;
        if (m_workspace->model()->redo()) {
            m_workspace->canvas()->setSelectedNodes({});
            markModified();
            m_workspace->showStatus(tr("已重做一步改图。"));
        } else {
            m_workspace->showStatus(tr("没有可重做的了。"));
        }
    });
    connect(shortcutSettings, &QAction::triggered, this,
            &MatteBoxMainWindow::openShortcutSettingsWindow);
    // 撤销/重做禁用外观：没得撤销/重做时真禁用（模板禁用灰），
    // 不再永远亮着点了才说“没有可撤销的了”。图一变就同步。
    const auto syncUndoRedo = [this, undoAction, redoAction] {
        undoAction->setEnabled(m_workspace->model()->canUndo());
        redoAction->setEnabled(m_workspace->model()->canRedo());
    };
    connect(m_workspace->model(),
            &mattebox::nodes::GraphModel::graphChanged, this,
            syncUndoRedo);
    connect(m_workspace, &NodeWorkspace::graphEdited, this, syncUndoRedo);
    syncUndoRedo();

    // 视图：全屏/面板显隐。
    m_fullscreenAction = menuAction(
        "toggleFullscreen", withShortcut(tr("全屏查看"), "toggle_views"),
        tr("隐藏参数面板和节点面板，只留视频和时间线。F4"));
    m_fullscreenAction->setCheckable(true);
    m_nodePanelAction = menuAction(
        "toggleNodePanel", withShortcut(tr("节点面板"), "flow_view"),
        tr("显示/隐藏查看器下方的节点面板。F5"));
    m_nodePanelAction->setCheckable(true);
    m_nodePanelAction->setChecked(true);
    m_paramPanelAction = menuAction(
        "toggleParamPanel", withShortcut(tr("参数面板"), "tool_controls"),
        tr("显示/隐藏右侧参数面板。F10"));
    m_paramPanelAction->setCheckable(true);
    m_paramPanelAction->setChecked(true);
    menus->addMenu("view", tr("视图"),
                   {m_fullscreenAction, m_nodePanelAction,
                    m_paramPanelAction});
    connect(m_fullscreenAction, &QAction::triggered, this,
            [this](bool checked) { setFullscreen(checked); });
    connect(m_nodePanelAction, &QAction::triggered, this,
            [this](bool checked) {
                m_workspace->setNodePanelVisible(checked);
            });
    connect(m_paramPanelAction, &QAction::triggered, this,
            [this](bool checked) {
                m_workspace->setParamPanelVisible(checked);
            });

    // 窗口：模板演示（只隐藏不删除，入口就放这里）+ 模型管理。
    m_templateDemoAction = menuAction(
        "templateDemo", tr("模板演示"),
        tr("模板原样的文件浏览器演示页：默认隐藏，打开能用，"
           "再点一次关回节点界面。"));
    m_templateDemoAction->setCheckable(true);
    menus->addMenu("window", tr("窗口"), {m_templateDemoAction});
    connect(m_templateDemoAction, &QAction::triggered, this,
            &MatteBoxMainWindow::toggleTemplateDemo);

    auto *openModels =
        menuAction("openModelManager", tr("打开模型管理"));
    menus->addMenu("models", tr("模型管理"), {openModels});
    connect(openModels, &QAction::triggered, this,
            &MatteBoxMainWindow::openModelManagerWindow);

    auto *aboutApp = menuAction("aboutApp", tr("关于 MatteBox"));
    menus->addMenu("help", tr("帮助"), {aboutApp});
    connect(aboutApp, &QAction::triggered, this, [this] {
        AppToast::show(
            this,
            tr("MatteBox：影视抠像节点流程，导入 → 粗选（SAM2）→ "
               "抠像（MatAnyone 2）→ 精修（ViTMatte）→ 导出，"
               "给 Resolve / Nuke / AE。"),
            AppToast::Level::Success);
    });
    connect(menus, &TitleMenuBar::windowMoveRequested, this,
            &FramelessWindow::beginTitleCommandMove);
    connect(menus, &TitleMenuBar::popupActiveChanged, titleBar(),
            &TitleBar::setAuxiliaryHold);
}

void MatteBoxMainWindow::installShortcuts()
{
    // 主窗口级快捷键（键位走登记表）：文件/视图/运行。
    // 查看器键在工作区、画布键在画布、播放键在时间线，各管各的，
    // 不重复注册免得 ambiguous。
    auto add = [this](const char *id, auto slot) {
        auto *shortcut = MatteboxShortcuts::makeShortcut(
            this, QString::fromLatin1(id));
        connect(shortcut, &QShortcut::activated, this, [slot] {
            // 在参数框里打字时 Ctrl+N/O/R 等不触发工程/运行
            // 动作（Ctrl+S 保存除外，它在打字时也该能存）。
            QWidget *focus = QApplication::focusWidget();
            const bool typing = qobject_cast<QLineEdit *>(focus)
                || qobject_cast<QAbstractSpinBox *>(focus);
            slot(typing);
        });
    };
    add("new_project", [this](bool typing) {
        if (!typing)
            newProject();
    });
    add("open", [this](bool typing) {
        if (!typing)
            openProject();
    });
    add("save", [this](bool) { saveProject(false); });
    add("toggle_views", [this](bool) {
        setFullscreen(!m_workspace->isFullscreen());
    });
    add("flow_view", [this](bool) {
        const bool visible = !m_workspace->nodePanelVisible();
        m_workspace->setNodePanelVisible(visible);
        m_nodePanelAction->setChecked(visible);
        if (visible)
            m_workspace->focusCanvas();
    });
    add("timeline_view", [this](bool) { m_workspace->focusTimeline(); });
    add("tool_controls", [this](bool) {
        const bool visible = !m_workspace->paramPanelVisible();
        m_workspace->setParamPanelVisible(visible);
        m_paramPanelAction->setChecked(visible);
    });
    add("render", [this](bool typing) {
        if (!typing)
            m_workspace->runSelectedNode();
    });
    add("track", [this](bool typing) {
        if (!typing)
            m_workspace->runSelectedNode();
    });
    // Esc 退全屏（见头文件说明；守卫靠 matteboxFullscreen 属性
    // 决定 Esc 归谁，setFullscreen 时同步）。
    auto *escShortcut = new QShortcut(QKeySequence(Qt::Key_Escape), this);
    connect(escShortcut, &QShortcut::activated, this, [this] {
        if (m_workspace->isFullscreen()
            && !QApplication::activePopupWidget()
            && !QApplication::activeModalWidget())
            setFullscreen(false);
    });
}

void MatteBoxMainWindow::setFullscreen(bool fullscreen)
{
    qApp->setProperty("matteboxFullscreen", fullscreen);
    m_workspace->setFullscreen(fullscreen);
    m_fullscreenAction->setChecked(fullscreen);
    m_nodePanelAction->setChecked(m_workspace->nodePanelVisible());
    m_paramPanelAction->setChecked(m_workspace->paramPanelVisible());
}

void MatteBoxMainWindow::toggleTemplateDemo(bool show)
{
    if (!show) {
        // 关回节点界面：销毁模板页内容（不缓存隐藏窗口树）。
        if (m_stack->count() > 1) {
            QWidget *page = m_stack->widget(1);
            m_stack->removeWidget(page);
            delete page;
        }
        m_stack->setCurrentWidget(m_workspace);
        return;
    }
    if (m_stack->count() > 1) {
        m_stack->setCurrentIndex(1); // 已开着不叠第二层
        return;
    }
    // 模板原样文件浏览器：不改功能、不改样式。只在外面包一层
    // 工具栏，放“导出日志”按钮（每个窗口都要有，CC 规矩）；
    // FilesPage 本身一个字都不改。
    auto *wrapper = new QWidget(m_stack);
    auto *wrapLayout = new QVBoxLayout(wrapper);
    wrapLayout->setContentsMargins(0, 0, 0, 0);
    auto *barRow = new QHBoxLayout();
    barRow->addStretch();
    auto *exportButton = new ActionButton(
        new QAction(tr("导出日志"), wrapper), QString(), 0, wrapper);
    exportButton->setToolTip(
        tr("导出模板演示窗口的出错日志（只导错的，成功的日志不导）。\n"
           "一条出错日志都没有时，会提示“这个窗口没有出错日志”，"
           "不会导出空文件。"));
    barRow->addWidget(exportButton);
    wrapLayout->addLayout(barRow);
    auto *files = new FilesPage(wrapper, nullptr, true,
                                FilesPage::Presentation::Browser,
                                nullptr, false);
    wrapLayout->addWidget(files, 1);
    connect(exportButton, &ActionButton::clicked, this, [this, wrapper] {
        MatteBoxErrorLog::exportLog(QStringLiteral("template"), wrapper,
                                    [this](const QString &message) {
        if (message.isEmpty())
            return;
        const auto level =
            message.startsWith(QStringLiteral("导出失败"))
                ? AppToast::Level::Error
                : message.startsWith(QStringLiteral("这个窗口没有"))
                      ? AppToast::Level::Warning
                      : AppToast::Level::Success;
        AppToast::show(this, message, level);
        });
    });
    m_stack->addWidget(wrapper);
    m_stack->setCurrentWidget(wrapper);
}

void MatteBoxMainWindow::restoreNavigation()
{
    // 老入口保留：节点界面没有左导航要恢复，只适配画布。
    if (m_workspace && m_workspace->canvas())
        m_workspace->canvas()->fitView();
}

void MatteBoxMainWindow::openModelManagerWindow()
{
    ChildWindowHost::forOwner(this)->open(
        "model-manager", tr("模型管理"),
        [this] { return buildModelManagerBody(m_bridge, this); },
        QSize(1290, 960), QSize(1000, 480), true);
}

void MatteBoxMainWindow::openShortcutSettingsWindow()
{
    // 防叠开：已经开着就把那一个提到前面，不再建第二个。
    if (auto *existing = ChildWindowHost::forOwner(this)->find(
            QStringLiteral("shortcuts"));
        existing && existing->isVisible()) {
        existing->raise();
        existing->activateWindow();
        return;
    }
    ChildWindowHost::forOwner(this)->open(
        "shortcuts", tr("快捷键设置"),
        [this] { return MatteboxShortcuts::buildSettingsBody(this); },
        QSize(880, 780), QSize(640, 460));
}

void MatteBoxMainWindow::refreshModels()
{
    if (m_modelsReqId != -1)
        return;
    m_modelsReqId =
        m_bridge->sendQueryRequest(QStringLiteral("getModelStatus"), {});
}

void MatteBoxMainWindow::onBridgeError(const QString &message)
{
    MatteBoxErrorLog::record(m_workspace->exportLogWindowKey(),
                             tr("桥"), QStringLiteral("BRIDGE_ERROR"),
                             message);
    AppToast::show(this, message, AppToast::Level::Error);
}

void MatteBoxMainWindow::showSavedState()
{
    FramelessWindow::showSavedState();
    if (!isMaximized())
        showMaximized();
    if (auto *screen = this->screen()) {
        const QRect available = screen->availableGeometry();
        if (geometry() != available) {
            setGeometry(available);
            showMaximized();
        }
    }
    if (m_workspace && m_workspace->canvas())
        m_workspace->canvas()->fitView();
}

void MatteBoxMainWindow::closeEvent(QCloseEvent *event)
{
    if (m_closeConfirmed) {
        if (m_bridge)
            m_bridge->stop();
        FramelessWindow::closeEvent(event);
        return;
    }
    event->ignore();
    if (m_closeDialogOpen)
        return;
    const QString task =
        m_bridge ? m_bridge->currentTaskDescription() : QString();
    const QStringList downloads =
        m_bridge ? m_bridge->activeDownloadDescriptions()
                 : QStringList();
    QStringList lines;
    if (!task.isEmpty())
        lines.append(tr("正在跑的任务：%1").arg(task));
    for (const QString &download : downloads)
        lines.append(tr("正在下载的模型：%1").arg(download));
    if (m_modified)
        lines.append(tr("工程有未保存的改动（自动保存 .autosave 里有"
                        "一份，但正式工程文件还没存）。"));
    const QString message =
        lines.isEmpty()
            ? tr("确定要关闭 MatteBox 吗？")
            : lines.join(QStringLiteral("\n"))
                  + tr("\n\n关了会停掉上面的任务和下载。已下载的部分会"
                       "保留，下次能断点续传；任务的半成品不完整，"
                       "别当正式结果用。");
    m_closeDialogOpen = true;
    auto *dialog = AppDialog::choice(
        this, tr("关闭 MatteBox"), message, tr("关闭"),
        [this] {
            m_closeConfirmed = true;
            close();
        },
        tr("取消"), [] {});
    if (!dialog) {
        m_closeDialogOpen = false;
        return;
    }
    connect(dialog, &QObject::destroyed, this,
            [this] { m_closeDialogOpen = false; });
}
