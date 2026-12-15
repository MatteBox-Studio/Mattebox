# -*- coding: utf-8 -*-
"""下载器测试：对本地 HTTP 服务器下小文件，测断点续传、SHA256 校验、
国外直链失败自动换镜像。

注意：DownloadTask 没有 wait()，要轮询 task.status；
已下载字节数在 task.downloaded 里（不是 task.done）。
"""
import hashlib
import http.server
import os
import socketserver
import sys
import tempfile
import threading
import time
import unittest

sys.path.insert(0, os.path.join(os.path.dirname(__file__), "..", "bridge"))
from download_manager import DownloadManager, DownloadTask
from models_catalog import MODELS

PAYLOAD = b"MatteBox-download-test" * 1000  # 约 22KB


class Handler(http.server.BaseHTTPRequestHandler):
    def do_HEAD(self):
        self.send_response(200)
        self.send_header("Content-Length", str(len(PAYLOAD)))
        self.send_header("Accept-Ranges", "bytes")
        self.end_headers()

    def do_GET(self):
        start = 0
        range_hdr = self.headers.get("Range")
        if range_hdr:
            start = int(range_hdr.split("=")[1].split("-")[0])
        body = PAYLOAD[start:]
        self.send_response(206 if range_hdr else 200)
        if range_hdr:
            self.send_header(
                "Content-Range",
                "bytes %d-%d/%d" % (start, len(PAYLOAD) - 1, len(PAYLOAD)))
        self.send_header("Content-Length", str(len(body)))
        self.send_header("Accept-Ranges", "bytes")
        self.end_headers()
        self.wfile.write(body)

    def log_message(self, *args):
        pass


def wait_for(task, timeout=30):
    deadline = time.time() + timeout
    while time.time() < deadline:
        if task.status in ("done", "error", "cancelled"):
            return task.status
        time.sleep(0.05)
    return task.status


