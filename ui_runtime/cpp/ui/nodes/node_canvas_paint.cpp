// 节点画布绘制：网格/框/连线/节点/覆盖层（v4 定稿）。
// 整节点低饱和淡色（类别色混深底），名称居中浅色字，端口
// 输入三角输出方块贴边、颜色分类型，平时不显端口名；状态圆点
// 右上角，信息徽标右下；连线单段直线、与端口同色；节点
// 上无进度（进度看软件最下方状态栏）。
#include "node_canvas.h"

#include "node_geometry.h"

#include "../theme/pixel_paint.h"
#include "../theme/mattebox_colors.h"
#include "../theme/theme.h"

#include <QElapsedTimer>
#include <QFileInfo>
#include <QFontMetrics>
#include <QJsonArray>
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
    case NodeState::Dirty: return QColor(0xe8, 0xc0, 0x1e);
    case NodeState::Running: return QColor(0x2f, 0x81, 0xf7);
    case NodeState::Paused: return QColor(0xe8, 0xc0, 0x1e);
    case NodeState::Failed: return Theme::dangerColor();
    case NodeState::Idle: break;
    }
    return Theme::secondaryTextColor();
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
    for (const Connection &conn : m_model->connections()) {
        const NodeInstance *from = m_model->node(conn.fromNode);
        const NodeInstance *to = m_model->node(conn.toNode);
        if (!from || !to || !from->type() || !to->type())
            continue;
        const QPointF start = portScenePos(*from, conn.fromPort, false);
        const QPointF end = portScenePos(*to, conn.toPort, true);
        // 单段直线（v4），颜色跟目标口走（2026-12-20 定：
        // 线色与目标口永远对上，源头靠方块颜色认）。
        const QPainterPath path =
            geometry::connectionPath(start, end, conn.waypoints, true);
        const bool hovered = conn.id == m_hoverConnectionId;
        const bool selected = conn.id == m_selectedConnectionId;
        const bool insertTarget = conn.id == m_insertCandidateConnection
            || conn.id == m_placementConnectionId;
        const PortDef *inPort = to->type()->inputPort(conn.toPort);
        QColor color = inPort ? geometry::portVisual(*inPort, true).color
                              : Theme::accent;
        if (from->passThrough || to->passThrough)
            color.setAlpha(110);
        QPen pen;
        if (insertTarget)
            pen = QPen(QColor(0x1f, 0xaa, 0x59), 3.5 / m_zoom);
        else if (selected)
            pen = QPen(Theme::accent, 3.0 / m_zoom);
        else
            pen = QPen(color, (hovered ? 3.0 : 2.0) / m_zoom);
        pen.setCapStyle(Qt::RoundCap);
        painter.setPen(pen);
        painter.setBrush(Qt::NoBrush);
        painter.drawPath(path);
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

namespace {

// 整节点淡色：类别色降饱和后约 15% 混入深底、边框混 30%
// （2026-12-20 降饱和避让端口色，类别不与端口撞色系）。
// 选中/悬停只亮边框，填充不加深。
QColor blendColor(const QColor &base, const QColor &tint, qreal ratio)
{
    return QColor::fromRgbF(base.redF() + (tint.redF() - base.redF()) * ratio,
                            base.greenF()
                                + (tint.greenF() - base.greenF()) * ratio,
                            base.blueF()
                                + (tint.blueF() - base.blueF()) * ratio);
}
QColor desaturated(QColor color)
{
    float h = 0, s = 0, v = 0, a = 0;
    color.getHsvF(&h, &s, &v, &a);
    return QColor::fromHsvF(h, s * 0.55f, v, a);
}

// 右下信息徽标只放一件事，读不到真实状态不显示、不编：
// 导入帧数 / 训练样本帧数 / 推理模型文件名 / 导出格式。
QString badgeText(const NodeInstance &node)
{
    if (node.typeId == QStringLiteral("loader")) {
        int frames = node.outputs.value(QStringLiteral("frame_count"))
                         .toInt(-1);
        if (frames < 0) {
            const QJsonObject image =
                node.outputs.value(QStringLiteral("image")).toObject();
            frames = image.value(QStringLiteral("frame_count")).toInt(-1);
            if (frames < 0
                && image.value(QStringLiteral("files")).isArray())
                frames = image.value(QStringLiteral("files"))
                             .toArray()
                             .size();
        }
        if (frames > 0)
            return QStringLiteral("%1 帧").arg(frames);
        return {};
    }
    if (node.typeId == QStringLiteral("copycatTrain")) {
        const QJsonValue samples =
            node.params.value(QStringLiteral("sample_frames"));
        const int count = samples.isArray() ? samples.toArray().size() : 0;
        if (count > 0)
            return QStringLiteral("样本 %1 帧").arg(count);
        return {};
    }
    if (node.typeId == QStringLiteral("copycatInference")) {
        const QString file =
            node.params.value(QStringLiteral("model_file")).toString();
        if (!file.isEmpty())
            return QFileInfo(file).fileName();
        return {};
    }
    if (node.typeId == QStringLiteral("export")) {
        const QString format =
            node.params.value(QStringLiteral("format")).toString();
        if (const NodeTypeDef *type = node.type()) {
            if (const ParamDef *def =
                    type->param(QStringLiteral("format"))) {
                for (const auto &option : def->options)
                    if (option.first == format)
                        return option.second;
            }
        }
        return format;
    }
    return {};
}

// 端口绘制（2026-12-20 定稿）：输入等边三角边长 16，
// 整体在节点外、尖抵边框指向内部；输出方块边长 12，整体
// 在节点外侧、内边贴边框，不骑线。颜色按角色 9 色；
// 可选口空心粗描边、必选口实心填满（未连也填，治未连
// 只剩细边分不开）。anchor = 边框锚点（三角尖 / 方块
// 内边中点）。
void drawPortShape(QPainter &painter, const QPointF &anchor,
                   geometry::PortSide side,
                   const geometry::PortVisual &visual, bool connected,
                   bool highlighted)
{
    Q_UNUSED(connected) // 连没连不改长相：可选恒空心、必选恒实心
    const QPointF outward = geometry::portOutwardNormal(side);
    const QPointF tangent(-outward.y(), outward.x());
    QRectF bounds;
    QPolygonF polygon;
    switch (visual.shape) {
    case geometry::PortShape::Square: {
        const qreal half = geometry::kOutputSquareSide / 2;
        const QPointF centre = anchor + outward * half;
        bounds = QRectF(centre - QPointF(half, half),
                        QSizeF(geometry::kOutputSquareSide,
                               geometry::kOutputSquareSide));
        polygon << bounds.topLeft() << bounds.topRight()
                << bounds.bottomRight() << bounds.bottomLeft();
        break;
    }
    case geometry::PortShape::Triangle: {
        const QPointF baseCentre =
            anchor + outward * geometry::kInputTriangleHeight;
        const QPointF halfBase =
            tangent * (geometry::kInputTriangleSide / 2);
        polygon << anchor << baseCentre - halfBase
                << baseCentre + halfBase;
        bounds = polygon.boundingRect();
        break;
    }
    }
    // 空心口描边加粗到 3，未连状态也认得出颜色；白口
    // （实心蒙版）在浅底上先垫一圈深灰同形状描边防看不见。
    const qreal stroke = visual.hollow
        ? geometry::kPortStrokeWidth + 1 : geometry::kPortStrokeWidth;
    if (visual.color.lightnessF() > 0.85) {
        painter.setBrush(Qt::NoBrush);
        painter.setPen(QPen(QColor(0x55, 0x5a, 0x60), stroke + 2));
        painter.drawPolygon(polygon);
    }
    painter.setBrush(visual.hollow && !highlighted
                         ? QColor(Qt::transparent) : visual.color);
    painter.setPen(QPen(visual.color, stroke));
    painter.drawPolygon(polygon);
    if (highlighted)
        PixelPaint::circleSurface(painter, bounds.adjusted(-4, -4, 4, 4),
                                  Qt::transparent, visual.color);
}

// 端口浮名：贴端口外侧小药丸底，选中全显/拖线兼容口用。
void drawPortLabel(QPainter &painter, const QPointF &center,
                   geometry::PortSide side, const QString &text,
                   qreal stagger = 0)
{
    painter.setFont(sceneFont(Theme::auxiliaryFontPixels()));
    const QFontMetrics metrics(painter.font());
    const qreal width = metrics.horizontalAdvance(text) + 12;
    const qreal height = metrics.height() + 4;
    QPointF topLeft;
    switch (side) {
    case geometry::PortSide::Left:
        topLeft = {center.x() - 18 - stagger - width, center.y() - height / 2};
        break;
    case geometry::PortSide::Right:
        topLeft = {center.x() + 18 + stagger, center.y() - height / 2};
        break;
    case geometry::PortSide::Top:
        topLeft = {center.x() - width / 2, center.y() - 18 - stagger - height};
        break;
    case geometry::PortSide::Bottom:
        topLeft = {center.x() - width / 2, center.y() + 18 + stagger};
        break;
    }
    const QRectF pill(topLeft, QSizeF(width, height));
    QColor fill = Theme::surface;
    fill.setAlpha(235);
    PixelPaint::roundedSurface(painter, pill, height / 2, fill,
                               Theme::surfaceOutlineColor());
    painter.setPen(Theme::text);
    painter.drawText(pill, Qt::AlignCenter, text);
}

} // namespace

void NodeCanvas::paintNode(QPainter &painter, const NodeInstance &node) const
{
    const NodeTypeDef *type = node.type();
    if (!type)
        return;
    const QRectF rect = geometry::nodeRect(node);
    const bool selected = m_selection.contains(node.id);
    const bool active = node.id == m_activeNodeId;
    const bool hovered = node.id == m_hoverNodeId;
    const bool draggingWire = m_drag == DragMode::DragWire
        || m_drag == DragMode::Rewire;
    // 缩放分级：<60% 只留标题+状态点+端口标记（徽标不画）；
    // 60% 起定稿外观。端口名与缩放/选中无关（2026-12-19
    // 定）：只在悬停该端口满 1 秒时出，见下面 hoverName。
    const bool showBadge = m_zoom >= 0.6;
    painter.save();
    if (node.passThrough)
        painter.setOpacity(0.55); // 直通变暗（Pass Through，不算）
    // 整节点淡色填充 + 略深边框；选中/悬停边框高亮、填充不加深。
    const QColor category =
        desaturated(geometry::nodeCategoryColor(*type));
    const QColor fill = blendColor(Theme::surface, category, 0.15);
    QColor border = blendColor(Theme::surface, category, 0.30);
    qreal borderWidth = 1.2;
    if (selected) {
        border = Theme::accent;
        borderWidth = active ? 3 : 2.2;
    } else if (node.state == NodeState::Failed) {
        border = Theme::dangerColor();
        borderWidth = 2;
    } else if (hovered) {
        border = Theme::accent;
        borderWidth = 1.6;
    }
    PixelPaint::roundedSurface(painter, rect, 9, fill, border);
    if (borderWidth > 1.2) {
        painter.setPen(QPen(border, borderWidth));
        painter.setBrush(Qt::NoBrush);
        painter.drawRoundedRect(rect, 9, 9);
    }
    // 名称水平+垂直居中，浅色字（不带类别色）。
    painter.setFont(sceneFont(Theme::bodyFontPixels(), true));
    painter.setPen(Theme::text);
    const QFontMetrics titleMetrics(painter.font());
    const QString title = titleMetrics.elidedText(
        node.name, Qt::ElideRight, int(rect.width()) - 56);
    painter.drawText(rect, Qt::AlignCenter, title);
    // 状态圆点右上角：绿已算完/黄需重跑/蓝计算中/红报错/
    // 灰未跑，悬停出文字；节点上无进度条、无百分比。
    // 两圆点直径 5（原 10 的一半，2026-12-19 定）。
    const QPointF statusCenter(rect.right() - 14, rect.top() + 12);
    const QColor status = stateColor(node.state);
    PixelPaint::circleSurface(
        painter, QRectF(statusCenter - QPointF(2.5, 2.5), QSizeF(5, 5)),
        status, status);
    // 查看器小圆点左上角：黑白显示（正在查看=白、未查看=
    // 黑），不用黄色免与需重跑状态混淆；点击切换。
    const QPointF viewerCenter(rect.left() + 14, rect.top() + 12);
    const bool inViewer = node.id == m_viewerNodeId;
    PixelPaint::circleSurface(
        painter, QRectF(viewerCenter - QPointF(2.5, 2.5), QSizeF(5, 5)),
        inViewer ? QColor(255, 255, 255) : QColor(0, 0, 0),
        inViewer ? QColor(0, 0, 0, 180)
                 : QColor(255, 255, 255, 160));
    // 信息徽标右下（压底边小药丸），只放一件事。
    if (showBadge) {
        const QString badge = badgeText(node);
        if (!badge.isEmpty()) {
            painter.setFont(sceneFont(Theme::auxiliaryFontPixels()));
            const QFontMetrics metrics(painter.font());
            const QString text = metrics.elidedText(
                badge, Qt::ElideLeft, int(rect.width()) - 70);
            const qreal width = metrics.horizontalAdvance(text) + 14;
            const qreal height = metrics.height() + 3;
            const QRectF pill(rect.right() - width - 8,
                              rect.bottom() - height / 2, width, height);
            QColor pillFill = Theme::background;
            pillFill.setAlpha(225);
            PixelPaint::roundedSurface(painter, pill, height / 2, pillFill,
                                       Theme::surfaceOutlineColor());
            painter.setPen(Theme::secondaryTextColor());
            painter.drawText(pill, Qt::AlignCenter, text);
        }
    }
    // 端口：四方向排布，输入三角输出方块贴边、颜色分类型；
    // 标记；平时不显名，拖线兼容口只高亮不出名，只有悬停
    // 该端口满 1 秒才浮名（选中/放大都不出）。
    const QVector<geometry::PortPlacement> layout = portLayoutOf(node);
    auto portConnected = [this, &node](const QString &portId, bool input) {
        for (const Connection &conn : m_model->connections())
            if (input ? (conn.toNode == node.id && conn.toPort == portId)
                      : (conn.fromNode == node.id
                         && conn.fromPort == portId))
                return true;
        return false;
    };
    const int total = type->inputs.size() + type->outputs.size();
    for (int i = 0; i < total && i < layout.size(); ++i) {
        const bool input = i < type->inputs.size();
        const PortDef &port = input
            ? type->inputs.at(i)
            : type->outputs.at(i - type->inputs.size());
        const geometry::PortPlacement placement = layout.at(i);
        const bool connected = portConnected(port.id, input);
        const bool snap = m_wireSnap.valid()
            && m_wireSnap.input == input
            && m_wireSnap.nodeId == node.id
            && m_wireSnap.portId == port.id;
        const bool portHovered = m_hoverPort.valid()
            && m_hoverPort.input == input
            && m_hoverPort.nodeId == node.id
            && m_hoverPort.portId == port.id;
        const bool compatible =
            draggingWire && wireCompatible(node.id, port.id, input);
        // 所有端口同一尺寸（可选口不再缩小）；悬停/兼容/
        // 吸附只加高亮圈，端口本体不放大。
        drawPortShape(painter, placement.pos, placement.side,
                      geometry::portVisual(port, input), connected,
                      snap || portHovered || compatible);
        // 拖线时吸附口立刻出名（误接防护）：松手前看清接的是
        // 哪个口；平时仍是悬停满 1 秒才出名。
        const bool hoverName = snap
            || (portHovered && !draggingWire
                && m_drag == DragMode::None && m_hoverPortNameVisible);
        if (hoverName) {
            const QString label = port.optional
                ? port.name + QStringLiteral("（可选常收起）")
                : port.name;
            int sameSideBefore = 0;
            for (int j = 0; j < i; ++j)
                if (layout.at(j).side == placement.side)
                    ++sameSideBefore;
            drawPortLabel(painter, placement.pos, placement.side, label,
                          (sameSideBefore % 2) * 34);
        }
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
    // 拖样本训练节点悬在样本推理节点上：绿框高亮落点，
    // 松手就把训好的 latest 模型填进这个推理节点。
    if (!m_copycatDropTarget.isEmpty()) {
        if (const NodeInstance *node =
                m_model->node(m_copycatDropTarget)) {
            const QRectF rect =
                geometry::nodeRect(*node).adjusted(-5, -5, 5, 5);
            QColor fill(0x2e, 0xa0, 0x43);
            fill.setAlpha(40);
            painter.setBrush(fill);
            painter.setPen(QPen(QColor(0x2e, 0xa0, 0x43),
                                3 / m_zoom));
            painter.drawRoundedRect(rect, 12, 12);
        }
    }
    // 拖线临时线：单段直线虚线，未吸附时源端口色，
    // 吸附到目标口后改目标口色（与正式连线规则一致）。
    if ((m_drag == DragMode::DragWire || m_drag == DragMode::Rewire)
        && m_mouseInside) {
        QPointF start;
        QColor wireColor(0x2f, 0x81, 0xf7);
        auto notePortColor = [&wireColor](const NodeInstance *node,
                                          const QString &portId,
                                          bool input) {
            if (!node || !node->type())
                return;
            const PortDef *port = input
                ? node->type()->inputPort(portId)
                : node->type()->outputPort(portId);
            if (port)
                wireColor = geometry::portVisual(*port, input).color;
        };
        if (m_drag == DragMode::DragWire) {
            if (const NodeInstance *node = m_model->node(m_wireFrom.nodeId)) {
                start = portScenePos(*node, m_wireFrom.portId,
                                     m_wireFrom.input);
                notePortColor(node, m_wireFrom.portId, m_wireFrom.input);
            }
        } else if (const Connection *conn =
                       m_model->connection(m_rewireConnectionId)) {
            // 改接：固定端是没被拖的那头。
            const QString fixedNode =
                m_rewireFromEnd ? conn->toNode : conn->fromNode;
            const QString fixedPort =
                m_rewireFromEnd ? conn->toPort : conn->fromPort;
            if (const NodeInstance *node = m_model->node(fixedNode)) {
                start = portScenePos(*node, fixedPort, m_rewireFromEnd);
                notePortColor(node, fixedPort, m_rewireFromEnd);
            }
        }
        QPointF end = m_mouseScene;
        if (m_wireSnap.valid()) {
            if (const NodeInstance *node = m_model->node(m_wireSnap.nodeId)) {
                end = portScenePos(*node, m_wireSnap.portId,
                                   m_wireSnap.input);
                // 线色跟目标口：吸附口是输入时取它的颜色；
                // 反向拖（从输入口拖向输出口）目标是输出，
                // 正式连线取输入端颜色，即拖线源头那个输入口，
                // 保持源色即可。
                if (m_wireSnap.input)
                    notePortColor(node, m_wireSnap.portId, true);
            }
        }
        const QPainterPath path =
            geometry::connectionPath(start, end, {}, true);
        QPen pen(wireColor, 2 / m_zoom, Qt::DashLine);
        pen.setCapStyle(Qt::RoundCap);
        painter.setPen(pen);
        painter.setBrush(Qt::NoBrush);
        painter.drawPath(path);
    }
    // 跟手放置幽灵节点。
    if (!m_placementType.isEmpty() && m_mouseInside) {
        if (const NodeTypeDef *type = findNodeType(m_placementType)) {
            const QSizeF size = geometry::nodeSize(*type);
            const QRectF ghost(
                m_mouseScene - QPointF(size.width() / 2, size.height() / 2),
                size);
            painter.save();
            painter.setOpacity(0.8);
            const QColor category =
                desaturated(geometry::nodeCategoryColor(*type));
            PixelPaint::roundedSurface(
                painter, ghost, 9,
                blendColor(Theme::surface, category, 0.15), Theme::accent);
            painter.setFont(sceneFont(Theme::bodyFontPixels(), true));
            painter.setPen(Theme::text);
            painter.drawText(ghost, Qt::AlignCenter, type->name);
            painter.setFont(sceneFont(Theme::auxiliaryFontPixels()));
            painter.setPen(Theme::secondaryTextColor());
            painter.drawText(
                QRectF(ghost.left(), ghost.bottom() + 4, ghost.width(), 20),
                Qt::AlignTop | Qt::AlignHCenter,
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
                                        "Ctrl+Space 搜索添加节点"));
    }
}

} // namespace mattebox::nodes
