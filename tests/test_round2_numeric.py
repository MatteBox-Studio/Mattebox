# -*- coding: utf-8 -*-
"""三轮全面检查第2轮（核心数值与文件产物）回归测试。

手法：已知输入 → 独立手算期望 → 逐像素/逐字段核对产物，
不只看 ok:true。钉住本轮发现并修复的问题：
trimap 核=1 崩进程、直方图 Match 恒等变白、YUV 负色度被
8 位文件截掉、下载 206 无 Content-Range 盲拼/短 range 冒充
完成/416 超大断点、序列文件夹杂图当帧、代理导入尺寸误报、
Loader 纯色+反转出透明、工程代理字符/超大整数/假 done、
假 runner 坏图重复帧当成功。
"""
import hashlib
import http.server
import io
import json
import os
import shutil
import sys
import tempfile
import threading
import unittest
import contextlib

sys.path.insert(0, os.path.join(os.path.dirname(__file__), "..", "bridge"))

import numpy as np
from PIL import Image

import color_math as cm
from common import BridgeError
from trimap import make_trimap
from merge_nodes import composite
from loader_nodes import map_frame_indices


def _lp(**kw):
    base = dict(trim_in=0, trim_out=-1, global_in=-1, global_out=-1,
                hold_first=0, hold_last=0, loop=False, reverse=False,
                missing_frames="fail")
    base.update(kw)
    return base


