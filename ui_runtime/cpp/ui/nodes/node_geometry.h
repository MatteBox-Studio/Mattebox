#pragma once

// 节点画布几何（v4 定稿，2026-12-19）：扁节点、名称居中、
// 端口四方向自适应（朝上游/下游换边，带滞回）、输入三角
// 输出方块贴边且颜色分类型、连线单段直线。纯函数不存状态；换边滞回的上一边
// 由画布记着传进来，绘制和命中共用同一套数。

#include "graph_model.h"

#include <QColor>
#include <QPainterPath>
#include <QPointF>
#include <QRectF>
#include <QSizeF>
#include <QVector>

namespace mattebox::nodes::geometry {

// 节点外观尺寸（场景坐标，缩放 100% 时即像素）：所有节点
// 宽高统一（Hashimoto 2026-12-19 定），不随端口数变。宽
// 216 原本就统一；高统一取原最大值 64——一侧最多 4 个
// 输入口（调色/边缘收缩扩张），64 内按 layoutPorts 的
// 间距排开不重叠，其余节点不再矮一截。可选端口常收起
// 贴边小标记，不占行高、也不撑高节点。
inline constexpr qreal kNodeWidth = 216;
inline constexpr qreal kNodeHeight = 64;
// 输入等边三角边长 16（高 16*sqrt(3)/2≈13.86），整体在
// 节点外、尖抵边框；输出方块边长 12，整体在节点外侧、
// 内边贴边框。两者观感大小一致（2026-12-19 定稿图）。
inline constexpr qreal kInputTriangleSide = 16;
inline constexpr qreal kInputTriangleHeight = 13.8564064606;
inline constexpr qreal kOutputSquareSide = 12;
inline constexpr qreal kPortStrokeWidth = 2; // 描边粗细统一
inline constexpr qreal kFramePadding = 18; // 框包围盒外扩（WiKey 18）

QSizeF nodeSize(const NodeTypeDef &type);
QRectF nodeRect(const NodeInstance &node);
// 标题区 = 整节点（名称水平+垂直居中）；改名框也盖整节点。
QRectF titleRect(const NodeInstance &node);

// 端口在哪条边：输入朝上游、输出朝下游，未连默认左入右出。
enum class PortSide { Left, Top, Right, Bottom };
// delta = 对方节点中心 - 本节点中心。hasPrevious 时带滞回：
// 已在横边（左/右）要纵向明显占优才换到竖边，反之亦然，
// 临界位置拖动不抖。
PortSide choosePortSide(const QPointF &delta, PortSide fallback,
                        PortSide previous, bool hasPrevious);

struct PortPlacement {
    QPointF pos; // 边框锚点：三角尖 / 方块内边中点
    PortSide side = PortSide::Left;
};
// 端口外侧方向（背离节点内部）。
QPointF portOutwardNormal(PortSide side);
// 连线端点：端口外侧中点（三角底边中点 / 方块外边中点），
// 直线接到端口外侧，不穿过端口本体。
QPointF portOuterPoint(const PortPlacement &placement, bool input);
// 命中/悬停中心：三角重心 / 方块中心。
QPointF portHitPoint(const PortPlacement &placement, bool input);
// 一个节点全部端口的排布：先按连线方向给每个端口选边，
// 再同边沿边均匀分布（输入在前、输出在后，各按注册表序），
// 不重叠。previousSides 与 inputs+outputs 等长（画布记的
// 上一边，空 = 无滞回）；chosenSides 出参回写本轮选边。
QVector<PortPlacement> layoutPorts(
    const GraphModel &model, const NodeInstance &node,
    const QVector<PortSide> &previousSides = {},
    QVector<PortSide> *chosenSides = nullptr);
// 按端口 id 查排布；找不到回节点中心 + 默认边。
PortPlacement portPlacement(const GraphModel &model,
                            const NodeInstance &node,
                            const QString &portId, bool input,
                            const QVector<PortSide> &previousSides = {},
                            QVector<PortSide> *chosenSides = nullptr);

// 端口 Fusion 惯例（2026-12-19 定形状、2026-12-20 定颜色）：
// 输入一律等边三角贴边尖朝节点内部，输出一律方块外侧贴边；
// 颜色按角色分 9 色（橙主图/绿前景/青 Alpha/紫普通蒙版/
// 蓝效果蒙版/灰垃圾/白实心/品红参考图/黄强度图，见
// portRoleColor）。可选口空心粗描边、必选口实心填满（未连
// 也填）。连线颜色跟目标口走，线色与目标口永远对上。
enum class PortShape { Square, Triangle };
struct PortVisual {
    PortShape shape = PortShape::Square;
    QColor color;
    bool hollow = false;
};
PortVisual portVisual(const PortDef &port, bool input);

// 节点类别色（整节点淡色填充的源色，绘制时低饱和混深底）：
// 导入绿、粗选蓝、抠像/精修/训练/推理紫、合成青、导出红，
// 其余用注册表类型色。
QColor nodeCategoryColor(const NodeTypeDef &type);

// 连线路径：单段直线（v4 定稿，不用贝塞尔）；有折点时逐段
// 直线过折点。straight 参数保留兼容旧调用，一律直线。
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
