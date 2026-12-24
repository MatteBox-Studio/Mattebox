# -*- coding: utf-8 -*-
"""精修节点多模型接入测试（不需要 GPU / 真权重）。

覆盖：目录型权重（HF transformers 目录）的目录校验、模型支持表、
精修节点模型归属拦截、payload 带上 model_id/family、架构识别，
以及有 torch 时 MEMatte 权重能零缺键/零多余键装进内置结构。
真推理冒烟（GPU）不在单测里跑，见 dev 脚本/说明。
"""
import importlib.util
import json
import os
import struct
import sys
import tempfile
import unittest
from unittest import mock

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
sys.path.insert(0, os.path.join(ROOT, "bridge"))
sys.path.insert(0, os.path.join(ROOT, "modules", "vitmatte"))

import common  # noqa: E402
import matte_tasks  # noqa: E402
import model_backends  # noqa: E402
from common import BridgeError, model_supported, require_model  # noqa: E402
from download_manager import check_installed, installed_bytes  # noqa: E402
from models_catalog import by_id  # noqa: E402

DIR_MODELS = ("vitmatte_base_hf", "birefnet_hf", "birefnet_hr_matting",
              "lucida")


def _write(path, data):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "wb") as handle:
        handle.write(data)


def _safetensors_bytes(payload=b"{}"):
    return struct.pack("<Q", len(payload)) + payload + b"\x00" * 16


class TestRefineCatalog(unittest.TestCase):
    def test_dir_rows_are_supported_and_documented(self):
        for model_id in DIR_MODELS:
            model = by_id(model_id)
            self.assertIsNotNone(model, model_id)
            self.assertEqual(model["module"], "vitmatte")
            self.assertTrue(model["dir"], model_id)
            self.assertTrue(model_supported(model), model_id)
            self.assertIn(model["family"], ("vitmatte", "birefnet"), model_id)
            self.assertTrue(model.get("manual_url", "").startswith("http"),
                            model_id)
            self.assertTrue(model.get("source_note"), model_id)
            self.assertFalse(model.get("gated"), model_id)

    def test_mematte_supported_but_unverified_vitb_not_claimed(self):
        self.assertTrue(model_supported(by_id("mematte_vits")))
        self.assertFalse(model_supported(by_id("mematte_vitb")))
        # 旧的单文件 .pth 版 BiRefNet 不在当前加载器能力里，不假装能跑。
        self.assertFalse(model_supported(by_id("birefnet")))

    def test_wrong_module_model_rejected_by_node(self):
        with mock.patch.object(matte_tasks, "require_module"):
            with self.assertRaises(BridgeError) as ctx:
                matte_tasks.do_vitmatte_refine({"model": "matanyone2"})
        self.assertEqual(ctx.exception.code, "MODEL_UNSUPPORTED")
        self.assertIn("ViTMatte-B", ctx.exception.message)

    def test_non_string_model_rejected(self):
        with self.assertRaises(BridgeError) as ctx:
            matte_tasks.do_vitmatte_refine({"model": 123})
        self.assertEqual(ctx.exception.code, "MODEL_UNKNOWN")

    def test_payload_carries_model_id_and_family(self):
        captured = {}

        def fake_runner(module, payload, **_kw):
            captured["payload"] = payload
            return {"ok": True}

        with mock.patch.object(matte_tasks, "require_module"), \
                mock.patch.object(matte_tasks, "run_runner", fake_runner):
            matte_tasks.do_vitmatte_refine(
                {"model": "vitmatte_base_hf", "image": "missing.png"})
        self.assertEqual(captured["payload"]["model_id"],
                         "vitmatte_base_hf")
        self.assertEqual(captured["payload"]["model_family"], "vitmatte")
        self.assertTrue(captured["payload"]["model_path"].endswith(
            "ViTMatte-B"))


