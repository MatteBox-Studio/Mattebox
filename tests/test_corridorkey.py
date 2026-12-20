# -*- coding: utf-8 -*-
"""CorridorKey 节点测试：目录行、桥校验/对齐/切序列、后处理数值、
工程存读新节点。真推理要 torch+权重，本机没有就不假装跑过——
这里只钉能钉的：缺模块/缺模型诚实报错、假 runner 产出校验、
despill/despeckle 手算值。
"""
import os
import sys
import tempfile
import unittest
from unittest import mock

sys.path.insert(0, os.path.join(os.path.dirname(__file__), "..", "bridge"))
# 注意：不要把 modules/corridorkey 塞进 sys.path——里面有 runner.py，
# 会和 vitmatte 的 runner 同名冲突（别的测试 import runner 会拿错）。
# 后处理模块按文件路径加载。
import importlib.util as _ilu  # noqa: E402
_spec = _ilu.spec_from_file_location(
    "corridorkey_post",
    os.path.join(os.path.dirname(__file__), "..", "modules",
                 "corridorkey", "corridorkey_post.py"))
corridorkey_post = _ilu.module_from_spec(_spec)
_spec.loader.exec_module(corridorkey_post)

import common  # noqa: E402
import matte_tasks  # noqa: E402
from common import BridgeError, model_supported  # noqa: E402
from models_catalog import by_id  # noqa: E402
from project_io import do_load_project, do_save_project  # noqa: E402

from PIL import Image  # noqa: E402


def mkframes(directory, numbers, prefix="frame", size=(16, 12),
             color=(0, 200, 0)):
    os.makedirs(directory, exist_ok=True)
    paths = []
    for n in numbers:
        path = os.path.join(directory, "%s_%04d.png" % (prefix, n))
        Image.new("RGB", size, color).save(path)
        paths.append(path)
    return paths


class TestCatalogRows(unittest.TestCase):
    def test_green_blue_rows(self):
        green = by_id("corridorkey_green")
        blue = by_id("corridorkey_blue")
        for model, repo, sha in (
                (green, "CorridorKey_v1.0",
                 "74d614f7d92fc559a118c30a7deadedc3cacd8ef83dcb85a030d0bed7af8b20b"),
                (blue, "CorridorKeyBlue_1.0",
                 "43bc5f6a08a9e5effe5d633d0d84bb0aff91037b35ab85d16cd812b38c5cac23")):
            self.assertEqual(model["module"], "corridorkey")
            self.assertEqual(model["family"], "corridorkey")
            # 实测 398,849,256 字节 = 398.85MB（十进制）。
            self.assertEqual(model["size_mb"], 398.85)
            self.assertEqual(model["sha256"], sha)
            self.assertIn("nikopueringer/" + repo, model["url"])
            self.assertTrue(model["mirror_url"].startswith(
                "https://hf-mirror.com/nikopueringer/" + repo))
            self.assertIn("非商用", model["remark"])
            self.assertTrue(model_supported(model))
        self.assertTrue(green["recommended"])
        self.assertFalse(blue["recommended"])


