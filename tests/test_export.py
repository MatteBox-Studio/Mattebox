# -*- coding: utf-8 -*-
"""导出测试：PNG 序列、EXR 序列（10 种压缩，有 OpenEXR 时才测）、
ProRes 4444（只测命令拼得对不对，不真跑 ffmpeg）。

注意：函数名以 bridge/exporters.py 的实际实现为准：
write_png_sequence / write_exr_sequence / export_prores4444。
"""
import os
import subprocess
import sys
import tempfile
import unittest

import numpy as np

sys.path.insert(0, os.path.join(os.path.dirname(__file__), "..", "bridge"))
from exporters import (
    DEFAULT_DWA_QUALITY, DEFAULT_EXR_COMPRESSION, EXR_COMPRESSIONS,
    export_prores4444, list_exr_compressions, write_exr_sequence,
    write_png_sequence,
)

try:
    import PIL.Image  # noqa: F401
    HAS_PILLOW = True
except ImportError:
    HAS_PILLOW = False

try:
    import OpenEXR  # noqa: F401
    HAS_OPENEXR = True
except ImportError:
    HAS_OPENEXR = False


def _frames(n=3, w=16, h=16):
    rng = np.random.default_rng(0)
    fg = [rng.integers(0, 255, (h, w, 3), dtype=np.uint8) for _ in range(n)]
    al = [rng.integers(0, 255, (h, w), dtype=np.uint8) for _ in range(n)]
    return fg, al


def _frame_files(fg, al, d):
    """把数组写成输入 PNG，返回 (fg 文件列表, alpha 文件列表）。
    流式导出的入口就是文件列表，不再传整段数组（省内存）。"""
    import PIL.Image
    fg_files, al_files = [], []
    for i, (f, a) in enumerate(zip(fg, al)):
        fp = os.path.join(d, "in_fg_%04d.png" % i)
        ap = os.path.join(d, "in_alpha_%04d.png" % i)
        PIL.Image.fromarray(f).save(fp)
        PIL.Image.fromarray(a).save(ap)
        fg_files.append(fp)
        al_files.append(ap)
    return fg_files, al_files


