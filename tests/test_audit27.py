# -*- coding: utf-8 -*-
"""第 27 轮全面大检查回归测试：严重 bug 每个都有断言，修了再跑必须过。

覆盖：A-S1 帧号、A-M4 非数字 start、A-L9 负尺寸、A-L11 结束帧 clamp、
D-2 非 dict JSON、D-17 字符串 id、D-5 停止 None 线程、D-7 _as_int、
C-S1 模型大小、C-S2 校验容差、C-S3 帧号错位、C-S4 重导出残留、
C-M1 dwa bool、C-M3 目录超长、B-S3 runner 坏输出、B-M3 精修尺寸/
过期、B-M6 去溢色进导出、B-L1 羽化不碰深内部、B-L6 腐蚀精确。
"""
import json
import os
import subprocess
import sys
import tempfile
import unittest

sys.path.insert(0, os.path.join(os.path.dirname(__file__), "..", "bridge"))
sys.path.insert(0, os.path.join(os.path.dirname(__file__), "..", "modules", "vitmatte"))
sys.path.insert(0, os.path.dirname(__file__))

from test_bridge import Bridge  # noqa: E402
import common  # noqa: E402
from common import BridgeError, _as_int, _as_float  # noqa: E402


def _png(path, size=(16, 16), color=(255, 255, 255, 255)):
    from PIL import Image
    Image.new("RGBA", size, color).save(path)


class TestAudit27StrictParams(unittest.TestCase):
    def test_as_int_rejects_bool_and_fraction(self):
        # A-L3/D-7：True 和 25.9 不再静默成 1 / 25。
        for bad in (True, False, 25.9):
            with self.assertRaises(BridgeError) as cm:
                _as_int({"x": bad}, "x", 0, 0, 100, "x")
            self.assertEqual(cm.exception.code, "PARAM_INVALID")
        self.assertEqual(_as_int({"x": 25.0}, "x", 0, 0, 100, "x"), 25)

    def test_as_float_rejects_bool(self):
        with self.assertRaises(BridgeError) as cm:
            _as_float({"x": True}, "x", 0.0, 0.0, 1.0, "x")
        self.assertEqual(cm.exception.code, "PARAM_INVALID")


class TestAudit27BridgeMalformed(unittest.TestCase):
    def setUp(self):
        self.b = Bridge()

    def tearDown(self):
        self.b.close()

    def test_non_dict_json_does_not_crash_bridge(self):
        # D-2：合法 JSON 但不是对象，桥回错不崩，下一条请求照常回。
        self.b.proc.stdin.write(json.dumps([1, 2]) + "\n")
        self.b.proc.stdin.flush()
        resp = json.loads(self.b.proc.stdout.readline())
        self.assertFalse(resp["ok"])
        self.assertEqual(resp["error"]["code"], "BAD_JSON")
        r = self.b.call("ping")
        self.assertTrue(r["ok"])

    def test_string_id_rejected(self):
        # D-17：id 是字符串 "7"，桥回错，不占任务位。
        self.b.proc.stdin.write(
            json.dumps({"id": "7", "method": "ping", "params": {}}) + "\n")
        self.b.proc.stdin.flush()
        resp = json.loads(self.b.proc.stdout.readline())
        self.assertFalse(resp["ok"])
        self.assertEqual(resp["error"]["code"], "BAD_JSON")
        r = self.b.call("ping")
        self.assertTrue(r["ok"])

    def test_matanyone2_non_numeric_start(self):
        # A-M4：start_frame="abc" 报 PARAM_INVALID，不静默当整段。
        r = self.b.call("matanyone2Matte", {
            "video": "/tmp/nope.mp4", "mask": "/tmp/nope.mp4",
            "start_frame": "abc", "out_dir": "/tmp/nope_out"})
        self.assertFalse(r["ok"])
        self.assertEqual(r["error"]["code"], "PARAM_INVALID")

    def test_sam2_negative_video_size(self):
        # A-L9：video_width 负数报 PARAM_INVALID。
        r = self.b.call("sam2Track", {
            "frame_dir": "/tmp/nope_frames", "frame_idx": 0,
            "video_width": -1920, "video_height": 1080})
        self.assertFalse(r["ok"])
        self.assertEqual(r["error"]["code"], "PARAM_INVALID")

    def test_export_long_out_dir(self):
        # C-M3：导出目录路径超长报 PARAM_INVALID，不是 INTERNAL_ERROR。
        long_dir = "/tmp/" + "a" * 250
        r = self.b.call("export", {
            "fg_pattern": "/tmp/nope/fg_%04d.png",
            "alpha_pattern": "/tmp/nope/alpha_%04d.png",
            "out_dir": long_dir, "prefix": "x", "fps": 25})
        self.assertFalse(r["ok"])
        # C-M3：路径太长报清楚的错码（EXPORT_NO_OUT_DIR），别报 INTERNAL_ERROR。
        self.assertEqual(r["error"]["code"], "EXPORT_NO_OUT_DIR")

    def test_export_dwa_bool(self):
        # C-M1：dwa_quality=True 报 PARAM_INVALID。
        r = self.b.call("export", {
            "fg_pattern": "/tmp/nope/fg_%04d.png",
            "alpha_pattern": "/tmp/nope/alpha_%04d.png",
            "out_dir": "/tmp/nope_out", "prefix": "x", "fps": 25,
            "dwa_quality": True})
        self.assertFalse(r["ok"])
        self.assertEqual(r["error"]["code"], "PARAM_INVALID")


