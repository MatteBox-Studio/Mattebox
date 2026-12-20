#pragma once

// Roto 画笔在查看器画布上的交互与绘制（CRTP 混入，状态归 CompareViewer 管）。
// 只管笔触轨迹与笔刷圈显示，不改工程参数：松手后发 CompareViewer::rotoStrokeFinished，
// 由 NodeWorkspace 把笔触写进节点参数并请求当前帧预览。

#include "mattebox_compare_viewer.h"
#include "../theme/mattebox_colors.h"
#include "../theme/pixel_paint.h"

#include <QColor>
#include <QEvent>
#include <QJsonArray>
#include <QJsonObject>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QPen>
#include <QPointF>
#include <QPolygon>
#include <QPolygonF>
#include <utility>

namespace PageShared {

template <typename CanvasT>
class RotoBrushMixin {
public:
    bool rotoActive = false;
    bool rotoStrokesVisible = true;  // H / 工具栏开关：藏笔触查轮廓
    bool rotoPreviewReady = false;   // 已出预览/结果：笔触自动变淡细线
    int rotoFrame = -1;
    QJsonArray rotoStrokes;
    QString rotoSelectedId;
    QPoint rotoCursor;
    bool rotoCursorValid = false;
    bool rotoPainting = false;
    QString rotoKind;
    int rotoRadius = 24;
    QPolygon rotoLivePoints;
    bool rotoAdjusting = false;
    int rotoAdjustStartY = 0;
    int rotoAdjustStartRadius = 24;

    static bool isRotoTool(int mode)
    {
        return mode == CompareViewer::ToolRotoFg
            || mode == CompareViewer::ToolRotoBg
            || mode == CompareViewer::ToolRotoRefine;
    }

    bool rotoWantsBracket(CanvasT *c, QEvent *event)
    {
        if (!rotoActive || !isRotoTool(c->toolMode)
            || event->type() != QEvent::ShortcutOverride)
            return false;
        auto *key = static_cast<QKeyEvent *>(event);
        return key && (key->key() == Qt::Key_BracketLeft
                       || key->key() == Qt::Key_BracketRight);
    }

    bool rotoPress(CanvasT *c, QMouseEvent *event)
    {
        if (!rotoActive || !isRotoTool(c->toolMode))
            return false;
        if (event->button() == Qt::MiddleButton)
            return false;
        const QPoint pos = event->pos();
        rotoCursor = pos;
        rotoCursorValid = true;
        c->setFocus(Qt::MouseFocusReason);
        if (event->button() != Qt::LeftButton) {
            c->update();
            return true;
        }
        if (event->modifiers() & Qt::ControlModifier) {
            rotoAdjusting = true;
            rotoAdjustStartY = pos.y();
            rotoAdjustStartRadius = c->brushRadius;
            c->update();
            return true;
        }
        const QRect area = c->displayedRect();
        if (area.isEmpty() || !area.contains(pos)) {
            c->update();
            return true;
        }
        QString kind = QStringLiteral("fg");
        if (c->toolMode == CompareViewer::ToolRotoRefine)
            // 精修工具 Alt = 擦精修区域（对标 AE），不删整笔。
            kind = (event->modifiers() & Qt::AltModifier)
                ? QStringLiteral("refine_erase")
                : QStringLiteral("refine");
        else if (c->toolMode == CompareViewer::ToolRotoBg)
            kind = (event->modifiers() & Qt::AltModifier)
                ? QStringLiteral("fg") : QStringLiteral("bg");
        else
            kind = (event->modifiers() & Qt::AltModifier)
                ? QStringLiteral("bg") : QStringLiteral("fg");
        rotoPainting = true;
        rotoKind = kind;
        rotoRadius = qBound(1, c->brushRadius, 500);
        rotoLivePoints = QPolygon() << c->toImageCoords(pos, area);
        c->update();
        return true;
    }

