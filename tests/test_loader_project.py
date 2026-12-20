# -*- coding: utf-8 -*-
"""导入节点（Trim/Hold/Loop/Reverse/Global/Missing/Alpha）与
工程存读往返测试。"""
import json
import os
import sys
import tempfile
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(os.path.dirname(HERE), "bridge"))

from PIL import Image  # noqa: E402

from common import BridgeError  # noqa: E402
from loader_nodes import (  # noqa: E402
    apply_loader, do_loader_node, map_frame_indices, parse_loader_params)
from project_io import do_load_project, do_save_project  # noqa: E402


def make_frames(directory, count, skip=()):
    os.makedirs(directory, exist_ok=True)
    for i in range(count):
        if i in skip:
            continue
        # 每帧纯色，红通道 = 帧号*20，方便认出映射结果
        Image.new("RGBA", (8, 8), (i * 20, 0, 0, 128)).save(
            os.path.join(directory, "frame_%04d.png" % i))
    return directory


def red_values(out_dir, count):
    values = []
    for i in range(count):
        with Image.open(os.path.join(out_dir, "frame_%04d.png" % i)) as img:
            values.append(img.convert("RGBA").getpixel((0, 0))[0])
    return values


class TestLoaderMapping(unittest.TestCase):
    def map(self, count, **params):
        return map_frame_indices(count, parse_loader_params(params))

    def test_trim(self):
        self.assertEqual(self.map(10, trim_in=2, trim_out=5), [2, 3, 4, 5])

    def test_reverse(self):
        self.assertEqual(self.map(4, reverse=True), [3, 2, 1, 0])

    def test_hold_first_last_counts(self):
        self.assertEqual(
            self.map(3, hold_first=2, hold_last=1), [0, 0, 0, 1, 2, 2])

    def test_loop_fills_global(self):
        self.assertEqual(
            self.map(3, global_in=0, global_out=7, loop=True),
            [0, 1, 2, 0, 1, 2, 0, 1])

    def test_global_truncates(self):
        self.assertEqual(self.map(10, global_in=5, global_out=8), [0, 1, 2, 3])

    def test_missing_hold_and_black(self):
        self.assertEqual(
            self.map(2, global_in=0, global_out=4,
                     missing_frames="hold_previous"), [0, 1, 1, 1, 1])
        self.assertEqual(
            self.map(2, global_in=0, global_out=3,
                     missing_frames="output_black"), [0, 1, None, None])

    def test_missing_fail_and_wait_are_chinese_errors(self):
        for mode in ("fail", "wait"):
            with self.assertRaises(BridgeError) as ctx:
                self.map(2, global_in=0, global_out=5, missing_frames=mode)
            self.assertIn("帧", ctx.exception.message)

    def test_trim_out_of_range(self):
        with self.assertRaises(BridgeError):
            self.map(3, trim_in=5)


