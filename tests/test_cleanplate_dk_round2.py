# -*- coding: utf-8 -*-
"""清洁板/DK 第二轮修复契约（2026-12-20，原理审查 M1-M7/S1-S8）。

合成图断言判据/安全网/Hold/Grow-Fill/Spill/Replace/Ranges，
文本契约钉界面接线（品红口颜色、Delete 删连线、拖线防护、
Reset Ranges、warnings 上状态栏、旧工程迁移）。
"""
import os
import sys
import tempfile
import unittest
from pathlib import Path

SRC = Path(__file__).resolve().parent.parent

import numpy as np
from PIL import Image

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
BRIDGE = os.path.join(ROOT, "bridge")
if BRIDGE not in sys.path:
    sys.path.insert(0, BRIDGE)

from common import BridgeError  # noqa: E402
from delta_keyer import do_delta_keyer  # noqa: E402
from matte_nodes import do_clean_plate  # noqa: E402


def write_frames(root, name, frames):
    frames_dir = os.path.join(root, name)
    os.makedirs(frames_dir)
    for index, frame in enumerate(frames):
        Image.fromarray(frame).save(
            os.path.join(frames_dir, "frame_%04d.png" % index))
    return os.path.join(frames_dir, "frame_%04d.png")


def read(rel):
    with open(os.path.join(ROOT, rel), encoding="utf-8") as fh:
        return fh.read()


class TestM1ScreenScore(unittest.TestCase):
    def test_wood_skin_pants_are_subject_dark_screen_is_screen(self):
        # fat_mis 取样色量级：木板/肤色/深裤判主体（填掉），
        # 暗幕布判幕布（保留）。第一轮欧氏距离全反。
        frame = np.zeros((64, 64, 3), dtype=np.uint8)
        frame[:] = (93, 195, 39)
        frame[:, :16] = (45, 105, 20)      # 暗幕布
        frame[8:24, 24:40] = (150, 100, 60)   # 木板
        frame[28:44, 24:40] = (210, 160, 130)  # 肤色
        frame[48:60, 24:40] = (45, 50, 70)    # 深色裤
        with tempfile.TemporaryDirectory() as root:
            pattern = write_frames(root, "frames", [frame])
            base = {"image_pattern": pattern, "bg_r": 93, "bg_g": 195,
                    "bg_b": 39, "erode": 0}
            view = do_clean_plate(dict(
                base, view_mode="pre_matte",
                out_dir=os.path.join(root, "view")))
            matte = np.asarray(Image.open(view["files"][0]))
            self.assertGreater(int(matte[32, 8, 0]), 200)   # 暗幕布白
            self.assertLess(int(matte[16, 32, 0]), 55)      # 木板黑
            self.assertLess(int(matte[36, 32, 0]), 55)      # 肤色黑
            self.assertLess(int(matte[54, 32, 0]), 55)      # 裤子黑
            plate = do_clean_plate(dict(
                base, out_dir=os.path.join(root, "plate")))
            img = np.asarray(Image.open(plate["files"][0]))
            # 木板被填成幕布绿，不再留在底板上。
            self.assertGreater(int(img[16, 32, 1]), 150)
            self.assertTrue(np.array_equal(img[32, 8, :3],
                                           [45, 105, 20]))


