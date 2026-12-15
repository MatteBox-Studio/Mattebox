# -*- coding: utf-8 -*-
"""停止按钮 + 按窗口分错误日志的回归测试：起真实桥子进程对话。

覆盖（CC 2026-12-10 决定）：
  - 没任务时点停止：不报错、不假装停了，回 stopped:false + state:idle。
  - 导出跑一半点停止：导出回 TASK_STOPPED（不算成功），停止回
    stopped:true，半成品帧留在原地但比总数少。
  - 停完再点停止：第二次回 idle。
  - 任务跑完再点停止：回 finished/idle，不报错。
  - 失败的请求按 window 记进对应窗口的日志文件；别的窗口读不到；
    getErrorLog 只回这个窗口的出错行。
  - 导出器本身：stop_event 置位时 write_png_sequence 抛 ExportStopped。
"""
import json
import os
import subprocess
import sys
import tempfile
import threading
import time
import unittest

import numpy as np
from PIL import Image

sys.path.insert(0, os.path.join(os.path.dirname(__file__), "..", "bridge"))
import exporters  # noqa: E402
from exporters import ExportStopped  # noqa: E402

BRIDGE = os.path.join(os.path.dirname(__file__), "..", "bridge", "mattebox_bridge.py")
APP_DIR = os.path.join(os.path.dirname(__file__), "..")
LOG_DIR = os.path.join(APP_DIR, "logs")


class Bridge:
    def __init__(self):
        self.proc = subprocess.Popen(
            [sys.executable, BRIDGE],
            stdin=subprocess.PIPE, stdout=subprocess.PIPE,
            stderr=subprocess.PIPE, text=True, bufsize=1)
        self._next = 1

    def send(self, method, params=None):
        req = {"id": self._next, "method": method, "params": params or {}}
        self._next += 1
        self.proc.stdin.write(json.dumps(req) + "\n")
        self.proc.stdin.flush()
        return req["id"]

    def read(self, timeout=30):
        line = self.proc.stdout.readline()
        assert line, "桥没有回包（可能崩了）"
        return json.loads(line)

    def call(self, method, params=None):
        req_id = self.send(method, params)
        resp = self.read()
        assert resp.get("id") == req_id, "回包 id 对不上：%s" % resp
        return resp

    def close(self):
        try:
            self.proc.stdin.close()
        except BrokenPipeError:
            pass
        self.proc.wait(timeout=10)


def _make_frames(d, n=120, size=256):
    """造 n 帧前景/alpha PNG（256x256，写 PNG 够慢，导出要跑几秒，
    停止才来得及在中间进来）。"""
    fg_pat = os.path.join(d, "fg_%04d.png")
    al_pat = os.path.join(d, "alpha_%04d.png")
    img = np.zeros((size, size, 3), dtype=np.uint8)
    img[:, :, 0] = 200
    for i in range(n):
        Image.fromarray(img).save(fg_pat % i)
        Image.fromarray(img[:, :, 0]).save(al_pat % i)
    return fg_pat, al_pat


def _wait_export_started(out_dir, total, timeout=20):
    """等导出真写出第一帧、又还没写完，再返回。

    以前固定睡 0.3 秒：机器快时 60 帧可能已经导完，停止自然
    回没停，test_stop_twice 就时好时坏（存量时序竞态，不是
    产品 bug）。轮询输出目录才是确定性的。"""
    deadline = time.time() + timeout
    while time.time() < deadline:
        if os.path.isdir(out_dir):
            written = [f for f in os.listdir(out_dir)
                       if f.startswith("t_fg_")]
            if 0 < len(written) < total:
                return
        time.sleep(0.01)
    raise AssertionError("导出一直没开始写帧")


