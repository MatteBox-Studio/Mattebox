# -*- coding: utf-8 -*-
"""第二轮核心深挖回归测试：桥坏输入不崩、序列假成功、下载截断假成功、
导出坏帧中文错、参数类型校验。每个测试对应一个实测查出的问题。"""
import hashlib
import os
import sys
import tempfile
import threading
import time
import unittest
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

sys.path.insert(0, os.path.join(os.path.dirname(__file__), "..", "bridge"))

import mattebox_bridge as bridge  # noqa: E402
from common import BridgeError  # noqa: E402


def _img(path, size=(64, 48), color=(200, 0, 0), mode="RGB"):
    from PIL import Image
    os.makedirs(os.path.dirname(path), exist_ok=True)
    Image.new(mode, size, color if mode == "RGB" else 128).save(path)


class TestDispatchBadTypes(unittest.TestCase):
    def test_method_list_does_not_crash_bridge(self):
        msgs = []
        orig = bridge._emit
        bridge._emit = msgs.append
        try:
            bridge.dispatch_request({"id": 1, "method": ["x"], "params": {}})
            bridge.dispatch_request({"id": 2, "method": {"a": 1}, "params": {}})
            bridge.dispatch_request({"id": 3, "method": 123, "params": {}})
        finally:
            bridge._emit = orig
        self.assertEqual([m["error"]["code"] for m in msgs],
                         ["BAD_JSON"] * 3)


class TestSequenceImport(unittest.TestCase):
    def test_corrupt_png_sequence_rejected(self):
        with tempfile.TemporaryDirectory() as d:
            seq = os.path.join(d, "seq")
            os.makedirs(seq)
            for i in range(2):
                with open(os.path.join(seq, "frame_%04d.png" % i), "w") as f:
                    f.write("not a png")
            with self.assertRaises(BridgeError) as ctx:
                bridge.do_import_video({"path": seq})
            self.assertEqual(ctx.exception.code, "SEQUENCE_FRAME_CORRUPT")

    def test_mixed_size_sequence_rejected(self):
        with tempfile.TemporaryDirectory() as d:
            seq = os.path.join(d, "seq")
            _img(os.path.join(seq, "frame_0000.png"), (64, 48))
            _img(os.path.join(seq, "frame_0001.png"), (32, 24))
            with self.assertRaises(BridgeError) as ctx:
                bridge.do_import_video({"path": seq})
            self.assertEqual(ctx.exception.code, "SEQUENCE_FRAME_MISMATCH")

    def test_natural_sort_unpadded_names(self):
        with tempfile.TemporaryDirectory() as d:
            seq = os.path.join(d, "seq")
            for i, c in ((1, 10), (2, 20), (10, 100)):
                _img(os.path.join(seq, "frame_%d.png" % i), (8, 8), (c, 0, 0))
            info = bridge.do_import_video({"path": seq})
            from PIL import Image
            got = [Image.open(os.path.join(
                info["frame_dir"], "frame_%04d.png" % i)).getpixel((0, 0))[0]
                for i in range(3)]
            self.assertEqual(got, [10, 20, 100])

    def test_bad_types_and_fps_zero(self):
        for params in ({"path": ["x"]}, {"path": 123},
                       {"sequence_files": "a.png"},
                       {"sequence_files": [123]},
                       {"sequence_files": True}):
            with self.assertRaises(BridgeError, msg=str(params)):
                bridge.do_import_video(params)
        with tempfile.TemporaryDirectory() as d:
            f = os.path.join(d, "frame_0000.png")
            _img(f)
            with self.assertRaises(BridgeError) as ctx:
                bridge.do_import_video({"sequence_files": [f], "fps": 0})
            self.assertEqual(ctx.exception.code, "PARAM_INVALID")
            with self.assertRaises(BridgeError):
                bridge.do_import_video({"sequence_files": [f, f]})


