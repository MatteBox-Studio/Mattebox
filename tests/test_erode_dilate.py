# -*- coding: utf-8 -*-
"""边缘收缩/扩张节点测试：等值线位移正确性 + 分路序列 + 报错。"""
import os
import sys
import tempfile
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(os.path.dirname(HERE), "bridge"))

import numpy as np  # noqa: E402
from PIL import Image  # noqa: E402

import erode_dilate_math as math  # noqa: E402
from common import BridgeError  # noqa: E402
from erode_dilate_node import do_erode_dilate  # noqa: E402


def ramp(width=480, center=240, band=8):
    x = np.arange(width, dtype=np.float64)
    return np.clip((x - center) / band + 0.5, 0, 1)[None, :].repeat(9, 0)


def contour(alpha, level=0.5):
    row = alpha[alpha.shape[0] // 2]
    index = int(np.argmax(row >= level))
    return index - 1 + (level - row[index - 1]) / (row[index]
                                                   - row[index - 1])


def hair(width=1920, peak=0.6):
    x = np.arange(width, dtype=np.float64)
    return (peak * np.exp(-((x - width / 2) / 3) ** 2))[None, :].repeat(9, 0)


class TestContourShift(unittest.TestCase):
    def test_both_shifts_all_levels_preserving_band(self):
        alpha = ramp()
        result = math.process_alpha(alpha, (0, 0), (0, 0), (-2, -2),
                                    "circle")
        self.assertAlmostEqual(contour(result, 0.5),
                               contour(alpha, 0.5) + 2, delta=0.35)
        self.assertAlmostEqual(contour(result, 0.99),
                               contour(alpha, 0.99) + 2, delta=0.35)
        self.assertAlmostEqual(contour(result, 0.011),
                               contour(alpha, 0.011) + 2, delta=0.35)

    def test_both_subpixel_half(self):
        alpha = ramp()
        result = math.process_alpha(alpha, (0, 0), (0, 0), (-0.5, -0.5),
                                    "circle")
        self.assertAlmostEqual(contour(result, 0.5),
                               contour(alpha, 0.5) + 0.5, delta=0.2)

    def test_both_equals_standard_morphology_integer(self):
        rng = np.random.default_rng(7)
        channel = rng.random((31, 41))
        result = math.morph_channel(channel, 2, 2, "box")
        padded = np.pad(channel, 2, mode="edge")
        expected = np.max(np.stack(
            [padded[dy:dy + 31, dx:dx + 41]
             for dy in range(5) for dx in range(5)]), axis=0)
        np.testing.assert_allclose(result, expected, atol=1e-9)

    def test_solid_expand_capped_at_soft_edge(self):
        alpha = ramp()
        result = math.process_alpha(alpha, (20, 20), (0, 0), (0, 0),
                                    "circle")
        # 透明区不被侵占，半透明带压成硬边贴着虚边。
        self.assertAlmostEqual(contour(result, 0.011),
                               contour(alpha, 0.011), delta=0.35)
        self.assertAlmostEqual(contour(result, 0.99),
                               contour(alpha, 0.011), delta=1.0)

    def test_soft_shrink_floor_is_solid_edge(self):
        alpha = ramp()
        result = math.process_alpha(alpha, (0, 0), (-20, -20), (0, 0),
                                    "circle")
        self.assertAlmostEqual(contour(result, 0.99),
                               contour(alpha, 0.99), delta=0.35)
        self.assertAlmostEqual(contour(result, 0.011),
                               contour(alpha, 0.99), delta=1.0)
        self.assertEqual(result[4, 300], 1.0)

    def test_solid_shrink_can_erase_core(self):
        alpha = ramp()
        alpha[:, 260:] = 1.0
        result = math.process_alpha(alpha, (-30, -30), (0, 0), (0, 0),
                                    "circle")
        self.assertLess(result[4, 270], 0.99)

    def test_plan_b_hair_peak(self):
        alpha = hair()
        shrunk = math.alpha_amount_step(alpha, -2, -2, "circle", "solid")
        grown = math.alpha_amount_step(alpha, 2, 2, "circle", "solid")
        regrown = math.alpha_amount_step(alpha, 12, 12, "circle", "solid")
        self.assertLess(shrunk.max(), 0.6)
        self.assertGreater(grown.max(), 0.6)
        self.assertGreater(regrown.max(), 0.95)

    def test_sequential_stacking_order(self):
        alpha = ramp()
        both_ways = math.process_alpha(alpha, (6, 6), (-6, -6), (0, 0),
                                       "circle")
        # 实边先长满到虚边，再虚边收到实边：结果接近硬边，
        # 与反序（先收虚边再长实边）不同，证明顺序叠加。
        reversed_order = math.alpha_amount_step(
            math.alpha_amount_step(alpha, -6, -6, "circle", "soft"),
            6, 6, "circle", "solid")
        self.assertGreater(np.abs(both_ways - reversed_order).max(), 0.05)

    def test_filter_shapes(self):
        alpha = np.zeros((41, 41))
        alpha[15:26, 15:26] = 1.0
        box = math.morph_channel(alpha, 4, 4, "box")
        circle = math.morph_channel(alpha, 4, 4, "circle")
        # Box 拐角方（对角也长满），Circle 拐角圆（对角不到）。
        self.assertEqual(box[11, 11], 1.0)
        self.assertLess(circle[11, 11], 1.0)
        for shape in ("linear", "gaussian"):
            soft = math.process_alpha(ramp(), (0, 0), (0, 0), (2, 2),
                                      shape)
            self.assertAlmostEqual(contour(soft, 0.5), 238, delta=0.6)

    def test_lock_xy_anisotropic(self):
        alpha = np.zeros((61, 61))
        alpha[25:36, 25:36] = 1.0
        result = math.alpha_amount_step(alpha, 6, 2, "circle", "soft")
        self.assertGreater(result[30, 40], 0.01)   # X 方向长得多
        self.assertLess(result[42, 30], 0.01)      # Y 方向长得少


class TestStrengthMap(unittest.TestCase):
    """强度图管三个 Amount：逐像素缩放各位移量，不是结果混合。"""

    def test_white_equals_no_strength(self):
        alpha = ramp()
        plain = math.process_alpha(alpha, (4, 4), (-3, -3), (-2, -2),
                                   "circle")
        white = math.process_alpha(alpha, (4, 4), (-3, -3), (-2, -2),
                                   "circle",
                                   strength=np.ones_like(alpha))
        np.testing.assert_allclose(white, plain, atol=1e-12)

    def test_black_all_three_noop(self):
        alpha = ramp()
        black = np.zeros_like(alpha)
        result = math.process_alpha(alpha, (6, 6), (-4, -4), (-4, -4),
                                    "circle", strength=black)
        np.testing.assert_allclose(result, alpha, atol=1e-12)

    def test_half_gray_three_amounts_equals_halved_sliders(self):
        alpha = ramp()
        half = math.process_alpha(alpha, (6, 6), (-4, -4), (-2, -2),
                                  "circle",
                                  strength=np.full_like(alpha, 0.5))
        expected = math.process_alpha(alpha, (3, 3), (-2, -2), (-1, -1),
                                      "circle")
        np.testing.assert_allclose(half, expected, atol=1e-12)

    def test_partition_solid_and_soft(self):
        alpha = np.zeros((80, 400))
        alpha[10:70, 100:300] = 1.0
        strength = np.zeros_like(alpha)
        strength[40:, :] = 1.0
        # 实边收缩 4：上半黑不动，下半白左实边内收。
        solid = math.process_alpha(alpha, (-4, -4), (0, 0), (0, 0),
                                   "circle", strength=strength)
        self.assertGreater(solid[25, 101], 0.9)
        # 实边收缩把半透明带往里撑开：该点已不是实心。
        self.assertLess(solid[55, 101], 0.5)
        # 虚边扩张 4：上半黑不外摊，下半白虚边外扩。
        soft = math.process_alpha(alpha, (0, 0), (4, 4), (0, 0),
                                  "circle", strength=strength)
        self.assertLess(soft[25, 97], 0.1)
        self.assertGreater(soft[55, 97], 0.01)

    def test_half_gray_equals_half_amount(self):
        alpha = ramp()
        half = math.morph_channel_strength(alpha, -4, -4, "circle",
                                           np.full_like(alpha, 0.5))
        expected = math.morph_channel(alpha, -2, -2, "circle")
        np.testing.assert_allclose(half, expected, atol=1e-12)
        self.assertAlmostEqual(contour(half, 0.5),
                               contour(alpha, 0.5) + 2, delta=0.35)

    def test_partition_black_white(self):
        alpha = np.zeros((80, 400))
        alpha[10:70, 100:300] = 1.0
        strength = np.zeros_like(alpha)
        strength[40:, :] = 1.0
        result = math.morph_channel_strength(alpha, -4, -4, "circle",
                                             strength)
        # 上半黑：左边缘不动；下半白：左边缘收缩 4px。
        self.assertGreater(result[25, 101], 0.9)
        self.assertLess(result[55, 101], 0.1)
        self.assertGreater(result[55, 105], 0.9)

    def test_gradient_smooth_single_edge(self):
        alpha = ramp()
        strength = np.tile(np.linspace(0, 1, alpha.shape[1]),
                           (alpha.shape[0], 1))
        result = math.morph_channel_strength(alpha, -6, -6, "circle",
                                             strength)
        row = result[4]
        # 单调不减 = 只有一条边，没有结果混合的双边/重影。
        self.assertTrue((np.diff(row) >= -1e-6).all())
        self.assertAlmostEqual(contour(result, 0.5),
                               contour(alpha, 0.5) + 3, delta=1.0)

    def test_linear_shape_black_region_identity(self):
        alpha = ramp()
        strength = np.zeros_like(alpha)
        strength[:, 300:] = 1.0
        result = math.morph_channel_strength(alpha, 3, 3, "linear",
                                             strength)
        np.testing.assert_allclose(result[:, :200], alpha[:, :200],
                                   atol=1e-12)


def make_sequence(directory, prefix, count=2, size=(64, 48), value=128):
    os.makedirs(directory, exist_ok=True)
    for index in range(count):
        arr = np.full((size[1], size[0], 4), value, dtype=np.uint8)
        arr[..., 3] = 255
        Image.fromarray(arr).save(
            os.path.join(directory, "%s_%04d.png" % (prefix, index)))
    return os.path.join(directory, prefix + "_%04d.png")


class TestNodeSequences(unittest.TestCase):
    def run_node(self, tmp, **params):
        params.setdefault("out_dir", os.path.join(tmp, "out"))
        params.setdefault("node_id", "n1")
        return do_erode_dilate(params)

    def test_only_alpha_outputs_only_alpha(self):
        with tempfile.TemporaryDirectory() as tmp:
            pattern = make_sequence(os.path.join(tmp, "a"), "alpha")
            result = self.run_node(tmp, alpha_pattern=pattern,
                                   amount_both=-0.01)
            self.assertIn("alpha", result["outputs"])
            self.assertNotIn("fg", result["outputs"])
            self.assertFalse(os.path.exists(
                os.path.join(tmp, "out", "fg_0000.png")))

    def test_only_fg_and_fg_ignores_solid_soft(self):
        with tempfile.TemporaryDirectory() as tmp:
            pattern = make_sequence(os.path.join(tmp, "f"), "fg")
            result = self.run_node(
                tmp, fg_pattern=pattern, channel_r=True,
                amount_solid=0.01, amount_soft=0.01, amount_both=0.0)
            self.assertIn("fg", result["outputs"])
            self.assertNotIn("alpha", result["outputs"])
            out = np.asarray(Image.open(
                os.path.join(tmp, "out", "fg_0000.png")))
            self.assertTrue((out[..., 0] == 128).all())

    def test_neither_input_errors_in_chinese(self):
        with tempfile.TemporaryDirectory() as tmp:
            with self.assertRaises(BridgeError) as caught:
                self.run_node(tmp)
            self.assertIn("都没接", str(caught.exception))

    def test_frame_count_mismatch_errors(self):
        with tempfile.TemporaryDirectory() as tmp:
            fg = make_sequence(os.path.join(tmp, "f"), "fg", count=2)
            alpha = make_sequence(os.path.join(tmp, "a"), "alpha", count=3)
            with self.assertRaises(BridgeError):
                self.run_node(tmp, fg_pattern=fg, alpha_pattern=alpha)

    def test_blend_and_effect_mask(self):
        with tempfile.TemporaryDirectory() as tmp:
            alpha = make_sequence(os.path.join(tmp, "a"), "alpha",
                                  value=255)
            mask = make_sequence(os.path.join(tmp, "m"), "mask", value=0)
            self.run_node(tmp, alpha_pattern=alpha,
                          effect_mask_pattern=mask, amount_both=-0.01)
            out = np.asarray(Image.open(
                os.path.join(tmp, "out", "alpha_0000.png")))
            self.assertTrue((out[..., 0] == 255).all())

    def write_gray_sequence(self, directory, prefix, gray, count=2):
        os.makedirs(directory, exist_ok=True)
        arr = np.repeat(gray[..., None], 4, axis=2).astype(np.uint8)
        arr[..., 3] = 255
        for index in range(count):
            Image.fromarray(arr).save(
                os.path.join(directory, "%s_%04d.png" % (prefix, index)))
        return os.path.join(directory, prefix + "_%04d.png")

    def test_strength_fg_sync_and_black_noop(self):
        with tempfile.TemporaryDirectory() as tmp:
            fg_gray = np.zeros((48, 64), dtype=np.uint8)
            fg_gray[:, 32:] = 255
            fg = self.write_gray_sequence(os.path.join(tmp, "f"), "fg",
                                          fg_gray)
            black = make_sequence(os.path.join(tmp, "s"), "str", value=0)
            self.run_node(tmp, fg_pattern=fg, strength_pattern=black,
                          channel_r=True, amount_both=-4 / 64)
            out = np.asarray(Image.open(
                os.path.join(tmp, "out", "fg_0000.png")))
            self.assertEqual(out[24, 33, 0], 255)  # 黑强度：fg 不动
            white = make_sequence(os.path.join(tmp, "s2"), "str",
                                  value=255)
            self.run_node(tmp, fg_pattern=fg, strength_pattern=white,
                          channel_r=True, amount_both=-4 / 64)
            out = np.asarray(Image.open(
                os.path.join(tmp, "out", "fg_0000.png")))
            self.assertEqual(out[24, 33, 0], 0)    # 白强度：边缘收缩
            self.assertEqual(out[24, 40, 0], 255)

    def test_strength_size_and_count_mismatch_errors(self):
        with tempfile.TemporaryDirectory() as tmp:
            alpha = make_sequence(os.path.join(tmp, "a"), "alpha")
            small = make_sequence(os.path.join(tmp, "s"), "str",
                                  size=(32, 48))
            with self.assertRaises(BridgeError):
                self.run_node(tmp, alpha_pattern=alpha,
                              strength_pattern=small, amount_both=-0.01)
            many = make_sequence(os.path.join(tmp, "s2"), "str", count=3)
            with self.assertRaises(BridgeError):
                self.run_node(tmp, alpha_pattern=alpha,
                              strength_pattern=many, amount_both=-0.01)

    def test_invalid_amount_errors(self):
        with tempfile.TemporaryDirectory() as tmp:
            alpha = make_sequence(os.path.join(tmp, "a"), "alpha")
            with self.assertRaises(BridgeError):
                self.run_node(tmp, alpha_pattern=alpha, amount_both=2.0)

    def test_timeline_window_slices_routes_by_origin(self):
        # 本地规矩（2026-12-16 起）：序列节点吃时间线入/出点，
        # 各路按自己的 origin 切同一段全局范围，输出从 0 编号。
        with tempfile.TemporaryDirectory() as tmp:
            alpha = make_sequence(os.path.join(tmp, "a"), "alpha", count=5)
            result = self.run_node(
                tmp, alpha_pattern=alpha, amount_both=-0.01,
                timeline_in=12, timeline_out=13,
                input_origins={"alpha": 10})
            self.assertEqual(result["frame_count"], 2)
            self.assertTrue(os.path.exists(
                os.path.join(tmp, "out", "alpha_0001.png")))
            self.assertFalse(os.path.exists(
                os.path.join(tmp, "out", "alpha_0002.png")))

    def test_strength_via_source_routing(self):
        # GUI 实测抓到的接线故障：桥的视频源路由白名单漏了
        # strength 口，接强度图跑节点直接报「不支持视频」。
        from source_video import open_source, run_with_sources
        with tempfile.TemporaryDirectory() as tmp:
            alpha_dir = os.path.join(tmp, "a")
            strength_dir = os.path.join(tmp, "s")
            make_sequence(alpha_dir, "alpha")
            make_sequence(strength_dir, "str")
            sources = {
                "alpha": open_source(
                    {"path": alpha_dir})["outputs"]["alpha"]["source"],
                "strength": open_source(
                    {"path": strength_dir})["outputs"]["image"]["source"],
            }
            result = run_with_sources(
                "erodeDilate", do_erode_dilate,
                {"sources": sources, "input_count": 2,
                 "amount_both": -0.01,
                 "out_dir": os.path.join(tmp, "out"), "node_id": "n1"})
            self.assertIn("alpha", result["outputs"])



class TestValidateContract(unittest.TestCase):
    def test_connected_main_route_upstream_not_done_not_swallowed(self):
        # 2026-12-22 Hashimoto 实测：fg/alpha 线连着、上游精修
        # 还没跑，界面误报「两个口都没接」。根因是可选口校验
        # 把连着未跑的上游当没连吞掉。契约：erodeDilate 的
        # fg/alpha 主路连了就不能吞，必须报上游没跑。
        runner = os.path.join(
            os.path.dirname(HERE), "ui_runtime", "cpp", "ui",
            "nodes", "node_runner.cpp")
        with open(runner, encoding="utf-8") as fh:
            src = fh.read()
        self.assertIn("mainRoute", src)
        self.assertIn('QStringLiteral("erodeDilate")', src)
        self.assertIn("port.optional && !mainRoute", src)

if __name__ == "__main__":
    unittest.main()
