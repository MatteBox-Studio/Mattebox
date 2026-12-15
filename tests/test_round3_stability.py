# -*- coding: utf-8 -*-
"""三轮全面检查第3轮（异常路径+历轮修复回归+稳定性）回归测试。

手法：坏工程/极值参数/连点/目录误选/桥坏包/下载全挂/磁盘满
模拟真打，断言中文报错、状态不坏、能恢复。钉住本轮修复：
EFBIG/EPERM/EBUSY 写失败以前冒泡英文 INTERNAL_ERROR。
（C++ 侧稳定性/运行锁/桥被杀在 dev/tests/mattebox_round3_probe.cpp。）
"""
import errno
import hashlib
import http.server
import json
import os
import subprocess
import sys
import tempfile
import threading
import time
import unittest

sys.path.insert(0, os.path.join(os.path.dirname(__file__), "..", "bridge"))

import numpy as np
from PIL import Image

import color_nodes
import download_manager as dm
import mattebox_bridge as bridge
import project_io
from common import BridgeError


def _frames(directory, count=3, value=128):
    os.makedirs(directory, exist_ok=True)
    for i in range(count):
        Image.fromarray(np.full((12, 16, 3), value, np.uint8)).save(
            os.path.join(directory, "frame_%04d.png" % i))
    return directory


def _node(node_id="a", type_id="loader", **kw):
    node = {"id": node_id, "type": type_id, "name": node_id, "x": 0, "y": 0,
            "params": {}, "state": "idle"}
    node.update(kw)
    return node


def _project(nodes, connections=None, **kw):
    project = {"format": "mattebox-project", "version": 1,
               "graph": {"nodes": nodes,
                         "connections": connections or [],
                         "frames": [], "settings": {}}}
    project.update(kw)
    return project


def _conn(frm, from_port, to, to_port):
    return {"from_node": frm, "from_port": from_port,
            "to_node": to, "to_port": to_port}


class TestWriteErrorMapping(unittest.TestCase):
    def test_efbig_eperm_ebusy_chinese_not_internal(self):
        for err_no, code in ((errno.EFBIG, "DISK_FULL"),
                             (errno.ENOSPC, "DISK_FULL"),
                             (errno.EPERM, "NO_WRITE_PERMISSION"),
                             (errno.EBUSY, "NO_WRITE_PERMISSION")):
            resp = bridge._error_response(
                1, "export", {}, OSError(err_no, os.strerror(err_no)))
            self.assertEqual(resp["error"]["code"], code)
            self.assertRegex(resp["error"]["message"], r"[\u4e00-\u9fff]")


