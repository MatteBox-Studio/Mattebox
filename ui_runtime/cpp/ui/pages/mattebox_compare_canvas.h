#pragma once
#include "../controls/surface.h"

// CompareViewer 的画布（从 mattebox_compare_viewer.cpp 拆出来：那个
// 文件超过 1500 行的责任审计上限，而画布本身就是一份完整责任——
// 只画图、收鼠标，状态全归 CompareViewer）。定义只被
// mattebox_compare_viewer.cpp 包含，不对外暴露。
//
// 画布管：A/B 显示、A/B 对比线的平移与旋转、中键平移、缩放后的显示
// 矩形换算、打点/画笔/套索/框选坐标、trimap 与当前帧预览遮罩叠加。

#include "mattebox_compare_viewer.h"
#include "mattebox_roto_brush.h"
#include "mattebox_polygon_geometry.h"

#include "../theme/pixel_paint.h"
#include "../theme/mattebox_colors.h"
#include "../controls/pointer_input.h"
#include "../theme/theme.h"

#include <QDragEnterEvent>
#include <QDropEvent>
#include <QLineF>
#include <QKeyEvent>
#include <QMimeData>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPoint>
#include <QPolygonF>
#include <QSet>
#include <QSize>
#include <QUrl>
#include <QWheelEvent>
#include <algorithm>
#include <cmath>
#include <functional>
#include <utility>

namespace PageShared {

// ---- CompareViewer 的画布（无信号，只画图 + 接鼠标，状态归 viewer 管）
class CompareViewer::Canvas final : public QWidget, public RotoBrushMixin<Canvas> {
    template <typename T> friend class RotoBrushMixin;
public:
    explicit Canvas(CompareViewer *owner) : QWidget(owner), m_owner(owner) {
        setObjectName(QStringLiteral("compareCanvas"));
        setMinimumSize(480, 270);
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
        // 画布也接拖放：视频拖到画面上就能导（不只拖到导入页才行），
        // 事件到这里，不经过外层 viewer。
        setAcceptDrops(true);
    }
    QPixmap source;
    QPixmap result;
    QString resultLabel = QStringLiteral("合成");
    QString emptyText = QStringLiteral("还没有素材：选中导入节点，在右边选素材文件，再点节点上的开始");
    int mode = CompareViewer::WipeCompare;
    // 对比线：过「画布中心 + 法线方向偏移」、方向为 wipeAngle 度的直线。
    // 90 度 = 竖线（默认，和以前一样）；拖中间手柄沿线法线平移，
    // 拖两侧圆手柄绕线中心旋转。偏移用像素而不是比例：转起来以后
    // 按宽度算比例没有意义，画布缩放时也不会把线挤到角上。
    double wipeAngle = 90.0;
    QPointF wipeOffset;
    bool clickable = false;
    bool wipeDragging = false;
    bool wipeFollowPointer = false;  // 擦除模式在画面上拖：线跟鼠标走
    bool rotatingWipe = false;
    double rotateStartWipe = 90.0;
    double rotateStartPointer = 0.0;
    bool middlePanning = false;
    QPoint middlePanStart;
    QPoint wipeDragPress;
    QPointF wipeDragStartOffset;
    // 当前帧预览遮罩：已着色的 ARGB 图，和 source 同尺寸。
    QPixmap maskOverlay;
    bool showLabels = true;   // A/B 角标：齿轮按钮可以隐藏
    static constexpr int zoomLevels[] = {25, 50, 100, 200, 400, 600, 800, 1000};
    int zoomPercent = 0;      // 0 = 适应；否则 25 / 50 / 100 / 200
    QList<PromptPoint> points;  // 与当前帧、当前目标的提示顺序一致。
    QSize imageSize;
    // 竖工具栏切出来的工具模式（viewer 的 m_toolMode 镜像到这里）。
    int toolMode = CompareViewer::ToolSelect;
    // 打点极性（viewer 的 m_pointForeground 镜像到这里）：true =
    // 左键前景点 / 右键背景点，false 反过来。
    bool pointForeground = true;
    bool selectionEditing = false;
    bool movingPoint = false;
    int selected = -1;
    QPoint dragPoint, pressPoint;
    int brushRadius = 24;  // 画笔半径，原图像素
    QPoint panOffset;      // 手形拖出来的平移（只在固定缩放时有效）
    // trimap 遮罩：和原图同尺寸的 ARGB32，透明 = 没画过，
    // 白 = 一定前景，黑 = 一定背景，灰 = 未知带。画笔/橡皮/trimap
    // 工具画进这里；页里按帧存盘（trimap_overlay_%04d.png）。
    QImage trimapOverlay;
    bool painting = false;       // 画笔正在拖
    QPoint lastPaintPoint;       // 上一笔位置（快速拖动插值用）
    bool panning = false;        // 手形正在拖
    QPoint panStart;             // 手形拖动的起点（画布坐标）
    bool lassoDrawing = false;   // 套索正在拖
    QPolygon lassoStroke;        // 套索当前轨迹（原图坐标）
    bool marqueeDrawing = false;  // 框选正在拖
    QPoint marqueeStart;          // 框选起点（原图坐标）
    QPoint marqueeCurrent;        // 框选当前点（原图坐标）
    QPolygon polygonPoints;
    bool polygonClosed = false;
    int selectedPolygonPoint = -1;
    bool draggingPolygonPoint = false;
    bool drawingPolygonStroke = false;
    bool polygonControlsVisible = true;
    bool polygonAllSelected = false;
    QSet<int> polygonSelection;
    bool polygonMarqueeSelecting = false;
    QPoint polygonMarqueeStart;
    QPoint polygonMarqueeCurrent;
    bool polygonShapeBoxVisible = false;
    bool polygonShapeBoxDragging = false;
    QRect polygonShapeBoxStart;
    QPolygon polygonShapeStartPoints;
    int polygonShapeBoxHandle = -1;
    QPoint polygonShapeBoxStartDrag;
    void deleteSelectedPolygonPoint() {
        if (!polygonSelection.isEmpty()) {
            QList<int> indices = polygonSelection.values();
            std::sort(indices.begin(), indices.end(), std::greater<int>());
            for (const int index : indices)
                if (index >= 0 && index < polygonPoints.size())
                    polygonPoints.remove(index);
            polygonSelection.clear();
            polygonAllSelected = false;
            selectedPolygonPoint = -1;
            if (polygonPoints.size() < 3) polygonClosed = false;
            if (m_owner) emit m_owner->polygonShapeChanged(polygonPoints, polygonClosed);
            update();
            return;
        }
        if (selectedPolygonPoint < 0 || selectedPolygonPoint >= polygonPoints.size()) return;
        polygonPoints.remove(selectedPolygonPoint);
        polygonSelection.clear();
        selectedPolygonPoint = -1;
        if (polygonPoints.size() < 3) polygonClosed = false;
        if (m_owner) emit m_owner->polygonShapeChanged(polygonPoints, polygonClosed);
        update();
    }
    // 闭合 = 连接末点到首点。Polygon 蒙版本身始终按闭合轮廓填充，
    // 所以没有“打开已闭合形状”这个状态（那会让画面和蒙版对不上）。
    // 返回值：0 = 点不够，1 = 这次闭合了，2 = 本来就已经闭合。
    int closePolygonShape() {
        if (polygonPoints.size() < 3) return 0;
        if (polygonClosed) return 2;
        polygonClosed = true;
        if (m_owner) emit m_owner->polygonShapeChanged(polygonPoints, true);
        update();
        return 1;
    }
    // 拖点/拖画/形状框/框选进行中：这时查看器刷新不能拿工程里的旧点
    // 覆盖画布，否则拖到一半会被 80ms 刷新打回原形。
    bool polygonGestureActive() const {
        return draggingPolygonPoint || drawingPolygonStroke
               || polygonShapeBoxDragging || polygonMarqueeSelecting;
    }
    void deleteAllPolygonPoints() {
        polygonPoints.clear();
        polygonClosed = false;
        selectedPolygonPoint = -1;
        polygonAllSelected = false;
        polygonSelection.clear();
        if (m_owner) emit m_owner->polygonShapeChanged(polygonPoints, false);
        update();
    }
    int selectAllPolygonPoints() {
        polygonAllSelected = !polygonPoints.isEmpty();
        selectedPolygonPoint = polygonAllSelected ? 0 : -1;
        polygonSelection.clear();
        if (polygonAllSelected)
            for (int i = 0; i < polygonPoints.size(); ++i)
                polygonSelection.insert(i);
        update();
        return polygonAllSelected ? polygonPoints.size() : 0;
    }
    bool togglePolygonControls() {
        polygonControlsVisible = !polygonControlsVisible;
        update();
        return polygonControlsVisible;
    }
    bool togglePolygonShapeBox() {
        polygonShapeBoxVisible = !polygonShapeBoxVisible;
        // 没有选点时开形状框 = 框住全部点，不然框画出来了却拖不动。
        if (polygonShapeBoxVisible && polygonSelection.isEmpty()
            && polygonPoints.size() >= 2)
            selectAllPolygonPoints();
        update();
        return polygonShapeBoxVisible;
    }