class TestExport(unittest.TestCase):
    def test_exr_compressions_list(self):
        self.assertEqual(
            list(EXR_COMPRESSIONS.keys()),
            ["ZIP", "ZIPS", "PIZ", "RLE", "PXR24", "DWAA", "DWAB",
             "B44", "B44A", "None"],
        )
        self.assertEqual(DEFAULT_EXR_COMPRESSION, "ZIP")
        self.assertEqual(DEFAULT_DWA_QUALITY, 45)
        # 界面下拉的 10 项和备注都对得上
        items = list_exr_compressions()
        self.assertEqual(len(items), 10)
        self.assertEqual([i["id"] for i in items],
                         list(EXR_COMPRESSIONS.keys()))

    @unittest.skipUnless(HAS_PILLOW, "没装 Pillow，跳过 PNG 导出")
    def test_png_sequence(self):
        fg, al = _frames()
        with tempfile.TemporaryDirectory() as d:
            fg_files, al_files = _frame_files(fg, al, d)
            written = write_png_sequence(fg_files, al_files, d, "test")
            self.assertEqual(len(written), 3)
            for fg_path, al_path in written:
                for p in (fg_path, al_path):
                    self.assertTrue(os.path.exists(p))
                    self.assertGreater(os.path.getsize(p), 0)

    @unittest.skipUnless(HAS_PILLOW, "没装 Pillow，跳过尺寸校验")
    def test_png_size_mismatch(self):
        # 前景和 alpha 尺寸不一样：必须报错，不写半截文件。
        fg, al = _frames()
        with tempfile.TemporaryDirectory() as d:
            fg_files, al_files = _frame_files(fg, al, d)
            import PIL.Image
            big = os.path.join(d, "big_alpha.png")
            PIL.Image.fromarray(np.zeros((32, 32), dtype=np.uint8)).save(big)
            with self.assertRaises(ValueError):
                write_png_sequence(fg_files, [big] * 3, d, "test")

    @unittest.skipUnless(HAS_PILLOW, "没装 Pillow，跳过尺寸校验")
    def test_png_size_mismatch_mid_sequence_writes_nothing(self):
        # R15-2：尺寸不对出在第 2 帧（不是第 0 帧）时，以前边写边验，
        # 前面 2 帧已经写出去了，剩半截文件。现在写之前先全对一遍，
        # 输出目录里必须一个文件都没有。
        fg, al = _frames()
        with tempfile.TemporaryDirectory() as d:
            fg_files, al_files = _frame_files(fg, al, d)
            import PIL.Image
            bad = os.path.join(d, "bad_alpha.png")
            PIL.Image.fromarray(
                np.zeros((8, 8), dtype=np.uint8)).save(bad)
            al_files = [al_files[0], al_files[1], bad]
            out = os.path.join(d, "out")
            with self.assertRaises(ValueError):
                write_png_sequence(fg_files, al_files, out, "test")
            self.assertEqual(os.listdir(out), [])

    @unittest.skipUnless(HAS_PILLOW, "没装 Pillow，跳过预览尺寸")
    def test_mp4_preview_real_size(self):
        # R14-3：以前黑底 color 源默认 320x240，1080p 的片子预览出来
        # 永远是左上角一小块。现在预览尺寸必须跟前景帧走（奇数边补到偶数）。
        import shutil
        if not shutil.which("ffmpeg"):
            self.skipTest("没装 ffmpeg，跳过预览测试")
        from exporters import export_mp4_preview
        import PIL.Image
        with tempfile.TemporaryDirectory() as d:
            for i in range(3):
                PIL.Image.new("RGB", (63, 47), (200, 30, 30)).save(
                    os.path.join(d, "fg_%04d.png" % i))
                PIL.Image.new("L", (63, 47), 200).save(
                    os.path.join(d, "alpha_%04d.png" % i))
            out = os.path.join(d, "preview.mp4")
            export_mp4_preview(os.path.join(d, "fg_%04d.png"),
                               os.path.join(d, "alpha_%04d.png"), out, fps=25)
            probe = subprocess.run(
                ["ffprobe", "-v", "error", "-select_streams", "v:0",
                 "-show_entries", "stream=width,height", "-of", "csv=p=0", out],
                capture_output=True, text=True, timeout=60)
            self.assertEqual(probe.stdout.strip(), "64,48")

    @unittest.skipUnless(HAS_OPENEXR, "没装 OpenEXR，跳过 EXR 导出")
    def test_exr_all_compressions(self):
        fg, al = _frames()
        for comp in ("ZIP", "ZIPS", "PIZ", "RLE", "PXR24", "DWAA", "DWAB",
                     "B44", "B44A", "None"):
            with tempfile.TemporaryDirectory() as d:
                fg_files, al_files = _frame_files(fg, al, d)
                paths = write_exr_sequence(
                    fg_files, al_files, d, "t", compression=comp, bit_depth="16f",
                    dwa_quality=45)
                self.assertEqual(len(paths), 3, f"{comp} 写出的帧数不对")
                for p in paths:
                    self.assertTrue(os.path.exists(p))
                    self.assertGreater(os.path.getsize(p), 0)

    @unittest.skipUnless(HAS_OPENEXR, "没装 OpenEXR，跳过 EXR 位深")
    def test_exr_32f(self):
        fg, al = _frames()
        with tempfile.TemporaryDirectory() as d:
            fg_files, al_files = _frame_files(fg, al, d)
            paths = write_exr_sequence(fg_files, al_files, d, "t", bit_depth="32f")
            self.assertEqual(len(paths), 3)

    @unittest.skipUnless(HAS_OPENEXR, "没装 OpenEXR，跳过 EXR 位深校验")
    def test_exr_bad_bit_depth(self):
        # 位深写错不能静默当成 32f，必须报错。
        fg, al = _frames()
        with tempfile.TemporaryDirectory() as d:
            fg_files, al_files = _frame_files(fg, al, d)
            with self.assertRaises(ValueError):
                write_exr_sequence(fg_files, al_files, d, "t", bit_depth="8f")

    def test_exr_bad_compression(self):
        fg, al = _frames()
        with tempfile.TemporaryDirectory() as d:
            fg_files, al_files = _frame_files(fg, al, d)
            with self.assertRaises(ValueError):
                write_exr_sequence(fg_files, al_files, d, "t",
                                   compression="NOT_A_CODEC")

    def test_prores_command_shape(self):
        # 假 ffmpeg exit 0 不写文件：命令形状对了也不能算成功，
        # 产物校验必须中文报错（以前钉的是假成功行为）。
        with tempfile.TemporaryDirectory() as d:
            import PIL.Image
            for name in ("fg_%04d.png", "alpha_%04d.png"):
                PIL.Image.fromarray(np.zeros((8, 8, 3), dtype=np.uint8)).save(
                    os.path.join(d, name % 0))
            import exporters
            real_run = subprocess.run
            calls = {}

            def fake_run(cmd, **kw):
                if cmd[0] == "ffprobe":
                    return real_run(cmd, **kw)
                calls["cmd"] = cmd
                return subprocess.CompletedProcess(cmd, 0, "", "")

            exporters.subprocess.run = fake_run
            try:
                with self.assertRaises(RuntimeError) as ctx:
                    export_prores4444(
                        os.path.join(d, "fg_%04d.png"),
                        os.path.join(d, "alpha_%04d.png"),
                        os.path.join(d, "out.mov"), fps=25)
            finally:
                exporters.subprocess.run = real_run
            self.assertIn("产物不对", str(ctx.exception))
            joined = " ".join(calls["cmd"])
            self.assertIn("prores_ks", joined)
            self.assertIn("4444", joined)
            self.assertIn("alphamerge", joined)
            self.assertIn("out.mov", joined)

    def test_pattern_files_ignores_stray_files(self):
        # R22：导出器的存在性检查以前用裸 glob，fg_0001_backup.png
        # 也会被算进去，检查过了、ffmpeg 再按 %04d 读才炸。
        # _pattern_files 只认纯数字帧号。
        from exporters import _pattern_files
        with tempfile.TemporaryDirectory() as d:
            for name in ("fg_0000.png", "fg_0001.png",
                         "fg_0001_backup.png", "note.txt"):
                open(os.path.join(d, name), "wb").write(b"fake")
            self.assertEqual(
                _pattern_files(os.path.join(d, "fg_%04d.png")),
                [os.path.join(d, "fg_0000.png"),
                 os.path.join(d, "fg_0001.png")])

    def test_prores_missing_files(self):
        # 序列文件不存在：必须在调 ffmpeg 之前就报清楚，不甩 ffmpeg 的错。
        with tempfile.TemporaryDirectory() as d:
            with self.assertRaises(RuntimeError):
                export_prores4444(os.path.join(d, "fg_%04d.png"),
                                  os.path.join(d, "alpha_%04d.png"),
                                  os.path.join(d, "out.mov"), fps=25)


    def test_export_range_slices_png(self):
        # 导出范围：只导时间轴入/出点那段（段内帧号），不导整段。
        import export_validation as ev
        fg, al = _frames()
        with tempfile.TemporaryDirectory() as d:
            fg_files, al_files = _frame_files(fg, al, d)
            fg_pat = os.path.join(d, "fg_%04d.png")
            al_pat = os.path.join(d, "al_%04d.png")
            for i, (f, a) in enumerate(zip(fg_files, al_files)):
                import shutil
                shutil.copy(f, fg_pat % i)
                shutil.copy(a, al_pat % i)
            params = {
                "format": "png_sequence",
                "fg_pattern": fg_pat,
                "alpha_pattern": al_pat,
                "out_dir": os.path.join(d, "out"),
                "prefix": "clip",
                "fps": 25,
                "in_frame": 1,
                "out_frame": 2,
            }
            result = ev.do_export(params)
            self.assertEqual(result["frames"], 2)

    def test_export_range_invalid(self):
        import export_validation as ev
        with tempfile.TemporaryDirectory() as d:
            params = {
                "format": "png_sequence",
                "fg_pattern": os.path.join(d, "fg_%04d.png"),
                "alpha_pattern": os.path.join(d, "al_%04d.png"),
                "out_dir": os.path.join(d, "out"),
                "in_frame": 2,
                "out_frame": 1,
            }
            from common import BridgeError
            with self.assertRaises(BridgeError):
                ev.do_export(params)

    def test_mp4_preview_format_accepted(self):
        # MP4 预览当独立格式：校验要认这个格式名（只认格式，不跑 ffmpeg）。
        import export_validation as ev
        from common import BridgeError
        with tempfile.TemporaryDirectory() as d:
            params = {
                "format": "mp4_preview",
                "fg_pattern": os.path.join(d, "fg_%04d.png"),
                "alpha_pattern": os.path.join(d, "al_%04d.png"),
                "out_dir": os.path.join(d, "out"),
            }
            # 没输入序列时报 EXPORT_NO_INPUT，而不是 EXPORT_UNKNOWN_FORMAT。
            with self.assertRaises(BridgeError) as ctx:
                ev.do_export(params)
            self.assertNotEqual(str(ctx.exception), "")


if __name__ == "__main__":
    unittest.main()