class TestDirInstalledCheck(unittest.TestCase):
    def test_vitmatte_dir_layout_and_messages(self):
        model = dict(by_id("vitmatte_base_hf"), size_mb=None)
        with tempfile.TemporaryDirectory() as tmp:
            dest = os.path.join(tmp, "vitmatte", "ViTMatte-B")
            self.assertEqual(check_installed(model, dest),
                             (False, "还没下载"))
            _write(os.path.join(dest, "config.json"), b"{}")
            ok, why = check_installed(model, dest)
            self.assertFalse(ok)
            self.assertIn("preprocessor_config.json", why)
            _write(os.path.join(dest, "preprocessor_config.json"), b"{}")
            _write(os.path.join(dest, "pytorch_model.bin"),
                   b"\x80\x02" + b"\x00" * 32)
            ok, why = check_installed(model, dest)
            self.assertTrue(ok, why)
            # 权重文件头被换成网页内容 → 拒绝
            _write(os.path.join(dest, "pytorch_model.bin"),
                   b"<html>not a weight</html>")
            ok, why = check_installed(model, dest)
            self.assertFalse(ok)
            self.assertIn("网页", why)
            self.assertEqual(
                installed_bytes(model, dest),
                len(b"{}") + len(b"{}") + len(b"<html>not a weight</html>"))

    def test_birefnet_dir_requires_code_and_valid_safetensors(self):
        model = dict(by_id("birefnet_hf"), size_mb=None)
        with tempfile.TemporaryDirectory() as tmp:
            dest = os.path.join(tmp, "vitmatte", "BiRefNet")
            for name in ("config.json", "birefnet.py",
                         "BiRefNet_config.py"):
                _write(os.path.join(dest, name), b"x")
            ok, why = check_installed(model, dest)
            self.assertFalse(ok)
            self.assertIn("权重文件", why)
            _write(os.path.join(dest, "model.safetensors"),
                   _safetensors_bytes())
            ok, why = check_installed(model, dest)
            self.assertTrue(ok, why)
            _write(os.path.join(dest, "model.safetensors"), b"broken")
            ok, why = check_installed(model, dest)
            self.assertFalse(ok)
            self.assertIn("safetensors", why)

    def test_hidream_single_file_dir_installed_without_config(self):
        # 2026-12-22 regression: HiDream FP8 is a single safetensors in a
        # dir (no config.json); family layout judged it not installed and
        # the refine dropdown (installed-only) hid it.
        model = dict(by_id("pixelmatte_hidream8b"), size_mb=None)
        with tempfile.TemporaryDirectory() as tmp:
            dest = os.path.join(tmp, "PixelMatte-HiDream-8B-FP8")
            _write(os.path.join(
                dest, "pixelmatte_hidream_8b_fp8.safetensors"),
                _safetensors_bytes())
            ok, why = check_installed(model, dest)
            self.assertTrue(ok, why)

    def test_size_mismatch_rejected_for_dir(self):
        model = dict(by_id("vitmatte_base_hf"), size_mb=387)
        with tempfile.TemporaryDirectory() as tmp:
            dest = os.path.join(tmp, "vitmatte", "ViTMatte-B")
            _write(os.path.join(dest, "config.json"), b"{}")
            _write(os.path.join(dest, "preprocessor_config.json"), b"{}")
            _write(os.path.join(dest, "pytorch_model.bin"),
                   b"\x80\x02" + b"\x00" * 32)
            ok, why = check_installed(model, dest)
            self.assertFalse(ok)
            self.assertIn("大小不对", why)

    def test_require_model_reports_missing_dir_and_missing_file(self):
        with tempfile.TemporaryDirectory() as tmp:
            with mock.patch.object(common, "MODELS_DIR", tmp):
                with self.assertRaises(BridgeError) as ctx:
                    require_model("vitmatte_base_hf")
                self.assertEqual(ctx.exception.code, "MODEL_NOT_INSTALLED")
                self.assertIn("目录", ctx.exception.message)
                _write(os.path.join(tmp, "vitmatte", "BiRefNet",
                                    "config.json"), b"{}")
                with self.assertRaises(BridgeError) as ctx:
                    require_model("birefnet_hf")
                self.assertEqual(ctx.exception.code, "MODEL_CORRUPT")
                self.assertIn("birefnet.py", ctx.exception.message)


class TestArchitectureDetection(unittest.TestCase):
    def test_detect_by_file_name(self):
        self.assertEqual(
            model_backends.detect_architecture("x/ViTMatte_B_DIS.pth"),
            "vitmatte")
        self.assertEqual(
            model_backends.detect_architecture("x/mam2_matter.pth"),
            "mematte")
        self.assertEqual(
            model_backends.detect_architecture("x/something.pth"), "")

    def test_detect_by_directory_config(self):
        with tempfile.TemporaryDirectory() as tmp:
            vit = os.path.join(tmp, "ViTMatte-B")
            _write(os.path.join(vit, "config.json"),
                   json.dumps({"model_type": "vitmatte"}).encode("utf-8"))
            self.assertEqual(model_backends.detect_architecture(vit),
                             "vitmatte")
            bi = os.path.join(tmp, "Lucida")
            _write(os.path.join(bi, "config.json"),
                   json.dumps({"architectures": ["BiRefNet"]}).encode("utf-8"))
            self.assertEqual(model_backends.detect_architecture(bi),
                             "birefnet")
            other = os.path.join(tmp, "Other")
            _write(os.path.join(other, "config.json"), b"{}")
            self.assertEqual(model_backends.detect_architecture(other), "")

    def test_refine_alpha_rejects_unknown_weight(self):
        with tempfile.TemporaryDirectory() as tmp:
            path = os.path.join(tmp, "mystery.pth")
            _write(path, b"\x80\x02")
            with self.assertRaises(model_backends.ModelError) as ctx:
                model_backends.refine_alpha(path, "", "", None, None)
            self.assertIn("认不出", str(ctx.exception))