class TestM2PlateSafetyNet(unittest.TestCase):
    def test_bad_plate_does_not_eat_subject_and_warns(self):
        frame = np.zeros((64, 64, 3), dtype=np.uint8)
        frame[:] = (0, 220, 0)
        frame[20:44, 20:44] = (200, 120, 90)
        plate = np.zeros((64, 64, 3), dtype=np.uint8)
        plate[:] = (0, 220, 0)
        plate[20:44, 20:44] = (200, 120, 90)  # 板上残留主体（坏板）
        with tempfile.TemporaryDirectory() as root:
            pattern = write_frames(root, "frames", [frame])
            plate_pattern = write_frames(root, "plate", [plate])
            result = do_delta_keyer({
                "image_pattern": pattern, "bg_g": 220,
                "clean_plate_pattern": plate_pattern,
                "out_dir": os.path.join(root, "out")})
            alpha = np.asarray(Image.open(result["alpha"][0]))
            # 主体不被吃（第一轮 base≤0 时 alpha 直接 0）。
            self.assertGreater(int(alpha[32, 32]), 200)
            self.assertTrue(any("标尺异常" in w
                                for w in result.get("warnings", [])))

    def test_plate_alpha_hole_falls_back_to_global(self):
        frame = np.zeros((64, 64, 3), dtype=np.uint8)
        frame[:] = (0, 220, 0)
        frame[20:44, 20:44] = (200, 120, 90)
        plate = np.zeros((64, 64, 4), dtype=np.uint8)
        plate[:] = (200, 120, 90, 0)  # 整板透明洞（无效）
        with tempfile.TemporaryDirectory() as root:
            pattern = write_frames(root, "frames", [frame])
            plate_pattern = write_frames(root, "plate", [plate])
            result = do_delta_keyer({
                "image_pattern": pattern, "bg_g": 220,
                "clean_plate_pattern": plate_pattern,
                "out_dir": os.path.join(root, "out")})
            alpha = np.asarray(Image.open(result["alpha"][0]))
            self.assertLessEqual(int(alpha[2, 2]), 2)
            self.assertGreaterEqual(int(alpha[32, 32]), 253)

    def test_gray_bg_with_plate_warns_channel_mismatch_warns(self):
        frame = np.zeros((64, 64, 3), dtype=np.uint8)
        frame[:] = (0, 0, 220)  # 蓝幕
        plate = np.zeros((64, 64, 3), dtype=np.uint8)
        plate[:] = (0, 0, 220)
        with tempfile.TemporaryDirectory() as root:
            pattern = write_frames(root, "frames", [frame])
            plate_pattern = write_frames(root, "plate", [plate])
            # bg 默认纯绿配蓝幕板：通道不一致警告，不静默抠错。
            result = do_delta_keyer({
                "image_pattern": pattern,
                "clean_plate_pattern": plate_pattern,
                "out_dir": os.path.join(root, "out")})
            self.assertTrue(any("主通道不一致" in w
                                for w in result.get("warnings", [])))


class TestM3HoldFrame(unittest.TestCase):
    def test_hold_preview_window_keeps_held_plate(self):
        frames = []
        for i in range(5):
            frame = np.zeros((64, 64, 3), dtype=np.uint8)
            frame[:] = (0, 180 + i * 10, 0)
            frame[20:44, 20:44] = (200, 120, 90)
            frames.append(frame)
        with tempfile.TemporaryDirectory() as root:
            pattern = write_frames(root, "frames", frames)
            # 预览窗口收成第 4 帧一帧，Hold 定格第 0 帧：
            # 底板必须是第 0 帧的（180 绿），不是当前帧。
            result = do_clean_plate({
                "image_pattern": pattern, "bg_g": 200,
                "time_mode": "hold_frame", "hold_frame": 0,
                "timeline_in": 4, "timeline_out": 4,
                "input_origins": {"image": 0},
                "out_dir": os.path.join(root, "out")})
            self.assertEqual(result["frame_count"], 1)
            img = np.asarray(Image.open(result["files"][0]))
            self.assertEqual(int(img[2, 2, 1]), 180)


class TestM4GrowFill(unittest.TestCase):
    def test_grow_distance_and_fill_hole_alpha(self):
        frame = np.zeros((64, 64, 3), dtype=np.uint8)
        frame[:] = (0, 220, 0)
        frame[12:52, 12:52] = (200, 120, 90)  # 大洞
        with tempfile.TemporaryDirectory() as root:
            pattern = write_frames(root, "frames", [frame])
            base = {"image_pattern": pattern, "bg_g": 220, "erode": 0}
            small = do_clean_plate(dict(
                base, grow_edges=4, fill=False,
                out_dir=os.path.join(root, "small")))
            img = np.asarray(Image.open(small["files"][0]))
            self.assertEqual(int(img[32, 32, 3]), 0)    # 洞中心透明
            self.assertEqual(int(img[14, 32, 3]), 255)  # Grow 内填上
            self.assertTrue(any("没填满" in w
                                for w in small.get("warnings", [])))
            filled = do_clean_plate(dict(
                base, grow_edges=4, fill=True,
                out_dir=os.path.join(root, "filled")))
            img = np.asarray(Image.open(filled["files"][0]))
            self.assertEqual(int(img[32, 32, 3]), 255)  # Fill 兜底


