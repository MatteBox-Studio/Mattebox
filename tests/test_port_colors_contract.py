# -*- coding: utf-8 -*-
"""端口颜色按角色 9 色契约测试（2026-12-20 Hashimoto 定稿）。

钉住：22 节点 85 端口逐口映射到 9 色角色（橙主图 24/绿前景
11/青 Alpha 12/紫普通蒙版 10/蓝效果蒙版 19/灰垃圾 2/白实心
1/品红参考图 5/黄强度图 1）；同一节点同侧无同色口（调色
Match 蒙版改紫空心、排在效果蒙版前面）；可选空心必选实心；
连线颜色跟目标口；兼容规则 PortType 不动、端口 id 不变。
"""
import collections
import os
import re
import unittest

ROOT = os.path.join(os.path.dirname(__file__), "..")


def read(*parts):
    with open(os.path.join(ROOT, *parts), encoding="utf-8") as fh:
        return fh.read()


def nodes(name):
    return read("ui_runtime", "cpp", "ui", "nodes", name)


ROLE_COLORS = {
    "background": "0xed, 0x7d, 0x1a",   # 主图橙
    "foreground": "0x3f, 0xb9, 0x50",   # 前景绿
    "alpha": "0x22, 0xc1, 0xc3",        # Alpha 青
    "mask": "0x9e, 0x6b, 0xd8",         # 普通蒙版紫
    "effectMask": "0x2f, 0x81, 0xf7",   # 效果蒙版蓝
    "garbage": "0x9a, 0xa0, 0xa6",      # 垃圾灰
    "solid": "0xf2, 0xf2, 0xf2",        # 实心白
    "reference": "0xd6, 0x33, 0x84",    # 参考图品红
    "strength": "0xff, 0xd2, 0x1f",     # 强度图纯黄
}
ROLE_COUNTS = {"background": 24, "foreground": 11, "alpha": 12,
               "mask": 10, "effectMask": 19, "garbage": 2,
               "solid": 1, "reference": 5, "strength": 1}
INPUT_RANK = {"background": 0, "foreground": 0, "mask": 1,
              "alpha": 1, "garbage": 1, "solid": 1,
              "reference": 2, "strength": 2, "effectMask": 3}


def parse_registry():
    types = nodes("node_types.h")
    reg = types[types.index("inline const QVector<NodeTypeDef> "
                             "&nodeTypeRegistry()"):]
    # 按节点条目切分：8 空格缩进的 {QStringLiteral("id"),
    chunks = re.split(r'\n        \{QStringLiteral\("(\w+)"\),', reg)
    # chunks: [前言, id1, body1, id2, body2, ...]
    result = {}
    for i in range(1, len(chunks) - 1, 2):
        node_id, body = chunks[i], chunks[i + 1]
        inputs, outputs = [], []
        for m in re.finditer(
                r'inPort\("([^"]+)",\s*"[^"]+",\s*PortType::(\w+),'
                r'\s*"(\w+)",\s*(true|false)', body):
            inputs.append((m.group(1), m.group(3),
                           m.group(4) == "true"))
        if "effectMaskPort()" in body:
            # 效果蒙版在注册表中的位置按出现顺序并入 inputs
            pos = body.index("effectMaskPort()")
            before = len(re.findall(r'inPort\(', body[:pos]))
            inputs.insert(before, ("effect_mask", "effectMask", True))
        for m in re.finditer(
                r'outPortRole\("([^"]+)",\s*"[^"]+",\s*'
                r'PortType::(\w+),\s*"(\w+)"', body):
            outputs.append((m.group(1), m.group(3), False))
        for m in re.finditer(
                r'(?<!Role)outPort\("([^"]+)",\s*"[^"]+",\s*'
                r'PortType::(\w+)', body):
            outputs.append((m.group(1), "background", False))
        result[node_id] = (inputs, outputs)
    return result


class TestPortColors(unittest.TestCase):
    def test_role_color_tokens_single_source(self):
        types = nodes("node_types.h")
        for role, token in ROLE_COLORS.items():
            self.assertIn('QStringLiteral("%s")' % role, types)
            self.assertIn(token, types)
        geo = nodes("node_geometry.cpp")
        self.assertIn("portRoleColor(port.role)", geo)
        # 旧色值与旧 cleanplate 角色不再残留
        self.assertNotIn("0xf0, 0x8c, 0x2e", types + geo)
        self.assertNotIn("0xd8, 0xa0, 0x21", types + geo)
        self.assertNotIn('QStringLiteral("cleanplate")', geo)

    def test_all_85_ports_mapped(self):
        registry = parse_registry()
        self.assertEqual(len(registry), 22, sorted(registry))
        counts = collections.Counter()
        total = 0
        for inputs, outputs in registry.values():
            for _pid, role, _opt in inputs + outputs:
                counts[role] += 1
                total += 1
        self.assertEqual(total, 85)
        self.assertEqual(dict(counts), ROLE_COUNTS)

    def test_no_same_side_same_color(self):
        # 同一节点同侧（两个输入/两个输出）不许同角色同色，
        # 否则接错看不出来（调色双蓝空心即此例，已改紫）。
        for node_id, (inputs, outputs) in parse_registry().items():
            for side in (inputs, outputs):
                roles = [role for _pid, role, _opt in side]
                self.assertEqual(len(roles), len(set(roles)),
                                 "%s %s" % (node_id, roles))

    def test_input_order_rank(self):
        for node_id, (inputs, _outputs) in parse_registry().items():
            ranks = [INPUT_RANK[role] for _pid, role, _opt in inputs]
            self.assertEqual(ranks, sorted(ranks),
                             "%s %s" % (node_id, inputs))

    def test_color_corrector_match_mask_purple_before_effect(self):
        inputs, _ = parse_registry()["colorCorrector"]
        ids = [pid for pid, _role, _opt in inputs]
        roles = {pid: role for pid, role, _opt in inputs}
        self.assertEqual(roles["match_mask"], "mask")       # 紫空心
        self.assertEqual(roles["match_reference"], "reference")
        self.assertLess(ids.index("match_mask"),
                        ids.index("effect_mask"))

    def test_dk_seven_ports_seven_colors(self):
        inputs, outputs = parse_registry()["deltaKeyer"]
        roles = [role for _pid, role, _opt in inputs + outputs]
        self.assertEqual(len(roles), 7)
        self.assertEqual(len(set(roles)), 7)

    def test_hollow_optional_solid_mandatory(self):
        geo = nodes("node_geometry.cpp")
        self.assertIn("port.optional", geo)  # hollow = optional
        paint = nodes("node_canvas_paint.cpp")
        self.assertIn("visual.hollow && !highlighted", paint)
        self.assertIn("geometry::kPortStrokeWidth + 1", paint)

    def test_wire_color_follows_target(self):
        paint = nodes("node_canvas_paint.cpp")
        self.assertIn("to->type()->inputPort(conn.toPort)", paint)
        self.assertIn("颜色跟目标口", paint)
        self.assertIn("m_wireSnap.input", paint)

    def test_snap_scoring_same_role(self):
        src = nodes("node_canvas_input.cpp")
        self.assertIn("target.role == fromPort->role", src)
        self.assertIn('QStringLiteral("reference")', src)
        self.assertNotIn('fromPort->role == QStringLiteral("cleanplate")',
                         src)

    def test_node_base_desaturated(self):
        paint = nodes("node_canvas_paint.cpp")
        self.assertIn("blendColor(Theme::surface, category, 0.15)",
                      paint)
        self.assertNotIn("blendColor(Theme::surface, category, 0.23)",
                         paint)


if __name__ == "__main__":
    unittest.main()