    // 当前缩放百分比：固定缩放就返回它；适应时按实际适应比例算
    // （没图时返回 0，缩放按钮显示“适应”）。
    // 注意：按画布上实际画的 source 图算，不是按原图尺寸算——
    // 页里传进来的是已缩放的预览图（如 960x540），按原图算就错了。
    int effectiveZoomPercent() const {
        if (zoomPercent > 0) {
            return zoomPercent;
        }
        if (source.isNull()) {
            return 0;
        }
        const QSize fitted = source.size().scaled(size(), Qt::KeepAspectRatio);
        return qMax(1, qRound(fitted.width() * 100.0 / qMax(1, source.width())));
    }

protected:
    void paintEvent(QPaintEvent *) override {
        QPainter painter(this);
        painter.setRenderHint(QPainter::SmoothPixmapTransform, zoomPercent <= 100);
        // 画布底色跟主题走：深色保持现在的 (20,20,24)，浅色用模板背景色。
        painter.fillRect(rect(), Theme::viewerBackground());
        const QPixmap &a = source;
        const QPixmap &b = result;
        if (a.isNull() && b.isNull()) {
            painter.setPen(Theme::secondaryTextColor());
            painter.drawText(rect().adjusted(24, 0, -24, 0),
                             Qt::AlignCenter | Qt::TextWordWrap,
                             emptyText);
            if (!imageSize.isEmpty())
                drawStrokePreview(painter, polygonCanvasRect());
            return;
        }
        if (mode == CompareViewer::Dual) {
            const int gap = 6;
            Surface::paintGroove(painter, QRect(width()/2-gap/2, 0, gap, height()), Qt::Horizontal);
            const QRect left(0, 0, width() / 2 - gap / 2, height());
            const QRect right(width() / 2 + gap / 2, 0,
                              width() - width() / 2 - gap / 2, height());
            if (!a.isNull()) {
                const QRect area = displayRectIn(left, a);
                // 固定缩放+平移时图会溢出左半格，裁住不盖右格。
                painter.save();
                painter.setClipRect(left);
                painter.drawPixmap(area, a);
                drawTrimapOverlay(painter, area);
                drawMaskOverlay(painter, area);
                drawPoints(painter, area);
                drawStrokePreview(painter, area);
                painter.restore();
                if (showLabels) {
                    drawPill(painter, area, tr("1·A·原片"), true);
                }
            }
            if (!b.isNull()) {
                const QRect area = displayRectIn(right, b);
                painter.save();
                painter.setClipRect(right);
                drawChecker(painter, area);
                painter.drawPixmap(area, b);
                painter.restore();
                if (showLabels) {
                    drawPill(painter, area, tr("2·B·%1").arg(bLabelText()), false);
                }
            } else {
                // B 缺结果：只把右边那格填暗 + 底部小 pill，不盖 A。
                // 浅色主题下用模板 hover 色当空槽底，不再是黑块。
                painter.fillRect(right, Theme::resultBackground());
                if (showLabels) {
                    drawPill(painter, right, tr("还没有结果：先跑一遍"), true, true);
                }
            }
            return;
        }
        // 单窗口：有结果看 B，没结果看 A。
        // A/B对比 / 擦除：左边 A、右边 B，中间一条竖线。
        if (mode == CompareViewer::Single) {
            if (!b.isNull()) {
                const QRect area = displayRect(b);
                drawChecker(painter, area);
                painter.drawPixmap(area, b);
                if (selectionEditing) {
                    drawPoints(painter, area);
                    drawStrokePreview(painter, area);
                } else if (!polygonPoints.isEmpty()) {
                    drawStrokePreview(painter, area);
                }
                // 单窗口不画 B 角标：整幅就是结果，再挂“B：图像”是
                // 对比模式残留的标签（审计实测）。角标只在双窗口/
                // A/B 对比/擦除里标左右两边。
            } else {
                const QRect area = displayRect(a);
                painter.drawPixmap(area, a);
                drawTrimapOverlay(painter, area);
                drawMaskOverlay(painter, area);
                drawPoints(painter, area);
                drawStrokePreview(painter, area);
                if (showLabels) {
                    drawPill(painter, area, tr("A：原片"), true);
                    // “还没有结果”只放底部小 pill，绝不居中盖在画面上。
                    drawPill(painter, area, tr("还没有结果：先跑一遍"), true, true);
                }
            }
            drawRoto(this, painter, displayedRect());
            return;
        }
        if (a.isNull()) {
            // 只有 B 没 A（上游没图、本节点有结果）：整幅看 B，
            // 不能一片空白装没结果。
            const QRect area = displayRect(b);
            drawChecker(painter, area);
            painter.drawPixmap(area, b);
            if (showLabels) {
                drawPill(painter, area, tr("B：%1").arg(bLabelText()), false);
            }
            return;
        }
        const QRect area = displayRect(a);
        painter.drawPixmap(area, a);
        drawTrimapOverlay(painter, area);
        drawMaskOverlay(painter, area);
        drawPoints(painter, area);
        drawStrokePreview(painter, area);
        drawRoto(this, painter, area);
        if (showLabels) {
            drawPill(painter, area, tr("A：原片"), true);
        }
        // A/B 两侧按旋转后的分界线裁：B 侧是一块多边形（竖线时就是
        // 右半幅），横线/斜线也照样对。
        const QPolygonF bPolygon = bRegionPolygon();
        const QRect bBox = bPolygon.isEmpty()
            ? QRect()
            : bPolygon.boundingRect().toAlignedRect().intersected(rect());
        if (!b.isNull()) {
            if (!bPolygon.isEmpty()) {
                QPainterPath clip;
                clip.addPolygon(bPolygon);
                clip.closeSubpath();
                painter.save();
                painter.setClipPath(clip);
                drawChecker(painter, area);
                painter.drawPixmap(area, b);
                painter.restore();
            }
            if (showLabels) {
                drawPill(painter, area, tr("B：%1").arg(bLabelText()), false);
            }
        } else if (!bBox.isEmpty()) {
            // B 缺结果：只把分界线 B 侧那块填暗，文字只居中在那块里，
            // 绝不盖在 A 画面上。
            painter.save();
            QPainterPath path;
            path.addPolygon(bPolygon);
            path.closeSubpath();
            painter.setClipPath(path);
            painter.fillRect(area, Theme::resultBackground());
            painter.restore();
            painter.setPen(Theme::dark ? Theme::text
                                       : Theme::secondaryTextColor());
            painter.setFont(Theme::font(Theme::headingFontPixels()));
            painter.drawText(bBox, Qt::AlignCenter,
                             tr("还没有结果：先跑一遍，这边才能对比"));
        }
        if (selectionEditing) drawPoints(painter, area);
        drawWipeHandles(painter);
    }

