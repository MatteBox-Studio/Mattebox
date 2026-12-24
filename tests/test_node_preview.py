# -*- coding: utf-8 -*-
"""单帧预览（nodePreview）桥侧测试：合成小图，不碰模型权重。

约定（CC 2026-12-19）：看单帧时任何节点不用手动跑、调参实时
看单帧；C++ 递归算上游，每步发一个 nodePreview 查询，
params={method: 原桥方法, params: 内层 params}。内层已按单帧
约定构建（单帧 pattern，或全序列 pattern +
timeline_in=timeline_out=全局帧 + input_origins 各路 origin，
out_dir=独立预览缓存目录，不带 sources）。全序列/导出才跑长任务。
"""
import os
import sys
import tempfile
import unittest
from unittest.mock import patch

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(os.path.dirname(HERE), "bridge"))

import numpy as np  # noqa: E402
from PIL import Image  # noqa: E402

import mattebox_bridge  # noqa: E402
from common import BridgeError  # noqa: E402
from source_video import open_source  # noqa: E402
from task_control import LONG_METHODS  # noqa: E402


def preview(method, inner):
    return mattebox_bridge.do_node_preview(
        {"method": method, "params": inner})


def write_frame(directory, name, image):
    os.makedirs(directory, exist_ok=True)
    path = os.path.join(directory, name)
    image.save(path)
    return path


class TestNodePreviewRegistration(unittest.TestCase):
    def test_registered_readonly_not_long(self):
        # 查询通道：不占长任务位，长任务跑着时靠 do_node_preview
        # 自己回 TASK_ALREADY_RUNNING，而不是排队等长任务。
        self.assertIn("nodePreview", mattebox_bridge.METHODS)
        self.assertIn("nodePreview", mattebox_bridge.READONLY_METHODS)
        self.assertNotIn("nodePreview", LONG_METHODS)
        self.assertEqual(mattebox_bridge.NODE_PREVIEW_METHODS, frozenset({
            "colorCorrector", "ocioColorSpace", "gamut", "colorSpace",
            "merge", "polygonMask", "ellipseMask", "rectangleMask",
            "cleanPlate", "deltaKeyer", "erodeDilate", "corridorKeyMatte",
            "matanyone2Matte", "vitmatteRefine", "modelNode",
            "loaderFrame", "copycatInference",
        }))


