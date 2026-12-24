// 节点图模型实现（见 graph_model.h / docs/NODE_DESIGN.md）。
#include "graph_model.h"

#include <QDateTime>
#include <QJsonArray>
#include <algorithm>
#include <cmath>

namespace mattebox::nodes {

namespace {
constexpr int kMaxUndoSteps = 40; // WiKey 整图快照 40 步

QJsonObject pointToJson(const QPointF &point)
{
    return {{QStringLiteral("x"), point.x()},
            {QStringLiteral("y"), point.y()}};
}
QPointF pointFromJson(const QJsonValue &value)
{
    const QJsonObject obj = value.toObject();
    // 坐标钳回画布能承受的范围：第3轮实测手改工程 x=1e300
    // 节点飞到无穷远，适配视图/平移换算跟着失控，节点找不回。
    auto clampCoord = [](double v) {
        return std::isfinite(v) ? qBound(-1e6, v, 1e6) : 0.0;
    };
    return {clampCoord(obj.value(QStringLiteral("x")).toDouble()),
            clampCoord(obj.value(QStringLiteral("y")).toDouble())};
}
} // namespace

GraphModel::GraphModel(QObject *parent) : QObject(parent) {}

void GraphModel::setSettings(const GraphSettings &settings)
{
    m_settings = settings;
    emit graphChanged();
}

const NodeInstance *GraphModel::node(const QString &nodeId) const
{
    for (const NodeInstance &instance : m_nodes)
        if (instance.id == nodeId)
            return &instance;
    return nullptr;
}

NodeInstance *GraphModel::node(const QString &nodeId)
{
    for (NodeInstance &instance : m_nodes)
        if (instance.id == nodeId)
            return &instance;
    return nullptr;
}

const Connection *GraphModel::connection(const QString &connectionId) const
{
    for (const Connection &conn : m_connections)
        if (conn.id == connectionId)
            return &conn;
    return nullptr;
}

QString GraphModel::nextId(const QString &prefix)
{
    QString id;
    bool taken = false;
    do {
        id = prefix + QString::number(++m_idCounter);
        // 框 id 也要查：工程里已有 f100、计数器还没走到时，
        // 只查节点/连线会造出重复框 id，删框/改名会动错框。
        taken = node(id) || connection(id);
        if (!taken)
            for (const FrameBox &frame : m_frames)
                if (frame.id == id)
                    taken = true;
    } while (taken);
    return id;
}

void GraphModel::pushUndoSnapshot()
{
    if (m_suppressUndo > 0)
        return;
    m_undoStack.append(toJson());
    if (m_undoStack.size() > kMaxUndoSteps)
        m_undoStack.removeFirst();
    m_redoStack.clear();
}

void GraphModel::beginUndoGroup()
{
    if (m_suppressUndo == 0)
        pushUndoSnapshot();
    ++m_suppressUndo;
}

void GraphModel::endUndoGroup()
{
    if (m_suppressUndo <= 0)
        return;
    --m_suppressUndo;
    // 组内图没变（改接失败已恢复原线、放置失败等）：撤掉这步
    // 空快照，免得用户按一次撤销什么都没发生。
    if (m_suppressUndo == 0 && !m_undoStack.isEmpty()
        && m_undoStack.last() == toJson())
        m_undoStack.removeLast();
}

void GraphModel::clearUndoHistory()
{
    m_undoStack.clear();
    m_redoStack.clear();
}

bool GraphModel::undo()
{
    if (m_undoStack.isEmpty())
        return false;
    m_redoStack.append(toJson());
    applySnapshot(m_undoStack.takeLast());
    return true;
}

bool GraphModel::redo()
{
    if (m_redoStack.isEmpty())
        return false;
    m_undoStack.append(toJson());
    if (m_undoStack.size() > kMaxUndoSteps)
        m_undoStack.removeFirst();
    applySnapshot(m_redoStack.takeLast());
    return true;
}

void GraphModel::applySnapshot(const QJsonObject &graph)
{
    QString error;
    // 抑制计数 >0 时 fromJson 不清撤销历史（撤销/重做/插入回滚
    // 都靠历史还在）；真正打开工程走 fromJson 才清。
    ++m_suppressUndo;
    fromJson(graph, &error); // 快照是自己产的，不会失败
    --m_suppressUndo;
}

QString GraphModel::addNode(const QString &typeId, const QPointF &position,
                            QString *error)
{
    const NodeTypeDef *def = findNodeType(typeId);
    if (!def) {
        if (error)
            *error = QStringLiteral("不认识的节点类型：%1").arg(typeId);
        return QString();
    }
    pushUndoSnapshot();
    NodeInstance instance;
    instance.id = nextId(QStringLiteral("n"));
    instance.typeId = typeId;
    // 名字在图内唯一：删掉导入1后同类计数会算出已有的导入2，
    // 两个同名节点在参数栏/报错里分不清。从计数+1 起往上找空号。
    int sameType = 0;
    for (const NodeInstance &existing : m_nodes)
        if (existing.typeId == typeId)
            ++sameType;
    int suffix = sameType + 1;
    auto nameTaken = [this](const QString &candidate) {
        for (const NodeInstance &existing : m_nodes)
            if (existing.name == candidate)
                return true;
        return false;
    };
    while (nameTaken(def->name + QString::number(suffix)))
        ++suffix;
    instance.name = def->name + QString::number(suffix);
    instance.position = position;
    instance.params = defaultParams(*def);
    m_nodes.append(instance);
    emit graphChanged();
    return instance.id;
}

bool GraphModel::removeNodes(const QStringList &nodeIds, bool bridge,
                             QStringList *warnings)
{
    QStringList existing;
    for (const QString &id : nodeIds)
        if (node(id) && !existing.contains(id))
            existing.append(id);
    if (existing.isEmpty())
        return false;
    pushUndoSnapshot();
    if (bridge) {
        // 桥接：被删节点的每个上游输出 → 每个下游输入，类型兼容
        // 且目标口没被别的线占着才接；接不上记 warning（照 WiKey：
        // 圆口超限放弃桥接并警告，不静默丢线）。
        // 按端口语义配对（bridgePairScore）：主图→主图、
        // 蒙版→蒙版，参考/效果蒙版不参与；每个下游口只接
        // 分数最高的一条。以前上游×下游交叉全接，精修的
        // 前景/Alpha 两路会被接反、还互相顶掉。
        struct Pending { QString fromNode, fromPort, toNode, toPort; };
        struct Candidate { Pending pending; int score; };
        QVector<Candidate> candidates;
        for (const Connection &in : m_connections) {
            if (!existing.contains(in.toNode)
                || existing.contains(in.fromNode))
                continue;
            const NodeInstance *upstream = node(in.fromNode);
            const NodeInstance *deleted = node(in.toNode);
            const PortDef *upOut = upstream && upstream->type()
                ? upstream->type()->outputPort(in.fromPort) : nullptr;
            const PortDef *delIn = deleted && deleted->type()
                ? deleted->type()->inputPort(in.toPort) : nullptr;
            if (!upOut || !delIn)
                continue;
            for (const Connection &out : m_connections) {
                if (out.fromNode != in.toNode
                    || existing.contains(out.toNode))
                    continue;
                const NodeInstance *downstream = node(out.toNode);
                const PortDef *delOut = deleted->type()
                    ->outputPort(out.fromPort);
                const PortDef *downIn = downstream && downstream->type()
                    ? downstream->type()->inputPort(out.toPort) : nullptr;
                if (!delOut || !downIn)
                    continue;
                const int score =
                    bridgePairScore(*upOut, *delIn, *delOut, *downIn);
                if (score > -1000)
                    candidates.append(
                        {{in.fromNode, in.fromPort, out.toNode,
                          out.toPort},
                         score});
            }
        }
        std::sort(candidates.begin(), candidates.end(),
                  [](const Candidate &a, const Candidate &b) {
                      return a.score > b.score;
                  });
        QVector<Pending> pending;
        QStringList claimedDownstreamPorts;
        for (const Candidate &candidate : candidates) {
            const QString portKey = candidate.pending.toNode
                + QLatin1Char('/') + candidate.pending.toPort;
            if (claimedDownstreamPorts.contains(portKey))
                continue; // 每下游口只接一条最佳
            claimedDownstreamPorts.append(portKey);
            pending.append(candidate.pending);
        }
        // 先删节点和相关连线，再逐个尝试桥接（内部版不记快照，
        // 整次删除只占一步撤销）。
        m_connections.erase(
            std::remove_if(m_connections.begin(), m_connections.end(),
                           [&](const Connection &conn) {
                               return existing.contains(conn.fromNode)
                                   || existing.contains(conn.toNode);
                           }),
            m_connections.end());
        m_nodes.erase(
            std::remove_if(m_nodes.begin(), m_nodes.end(),
                           [&](const NodeInstance &instance) {
                               return existing.contains(instance.id);
                           }),
            m_nodes.end());
        for (FrameBox &frame : m_frames)
            for (const QString &id : existing)
                frame.nodeIds.removeAll(id);
        ++m_suppressUndo;
        for (const Pending &item : pending) {
            QString error;
            if (connectInternal(item.fromNode, item.fromPort,
                                item.toNode, item.toPort, &error).isEmpty()
                && warnings) {
                *warnings << QStringLiteral("删节点后桥接没接上：%1")
                                 .arg(error);
            }
        }
        --m_suppressUndo;
        emit graphChanged();
        return true;
    }
    m_connections.erase(
        std::remove_if(m_connections.begin(), m_connections.end(),
                       [&](const Connection &conn) {
                           return existing.contains(conn.fromNode)
                               || existing.contains(conn.toNode);
                       }),
        m_connections.end());
    m_nodes.erase(
        std::remove_if(m_nodes.begin(), m_nodes.end(),
                       [&](const NodeInstance &instance) {
                           return existing.contains(instance.id);
                       }),
        m_nodes.end());
    for (FrameBox &frame : m_frames)
        for (const QString &id : existing)
            frame.nodeIds.removeAll(id);
    emit graphChanged();
    return true;
}

QStringList GraphModel::duplicateNodes(const QStringList &nodeIds,
                                       const QPointF &offset)
{
    QStringList sources;
    for (const QString &id : nodeIds)
        if (node(id) && !sources.contains(id))
            sources.append(id);
    if (sources.isEmpty())
        return {};
    pushUndoSnapshot();
    QHash<QString, QString> idMap;
    QStringList newIds;
    for (const QString &id : sources) {
        const NodeInstance *source = node(id);
        NodeInstance copy = *source;
        copy.id = nextId(QStringLiteral("n"));
        // 副本名唯一：连复制两次不能都叫「抠像1 副本」。
        QString name = source->name + QStringLiteral(" 副本");
        int suffix = 2;
        auto nameTaken = [this](const QString &candidate) {
            for (const NodeInstance &existing : m_nodes)
                if (existing.name == candidate)
                    return true;
            return false;
        };
        while (nameTaken(name))
            name = source->name + QStringLiteral(" 副本")
                + QString::number(suffix++);
        copy.name = name;
        copy.position = source->position + offset;
        copy.state = NodeState::Dirty; // 副本没跑过，结果不跟着复制
        copy.outputs = QJsonObject();
        copy.progress = 0;
        copy.lastError.clear();
        copy.dirtyWhileRunning = false;
        idMap.insert(id, copy.id);
        newIds.append(copy.id);
        m_nodes.append(copy);
    }
    // 先拍一份连线列表再遍历：边遍历 m_connections 边 append
    // 副本线会让 QVector 扩容、迭代器失效（未定义行为）。
    const QVector<Connection> originalConnections = m_connections;
    for (const Connection &conn : originalConnections) {
        if (!idMap.contains(conn.fromNode) || !idMap.contains(conn.toNode))
            continue;
        Connection copy = conn;
        copy.id = nextId(QStringLiteral("c"));
        copy.fromNode = idMap.value(conn.fromNode);
        copy.toNode = idMap.value(conn.toNode);
        for (QPointF &waypoint : copy.waypoints)
            waypoint += offset;
        m_connections.append(copy);
    }
    emit graphChanged();
    return newIds;
}

bool GraphModel::renameNode(const QString &nodeId, const QString &name)
{
    NodeInstance *instance = node(nodeId);
    if (!instance || name.trimmed().isEmpty())
        return false;
    if (instance->name == name.trimmed())
        return true; // 没改不记撤销步
    // 防重名：两个同名节点在参数栏/报错里分不清（添加/复制
    // 都保证唯一，改名也不能破例）。调用方收到 false 要提示。
    for (const NodeInstance &other : m_nodes)
        if (other.id != nodeId && other.name == name.trimmed())
            return false;
    pushUndoSnapshot();
    instance->name = name.trimmed();
    emit nodeChanged(nodeId);
    emit graphChanged();
    return true;
}

void GraphModel::moveNode(const QString &nodeId, const QPointF &position)
{
    // 拖动过程不记快照（画布在拖动开始时记一步），只更新位置。
    if (NodeInstance *instance = node(nodeId)) {
        instance->position = position;
        emit nodeChanged(nodeId);
    }
}

bool GraphModel::setParam(const QString &nodeId, const QString &key,
                          const QJsonValue &valueIn)
{
    NodeInstance *instance = node(nodeId);
    if (!instance)
        return false;
    QJsonValue value = valueIn;
    // 数值参数按 ParamDef 钳回范围再存：工程里手改出
    // fps=1e308、面板填大数，都不能让后面的 int 转换溢出
    // （未定义行为）或把极值发给桥。NaN 回默认值。
    if (const NodeTypeDef *type = instance->type()) {
        if (const ParamDef *def = type->param(key)) {
            if (def->type == ParamType::Int
                || def->type == ParamType::Double) {
                double number = value.toDouble(
                    def->defaultValue.toDouble());
                if (std::isnan(number))
                    number = def->defaultValue.toDouble();
                number = qBound(def->minValue, number, def->maxValue);
                value = def->type == ParamType::Int
                    ? QJsonValue(int(std::round(number)))
                    : QJsonValue(number);
            }
        }
    }
    if (instance->params.value(key) == value)
        return false; // 没变不标脏、不记步（调用方靠它判真改）
    // 改参清 redo：撤销后改了参数，旧 redo 快照里没有这次
    // 改动，按重做会把改参吞掉。同一参数连续改（拖滑条）
    // 合并成一步撤销，停手 1 秒或换参数才记新步。
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    const bool coalesce = m_suppressUndo == 0
        && m_lastParamNodeId == nodeId && m_lastParamKey == key
        && now - m_lastParamEditMs < 1000;
    if (!coalesce)
        pushUndoSnapshot(); // 内部清 redo
    else
        m_redoStack.clear();
    m_lastParamNodeId = nodeId;
    m_lastParamKey = key;
    m_lastParamEditMs = now;
    instance->params.insert(key, value);
    if (instance->typeId == QStringLiteral("refine")) {
        // 外扩按模型默认（2026-12-22 实测）：ViTMatte-B 30，
        // PixelMatte PRX/HiDream FP8 50（核宽）。用户手动调过
        // 外扩（outer_dilate_manual）后切模型不覆盖；旧工程
        // 已存的外扩值在 fromJson 里标为手动，同样不被改写。
        if (key == QStringLiteral("outer_dilate")) {
            instance->params.insert(
                QStringLiteral("outer_dilate_manual"), true);
        } else if (key == QStringLiteral("model")
                   && !instance->params.value(
                           QStringLiteral("outer_dilate_manual"))
                           .toBool(false)) {
            const QString modelId = value.toString();
            const int fallback =
                (modelId == QStringLiteral("pixelmatte_prx7b")
                 || modelId
                        == QStringLiteral("pixelmatte_hidream8b"))
                    ? 50
                    : 30;
            instance->params.insert(
                QStringLiteral("outer_dilate"), fallback);
        }
    }
    if (instance->typeId == "loader" && key == "path") {
        // 换素材和清理旧提示共用一次撤销快照。沿图像路径查找，跳过蒙版支路。
        QSet<QString> affected{nodeId};
        QStringList pending{nodeId};
        while (!pending.isEmpty()) {
            const auto from = pending.takeLast();
            for (const auto &edge : std::as_const(m_connections)) {
                if (edge.fromNode != from || affected.contains(edge.toNode)
                    || edge.toPort == "effect_mask" || edge.toPort == "mask"
                    || edge.toPort == "strength") continue;
                auto *target = node(edge.toNode);
                if (!target || target->typeId == "loader") continue;
                affected.insert(edge.toNode);
                if (target->typeId != "select") {
                    pending.append(edge.toNode);
                    continue;
                }
                for (const auto *legacy : {"points", "labels", "box", "reference_frame"})
                    target->params.remove(legacy);
                target->params["prompts"] = QJsonArray();
                target->params["frame_idx"] = 0;
                target->outputs = {};
            }
        }
    }
    markDirtyFrom(nodeId);
    emit nodeChanged(nodeId);
    emit graphChanged();
    return true;
}

void GraphModel::setPassThrough(const QString &nodeId, bool passThrough)
{
    if (NodeInstance *instance = node(nodeId)) {
        if (instance->passThrough == passThrough)
            return;
        pushUndoSnapshot();
        instance->passThrough = passThrough;
        markDirtyFrom(nodeId);
        emit graphChanged();
    }
}

void GraphModel::setNodeState(const QString &nodeId, NodeState state,
                              const QString &errorText)
{
    if (NodeInstance *instance = node(nodeId)) {
        instance->state = state;
        if (state == NodeState::Running)
            instance->dirtyWhileRunning = false; // 新一轮从干净开始记
        instance->lastError = errorText;
        if (state != NodeState::Running)
            instance->progress = state == NodeState::Done ? 100 : 0;
        emit nodeChanged(nodeId);
    }
}

void GraphModel::setNodeProgress(const QString &nodeId, double percent)
{
    if (NodeInstance *instance = node(nodeId)) {
        instance->progress = qBound(0.0, percent, 100.0);
        emit nodeChanged(nodeId);
    }
}

void GraphModel::setNodeOutputs(const QString &nodeId,
                                const QJsonObject &outputs)
{
    if (NodeInstance *instance = node(nodeId)) {
        instance->outputs = outputs;
        emit nodeChanged(nodeId);
    }
}

bool GraphModel::reaches(const QString &from, const QString &target,
                         QStringList *visited) const
{
    if (from == target)
        return true;
    if (visited->contains(from))
        return false;
    visited->append(from);
    for (const QString &next : downstreamNodes(from))
        if (reaches(next, target, visited))
            return true;
    return false;
}

bool GraphModel::wouldCreateCycle(const QString &fromNode,
                                  const QString &toNode) const
{
    QStringList visited;
    return reaches(toNode, fromNode, &visited);
}

QString GraphModel::connectNodes(const QString &fromNode,
                                 const QString &fromPort,
                                 const QString &toNode, const QString &toPort,
                                 QString *error)
{
    return connectInternal(fromNode, fromPort, toNode, toPort, error);
}

QString GraphModel::connectInternal(const QString &fromNode,
                                 const QString &fromPort,
                                 const QString &toNode, const QString &toPort,
                                 QString *error)
{
    auto fail = [&](const QString &message) {
        if (error)
            *error = message;
        return QString();
    };
    const NodeInstance *source = node(fromNode);
    const NodeInstance *target = node(toNode);
    if (!source || !target)
        return fail(QStringLiteral("连线的节点不存在。"));
    if (fromNode == toNode)
        return fail(QStringLiteral("节点不能连到自己身上。"));
    const PortDef *out = source->type() ? source->type()->outputPort(fromPort)
                                        : nullptr;
    const PortDef *in = target->type() ? target->type()->inputPort(toPort)
                                       : nullptr;
    if (!out)
        return fail(QStringLiteral("「%1」没有输出口 %2（方向反了？"
                                   "左入右出）。")
                        .arg(source->name, fromPort));
    if (!in)
        return fail(QStringLiteral("「%1」没有输入口 %2（方向反了？"
                                   "左入右出）。")
                        .arg(target->name, toPort));
    QString reason;
    if (!portsCompatible(out->type, in->type, &reason))
        return fail(reason);
    for (const Connection &conn : m_connections) {
        if (conn.fromNode == fromNode && conn.fromPort == fromPort
            && conn.toNode == toNode && conn.toPort == toPort)
            return fail(QStringLiteral("这条线已经有了，不用重复连。"));
    }
    if (wouldCreateCycle(fromNode, toNode))
        return fail(QStringLiteral("这样连会成环：下游又绕回上游，"
                                   "没法算。换个接法。"));
    pushUndoSnapshot();
    if (!in->multi) {
        // 圆口单线：新线替换旧线。
        m_connections.erase(
            std::remove_if(m_connections.begin(), m_connections.end(),
                           [&](const Connection &conn) {
                               return conn.toNode == toNode
                                   && conn.toPort == toPort;
                           }),
            m_connections.end());
    }
    Connection conn;
    conn.id = nextId(QStringLiteral("c"));
    conn.fromNode = fromNode;
    conn.fromPort = fromPort;
    conn.toNode = toNode;
    conn.toPort = toPort;
    m_connections.append(conn);
    markDirtyFrom(toNode);
    emit graphChanged();
    return conn.id;
}

bool GraphModel::disconnect(const QString &connectionId)
{
    return disconnectInternal(connectionId);
}

bool GraphModel::disconnectInternal(const QString &connectionId)
{
    for (int i = 0; i < m_connections.size(); ++i) {
        if (m_connections.at(i).id == connectionId) {
            pushUndoSnapshot();
            const QString toNode = m_connections.at(i).toNode;
            m_connections.removeAt(i);
            markDirtyFrom(toNode);
            emit graphChanged();
            return true;
        }
    }
    return false;
}

bool GraphModel::insertNodeOnConnection(const QString &connectionId,
                                        const QString &nodeId,
                                        QString *error)
{
    const Connection *conn = connection(connectionId);
    NodeInstance *instance = node(nodeId);
    if (!conn || !instance || !instance->type()) {
        if (error)
            *error = QStringLiteral("连线或节点不存在，没法插入。");
        return false;
    }
    if (instance->type()->inputs.isEmpty()
        || instance->type()->outputs.isEmpty()) {
        if (error)
            *error = QStringLiteral("「%1」没有输入或输出口，"
                                    "插不进连线中间。").arg(instance->name);
        return false;
    }
    const Connection original = *conn;
    if (nodeId == original.fromNode || nodeId == original.toNode) {
        if (error)
            *error = QStringLiteral("「%1」就是这条线的端点，"
                                    "不能再插进自己这条线。")
                         .arg(instance->name);
        return false;
    }
    // 选口按语义打分（见 node_types.h）：蒙版线插抠像进蒙版口，
    // 不进第一个素材口；效果蒙版口只有没别的选择时才用。
    const NodeInstance *fromNode = node(original.fromNode);
    const NodeInstance *toNode = node(original.toNode);
    const PortDef *fromPort = fromNode && fromNode->type()
        ? fromNode->type()->outputPort(original.fromPort)
        : nullptr;
    const PortDef *toPort = toNode && toNode->type()
        ? toNode->type()->inputPort(original.toPort)
        : nullptr;
    if (!fromPort || !toPort) {
        if (error)
            *error = QStringLiteral("这条线的端口对不上注册表，没法插入。");
        return false;
    }
    const QString inPort =
        bestInputPortId(fromPort->type, *instance->type());
    const QString outPort =
        bestOutputPortId(*instance->type(), toPort->type);
    if (inPort.isEmpty() || outPort.isEmpty()) {
        if (error)
            *error = QStringLiteral(
                         "「%1」没有能接这条线的口（上游是%2，下游要%3），"
                         "插不进去。")
                         .arg(instance->name, portTypeName(fromPort->type),
                              portTypeName(toPort->type));
        return false;
    }
    // 选中的输入口已被别的线占着时不硬插：单线口新线会静默
    // 顶掉旧线，用户只看到线没了。先说清，让他自己断旧线。
    for (const Connection &existing : m_connections) {
        if (existing.toNode == nodeId && existing.toPort == inPort) {
            const NodeInstance *occupier = node(existing.fromNode);
            if (error)
                *error = QStringLiteral(
                             "「%1」的「%2」口已经接了「%3」，插入会顶掉"
                             "那条线。先断开它再插入。")
                             .arg(instance->name,
                                  instance->type()->inputPort(inPort)->name,
                                  occupier ? occupier->name
                                           : existing.fromNode);
            return false;
        }
    }
    // 回滚快照自己拍：复合操作组内调用时 pushUndoSnapshot 被
    // 抑制，拿撤销栈顶当快照会拿错（甚至栈空崩）。
    const QJsonObject snapshot = toJson();
    const bool ownUndoStep = m_suppressUndo == 0;
    pushUndoSnapshot();
    ++m_suppressUndo;
    disconnectInternal(connectionId);
    QString connectError;
    const bool okIn = !connectInternal(original.fromNode, original.fromPort,
                                       nodeId, inPort, &connectError).isEmpty();
    const bool okOut = okIn
        && !connectInternal(nodeId, outPort, original.toNode,
                            original.toPort, &connectError).isEmpty();
    --m_suppressUndo;
    if (!okIn || !okOut) {
        // 插入失败整步回滚，不留半截线。
        applySnapshot(snapshot);
        if (ownUndoStep && !m_undoStack.isEmpty())
            m_undoStack.removeLast();
        if (error)
            *error = QStringLiteral("插入失败：%1").arg(connectError);
        return false;
    }
    emit graphChanged();
    return true;
}

bool GraphModel::addWaypoint(const QString &connectionId, int index,
                             const QPointF &point)
{
    for (Connection &conn : m_connections) {
        if (conn.id == connectionId) {
            pushUndoSnapshot();
            conn.waypoints.insert(qBound(0, index, conn.waypoints.size()),
                                  point);
            emit graphChanged();
            return true;
        }
    }
    return false;
}

bool GraphModel::moveWaypoint(const QString &connectionId, int index,
                              const QPointF &point)
{
    for (Connection &conn : m_connections) {
        if (conn.id == connectionId && index >= 0
            && index < conn.waypoints.size()) {
            conn.waypoints[index] = point; // 拖动不记快照，开始时记
            emit graphChanged();
            return true;
        }
    }
    return false;
}

bool GraphModel::removeWaypoint(const QString &connectionId, int index)
{
    for (Connection &conn : m_connections) {
        if (conn.id == connectionId && index >= 0
            && index < conn.waypoints.size()) {
            pushUndoSnapshot();
            conn.waypoints.removeAt(index);
            emit graphChanged();
            return true;
        }
    }
    return false;
}

bool GraphModel::setConnectionWaypoints(
    const QString &connectionId, const QVector<QPointF> &waypoints)
{
    for (Connection &conn : m_connections) {
        if (conn.id == connectionId) {
            conn.waypoints = waypoints;
            emit graphChanged();
            return true;
        }
    }
    return false;
}

QString GraphModel::addFrame(const QStringList &nodeIds, const QString &name,
                             QString *error)
{
    QStringList members;
    for (const QString &id : nodeIds)
        if (node(id) && frameOfNode(id).isEmpty()
            && !members.contains(id))
            members.append(id); // 已入框的不转移（照 WiKey）
    if (members.isEmpty()) {
        if (error)
            *error = QStringLiteral("没有可入框的节点（选中的都已在别的框里，"
                                    "或没选中节点）。");
        return QString();
    }
    pushUndoSnapshot();
    FrameBox frame;
    frame.id = nextId(QStringLiteral("f"));
    frame.name = name.isEmpty() ? QStringLiteral("框") : name;
    frame.nodeIds = members;
    m_frames.append(frame);
    emit graphChanged();
    return frame.id;
}

bool GraphModel::removeFrame(const QString &frameId)
{
    for (int i = 0; i < m_frames.size(); ++i) {
        if (m_frames.at(i).id == frameId) {
            pushUndoSnapshot();
            m_frames.removeAt(i);
            emit graphChanged();
            return true;
        }
    }
    return false;
}

bool GraphModel::renameFrame(const QString &frameId, const QString &name)
{
    for (FrameBox &frame : m_frames) {
        if (frame.id == frameId && !name.trimmed().isEmpty()) {
            if (frame.name == name.trimmed())
                return true;
            for (const FrameBox &other : m_frames)
                if (other.id != frameId && other.name == name.trimmed())
                    return false; // 框名也防重，免得两个框分不清
            pushUndoSnapshot();
            frame.name = name.trimmed();
            emit graphChanged();
            return true;
        }
    }
    return false;
}

bool GraphModel::setFrameStyle(const QString &frameId, const QColor &color,
                               double brightness, int fontSize)
{
    for (FrameBox &frame : m_frames) {
        if (frame.id == frameId) {
            if (frame.color == color && frame.brightness == brightness
                && frame.fontSize == fontSize)
                return true;
            pushUndoSnapshot();
            frame.color = color;
            frame.brightness = brightness;
            frame.fontSize = fontSize;
            emit graphChanged();
            return true;
        }
    }
    return false;
}

bool GraphModel::setFrameMembers(const QString &frameId,
                                 const QStringList &nodeIds)
{
    for (int i = 0; i < m_frames.size(); ++i) {
        if (m_frames.at(i).id != frameId)
            continue;
        QStringList members;
        for (const QString &id : nodeIds)
            if (node(id) && !members.contains(id))
                members.append(id);
        if (members == m_frames.at(i).nodeIds)
            return true; // 没变不记撤销步
        // 成员变化也要记撤销步：以前只有空框删除记步，拖节点
        // 入框/甩出框后按撤销会退到更早的操作，框成员却没还原。
        pushUndoSnapshot();
        if (members.isEmpty()) {
            // 空框自动删（照 WiKey）。
            m_frames.removeAt(i);
        } else {
            m_frames[i].nodeIds = members;
        }
        emit graphChanged();
        return true;
    }
    return false;
}

QString GraphModel::frameOfNode(const QString &nodeId) const
{
    for (const FrameBox &frame : m_frames)
        if (frame.nodeIds.contains(nodeId))
            return frame.id;
    return QString();
}

QStringList GraphModel::upstreamNodes(const QString &nodeId) const
{
    QStringList result;
    for (const Connection &conn : m_connections)
        if (conn.toNode == nodeId && !result.contains(conn.fromNode))
            result.append(conn.fromNode);
    return result;
}

QStringList GraphModel::downstreamNodes(const QString &nodeId) const
{
    QStringList result;
    for (const Connection &conn : m_connections)
        if (conn.fromNode == nodeId && !result.contains(conn.toNode))
            result.append(conn.toNode);
    return result;
}

QStringList GraphModel::allDownstream(const QString &nodeId) const
{
    QStringList result;
    QStringList queue = downstreamNodes(nodeId);
    while (!queue.isEmpty()) {
        const QString current = queue.takeFirst();
        if (result.contains(current))
            continue;
        result.append(current);
        queue += downstreamNodes(current);
    }
    return result;
}

void GraphModel::markDirtyFrom(const QString &nodeId)
{
    QStringList targets = allDownstream(nodeId);
    targets.prepend(nodeId);
    for (const QString &id : targets) {
        if (NodeInstance *instance = node(id)) {
            if (instance->state == NodeState::Running
                || instance->state == NodeState::Paused)
                instance->dirtyWhileRunning = true; // 收尾标 Dirty
            else
                instance->state = NodeState::Dirty;
            emit nodeChanged(id);
        }
    }
}

bool GraphModel::consumeDirtyWhileRunning(const QString &nodeId)
{
    NodeInstance *instance = node(nodeId);
    if (!instance)
        return false;
    const bool dirty = instance->dirtyWhileRunning;
    instance->dirtyWhileRunning = false;
    return dirty;
}

QJsonObject GraphModel::toJson() const
{
    QJsonArray nodes;
    for (const NodeInstance &instance : m_nodes) {
        nodes.append(QJsonObject{
            {QStringLiteral("id"), instance.id},
            {QStringLiteral("type"), instance.typeId},
            {QStringLiteral("name"), instance.name},
            {QStringLiteral("x"), instance.position.x()},
            {QStringLiteral("y"), instance.position.y()},
            {QStringLiteral("params"), instance.params},
            {QStringLiteral("outputs"), instance.outputs},
            {QStringLiteral("state"), nodeStateId(instance.state)},
            {QStringLiteral("pass_through"), instance.passThrough},
        });
    }
    QJsonArray connections;
    for (const Connection &conn : m_connections) {
        QJsonArray waypoints;
        for (const QPointF &point : conn.waypoints)
            waypoints.append(pointToJson(point));
        connections.append(QJsonObject{
            {QStringLiteral("id"), conn.id},
            {QStringLiteral("from_node"), conn.fromNode},
            {QStringLiteral("from_port"), conn.fromPort},
            {QStringLiteral("to_node"), conn.toNode},
            {QStringLiteral("to_port"), conn.toPort},
            {QStringLiteral("waypoints"), waypoints},
        });
    }
    QJsonArray frames;
    for (const FrameBox &frame : m_frames) {
        QJsonArray members;
        for (const QString &id : frame.nodeIds)
            members.append(id);
        frames.append(QJsonObject{
            {QStringLiteral("id"), frame.id},
            {QStringLiteral("name"), frame.name},
            {QStringLiteral("color"), frame.color.name()},
            {QStringLiteral("brightness"), frame.brightness},
            {QStringLiteral("font_size"), frame.fontSize},
            {QStringLiteral("node_ids"), members},
        });
    }
    return {{QStringLiteral("nodes"), nodes},
            {QStringLiteral("connections"), connections},
            {QStringLiteral("frames"), frames},
            {QStringLiteral("settings"),
             QJsonObject{
                 {QStringLiteral("auto_align"), m_settings.autoAlign},
                 {QStringLiteral("center_align"), m_settings.centerAlign},
                 {QStringLiteral("straight_lines"), m_settings.straightLines},
                 {QStringLiteral("snap_to_grid"), m_settings.snapToGrid},
                 {QStringLiteral("grid_step"), m_settings.gridStep},
                 {QStringLiteral("zoom"), m_settings.zoom},
                 {QStringLiteral("pan"), pointToJson(m_settings.pan)},
             }}};
}

bool GraphModel::fromJson(const QJsonObject &graph, QString *error)
{
    auto fail = [&](const QString &message) {
        if (error)
            *error = message;
        return false;
    };
    // nodes/connections 类型不对时说清是哪段坏了：第3轮实测
    // nodes 是字符串时 toArray() 静默变空，最后报“连线连到
    // 不存在的节点”，误导排查方向。
    if (!graph.value(QStringLiteral("nodes")).isArray()
        || !graph.value(QStringLiteral("connections")).isArray())
        return fail(QStringLiteral(
            "工程文件损坏：节点/连线段不是列表，工程没打开，"
            "当前图不受影响。检查是不是选错了文件，"
            "或打开同目录的 .autosave 自动保存。"));
    QVector<NodeInstance> nodes;
    QHash<QString, bool> seen;
    for (const QJsonValue &value : graph.value(QStringLiteral("nodes"))
                                      .toArray()) {
        const QJsonObject obj = value.toObject();
        NodeInstance instance;
        instance.id = obj.value(QStringLiteral("id")).toString();
        instance.typeId = obj.value(QStringLiteral("type")).toString();
        if (instance.id.isEmpty() || seen.contains(instance.id))
            return fail(QStringLiteral("工程里有节点 id 为空或重复：%1")
                            .arg(instance.id));
        seen.insert(instance.id, true);
        const NodeTypeDef *def = findNodeType(instance.typeId);
        if (!def)
            return fail(QStringLiteral("节点类型不认识：%1（可能是新版本"
                                       "工程，升级 MatteBox 再打开）")
                            .arg(instance.typeId));
        instance.name = obj.value(QStringLiteral("name")).toString(def->name);
        instance.position = pointFromJson(obj);
        // 参数先铺默认值再盖工程里的：新版加了参数，旧工程打开不缺键。
        instance.params = defaultParams(*def);
        const QJsonObject saved = obj.value(QStringLiteral("params"))
                                      .toObject();
        for (auto it = saved.begin(); it != saved.end(); ++it) {
            QJsonValue value = it.value();
            // 数值极值钳回 ParamDef 范围（fps=1e308 这类手改
            // 工程不能让参数面板 int 转换溢出）；NaN 回默认。
            if (const ParamDef *paramDef = def->param(it.key())) {
                if (paramDef->type == ParamType::Int
                    || paramDef->type == ParamType::Double) {
                    double number = value.toDouble(
                        paramDef->defaultValue.toDouble());
                    if (std::isnan(number))
                        number = paramDef->defaultValue.toDouble();
                    number = qBound(paramDef->minValue, number,
                                    paramDef->maxValue);
                    value = paramDef->type == ParamType::Int
                        ? QJsonValue(int(std::round(number)))
                        : QJsonValue(number);
                }
            }
            instance.params.insert(it.key(), value);
        }
        if (instance.typeId == QStringLiteral("refine")
            && saved.contains(QStringLiteral("outer_dilate"))
            && !saved.contains(
                   QStringLiteral("outer_dilate_manual"))) {
            // 旧工程已存的外扩值原样保留：标为手动，切模型
            // 不被按模型默认值改写。
            instance.params.insert(
                QStringLiteral("outer_dilate_manual"), true);
        }
        if (instance.typeId == QStringLiteral("cleanplate")) {
            // 旧版清洁板参数迁移：sample_colors JSON / 单阈值 /
            // 单 crop 换成背景色 RGB + 阈值低高 + 四边裁切，
            // 旧工程打开颜色不丢、不回默认纯绿。
            if (!saved.contains(QStringLiteral("bg_r"))) {
                const QJsonArray samples =
                    saved.value(QStringLiteral("sample_colors"))
                        .toArray();
                if (!samples.isEmpty()
                    && samples.first().isArray()
                    && samples.first().toArray().size() == 3) {
                    const QJsonArray rgb =
                        samples.first().toArray();
                    instance.params.insert(QStringLiteral("bg_r"),
                                           rgb.at(0).toDouble());
                    instance.params.insert(QStringLiteral("bg_g"),
                                           rgb.at(1).toDouble());
                    instance.params.insert(QStringLiteral("bg_b"),
                                           rgb.at(2).toDouble());
                }
            }
            if (!saved.contains(QStringLiteral("threshold_low"))
                && saved.contains(QStringLiteral("threshold"))) {
                const double dist =
                    saved.value(QStringLiteral("threshold"))
                        .toDouble(42);
                instance.params.insert(
                    QStringLiteral("threshold_low"),
                    qBound(0.0, 1.0 - dist / 441.7, 1.0));
                instance.params.insert(
                    QStringLiteral("threshold_high"), 1.0);
            }
            // 第二轮判据换差分尺：第一轮默认阈值 0.55/0.85 是
            // 欧氏距离口径，存着这对默认值的旧工程换新默认
            // 0.25/0.55，用户自己调过的值不动。
            if (qFuzzyCompare(saved.value(QStringLiteral(
                                    "threshold_low")).toDouble(-1),
                              0.55)
                && qFuzzyCompare(saved.value(QStringLiteral(
                                     "threshold_high")).toDouble(-1),
                                 0.85)) {
                instance.params.insert(
                    QStringLiteral("threshold_low"), 0.25);
                instance.params.insert(
                    QStringLiteral("threshold_high"), 0.55);
            }
            if (!saved.contains(QStringLiteral("crop_left"))
                && saved.contains(QStringLiteral("crop"))) {
                const int crop =
                    saved.value(QStringLiteral("crop")).toInt();
                for (const char *key :
                     {"crop_left", "crop_bottom", "crop_right",
                      "crop_top"})
                    instance.params.insert(
                        QString::fromLatin1(key), crop);
            }
        }
        if (instance.typeId == QStringLiteral("deltaKeyer")) {
            // 第二轮迁移：预蒙版阈值旧默认 0.55/0.85 换新默认；
            // Replace 旧模式名换手册四模式（桥也会迁移并警告）。
            if (qFuzzyCompare(saved.value(QStringLiteral(
                                    "pre_threshold_low")).toDouble(-1),
                              0.55)
                && qFuzzyCompare(saved.value(QStringLiteral(
                                     "pre_threshold_high")).toDouble(-1),
                                 0.85)) {
                instance.params.insert(
                    QStringLiteral("pre_threshold_low"), 0.25);
                instance.params.insert(
                    QStringLiteral("pre_threshold_high"), 0.55);
            }
            const QString replace = saved.value(
                QStringLiteral("replace_mode")).toString();
            if (replace == QStringLiteral("background_color"))
                instance.params.insert(
                    QStringLiteral("replace_mode"),
                    QStringLiteral("hard_color"));
            else if (replace == QStringLiteral("clean_plate"))
                instance.params.insert(
                    QStringLiteral("replace_mode"),
                    QStringLiteral("soft_color"));
        }
        instance.outputs = obj.value(QStringLiteral("outputs")).toObject();
        instance.state = nodeStateFromId(
            obj.value(QStringLiteral("state")).toString());
        if (instance.state == NodeState::Running
            || instance.state == NodeState::Paused)
            instance.state = NodeState::Dirty; // 打开工程时没有任务在跑
        instance.passThrough = obj.value(QStringLiteral("pass_through"))
                                   .toBool();
        nodes.append(instance);
    }
    // 连线语义校验：端口存在/方向、类型兼容、自连、重复线、单线
    // 输入口被两条线占、成环。坏线直接拒绝打开并说清是哪条——
    // 悄悄剔除会让工程打开后少线还不自知。校验全过才赋值给成员，
    // 拒绝时当前图原样不动。
    QHash<QString, const NodeInstance *> byId;
    for (const NodeInstance &instance : nodes)
        byId.insert(instance.id, &instance);
    QVector<Connection> connections;
    QHash<QString, bool> seenConnIds;
    const QJsonArray savedConnections =
        graph.value(QStringLiteral("connections")).toArray();
    for (int i = 0; i < savedConnections.size(); ++i) {
        const QJsonObject obj = savedConnections.at(i).toObject();
        Connection conn;
        conn.id = obj.value(QStringLiteral("id")).toString();
        conn.fromNode = obj.value(QStringLiteral("from_node")).toString();
        conn.fromPort = obj.value(QStringLiteral("from_port")).toString();
        conn.toNode = obj.value(QStringLiteral("to_node")).toString();
        conn.toPort = obj.value(QStringLiteral("to_port")).toString();
        for (const QJsonValue &point
             : obj.value(QStringLiteral("waypoints")).toArray())
            conn.waypoints.append(pointFromJson(point));
        const NodeInstance *source = byId.value(conn.fromNode);
        const NodeInstance *target = byId.value(conn.toNode);
        const QString line = QStringLiteral(
                                 "第 %1 条连线「%2 的 %3 口 → %4 的 %5 口」")
                                 .arg(i + 1)
                                 .arg(source ? source->name : conn.fromNode,
                                      conn.fromPort,
                                      target ? target->name : conn.toNode,
                                      conn.toPort);
        auto badLine = [&](const QString &reason) {
            return fail(QStringLiteral(
                            "工程里的%1有问题：%2工程没打开，"
                            "当前图不受影响。把这条线修好或删掉再打开。")
                            .arg(line, reason));
        };
        if (conn.id.isEmpty() || seenConnIds.contains(conn.id))
            return badLine(QStringLiteral("连线 id 为空或重复（%1）。")
                               .arg(conn.id));
        seenConnIds.insert(conn.id, true);
        if (!source || !target)
            return badLine(QStringLiteral("连到了不存在的节点。"));
        if (conn.fromNode == conn.toNode)
            return badLine(QStringLiteral("节点连到了自己身上。"));
        const PortDef *out = source->type()->outputPort(conn.fromPort);
        if (!out)
            return badLine(QStringLiteral("「%1」没有这个输出口"
                                          "（方向反了？左入右出）。")
                               .arg(source->name));
        const PortDef *in = target->type()->inputPort(conn.toPort);
        if (!in)
            return badLine(QStringLiteral("「%1」没有这个输入口"
                                          "（方向反了？左入右出）。")
                               .arg(target->name));
        QString reason;
        if (!portsCompatible(out->type, in->type, &reason))
            return badLine(reason);
        for (const Connection &existing : connections) {
            if (existing.fromNode == conn.fromNode
                && existing.fromPort == conn.fromPort
                && existing.toNode == conn.toNode
                && existing.toPort == conn.toPort)
                return badLine(QStringLiteral("这条线在工程里重复了。"));
            if (!in->multi && existing.toNode == conn.toNode
                && existing.toPort == conn.toPort)
                return badLine(
                    QStringLiteral("「%1」的「%2」口是单线口，"
                                   "已经被「%3」占了，一口不能接两条。")
                        .arg(target->name, in->name,
                             byId.value(existing.fromNode)->name));
        }
        // 成环：已接受的线里，从目标出发能走回源头就是环。
        QStringList stack{conn.toNode};
        QStringList visited;
        bool cycle = false;
        while (!stack.isEmpty() && !cycle) {
            const QString current = stack.takeLast();
            if (current == conn.fromNode) {
                cycle = true;
                break;
            }
            if (visited.contains(current))
                continue;
            visited.append(current);
            for (const Connection &existing : connections)
                if (existing.fromNode == current)
                    stack.append(existing.toNode);
        }
        if (cycle)
            return badLine(QStringLiteral("这样连成环了：下游又绕回"
                                          "上游，没法算。"));
        connections.append(conn);
    }
    QVector<FrameBox> frames;
    QHash<QString, bool> seenFrameIds;
    QHash<QString, bool> framedNodes;
    for (const QJsonValue &value : graph.value(QStringLiteral("frames"))
                                      .toArray()) {
        const QJsonObject obj = value.toObject();
        FrameBox frame;
        frame.id = obj.value(QStringLiteral("id")).toString();
        if (frame.id.isEmpty() || seenFrameIds.contains(frame.id))
            return fail(QStringLiteral(
                            "工程里有框 id 为空或重复：%1。工程没打开，"
                            "当前图不受影响。")
                            .arg(frame.id));
        seenFrameIds.insert(frame.id, true);
        frame.name = obj.value(QStringLiteral("name")).toString(
            QStringLiteral("框"));
        frame.color = QColor(obj.value(QStringLiteral("color"))
                                 .toString(QStringLiteral("#3a6ea5")));
        if (!frame.color.isValid())
            frame.color = QColor(0x3a, 0x6e, 0xa5);
        // 极值钳回样式卡的范围：手改工程写 brightness=1e9 /
        // font_size=100000 会让标题绘制和命中矩形失控。
        frame.brightness = qBound(
            0.2, obj.value(QStringLiteral("brightness")).toDouble(1.0),
            2.5);
        frame.fontSize = qBound(
            10, obj.value(QStringLiteral("font_size")).toInt(12), 36);
        for (const QJsonValue &member
             : obj.value(QStringLiteral("node_ids")).toArray()) {
            const QString memberId = member.toString();
            // 成员去重、一个节点只进一个框（先到的框算数），
            // 和 addFrame 的规矩一致。
            if (seen.contains(memberId) && !framedNodes.contains(memberId)) {
                framedNodes.insert(memberId, true);
                frame.nodeIds.append(memberId);
            }
        }
        if (!frame.nodeIds.isEmpty())
            frames.append(frame);
    }
    const QJsonObject settings = graph.value(QStringLiteral("settings"))
                                     .toObject();
    GraphSettings parsed;
    parsed.autoAlign = settings.value(QStringLiteral("auto_align"))
                           .toBool(true);
    parsed.centerAlign = settings.value(QStringLiteral("center_align"))
                             .toBool(false);
    parsed.straightLines = settings.value(QStringLiteral("straight_lines"))
                               .toBool(false);
    parsed.snapToGrid = settings.value(QStringLiteral("snap_to_grid"))
                            .toBool(false);
    // 网格步长/缩放钳回画布能承受的范围：grid_step=1 时网格
    // 绘制要画上万条线，zoom=0 会让坐标换算除零。
    parsed.gridStep =
        qBound(8, settings.value(QStringLiteral("grid_step")).toInt(24), 128);
    parsed.zoom =
        qBound(0.1, settings.value(QStringLiteral("zoom")).toDouble(1.0), 4.0);
    parsed.pan = pointFromJson(settings.value(QStringLiteral("pan")));
    // outputs 出处校验（2026-12-19 实测事故）：工程被脚本改过
    // params（换素材/换模型）但 outputs/state 还留着旧结果时，
    // state=Done 会让单帧预览直接显示旧图、永不重算，用户看到
    // 的和参数对不上。outputs 里记了出处的节点，加载时和当前
    // params 对一遍：对不上就清 outputs 标脏，下游连带标脏，
    // 选中节点时单帧预览按新参数自动重算。只查有明确出处的
    // 三类，不猜其它节点的 outputs。
    const auto normalizePath = [](QString path) {
        path.replace(QLatin1Char('\\'), QLatin1Char('/'));
        while (path.size() > 1 && path.endsWith(QLatin1Char('/')))
            path.chop(1);
        return path.toCaseFolded();
    };
    const auto samePath = [&normalizePath](const QString &a,
                                           const QString &b) {
        const QString na = normalizePath(a);
        const QString nb = normalizePath(b);
        if (na.isEmpty() || nb.isEmpty())
            return na == nb;
        // 相对/绝对写法互认：一个是另一个的完整尾段就算同一处。
        return na == nb || na.endsWith(QLatin1Char('/') + nb)
            || nb.endsWith(QLatin1Char('/') + na);
    };
    QSet<QString> stale;
    for (const NodeInstance &instance : nodes) {
        if (instance.outputs.isEmpty())
            continue;
        bool mismatch = false;
        if (instance.typeId == QStringLiteral("loader")) {
            const QString sourcePath =
                instance.outputs.value(QStringLiteral("image"))
                    .toObject()
                    .value(QStringLiteral("source"))
                    .toObject()
                    .value(QStringLiteral("path"))
                    .toString();
            const QString paramPath =
                instance.params.value(QStringLiteral("path")).toString();
            mismatch = !sourcePath.isEmpty()
                && !samePath(sourcePath, paramPath);
        } else if (instance.typeId
                   == QStringLiteral("copycatInference")) {
            const QString outModel =
                instance.outputs.value(QStringLiteral("copycat"))
                    .toObject()
                    .value(QStringLiteral("model_file"))
                    .toString();
            const QString paramModel =
                instance.params.value(QStringLiteral("model_file"))
                    .toString();
            mismatch = !outModel.isEmpty()
                && !samePath(outModel, paramModel);
        } else if (instance.typeId
                   == QStringLiteral("copycatTrain")) {
            const QString outDir =
                instance.outputs.value(QStringLiteral("copycat"))
                    .toObject()
                    .value(QStringLiteral("data_dir"))
                    .toString();
            const QString paramDir =
                instance.params.value(QStringLiteral("data_dir"))
                    .toString();
            // data_dir 留空是自动目录，outputs 记实际目录不算对不上；
            // 填了就要求 outputs 在它下面（桥会再拼节点名子目录）。
            if (!outDir.isEmpty() && !paramDir.isEmpty()) {
                const QString no = normalizePath(outDir);
                const QString np = normalizePath(paramDir);
                mismatch = no != np
                    && !no.startsWith(np + QLatin1Char('/'));
            }
        }
        if (mismatch)
            stale.insert(instance.id);
    }
    // 下游连带：上游结果作废，下游 Done 结果同样不能再当现行结果。
    bool grew = true;
    while (grew) {
        grew = false;
        for (const Connection &conn : connections) {
            if (stale.contains(conn.fromNode)
                && !stale.contains(conn.toNode)) {
                stale.insert(conn.toNode);
                grew = true;
            }
        }
    }
    for (NodeInstance &instance : nodes) {
        if (!stale.contains(instance.id))
            continue;
        instance.outputs = {};
        instance.state = NodeState::Dirty;
        instance.progress = 0;
    }
    m_nodes = nodes;
    m_connections = connections;
    m_frames = frames;
    m_settings = parsed;
    // 真正打开工程（不是撤销快照/粘贴组内）时清撤销历史：
    // 不然打开新工程后按撤销会退回上一个工程的图。
    if (m_suppressUndo == 0)
        clearUndoHistory();
    emit graphChanged();
    return true;
}

void GraphModel::clear()
{
    // clear 只用于建默认图/新工程：清历史不记步，免得撤销退回
    // 上一个工程。默认图搭建的每一步仍会记步，主窗口建完后
    // 调 clearUndoHistory 收尾。
    clearUndoHistory();
    m_nodes.clear();
    m_connections.clear();
    m_frames.clear();
    emit graphChanged();
}

} // namespace mattebox::nodes
