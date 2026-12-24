"""Synthetic green-screen simulations for the Delta Keyer node."""
import os
import sys
import tempfile
import unittest

import numpy as np
from PIL import Image

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
BRIDGE = os.path.join(ROOT, "bridge")
if BRIDGE not in sys.path:
    sys.path.insert(0, BRIDGE)

from common import BridgeError  # noqa: E402
from delta_keyer import do_delta_keyer  # noqa: E402
from project_io import validate_project  # noqa: E402


def write_frames(root, name, frames):
    frames_dir = os.path.join(root, name)
    os.makedirs(frames_dir)
    for index, frame in enumerate(frames):
        Image.fromarray(frame).save(
            os.path.join(frames_dir, "frame_%04d.png" % index))
    return os.path.join(frames_dir, "frame_%04d.png")


def green_subject_frame(size=64):
    """绿幕 + 肤色主体块 + 半透明边缘列 + 带绿溢的边缘块。"""
    frame = np.zeros((size, size, 3), dtype=np.uint8)
    frame[:] = (0, 220, 0)
    frame[20:44, 20:44] = (200, 120, 90)
    frame[20:44, 44] = (100, 170, 45)
    frame[48:60, 48:60] = (80, 200, 80)
    return frame


def load_alpha(result):
    return np.asarray(Image.open(result["alpha"][0]), dtype=np.int32)


def load_fg(result):
    return np.asarray(Image.open(result["fg"][0]), dtype=np.int32)