    // 对比线 + 手柄：中间带 ↔ 的是「拖线」，两端「⟳」是「旋转」。
    // 线和圆都走 PixelPaint（模板的画笔 owner）：页面不准自己写
    // QPen/drawLine，见 dev/tools/check_paint_contract.py。
    void drawWipeHandles(QPainter &painter) {
        const QPointF c = wipeCenter();
        const QPointF d = wipeDir();
        const double reach = std::hypot(double(width()), double(height()));
        PixelPaint::line(painter, c - d * reach, c + d * reach,
                         Theme::wipeLine(), 2);
        const QRectF handle(c.x() - 22, c.y() - 22, 44, 44);
        PixelPaint::circleSurface(painter, handle, Theme::overlayShade(160), Qt::white);
        painter.save();
        painter.setPen(Qt::white);
        painter.setFont(Theme::font(Theme::viewerOverlayFontPixels()));
        painter.drawText(handle.toRect(), Qt::AlignCenter, QStringLiteral("↔"));
        painter.restore();
        for (const bool positive : {true, false}) {
            const QPointF p = rotateHandle(positive);
            const QRectF rotate(p.x() - 16, p.y() - 16, 32, 32);
            PixelPaint::circleSurface(painter, rotate, Theme::overlayShade(170),
                                      Theme::overlayInk(210));
            painter.save();
            painter.setPen(Qt::white);
            painter.setFont(Theme::font(Theme::headingFontPixels()));
            painter.drawText(rotate.toRect(), Qt::AlignCenter,
                             QStringLiteral("⟳"));
            painter.restore();
        }
    }

    void mousePressEvent(QMouseEvent *event) override {
        // 中键拖动画布平移：不用切手形工具，原片/结果/遮罩/提示点一起走。
        if (event->button() == Qt::MiddleButton) {
            middlePanning = true;
            middlePanStart = event->pos();
            setCursor(Qt::ClosedHandCursor);
            event->accept();
            return;
        }
        if (rotoPress(this, event)) return;
        const bool polygonTool = toolMode >= CompareViewer::ToolPolygonClick;
        if (source.isNull() && result.isNull() && !polygonTool && !rotoActive) {
            return;
        }
        // 对比线优先：点住两端圆手柄 = 旋转，点住线 = 沿线平移；
        // 擦除模式下在画面上按住拖也能推线（线跟鼠标走）。
        // 画笔类工具在竖线附近还是画画，不抢。
        const bool wipeTool = toolMode == CompareViewer::ToolSelect ||
                              toolMode == CompareViewer::ToolHand ||
                              toolMode == CompareViewer::ToolZoom;
        const bool wipeMode = mode == CompareViewer::WipeCompare
            || mode == CompareViewer::WipeErase;
        if (event->button() == Qt::LeftButton && wipeMode && wipeTool) {
            for (const bool positive : {true, false}) {
                if (QLineF(event->pos(), rotateHandle(positive)).length() <= 16) {
                    rotatingWipe = true;
                    rotateStartWipe = wipeAngle;
                    const QPointF c = wipeCenter();
                    rotateStartPointer =
                        std::atan2(event->pos().y() - c.y(),
                                   event->pos().x() - c.x());
                    update();
                    return;
                }
            }
            if (distanceToWipe(event->pos()) <= 12) {
                wipeDragging = true;
                wipeFollowPointer = false;
                wipeDragPress = event->pos();
                wipeDragStartOffset = wipeOffset;
                update();
                return;
            }
            if (mode == CompareViewer::WipeErase) {
                wipeDragging = true;
                wipeFollowPointer = true;
                wipeOffset = QPointF(event->pos()) - canvasCenter();
                clampWipeOffset();
                update();
                return;
            }
        }
        // 放大镜：左键放大一档，右键缩小一档。
        if (toolMode == CompareViewer::ToolZoom) {
            if (event->button() == Qt::LeftButton) {
                zoomStep(1);
            } else if (event->button() == Qt::RightButton) {
                zoomStep(-1);
            }
            return;
        }
        if (event->button() != Qt::LeftButton &&
            !(event->button() == Qt::RightButton &&
              toolMode == CompareViewer::ToolSelect)) {
            // 点选模式：左键前景点、右键背景点；别的工具只认左键。
            return;
        }
        const QRect area = source.isNull() && result.isNull()
            ? polygonCanvasRect() : displayedRect();
        if (area.isEmpty()) {
            return;
        }
        if (toolMode == CompareViewer::ToolPolygonModify &&
            polygonShapeBoxVisible && !polygonSelection.isEmpty() &&
            polygonPoints.size() >= 2) {
            const QRect bounds = polygonBounds(area, polygonSelection);
            const QPoint handles[] = {bounds.topLeft(), bounds.topRight(),
                                      bounds.bottomRight(), bounds.bottomLeft()};
            for (int i = 0; i < 4; ++i) {
                if (QLineF(event->pos(), handles[i]).length() <= 10) {
                    polygonShapeBoxDragging = true;
                    polygonShapeBoxHandle = i;
                    polygonShapeBoxStart = bounds;
                    polygonShapeStartPoints = polygonPoints;
                    return;
                }
            }
            if (bounds.adjusted(-8, -8, 8, 8).contains(event->pos())) {
                selectedPolygonPoint = 0;
                draggingPolygonPoint = true;
                polygonShapeBoxDragging = true;
                polygonShapeBoxHandle = -1;
                polygonShapeBoxStart = bounds;
                polygonShapeStartPoints = polygonPoints;
                polygonShapeBoxStartDrag = toImageCoords(event->pos(), area);
                return;
            }
        }
        // 点在画面外的黑边上不落点/不画：以前坐标钳到图边缘，
        // 在黑边点一下就在边缘多一个点。手形/放大镜不走这里。
        const bool imageTool = toolMode != CompareViewer::ToolHand
            && toolMode != CompareViewer::ToolZoom;
        if (imageTool && !area.contains(event->pos())) {
            return;
        }
        // 单窗口正显示 B 结果时，打点/套索/框选不落（点要打在
        // 原片上；画笔下面已有同样的守卫）。取色笔取的是原片
        // 颜色，保留。
        if (selectionEditing && !clickable && imageTool) return;
        if (!selectionEditing && mode == CompareViewer::Single && !result.isNull()
            && (toolMode == CompareViewer::ToolSelect
                || toolMode == CompareViewer::ToolLasso
                || toolMode == CompareViewer::ToolMarquee)) {
            return;
        }
        const QPoint img = toImageCoords(event->pos(), area);
        // 多边形工具要吃 Delete/退格：点一下画面就把焦点给画布。
        if (toolMode >= CompareViewer::ToolPolygonClick
            && toolMode != CompareViewer::ToolPolygonDone)
            setFocus(Qt::MouseFocusReason);
        switch (toolMode) {
        case CompareViewer::ToolPolygonClick:
            if (polygonClosed) return;
            if (polygonPoints.size() >= 3 &&
                QLineF(pointPixel(polygonPoints.first(), area), event->pos()).length() <= 12) {
                polygonClosed = true;
                emit m_owner->polygonShapeChanged(polygonPoints, true);
            } else {
                polygonSelection.clear();
                polygonAllSelected = false;
                polygonPoints << img;
                emit m_owner->polygonShapeChanged(polygonPoints, false);
            }
            update();
            return;
        case CompareViewer::ToolPolygonDraw:
            if (polygonClosed) return;
            polygonSelection.clear();
            polygonAllSelected = false;
            drawingPolygonStroke = true;
            if (polygonPoints.isEmpty() ||
                QLineF(polygonPoints.last(), img).length() >= 3)
                polygonPoints << img;
            update();
            return;
        case CompareViewer::ToolPolygonEdit: {
            selectedPolygonPoint = hitPolygonPoint(event->pos(), area);
            if (selectedPolygonPoint >= 0) {
                polygonSelection = QSet<int>{selectedPolygonPoint};
                polygonAllSelected = false;
                draggingPolygonPoint = true;
                setFocus(Qt::MouseFocusReason);
                update();
                return;
            }
            const int segment = hitPolygonSegment(event->pos(), area);
            if (segment >= 0 && polygonClosed) {
                polygonPoints.insert(segment + 1, img);
                selectedPolygonPoint = segment + 1;
                polygonSelection = QSet<int>{selectedPolygonPoint};
                emit m_owner->polygonShapeChanged(polygonPoints, true);
                update();
            }
            return;
        }
        case CompareViewer::ToolPolygonSelect:
            selectedPolygonPoint = hitPolygonPoint(event->pos(), area);
            if (selectedPolygonPoint >= 0) {
                if (event->modifiers() & Qt::ControlModifier) {
                    if (polygonSelection.contains(selectedPolygonPoint))
                        polygonSelection.remove(selectedPolygonPoint);
                    else
                        polygonSelection.insert(selectedPolygonPoint);
                } else {
                    polygonSelection = QSet<int>{selectedPolygonPoint};
                }
                selectedPolygonPoint = polygonSelection.isEmpty() ? -1 :
                    *std::min_element(polygonSelection.cbegin(), polygonSelection.cend());
                polygonAllSelected = polygonSelection.size() == polygonPoints.size();
            } else {
                if (!(event->modifiers() & Qt::ControlModifier))
                    polygonSelection.clear();
                polygonMarqueeSelecting = true;
                polygonMarqueeStart = event->pos();
                polygonMarqueeCurrent = event->pos();
                polygonAllSelected = false;
            }
            update();
            return;
        case CompareViewer::ToolPolygonModify:
            selectedPolygonPoint = hitPolygonPoint(event->pos(), area);
            if (selectedPolygonPoint >= 0) {
                if (!polygonSelection.contains(selectedPolygonPoint)) {
                    polygonSelection = QSet<int>{selectedPolygonPoint};
                    polygonAllSelected = false;
                }
                polygonAllSelected = polygonSelection.size() == polygonPoints.size();
                draggingPolygonPoint = true;
                dragPoint = img;
                setFocus(Qt::MouseFocusReason);
            }
            update();
            return;
        case CompareViewer::ToolPolygonDone:
            return;
        case CompareViewer::ToolHand:
            panning = true;
            panStart = event->pos();
            return;
        case CompareViewer::ToolEyedropper: {
            if (m_owner) {
                emit m_owner->eyedropperPicked(sampleColor(img), img);
            }
            return;
        }
        case CompareViewer::ToolBrush:
        case CompareViewer::ToolTrimap:
        case CompareViewer::ToolEraser:
            // 画笔只画在原片上：单窗口有结果时画面是 B，画了也没意义；
            // 擦除模式竖线右边是 B，也不画。
            if ((mode == CompareViewer::Single && !result.isNull()) ||
                ((mode == CompareViewer::WipeCompare
                  || mode == CompareViewer::WipeErase)
                 && onBSide(QPointF(event->pos())))) {
                return;
            }
            ensureOverlay();
            paintAt(img);
            lastPaintPoint = img;
            painting = true;
            update();
            return;
        case CompareViewer::ToolLasso:
            lassoDrawing = true;
            lassoStroke = QPolygon() << img;
            update();
            return;
        case CompareViewer::ToolMarquee:
            marqueeDrawing = true;
            marqueeStart = img;
            marqueeCurrent = img;
            update();
            return;
        case CompareViewer::ToolSelect:
        default:
            break;
        }
        if (!clickable) {
            return;
        }
        if (!selectionEditing && (mode == CompareViewer::WipeCompare
             || mode == CompareViewer::WipeErase)
            && onBSide(QPointF(event->pos()))) {
            return;
        }
        if (m_owner) {
            // 左键按当前选的极性落点，右键按相反的极性（以前左键永远
            // 前景、右键永远背景；现在工具栏里前景点/背景点两个按钮
            // 切极性，左键跟当前选的走，右键还是能打另一个）。
            if (selectionEditing) {
                if (event->button() == Qt::LeftButton) {
                    const int hit = hitPoint(event->pos(), area);
                    if (hit >= 0) {
                        setFocus(Qt::MouseFocusReason);
                        selected = hit;
                        dragPoint = points[hit].pos;
                        pressPoint = event->pos();
                        movingPoint = true;
                        update();
                        emit m_owner->pointSelected(hit, points[hit].foreground);
                        return;
                    }
                }
                m_owner->clearPointSelection();
            }
            const bool foreground = event->button() == Qt::LeftButton
                                        ? pointForeground
                                        : !pointForeground;
            emit m_owner->pointClicked(img, foreground);
        }
    }

