#pragma once

// 节点参数面板（节点化第三阶段）：选中哪个节点，右边就换成那个节点
// 的参数。控件全部由注册表 schema（node_types.h）驱动生成，复用
// 模板卡片/滑条/下拉/开关（mattebox_param_card），加新节点不用改
// 这里。模型下拉只列已下载的（mattebox_model_select），没装显示
// 提示+打开模型管理按钮；改参 → 图模型标脏（本节点+下游）并通知
// 主窗口标未保存。还没接通桥的参数（Phase 2）置灰并写清原因，
// 不做能调但没用的假参数。参数栏只有参数：节点信息卡整体去掉
// （CC 2026-12-12），状态看节点本身标，运行控制在节点小面板。

#include "graph_model.h"

#include <QHash>
#include <QJsonArray>
#include <QPointer>
#include <QWidget>

class QScrollArea;
class QLineEdit;
class QVBoxLayout;
class SegmentedControl;

namespace mattebox::nodes {

class NodeParamPanel final : public QWidget {
    Q_OBJECT
public:
    explicit NodeParamPanel(GraphModel *model, QWidget *parent = nullptr);

    // 显示某节点参数；空 id 显示「先选一个节点」。
    void showNode(const QString &nodeId);
    QString currentNodeId() const { return m_nodeId; }
    // 模型列表（桥 getModelStatus 的 models 数组）：主窗口读到/下载
    // 完装好时喂进来，模型下拉立刻刷新，不用重选节点。
    void setModels(const QJsonArray &models);
    // 运行中锁定参数（防结果和参数对不上）。
    void setLocked(bool locked);
    // 原地重建当前节点参数（保留滚动位置）：外部改了参数
    // （时间线同步导出入/出点、任务结束）时刷新显示。
    void refresh();
    void setPromptFrame(int frame);
    QColor maskTintColor() const;
    // 键盘定位到面板（F10/焦点流）：直接落到第一个能用的控件
    // （页签或第一个参数），不先停在面板/滚动区这种没反应的
    // 位置上让人多按两次 Tab（第1轮焦点流实测）。
    void focusFirstControl();

signals:
    void maskTintStyleChanged();
    void paramEdited(const QString &nodeId); // 改参：主窗口标未保存
    // 带上参数键：工作区据此决定要不要重算当前帧预览（只有影响
    // 遮罩的参数才值得重新跑一遍）。
    void paramEditedKey(const QString &nodeId, const QString &key);
    void openModelManagerRequested();
    // 参数栏只有参数：节点信息卡整体去掉（CC 2026-12-12），开始/
    // 暂停/取消只在节点悬浮小面板，状态看节点本身的绿/橙/红标。
    void statusMessage(const QString &text, bool error);

private:
    void rebuild();
    QWidget *buildParamControl(const NodeInstance &node,
                               const ParamDef &def, QVBoxLayout *card);
    void applyParam(const QString &key, const QJsonValue &value);
    void applyParamTo(const QString &nodeId, const QString &key,
                      const QJsonValue &value);

    GraphModel *m_model = nullptr;
    QString m_nodeId;
    QJsonArray m_models;
    QPointer<QLineEdit> m_promptEdit;
    int m_promptFrame = -1;
    int m_maskHue = 165;
    int m_maskTransparency = 49;
    // 参数页签（Fusion 式横向导航）：参数多的节点顶部一排页签，
    // 记住每种节点上次停在哪页，切节点回来不跳页；参数少的节点
    // 页签栏隐藏。切页只换显示的分组，参数值都在图模型里不丢。
    SegmentedControl *m_tabs = nullptr;
    QString m_tabTypeId;
    QHash<QString, int> m_tabByType;
    QScrollArea *m_scroll = nullptr;
    QWidget *m_content = nullptr;
    bool m_locked = false;
    bool m_building = false; // 建控件时设初值不触发改参
    QString m_lastBuiltNodeId; // 上次重建的节点（滚动保留判断）
};

} // namespace mattebox::nodes
