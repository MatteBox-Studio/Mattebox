# -*- coding: utf-8 -*-
"""本轮 bridge 修复的回归测试：
国内源兜底 / 已装不重下 / 断网文案 / Windows 暂停逻辑 /
长任务中只读请求 / 类型极值中文报错 / 导出错误码 / 字面换行 /
MKV 帧数回填 / 小数帧率 / 图片序列代理。
全部本地 mock，不真下大模型、不依赖 Windows。"""
import hashlib
import os
import sys
import tempfile
import threading
import time
import unittest

sys.path.insert(0, os.path.join(os.path.dirname(__file__), "..", "bridge"))

from models_catalog import MODELS, by_id, download_urls  # noqa: E402
from download_manager import DownloadManager, check_installed  # noqa: E402
from common import BridgeError, _as_float, _as_int  # noqa: E402

PAYLOAD = b"MatteBox-fix-test" * 1000


def _model(url=None, mirror=None, extra=None):
    m = dict(MODELS[0])
    m.update(id="test_model", file="test.bin", url=url, mirror_url=mirror,
             extra_mirror_urls=extra or [],
             size_mb=len(PAYLOAD) / 1000000,
             sha256=hashlib.sha256(PAYLOAD).hexdigest())
    return m


def _wait(task, timeout=10):
    deadline = time.time() + timeout
    while time.time() < deadline:
        if task.status in ("done", "error", "cancelled"):
            return task.status
        time.sleep(0.02)
    return task.status


class TestCatalogSources(unittest.TestCase):
    def test_every_model_has_source_note(self):
        for m in MODELS:
            self.assertTrue(m.get("source_note"), m["id"])

    def test_downloadable_models_have_domestic_mirror(self):
        # 能自动下的（有 url）必须有国内镜像兜底；
        # 手动的两个（videomama/mematte_vitb）source_note 写清原因。
        for m in MODELS:
            if m.get("url"):
                urls = download_urls(m)
                self.assertGreaterEqual(len(urls), 2, m["id"])
                self.assertEqual(urls[0], m["url"], m["id"])
                self.assertTrue(
                    any("hf-mirror.com" in u or "gh-proxy.com" in u
                        or "ghfast.top" in u for u in urls[1:]), m["id"])
            else:
                self.assertTrue(
                    m["id"] in ("videomama", "mematte_vitb") or m.get("dir"),
                    m["id"])
                self.assertTrue(m.get("manual_url"), m["id"])

    def test_sam21_mirror_is_official_hf_repo(self):
        for mid, repo in (("sam2.1_hiera_tiny", "sam2.1-hiera-tiny"),
                          ("sam2.1_hiera_small", "sam2.1-hiera-small"),
                          ("sam2.1_hiera_base_plus", "sam2.1-hiera-base-plus"),
                          ("sam2.1_hiera_large", "sam2.1-hiera-large")):
            self.assertIn("hf-mirror.com/facebook/" + repo,
                          by_id(mid)["mirror_url"])

    def test_birefnet_now_downloadable_with_sha(self):
        m = by_id("birefnet")
        self.assertIn("/releases/download/v1/", m["url"])
        self.assertIn("hf-mirror.com", m["mirror_url"])
        self.assertEqual(len(m["sha256"]), 64)
        self.assertEqual(m["size_mb"], 885)