    // 画布坐标 → 原图坐标（打点/画笔/套索/框选共用）。
    QPoint toImageCoords(const QPoint &pos, const QRect &area) const {
        const QSize size = effectiveImageSize();
        if (size.isEmpty()) {
            return QPoint();
        }
        const QPoint p = pos - area.topLeft();
        // 取整而不是截断：pointPixel 画点时是四舍五入，这里截断会让
        // “点下去的位置”和“画出来的点”差半到一个原图像素；小画布
        // 放大显示时（1 个原图像素 = 好几个屏幕像素）就会觉得点不中、
        // 点回首点也闭合不了。
        const int x = qBound(0, qRound(double(p.x()) * size.width()
                                       / qMax(1, area.width())),
                             size.width() - 1);
        const int y = qBound(0, qRound(double(p.y()) * size.height()
                                       / qMax(1, area.height())),
                             size.height() - 1);
        return QPoint(x, y);
    }
    // 取色笔：从原片取该点周围 5x5 平均色（单像素噪声大，
    // 吸幕布色平均后更稳，Fusion 拖吸也是区域采样）。
    QColor sampleColor(const QPoint &img) const {
        if (source.isNull()) {
            return QColor();
        }
        const QImage im = source.toImage().convertToFormat(
            QImage::Format_RGB32);
        const int sx = qBound(0, img.x() * im.width() / qMax(1, effectiveImageSize().width()),
                              im.width() - 1);
        const int sy = qBound(0, img.y() * im.height() / qMax(1, effectiveImageSize().height()),
                              im.height() - 1);
        long long sumR = 0, sumG = 0, sumB = 0, count = 0;
        for (int y = qMax(0, sy - 2); y <= qMin(im.height() - 1, sy + 2);
             ++y) {
            const QRgb *line =
                reinterpret_cast<const QRgb *>(im.constScanLine(y));
            for (int x = qMax(0, sx - 2);
                 x <= qMin(im.width() - 1, sx + 2); ++x) {
                sumR += qRed(line[x]);
                sumG += qGreen(line[x]);
                sumB += qBlue(line[x]);
                ++count;
            }
        }
        if (!count)
            return QColor();
        return QColor(int(sumR / count), int(sumG / count),
                      int(sumB / count));
    }
    void ensureOverlay() {
        const QSize size = effectiveImageSize();
        if (trimapOverlay.isNull() || trimapOverlay.size() != size) {
            trimapOverlay = QImage(size, QImage::Format_ARGB32);
            trimapOverlay.fill(Qt::transparent);
        }
    }
    // 画笔往遮罩上画一笔：画笔 = 白（一定前景），trimap = 灰（未知带），
    // 橡皮 = 透明（擦掉笔画，恢复没画过）。
    void paintAt(const QPoint &img) {
        ensureOverlay();
        QPainter painter(&trimapOverlay);
        painter.setRenderHint(QPainter::Antialiasing);
        painter.setCompositionMode(QPainter::CompositionMode_Source);
        QColor color;
        if (toolMode == CompareViewer::ToolBrush) {
            color = Qt::white;
        } else if (toolMode == CompareViewer::ToolTrimap) {
            color = QColor::fromRgb(qRgb(128, 128, 128)); // trimap 未知区数据值
        } else {  // ToolEraser
            color = Qt::transparent;
        }
        painter.setPen(Qt::NoPen);
        painter.setBrush(color);
        const int r = qMax(1, brushRadius);
        PixelPaint::circleSurface(painter, QRectF(img.x()-r, img.y()-r, 2*r, 2*r),
                                  color, Qt::transparent);
    }
    void zoomStep(int direction) {
        const auto &kLevels = zoomLevels;
        int cur = zoomPercent > 0 ? zoomPercent : effectiveZoomPercent();
        int target = direction > 0 ? 1000 : 25;
        if (direction > 0) {
            for (const int level : kLevels) {
                if (level > cur) {
                    target = level;
                    break;
                }
            }
        } else {
            for (int i = int(std::size(kLevels)) - 1; i >= 0; --i) {
                if (kLevels[i] < cur) {
                    target = kLevels[i];
                    break;
                }
            }
        }
        if (m_owner) {
            m_owner->setZoomPercent(target);
        }
    }