class TestLoaderNode(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.mkdtemp(prefix="mb-loader-")
        self.src = make_frames(os.path.join(self.tmp, "src"), 5)

    def run_loader(self, **params):
        base = {"frame_dir": self.src,
                "out_dir": os.path.join(self.tmp, "out"),
                "node_id": "loader-1"}
        base.update(params)
        return do_loader_node(base)

    def test_trim_hold_loop_frame_count_and_content(self):
        result = self.run_loader(trim_in=1, trim_out=3, hold_first=1,
                                 global_in=0, global_out=6, loop=True)
        self.assertEqual(result["frame_count"], 7)
        # 段 [1,2,3]，hold 首帧 → [1,1,2,3]，loop 填到 7 → [1,1,2,3,1,1,2]
        self.assertEqual(red_values(result["out_dir"], 7),
                         [20, 20, 40, 60, 20, 20, 40])
        self.assertEqual(result["outputs"]["image"]["frame_count"], 7)

    def test_reverse_content(self):
        result = self.run_loader(reverse=True)
        self.assertEqual(red_values(result["out_dir"], 5),
                         [80, 60, 40, 20, 0])

    def test_alpha_solid_and_invert(self):
        result = self.run_loader(make_alpha_solid=True)
        with Image.open(result["first_frame"]) as img:
            self.assertEqual(img.convert("RGBA").getpixel((0, 0))[3], 255)
        result = self.run_loader(invert_alpha=True)
        with Image.open(result["first_frame"]) as img:
            self.assertEqual(img.convert("RGBA").getpixel((0, 0))[3], 127)

    def test_missing_source_file_policies(self):
        src = make_frames(os.path.join(self.tmp, "gap"), 5, skip=(2,))
        # 源序列内部缺号 = 稀疏样本（CopyCat 六帧 alpha 的形状）：
        # 默认不再报错，缺帧明确无样本、不写黑帧冒充。
        result = do_loader_node({"frame_dir": src,
                                 "out_dir": os.path.join(self.tmp, "o1")})
        self.assertTrue(result["sparse"])
        self.assertEqual(result["present_frames"], [0, 1, 3, 4])
        self.assertEqual(result["frame_count"], 5)
        self.assertFalse(os.path.exists(
            os.path.join(self.tmp, "o1", "frame_0002.png")))
        result = do_loader_node({
            "frame_dir": src, "out_dir": os.path.join(self.tmp, "o2"),
            "missing_frames": "hold_previous"})
        self.assertEqual(result["frame_count"], 5)
        self.assertEqual(red_values(result["out_dir"], 5),
                         [0, 20, 20, 60, 80])
        result = do_loader_node({
            "frame_dir": src, "out_dir": os.path.join(self.tmp, "o3"),
            "missing_frames": "output_black"})
        self.assertEqual(red_values(result["out_dir"], 5),
                         [0, 20, 0, 60, 80])

    def test_remove_curve_darkens(self):
        src = os.path.join(self.tmp, "gray")
        os.makedirs(src)
        Image.new("RGBA", (8, 8), (128, 128, 128, 255)).save(
            os.path.join(src, "frame_0000.png"))
        result = do_loader_node({
            "frame_dir": src, "out_dir": os.path.join(self.tmp, "o4"),
            "remove_curve": True, "source_space": "srgb"})
        with Image.open(result["first_frame"]) as img:
            value = img.convert("RGBA").getpixel((0, 0))[0]
        self.assertLess(value, 80)  # sRGB 0.5 → 线性约 0.214 → 55

    def test_apply_loader_direct(self):
        files = [os.path.join(self.src, "frame_%04d.png" % i)
                 for i in range(5)]
        result = apply_loader({"trim_in": 2}, files,
                              os.path.join(self.tmp, "direct"))
        self.assertEqual(result["frame_count"], 3)


def sample_project(out_file):
    return {
        "format": "mattebox-project", "version": 1,
        "graph": {
            "nodes": [
                {"id": "n1", "type": "loader", "name": "导入素材1",
                 "x": 0, "y": 0, "state": "done",
                 "params": {"path": "/tmp/clip.mp4", "trim_in": 0},
                 "outputs": {"image": {"dir": "/tmp/o",
                                       "pattern": "frame_%04d.png",
                                       "files": [out_file],
                                       "frame_count": 1}}},
                {"id": "n2", "type": "colorCorrector", "name": "调色1",
                 "x": 240, "y": 0, "state": "dirty",
                 "params": {"master_gain": 1.2}, "outputs": {}},
            ],
            "connections": [
                {"id": "c1", "from_node": "n1", "from_port": "image",
                 "to_node": "n2", "to_port": "image",
                 "waypoints": [{"x": 120, "y": 40}, {"x": 180, "y": 40}]},
            ],
            "frames": [{"id": "f1", "name": "抠像组", "node_ids": ["n1", "n2"]}],
            "settings": {"snap_to_grid": True, "grid_step": 24},
        },
        "timeline": {"fps": 23.976, "in_frame": 0, "out_frame": -1},
        "viewer": {"node_id": "n2"},
    }


class TestProjectIo(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.mkdtemp(prefix="mb-project-")
        self.result_file = os.path.join(self.tmp, "frame_0000.png")
        Image.new("RGBA", (4, 4)).save(self.result_file)
        self.path = os.path.join(self.tmp, "test.mattebox.json")

    def test_save_load_roundtrip(self):
        project = sample_project(self.result_file)
        saved = do_save_project({"path": self.path, "project": project})
        self.assertEqual(saved["node_count"], 2)
        loaded = do_load_project({"path": self.path})
        self.assertEqual(loaded["project"], project)
        self.assertEqual(loaded["warnings"], [])

    def test_missing_result_marks_dirty_with_warning(self):
        project = sample_project(os.path.join(self.tmp, "gone.png"))
        do_save_project({"path": self.path, "project": project})
        loaded = do_load_project({"path": self.path})
        self.assertEqual(loaded["project"]["graph"]["nodes"][0]["state"],
                         "dirty")
        self.assertEqual(len(loaded["warnings"]), 1)

    def test_invalid_projects_chinese_errors(self):
        bad_cases = [
            {"format": "other", "version": 1, "graph": {"nodes": []}},
            {"format": "mattebox-project", "version": 99,
             "graph": {"nodes": []}},
            {"format": "mattebox-project", "version": 1,
             "graph": {"nodes": [{"id": "a", "type": "nope"}]}},
            {"format": "mattebox-project", "version": 1,
             "graph": {"nodes": [{"id": "a", "type": "loader"},
                                 {"id": "a", "type": "loader"}]}},
            {"format": "mattebox-project", "version": 1,
             "graph": {"nodes": [{"id": "a", "type": "loader"}],
                       "connections": [{"from_node": "a",
                                        "from_port": "image",
                                        "to_node": "ghost",
                                        "to_port": "image"}]}},
        ]
        for project in bad_cases:
            with self.assertRaises(BridgeError):
                do_save_project({"path": self.path, "project": project})

    def test_load_missing_and_corrupt(self):
        with self.assertRaises(BridgeError) as ctx:
            do_load_project({"path": os.path.join(self.tmp, "no.json")})
        self.assertEqual(ctx.exception.code, "FILE_NOT_FOUND")
        with open(self.path, "w") as handle:
            handle.write("{不是 json")
        with self.assertRaises(BridgeError) as ctx:
            do_load_project({"path": self.path})
        self.assertIn("autosave", ctx.exception.message)

    def test_save_is_atomic_no_tmp_left(self):
        do_save_project({"path": self.path,
                         "project": sample_project(self.result_file)})
        leftovers = [n for n in os.listdir(self.tmp)
                     if n.startswith(".mattebox-")]
        self.assertEqual(leftovers, [])
        with open(self.path, encoding="utf-8") as handle:
            self.assertEqual(json.load(handle)["format"], "mattebox-project")


if __name__ == "__main__":
    unittest.main()


class TestMergeNode(unittest.TestCase):
    def test_over_composite_and_gain(self):
        from merge_nodes import composite
        import numpy as np
        bg = np.zeros((2, 2, 3)); bg[..., 2] = 1.0  # 蓝背景
        fg = np.zeros((2, 2, 3)); fg[..., 0] = 1.0  # 红前景
        rgb, alpha = composite(bg, None, fg, np.full((2, 2), 0.5),
                               "over", 1.0)
        self.assertAlmostEqual(float(rgb[0, 0, 0]), 0.5, places=6)
        self.assertAlmostEqual(float(rgb[0, 0, 2]), 0.5, places=6)
        self.assertAlmostEqual(float(alpha[0, 0]), 1.0, places=6)
        rgb, _ = composite(bg, None, fg, np.ones((2, 2)), "over", 0.0)
        self.assertAlmostEqual(float(rgb[0, 0, 2]), 1.0, places=6)

    def test_merge_sequence_and_frame_mismatch(self):
        from merge_nodes import do_merge
        tmp = tempfile.mkdtemp(prefix="mb-merge-")
        bg = make_frames(os.path.join(tmp, "bg"), 3)
        fg = make_frames(os.path.join(tmp, "fg"), 3)
        result = do_merge({
            "background_pattern": os.path.join(bg, "frame_%04d.png"),
            "foreground_pattern": os.path.join(fg, "frame_%04d.png"),
            "out_dir": os.path.join(tmp, "out"), "node_id": "merge-1"})
        self.assertEqual(result["frame_count"], 3)
        self.assertEqual(result["outputs"]["image"]["frame_count"], 3)
        fg2 = make_frames(os.path.join(tmp, "fg2"), 2)
        with self.assertRaises(BridgeError):
            do_merge({
                "background_pattern": os.path.join(bg, "frame_%04d.png"),
                "foreground_pattern": os.path.join(fg2, "frame_%04d.png"),
                "out_dir": os.path.join(tmp, "out2")})

    def test_merge_window_slices_each_route_by_origin(self):
        # 背景 origin=0、前景 origin=1：时间线 1–2 帧要切背景 1..2、
        # 前景 0..1，不能拿背景下标去切前景（会越界或配错帧）。
        from merge_nodes import do_merge
        tmp = tempfile.mkdtemp(prefix="mb-merge-origin-")
        bg = make_frames(os.path.join(tmp, "bg"), 4)
        fg = make_frames(os.path.join(tmp, "fg"), 4)
        result = do_merge({
            "background_pattern": os.path.join(bg, "frame_%04d.png"),
            "foreground_pattern": os.path.join(fg, "frame_%04d.png"),
            "timeline_in": 1, "timeline_out": 2,
            "input_origins": {"background": 0, "foreground": 1},
            "out_dir": os.path.join(tmp, "out"), "node_id": "merge-3"})
        self.assertEqual(result["frame_count"], 2)

    def test_timeline_window_only_composites_range(self):
        from merge_nodes import do_merge
        tmp = tempfile.mkdtemp(prefix="mb-merge-range-")
        bg = make_frames(os.path.join(tmp, "bg"), 4)
        fg = make_frames(os.path.join(tmp, "fg"), 4)
        result = do_merge({
            "background_pattern": os.path.join(bg, "frame_%04d.png"),
            "foreground_pattern": os.path.join(fg, "frame_%04d.png"),
            "start_frame": 1, "end_frame": 2,
            "out_dir": os.path.join(tmp, "out"), "node_id": "merge-2"})
        self.assertEqual(result["frame_count"], 2)
        self.assertEqual(len(result["outputs"]["image"]["files"]), 2)
        with self.assertRaises(BridgeError):
            do_merge({
                "background_pattern": os.path.join(bg, "frame_%04d.png"),
                "foreground_pattern": os.path.join(fg, "frame_%04d.png"),
                "start_frame": 9, "end_frame": 12,
                "out_dir": os.path.join(tmp, "out-bad")})
