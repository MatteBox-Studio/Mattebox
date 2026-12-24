"""Synthetic image simulations for the Fusion-style matte nodes."""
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

from matte_nodes import (  # noqa: E402
    do_clean_plate, do_ellipse_mask, do_polygon_mask, do_rectangle_mask,
)
from common import BridgeError  # noqa: E402
from project_io import validate_project  # noqa: E402


class MatteNodeSimulationTests(unittest.TestCase):
    def test_primitive_masks_write_expected_pixels_and_sequence(self):
        with tempfile.TemporaryDirectory() as root:
            common = {
                "width_px": 40,
                "height_px": 32,
                "frame_count": 2,
                "center_x": 0.5,
                "center_y": 0.5,
                "width": 0.5,
                "height": 0.5,
                "out_dir": os.path.join(root, "ellipse"),
            }
            result = do_ellipse_mask(common)
            self.assertEqual(result["outputs"]["frame_count"], 2)
            ellipse = np.asarray(Image.open(result["mask"][0]))
            self.assertEqual(int(ellipse[16, 20]), 255)
            self.assertEqual(int(ellipse[0, 0]), 0)

            rectangle = do_rectangle_mask(dict(
                common, out_dir=os.path.join(root, "rectangle"),
                corner_radius=0.0))
            rect = np.asarray(Image.open(rectangle["mask"][0]))
            self.assertEqual(int(rect[9, 10]), 255)
            self.assertEqual(int(rect[0, 0]), 0)

            polygon = do_polygon_mask(dict(
                common, out_dir=os.path.join(root, "polygon"),
                points=[[4, 4], [36, 4], [20, 28]]))
            poly = np.asarray(Image.open(polygon["mask"][0]))
            self.assertEqual(int(poly[10, 20]), 255)
            self.assertEqual(int(poly[30, 1]), 0)

    def test_polygon_fill_method_and_repeated_frames(self):
        with tempfile.TemporaryDirectory() as root:
            # 两圈同向重叠：交替规则挖空重叠区，非零绕数整块填满。
            ring = [[6, 6], [42, 6], [42, 42], [6, 42]] * 2
            base = {"width_px": 48, "height_px": 48, "frame_count": 3,
                    "points": ring}
            alternate = do_polygon_mask(dict(
                base, fill_method="alternate",
                out_dir=os.path.join(root, "alternate")))
            nonzero = do_polygon_mask(dict(
                base, fill_method="non_zero",
                out_dir=os.path.join(root, "nonzero")))
            a = np.asarray(Image.open(alternate["mask"][0]))
            b = np.asarray(Image.open(nonzero["mask"][0]))
            self.assertEqual(int(a[24, 24]), 0)
            self.assertEqual(int(b[24, 24]), 255)
            self.assertEqual(int(b[8, 8]), 255)
            self.assertEqual(int(b[2, 2]), 0)
            # 简单凸多边形两种规则结果一致。
            triangle = [[4, 4], [36, 4], [20, 28]]
            for method in ("alternate", "non_zero"):
                out = do_polygon_mask(dict(
                    base, points=triangle, fill_method=method,
                    out_dir=os.path.join(root, "tri_" + method)))
                mask = np.asarray(Image.open(out["mask"][0]))
                self.assertEqual(int(mask[10, 20]), 255)
                self.assertEqual(int(mask[30, 1]), 0)
            with self.assertRaises(BridgeError):
                do_polygon_mask(dict(
                    base, fill_method="bogus",
                    out_dir=os.path.join(root, "bogus")))
            # 形状不随帧变化：多帧输出帧数完整、逐帧一致。
            self.assertEqual(len(nonzero["mask"]), 3)
            for path in nonzero["mask"][1:]:
                self.assertTrue(np.array_equal(
                    b, np.asarray(Image.open(path))))

    def test_effect_mask_paint_modes_are_applied(self):
        with tempfile.TemporaryDirectory() as root:
            effect_path = os.path.join(root, "effect.png")
            effect = np.zeros((16, 16), dtype=np.uint8)
            effect[:, 8:] = 255
            Image.fromarray(effect).save(effect_path)
            params = {
                "width_px": 16,
                "height_px": 16,
                "frame_count": 1,
                "center_x": 0.5,
                "center_y": 0.5,
                "width": 0.5,
                "height": 0.5,
                "effect_mask_pattern": effect_path,
                "paint_mode": "multiply",
                "out_dir": os.path.join(root, "out"),
            }
            result = do_rectangle_mask(params)
            mask = np.asarray(Image.open(result["mask"][0]))
            self.assertEqual(int(mask[8, 6]), 0)
            self.assertEqual(int(mask[8, 10]), 255)

    def test_clean_plate_inpaints_subject_and_honors_masks(self):
        with tempfile.TemporaryDirectory() as root:
            frames_dir = os.path.join(root, "frames")
            os.makedirs(frames_dir)
            for index in range(2):
                frame = np.zeros((32, 32, 3), dtype=np.uint8)
                frame[:] = (0, 255, 0)
                frame[12:20, 12:20] = (220, 20, 20)
                Image.fromarray(frame).save(
                    os.path.join(frames_dir, "frame_%04d.png" % index))
            output_dir = os.path.join(root, "clean")
            result = do_clean_plate({
                "image_pattern": os.path.join(frames_dir, "frame_%04d.png"),
                "sample_colors": [[0, 255, 0]],
                "threshold": 30,
                "erode": 0,
                "grow_edges": 1,
                "fill": True,
                "out_dir": output_dir,
            })
            self.assertEqual(result["outputs"]["frame_count"], 2)
            repaired = np.asarray(Image.open(result["files"][0]))
            # 输出 RGBA：alpha=底板有效性（填满=255）。
            self.assertEqual(repaired.shape[2], 4)
            self.assertEqual(int(repaired[15, 15, 3]), 255)
            self.assertLess(int(np.abs(repaired[15, 15, :3].astype(int)
                                      - np.array([0, 255, 0])).max()), 10)

            # garbage 白=排除区：强制当主体填补，底板上不留主体。
            # （旧语义反了：以前白=不处理、主体原样留在底板上。）
            garbage = np.zeros((32, 32), dtype=np.uint8)
            garbage[10:22, 10:22] = 255
            garbage_path = os.path.join(root, "garbage.png")
            Image.fromarray(garbage).save(garbage_path)
            excluded = do_clean_plate({
                "image_pattern": os.path.join(frames_dir, "frame_%04d.png"),
                "garbage_pattern": garbage_path,
                "bg_r": 0, "bg_g": 255, "bg_b": 0,
                "erode": 0,
                "grow_edges": 1,
                "fill": True,
                "out_dir": os.path.join(root, "excluded"),
            })
            filled = np.asarray(Image.open(excluded["files"][0]))
            self.assertLess(int(np.abs(filled[15, 15, :3].astype(int)
                                       - np.array([0, 255, 0])).max()), 10)

    def _write_frames(self, root, name, frames):
        frames_dir = os.path.join(root, name)
        os.makedirs(frames_dir)
        for index, frame in enumerate(frames):
            Image.fromarray(frame).save(
                os.path.join(frames_dir, "frame_%04d.png" % index))
        return os.path.join(frames_dir, "frame_%04d.png")

    def _green_subject_frame(self, size=64, green=(0, 220, 0),
                             subject=(200, 120, 90)):
        frame = np.zeros((size, size, 3), dtype=np.uint8)
        frame[:] = green
        frame[20:44, 20:44] = subject
        frame[20:44, 44] = (100, 170, 45)  # 半透明边缘列
        return frame

    def test_clean_plate_new_params_fill_pre_matte_and_hold(self):
        with tempfile.TemporaryDirectory() as root:
            pattern = self._write_frames(
                root, "frames",
                [self._green_subject_frame(),
                 self._green_subject_frame(subject=(30, 30, 200))])
            base = {"image_pattern": pattern, "bg_r": 0, "bg_g": 220,
                    "bg_b": 0, "lock_picking": True}
            plate = do_clean_plate(dict(
                base, out_dir=os.path.join(root, "plate")))
            repaired = np.asarray(Image.open(plate["files"][0]))
            # 主体区被填成幕布绿，幕布区原样保留。
            self.assertLess(int(np.abs(repaired[32, 32, :3].astype(int)
                                       - np.array([0, 220, 0])).max()), 10)
            self.assertTrue(np.array_equal(repaired[2, 2, :3],
                                           [0, 220, 0]))
            self.assertEqual(plate["frame_count"], 2)
            self.assertEqual((plate["width"], plate["height"]), (64, 64))

            # pre_matte 视图：幕布白、主体黑，方便调阈值。
            view = do_clean_plate(dict(
                base, view_mode="pre_matte",
                out_dir=os.path.join(root, "pre_matte")))
            matte = np.asarray(Image.open(view["files"][0]))
            self.assertEqual(int(matte[2, 2, 0]), 255)
            self.assertEqual(int(matte[32, 32, 0]), 0)

            # hold_frame：全局帧号定格全段复用，两帧输出一致
            # （第二帧主体颜色不同也不进底板）；越界中文报错，
            # 不再静默钳制（第二轮 M3）。
            held = do_clean_plate(dict(
                base, time_mode="hold_frame", hold_frame=1,
                out_dir=os.path.join(root, "held")))
            self.assertTrue(np.array_equal(
                np.asarray(Image.open(held["files"][0])),
                np.asarray(Image.open(held["files"][1]))))
            with self.assertRaises(Exception) as caught:
                do_clean_plate(dict(
                    base, time_mode="hold_frame", hold_frame=99,
                    out_dir=os.path.join(root, "held_bad")))
            self.assertIn("不在素材范围", str(caught.exception))

            # 界面参数全集放 node_params 里也不报错（未知键只 warning）。
            nested = do_clean_plate({
                "image_pattern": pattern,
                "node_params": dict(base, threshold_low=0.55,
                                    threshold_high=0.85, range_width=0.25,
                                    crop_left=0, crop_bottom=0,
                                    crop_right=0, crop_top=0),
                "out_dir": os.path.join(root, "nested"),
            })
            self.assertEqual(nested["frame_count"], 2)

    def test_clean_plate_fill_switch_garbage_effect_and_crop(self):
        with tempfile.TemporaryDirectory() as root:
            # 左半暗绿、右半亮绿，主体在左半：Fill 开时孔洞按
            # 周围暗绿填，关时填背景色（亮绿），两者必须不同。
            frame = np.zeros((64, 64, 3), dtype=np.uint8)
            frame[:, :32] = (0, 140, 0)
            frame[:, 32:] = (0, 240, 0)
            frame[20:44, 8:24] = (200, 120, 90)
            pattern = self._write_frames(root, "frames", [frame])
            base = {"image_pattern": pattern, "bg_r": 0, "bg_g": 200,
                    "bg_b": 0, "erode": 0}
            filled = do_clean_plate(dict(
                base, fill=True, out_dir=os.path.join(root, "fill")))
            flat = do_clean_plate(dict(
                base, fill=False, out_dir=os.path.join(root, "flat")))
            filled_center = np.asarray(Image.open(filled["files"][0]))[32, 16]
            flat_center = np.asarray(Image.open(flat["files"][0]))[32, 16]
            self.assertLess(int(filled_center[1]), 170)
            # 第二轮 Grow/Fill 分工：Fill 关但 Grow 默认 32 够得
            # 到洞中心，仍按周围暗绿传播填（不再平填背景纯色）；
            # Grow 调小够不到时剩余洞透明（见 round2 测试）。
            self.assertLess(int(flat_center[1]), 170)
            self.assertEqual(int(flat_center[3]), 255)

            # garbage 白区强制当主体：本来是幕布绿的区域，
            # fill 关时被填成背景色，区外保持原绿。
            green = self._green_subject_frame()
            pattern = self._write_frames(root, "green", [green])
            garbage = np.zeros((64, 64), dtype=np.uint8)
            garbage[:, :16] = 255
            garbage_path = os.path.join(root, "garbage.png")
            Image.fromarray(garbage).save(garbage_path)
            excluded = do_clean_plate({
                "image_pattern": pattern, "garbage_pattern": garbage_path,
                "bg_r": 0, "bg_g": 200, "bg_b": 0, "erode": 0,
                "fill": False, "out_dir": os.path.join(root, "garbage"),
            })
            plate = np.asarray(Image.open(excluded["files"][0]))
            # garbage 区被 Grow 传播填成周围幕布绿（220），
            # 不再平填背景色 200。
            self.assertTrue(np.array_equal(plate[4, 4, :3], [0, 220, 0]))
            self.assertTrue(np.array_equal(plate[4, 60, :3], [0, 220, 0]))
            # garbage_invert 反转后排除区换到另一边。
            inverted = do_clean_plate({
                "image_pattern": pattern, "garbage_pattern": garbage_path,
                "garbage_invert": True,
                "bg_r": 0, "bg_g": 200, "bg_b": 0, "erode": 0,
                "fill": False, "out_dir": os.path.join(root, "garbage_inv"),
            })
            plate = np.asarray(Image.open(inverted["files"][0]))
            self.assertTrue(np.array_equal(plate[4, 4, :3], [0, 220, 0]))
            self.assertTrue(np.array_equal(plate[4, 60, :3], [0, 220, 0]))

            # effect 黑=保留原图（主体还在），白=用底板（主体没了）。
            effect = np.zeros((64, 64), dtype=np.uint8)
            effect[:, 32:] = 255
            effect_path = os.path.join(root, "effect.png")
            Image.fromarray(effect).save(effect_path)
            gated = do_clean_plate({
                "image_pattern": pattern,
                "effect_mask_pattern": effect_path,
                "bg_r": 0, "bg_g": 220, "bg_b": 0, "erode": 2,
                "out_dir": os.path.join(root, "effect"),
            })
            plate = np.asarray(Image.open(gated["files"][0]))
            self.assertTrue(np.array_equal(plate[32, 24, :3],
                                           [200, 120, 90]))
            # effect 黑区 alpha=0 明说底板无效，DK 不拿主体当标尺。
            self.assertEqual(int(plate[32, 24, 3]), 0)
            self.assertLess(int(np.abs(plate[32, 40, :3].astype(int)
                                       - np.array([0, 220, 0])).max()), 10)

            # 四边裁切：裁切区外底板=背景色，区内保留原幕布。
            cropped = do_clean_plate({
                "image_pattern": pattern,
                "bg_r": 0, "bg_g": 200, "bg_b": 0, "erode": 0,
                "crop_left": 10, "crop_top": 6,
                "out_dir": os.path.join(root, "crop"),
            })
            plate = np.asarray(Image.open(cropped["files"][0]))
            # 裁切区排除：RGB 填背景色方便看，alpha=0 无效。
            self.assertTrue(np.array_equal(plate[30, 4, :3], [0, 200, 0]))
            self.assertLessEqual(int(plate[30, 4, 3]), 2)  # 羽化后≈0
            self.assertLessEqual(int(plate[2, 30, 3]), 2)
            self.assertTrue(np.array_equal(plate[30, 60, :3], [0, 220, 0]))
            self.assertEqual(int(plate[30, 60, 3]), 255)

    def test_clean_plate_ranges_method_and_width(self):
        with tempfile.TemporaryDirectory() as root:
            # 幕布上有暗绿阴影块：第二轮 Color 改差分法后和
            # Ranges 一样认暗绿是幕布、原样保留（第一轮欧氏
            # 距离会把它当主体填掉，是审查 M1 的病）。
            frame = self._green_subject_frame()
            frame[4:16, 4:16] = (0, 60, 0)
            frame[4:16, 48:60] = (60, 180, 60)
            pattern = self._write_frames(root, "frames", [frame])
            base = {"image_pattern": pattern, "bg_r": 0, "bg_g": 220,
                    "bg_b": 0, "erode": 0}
            color = do_clean_plate(dict(
                base, method="color", out_dir=os.path.join(root, "color")))
            ranges = do_clean_plate(dict(
                base, method="ranges",
                out_dir=os.path.join(root, "ranges")))
            color_plate = np.asarray(Image.open(color["files"][0]))
            ranges_plate = np.asarray(Image.open(ranges["files"][0]))
            self.assertTrue(np.array_equal(color_plate[10, 10, :3],
                                           [0, 60, 0]))
            self.assertTrue(np.array_equal(ranges_plate[10, 10, :3],
                                           [0, 60, 0]))
            # range_width 真实生效：色度偏离的像素，宽范围认得更多。
            narrow = do_clean_plate(dict(
                base, method="ranges", range_width=0.05,
                view_mode="pre_matte",
                out_dir=os.path.join(root, "narrow")))
            wide = do_clean_plate(dict(
                base, method="ranges", range_width=1.0,
                view_mode="pre_matte", out_dir=os.path.join(root, "wide")))
            narrow_matte = np.asarray(Image.open(narrow["files"][0]))
            wide_matte = np.asarray(Image.open(wide["files"][0]))
            self.assertGreater(int(wide_matte[10, 54, 0]),
                               int(narrow_matte[10, 54, 0]))

    def test_new_node_types_are_accepted_by_project_validation(self):
        for node_type in ("polygon", "ellipse", "rectangle", "cleanplate",
                          "deltaKeyer"):
            with self.subTest(node_type=node_type):
                project = {
                    "format": "mattebox-project",
                    "version": 1,
                    "graph": {
                        "nodes": [{"id": "n1", "type": node_type}],
                        "connections": [],
                    },
                }
                self.assertIs(validate_project(project), project)


if __name__ == "__main__":
    unittest.main()
