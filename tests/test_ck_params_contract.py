# -*- coding: utf-8 -*-
"""CorridorKey 参数补全契约（2026-12-23）。

覆盖：ck2_runner 参数校验/默认值=补全前行为、输出变换纯函数、
despill 蓝幕公式、桥 DEFAULTS 与已知键、model_nodes 透传白名单、
C++ 面板参数键齐全、vendor 内部分辨率 resize 补丁在位。
真机逐参数生效证据见 project_notes/ckparams20261223 报告。
"""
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


NEW_KEYS = [
    "time_awareness", "low_gpu_memory", "internal_resolution",
    "use_alpha_hint", "hint_frames", "hint_reference_frame",
    "hint_quality", "internal_hint_strength", "carry_hint",
    "despill_color", "output_mode", "linearize_output",
    "original_passthrough",
]


class TestCk2Validate(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.ck2 = load("ck2_runner", os.path.join(
            "modules", "modelzoo", "ck2_runner.py"))
        # _validate_payload 需要真实文件：用本测试文件凑帧。
        cls.frame = os.path.abspath(__file__)

    def validate(self, params):
        return self.ck2._validate_payload({
            "model_id": "corridorkey_v2",
            "image_files": [self.frame],
            "mask_files": [],
            "out_dir": os.path.join(HERE, "_ck_params_out"),
            "params": params,
        })

    def test_defaults_equal_pre_change_behaviour(self):
        cfg = self.validate({})
        self.assertEqual(cfg["despill_strength"], 0.5)
        self.assertEqual(cfg["hint_quality"], 0.95)
        self.assertTrue(cfg["auto_despeckle"])
        self.assertEqual(cfg["despeckle_size"], 400)
        self.assertEqual(cfg["time_awareness"], "auto")
        self.assertEqual(cfg["low_gpu_memory"], "auto")
        self.assertEqual(cfg["internal_resolution"], 1.0)
        self.assertEqual(cfg["internal_hint_strength"], 0.95)
        self.assertTrue(cfg["carry_hint"])
        self.assertEqual(cfg["despill_color"], "auto")
        self.assertEqual(cfg["output_mode"], "straight")
        self.assertFalse(cfg["linearize_output"])
        self.assertFalse(cfg["original_passthrough"])
        self.assertFalse(cfg["input_is_linear"])

    def test_new_params_pass_through(self):
        cfg = self.validate({
            "time_awareness": "8", "low_gpu_memory": "on",
            "internal_resolution": "0.5", "hint_quality": 0.75,
            "internal_hint_strength": 0.3, "carry_hint": False,
            "despill_color": "blue", "output_mode": "premultiplied",
            "linearize_output": True, "original_passthrough": True,
            "input_is_linear": True,
        })
        self.assertEqual(cfg["time_awareness"], "8")
        self.assertEqual(cfg["low_gpu_memory"], "on")
        self.assertEqual(cfg["internal_resolution"], 0.5)
        self.assertEqual(cfg["hint_quality"], 0.75)
        self.assertEqual(cfg["internal_hint_strength"], 0.3)
        self.assertFalse(cfg["carry_hint"])
        self.assertEqual(cfg["despill_color"], "blue")
        self.assertEqual(cfg["output_mode"], "premultiplied")
        self.assertTrue(cfg["linearize_output"])
        self.assertTrue(cfg["original_passthrough"])
        self.assertTrue(cfg["input_is_linear"])

    def test_numeric_enum_forms_accepted(self):
        cfg = self.validate({"time_awareness": 4,
                             "internal_resolution": 0.25,
                             "low_gpu_memory": False})
        self.assertEqual(cfg["time_awareness"], "4")
        self.assertEqual(cfg["internal_resolution"], 0.25)
        self.assertEqual(cfg["low_gpu_memory"], "off")

    def test_invalid_values_rejected_in_chinese(self):
        for params in ({"time_awareness": "7"},
                       {"low_gpu_memory": "maybe"},
                       {"internal_resolution": "0.6"},
                       {"despill_color": "red"},
                       {"output_mode": "checker"},
                       {"carry_hint": "yes"},
                       {"hint_quality": 1.5},
                       {"internal_hint_strength": -0.1}):
            with self.assertRaises(RuntimeError, msg=str(params)):
                self.validate(params)


class TestOutputTransform(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.ck2 = load("ck2_runner", os.path.join(
            "modules", "modelzoo", "ck2_runner.py"))
        import numpy as np
        cls.np = np
        cls.rgb = np.array([[[0.8, 0.4, 0.2], [0.1, 0.9, 0.3]]],
                           dtype=np.float32)
        cls.alpha = np.array([[1.0, 0.5]], dtype=np.float32)
        cls.original = np.array([[[0.0, 1.0, 0.0], [1.0, 0.0, 1.0]]],
                                dtype=np.float32)

    def test_default_is_identity(self):
        out = self.ck2._apply_output(
            self.rgb, None, None, "straight", False, False)
        self.np.testing.assert_array_equal(out, self.rgb)

    def test_premultiplied_and_matte_and_original(self):
        out = self.ck2._apply_output(
            self.rgb, self.alpha, None, "premultiplied", False, False)
        self.np.testing.assert_allclose(
            out[0, 1], self.rgb[0, 1] * 0.5, atol=1e-6)
        out = self.ck2._apply_output(
            self.rgb, self.alpha, None, "matte", False, False)
        self.np.testing.assert_allclose(out[0, 1], [0.5, 0.5, 0.5])
        out = self.ck2._apply_output(
            self.rgb, None, self.original, "original", False, False)
        self.np.testing.assert_array_equal(out, self.original)

    def test_passthrough_only_above_095(self):
        out = self.ck2._apply_output(
            self.rgb, self.alpha, self.original, "straight", False, True)
        self.np.testing.assert_array_equal(out[0, 0], self.original[0, 0])
        self.np.testing.assert_array_equal(out[0, 1], self.rgb[0, 1])

    def test_linearize_darkens_midtones(self):
        out = self.ck2._apply_output(
            self.rgb, None, None, "straight", True, False)
        self.assertLess(float(out[0, 0, 1]), 0.4)
        self.assertAlmostEqual(float(out[0, 0, 1]), 0.1329, places=3)

    def test_despill_blue_symmetric(self):
        rgb = self.np.array([[[0.2, 0.2, 0.9]]], dtype=self.np.float32)
        out = self.ck2._despill(rgb, 1.0, "blue")
        self.np.testing.assert_allclose(out[0, 0], [0.55, 0.55, 0.2],
                                        atol=1e-6)
        green = self.np.array([[[0.2, 0.9, 0.2]]], dtype=self.np.float32)
        out = self.ck2._despill(green, 1.0, "green")
        self.np.testing.assert_allclose(out[0, 0], [0.55, 0.2, 0.55],
                                        atol=1e-6)
        # auto 已在 state 解析为 green；旧 _despill_green 保持等价。
        self.np.testing.assert_array_equal(
            self.ck2._despill_green(green, 0.5),
            self.ck2._despill(green, 0.5, "green"))


class TestWiring(unittest.TestCase):
    def test_bridge_defaults_and_known_keys(self):
        sys.path.insert(0, os.path.join(CODE, "bridge"))
        try:
            common = load("common", os.path.join("bridge", "common.py"))
        finally:
            sys.path.pop(0)
        defaults = common.DEFAULTS["corridorkey"]
        for key in NEW_KEYS:
            self.assertIn(key, defaults, key)
            self.assertIn(key, common.KNOWN_NODE_PARAM_KEYS, key)
        self.assertEqual(defaults["time_awareness"], "auto")
        self.assertEqual(defaults["hint_quality"], 0.95)
        # 2026-12-23 新节点去小岛默认关；runner 缺键 fallback 仍 True 保旧工程
        self.assertFalse(defaults["auto_despeckle"])

    def test_model_nodes_whitelist(self):
        text = read(os.path.join("bridge", "model_nodes.py"))
        for key in NEW_KEYS:
            if key in ("use_alpha_hint", "hint_frames",
                       "hint_reference_frame"):
                continue  # 桥层处理，不进 runner
            self.assertIn('"%s"' % key, text, key)
        self.assertIn('"input_is_linear"', text)

    def test_matte_tasks_handles_hint_selection(self):
        text = read(os.path.join("bridge", "matte_tasks.py"))
        for key in NEW_KEYS:
            self.assertIn(key, text, key)

    def test_cpp_panel_keys(self):
        text = read(os.path.join(
            "ui_runtime", "cpp", "ui", "nodes", "node_types.h"))
        start = text.index("corridorKeyParams()")
        end = text.index("refineParams()", start)
        panel = text[start:end]
        for key in NEW_KEYS + ["model", "image_size", "input_is_linear",
                               "despill_strength", "auto_despeckle",
                               "despeckle_size"]:
            self.assertIn('"%s"' % key, panel, key)
        for label in ("Time Awareness", "Low GPU Memory",
                      "Internal Resolution", "Alpha Hint Strength",
                      "Internal Hint Strength", "Despill Color",
                      "Despill Amount", "Linearize Output",
                      "Original Image Passthrough", "Input is Linear",
                      "Hint Frames", "Reference Frame"):
            self.assertIn(label, panel, label)

    def test_vendor_internal_resolution_patch(self):
        text = read(os.path.join(
            "modules", "modelzoo", "ck2_vendor", "corridorkey",
            "runtime.py"))
        self.assertIn("ckparams", text)
        self.assertIn("F.interpolate", text)

    def test_ck1_runner_output_params(self):
        text = read(os.path.join("modules", "corridorkey", "runner.py"))
        for key in ("output_mode", "linearize_output",
                    "original_passthrough"):
            self.assertIn(key, text, key)


if __name__ == "__main__":
    unittest.main()
