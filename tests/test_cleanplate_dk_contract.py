# -*- coding: utf-8 -*-
"""清洁板吸色 + DK 节点接线契约（2026-12-20）。

钉住界面层接线：清洁板/DK 有吸管+框选吸色工具、吸色写
bg_r/g/b 并触发单帧预览、DK 注册表/桥方法/预览白名单/
工程端口四处一致、清洁板品红口成对。桥级测试看不见这些
断线（2026-12-19 教训），所以用文本契约钉住。
"""
import os
import unittest

ROOT = os.path.join(os.path.dirname(__file__), "..")


def read(*parts):
    with open(os.path.join(ROOT, *parts), encoding="utf-8") as fh:
        return fh.read()


def nodes(name):
    return read("ui_runtime", "cpp", "ui", "nodes", name)


class TestCleanPlateDkContract(unittest.TestCase):
    def test_registry(self):
        types = nodes("node_types.h")
        self.assertIn('QStringLiteral("deltaKeyer")', types)
        self.assertIn('QStringLiteral("cleanplate")', types)
        self.assertIn("清洁板（Clean Plate）", types)
        self.assertIn("DK 抠像（Delta Keyer）", types)
        # 背景色参数不再是 JSON 文本框
        self.assertNotIn('"sample_colors"', types)
        for key in ('"bg_r"', '"bg_g"', '"bg_b"', '"threshold_low"',
                    '"threshold_high"', '"lock_picking"', '"gain"',
                    '"balance"', '"clean_plate"'):
            self.assertIn(key, types)
        # 品红清洁板口成对：清洁板输出与 DK 输入同为
        # reference 角色（2026-12-20 参考图统一品红）
        self.assertIn('outPortRole("image", "清洁板", PortType::Image, '
                      '"reference"', types)
        self.assertIn('"clean_plate", "清洁板（Clean Plate）"', types)

    def test_eyedropper_wiring(self):
        tools = nodes("node_workspace_tools.cpp")
        self.assertIn("applySampleColor", tools)
        self.assertIn("onEyedropperPicked", tools)
        self.assertIn('QStringLiteral("bg_r")', tools)
        self.assertIn("scheduleNodePreview()", tools)
        self.assertIn("框选吸色", tools)
        workspace = nodes("node_workspace.cpp")
        self.assertIn("&NodeWorkspace::onEyedropperPicked", workspace)
        self.assertIn("m_viewerSourceImage", workspace)

    def test_bridge_and_project(self):
        bridge = read("bridge", "mattebox_bridge.py")
        self.assertIn('"deltaKeyer"', bridge)
        self.assertIn("NODE_PREVIEW_METHODS", bridge)
        project = read("bridge", "project_io.py")
        self.assertIn('"deltaKeyer"', project)
        self.assertIn('"clean_plate"', project)
        runner = nodes("node_runner.cpp")
        self.assertIn('node.typeId == "deltaKeyer"', runner)
        self.assertIn('"clean_plate_pattern"', runner)

    def test_param_panel_swatch(self):
        panel = nodes("node_param_panel.cpp")
        self.assertIn("当前背景色 RGB", panel)
        self.assertIn("setColorSwatch(bg)", panel)


if __name__ == "__main__":
    unittest.main()


class TestDeltaKeyerAutoWire(unittest.TestCase):
    def test_add_dk_wires_parallel_to_clean_plate(self):
        ops = read("ui_runtime/cpp/ui/nodes/node_canvas_ops.cpp")
        self.assertIn("wireDeltaKeyerToCleanPlate", ops)
        self.assertIn('QStringLiteral("clean_plate")', ops)
