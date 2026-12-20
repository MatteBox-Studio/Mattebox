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
            self.assertLess(int(np.abs(repaired[15, 15].astype(int)
                                      - np.array([0, 255, 0])).max()), 10)

            garbage_path = os.path.join(root, "garbage.png")
            Image.fromarray(np.full((32, 32), 255, dtype=np.uint8)).save(garbage_path)
            excluded = do_clean_plate({
                "image_pattern": os.path.join(frames_dir, "frame_%04d.png"),
                "garbage_pattern": garbage_path,
                "sample_colors": [[0, 255, 0]],
                "threshold": 30,
                "erode": 0,
                "grow_edges": 1,
                "fill": True,
                "out_dir": os.path.join(root, "excluded"),
            })
            untouched = np.asarray(Image.open(excluded["files"][0]))
            self.assertTrue(np.array_equal(untouched[15, 15], [220, 20, 20]))

    def test_new_node_types_are_accepted_by_project_validation(self):
        for node_type in ("polygon", "ellipse", "rectangle", "cleanplate"):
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
