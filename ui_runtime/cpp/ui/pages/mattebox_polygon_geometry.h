#pragma once

// Polygon 蒙版的坐标换算、包围框和命中测试。
//
// 从 mattebox_compare_canvas.h 拆出来的纯几何责任：不持有状态、不碰
// 绘制和事件，只吃「原图像素坐标 + 显示矩形」回答“画在哪、点中了谁”。
// 画布（CompareViewer::Canvas）负责手势和绘制，这里保证“点下去的位置”
// 和“画出来的顶点”用同一套取整规则，避免小画布放大时点不中。

#include <QLineF>
#include <QPoint>
#include <QPolygon>
#include <QRect>
#include <QSet>
#include <QSize>
#include <algorithm>

namespace PageShared::PolygonGeometry {

// 原图像素 → 画布像素（四舍五入）。
inline QPoint toPixel(const QPoint &pt, const QSize &image, const QRect &area)
{
    if (image.isEmpty()) {
        return QPoint();
    }
    return area.topLeft()
           + QPoint(qRound(pt.x() * double(area.width()) / qMax(1, image.width())),
                    qRound(pt.y() * double(area.height()) / qMax(1, image.height())));
}

// 选中点（空选集 = 全部点）的外接框，单位是画布像素。
inline QRect bounds(const QPolygon &points, const QSet<int> &selection,
                    const QSize &image, const QRect &area)
{
    if (points.isEmpty() || image.isEmpty()) {
        return {};
    }
    const int firstIndex = selection.isEmpty()
        ? 0 : *std::min_element(selection.cbegin(), selection.cend());
    if (firstIndex < 0 || firstIndex >= points.size()) {
        return {};
    }
    QRect result(toPixel(points[firstIndex], image, area), QSize(1, 1));
    for (int i = 0; i < points.size(); ++i) {
        if (!selection.isEmpty() && !selection.contains(i)) {
            continue;
        }
        if (i == firstIndex) {
            continue;
        }
        result |= QRect(toPixel(points[i], image, area), QSize(1, 1));
    }
    return result;
}

// 离鼠标最近的顶点（9 屏幕像素以内），重叠时取后加的点。
inline int hitPoint(const QPolygon &points, const QPoint &pos,
                    const QSize &image, const QRect &area)
{
    for (int i = points.size() - 1; i >= 0; --i) {
        if (QLineF(toPixel(points[i], image, area), pos).length() <= 9) {
            return i;
        }
    }
    return -1;
}

// 离鼠标最近的边线（7 屏幕像素以内）；没闭合时不测首尾那条隐形边。
inline int hitSegment(const QPolygon &points, bool closed, const QPoint &pos,
                      const QSize &image, const QRect &area)
{
    if (points.size() < 2) {
        return -1;
    }
    const int count = closed ? points.size() : points.size() - 1;
    for (int i = 0; i < count; ++i) {
        const QPoint a = toPixel(points[i], image, area);
        const QPoint b = toPixel(points[(i + 1) % points.size()], image, area);
        const qreal length = QLineF(a, b).length();
        if (length > 0
            && qAbs(QLineF(a, pos).length() + QLineF(pos, b).length() - length) <= 7) {
            return i;
        }
    }
    return -1;
}

}  // namespace PageShared::PolygonGeometry
