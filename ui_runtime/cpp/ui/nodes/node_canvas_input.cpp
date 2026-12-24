// 节点画布输入：命中测试、鼠标拖动状态机、滚轮档位缩放、快捷键。
// 数值照规格：拖线吸附 30px、拉中点 90px 断、拉端点 32px 断、
// 标题栏碰线容差 16。连线命中半径 11 屏幕像素（原来 6，审计
// 实测太难抓，放大到约 10-12；悬停时连线加粗+中点圆点，见
// paintConnections）。端口命中半径 15 屏幕像素且优先于节点
// 本体：抓端口边缘不再误拖节点，悬停端口放大高亮（见 paintNode）。
#include "node_canvas.h"

#include "node_geometry.h"
#include "../controls/text_input.h"
#include "../controls/pointer_input.h"
#include "../windows/mattebox_shortcuts.h"

#include <QDragEnterEvent>
#include <QElapsedTimer>
#include <QDropEvent>
#include <QHelpEvent>
#include <QMimeData>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QResizeEvent>
#include "../controls/app_tool_tip.h"
#include "../controls/task_schedule.h"
#include <QWheelEvent>
#include <algorithm>

namespace mattebox::nodes {
namespace {
constexpr int kZoomSteps[] = {35, 60, 100, 120};
}

NodeCanvas::PortHit NodeCanvas::portAt(const QPointF &scenePos,
                                       qreal toleranceScene, bool wantInput,
                                       bool wantOutput,
                                       const QString &excludeNode) const
{
    PortHit best;
    qreal bestDistance = toleranceScene;
    for (const NodeInstance &node : m_model->nodes()) {
        if (node.id == excludeNode || !node.type())
            continue;
        const QVector<geometry::PortPlacement> layout = portLayoutOf(node);
        const int total =
            node.type()->inputs.size() + node.type()->outputs.size();
        for (int i = 0; i < total && i < layout.size(); ++i) {
            const bool input = i < node.type()->inputs.size();
            if (input && !wantInput)
                continue;
            if (!input && !wantOutput)
                continue;
            qreal d = QLineF(
                scenePos,
                geometry::portHitPoint(layout.at(i), input)).length();
            // 拖线误接防护（2026-12-20 实测清洁板线误接效果
            // 蒙版口，同日端口颜色按角色重分后泛化）：同角色
            // 候选口距离打折优先吸；参考图/强度图这类特殊口
            // 拖出时其余口降权；蒙版/Alpha/参考/强度拖向
            // 效果蒙版口降权——相邻口之间优先吸语义对的那个。
            // 正反拖（从输出拖向输入 / 从输入拖向输出）同规则。
            if (m_drag == DragMode::DragWire
                && input != m_wireFrom.input) {
                const NodeInstance *fromNode =
                    m_model->node(m_wireFrom.nodeId);
                const PortDef *fromPort = fromNode && fromNode->type()
                    ? (m_wireFrom.input
                           ? fromNode->type()->inputPort(m_wireFrom.portId)
                           : fromNode->type()->outputPort(m_wireFrom.portId))
                    : nullptr;
                const PortDef &target = input
                    ? node.type()->inputs.at(i)
                    : node.type()->outputs.at(
                          i - node.type()->inputs.size());
                if (fromPort) {
                    const bool special =
                        fromPort->role == QStringLiteral("reference")
                        || fromPort->role == QStringLiteral("strength");
                    if (target.role == fromPort->role)
                        d *= special ? 0.25 : 0.35;
                    else if (target.role
                                 == QStringLiteral("effectMask")
                             && (special
                                 || fromPort->role
                                        == QStringLiteral("mask")
                                 || fromPort->role
                                        == QStringLiteral("alpha")))
                        d *= 4.0;
                    else if (special)
                        d *= 3.0;
                }
            }
            if (d < bestDistance) {
                bestDistance = d;
                best = {node.id,
                        input ? node.type()->inputs.at(i).id
                              : node.type()
                                    ->outputs.at(
                                        i - node.type()->inputs.size())
                                    .id,
                        input};
            }
        }
    }
    return best;
}

QString NodeCanvas::connectionAt(const QPointF &scenePos, QPointF *nearest,
                                 qreal *percent) const
{
    QString bestId;
    qreal bestDistance = 11 / m_zoom; // 命中半径 11 屏幕像素
    for (const Connection &conn : m_model->connections()) {
        const NodeInstance *from = m_model->node(conn.fromNode);
        const NodeInstance *to = m_model->node(conn.toNode);
        if (!from || !to)
            continue;
        const QPainterPath path = geometry::connectionPath(
            portScenePos(*from, conn.fromPort, false),
            portScenePos(*to, conn.toPort, true), conn.waypoints,
            m_model->settings().straightLines);
        QPointF candidateNearest;
        qreal candidatePercent = 0;
        const qreal d = geometry::distanceToPath(path, scenePos,
                                                 &candidateNearest,
                                                 &candidatePercent);
        if (d < bestDistance) {
            bestDistance = d;
            bestId = conn.id;
            if (nearest)
                *nearest = candidateNearest;
            if (percent)
                *percent = candidatePercent;
        }
    }
    return bestId;
}

NodeCanvas::Hit NodeCanvas::hitTest(const QPointF &scenePos) const
{
    Hit hit;
    if (!m_model)
        return hit;
    // 悬浮小面板按钮（悬停/选中节点上方）优先。多选时每个选中
    // 节点都有面板，倒序查和绘制顺序一致（后画的在上层），
    // 面板重叠时点到的就是看到的那块。
    for (int i = m_model->nodes().size() - 1; i >= 0; --i) {
        const NodeInstance &node = m_model->nodes().at(i);
        if (node.id != m_hoverNodeId && !m_selection.contains(node.id))
            continue;
        const QRectF panel = hoverPanelRect(node);
        if (panel.contains(scenePos)) {
            hit.kind = Hit::HoverButton;
            hit.nodeId = node.id;
            hit.hoverButton =
                qBound(0, int((scenePos.x() - panel.left() - 2) / 28), 2);
            return hit;
        }
    }
    // 端口优先于节点本体，半径 15 屏幕像素（以三角重心/
    // 方块中心为命中中心）：抓偏一点就拖走节点，放大命中区。
    const PortHit port = portAt(scenePos, 15 / m_zoom, true, true);
    if (port.valid()) {
        hit.kind = Hit::Port;
        hit.nodeId = port.nodeId;
        hit.port = port;
        return hit;
    }
    // 折点。
    for (const Connection &conn : m_model->connections()) {
        for (int i = 0; i < conn.waypoints.size(); ++i) {
            if (QLineF(scenePos, conn.waypoints.at(i)).length()
                < 10 / m_zoom) {
                hit.kind = Hit::Waypoint;
                hit.connectionId = conn.id;
                hit.waypointIndex = i;
                return hit;
            }
        }
    }
    // 节点（后画的在上，倒序查）；查看器小圆点单独识别。
    for (int i = m_model->nodes().size() - 1; i >= 0; --i) {
        const NodeInstance &node = m_model->nodes().at(i);
        const QRectF rect = geometry::nodeRect(node);
        if (!rect.contains(scenePos))
            continue;
        const QPointF viewerDot(rect.left() + 14, rect.top() + 12);
        if (QLineF(scenePos, viewerDot).length() < 11 / m_zoom) {
            hit.kind = Hit::ViewerDot;
            hit.nodeId = node.id;
            return hit;
        }
        const QPointF statusDot(rect.right() - 14, rect.top() + 12);
        if (QLineF(scenePos, statusDot).length() < 11 / m_zoom) {
            hit.kind = Hit::StatusDot;
            hit.nodeId = node.id;
            return hit;
        }
        hit.kind = Hit::Node;
        hit.nodeId = node.id;
        return hit;
    }
    // 连线。
    const QString connId = connectionAt(scenePos);
    if (!connId.isEmpty()) {
        hit.kind = Hit::Connection;
        hit.connectionId = connId;
        return hit;
    }
    // 框标题 / 框体。
    for (const FrameBox &frame : m_model->frames()) {
        if (geometry::frameTitleRect(*m_model, frame).contains(scenePos)) {
            hit.kind = Hit::FrameTitle;
            hit.frameId = frame.id;
            return hit;
        }
    }
    for (const FrameBox &frame : m_model->frames()) {
        if (geometry::frameRect(*m_model, frame).contains(scenePos)) {
            hit.kind = Hit::Frame;
            hit.frameId = frame.id;
            return hit;
        }
    }
    return hit;
}

QString NodeCanvas::copycatDropTargetAt(const QPointF &scenePos,
                                        const QPointF &widgetPos,
                                        const QPoint &globalPos) const
{
    // 落点判定要明确（2026-12-19）：只认单选拖一个样本
    // 训练节点；多选整体拖动、Shift 抽出保连线都不算投放，
    // 普通挪位置松手不在推理节点上更不触发。鼠标在画布内
    // 只看推理节点本体（后画的在上，倒序查）；鼠标拖出
    // 画布（到右侧参数栏）只问工作区的模型路径框判定，
    // 不拿画布外看不见的场景坐标猜节点。
    if (!m_model || m_selection.size() != 1 || m_shiftExtracted)
        return {};
    const NodeInstance *dragged = m_model->node(m_selection.first());
    if (!dragged
        || dragged->typeId != QStringLiteral("copycatTrain"))
        return {};
    if (rect().contains(widgetPos.toPoint())) {
        for (int i = m_model->nodes().size() - 1; i >= 0; --i) {
            const NodeInstance &node = m_model->nodes().at(i);
            if (node.id == dragged->id
                || node.typeId != QStringLiteral("copycatInference"))
                continue;
            if (geometry::nodeRect(node).contains(scenePos))
                return node.id;
        }
        return {};
    }
    return m_modelFileDropTarget ? m_modelFileDropTarget(globalPos)
                                 : QString();
}

void NodeCanvas::mousePressEvent(QMouseEvent *event)
{
    setFocus();
    // 按下即收端口名：拖线/拖节点过程中不出名（2026-12-19
    // 定）；松手后 refreshHover 按悬停计时重新判定。
    m_hoverPortNameVisible = false;
    AppToolTip::hide();
    m_mouseWidget = event->position();
    m_mouseScene = widgetToScene(event->position());
    m_mouseInside = true;
    if (!m_model)
        return;
    // 中键永远平移：放置跟手中、别的拖动状态残留时也一样，
    // 不能让中键拖面板没反应（2026-12-19 用户报中键拖不动）。
    if (event->button() == Qt::MiddleButton) {
        m_drag = DragMode::Pan;
        m_dragStartWidget = event->position();
        m_panStart = m_pan;
        setCursor(Qt::ClosedHandCursor);
        return;
    }
    // 跟手放置：左键落位，右键取消。
    if (!m_placementType.isEmpty()) {
        if (m_editingLocked) {
            // 跟手放置中任务启动：取消放置，不落位。
            cancelPlacement();
            guardEditingLocked();
            return;
        }
        if (event->button() == Qt::LeftButton) {
            const QString typeId = m_placementType;
            m_placementType.clear();
            unsetCursor();
            placeNodeAt(typeId, m_mouseScene);
        } else if (event->button() == Qt::RightButton) {
            cancelPlacement();
        }
        return;
    }
    if (m_drag != DragMode::None)
        return; // 拖动中再按别的键不打断当前拖动状态机
    if (m_editingLocked && event->button() == Qt::RightButton) {
        showStatus(QStringLiteral("任务运行中：先暂停/取消或等它跑完，"
                                  "再改节点图。"));
        return;
    }
    if (event->button() == Qt::RightButton) {
        const Hit hit = hitTest(m_mouseScene);
        if (hit.kind == Hit::Node
            && !m_selection.contains(hit.nodeId))
            setSelection({hit.nodeId}, hit.nodeId);
        showContextMenu(event->globalPosition().toPoint(), m_mouseScene);
        return;
    }
    if (event->button() != Qt::LeftButton)
        return;
    if (m_editingLocked) {
        const Hit hit = hitTest(m_mouseScene);
        if (hit.kind == Hit::HoverButton || hit.kind == Hit::ViewerDot
            || hit.kind == Hit::StatusDot) {
            // 落到下面正常处理（暂停/取消/查看）。
        } else if (hit.kind == Hit::Node) {
            setSelection({hit.nodeId}, hit.nodeId);
            return;
        } else {
            showStatus(QStringLiteral("任务运行中：先暂停/取消或等它跑完，"
                                      "再改节点图。"));
            return;
        }
    }
    const bool ctrlShift = event->modifiers()
        & (Qt::ControlModifier | Qt::ShiftModifier);
    const bool alt = event->modifiers() & Qt::AltModifier;
    const Hit hit = hitTest(m_mouseScene);
    m_dragStartWidget = event->position();
    m_dragStartScene = m_mouseScene;
    m_dragMoved = false;
    m_dragUndoPushed = false;
    m_shiftExtracted = false;
    m_shakeTrail.clear();
    m_shakeFired = false;
    m_copycatDropTarget.clear();

    switch (hit.kind) {
    case Hit::HoverButton: {
        const NodeInstance *node = m_model->node(hit.nodeId);
        if (!node)
            return;
        if (hit.hoverButton == 0 && node->state != NodeState::Running
            && !node->passThrough)
            emit runNodeRequested(hit.nodeId);
        else if (hit.hoverButton == 1
                 && node->state == NodeState::Running)
            emit pauseNodeRequested(hit.nodeId);
        else if (hit.hoverButton == 2
                 && (node->state == NodeState::Running
                     || node->state == NodeState::Paused))
            emit cancelNodeRequested(hit.nodeId);
        return;
    }
    case Hit::ViewerDot:
        setSelection({hit.nodeId}, hit.nodeId);
        m_viewerNodeId = hit.nodeId;
        emit viewNodeRequested(hit.nodeId);
        update();
        return;
    case Hit::StatusDot:
        setSelection({hit.nodeId}, hit.nodeId);
        return;
    case Hit::Port:
        // 输入输出都能起拖新线。
        m_drag = DragMode::DragWire;
        m_wireFrom = hit.port;
        m_wireSnap = {};
        return;
    case Hit::Waypoint:
        m_selectedWaypoint = {hit.connectionId, hit.waypointIndex};
        m_selectedConnectionId = hit.connectionId;
        m_drag = DragMode::DragWaypoint;
        m_waypointConnectionId = hit.connectionId;
        m_waypointIndex = hit.waypointIndex;
        update();
        return;
    case Hit::Node: {
        m_selectedConnectionId.clear();
        m_selectedWaypoint = {};
        if (ctrlShift && !(event->modifiers() & Qt::ShiftModifier
                           && m_selection.contains(hit.nodeId)
                           && m_selection.size() == 1)) {
            // Ctrl/Shift 点节点切换选中，不拖动（Shift 单选已选节点
            // 是抽出拖动，见下）。
            QStringList selection = m_selection;
            if (selection.contains(hit.nodeId))
                selection.removeAll(hit.nodeId);
            else
                selection.append(hit.nodeId);
            setSelection(selection, hit.nodeId);
            return;
        }
        // 按下样本训练节点、参数栏正显示样本推理节点时暂缓
        // 选中信号：不然一按下推理模型路径框就被训练参数
        // 顶掉，想拖训练节点到路径框根本没落点。松手补发，
        // 普通点击/挪位置只是面板晚一个松手切换。
        if (const NodeInstance *hitNode = m_model->node(hit.nodeId);
            hitNode
            && hitNode->typeId == QStringLiteral("copycatTrain")) {
            if (const NodeInstance *active =
                    m_model->node(m_activeNodeId);
                active && active->typeId
                              == QStringLiteral("copycatInference"))
                m_deferSelectionEmit = true;
        }
        if (!m_selection.contains(hit.nodeId))
            setSelection({hit.nodeId}, hit.nodeId);
        else if (m_activeNodeId != hit.nodeId)
            setSelection(m_selection, hit.nodeId);
        m_selectedFrameId.clear();
        m_drag = DragMode::DragNodes;
        m_dragNodeStarts.clear();
        for (const QString &id : m_selection)
            if (const NodeInstance *node = m_model->node(id))
                m_dragNodeStarts.insert(id, node->position);
        // Shift+拖单节点：抽出保连线（桥接前后，节点变无连线可拖回插入）。
        if ((event->modifiers() & Qt::ShiftModifier)
            && m_selection.size() == 1) {
            bool hasConnection = false;
            for (const Connection &conn : m_model->connections())
                if (conn.fromNode == hit.nodeId || conn.toNode == hit.nodeId)
                    hasConnection = true;
            if (hasConnection) {
                // 桥接自己包一步撤销（快照是抽出前的位置+连线），
                // 整次拖动共用这一步，不再预先多记一步。
                m_dragUndoPushed = true;
                bridgeAndDisconnectNode(hit.nodeId);
                m_shiftExtracted = true;
            }
        }
        return;
    }
    case Hit::Connection: {
        if (alt) {
            // Alt+点击连线加 Router 折点（可多个）。
            const Connection *conn = m_model->connection(hit.connectionId);
            if (!conn)
                return;
            const int index = waypointInsertIndex(*conn, m_mouseScene);
            if (m_model->addWaypoint(hit.connectionId, index, m_mouseScene)) {
                m_selectedWaypoint = {hit.connectionId, index};
                m_selectedConnectionId = hit.connectionId;
                showStatus(QStringLiteral("已加折点，拖动可改走线，"
                                          "选中按 Delete 删除。"));
                notifyEdited();
            }
            return;
        }
        m_selectedConnectionId = hit.connectionId;
        m_selectedWaypoint = {};
        setSelection({}, {});
        // 拉端点/拉中点改接或断线：先判定抓的是哪部分。
        const Connection *conn = m_model->connection(hit.connectionId);
        if (!conn)
            return;
        const NodeInstance *from = m_model->node(conn->fromNode);
        const NodeInstance *to = m_model->node(conn->toNode);
        const QPointF fromPos =
            portScenePos(*from, conn->fromPort, false);
        const QPointF toPos = portScenePos(*to, conn->toPort, true);
        const QPainterPath path = geometry::connectionPath(
            fromPos, toPos, conn->waypoints,
            m_model->settings().straightLines);
        const QPointF mid = geometry::pathMidpoint(path);
        m_drag = DragMode::Rewire;
        m_rewireConnectionId = hit.connectionId;
        m_wireSnap = {};
        if (QLineF(m_mouseScene, fromPos).length() < 32 / m_zoom) {
            m_rewireFromEnd = true;
            m_rewireByMidpoint = false;
            m_rewireOriginalPoint = fromPos;
        } else if (QLineF(m_mouseScene, toPos).length() < 32 / m_zoom) {
            m_rewireFromEnd = false;
            m_rewireByMidpoint = false;
            m_rewireOriginalPoint = toPos;
        } else {
            m_rewireByMidpoint = true;
            m_rewireFromEnd = false;
            m_rewireOriginalPoint = mid;
        }
        update();
        return;
    }
    case Hit::FrameTitle:
    case Hit::Frame: {
        // Alt+点击只选框；普通点击框也只选框（不连带节点）。
        m_selectedFrameId = hit.frameId;
        setSelection({}, {});
        m_selectedConnectionId.clear();
        m_drag = DragMode::DragFrame;
        m_dragFrameId = hit.frameId;
        m_dragNodeStarts.clear();
        for (const FrameBox &frame : m_model->frames())
            if (frame.id == hit.frameId)
                for (const QString &id : frame.nodeIds)
                    if (const NodeInstance *node = m_model->node(id))
                        m_dragNodeStarts.insert(id, node->position);
        update();
        return;
    }
    case Hit::Blank:
        // 单击空白清选；拖动框选（相交选中，Ctrl/Shift 追加）。
        m_rubberBaseSelection = ctrlShift ? m_selection : QStringList();
        if (!ctrlShift) {
            setSelection({}, {});
            m_selectedConnectionId.clear();
            m_selectedFrameId.clear();
            m_selectedWaypoint = {};
        }
        m_drag = DragMode::RubberBand;
        m_rubberBandScene = QRectF(m_mouseScene, m_mouseScene);
        update();
        return;
    }
}

void NodeCanvas::mouseMoveEvent(QMouseEvent *event)
{
    m_mouseWidget = event->position();
    m_mouseScene = widgetToScene(event->position());
    m_mouseInside = true;
    if (!m_model)
        return;
    // 中键按住移动就平移：按下事件被窗口激活/子控件吞掉、
    // 或拖动状态残留时，按下没进 Pan 也能从移动补进来，
    // 不让中键拖面板整段没反应（2026-12-19 用户报）。
    // 左键拖动进行中不抢（左键还按着时中键不接管）。
    if (event->buttons().testFlag(Qt::MiddleButton)
        && m_drag != DragMode::Pan
        && !event->buttons().testFlag(Qt::LeftButton)) {
        m_drag = DragMode::Pan;
        m_dragStartWidget = event->position();
        m_panStart = m_pan;
        setCursor(Qt::ClosedHandCursor);
        return;
    }
    if (!m_placementType.isEmpty() && m_drag != DragMode::Pan) {
        if (m_editingLocked) {
            cancelPlacement();
            return;
        }
        // 落连线自动插入候选高亮。
        m_placementConnectionId = connectionAt(m_mouseScene);
        update();
        return;
    }
    if (m_editingLocked && m_drag != DragMode::None
        && m_drag != DragMode::Pan
        && m_drag != DragMode::RubberBand) {
        // 拖动中任务启动：取消这次拖动，节点位置还原到
        // 拖动开始处，不把半截拖动写进图里。
        for (auto it = m_dragNodeStarts.begin();
             it != m_dragNodeStarts.end(); ++it)
            m_model->moveNode(it.key(), it.value());
        m_drag = DragMode::None;
        m_insertCandidateConnection.clear();
        m_dropFrameCandidate.clear();
        m_copycatDropTarget.clear();
        flushDeferredSelection();
        m_wireSnap = {};
        guardEditingLocked();
        update();
        return;
    }
    const QPointF deltaScene = m_mouseScene - m_dragStartScene;
    if (QLineF(m_dragStartWidget, event->position()).length() > 3)
        m_dragMoved = true;
    switch (m_drag) {
    case DragMode::Pan:
        m_pan = m_panStart + (event->position() - m_dragStartWidget);
        update();
        return;
    case DragMode::DragNodes: {
        if (!m_dragMoved)
            return;
        if (!m_dragUndoPushed) {
            m_model->pushUndoSnapshot(); // 整次拖动一步撤销
            m_dragUndoPushed = true;
        }
        m_guideX.clear();
        m_guideY.clear();
        // 以 active 节点算对齐吸附，整组同偏移（多选整体拖动）。
        QPointF offset = deltaScene;
        if (m_dragNodeStarts.contains(m_activeNodeId)) {
            const QPointF proposed =
                m_dragNodeStarts.value(m_activeNodeId) + deltaScene;
            const QPointF aligned = alignedDragPosition(
                m_activeNodeId, proposed, &m_guideX, &m_guideY);
            offset = aligned - m_dragNodeStarts.value(m_activeNodeId);
        }
        for (auto it = m_dragNodeStarts.begin();
             it != m_dragNodeStarts.end(); ++it)
            m_model->moveNode(it.key(), it.value() + offset);
        // 拖无连线单节点标题栏碰线：整线绿高亮候选插入。
        m_insertCandidateConnection.clear();
        if (m_selection.size() == 1) {
            const QString nodeId = m_selection.first();
            bool hasConnection = false;
            for (const Connection &conn : m_model->connections())
                if (conn.fromNode == nodeId || conn.toNode == nodeId)
                    hasConnection = true;
            if (!hasConnection) {
                if (const NodeInstance *node = m_model->node(nodeId)) {
                    const QRectF title =
                        geometry::titleRect(*node).adjusted(-16, -16, 16, 16);
                    for (const Connection &conn : m_model->connections()) {
                        const NodeInstance *from =
                            m_model->node(conn.fromNode);
                        const NodeInstance *to = m_model->node(conn.toNode);
                        if (!from || !to)
                            continue;
                        const QPainterPath path = geometry::connectionPath(
                            portScenePos(*from, conn.fromPort, false),
                            portScenePos(*to, conn.toPort, true),
                            conn.waypoints,
                            m_model->settings().straightLines);
                        for (const QPointF &point :
                             geometry::samplePath(path, 48))
                            if (title.contains(point)) {
                                m_insertCandidateConnection = conn.id;
                                break;
                            }
                        if (!m_insertCandidateConnection.isEmpty())
                            break;
                    }
                }
            }
            // 拖入框高亮。
            m_dropFrameCandidate.clear();
            if (m_model->frameOfNode(nodeId).isEmpty()) {
                if (const NodeInstance *node = m_model->node(nodeId)) {
                    const QPointF center =
                        geometry::nodeRect(*node).center();
                    for (const FrameBox &frame : m_model->frames())
                        if (geometry::frameRect(*m_model, frame)
                                .contains(center))
                            m_dropFrameCandidate = frame.id;
                }
            }
            shakeCheck(m_mouseScene);
        }
        // 拖样本训练节点悬在推理节点/模型路径框上：高亮
        // 落点，松手填模型。拖动不足 12 屏幕像素只是微调
        // 位置，不算投放，免得挨着推理节点挪一下就误触发。
        m_copycatDropTarget =
            QLineF(m_dragStartWidget, event->position()).length() > 12
            ? copycatDropTargetAt(m_mouseScene, event->position(),
                                  event->globalPosition().toPoint())
            : QString();
        update();
        return;
    }
    case DragMode::DragFrame: {
        if (!m_dragMoved)
            return;
        if (!m_dragUndoPushed) {
            m_model->pushUndoSnapshot();
            m_dragUndoPushed = true;
        }
        for (auto it = m_dragNodeStarts.begin();
             it != m_dragNodeStarts.end(); ++it)
            m_model->moveNode(it.key(), it.value() + deltaScene);
        update();
        return;
    }
    case DragMode::RubberBand: {
        m_rubberBandScene = QRectF(m_dragStartScene, m_mouseScene);
        const QRectF band = m_rubberBandScene.normalized();
        QStringList selection = m_rubberBaseSelection;
        for (const NodeInstance &node : m_model->nodes())
            if (geometry::nodeRect(node).intersects(band)
                && !selection.contains(node.id))
                selection.append(node.id); // 框选相交选中
        if (selection != m_selection)
            setSelection(selection,
                         selection.isEmpty() ? QString() : selection.last());
        update();
        return;
    }
    case DragMode::DragWire: {
        // 只吸反方向端口，吸附 30px。
        m_wireSnap = portAt(m_mouseScene, 30 / m_zoom, !m_wireFrom.input,
                            m_wireFrom.input, m_wireFrom.nodeId);
        update();
        return;
    }
    case DragMode::Rewire: {
        // 中点拖：吸任意方向端口（决定改哪头）；端点拖：只吸同方向。
        if (m_rewireByMidpoint)
            m_wireSnap = portAt(m_mouseScene, 30 / m_zoom, true, true);
        else
            m_wireSnap = portAt(m_mouseScene, 30 / m_zoom, !m_rewireFromEnd,
                                m_rewireFromEnd);
        update();
        return;
    }
    case DragMode::DragWaypoint: {
        if (!m_dragMoved)
            return; // 手抖 1px 不记撤销步、不挪折点
        if (!m_dragUndoPushed) {
            m_model->pushUndoSnapshot();
            m_dragUndoPushed = true;
        }
        m_model->moveWaypoint(m_waypointConnectionId, m_waypointIndex,
                              m_mouseScene);
        update();
        return;
    }
    case DragMode::None:
        break;
    }
    refreshHover();
}

void NodeCanvas::refreshHover()
{
    m_mouseInside = true;
    // 无拖动：悬停状态。
    const Hit hit = hitTest(m_mouseScene);
    m_hoverNodeId = hit.nodeId;
    m_hoverConnectionId = hit.connectionId;
    m_hoverFrameId = hit.frameId;
    const PortHit newHoverPort =
        hit.kind == Hit::Port ? hit.port : PortHit();
    if (newHoverPort.nodeId != m_hoverPort.nodeId
        || newHoverPort.portId != m_hoverPort.portId
        || newHoverPort.input != m_hoverPort.input) {
        // 换端口/离开端口：1 秒计时重来，旧名收起。满 1 秒
        // 才由定时器置位出名，未满不出（唯一出名条件）。
        m_hoverPort = newHoverPort;
        m_hoverPortSinceMs = newHoverPort.valid() && m_clock
            ? m_clock->elapsed()
            : -1;
        m_hoverPortNameVisible = false;
        AppToolTip::hide();
        if (newHoverPort.valid()) {
            if (!m_portTipTimer) {
                m_portTipTimer = new UiSchedule(this, [this] {
                    if (!m_hoverPort.valid() || !m_clock
                        || m_hoverPortSinceMs < 0)
                        return;
                    // 还没满 1 秒、或正拖动/鼠标不在画布：
                    // 不出名，但别把定时器一次打死——旧版在
                    // 拖动中到点直接 return 且不再排，松手后
                    // 同一端口 refreshHover 又不重启计时，
                    // 名字就永远出不来（2026-12-19 查实）。
                    // 改为 120ms 后重试，直到满 1 秒且停稳。
                    if (!m_mouseInside || m_drag != DragMode::None
                        || m_clock->elapsed() - m_hoverPortSinceMs
                               < 1000) {
                        m_portTipTimer->start(120);
                        return;
                    }
                    m_hoverPortNameVisible = true;
                    update(); // 画布内浮名（见 paint）
                    const QString tip = portTipText(m_hoverPort);
                    if (!tip.isEmpty())
                        AppToolTip::show(this, tip,
                                         portTipAnchor(m_hoverPort));
                });
            }
            m_portTipTimer->start(1000);
        } else if (m_portTipTimer) {
            m_portTipTimer->stop();
        }
    } else if (newHoverPort.valid() && !m_hoverPortNameVisible
               && m_portTipTimer) {
        // 同一端口内移动：计时不重置（满 1 秒以进入该端口
        // 起算）；定时器若曾被拖动/按下打断，这里补排，
        // 免得停在同一端口上永远等不到出名。
        m_portTipTimer->start(120);
    }
    setCursor(hit.kind == Hit::Port || hit.kind == Hit::HoverButton
                      || hit.kind == Hit::ViewerDot
                  ? Qt::PointingHandCursor
                  : Qt::ArrowCursor);
    update();
}

void NodeCanvas::mouseReleaseEvent(QMouseEvent *event)
{
    // 只认启动拖动的那个键松开：左键拖节点时松开右键/中键
    // 不能把拖动提前结束（平移是中键，其余是左键）。
    const Qt::MouseButton expected = m_drag == DragMode::Pan
        ? Qt::MiddleButton
        : Qt::LeftButton;
    if (m_drag != DragMode::None && event->button() != expected)
        return;
    m_mouseWidget = event->position();
    m_mouseScene = widgetToScene(event->position());
    if (!m_model) {
        m_drag = DragMode::None;
        return;
    }
    const DragMode drag = m_drag;
    m_drag = DragMode::None;
    unsetCursor();
    if (m_editingLocked && drag != DragMode::None
        && drag != DragMode::Pan && drag != DragMode::RubberBand) {
        // 松手时任务已启动：不插入/不连线/不断线，位置还原。
        for (auto it = m_dragNodeStarts.begin();
             it != m_dragNodeStarts.end(); ++it)
            m_model->moveNode(it.key(), it.value());
        m_insertCandidateConnection.clear();
        m_dropFrameCandidate.clear();
        m_copycatDropTarget.clear();
        flushDeferredSelection();
        m_wireSnap = {};
        m_rewireConnectionId.clear();
        update();
        return;
    }
    m_guideX.clear();
    m_guideY.clear();
    switch (drag) {
    case DragMode::Pan:
        applySettingsToModel();
        break;
    case DragMode::DragNodes: {
        // 拖样本训练节点松手落在样本推理节点/其模型路径框
        // 上（拖动 >12 屏幕像素）：投放模型，不当挪位置——
        // 训练节点还原原位，工作区找 latest 填推理路径并
        // 重算单帧；找不到模型工作区给中文提示、路径不变。
        // 松手不在推理节点上就是普通移动，绝不误触发。
        const QString dropTarget =
            m_dragMoved
                    && QLineF(m_dragStartWidget, event->position())
                               .length()
                           > 12
                ? copycatDropTargetAt(
                      m_mouseScene, event->position(),
                      event->globalPosition().toPoint())
                : QString();
        if (!dropTarget.isEmpty()) {
            const QString trainId = m_selection.first();
            for (auto it = m_dragNodeStarts.begin();
                 it != m_dragNodeStarts.end(); ++it)
                m_model->moveNode(it.key(), it.value());
            m_insertCandidateConnection.clear();
            m_dropFrameCandidate.clear();
            m_copycatDropTarget.clear();
            // 投放成功：不补发训练节点选中，工作区随即选中
            // 推理节点（参数栏/查看器切过去看重算结果）。
            m_deferSelectionEmit = false;
            emit copycatTrainDropped(trainId, dropTarget);
            break;
        }
        if (m_dragMoved) {
            if (!m_insertCandidateConnection.isEmpty()
                && m_selection.size() == 1)
                finishNodeDragInsert(m_selection.first());
            else
                updateFrameMembershipOnDrop(m_selection);
            notifyEdited(); // 位置变了，工程要存
        }
        m_insertCandidateConnection.clear();
        m_dropFrameCandidate.clear();
        m_copycatDropTarget.clear();
        flushDeferredSelection(); // 普通移动/点击：松手切面板
        break;
    }
    case DragMode::DragFrame:
        if (m_dragMoved)
            notifyEdited();
        break;
    case DragMode::DragWire:
        if (m_wireSnap.valid()) {
            tryConnect(m_wireFrom, m_wireSnap); // 失败原因在里面提示
        } else {
            // 没吸附上：看看是不是松在自己节点/同方向端口上——
            // 吸附逻辑把这两种排除了，不查就会静默没反应。
            // 松在空白处是取消连线，不打扰。
            const PortHit near =
                portAt(m_mouseScene, 30 / m_zoom, true, true);
            if (near.valid() && near.nodeId == m_wireFrom.nodeId)
                showStatus(QStringLiteral("连线失败：节点不能连到"
                                          "自己身上。"),
                           true);
            else if (near.valid() && near.input == m_wireFrom.input)
                showStatus(QStringLiteral(
                               "连线失败：方向反了。输出口（右边）"
                               "要接到输入口（左边），同方向的口"
                               "接不上。"),
                           true);
        }
        m_wireSnap = {};
        break;
    case DragMode::Rewire: {
        const qreal movedDistance =
            QLineF(m_mouseScene, m_rewireOriginalPoint).length() * m_zoom;
        if (m_wireSnap.valid()) {
            // 拉到端口改接（中点拖按端口方向决定改哪头）。
            const bool moveFromEnd =
                m_rewireByMidpoint ? !m_wireSnap.input : m_rewireFromEnd;
            rewireConnection(m_rewireConnectionId, moveFromEnd, m_wireSnap);
        } else if (!m_rewireByMidpoint
                   && portAt(m_mouseScene, 30 / m_zoom, true, true)
                          .valid()) {
            // 松在同方向端口上：改接方向反了，旧线保留并说清，
            // 不当成拉远断线。
            showStatus(QStringLiteral("改接失败：方向反了。输出口"
                                      "（右边）要接到输入口（左边），"
                                      "旧线保留。"),
                       true);
        } else if (m_rewireByMidpoint && movedDistance > 90
                   && QLineF(m_mouseScene, m_dragStartScene).length()
                              * m_zoom
                          > 90) {
            // 拉中点超过 90px 断线（孤儿折点随线一起清）。必须
            // 真拖了 90px：只在离中点远处点一下连线选中它、
            // 原地松手，不能把线断掉（movedDistance 是离中点的
            // 距离，点选位置本身就可能离中点很远）。
            if (m_model->disconnect(m_rewireConnectionId)) {
                m_selectedConnectionId.clear();
                m_selectedWaypoint = {};
                showStatus(QStringLiteral("已断开连线。"));
                notifyEdited();
            }
        } else if (!m_rewireByMidpoint && movedDistance > 32) {
            // 拉端点超过 32px 且没接到端口：断线。
            if (m_model->disconnect(m_rewireConnectionId)) {
                m_selectedConnectionId.clear();
                m_selectedWaypoint = {};
                showStatus(QStringLiteral("已断开连线。"));
                notifyEdited();
            }
        }
        // 距离不够 = 取消，旧线原样保留。
        m_wireSnap = {};
        m_rewireConnectionId.clear();
        break;
    }
    case DragMode::DragWaypoint:
        if (m_dragMoved)
            notifyEdited();
        break;
    case DragMode::RubberBand:
    case DragMode::None:
        break;
    }
    // 松手后按当前位置刷新悬停：停在端口上满 1 秒出端口名
    // （拖动中不更新悬停，松手不补的话 tooltip 永不触发）。
    refreshHover();
    update();
}

void NodeCanvas::mouseDoubleClickEvent(QMouseEvent *event)
{
    if (!m_model || event->button() != Qt::LeftButton)
        return;
    if (m_editingLocked) {
        showStatus(QStringLiteral("任务运行中：先暂停/取消或等它跑完，"
                                  "再改节点图。"));
        return;
    }
    m_mouseScene = widgetToScene(event->position());
    const Hit hit = hitTest(m_mouseScene);
    if (hit.kind == Hit::Node) {
        renameNodeInteractive(hit.nodeId); // 双击改名
    } else if (hit.kind == Hit::FrameTitle || hit.kind == Hit::Frame) {
        beginInlineRename(QString(), hit.frameId);
    } else if (hit.kind == Hit::Connection) {
        // 双击删线。
        if (m_model->disconnect(hit.connectionId)) {
            m_selectedConnectionId.clear();
            m_selectedWaypoint = {};
            showStatus(QStringLiteral("已删除连线。"));
            notifyEdited();
        }
    }
}

namespace {
// 拖进画布的本地文件路径（只取第一个，模型一次填一个）。
QString droppedLocalFile(const QMimeData *mime)
{
    if (!mime || !mime->hasUrls())
        return {};
    for (const QUrl &url : mime->urls()) {
        if (url.isLocalFile() && !url.toLocalFile().isEmpty())
            return url.toLocalFile();
    }
    return {};
}
} // namespace

void NodeCanvas::dragEnterEvent(QDragEnterEvent *event)
{
    // 只接本地文件拖拽；是不是 .mbcat、落点对不对，
    // drop 时给中文提示，不在这里静默拒绝让人摸不着头脑。
    if (!droppedLocalFile(event->mimeData()).isEmpty()) {
        event->setDropAction(Qt::CopyAction);
        event->accept();
        return;
    }
    event->ignore();
}

void NodeCanvas::dragMoveEvent(QDragMoveEvent *event)
{
    if (!droppedLocalFile(event->mimeData()).isEmpty()) {
        event->setDropAction(Qt::CopyAction);
        event->accept();
        return;
    }
    event->ignore();
}

void NodeCanvas::dropEvent(QDropEvent *event)
{
    const QString path = droppedLocalFile(event->mimeData());
    if (path.isEmpty() || !m_model) {
        event->ignore();
        return;
    }
    event->setDropAction(Qt::CopyAction);
    event->accept();
    const Hit hit = hitTest(widgetToScene(event->position()));
    const NodeInstance *node =
        hit.nodeId.isEmpty() ? nullptr : m_model->node(hit.nodeId);
    if (!path.endsWith(QStringLiteral(".mbcat"),
                       Qt::CaseInsensitive)) {
        showStatus(QStringLiteral(
                       "拖进来的不是 .mbcat 模型文件：%1。"
                       "模型路径没改。")
                       .arg(path),
                   true);
        return;
    }
    if (!node
        || node->typeId != QStringLiteral("copycatInference")) {
        showStatus(QStringLiteral(
                       "把 .mbcat 拖到「样本推理」节点上，"
                       "或拖进它的模型文件路径框。"),
                   true);
        return;
    }
    if (guardEditingLocked())
        return;
    const QString nodeId = node->id;
    const QString nodeName = node->name;
    // 同一文件重复拖入：setParam 同值返回 false，但用户
    // 意图明确，按成功处理并重算单帧，不报没填上。
    const bool samePath =
        node->params.value(QStringLiteral("model_file")).toString()
        == path;
    if (!samePath
        && !m_model->setParam(nodeId,
                              QStringLiteral("model_file"), path)) {
        showStatus(QStringLiteral("模型路径没填上：%1").arg(path),
                   true);
        return;
    }
    setSelection({nodeId}, nodeId);
    emit viewNodeRequested(nodeId); // 查看器切过来，单帧自动重算
    emit paramsRefreshRequested(nodeId);
    notifyEdited(); // graphEdited：标未保存 + 单帧预览重算
    showStatus(QStringLiteral("模型文件已填入「%1」：%2")
                   .arg(nodeName, path));
}

void NodeCanvas::wheelEvent(QWheelEvent *event)
{
    const auto steps = PointerInput::verticalWheelSteps(*event);
    if (qFuzzyIsNull(steps))
        return; // 横向滚轮不缩放（以前会误判成缩小一档）
    // 滚轮档位缩放 35/60/100/120，以鼠标为锚。
    const int current = qRound(m_zoom * 100);
    int index = 0;
    for (int i = 0; i < 4; ++i)
        if (qAbs(kZoomSteps[i] - current) < qAbs(kZoomSteps[index] - current))
            index = i;
    index += steps > 0 ? 1 : -1;
    index = qBound(0, index, 3);
    setZoomPercent(kZoomSteps[index], event->position());
    event->accept();
    // 缩放后端口位置变了：按鼠标当前位置刷新悬停/计时。
    m_mouseWidget = event->position();
    m_mouseScene = widgetToScene(event->position());
    refreshHover();
}

void NodeCanvas::keyPressEvent(QKeyEvent *event)
{
    if (!m_model) {
        QWidget::keyPressEvent(event);
        return;
    }
    // 画布键走快捷键登记表（设置里改了立刻生效），不写死。
    const QKeySequence pressed(event->keyCombination());
    const auto matches = [&pressed](const char *id, bool alt = false) {
        const QKeySequence seq = MatteboxShortcuts::sequence(
            QString::fromLatin1(id), alt);
        return !seq.isEmpty() && seq == pressed;
    };
    const bool editingKey =
        matches("canvas_delete") || matches("canvas_delete", true)
        || matches("canvas_rename") || matches("canvas_cut")
        || matches("canvas_paste") || matches("undo")
        || matches("redo") || matches("redo", true)
        || matches("canvas_pass_through")
        || matches("add_tool") || matches("add_tool", true);
    if (m_editingLocked && editingKey) {
        showStatus(QStringLiteral("任务运行中：先暂停/取消或等它跑完，"
                                  "再改节点图。"));
        return;
    }
    if (event->key() == Qt::Key_Escape) {
        if (!m_placementType.isEmpty())
            cancelPlacement();
        else {
            setSelection({}, {});
            m_selectedConnectionId.clear();
            m_selectedFrameId.clear();
            m_selectedWaypoint = {};
            update();
        }
        return;
    }
    if (matches("canvas_delete") || matches("canvas_delete", true)) {
        deleteSelection();
        return;
    }
    if (matches("canvas_rename")) {
        if (!m_activeNodeId.isEmpty())
            renameNodeInteractive(m_activeNodeId);
        return;
    }
    if (matches("canvas_select_all")) {
        QStringList all;
        for (const NodeInstance &node : m_model->nodes())
            all.append(node.id);
        setSelection(all, all.isEmpty() ? QString() : all.first());
        return;
    }
    if (matches("canvas_copy")) { copySelection(); return; }
    if (matches("canvas_cut")) { cutSelection(); return; }
    if (matches("canvas_paste")) { pasteAtMouse(); return; }
    if (matches("undo")) {
        if (m_model->undo()) {
            setSelection({}, {});
            notifyEdited();
        }
        return;
    }
    if (matches("redo") || matches("redo", true)) {
        if (m_model->redo()) {
            setSelection({}, {});
            notifyEdited();
        }
        return;
    }
    if (matches("canvas_pass_through")) {
        togglePassThroughSelection();
        return;
    }
    // Ctrl+Space 主键（Hashimoto 2026-12-19 定），
    // Shift+Space 备用：中文输入法可能吞 Ctrl+Space。
    if (matches("add_tool") || matches("add_tool", true)) {
        showSearchAddNode();
        return;
    }
    QWidget::keyPressEvent(event);
}


bool NodeCanvas::toolTipTarget(QPoint position, QString &text,
                               QRect &anchor) const
{
    // AppToolTip 全局控制器在 Enter/MouseMove/ToolTip 时问
    // 这里（虚拟控件正路）。旧版没接这个接口：控制器按
    // 空 toolTip() 在每次移动时 hide()，画布 event() 的
    // ToolTip 分支被它截走轮不到，定时器直弹的提示只要
    // 鼠标再动一下就被收掉且不再回来——悬停出名界面验
    // 不出的根因（2026-12-19 查实）。
    if (!m_model || m_drag != DragMode::None)
        return false; // 拖线/拖节点中不出任何名
    const Hit hit = hitTest(widgetToScene(QPointF(position)));
    switch (hit.kind) {
    case Hit::Port:
        // 端口名唯一条件：悬停该端口满 1 秒已置位。未满
        // 不给文本，控制器的 650ms 延迟也提前不了。
        if (!m_hoverPortNameVisible
            || hit.port.nodeId != m_hoverPort.nodeId
            || hit.port.portId != m_hoverPort.portId
            || hit.port.input != m_hoverPort.input)
            return false;
        text = portTipText(hit.port);
        anchor = portTipAnchor(hit.port);
        return !text.isEmpty();
    case Hit::StatusDot:
        if (const NodeInstance *node = m_model->node(hit.nodeId)) {
            if (node->passThrough)
                text = QStringLiteral("直通中 · 不算");
            else if (node->state == NodeState::Done)
                text = QStringLiteral("已算完");
            else if (node->state == NodeState::Dirty)
                text = QStringLiteral("需重跑");
            else if (node->state == NodeState::Running)
                text = QStringLiteral("计算中（进度看下方状态栏）");
            else if (node->state == NodeState::Paused)
                text = QStringLiteral("已暂停");
            else if (node->state == NodeState::Failed)
                text = node->lastError.isEmpty()
                    ? QStringLiteral("报错")
                    : QStringLiteral("报错：") + node->lastError;
            else
                text = QStringLiteral("未跑");
            const QRectF rect = geometry::nodeRect(*node);
            const QPointF centre = sceneToWidget(
                {rect.right() - 14, rect.top() + 12});
            anchor = QRect(qRound(centre.x()) - 11,
                           qRound(centre.y()) - 11, 22, 22);
            return true;
        }
        return false;
    case Hit::HoverButton:
        text = hit.hoverButton == 0
            ? QStringLiteral("开始算这个节点（只跑它一个）")
            : hit.hoverButton == 1 ? QStringLiteral("暂停")
                                   : QStringLiteral("取消");
        anchor = QRect(position, QSize(1, 1));
        return true;
    case Hit::ViewerDot:
        text = QStringLiteral("在查看器里看这个节点的结果");
        anchor = QRect(position, QSize(1, 1));
        return true;
    case Hit::Node:
        if (const NodeInstance *node = m_model->node(hit.nodeId);
            node && node->type()) {
            text = QStringLiteral("%1\n%2")
                       .arg(node->name, node->type()->description);
            if (node->state == NodeState::Failed
                && !node->lastError.isEmpty())
                text += QStringLiteral("\n失败原因：")
                    + node->lastError;
            anchor = QRect(position, QSize(1, 1));
            return true;
        }
        return false;
    case Hit::Connection:
        text = QStringLiteral("拖中点断线/改接，Alt+点击加折点，"
                              "双击删线");
        anchor = QRect(position, QSize(1, 1));
        return true;
    default:
        return false;
    }
}

void NodeCanvas::leaveEvent(QEvent *event)
{
    m_mouseInside = false;
    m_hoverNodeId.clear();
    m_hoverConnectionId.clear();
    m_hoverFrameId.clear();
    m_hoverPort = {};
    m_hoverPortSinceMs = -1;
    m_hoverPortNameVisible = false;
    if (m_portTipTimer)
        m_portTipTimer->stop();
    AppToolTip::hide();
    update();
    QWidget::leaveEvent(event);
}

bool NodeCanvas::event(QEvent *event)
{
    if (event->type() == QEvent::Resize && m_model
        && !m_model->nodes().isEmpty()) {
        // 分隔条拖动/窗口缩放后节点面板变小：原来全部节点都看得见
        // （已适配）、变小后被遮住时，停拖 250ms 后自动一键适配，
        // 不遮住已适配内容（审计实测）。用户自己放大平移过的视图
        // （原来就没全看见）不动，不抢他的视角。
        auto *resize = static_cast<QResizeEvent *>(event);
        const QSize oldSize = resize->oldSize();
        if (oldSize.isValid() && oldSize != resize->size()) {
            QRectF bounds;
            for (const NodeInstance &node : m_model->nodes())
                bounds = bounds.isNull()
                    ? geometry::nodeRect(node)
                    : bounds.united(geometry::nodeRect(node));
            const QRectF viewBounds(
                sceneToWidget(bounds.topLeft()),
                QSizeF(bounds.width() * m_zoom, bounds.height() * m_zoom));
            const bool fittedBefore =
                QRectF(QPointF(0, 0), QSizeF(oldSize))
                    .contains(viewBounds);
            const bool fitsNow =
                QRectF(QPointF(0, 0), QSizeF(resize->size()))
                    .contains(viewBounds);
            // 放大恢复：上次是系统自动适配的、视角没被动过，
            // 放大后也自动适配（见头文件 m_autoFitted 说明）。
            const bool grewBack = m_autoFitted
                && qFuzzyCompare(m_zoom, m_autoFittedZoom)
                && m_pan == m_autoFittedPan
                && resize->size().width() * resize->size().height()
                       > oldSize.width() * oldSize.height();
            if ((fittedBefore && !fitsNow) || grewBack) {
                if (!m_resizeFitTimer) {
                    m_resizeFitTimer = new UiSchedule(this, [this] {
                        // 排队后用户自己缩放/平移过就不抢视角。
                        if (m_resizeFitPending
                            && qFuzzyCompare(m_zoom, m_resizeFitZoom)
                            && m_pan == m_resizeFitPan) {
                            fitView();
                            m_autoFitted = true;
                            m_autoFittedZoom = m_zoom;
                            m_autoFittedPan = m_pan;
                        }
                        m_resizeFitPending = false;
                    });
                }
                m_resizeFitZoom = m_zoom;
                m_resizeFitPan = m_pan;
                m_resizeFitPending = true;
                m_resizeFitTimer->start(250);
            }
        }
    }
    if (event->type() == QEvent::ToolTip && m_model) {
        auto *help = static_cast<QHelpEvent *>(event);
        const QPointF scenePos = widgetToScene(help->pos());
        const Hit hit = hitTest(scenePos);
        QString tip;
        if (hit.kind == Hit::Port) {
            // 端口名悬停满 1 秒才出：未满先压住，到点由
            // m_portTipTimer 置位弹出。（注：AppToolTip 全局
            // 控制器会先截走 ToolTip 事件问 toolTipTarget，
            // 本分支只是兜底，两路规则一致。）
            if (m_hoverPortNameVisible
                && hit.port.nodeId == m_hoverPort.nodeId
                && hit.port.portId == m_hoverPort.portId
                && hit.port.input == m_hoverPort.input)
                tip = portTipText(hit.port);
            else
                return true;
        } else if (hit.kind == Hit::StatusDot) {
            if (const NodeInstance *node = m_model->node(hit.nodeId)) {
                if (node->passThrough)
                    tip = QStringLiteral("直通中 · 不算");
                else if (node->state == NodeState::Done)
                    tip = QStringLiteral("已算完");
                else if (node->state == NodeState::Dirty)
                    tip = QStringLiteral("需重跑");
                else if (node->state == NodeState::Running)
                    tip = QStringLiteral("计算中（进度看下方状态栏）");
                else if (node->state == NodeState::Paused)
                    tip = QStringLiteral("已暂停");
                else if (node->state == NodeState::Failed)
                    tip = node->lastError.isEmpty()
                        ? QStringLiteral("报错")
                        : QStringLiteral("报错：") + node->lastError;
                else
                    tip = QStringLiteral("未跑");
            }
        } else if (hit.kind == Hit::HoverButton) {
            tip = hit.hoverButton == 0
                ? QStringLiteral("开始算这个节点（只跑它一个）")
                : hit.hoverButton == 1 ? QStringLiteral("暂停")
                                       : QStringLiteral("取消");
        } else if (hit.kind == Hit::ViewerDot) {
            tip = QStringLiteral("在查看器里看这个节点的结果");
        } else if (hit.kind == Hit::Node) {
            if (const NodeInstance *node = m_model->node(hit.nodeId);
                node && node->type()) {
                tip = QStringLiteral("%1\n%2")
                          .arg(node->name, node->type()->description);
                if (node->state == NodeState::Failed
                    && !node->lastError.isEmpty())
                    tip += QStringLiteral("\n失败原因：") + node->lastError;
            }
        } else if (hit.kind == Hit::Connection) {
            tip = QStringLiteral("拖中点断线/改接，Alt+点击加折点，"
                                 "双击删线");
        }
        if (!tip.isEmpty()) {
            AppToolTip::show(this, tip, QRect(help->pos(), QSize(1, 1)));
            return true;
        }
    }
    return QWidget::event(event);
}

bool NodeCanvas::eventFilter(QObject *watched, QEvent *event)
{
    // 改名框 Esc 取消：QLineEdit 按 Esc 不发信号，失焦还会触发
    // editingFinished 提交——先记取消标记再删框，提交路径认标记。
    if (watched == m_renameEditor && event->type() == QEvent::KeyPress) {
        auto *key = static_cast<QKeyEvent *>(event);
        if (key->key() == Qt::Key_Escape) {
            m_renameCancelled = true;
            m_renameEditor->deleteLater();
            m_renameEditor = nullptr;
            m_renameNodeId.clear();
            m_renameFrameId.clear();
            setFocus();
            return true;
        }
    }
    // 右上悬浮卡：平移/缩放按钮按住拖（拖平移/拖缩放），单击走原动作。
    if (watched->objectName() == QStringLiteral("panButton")
        || watched->objectName() == QStringLiteral("zoomButton")) {
        if (event->type() == QEvent::MouseButtonPress) {
            auto *mouse = static_cast<QMouseEvent *>(event);
            m_cardDragStart = mouse->globalPosition().toPoint();
            m_cardDragMoved = false;
            m_cardDragZoomStart = m_zoom;
            m_panStart = m_pan;
        } else if (event->type() == QEvent::MouseMove) {
            auto *mouse = static_cast<QMouseEvent *>(event);
            const QPoint delta =
                mouse->globalPosition().toPoint() - m_cardDragStart;
            if (delta.manhattanLength() > 4)
                m_cardDragMoved = true;
            if (m_cardDragMoved) {
                if (watched->objectName() == QStringLiteral("panButton")) {
                    m_pan = m_panStart + delta;
                    update();
                } else if (watched->objectName()
                           == QStringLiteral("zoomButton")) {
                    // 上拖放大、下拖缩小（连续缩放，松手吸附档位）。
                    const qreal zoom = qBound<qreal>(
                        0.35, m_cardDragZoomStart * (1 - delta.y() / 160.0),
                        1.2);
                    setZoomPercent(qRound(zoom * 100));
                }
                return true; // 拖动中不触发按钮
            }
        } else if (event->type() == QEvent::MouseButtonRelease
                   && m_cardDragMoved) {
            if (watched->objectName() == QStringLiteral("zoomButton")) {
                // 吸附最近档位。
                const int current = qRound(m_zoom * 100);
                int best = kZoomSteps[0];
                for (int step : kZoomSteps)
                    if (qAbs(step - current) < qAbs(best - current))
                        best = step;
                setZoomPercent(best);
            } else {
                applySettingsToModel();
            }
            m_cardDragMoved = false;
            return true; // 拖过就不再算单击
        }
    }
    return QWidget::eventFilter(watched, event);
}

} // namespace mattebox::nodes
