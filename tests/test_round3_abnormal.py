# -*- coding: utf-8 -*-
"""第三轮异常路径回归测试：超大帧数排序、缺帧计算、下载取消已完成、
下载操作保序、导出覆盖输入、合并先校验、导入失败不毁旧帧、日志限长。
每个测试对应一个实测查出的问题。"""
import os
import sys
import tempfile
import threading
import time
import unittest

sys.path.insert(0, os.path.join(os.path.dirname(__file__), "..", "bridge"))

import mattebox_bridge as bridge  # noqa: E402
import exporters  # noqa: E402
from common import BridgeError, _expand_pattern  # noqa: E402
from download_manager import DownloadManager, DownloadTask  # noqa: E402
from export_validation import _check_continuous  # noqa: E402


def _img(path, size=(64, 48), color=(200, 0, 0)):
    from PIL import Image
    os.makedirs(os.path.dirname(path), exist_ok=True)
    Image.new("RGB", size, color).save(path)


class TestFrameOrderOver9999(unittest.TestCase):
    def test_expand_pattern_numeric_order(self):
        with tempfile.TemporaryDirectory() as d:
            for i in (0, 9998, 9999, 10000, 10001):
                open(os.path.join(d, "fg_%04d.png" % i), "wb").close()
            names = [os.path.basename(p) for p in
                     _expand_pattern(os.path.join(d, "fg_%04d.png"))]
            self.assertEqual(names, ["fg_0000.png", "fg_9998.png",
                                     "fg_9999.png", "fg_10000.png",
                                     "fg_10001.png"])

    def test_expand_pattern_prefix_with_digits(self):
        with tempfile.TemporaryDirectory() as d:
            for i in (9999, 10000):
                open(os.path.join(d, "clip2_fg_%04d.png" % i), "wb").close()
            names = [os.path.basename(p) for p in
                     _expand_pattern(os.path.join(d, "clip2_fg_%04d.png"))]
            self.assertEqual(names, ["clip2_fg_9999.png",
                                     "clip2_fg_10000.png"])

    def test_exporters_pattern_numeric_order(self):
        with tempfile.TemporaryDirectory() as d:
            for i in (9999, 10000):
                open(os.path.join(d, "fg_%04d.png" % i), "wb").close()
            names = [os.path.basename(p) for p in
                     exporters._pattern_files(os.path.join(d, "fg_%04d.png"))]
            self.assertEqual(names, ["fg_9999.png", "fg_10000.png"])


class TestCheckContinuousHugeGap(unittest.TestCase):
    def test_huge_gap_does_not_expand_list(self):
        start = time.time()
        with self.assertRaises(BridgeError) as ctx:
            _check_continuous(["/x/fg_0000.png", "/x/fg_99999999.png"],
                              "p", "前景")
        self.assertLess(time.time() - start, 2.0)
        self.assertIn("缺了", ctx.exception.message)


class TestDownloadCancelTerminalStates(unittest.TestCase):
    def _mgr_task(self, d, status):
        model = {"id": "x", "module": "sam2", "file": "x.pth",
                 "size_mb": None}
        mgr = DownloadManager(d)
        task = DownloadTask(model, d)
        task.status = status
        mgr._tasks["x"] = task
        return mgr, task

    def test_cancel_done_keeps_done(self):
        with tempfile.TemporaryDirectory() as d:
            mgr, task = self._mgr_task(d, "done")
            mgr.cancel("x")
            self.assertEqual(task.status, "done")

    def test_cancel_error_keeps_error(self):
        with tempfile.TemporaryDirectory() as d:
            mgr, task = self._mgr_task(d, "error")
            task.error = "boom"
            mgr.cancel("x")
            self.assertEqual(task.status, "error")
            self.assertEqual(task.error, "boom")

    def test_pause_done_sets_no_flag(self):
        with tempfile.TemporaryDirectory() as d:
            mgr, task = self._mgr_task(d, "done")
            mgr.pause("x")
            self.assertEqual(task.status, "done")
            self.assertFalse(task._pause.is_set())

    def test_cancel_paused_reports_event(self):
        with tempfile.TemporaryDirectory() as d:
            mgr, task = self._mgr_task(d, "paused")
            events = []
            task.on_progress = lambda t: events.append(t.status)
            mgr.cancel("x")
            self.assertEqual(task.status, "cancelled")
            self.assertEqual(events, ["cancelled"])


class TestDownloadOpsOrdered(unittest.TestCase):
    def test_download_ops_run_in_dispatch_order(self):
        # downloadModel 对未知模型报错、pause/cancel 回 idle：
        # 三条连发，回包顺序必须和发出顺序一致（单队列保序）。
        msgs = []
        orig = bridge._emit
        bridge._emit = msgs.append
        try:
            bridge.dispatch_request(
                {"id": 101, "method": "downloadModel",
                 "params": {"model_id": "不存在的模型"}})
            bridge.dispatch_request(
                {"id": 102, "method": "cancelDownload",
                 "params": {"model_id": "不存在的模型"}})
            bridge.dispatch_request(
                {"id": 103, "method": "pauseDownload",
                 "params": {"model_id": "不存在的模型"}})
            deadline = time.time() + 10
            while len(msgs) < 3 and time.time() < deadline:
                time.sleep(0.05)
        finally:
            bridge._emit = orig
        self.assertEqual([m["id"] for m in msgs], [101, 102, 103])