class TestBridgeTask(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.mkdtemp(prefix="mb-ck-")
        self.img_dir = os.path.join(self.tmp, "img")
        self.mask_dir = os.path.join(self.tmp, "mask")
        self.out = os.path.join(self.tmp, "out")
        mkframes(self.img_dir, [0, 1, 2])
        mkframes(self.mask_dir, [0, 1, 2], prefix="mask",
                 color=(255, 255, 255))
        self.params = {
            "image_pattern": self.img_dir + "/frame_%04d.png",
            "mask_pattern": self.mask_dir + "/mask_%04d.png",
            "out_dir": self.out,
        }

    def test_param_validation_before_module(self):
        for bad in ({"despill_strength": 2}, {"image_size": 999},
                    {"image_size": "banana"}, {"despeckle_size": -1},
                    {"auto_despeckle": "banana"},
                    {"effect_mask_pattern": "/x/effect_%04d.png"},
                    {"start_frame": 2, "end_frame": 1}):
            with self.assertRaises(BridgeError) as cm:
                matte_tasks.do_corridorkey_matte({**self.params, **bad})
            self.assertEqual(cm.exception.code, "PARAM_INVALID", bad)

    def test_missing_module_and_model_codes(self):
        with mock.patch.object(common, "MODULES_DIR", self.tmp):
            with self.assertRaises(BridgeError) as cm:
                matte_tasks.do_corridorkey_matte(self.params)
            self.assertEqual(cm.exception.code, "MODULE_NOT_INSTALLED")
        with mock.patch.object(common, "MODELS_DIR", self.tmp):
            with self.assertRaises(BridgeError) as cm:
                matte_tasks.do_corridorkey_matte(self.params)
            self.assertEqual(cm.exception.code, "MODEL_NOT_INSTALLED")

    def test_wrong_module_model_rejected(self):
        with self.assertRaises(BridgeError) as cm:
            matte_tasks.do_corridorkey_matte(
                {**self.params, "model": "matanyone2"})
        self.assertEqual(cm.exception.code, "MODEL_UNSUPPORTED")

    def test_fake_runner_slice_and_screen_channel(self):
        old = mkframes(self.out, [0, 5], prefix="fg")[0]
        captured = {}

        def fake_runner(module, payload, **_kw):
            captured["module"] = module
            captured["payload"] = payload
            fg = mkframes(self.out, [0, 1], prefix="fg")
            alpha = mkframes(self.out, [0, 1], prefix="alpha")
            return {"ok": True, "fg": fg, "alpha": alpha}

        with mock.patch.object(matte_tasks, "require_module"), \
                mock.patch.object(matte_tasks, "require_model",
                                  return_value=({}, "blue.safetensors")), \
                mock.patch.object(matte_tasks, "run_runner", fake_runner):
            result = matte_tasks.do_corridorkey_matte({
                **self.params, "model": "corridorkey_blue",
                "image_size": "1024", "start_frame": 1, "end_frame": 2})
        self.assertEqual(captured["module"], "corridorkey")
        payload = captured["payload"]
        # 时间线切序列：只跑第 1-2 帧，输出从 0000 重新编号。
        self.assertEqual(len(payload["image_files"]), 2)
        self.assertTrue(payload["image_files"][0].endswith("frame_0001.png"))
        self.assertEqual(payload["screen_channel"], 2)  # 蓝模型去蓝溢色
        self.assertEqual(payload["image_size"], 1024)
        self.assertEqual(len(result["fg"]), 2)
        self.assertFalse(os.path.exists(
            os.path.join(self.out, "fg_0005.png")))  # 旧尾巴清掉
        self.assertTrue(os.path.isfile(old))  # 新结果同名在

    def test_global_window_slices_each_route_by_origin(self):
        # 时间线口按全局帧号发，素材 origin=0、粗蒙版 origin=2（粗选只
        # 跟了后两帧）：两路各切各的，不能拿素材下标套蒙版。
        mkframes(self.img_dir, [3], color=(0, 200, 0))
        mkframes(self.mask_dir, [3], prefix="mask", color=(255, 255, 255))
        captured = {}

        def fake_runner(module, payload, **_kw):
            captured.update(payload)
            fg = mkframes(self.out, [0, 1], prefix="fg")
            alpha = mkframes(self.out, [0, 1], prefix="alpha")
            return {"ok": True, "fg": fg, "alpha": alpha}

        with mock.patch.object(matte_tasks, "require_module"), \
                mock.patch.object(matte_tasks, "require_model",
                                  return_value=({}, "g.safetensors")), \
                mock.patch.object(matte_tasks, "run_runner", fake_runner):
            matte_tasks.do_corridorkey_matte({
                **self.params, "model": "corridorkey_green",
                "timeline_in": 2, "timeline_out": 3,
                "input_origins": {"image": 0, "mask": 2}})
        self.assertEqual([os.path.basename(p)
                          for p in captured["image_files"]],
                         ["frame_0002.png", "frame_0003.png"])
        self.assertEqual([os.path.basename(p)
                          for p in captured["mask_files"]],
                         ["mask_0000.png", "mask_0001.png"])

    def test_sequence_mismatch_keeps_old(self):
        old = mkframes(self.out, [0], prefix="fg")[0]
        mkframes(self.mask_dir, [3], prefix="mask",
                 color=(255, 255, 255))  # 蒙版 4 帧 vs 素材 3 帧
        with mock.patch.object(matte_tasks, "require_module"), \
                mock.patch.object(matte_tasks, "require_model",
                                  return_value=({}, "g.safetensors")), \
                mock.patch.object(matte_tasks, "run_runner") as runner:
            with self.assertRaises(BridgeError) as cm:
                matte_tasks.do_corridorkey_matte(self.params)
            runner.assert_not_called()
        self.assertEqual(cm.exception.code, "SEQUENCE_FRAME_MISMATCH")
        self.assertTrue(os.path.isfile(old))

    def test_frame_number_and_size_mismatch(self):
        # 帧数一样但整体错位一帧。
        os.remove(os.path.join(self.mask_dir, "mask_0000.png"))
        mkframes(self.mask_dir, [3], prefix="mask",
                 color=(255, 255, 255))
        with mock.patch.object(matte_tasks, "require_module"), \
                mock.patch.object(matte_tasks, "require_model",
                                  return_value=({}, "g.safetensors")):
            with self.assertRaises(BridgeError) as cm:
                matte_tasks.do_corridorkey_matte(self.params)
        self.assertEqual(cm.exception.code, "SEQUENCE_FRAME_MISMATCH")
        # 尺寸对不上。
        mkframes(self.mask_dir, [0], prefix="mask", size=(8, 8),
                 color=(255, 255, 255))
        os.remove(os.path.join(self.mask_dir, "mask_0003.png"))
        with mock.patch.object(matte_tasks, "require_module"), \
                mock.patch.object(matte_tasks, "require_model",
                                  return_value=({}, "g.safetensors")):
            with self.assertRaises(BridgeError) as cm:
                matte_tasks.do_corridorkey_matte(self.params)
        self.assertEqual(cm.exception.code, "MASK_VIDEO_SIZE_MISMATCH")


class TestPostProcess(unittest.TestCase):
    def test_despill_hand_computed(self):
        import numpy as np
        despill = corridorkey_post.despill
        green = np.array([[[0.2, 0.8, 0.2]]], dtype=np.float32)
        # limit=(0.2+0.2)/2=0.2，spill=0.6：绿削到 0.2，红蓝各 +0.3。
        out = despill(green, 1.0, screen_channel=1)
        np.testing.assert_allclose(out[0, 0], [0.5, 0.2, 0.5], atol=1e-6)
        out = despill(green, 0.5, screen_channel=1)
        np.testing.assert_allclose(out[0, 0], [0.35, 0.5, 0.35], atol=1e-6)
        blue = np.array([[[0.2, 0.2, 0.8]]], dtype=np.float32)
        out = despill(blue, 1.0, screen_channel=2)
        np.testing.assert_allclose(out[0, 0], [0.5, 0.5, 0.2], atol=1e-6)
        # 无溢色不动、强度 0 不动。
        clean = np.array([[[0.5, 0.4, 0.5]]], dtype=np.float32)
        np.testing.assert_allclose(
            despill(clean, 1.0, 1), clean, atol=1e-6)
        np.testing.assert_allclose(
            despill(green, 0.0, 1), green, atol=1e-6)

    def test_despeckle_removes_island_keeps_body(self):
        import numpy as np
        clean_matte = corridorkey_post.clean_matte
        alpha = np.zeros((120, 120), dtype=np.float32)
        alpha[10:60, 10:60] = 1.0       # 主体 2500px
        alpha[100:105, 100:105] = 1.0   # 小岛 25px，离主体远
        cleaned = clean_matte(alpha, area_threshold=400)
        self.assertEqual(float(cleaned[30, 30]), 1.0)
        self.assertEqual(float(cleaned[102, 102]), 0.0)
        # 阈值 <=1 不删；没有小岛原样返回。
        np.testing.assert_array_equal(clean_matte(alpha, 1), alpha)
        body_only = np.zeros((60, 60), dtype=np.float32)
        body_only[5:55, 5:55] = 0.9
        np.testing.assert_array_equal(
            clean_matte(body_only, 400), body_only)


class TestProjectRoundtrip(unittest.TestCase):
    def test_corridorkey_node_save_load(self):
        tmp = tempfile.mkdtemp(prefix="mb-ck-proj-")
        project = {
            "format": "mattebox-project", "version": 1,
            "graph": {
                "nodes": [
                    {"id": "n1", "type": "loader", "name": "导入素材1",
                     "x": 0, "y": 0, "state": "dirty",
                     "params": {"path": "/tmp/clip.mp4"}, "outputs": {}},
                    {"id": "n2", "type": "corridorkey",
                     "name": "CorridorKey 抠像1", "x": 240, "y": 0,
                     "state": "dirty",
                     "params": {"model": "corridorkey_blue",
                                "despill_strength": 0.5,
                                "image_size": "1024"},
                     "outputs": {}},
                    {"id": "n3", "type": "export", "name": "导出1",
                     "x": 480, "y": 0, "state": "dirty",
                     "params": {}, "outputs": {}},
                ],
                "connections": [
                    {"id": "c1", "from_node": "n1", "from_port": "image",
                     "to_node": "n2", "to_port": "image"},
                    {"id": "c2", "from_node": "n2", "from_port": "fg",
                     "to_node": "n3", "to_port": "fg"},
                    {"id": "c3", "from_node": "n2", "from_port": "alpha",
                     "to_node": "n3", "to_port": "alpha"},
                ],
                "frames": [], "settings": {},
            },
            "timeline": {"fps": 25, "in_frame": 0, "out_frame": -1},
            "viewer": {"node_id": "n2"},
        }
        path = os.path.join(tmp, "ck.mattebox.json")
        do_save_project({"path": path, "project": project})
        loaded = do_load_project({"path": path})
        self.assertEqual(loaded["project"], project)
        self.assertEqual(loaded["warnings"], [])


if __name__ == "__main__":
    unittest.main()
