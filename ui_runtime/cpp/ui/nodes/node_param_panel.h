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
#include <QJsonObject>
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
    // 工作区喂当前节点结果目录+占用（面板显示大小）。
    void setResultInfo(const QString &nodeId, const QString &dir,
                       qint64 bytes);
    void setPromptFrame(int frame);
    void setRotoSelectedStroke(const QString &strokeId);
    // 样本学习只读信息（桥 copycatInfo：GPU/模型元数据/runs）。
    void setCopycatInfo(const QJsonObject &info);
    // CorridorKey 自动档具体值（桥 corridorKeyAuto 解析结果）：
    // 时间感知/低显存选自动时下拉项显示「自动（当前 8 帧）」
    // 「自动（当前开启）」，手动档不显示。工作区在选中/改参/
    // 素材变化时查询喂进来。
    void setCorridorKeyAuto(const QString &nodeId,
                            const QJsonObject &info);
    // 拖训练节点到推理模型路径框的落点判定（2026-12-19）：
    // 当前面板正显示样本推理节点、且全局坐标落在它的模型
    // 文件路径框内时返回该推理节点 id，否则空。画布松手时
    // 问这里，判定明确才填模型，普通拖节点移动不触发。
    QString inferenceModelFileDropTarget(const QPoint &globalPos) const;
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
    // Roto 笔触卡片：选中某一笔（查看器高亮并跳帧）、撤销上一笔。
    void rotoStrokeSelected(const QString &nodeId, const QString &strokeId);
    void rotoStrokeUndoRequested(const QString &nodeId);
    // 每节点独立导出：导出该节点当前结果，不依赖下游导出节点。
    void exportNodeRequested(const QString &nodeId);
    // 「打开结果路径」：工作区用资源管理器打开该节点结果目录。
    void openNodeResultRequested(const QString &nodeId);
    // 样本学习动作（工作区有时间线/图/执行器，面板只发信号）。
    void copycatMarkSampleRequested(const QString &nodeId);
    void copycatJumpSampleRequested(const QString &nodeId, int frame);
    void copycatStartTrainingRequested(const QString &nodeId, bool resume);
    void copycatCreateInferenceRequested(const QString &nodeId);
    // 「打开模型路径」：在资源管理器打开训练节点数据目录。
    // 带上路径框当前文字（可能刚手填还没失焦提交），空 =
    // 工作区按默认目录解析（节点输出目录/copycat/节点名）。
    void copycatOpenDataDirRequested(const QString &nodeId,
                                     const QString &dataDirText);

private:
    void rebuild();
    // 样本学习特殊卡片（node_param_panel_copycat.cpp）。
    void buildCopycatCards(const NodeInstance &node, int tabIndex,
                           QWidget *content, QVBoxLayout *layout);
    QWidget *buildParamControl(const NodeInstance &node,
                               const ParamDef &def, QVBoxLayout *card);
    void applyParam(const QString &key, const QJsonValue &value);
    void applyParamTo(const QString &nodeId, const QString &key,
                      const QJsonValue &value);

    GraphModel *m_model = nullptr;
    QString m_nodeId;
    QJsonArray m_models;
    QPointer<QLineEdit> m_promptEdit;
    // 当前显示的样本推理节点模型文件路径框（拖训练节点落点
    // 判定用）；重建面板时清，控件销毁自动失效。
    QPointer<QWidget> m_modelFileEdit;
    QString m_modelFileNodeId;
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
    QString m_rotoSelectedStroke; // Roto 笔触卡片里选中的那一笔
    QJsonObject m_copycatInfo; // copycatInfo 查询结果（GPU/模型/runs）
    QString m_ckAutoNodeId;    // 自动档解析对应的节点
    QJsonObject m_ckAutoInfo;  // corridorKeyAuto 查询结果
    QString m_resultDir;
    qint64 m_resultBytes = -1;
};

} // namespace mattebox::nodes
