# -*- coding: utf-8 -*-
"""节点简化 v4 + 分隔线 + 时间轴数字契约测试（2026-12-19 定稿）。

钉住：扁节点居中名、整节点淡色、输入等边三角输出方块
外侧贴边且颜色分类型、
四方向选边带滞回、单段直线、状态圆点、信息徽标、缩放
分级、三处分隔线只留亮线、时间轴帧号按 fontMetrics 高度。

2026-12-19 晚追加两条（Hashimoto 定）：①端口名只在悬停
该端口满 1 秒后显示，选中/放大>100%/拖线都不出名（拖线
兼容口只高亮）；②所有节点宽高统一（216×64），不随端口
数变，多端口在统一高内排开不重叠。
"""
import os
import unittest

ROOT = os.path.join(os.path.dirname(__file__), "..")


def read(*parts):
    with open(os.path.join(ROOT, *parts), encoding="utf-8") as fh:
        return fh.read()


def nodes(name):
    return read("ui_runtime", "cpp", "ui", "nodes", name)


class TestGeometry(unittest.TestCase):
    def test_flat_node(self):
        geo_h = nodes("node_geometry.h")
        self.assertIn("kInputTriangleSide = 16", geo_h)
        self.assertIn("kOutputSquareSide = 12", geo_h)

    def test_uniform_node_size(self):
        # 所有节点宽高统一：216×64，不随端口数变。
        geo_h = nodes("node_geometry.h")
        self.assertIn("kNodeWidth = 216", geo_h)
        self.assertIn("kNodeHeight = 64", geo_h)
        self.assertNotIn("kNodeHeightManyPorts", geo_h)
        geo = nodes("node_geometry.cpp")
        self.assertIn("return {kNodeWidth, kNodeHeight};", geo)
        self.assertNotIn("most >= 4", geo)
        self.assertNotIn("most == 3", geo)
        # 多端口沿边居中排开：目标间距竖 18/横 36，排不下
        # 才压缩到边长减留边（4 口在 64 高内间距 16）。
        self.assertIn("qreal(count - 1) * (vertical ? 18 : 36)", geo)
        self.assertIn("edgeLength - (vertical ? 16 : 40)", geo)

    def test_port_shape_color_mapping(self):
        # 形状（2026-12-19 定）：输入一律三角、输出一律
        # 方块；颜色按角色 9 色（2026-12-20 定，唯一来源
        # node_types.h portRoleColor）；可选口空心、必选实心。
        # 三角等边、方块外侧贴边。
        geo = nodes("node_geometry.cpp")
        self.assertIn("input ? PortShape::Triangle : PortShape::Square", geo)
        self.assertNotIn("PortShape::Circle", geo)
        self.assertNotIn("PortShape::Diamond", geo)
        self.assertNotIn("PortShape::HollowCircle", geo)
        types = nodes("node_types.h")
        for token in ("0xed, 0x7d, 0x1a",   # 主图橙
                      "0x3f, 0xb9, 0x50",   # 前景绿
                      "0x22, 0xc1, 0xc3",   # Alpha 青
                      "0x9e, 0x6b, 0xd8",   # 普通蒙版紫
                      "0x2f, 0x81, 0xf7",   # 效果蒙版蓝
                      "0x9a, 0xa0, 0xa6",   # 垃圾灰
                      "0xf2, 0xf2, 0xf2",   # 实心白
                      "0xd6, 0x33, 0x84",   # 参考图品红
                      "0xff, 0xd2, 0x1f"):  # 强度图纯黄
            self.assertIn(token, types)
        self.assertIn("portRoleColor(port.role)", geo)
        self.assertIn("port.optional", geo)  # 可选空心
        geo_h = nodes("node_geometry.h")
        # 等边三角边长16/高13.856、方块边长12外侧贴边、
        # 描边统一2；旧压扁三角与方块骑线尺寸常量废弃。
        self.assertIn("kInputTriangleSide = 16", geo_h)
        self.assertIn("kInputTriangleHeight = 13.8564064606", geo_h)
        self.assertIn("kOutputSquareSide = 12", geo_h)
        self.assertIn("kPortStrokeWidth = 2", geo_h)
        self.assertNotIn("kPortRadius", geo_h)
        self.assertNotIn("kOptionalPortRadius", geo_h)
        paint = nodes("node_canvas_paint.cpp")
        self.assertNotIn("kPortRadius", paint)
        self.assertNotIn("r += 2.5", paint)
        self.assertIn("QPen(visual.color, stroke)", paint)
        self.assertIn("geometry::kPortStrokeWidth + 1", paint)
        self.assertIn("geometry::kInputTriangleHeight", paint)
        self.assertIn("geometry::kInputTriangleSide / 2", paint)
        self.assertIn("geometry::kOutputSquareSide / 2", paint)
        # 连线端点在端口外侧、命中中心跟随新几何
        canvas = nodes("node_canvas.cpp")
        self.assertIn("geometry::portOuterPoint", canvas)
        src = nodes("node_canvas_input.cpp")
        self.assertIn("geometry::portHitPoint(layout.at(i), input)", src)
        for token in ("portOutwardNormal", "portOuterPoint",
                      "portHitPoint"):
            self.assertIn(token, geo)

    def test_category_colors(self):
        geo = nodes("node_geometry.cpp")
        for token in ('"loader"', '"select"', '"export"', '"merge"',
                      '"抠像"'):
            self.assertIn("QStringLiteral(%s)" % token, geo)

    def test_four_side_with_hysteresis(self):
        geo = nodes("node_geometry.cpp")
        self.assertIn("choosePortSide", geo)
        self.assertIn("1.25 + 24", geo)  # 滞回防抖
        for side in ("PortSide::Left", "PortSide::Top",
                     "PortSide::Right", "PortSide::Bottom"):
            self.assertIn(side, geo)
        self.assertIn("connectedDelta", geo)
        # 未连默认左入右出
        self.assertIn("input ? PortSide::Left : PortSide::Right", geo)
        # 同边沿边均匀分布
        self.assertIn("members.size()", geo)

    def test_straight_connection_only(self):
        geo = nodes("node_geometry.cpp")
        self.assertNotIn("cubicTo", geo)
        self.assertIn("path.lineTo(to)", geo)