class TestStop(unittest.TestCase):
    def setUp(self):
        self.b = Bridge()

    def tearDown(self):
        self.b.close()

    def test_stop_with_no_task(self):
        r = self.b.call("stopTask")
        self.assertTrue(r["ok"])
        self.assertFalse(r["result"]["stopped"])
        self.assertEqual(r["result"]["state"], "idle")

    def test_stop_task_with_thread_not_yet_assigned(self):
        # R22：try_start_task 建了记录、工作线程还没赋上去的空档
        # 里点停止，do_stop_task 直接 task["thread"].join() 会报
        # AttributeError。NDJSON 主循环里这个空档到不了（建记录
        # 和起线程在同一次请求处理里），但直接调也别崩。
        # D-5：第 27 轮改了——线程还没赋上去时根本没有东西可停，
        # 以前回 stopped:true 是谎报，还占着任务位。现在回 idle，
        # 并且清掉这条占位记录。
        import task_control as tc
        task = tc.try_start_task(999, "export")
        try:
            self.assertIsNone(task["thread"])
            r = tc.do_stop_task({})
            self.assertFalse(r["stopped"])
            self.assertEqual(r["state"], "idle")
            self.assertIsNone(tc.current_task())
        finally:
            tc.finish_task(task)

    def test_stop_mid_export(self):
        with tempfile.TemporaryDirectory() as d:
            fg_pat, al_pat = _make_frames(d)
            out_dir = os.path.join(d, "out")
            exp_id = self.b.send("export", {
                "fg_pattern": fg_pat, "alpha_pattern": al_pat,
                "format": "png_sequence", "out_dir": out_dir,
                "prefix": "t", "fps": 25, "window": "导出"})
            time.sleep(0.5)  # 让导出先跑起来，再点停止
            stop_id = self.b.send("stopTask")
            # 先到的是导出回包（stop 要等导出线程收尾才回）：
            r_exp = self.b.read()
            self.assertEqual(r_exp["id"], exp_id)
            self.assertFalse(r_exp["ok"], "被停的导出不能算成功：%s" % r_exp)
            self.assertEqual(r_exp["error"]["code"], "TASK_STOPPED")
            self.assertIn("partial", r_exp["error"])
            r_stop = self.b.read()
            self.assertEqual(r_stop["id"], stop_id)
            self.assertTrue(r_stop["ok"])
            self.assertTrue(r_stop["result"]["stopped"])
            self.assertEqual(r_stop["result"]["state"], "stopped")
            # 半成品在，但比总数少，不完整：
            written = [f for f in os.listdir(out_dir)
                       if f.startswith("t_fg_")]
            self.assertGreater(len(written), 0)
            self.assertLess(len(written), 120)

    def test_stop_twice(self):
        with tempfile.TemporaryDirectory() as d:
            fg_pat, al_pat = _make_frames(d, n=240)
            out_dir = os.path.join(d, "out")
            self.b.send("export", {
                "fg_pattern": fg_pat, "alpha_pattern": al_pat,
                "format": "png_sequence", "out_dir": out_dir,
                "prefix": "t", "fps": 25, "window": "导出"})
            _wait_export_started(out_dir, 240)
            self.b.send("stopTask")
            self.b.read()  # 导出回包
            r1 = self.b.read()  # 停止回包
            self.assertTrue(r1["result"]["stopped"])
            r2 = self.b.call("stopTask")
            self.assertFalse(r2["result"]["stopped"])
            self.assertEqual(r2["result"]["state"], "idle")

    def test_stop_after_finished(self):
        with tempfile.TemporaryDirectory() as d:
            fg_pat, al_pat = _make_frames(d, n=3, size=32)
            out_dir = os.path.join(d, "out")
            r = self.b.call("export", {
                "fg_pattern": fg_pat, "alpha_pattern": al_pat,
                "format": "png_sequence", "out_dir": out_dir,
                "prefix": "t", "fps": 25, "window": "导出"})
            self.assertTrue(r["ok"], r)
            r2 = self.b.call("stopTask")
            self.assertFalse(r2["result"]["stopped"])
            self.assertIn(r2["result"]["state"], ("idle", "finished"))

    def test_stop_then_restart_immediately(self):
        # 停完马上重开：任务状态要清干净，不然新任务会被
        # TASK_ALREADY_RUNNING 拦下来；重开要能跑完，半成品会被覆盖。
        with tempfile.TemporaryDirectory() as d:
            fg_pat, al_pat = _make_frames(d, n=240)
            out_dir = os.path.join(d, "out")
            self.b.send("export", {
                "fg_pattern": fg_pat, "alpha_pattern": al_pat,
                "format": "png_sequence", "out_dir": out_dir,
                "prefix": "t", "fps": 25, "window": "导出"})
            _wait_export_started(out_dir, 240)
            self.b.send("stopTask")
            self.b.read()  # 导出回包
            r1 = self.b.read()  # 停止回包
            self.assertTrue(r1["result"]["stopped"])
            r = self.b.call("export", {
                "fg_pattern": fg_pat, "alpha_pattern": al_pat,
                "format": "png_sequence", "out_dir": out_dir,
                "prefix": "t", "fps": 25, "window": "导出"})
            self.assertTrue(r["ok"], r)
            self.assertEqual(r["result"]["frames"], 240)

    def test_double_stop_back_to_back(self):
        # 连点两次停止：第一次真停了，第二次回 idle，别两次都报 stopped。
        with tempfile.TemporaryDirectory() as d:
            fg_pat, al_pat = _make_frames(d, n=240)
            out_dir = os.path.join(d, "out")
            self.b.send("export", {
                "fg_pattern": fg_pat, "alpha_pattern": al_pat,
                "format": "png_sequence", "out_dir": out_dir,
                "prefix": "t", "fps": 25, "window": "导出"})
            _wait_export_started(out_dir, 240)
            first_id = self.b.send("stopTask")
            second_id = self.b.send("stopTask")
            r_exp = self.b.read()
            self.assertEqual(r_exp["error"]["code"], "TASK_STOPPED")
            r1 = self.b.read()
            self.assertEqual(r1["id"], first_id)
            self.assertTrue(r1["result"]["stopped"])
            r2 = self.b.read()
            self.assertEqual(r2["id"], second_id)
            self.assertFalse(r2["result"]["stopped"])
            self.assertEqual(r2["result"]["state"], "idle")

    def test_second_long_task_while_busy(self):
        with tempfile.TemporaryDirectory() as d:
            fg_pat, al_pat = _make_frames(d, n=240)
            out_dir = os.path.join(d, "out")
            self.b.send("export", {
                "fg_pattern": fg_pat, "alpha_pattern": al_pat,
                "format": "png_sequence", "out_dir": out_dir,
                "prefix": "t", "fps": 25, "window": "导出"})
            time.sleep(0.2)
            r = self.b.call("export", {
                "fg_pattern": fg_pat, "alpha_pattern": al_pat,
                "format": "png_sequence", "out_dir": out_dir,
                "prefix": "t2", "fps": 25, "window": "导出"})
            self.assertFalse(r["ok"])
            self.assertEqual(r["error"]["code"], "TASK_ALREADY_RUNNING")
            self.b.send("stopTask")
            self.b.read()  # 第一个导出回包
            self.b.read()  # 停止回包