    // 滚轮 / Ctrl+滚轮缩放（和节点画布一致）：档位 适应→25→50→
    // 100→200，以鼠标为中心——鼠标底下那个画面点缩放后还停在
    // 鼠标底下，不跳走。缩到 25 以下回适应。
    void wheelEvent(QWheelEvent *event) override {
        if (source.isNull() && result.isNull()) {
            QWidget::wheelEvent(event);
            return;
        }
        const auto steps = PointerInput::verticalWheelSteps(*event);
        if (qFuzzyIsNull(steps)) {
            return; // 横向滚轮不缩放
        }
        const int direction = steps > 0 ? 1 : -1;
        const int current = effectiveZoomPercent();
        if (direction > 0 && current >= 1000 && zoomPercent == 0) {
            event->accept(); // 适应已超过 200%，再放大不能反而缩到 200
            return;
        }
        int target = 0;  // 0 = 适应
        if (direction > 0) {
            target = 1000;
            for (const int level : zoomLevels) {
                if (level > current) {
                    target = level;
                    break;
                }
            }
        } else {
            for (const int level : zoomLevels) {
                if (level < current) {
                    target = level;
                }
            }
        }
        if (target == zoomPercent) {
            event->accept();
            return;
        }
        // 缩放前鼠标在图上的相对位置（0..1），缩放后按它反推平移。
        const QPixmap &pix = !source.isNull() ? source : result;
        const QRect before = displayRect(pix);
        const QPointF pos = event->position();
        QPointF fraction(0.5, 0.5);
        if (!before.isEmpty()) {
            fraction = QPointF((pos.x() - before.left())
                                   / qMax(1, before.width()),
                               (pos.y() - before.top())
                                   / qMax(1, before.height()));
        }
        zoomPercent = target;
        if (target == 0) {
            panOffset = QPoint();
        } else {
            const QSize scaled(pix.width() * target / 100,
                               pix.height() * target / 100);
            const QPoint desiredTopLeft(
                qRound(pos.x() - fraction.x() * scaled.width()),
                qRound(pos.y() - fraction.y() * scaled.height()));
            panOffset = desiredTopLeft
                - QPoint(rect().center().x() - scaled.width() / 2,
                         rect().center().y() - scaled.height() / 2);
            clampPan();
        }
        if (m_owner) {
            m_owner->updateZoomLabel();
        }
        update();
        event->accept();
    }

    bool event(QEvent *event) override {
        // 选中提示点时由画布接收删除键。Esc 仍按全局焦点规则优先退出全屏。
        if (event->type() == QEvent::ShortcutOverride && ((selectionEditing && clickable && selected >= 0) || rotoWantsBracket(this, event))) {
            const auto *key = static_cast<QKeyEvent *>(event);
            if (key->modifiers() == Qt::NoModifier &&
                (key->key() == Qt::Key_Delete || key->key() == Qt::Key_Backspace)) {
                event->accept();
                return true;
            }
            if (rotoWantsBracket(this, event)) { event->accept(); return true; }
        }
        return QWidget::event(event);
    }

    void keyPressEvent(QKeyEvent *event) override {
        if (rotoKey(this, event)) return;
        const bool removeKey = event->key() == Qt::Key_Delete
                               || event->key() == Qt::Key_Backspace;
        const bool polygonEditing = toolMode == CompareViewer::ToolPolygonClick
                                    || toolMode == CompareViewer::ToolPolygonEdit
                                    || toolMode == CompareViewer::ToolPolygonSelect
                                    || toolMode == CompareViewer::ToolPolygonModify;
        if (polygonEditing && removeKey) {
            // 绘制中（还没选中任何点）按退格 = 撤销最后一个点；
            // 选中点后按 Delete/退格 = 删掉选中的点。
            if (toolMode == CompareViewer::ToolPolygonClick && polygonSelection.isEmpty()
                && selectedPolygonPoint < 0) {
                if (!polygonPoints.isEmpty()) {
                    polygonPoints.removeLast();
                    if (polygonPoints.size() < 3) polygonClosed = false;
                    if (m_owner) emit m_owner->polygonShapeChanged(polygonPoints, polygonClosed);
                    update();
                }
                return;
            }
            deleteSelectedPolygonPoint();
            return;
        }
        if (polygonEditing && event->key() == Qt::Key_Escape) {
            polygonSelection.clear();
            polygonAllSelected = false;
            selectedPolygonPoint = -1;
            update();
            return;
        }
        if (selectionEditing && event->matches(QKeySequence::Undo)) {
            emit m_owner->undoPointRequested();
        } else if (selectionEditing && clickable && selected >= 0 &&
                   (event->key() == Qt::Key_Delete || event->key() == Qt::Key_Backspace)) {
            emit m_owner->deletePointRequested();
        } else if (selectionEditing && selected >= 0 && event->key() == Qt::Key_Escape) {
            m_owner->clearPointSelection();
        } else QWidget::keyPressEvent(event);
    }

