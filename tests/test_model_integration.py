# -*- coding: utf-8 -*-
"""2026-12-18 模型接入契约测试：新节点/新桥方法/rel_path/可选蒙版口。

钉住三处名单一致（C++ 注册表、桥 METHODS、project_io KNOWN_NODE_TYPES），
和硬要求：不需要粗蒙版的模型蒙版口 optional、每节点导出入口存在、
视口点空白不黑屏的逻辑在 workspace 里。
"""
import os
import sys
import unittest

ROOT = os.path.join(os.path.dirname(__file__), "..")
sys.path.insert(0, os.path.join(ROOT, "bridge"))


def read(*parts):
    with open(os.path.join(ROOT, *parts), encoding="utf-8") as fh:
        return fh.read()


class TestCatalogRelPath(unittest.TestCase):
    def test_new_models_have_rel_path(self):
        from models_catalog import MODELS, by_id
        for model_id in ("corridorkey_v2", "matanyone_e", "sam2matting_tiny",
                         "sam2matting_base_plus", "sam2matting_sam3",
                         "mam2_approx", "auto_birefnet", "auto_rvm",
                         "bmv2_mobilenetv2", "bmv2_resnet50",
                         "pixelmatte_prx7b", "pixelmatte_hidream8b",
                         "lama", "powerpaint_v2_1", "inspyrenet"):
            self.assertIsNotNone(by_id(model_id), model_id)
            self.assertTrue(by_id(model_id).get("rel_path"), model_id)
        self.assertEqual(len(MODELS), 40)  # 2026-12-22 +HiDream

    def test_model_path_uses_rel_path(self):
        from common import MODELS_DIR, model_path
        from models_catalog import by_id
        path = model_path(by_id("auto_rvm"))
        self.assertTrue(path.endswith(os.path.join("RVM", "rvm_mobilenetv3.pth")))
        self.assertTrue(path.startswith(MODELS_DIR))

    def test_inspyrenet_unsupported(self):
        from common import model_supported
        from models_catalog import by_id
        self.assertFalse(model_supported(by_id("inspyrenet")))
        self.assertTrue(model_supported(by_id("corridorkey_v2")))
        self.assertTrue(model_supported(by_id("auto_rvm")))

    def test_default_refine_model_installed_id(self):
        from common import DEFAULTS
        self.assertEqual(DEFAULTS["vitmatte"]["model"], "vitmatte_base_hf")


class TestBridgeMethods(unittest.TestCase):
    def test_model_node_registered_long(self):
        bridge = read("bridge", "mattebox_bridge.py")
        self.assertIn('"modelNode": do_model_node', bridge)
        task = read("bridge", "task_control.py")
        self.assertIn('"modelNode"', task)

    def test_project_io_known_types(self):
        from project_io import KNOWN_NODE_TYPES
        self.assertIn("autoMatte", KNOWN_NODE_TYPES)
        self.assertIn("refFrame", KNOWN_NODE_TYPES)
        self.assertIn("inpaint", KNOWN_NODE_TYPES)


class TestCppContract(unittest.TestCase):
    def test_new_nodes_registered(self):
        types = read("ui_runtime", "cpp", "ui", "nodes", "node_types.h") \
            if os.path.isfile(os.path.join(
                ROOT, "ui_runtime", "cpp", "ui", "nodes", "node_types.h")) \
            else read("cppnodes", "node_types.h")
        self.assertIn('QStringLiteral("autoMatte")', types)
        self.assertIn('QStringLiteral("refFrame")', types)
        self.assertIn("参考单帧抠图", types)
        self.assertIn('QStringLiteral("inpaint")', types)
        self.assertIn('QStringLiteral("modelNode")', types)
        # refine 默认模型是已装的目录版
        self.assertIn('"vitmatte_base_hf"', types)

    def test_optional_mask_ports(self):
        types = read("ui_runtime", "cpp", "ui", "nodes", "node_types.h") \
            if os.path.isfile(os.path.join(
                ROOT, "ui_runtime", "cpp", "ui", "nodes", "node_types.h")) \
            else read("cppnodes", "node_types.h")
        # matte/corridorkey/refine 蒙版口 optional=true（不强行连粗蒙版）
        self.assertIn('inPort("mask", "粗选蒙版", PortType::Mask, '
                      '"mask", true,', types)
        self.assertIn('"mask",\n                 true,', types)

    def test_per_node_export_entry(self):
        panel = read("ui_runtime", "cpp", "ui", "nodes",
                     "node_param_panel.cpp") \
            if os.path.isfile(os.path.join(
                ROOT, "ui_runtime", "cpp", "ui", "nodes",
                "node_param_panel.cpp")) \
            else read("cppnodes", "node_param_panel.cpp")
        self.assertIn("exportNodeRequested", panel)
        # 锁定（有任务在跑）时点导出要有状态提示，不能静默没反应
        self.assertIn("等它结束再导出本节点", panel)
        runner = read("ui_runtime", "cpp", "ui", "nodes", "node_runner.cpp") \
            if os.path.isfile(os.path.join(
                ROOT, "ui_runtime", "cpp", "ui", "nodes", "node_runner.cpp")) \
            else read("cppnodes", "node_runner.cpp")
        self.assertIn("exportNodeOutputs", runner)

    def test_viewer_sticky_on_deselect(self):
        ws = read("ui_runtime", "cpp", "ui", "nodes", "node_workspace.cpp") \
            if os.path.isfile(os.path.join(
                ROOT, "ui_runtime", "cpp", "ui", "nodes",
                "node_workspace.cpp")) \
            else read("cppnodes", "node_workspace.cpp")
        self.assertIn("点空白取消选中：画面一直显示最后选中", ws)


if __name__ == "__main__":
    unittest.main()