class TestBadProject(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.mkdtemp(prefix="mb-r3-")

    def _load(self, obj):
        path = os.path.join(self.tmp, "p.json")
        with open(path, "w", encoding="utf-8") as fh:
            fh.write(obj if isinstance(obj, str) else json.dumps(obj))
        return project_io.do_load_project({"path": path})

    def test_truncated_and_empty_rejected_chinese(self):
        for text in ('{"format":"mattebox-project","graph":', ""):
            with self.assertRaises(BridgeError):
                self._load(text)

    def test_cycle_selfloop_fakeport_dupinput_rejected(self):
        cases = [
            _project([_node("a", "colorCorrector")],
                     [_conn("a", "image", "a", "image")]),
            _project([_node("a", "colorCorrector"),
                      _node("b", "colorCorrector")],
                     [_conn("a", "image", "b", "image"),
                      _conn("b", "image", "a", "image")]),
            _project([_node(), _node("b", "export")],
                     [_conn("a", "zzz", "b", "fg")]),
            _project([_node(), _node("c"), _node("b", "export")],
                     [_conn("a", "image", "b", "fg"),
                      _conn("c", "image", "b", "fg")]),
            _project([_node(), _node()]),
            _project([_node(type_id="hologram")]),
            _project([_node()], version=999),
        ]
        for project in cases:
            with self.assertRaises(BridgeError):
                self._load(project)

    def test_running_state_loads_as_dirty_with_warning(self):
        loaded = self._load(_project([_node(state="running")]))
        node = loaded["project"]["graph"]["nodes"][0]
        self.assertNotEqual(node["state"], "running")
        self.assertTrue(loaded["warnings"])

    def test_save_load_cycles_no_residue(self):
        path = os.path.join(self.tmp, "cycle.mattebox.json")
        project = _project([_node("n%d" % i, "colorCorrector")
                            for i in range(20)])
        for _ in range(20):
            project_io.do_save_project({"path": path, "project": project})
            loaded = project_io.do_load_project({"path": path})
            self.assertEqual(
                len(loaded["project"]["graph"]["nodes"]), 20)
        self.assertEqual(
            [f for f in os.listdir(self.tmp) if "tmp" in f], [])


class TestExtremeParams(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.mkdtemp(prefix="mb-r3-")
        self.src = _frames(os.path.join(self.tmp, "src"))

    def test_color_extremes_rejected_not_silent(self):
        base = {"input_dir": self.src,
                "out_dir": os.path.join(self.tmp, "out")}
        for kw in ({"master_gain": 1e308}, {"master_gain": float("nan")},
                   {"master_gamma": 0}, {"master_contrast": 99},
                   {"level_black": 0.8, "level_white": 0.2}):
            with self.assertRaises(BridgeError):
                color_nodes.do_color_corrector(dict(base, **kw))

    def test_color_out_equals_input_refused_source_intact(self):
        with self.assertRaises(BridgeError):
            color_nodes.do_color_corrector(
                {"input_dir": self.src, "out_dir": self.src,
                 "master_gain": 2.0})
        pixel = np.asarray(Image.open(
            os.path.join(self.src, "frame_0000.png")))[0, 0]
        self.assertEqual(int(pixel[0]), 128)


class TestBridgeProtocolAbuse(unittest.TestCase):
    def test_garbage_lines_do_not_kill_bridge(self):
        bridge_py = os.path.join(os.path.dirname(__file__), "..",
                                 "bridge", "mattebox_bridge.py")
        proc = subprocess.Popen(
            [sys.executable, bridge_py], stdin=subprocess.PIPE,
            stdout=subprocess.PIPE, stderr=subprocess.DEVNULL)
        try:
            proc.stdin.write(b"\xff\xfe garbage\n")
            proc.stdin.write(b'{"id":1,"method":"ping","params":{}}\n')
            proc.stdin.write(b'{"id":"x","method":"ping"}\n')
            proc.stdin.write(b'{"id":2,"method":["ping"]}\n')
            proc.stdin.write(b'{"id":3,"method":"nope"}\n')
            proc.stdin.write(b"[" * 3000 + b"]" * 3000 + b"\n")
            proc.stdin.write(b'{"id":4,"method":"ping","params":{}}\n')
            proc.stdin.flush()
            proc.stdin.close()
            out = proc.stdout.read().decode("utf-8", "replace")
            self.assertEqual(proc.wait(timeout=15), 0)
        finally:
            if proc.poll() is None:
                proc.kill()
        self.assertIn('"id": 4', out)
        self.assertIn("BAD_JSON", out)


class _SlowHandler(http.server.BaseHTTPRequestHandler):
    payload = b"A" * 4000

    def log_message(self, *args):
        pass

    def do_GET(self):
        if self.path == "/404":
            self.send_response(404)
            self.end_headers()
            return
        self.send_response(200)
        self.send_header("Content-Length", str(len(self.payload)))
        self.end_headers()
        for i in range(0, len(self.payload), 500):
            try:
                self.wfile.write(self.payload[i:i + 500])
                self.wfile.flush()
            except (BrokenPipeError, ConnectionResetError):
                return
            time.sleep(0.05)


class TestDownloadAbnormal(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.server = http.server.ThreadingHTTPServer(
            ("127.0.0.1", 0), _SlowHandler)
        cls.port = cls.server.server_address[1]
        threading.Thread(target=cls.server.serve_forever,
                         daemon=True).start()

    @classmethod
    def tearDownClass(cls):
        cls.server.shutdown()

    def _model(self, urls):
        payload = _SlowHandler.payload
        return {"id": "m1", "module": "sam2", "file": "m1.bin",
                "size_mb": len(payload) / 1e6,
                "sha256": hashlib.sha256(payload).hexdigest(),
                "url": urls[0],
                "mirror_url": urls[1] if len(urls) > 1 else None,
                "extra_mirror_urls": urls[2:]}

    def _wait(self, manager, want, timeout=30):
        deadline = time.time() + timeout
        while time.time() < deadline:
            status = manager.status("m1")
            if status and status.get("status") in want:
                return status
            time.sleep(0.1)
        return manager.status("m1")

    def test_all_sources_fail_chinese_error_no_fake_done(self):
        with tempfile.TemporaryDirectory() as tmp:
            manager = dm.DownloadManager(tmp)
            manager.start(self._model(
                ["http://127.0.0.1:%d/404" % self.port,
                 "http://127.0.0.1:1/x"]))
            status = self._wait(manager, {"error", "done"})
            self.assertEqual(status["status"], "error")
            self.assertIn("下载失败", status["error"])
            self.assertFalse(os.path.exists(
                os.path.join(tmp, "sam2", "m1.bin")))

    def test_pause_cancel_spam_then_restart_completes(self):
        with tempfile.TemporaryDirectory() as tmp:
            manager = dm.DownloadManager(tmp)
            url = "http://127.0.0.1:%d/slow" % self.port
            manager.start(self._model([url]))
            time.sleep(0.2)
            for _ in range(5):
                manager.pause("m1")
                manager.start(self._model([url]))
            manager.cancel("m1")
            manager.cancel("m1")
            manager.pause("m1")
            status = self._wait(manager, {"cancelled", "done", "error"})
            self.assertEqual(status["status"], "cancelled")
            manager.start(self._model([url]))
            status = self._wait(manager, {"done", "error"})
            self.assertEqual(status["status"], "done")
            with open(os.path.join(tmp, "sam2", "m1.bin"), "rb") as fh:
                self.assertEqual(fh.read(), _SlowHandler.payload)

    def test_corrupt_weights_not_installed(self):
        with tempfile.TemporaryDirectory() as tmp:
            dest = os.path.join(tmp, "m1.bin")
            for content in (b"", b"A" * 100, b"<html>x</html>" * 500):
                with open(dest, "wb") as fh:
                    fh.write(content)
                installed, _why = dm.check_installed(
                    self._model(["http://127.0.0.1/x"]), dest)
                self.assertFalse(installed)


if __name__ == "__main__":
    unittest.main()
