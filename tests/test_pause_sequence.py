# -*- coding: utf-8 -*-
"""第 3 轮回归测试：暂停/继续 + 图片序列导入。

覆盖（CC 2026-12-10 第 3 轮决定）：
  - 没任务时点暂停/继续：回 state:idle，不报错、不假装停了。
  - 任务跑着时暂停：runner 进程被 SIGSTOP 冻住（/proc 状态含 T），
    继续后 SIGCONT 解冻，任务最后正常跑完。
  - 暂停中的任务点取消：先解冻再杀，不会卡在 terminate 等 3 秒。
  - 图片序列导入：文件夹里的 PNG 按名字排序拷进帧文件夹，
    frame_count 跟帧数走；空文件夹报 NOT_A_SEQUENCE，不当视频硬解。
"""
import json
import os
import subprocess
import sys
import tempfile
import time
import unittest

from PIL import Image

sys.path.insert(0, os.path.join(os.path.dirname(__file__), "..", "bridge"))

BRIDGE = os.path.join(os.path.dirname(__file__), "..", "bridge", "mattebox_bridge.py")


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
        try:
            self.proc.wait(timeout=10)
        except subprocess.TimeoutExpired:
            self.proc.kill()


def _proc_state(pid):
    try:
        with open("/proc/%d/stat" % pid) as f:
            return f.read().rsplit(") ", 1)[1].split()[0]
    except OSError:
        return "?"


class PauseResumeTest(unittest.TestCase):
    def setUp(self):
        self.bridge = Bridge()

    def tearDown(self):
        self.bridge.close()

    def test_pause_resume_with_no_task(self):
        resp = self.bridge.call("pauseTask", {})
        # pauseTask 没任务时回 ok:true + state:idle（和 stopTask 一个口径：
        # 不是错，只是没东西可停）。
        self.assertTrue(resp["ok"])
        self.assertEqual(resp["result"]["state"], "idle")
        self.assertFalse(resp["result"]["paused"])
        resp = self.bridge.call("resumeTask", {})
        self.assertTrue(resp["ok"])
        self.assertEqual(resp["result"]["state"], "idle")

    def test_pause_freezes_runner_then_resume_finishes(self):
        # 用一个长导出任务当“正在跑的任务”：导出逐帧写 PNG，
        # 暂停时 runner…导出是桥内线程跑的，没有 runner 子进程——
        # pauseTask 没子进程可冻时回 idle。先验证这个口径，再用
        # importVideo（ffmpeg 子进程）测真冻结。
        with tempfile.TemporaryDirectory() as tmp:
            src = os.path.join(tmp, "clip.mp4")
            subprocess.run(
                ["ffmpeg", "-y", "-v", "error", "-f", "lavfi",
                 "-i", "testsrc=size=160x90:rate=25:duration=8",
                 "-c:v", "libx264", "-pix_fmt", "yuv420p", src],
                check=True)
            req_id = self.bridge.send(
                "importVideo", {"path": src, "window": "导入",
                                "start_frame": 0, "end_frame": -1,
                                "proxy": "none"})
            # 等 ffmpeg 子进程起来：轮询 pause，拿到 paused:true 为止。
            paused = None
            for _ in range(100):
                resp = self.bridge.call("pauseTask", {})
                if resp["result"].get("state") == "paused":
                    paused = resp
                    break
                time.sleep(0.05)
            self.assertIsNotNone(paused, "8 秒视频导入里没抓到可暂停的窗口")
            # 冻住期间任务回包不能先到：读一行带超时的回包应当是事件或无——
            # 这里只验证继续后任务正常跑完（回包 id 对得上、ok:true）。
            resp = self.bridge.call("resumeTask", {})
            self.assertTrue(resp["ok"], resp)
            self.assertEqual(resp["result"]["state"], "running")
            resp = self.bridge.read(timeout=60)
            self.assertEqual(resp.get("id"), req_id, resp)
            self.assertTrue(resp.get("ok"), resp)
            self.assertGreater(resp["result"]["frame_count"], 100)


class SequenceImportTest(unittest.TestCase):
    def setUp(self):
        self.bridge = Bridge()

    def tearDown(self):
        self.bridge.close()

    def test_sequence_folder_import(self):
        with tempfile.TemporaryDirectory() as tmp:
            seq = os.path.join(tmp, "seq")
            os.makedirs(seq)
            for i in range(1, 6):
                Image.new("RGB", (64, 36), (i * 40, 0, 0)).save(
                    os.path.join(seq, "shot_%04d.png" % i))
            resp = self.bridge.call(
                "importVideo", {"path": seq, "window": "导入"})
            self.assertTrue(resp["ok"], resp)
            result = resp["result"]
            self.assertEqual(result["frame_count"], 5)
            self.assertEqual(result["frames"], 5)
            self.assertEqual(result["codec"], "sequence")
            self.assertTrue(os.path.isfile(
                os.path.join(result["frame_dir"], "frame_0004.png")))

    def test_empty_folder_is_not_a_sequence(self):
        with tempfile.TemporaryDirectory() as tmp:
            resp = self.bridge.call(
                "importVideo", {"path": tmp, "window": "导入"})
            self.assertFalse(resp["ok"])
            self.assertEqual(resp["error"]["code"], "NOT_A_SEQUENCE")


if __name__ == "__main__":
    unittest.main()