class TestAudit27Frames(unittest.TestCase):
    def setUp(self):
        self.b = Bridge()

    def tearDown(self):
        self.b.close()

    def test_import_writes_frame_0000(self):
        # A-S1：解帧从 frame_0000.png 开始编号。
        with tempfile.TemporaryDirectory() as d:
            video = os.path.join(d, "t.mp4")
            subprocess.run(
                ["ffmpeg", "-y", "-v", "error", "-f", "lavfi",
                 "-i", "testsrc=duration=0.2:size=64x64:rate=25",
                 "-c:v", "libx264", "-pix_fmt", "yuv420p", video],
                check=True, timeout=60)
            r = self.b.call("importVideo", {"path": video})
            self.assertTrue(r["ok"], r)
            frame_dir = r["result"]["frame_dir"]
            self.assertTrue(os.path.isfile(
                os.path.join(frame_dir, "frame_0000.png")),
                "没有 frame_0000.png：%s" % os.listdir(frame_dir))
            self.assertFalse(os.path.isfile(
                os.path.join(frame_dir, "frame_0000.png")) is False)

    def test_import_end_frame_clamped(self):
        # A-L11：end_frame 超总帧 clamp 到最后一帧并给 warning。
        with tempfile.TemporaryDirectory() as d:
            video = os.path.join(d, "t.mp4")
            subprocess.run(
                ["ffmpeg", "-y", "-v", "error", "-f", "lavfi",
                 "-i", "testsrc=duration=0.2:size=64x64:rate=25",
                 "-c:v", "libx264", "-pix_fmt", "yuv420p", video],
                check=True, timeout=60)
            r = self.b.call("importVideo",
                            {"path": video, "end_frame": 9999})
            self.assertTrue(r["ok"], r)
            self.assertEqual(r["result"]["frame_count"], 5)
            self.assertIn("warning", r["result"])

    def test_export_frame_number_mismatch(self):
        # C-S3：前景 0-4、alpha 1-5，个数一样帧号错位，要报 EXPORT_FRAME_MISMATCH。
        with tempfile.TemporaryDirectory() as d:
            for i in range(5):
                _png(os.path.join(d, "fg_%04d.png" % i))
                _png(os.path.join(d, "alpha_%04d.png" % (i + 1)))
            r = self.b.call("export", {
                "fg_pattern": os.path.join(d, "fg_%04d.png"),
                "alpha_pattern": os.path.join(d, "alpha_%04d.png"),
                "out_dir": os.path.join(d, "out"), "prefix": "x", "fps": 25})
            self.assertFalse(r["ok"])
            self.assertEqual(r["error"]["code"], "EXPORT_FRAME_MISMATCH")

    def test_export_clears_stale_longer_output(self):
        # C-S4：先导 5 帧，再导 3 帧到同一目录同前缀，旧的 2 帧不能留。
        with tempfile.TemporaryDirectory() as d:
            for i in range(5):
                _png(os.path.join(d, "fg_%04d.png" % i))
                _png(os.path.join(d, "alpha_%04d.png" % i))
            out = os.path.join(d, "out")
            r = self.b.call("export", {
                "fg_pattern": os.path.join(d, "fg_%04d.png"),
                "alpha_pattern": os.path.join(d, "alpha_%04d.png"),
                "out_dir": out, "prefix": "x", "fps": 25})
            self.assertTrue(r["ok"], r)
            for i in range(3):
                _png(os.path.join(d, "fg_%04d.png" % i))
                _png(os.path.join(d, "alpha_%04d.png" % i))
            os.remove(os.path.join(d, "fg_%04d.png" % 3))
            os.remove(os.path.join(d, "fg_%04d.png" % 4))
            os.remove(os.path.join(d, "alpha_%04d.png" % 3))
            os.remove(os.path.join(d, "alpha_%04d.png" % 4))
            r = self.b.call("export", {
                "fg_pattern": os.path.join(d, "fg_%04d.png"),
                "alpha_pattern": os.path.join(d, "alpha_%04d.png"),
                "out_dir": out, "prefix": "x", "fps": 25})
            self.assertTrue(r["ok"], r)
            self.assertFalse(os.path.isfile(os.path.join(out, "x_fg_0003.png")))
            self.assertFalse(os.path.isfile(os.path.join(out, "x_fg_0004.png")))


