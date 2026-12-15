#pragma once

// 节点画布几何（第二阶段）：节点尺寸/端口位置/连线路径/框包围盒。
// 纯函数，不存状态；画布绘制和命中测试共用同一套数，避免画的和
// 点的对不上。数值照 docs/NODE_DESIGN.md 画布规格（WiKey/Fusion）。

#include "graph_model.h"

#include <QPainterPath>
#include <QPointF>
#include <QRectF>
#include <QSizeF>
#include <QVector>

namespace mattebox::nodes::geometry {

// 节点外观尺寸（场景坐标，缩放 100% 时即像素）。参数多也要看得清：
// 宽 216，标题条 34，每行端口 24，底部状态条 26。
inline constexpr qreal kNodeWidth = 216;
inline constexpr qreal kTitleHeight = 34;
inline constexpr qreal kPortRowHeight = 24;
inline constexpr qreal kFooterHeight = 26;
inline constexpr qreal kPortRadius = 7;
inline constexpr qreal kFramePadding = 18; // 框包围盒外扩（WiKey 18）

QSizeF nodeSize(const NodeTypeDef &type);
QRectF nodeRect(const NodeInstance &node);
QRectF titleRect(const NodeInstance &node);
// 端口中心（场景坐标）：输入在左边缘，输出在右边缘，按注册表顺序排。
QPointF inputPortPos(const NodeInstance &node, int index);
QPointF outputPortPos(const NodeInstance &node, int index);
// 按端口 id 查中心；找不到回 node.position（调用方先查注册表）。
QPointF portPos(const NodeInstance &node, const QString &portId, bool input);

// 连线路径：源→折点→目标逐段三次贝塞尔，控制点水平偏移
// max(48, |dx|/2)（WiKey 数值）；straight=true 时逐段直线。
QPainterPath connectionPath(const QPointF &from, const QPointF &to,
                            const QVector<QPointF> &waypoints, bool straight);
// 路径采样点（命中测试/中点用），含起终点。
QVector<QPointF> samplePath(const QPainterPath &path, int samples = 72);
// 点到路径的最短距离；nearest/percent 可空。
qreal distanceToPath(const QPainterPath &path, const QPointF &point,
                     QPointF *nearest = nullptr, qreal *percent = nullptr);
QPointF pathMidpoint(const QPainterPath &path);

// 框的矩形：成员节点包围盒 +18 padding，自动贴合不可手拉（Underlay）。
// 无成员回空矩形。
QRectF frameRect(const GraphModel &model, const FrameBox &frame);
// 框标题条（悬浮在框顶边正中上方，拖它整框移动、双击改名）。
QRectF frameTitleRect(const GraphModel &model, const FrameBox &frame);

} // namespace mattebox::nodes::geometry
