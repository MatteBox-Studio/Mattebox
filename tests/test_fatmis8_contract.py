# -*- coding: utf-8 -*-
"""2026-12-20 fat_mis 八问题回归：锁身份/软边 trimap/口袋/MEMatte 归属。"""
import os
import sys
import tempfile
import unittest

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(ROOT, "bridge"))

import numpy as np  # noqa: E402

from models_catalog import by_id  # noqa: E402
from process_tools import pid_file_holder, write_pid_file  # noqa: E402
from trimap import make_trimap_info, mask_mode  # noqa: E402


class PidLockTest(unittest.TestCase):
    def test_own_pid_holder(self):
        with tempfile.TemporaryDirectory() as tmp:
            path = os.path.join(tmp, ".runner.pid")
            write_pid_file(path, os.getpid(), "test")
            self.assertEqual(pid_file_holder(path), os.getpid())

    def test_dead_pid_stale(self):
        with tempfile.TemporaryDirectory() as tmp:
            path = os.path.join(tmp, ".runner.pid")
            with open(path, "w") as fh:
                fh.write("999999")
            self.assertEqual(pid_file_holder(path), 0)

    def test_legacy_non_python_stale(self):
        # 旧格式纯数字 + pid 1（init/systemd，非 python）算残留。
        if sys.platform == "win32":
            self.skipTest("Windows 无 pid 1 语义")
        with tempfile.TemporaryDirectory() as tmp:
            path = os.path.join(tmp, ".runner.pid")
            with open(path, "w") as fh:
                fh.write("1")
            self.assertEqual(pid_file_holder(path), 0)


class TrimapTest(unittest.TestCase):
    def test_hard_mode(self):
        hard = np.zeros((100, 100), np.uint8)
        hard[20:80, 20:80] = 255
        mode, _ = mask_mode(hard)
        self.assertEqual(mode, "hard")
        trimap, info = make_trimap_info(hard)
        self.assertEqual(info["mode"], "hard")
        self.assertEqual(set(np.unique(trimap)), {0, 128, 255})

    def test_soft_mode(self):
        soft = np.zeros((100, 100), np.uint8)
        for x in range(100):
            soft[:, x] = np.clip((x - 30) * 12, 0, 255)
        trimap, info = make_trimap_info(soft)
        self.assertEqual(info["mode"], "soft")
        self.assertEqual(set(np.unique(trimap)), {0, 128, 255})

    def test_screen_pocket(self):
        hard = np.zeros((1080, 1920), np.uint8)
        hard[100:1000, 500:1400] = 255
        rgb = np.zeros((1080, 1920, 3), np.uint8)
        rgb[:] = [30, 200, 30]
        rgb[100:1000, 500:1400] = [200, 50, 50]
        rgb[100:1000, 940:952] = [30, 200, 30]
        trimap, info = make_trimap_info(hard, rgb=rgb)
        self.assertGreater(info["pocket_px"], 0)
        self.assertEqual(trimap[500, 946], 0)
        self.assertEqual(trimap[500, 700], 255)

    def test_green_cloth_not_pocket(self):
        hard = np.zeros((1080, 1920), np.uint8)
        hard[100:1000, 500:1400] = 255
        rgb = np.zeros((1080, 1920, 3), np.uint8)
        rgb[:] = [200, 50, 50]
        rgb[400:600, 800:1000] = [30, 200, 30]
        _trimap, info = make_trimap_info(hard, rgb=rgb)
        self.assertEqual(info["pocket_px"], 0)


class MemattePreviewSourceTest(unittest.TestCase):
    @unittest.skipUnless(
        __import__("importlib.util", fromlist=["util"]).find_spec("cv2"),
        "序列读取需要 cv2（PC 桥环境有）")
    def test_video_source_sequence_frames_resolve(self):
        # fat_mis 形状：序列文件夹走 video_source、frame_dir 为空，
        # 帧文件不叫 frame_%04d.png。MEMatte 预览/跟踪取素材帧
        # 必须按 video_source 解析，不能误报「先导入素材」。
        from PIL import Image
        from matte_tasks import _mematte_image_files
        from source_video import open_source
        with tempfile.TemporaryDirectory() as tmp:
            seq = os.path.join(tmp, "fat_mis")
            os.makedirs(seq)
            for i in range(3):
                Image.new("RGB", (64, 48), (i * 40, 180, 30)).save(
                    os.path.join(seq, "fat_%04d.png" % i))
            source = open_source(
                {"path": seq, "node_id": "n1"})["outputs"]["image"]["source"]
            scratch = os.path.join(tmp, "scratch")
            files = _mematte_image_files(
                {}, source, "", [1], scratch)
            self.assertEqual(len(files), 1)
            self.assertTrue(os.path.isfile(files[0]))
            with Image.open(files[0]) as img:
                self.assertEqual(img.size, (64, 48))
                self.assertEqual(img.convert("RGB").getpixel((0, 0)),
                                 (40, 180, 30))

    def test_missing_source_error_names_real_gap(self):
        from common import BridgeError
        from matte_tasks import _mematte_image_files
        with tempfile.TemporaryDirectory() as tmp:
            with self.assertRaises(BridgeError) as ctx:
                _mematte_image_files({}, None, "", [0], tmp)
            self.assertIn("video_source", str(ctx.exception))
            self.assertNotIn("先导入素材再打点", str(ctx.exception))


class CatalogTest(unittest.TestCase):
    def test_mematte_vits_in_select(self):
        self.assertEqual(by_id("mematte_vits")["nodes"], ["select"])

    def test_no_kill_process_instruction(self):
        for name in ("task_control.py", "video_io.py",
                     "download_manager.py"):
            with open(os.path.join(ROOT, "bridge", name),
                      encoding="utf-8") as fh:
                text = fh.read()
            self.assertNotIn("任务管理器里结束", text, name)


if __name__ == "__main__":
    unittest.main()