class TestNumericOracles(unittest.TestCase):
    def test_curve_known_values_and_roundtrip(self):
        # sRGB 0.5 → 线性 0.21404114（标准值）；端点 0/1 固定。
        self.assertAlmostEqual(
            cm.curve_to_linear(np.array([0.5]), "srgb")[0],
            0.21404114, places=7)
        for curve in cm.CURVES:
            v = np.array([-1.0, -0.18, 0.0, 0.18, 0.5, 1.0, 2.0])
            back = cm.linear_to_curve(cm.curve_to_linear(v, curve), curve)
            # rec709 曲线常数本身在拐点不连续，容差放宽到 3e-4。
            self.assertLess(np.max(np.abs(back - v)), 3e-4, curve)

    def test_srgb_xyz_matrix_known(self):
        known = np.array([
            [0.4123908, 0.3575843, 0.1804808],
            [0.2126390, 0.7151687, 0.0721923],
            [0.0193308, 0.1191948, 0.9505322]])
        self.assertLess(
            np.max(np.abs(cm.rgb_to_xyz_matrix("srgb") - known)), 1e-6)

    def test_space_roundtrip_all_pairs_and_white(self):
        rng = np.random.default_rng(7)
        x = rng.random((64, 3))
        for a in cm.SPACES:
            for b in cm.SPACES:
                if a == b:
                    continue
                back = cm.convert_space(cm.convert_space(x, a, b), b, a)
                self.assertLess(np.max(np.abs(back - x)), 1e-9, (a, b))
        white = cm.convert_space(
            np.array([[1.0, 1.0, 1.0]]), "srgb", "acescg")
        self.assertLess(np.max(np.abs(white - 1.0)), 1e-9)

    def test_channel_models_roundtrip_and_yuv_offset(self):
        pts = np.array([[1, 0, 0], [0, 1, 0], [0, 0, 1],
                        [0.2, 0.5, 0.9], [1, 1, 1], [0, 0, 0]], float)
        for kind in cm.COLOR_TYPES:
            if kind == "bw":
                continue
            back = cm.color_to_rgb(cm.rgb_to_color(pts, kind), kind)
            self.assertLess(np.max(np.abs(back - pts)), 1e-9, kind)
        # YUV/YIQ 色度 +0.5 居中：纯红 U 原值 -0.14713，
        # 存进 8 位文件前必须在 0..1 里，不然转回来变蓝。
        yuv = cm.rgb_to_color(np.array([[1.0, 0, 0]]), "yuv")[0]
        self.assertAlmostEqual(yuv[0], 0.299, places=6)
        self.assertAlmostEqual(yuv[1], 0.5 - 0.14713 / 2, places=6)
        self.assertAlmostEqual(yuv[2], 0.5 + 0.615 / 2, places=6)

    def test_color_correct_hand_values(self):
        img = np.array([[[0.5, 0.25, 0.75], [1.0, 0, 0],
                         [0.5, 0.5, 0.5], [0.0, 0, 0], [1.0, 1, 1]]])
        self.assertLess(np.max(np.abs(
            cm.color_correct(img, {}) - img)), 1e-12)
        # gamma=2 → sqrt；lift=0.1 → x+0.1(1-x)；contrast 绕 0.5。
        out = cm.color_correct(img, {"master_gamma": 2.0})[0, 0]
        self.assertLess(np.max(np.abs(out - np.sqrt(img[0, 0]))), 1e-12)
        out = cm.color_correct(img, {"master_lift": 0.1})[0, 0]
        self.assertLess(np.max(np.abs(
            out - (img[0, 0] + 0.1 * (1 - img[0, 0])))), 1e-12)
        # 六色抑制满格：纯红被 suppress_red 拉到自身亮度灰，
        # 对面的青色不受影响，灰色不受影响。
        out = cm.color_correct(img, {"suppress_red": 1.0})[0]
        self.assertLess(np.max(np.abs(out[1] - 0.2126)), 1e-9)
        self.assertLess(np.max(np.abs(out[2] - 0.5)), 1e-12)
        # 范围权重端点：阴影在黑=1、白=0；高光反之；中间调峰在 0.5。
        lum = np.array([0.0, 0.5, 1.0])
        self.assertEqual(list(cm._range_weight(lum, "shadows", {})),
                         [1.0, 0.0, 0.0])
        self.assertEqual(list(cm._range_weight(lum, "highlights", {})),
                         [0.0, 0.0, 1.0])
        self.assertEqual(list(cm._range_weight(lum, "midtones", {})),
                         [0.0, 1.0, 0.0])

    def test_histogram_equalize_hand(self):
        h = np.array([[[0.0, 0, 0], [0.0, 0, 0],
                       [0.5, 0.5, 0.5], [1.0, 1, 1]]])
        out = cm.histogram_equalize(h)
        self.assertEqual(list(out[0, :, 0]), [0.0, 0.0, 0.5, 1.0])
        const = cm.histogram_equalize(np.full((2, 2, 3), 0.5))
        self.assertLess(np.max(np.abs(const - 128 / 255)), 1e-9)

    def test_merge_operators_hand(self):
        def comp(bg, ba, fg, fa, op, gain=1.0):
            rgb, a = composite(
                np.array([[bg]], float),
                None if ba is None else np.array([[ba]], float),
                np.array([[fg]], float), np.array([[fa]], float),
                op, gain)
            return rgb[0, 0], a[0, 0]
        # over：半透明红 over 不透明蓝 → (0.5,0,0.5), a=1
        rgb, a = comp([0, 0, 1], 1, [1, 0, 0], 0.5, "over")
        self.assertLess(np.max(np.abs(rgb - [0.5, 0, 0.5])), 1e-12)
        self.assertEqual(a, 1.0)
        # multiply 不透明：逐通道相乘
        rgb, a = comp([0.2, 0.4, 0.6], 1, [0.8, 0.3, 0.1], 1, "multiply")
        self.assertLess(np.max(np.abs(
            rgb - [0.16, 0.12, 0.06])), 1e-12)
        # screen 不透明：1-(1-fg)(1-bg)
        rgb, a = comp([0.2, 0.4, 0.6], 1, [0.8, 0.3, 0.1], 1, "screen")
        expect = 1 - (1 - np.array([0.8, 0.3, 0.1])) * \
            (1 - np.array([0.2, 0.4, 0.6]))
        self.assertLess(np.max(np.abs(rgb - expect)), 1e-12)
        # xor 两边都半透明：a=0.5；in：a=fg*bg；atop：a=bg
        _, a = comp([0, 0, 1], 0.5, [1, 0, 0], 0.5, "xor")
        self.assertEqual(a, 0.5)
        _, a = comp([0, 0, 1], 0.5, [1, 0, 0], 0.5, "in")
        self.assertEqual(a, 0.25)
        _, a = comp([0, 0, 1], 0.5, [1, 0, 0], 0.5, "atop")
        self.assertEqual(a, 0.5)
        # 背景 alpha 越界要钳制，不能算出负色/超 1 的直通色。
        rgb, a = comp([0.2, 0.4, 0.6], -0.5, [1, 0, 0], 0.5, "over")
        self.assertTrue(np.all(rgb >= 0) and np.all(rgb <= 1))

    def test_trimap_kernel_one_does_not_crash(self):
        # 第2轮严重项：core_erode=1 无 cv2 时 Pillow MinFilter(1)
        # 浮点异常整进程崩。核 1 = 不做，结果应与核 0 一致。
        mask = np.zeros((21, 21), np.uint8)
        mask[5:16, 5:16] = 255
        self.assertTrue(np.array_equal(
            make_trimap(mask, 0.5, 1, 1), make_trimap(mask, 0.5, 0, 0)))
        # 阈值端点：0 全前景、1 只有 255 算前景。
        row = np.array([[0, 127, 128, 255]], np.uint8)
        self.assertEqual(list(make_trimap(row, 0.0, 0, 0)[0]),
                         [255, 255, 255, 255])
        self.assertEqual(list(make_trimap(row, 1.0, 0, 0)[0]),
                         [0, 0, 0, 255])
        self.assertEqual(list(make_trimap(row, 0.5, 0, 0)[0]),
                         [0, 0, 255, 255])

    def test_loader_mapping_combos(self):
        self.assertEqual(
            map_frame_indices(5, _lp(trim_in=1, trim_out=3,
                                     reverse=True, hold_first=2,
                                     hold_last=1)),
            [3, 3, 3, 2, 1, 1])
        self.assertEqual(
            map_frame_indices(3, _lp(global_in=0, global_out=6,
                                     loop=True)),
            [0, 1, 2, 0, 1, 2, 0])
        self.assertEqual(
            map_frame_indices(3, _lp(global_in=0, global_out=6,
                                     missing_frames="output_black")),
            [0, 1, 2, None, None, None, None])
        self.assertEqual(
            map_frame_indices(3, _lp(reverse=True, loop=True,
                                     global_in=0, global_out=7)),
            [2, 1, 0, 2, 1, 0, 2, 1])
        with self.assertRaises(BridgeError):
            map_frame_indices(3, _lp(global_in=10, global_out=14))


