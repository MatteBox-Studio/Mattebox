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

#include <QHelpEvent>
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
        if (wantInput) {
            for (int i = 0; i < node.type()->inputs.size(); ++i) {
                const qreal d = QLineF(scenePos,
                                       geometry::inputPortPos(node, i))
                                    .length();
                if (d < bestDistance) {
                    bestDistance = d;
                    best = {node.id, node.type()->inputs.at(i).id, true};
                }
            }
        }
        if (wantOutput) {
            for (int i = 0; i < node.type()->outputs.size(); ++i) {
                const qreal d = QLineF(scenePos,
                                       geometry::outputPortPos(node, i))
                                    .length();
                if (d < bestDistance) {
                    bestDistance = d;
                    best = {node.id, node.type()->outputs.at(i).id, false};
                }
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
            geometry::portPos(*from, conn.fromPort, false),
            geometry::portPos(*to, conn.toPort, true), conn.waypoints,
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
    // 端口优先于节点本体，半径 15 屏幕像素：端口圆本身只有
    // 7 场景半径，抓偏一点就拖走节点（审计实测），放大命中区。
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
        const QPointF dot(rect.right() - 18,
                          rect.top() + geometry::kTitleHeight / 2);
        if (QLineF(scenePos, dot).length() < 11 / m_zoom) {
            hit.kind = Hit::ViewerDot;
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

void NodeCanvas::mousePressEvent(QMouseEvent *event)
{
    setFocus();
    m_mouseWidget = event->position();
    m_mouseScene = widgetToScene(event->position());
    m_mouseInside = true;
    if (!m_model)
        return;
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
    if (event->button() == Qt::MiddleButton) {
        m_drag = DragMode::Pan;
        m_dragStartWidget = event->position();
        m_panStart = m_pan;
        setCursor(Qt::ClosedHandCursor);
        return;
    }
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
        if (hit.kind == Hit::HoverButton || hit.kind == Hit::ViewerDot) {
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
            geometry::portPos(*from, conn->fromPort, false);
        const QPointF toPos = geometry::portPos(*to, conn->toPort, true);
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
    if (!m_placementType.isEmpty()) {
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
                            geometry::portPos(*from, conn.fromPort, false),
                            geometry::portPos(*to, conn.toPort, true),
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
    // 无拖动：悬停状态。
    const Hit hit = hitTest(m_mouseScene);
    m_hoverNodeId = hit.nodeId;
    m_hoverConnectionId = hit.connectionId;
    m_hoverFrameId = hit.frameId;
    m_hoverPort = hit.kind == Hit::Port ? hit.port : PortHit();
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
    case DragMode::DragNodes:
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
        break;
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
        || matches("add_tool");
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
    if (matches("add_tool")) { showSearchAddNode(); return; }
    QWidget::keyPressEvent(event);
}

void NodeCanvas::leaveEvent(QEvent *event)
{
    m_mouseInside = false;
    m_hoverNodeId.clear();
    m_hoverConnectionId.clear();
    m_hoverFrameId.clear();
    m_hoverPort = {};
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
            if (const NodeInstance *node = m_model->node(hit.nodeId);
                node && node->type()) {
                const PortDef *port = hit.port.input
                    ? node->type()->inputPort(hit.port.portId)
                    : node->type()->outputPort(hit.port.portId);
                if (port)
                    tip = QStringLiteral("%1「%2」口（%3%4）\n%5")
                              .arg(hit.port.input ? QStringLiteral("输入")
                                                  : QStringLiteral("输出"),
                                   port->name, portTypeName(port->type),
                                   port->optional
                                       ? QStringLiteral("，可选")
                                       : QString(),
                                   port->tooltip);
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