class TestExportOverlapInput(unittest.TestCase):
    def test_export_into_input_dir_same_prefix_rejected(self):
        with tempfile.TemporaryDirectory() as d:
            fg = [os.path.join(d, "clip_fg_%04d.png" % i) for i in range(2)]
            al = [os.path.join(d, "alpha_%04d.png" % i) for i in range(2)]
            for p in fg + al:
                _img(p)
            with self.assertRaises(ValueError):
                exporters.write_png_sequence(fg, al, d, "clip", which="fg")
            # 输入文件必须还在（以前清旧帧先把它们删了）
            for p in fg:
                self.assertTrue(os.path.isfile(p), p)


class TestApplyRefinedValidateFirst(unittest.TestCase):
    def test_bad_refined_keeps_previous_merged(self):
        with tempfile.TemporaryDirectory() as d:
            matte = os.path.join(d, "matte")
            refined = os.path.join(d, "refined")
            out = os.path.join(d, "out")
            merged = os.path.join(out, "refined_merged")
            for i in range(2):
                _img(os.path.join(matte, "alpha_%04d.png" % i))
                _img(os.path.join(merged, "alpha_%04d.png" % i),
                     color=(0, 200, 0))
            # 坏精修帧（文本改名）+ mtime 比 matte 新，免得被 stale 丢弃
            bad = os.path.join(refined, "alpha_0000.png")
            os.makedirs(refined, exist_ok=True)
            with open(bad, "w") as f:
                f.write("not a png")
            future = time.time() + 100
            os.utime(bad, (future, future))
            with self.assertRaises(BridgeError):
                bridge.do_apply_refined({
                    "alpha_pattern": os.path.join(matte, "alpha_%04d.png"),
                    "refined_dir": refined, "out_dir": out})
            # 上次合并结果不能被清掉
            self.assertTrue(os.path.isfile(
                os.path.join(merged, "alpha_0000.png")))
            self.assertTrue(os.path.isfile(
                os.path.join(merged, "alpha_0001.png")))

    def test_merged_dir_is_source_rejected(self):
        with tempfile.TemporaryDirectory() as d:
            out = os.path.join(d, "out")
            merged = os.path.join(out, "refined_merged")
            refined = os.path.join(d, "refined")
            _img(os.path.join(merged, "alpha_0000.png"))
            _img(os.path.join(refined, "alpha_0000.png"))
            with self.assertRaises(BridgeError):
                bridge.do_apply_refined({
                    "alpha_pattern": os.path.join(merged, "alpha_%04d.png"),
                    "refined_dir": refined, "out_dir": out})
            self.assertTrue(os.path.isfile(
                os.path.join(merged, "alpha_0000.png")))


class TestImportFailureKeepsOldFrames(unittest.TestCase):
    def test_sequence_reimport_failure_keeps_old(self):
        with tempfile.TemporaryDirectory() as d:
            seq = os.path.join(d, "seq")
            for i in range(2):
                _img(os.path.join(seq, "frame_%04d.png" % i))
            info = bridge.do_import_video({"path": seq})
            frame_dir = info["frame_dir"]
            self.assertTrue(os.path.isfile(
                os.path.join(frame_dir, "frame_0001.png")))
            # 第二次导入混进坏帧：校验失败，旧帧必须还在，
            # 暂存区不能残留。
            with open(os.path.join(seq, "frame_0002.png"), "w") as f:
                f.write("not a png")
            with self.assertRaises(BridgeError):
                bridge.do_import_video({"path": seq})
            self.assertTrue(os.path.isfile(
                os.path.join(frame_dir, "frame_0001.png")))
            leftovers = [n for n in os.listdir(d) if ".staging-" in n]
            self.assertEqual(leftovers, [])

    def test_sequence_import_lock_released(self):
        with tempfile.TemporaryDirectory() as d:
            seq = os.path.join(d, "seq")
            _img(os.path.join(seq, "frame_0000.png"))
            info = bridge.do_import_video({"path": seq})
            self.assertFalse(os.path.exists(
                os.path.join(info["frame_dir"], ".lock")))
            # 连导两次不被自己的锁拦
            info2 = bridge.do_import_video({"path": seq})
            self.assertEqual(info2["frame_count"], 1)


class TestErrorLogCaps(unittest.TestCase):
    def test_long_message_and_window_capped(self):
        import error_log
        with tempfile.TemporaryDirectory() as d:
            orig = error_log.LOG_DIR
            error_log.LOG_DIR = d
            try:
                error_log._log_error("窗" * 500, "m", "CODE", "x" * 100000)
                files = os.listdir(d)
                self.assertEqual(len(files), 1)
                self.assertLess(len(files[0]), 100)
                with open(os.path.join(d, files[0]), encoding="utf-8") as f:
                    line = f.read()
                self.assertLess(len(line), 5000)
            finally:
                error_log.LOG_DIR = orig


if __name__ == "__main__":
    unittest.main()