class TestMatteParams(unittest.TestCase):
    def _frame_dir(self, d):
        fd = os.path.join(d, "frames")
        for i in range(3):
            _img(os.path.join(fd, "frame_%04d.png" % i))
        return fd

    def test_sam2_labels_and_no_prompt(self):
        with tempfile.TemporaryDirectory() as d:
            fd = self._frame_dir(d)
            base = {"frame_dir": fd, "points": [[10, 10]], "labels": [1]}
            for mod in ({"labels": 5}, {"labels": "1"}, {"labels": [2]},
                        {"labels": [True]}, {"points": None, "labels": None},
                        {"video_width": 64.5}, {"video_width": 10 ** 9},
                        {"out_dir": 123}):
                with self.assertRaises(BridgeError, msg=str(mod)) as ctx:
                    bridge.METHODS["sam2Track"](dict(base, **mod))
                self.assertEqual(ctx.exception.code, "PARAM_INVALID")

    def test_matanyone2_model_type_and_range(self):
        for params in ({"model": 123}, {"model": None},
                       {"max_size": 10 ** 12},
                       {"start_frame": 5, "end_frame": 2},
                       {"video": 123}):
            with self.assertRaises(BridgeError, msg=str(params)):
                bridge.METHODS["matanyone2Matte"](params)

    def test_matte_rejects_other_module_model(self):
        from unittest import mock
        import matte_tasks
        with mock.patch.object(matte_tasks, "require_module"):
            with self.assertRaises(BridgeError) as ctx:
                matte_tasks.do_matanyone2_matte(
                    {"model": "corridorkey_green"})
        self.assertEqual(ctx.exception.code, "MODEL_UNSUPPORTED")
        self.assertIn("CorridorKey", ctx.exception.message)

    def test_matanyone1_uses_same_matte_runner(self):
        from unittest import mock
        import matte_tasks
        from models_catalog import by_id
        with tempfile.TemporaryDirectory() as d:
            video = os.path.join(d, "clip.mp4")
            mask = os.path.join(d, "mask.png")
            out = os.path.join(d, "out")
            os.makedirs(out)
            for path in (video, mask):
                with open(path, "wb") as handle:
                    handle.write(b"x")
            captured = {}

            def fake_runner(module, payload, **_kw):
                captured["module"] = module
                captured["payload"] = payload
                return {"ok": True, "fg": ["fg"], "alpha": ["alpha"]}

            with mock.patch.object(matte_tasks, "require_module"), \
                    mock.patch.object(
                        matte_tasks, "require_model",
                        return_value=(by_id("matanyone"),
                                      os.path.join(d, "matanyone.pth"))), \
                    mock.patch.object(
                        matte_tasks, "_check_mask_video_size",
                        return_value=None), \
                    mock.patch.object(
                        matte_tasks, "_probe_video_frames",
                        return_value=None), \
                    mock.patch.object(
                        matte_tasks, "run_runner", fake_runner):
                result = matte_tasks.do_matanyone2_matte(
                    {"model": "matanyone", "video": video,
                     "mask": mask, "out_dir": out, "warmup": 2})
        self.assertEqual(captured["module"], "matanyone2")
        self.assertTrue(captured["payload"]["model_path"].endswith(
            "matanyone.pth"))
        self.assertEqual(result["fg"], ["fg"])


class TestExportBadInput(unittest.TestCase):
    def _seqs(self, d, n=3):
        fg, al = os.path.join(d, "fg"), os.path.join(d, "al")
        for i in range(n):
            _img(os.path.join(fg, "fg_%04d.png" % i))
            _img(os.path.join(al, "alpha_%04d.png" % i), mode="L")
        return {"fg_pattern": os.path.join(fg, "fg_%04d.png"),
                "alpha_pattern": os.path.join(al, "alpha_%04d.png"),
                "out_dir": os.path.join(d, "out")}

    def test_pattern_type_bool_and_prefix(self):
        with tempfile.TemporaryDirectory() as d:
            base = self._seqs(d)
            for mod in ({"fg_pattern": 123}, {"export_fg": "banana"},
                        {"export_fg": None}, {"prefix": "a\nb"},
                        {"prefix": "clip. "}, {"prefix": "a" * 300},
                        {"in_frame": 10}):
                with self.assertRaises(BridgeError, msg=str(mod)):
                    bridge.do_export(dict(base, **mod))

    def test_corrupt_frame_chinese_error_no_partial(self):
        with tempfile.TemporaryDirectory() as d:
            base = self._seqs(d)
            with open(os.path.join(d, "fg", "fg_0001.png"), "w") as f:
                f.write("garbage")
            with self.assertRaises(BridgeError) as ctx:
                bridge.do_export(base)
            self.assertEqual(ctx.exception.code, "EXPORT_FRAME_CORRUPT")
            self.assertIn("读不出来", ctx.exception.message)
            out = base["out_dir"]
            leftovers = os.listdir(out) if os.path.isdir(out) else []
            self.assertEqual(leftovers, [])