class TestDownloadFallbackAndInstalled(unittest.TestCase):
    def _serve(self):
        import http.server
        import socketserver

        class Handler(http.server.BaseHTTPRequestHandler):
            def do_GET(self):
                body = PAYLOAD
                self.send_response(200)
                self.send_header("Content-Length", str(len(body)))
                self.end_headers()
                self.wfile.write(body)

            def log_message(self, *args):
                pass
        httpd = socketserver.TCPServer(("127.0.0.1", 0), Handler)
        threading.Thread(target=httpd.serve_forever, daemon=True).start()
        self.addCleanup(httpd.shutdown)
        return "http://127.0.0.1:%d/test.bin" % httpd.server_address[1]

    def test_foreign_fail_switches_to_domestic_mirror(self):
        # 模拟国外源失败（连不上），必须真的切国内源下完。
        good = self._serve()
        with tempfile.TemporaryDirectory() as d:
            mgr = DownloadManager(d, max_parallel=1)
            task = mgr.start(_model(url="http://127.0.0.1:1/x.bin",
                                    mirror=good))
            self.assertEqual(_wait(task), "done", task.error)
            self.assertTrue(os.path.isfile(task.dest))

    def test_extra_mirror_is_third_fallback(self):
        good = self._serve()
        with tempfile.TemporaryDirectory() as d:
            mgr = DownloadManager(d, max_parallel=1)
            task = mgr.start(_model(url="http://127.0.0.1:1/x.bin",
                                    mirror="http://127.0.0.1:2/x.bin",
                                    extra=[good]))
            self.assertEqual(_wait(task), "done", task.error)

    def test_all_sources_fail_wording_is_honest(self):
        with tempfile.TemporaryDirectory() as d:
            mgr = DownloadManager(d, max_parallel=1)
            task = mgr.start(_model(url="http://127.0.0.1:1/x.bin"))
            self.assertEqual(_wait(task), "error")
            self.assertIn("已试完所有下载源", task.error)
            self.assertIn("没有下一个了", task.error)
            self.assertNotIn("正在换下一个", task.error)

    def test_already_installed_not_redownloaded(self):
        # 文件已装且校验过：哪怕 url 全断，也直接 done 不重下。
        with tempfile.TemporaryDirectory() as d:
            dest_dir = os.path.join(d, "sam2")
            os.makedirs(dest_dir)
            with open(os.path.join(dest_dir, "test.bin"), "wb") as f:
                f.write(PAYLOAD)
            mgr = DownloadManager(d, max_parallel=1)
            task = mgr.start(_model(url="http://127.0.0.1:1/x.bin"))
            self.assertEqual(task.status, "done")
            self.assertTrue(task.already_installed)
            self.assertIn("已安装", task.message)
            self.assertIn("校验通过", task.message)

    def test_corrupt_installed_file_not_claimed_ok(self):
        with tempfile.TemporaryDirectory() as d:
            dest = os.path.join(d, "test.bin")
            with open(dest, "wb") as f:
                f.write(b"<html>404</html>")
            ok, why = check_installed(_model(), dest)
            self.assertFalse(ok)
            self.assertIn("网页", why)


class TestWinProcessLogic(unittest.TestCase):
    """Windows 暂停的纯逻辑（建树/回滚/已退出/权限），假 api 注入。"""

    def _api(self, pairs, fail=None):
        from win_process import ERROR_ACCESS_DENIED

        class FakeApi:
            def __init__(self):
                self.suspended = []
                self.resumed = []

            def list_processes(self):
                return pairs

            def suspend_one(self, pid):
                if fail and pid in fail:
                    return False, fail[pid]
                self.suspended.append(pid)
                return True, 0

            def resume_one(self, pid):
                if fail and pid in fail:
                    return False, fail[pid]
                self.resumed.append(pid)
                return True, 0
        return FakeApi()

    def test_descendants_tree_and_cycle(self):
        from win_process import descendants
        pairs = [(10, 1), (11, 10), (12, 11), (13, 10), (99, 1), (10, 12)]
        self.assertEqual(descendants(10, pairs), [10, 11, 13, 12])

    def test_suspend_tree_parent_first(self):
        from win_process import suspend_process_tree
        api = self._api([(10, 1), (11, 10), (12, 11)])
        ok, why = suspend_process_tree(10, api=api)
        self.assertTrue(ok, why)
        self.assertEqual(api.suspended, [10, 11, 12])

    def test_suspend_access_denied_rolls_back(self):
        from win_process import ERROR_ACCESS_DENIED, suspend_process_tree
        api = self._api([(10, 1), (11, 10)], fail={11: ERROR_ACCESS_DENIED})
        ok, why = suspend_process_tree(10, api=api)
        self.assertFalse(ok)
        self.assertIn("权限不足", why)
        self.assertEqual(api.resumed, [10])  # 已冻的恢复，不留半冻

    def test_suspend_exited_root(self):
        from win_process import suspend_process_tree
        api = self._api([(10, 1)])
        ok, why = suspend_process_tree(12345, api=api)
        self.assertFalse(ok)
        self.assertIn("已经退出", why)

    def test_resume_child_exited_still_ok(self):
        from win_process import ERROR_INVALID_PARAMETER, resume_process_tree
        api = self._api([(10, 1), (11, 10)],
                        fail={11: ERROR_INVALID_PARAMETER})
        ok, why = resume_process_tree(10, api=api)
        self.assertTrue(ok, why)
        self.assertEqual(api.resumed, [10])


