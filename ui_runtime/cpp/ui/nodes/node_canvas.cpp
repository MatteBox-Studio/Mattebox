// 节点画布主体：构造、模型绑定、视图变换、选择状态。
// 绘制/输入/操作/菜单在同目录其他文件（见 node_canvas.h 头注释）。
#include "node_canvas.h"

#include "node_geometry.h"
#include "../controls/text_input.h"
#include "../../runtime/runtime_paths.h"

#include <QAction>
#include <QElapsedTimer>
#include <QMouseEvent>
#include <algorithm>

namespace mattebox::nodes {
NodeCanvas::NodeCanvas(QWidget *parent) : QWidget(parent)
{
    setMouseTracking(true);
    setAcceptDrops(true); // .mbcat 拖到推理节点填模型路径
    setFocusPolicy(Qt::StrongFocus);
    setMinimumSize(320, 200);
    m_clock = new QElapsedTimer;
    m_clock->start();
    m_ownedModel = new GraphModel(this);
    // 视图四开关持久化：先读上次的（RuntimePaths 设置），绑工程模型后以
    // 工程 settings 为准（setModel 覆盖）；改开关时两边都写。
    auto settings = RuntimePaths::settings();
    GraphSettings graphSettings = m_ownedModel->settings();
    graphSettings.autoAlign =
        settings.value(QStringLiteral("nodeCanvas/autoAlign"), true).toBool();
    graphSettings.centerAlign =
        settings.value(QStringLiteral("nodeCanvas/centerAlign"), false)
            .toBool();
    graphSettings.straightLines =
        settings.value(QStringLiteral("nodeCanvas/straightLines"), false)
            .toBool();
    graphSettings.snapToGrid =
        settings.value(QStringLiteral("nodeCanvas/snapToGrid"), false)
            .toBool();
    m_ownedModel->setSettings(graphSettings);
    setModel(m_ownedModel);
    buildChrome();
}

NodeCanvas::~NodeCanvas() { delete m_clock; }

void NodeCanvas::setModel(GraphModel *model)
{
    if (m_model == model)
        return;
    if (m_model)
        disconnect(m_model, nullptr, this, nullptr);
    m_model = model;
    m_selection.clear();
    m_activeNodeId.clear();
    m_viewerNodeId.clear();
    m_selectedConnectionId.clear();
    m_selectedFrameId.clear();
    m_selectedWaypoint = {};
    m_hoverNodeId.clear();
    m_hoverConnectionId.clear();
    m_hoverFrameId.clear();
    m_hoverPort = {};
    m_hoverPortSinceMs = -1;
    m_hoverPortNameVisible = false;
    m_portSides.clear();
    m_drag = DragMode::None;
    m_insertCandidateConnection.clear();
    m_dropFrameCandidate.clear();
    if (m_renameEditor) {
        m_renameEditor->deleteLater();
        m_renameEditor = nullptr;
        m_renameNodeId.clear();
        m_renameFrameId.clear();
    }
    cancelPlacement();
    if (m_model) {
        const GraphSettings &settings = m_model->settings();
        m_zoom = qBound<qreal>(0.1, settings.zoom, 4.0);
        m_pan = settings.pan;
        connect(m_model, &GraphModel::graphChanged, this, [this] {
            // 模型变了：清掉指向已删对象的选择，刷新绘制。
            QStringList kept;
            for (const QString &id : m_selection)
                if (m_model->node(id))
                    kept.append(id);
            if (kept != m_selection) {
                m_selection = kept;
                emit selectionChanged(m_selection);
            }
            if (!m_activeNodeId.isEmpty() && !m_model->node(m_activeNodeId))
                m_activeNodeId.clear();
            if (!m_selectedConnectionId.isEmpty()
                && !m_model->connection(m_selectedConnectionId))
                m_selectedConnectionId.clear();
            // 框/折点/查看器/悬停指向已删对象时一并清：不清的话
            // Delete 会先去删一个不存在的折点、什么都不发生，
            // 框选中态也残留（撤销删框后最常见）。
            if (!m_selectedFrameId.isEmpty()) {
                bool frameExists = false;
                for (const FrameBox &frame : m_model->frames())
                    if (frame.id == m_selectedFrameId)
                        frameExists = true;
                if (!frameExists)
                    m_selectedFrameId.clear();
            }
            if (!m_selectedWaypoint.first.isEmpty()) {
                const Connection *conn =
                    m_model->connection(m_selectedWaypoint.first);
                if (!conn || m_selectedWaypoint.second < 0
                    || m_selectedWaypoint.second
                           >= conn->waypoints.size())
                    m_selectedWaypoint = {};
            }
            if (!m_viewerNodeId.isEmpty()
                && !m_model->node(m_viewerNodeId))
                m_viewerNodeId.clear();
            if (!m_hoverNodeId.isEmpty() && !m_model->node(m_hoverNodeId))
                m_hoverNodeId.clear();
            if (!m_hoverConnectionId.isEmpty()
                && !m_model->connection(m_hoverConnectionId))
                m_hoverConnectionId.clear();
            update();
        });
        connect(m_model, &GraphModel::nodeChanged, this,
                [this](const QString &) { update(); });
    }
    update();
}

void NodeCanvas::setSelectedNodes(const QStringList &nodeIds)
{
    QStringList kept;
    for (const QString &id : nodeIds)
        if (m_model && m_model->node(id) && !kept.contains(id))
            kept.append(id);
    setSelection(kept, kept.isEmpty() ? QString() : kept.last());
}

void NodeCanvas::setSelection(const QStringList &ids, const QString &active)
{
    const bool changed = ids != m_selection;
    m_selection = ids;
    const QString newActive =
        (!active.isEmpty() && ids.contains(active))
            ? active
            : (ids.isEmpty() ? QString() : ids.last());
    const bool activeChanged = newActive != m_activeNodeId;
    m_activeNodeId = newActive;
    // 拖训练节点投放期间暂缓选中信号（见头文件）：参数栏
    // 保持推理节点模型路径框，松手 flushDeferredSelection
    // 再补发；投放成功工作区会选中推理节点，那次不暂缓。
    if (!m_deferSelectionEmit) {
        if (changed)
            emit selectionChanged(m_selection);
        if (activeChanged) {
            emit activeNodeChanged(m_activeNodeId);
            if (!m_activeNodeId.isEmpty())
                emit paramsRefreshRequested(m_activeNodeId);
        }
    }
    update();
}

void NodeCanvas::flushDeferredSelection()
{
    if (!m_deferSelectionEmit)
        return;
    m_deferSelectionEmit = false;
    emit selectionChanged(m_selection);
    emit activeNodeChanged(m_activeNodeId);
    if (!m_activeNodeId.isEmpty())
        emit paramsRefreshRequested(m_activeNodeId);
}

void NodeCanvas::setViewerNodeId(const QString &nodeId)
{
    m_viewerNodeId = nodeId;
    update();
}

QPointF NodeCanvas::widgetToScene(const QPointF &widgetPos) const
{
    return (widgetPos - m_pan) / m_zoom;
}

QPointF NodeCanvas::sceneToWidget(const QPointF &scenePos) const
{
    return scenePos * m_zoom + m_pan;
}

void NodeCanvas::setZoomPercent(int percent, const QPointF &anchorWidget)
{
    const qreal newZoom = qBound<qreal>(0.1, percent / 100.0, 4.0);
    const QPointF anchor = anchorWidget.x() < 0
        ? QPointF(width() / 2.0, height() / 2.0)
        : anchorWidget;
    const QPointF sceneAnchor = widgetToScene(anchor);
    m_zoom = newZoom;
    m_pan = anchor - sceneAnchor * m_zoom;
    if (m_zoomAction)
        m_zoomAction->setText(
            QStringLiteral("%1%").arg(qRound(m_zoom * 100)));
    applySettingsToModel();
    update();
}

void NodeCanvas::fitView()
{
    if (!m_model || m_model->nodes().isEmpty()) {
        m_zoom = 1.0;
        m_pan = {width() / 2.0, height() / 2.0};
        if (m_zoomAction)
            m_zoomAction->setText(QStringLiteral("100%"));
        applySettingsToModel();
        update();
        return;
    }
    QRectF bounds;
    for (const NodeInstance &node : m_model->nodes())
        bounds = bounds.isNull() ? geometry::nodeRect(node)
                                 : bounds.united(geometry::nodeRect(node));
    for (const FrameBox &frame : m_model->frames()) {
        const QRectF rect = geometry::frameRect(*m_model, frame);
        if (!rect.isNull())
            bounds = bounds.united(rect);
    }
    const qreal margin = 48;
    const qreal zoomX = (width() - margin * 2) / qMax<qreal>(1, bounds.width());
    const qreal zoomY =
        (height() - margin * 2) / qMax<qreal>(1, bounds.height());
    m_zoom = qBound<qreal>(0.1, qMin(zoomX, zoomY), 1.2);
    m_pan = QPointF(width() / 2.0, height() / 2.0) - bounds.center() * m_zoom;
    if (m_zoomAction)
        m_zoomAction->setText(
            QStringLiteral("%1%").arg(qRound(m_zoom * 100)));
    applySettingsToModel();
    update();
}

void NodeCanvas::setEditingLocked(bool locked)
{
    m_editingLocked = locked;
    if (locked)
        cancelPlacement();
    if (m_topBar)
        m_topBar->setEnabled(!locked);
}

void NodeCanvas::setChromeVisible(bool visible)
{
    m_chromeVisible = visible;
    if (m_topBar)
        m_topBar->setVisible(visible);
    if (m_viewCard)
        m_viewCard->setVisible(visible);
}

void NodeCanvas::resizeEvent(QResizeEvent *event)
{
    QWidget::resizeEvent(event);
    syncChromeGeometry();
}

void NodeCanvas::syncChromeGeometry()
{
    if (m_topBar) {
        m_topBar->resize(m_topBar->sizeHint());
        m_topBar->move(10, 10);
        m_topBar->raise();
    }
    if (m_viewCard) {
        m_viewCard->resize(m_viewCard->sizeHint());
        m_viewCard->move(width() - m_viewCard->width() - 10, 10);
        m_viewCard->raise();
    }
}

void NodeCanvas::applySettingsToModel()
{
    if (!m_model)
        return;
    // 没变不写：setSettings 会发 graphChanged，滚轮/拖缩放时
    // 每一步都发会让监听方（撤销按钮同步等）白跑一遍。
    if (qFuzzyCompare(m_model->settings().zoom, m_zoom)
        && m_model->settings().pan == m_pan)
        return;
    GraphSettings settings = m_model->settings();
    settings.zoom = m_zoom;
    settings.pan = m_pan;
    // setSettings 会发 graphChanged，画布监听里只刷新不回写，不成环。
    m_model->setSettings(settings);
}

QVector<geometry::PortPlacement> NodeCanvas::portLayoutOf(
    const NodeInstance &node) const
{
    QVector<geometry::PortSide> chosen;
    QVector<geometry::PortPlacement> layout = geometry::layoutPorts(
        *m_model, node, m_portSides.value(node.id), &chosen);
    if (!chosen.isEmpty())
        m_portSides.insert(node.id, chosen);
    return layout;
}

geometry::PortPlacement NodeCanvas::portPlacementOf(
    const NodeInstance &node, const QString &portId, bool input) const
{
    const NodeTypeDef *type = node.type();
    if (!type)
        return {geometry::nodeRect(node).center(),
                input ? geometry::PortSide::Left
                      : geometry::PortSide::Right};
    const QVector<geometry::PortPlacement> layout = portLayoutOf(node);
    const QVector<PortDef> &ports = input ? type->inputs : type->outputs;
    const int offset = input ? 0 : type->inputs.size();
    for (int i = 0; i < ports.size(); ++i)
        if (ports.at(i).id == portId && offset + i < layout.size())
            return layout.at(offset + i);
    return {geometry::nodeRect(node).center(),
            input ? geometry::PortSide::Left : geometry::PortSide::Right};
}

QPointF NodeCanvas::portScenePos(const NodeInstance &node,
                                 const QString &portId, bool input) const
{
    // 连线/拖线端点在端口外侧中点（三角底边 / 方块外边），
    // 直线不穿过端口本体；边框锚点只用于绘制贴边形状。
    return geometry::portOuterPoint(
        portPlacementOf(node, portId, input), input);
}

bool NodeCanvas::wireCompatible(const QString &nodeId,
                                const QString &portId, bool input) const
{
    if (!m_model || (m_drag != DragMode::DragWire
                     && m_drag != DragMode::Rewire))
        return false;
    const NodeInstance *target = m_model->node(nodeId);
    if (!target || !target->type())
        return false;
    const PortDef *targetPort = input
        ? target->type()->inputPort(portId)
        : target->type()->outputPort(portId);
    if (!targetPort)
        return false;
    auto compatibleWith = [this, target, targetPort, input](
                              const QString &fixedNodeId,
                              const QString &fixedPortId,
                              bool fixedInput) {
        // 目标必须和固定端反方向、不同节点，类型兼容。
        if (input == fixedInput || target->id == fixedNodeId)
            return false;
        const NodeInstance *fixed = m_model->node(fixedNodeId);
        if (!fixed || !fixed->type())
            return false;
        const PortDef *fixedPort = fixedInput
            ? fixed->type()->inputPort(fixedPortId)
            : fixed->type()->outputPort(fixedPortId);
        if (!fixedPort)
            return false;
        return fixedInput
            ? portsCompatible(targetPort->type, fixedPort->type)
            : portsCompatible(fixedPort->type, targetPort->type);
    };
    if (m_drag == DragMode::DragWire)
        return compatibleWith(m_wireFrom.nodeId, m_wireFrom.portId,
                              m_wireFrom.input);
    const Connection *conn = m_model->connection(m_rewireConnectionId);
    if (!conn)
        return false;
    if (m_rewireByMidpoint)
        return compatibleWith(conn->fromNode, conn->fromPort, false)
            || compatibleWith(conn->toNode, conn->toPort, true);
    // 端点改接：固定端是没被拖的那头，目标与被拖端同方向。
    return m_rewireFromEnd
        ? compatibleWith(conn->toNode, conn->toPort, true)
        : compatibleWith(conn->fromNode, conn->fromPort, false);
}

QString NodeCanvas::portTipText(const PortHit &hit) const
{
    if (!m_model || !hit.valid())
        return {};
    const NodeInstance *node = m_model->node(hit.nodeId);
    if (!node || !node->type())
        return {};
    const PortDef *port = hit.input
        ? node->type()->inputPort(hit.portId)
        : node->type()->outputPort(hit.portId);
    if (!port)
        return {};
    return QStringLiteral("%1「%2」口（%3%4）\n%5")
        .arg(hit.input ? QStringLiteral("输入") : QStringLiteral("输出"),
             port->name, portTypeName(port->type),
             port->optional ? QStringLiteral("，可选常收起")
                            : QString(),
             port->tooltip);
}


QRect NodeCanvas::portTipAnchor(const PortHit &hit) const
{
    if (!m_model || !hit.valid())
        return {};
    const NodeInstance *node = m_model->node(hit.nodeId);
    if (!node)
        return {};
    const QPointF centre =
        sceneToWidget(portScenePos(*node, hit.portId, hit.input));
    // 30×30 = 端口命中直径（15 屏幕像素半径），鼠标在
    // 命中区内怎么挪都还在锚内，提示不被收掉。
    return QRect(qRound(centre.x()) - 15, qRound(centre.y()) - 15,
                 30, 30);
}

} // namespace mattebox::nodes