class TestErrorLog(unittest.TestCase):
    def setUp(self):
        # 预置日志隔离：仓库 logs/ 里可能已有上次运行/真机留下的
        # 精修/导出日志，setUp 先清掉再起桥，断言 count 不受存量
        # 污染（以前只在 tearDown 清，预置日志时必挂）。
        for name in ("精修.log", "导出.log"):
            try:
                os.remove(os.path.join(LOG_DIR, name))
            except OSError:
                pass
        self.b = Bridge()

    def tearDown(self):
        self.b.close()
        # 测试用的窗口日志文件清掉，别污染仓库 logs/。
        for name in ("精修.log", "导出.log"):
            try:
                os.remove(os.path.join(LOG_DIR, name))
            except OSError:
                pass

    def test_failed_request_logged_per_window(self):
        # vitmatte 模块没装，精修请求会失败（长任务，在工作线程里跑）。
        r = self.b.call("vitmatteRefine", {
            "image": "/tmp/nope.png", "mask": "/tmp/nope.png",
            "out": "/tmp/nope.png", "window": "精修"})
        self.assertFalse(r["ok"])
        # 精修窗口能读到这条错：
        got = self.b.call("getErrorLog", {"window": "精修"})
        self.assertTrue(got["ok"])
        self.assertGreaterEqual(got["result"]["count"], 1)
        self.assertTrue(any("精修" in ln and "错码=" in ln
                            for ln in got["result"]["lines"]))
        # 导出窗口读不到精修的错：不混。
        got2 = self.b.call("getErrorLog", {"window": "导出"})
        self.assertEqual(got2["result"]["count"], 0)

    def test_error_log_file_format(self):
        self.b.call("vitmatteRefine", {
            "image": "/tmp/nope.png", "mask": "/tmp/nope.png",
            "out": "/tmp/nope.png", "window": "精修"})
        path = os.path.join(LOG_DIR, "精修.log")
        self.assertTrue(os.path.isfile(path))
        with open(path, encoding="utf-8") as f:
            line = f.readline()
        # 每行：时间、窗口、操作、错码、原因，单行：
        self.assertRegex(line, r"^\[\d{4}-\d{2}-\d{2} \d{2}:\d{2}:\d{2}\] "
                                r"\[精修\] \[vitmatteRefine\] 错码=\S+ \| 原因=.+")
        self.assertNotIn("\n", line.rstrip("\n"))


class TestExporterStop(unittest.TestCase):
    def test_png_write_stops_immediately_when_flag_set(self):
        with tempfile.TemporaryDirectory() as d:
            fg = [os.path.join(d, "fg_%04d.png" % i) for i in range(5)]
            al = [os.path.join(d, "alpha_%04d.png" % i) for i in range(5)]
            img = np.zeros((8, 8, 3), dtype=np.uint8)
            for p in fg + al:
                Image.fromarray(img).save(p)
            event = threading.Event()
            event.set()  # 没开始跑就已经点了停止
            with self.assertRaises(ExportStopped) as ctx:
                exporters.write_png_sequence(
                    fg, al, os.path.join(d, "out"), "t", stop_event=event)
            self.assertEqual(ctx.exception.written, 0)


if __name__ == "__main__":
    unittest.main()
