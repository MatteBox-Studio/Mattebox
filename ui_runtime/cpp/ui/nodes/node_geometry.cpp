// 节点画布几何实现（见 node_geometry.h，v4 定稿）。
#include "node_geometry.h"

#include <QtMath>
#include <algorithm>

namespace mattebox::nodes::geometry {

QSizeF nodeSize(const NodeTypeDef &type)
{
    Q_UNUSED(type) // 宽高统一，不看端口数（见头文件）
    return {kNodeWidth, kNodeHeight};
}

QRectF nodeRect(const NodeInstance &node)
{
    const NodeTypeDef *type = node.type();
    const QSizeF size = type ? nodeSize(*type)
                             : QSizeF(kNodeWidth, kNodeHeight);
    return {node.position, size};
}

QRectF titleRect(const NodeInstance &node)
{
    return nodeRect(node);
}

PortSide choosePortSide(const QPointF &delta, PortSide fallback,
                        PortSide previous, bool hasPrevious)
{
    if (qFuzzyIsNull(delta.x()) && qFuzzyIsNull(delta.y()))
        return hasPrevious ? previous : fallback;
    const qreal ax = qAbs(delta.x());
    const qreal ay = qAbs(delta.y());
    bool horizontal; // 对方主要在左右（true）还是上下（false）
    if (hasPrevious) {
        const bool wasHorizontal = previous == PortSide::Left
            || previous == PortSide::Right;
        // 滞回：换轴要对方方向明显占优（1.25 倍 + 24），
        // 拖过临界线时端口不来回跳边。
        horizontal = wasHorizontal ? !(ay > ax * 1.25 + 24)
                                   : (ax > ay * 1.25 + 24);
    } else {
        horizontal = ax >= ay;
    }
    if (horizontal)
        return delta.x() >= 0 ? PortSide::Right : PortSide::Left;
    return delta.y() >= 0 ? PortSide::Bottom : PortSide::Top;
}

namespace {
// 一个端口连到的对方节点中心平均偏移；没连线回 false。
bool connectedDelta(const GraphModel &model, const NodeInstance &node,
                    const QString &portId, bool input, QPointF *delta)
{
    const QPointF centre = nodeRect(node).center();
    QPointF sum;
    int count = 0;
    for (const Connection &conn : model.connections()) {
        const QString otherId = input
            ? (conn.toNode == node.id && conn.toPort == portId
                   ? conn.fromNode
                   : QString())
            : (conn.fromNode == node.id && conn.fromPort == portId
                   ? conn.toNode
                   : QString());
        if (otherId.isEmpty() || otherId == node.id)
            continue;
        if (const NodeInstance *other = model.node(otherId)) {
            sum += nodeRect(*other).center() - centre;
            ++count;
        }
    }
    if (count == 0)
        return false;
    *delta = sum / count;
    return true;
}
} // namespace

QVector<PortPlacement> layoutPorts(const GraphModel &model,
                                   const NodeInstance &node,
                                   const QVector<PortSide> &previousSides,
                                   QVector<PortSide> *chosenSides)
{
    QVector<PortPlacement> result;
    const NodeTypeDef *type = node.type();
    if (!type)
        return result;
    const int total = type->inputs.size() + type->outputs.size();
    QVector<PortSide> sides;
    sides.reserve(total);
    for (int i = 0; i < total; ++i) {
        const bool input = i < type->inputs.size();
        const PortDef &port = input
            ? type->inputs.at(i)
            : type->outputs.at(i - type->inputs.size());
        const PortSide fallback = input ? PortSide::Left : PortSide::Right;
        QPointF delta;
        PortSide side = fallback;
        if (connectedDelta(model, node, port.id, input, &delta)) {
            const bool hasPrevious = i < previousSides.size();
            side = choosePortSide(
                delta, fallback,
                hasPrevious ? previousSides.at(i) : fallback, hasPrevious);
        }
        sides.append(side);
    }
    if (chosenSides)
        *chosenSides = sides;
    const QRectF rect = nodeRect(node);
    result.resize(total);
    for (PortSide side :
         {PortSide::Left, PortSide::Top, PortSide::Right, PortSide::Bottom}) {
        QVector<int> members;
        for (int i = 0; i < total; ++i)
            if (sides.at(i) == side)
                members.append(i);
        // 沿边居中排开：目标间距竖边 18 / 横边 36，端口多
        // 到排不下时才压缩到边长减两端留边（竖边各留 8、
        // 横边各留 20，避开角上的状态/查看器圆点）。统一高
        // 64 下一侧 4 口间距 16 = 等边三角底边长，底边相接
        // 不重叠；2–3 口不被拉到角上，居中成组。
        const bool vertical = side == PortSide::Left
            || side == PortSide::Right;
        const qreal edgeLength = vertical ? rect.height() : rect.width();
        const int count = members.size();
        const qreal span = count <= 1
            ? 0
            : qMin(edgeLength - (vertical ? 16 : 40),
                   qreal(count - 1) * (vertical ? 18 : 36));
        const qreal start = (edgeLength - span) / 2;
        for (int k = 0; k < count; ++k) {
            const qreal along = count <= 1
                ? edgeLength / 2
                : start + span * qreal(k) / qreal(count - 1);
            QPointF pos;
            switch (side) {
            case PortSide::Left:
                pos = {rect.left(), rect.top() + along};
                break;
            case PortSide::Right:
                pos = {rect.right(), rect.top() + along};
                break;
            case PortSide::Top:
                pos = {rect.left() + along, rect.top()};
                break;
            case PortSide::Bottom:
                pos = {rect.left() + along, rect.bottom()};
                break;
            }
            result[members.at(k)] = {pos, side};
        }
    }
    return result;
}

PortPlacement portPlacement(const GraphModel &model,
                            const NodeInstance &node,
                            const QString &portId, bool input,
                            const QVector<PortSide> &previousSides,
                            QVector<PortSide> *chosenSides)
{
    const NodeTypeDef *type = node.type();
    if (!type)
        return {nodeRect(node).center(),
                input ? PortSide::Left : PortSide::Right};
    const QVector<PortPlacement> layout =
        layoutPorts(model, node, previousSides, chosenSides);
    const QVector<PortDef> &ports = input ? type->inputs : type->outputs;
    const int offset = input ? 0 : type->inputs.size();
    for (int i = 0; i < ports.size(); ++i)
        if (ports.at(i).id == portId && offset + i < layout.size())
            return layout.at(offset + i);
    return {nodeRect(node).center(),
            input ? PortSide::Left : PortSide::Right};
}

QPointF portOutwardNormal(PortSide side)
{
    switch (side) {
    case PortSide::Left: return {-1, 0};
    case PortSide::Right: return {1, 0};
    case PortSide::Top: return {0, -1};
    case PortSide::Bottom: return {0, 1};
    }
    return {-1, 0};
}

QPointF portOuterPoint(const PortPlacement &placement, bool input)
{
    const qreal depth = input ? kInputTriangleHeight : kOutputSquareSide;
    return placement.pos + portOutwardNormal(placement.side) * depth;
}

QPointF portHitPoint(const PortPlacement &placement, bool input)
{
    const qreal depth = input ? kInputTriangleHeight / 3
                              : kOutputSquareSide / 2;
    return placement.pos + portOutwardNormal(placement.side) * depth;
}

PortVisual portVisual(const PortDef &port, bool input)
{
    QColor color(0xf0, 0x8c, 0x2e); // 素材/前景橙
    bool hollow = false;
    if (port.role == QStringLiteral("effectMask")) {
        color = QColor(0x2f, 0x81, 0xf7); // 效果蒙版蓝（空心）
        hollow = true;
    } else if (port.role == QStringLiteral("reference")) {
        color = QColor(0x9e, 0x6b, 0xd8); // 预览/参考紫
    } else if (port.role == QStringLiteral("strength")) {
        color = QColor(0xd8, 0xa0, 0x21); // 强度图黄
    } else if (port.type == PortType::Alpha) {
        color = QColor(0x3f, 0xb9, 0x50); // Alpha/正确答案绿
    } else if (port.type == PortType::Mask) {
        color = QColor(0x2f, 0x81, 0xf7); // 蒙版蓝
    }
    return {input ? PortShape::Triangle : PortShape::Square,
            color, hollow};
}

QColor nodeCategoryColor(const NodeTypeDef &type)
{
    const QString &id = type.id;
    if (id == QStringLiteral("loader"))
        return QColor(0x2e, 0xa0, 0x5b); // 导入绿
    if (id == QStringLiteral("select"))
        return QColor(0x3a, 0x7c, 0xc5); // 粗选蓝
    if (id == QStringLiteral("export"))
        return QColor(0xc0, 0x45, 0x45); // 导出红
    if (id == QStringLiteral("merge"))
        return QColor(0x1e, 0x9a, 0xa8); // 合成青
    if (type.category == QStringLiteral("抠像"))
        return QColor(0x7a, 0x4e, 0xb8); // 抠像/精修/训练/推理紫
    return type.color;
}

QPainterPath connectionPath(const QPointF &from, const QPointF &to,
                            const QVector<QPointF> &waypoints, bool straight)
{
    Q_UNUSED(straight) // v4 定稿：连线一律单段直线
    QPainterPath path(from);
    for (const QPointF &point : waypoints)
        path.lineTo(point);
    path.lineTo(to);
    return path;
}

QVector<QPointF> samplePath(const QPainterPath &path, int samples)
{
    QVector<QPointF> points;
    points.reserve(samples + 1);
    for (int i = 0; i <= samples; ++i)
        points.append(path.pointAtPercent(qreal(i) / samples));
    return points;
}

qreal distanceToPath(const QPainterPath &path, const QPointF &point,
                     QPointF *nearest, qreal *percent)
{
    const QVector<QPointF> points = samplePath(path);
    qreal best = 1e18;
    QPointF bestPoint = points.first();
    int bestIndex = 0;
    for (int i = 1; i < points.size(); ++i) {
        const QPointF a = points.at(i - 1);
        const QPointF b = points.at(i);
        const QPointF ab = b - a;
        const qreal length2 = QPointF::dotProduct(ab, ab);
        qreal t = length2 > 0
            ? QPointF::dotProduct(point - a, ab) / length2
            : 0;
        t = qBound<qreal>(0, t, 1);
        const QPointF candidate = a + ab * t;
        const qreal distance = QLineF(point, candidate).length();
        if (distance < best) {
            best = distance;
            bestPoint = candidate;
            bestIndex = i;
        }
    }
    if (nearest)
        *nearest = bestPoint;
    if (percent)
        *percent = qreal(bestIndex) / (points.size() - 1);
    return best;
}

QPointF pathMidpoint(const QPainterPath &path)
{
    return path.pointAtPercent(0.5);
}

QRectF frameRect(const GraphModel &model, const FrameBox &frame)
{
    QRectF bounds;
    for (const QString &nodeId : frame.nodeIds) {
        if (const NodeInstance *node = model.node(nodeId))
            bounds = bounds.isNull() ? nodeRect(*node)
                                     : bounds.united(nodeRect(*node));
    }
    if (bounds.isNull())
        return {};
    return bounds.adjusted(-kFramePadding, -kFramePadding, kFramePadding,
                           kFramePadding);
}

QRectF frameTitleRect(const GraphModel &model, const FrameBox &frame)
{
    const QRectF rect = frameRect(model, frame);
    if (rect.isNull())
        return {};
    // 标题悬浮在框顶边正中：宽按字号估，画布绘制时按实际文字居中。
    const qreal width = qMax<qreal>(90, frame.name.size() * frame.fontSize);
    return {rect.center().x() - width / 2, rect.top() - frame.fontSize - 10,
            width, qreal(frame.fontSize + 12)};
}

} // namespace mattebox::nodes::geometry
