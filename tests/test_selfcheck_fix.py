# -*- coding: utf-8 -*-
"""自检修复回归（核心/桥 1-16）：每项至少一个钉住行为的测试。"""
import importlib.util
import json
import os
import subprocess
import sys
import tempfile
import time
import unittest
from unittest import mock

import numpy as np
from PIL import Image

ROOT = os.path.join(os.path.dirname(__file__), "..")
sys.path.insert(0, os.path.join(ROOT, "bridge"))
# 不把 modules/corridorkey 塞进 sys.path：它的 runner.py 会遮住
# vitmatte 的 runner（test_audit27 按名 import runner）。


def _load(name, path):
    spec = importlib.util.spec_from_file_location(name, path)
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


def _png(path, arr):
    Image.fromarray(arr).save(path)
    return path


class TestCoreFixes(unittest.TestCase):
    def test_temporal_smooth_saves_png(self):
        runner = _load("matanyone2_runner",
                       os.path.join(ROOT, "modules", "matanyone2",
                                    "runner.py"))
        with tempfile.TemporaryDirectory() as d:
            files = [_png(os.path.join(d, "alpha_%04d.png" % i),
                          np.full((4, 4), v, dtype=np.uint8))
                     for i, v in enumerate((0, 100, 200))]
            runner._temporal_smooth(files, 0.5)  # 以前 ValueError 必崩
            vals = [int(np.asarray(Image.open(f))[0, 0]) for f in files]
            self.assertEqual(vals, [25, 100, 175])
            self.assertFalse(any(f.endswith(".smooth_tmp")
                                 for f in os.listdir(d)))

    def test_saturation_zero_is_luminance(self):
        import color_math
        red = np.array([[[1.0, 0.0, 0.0]]])
        out = color_math.color_correct(red, {"master_saturation": 0.0})
        self.assertAlmostEqual(out[0, 0, 0], 0.2126, places=6)
        self.assertAlmostEqual(out[0, 0, 0] * 255, 54.2, delta=1.0)

    def test_alpha_color_luminance_2126(self):
        import exporters
        with tempfile.TemporaryDirectory() as d:
            p = _png(os.path.join(d, "a.png"),
                     np.array([[[255, 0, 0]]], dtype=np.uint8))
            self.assertEqual(int(exporters._read_alpha8(p)[0, 0]), 54)

    def test_merge_mask_premultiplied(self):
        import merge_nodes
        with tempfile.TemporaryDirectory() as d:
            bg = os.path.join(d, "bg_%04d.png")
            fg = os.path.join(d, "fg_%04d.png")
            mask = os.path.join(d, "mask_%04d.png")
            _png(bg % 0, np.array([[[0, 0, 255, 0]]], dtype=np.uint8))
            _png(fg % 0, np.array([[[255, 0, 0, 255]]], dtype=np.uint8))
            _png(mask % 0, np.array([[128]], dtype=np.uint8))
            out = os.path.join(d, "out")
            merge_nodes.do_merge({
                "background_pattern": bg, "foreground_pattern": fg,
                "effect_mask_pattern": mask, "out_dir": out})
            px = np.asarray(Image.open(
                os.path.join(out, "frame_0000.png")))[0, 0]
            self.assertEqual(tuple(int(v) for v in px), (255, 0, 0, 128))

    def test_color_mask_no_garbage(self):
        import color_nodes
        with tempfile.TemporaryDirectory() as d:
            src = os.path.join(d, "frame_%04d.png")
            mask = os.path.join(d, "mask_%04d.png")
            _png(src % 0, np.array([[[0, 0, 255, 0]]], dtype=np.uint8))
            _png(mask % 0, np.array([[128]], dtype=np.uint8))
            out = os.path.join(d, "out")
            color_nodes.do_color_corrector({
                "input_pattern": src, "effect_mask_pattern": mask,
                "out_dir": out, "master_gain": 1.0})
            px = np.asarray(Image.open(
                os.path.join(out, "frame_0000.png")))[0, 0]
            self.assertEqual(tuple(int(v) for v in px), (0, 0, 0, 0))

    def test_despeckle_all_cleared_warns_and_fast(self):
        cp = _load("corridorkey_post", os.path.join(
            ROOT, "modules", "corridorkey", "corridorkey_post.py"))
        small = np.zeros((100, 100), dtype=np.float32)
        small[40:50, 40:50] = 1.0
        out, warn = cp.clean_matte_with_warning(small, 400)
        self.assertEqual(float(out.max()), 0.0)
        self.assertIn("整幅主体都清掉了", warn)
        big = np.zeros((1080, 1920), dtype=np.float32)
        big[100:900, 200:1700] = 1.0
        big[10:20, 10:20] = 1.0
        start = time.time()
        out, warn = cp.clean_matte_with_warning(big, 400)
        self.assertLess(time.time() - start, 5.0)  # 秒级，不是 37s/帧
        self.assertEqual(float(out[15, 15]), 0.0)
        self.assertEqual(float(out[500, 500]), 1.0)
        self.assertEqual(warn, "")

    def test_trimap_even_kernel_odd(self):
        import trimap
        mask = np.zeros((30, 30), dtype=np.uint8)
        mask[5:25, 5:25] = 255
        even = trimap.make_trimap(mask, 0.5, core_erode=10,
                                  outer_dilate=10)
        odd = trimap.make_trimap(mask, 0.5, core_erode=11,
                                 outer_dilate=11)
        np.testing.assert_array_equal(even, odd)

    def test_as_float_rejects_string(self):
        from common import BridgeError, _as_float
        with self.assertRaises(BridgeError):
            _as_float({"x": "0.5"}, "x", 0.0, 0.0, 1.0, "x")

    def test_unknown_node_param_warns(self):
        import color_nodes
        with tempfile.TemporaryDirectory() as d:
            src = os.path.join(d, "frame_%04d.png")
            _png(src % 0, np.zeros((4, 4, 3), dtype=np.uint8))
            result = color_nodes.do_color_corrector({
                "input_pattern": src, "out_dir": os.path.join(d, "out"),
                "node_params": {"master_saturaton": 0.0}})
            self.assertIn("master_saturaton", result["warning"])

    def test_export_and_loader_clamp_warn(self):
        import export_validation as ev
        import loader_nodes
        with tempfile.TemporaryDirectory() as d:
            for i in range(2):
                _png(os.path.join(d, "fg_%04d.png" % i),
                     np.zeros((4, 4, 3), dtype=np.uint8))
                _png(os.path.join(d, "al_%04d.png" % i),
                     np.zeros((4, 4), dtype=np.uint8))
            result = ev.do_export({
                "format": "png_sequence",
                "fg_pattern": os.path.join(d, "fg_%04d.png"),
                "alpha_pattern": os.path.join(d, "al_%04d.png"),
                "out_dir": os.path.join(d, "out"), "out_frame": 99})
            self.assertIn("已按最后一帧", result["warning"])
            src = [os.path.join(d, "fg_%04d.png" % i) for i in range(2)]
            result = loader_nodes.apply_loader(
                {"trim_out": 99}, src, os.path.join(d, "loader_out"))
            self.assertIn("已按最后一帧", result["warning"])

    def test_project_bad_result_dirty_and_coord_clamp(self):
        import project_io
        with tempfile.TemporaryDirectory() as d:
            bad = os.path.join(d, "frame_0000.png")
            with open(bad, "w") as f:
                f.write("not a png")
            project = {
                "format": "mattebox-project", "version": 1,
                "graph": {"nodes": [{
                    "id": "n1", "type": "loader", "name": "导入",
                    "x": 1e300, "y": -1e300, "state": "done",
                    "params": {},
                    "outputs": {"image": {"files": [bad],
                                          "frame_count": 1}}}],
                    "connections": [], "frames": [],
                    "settings": {"pan": {"x": 1e300, "y": 0}}}}
            path = os.path.join(d, "p.mattebox.json")
            with open(path, "w", encoding="utf-8") as f:
                json.dump(project, f)
            result = project_io.do_load_project({"path": path})
            node = result["project"]["graph"]["nodes"][0]
            self.assertEqual(node["state"], "dirty")
            self.assertTrue(result["warnings"])
            self.assertEqual(node["x"], 1e6)
            self.assertEqual(node["y"], -1e6)
            self.assertEqual(
                result["project"]["graph"]["settings"]["pan"]["x"], 1e6)

    def test_installed_checks(self):
        import common
        from download_manager import check_installed
        with tempfile.TemporaryDirectory() as d:
            model = {"file": "m.pth", "size_mb": 0.001, "sha256": None}
            dest = os.path.join(d, "m.pth")
            with open(dest, "wb") as f:
                f.truncate(1000)  # 稀疏假文件，大小对
            ok, _ = check_installed(model, dest)
            self.assertFalse(ok)
            with open(dest, "wb") as f:
                f.write(b"hello world" * 100)
            ok, _ = check_installed(model, dest)
            self.assertFalse(ok)
            with open(dest, "wb") as f:
                f.write(b"PK\x03\x04" + b"\0" * 996)
            ok, _ = check_installed(model, dest)
            self.assertTrue(ok)
        # 空 runner 不算已装（临时目录里造假模块目录结构不可行，
        # 直接验判定函数对真实模块为 True、不存在模块为 False）
        self.assertTrue(common.module_installed("sam2"))
        self.assertFalse(common.module_installed("no_such_module_xyz"))

    def test_require_model_rejects_fake(self):
        import common
        with tempfile.TemporaryDirectory() as d:
            fake = os.path.join(d, "matanyone2.pth")
            with open(fake, "wb") as f:
                f.truncate(141 * 1000 * 1000)
            with mock.patch.object(common, "model_path",
                                   return_value=fake):
                with self.assertRaises(common.BridgeError) as ctx:
                    common.require_model("matanyone2")
            self.assertEqual(ctx.exception.code, "MODEL_CORRUPT")

    def test_runner_validation(self):
        import task_control
        from common import BridgeError
        with tempfile.TemporaryDirectory() as d:
            fg = _png(os.path.join(d, "fg_0000.png"),
                      np.zeros((8, 8, 3), dtype=np.uint8))
            al = _png(os.path.join(d, "alpha_0000.png"),
                      np.zeros((4, 4), dtype=np.uint8))
            fake_result = {"ok": True, "fg": [fg], "alpha": [al]}

            class FakeProc:
                returncode = 0
                pid = 999999
                stdin = None

                def __init__(self, lines):
                    import io
                    self.stdout = io.StringIO(lines)
                    self.stderr = io.StringIO("")
                    self.stdin = io.StringIO()

                def wait(self, timeout=None):
                    return 0

                def poll(self):
                    return 0

            def run_with(result, **kw):
                lines = json.dumps(result) + "\n"
                with mock.patch.object(
                        task_control.subprocess, "Popen",
                        return_value=FakeProc(lines)):
                    return task_control.run_runner(
                        "corridorkey", {"out_dir": d}, **kw)

            # fg/alpha 尺寸不一致
            with self.assertRaises(BridgeError):
                run_with(fake_result)
            # 少帧
            al8 = _png(os.path.join(d, "alpha_0001.png"),
                       np.zeros((8, 8), dtype=np.uint8))
            with self.assertRaises(BridgeError):
                run_with({"ok": True, "fg": [fg], "alpha": [al8]},
                         expected_frames=3)
            # 与输入尺寸不一致
            with self.assertRaises(BridgeError):
                run_with({"ok": True, "fg": [fg], "alpha": [al8]},
                         expected_size=(16, 16))
            # 同一文件不同路径字符串重复凑数
            dup = os.path.join(d, ".", "fg_0000.png")
            with self.assertRaises(BridgeError):
                run_with({"ok": True, "fg": [fg, dup],
                          "alpha": [al8, al8]})

    def test_ignored_params_warning(self):
        import matte_tasks
        warn = matte_tasks._ignored_params_warning(
            {"track_direction": "forward"},
            [("track_direction", "both", "跟踪方向")])
        self.assertIn("暂不生效", warn)
        self.assertEqual(matte_tasks._ignored_params_warning(
            {"track_direction": "both"},
            [("track_direction", "both", "跟踪方向")]), "")

    def test_corridorkey_runner_protection(self):
        runner = os.path.join(ROOT, "modules", "corridorkey",
                              "runner.py")
        with tempfile.TemporaryDirectory() as d:
            _png(os.path.join(d, "fg_0000.png"),
                 np.zeros((4, 4, 3), dtype=np.uint8))
            _png(os.path.join(d, "mask_0000.png"),
                 np.zeros((4, 4), dtype=np.uint8))
            model = os.path.join(d, "m.safetensors")
            with open(model, "wb") as f:
                f.write(b"x")
            payload = {"model_path": model, "out_dir": d,
                       "image_files": [os.path.join(d, "fg_0000.png")],
                       "mask_files": [os.path.join(d, "mask_0000.png")]}
            proc = subprocess.run(
                [sys.executable, runner], input=json.dumps(payload),
                capture_output=True, text=True, timeout=60)
            self.assertNotEqual(proc.returncode, 0)
            self.assertIn("覆盖输入帧", proc.stderr)
            # out_dir 是文件
            payload["out_dir"] = model
            payload["image_files"] = [os.path.join(d, "mask_0000.png")]
            proc = subprocess.run(
                [sys.executable, runner], input=json.dumps(payload),
                capture_output=True, text=True, timeout=60)
            self.assertIn("不是文件夹", proc.stderr)

    def test_bridge_cp936_chinese(self):
        env = dict(os.environ, PYTHONIOENCODING="cp936")
        proc = subprocess.run(
            [sys.executable,
             os.path.join(ROOT, "bridge", "mattebox_bridge.py")],
            input='{"id":1,"method":"ping","params":'
                  '{"window":"中文窗口"}}\n',
            capture_output=True, text=True, timeout=60, env=env)
        self.assertIn('"ok": true', proc.stdout)

    def test_fake_ffmpeg_no_output_rejected(self):
        import exporters
        with tempfile.TemporaryDirectory() as d:
            for i in range(2):
                _png(os.path.join(d, "fg_%04d.png" % i),
                     np.zeros((16, 16, 3), dtype=np.uint8))
                _png(os.path.join(d, "alpha_%04d.png" % i),
                     np.zeros((16, 16), dtype=np.uint8))
            with mock.patch.object(exporters, "_run_ffmpeg", return_value=
                                   subprocess.CompletedProcess(["ffmpeg"], 0, "", "")):
                with self.assertRaises(RuntimeError) as ctx:
                    exporters.export_mp4_preview(
                        os.path.join(d, "fg_%04d.png"),
                        os.path.join(d, "alpha_%04d.png"),
                        os.path.join(d, "out.mp4"), fps=25)
            self.assertIn("产物不对", str(ctx.exception))


if __name__ == "__main__":
    unittest.main()
