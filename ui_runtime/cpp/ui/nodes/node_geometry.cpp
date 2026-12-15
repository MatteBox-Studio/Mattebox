// 节点画布几何实现（见 node_geometry.h）。
#include "node_geometry.h"

#include <QtMath>
#include <algorithm>

namespace mattebox::nodes::geometry {

QSizeF nodeSize(const NodeTypeDef &type)
{
    const int rows = qMax(type.inputs.size(), type.outputs.size());
    return {kNodeWidth,
            kTitleHeight + rows * kPortRowHeight + kFooterHeight};
}

QRectF nodeRect(const NodeInstance &node)
{
    const NodeTypeDef *type = node.type();
    const QSizeF size = type ? nodeSize(*type) : QSizeF(kNodeWidth, 84);
    return {node.position, size};
}

QRectF titleRect(const NodeInstance &node)
{
    const QRectF rect = nodeRect(node);
    return {rect.topLeft(), QSizeF(rect.width(), kTitleHeight)};
}

namespace {
qreal portRowY(const NodeInstance &node, int index)
{
    return node.position.y() + kTitleHeight + index * kPortRowHeight
        + kPortRowHeight / 2;
}
} // namespace

QPointF inputPortPos(const NodeInstance &node, int index)
{
    return {node.position.x(), portRowY(node, index)};
}

QPointF outputPortPos(const NodeInstance &node, int index)
{
    return {node.position.x() + kNodeWidth, portRowY(node, index)};
}

QPointF portPos(const NodeInstance &node, const QString &portId, bool input)
{
    const NodeTypeDef *type = node.type();
    if (!type)
        return node.position;
    const QVector<PortDef> &ports = input ? type->inputs : type->outputs;
    for (int i = 0; i < ports.size(); ++i)
        if (ports.at(i).id == portId)
            return input ? inputPortPos(node, i) : outputPortPos(node, i);
    return node.position;
}

QPainterPath connectionPath(const QPointF &from, const QPointF &to,
                            const QVector<QPointF> &waypoints, bool straight)
{
    QVector<QPointF> points;
    points.append(from);
    points += waypoints;
    points.append(to);
    QPainterPath path(points.first());
    for (int i = 1; i < points.size(); ++i) {
        const QPointF start = points.at(i - 1);
        const QPointF end = points.at(i);
        if (straight) {
            path.lineTo(end);
        } else {
            // 控制点水平偏移 max(48, |dx|/2)：线从端口水平进出，
            // 折点段也一样，Router 走线不打折角。
            const qreal offset = qMax<qreal>(48, qAbs(end.x() - start.x()) / 2);
            path.cubicTo(start + QPointF(offset, 0),
                         end - QPointF(offset, 0), end);
        }
    }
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