class TestPauseCooperative(unittest.TestCase):
    def test_check_stop_waits_while_paused(self):
        import task_control as tc
        task = tc.try_start_task(1, "export")
        self.assertIsNotNone(task)
        task["thread"] = threading.current_thread()
        task["paused"] = True
        done = []
        t = threading.Thread(
            target=lambda: (tc._check_stop("导出"), done.append(1)))
        t.start()
        time.sleep(0.3)
        self.assertEqual(done, [])  # 暂停中没往下走
        task["paused"] = False
        t.join(timeout=5)
        self.assertEqual(done, [1])
        tc.finish_task(task)


class TestReadonlyDuringLongTask(unittest.TestCase):
    def test_get_model_status_during_long_task(self):
        import mattebox_bridge as bridge
        emitted = []
        orig_emit = bridge._emit
        orig_export = bridge.METHODS["export"]
        release = threading.Event()

        def slow_export(params):
            release.wait(timeout=10)
            return {"files": []}
        bridge._emit = emitted.append
        bridge.METHODS["export"] = slow_export
        try:
            bridge.dispatch_request(
                {"id": 1, "method": "export", "params": {}})
            # 长任务跑着时只读请求要能回，第二个长任务要被拒。
            bridge.dispatch_request(
                {"id": 2, "method": "getModelStatus", "params": {}})
            bridge.dispatch_request(
                {"id": 3, "method": "export", "params": {}})
            deadline = time.time() + 5
            while time.time() < deadline and len(emitted) < 2:
                time.sleep(0.02)
            by_id_resp = {r["id"]: r for r in emitted}
            self.assertIn(2, by_id_resp)
            self.assertTrue(by_id_resp[2]["ok"])
            self.assertIn("models", by_id_resp[2]["result"])
            self.assertEqual(
                by_id_resp[3]["error"]["code"], "TASK_ALREADY_RUNNING")
            self.assertNotIn(1, by_id_resp)  # 长任务还没回
        finally:
            release.set()
            time.sleep(0.3)
            bridge._emit = orig_emit
            bridge.METHODS["export"] = orig_export


class TestExtremeTypes(unittest.TestCase):
    def test_as_float_huge_int_chinese(self):
        with self.assertRaises(BridgeError) as ctx:
            _as_float({"x": 10 ** 400}, "x", 0.0, 0.0, 1.0, "强度")
        self.assertEqual(ctx.exception.code, "PARAM_INVALID")
        self.assertIn("强度", ctx.exception.message)

    def test_as_int_inf_and_huge_string(self):
        for raw in (float("inf"), float("nan"), "9" * 5000, [1], {"a": 1}):
            with self.assertRaises(BridgeError) as ctx:
                _as_int({"x": raw}, "x", 0, 0, 10, "帧号")
            self.assertEqual(ctx.exception.code, "PARAM_INVALID")
            self.assertLess(len(ctx.exception.message), 200)

    def test_export_fps_fractional_and_extremes(self):
        from export_validation import _validate_export_params
        base = {"format": "prores4444", "out_dir": "/tmp/x", "prefix": "c"}
        for fps in (23.976, 29.97, "23.976", 25):
            self.assertAlmostEqual(
                _validate_export_params({**base, "fps": fps})[3],
                float(fps))
        for fps in (float("inf"), float("nan"), True, 10 ** 400, 0, 241):
            with self.assertRaises(BridgeError) as ctx:
                _validate_export_params({**base, "fps": fps})
            self.assertEqual(ctx.exception.code, "PARAM_INVALID", fps)
            self.assertIn("帧率", ctx.exception.message)

    def test_export_bad_types_chinese(self):
        from export_validation import _validate_export_params
        for params in ({"out_dir": 123}, {"prefix": 123},
                       {"dwa_quality": float("inf")}):
            with self.assertRaises(BridgeError):
                _validate_export_params(
                    {"format": "png_sequence", "out_dir": "/tmp/x",
                     "prefix": "c", **params})