class TestDownloadManager(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.httpd = socketserver.TCPServer(("127.0.0.1", 0), Handler)
        cls.port = cls.httpd.server_address[1]
        cls.thread = threading.Thread(target=cls.httpd.serve_forever, daemon=True)
        cls.thread.start()

    @classmethod
    def tearDownClass(cls):
        cls.httpd.shutdown()

    def _model(self, url):
        m = dict(MODELS[0])
        m["id"] = "test_model"
        m["file"] = "test.bin"
        m["url"] = url
        m["mirror_url"] = None
        m["extra_mirror_urls"] = []  # 别让测试去真下目录里的国内镜像
        # 假模型的大小必须和实际内容一致，否则下载器的“大小对不上目录”
        # 校验会（正确地）报错。
        m["size_mb"] = len(PAYLOAD) / 1000000  # R23：size_mb 是十进制 MB
        m["sha256"] = hashlib.sha256(PAYLOAD).hexdigest()
        return m

    def test_download_and_sha256(self):
        with tempfile.TemporaryDirectory() as d:
            mgr = DownloadManager(d, max_parallel=1)
            url = f"http://127.0.0.1:{self.port}/test.bin"
            task = mgr.start(self._model(url))
            self.assertEqual(wait_for(task), "done")
            self.assertEqual(task.downloaded, len(PAYLOAD))
            # 文件落在 models_dir/<模块>/test.bin
            path = os.path.join(d, "sam2", "test.bin")
            self.assertTrue(os.path.exists(path))
            self.assertEqual(hashlib.sha256(open(path, "rb").read()).hexdigest(),
                             hashlib.sha256(PAYLOAD).hexdigest())

    def test_resume(self):
        with tempfile.TemporaryDirectory() as d:
            # 先写一半的 .part 文件，模拟断点
            dest_dir = os.path.join(d, "sam2")
            os.makedirs(dest_dir, exist_ok=True)
            part = os.path.join(dest_dir, "test.bin.part")
            open(part, "wb").write(PAYLOAD[:10000])
            mgr = DownloadManager(d, max_parallel=1)
            url = f"http://127.0.0.1:{self.port}/test.bin"
            task = mgr.start(self._model(url))
            self.assertEqual(wait_for(task), "done")
            self.assertEqual(task.downloaded, len(PAYLOAD))

    def test_bad_sha256_fails(self):
        with tempfile.TemporaryDirectory() as d:
            mgr = DownloadManager(d, max_parallel=1)
            url = f"http://127.0.0.1:{self.port}/test.bin"
            m = self._model(url)
            m["sha256"] = "0" * 64
            task = mgr.start(m)
            self.assertEqual(wait_for(task), "error")
            self.assertIn("SHA256", task.error or "")

    def test_mirror_fallback(self):
        with tempfile.TemporaryDirectory() as d:
            mgr = DownloadManager(d, max_parallel=1)
            m = self._model("http://127.0.0.1:1/unreachable.bin")
            m["mirror_url"] = f"http://127.0.0.1:{self.port}/test.bin"
            task = mgr.start(m)
            self.assertEqual(wait_for(task), "done", f"镜像兜底失败：{task.error}")

    def test_parallel_limit_queues(self):
        # 回归测试：以前 _enforce_parallel_limit 是空 pass，点 4 个就
        # 同时跑 4 个。现在 max_parallel=1 时第二个必须排队等空位。
        # 用慢速服务器让三个任务真实重叠，轮询记录同一时刻 downloading
        # 的最大个数，必须 ≤1（只看一眼状态抓不住竞态）。
        class SlowHandler(http.server.BaseHTTPRequestHandler):
            def do_GET(self):
                time.sleep(0.6)
                body = PAYLOAD
                self.send_response(200)
                self.send_header("Content-Type", "application/octet-stream")
                self.send_header("Content-Length", str(len(body)))
                self.end_headers()
                self.wfile.write(body)

            def log_message(self, *args):
                pass

        httpd = socketserver.TCPServer(("127.0.0.1", 0), SlowHandler)
        threading.Thread(target=httpd.serve_forever, daemon=True).start()
        try:
            with tempfile.TemporaryDirectory() as d:
                mgr = DownloadManager(d, max_parallel=1)
                url = f"http://127.0.0.1:{httpd.server_address[1]}/test.bin"
                tasks = []
                for i in range(3):
                    m = self._model(url)
                    m["id"] = f"test_model_{i}"
                    m["file"] = f"test{i}.bin"
                    tasks.append(mgr.start(m))
                max_running = 0
                deadline = time.time() + 30
                while time.time() < deadline:
                    running = sum(1 for t in tasks if t.status == "downloading")
                    max_running = max(max_running, running)
                    if all(t.status in ("done", "error", "cancelled")
                           for t in tasks):
                        break
                    time.sleep(0.05)
                self.assertLessEqual(max_running, 1,
                                     f"并行上限没生效，同时在下 {max_running} 个")
                for t in tasks:
                    self.assertEqual(t.status, "done", f"任务没跑完：{t.error}")
        finally:
            httpd.shutdown()

    def test_cancel_mid_download(self):
        # 下一半点停止（模型管理窗口的“停止下载”调的就是 cancel）：
        # 状态变 cancelled，.part 文件留着（能断点续传），
        # 正式文件不能出现——半截文件不能当成下完了。
        import socketserver as _ss

        payload = b"x" * (2 * 1024 * 1024)  # 2MB

        class SlowHandler(http.server.BaseHTTPRequestHandler):
            def do_HEAD(self):
                self.send_response(200)
                self.send_header("Content-Length", str(len(payload)))
                self.send_header("Accept-Ranges", "bytes")
                self.end_headers()

            def do_GET(self):
                start = 0
                range_hdr = self.headers.get("Range")
                if range_hdr:
                    start = int(range_hdr.split("=")[1].split("-")[0])
                body = payload[start:]
                self.send_response(206 if range_hdr else 200)
                if range_hdr:
                    self.send_header(
                        "Content-Range",
                        "bytes %d-%d/%d"
                        % (start, len(payload) - 1, len(payload)))
                self.send_header("Content-Length", str(len(body)))
                self.send_header("Accept-Ranges", "bytes")
                self.end_headers()
                for i in range(0, len(body), 64 * 1024):
                    self.wfile.write(body[i:i + 64 * 1024])
                    time.sleep(0.05)  # 慢速下，取消才来得及在中间进来

            def log_message(self, *args):
                pass

        httpd = _ss.TCPServer(("127.0.0.1", 0), SlowHandler)
        port = httpd.server_address[1]
        threading.Thread(target=httpd.serve_forever, daemon=True).start()
        try:
            with tempfile.TemporaryDirectory() as d:
                mgr = DownloadManager(d)
                model = self._model(
                    "http://127.0.0.1:%d/slow.bin" % port)
                model["file"] = "slow.bin"
                model["sha256"] = hashlib.sha256(payload).hexdigest()
                model["size_mb"] = len(payload) / 1000000  # R23：size_mb 是十进制 MB
                task = mgr.start(model)
                # 等状态而不是睡固定时间：快机器上 0.5 秒可能已下完
                # 一部分甚至更多，慢机器上可能还没连上。等到真在下
                # （downloaded>0 且未结束）再取消。
                deadline = time.time() + 10
                while time.time() < deadline and not (
                        task.status == "downloading"
                        and task.downloaded > 0):
                    time.sleep(0.02)
                self.assertEqual(task.status, "downloading")
                self.assertGreater(task.downloaded, 0)
                mgr.cancel("test_model")
                self.assertEqual(wait_for(task, timeout=10), "cancelled")
                task._thread.join(timeout=10)
                self.assertFalse(task._thread.is_alive())
                # .part 留着（能续传），正式文件不能有：
                self.assertTrue(os.path.isfile(task.part))
                self.assertGreater(os.path.getsize(task.part), 0)
                self.assertLess(os.path.getsize(task.part), len(payload))
                self.assertFalse(os.path.isfile(task.dest))
        finally:
            httpd.shutdown()

    def test_cancel_then_restart_same_model(self):
        # R20：取消一个下载、立刻点同一个模型重下——旧线程还没退出，
        # 锁还在自己进程手里。以前直接报“另一个 MatteBox 正在下”，
        # 把自己当成别人；现在等旧线程收尾放锁后正常下完。
        import socketserver as _ss

        payload = b"y" * (2 * 1024 * 1024)  # 2MB

        class SlowHandler(http.server.BaseHTTPRequestHandler):
            def do_HEAD(self):
                self.send_response(200)
                self.send_header("Content-Length", str(len(payload)))
                self.send_header("Accept-Ranges", "bytes")
                self.end_headers()

            def do_GET(self):
                start = 0
                range_hdr = self.headers.get("Range")
                if range_hdr:
                    start = int(range_hdr.split("=")[1].split("-")[0])
                body = payload[start:]
                self.send_response(206 if range_hdr else 200)
                if range_hdr:
                    self.send_header(
                        "Content-Range",
                        "bytes %d-%d/%d"
                        % (start, len(payload) - 1, len(payload)))
                self.send_header("Content-Length", str(len(body)))
                self.send_header("Accept-Ranges", "bytes")
                self.end_headers()
                for i in range(0, len(body), 64 * 1024):
                    self.wfile.write(body[i:i + 64 * 1024])
                    time.sleep(0.02)

            def log_message(self, *args):
                pass

        httpd = _ss.TCPServer(("127.0.0.1", 0), SlowHandler)
        port = httpd.server_address[1]
        threading.Thread(target=httpd.serve_forever, daemon=True).start()
        try:
            with tempfile.TemporaryDirectory() as d:
                mgr = DownloadManager(d)
                model = self._model("http://127.0.0.1:%d/slow.bin" % port)
                model["file"] = "slow.bin"
                model["sha256"] = hashlib.sha256(payload).hexdigest()
                model["size_mb"] = len(payload) / 1000000  # R23：size_mb 是十进制 MB
                task1 = mgr.start(model)
                time.sleep(0.4)
                mgr.cancel("test_model")
                self.assertEqual(wait_for(task1, timeout=10), "cancelled")
                task2 = mgr.start(model)  # 立刻重下，不能报错
                self.assertEqual(wait_for(task2, timeout=30), "done")
                self.assertTrue(os.path.isfile(task2.dest))
                self.assertEqual(os.path.getsize(task2.dest), len(payload))
        finally:
            httpd.shutdown()

    def test_old_thread_finish_does_not_kick_new_task(self):
        # R20：取消后立刻重下，新任务排了队，旧线程收尾时不能按 id
        # 把新任务踢出队列——以前新任务永远卡在 queued，界面看着
        # 在排队其实永远轮不到它。
        from download_manager import DownloadTask
        with tempfile.TemporaryDirectory() as d:
            mgr = DownloadManager(d, max_parallel=1)
            m = self._model("http://127.0.0.1:1/x")
            old = DownloadTask(m, d, on_done=mgr._task_finished)
            new = DownloadTask(m, d, on_done=mgr._task_finished)
            mgr._tasks["test_model"] = new
            mgr._queue = ["test_model"]
            new.status = "queued"
            mgr._task_finished(old)  # 旧线程收尾
            # 新任务应该被启动而不是被踢出队列。URL 是快拒连
            # （127.0.0.1:1），启动后可能瞬间变 error——等状态离开
            # queued 再断言，不钉死 downloading 这个竞态瞬间。
            deadline = time.time() + 10
            while time.time() < deadline and new.status == "queued":
                time.sleep(0.02)
            self.assertIn(new.status, ("downloading", "error", "done"))
            self.assertNotIn("test_model", mgr._queue)
            wait_for(new, timeout=10)

    def test_html_page_is_rejected(self):
        # 回归测试：仓库主页当下载地址时，下到的是 HTML 不是权重，
        # 必须报错，不能把网页存成 .pth。
        class HtmlHandler(http.server.BaseHTTPRequestHandler):
            def do_GET(self):
                body = b"<html><body>repo page</body></html>"
                self.send_response(200)
                self.send_header("Content-Type", "text/html")
                self.send_header("Content-Length", str(len(body)))
                self.end_headers()
                self.wfile.write(body)

            def log_message(self, *args):
                pass

        httpd = socketserver.TCPServer(("127.0.0.1", 0), HtmlHandler)
        threading.Thread(target=httpd.serve_forever, daemon=True).start()
        try:
            with tempfile.TemporaryDirectory() as d:
                mgr = DownloadManager(d, max_parallel=1)
                m = self._model(f"http://127.0.0.1:{httpd.server_address[1]}/x")
                task = mgr.start(m)
                self.assertEqual(wait_for(task), "error")
                self.assertIn("网页", task.error or "")
        finally:
            httpd.shutdown()


    def test_size_mb_is_decimal_mb(self):
        # R23 回归：目录里的 size_mb 是十进制 MB（实测
        # sam2.1_hiera_tiny.pt 156,008,466 字节 ≈ 156 MB，
        # large 898,083,611 字节 ≈ 898 MB，matanyone2.pth
        # 141,429,115 字节 ≈ 141 MB），下载器以前按 1024*1024
        # 当 MiB 算，预期值比真实文件大 4.6%，B11 收紧到 2%
        # 容差之后，每个下完的模型都会被当成“大小不对”删掉，
        # 下载功能实际是坏的。60MB 的 payload 足够让两种算法
        # 分出胜负（MiB 算法差 2.9MB，超过 max(1MB, 2%) 的容差）。
        payload = b"z" * 60_000_000
        # 单位换算本身：size_mb=156 必须是 156,000,000 字节，
        # 不是 156*1024*1024=163,577,856。
        m0 = dict(MODELS[0])
        self.assertEqual(DownloadTask(m0, "/tmp").total, 156_000_000)
        import http.server as _http

        class BigHandler(_http.BaseHTTPRequestHandler):
            def do_GET(self):
                self.send_response(200)
                self.send_header("Content-Length", str(len(payload)))
                self.send_header("Accept-Ranges", "bytes")
                self.end_headers()
                self.wfile.write(payload)

            def log_message(self, *args):
                pass

        big = socketserver.TCPServer(("127.0.0.1", 0), BigHandler)
        threading.Thread(target=big.serve_forever, daemon=True).start()
        try:
            with tempfile.TemporaryDirectory() as d:
                mgr = DownloadManager(d, max_parallel=1)
                m2 = self._model(
                    f"http://127.0.0.1:{big.server_address[1]}/big.bin")
                m2["size_mb"] = 60  # 60,000,000 字节 = 60 十进制 MB
                m2["sha256"] = hashlib.sha256(payload).hexdigest()
                task2 = mgr.start(m2)
                self.assertEqual(wait_for(task2, timeout=60), "done")
                self.assertTrue(os.path.isfile(task2.dest))
                self.assertEqual(os.path.getsize(task2.dest), 60_000_000)
        finally:
            big.shutdown()


if __name__ == "__main__":
    unittest.main()
