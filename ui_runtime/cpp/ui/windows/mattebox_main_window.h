// MatteBox 主窗口（节点化第三阶段）：左导航去掉，改节点流程。
// 壳 = 标题栏菜单 + 节点工作区（查看器/节点面板/时间线/参数栏，
// 见 ui/nodes/node_workspace.h）。主窗口管：文件菜单工程存读
// （新建/打开/保存/另存为，Ctrl+N/O/S，标题 * 未保存，.autosave
// 自动保存）、全屏（F4）、模板演示窗口（只隐藏不删除，菜单
// 「窗口 → 模板演示」打开/关回）、模型管理/快捷键设置子窗口、
// 明暗主题（标题栏调色板）、关窗确认（任务/下载/未保存工程）。
// 桥由主窗口持有（唯一的桥 owner），退出时先停桥再关窗口。

#pragma once

#include "../../windowing/frameless_window.h"

#include <QJsonObject>
#include <functional>

class MatteboxBridgeClient;
class QAction;
class QCloseEvent;
class QStackedWidget;
class QVBoxLayout;
class UiSchedule;

namespace mattebox::nodes {
class NodeWorkspace;
}

class MatteBoxMainWindow final : public FramelessWindow {
    Q_OBJECT
public:
    explicit MatteBoxMainWindow(MatteboxBridgeClient *bridge,
                                QWidget *parent = nullptr);

    // main.cpp 启动时调（老左导航恢复入口）：现在只做画布适配。
    void restoreNavigation();
    // 基类 showSavedState 不是 virtual，不能标 override。
    void showSavedState();
    mattebox::nodes::NodeWorkspace *workspace() { return m_workspace; }
    bool isProjectModified() const { return m_modified; }
    QString projectPath() const { return m_projectPath; }

protected:
    void closeEvent(QCloseEvent *event) override;

private:
    // 全屏时 Esc 退出全屏（第1轮实测：以前 Esc 在全屏里没反应，
    // 只能再按 F4）。走 QShortcut + 快捷键焦点守卫配合：没全屏
    // 时守卫把 Esc 还给焦点控件（画布清选中、编辑取消），全屏
    // 时才触发这里退出。
    // mattebox_main_window.cpp：壳/菜单/全屏/模板演示/子窗口
    void buildMenus();
    void installShortcuts();
    void setFullscreen(bool fullscreen);
    void toggleTemplateDemo(bool show);
    void openModelManagerWindow();
    void openShortcutSettingsWindow();
    void onBridgeError(const QString &message);
    void refreshModels();
    // mattebox_main_window_project.cpp：工程文件
    void newProject();
    void openProject();
    void saveProject(bool saveAs,
                     std::function<void(bool)> done = {});
    void saveProjectTo(const QString &path, std::function<void(bool)> done);
    void confirmDiscardIfModified(std::function<void()> proceed);
    QJsonObject projectJson() const;
    void applyLoadedProject(const QString &path,
                            const QJsonObject &payload);
    void markModified();
    void updateTitle();
    void scheduleAutosave();
    void writeAutosave();
    QString autosavePath() const;
    void onProjectRequestFinished(int id, bool ok,
                                  const QJsonObject &payload);

    MatteboxBridgeClient *m_bridge = nullptr;
    mattebox::nodes::NodeWorkspace *m_workspace = nullptr;
    QStackedWidget *m_stack = nullptr; // 0 节点工作区 / 1 模板演示
    QVBoxLayout *m_menuFallbackLayout = nullptr; // 标题栏被藏时的菜单兜底行
    QAction *m_templateDemoAction = nullptr;
    QAction *m_fullscreenAction = nullptr;
    QAction *m_nodePanelAction = nullptr;
    QAction *m_paramPanelAction = nullptr;
    QString m_projectPath; // 空 = 还没存过的新工程
    bool m_modified = false;
    // 修改代次：每次改图+1；保存只清发出时那一代，保存中又改
    // 的不被回包误清未保存标记（审计实测）。
    qint64 m_editGeneration = 0;
    qint64 m_savedGeneration = 0;
    bool m_closeConfirmed = false;
    bool m_closeDialogOpen = false;
    bool m_confirmDialogOpen = false; // 未保存确认框防叠开
    int m_modelsReqId = -1;
    // 工程存读请求（桥短查询）：id → 收尾动作。
    struct ProjectRequest {
        QString kind; // save / load / autosave
        QString path;
        std::function<void(bool)> done;
        qint64 generation = 0; // 发出时的修改代次
    };
    QHash<int, ProjectRequest> m_projectRequests;
    UiSchedule *m_autosaveTimer = nullptr;
};