class _TmpMixin:
    def setUp(self):
        self.root = tempfile.mkdtemp(prefix="mattebox_r2_")
        self.addCleanup(shutil.rmtree, self.root, True)

    def seq(self, name, frames, stem="frame"):
        d = os.path.join(self.root, name)
        os.makedirs(d, exist_ok=True)
        for i, arr in enumerate(frames):
            Image.fromarray(arr).save(
                os.path.join(d, "%s_%04d.png" % (stem, i)))
        return os.path.join(d, stem + "_%04d.png")


class TestFileProducts(_TmpMixin, unittest.TestCase):
    def test_histogram_match_identity_and_constant(self):
        from color_nodes import do_color_corrector
        grad = np.tile(np.arange(256, dtype=np.uint8), (16, 1))
        img = np.dstack([grad, grad[:, ::-1],
                         np.full_like(grad, 128)])
        pattern = self.seq("grad", [img])
        with contextlib.redirect_stdout(io.StringIO()):
            do_color_corrector({
                "input_pattern": pattern,
                "out_dir": os.path.join(self.root, "out"),
                "node_id": "c", "histogram_mode": "match",
                "reference_pattern": pattern})
        out = np.asarray(Image.open(
            os.path.join(self.root, "out", "frame_0000.png")))
        # 以前常数通道 128 被映成 255，恒等匹配都错 127。
        self.assertEqual(int(np.abs(
            out.astype(int) - img.astype(int)).max()), 0)

    def test_yuv_file_roundtrip_red(self):
        from color_nodes import do_color_space
        red = np.dstack([np.full((4, 4), 255, np.uint8),
                         np.zeros((4, 4), np.uint8),
                         np.zeros((4, 4), np.uint8)])
        pattern = self.seq("red", [red])
        with contextlib.redirect_stdout(io.StringIO()):
            do_color_space({"input_pattern": pattern,
                            "out_dir": os.path.join(self.root, "yuv"),
                            "node_id": "c", "conversion": "to_color",
                            "color_type": "yuv"})
            do_color_space({
                "input_pattern": os.path.join(
                    self.root, "yuv", "frame_%04d.png"),
                "out_dir": os.path.join(self.root, "back"),
                "node_id": "c", "conversion": "to_rgb",
                "color_type": "yuv"})
        back = np.asarray(Image.open(
            os.path.join(self.root, "back", "frame_0000.png")))[0, 0]
        self.assertLess(np.max(np.abs(
            back.astype(int) - [255, 0, 0])), 3)

    def test_loader_solid_plus_invert_is_solid(self):
        from loader_nodes import do_loader_node
        img = np.zeros((4, 4, 4), np.uint8)
        img[..., 0] = 128
        img[..., 3] = 128
        pattern = self.seq("in", [img])
        with contextlib.redirect_stdout(io.StringIO()):
            result = do_loader_node({
                "input_pattern": pattern,
                "out_dir": os.path.join(self.root, "out"),
                "node_id": "l", "make_alpha_solid": True,
                "invert_alpha": True})
        px = np.asarray(Image.open(
            os.path.join(self.root, "out", "frame_0000.png")))[0, 0]
        self.assertEqual(int(px[3]), 255)
        self.assertIn("纯色", result.get("warning", ""))

    def test_sequence_folder_ignores_unrelated_images(self):
        from video_io import do_import_video
        d = os.path.join(self.root, "seq")
        os.makedirs(d)
        for i in range(3):
            Image.new("RGB", (32, 24), (i * 80, 0, 0)).save(
                os.path.join(d, "frame_%04d.png" % i))
        Image.new("RGB", (100, 100), (0, 255, 0)).save(
            os.path.join(d, "poster.jpg"))
        info = do_import_video({"path": d})
        self.assertEqual(info["frame_count"], 3)
        self.assertIn("忽略", info.get("warning", ""))
        last = np.asarray(Image.open(os.path.join(
            info["frame_dir"], "frame_0002.png")))[0, 0]
        self.assertEqual(int(last[0]), 160)

    def test_sequence_folder_tie_is_clear_error(self):
        from video_io import do_import_video
        d = os.path.join(self.root, "tie")
        os.makedirs(d)
        for stem in ("shotA", "shotB"):
            for i in range(3):
                Image.new("RGB", (32, 24)).save(
                    os.path.join(d, "%s_%04d.png" % (stem, i)))
        with self.assertRaises(BridgeError) as ctx:
            do_import_video({"path": d})
        self.assertIn("分不清", ctx.exception.message)

    def test_proxy_import_reports_actual_frame_size(self):
        import subprocess
        from video_io import do_import_video
        video = os.path.join(self.root, "odd.mp4")
        subprocess.run(
            ["ffmpeg", "-y", "-v", "error", "-f", "lavfi", "-i",
             "color=red:s=191x107:r=25:d=0.2", "-c:v", "libx264",
             "-pix_fmt", "yuv444p", video], check=True)
        info = do_import_video({"path": video, "proxy": "half"})
        with Image.open(os.path.join(
                info["frame_dir"], "frame_0000.png")) as img:
            actual = img.size
        self.assertEqual((info["width"], info["height"]), actual)
        self.assertEqual(
            (info["source_width"], info["source_height"]), (191, 107))


