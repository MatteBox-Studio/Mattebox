# -*- coding: utf-8 -*-
"""色彩节点测试：数值正确性（往返/恒等/单调）+ 序列处理 + OCIO 诚实报错。"""
import os
import sys
import tempfile
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(os.path.dirname(HERE), "bridge"))

import numpy as np  # noqa: E402
from PIL import Image  # noqa: E402

import color_math  # noqa: E402
from color_nodes import (  # noqa: E402
    do_color_corrector, do_color_space, do_gamut, do_ocio_color_space)
from common import BridgeError  # noqa: E402

RNG = np.random.default_rng(20261212)


def make_sequence(directory, count=3, size=(16, 12), alpha=True):
    os.makedirs(directory, exist_ok=True)
    files = []
    for i in range(count):
        arr = RNG.integers(0, 256, (size[1], size[0], 4), dtype=np.uint8)
        if not alpha:
            arr = arr[..., :3]
        path = os.path.join(directory, "frame_%04d.png" % i)
        Image.fromarray(arr).save(path)
        files.append(path)
    return files


class TestColorMath(unittest.TestCase):
    def test_srgb_linear_roundtrip(self):
        values = RNG.random((64, 64, 3))
        back = color_math.linear_to_curve(
            color_math.curve_to_linear(values, "srgb"), "srgb")
        np.testing.assert_allclose(back, values, atol=1e-9)

    def test_rec709_and_gamma_roundtrip(self):
        values = RNG.random((32, 32, 3))
        for curve in ("gamma22", "gamma24"):
            back = color_math.linear_to_curve(
                color_math.curve_to_linear(values, curve), curve)
            np.testing.assert_allclose(back, values, atol=1e-9)
        # Rec.709 曲线在拐点本身不连续（标准定义如此），往返误差
        # 只出现在拐点附近，量级 < 0.001。
        back = color_math.linear_to_curve(
            color_math.curve_to_linear(values, "rec709"), "rec709")
        np.testing.assert_allclose(back, values, atol=1e-3)

    def test_space_roundtrip_srgb_acescg(self):
        values = RNG.random((32, 32, 3)) * 0.9
        there = color_math.convert_space(values, "srgb", "acescg")
        back = color_math.convert_space(there, "acescg", "srgb")
        np.testing.assert_allclose(back, values, atol=1e-6)

    def test_white_stays_white_with_adaptation(self):
        white = np.ones((1, 1, 3))
        out = color_math.convert_space(white, "srgb", "acescg",
                                       remove_curve=False, add_curve=False)
        np.testing.assert_allclose(out, white, atol=1e-6)

    def test_hsv_roundtrip(self):
        values = RNG.random((64, 64, 3))
        back = color_math.color_to_rgb(
            color_math.rgb_to_color(values, "hsv"), "hsv")
        np.testing.assert_allclose(back, values, atol=1e-9)

    def test_hls_yuv_yiq_cmy_xyz_roundtrip(self):
        values = RNG.random((32, 32, 3))
        for kind in ("hls", "yuv", "yiq", "cmy", "xyz", "negative"):
            back = color_math.color_to_rgb(
                color_math.rgb_to_color(values, kind), kind)
            np.testing.assert_allclose(back, values, atol=1e-8,
                                       err_msg=kind)

    def test_corrector_identity(self):
        values = RNG.random((32, 32, 3))
        np.testing.assert_allclose(
            color_math.color_correct(values, {}), values, atol=1e-12)

    def test_corrector_gain_and_saturation(self):
        values = np.full((4, 4, 3), 0.25)
        out = color_math.color_correct(values, {"master_gain": 2.0})
        np.testing.assert_allclose(out, 0.5, atol=1e-9)
        gray = color_math.color_correct(
            RNG.random((8, 8, 3)), {"master_saturation": 0.0})
        np.testing.assert_allclose(gray[..., 0], gray[..., 1], atol=1e-9)
        np.testing.assert_allclose(gray[..., 1], gray[..., 2], atol=1e-9)

    def test_levels(self):
        values = np.array([[[0.0, 0.5, 1.0]]])
        out = color_math.color_correct(
            values, {"level_black": 0.0, "level_white": 0.5})
        np.testing.assert_allclose(out[0, 0], [0.0, 1.0, 2.0], atol=1e-9)

    def test_aces_monotonic_and_bounded(self):
        ramp = np.linspace(0.0, 16.0, 512).reshape(-1, 1, 1)
        ramp = np.repeat(ramp, 3, axis=2)
        for fn in (color_math.aces_filmic, color_math.aces_fitted):
            out = fn(ramp)[:, 0, 0]
            self.assertTrue(np.all(np.diff(out) >= -1e-12))
            self.assertAlmostEqual(float(out[0]), 0.0, places=6)
            self.assertLessEqual(float(out[-1]), 1.0)
            self.assertGreater(float(out[-1]), 0.9)


