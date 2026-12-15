// 竖工具栏：悬浮在查看器画面右侧的圆角胶囊条（CC 2026-12-10
// 按参考图确认，2026-12-11 改成悬浮：以前是查看器右侧单独的一列，
// 占布局宽度、把查看器挤窄了；现在是叠加层，不参与布局、不占宽度）。
// 公用共享组件，只写这一份；各窗口只传自己的工具列表。
//
// 外观和行为全在这里统一：胶囊条宽 60dp、半透明底 + 细边框、
// 48dp 圆形图标按钮、图标约 27dp、间距 10dp、上下留白 8dp、
// 选中态蓝色高亮、悬停、tooltip、禁用置灰。工具不同，但组件是
// 同一个；以后加新工具、改样式只改这里，各窗口一起生效。
//
// 摆放方式归挂它的 CompareViewer 管（它把本组件当画布的子控件，
// 按画布大小算位置）；本组件只管自己长什么样、不管自己放哪。
// 按钮是模板 ActionButton（图标模式 + QActionGroup 互斥），图标是
// resources/icons/ui/ 里的 Lucide PNG（见 docs/ICONS.md），不自己
// 写 QSS、不手画图标。
// 本组件不含抠像业务逻辑：点选只发信号，画笔怎么画、取色怎么取，
// 由各页自己接；没接通的工具请传 enabled=false + tooltip 写明原因。

#pragma once

#include <QActionGroup>
#include <QWidget>

class ActionButton;
class QGridLayout;

// 竖工具栏里的一项。id 是唯一键（各页按 id 认工具）；iconName 是模板
// 图标名（见 Icons::names()）；shortcutText 只显示在 tooltip 里，
// 快捷键本身由各页按 MatteboxShortcuts 登记表接，不在这里硬编码。
struct MatteBoxToolItem {
    QString id;
    QString iconName;
    QString label;
    QString tooltip;
    QString shortcutText;
    bool enabled = true;
    // 互斥切换的工具（画笔/橡皮/套索……）= true；一次性动作
    // （导入视频/打开文件夹……）= false，点了不保持选中。
    bool checkable = true;
};

class MatteBoxToolBar final : public QWidget {
    Q_OBJECT
public:
    explicit MatteBoxToolBar(QWidget *parent = nullptr);

    // 按列表渲染整条工具栏；空列表 = 这页不需要工具栏，整条隐藏。
    void setTools(const QList<MatteBoxToolItem> &tools);
    // 选中某项（只对 checkable 的项有效）；空串 = 全部不选。
    void setCurrentTool(const QString &id);
    QString currentTool() const { return m_currentId; }
    void setToolEnabled(const QString &id, bool enabled);
    // 可用高度（挂它的查看器按画布高度给）：单列放不下时自动改
    // 两列、再放不下缩小按钮，保证全部工具可见、不被画布底边裁掉
    // （精修 10 个工具单列 586dp，画布矮时后 4 个曾被裁）。0 = 不限。
    void fitToHeight(int maxHeight);

signals:
    // 点了工具（一次性动作和切换都发）；切换类工具还会再发 currentToolChanged。
    void toolActivated(const QString &id);
    void currentToolChanged(const QString &id);

protected:
    // 胶囊底：半透明深色圆角条（参考图里浮在画面上的那条）。画在
    // 按钮下面，只画圆角矩形本身，四个角外是透明的，不盖画面。
    void paintEvent(QPaintEvent *event) override;

private:
    void syncSelection();
    // 按 m_maxHeight 决定列数/按钮大小并重排按钮、定死宽高。
    void relayout();

    QGridLayout *m_layout = nullptr;
    int m_maxHeight = 0;  // fitToHeight 给的可用高度，0 = 不限
    QActionGroup *m_group = nullptr;
    QList<QAction *> m_actions;
    QList<ActionButton *> m_buttons;
    QString m_currentId;
};
