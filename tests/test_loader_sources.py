"""导入节点原片直读和下游路由回归。"""
import sys
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch

import numpy as np
from PIL import Image

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'bridge'))
from common import BridgeError
from loader_nodes import do_loader_node
from source_sequence import inspect_sequence
from source_video import open_source, Reader, run_with_sources
from task_control import try_start_task, finish_task


class TestLoaderSources(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.folder = Path(temp.name) / '素材'
        self.folder.mkdir()
        self.first = self.frame(1001, 60)
        self.last = self.frame(1003, 180)

    def frame(self, number, value):
        path = self.folder / ('镜头_%04d.png' % number)
        Image.new('RGBA', (12, 8), (value, 0, 0, 128)).save(path)
        return str(path)

    def load(self, **options):
        params = dict(path=str(self.folder), direct_source=True, out_dir=str(self.folder.parent / 'out'))
        params.update(options)
        return do_loader_node(params)['outputs']

    def reader(self, outputs, port='image'):
        reader = Reader(outputs[port]['source'])
        self.addCleanup(reader.close)
        return reader

    def test_gaps_single_and_global(self):
        with self.assertRaisesRegex(BridgeError, '1002'):
            self.load()
        self.assertEqual(inspect_sequence({'path': self.last})['missing'], 1)
        out = self.load(global_in=100, global_out=104, fps=23.976, missing_frames='hold_previous')
        self.assertEqual((out['origin'], out['frame_count'], out['fps']), (100, 5, 23.976))
        reader = self.reader(out)
        self.assertEqual([reader.image(i).getpixel((0, 0))[0] for i in range(5)], [60, 60, 180, 180, 180])
        with self.assertRaises(BridgeError):
            reader.image(-1)
        black = self.reader(self.load(path=self.last, missing_frames='output_black', reverse=True))
        self.assertEqual(black.image(1).getpixel((0, 0)), (0, 0, 0, 0))
        self.assertEqual(black.image(0).getpixel((0, 0))[0], 180)
        single = self.load(path=self.last, single_image=True, global_in=100)
        self.assertEqual(single['frame_count'], 1)
        self.assertEqual(self.reader(single).image(0).getpixel((0, 0))[0], 180)
        rgb = self.folder / 'rgb_0001.jpg'
        Image.new('RGB', (12, 8), (7, 8, 9)).save(rgb)
        rgb_out = self.load(path=str(rgb), single_image=True)
        decoded = self.reader(rgb_out).image(0).getpixel((0, 0))[:3]
        self.assertLessEqual(max(abs(a - b) for a, b in zip(decoded, (7, 8, 9))), 3)

    def test_wait_then_read_or_cancel(self):
        task = try_start_task(23, 'loaderNode')
        self.addCleanup(finish_task, task)
        with patch('source_sequence.emit_progress', side_effect=lambda *a, **kw: task['stop_event'].set()):
            with self.assertRaises(BridgeError) as error:
                self.load(missing_frames='wait')
        self.assertEqual(error.exception.code, 'TASK_STOPPED')
        task['stop_event'].clear()
        with patch('source_sequence.emit_progress', side_effect=lambda *a, **kw: self.frame(1002, 125)):
            out = self.load(missing_frames='wait')
        self.assertEqual(self.reader(out).image(1).getpixel((0, 0))[0], 125)

    def test_alpha_effect_and_export(self):
        matte = open_source(dict(path=self.first, single_image=True))['outputs']['alpha']['source']
        out = self.load(global_in=100, missing_frames='output_black', proxy='half',
                        sources={'effect_mask': matte}, post_multiply=True)
        reader = self.reader(out)
        self.assertEqual(reader.image(0, proxy=True).size, (6, 4))
        self.assertEqual(reader.image(0).getpixel((0, 0)), (15, 0, 0, 64))
        self.assertEqual(self.reader(out, 'alpha').image(2).getpixel((0, 0)), 64)
        from export_validation import do_export
        files = run_with_sources('export', do_export, dict(
            sources={'fg': out['image']['source'], 'alpha': out['alpha']['source']},
            input_origin=100, input_count=3, in_frame=2, out_frame=2,
            format='png_sequence', prefix='shot', out_dir=str(self.folder.parent / 'out')))['files']
        self.assertEqual(len(files), 2)
        with Image.open(files[1]) as alpha:
            self.assertEqual(alpha.getpixel((0, 0)), 64)

    def test_high_depth(self):
        import cv2
        for ext, depth, dtype, values in [('.png', 16, np.uint16, [58231, 127, 13, 12345]),
                                           ('.exr', 32, np.float32, [1.25, -0.5, 0.22, 0.87])]:
            path = self.folder / ('测试' + ext)
            bgra = np.array([[values]], dtype=dtype)[..., [2, 1, 0, 3]]
            cv2.imencode(ext, bgra)[1].tofile(path)
            data = self.reader(self.load(path=str(path), depth=depth)).pixels(0)
            self.assertEqual(data.dtype, dtype)
            np.testing.assert_allclose(data[0, 0], values)

    def test_export_cannot_clear_loader_originals(self):
        from export_validation import do_export
        path = self.folder / 'clip_fg_0000.png'
        path.write_bytes(Path(self.first).read_bytes())
        out = self.load(path=str(path), single_image=True)
        with self.assertRaises(BridgeError) as error:
            run_with_sources('export', do_export, dict(out_dir=str(self.folder), prefix='clip',
                sources={'fg': out['image']['source'], 'alpha': out['alpha']['source']}))
        self.assertEqual(error.exception.code, 'EXPORT_OVERLAP')
        self.assertEqual(path.read_bytes(), Path(self.first).read_bytes())


class TestExrColorSpace(unittest.TestCase):
    """EXR 输入色彩：sRGB 原样、linear 转 sRGB、auto 无标记默认 sRGB。"""

    def setUp(self):
        import os
        os.environ.setdefault('OPENCV_IO_ENABLE_OPENEXR', '1')
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.folder = Path(temp.name)
        import cv2
        # BGRA 顺序写 EXR：R=0.5 G=0.25 B=0.0 A=1.0
        bgra = np.array([[[0.0, 0.25, 0.5, 1.0]]], dtype=np.float32)
        for number in (0, 1):
            path = self.folder / ('shot_%04d.exr' % number)
            ok, buf = cv2.imencode('.exr', bgra)
            self.assertTrue(ok)
            buf.tofile(str(path))

    def load(self, **options):
        params = dict(path=str(self.folder / 'shot_0000.exr'),
                      direct_source=True,
                      out_dir=str(self.folder / 'out'))
        params.update(options)
        return do_loader_node(params)

    def pixel(self, result):
        reader = Reader(result['outputs']['image']['source'])
        self.addCleanup(reader.close)
        return reader.image(0).getpixel((0, 0))

    def test_srgb_unchanged_and_auto_default(self):
        for options in ({}, {'input_color_space': 'srgb'},
                        {'input_color_space': 'auto'}):
            result = self.load(**options)
            self.assertEqual(result['outputs']['frame_count'], 2)
            self.assertEqual(result['resolved_color_space'], 'srgb')
            self.assertFalse(result['color_space_marked'])
            # 0.5*255=128（half 精度允许 ±1），不重复转曲线
            self.assertLessEqual(abs(self.pixel(result)[0] - 128), 1)

    def test_linear_converted_to_srgb(self):
        result = self.load(input_color_space='linear')
        self.assertEqual(result['resolved_color_space'], 'linear')
        # linear 0.5 -> sRGB 约 0.735 -> 188
        self.assertLessEqual(abs(self.pixel(result)[0] - 188), 2)

    def test_header_color_mark_detection(self):
        from exr_io import detect_color_space
        self.assertEqual(
            detect_color_space({'attrs': {'oiio:ColorSpace': 'lin_rec709'}}),
            ('linear', True))
        self.assertEqual(
            detect_color_space({'attrs': {'colorInteropID': 'srgb_rec709_display'}}),
            ('srgb', True))
        self.assertEqual(detect_color_space({'attrs': {}}), ('srgb', False))

    def test_apply_loader_exr_sequence(self):
        from loader_nodes import apply_loader
        files = [str(self.folder / ('shot_%04d.exr' % n)) for n in (0, 1)]
        result = apply_loader(
            {'input_color_space': 'linear'}, files,
            str(self.folder / 'applied'))
        self.assertEqual(result['frame_count'], 2)
        with Image.open(result['first_frame']) as image:
            self.assertLessEqual(abs(image.getpixel((0, 0))[0] - 188), 2)