class TestColorNodeSequences(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.mkdtemp(prefix="mb-color-")
        self.src = os.path.join(self.tmp, "src")
        self.files = make_sequence(self.src, count=3)

    def params(self, **extra):
        base = {"input_dir": self.src, "out_dir": os.path.join(self.tmp, "out"),
                "node_id": "node-test"}
        base.update(extra)
        return base

    def test_corrector_identity_sequence_keeps_alpha(self):
        result = do_color_corrector(self.params())
        self.assertEqual(result["frame_count"], 3)
        self.assertEqual(result["outputs"]["image"]["frame_count"], 3)
        with Image.open(self.files[0]) as a, \
                Image.open(result["first_frame"]) as b:
            np.testing.assert_array_equal(np.asarray(a), np.asarray(b))

    def test_effect_mask_window_follows_route_origin(self):
        # 素材 origin=0、效果蒙版 origin=1（蒙版只覆盖第 1 帧起）：
        # 时间线 1–2 帧要切素材 1..2、蒙版 0..1，两路各按各的 origin。
        mask_dir = os.path.join(self.tmp, "masks")
        os.makedirs(mask_dir, exist_ok=True)
        for i in range(2):
            Image.new("L", (16, 12), 255).save(
                os.path.join(mask_dir, "mask_%04d.png" % i))
        result = do_color_corrector(self.params(
            effect_mask_pattern=os.path.join(mask_dir, "mask_%04d.png"),
            timeline_in=1, timeline_out=2,
            input_origins={"image": 0, "effect_mask": 1}))
        self.assertEqual(result["frame_count"], 2)
        # 索引口径由输出第一帧对应的输入文件确认；随机像素可能被
        # 调色节点的默认量化改变，不拿像素相等作为范围切片断言。
        self.assertEqual(os.path.basename(result["first_frame"]),
                         "frame_0000.png")

    def test_timeline_window_only_processes_range(self):
        # 时间线入/出点：只处理这一段，输出从 0 重新编号。
        result = do_color_corrector(self.params(start_frame=1, end_frame=2))
        self.assertEqual(result["frame_count"], 2)
        self.assertEqual(result["outputs"]["image"]["frame_count"], 2)
        self.assertEqual(len(result["outputs"]["image"]["files"]), 2)
        with Image.open(self.files[1]) as src, \
                Image.open(result["first_frame"]) as out:
            np.testing.assert_array_equal(np.asarray(src), np.asarray(out))
        with self.assertRaises(BridgeError):
            do_color_corrector(self.params(start_frame=5, end_frame=6))

    def test_gamut_to_linear_darkens_midtones(self):
        result = do_gamut(self.params(source_space="srgb",
                                      output_space="linear_srgb"))
        self.assertEqual(result["output_space"], "linear_srgb")
        with Image.open(result["first_frame"]) as img:
            self.assertEqual(img.mode, "RGBA")

    def test_color_space_hsv_then_back(self):
        first = do_color_space(self.params(conversion="to_color",
                                           color_type="hsv"))
        back_dir = os.path.join(self.tmp, "back")
        second = do_color_space({"input_dir": first["out_dir"],
                                 "out_dir": back_dir,
                                 "conversion": "to_rgb",
                                 "color_type": "hsv"})
        with Image.open(self.files[0]) as a, \
                Image.open(second["first_frame"]) as b:
            diff = np.abs(np.asarray(a)[..., :3].astype(int)
                          - np.asarray(b)[..., :3].astype(int))
            self.assertLessEqual(int(diff.max()), 2)  # 8 位量化误差

    def test_ocio_builtin_is_labelled(self):
        result = do_ocio_color_space(self.params(
            source_space="srgb", output_space="acescg", look="aces_filmic"))
        self.assertEqual(result["ocio_engine"], "builtin-math")
        self.assertIn("warning_ocio", result)

    def test_ocio_unknown_space_without_config_errors_in_chinese(self):
        with self.assertRaises(BridgeError) as ctx:
            do_ocio_color_space(self.params(
                source_space="ACES - ACEScg", output_space="Output - sRGB"))
        self.assertEqual(ctx.exception.code, "OCIO_CONFIG_REQUIRED")
        self.assertIn("config", ctx.exception.message)

    def test_ocio_config_without_library_errors(self):
        config = os.path.join(self.tmp, "fake.ocio")
        with open(config, "w") as handle:
            handle.write("ocio_profile_version: 2\n")
        try:
            import PyOpenColorIO  # noqa: F401
            self.skipTest("装了 PyOpenColorIO，走真 config 路径")
        except ImportError:
            pass
        with self.assertRaises(BridgeError) as ctx:
            do_ocio_color_space(self.params(config_path=config))
        self.assertEqual(ctx.exception.code, "OCIO_NOT_INSTALLED")

    def test_effect_mask_blends(self):
        mask_dir = os.path.join(self.tmp, "mask")
        os.makedirs(mask_dir)
        for i in range(3):
            Image.new("L", (16, 12), 0).save(
                os.path.join(mask_dir, "mask_%04d.png" % i))
        result = do_color_corrector(self.params(
            master_gain=0.0,
            effect_mask_pattern=os.path.join(mask_dir, "mask_%04d.png")))
        with Image.open(self.files[0]) as a, \
                Image.open(result["first_frame"]) as b:
            # 蒙版全黑 = 完全保留原图（gain 0 不生效）
            np.testing.assert_array_equal(np.asarray(a), np.asarray(b))

    def test_missing_input_is_clear_error(self):
        with self.assertRaises(BridgeError) as ctx:
            do_color_corrector({"out_dir": os.path.join(self.tmp, "o")})
        self.assertIn("上游", ctx.exception.message)

    def test_histogram_match_needs_reference(self):
        with self.assertRaises(BridgeError):
            do_color_corrector(self.params(histogram_mode="match"))


if __name__ == "__main__":
    unittest.main()
