# -*- coding: utf-8 -*-
"""审计修复组1（Python 桥/核心）回归测试：12 项逐项钉住。"""
import http.server
import json
import os
import shutil
import subprocess
import sys
import tempfile
import threading
import time
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(os.path.dirname(HERE), "bridge"))

from PIL import Image  # noqa: E402

import color_math  # noqa: E402
import error_log  # noqa: E402
import task_control  # noqa: E402
from color_nodes import do_color_corrector, do_gamut  # noqa: E402
from common import BridgeError, _as_int  # noqa: E402
from loader_nodes import (  # noqa: E402
    _expand_with_gaps, do_loader_node, map_frame_indices,
    parse_loader_params)
from merge_nodes import do_merge  # noqa: E402
from project_io import do_load_project, do_save_project  # noqa: E402


def make_frames(directory, numbers, size=(16, 16), prefix="frame"):
    os.makedirs(directory, exist_ok=True)
    for i in numbers:
        Image.new("RGBA", size, (100, 50, 50, 200)).save(
            os.path.join(directory, "%s_%04d.png" % (prefix, i)))
    return directory


class Base(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.mkdtemp(prefix="mb-fix1-")
        self.addCleanup(shutil.rmtree, self.tmp, ignore_errors=True)

    def out(self, name="out"):
        return os.path.join(self.tmp, name)


class TestMp4Fps(Base):
    def test_mp4_preview_2997_keeps_fps_and_frames(self):
        if not shutil.which("ffmpeg") or not shutil.which("ffprobe"):
            self.skipTest("没装 ffmpeg")
        from exporters import export_mp4_preview
        d = os.path.join(self.tmp, "seq")
        os.makedirs(d)
        for i in range(12):
            Image.new("RGB", (32, 32), (200, 30, 30)).save(
                os.path.join(d, "fg_%04d.png" % i))
            Image.new("L", (32, 32), 200).save(
                os.path.join(d, "alpha_%04d.png" % i))
        out = os.path.join(self.tmp, "preview.mp4")
        export_mp4_preview(os.path.join(d, "fg_%04d.png"),
                           os.path.join(d, "alpha_%04d.png"),
                           out, fps=29.97)
        probe = subprocess.run(
            ["ffprobe", "-v", "error", "-select_streams", "v:0",
             "-count_frames", "-show_entries",
             "stream=r_frame_rate,nb_read_frames", "-of", "csv=p=0", out],
            capture_output=True, text=True, timeout=60)
        rate, frames = probe.stdout.strip().split(",")
        num, den = rate.split("/")
        self.assertAlmostEqual(int(num) / int(den), 29.97, places=2)
        self.assertEqual(int(frames), 12)


class TestGamutCustom(Base):
    def setUp(self):
        super().setUp()
        self.src = make_frames(os.path.join(self.tmp, "src"), range(2))
        color_math.SPACES.pop("custom", None)
        self.addCleanup(color_math.SPACES.pop, "custom", None)

    def run_gamut(self, primaries):
        return do_gamut({
            "input_pattern": os.path.join(self.src, "frame_%04d.png"),
            "out_dir": self.out(), "source_space": "custom",
            "output_space": "srgb", "custom_primaries": primaries})

    def test_nan_inf_zero_collinear_rejected_not_registered(self):
        good = [0.64, 0.33, 0.30, 0.60, 0.15, 0.06, 0.3127, 0.3290]
        bads = [
            [float("nan")] + good[1:],
            [float("inf")] + good[1:],
            [0.0] * 8,
            [0.3, 0.3, 0.3, 0.3, 0.3, 0.3, 0.3127, 0.3290],
        ]
        for bad in bads:
            with self.assertRaises(BridgeError) as ctx:
                self.run_gamut(bad)
            self.assertEqual(ctx.exception.code, "PARAM_INVALID", bad)
            self.assertIn("自定义原色", ctx.exception.message)
            self.assertNotIn("custom", color_math.SPACES)

    def test_valid_custom_still_works(self):
        result = self.run_gamut(
            [0.64, 0.33, 0.30, 0.60, 0.15, 0.06, 0.3127, 0.3290])
        self.assertEqual(result["frame_count"], 2)


class TestLoaderCapsAndBadFrame(Base):
    def test_global_huge_rejected_fast(self):
        with self.assertRaises(BridgeError) as ctx:
            parse_loader_params({"global_in": 0, "global_out": 10 ** 8,
                                 "loop": True})
        self.assertEqual(ctx.exception.code, "PARAM_INVALID")
        self.assertIn("上限", ctx.exception.message)

    def test_hold_sum_and_gap_span_rejected(self):
        with self.assertRaises(BridgeError):
            parse_loader_params({"hold_first": 600000,
                                 "hold_last": 600000})
        src = make_frames(os.path.join(self.tmp, "gap"), [0, 2000000])
        with self.assertRaises(BridgeError) as ctx:
            _expand_with_gaps(os.path.join(src, "frame_%04d.png"))
        self.assertIn("跨度", ctx.exception.message)

    def test_hold_huge_with_small_global_truncates_without_blowup(self):
        lp = parse_loader_params({"hold_first": 1000000, "global_in": 0,
                                  "global_out": 9})
        self.assertEqual(map_frame_indices(3, lp), [0] * 10)

    def test_bad_middle_frame_not_copied_through(self):
        src = make_frames(os.path.join(self.tmp, "src"), range(3))
        with open(os.path.join(src, "frame_0001.png"), "wb") as f:
            f.write(b"not a png at all")
        with self.assertRaises(BridgeError) as ctx:
            do_loader_node({"frame_dir": src, "out_dir": self.out()})
        self.assertEqual(ctx.exception.code, "SEQUENCE_FRAME_CORRUPT")
        self.assertIn("frame_0001", ctx.exception.message)
        # 先验后写：输出目录里不能有半截帧
        if os.path.isdir(self.out()):
            self.assertEqual(os.listdir(self.out()), [])


class TestSequenceGapsAndSizes(Base):
    def test_color_missing_frame_named(self):
        src = make_frames(os.path.join(self.tmp, "src"), [0, 1, 3])
        with self.assertRaises(BridgeError) as ctx:
            do_color_corrector({
                "input_pattern": os.path.join(src, "frame_%04d.png"),
                "out_dir": self.out()})
        self.assertEqual(ctx.exception.code, "MISSING_FRAMES")
        self.assertIn("0002", ctx.exception.message)

    def test_merge_frame_number_offset_rejected(self):
        bg = make_frames(os.path.join(self.tmp, "bg"), [0, 1, 2])
        fg = make_frames(os.path.join(self.tmp, "fg"), [1, 2, 3])
        with self.assertRaises(BridgeError) as ctx:
            do_merge({
                "background_pattern": os.path.join(bg, "frame_%04d.png"),
                "foreground_pattern": os.path.join(fg, "frame_%04d.png"),
                "out_dir": self.out()})
        self.assertEqual(ctx.exception.code, "SEQUENCE_FRAME_MISMATCH")
        self.assertIn("帧号", ctx.exception.message)

    def test_merge_bg_size_change_chinese_no_partial_output(self):
        bg = make_frames(os.path.join(self.tmp, "bg"), [0, 1])
        make_frames(bg, [2], size=(8, 8))
        fg = make_frames(os.path.join(self.tmp, "fg"), range(3))
        with self.assertRaises(BridgeError) as ctx:
            do_merge({
                "background_pattern": os.path.join(bg, "frame_%04d.png"),
                "foreground_pattern": os.path.join(fg, "frame_%04d.png"),
                "out_dir": self.out()})
        self.assertEqual(ctx.exception.code, "SEQUENCE_FRAME_MISMATCH")
        self.assertIn("尺寸", ctx.exception.message)
        if os.path.isdir(self.out()):
            self.assertEqual(os.listdir(self.out()), [])

    def test_color_and_merge_mask_size_mismatch(self):
        src = make_frames(os.path.join(self.tmp, "src"), range(2))
        mask = make_frames(os.path.join(self.tmp, "mask"), range(2),
                           size=(8, 8), prefix="mask")
        with self.assertRaises(BridgeError) as ctx:
            do_color_corrector({
                "input_pattern": os.path.join(src, "frame_%04d.png"),
                "effect_mask_pattern": os.path.join(mask, "mask_%04d.png"),
                "out_dir": self.out("o1")})
        self.assertEqual(ctx.exception.code, "SEQUENCE_FRAME_MISMATCH")
        with self.assertRaises(BridgeError) as ctx:
            do_merge({
                "background_pattern": os.path.join(src, "frame_%04d.png"),
                "foreground_pattern": os.path.join(src, "frame_%04d.png"),
                "effect_mask_pattern": os.path.join(mask, "mask_%04d.png"),
                "out_dir": self.out("o2")})
        self.assertEqual(ctx.exception.code, "SEQUENCE_FRAME_MISMATCH")


def sample_project(nodes, connections):
    return {"format": "mattebox-project", "version": 1,
            "graph": {"nodes": nodes, "connections": connections,
                      "frames": [], "settings": {}},
            "timeline": {}, "viewer": {}}


class TestProjectIo(Base):
    def save(self, project, name="p.mattebox.json"):
        path = os.path.join(self.tmp, name)
        return path, do_save_project({"path": path, "project": project})

    def test_nan_param_save_rejected_no_file(self):
        project = sample_project(
            [{"id": "n1", "type": "loader", "state": "idle",
              "params": {"fps": float("nan")}}], [])
        path = os.path.join(self.tmp, "nan.mattebox.json")
        with self.assertRaises(BridgeError) as ctx:
            do_save_project({"path": path, "project": project})
        self.assertEqual(ctx.exception.code, "PROJECT_INVALID")
        self.assertFalse(os.path.exists(path))

    def test_tail_missing_and_count_mismatch_mark_dirty(self):
        frames = [os.path.join(self.tmp, "frame_%04d.png" % i)
                  for i in range(3)]
        for f in frames:
            Image.new("RGBA", (4, 4)).save(f)
        for files, count in ((frames[:2] + [frames[2] + ".gone"], 3),
                             (frames, 5)):
            project = sample_project(
                [{"id": "n1", "type": "loader", "state": "done",
                  "params": {},
                  "outputs": {"image": {"files": files,
                                        "frame_count": count}}}], [])
            path, _ = self.save(project)
            loaded = do_load_project({"path": path})
            self.assertEqual(
                loaded["project"]["graph"]["nodes"][0]["state"], "dirty")
            self.assertEqual(len(loaded["warnings"]), 1)

    def test_cycle_fake_port_duplicate_input_rejected(self):
        nodes = [{"id": "a", "type": "colorCorrector", "params": {}},
                 {"id": "b", "type": "gamut", "params": {}},
                 {"id": "c", "type": "loader", "params": {}}]
        cases = [
            # 成环 a→b→a
            [{"from_node": "a", "from_port": "image",
              "to_node": "b", "to_port": "image"},
             {"from_node": "b", "from_port": "image",
              "to_node": "a", "to_port": "image"}],
            # 假端口
            [{"from_node": "c", "from_port": "nope",
              "to_node": "a", "to_port": "image"}],
            [{"from_node": "c", "from_port": "image",
              "to_node": "a", "to_port": "nope"}],
            # 同一输入口两条线
            [{"from_node": "c", "from_port": "image",
              "to_node": "a", "to_port": "image"},
             {"from_node": "b", "from_port": "image",
              "to_node": "a", "to_port": "image"}],
        ]
        for conns in cases:
            with self.assertRaises(BridgeError) as ctx:
                self.save(sample_project(nodes, conns))
            self.assertEqual(ctx.exception.code, "PROJECT_INVALID", conns)


class TestParamTypes(Base):
    def test_as_int_rejects_numeric_string(self):
        with self.assertRaises(BridgeError) as ctx:
            _as_int({"x": "25"}, "x", 0, 0, 100, "帧号")
        self.assertEqual(ctx.exception.code, "PARAM_INVALID")

    def test_sam2_fill_hole_banana_rejected(self):
        from matte_tasks import do_sam2_track
        src = make_frames(os.path.join(self.tmp, "src"), range(2))
        with self.assertRaises(BridgeError) as ctx:
            do_sam2_track({"frame_dir": src, "points": [[1, 1]],
                           "fill_hole": "banana"})
        self.assertEqual(ctx.exception.code, "PARAM_INVALID")
        self.assertIn("填洞", ctx.exception.message)

    def test_node_params_string_rejected(self):
        src = make_frames(os.path.join(self.tmp, "src"), range(1))
        with self.assertRaises(BridgeError) as ctx:
            do_color_corrector({
                "input_pattern": os.path.join(src, "frame_%04d.png"),
                "out_dir": self.out(), "node_params": "banana"})
        self.assertEqual(ctx.exception.code, "PARAM_INVALID")
        with self.assertRaises(BridgeError):
            do_loader_node({"frame_dir": src, "out_dir": self.out("o2"),
                            "node_params": "banana"})


class TestPartialAndErrorLog(Base):
    def install_task(self):
        task = {"partial": {}, "stop_event": threading.Event(),
                "paused": False}
        old = task_control._current_task
        task_control._current_task = task
        self.addCleanup(setattr, task_control, "_current_task", old)
        return task

    def test_color_merge_loader_set_partial(self):
        task = self.install_task()
        src = make_frames(os.path.join(self.tmp, "src"), range(2))
        do_color_corrector({
            "input_pattern": os.path.join(src, "frame_%04d.png"),
            "out_dir": self.out("c"), "node_id": "n-color"})
        self.assertEqual(task["partial"]["out_dir"], self.out("c"))
        self.assertEqual(task["partial"]["written"], 2)
        do_merge({
            "background_pattern": os.path.join(src, "frame_%04d.png"),
            "foreground_pattern": os.path.join(src, "frame_%04d.png"),
            "out_dir": self.out("m"), "node_id": "n-merge"})
        self.assertEqual(task["partial"]["out_dir"], self.out("m"))
        do_loader_node({"frame_dir": src, "out_dir": self.out("l"),
                        "node_id": "n-loader"})
        self.assertEqual(task["partial"]["out_dir"], self.out("l"))
        self.assertEqual(task["partial"]["written"], 2)

    def test_error_log_path_is_directory_unreadable(self):
        old = error_log.LOG_DIR
        error_log.LOG_DIR = self.tmp
        self.addCleanup(setattr, error_log, "LOG_DIR", old)
        os.makedirs(os.path.join(self.tmp, "抠像.log"))
        got = error_log.do_get_error_log({"window": "抠像"})
        self.assertTrue(got["unreadable"])
        self.assertEqual(got["count"], 0)


class TestDownloadDrip(Base):
    def test_slow_drip_progress_and_cancel_keeps_part(self):
        from download_manager import DownloadTask
        payload = b"PK" + b"x" * 200000

        class Handler(http.server.BaseHTTPRequestHandler):
            def do_GET(self):
                self.send_response(200)
                self.send_header("Content-Length", str(len(payload)))
                self.end_headers()
                self.wfile.write(payload[:5000])
                self.wfile.flush()
                time.sleep(1.2)
                try:
                    self.wfile.write(payload[5000:])
                except (BrokenPipeError, ConnectionResetError):
                    pass

            def log_message(self, *args):
                pass

        server = http.server.ThreadingHTTPServer(("127.0.0.1", 0), Handler)
        threading.Thread(target=server.serve_forever, daemon=True).start()
        self.addCleanup(server.shutdown)
        reports = []
        task = DownloadTask(
            {"id": "m", "file": "m.pth", "size_mb": 0}, self.tmp,
            on_progress=lambda t: reports.append(t.downloaded))
        task.status = "downloading"
        url = "http://127.0.0.1:%d/m.pth" % server.server_address[1]
        thread = threading.Thread(target=task._download_from, args=(url,),
                                  daemon=True)
        thread.start()
        deadline = time.time() + 5
        while time.time() < deadline and task.downloaded == 0:
            time.sleep(0.05)
        # 滴流的第一小块就应有进度（以前攒满 256KiB 才报，一直是 0）
        self.assertGreater(task.downloaded, 0)
        self.assertTrue(any(r > 0 for r in reports))
        task.cancel()
        thread.join(timeout=10)
        self.assertFalse(thread.is_alive())
        # 取消保留已读部分在 .part 里，能断点续传
        self.assertGreaterEqual(os.path.getsize(task.part), 5000)


if __name__ == "__main__":
    unittest.main()