    bool rotoMove(CanvasT *c, QMouseEvent *event)
    {
        if (!rotoActive) {
            // 画笔中途被停用（任务开始/切节点）：取消残留状态，
            // 否则切回来后普通移动鼠标会继续给旧笔触加点。
            if (rotoPainting || rotoAdjusting) {
                rotoPainting = false;
                rotoAdjusting = false;
                rotoLivePoints.clear();
                c->update();
            }
            return false;
        }
        if ((rotoPainting || rotoAdjusting)
            && !(event->buttons() & Qt::LeftButton)) {
            // 松手事件丢失：没有左键按下就不能继续画/调半径。
            rotoPainting = false;
            rotoAdjusting = false;
            rotoLivePoints.clear();
            c->update();
            return false;
        }
        const QPoint pos = event->pos();
        if (rotoAdjusting) {
            const int dy = pos.y() - rotoAdjustStartY;
            const int radius = qBound(1, rotoAdjustStartRadius - dy / 2, 200);
            if (radius != c->brushRadius) {
                c->brushRadius = radius;
                if (c->m_owner)
                    emit c->m_owner->rotoBrushRadiusChanged(radius);
            }
            rotoCursor = pos;
            rotoCursorValid = true;
            c->update();
            return true;
        }
        if (rotoPainting) {
            const QRect area = c->displayedRect();
            if (!area.isEmpty()) {
                const QPoint img = c->toImageCoords(pos, area);
                if (rotoLivePoints.isEmpty() || rotoLivePoints.last() != img)
                    rotoLivePoints << img;
            }
            rotoCursor = pos;
            rotoCursorValid = true;
            c->update();
            return true;
        }
        if (isRotoTool(c->toolMode)) {
            rotoCursor = pos;
            rotoCursorValid = true;
            c->update();
        }
        return false;
    }

    bool rotoRelease(CanvasT *c, QMouseEvent *event)
    {
        if (!rotoActive) {
            if (rotoPainting || rotoAdjusting) {
                rotoPainting = false;
                rotoAdjusting = false;
                rotoLivePoints.clear();
                c->update();
                return true;
            }
            return false;
        }
        const QPoint pos = event->pos();
        if (rotoAdjusting && event->button() == Qt::LeftButton) {
            rotoAdjusting = false;
            c->update();
            return true;
        }
        if (rotoPainting && event->button() == Qt::LeftButton) {
            rotoPainting = false;
            const QRect area = c->displayedRect();
            if (!area.isEmpty() && area.adjusted(-4, -4, 4, 4).contains(pos)) {
                const QPoint img = c->toImageCoords(pos, area);
                if (rotoLivePoints.isEmpty() || rotoLivePoints.last() != img)
                    rotoLivePoints << img;
            }
            QJsonArray points;
            for (const QPoint &pt : std::as_const(rotoLivePoints))
                points.append(QJsonArray{pt.x(), pt.y()});
            const QString kind = rotoKind;
            const int radius = rotoRadius;
            const int frame = rotoFrame;
            rotoLivePoints.clear();
            c->update();
            if (!points.isEmpty() && c->m_owner)
                emit c->m_owner->rotoStrokeFinished(frame, kind, radius, points);
            return true;
        }
        return false;
    }

    bool rotoKey(CanvasT *c, QKeyEvent *event)
    {
        if (!rotoActive)
            return false;
        if (event->key() == Qt::Key_BracketLeft
            || event->key() == Qt::Key_BracketRight) {
            if (!isRotoTool(c->toolMode))
                return false;
            const int step = (event->modifiers() & Qt::ShiftModifier) ? 5 : 1;
            const int direction =
                event->key() == Qt::Key_BracketLeft ? -step : step;
            const int radius = qBound(1, c->brushRadius + direction, 200);
            if (radius != c->brushRadius) {
                c->brushRadius = radius;
                if (c->m_owner)
                    emit c->m_owner->rotoBrushRadiusChanged(radius);
            }
            c->update();
            return true;
        }
        if (event->key() == Qt::Key_Escape && rotoPainting) {
            rotoPainting = false;
            rotoLivePoints.clear();
            c->update();
            return true;
        }
        if (event->key() == Qt::Key_Escape && rotoAdjusting) {
            rotoAdjusting = false;
            if (c->brushRadius != rotoAdjustStartRadius) {
                c->brushRadius = rotoAdjustStartRadius;
                if (c->m_owner)
                    emit c->m_owner->rotoBrushRadiusChanged(c->brushRadius);
            }
            c->update();
            return true;
        }
        return false;
    }

    static QPoint rotoAreaPoint(const QPoint &img, const QRect &area,
                                const QSize &size)
    {
        return QPoint(
            area.x() + qRound(img.x() * double(area.width())
                              / qMax(1, size.width())),
            area.y() + qRound(img.y() * double(area.height())
                              / qMax(1, size.height())));
    }

    static QColor rotoKindColor(const QString &kind, int alpha)
    {
        QColor color = kind == QStringLiteral("bg")
                || kind == QStringLiteral("refine_erase")
            ? Theme::backgroundPoint()
            : kind == QStringLiteral("refine") ? Theme::trackingPending()
                                               : Theme::foregroundPoint();
        color.setAlpha(qBound(0, alpha, 255));
        return color;
    }