    void mouseMoveEvent(QMouseEvent *event) override {
        if (rotoMove(this, event)) return;
        if (polygonMarqueeSelecting && (event->buttons() & Qt::LeftButton)) {
            polygonMarqueeCurrent = event->pos();
            update();
            return;
        }
        if (polygonShapeBoxDragging && (event->buttons() & Qt::LeftButton)) {
            const QRect area = displayedRect();
            if (polygonShapeBoxHandle < 0) {
                const QPoint current = toImageCoords(event->pos(), area);
                const QPoint delta = current - polygonShapeBoxStartDrag;
                polygonPoints = polygonShapeStartPoints;
                for (const int index : std::as_const(polygonSelection))
                    if (index >= 0 && index < polygonPoints.size())
                        polygonPoints[index] += delta;
            } else {
                const QPoint fixed[] = {polygonShapeBoxStart.bottomRight(),
                    polygonShapeBoxStart.bottomLeft(), polygonShapeBoxStart.topLeft(),
                    polygonShapeBoxStart.topRight()};
                const QPoint dragged[] = {polygonShapeBoxStart.topLeft(),
                    polygonShapeBoxStart.topRight(), polygonShapeBoxStart.bottomRight(),
                    polygonShapeBoxStart.bottomLeft()};
                const QPoint anchor = fixed[polygonShapeBoxHandle];
                const QPoint start = dragged[polygonShapeBoxHandle];
                const QPoint now = event->pos();
                const int startDx = start.x() - anchor.x();
                const int startDy = start.y() - anchor.y();
                const double sx = startDx == 0 ? 1.0
                    : double(now.x() - anchor.x()) / startDx;
                const double sy = startDy == 0 ? 1.0
                    : double(now.y() - anchor.y()) / startDy;
                polygonPoints = polygonShapeStartPoints;
                for (const int index : std::as_const(polygonSelection)) {
                    if (index < 0 || index >= polygonPoints.size()) continue;
                    const QPoint pixel = pointPixel(polygonShapeStartPoints[index], area);
                    polygonPoints[index] = toImageCoords(QPoint(
                        anchor.x() + qRound((pixel.x() - anchor.x()) * sx),
                        anchor.y() + qRound((pixel.y() - anchor.y()) * sy)), area);
                }
            }
            update();
            return;
        }
        if (drawingPolygonStroke && (event->buttons() & Qt::LeftButton)) {
            const QPoint img = toImageCoords(event->pos(), displayedRect());
            if (polygonPoints.isEmpty() ||
                QLineF(polygonPoints.last(), img).length() >= 3)
                polygonPoints << img;
            update();
            return;
        }
        if (draggingPolygonPoint && (event->buttons() & Qt::LeftButton)) {
            const QPoint now = toImageCoords(event->pos(), displayedRect());
            if (polygonSelection.size() > 1) {
                const QPoint delta = now - dragPoint;
                for (const int index : std::as_const(polygonSelection))
                    if (index >= 0 && index < polygonPoints.size())
                        polygonPoints[index] += delta;
                dragPoint = now;
            } else if (selectedPolygonPoint >= 0 && selectedPolygonPoint < polygonPoints.size()) {
                polygonPoints[selectedPolygonPoint] = now;
            }
            update();
            return;
        }
        if (movingPoint) {
            dragPoint = toImageCoords(event->pos(), displayedRect());
            update();
            return;
        }
        if (middlePanning) {
            if (!(event->buttons() & Qt::MiddleButton)) {
                middlePanning = false;
                applyToolCursor();
                return;
            }
            panOffset += event->pos() - middlePanStart;
            clampPan();
            middlePanStart = event->pos();
            update();
            return;
        }
        if (rotatingWipe) {
            const QPointF c = wipeCenter();
            const double now = std::atan2(event->pos().y() - c.y(),
                                          event->pos().x() - c.x());
            wipeAngle = rotateStartWipe
                + qRadiansToDegrees(now - rotateStartPointer);
            update();
            return;
        }
        if (wipeDragging) {
            if (wipeFollowPointer) {
                wipeOffset = QPointF(event->pos()) - canvasCenter();
            } else {
                // 抓住线拖：只沿线法线走，鼠标斜着拖线也不跑偏。
                wipeOffset = wipeDragStartOffset
                    + wipeNormal() * QPointF::dotProduct(
                          QPointF(event->pos() - wipeDragPress), wipeNormal());
            }
            clampWipeOffset();
            update();
            return;
        }
        if (panning) {
            // 手形：只在固定缩放时平移；适应模式整张图本来就全在窗口里。
            if (zoomPercent > 0) {
                panOffset += event->pos() - panStart;
                clampPan();
                panStart = event->pos();
                update();
            }
            return;
        }
        if (painting) {
            const QRect area = displayedRect();
            if (!area.isEmpty()) {
                // 快速拖动时两次鼠标事件之间隔很远，只在事件点
                // 画圆会成一串断点；沿线按半径一半插值补齐。
                const QPoint img = toImageCoords(event->pos(), area);
                const int distance = qRound(QLineF(lastPaintPoint, img)
                                                .length());
                const int step = qMax(1, brushRadius / 2);
                const int steps = qMax(1, distance / step);
                for (int i = 1; i <= steps; ++i) {
                    paintAt(QPoint(
                        lastPaintPoint.x()
                            + (img.x() - lastPaintPoint.x()) * i / steps,
                        lastPaintPoint.y()
                            + (img.y() - lastPaintPoint.y()) * i / steps));
                }
                lastPaintPoint = img;
                update();
            }
            return;
        }
        if (lassoDrawing) {
            const QRect area = displayedRect();
            if (!area.isEmpty()) {
                lassoStroke << toImageCoords(event->pos(), area);
                update();
            }
            return;
        }
        if (marqueeDrawing) {
            const QRect area = displayedRect();
            if (!area.isEmpty()) {
                marqueeCurrent = toImageCoords(event->pos(), area);
                update();
            }
            return;
        }
    }

    void mouseReleaseEvent(QMouseEvent *event) override {
        if (rotoRelease(this, event)) return;
        if (polygonMarqueeSelecting && event->button() == Qt::LeftButton) {
            polygonMarqueeCurrent = event->pos();
            const QRect marquee(polygonMarqueeStart, polygonMarqueeCurrent);
            const QRect area = displayedRect();
            for (int i = 0; i < polygonPoints.size(); ++i)
                if (marquee.normalized().contains(pointPixel(polygonPoints[i], area)))
                    polygonSelection.insert(i);
            selectedPolygonPoint = polygonSelection.isEmpty() ? -1 :
                *std::min_element(polygonSelection.cbegin(), polygonSelection.cend());
            polygonAllSelected = polygonSelection.size() == polygonPoints.size();
            polygonMarqueeSelecting = false;
            update();
            return;
        }
        if (polygonShapeBoxDragging && event->button() == Qt::LeftButton) {
            polygonShapeBoxDragging = false;
            draggingPolygonPoint = false;
            polygonShapeBoxHandle = -1;
            emit m_owner->polygonShapeChanged(polygonPoints, polygonClosed);
            update();
            return;
        }
        if (drawingPolygonStroke && event->button() == Qt::LeftButton) {
            drawingPolygonStroke = false;
            if (polygonPoints.size() >= 3 &&
                QLineF(polygonPoints.first(), polygonPoints.last()).length() <= 4) {
                polygonPoints.removeLast();
                polygonClosed = true;
            }
            emit m_owner->polygonShapeChanged(polygonPoints, polygonClosed);
            update();
            return;
        }
        if (draggingPolygonPoint && event->button() == Qt::LeftButton) {
            draggingPolygonPoint = false;
            emit m_owner->polygonShapeChanged(polygonPoints, polygonClosed);
            return;
        }
        if (movingPoint && event->button() == Qt::LeftButton) {
            movingPoint = false;
            if (clickable && (pressPoint - event->pos()).manhattanLength() > 2) {
                const QPoint to = toImageCoords(event->pos(), displayedRect());
                if (to != points[selected].pos) {
                    points[selected].pos = to;
                    emit m_owner->pointMoved(selected, to);
                }
            }
            update();
            return;
        }
        if (event->button() == Qt::MiddleButton) {
            middlePanning = false;
            applyToolCursor();
            event->accept();
            return;
        }
        if (event->button() != Qt::LeftButton) {
            return; // 右键松开不能把左键的笔画/拖动提前结束
        }
        wipeDragging = false;
        wipeFollowPointer = false;
        rotatingWipe = false;
        panning = false;
        if (painting) {
            painting = false;
            // 一笔松开才发信号：页里这时把遮罩存盘，拖的过程中不写盘。
            if (m_owner) {
                emit m_owner->trimapChanged();
            }
        }
        if (lassoDrawing) {
            lassoDrawing = false;
            if (lassoStroke.size() >= 3 && m_owner) {
                emit m_owner->lassoSelected(lassoStroke);
            }
            lassoStroke.clear();
            update();
        }
        if (marqueeDrawing) {
            marqueeDrawing = false;
            const QRect rect = QRect(marqueeStart, marqueeCurrent).normalized();
            if (!rect.isEmpty() && m_owner) {
                emit m_owner->marqueeSelected(rect);
            }
            update();
        }
    }

