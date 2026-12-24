// 节点画布操作：放置/插入/连线/改接/桥接/复制粘贴/框/对齐/甩动。
// 全部走 GraphModel 校验；失败弹中文 toast + statusMessage，不静默。
#include "node_canvas.h"

#include "node_geometry.h"

#include "../controls/app_toast.h"

#include <QElapsedTimer>
#include <algorithm>
#include <QJsonArray>
#include <algorithm>

namespace mattebox::nodes {
namespace {

// 插入/删除后简单避让：以 fixedIds 的节点为起点，凡是和已
// 避让链重叠（横向留 24、纵向留 8）的节点整排右移到链尾
// 右边 48 处，被挪的节点再进链继续推它的下游——级联右移，
// 不然插入只挪直接下游、它又和再下游重叠（审计实测）。
// 只推同一行带里真重叠的，别行/故意摆开的节点不动。
void resolveOverlapsRight(GraphModel *model, const QStringList &fixedIds)
{
    QStringList chain = fixedIds;
    for (int guard = 0; guard < 64; ++guard) {
        bool moved = false;
        for (const NodeInstance &node : model->nodes()) {
            if (chain.contains(node.id))
                continue;
            const QRectF rect = geometry::nodeRect(node);
            qreal shiftTo = rect.left();
            for (const QString &fixedId : chain) {
                const NodeInstance *fixed = model->node(fixedId);
                if (!fixed)
                    continue;
                const QRectF fixedRect = geometry::nodeRect(*fixed);
                if (rect.intersects(fixedRect.adjusted(0, -8, 24, 8)))
                    shiftTo = qMax(shiftTo, fixedRect.right() + 48);
            }
            if (shiftTo > rect.left()) {
                model->moveNode(node.id,
                                node.position
                                    + QPointF(shiftTo - rect.left(), 0));
                chain.append(node.id);
                moved = true;
            }
        }
        if (!moved)
            break;
    }
}

// 复合操作一步撤销的 RAII 包裹：析构自动 end，提前 return
// 也不会漏（漏了抑制计数不归零，后面所有操作都不记撤销）。
struct UndoGroup {
    explicit UndoGroup(GraphModel *model) : m_model(model)
    {
        if (m_model)
            m_model->beginUndoGroup();
    }
    ~UndoGroup()
    {
        if (m_model)
            m_model->endUndoGroup();
    }
    GraphModel *m_model;
};

// Roto 直达导出（Hashimoto 2026-12-18 定）：新加 Roto画笔时，
// 若已有导出节点的 fg/alpha 还接在默认链精修上（或没接），
// 改接到 Roto 的 fg/alpha，免得 Roto 结果被未配置的默认链
// 挡在导出外。只改接精修来源，不动用户手动接的其他来源；
// 不用 Roto 时默认链照常。改接是普通连线，旧工程格式不变，
// 导出参数面板可一键切回。返回改接的导出节点名（没改回空）。
QString rewireExportToRoto(GraphModel *model, const QString &rotoId)
{
    QString rewiredName;
    for (const NodeInstance &node : model->nodes()) {
        if (node.typeId != QStringLiteral("export"))
            continue;
        bool fromRefineOrEmpty = true;
        for (const Connection &conn : model->connections()) {
            if (conn.toNode != node.id)
                continue;
            if (conn.toPort != QStringLiteral("fg")
                && conn.toPort != QStringLiteral("alpha"))
                continue;
            const NodeInstance *from = model->node(conn.fromNode);
            if (!from || from->typeId != QStringLiteral("refine"))
                fromRefineOrEmpty = false;
        }
        if (!fromRefineOrEmpty)
            continue;
        QString error;
        const QString fg = model->connectNodes(
            rotoId, QStringLiteral("fg"), node.id,
            QStringLiteral("fg"), &error);
        const QString alpha = model->connectNodes(
            rotoId, QStringLiteral("alpha"), node.id,
            QStringLiteral("alpha"), &error);
        if (!fg.isEmpty() && !alpha.isEmpty())
            rewiredName = node.name;
    }
    return rewiredName;
}

// DK 并联接法（Fusion Clean Plate + Delta Keyer，2026-12-20）：
// 新加 DK 时若图里已有清洁板，按手册并联双分支自动接好——
// 素材同时进清洁板和 DK 素材口，清洁板输出进 DK 品红清洁板口，
// 不是把清洁板串在素材和 DK 中间。只动自动插入接上的那根
// （DK 素材口来源正是清洁板时才改），用户手动接的不碰。
// 返回接上的清洁板节点名（没接回空）。
QString wireDeltaKeyerToCleanPlate(GraphModel *model, const QString &dkId)
{
    QString plateId;
    for (const Connection &conn : model->connections()) {
        if (conn.toNode != dkId
            || conn.toPort != QStringLiteral("image"))
            continue;
        const NodeInstance *from = model->node(conn.fromNode);
        if (from && from->typeId == QStringLiteral("cleanplate"))
            plateId = from->id;
    }
    if (plateId.isEmpty()) {
        for (const NodeInstance &node : model->nodes())
            if (node.typeId == QStringLiteral("cleanplate"))
                plateId = node.id;
    }
    if (plateId.isEmpty())
        return {};
    // 清洁板的素材来源（并联的另一路）。
    QString sourceNode, sourcePort;
    for (const Connection &conn : model->connections()) {
        if (conn.toNode == plateId
            && conn.toPort == QStringLiteral("image")) {
            sourceNode = conn.fromNode;
            sourcePort = conn.fromPort;
        }
    }
    QString error;
    bool ok = !model->connectNodes(plateId, QStringLiteral("image"), dkId,
                                   QStringLiteral("clean_plate"), &error)
                   .isEmpty();
    if (ok && !sourceNode.isEmpty())
        ok = !model->connectNodes(sourceNode, sourcePort, dkId,
                                  QStringLiteral("image"), &error)
                  .isEmpty();
    if (!ok)
        return {};
    const NodeInstance *plate = model->node(plateId);
    return plate ? plate->name : QString();
}

} // namespace

bool NodeCanvas::guardEditingLocked()
{
    if (!m_editingLocked)
        return false;
    showStatus(QStringLiteral("任务运行中：先暂停/取消或等它跑完，"
                              "再改节点图。"));
    return true;
}

int NodeCanvas::waypointInsertIndex(const Connection &conn,
                                    const QPointF &scenePos) const
{
    const NodeInstance *from = m_model->node(conn.fromNode);
    const NodeInstance *to = m_model->node(conn.toNode);
    if (!from || !to)
        return int(conn.waypoints.size());
    QVector<QPointF> points;
    points.append(portScenePos(*from, conn.fromPort, false));
    points += conn.waypoints;
    points.append(portScenePos(*to, conn.toPort, true));
    int bestSegment = 0;
    qreal bestDistance = 1e18;
    for (int i = 1; i < points.size(); ++i) {
        const QPointF a = points.at(i - 1);
        const QPointF ab = points.at(i) - a;
        const qreal length2 = QPointF::dotProduct(ab, ab);
        qreal t = length2 > 0
            ? QPointF::dotProduct(scenePos - a, ab) / length2
            : 0;
        t = qBound<qreal>(0, t, 1);
        const qreal distance =
            QLineF(scenePos, a + ab * t).length();
        if (distance < bestDistance) {
            bestDistance = distance;
            bestSegment = i - 1;
        }
    }
    return bestSegment;
}

void NodeCanvas::notifyEdited()
{
    emit graphEdited();
    update();
}

void NodeCanvas::showStatus(const QString &text, bool error)
{
    emit statusMessage(text);
    AppToast::show(this, text,
                   error ? AppToast::Level::Error : AppToast::Level::Normal);
}

void NodeCanvas::beginPlacement(const QString &typeId)
{
    if (guardEditingLocked() || !findNodeType(typeId))
        return;
    m_placementType = typeId;
    m_placementConnectionId.clear();
    setCursor(Qt::CrossCursor);
    setFocus();
    update();
}

void NodeCanvas::cancelPlacement()
{
    m_placementType.clear();
    m_placementConnectionId.clear();
    unsetCursor();
    update();
}

QString NodeCanvas::placeNodeAt(const QString &typeId, const QPointF &scenePos)
{
    if (guardEditingLocked())
        return {};
    const NodeTypeDef *type = findNodeType(typeId);
    if (!type || !m_model)
        return {};
    const QSizeF size = geometry::nodeSize(*type);
    const QPointF topLeft = scenePos
        - QPointF(size.width() / 2, size.height() / 2);
    const bool wasEmpty = m_model->nodes().isEmpty();
    // 放置+插入/自动补导出+连线是一步撤销，不然撤销一次只
    // 退掉一条自动连线，节点还留着对不上。
    UndoGroup group(m_model);
    QString error;
    const QString nodeId = m_model->addNode(typeId, topLeft, &error);
    if (nodeId.isEmpty()) {
        showStatus(error, true);
        return {};
    }
    // 落连线自动插入。
    if (!m_placementConnectionId.isEmpty()) {
        QString insertError;
        if (!m_model->insertNodeOnConnection(m_placementConnectionId, nodeId,
                                             &insertError))
            showStatus(insertError, true);
        m_placementConnectionId.clear();
        resolveOverlapsRight(m_model, {nodeId});
    } else if (wasEmpty && typeId != QStringLiteral("export")) {
        // 空画布自动补输出节点（照 WiKey）：导出接在新节点右边。
        // 按端口类型接（不按下标，端口显示顺序改了也不接错）：
        // 前景/图像输出 → 导出前景口，Alpha/蒙版输出 → 导出 Alpha 口，
        // 两个都有就都接（如抠像/精修），和默认图接法一致。
        const QString exportId = m_model->addNode(
            QStringLiteral("export"),
            topLeft + QPointF(size.width() + 120, 0));
        if (!exportId.isEmpty() && !type->outputs.isEmpty()) {
            QString connectError;
            for (const PortDef &port : type->outputs) {
                const bool toAlpha = port.type == PortType::Alpha
                    || port.type == PortType::Mask;
                m_model->connectNodes(
                    nodeId, port.id, exportId,
                    toAlpha ? QStringLiteral("alpha")
                            : QStringLiteral("fg"),
                    &connectError);
            }
            showStatus(QStringLiteral("已自动补一个导出节点接在后面，"
                                      "不用可以删掉。"));
        }
    }
    if (typeId == QStringLiteral("rotoBrush")) {
        const QString exportName = rewireExportToRoto(m_model, nodeId);
        if (!exportName.isEmpty())
            showStatus(QStringLiteral("「%1」已改接 Roto画笔直达导出，"
                                      "不用再绕默认抠像链。")
                           .arg(exportName));
    }
    if (typeId == QStringLiteral("deltaKeyer")) {
        const QString plateName =
            wireDeltaKeyerToCleanPlate(m_model, nodeId);
        if (!plateName.isEmpty())
            showStatus(QStringLiteral(
                "已按 Fusion 并联接法接好：素材同时进「%1」和 DK，"
                "清洁板输出进 DK 品红口。").arg(plateName));
    }
    setSelection({nodeId}, nodeId);
    notifyEdited();
    return nodeId;
}

QString NodeCanvas::insertAfterNode(const QString &typeId,
                                    const QString &afterId)
{
    if (guardEditingLocked())
        return {};
    const NodeInstance *after = m_model ? m_model->node(afterId) : nullptr;
    const NodeTypeDef *type = findNodeType(typeId);
    if (!after || !type || !after->type())
        return {};
    const QRectF afterRect = geometry::nodeRect(*after);
    const QPointF pos(afterRect.right() + 96, after->position.y());
    // addNode 可能让 m_nodes 扩容，after 指针随即失效：先把
    // 后面要用的名字/输出口抄出来，不再碰 after。
    const QString afterName = after->name;
    const QVector<PortDef> afterOutputs = after->type()->outputs;
    UndoGroup group(m_model);
    QString error;
    const QString nodeId = m_model->addNode(typeId, pos, &error);
    if (nodeId.isEmpty()) {
        showStatus(error, true);
        return {};
    }
    // 选中节点加新节点自动插入其后：after 有下游线就插进第一条
    // （按输出口顺序找，不只看第一个输出口——抠像只有 Alpha
    // 接了下游时也要能插），没有就按语义选口直接连
    // （粗选蒙版→抠像蒙版口，不是素材口）。
    QString outgoingId;
    for (const PortDef &port : afterOutputs) {
        for (const Connection &conn : m_model->connections())
            if (conn.fromNode == afterId && conn.fromPort == port.id) {
                outgoingId = conn.id;
                break;
            }
        if (!outgoingId.isEmpty())
            break;
    }
    QString connectError;
    bool ok = false;
    if (!outgoingId.isEmpty()) {
        ok = m_model->insertNodeOnConnection(outgoingId, nodeId,
                                             &connectError);
    } else {
        // 在所有输出×输入组合里挑语义分最高的兼容对。
        QString bestOut, bestIn;
        int bestScore = -1000;
        for (const PortDef &out : afterOutputs)
            for (const PortDef &in : type->inputs) {
                const int score = autoInputPortScore(out.type, in)
                    + autoOutputPortScore(out, in.type);
                if (score > bestScore) {
                    bestScore = score;
                    bestOut = out.id;
                    bestIn = in.id;
                }
            }
        if (bestScore <= -1000) {
            connectError = QStringLiteral(
                               "「%1」的输出接不上「%2」的任何输入口。")
                               .arg(afterName, type->name);
        } else {
            ok = !m_model->connectNodes(afterId, bestOut, nodeId, bestIn,
                                        &connectError)
                      .isEmpty();
        }
    }
    if (!ok && !connectError.isEmpty())
        showStatus(QStringLiteral("节点已添加，但没自动接上：%1")
                       .arg(connectError),
                   true);
    if (typeId == QStringLiteral("rotoBrush")) {
        const QString exportName = rewireExportToRoto(m_model, nodeId);
        if (!exportName.isEmpty())
            showStatus(QStringLiteral("「%1」已改接 Roto画笔直达导出，"
                                      "不用再绕默认抠像链。")
                           .arg(exportName));
    }
    if (typeId == QStringLiteral("deltaKeyer")) {
        const QString plateName =
            wireDeltaKeyerToCleanPlate(m_model, nodeId);
        if (!plateName.isEmpty())
            showStatus(QStringLiteral(
                "已按 Fusion 并联接法接好：素材同时进「%1」和 DK，"
                "清洁板输出进 DK 品红口。").arg(plateName));
    }
    // 下游级联右移让位，不和新节点/彼此重叠。
    resolveOverlapsRight(m_model, {afterId, nodeId});
    setSelection({nodeId}, nodeId);
    notifyEdited();
    return nodeId;
}

QString NodeCanvas::insertOnConnectionAt(const QString &typeId,
                                         const QString &connectionId,
                                         const QPointF &scenePos)
{
    if (guardEditingLocked())
        return {};
    const NodeTypeDef *type = findNodeType(typeId);
    if (!type || !m_model)
        return {};
    const QSizeF size = geometry::nodeSize(*type);
    UndoGroup group(m_model);
    QString error;
    const QString nodeId = m_model->addNode(
        typeId,
        scenePos - QPointF(size.width() / 2, size.height() / 2),
        &error);
    if (nodeId.isEmpty()) {
        showStatus(error, true);
        return {};
    }
    QString insertError;
    if (!m_model->insertNodeOnConnection(connectionId, nodeId, &insertError))
        showStatus(insertError, true);
    if (typeId == QStringLiteral("rotoBrush"))
        rewireExportToRoto(m_model, nodeId);
    resolveOverlapsRight(m_model, {nodeId});
    setSelection({nodeId}, nodeId);
    notifyEdited();
    return nodeId;
}

bool NodeCanvas::tryConnect(const PortHit &from, const PortHit &to)
{
    if (guardEditingLocked())
        return false;
    // from/to 一入一出（拖线时已保证反方向），统一成输出→输入。
    const PortHit &out = from.input ? to : from;
    const PortHit &in = from.input ? from : to;
    QString error;
    const QString id =
        m_model->connectNodes(out.nodeId, out.portId, in.nodeId, in.portId,
                              &error);
    if (id.isEmpty()) {
        showStatus(error, true); // 连错中文提示（类型/自连/重复/成环）
        return false;
    }
    m_selectedConnectionId = id;
    notifyEdited();
    return true;
}

bool NodeCanvas::rewireConnection(const QString &connectionId,
                                  bool moveFromEnd, const PortHit &target)
{
    if (guardEditingLocked())
        return false;
    const Connection *conn = m_model->connection(connectionId);
    if (!conn)
        return false;
    const Connection original = *conn;
    // 改接原子化：先校验新接法（类型/自连/重复/成环），全过才动旧线；
    // 动了之后若仍失败，把旧线接回去，不丢线。
    const QString newFromNode = moveFromEnd ? target.nodeId : original.fromNode;
    const QString newFromPort = moveFromEnd ? target.portId : original.fromPort;
    const QString newToNode = moveFromEnd ? original.toNode : target.nodeId;
    const QString newToPort = moveFromEnd ? original.toPort : target.portId;
    if (newFromNode == original.fromNode && newFromPort == original.fromPort
        && newToNode == original.toNode && newToPort == original.toPort)
        return true; // 接回原处，什么都不做
    const NodeInstance *fromNode = m_model->node(newFromNode);
    const NodeInstance *toNode = m_model->node(newToNode);
    const PortDef *outPort = fromNode && fromNode->type()
        ? fromNode->type()->outputPort(newFromPort)
        : nullptr;
    const PortDef *inPort = toNode && toNode->type()
        ? toNode->type()->inputPort(newToPort)
        : nullptr;
    QString error;
    if (!outPort || !inPort) {
        showStatus(QStringLiteral("端口不存在，改接取消，旧线保留。"), true);
        return false;
    }
    if (newFromNode == newToNode) {
        showStatus(QStringLiteral("节点不能连到自己身上，旧线保留。"), true);
        return false;
    }
    if (!portsCompatible(outPort->type, inPort->type, &error)) {
        showStatus(error + QStringLiteral("旧线保留。"), true);
        return false;
    }
    for (const Connection &other : m_model->connections()) {
        if (other.id != connectionId && other.fromNode == newFromNode
            && other.fromPort == newFromPort && other.toNode == newToNode
            && other.toPort == newToPort) {
            showStatus(QStringLiteral("这条线已经有了，旧线保留。"), true);
            return false;
        }
    }
    if (m_model->wouldCreateCycle(newFromNode, newToNode)) {
        showStatus(QStringLiteral("这样改接会成环，旧线保留。"), true);
        return false;
    }
    UndoGroup group(m_model);
    m_model->disconnect(connectionId);
    const QString newId = m_model->connectNodes(newFromNode, newFromPort,
                                                newToNode, newToPort, &error);
    if (!newId.isEmpty())
        // 改接保留折点：走线是用户摆的，换个端口不该全丢。
        m_model->setConnectionWaypoints(newId, original.waypoints);
    if (newId.isEmpty()) {
        QString restoreError;
        const QString restoredId = m_model->connectNodes(
            original.fromNode, original.fromPort,
            original.toNode, original.toPort, &restoreError);
        if (!restoredId.isEmpty())
            m_model->setConnectionWaypoints(restoredId,
                                            original.waypoints);
        showStatus(QStringLiteral("改接失败：%1旧线已恢复。").arg(error),
                   true);
        return false;
    }
    m_selectedConnectionId = newId;
    notifyEdited();
    return true;
}

void NodeCanvas::bridgeAndDisconnectNode(const QString &nodeId)
{
    if (guardEditingLocked())
        return;
    // 甩节点/Shift 抽出：断开该节点全部线，前后按端口语义
    // 自动桥接（主图→主图、蒙版→蒙版，参考/效果蒙版不参与，
    // 每下游口只接一条最佳），桥接不上的中文警告。
    const NodeInstance *deleted = m_model->node(nodeId);
    if (!deleted || !deleted->type())
        return;
    struct Pending { QString fromNode, fromPort, toNode, toPort; };
    struct Candidate { Pending pending; int score; };
    QVector<Candidate> candidates;
    QStringList toRemove;
    for (const Connection &in : m_model->connections()) {
        if (in.toNode != nodeId)
            continue;
        toRemove.append(in.id);
        const NodeInstance *upstream = m_model->node(in.fromNode);
        const PortDef *upOut = upstream && upstream->type()
            ? upstream->type()->outputPort(in.fromPort) : nullptr;
        const PortDef *delIn =
            deleted->type()->inputPort(in.toPort);
        if (!upOut || !delIn)
            continue;
        for (const Connection &out : m_model->connections()) {
            if (out.fromNode != nodeId || out.toNode == nodeId)
                continue;
            const NodeInstance *downstream = m_model->node(out.toNode);
            const PortDef *delOut =
                deleted->type()->outputPort(out.fromPort);
            const PortDef *downIn = downstream && downstream->type()
                ? downstream->type()->inputPort(out.toPort) : nullptr;
            if (!delOut || !downIn)
                continue;
            const int score =
                bridgePairScore(*upOut, *delIn, *delOut, *downIn);
            if (score > -1000)
                candidates.append(
                    {{in.fromNode, in.fromPort, out.toNode, out.toPort},
                     score});
        }
    }
    for (const Connection &out : m_model->connections())
        if (out.fromNode == nodeId && !toRemove.contains(out.id))
            toRemove.append(out.id);
    if (toRemove.isEmpty())
        return;
    std::sort(candidates.begin(), candidates.end(),
              [](const Candidate &a, const Candidate &b) {
                  return a.score > b.score;
              });
    QVector<Pending> pending;
    QStringList claimed;
    for (const Candidate &candidate : candidates) {
        const QString portKey = candidate.pending.toNode
            + QLatin1Char('/') + candidate.pending.toPort;
        if (claimed.contains(portKey))
            continue;
        claimed.append(portKey);
        pending.append(candidate.pending);
    }
    UndoGroup group(m_model);
    for (const QString &id : toRemove)
        m_model->disconnect(id);
    QStringList warnings;
    for (const Pending &item : pending) {
        QString error;
        if (m_model->connectNodes(item.fromNode, item.fromPort, item.toNode,
                                  item.toPort, &error)
                .isEmpty())
            warnings.append(error);
    }
    if (!warnings.isEmpty())
        showStatus(QStringLiteral("已断开并桥接，但有线没接上：%1")
                       .arg(warnings.join(QStringLiteral("；"))),
                   true);
    else
        showStatus(QStringLiteral("已断开该节点的全部连线，前后已自动桥接。"));
    notifyEdited();
}

void NodeCanvas::finishNodeDragInsert(const QString &nodeId)
{
    // 拖已有无连线节点到连线插入（标题栏碰线高亮后松手）。
    if (m_insertCandidateConnection.isEmpty())
        return;
    const QString connectionId = m_insertCandidateConnection;
    m_insertCandidateConnection.clear();
    UndoGroup group(m_model);
    QString error;
    if (!m_model->insertNodeOnConnection(connectionId, nodeId, &error)) {
        showStatus(error, true);
        return;
    }
    // 空间不足右侧节点右移让位。
    const NodeInstance *node = m_model->node(nodeId);
    if (node) {
        const QRectF rect = geometry::nodeRect(*node);
        for (const NodeInstance &other : m_model->nodes()) {
            if (other.id == nodeId)
                continue;
            const QRectF otherRect = geometry::nodeRect(other);
            if (otherRect.intersects(rect.adjusted(0, -8, 24, 8))
                && otherRect.left() > rect.left())
                m_model->moveNode(other.id,
                                  other.position
                                      + QPointF(rect.right() + 48
                                                    - otherRect.left(),
                                                0));
        }
    }
    showStatus(QStringLiteral("已插入连线中间。"));
    notifyEdited();
}

void NodeCanvas::updateFrameMembershipOnDrop(const QStringList &nodeIds)
{
    // 拖节点入框：中心落进框里且还没入框的，加入该框（已入框不转移）。
    UndoGroup group(m_model);
    for (const QString &nodeId : nodeIds) {
        const NodeInstance *node = m_model->node(nodeId);
        if (!node || !m_model->frameOfNode(nodeId).isEmpty())
            continue;
        const QPointF center = geometry::nodeRect(*node).center();
        for (const FrameBox &frame : m_model->frames()) {
            if (geometry::frameRect(*m_model, frame).contains(center)) {
                QStringList members = frame.nodeIds;
                members.append(nodeId);
                m_model->setFrameMembers(frame.id, members);
                showStatus(QStringLiteral("已放入框「%1」。").arg(frame.name));
                notifyEdited();
                break;
            }
        }
    }
    m_dropFrameCandidate.clear();
}

QPointF NodeCanvas::alignedDragPosition(const QString &nodeId,
                                        const QPointF &proposed,
                                        QVector<qreal> *guideX,
                                        QVector<qreal> *guideY) const
{
    const NodeInstance *node = m_model->node(nodeId);
    if (!node || !node->type())
        return proposed;
    const GraphSettings &settings = m_model->settings();
    QPointF result = proposed;
    const QSizeF size = geometry::nodeSize(*node->type());
    if (settings.snapToGrid) {
        const qreal step = settings.gridStep > 0 ? settings.gridStep : 24;
        result.setX(qRound(result.x() / step) * step);
        result.setY(qRound(result.y() / step) * step);
    }
    if (!settings.autoAlign && !settings.centerAlign)
        return result;
    // 自动对齐：上边/中线吸附 <10；居中对齐：中心吸附 <60。
    qreal bestDx = 1e9, bestDy = 1e9;
    qreal snapX = result.x(), snapY = result.y();
    for (const NodeInstance &other : m_model->nodes()) {
        if (other.id == nodeId || m_selection.contains(other.id))
            continue;
        const QRectF otherRect = geometry::nodeRect(other);
        if (settings.autoAlign) {
            const qreal dyTop = otherRect.top() - result.y();
            if (qAbs(dyTop) < 10 && qAbs(dyTop) < qAbs(bestDy)) {
                bestDy = dyTop;
                snapY = otherRect.top();
            }
            const qreal dyCenter =
                otherRect.center().y() - (result.y() + size.height() / 2);
            if (qAbs(dyCenter) < 10 && qAbs(dyCenter) < qAbs(bestDy)) {
                bestDy = dyCenter;
                snapY = result.y() + dyCenter;
            }
            const qreal dxLeft = otherRect.left() - result.x();
            if (qAbs(dxLeft) < 10 && qAbs(dxLeft) < qAbs(bestDx)) {
                bestDx = dxLeft;
                snapX = otherRect.left();
            }
        }
        if (settings.centerAlign) {
            const qreal dxCenter =
                otherRect.center().x() - (result.x() + size.width() / 2);
            if (qAbs(dxCenter) < 60 && qAbs(dxCenter) < qAbs(bestDx)) {
                bestDx = dxCenter;
                snapX = result.x() + dxCenter;
            }
            const qreal dyCenter =
                otherRect.center().y() - (result.y() + size.height() / 2);
            if (qAbs(dyCenter) < 60 && qAbs(dyCenter) < qAbs(bestDy)) {
                bestDy = dyCenter;
                snapY = result.y() + dyCenter;
            }
        }
    }
    if (qAbs(bestDx) < 1e8) {
        result.setX(snapX);
        if (guideX)
            guideX->append(result.x() + size.width() / 2);
    }
    if (qAbs(bestDy) < 1e8) {
        result.setY(snapY);
        if (guideY)
            guideY->append(result.y());
    }
    return result;
}

void NodeCanvas::shakeCheck(const QPointF &scenePos)
{
    // 甩动检测（照 WiKey）：700ms 内水平三段换向、累计行程 150。
    // 节点在框里→甩出框；不在框里→断全部线并桥接。一次拖动只触发一次。
    if (m_shakeFired || m_selection.size() != 1)
        return;
    const qint64 now = m_clock->elapsed();
    m_shakeTrail.append({now, scenePos});
    while (!m_shakeTrail.isEmpty() && now - m_shakeTrail.first().first > 700)
        m_shakeTrail.removeFirst();
    if (m_shakeTrail.size() < 4)
        return;
    int reversals = 0;
    qreal travel = 0;
    int lastDirection = 0;
    for (int i = 1; i < m_shakeTrail.size(); ++i) {
        const qreal dx =
            m_shakeTrail.at(i).second.x() - m_shakeTrail.at(i - 1).second.x();
        travel += qAbs(dx);
        const int direction = dx > 2 ? 1 : (dx < -2 ? -1 : 0);
        if (direction != 0) {
            if (lastDirection != 0 && direction != lastDirection)
                ++reversals;
            lastDirection = direction;
        }
    }
    if (reversals < 3 || travel < 150)
        return;
    m_shakeFired = true;
    const QString nodeId = m_selection.first();
    const QString frameId = m_model->frameOfNode(nodeId);
    if (!frameId.isEmpty()) {
        for (const FrameBox &frame : m_model->frames()) {
            if (frame.id != frameId)
                continue;
            QStringList members = frame.nodeIds;
            members.removeAll(nodeId);
            m_model->setFrameMembers(frameId, members); // 空框自动删
            showStatus(QStringLiteral("已甩出框「%1」。").arg(frame.name));
            notifyEdited();
            break;
        }
    } else {
        bridgeAndDisconnectNode(nodeId);
    }
}

void NodeCanvas::deleteSelection()
{
    if (!m_model || guardEditingLocked())
        return;
    if (m_selectedWaypoint.second >= 0
        && !m_selectedWaypoint.first.isEmpty()) {
        if (m_model->removeWaypoint(m_selectedWaypoint.first,
                                    m_selectedWaypoint.second)) {
            m_selectedWaypoint = {};
            notifyEdited();
            return;
        }
        m_selectedWaypoint = {}; // 折点已不存在，清掉继续删别的选中
    }
    if (!m_selectedConnectionId.isEmpty()) {
        if (m_model->disconnect(m_selectedConnectionId)) {
            m_selectedConnectionId.clear();
            notifyEdited();
        }
        return;
    }
    if (!m_selectedFrameId.isEmpty() && m_selection.isEmpty()) {
        // Delete 只删框不删节点。
        if (m_model->removeFrame(m_selectedFrameId)) {
            m_selectedFrameId.clear();
            notifyEdited();
        }
        return;
    }
    if (!m_selection.isEmpty()) {
        UndoGroup group(m_model);
        QStringList warnings;
        if (m_model->removeNodes(m_selection, true, &warnings)) {
            // 删除后消重叠：桥接本身不挪节点，但插入时右移的
            // 链条删掉中间节点后可能仍叠着。种子 = 不和任何
            // 更靠左节点重叠的节点，重叠的被级联推开。
            QStringList seeds;
            for (const NodeInstance &node : m_model->nodes()) {
                const QRectF rect = geometry::nodeRect(node);
                bool overlapped = false;
                for (const NodeInstance &other : m_model->nodes()) {
                    if (other.id == node.id)
                        continue;
                    const QRectF otherRect = geometry::nodeRect(other);
                    if (otherRect.left() < rect.left()
                        && rect.intersects(
                               otherRect.adjusted(0, -8, 24, 8)))
                        overlapped = true;
                }
                if (!overlapped)
                    seeds.append(node.id);
            }
            if (!seeds.isEmpty())
                resolveOverlapsRight(m_model, seeds);
            setSelection({}, {});
            if (!warnings.isEmpty())
                showStatus(warnings.join(QStringLiteral("；")), true);
            notifyEdited();
        }
    }
}

void NodeCanvas::copySelection()
{
    if (!m_model || m_selection.isEmpty())
        return;
    const QJsonObject graph = m_model->toJson();
    QJsonArray nodes;
    QPointF origin(1e18, 1e18);
    for (const QJsonValue &value : graph.value(QStringLiteral("nodes"))
                                      .toArray()) {
        const QJsonObject obj = value.toObject();
        if (!m_selection.contains(obj.value(QStringLiteral("id")).toString()))
            continue;
        nodes.append(obj);
        origin.setX(qMin(origin.x(), obj.value(QStringLiteral("x")).toDouble()));
        origin.setY(qMin(origin.y(), obj.value(QStringLiteral("y")).toDouble()));
    }
    QJsonArray connections;
    for (const QJsonValue &value :
         graph.value(QStringLiteral("connections")).toArray()) {
        const QJsonObject obj = value.toObject();
        if (m_selection.contains(obj.value(QStringLiteral("from_node"))
                                     .toString())
            && m_selection.contains(obj.value(QStringLiteral("to_node"))
                                        .toString()))
            connections.append(obj); // 只存内部连线，粘贴时恢复
    }
    if (nodes.isEmpty())
        return; // 选中的节点已不存在，别把剪贴板刷成空的
    m_clipboard = {{QStringLiteral("nodes"), nodes},
                   {QStringLiteral("connections"), connections}};
    m_clipboardOrigin = origin;
    showStatus(QStringLiteral("已复制 %1 个节点。").arg(nodes.size()));
}

void NodeCanvas::cutSelection()
{
    if (guardEditingLocked() || m_selection.isEmpty())
        return;
    copySelection();
    deleteSelection();
}

void NodeCanvas::pasteAtMouse()
{
    if (!m_model || m_clipboard.isEmpty() || guardEditingLocked())
        return;
    const QPointF target = m_mouseInside
        ? m_mouseScene
        : widgetToScene(QPointF(width() / 2.0, height() / 2.0));
    const QPointF offset = target - m_clipboardOrigin;
    // 合并 JSON 一次 fromJson：整次粘贴只占一步撤销，内部连线恢复，
    // 副本标脏不带结果（照 duplicateNodes 语义）。
    QJsonObject graph = m_model->toJson();
    QJsonArray nodes = graph.value(QStringLiteral("nodes")).toArray();
    QJsonArray connections =
        graph.value(QStringLiteral("connections")).toArray();
    QHash<QString, QString> idMap;
    QStringList newIds;
    auto freshId = [this, &idMap](const QString &prefix) {
        for (int i = 1;; ++i) {
            const QString id = prefix + QStringLiteral("paste")
                + QString::number(i) + QStringLiteral("_")
                + QString::number(m_model->nodes().size()
                                  + idMap.size());
            if (!m_model->node(id) && !m_model->connection(id)
                && !idMap.values().contains(id))
                return id;
        }
    };
    QStringList existingNames;
    for (const NodeInstance &node : m_model->nodes())
        existingNames.append(node.name);
    for (const QJsonValue &value :
         m_clipboard.value(QStringLiteral("nodes")).toArray()) {
        QJsonObject obj = value.toObject();
        const QString oldId = obj.value(QStringLiteral("id")).toString();
        const QString newId = freshId(QStringLiteral("n"));
        idMap.insert(oldId, newId);
        newIds.append(newId);
        obj.insert(QStringLiteral("id"), newId);
        obj.insert(QStringLiteral("x"),
                   obj.value(QStringLiteral("x")).toDouble() + offset.x());
        obj.insert(QStringLiteral("y"),
                   obj.value(QStringLiteral("y")).toDouble() + offset.y());
        QString name = obj.value(QStringLiteral("name")).toString();
        if (existingNames.contains(name)) {
            const QString base = name + QStringLiteral(" 副本");
            name = base;
            int suffix = 2;
            while (existingNames.contains(name))
                name = base + QString::number(suffix++);
        }
        existingNames.append(name);
        obj.insert(QStringLiteral("name"), name);
        obj.insert(QStringLiteral("state"), QStringLiteral("dirty"));
        obj.insert(QStringLiteral("outputs"), QJsonObject());
        nodes.append(obj);
    }
    for (const QJsonValue &value :
         m_clipboard.value(QStringLiteral("connections")).toArray()) {
        QJsonObject obj = value.toObject();
        obj.insert(QStringLiteral("id"), freshId(QStringLiteral("c")));
        obj.insert(QStringLiteral("from_node"),
                   idMap.value(obj.value(QStringLiteral("from_node"))
                                   .toString()));
        obj.insert(QStringLiteral("to_node"),
                   idMap.value(obj.value(QStringLiteral("to_node"))
                                   .toString()));
        QJsonArray waypoints;
        for (const QJsonValue &point :
             obj.value(QStringLiteral("waypoints")).toArray()) {
            const QJsonObject p = point.toObject();
            waypoints.append(QJsonObject{
                {QStringLiteral("x"),
                 p.value(QStringLiteral("x")).toDouble() + offset.x()},
                {QStringLiteral("y"),
                 p.value(QStringLiteral("y")).toDouble() + offset.y()}});
        }
        obj.insert(QStringLiteral("waypoints"), waypoints);
        connections.append(obj);
    }
    graph.insert(QStringLiteral("nodes"), nodes);
    graph.insert(QStringLiteral("connections"), connections);
    // 组内 fromJson 不清撤销历史（清历史只给打开工程），
    // 整次粘贴一步撤销；失败时图没变，组自动撤掉空快照。
    UndoGroup group(m_model);
    QString error;
    if (!m_model->fromJson(graph, &error)) {
        showStatus(QStringLiteral("粘贴失败：%1").arg(error), true);
        return;
    }
    setSelection(newIds, newIds.isEmpty() ? QString() : newIds.last());
    notifyEdited();
}

void NodeCanvas::lineUpToGrid()
{
    if (!m_model || guardEditingLocked())
        return;
    const qreal step = m_model->settings().gridStep > 0
        ? m_model->settings().gridStep
        : 24;
    const QStringList targets = m_selection.isEmpty()
        ? [&] {
              QStringList all;
              for (const NodeInstance &node : m_model->nodes())
                  all.append(node.id);
              return all;
          }()
        : m_selection;
    if (targets.isEmpty())
        return;
    m_model->pushUndoSnapshot();
    for (const QString &id : targets) {
        if (const NodeInstance *node = m_model->node(id))
            m_model->moveNode(id,
                              {qRound(node->position.x() / step) * step,
                               qRound(node->position.y() / step) * step});
    }
    showStatus(QStringLiteral("已对齐网格。"));
    notifyEdited();
}

void NodeCanvas::createFrameFromSelection()
{
    if (!m_model || guardEditingLocked())
        return;
    if (m_selection.isEmpty()) {
        showStatus(QStringLiteral("先选中要框起来的节点，再点画框。"), true);
        return;
    }
    int suffix = int(m_model->frames().size()) + 1;
    auto frameNameTaken = [this](const QString &candidate) {
        for (const FrameBox &frame : m_model->frames())
            if (frame.name == candidate)
                return true;
        return false;
    };
    while (frameNameTaken(QStringLiteral("框%1").arg(suffix)))
        ++suffix;
    QString error;
    const QString frameId = m_model->addFrame(
        m_selection, QStringLiteral("框%1").arg(suffix), &error);
    if (frameId.isEmpty()) {
        showStatus(error, true);
        return;
    }
    m_selectedFrameId = frameId;
    showStatus(QStringLiteral("已建框，双击框标题可改名，右键框可改样式。"));
    notifyEdited();
}

void NodeCanvas::togglePassThroughSelection()
{
    if (!m_model || m_selection.isEmpty() || guardEditingLocked())
        return;
    // Ctrl+P 直通/启用（Pass Through）：以 active 节点状态为准统一切换。
    const NodeInstance *active = m_model->node(m_activeNodeId);
    const bool target = !(active && active->passThrough);
    UndoGroup group(m_model);
    for (const QString &id : m_selection)
        m_model->setPassThrough(id, target);
    showStatus(target ? QStringLiteral(
                            "已直通（Pass Through）：这个节点不算，"
                            "下游直接用它的上游结果。")
                      : QStringLiteral("已启用（恢复正常计算）。"));
    if (!m_activeNodeId.isEmpty())
        emit paramsRefreshRequested(m_activeNodeId);
    notifyEdited();
}

} // namespace mattebox::nodes