class TestExportErrorCodesAndFps(unittest.TestCase):
    def test_fps_str(self):
        from exporters import _fps_str
        self.assertEqual(_fps_str(23.976), "23.976")
        self.assertEqual(_fps_str(29.97), "29.97")
        self.assertEqual(_fps_str(25.0), "25")

    def test_missing_tool_maps_to_export_code(self):
        # 没装 OpenEXR 时导出 EXR：错误码应是 EXPORT_TOOL_MISSING，
        # 不是 INTERNAL_ERROR（装了 OpenEXR 的机器跳过）。
        try:
            import OpenEXR  # noqa: F401
            self.skipTest("本机装了 OpenEXR")
        except ImportError:
            pass
        from PIL import Image
        from export_validation import do_export
        with tempfile.TemporaryDirectory() as d:
            for i in range(2):
                Image.new("RGB", (8, 8)).save(
                    os.path.join(d, "fg_%04d.png" % i))
                Image.new("L", (8, 8)).save(
                    os.path.join(d, "alpha_%04d.png" % i))
            with self.assertRaises(BridgeError) as ctx:
                do_export({
                    "format": "exr_sequence", "out_dir": os.path.join(d, "o"),
                    "prefix": "c", "fps": 23.976,
                    "fg_pattern": os.path.join(d, "fg_%04d.png"),
                    "alpha_pattern": os.path.join(d, "alpha_%04d.png")})
            self.assertEqual(ctx.exception.code, "EXPORT_TOOL_MISSING")
            self.assertIn("OpenEXR", ctx.exception.message)


class TestLiteralNewline(unittest.TestCase):
    def test_no_literal_backslash_n_in_bridge(self):
        bridge_dir = os.path.join(os.path.dirname(__file__), "..", "bridge")
        for name in os.listdir(bridge_dir):
            if name.endswith(".py"):
                with open(os.path.join(bridge_dir, name),
                          encoding="utf-8") as f:
                    text = f.read()
                self.assertNotIn("\\\\n", text, name)


class TestMkvFrames(unittest.TestCase):
    def test_parse_nb_frames_na(self):
        from video_io import _parse_nb_frames, _parse_frame_rate
        self.assertEqual(_parse_nb_frames("N/A", 10.0, 29.97), (300, True))
        self.assertEqual(_parse_nb_frames("240", 10.0, 25), (240, False))
        self.assertEqual(_parse_nb_frames(None, 0, 0), (0, True))
        self.assertAlmostEqual(_parse_frame_rate("30000/1001"), 29.97, places=2)
        self.assertEqual(_parse_frame_rate("0/0"), 0.0)


class TestSequenceProxy(unittest.TestCase):
    def test_proxy_half_actually_resizes(self):
        from PIL import Image
        from video_io import do_import_video
        with tempfile.TemporaryDirectory() as d:
            seq = os.path.join(d, "seq")
            os.makedirs(seq)
            for i in range(3):
                Image.new("RGB", (64, 48), (200, 30, 30)).save(
                    os.path.join(seq, "frame_%04d.png" % i))
            info = do_import_video({"path": seq, "proxy": "half",
                                    "fps": 23.976})
            self.assertEqual(info["proxy"], "half")
            self.assertEqual((info["width"], info["height"]), (32, 24))
            self.assertAlmostEqual(info["fps"], 23.976)
            with Image.open(info["first_frame"]) as img:
                self.assertEqual(img.size, (32, 24))

    def test_proxy_bad_value_rejected(self):
        from video_io import do_import_video
        with tempfile.TemporaryDirectory() as d:
            with self.assertRaises(BridgeError):
                do_import_video({"path": d, "proxy": "third"})


if __name__ == "__main__":
    unittest.main()