class TestProjectAndRunner(_TmpMixin, unittest.TestCase):
    def _project(self):
        return {
            "format": "mattebox-project", "version": 1,
            "graph": {"nodes": [{
                "id": "n1", "type": "loader", "name": "导入",
                "state": "idle", "params": {"fps": 23.976},
                "outputs": {}}],
                "connections": [], "frames": [], "settings": {}},
            "timeline": {"fps": 25, "in_frame": 0, "out_frame": -1}}

    def test_project_roundtrip_field_by_field(self):
        from project_io import do_save_project, do_load_project
        proj = self._project()
        proj["graph"]["nodes"][0]["params"] = {
            "big": 2 ** 53, "negzero": -0.0, "exp": 1e-7,
            "text": "中文 \"引号\"\n", "arr": [1, 2.5, None, True]}
        path = os.path.join(self.root, "p.json")
        do_save_project({"path": path, "project": proj})
        loaded = do_load_project({"path": path})
        self.assertEqual(loaded["project"], proj)

    def test_project_surrogate_and_huge_int_chinese_error(self):
        from project_io import do_save_project
        for bad in ("\ud800abc", 10 ** 400):
            proj = self._project()
            proj["graph"]["nodes"][0]["params"]["v"] = bad
            with self.assertRaises(BridgeError) as ctx:
                do_save_project({
                    "path": os.path.join(self.root, "p.json"),
                    "project": proj})
            self.assertEqual(ctx.exception.code, "PROJECT_INVALID")

    def test_project_fake_done_outputs_marked_dirty(self):
        from project_io import do_save_project, do_load_project
        real = os.path.join(self.root, "frame_0000.png")
        Image.new("RGB", (4, 4)).save(real)
        for outputs in (
                {"image": {"files": [real] * 5, "frame_count": 5}},
                {"image": {"files": [real], "frame_count": True}},
                {"image": {"files": [real], "frame_count": 99.5}}):
            proj = self._project()
            node = proj["graph"]["nodes"][0]
            node["state"] = "done"
            node["outputs"] = outputs
            path = os.path.join(self.root, "p.json")
            do_save_project({"path": path, "project": proj})
            loaded = do_load_project({"path": path})
            self.assertEqual(
                loaded["project"]["graph"]["nodes"][0]["state"],
                "dirty", outputs)
            self.assertTrue(loaded["warnings"])

    def test_fake_runner_corrupt_or_duplicate_not_success(self):
        import task_control
        fake = os.path.join(self.root, "fakemod")
        os.makedirs(fake)
        out = os.path.join(self.root, "out")
        os.makedirs(out)
        good = os.path.join(out, "mask_0000.png")
        Image.new("L", (8, 8), 255).save(good)
        bad = os.path.join(out, "bad.png")
        with open(bad, "wb") as f:
            f.write(b"not png")
        original = task_control.module_dir
        task_control.module_dir = lambda m: fake
        self.addCleanup(setattr, task_control, "module_dir", original)
        for masks in ([bad], [good, good]):
            with open(os.path.join(fake, "runner.py"), "w") as f:
                f.write("import json;print(json.dumps("
                        "{'ok':True,'masks':%r}))" % (masks,))
            with self.assertRaises(BridgeError):
                task_control.run_runner("sam2", {"out_dir": out})


