# -*- coding: utf-8 -*-
"""CorridorKey 自动档具体值契约（2026-12-23）。

覆盖：resolve_ck2_auto 两者 auto/任一手动/手动档/缺素材，
不同显存×分辨率解析值与 vendor select_vram_profile 逐项一致
（vendor 源码 ast 抽函数比对，不 import torch），桥
corridorKeyAuto 方法注册+转发，C++ 面板/工作区接线，
runner 运行走同一解析（auto_vram 关、日志打解析值）。
"""
import ast
import importlib.util
import os
import sys
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
CODE = os.path.dirname(HERE)


def load(name, rel):
    path = os.path.join(CODE, rel)
    spec = importlib.util.spec_from_file_location(name, path)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


def read(rel):
    with open(os.path.join(CODE, rel), encoding="utf-8") as f:
        return f.read()


def vendor_select():
    """从 vendor runtime.py 抽表格+纯函数执行（不 import torch）。"""
    src = read(os.path.join(
        "modules", "modelzoo", "ck2_vendor", "corridorkey",
        "runtime.py"))
    tree = ast.parse(src)
    ns = {}
    for node in tree.body:
        if isinstance(node, ast.Assign) and getattr(
                node.targets[0], "id", "") in (
                "_VRAM_PEAK_GB", "_VRAM_MARGIN_SCALE",
                "_VRAM_MARGIN_GB"):
            exec(compile(ast.Module([node], []), "vendor", "exec"), ns)
        if isinstance(node, ast.FunctionDef) and node.name in (
                "_interp", "estimate_peak_vram_gb",
                "select_vram_profile"):
            exec(compile(ast.Module([node], []), "vendor", "exec"), ns)
    return ns