class DeltaKeyerSimulationTests(unittest.TestCase):
    def test_basic_key_alpha_and_outputs(self):
        with tempfile.TemporaryDirectory() as root:
            pattern = write_frames(root, "frames",
                                   [green_subject_frame()] * 2)
            result = do_delta_keyer({
                "image_pattern": pattern, "bg_r": 0, "bg_g": 220,
                "bg_b": 0, "node_id": "dk1",
                "out_dir": os.path.join(root, "out"),
            })
            self.assertEqual(result["frame_count"], 2)
            self.assertEqual((result["width"], result["height"]), (64, 64))
            self.assertEqual(result["outputs"]["fg"]["frame_count"], 2)
            self.assertEqual(result["outputs"]["alpha"]["frame_count"], 2)
            alpha = load_alpha(result)
            self.assertLessEqual(int(alpha[2, 2]), 2)       # 背景≈0
            self.assertGreaterEqual(int(alpha[32, 32]), 253)  # 主体≈1
            self.assertTrue(40 < int(alpha[32, 44]) < 220)   # 半透明边缘
            fg = load_fg(result)
            self.assertEqual(fg.shape[2], 4)  # fg 是 RGBA
            self.assertEqual(int(fg[32, 32, 3]), int(alpha[32, 32]))

    def test_clean_plate_cleans_uneven_screen(self):
        with tempfile.TemporaryDirectory() as root:
            # 渐变绿幕（左暗右亮）：无板时暗侧 alpha 残留，
            # 接上同渐变的清洁板后背景 alpha 应清零。
            gradient = np.zeros((64, 64, 3), dtype=np.uint8)
            for x in range(64):
                gradient[:, x] = (0, 120 + 2 * x, 0)
            frame = gradient.copy()
            frame[20:44, 20:44] = (200, 120, 90)
            pattern = write_frames(root, "frames", [frame])
            plate_pattern = write_frames(root, "plate", [gradient])
            base = {"image_pattern": pattern, "bg_r": 0, "bg_g": 180,
                    "bg_b": 0}
            no_plate = do_delta_keyer(dict(
                base, out_dir=os.path.join(root, "no_plate")))
            with_plate = do_delta_keyer(dict(
                base, clean_plate_pattern=plate_pattern,
                out_dir=os.path.join(root, "with_plate")))
            background = np.ones((64, 64), dtype=bool)
            background[18:46, 18:46] = False
            self.assertGreater(
                float(load_alpha(no_plate)[background].mean()), 10.0)
            self.assertLess(
                float(load_alpha(with_plate)[background].mean()), 2.0)
            self.assertGreaterEqual(
                int(load_alpha(with_plate)[32, 32]), 253)

    def test_gain_and_balance_change_alpha(self):
        with tempfile.TemporaryDirectory() as root:
            frame = green_subject_frame()
            frame[4:16, 4:16] = (200, 180, 0)  # 另两通道差很大的像素
            pattern = write_frames(root, "frames", [frame])
            base = {"image_pattern": pattern, "bg_g": 220}
            low_gain = do_delta_keyer(dict(
                base, gain=0.5, out_dir=os.path.join(root, "gain05")))
            full_gain = do_delta_keyer(dict(
                base, gain=1.0, out_dir=os.path.join(root, "gain10")))
            # gain 小：背景 alpha 残留约一半；gain=1 背景清零。
            self.assertGreater(int(load_alpha(low_gain)[2, 60]), 100)
            self.assertLessEqual(int(load_alpha(full_gain)[2, 60]), 2)
            # balance 0 取另两通道 min、1 取 max：该像素 alpha 随之变大。
            bal0 = do_delta_keyer(dict(
                base, balance=0.0, out_dir=os.path.join(root, "bal0")))
            bal1 = do_delta_keyer(dict(
                base, balance=1.0, out_dir=os.path.join(root, "bal1")))
            self.assertGreater(int(load_alpha(bal1)[10, 10]),
                               int(load_alpha(bal0)[10, 10]) + 50)

    def test_garbage_solid_and_effect_masks(self):
        with tempfile.TemporaryDirectory() as root:
            pattern = write_frames(root, "frames", [green_subject_frame()])
            garbage = np.zeros((64, 64), dtype=np.uint8)
            garbage[24:40, 24:40] = 255   # 盖住主体中心
            solid = np.zeros((64, 64), dtype=np.uint8)
            solid[0:12, 0:12] = 255       # 盖住背景角
            solid[28:36, 28:36] = 255     # 与 garbage 重叠区
            garbage_path = os.path.join(root, "garbage.png")
            solid_path = os.path.join(root, "solid.png")
            Image.fromarray(garbage).save(garbage_path)
            Image.fromarray(solid).save(solid_path)
            result = do_delta_keyer({
                "image_pattern": pattern, "bg_g": 220,
                "garbage_pattern": garbage_path,
                "solid_pattern": solid_path,
                "out_dir": os.path.join(root, "out"),
            })
            alpha = load_alpha(result)
            self.assertEqual(int(alpha[26, 26]), 0)    # garbage 强制透明
            self.assertEqual(int(alpha[4, 4]), 255)    # solid 强制不透明
            self.assertEqual(int(alpha[32, 32]), 255)  # solid 后于 garbage

            # effect 黑半边保留原 alpha（=1）和原图，白半边正常抠。
            effect = np.zeros((64, 64), dtype=np.uint8)
            effect[:, 32:] = 255
            effect_path = os.path.join(root, "effect.png")
            Image.fromarray(effect).save(effect_path)
            gated = do_delta_keyer({
                "image_pattern": pattern, "bg_g": 220,
                "effect_mask_pattern": effect_path,
                "out_dir": os.path.join(root, "gated"),
            })
            alpha = load_alpha(gated)
            fg = load_fg(gated)
            self.assertEqual(int(alpha[2, 2]), 255)
            self.assertEqual(int(alpha[2, 60]), 0)
            self.assertTrue(np.array_equal(fg[2, 2, :3], [0, 220, 0]))

    def test_spill_reduction_and_balance(self):
        with tempfile.TemporaryDirectory() as root:
            pattern = write_frames(root, "frames", [green_subject_frame()])
            base = {"image_pattern": pattern, "bg_g": 220}
            raw = do_delta_keyer(dict(
                base, spill_amount=0.0, out_dir=os.path.join(root, "raw")))
            despilled = do_delta_keyer(dict(
                base, spill_amount=1.0,
                out_dir=os.path.join(root, "despill")))
            # 带绿溢块 (80,200,80) 边缘像素：去溢后绿通道明显
            # 下降；块内部远离边缘不动（第二轮 M5 只限边缘带）。
            self.assertEqual(int(load_fg(raw)[49, 54, 1]), 200)
            self.assertLess(int(load_fg(despilled)[49, 54, 1]), 150)
            self.assertEqual(int(load_fg(despilled)[54, 54, 1]), 200)
            # spill_balance 决定削掉的量补给 R 还是 B。
            to_red = do_delta_keyer(dict(
                base, spill_amount=1.0, spill_balance=0.0,
                out_dir=os.path.join(root, "to_red")))
            to_blue = do_delta_keyer(dict(
                base, spill_amount=1.0, spill_balance=1.0,
                out_dir=os.path.join(root, "to_blue")))
            self.assertGreater(int(load_fg(to_red)[49, 54, 0]),
                               int(load_fg(to_blue)[49, 54, 0]) + 30)
            self.assertGreater(int(load_fg(to_blue)[49, 54, 2]),
                               int(load_fg(to_red)[49, 54, 2]) + 30)

    def test_replace_modes_manual_semantics(self):
        # 第二轮 M5：Replace 是 Matte 改判后补色（手册四模式），
        # 不是第一轮的半透明垫幕布色。clean_foreground 把
        # 半透明边缘 alpha 改大，新露出像素按模式补色。
        with tempfile.TemporaryDirectory() as root:
            pattern = write_frames(root, "frames", [green_subject_frame()])
            base = {"image_pattern": pattern, "bg_r": 0, "bg_g": 220,
                    "bg_b": 0, "clean_foreground": 1.0,
                    "spill_amount": 0.0}
            hard = do_delta_keyer(dict(
                base, replace_mode="hard_color", replace_r=10,
                replace_g=20, replace_b=30,
                out_dir=os.path.join(root, "hard")))
            # 半透明边缘列 alpha 被改大 → 全补替换色。
            self.assertTrue(np.array_equal(load_fg(hard)[32, 44, :3],
                                           [10, 20, 30]))
            # 实心主体 alpha 没被改大 → 不动；透明背景不动，
            # 不再垫成整块幕布色。
            self.assertTrue(np.array_equal(load_fg(hard)[32, 32, :3],
                                           [200, 120, 90]))
            self.assertTrue(np.array_equal(load_fg(hard)[2, 2, :3],
                                           [0, 220, 0]))
            soft = do_delta_keyer(dict(
                base, replace_mode="soft_color", replace_r=10,
                replace_g=20, replace_b=30,
                out_dir=os.path.join(root, "soft")))
            edge = load_fg(soft)[32, 44, :3]
            self.assertTrue(10 < int(edge[0]) < 100)
            none = do_delta_keyer(dict(
                base, replace_mode="none",
                out_dir=os.path.join(root, "none")))
            self.assertTrue(np.array_equal(load_fg(none)[32, 44, :3],
                                           [100, 170, 45]))
            # 旧工程模式名迁移并警告语义已变。
            legacy = do_delta_keyer(dict(
                base, replace_mode="background_color",
                out_dir=os.path.join(root, "legacy")))
            self.assertTrue(any("Replace" in w
                                for w in legacy.get("warnings", [])))

    def test_view_modes_and_pre_matte(self):
        with tempfile.TemporaryDirectory() as root:
            frame = green_subject_frame()
            frame[4:16, 48:60] = (30, 210, 30)  # 接近幕布但 alpha 有残留
            pattern = write_frames(root, "frames", [frame])
            base = {"image_pattern": pattern, "bg_g": 220}
            final = do_delta_keyer(dict(
                base, out_dir=os.path.join(root, "final")))
            matte_view = do_delta_keyer(dict(
                base, view_mode="matte",
                out_dir=os.path.join(root, "matte_view")))
            # matte 视图 fg=最终 alpha 灰度，alpha 路与 final 一致。
            self.assertTrue(np.array_equal(load_alpha(matte_view),
                                           load_alpha(final)))
            self.assertEqual(int(load_fg(matte_view)[32, 32, 0]), 255)
            self.assertEqual(int(load_fg(matte_view)[2, 2, 0]), 0)
            pre_view = do_delta_keyer(dict(
                base, view_mode="pre_matte",
                out_dir=os.path.join(root, "pre_view")))
            self.assertEqual(int(load_fg(pre_view)[2, 2, 0]), 255)
            self.assertEqual(int(load_fg(pre_view)[32, 32, 0]), 0)
            # 预蒙版启用后，接近幕布的残留 alpha 被压掉。
            self.assertGreater(int(load_alpha(final)[10, 54]), 20)
            pre_on = do_delta_keyer(dict(
                base, pre_matte_enable=True,
                out_dir=os.path.join(root, "pre_on")))
            self.assertLess(int(load_alpha(pre_on)[10, 54]), 10)

    def test_matte_post_processing(self):
        with tempfile.TemporaryDirectory() as root:
            pattern = write_frames(root, "frames", [green_subject_frame()])
            base = {"image_pattern": pattern, "bg_g": 220}
            plain = do_delta_keyer(dict(
                base, out_dir=os.path.join(root, "plain")))
            # clean_background 清掉半透明边缘的低 alpha。
            cleaned = do_delta_keyer(dict(
                base, clean_background=0.8,
                out_dir=os.path.join(root, "cleaned")))
            self.assertLess(int(load_alpha(cleaned)[32, 44]),
                            int(load_alpha(plain)[32, 44]))
            # erode_dilate 负收缩、正扩张主体 alpha 区。
            shrunk = do_delta_keyer(dict(
                base, erode_dilate=-4, out_dir=os.path.join(root, "shrink")))
            grown = do_delta_keyer(dict(
                base, erode_dilate=4, out_dir=os.path.join(root, "grow")))
            plain_area = int((load_alpha(plain) > 128).sum())
            self.assertLess(int((load_alpha(shrunk) > 128).sum()),
                            plain_area)
            self.assertGreater(int((load_alpha(grown) > 128).sum()),
                               plain_area)
            # matte_blur 把硬边糊开：主体外一像素 alpha 抬起来。
            blurred = do_delta_keyer(dict(
                base, matte_blur=2.0, out_dir=os.path.join(root, "blur")))
            self.assertGreater(int(load_alpha(blurred)[32, 46]),
                               int(load_alpha(plain)[32, 46]))

    def test_gray_background_and_size_mismatch_errors(self):
        with tempfile.TemporaryDirectory() as root:
            pattern = write_frames(root, "frames", [green_subject_frame()])
            with self.assertRaises(BridgeError) as caught:
                do_delta_keyer({
                    "image_pattern": pattern, "bg_r": 128, "bg_g": 128,
                    "bg_b": 128, "out_dir": os.path.join(root, "gray"),
                })
            self.assertIn("太灰", caught.exception.message)
            small_plate = write_frames(
                root, "small_plate",
                [np.zeros((32, 32, 3), dtype=np.uint8)])
            with self.assertRaises(BridgeError) as caught:
                do_delta_keyer({
                    "image_pattern": pattern, "bg_g": 220,
                    "clean_plate_pattern": small_plate,
                    "out_dir": os.path.join(root, "mismatch"),
                })
            self.assertEqual(caught.exception.code,
                             "SEQUENCE_FRAME_MISMATCH")

    def test_project_validation_accepts_delta_keyer_ports(self):
        project = {
            "format": "mattebox-project",
            "version": 1,
            "graph": {
                "nodes": [{"id": "cp", "type": "cleanplate"},
                          {"id": "dk", "type": "deltaKeyer"}],
                "connections": [{
                    "from_node": "cp", "from_port": "image",
                    "to_node": "dk", "to_port": "clean_plate",
                }],
            },
        }
        self.assertIs(validate_project(project), project)


if __name__ == "__main__":
    unittest.main()