class TestDownloadRange(_TmpMixin, unittest.TestCase):
    DATA = b"PK" + bytes(range(256)) * 40

    def _serve(self, kind):
        data = self.DATA

        class Handler(http.server.BaseHTTPRequestHandler):
            def log_message(self, *args):
                pass

            def do_GET(self):
                rng = self.headers.get("Range")
                start = int(rng.split("=")[1].split("-")[0]) if rng else 0
                if kind == "416" and start:
                    self.send_response(416)
                    self.send_header(
                        "Content-Range", "bytes */%d" % len(data))
                    self.end_headers()
                    return
                if kind == "no_cr" and start:
                    body = data[start:]
                    self.send_response(206)
                elif kind == "short" and start:
                    body = data[start:start + 100]
                    self.send_response(206)
                    self.send_header(
                        "Content-Range",
                        "bytes %d-%d/%d" % (start, start + 99, len(data)))
                elif start:
                    body = data[start:]
                    self.send_response(206)
                    self.send_header(
                        "Content-Range",
                        "bytes %d-%d/%d" % (start, len(data) - 1,
                                            len(data)))
                else:
                    body = data
                    self.send_response(200)
                self.send_header("Content-Length", str(len(body)))
                self.end_headers()
                self.wfile.write(body)

        srv = http.server.ThreadingHTTPServer(("127.0.0.1", 0), Handler)
        threading.Thread(target=srv.serve_forever, daemon=True).start()
        self.addCleanup(srv.shutdown)
        return "http://127.0.0.1:%d/model.pth" % srv.server_address[1]

    def _run(self, kind, part):
        import models_catalog
        from download_manager import DownloadTask
        url = self._serve(kind)
        original = models_catalog.download_urls
        models_catalog.download_urls = lambda m: [url]
        self.addCleanup(
            setattr, models_catalog, "download_urls", original)
        d = os.path.join(self.root, kind)
        os.makedirs(d)
        if part is not None:
            with open(os.path.join(d, "model.pth.part"), "wb") as f:
                f.write(part)
        model = {"id": "t", "module": "sam2", "file": "model.pth",
                 "size_mb": None, "sha256": None, "url": url}
        task = DownloadTask(model, d)
        task.start()
        task._thread.join(20)
        return task, d

    def test_206_without_content_range_not_appended(self):
        task, d = self._run("no_cr", self.DATA[:4000])
        self.assertEqual(task.status, "error")
        self.assertEqual(
            os.path.getsize(os.path.join(d, "model.pth.part")), 4000)
        self.assertFalse(os.path.exists(os.path.join(d, "model.pth")))

    def test_206_short_segment_not_complete(self):
        task, d = self._run("short", self.DATA[:4000])
        self.assertEqual(task.status, "error")
        self.assertEqual(
            os.path.getsize(os.path.join(d, "model.pth.part")), 4100)
        self.assertFalse(os.path.exists(os.path.join(d, "model.pth")))

    def test_416_oversized_part_deleted(self):
        task, d = self._run("416", self.DATA + b"X" * 500)
        self.assertEqual(task.status, "error")
        self.assertFalse(
            os.path.exists(os.path.join(d, "model.pth.part")))
        self.assertFalse(os.path.exists(os.path.join(d, "model.pth")))

    def test_416_exact_part_completes(self):
        task, d = self._run("416", self.DATA)
        self.assertEqual(task.status, "done")
        with open(os.path.join(d, "model.pth"), "rb") as f:
            self.assertEqual(f.read(), self.DATA)
        self.assertEqual(task.total, len(self.DATA))


if __name__ == "__main__":
    unittest.main()