class TestM5SpillEdgeOnly(unittest.TestCase):
    def test_solid_green_interior_untouched_edge_despilled(self):
        frame = np.zeros((64, 64, 3), dtype=np.uint8)
        frame[:] = (0, 220, 0)
        frame[16:48, 16:48] = (30, 180, 30)  # 绿衣服实心块
        with tempfile.TemporaryDirectory() as root:
            pattern = write_frames(root, "frames", [frame])
            result = do_delta_keyer({
                "image_pattern": pattern, "bg_g": 220,
                "spill_amount": 1.0,
                "out_dir": os.path.join(root, "out")})
            fg = np.asarray(Image.open(result["fg"][0]))
            # 实心内部颜色不变（第一轮全图削一半）。
            self.assertTrue(np.array_equal(fg[32, 32, :3], [30, 180, 30]))


class TestM6ViewModes(unittest.TestCase):
    def test_matte_view_is_pre_merge_and_warns(self):
        frame = np.zeros((64, 64, 3), dtype=np.uint8)
        frame[:] = (0, 220, 0)
        frame[20:44, 20:44] = (200, 120, 90)
        garbage = np.zeros((64, 64), dtype=np.uint8)
        garbage[24:40, 24:40] = 255
        with tempfile.TemporaryDirectory() as root:
            pattern = write_frames(root, "frames", [frame])
            garbage_path = os.path.join(root, "garbage.png")
            Image.fromarray(garbage).save(garbage_path)
            result = do_delta_keyer({
                "image_pattern": pattern, "bg_g": 220,
                "garbage_pattern": garbage_path, "view_mode": "matte",
                "out_dir": os.path.join(root, "out")})
            fg = np.asarray(Image.open(result["fg"][0]))
            alpha = np.asarray(Image.open(result["alpha"][0]))
            # Matte 视图含 garbage 改判前 alpha（主体中心白），
            # alpha 路是合并后（中心黑）。
            self.assertEqual(int(fg[32, 32, 0]), 255)
            self.assertEqual(int(alpha[32, 32]), 0)
            self.assertTrue(any("灰度图" in w
                                for w in result.get("warnings", [])))


class TestM7RangesAccumulate(unittest.TestCase):
    def test_accumulated_range_recognizes_two_screen_tones(self):
        frame = np.zeros((64, 64, 3), dtype=np.uint8)
        frame[:, :32] = (60, 160, 40)    # 暗幕布色度
        frame[:, 32:] = (120, 220, 70)   # 亮幕布色度
        frame[24:40, 24:40] = (200, 120, 90)
        # 两块幕布色度盒（框选累积的等价参数）。
        def chroma(rgb):
            total = float(sum(rgb))
            return [c / total for c in rgb]
        lo = [min(a, b) for a, b in zip(chroma((60, 160, 40)),
                                        chroma((120, 220, 70)))]
        hi = [max(a, b) for a, b in zip(chroma((60, 160, 40)),
                                        chroma((120, 220, 70)))]
        with tempfile.TemporaryDirectory() as root:
            pattern = write_frames(root, "frames", [frame])
            result = do_clean_plate({
                "image_pattern": pattern, "bg_r": 60, "bg_g": 160,
                "bg_b": 40, "method": "ranges", "erode": 0,
                "range_sampled": True,
                "range_min_r": lo[0], "range_min_g": lo[1],
                "range_min_b": lo[2], "range_max_r": hi[0],
                "range_max_g": hi[1], "range_max_b": hi[2],
                "view_mode": "pre_matte",
                "out_dir": os.path.join(root, "out")})
            matte = np.asarray(Image.open(result["files"][0]))
            self.assertGreater(int(matte[8, 8, 0]), 200)
            self.assertGreater(int(matte[8, 56, 0]), 200)
            self.assertLess(int(matte[32, 32, 0]), 55)

    def test_range_width_zero_rejected(self):
        frame = np.zeros((16, 16, 3), dtype=np.uint8)
        frame[:] = (0, 220, 0)
        with tempfile.TemporaryDirectory() as root:
            pattern = write_frames(root, "frames", [frame])
            with self.assertRaises(BridgeError):
                do_clean_plate({
                    "image_pattern": pattern, "bg_g": 220,
                    "method": "ranges", "range_width": 0,
                    "out_dir": os.path.join(root, "out")})