class TestNodePreviewFrames(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.tmp = temp.name

    def out_dir(self, name):
        return os.path.join(self.tmp, name)

    def test_color_corrector_single_frame(self):
        src = os.path.join(self.tmp, "in")
        write_frame(src, "frame_0000.png",
                    Image.new("RGBA", (16, 12), (100, 50, 25, 255)))
        inner = {
            "input_pattern": os.path.join(src, "frame_%04d.png"),
            "start_frame": 0, "end_frame": 0,
            "timeline_in": 7, "timeline_out": 7,
            "input_origins": {"image": 7},
            "out_dir": self.out_dir("color-out"),
            "node_id": "color-1",
            # 长任务原片路由键必须被剥掉，不能误触整段解码语义；
            # 剥的是副本，调用方原 dict 不许被改。
            "sources": {"image": {"path": "不存在的原片.mp4"}},
            "input_origin": 999, "input_count": 51,
        }
        result = preview("colorCorrector", inner)
        self.assertIn("sources", inner)
        self.assertEqual(result["outputs"]["node_id"], "color-1")
        self.assertEqual(result["outputs"]["frame_count"], 1)
        files = result["outputs"]["image"]["files"]
        self.assertEqual(len(files), 1)
        self.assertTrue(os.path.isfile(files[0]))
        self.assertGreaterEqual(result["preview_ms"], 0)

    def test_erode_dilate_alpha_single_frame_shrinks(self):
        src = os.path.join(self.tmp, "alpha-in")
        arr = np.zeros((48, 64), dtype=np.uint8)
        arr[12:36, 16:48] = 255
        write_frame(src, "alpha_0000.png", Image.fromarray(arr))
        result = preview("erodeDilate", {
            "alpha_pattern": os.path.join(src, "alpha_%04d.png"),
            "amount_both": -4 / 64,
            "start_frame": 0, "end_frame": 0,
            "timeline_in": 3, "timeline_out": 3,
            "input_origins": {"alpha": 3},
            "out_dir": self.out_dir("erode-out"),
            "node_id": "erode-1",
        })
        self.assertEqual(result["outputs"]["frame_count"], 1)
        files = result["outputs"]["alpha"]["files"]
        self.assertEqual(len(files), 1)
        with Image.open(files[0]) as out:
            pixels = np.asarray(out)
        # 收缩 4px：原左边缘内侧 1px 处已透明，中心仍实心。
        self.assertEqual(int(pixels[24, 17, 0]), 0)
        self.assertEqual(int(pixels[24, 32, 0]), 255)

    def test_merge_single_frame(self):
        bg = os.path.join(self.tmp, "bg")
        fg = os.path.join(self.tmp, "fg")
        write_frame(bg, "background_0000.png",
                    Image.new("RGBA", (16, 12), (0, 0, 255, 255)))
        write_frame(fg, "foreground_0000.png",
                    Image.new("RGBA", (16, 12), (255, 0, 0, 128)))
        result = preview("merge", {
            "background_pattern": os.path.join(bg, "background_%04d.png"),
            "foreground_pattern": os.path.join(fg, "foreground_%04d.png"),
            "start_frame": 0, "end_frame": 0,
            "timeline_in": 5, "timeline_out": 5,
            "input_origins": {"background": 5, "foreground": 5},
            "out_dir": self.out_dir("merge-out"),
            "node_id": "merge-1",
        })
        self.assertEqual(result["outputs"]["frame_count"], 1)
        files = result["outputs"]["image"]["files"]
        self.assertEqual(len(files), 1)
        with Image.open(files[0]) as out:
            red, _green, blue = out.convert("RGB").getpixel((0, 0))
        # 半透明红 over 蓝：红蓝各约一半。
        self.assertGreater(red, 100)
        self.assertGreater(blue, 100)

    def test_polygon_mask_single_frame(self):
        result = preview("polygonMask", {
            "width_px": 40, "height_px": 32, "frame_count": 1,
            "points": [[4, 4], [36, 4], [20, 28]],
            "out_dir": self.out_dir("polygon-out"),
            "node_id": "polygon-1",
        })
        self.assertEqual(result["outputs"]["frame_count"], 1)
        files = result["outputs"]["mask"]["files"]
        self.assertEqual(len(files), 1)
        self.assertTrue(os.path.isfile(files[0]))
        with Image.open(files[0]) as out:
            self.assertEqual(int(np.asarray(out)[10, 20]), 255)

    def test_loader_frame_writes_image_and_alpha(self):
        # 构造方式同 tests/test_loader_sources.py：图片序列 source。
        folder = os.path.join(self.tmp, "素材")
        for index, value in enumerate((60, 120, 180)):
            write_frame(folder, "镜头_%04d.png" % (1001 + index),
                        Image.new("RGBA", (12, 8), (value, 0, 0, 128)))
        source = open_source({
            "path": folder, "global_in": 100, "proxy": "half",
            "node_id": "loader-1",
        })["outputs"]["image"]["source"]
        result = preview("loaderFrame", {
            "source": source, "frame": 1,
            "out_dir": self.out_dir("loader-out"),
            "node_id": "loader-1",
        })
        outputs = result["outputs"]
        self.assertEqual(outputs["node_id"], "loader-1")
        self.assertEqual(outputs["frame_count"], 1)
        # origin = source.origin + frame：下游按全局帧切单帧。
        self.assertEqual(outputs["origin"], 101)
        self.assertEqual(outputs["image"]["pattern"], "frame_%04d.png")
        self.assertEqual(outputs["alpha"]["pattern"], "alpha_%04d.png")
        for route in ("image", "alpha"):
            self.assertEqual(outputs[route]["frame_count"], 1)
            self.assertEqual(len(outputs[route]["files"]), 1)
            self.assertTrue(os.path.isfile(outputs[route]["files"][0]))
        with Image.open(outputs["image"]["files"][0]) as image:
            # proxy 半尺寸解码后放大回原尺寸；第 1 帧是 120 那张。
            self.assertEqual(image.size, (12, 8))
            pixel = image.convert("RGBA").getpixel((0, 0))
            # proxy 缩放插值有 ±1 量化误差，仍能区分 60/120/180 三帧。
            self.assertLessEqual(abs(pixel[0] - 120), 2)
            self.assertEqual(pixel[1:], (0, 0, 128))
        with Image.open(outputs["alpha"]["files"][0]) as alpha:
            self.assertEqual(alpha.size, (12, 8))
            self.assertEqual(int(np.asarray(alpha)[0, 0]), 128)
        self.assertGreaterEqual(result["preview_ms"], 0)


class TestNodePreviewGuards(unittest.TestCase):
    def test_disallowed_methods_error_in_chinese(self):
        # 导出/粗选跟踪/Roto/导入序列不走这里，各有专用预览；
        # loaderNode 是整段导入，单帧只认 loaderFrame。
        for method in ("export", "sam2Track", "rotoBrush",
                       "importVideo", "loaderNode"):
            with self.subTest(method=method):
                with self.assertRaises(BridgeError) as caught:
                    preview(method, {})
                self.assertEqual(caught.exception.code,
                                 "PREVIEW_UNSUPPORTED")
                self.assertIn("单帧预览不支持", caught.exception.message)
                self.assertIn("专用预览", caught.exception.message)

    def test_preview_busy_when_lock_held(self):
        self.assertTrue(
            mattebox_bridge._node_preview_lock.acquire(blocking=False))
        try:
            with self.assertRaises(BridgeError) as caught:
                preview("colorCorrector", {})
        finally:
            mattebox_bridge._node_preview_lock.release()
        self.assertEqual(caught.exception.code, "PREVIEW_BUSY")
        self.assertIn("上一帧预览还在算", caught.exception.message)

    def test_task_already_running(self):
        with patch.object(mattebox_bridge, "current_task",
                          return_value={"method": "export"}):
            with self.assertRaises(BridgeError) as caught:
                preview("colorCorrector", {})
        self.assertEqual(caught.exception.code, "TASK_ALREADY_RUNNING")
        self.assertIn("export", caught.exception.message)
        # 报错也要放锁，下一帧预览不能被误报 PREVIEW_BUSY。
        self.assertTrue(
            mattebox_bridge._node_preview_lock.acquire(blocking=False))
        mattebox_bridge._node_preview_lock.release()


if __name__ == "__main__":
    unittest.main()
