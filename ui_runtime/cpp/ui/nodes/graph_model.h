#pragma once

// 节点图模型（节点化第一阶段，设计见 docs/NODE_DESIGN.md）。
//
// 只管数据和规则，不管画布怎么画（第二阶段）、不管主窗口怎么摆
// （第三阶段）：节点实例 / 连线（含 Alt+点击加的折点）/ 框 /
// 图设置、增删复制、连线校验、删节点自动桥接、插入节点、上下游
// 查询、脏传播、撤销重做（整图快照 40 步，照 WiKey）、JSON 序列化。
// 所有改动都发 graphChanged 信号，画布/参数面板/查看器订它刷新。
// 校验失败一律回中文原因（error 出参），不静默吞、不假成功。

#include "node_types.h"

#include <QJsonObject>
#include <QObject>
#include <QPointF>
#include <QString>
#include <QVector>

namespace mattebox::nodes {

// 节点运行状态：画布外观靠它区分（算完/没算完/失败/运行中进度）。
enum class NodeState { Idle, Dirty, Running, Paused, Done, Failed };

inline QString nodeStateId(NodeState state)
{
    switch (state) {
    case NodeState::Idle: return QStringLiteral("idle");
    case NodeState::Dirty: return QStringLiteral("dirty");
    case NodeState::Running: return QStringLiteral("running");
    case NodeState::Paused: return QStringLiteral("paused");
    case NodeState::Done: return QStringLiteral("done");
    case NodeState::Failed: return QStringLiteral("failed");
    }
    return QStringLiteral("idle");
}

inline NodeState nodeStateFromId(const QString &id)
{
    if (id == QStringLiteral("dirty")) return NodeState::Dirty;
    if (id == QStringLiteral("running")) return NodeState::Running;
    if (id == QStringLiteral("paused")) return NodeState::Paused;
    if (id == QStringLiteral("done")) return NodeState::Done;
    if (id == QStringLiteral("failed")) return NodeState::Failed;
    return NodeState::Idle;
}

struct NodeInstance {
    QString id;        // 实例 id（工程内唯一，如 "n3"）
    QString typeId;    // 注册表类型 id
    QString name;      // 显示名（默认 类型名+序号，可改）
    QPointF position;  // 画布坐标（左上角）
    QJsonObject params;   // 参数值（键与 schema/桥一致）
    QJsonObject outputs;  // 桥回包归一化的 outputs（没跑过为空）
    NodeState state = NodeState::Idle;
    bool passThrough = false; // Fusion Pass Through（Ctrl+P，变暗不算）
    double progress = 0;      // 运行中进度 0..100（taskProgress 喂）
    QString lastError;        // 最近一次失败的中文原因
    // 运行中被改参/改线波及的保险标记（不进工程文件）：markDirtyFrom
    // 不能把 Running 直接改 Dirty（画布要显示运行中），先记在这里，
    // 执行器收尾时凭它标 Dirty 不标 Done。正常路径有运行守卫拦改图，
    // 这是漏网时的兜底，免得旧参数算出的结果被当成最新结果。
    bool dirtyWhileRunning = false;

    const NodeTypeDef *type() const { return findNodeType(typeId); }
    bool hasResult() const { return !outputs.isEmpty(); }
};

struct Connection {
    QString id;
    QString fromNode;
    QString fromPort;
    QString toNode;
    QString toPort;
    QVector<QPointF> waypoints; // Alt+点击连线加的折点（Router），可多个
};

// 框（Fusion Underlay / WiKey 框）：几何归属由画布算，模型只存成员。
struct FrameBox {
    QString id;
    QString name;
    QColor color = QColor(0x3a, 0x6e, 0xa5);
    double brightness = 1.0; // 框底色亮度倍数
    int fontSize = 14;
    QStringList nodeIds;
};

// 图设置（WiKey 视图设置卡 + Fusion 对齐）：随工程存。
struct GraphSettings {
    bool autoAlign = true;    // 拖动时上边/中线吸附（默认开，照 WiKey）
    bool centerAlign = false; // 居中对齐吸附
    bool straightLines = false; // 直线连线（关 = 三次贝塞尔）
    bool snapToGrid = false;  // 吸附网格
    int gridStep = 24;        // 网格步长（WiKey 24，缩放<0.5 翻倍是画布的事）
    double zoom = 1.0;
    QPointF pan;              // 画布平移
};

class GraphModel : public QObject {
    Q_OBJECT
public:
    explicit GraphModel(QObject *parent = nullptr);

    const QVector<NodeInstance> &nodes() const { return m_nodes; }
    const QVector<Connection> &connections() const { return m_connections; }
    const QVector<FrameBox> &frames() const { return m_frames; }
    const GraphSettings &settings() const { return m_settings; }
    void setSettings(const GraphSettings &settings);

    const NodeInstance *node(const QString &nodeId) const;
    NodeInstance *node(const QString &nodeId);
    const Connection *connection(const QString &connectionId) const;