class TestSItems(unittest.TestCase):
    def test_pre_matte_pulls_screen_before_key(self):
        # S1：暗角幕布开 Pre-Matte 拉匀后背景清零，不靠加大 Gain。
        frame = np.zeros((64, 64, 3), dtype=np.uint8)
        frame[:] = (0, 220, 0)
        frame[:, :32] = (40, 140, 30)  # 暗角
        frame[20:44, 20:44] = (200, 120, 90)
        with tempfile.TemporaryDirectory() as root:
            pattern = write_frames(root, "frames", [frame])
            base = {"image_pattern": pattern, "bg_r": 0, "bg_g": 220,
                    "bg_b": 0}
            plain = do_delta_keyer(dict(
                base, out_dir=os.path.join(root, "plain")))
            # 真实工作流：框选暗角+亮幕布累积色度范围后，
            # Pre-Matte 按范围认幕布拉匀。
            def chroma(rgb):
                total = float(sum(rgb))
                return [c / total for c in rgb]
            lo = [min(a, b) for a, b in zip(chroma((40, 140, 30)),
                                            chroma((0, 220, 0)))]
            hi = [max(a, b) for a, b in zip(chroma((40, 140, 30)),
                                            chroma((0, 220, 0)))]
            pre = do_delta_keyer(dict(
                base, pre_matte_enable=True, range_sampled=True,
                range_min_r=lo[0], range_min_g=lo[1],
                range_min_b=lo[2], range_max_r=hi[0],
                range_max_g=hi[1], range_max_b=hi[2],
                out_dir=os.path.join(root, "pre")))
            plain_alpha = np.asarray(Image.open(plain["alpha"][0]))
            pre_alpha = np.asarray(Image.open(pre["alpha"][0]))
            self.assertGreater(int(plain_alpha[4, 4]), 40)
            self.assertLess(int(pre_alpha[4, 4]), 10)
            self.assertGreater(int(pre_alpha[32, 32]), 240)

    def test_subpixel_morph_and_clean_fg_bg_nonlinear(self):
        # S2：0.5 腐蚀有可见变化；Clean FG 只抬高区不动低区。
        from delta_keyer import _clean_background, _clean_foreground
        alpha = np.array([0.05, 0.5, 0.9])
        self.assertLess(_clean_background(alpha, 1.0)[0], 0.01)
        self.assertGreater(_clean_background(alpha, 1.0)[2], 0.85)
        self.assertGreater(_clean_foreground(alpha, 1.0)[2], 0.95)
        self.assertLess(_clean_foreground(alpha, 1.0)[0], 0.06)

    def test_solid_garbage_priority_and_solid_replace(self):
        frame = np.zeros((64, 64, 3), dtype=np.uint8)
        frame[:] = (0, 220, 0)
        garbage = np.zeros((64, 64), dtype=np.uint8)
        garbage[16:48, 16:48] = 255
        solid = np.zeros((64, 64), dtype=np.uint8)
        solid[16:48, 16:48] = 255
        with tempfile.TemporaryDirectory() as root:
            pattern = write_frames(root, "frames", [frame])
            g_path = os.path.join(root, "g.png")
            s_path = os.path.join(root, "s.png")
            Image.fromarray(garbage).save(g_path)
            Image.fromarray(solid).save(s_path)
            base = {"image_pattern": pattern, "bg_g": 220,
                    "garbage_pattern": g_path, "solid_pattern": s_path}
            garbage_wins = do_delta_keyer(dict(
                base, solid_priority="garbage_wins",
                out_dir=os.path.join(root, "gw")))
            alpha = np.asarray(Image.open(garbage_wins["alpha"][0]))
            self.assertEqual(int(alpha[32, 32]), 0)
            self.assertTrue(any("重叠" in w for w in
                                garbage_wins.get("warnings", [])))
            replaced = do_delta_keyer(dict(
                base, solid_replace_enable=True, solid_replace_r=10,
                solid_replace_g=20, solid_replace_b=30,
                out_dir=os.path.join(root, "sr")))
            fg = np.asarray(Image.open(replaced["fg"][0]))
            self.assertTrue(np.array_equal(fg[32, 32, :3], [10, 20, 30]))

    def test_crop_overflow_rejected(self):
        frame = np.zeros((32, 32, 3), dtype=np.uint8)
        frame[:] = (0, 220, 0)
        with tempfile.TemporaryDirectory() as root:
            pattern = write_frames(root, "frames", [frame])
            with self.assertRaises(BridgeError) as caught:
                do_clean_plate({
                    "image_pattern": pattern, "bg_g": 220,
                    "crop_left": 20, "crop_right": 20,
                    "out_dir": os.path.join(root, "out")})
            self.assertIn("裁没了", caught.exception.message)