class TestAudit27Models(unittest.TestCase):
    def test_model_sizes(self):
        # C-S1：三个模型大小（十进制 MB）。
        from models_catalog import MODELS
        by_id = {m["id"]: m for m in MODELS}
        self.assertEqual(by_id["rvm_mobilenetv3"]["size_mb"], 16)
        self.assertEqual(by_id["rvm_resnet50"]["size_mb"], 108)
        self.assertEqual(by_id["mematte_vits"]["size_mb"], 117)

    def test_download_tolerance(self):
        # C-S2：容差是 max(256KB, 1%)，不再靠 1MB 下限蒙混。
        # 容差是 _run_inner_locked 里的内联表达式，这里直接核对源码：
        # 旧式 max(1MB, 2%) 不能再出现。
        src = open(os.path.join(os.path.dirname(__file__), "..",
                                "bridge", "download_manager.py"),
                   encoding="utf-8").read()
        self.assertIn("max(256 * 1000, want * 0.01)", src)
        self.assertNotIn("max(1 * 1000 * 1000, want * 0.02)", src)
        # 算一遍：1MB 的文件差 300KB > 容差 256KB，要判不合格；
        # 差 5KB < 1%（10KB），要判合格。
        want = 1_000_000
        self.assertGreater(abs(700_000 - want), max(256 * 1000, want * 0.01))
        self.assertLessEqual(abs(995_000 - want), max(256 * 1000, want * 0.01))