class TestApplyRefinedCorrupt(unittest.TestCase):
    def test_corrupt_refined_rejected(self):
        with tempfile.TemporaryDirectory() as d:
            al, ref = os.path.join(d, "al"), os.path.join(d, "ref")
            for i in range(2):
                _img(os.path.join(al, "alpha_%04d.png" % i), mode="L")
            os.makedirs(ref)
            with open(os.path.join(ref, "alpha_0001.png"), "w") as f:
                f.write("garbage")
            with self.assertRaises(BridgeError):
                bridge.do_apply_refined({
                    "alpha_pattern": os.path.join(al, "alpha_%04d.png"),
                    "refined_dir": ref, "out_dir": os.path.join(d, "m")})
            with self.assertRaises(BridgeError):
                bridge.do_apply_refined({
                    "alpha_pattern": 123, "refined_dir": ref,
                    "out_dir": os.path.join(d, "m")})


class _Handler(BaseHTTPRequestHandler):
    mode = "ok"
    data = b"PK" + b"x" * 500000

    def log_message(self, *args):
        pass

    def do_GET(self):
        if self.mode == "truncate":
            self.send_response(200)
            self.send_header("Content-Length", str(len(self.data)))
            self.end_headers()
            self.wfile.write(self.data[:1000])
            self.connection.close()
            return
        if self.mode == "badlen":
            self.send_response(200)
            self.send_header("Content-Length", "banana")
            self.end_headers()
            self.wfile.write(self.data)
            return
        if self.mode == "empty":
            self.send_response(200)
            self.send_header("Content-Length", "0")
            self.end_headers()
            return
        self.send_response(200)
        self.send_header("Content-Length", str(len(self.data)))
        self.end_headers()
        self.wfile.write(self.data)


class TestDownloadTruncated(unittest.TestCase):
    def setUp(self):
        self.srv = ThreadingHTTPServer(("127.0.0.1", 0), _Handler)
        threading.Thread(target=self.srv.serve_forever, daemon=True).start()
        self.url = "http://127.0.0.1:%d/m.pth" % self.srv.server_address[1]

    def tearDown(self):
        self.srv.shutdown()
        self.srv.server_close()

    def _run(self, mode):
        from download_manager import DownloadManager
        _Handler.mode = mode
        tmp = tempfile.mkdtemp()
        mgr = DownloadManager(tmp, max_parallel=1)
        model = {"id": "m1", "module": "sam2", "file": "m1.pth",
                 "size_mb": None, "sha256": None, "url": self.url,
                 "mirror_url": None}
        task = mgr.start(model)
        for _ in range(100):
            if task.status in ("done", "error", "cancelled"):
                break
            time.sleep(0.1)
        return task, os.path.join(tmp, "sam2", "m1.pth")

    def test_truncated_not_done_part_kept(self):
        task, dest = self._run("truncate")
        self.assertEqual(task.status, "error")
        self.assertIn("中途断了", task.error)
        self.assertFalse(os.path.exists(dest))
        self.assertTrue(os.path.exists(dest + ".part"))

    def test_empty_body_not_done(self):
        task, dest = self._run("empty")
        self.assertEqual(task.status, "error")
        self.assertFalse(os.path.exists(dest))

    def test_bad_content_length_does_not_hang(self):
        task, dest = self._run("badlen")
        self.assertEqual(task.status, "done")
        self.assertEqual(os.path.getsize(dest), len(_Handler.data))
        # 没 size/sha 时不许谎称大小校验通过
        self.assertNotIn("大小校验通过", task.message)

    def test_pause_cancel_bad_model_id(self):
        self.assertEqual(bridge.do_pause_download(
            {"model_id": ["x"]})["status"], "idle")
        self.assertEqual(bridge.do_cancel_download(
            {"model_id": ["x"]})["status"], "idle")


class TestTrimapValidation(unittest.TestCase):
    def test_bad_trimap_params(self):
        import numpy as np
        import trimap
        mask = np.full((9, 9), 255, np.uint8)
        for args in ((mask, float("nan")), (mask, 0.5, -5, 10),
                     (mask, 0.5, 10 ** 6, 10),
                     (np.zeros((4, 4, 3), np.uint8),)):
            with self.assertRaises(ValueError, msg=str(args[1:])):
                trimap.make_trimap(*args)


if __name__ == "__main__":
    unittest.main()
