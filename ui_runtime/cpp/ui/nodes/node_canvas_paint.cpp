// 节点画布绘制：网格/框/连线/节点/覆盖层。
// 颜色走 Theme 角色（明暗主题都行）；节点标题条用注册表类型色，
// 端口用 Fusion 色（橙主输入/绿前景/蓝效果蒙版/紫参考），状态色
// 语义固定：未算灰/运行中进度条/算完绿/脏橙/失败红/禁用变暗、
// 选中蓝、active 黄（Fusion 式）。
#include "node_canvas.h"

#include "node_geometry.h"

#include "../theme/pixel_paint.h"
#include "../theme/mattebox_colors.h"
#include "../theme/theme.h"

#include <QFontMetrics>
#include <QPainter>
#include <QPaintEvent>

namespace mattebox::nodes {
namespace {

QFont sceneFont(int pixelSize, bool bold = false)
{
    return Theme::font(pixelSize, bold ? QFont::Bold : QFont::Normal);
}

QColor stateColor(NodeState state)
{
    switch (state) {
    case NodeState::Done: return QColor(0x1f, 0xaa, 0x59);
    case NodeState::Dirty: return QColor(0xe8, 0x86, 0x1e);
    case NodeState::Running: return Theme::accent;
    case NodeState::Paused: return QColor(0xb0, 0x8a, 0x1e);
    case NodeState::Failed: return Theme::dangerColor();
    case NodeState::Idle: break;
    }
    return Theme::secondaryTextColor();
}

QString stateText(const NodeInstance &node)
{
    if (node.passThrough)
        return QStringLiteral("直通中 · 不算");
    switch (node.state) {
    case NodeState::Done: return QStringLiteral("已算完");
    case NodeState::Dirty: return QStringLiteral("需重跑");
    case NodeState::Running:
        return QStringLiteral("运行中 %1%").arg(qRound(node.progress));
    case NodeState::Paused:
        return QStringLiteral("已暂停 %1%").arg(qRound(node.progress));
    case NodeState::Failed:
        return node.lastError.isEmpty() ? QStringLiteral("失败")
                                        : QStringLiteral("失败：")
                                              + node.lastError;
    case NodeState::Idle: break;
    }
    return QStringLiteral("未算");
}

} // namespace

QRectF NodeCanvas::hoverPanelRect(const NodeInstance &node) const
{
    // 悬浮小面板外框收紧（CC 2026-12-12）：88×30，按钮间距 28，
    // 图标大小不动；paint 和 hitTest 的中心/步距要和这里一致。
    const QRectF rect = geometry::nodeRect(node);
    const qreal width = 3 * 28 + 4;
    return {rect.right() - width, rect.top() - 34, width, 30};
}

void NodeCanvas::paintEvent(QPaintEvent *)
{
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.fillRect(rect(), Theme::background);
    if (!m_model)
        return;
    painter.translate(m_pan);
    painter.scale(m_zoom, m_zoom);
    paintGrid(painter);
    paintFrames(painter);
    paintConnections(painter);
    paintNodes(painter);
    paintOverlays(painter);
}

void NodeCanvas::paintGrid(QPainter &painter) const
{
    const QRectF visible = QRectF(widgetToScene(QPointF(0, 0)),
                                  widgetToScene(QPointF(width(), height())))
                               .normalized();
    qreal step = qMax(8, m_model->settings().gridStep);
    if (m_zoom < 0.5)
        step *= 2; // 缩放<0.5 步长翻倍（照 WiKey）
    // 可见范围极大（平移到远处/步长被改小）时步长翻倍到
    // 线数可控，免得一帧画上万条网格线卡死。
    while (visible.width() / step > 400 || visible.height() / step > 400)
        step *= 2;
    QColor minor = Theme::border;
    minor.setAlpha(Theme::dark ? 110 : 200);
    QColor major = Theme::border;
    major.setAlpha(Theme::dark ? 150 : 255);
    const qreal startX = qFloor(visible.left() / step) * step;
    const qreal startY = qFloor(visible.top() / step) * step;
    for (qreal x = startX; x <= visible.right(); x += step) {
        const bool isMajor = qRound(x / step) % 5 == 0;
        QPen pen(isMajor ? major : minor, 1);
        pen.setCosmetic(true);
        painter.setPen(pen);
        painter.drawLine(QPointF(x, visible.top()),
                         QPointF(x, visible.bottom()));
    }
    for (qreal y = startY; y <= visible.bottom(); y += step) {
        const bool isMajor = qRound(y / step) % 5 == 0;
        QPen pen(isMajor ? major : minor, 1);
        pen.setCosmetic(true);
        painter.setPen(pen);
        painter.drawLine(QPointF(visible.left(), y),
                         QPointF(visible.right(), y));
    }
}

void NodeCanvas::paintFrames(QPainter &painter) const
{
    for (const FrameBox &frame : m_model->frames()) {
        const QRectF rect = geometry::frameRect(*m_model, frame);
        if (rect.isNull())
            continue;
        const bool selected = frame.id == m_selectedFrameId;
        const bool dropTarget = frame.id == m_dropFrameCandidate;
        QColor fill = frame.color;
        fill.setAlpha(qBound(10, qRound(34 * frame.brightness), 90));
        if (dropTarget)
            fill.setAlpha(80);
        QColor border = frame.color;
        // 甩动接近成功时框边变亮（提示快甩出去了）。
        if (m_drag == DragMode::DragNodes && !m_shakeTrail.isEmpty()
            && frame.nodeIds.size() > 0
            && m_selection.size() == 1
            && frame.nodeIds.contains(m_selection.first()))
            border = border.lighter(160);
        painter.setBrush(fill);
        painter.setPen(QPen(border, selected || dropTarget ? 2.5 : 1.5));
        painter.drawRoundedRect(rect, 14, 14);
        // 标题悬浮正中。
        painter.setFont(sceneFont(qBound(10, frame.fontSize, 36), true));
        painter.setPen(Theme::dark ? border.lighter(150) : border.darker(120));
        const QRectF title = geometry::frameTitleRect(*m_model, frame);
        painter.drawText(title, Qt::AlignCenter, frame.name);
        if (dropTarget) {
            painter.setFont(sceneFont(Theme::auxiliaryFontPixels(), true));
            painter.setPen(border.darker(110));
            painter.drawText(rect.adjusted(0, 6, 0, 0),
                             Qt::AlignTop | Qt::AlignHCenter,
                             QStringLiteral("松手放入框"));
        }
    }
}

void NodeCanvas::paintConnections(QPainter &painter) const
{
    const bool straight = m_model->settings().straightLines;
    for (const Connection &conn : m_model->connections()) {
        const NodeInstance *from = m_model->node(conn.fromNode);
        const NodeInstance *to = m_model->node(conn.toNode);
        if (!from || !to || !from->type() || !to->type())
            continue;
        const QPointF start =
            geometry::portPos(*from, conn.fromPort, false);
        const QPointF end = geometry::portPos(*to, conn.toPort, true);
        const QPainterPath path =
            geometry::connectionPath(start, end, conn.waypoints, straight);
        const bool hovered = conn.id == m_hoverConnectionId;
        const bool selected = conn.id == m_selectedConnectionId;
        const bool insertTarget = conn.id == m_insertCandidateConnection
            || conn.id == m_placementConnectionId;
        const PortDef *outPort = from->type()->outputPort(conn.fromPort);
        const PortDef *inPort = to->type()->inputPort(conn.toPort);
        QColor fromColor = outPort ? outPort->color() : Theme::accent;
        QColor toColor = inPort ? inPort->color() : Theme::accent;
        if (from->passThrough || to->passThrough) {
            fromColor.setAlpha(110);
            toColor.setAlpha(110);
        }
        QPen pen;
        if (insertTarget) {
            pen = QPen(QColor(0x1f, 0xaa, 0x59), 3.5 / m_zoom);
        } else if (selected) {
            pen = QPen(Theme::accent, 3.0 / m_zoom);
        } else {
            pen = QPen(Theme::connectionBrush(start, end, fromColor, toColor),
                       (hovered ? 3.0 : 2.0) / m_zoom);
        }
        pen.setCapStyle(Qt::RoundCap);
        painter.setPen(pen);
        painter.setBrush(Qt::NoBrush);
        painter.drawPath(path);
        // 两端加粗端头（12 长、5.5 宽，照 WiKey）。
        const qreal length = qMax<qreal>(1, path.length());
        const qreal headPercent = qMin<qreal>(0.45, 12 / length);
        QPen headPen(insertTarget ? QColor(0x1f, 0xaa, 0x59) : fromColor,
                     5.5 / m_zoom);
        headPen.setCapStyle(Qt::RoundCap);
        painter.setPen(headPen);
        painter.drawLine(start, path.pointAtPercent(headPercent));
        headPen.setColor(insertTarget ? QColor(0x1f, 0xaa, 0x59) : toColor);
        painter.setPen(headPen);
        painter.drawLine(path.pointAtPercent(1 - headPercent), end);
        // 折点（Router）：小圆点，选中放大。
        for (int i = 0; i < conn.waypoints.size(); ++i) {
            const bool wpSelected = m_selectedWaypoint.first == conn.id
                && m_selectedWaypoint.second == i;
            const qreal r = wpSelected ? 7 : 5;
            PixelPaint::circleSurface(
                painter,
                QRectF(conn.waypoints.at(i) - QPointF(r, r),
                       QSizeF(r * 2, r * 2)),
                wpSelected ? Theme::accent : Theme::surface,
                Theme::secondaryTextColor());
        }
        // 悬停/选中中点圆点（拉它断线/改接）。
        if (hovered || selected) {
            const QPointF mid = geometry::pathMidpoint(path);
            PixelPaint::circleSurface(
                painter, QRectF(mid - QPointF(6, 6), QSizeF(12, 12)),
                Theme::surface, Theme::accent);
            PixelPaint::circleSurface(
                painter, QRectF(mid - QPointF(2.5, 2.5), QSizeF(5, 5)),
                Theme::accent, Theme::accent);
        }
    }
}

void NodeCanvas::paintNodes(QPainter &painter) const
{
    for (const NodeInstance &node : m_model->nodes())
        paintNode(painter, node);
}

void NodeCanvas::paintNode(QPainter &painter, const NodeInstance &node) const
{
    const NodeTypeDef *type = node.type();
    if (!type)
        return;
    const QRectF rect = geometry::nodeRect(node);
    const bool selected = m_selection.contains(node.id);
    const bool active = node.id == m_activeNodeId;
    const bool hovered = node.id == m_hoverNodeId;
    painter.save();
    if (node.passThrough)
        painter.setOpacity(0.55); // 直通变暗（Pass Through，不算）
    // active 黄外圈（Fusion），选中蓝边。
    if (active) {
        painter.setPen(QPen(QColor(0xf2, 0xc0, 0x14), 3));
        painter.setBrush(Qt::NoBrush);
        painter.drawRoundedRect(rect.adjusted(-4, -4, 4, 4), 13, 13);
    }
    QColor border = Theme::border;
    qreal borderWidth = 1.2;
    if (selected) {
        border = Theme::accent;
        borderWidth = 2.5;
    } else if (node.state == NodeState::Failed) {
        border = Theme::dangerColor();
        borderWidth = 2;
    } else if (hovered) {
        border = Theme::accent;
        borderWidth = 1.6;
    }
    PixelPaint::roundedSurface(painter, rect, 10, Theme::surface, border);
    if (borderWidth > 1.2) {
        painter.setPen(QPen(border, borderWidth));
        painter.setBrush(Qt::NoBrush);
        painter.drawRoundedRect(rect, 10, 10);
    }
    // 标题条：类型色，顶部圆角、底部直角（裁剪实现）。
    painter.save();
    QPainterPath clip;
    clip.addRoundedRect(rect, 10, 10);
    painter.setClipPath(clip);
    QColor titleColor = type->color;
    if (Theme::dark)
        titleColor = titleColor.darker(115);
    painter.fillRect(QRectF(rect.topLeft(),
                            QSizeF(rect.width(), geometry::kTitleHeight)),
                     titleColor);
    painter.restore();
    painter.setFont(sceneFont(Theme::bodyFontPixels(), true));
    painter.setPen(Qt::white);
    const QFontMetrics titleMetrics(painter.font());
    const QString title = titleMetrics.elidedText(
        node.name, Qt::ElideRight, int(rect.width()) - 52);
    painter.drawText(
        QRectF(rect.left() + 12, rect.top(), rect.width() - 52,
               geometry::kTitleHeight),
        Qt::AlignVCenter | Qt::AlignLeft, title);
    // 查看器小圆点（标题右）：点亮=正显示在查看器。
    const QPointF dotCenter(rect.right() - 18,
                            rect.top() + geometry::kTitleHeight / 2);
    const bool inViewer = node.id == m_viewerNodeId;
    PixelPaint::circleSurface(
        painter, QRectF(dotCenter - QPointF(6, 6), QSizeF(12, 12)),
        inViewer ? QColor(0xff, 0xd6, 0x0a) : QColor(255, 255, 255, 60),
        QColor(255, 255, 255, 200));
    // 端口行：左入右出，名字标签在节点内侧。
    painter.setFont(sceneFont(Theme::auxiliaryFontPixels()));
    auto portConnected = [this, &node](const QString &portId, bool input) {
        for (const Connection &conn : m_model->connections())
            if (input ? (conn.toNode == node.id && conn.toPort == portId)
                      : (conn.fromNode == node.id
                         && conn.fromPort == portId))
                return true;
        return false;
    };
    for (int i = 0; i < type->inputs.size(); ++i) {
        const PortDef &port = type->inputs.at(i);
        const QPointF center = geometry::inputPortPos(node, i);
        const bool connected = portConnected(port.id, true);
        const bool snap = m_wireSnap.valid() && m_wireSnap.input
            && m_wireSnap.nodeId == node.id && m_wireSnap.portId == port.id;
        // 悬停放大：鼠标在端口命中区内就放大一圈，给“抓得住”的反馈。
        const bool hovered = m_hoverPort.valid() && m_hoverPort.input
            && m_hoverPort.nodeId == node.id
            && m_hoverPort.portId == port.id;
        const qreal r = snap ? 10
                             : hovered ? geometry::kPortRadius + 3
                                       : geometry::kPortRadius;
        const QRectF portRect(center - QPointF(r, r), QSizeF(r * 2, r * 2));
        // 圆口单线、方口多线（multi）。
        if (port.multi) {
            painter.setBrush(connected ? port.color() : Theme::surface);
            painter.setPen(QPen(port.color(), snap ? 3 : 2));
            painter.drawRect(portRect);
        } else {
            PixelPaint::circleSurface(
                painter, portRect,
                connected ? port.color() : Theme::surface, port.color());
            if (snap) {
                painter.setPen(QPen(port.color(), 2));
                painter.setBrush(Qt::NoBrush);
                painter.drawRoundedRect(portRect.adjusted(-3, -3, 3, 3),
                                        r + 3, r + 3);
            }
        }
        painter.setPen(port.optional ? Theme::secondaryTextColor()
                                     : Theme::text);
        const QString label = port.optional
            ? port.name + QStringLiteral("（可选）")
            : port.name;
        painter.drawText(
            QRectF(rect.left() + 14, center.y() - 11, rect.width() / 2, 22),
            Qt::AlignVCenter | Qt::AlignLeft, label);
    }
    for (int i = 0; i < type->outputs.size(); ++i) {
        const PortDef &port = type->outputs.at(i);
        const QPointF center = geometry::outputPortPos(node, i);
        const bool connected = portConnected(port.id, false);
        const bool snap = m_wireSnap.valid() && !m_wireSnap.input
            && m_wireSnap.nodeId == node.id && m_wireSnap.portId == port.id;
        const bool hovered = m_hoverPort.valid() && !m_hoverPort.input
            && m_hoverPort.nodeId == node.id
            && m_hoverPort.portId == port.id;
        const qreal r = snap ? 10
                             : hovered ? geometry::kPortRadius + 3
                                       : geometry::kPortRadius;
        const QRectF portRect(center - QPointF(r, r), QSizeF(r * 2, r * 2));
        painter.setBrush(connected ? port.color() : Theme::surface);
        painter.setPen(QPen(port.color(), snap ? 3 : 2));
        painter.drawRect(portRect); // 输出方口（可多线）
        painter.setPen(Theme::text);
        painter.drawText(
            QRectF(rect.center().x(), center.y() - 11, rect.width() / 2 - 14,
                   22),
            Qt::AlignVCenter | Qt::AlignRight, port.name);
    }
    // 底部状态条：状态点+文字，右边类型名；运行中进度条。
    const qreal footerY = rect.bottom() - geometry::kFooterHeight;
    painter.setPen(QPen(Theme::divider, 1));
    painter.drawLine(QPointF(rect.left() + 10, footerY),
                     QPointF(rect.right() - 10, footerY));
    const QColor color = stateColor(node.state);
    PixelPaint::circleSurface(
        painter, QRectF(rect.left() + 11, footerY + 9, 8, 8), color, color);
    painter.setFont(sceneFont(Theme::auxiliaryFontPixels()));
    painter.setPen(node.state == NodeState::Failed ? Theme::dangerColor()
                                                   : Theme::text);
    const QFontMetrics footerMetrics(painter.font());
    // 类型名按实际宽度占位（CorridorKey 抠像比 80px 宽，写死
    // 80 会把左边裁掉）；状态文字用剩下的宽度，太长省略号。
    const int typeWidth = qMin(
        footerMetrics.horizontalAdvance(type->name),
        qMax(40, int(rect.width()) - 62));
    const int stateWidth = qMax(
        30, int(rect.width()) - 25 - typeWidth - 12);
    painter.drawText(
        QRectF(rect.left() + 25, footerY, stateWidth,
               geometry::kFooterHeight - 4),
        Qt::AlignVCenter | Qt::AlignLeft,
        footerMetrics.elidedText(stateText(node), Qt::ElideRight,
                                 stateWidth));
    painter.setPen(Theme::secondaryTextColor());
    // 长类型名（CorridorKey 抠像）缩一号字塞进页脚，不省略号。
    QFont typeFont = painter.font();
    QFontMetrics typeMetrics(typeFont);
    int labelSize = Theme::auxiliaryFontPixels();
    while (labelSize > 9
           && typeMetrics.horizontalAdvance(type->name) > typeWidth) {
        typeFont = sceneFont(--labelSize);
        typeMetrics = QFontMetrics(typeFont);
    }
    painter.setFont(typeFont);
    painter.drawText(
        QRectF(rect.right() - 12 - typeWidth, footerY, typeWidth,
               geometry::kFooterHeight - 4),
        Qt::AlignVCenter | Qt::AlignRight,
        typeMetrics.elidedText(type->name, Qt::ElideRight, typeWidth));
    if (node.state == NodeState::Running
        || node.state == NodeState::Paused) {
        const QRectF track(rect.left() + 10, rect.bottom() - 7,
                           rect.width() - 20, 4);
        painter.setPen(Qt::NoPen);
        painter.setBrush(Theme::divider);
        painter.drawRoundedRect(track, 2, 2);
        QRectF filled = track;
        filled.setWidth(track.width() * qBound(0.0, node.progress, 100.0)
                        / 100.0);
        painter.setBrush(color);
        painter.drawRoundedRect(filled, 2, 2);
    }
    painter.restore();
    // 悬浮小面板：开始/暂停/取消（悬停或选中时出现在节点上方）。
    if ((hovered || selected) && m_drag == DragMode::None
        && m_placementType.isEmpty()) {
        const QRectF panel = hoverPanelRect(node);
        QColor fill = Theme::surface;
        fill.setAlpha(240);
        PixelPaint::roundedSurface(painter, panel, 15, fill,
                                   Theme::surfaceOutlineColor());
        const bool canStart = node.state != NodeState::Running
            && !node.passThrough;
        const bool canPause = node.state == NodeState::Running;
        const bool canCancel = node.state == NodeState::Running
            || node.state == NodeState::Paused;
        const bool enabled[3] = {canStart, canPause, canCancel};
        for (int i = 0; i < 3; ++i) {
            const QPointF center(panel.left() + 16 + i * 28,
                                 panel.center().y());
            QColor glyph = enabled[i] ? Theme::text
                                      : Theme::secondaryTextColor();
            if (i == 0 && enabled[i])
                glyph = QColor(0x1f, 0xaa, 0x59);
            if (i == 2 && enabled[i])
                glyph = Theme::dangerColor();
            painter.setPen(QPen(glyph, 2.2, Qt::SolidLine, Qt::RoundCap,
                                Qt::RoundJoin));
            painter.setBrush(glyph);
            if (i == 0) { // 开始：三角
                QPolygonF triangle;
                triangle << center + QPointF(-5, -7)
                         << center + QPointF(-5, 7)
                         << center + QPointF(8, 0);
                painter.drawPolygon(triangle);
            } else if (i == 1) { // 暂停：双竖条
                painter.setPen(Qt::NoPen);
                painter.drawRect(QRectF(center.x() - 6, center.y() - 7, 4, 14));
                painter.drawRect(QRectF(center.x() + 2, center.y() - 7, 4, 14));
            } else { // 取消：叉
                painter.drawLine(center + QPointF(-6, -6),
                                 center + QPointF(6, 6));
                painter.drawLine(center + QPointF(6, -6),
                                 center + QPointF(-6, 6));
            }
        }
    }
}

void NodeCanvas::paintOverlays(QPainter &painter) const
{
    const QRectF visible = QRectF(widgetToScene(QPointF(0, 0)),
                                  widgetToScene(QPointF(width(), height())))
                               .normalized();
    // 对齐参考线。
    QPen guidePen(QColor(0xd6, 0x33, 0x84), 1, Qt::DashLine);
    guidePen.setCosmetic(true);
    painter.setPen(guidePen);
    for (qreal x : m_guideX)
        painter.drawLine(QPointF(x, visible.top()),
                         QPointF(x, visible.bottom()));
    for (qreal y : m_guideY)
        painter.drawLine(QPointF(visible.left(), y),
                         QPointF(visible.right(), y));
    // 框选。
    if (m_drag == DragMode::RubberBand) {
        QColor fill = Theme::accent;
        fill.setAlpha(36);
        painter.setBrush(fill);
        painter.setPen(QPen(Theme::accent, 1 / m_zoom));
        painter.drawRect(m_rubberBandScene.normalized());
    }
    // 拖线临时线：蓝虚线到鼠标/吸附端口。
    if ((m_drag == DragMode::DragWire || m_drag == DragMode::Rewire)
        && m_mouseInside) {
        QPointF start;
        bool startIsInput = false;
        if (m_drag == DragMode::DragWire) {
            if (const NodeInstance *node = m_model->node(m_wireFrom.nodeId)) {
                start = geometry::portPos(*node, m_wireFrom.portId,
                                          m_wireFrom.input);
                startIsInput = m_wireFrom.input;
            }
        } else if (const Connection *conn =
                       m_model->connection(m_rewireConnectionId)) {
            // 改接：固定端是没被拖的那头。
            const QString fixedNode =
                m_rewireFromEnd ? conn->toNode : conn->fromNode;
            const QString fixedPort =
                m_rewireFromEnd ? conn->toPort : conn->fromPort;
            if (const NodeInstance *node = m_model->node(fixedNode)) {
                start = geometry::portPos(*node, fixedPort, m_rewireFromEnd);
                startIsInput = m_rewireFromEnd;
            }
        }
        QPointF end = m_mouseScene;
        if (m_wireSnap.valid()) {
            if (const NodeInstance *node = m_model->node(m_wireSnap.nodeId))
                end = geometry::portPos(*node, m_wireSnap.portId,
                                        m_wireSnap.input);
        }
        const QPainterPath path = startIsInput
            ? geometry::connectionPath(end, start, {},
                                       m_model->settings().straightLines)
            : geometry::connectionPath(start, end, {},
                                       m_model->settings().straightLines);
        QPen pen(QColor(0x2f, 0x81, 0xf7), 2 / m_zoom, Qt::DashLine);
        pen.setCapStyle(Qt::RoundCap);
        painter.setPen(pen);
        painter.setBrush(Qt::NoBrush);
        painter.drawPath(path);
    }
    // 跟手放置幽灵节点。
    if (!m_placementType.isEmpty() && m_mouseInside) {
        if (const NodeTypeDef *type = findNodeType(m_placementType)) {
            const QSizeF size = geometry::nodeSize(*type);
            const QRectF ghost(m_mouseScene - QPointF(size.width() / 2,
                                                      geometry::kTitleHeight / 2),
                               size);
            painter.save();
            painter.setOpacity(0.75);
            PixelPaint::roundedSurface(painter, ghost, 10, Theme::surface,
                                       Theme::accent);
            painter.save();
            QPainterPath clip;
            clip.addRoundedRect(ghost, 10, 10);
            painter.setClipPath(clip);
            painter.fillRect(
                QRectF(ghost.topLeft(),
                       QSizeF(ghost.width(), geometry::kTitleHeight)),
                type->color);
            painter.restore();
            painter.setFont(sceneFont(Theme::bodyFontPixels(), true));
            painter.setPen(Qt::white);
            painter.drawText(ghost.adjusted(12, 0, -12, -size.height()
                                                 + geometry::kTitleHeight),
                             Qt::AlignVCenter | Qt::AlignLeft, type->name);
            painter.setFont(sceneFont(Theme::auxiliaryFontPixels()));
            painter.setPen(Theme::secondaryTextColor());
            painter.drawText(
                ghost.adjusted(12, geometry::kTitleHeight, -12, 0),
                Qt::AlignTop | Qt::AlignLeft,
                m_placementConnectionId.isEmpty()
                    ? QStringLiteral("左键落位，右键/Esc 取消")
                    : QStringLiteral("松手插入这条连线"));
            painter.restore();
        }
    }
    // 空画布提示。
    if (m_model->nodes().isEmpty() && m_placementType.isEmpty()) {
        painter.setFont(sceneFont(Theme::bodyFontPixels()));
        painter.setPen(Theme::secondaryTextColor());
        painter.drawText(visible, Qt::AlignCenter,
                         QStringLiteral("空画布：点左上「添加节点」，或右键空白处添加\n"
                                        "Shift+Space 搜索添加节点"));
    }
}

} // namespace mattebox::nodes