class TestAudit27Refined(unittest.TestCase):
    def setUp(self):
        self.b = Bridge()

    def tearDown(self):
        self.b.close()

    def test_apply_refined_size_mismatch(self):
        # B-M3：精修 alpha 和抠像 alpha 尺寸不一样，报错不合并。
        with tempfile.TemporaryDirectory() as d:
            matte_dir = os.path.join(d, "matte")
            refined_dir = os.path.join(d, "refined")
            os.makedirs(matte_dir)
            os.makedirs(refined_dir)
            _png(os.path.join(matte_dir, "alpha_0000.png"), (16, 16))
            _png(os.path.join(refined_dir, "alpha_0000.png"), (8, 8))
            r = self.b.call("applyRefined", {
                "alpha_pattern": os.path.join(matte_dir, "alpha_%04d.png"),
                "refined_dir": refined_dir,
                "out_dir": os.path.join(d, "out")})
            self.assertFalse(r["ok"])
            self.assertEqual(r["error"]["code"], "PARAM_INVALID")

    def test_apply_refined_despill_goes_to_export(self):
        # B-M6：despilled 前景要进导出，回包带 fg_pattern 和 despilled_frames。
        with tempfile.TemporaryDirectory() as d:
            matte_dir = os.path.join(d, "matte")
            refined_dir = os.path.join(d, "refined")
            os.makedirs(matte_dir)
            os.makedirs(refined_dir)
            _png(os.path.join(matte_dir, "alpha_0000.png"))
            _png(os.path.join(matte_dir, "fg_0000.png"))
            _png(os.path.join(refined_dir, "alpha_0000.png"))
            _png(os.path.join(refined_dir, "alpha_0000_despilled.png"),
                 color=(0, 255, 0, 255))
            r = self.b.call("applyRefined", {
                "alpha_pattern": os.path.join(matte_dir, "alpha_%04d.png"),
                "fg_pattern": os.path.join(matte_dir, "fg_%04d.png"),
                "refined_dir": refined_dir,
                "out_dir": os.path.join(d, "out")})
            self.assertTrue(r["ok"], r)
            self.assertEqual(r["result"]["despilled_frames"], 1)
            self.assertTrue(os.path.isfile(
                os.path.join(d, "out", "refined_merged", "fg_0000.png")))

    def test_apply_refined_limits_timeline_window(self):
        # 时间线窗口内合并，并把窗口输出重新从 0 编号。
        import numpy as np
        from PIL import Image
        with tempfile.TemporaryDirectory() as d:
            matte_dir = os.path.join(d, "matte")
            refined_dir = os.path.join(d, "refined")
            os.makedirs(matte_dir)
            os.makedirs(refined_dir)
            for index in range(4):
                _png(os.path.join(matte_dir, "alpha_%04d.png" % index),
                     color=(index, index, index, 255))
            _png(os.path.join(refined_dir, "alpha_0001.png"),
                 color=(99, 99, 99, 255))
            result = self.b.call("applyRefined", {
                "alpha_pattern": os.path.join(matte_dir, "alpha_%04d.png"),
                "refined_dir": refined_dir,
                "out_dir": os.path.join(d, "out"),
                "start_frame": 1, "end_frame": 2})
            self.assertTrue(result["ok"], result)
            self.assertEqual(result["result"]["frames"], 2)
            merged = os.path.join(d, "out", "refined_merged")
            self.assertEqual(sorted(os.listdir(merged)),
                             ["alpha_0000.png", "alpha_0001.png"])
            with Image.open(os.path.join(merged, "alpha_0000.png")) as image:
                self.assertEqual(np.asarray(image)[0, 0, 0], 99)
            with Image.open(os.path.join(merged, "alpha_0001.png")) as image:
                self.assertEqual(np.asarray(image)[0, 0, 0], 2)


class TestAudit27MorphFeather(unittest.TestCase):
    def test_morph_exact(self):
        # B-L6：腐蚀/扩张精确，不多收/多扩 1-2px。
        import numpy as np
        from PIL import Image
        from trimap import _pillow_morph_filter
        a = np.zeros((40, 40), dtype=np.uint8)
        a[10:30, 10:30] = 255
        img = Image.fromarray(a)
        eroded = np.asarray(_pillow_morph_filter(img, 11, erode=True))
        self.assertEqual((eroded[20] > 0).sum(), 10)
        dilated = np.asarray(_pillow_morph_filter(img, 11, erode=False))
        self.assertEqual((dilated[20] > 0).sum(), 30)

    def test_feather_keeps_interior_and_background(self):
        # B-L1：羽化只柔化边缘带，深内部 alpha=1、远背景 alpha=0 不动。
        import numpy as np
        import runner as vit_runner
        a = np.zeros((40, 40), dtype=np.float32)
        a[10:30, 10:30] = 1.0
        out = vit_runner._post_process(a, feather=3, blur_radius=0)
        self.assertEqual(out[20, 20], 1.0)   # 深内部不动
        self.assertEqual(out[0, 0], 0.0)     # 远背景不动
        self.assertTrue(0.0 < out[20, 10] < 1.0)  # 边缘带被柔化了


class TestAudit27RunnerOutput(unittest.TestCase):
    def test_run_runner_rejects_json_without_ok(self):
        # B-S3：stdout 最后一行 JSON 没有 ok 字段，报 RUNNER_BAD_OUTPUT。
        import task_control as tc
        with tempfile.TemporaryDirectory() as d:
            fake = os.path.join(d, "runner.py")
            with open(fake, "w", encoding="utf-8") as f:
                f.write('import json\nprint(json.dumps({"progress": 42}))\n')
            orig = tc.module_dir
            tc.module_dir = lambda m: d  # 假模块目录指向临时目录
            try:
                with self.assertRaises(BridgeError) as cm:
                    tc.run_runner("fake", {"out_dir": d})
            finally:
                tc.module_dir = orig
            self.assertEqual(cm.exception.code, "RUNNER_BAD_OUTPUT")


if __name__ == "__main__":
    unittest.main()