class TestUiContracts(unittest.TestCase):
    def test_magenta_port_color_in_geometry(self):
        # 2026-12-20：品红归 reference 角色，颜色唯一来源
        # node_types.h portRoleColor，geometry 只取色。
        types = read("ui_runtime/cpp/ui/nodes/node_types.h")
        self.assertIn('QStringLiteral("reference")', types)
        self.assertIn("0xd6, 0x33, 0x84", types)
        geometry = read("ui_runtime/cpp/ui/nodes/node_geometry.cpp")
        self.assertIn("portRoleColor(port.role)", geometry)

    def test_delete_key_and_drag_guard_and_reset_and_warnings(self):
        workspace = read("ui_runtime/cpp/ui/nodes/node_workspace.cpp")
        self.assertIn("hasSelectedConnection", workspace)
        self.assertIn("Qt::Key_Delete", workspace)
        canvas_input = read(
            "ui_runtime/cpp/ui/nodes/node_canvas_input.cpp")
        self.assertIn("拖线误接防护", canvas_input)
        paint = read("ui_runtime/cpp/ui/nodes/node_canvas_paint.cpp")
        self.assertIn("拖线时吸附口立刻出名", paint)
        panel = read("ui_runtime/cpp/ui/nodes/node_param_panel.cpp")
        self.assertIn("重置范围（Reset Ranges）", panel)
        runner = read("ui_runtime/cpp/ui/nodes/node_runner.cpp")
        self.assertIn('QStringLiteral("warnings")', runner)
        tools = read("ui_runtime/cpp/ui/nodes/node_workspace_tools.cpp")
        self.assertIn("中位数取样", tools)
        self.assertIn("range_sampled", tools)
        graph = read("ui_runtime/cpp/ui/nodes/graph_model.cpp")
        self.assertIn("第二轮判据换差分尺", graph)
        types = read("ui_runtime/cpp/ui/nodes/node_types.h")
        for key in ('"pre_matte_blur"', '"range_sampled"',
                    '"replace_r"', '"solid_priority"',
                    '"final_alpha"', '"hard_color"'):
            self.assertIn(key, types)


if __name__ == "__main__":
    unittest.main()


class HoldPreviewSourceContractTest(unittest.TestCase):
    def test_hold_source_wired(self):
        # M3 GUI 实测：单帧预览窗口只有当前帧，Hold 定格帧在
        # 窗口外时 runner 传 hold_source、桥按源取帧。
        runner = (SRC / "ui_runtime/cpp/ui/nodes/node_runner.cpp"
                  ).read_text(encoding="utf-8")
        self.assertIn("hold_source", runner)
        bridge = (SRC / "bridge/matte_nodes.py").read_text(
            encoding="utf-8")
        self.assertIn("frame_override", bridge)
