# -*- coding: utf-8 -*-
"""标题栏修复轮 + 2 轮检查回归：pid 判活、tint 权重、Loader 缺号、
工程导出节点不误脏、单导一边、ffmpeg 半截产物、缓存。"""
import os
import sys
import tempfile
import unittest

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)),
                                "..", "bridge"))

from PIL import Image  # noqa: E402
import numpy as np  # noqa: E402

import color_math  # noqa: E402
import download_manager as dm  # noqa: E402
import export_validation as ev  # noqa: E402
import loader_nodes  # noqa: E402
import process_tools  # noqa: E402
import project_io  # noqa: E402


class TestPidAlive(unittest.TestCase):
    def test_self_alive_and_bogus_dead(self):
        self.assertTrue(process_tools._pid_alive(os.getpid()))
        self.assertFalse(process_tools._pid_alive(0))
        self.assertFalse(process_tools._pid_alive(-5))
        self.assertFalse(process_tools._pid_alive("x"))


class TestTintWeight(unittest.TestCase):
    def test_shadow_tint_not_squared(self):
        grey = np.full((4, 4, 3), 0.125)  # 阴影权重 0.25
        out = color_math.color_correct(grey, {"shadows_tint_r": 0.4})
        self.assertAlmostEqual(float(out[0, 0, 0] - 0.125), 0.1, places=6)


class TestLoaderGaps(unittest.TestCase):
    def test_list_input_keeps_gap_placeholder(self):
        with tempfile.TemporaryDirectory() as d:
            files = []
            for n in (0, 2):
                p = os.path.join(d, "frame_%04d.png" % n)
                Image.new("RGB", (4, 4)).save(p)
                files.append(p)
            got = loader_nodes._source_files(
                {"input_files": files})
            self.assertEqual(len(got), 3)
            self.assertIsNone(got[1])


class TestExportNodeNotDirty(unittest.TestCase):
    def test_prores_output_stays_done(self):
        with tempfile.TemporaryDirectory() as d:
            mov = os.path.join(d, "out.mov")
            with open(mov, "wb") as f:
                f.write(b"\x00" * 1024)
            project = {"graph": {"nodes": [
                {"id": "e", "type": "export", "state": "done",
                 "outputs": {"video": {"files": [mov],
                                       "frame_count": 1}}}]}}
            warnings = project_io._result_warnings(project)
            self.assertEqual(project["graph"]["nodes"][0]["state"], "done")
            self.assertEqual(warnings, [])


class TestSingleSideExport(unittest.TestCase):
    def test_fg_only_without_alpha_pattern(self):
        with tempfile.TemporaryDirectory() as d:
            src, out = d + "/src", d + "/out"
            os.makedirs(src)
            for n in range(3):
                Image.new("RGBA", (8, 6)).save(
                    os.path.join(src, "fg_%04d.png" % n))
            result = ev.do_export({
                "fg_pattern": src + "/fg_%04d.png",
                "format": "png_sequence", "out_dir": out,
                "prefix": "shot", "export_fg": True,
                "export_alpha": False})
            self.assertEqual(result["frames"], 3)
            self.assertEqual(len([f for f in os.listdir(out)
                                  if "_fg_" in f]), 3)


class TestInstalledCache(unittest.TestCase):
    def test_cache_accumulates_across_models(self):
        mgr = dm.DownloadManager.__new__(dm.DownloadManager)
        mgr._installed_cache = {}
        with tempfile.TemporaryDirectory() as d:
            mgr.models_dir = d
            import hashlib
            sha = hashlib.sha256(b"x" * 100).hexdigest()
            for i in range(2):
                mod = os.path.join(d, "mod%d" % i)
                os.makedirs(mod)
                with open(os.path.join(mod, "m.bin"), "wb") as f:
                    f.write(b"x" * 100)
                ok, _ = mgr.check_installed(
                    {"module": "mod%d" % i, "file": "m.bin",
                     "size": 100, "sha256": sha})
                self.assertTrue(ok)
            self.assertEqual(len(mgr._installed_cache), 2)


if __name__ == "__main__":
    unittest.main()


class TestRound2Abnormal(unittest.TestCase):
    def test_pid_huge_no_overflow(self):
        self.assertFalse(process_tools._pid_alive(10 ** 30))
        self.assertFalse(process_tools._pid_alive(2 ** 32 + 5))

    def test_staging_sibling_not_deleted(self):
        import video_io
        with tempfile.TemporaryDirectory() as d:
            frame_dir = os.path.join(d, "clip_frames")
            os.makedirs(frame_dir)
            sibling = os.path.join(d, "clip_frames.staging-important")
            os.makedirs(sibling)
            victim = os.path.join(sibling, "keep.txt")
            open(victim, "w").write("x")
            video_io._staging_dir(frame_dir)
            self.assertTrue(os.path.exists(victim))

    def test_loader_huge_gap_rejected(self):
        from common import BridgeError
        with self.assertRaises(BridgeError):
            loader_nodes._source_files(
                {"input_files": ["/x/frame_0000.png",
                                 "/x/frame_3000000.png"]})

    def test_export_prefix_reserved_and_pct(self):
        from common import BridgeError
        for pref in ("CON", "aux", "clip%04d", "clip[ab]"):
            with self.assertRaises(BridgeError):
                ev._validate_export_params(
                    {"format": "png_sequence", "out_dir": "/tmp/x",
                     "prefix": pref})

    def test_color_extreme_finite(self):
        rgb = np.full((2, 2, 3), 0.9)
        p = {"level_black": -0.5, "level_white": 0.0,
             "level_gamma": 0.1, "level_out_low": -0.5,
             "level_out_high": 2.0}
        for r in ("master", "highlights"):
            p[r + "_gain"] = 8
            p[r + "_gamma"] = 0.1
            p[r + "_contrast"] = 4
        out = color_math.color_correct(rgb, p)
        self.assertTrue(bool(np.all(np.isfinite(out))))

    def test_project_bad_middle_frame_dirty(self):
        with tempfile.TemporaryDirectory() as d:
            files = []
            for n in range(7):
                p = os.path.join(d, "frame_%04d.png" % n)
                if n == 1:
                    open(p, "wb").write(b"not png at all........")
                else:
                    Image.new("RGB", (4, 4)).save(p)
                files.append(p)
            proj = {"graph": {"nodes": [
                {"id": "a", "type": "loader", "state": "done",
                 "outputs": {"image": {"files": files,
                                       "frame_count": 7}}}]}}
            project_io._result_warnings(proj)
            self.assertEqual(proj["graph"]["nodes"][0]["state"], "dirty")


class TestRound2Leftover(unittest.TestCase):
    def test_color_input_sorted_by_frame_no(self):
        import color_nodes
        with tempfile.TemporaryDirectory() as d:
            files = []
            for n in range(3):
                p = os.path.join(d, "frame_%04d.png" % n)
                Image.new("RGB", (4, 4)).save(p)
                files.append(p)
            got = color_nodes._input_files(
                {"input_files": list(reversed(files))})
            self.assertEqual([os.path.basename(x) for x in got],
                             ["frame_0000.png", "frame_0001.png",
                              "frame_0002.png"])

    def test_no_marker_dir_frames_not_cleared(self):
        import node_outputs
        from common import BridgeError
        with tempfile.TemporaryDirectory() as d:
            for n in range(2):
                Image.new("RGB", (4, 4)).save(
                    os.path.join(d, "frame_%04d.png" % n))
            with self.assertRaises(BridgeError):
                node_outputs.prepare_frame_out_dir(d, [], 2)
            self.assertTrue(os.path.exists(
                os.path.join(d, "frame_0000.png")))