class TestPaint(unittest.TestCase):
    def test_node_appearance(self):
        paint = nodes("node_canvas_paint.cpp")
        self.assertIn("blendColor(Theme::surface, category, 0.15)", paint)
        self.assertIn("Qt::AlignCenter, title", paint)  # 名称居中
        self.assertNotIn("kFooterHeight", paint)        # 无底部状态条
        self.assertNotIn("node.progress", paint)        # 节点无进度
        self.assertIn("statusCenter(rect.right() - 14", paint)

    def test_dots_half_size_viewer_black_white(self):
        # 两圆点直径 5（原 10 的一半）；查看器点黑白显示
        # （查看中白、未查看黑），不用黄色免与需重跑混淆。
        paint = nodes("node_canvas_paint.cpp")
        self.assertEqual(paint.count("QSizeF(5, 5)"), 3)  # 含折点
        self.assertNotIn("0xff, 0xd6, 0x0a", paint)
        self.assertIn("inViewer ? QColor(255, 255, 255) : QColor(0, 0, 0)",
                      paint)

    def test_badge_and_zoom_levels(self):
        paint = nodes("node_canvas_paint.cpp")
        for token in ('"loader"', '"copycatTrain"', '"copycatInference"',
                      '"export"', "m_zoom >= 0.6",
                      "可选常收起"):
            self.assertIn(token, paint)

    def test_port_name_only_after_hover_one_second(self):
        # 端口名唯一出名条件：悬停满 1 秒置位。选中、放大
        # >100%、拖线兼容都不出名（拖线只保留高亮）。
        paint = nodes("node_canvas_paint.cpp")
        self.assertNotIn("showLabels", paint)
        self.assertNotIn("selected || m_zoom > 1.0", paint)
        self.assertNotIn("showLabels || compatible", paint)
        self.assertIn("m_hoverPortNameVisible", paint)
        self.assertIn("!draggingWire", paint)
        self.assertIn("if (hoverName) {", paint)
        # 拖线兼容高亮保留
        self.assertIn("wireCompatible(node.id, port.id, input)", paint)
        self.assertIn("drawPortLabel", paint)
        canvas = nodes("node_canvas.cpp")
        self.assertIn("portsCompatible", canvas)


class TestHoverTooltip(unittest.TestCase):
    def test_port_tooltip_after_one_second(self):
        src = nodes("node_canvas_input.cpp")
        self.assertIn("m_portTipTimer->start(1000)", src)
        self.assertIn("m_hoverPortSinceMs", src)
        self.assertIn("< 1000", src)
        self.assertIn("m_hoverPortNameVisible = true", src)
        # 状态圆点悬停出文字
        self.assertIn("Hit::StatusDot", src)
        self.assertIn("需重跑", src)

    def test_hover_name_root_cause_fixes(self):
        # 2026-12-19 根因：AppToolTip 全局控制器截走
        # ToolTip/MouseMove 按空 toolTip() 收提示，画布没接
        # ToolTipTarget；定时器拖动中到点直接死、松手同口
        # 不重启。钉住三处修复，防回归。
        header = nodes("node_canvas.h")
        self.assertIn("public ToolTipTarget", header)
        self.assertIn("toolTipTarget(QPoint position", header)
        self.assertIn("m_hoverPortNameVisible", header)
        src = nodes("node_canvas_input.cpp")
        self.assertIn("NodeCanvas::toolTipTarget", src)
        # 未满 1 秒不给端口文本；拖动中不出名
        self.assertIn("if (!m_hoverPortNameVisible", src)
        self.assertIn("m_drag != DragMode::None", src)
        # 定时器到点未满/拖动中重试，不一次打死
        self.assertIn("m_portTipTimer->start(120)", src)
        # tooltip 锚矩形与 toolTipTarget 共用，口内小移不收
        self.assertIn("portTipAnchor(m_hoverPort)", src)
        self.assertIn("anchor = portTipAnchor(hit.port)", src)
        canvas = nodes("node_canvas.cpp")
        self.assertIn("NodeCanvas::portTipAnchor", canvas)


class TestSeparatorsAndTimeline(unittest.TestCase):
    def test_single_bright_line(self):
        surface = read("ui_runtime", "cpp", "ui", "controls",
                       "surface.cpp")
        self.assertIn("singleBrightLine", surface)
        self.assertIn("paintGroove(p,rect(),Qt::Vertical,false,true)",
                      surface)
        workspace = nodes("node_workspace.cpp")
        self.assertIn("handle->underMouse(), true", workspace)
        # 宽度不变：两个 splitter 仍 6dp，时间轴上方 groove 仍 6dp
        self.assertEqual(workspace.count("setHandleWidth(Theme::dp(6))"), 2)
        self.assertIn("edge->setFixedHeight(Theme::dp(6))", workspace)

    def test_timeline_frame_numbers_not_clipped(self):
        src = read("ui_runtime", "cpp", "ui", "pages",
                   "mattebox_timeline_bar.cpp")
        self.assertIn("metrics.height() + 18", src)
        self.assertIn("painter.fontMetrics().height()", src)
        self.assertNotIn("QRect(x + 3, 2, 60, 14)", src)


if __name__ == "__main__":
    unittest.main()