class TestResolveAuto(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.ck2 = load("ck2_runner", os.path.join(
            "modules", "modelzoo", "ck2_runner.py"))

    def test_both_auto_matches_vendor_grid(self):
        vendor = vendor_select()
        # 表格本身逐项一致（vendor 升级改表这里先报警）。
        self.assertEqual(self.ck2._VRAM_PEAK_GB,
                         vendor["_VRAM_PEAK_GB"])
        self.assertEqual(self.ck2._VRAM_MARGIN_SCALE,
                         vendor["_VRAM_MARGIN_SCALE"])
        self.assertEqual(self.ck2._VRAM_MARGIN_GB,
                         vendor["_VRAM_MARGIN_GB"])
        sizes = [(1280, 720), (1920, 1080), (2560, 1440),
                 (3840, 2160), (1080, 1920)]
        for budget in (4, 6, 8, 12, 16, 24, 48):
            for width, height in sizes:
                for scale in (1.0, 0.5):
                    got = self.ck2.resolve_ck2_auto(
                        "auto", "auto", width, height, 181,
                        scale, float(budget))
                    shape = self.ck2.model_shape_hw(
                        width, height, scale)
                    want = vendor["select_vram_profile"](
                        shape, 181, float(budget))
                    self.assertEqual(
                        (got["hann_chunk"], got["hann_stride"],
                         got["low_vram"]),
                        want[:3],
                        (budget, width, height, scale))
                    self.assertAlmostEqual(
                        got["estimate_gb"], round(want[3], 2))

    def test_known_reference_values(self):
        # 官方手册口径：6GB 跑 4K 只能 2 帧低显存。
        got = self.ck2.resolve_ck2_auto(
            "auto", "auto", 3840, 2160, 81, 1.0, 6.0)
        self.assertEqual(got["hann_chunk"], 2)
        self.assertTrue(got["low_vram"])
        self.assertEqual(got["time_label"], "自动（当前 2 帧）")
        self.assertEqual(got["low_label"], "自动（当前开启）")
        got = self.ck2.resolve_ck2_auto(
            "auto", "auto", 3840, 2160, 81, 1.0, 16.0)
        self.assertEqual(got["hann_chunk"], 8)
        self.assertEqual(got["time_label"], "自动（当前 8 帧）")

    def test_one_manual_fallback(self):
        got = self.ck2.resolve_ck2_auto("auto", "off")
        self.assertEqual(got["hann_chunk"], 8)
        self.assertFalse(got["low_vram"])
        self.assertEqual(got["time_label"], "自动（当前 8 帧）")
        self.assertIsNone(got["low_label"])  # 手动档不显示自动值
        got = self.ck2.resolve_ck2_auto("4", "auto")
        self.assertEqual(got["hann_chunk"], 4)
        self.assertTrue(got["low_vram"])
        self.assertIsNone(got["time_label"])
        self.assertEqual(got["low_label"], "自动（当前开启）")

    def test_manual_and_missing_material(self):
        got = self.ck2.resolve_ck2_auto("8", "on")
        self.assertEqual((got["hann_chunk"], got["low_vram"]),
                         (8, True))
        self.assertIsNone(got["time_label"])
        self.assertIsNone(got["low_label"])
        got = self.ck2.resolve_ck2_auto("auto", "auto")
        self.assertIsNone(got["hann_chunk"])
        self.assertEqual(got["time_label"], "自动（连上素材后显示）")
        self.assertEqual(got["low_label"], "自动（连上素材后显示）")

    def test_invalid_rejected(self):
        with self.assertRaises(RuntimeError):
            self.ck2.resolve_ck2_auto("7", "auto")
        with self.assertRaises(RuntimeError):
            self.ck2.resolve_ck2_auto("auto", "maybe")


class TestWiring(unittest.TestCase):
    def test_bridge_method_registered_readonly(self):
        text = read(os.path.join("bridge", "mattebox_bridge.py"))
        self.assertIn('"corridorKeyAuto": do_corridor_key_auto', text)
        readonly = text[text.index("READONLY_METHODS"):]
        self.assertIn('"corridorKeyAuto"', readonly)
        auto = read(os.path.join("bridge", "corridorkey_auto.py"))
        # 桥不另算一套：转发 runner 同一解析函数。
        self.assertIn("resolve_ck2_auto", auto)
        self.assertIn("ck2_runner.py", auto)

    def test_runner_uses_resolver(self):
        text = read(os.path.join(
            "modules", "modelzoo", "ck2_runner.py"))
        self.assertIn("resolve_ck2_auto(", text)
        self.assertIn("auto_resolved_chunk=%d", text)
        # 不再开 vendor auto_vram（解析值即实际值）。
        self.assertIn("_auto_vram = False", text)

    def test_cpp_panel_and_workspace(self):
        panel = read(os.path.join(
            "ui_runtime", "cpp", "ui", "nodes",
            "node_param_panel.cpp"))
        self.assertIn("setCorridorKeyAuto", panel)
        self.assertIn("time_label", panel)
        self.assertIn("low_label", panel)
        workspace = read(os.path.join(
            "ui_runtime", "cpp", "ui", "nodes",
            "node_workspace.cpp"))
        self.assertIn("requestCorridorKeyAuto", workspace)
        self.assertIn('"corridorKeyAuto"', workspace)
        # 客户端查询白名单也要登记：漏了 sendQueryRequest 回 -1，
        # 面板永远刷不出具体值（2026-12-23 GUI 实测抓到）。
        client = read(os.path.join(
            "ui_runtime", "cpp", "runtime",
            "mattebox_bridge_client.cpp"))
        queries = client[client.index("kQueries"):]
        self.assertIn('"corridorKeyAuto"', queries)
        self.assertIn('"copycatInfo"', queries)
        # 导入节点稀疏输出无 files：查询要带 source 宽高，
        # 不然首帧路径为空、面板永远「连上素材后显示」。
        self.assertIn('QStringLiteral("width"), sourceWidth', workspace)
        self.assertIn('QStringLiteral("source")', workspace)
        types = read(os.path.join(
            "ui_runtime", "cpp", "ui", "nodes", "node_types.h"))
        self.assertIn("自动（当前 N 帧）", types)


if __name__ == "__main__":
    unittest.main()