    void drawRotoStroke(QPainter &painter, const QRect &area,
                        const QSize &size, const QJsonArray &points,
                        const QColor &color, int radius, bool selected,
                        bool faded = false) const
    {
        if (points.isEmpty())
            return;
        QPolygonF poly;
        for (const QJsonValue &value : points) {
            const QJsonArray pair = value.toArray();
            if (pair.size() != 2)
                continue;
            poly << QPointF(rotoAreaPoint(
                QPoint(qRound(pair.at(0).toDouble()),
                       qRound(pair.at(1).toDouble())), area, size));
        }
        if (poly.isEmpty())
            return;
        const double scale = double(area.width()) / qMax(1, size.width());
        // 变淡模式只留细中心线：检查轮廓时不遮脸，位置仍可辨。
        const double width = faded
            ? qMax(2.0, radius * scale * 0.35)
            : qMax(2.0, radius * 2.0 * scale);
        painter.save();
        painter.setRenderHint(QPainter::Antialiasing, true);
        painter.setBrush(Qt::NoBrush);
        if (poly.size() == 1) {
            const QPointF center = poly.first();
            if (selected) {
                const qreal r = width / 2.0 + 2.0;
                PixelPaint::circleSurface(
                    painter, QRectF(center.x() - r, center.y() - r, r * 2, r * 2),
                    Theme::overlayInk(200), Theme::overlayInk(200));
            }
            const qreal radius = width / 2.0;
            PixelPaint::circleSurface(
                painter, QRectF(center.x() - radius, center.y() - radius,
                                radius * 2, radius * 2),
                color, color);
            painter.restore();
            return;
        }
        if (selected) {
            painter.setPen(QPen(Theme::overlayInk(200), width + 4.0,
                                Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
            painter.drawPolyline(poly);
        }
        painter.setPen(QPen(color, width, Qt::SolidLine, Qt::RoundCap,
                            Qt::RoundJoin));
        painter.drawPolyline(poly);
        painter.restore();
    }

    void drawRoto(CanvasT *c, QPainter &painter, const QRect &area)
    {
        if (!rotoActive || area.isEmpty())
            return;
        const QSize size = c->effectiveImageSize();
        if (size.isEmpty())
            return;
        if (rotoStrokesVisible) {
            for (const QJsonValue &value : rotoStrokes) {
                const QJsonObject stroke = value.toObject();
                if (stroke.value(QStringLiteral("frame")).toInt(-999999)
                    != rotoFrame)
                    continue;
                const QString kind =
                    stroke.value(QStringLiteral("kind")).toString();
                const bool selected = !rotoSelectedId.isEmpty()
                    && stroke.value(QStringLiteral("id")).toString()
                           == rotoSelectedId;
                const bool faded = rotoPreviewReady && !selected;
                drawRotoStroke(
                    painter, area, size,
                    stroke.value(QStringLiteral("points")).toArray(),
                    rotoKindColor(kind, selected ? 235 : faded ? 80 : 165),
                    stroke.value(QStringLiteral("radius")).toInt(24),
                    selected, faded);
            }
        }
        if (rotoPainting && !rotoLivePoints.isEmpty()) {
            QJsonArray pts;
            for (const QPoint &pt : std::as_const(rotoLivePoints))
                pts.append(QJsonArray{pt.x(), pt.y()});
            drawRotoStroke(painter, area, size, pts,
                           rotoKindColor(rotoKind, 220), rotoRadius, true);
        }
        if (isRotoTool(c->toolMode) && rotoCursorValid
            && area.adjusted(-4, -4, 4, 4).contains(rotoCursor)) {
            const double scale = double(area.width()) / qMax(1, size.width());
            const double r = qMax(1.0, c->brushRadius * scale);
            QString kind = QStringLiteral("fg");
            if (c->toolMode == CompareViewer::ToolRotoRefine)
                kind = QStringLiteral("refine");
            else if (c->toolMode == CompareViewer::ToolRotoBg)
                kind = QStringLiteral("bg");
            const QColor ring = rotoKindColor(kind, 235);
            painter.save();
            painter.setRenderHint(QPainter::Antialiasing, true);
            PixelPaint::artworkRing(painter, QPointF(rotoCursor), r + 1.5,
                                    3.0, Theme::overlayShade(160));
            PixelPaint::artworkRing(painter, QPointF(rotoCursor), r, 1.5, ring);
            painter.restore();
        }
    }
};

} // namespace PageShared