    // ---- 增删复制（都记撤销快照，失败回空 id + 中文 error）----
    QString addNode(const QString &typeId, const QPointF &position,
                    QString *error = nullptr);
    // 删节点：bridge=true 时自动桥接前后（上游输出接下游输入，
    // 类型不兼容/圆口超限就放弃桥接并在 warnings 里说明，照 WiKey）。
    bool removeNodes(const QStringList &nodeIds, bool bridge = true,
                     QStringList *warnings = nullptr);
    // 复制一组节点（含组内连线），粘到 offset 处，返回新 id 列表。
    QStringList duplicateNodes(const QStringList &nodeIds,
                               const QPointF &offset);
    bool renameNode(const QString &nodeId, const QString &name);
    void moveNode(const QString &nodeId, const QPointF &position);
    bool setParam(const QString &nodeId, const QString &key,
                  const QJsonValue &value);
    void setPassThrough(const QString &nodeId, bool passThrough);
    void setNodeState(const QString &nodeId, NodeState state,
                      const QString &errorText = QString());
    void setNodeProgress(const QString &nodeId, double percent);
    void setNodeOutputs(const QString &nodeId, const QJsonObject &outputs);

    // ---- 连线 ----
    // 校验：端口存在/方向/类型兼容/自连/重复/成环；单线输入口
    // 已有线时新线替换旧线（圆口语义）。成功回连线 id。
    QString connectNodes(const QString &fromNode, const QString &fromPort,
                         const QString &toNode, const QString &toPort,
                         QString *error = nullptr);
    bool disconnect(const QString &connectionId);
    // 把节点插入一条已有连线中间：上游→新节点主输入，
    // 新节点主输出→下游（拖工具到连线/拖节点碰线松手，画布调用）。
    bool insertNodeOnConnection(const QString &connectionId,
                                const QString &nodeId,
                                QString *error = nullptr);
    bool addWaypoint(const QString &connectionId, int index,
                     const QPointF &point);
    bool moveWaypoint(const QString &connectionId, int index,
                      const QPointF &point);
    bool removeWaypoint(const QString &connectionId, int index);
    // 改接后把旧线的折点原样搬到新线（不记快照，调用方在撤销组里）。
    bool setConnectionWaypoints(const QString &connectionId,
                                const QVector<QPointF> &waypoints);

    // ---- 框 ----
    QString addFrame(const QStringList &nodeIds, const QString &name,
                     QString *error = nullptr);
    bool removeFrame(const QString &frameId); // 只删框不删节点
    bool renameFrame(const QString &frameId, const QString &name);
    bool setFrameStyle(const QString &frameId, const QColor &color,
                       double brightness, int fontSize);
    bool setFrameMembers(const QString &frameId, const QStringList &nodeIds);
    QString frameOfNode(const QString &nodeId) const;

    // ---- 查询 / 脏传播 ----
    QStringList upstreamNodes(const QString &nodeId) const;   // 直接上游
    QStringList downstreamNodes(const QString &nodeId) const; // 直接下游
    QStringList allDownstream(const QString &nodeId) const;   // 传递下游
    // 上游改参/重跑后：本节点和全部下游标脏（已有结果保留显示，
    // 外观区分，手动点开始才重算，不自动算）。
    void markDirtyFrom(const QString &nodeId);
    // 取走（并清掉）运行中被改的保险标记，执行器收尾时用。
    bool consumeDirtyWhileRunning(const QString &nodeId);
    bool wouldCreateCycle(const QString &fromNode,
                          const QString &toNode) const;

    // ---- 撤销重做（整图快照，40 步）----
    void pushUndoSnapshot();
    // 复合操作（放置+自动补导出/插入/改接/桥接/多选禁用等）包成
    // 一步撤销：begin 记一步快照，组内增删连不再各自记步；组内
    // 最后图没变（改接失败恢复原线等）自动撤掉这步，不留空撤销。
    // 必须成对调用；嵌套时只有最外层记步。
    void beginUndoGroup();
    void endUndoGroup();
    // 清掉撤销/重做历史（新建工程建完默认图、程序刚启动时用，
    // 免得撤销能一路退回上一个工程/默认图搭建过程）。
    void clearUndoHistory();
    bool undo();
    bool redo();
    bool canUndo() const { return !m_undoStack.isEmpty(); }
    bool canRedo() const { return !m_redoStack.isEmpty(); }

    // ---- 序列化（工程文件 graph 段，格式见 NODE_DESIGN.md）----
    QJsonObject toJson() const;
    bool fromJson(const QJsonObject &graph, QString *error = nullptr);
    void clear();

signals:
    void graphChanged();
    void nodeChanged(const QString &nodeId);

private:
    QString nextId(const QString &prefix);
    // 不记撤销快照的内部版：复合操作（删节点桥接/插入）自己记一步。
    QString connectInternal(const QString &fromNode, const QString &fromPort,
                            const QString &toNode, const QString &toPort,
                            QString *error);
    bool disconnectInternal(const QString &connectionId);
    void applySnapshot(const QJsonObject &graph);
    bool reaches(const QString &from, const QString &target,
                 QStringList *visited) const;

    QVector<NodeInstance> m_nodes;
    QVector<Connection> m_connections;
    QVector<FrameBox> m_frames;
    GraphSettings m_settings;
    QVector<QJsonObject> m_undoStack;
    QVector<QJsonObject> m_redoStack;
    int m_idCounter = 0;
    int m_suppressUndo = 0; // 复合操作内部调用时 >0，不重复记快照
    // 改参撤销合并：同一节点同一参数连续改（拖滑条逐 tick）
    // 只记一步，停手超过 1 秒或换参数才记新步。
    QString m_lastParamNodeId;
    QString m_lastParamKey;
    qint64 m_lastParamEditMs = 0;
};

} // namespace mattebox::nodes
