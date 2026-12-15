# -*- coding: utf-8 -*-
"""B 组核心+桥审计回归：节点旧尾巴/覆盖输入、导出缺帧大小写、
工程校验、下载 Range/超量、runner 回包、色彩数值等。"""
import json
import os
import sys
import tempfile
import unittest

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)),
                                "..", "bridge"))

from PIL import Image  # noqa: E402
import numpy as np  # noqa: E402

from common import BridgeError, _check_sequence_contiguous  # noqa: E402
import color_math  # noqa: E402
import color_nodes  # noqa: E402
import download_manager as dm  # noqa: E402
import export_validation as ev  # noqa: E402
import exporters  # noqa: E402
import loader_nodes  # noqa: E402
import merge_nodes  # noqa: E402
import project_io  # noqa: E402
import task_control as tc  # noqa: E402
import trimap  # noqa: E402


def mkframes(directory, nums, size=(8, 6), prefix="frame_", ext="png"):
    os.makedirs(directory, exist_ok=True)
    for n in nums:
        Image.new("RGB", size, (200, 100, 50)).save(
            os.path.join(directory, "%s%04d.%s" % (prefix, n, ext)))


class TestNodeOutDir(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.mkdtemp(prefix="mb-b-")

    def test_color_clears_stale_tail(self):
        src, out = self.tmp + "/src", self.tmp + "/out"
        mkframes(src, [0, 1, 2])
        mkframes(out, [0, 1, 2, 3, 4])
        # 上次节点输出带标记才清尾巴；无标记一律拒绝（防误删素材）
        open(out + "/.mattebox-node-output", "w").write("x")
        result = color_nodes.do_color_corrector(
            {"input_pattern": src + "/frame_%04d.png", "out_dir": out})
        self.assertEqual(result["frame_count"], 3)
        # 旧尾巴清掉；多一个节点输出标记文件（B3 防误删）。
        self.assertEqual(sorted(os.listdir(out)),
                         [".mattebox-node-output", "frame_0000.png",
                          "frame_0001.png", "frame_0002.png"])

    def test_merge_clears_stale_tail(self):
        bg, fg, out = self.tmp + "/bg", self.tmp + "/fg", self.tmp + "/out"
        mkframes(bg, [0, 1])
        mkframes(fg, [0, 1])
        mkframes(out, [0, 1, 2, 3])
        open(out + "/.mattebox-node-output", "w").write("x")
        merge_nodes.do_merge(
            {"background_pattern": bg + "/frame_%04d.png",
             "foreground_pattern": fg + "/frame_%04d.png",
             "out_dir": out})
        self.assertEqual(sorted(os.listdir(out)),
                         [".mattebox-node-output", "frame_0000.png",
                          "frame_0001.png"])

    def test_loader_out_equals_source_dir_rejected_and_source_kept(self):
        src = self.tmp + "/src"
        mkframes(src, [0, 1])
        with self.assertRaises(BridgeError):
            loader_nodes.do_loader_node({"frame_dir": src, "out_dir": src})
        self.assertEqual(sorted(os.listdir(src)),
                         ["frame_0000.png", "frame_0001.png"])

    def test_loader_varying_sizes_rejected(self):
        src = self.tmp + "/src"
        os.makedirs(src)
        Image.new("RGB", (8, 6)).save(src + "/frame_0000.png")
        Image.new("RGB", (4, 4)).save(src + "/frame_0001.png")
        with self.assertRaises(BridgeError) as cm:
            loader_nodes.do_loader_node(
                {"frame_dir": src, "out_dir": self.tmp + "/out"})
        self.assertEqual(cm.exception.code, "SEQUENCE_FRAME_MISMATCH")

    def test_loader_all_missing_black_rejected(self):
        with self.assertRaises(BridgeError):
            loader_nodes.do_loader_node(
                {"frames": [self.tmp + "/nope1.png",
                            self.tmp + "/nope2.png"],
                 "out_dir": self.tmp + "/out",
                 "missing_frames": "output_black"})


class TestExportAudit(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.mkdtemp(prefix="mb-b-exp-")

    def test_uppercase_png_missing_frame_rejected(self):
        fg, al = self.tmp + "/fg", self.tmp + "/al"
        mkframes(fg, [0, 2], ext="PNG")
        mkframes(al, [0, 2], ext="PNG")
        with self.assertRaises(BridgeError):
            ev.do_export(
                {"fg_pattern": fg + "/frame_%04d.PNG",
                 "alpha_pattern": al + "/frame_%04d.PNG",
                 "out_dir": self.tmp + "/exp", "format": "png_sequence"})

    def test_bad_preview_switch_rejected_before_writing(self):
        fg, al, exp = self.tmp + "/fg", self.tmp + "/al", self.tmp + "/exp"
        mkframes(fg, [0])
        mkframes(al, [0])
        with self.assertRaises(BridgeError):
            ev.do_export(
                {"fg_pattern": fg + "/frame_%04d.png",
                 "alpha_pattern": al + "/frame_%04d.png",
                 "out_dir": exp, "format": "png_sequence",
                 "preview_mp4": "banana"})
        self.assertFalse(os.path.isdir(exp) and os.listdir(exp))

    def test_single_side_corrupt_keeps_old_export(self):
        fg, al, exp = self.tmp + "/fg", self.tmp + "/al", self.tmp + "/exp"
        mkframes(fg, [0, 1])
        mkframes(al, [0, 1])
        with open(fg + "/frame_0001.png", "wb") as f:
            f.write(b"not png")
        os.makedirs(exp)
        Image.new("RGB", (8, 6)).save(exp + "/clip_fg_0000.png")
        Image.new("RGB", (8, 6)).save(exp + "/clip_fg_0001.png")
        with self.assertRaises(BridgeError):
            ev.do_export(
                {"fg_pattern": fg + "/frame_%04d.png",
                 "alpha_pattern": al + "/frame_%04d.png",
                 "out_dir": exp, "format": "png_sequence",
                 "export_alpha": False})
        self.assertEqual(sorted(os.listdir(exp)),
                         ["clip_fg_0000.png", "clip_fg_0001.png"])

    def test_huge_frame_gap_not_expanded(self):
        with self.assertRaises(BridgeError) as cm:
            _check_sequence_contiguous(
                ["f/frame_0000.png", "f/frame_99999999.png"], "序列",
                "f/frame_%04d.png")
        self.assertIn("99999998", cm.exception.message)
        with self.assertRaises(RuntimeError):
            exporters._check_export_sequences(
                "f_%04d.png", ["f_0000.png", "f_99999999.png"],
                "a_%04d.png", ["a_0000.png", "a_99999999.png"], "导出")


class TestProjectAudit(unittest.TestCase):
    def base(self, **kw):
        project = {"format": "mattebox-project", "version": 1,
                   "graph": {"nodes": [], "connections": []}}
        project.update(kw)
        return project

    def test_negative_version_rejected(self):
        with self.assertRaises(BridgeError):
            project_io.validate_project(self.base(version=-3))

    def test_outputs_non_dict_rejected_not_crash(self):
        project = self.base()
        project["graph"]["nodes"] = [
            {"id": "a", "type": "loader", "state": "done",
             "outputs": "oops"}]
        with self.assertRaises(BridgeError):
            project_io.validate_project(project)

    def test_done_without_outputs_marked_dirty(self):
        project = self.base()
        project["graph"]["nodes"] = [
            {"id": "a", "type": "loader", "state": "done"}]
        project = project_io.validate_project(project)
        warnings = project_io._result_warnings(project)
        self.assertEqual(project["graph"]["nodes"][0]["state"], "dirty")
        self.assertEqual(len(warnings), 1)

    def test_deep_nesting_chinese_error(self):
        deep, cur = {}, None
        cur = deep
        for _ in range(500):
            cur["a"] = {}
            cur = cur["a"]
        with self.assertRaises(BridgeError):
            project_io.validate_project(self.base(x=deep))

    def test_middle_missing_result_marked_dirty(self):
        with tempfile.TemporaryDirectory() as d:
            files = []
            for i in (0, 2):
                path = os.path.join(d, "frame_%04d.png" % i)
                Image.new("RGB", (4, 4)).save(path)
                files.append(path)
            files.insert(1, os.path.join(d, "frame_0001.png"))  # 缺中间
            project = self.base()
            project["graph"]["nodes"] = [
                {"id": "a", "type": "loader", "state": "done",
                 "outputs": {"image": {"files": files, "frame_count": 3}}}]
            project = project_io.validate_project(project)
            project_io._result_warnings(project)
            self.assertEqual(project["graph"]["nodes"][0]["state"], "dirty")


class _Resp:
    def __init__(self, body, status=200, headers=None):
        self.body, self.status = body, status
        self.headers = headers or {}
        self.pos = 0

    def __enter__(self):
        return self

    def __exit__(self, *args):
        pass

    def read1(self, n):
        chunk = self.body[self.pos:self.pos + n]
        self.pos += len(chunk)
        return chunk

    read = read1


class TestDownloadAudit(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.mkdtemp(prefix="mb-b-dl-")
        self.orig = dm.urllib.request.urlopen
        self.model = {"id": "m", "module": "x", "file": "m.pth",
                      "size_mb": None}

    def tearDown(self):
        dm.urllib.request.urlopen = self.orig

    def task(self):
        return dm.DownloadTask(self.model, self.tmp)

    def test_html_resume_keeps_part(self):
        task = self.task()
        with open(task.part, "wb") as f:
            f.write(b"P" * 100)
        dm.urllib.request.urlopen = lambda req, timeout=60: _Resp(
            b"<html>nope</html>", 200, {})
        with self.assertRaises(dm.DownloadError):
            task._download_from("http://x/m")
        self.assertEqual(os.path.getsize(task.part), 100)

    def test_206_wrong_range_rejected_part_kept(self):
        task = self.task()
        with open(task.part, "wb") as f:
            f.write(b"A" * 100)
        dm.urllib.request.urlopen = lambda req, timeout=60: _Resp(
            b"B" * 150, 206,
            {"Content-Length": "150",
             "Content-Range": "bytes 0-149/150"})
        with self.assertRaises(dm.DownloadError):
            task._download_from("http://x/m")
        self.assertEqual(os.path.getsize(task.part), 100)

    def test_oversize_body_aborted(self):
        task = self.task()
        dm.urllib.request.urlopen = lambda req, timeout=60: _Resp(
            b"C" * 10000, 200, {"Content-Length": "10"})
        with self.assertRaises(dm.DownloadError):
            task._download_from("http://x/m")

    def test_paused_counts_toward_parallel(self):
        mgr = dm.DownloadManager(self.tmp, max_parallel=1)
        task = self.task()
        task.status = "paused"
        mgr._tasks["m"] = task
        self.assertEqual(mgr._running_count(), 1)


class TestColorAndTrimap(unittest.TestCase):
    def test_histogram_equalize_constant_stays(self):
        img = np.full((4, 4, 3), 0.5)
        out = color_math.histogram_equalize(img)
        self.assertAlmostEqual(float(out[0, 0, 0]), 128 / 255, places=6)

    def test_levels_white_must_exceed_black(self):
        with tempfile.TemporaryDirectory() as d:
            src = os.path.join(d, "src")
            mkframes(src, [0])
            with self.assertRaises(BridgeError):
                color_nodes.do_color_corrector(
                    {"input_pattern": src + "/frame_%04d.png",
                     "out_dir": os.path.join(d, "out"),
                     "level_black": 0.8, "level_white": 0.2})

    def test_trimap_bad_kernel_chinese(self):
        for value in (float("nan"), None, "10"):
            with self.assertRaises(ValueError) as cm:
                trimap.make_trimap(np.zeros((4, 4), np.uint8),
                                   core_erode=value)
            self.assertIn("core_erode", str(cm.exception))

    def test_overlay_size_mismatch_raises(self):
        with self.assertRaises(ValueError):
            trimap.apply_overlay(np.zeros((4, 4), np.uint8),
                                 np.zeros((2, 2), np.uint8))


class TestRunnerResultValidation(unittest.TestCase):
    def run_fake(self, body):
        with tempfile.TemporaryDirectory() as d:
            with open(os.path.join(d, "runner.py"), "w",
                      encoding="utf-8") as f:
                f.write(body)
            orig = tc.module_dir
            tc.module_dir = lambda m: d
            try:
                return tc.run_runner("sam2", {"out_dir": d})
            finally:
                tc.module_dir = orig

    def test_ok_non_bool_rejected(self):
        with self.assertRaises(BridgeError):
            self.run_fake('import json\n'
                          'print(json.dumps({"ok": "true",'
                          ' "masks": ["x"]}))\n')

    def test_masks_missing_files_rejected(self):
        with self.assertRaises(BridgeError):
            self.run_fake('import json\n'
                          'print(json.dumps({"ok": True,'
                          ' "masks": ["/nope/mask_0000.png"]}))\n')


class TestProjectSizeLimits(unittest.TestCase):
    def test_too_many_nodes_rejected(self):
        project = {"format": "mattebox-project", "version": 1,
                   "graph": {"nodes": [
                       {"id": "n%d" % i, "type": "loader"}
                       for i in range(project_io.MAX_NODES + 1)],
                       "connections": [], "frames": []}}
        with self.assertRaises(BridgeError):
            project_io.validate_project(project)

    def test_save_parent_is_file_chinese_error(self):
        with tempfile.TemporaryDirectory() as d:
            blocker = os.path.join(d, "file")
            with open(blocker, "w") as f:
                f.write("x")
            project = {"format": "mattebox-project", "version": 1,
                       "graph": {"nodes": [], "connections": [],
                                 "frames": []}}
            with self.assertRaises(BridgeError):
                project_io.do_save_project(
                    {"path": os.path.join(blocker, "p.mattebox.json"),
                     "project": project})


if __name__ == "__main__":
    unittest.main()