@unittest.skipUnless(importlib.util.find_spec("torch") is not None,
                     "当前 Python 没装 torch，跳过权重加载核对")
class TestMematteWeights(unittest.TestCase):
    def test_mematte_vits_loads_without_missing_keys(self):
        import torch
        from mematte import build_mematte_vits
        path = os.path.join(ROOT, "models", "vitmatte", "mam2_matter.pth")
        if not os.path.isfile(path):
            self.skipTest("本机没有 mam2_matter.pth 权重")
        model = build_mematte_vits()
        ckpt = torch.load(path, map_location="cpu", weights_only=True)
        state = ckpt["model"]
        missing, unexpected = model.load_state_dict(state, strict=False)
        self.assertEqual(missing, [])
        self.assertEqual(unexpected, [])
        self.assertGreater(sum(p.numel() for p in model.parameters()), 29_000_000)


if __name__ == "__main__":
    unittest.main()


class TestPixelMatteFp8Only(unittest.TestCase):
    """2026-12-22: PRX bf16/int8 档移除，下拉单独列 FP8 条目。"""

    def test_prx_entry_is_fp8_single_file(self):
        model = by_id("pixelmatte_prx7b")
        self.assertIn("FP8", model["name"])
        self.assertEqual(model["rel_path"], "PixelMatte-PRX-7B-FP8")
        self.assertEqual(model["weight_file"],
                         "pixelmatte_prx_7b_fp8.safetensors")
        model = dict(model, size_mb=None)
        with tempfile.TemporaryDirectory() as tmp:
            dest = os.path.join(tmp, "PixelMatte-PRX-7B-FP8")
            _write(os.path.join(
                dest, "pixelmatte_prx_7b_fp8.safetensors"),
                _safetensors_bytes())
            ok, why = check_installed(model, dest)
            self.assertTrue(ok, why)

    def test_old_precision_param_migrates_not_crashes(self):
        # 旧工程 pixel_precision=bf16/int8、pixel_int8=true 不报错，
        # runner 侧强制 FP8 + 迁移警告（见 pixelmatte._validate）。
        sys.path.insert(0, os.path.join(ROOT, "modules", "modelzoo"))
        import pixelmatte
        for params in ({"pixel_precision": "bf16"},
                       {"pixel_precision": "int8"},
                       {"pixel_int8": True}):
            cfg = pixelmatte._validate({
                "model_id": "pixelmatte_prx7b",
                "model_path": tempfile.gettempdir(),
                "image_files": [__file__], "mask_files": [],
                "out_dir": tempfile.gettempdir(), "params": params})
            self.assertEqual(cfg["precision"], "fp8")
            self.assertIn("已移除", cfg["migration_warning"])


class TestOuterDilatePerModel(unittest.TestCase):
    """2026-12-22: 外扩按模型默认，手动值/旧工程值不被覆盖。"""

    def _read(self, *parts):
        with open(os.path.join(ROOT, *parts), encoding="utf-8") as fh:
            return fh.read()

    def test_model_default_mapping(self):
        graph = self._read("ui_runtime", "cpp", "ui", "nodes",
                           "graph_model.cpp")
        self.assertIn("pixelmatte_prx7b", graph)
        self.assertIn("pixelmatte_hidream8b", graph)
        self.assertIn("? 50", graph)
        self.assertIn(": 30;", graph)
        types = self._read("ui_runtime", "cpp", "ui", "nodes",
                           "node_types.h")
        self.assertIn('pInt("outer_dilate", "外扩", "精修", 30, 0, 64',
                      types)
        self.assertIn("ViTMatte-B 30", types)
        self.assertIn("FP8 50", types)

    def test_manual_value_not_overwritten(self):
        graph = self._read("ui_runtime", "cpp", "ui", "nodes",
                           "graph_model.cpp")
        self.assertIn('key == QStringLiteral("outer_dilate")', graph)
        self.assertIn("outer_dilate_manual", graph)
        self.assertIn(".toBool(false)", graph)

    def test_saved_project_value_preserved(self):
        graph = self._read("ui_runtime", "cpp", "ui", "nodes",
                           "graph_model.cpp")
        self.assertIn(
            'saved.contains(QStringLiteral("outer_dilate"))', graph)
        # 桥层认得隐藏标记，不报未知参数警告。
        common = self._read("bridge", "common.py")
        self.assertIn('"outer_dilate_manual"', common)