    // 拖放（第 3 轮）：视频/序列帧拖到大画面上就导。浏览器里拖下来的
    // 本地文件是 file://，在线视频只有网址、没有本地文件，
    // 那种主窗口收到后会提示先下载到本地再拖。
    void dragEnterEvent(QDragEnterEvent *event) override {
        if (event->mimeData()->hasUrls()) {
            event->acceptProposedAction();
        }
    }
    void dropEvent(QDropEvent *event) override {
        QStringList paths;
        for (const QUrl &url : event->mimeData()->urls()) {
            if (url.isLocalFile()) {
                paths.append(url.toLocalFile());
            } else if (!url.isEmpty()) {
                paths.append(url.toString());
            }
        }
        if (!paths.isEmpty() && m_owner) {
            event->acceptProposedAction();
            emit m_owner->fileDropped(paths);
        }
    }

private:
    // B 角标文字：Alpha 视图显示“Alpha 蒙版”，和参考图一致。
    QString bLabelText() const {
        return resultLabel == QStringLiteral("Alpha")
                   ? QStringLiteral("Alpha 蒙版")
                   : resultLabel;
    }
    // 图片在给定区域里的显示矩形：适应 = 等比撑满区域；
    // 固定缩放 = 按原图尺寸 × 百分比，居中（超出区域就裁掉），
    // 再加手形拖出来的平移。
    QRect displayRectIn(const QRect &bounds, const QPixmap &pix) const {
        if (pix.isNull() || bounds.isEmpty()) {
            return {};
        }
        if (zoomPercent > 0) {
            const QSize scaled(pix.width() * zoomPercent / 100,
                               pix.height() * zoomPercent / 100);
            return QRect(bounds.center().x() - scaled.width() / 2 + panOffset.x(),
                         bounds.center().y() - scaled.height() / 2 + panOffset.y(),
                         scaled.width(), scaled.height());
        }
        const QSize fitted = pix.size().scaled(bounds.size(), Qt::KeepAspectRatio);
        // 适应档也带中键平移：图比窗口小时也能挪开看边角，回到适应清零。
        return QRect(bounds.center().x() - fitted.width() / 2 + panOffset.x(),
                     bounds.center().y() - fitted.height() / 2 + panOffset.y(),
                     fitted.width(), fitted.height());
    }
    // ---- 对比线几何（竖线、横线、斜线都是同一条直线） ----------------
    QPointF canvasCenter() const {
        return QPointF(width() / 2.0, height() / 2.0);
    }
    QPointF wipeDir() const {
        const double a = qDegreesToRadians(wipeAngle);
        return QPointF(std::cos(a), std::sin(a));
    }
    // 法线一律取「方向顺时针转 90 度」，B 在法线正方向那侧。
    QPointF wipeNormal() const {
        const double a = qDegreesToRadians(wipeAngle);
        return QPointF(std::cos(a - M_PI_2), std::sin(a - M_PI_2));
    }
    QPointF wipeCenter() const {
        const auto limit = canvasCenter() - QPointF(18, 18);
        return canvasCenter() + QPointF(qBound(-limit.x(), wipeOffset.x(), limit.x()),
                                        qBound(-limit.y(), wipeOffset.y(), limit.y()));
    }
    bool onBSide(const QPointF &pos) const {
        return QPointF::dotProduct(pos - wipeCenter(), wipeNormal()) > 0;
    }
    double distanceToWipe(const QPointF &pos) const {
        return qAbs(QPointF::dotProduct(pos - wipeCenter(), wipeNormal()));
    }
    // 旋转手柄：线两端各一个，绕线中心转。
    double rotateHandleRadius() const { return 64.0; }
    QPointF rotateHandle(bool towardPositive) const {
        return wipeCenter()
            + wipeDir() * (towardPositive ? rotateHandleRadius()
                                          : -rotateHandleRadius());
    }
    // 画布矩形被直线切出来的 B 侧多边形（Sutherland–Hodgman 只切一个面）。
    QPolygonF bRegionPolygon() const {
        const QPointF n = wipeNormal();
        const QPointF c = wipeCenter();
        QPolygonF poly;
        poly << QPointF(0, 0) << QPointF(width(), 0)
             << QPointF(width(), height()) << QPointF(0, height());
        QPolygonF out;
        for (int i = 0; i < poly.size(); ++i) {
            const QPointF cur = poly.at(i);
            const QPointF next = poly.at((i + 1) % poly.size());
            const double dc = QPointF::dotProduct(cur - c, n);
            const double dn = QPointF::dotProduct(next - c, n);
            if (dc >= 0)
                out << cur;
            if ((dc >= 0) != (dn >= 0)) {
                const double t = dc / (dc - dn);
                out << cur + (next - cur) * t;
            }
        }
        return out;
    }
    void clampWipeOffset() {
        wipeOffset = wipeCenter() - canvasCenter();
    }
    void clampPan() {
        const QSize image = displayRect(source.isNull() ? result : source).size();
        const int dx = qMax(width(), image.width() / 2);
        const int dy = qMax(height(), image.height() / 2);
        panOffset.setX(qBound(-dx, panOffset.x(), dx));
        panOffset.setY(qBound(-dy, panOffset.y(), dy));
    }
    void applyToolCursor() {
        if (toolMode == CompareViewer::ToolHand) {
            setCursor(Qt::OpenHandCursor);
        } else if (toolMode == CompareViewer::ToolBrush
                   || toolMode == CompareViewer::ToolTrimap
                   || toolMode == CompareViewer::ToolEraser
                   || toolMode == CompareViewer::ToolEyedropper) {
            setCursor(Qt::CrossCursor);
        } else {
            setCursor(Qt::ArrowCursor);
        }
    }
    // 预览遮罩：半透明着色叠在原片上，提示点仍画在它上面。
    void drawMaskOverlay(QPainter &painter, const QRect &area) {
        if (maskOverlay.isNull() || area.isEmpty()) {
            return;
        }
        painter.save();
        painter.setRenderHint(QPainter::SmoothPixmapTransform, false);
        painter.drawPixmap(area, maskOverlay);
        painter.restore();
    }
    // trimap 遮罩画在原片上面（半透明）：白 = 前景、灰 = 未知带、
    // 黑 = 背景；没画过的像素是透明的，看不见。
    void drawTrimapOverlay(QPainter &painter, const QRect &area) {
        if (trimapOverlay.isNull() || area.isEmpty()) {
            return;
        }
        painter.save();
        painter.setOpacity(0.55);
        painter.drawPixmap(area, QPixmap::fromImage(trimapOverlay));
        painter.restore();
    }
    // 套索轨迹 / 框选矩形的橡皮筋（拖的过程中画虚线）。
    void drawStrokePreview(QPainter &painter, const QRect &area) {
        if (area.isEmpty()) {
            return;
        }
        const QSize size = effectiveImageSize();
        if (size.isEmpty()) {
            return;
        }
        auto toArea = [&](const QPoint &img) {
            return QPoint(area.x() + img.x() * area.width() / size.width(),
                          area.y() + img.y() * area.height() / size.height());
        };
        if (!polygonPoints.isEmpty() && polygonControlsVisible) {
            QPolygonF shape;
            for (const QPoint &point : polygonPoints) shape << QPointF(toArea(point));
            const QColor color = Theme::foregroundPoint();
            QPen pen(color, 2);
            painter.save();
            painter.setPen(pen);
            painter.drawPolyline(shape);
            if (polygonClosed && shape.size() >= 3) painter.drawLine(shape.last(), shape.first());
            for (int i = 0; i < shape.size(); ++i) {
                const QColor fill = polygonSelection.contains(i)
                    ? Theme::primaryTextColor() : color;
                PixelPaint::circleSurface(painter,
                    QRectF(shape[i].x() - 5, shape[i].y() - 5, 10, 10),
                    fill, color);
            }
            if (polygonShapeBoxVisible) {
                QRect bounds = polygonBounds(area, polygonSelection);
                bounds.adjust(-7, -7, 7, 7);
                QPainterPath boxPath;
                boxPath.addRect(QRectF(bounds));
                PixelPaint::dashedPath(painter, boxPath, Qt::white, 1);
                if (toolMode == CompareViewer::ToolPolygonModify &&
                    !polygonSelection.isEmpty()) {
                    for (const QPoint &handle : {bounds.topLeft(), bounds.topRight(),
                                                   bounds.bottomRight(), bounds.bottomLeft()}) {
                        PixelPaint::circleSurface(painter,
                            QRectF(handle.x() - 4, handle.y() - 4, 8, 8),
                            Qt::white, color);
                    }
                }
            }
            painter.restore();
        }
        if (polygonMarqueeSelecting) {
            QPainterPath marqueePath;
            marqueePath.addRect(QRectF(QRect(polygonMarqueeStart,
                                              polygonMarqueeCurrent).normalized()));
            PixelPaint::dashedPath(painter, marqueePath, Qt::white, 1);
        }
        // 套索预览线是虚线：虚线画笔配方只在 PixelPaint 里，页面只传路径。
        if (lassoDrawing && lassoStroke.size() >= 2) {
            QPolygon poly;
            for (const QPoint &pt : lassoStroke) {
                poly << toArea(pt);
            }
            QPainterPath previewPath;
            previewPath.addPolygon(QPolygonF(poly));
            PixelPaint::dashedPath(painter, previewPath, Qt::white, 1);
        }
        if (marqueeDrawing) {
            const QRect r = QRect(toArea(marqueeStart), toArea(marqueeCurrent)).normalized();
            QPainterPath marqueePath;
            marqueePath.addRect(QRectF(r));
            PixelPaint::dashedPath(painter, marqueePath, Qt::white, 1);
        }
    }
    QRect displayRect(const QPixmap &pix) const {
        return displayRectIn(rect(), pix);
    }
    // 棋盘格底（B 是 Alpha/合成时用，透的地方能看出来）。
    void drawChecker(QPainter &painter, const QRect &area) {
        if (area.isEmpty()) {
            return;
        }
        // 只画看得见的那块：200% 缩放时 area 可能几千像素，
        // 全画棋盘格一帧几万个 fillRect。
        const QRect visible = area.intersected(rect());
        if (visible.isEmpty()) {
            return;
        }
        painter.save();
        painter.setClipRect(visible, Qt::IntersectClip);
        const int tile = 24;
        const QColor light(66, 66, 66), dark(42, 42, 42);
        const int startX = area.left()
            + qMax(0, (visible.left() - area.left()) / tile) * tile;
        const int startY = area.top()
            + qMax(0, (visible.top() - area.top()) / tile) * tile;
        for (int y = startY; y <= visible.bottom(); y += tile) {
            for (int x = startX; x <= visible.right(); x += tile) {
                const bool even =
                    ((x - area.left()) / tile + (y - area.top()) / tile) % 2 == 0;
                painter.fillRect(QRect(x, y, tile, tile), even ? light : dark);
            }
        }
        painter.restore();
    }
    // 深色小 pill 角标：左下角 / 右下角 / 底部居中，贴在图里面。
    void drawPill(QPainter &painter, const QRect &area, const QString &text,
                  bool left, bool centred = false) {
        if (area.isEmpty() || text.isEmpty()) {
            return;
        }
        const QFont font = Theme::font(Theme::headingFontPixels());
        painter.setFont(font);
        const QFontMetrics fm(font);
        // 角标钳在画面内：文字太长先省略号截短，x/y 再钳进
        // area 与画布，B 角标不再被右缘裁掉。
        const int maxW = qMax(40, qMin(area.width(), width()) - 16);
        const QString shown = fm.elidedText(text, Qt::ElideRight,
                                            maxW - 18);
        const int w = qMin(maxW, fm.horizontalAdvance(shown) + 18);
        const int h = 28;
        int x;
        if (centred) {
            x = area.center().x() - w / 2;
        } else if (left) {
            x = area.left() + 8;
        } else {
            x = area.right() - 8 - w;
        }
        x = qBound(4, x, qMax(4, width() - w - 4));
        const int y = qBound(4, area.bottom() - 8 - h,
                             qMax(4, height() - h - 4));
        // 深色圆角 pill：填色 + 浅边都走 PixelPaint 的 roundedSurface。
        PixelPaint::roundedSurface(painter, QRectF(x, y, w, h), 6,
                                   Theme::overlayShade(175), Theme::overlayInk(70));
        painter.save();
        painter.setPen(Qt::white);
        painter.drawText(QRect(x, y, w, h), Qt::AlignCenter, shown);
        painter.restore();
    }
    QRect displayedRect() const {
        // 工具坐标按 A 实际显示的矩形算：双窗口 A 只占左半格，
        // 按整幅算点会偏一倍；只有 B 时按 B 的矩形算。
        if (mode == CompareViewer::Dual && !source.isNull()) {
            const int gap = 6;
            return displayRectIn(
                QRect(0, 0, width() / 2 - gap / 2, height()), source);
        }
        if (source.isNull() && result.isNull())
            return polygonCanvasRect();
        return displayRect(!source.isNull() ? source : result);
    }
    QRect polygonCanvasRect() const {
        if (imageSize.isEmpty() || rect().isEmpty()) return {};
        QSize shown;
        if (zoomPercent > 0) {
            shown = QSize(imageSize.width() * zoomPercent / 100,
                          imageSize.height() * zoomPercent / 100);
        } else {
            shown = imageSize.scaled(size(), Qt::KeepAspectRatio);
        }
        if (shown.isEmpty()) return {};
        return QRect(rect().center().x() - shown.width() / 2 + panOffset.x(),
                     rect().center().y() - shown.height() / 2 + panOffset.y(),
                     shown.width(), shown.height());
    }
    QSize effectiveImageSize() const {
        if (!imageSize.isEmpty()) {
            return imageSize;
        }
        return !source.isNull() ? source.size() : result.size();
    }
    QPoint pointPixel(const QPoint &pt, const QRect &area) const {
        return PolygonGeometry::toPixel(pt, effectiveImageSize(), area);
    }
    QRect polygonBounds(const QRect &area, const QSet<int> &selection) const {
        return PolygonGeometry::bounds(polygonPoints, selection,
                                       effectiveImageSize(), area);
    }
    int hitPoint(const QPoint &pos, const QRect &area) const {
        // 从最上层向下找最近的点。同一屏幕位置重复单击，依次选中被盖住的点。
        int hit = -1;
        qreal nearest = 8;
        for (int i = int(points.size()) - 1; i >= 0; --i) {
            const qreal distance = QLineF(pointPixel(points[i].pos, area), pos).length();
            if (distance > nearest || (hit >= 0 && distance == nearest)) continue;
            hit = i;
            nearest = distance;
        }
        if (hit >= 0 && selected >= 0) {
            const QPoint center = pointPixel(points[hit].pos, area);
            if (center == pointPixel(points[selected].pos, area)) {
                for (int i = selected - 1; i >= 0; --i)
                    if (pointPixel(points[i].pos, area) == center) return i;
            }
        }
        return hit;
    }
    int hitPolygonPoint(const QPoint &pos, const QRect &area) const {
        return PolygonGeometry::hitPoint(polygonPoints, pos,
                                         effectiveImageSize(), area);
    }
    int hitPolygonSegment(const QPoint &pos, const QRect &area) const {
        return PolygonGeometry::hitSegment(polygonPoints, polygonClosed, pos,
                                           effectiveImageSize(), area);
    }
    void drawPoints(QPainter &painter, const QRect &area) {
        const QSize size = effectiveImageSize();
        if (size.isEmpty() || area.isEmpty()) {
            return;
        }
        auto draw = [&](int i) {
            const auto &point = points[i];
            const QPoint pos = pointPixel(movingPoint && selected == i ? dragPoint : point.pos, area);
            const int x = pos.x(), y = pos.y();
            const auto color = point.foreground ? Theme::foregroundPoint() : Theme::backgroundPoint();
            if (selected == i)
                PixelPaint::circleSurface(painter, QRectF(x-10, y-10, 20, 20), Qt::white, Qt::black);
            if (selectionEditing)
                PixelPaint::circleSurface(painter, QRectF(x-6, y-6, 12, 12), Qt::black, Qt::black);
            PixelPaint::circleSurface(painter, QRectF(x-5, y-5, 10, 10), color, color);
        };
        for (int i = 0; i < points.size(); ++i)
            if (i != selected) draw(i);
        if (selected >= 0) draw(selected);
    }
    CompareViewer *m_owner = nullptr;
};

}  // namespace PageShared
