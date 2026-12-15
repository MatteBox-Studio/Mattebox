# -*- coding: utf-8 -*-
"""桥协议测试：起一个真实的 mattebox_bridge.py 子进程，用 NDJSON 对话。

注意：这里的期望值以 bridge/mattebox_bridge.py 的实际实现为准，
不是凭印象猜的（比如错误码是 METHOD_UNKNOWN、FILE_NOT_FOUND、
EXPORT_FRAME_MISMATCH；默认参数键名是 erode/dilate，不是 erode_kernel）。
"""
import json
import os
import shutil
import subprocess
import sys
import tempfile
import unittest

BRIDGE = os.path.join(os.path.dirname(__file__), "..", "bridge", "mattebox_bridge.py")


class Bridge:
    """最小 NDJSON 客户端：发一行，读一行。"""

    def __init__(self, env=None, script=BRIDGE):
        self.proc = subprocess.Popen(
            [sys.executable, script],
            stdin=subprocess.PIPE, stdout=subprocess.PIPE,
            stderr=subprocess.PIPE, text=True, bufsize=1,
            env=env,
        )
        self._next = 1

    def call(self, method, params=None):
        req = {"id": self._next, "method": method, "params": params or {}}
        self._next += 1
        self.proc.stdin.write(json.dumps(req) + "\n")
        self.proc.stdin.flush()
        line = self.proc.stdout.readline()
        assert line, "桥没有回包（可能崩了）"
        resp = json.loads(line)
        assert resp.get("id") == req["id"], f"回包 id 对不上：{resp}"
        return resp

    def close(self):
        try:
            self.proc.stdin.close()
        except BrokenPipeError:
            pass
        self.proc.wait(timeout=10)


class TestBridge(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        sandbox = tempfile.TemporaryDirectory()
        cls.addClassCleanup(sandbox.cleanup)
        root = os.path.dirname(os.path.dirname(BRIDGE))
        for name in ('bridge', 'modules'):
            shutil.copytree(os.path.join(root, name), os.path.join(sandbox.name, name),
                            ignore=shutil.ignore_patterns('__pycache__', '.venv', 'venv'))
        cls.script = os.path.join(sandbox.name, 'bridge', 'mattebox_bridge.py')

    def setUp(self):
        self.b = Bridge(script=self.script)

    def tearDown(self):
        self.b.close()

    def test_ping(self):
        r = self.b.call("ping")
        self.assertTrue(r["ok"])
        self.assertTrue(r["result"]["ok"])
        self.assertIn("version", r["result"])

    def test_list_modules(self):
        r = self.b.call("listModules")
        self.assertTrue(r["ok"])
        mods = {m["module"]: m for m in r["result"]["modules"]}
        # 四个模块文件夹都在（只有 runner 文件，没有权重和依赖）
        for mid in ("sam2", "matanyone2", "corridorkey", "vitmatte", "rvm"):
            self.assertIn(mid, mods)
        # installed 指模块代码（runner.py）在不在，不是指权重；
        # runner 文件在，所以是 True。权重状态在 getModelStatus 里看。
        self.assertTrue(mods["sam2"]["installed"])
        self.assertEqual(mods["sam2"]["models"],
                         ["sam2.1_hiera_tiny", "sam2.1_hiera_small",
                          "sam2.1_hiera_base_plus", "sam2.1_hiera_large",
                          "efficienttam_s_512", "sam3", "sam3.1"])

    def test_get_model_status(self):
        r = self.b.call("getModelStatus")
        self.assertTrue(r["ok"])
        self.assertEqual(len(r["result"]["models"]), 19)
        by_id = {m["id"]: m for m in r["result"]["models"]}
        # 每个模型都有中文备注
        for m in r["result"]["models"]:
            self.assertTrue(m.get("remark"), f"{m['id']} 没有备注")
        # SAM2 tiny 的大小已更正：约 156MB，不是 40MB
        self.assertEqual(by_id["sam2.1_hiera_tiny"]["size_mb"], 156)
        self.assertEqual(by_id["sam2.1_hiera_base_plus"]["size_mb"], 324)
        # 没下载权重，状态必须是未安装
        self.assertFalse(by_id["matanyone2"]["installed"])
        self.assertTrue(by_id["sam3"]["gated"])

    def test_get_defaults(self):
        r = self.b.call("getDefaults")
        self.assertTrue(r["ok"])
        d = r["result"]["defaults"]
        self.assertEqual(d["matanyone2"]["warmup"], 10)
        self.assertEqual(d["matanyone2"]["erode"], 10)
        self.assertEqual(d["matanyone2"]["dilate"], 10)
        self.assertEqual(d["matanyone2"]["max_size"], 1080)
        self.assertEqual(d["vitmatte"]["threshold"], 0.5)
        self.assertEqual(d["vitmatte"]["core_erode"], 10)
        self.assertEqual(d["vitmatte"]["outer_dilate"], 10)
        self.assertEqual(d["export"]["exr_compression"], "ZIP")
        self.assertEqual(d["export"]["dwa_quality"], 45)
        self.assertEqual(d["export"]["exr_bit_depth"], "16f")
        # 4 个预设都在
        self.assertEqual(len(r["result"]["presets"]), 4)
        preset_ids = [p["id"] for p in r["result"]["presets"]]
        self.assertEqual(preset_ids,
                         ["1080p_fast", "1080p_quality", "4k_proxy", "archive"])

    def test_list_exr_compressions(self):
        r = self.b.call("listExrCompressions")
        self.assertTrue(r["ok"])
        ids = [c["id"] for c in r["result"]["compressions"]]
        for want in ("ZIP", "ZIPS", "PIZ", "RLE", "PXR24", "DWAA", "DWAB",
                     "B44", "B44A", "None"):
            self.assertIn(want, ids)
        self.assertEqual(r["result"]["default"], "ZIP")
        self.assertEqual(r["result"]["default_dwa_quality"], 45)

    def test_module_missing_is_clear_error(self):
        # 没装 sam2 依赖，sam2Track 必须报 MODULE_NOT_INSTALLED，
        # 中文人话，不假成功
        # R13-1：帧文件夹里要先放一帧假帧——空文件夹现在会先报
        # NO_FRAME_DIR（帧数校验在模块校验前面），这个用例测的是
        # 模块缺失，不是空文件夹。
        with tempfile.TemporaryDirectory() as d:
            import shutil
            from contextlib import closing
            isolated = shutil.copytree(os.path.dirname(BRIDGE), os.path.join(d, 'bridge'),
                                       ignore=shutil.ignore_patterns('__pycache__', '*.log'))
            with open(os.path.join(d, "frame_0000.png"), "wb") as frame:
                frame.write(b"fake")
            with closing(Bridge(script=os.path.join(isolated, 'mattebox_bridge.py'))) as bridge:
                r = bridge.call("sam2Track", {
                "video": "/tmp/does-not-exist.mp4",
                "frame_dir": d,
                "model": "sam2.1_hiera_base_plus",
                "points": [[100, 100]], "labels": [1],
            })
            self.assertFalse(r["ok"])
            self.assertEqual(r["error"]["code"], "MODULE_NOT_INSTALLED")
            self.assertTrue(r["error"]["message"])

    def test_sam2_track_no_frame_dir(self):
        # 没给帧文件夹：先报 NO_FRAME_DIR，别等进了 runner 才炸。
        r = self.b.call("sam2Track", {
            "video": "/tmp/does-not-exist.mp4",
            "model": "sam2.1_hiera_base_plus",
            "points": [[100, 100]], "labels": [1],
        })
        self.assertFalse(r["ok"])
        self.assertEqual(r["error"]["code"], "NO_FRAME_DIR")

    def test_sam2_track_frame_idx_out_of_range(self):
        # R13-1：打点帧超出解出的帧数，在桥里就拦下来，别让 SAM2
        # 在 runner 里炸英文 traceback。
        with tempfile.TemporaryDirectory() as d:
            open(os.path.join(d, "frame_0000.png"), "wb").write(b"fake")
            open(os.path.join(d, "frame_0001.png"), "wb").write(b"fake")
            r = self.b.call("sam2Track", {
                "video": "/tmp/does-not-exist.mp4",
                "frame_dir": d, "frame_idx": 5, "obj_id": 1,
                "model": "sam2.1_hiera_base_plus",
                "points": [[100, 100]], "labels": [1],
            })
            self.assertFalse(r["ok"])
            self.assertEqual(r["error"]["code"], "PARAM_INVALID")

    def test_sam2_track_stray_file_does_not_inflate_frame_count(self):
        # R22：帧文件夹里混进 frame_0005_backup.png，do_sam2_track
        # 和 _extract_frames_inner 以前用裸 glob "frame_*.png" 数帧，
        # 会把备份文件多算一帧：只有 2 帧真帧时 frame_idx=2 本该
        # 超范围，却被放过去。只认纯数字帧号之后，frame_idx=2
        # 必须还是 PARAM_INVALID。
        with tempfile.TemporaryDirectory() as d:
            for name in ("frame_0000.png", "frame_0001.png",
                         "frame_0005_backup.png"):
                open(os.path.join(d, name), "wb").write(b"fake")
            r = self.b.call("sam2Track", {
                "video": "/tmp/does-not-exist.mp4",
                "frame_dir": d, "frame_idx": 2, "obj_id": 1,
                "model": "sam2.1_hiera_base_plus",
                "points": [[100, 100]], "labels": [1],
            })
            self.assertFalse(r["ok"])
            self.assertEqual(r["error"]["code"], "PARAM_INVALID")

    def test_download_model_unknown_and_gated(self):
        # R22：拆分后 do_download_model 里 by_id 没导入，任何下载
        # 请求都报 NameError → INTERNAL_ERROR，模型管理里的下载
        # 按钮实际是坏的。门控模型在启动下载前就拦（MODEL_GATED），
        # 不认识的模型报 MODEL_UNKNOWN——这两个都不该是 INTERNAL_ERROR。
        r = self.b.call("downloadModel", {"model_id": "nope"})
        self.assertFalse(r["ok"])
        self.assertEqual(r["error"]["code"], "MODEL_UNKNOWN")
        r = self.b.call("downloadModel", {"model_id": "sam3"})
        self.assertFalse(r["ok"])
        self.assertEqual(r["error"]["code"], "MODEL_GATED")

    def test_import_audio_only(self):
        # R14-1：只有音频的文件，ffprobe 读到了但没有视频流，
        # 直接报 NO_VIDEO_STREAM，别绕去 cv2 兜底报含糊的错。
        import shutil
        if not shutil.which("ffmpeg"):
            self.skipTest("没装 ffmpeg，跳过音频测试")
        with tempfile.TemporaryDirectory() as d:
            audio = os.path.join(d, "audio.mp4")
            subprocess.run(
                ["ffmpeg", "-y", "-v", "error", "-f", "lavfi",
                 "-i", "sine=frequency=440:duration=1", audio],
                check=True, timeout=60)
            r = self.b.call("importVideo", {"path": audio})
            self.assertFalse(r["ok"])
            self.assertEqual(r["error"]["code"], "NO_VIDEO_STREAM")

    def test_matanyone2_missing_is_clear_error(self):
        r = self.b.call("matanyone2Matte", {
            "video": "/tmp/does-not-exist.mp4",
            "mask": "/tmp/does-not-exist.png",
            "model_id": "matanyone2",
        })
        self.assertFalse(r["ok"])
        self.assertIn(r["error"]["code"],
                      ("MODULE_NOT_INSTALLED", "MODEL_NOT_INSTALLED"))

    def test_vitmatte_missing_is_clear_error(self):
        r = self.b.call("vitmatteRefine", {
            "frame": "/tmp/does-not-exist.png",
            "mask": "/tmp/does-not-exist.png",
            "model_id": "vitmatte_base",
        })
        self.assertFalse(r["ok"])
        self.assertIn(r["error"]["code"],
                      ("MODULE_NOT_INSTALLED", "MODEL_NOT_INSTALLED"))

    def test_unknown_method(self):
        r = self.b.call("notARealMethod")
        self.assertFalse(r["ok"])
        self.assertEqual(r["error"]["code"], "METHOD_UNKNOWN")

    def test_import_video_missing_file(self):
        r = self.b.call("importVideo", {"path": "/tmp/does-not-exist.mp4"})
        self.assertFalse(r["ok"])
        self.assertEqual(r["error"]["code"], "FILE_NOT_FOUND")

    def test_export_frame_count_mismatch(self):
        with tempfile.TemporaryDirectory() as d:
            fg = os.path.join(d, "fg_%04d.png")
            al = os.path.join(d, "alpha_%04d.png")
            open(os.path.join(d, "fg_0001.png"), "wb").write(b"x")
            open(os.path.join(d, "alpha_0001.png"), "wb").write(b"x")
            open(os.path.join(d, "alpha_0002.png"), "wb").write(b"x")
            r = self.b.call("export", {
                "fg_pattern": fg, "alpha_pattern": al,
                "format": "png_sequence", "out_dir": os.path.join(d, "out"),
            })
            self.assertFalse(r["ok"])
            self.assertEqual(r["error"]["code"], "EXPORT_FRAME_MISMATCH")

    def test_export_no_input(self):
        r = self.b.call("export", {"format": "png_sequence"})
        self.assertFalse(r["ok"])
        self.assertEqual(r["error"]["code"], "EXPORT_NO_INPUT")

    def test_export_bad_params(self):
        # 导出参数校验：以前 fps/dwa 用裸 int()，写错就变成含糊的
        # INTERNAL_ERROR；前缀带 ..、out_dir 为空会写到奇怪的地方。
        import PIL.Image
        import numpy as np
        with tempfile.TemporaryDirectory() as d:
            fg = os.path.join(d, "fg_%04d.png")
            al = os.path.join(d, "alpha_%04d.png")
            arr = np.zeros((8, 8, 3), dtype=np.uint8)
            PIL.Image.fromarray(arr).save(os.path.join(d, "fg_0000.png"))
            PIL.Image.fromarray(arr[:, :, 0]).save(os.path.join(d, "alpha_0000.png"))
            base = {"fg_pattern": fg, "alpha_pattern": al,
                    "format": "png_sequence", "out_dir": os.path.join(d, "out")}
            cases = [
                ({**base, "fps": 0}, "PARAM_INVALID"),
                ({**base, "fps": "abc"}, "PARAM_INVALID"),
                ({**base, "fps": 999}, "PARAM_INVALID"),
                ({**base, "dwa_quality": 101}, "PARAM_INVALID"),
                ({**base, "dwa_quality": "x"}, "PARAM_INVALID"),
                ({**base, "prefix": "../escape"}, "EXPORT_BAD_PREFIX"),
                ({**base, "prefix": "a/b"}, "EXPORT_BAD_PREFIX"),
                ({**base, "out_dir": ""}, "EXPORT_NO_OUT_DIR"),
                ({**base, "format": "mov"}, "EXPORT_UNKNOWN_FORMAT"),
                # MP4 预览是合法的独立格式（SPEC §2.5）：不再算未知格式，
                # 见 test_export.py 的 test_mp4_preview_format_accepted。
                ({**base, "format": "exr_sequence", "exr_bit_depth": "8f"},
                 "PARAM_INVALID"),
            ]
            for params, code in cases:
                r = self.b.call("export", params)
                self.assertFalse(r["ok"], f"{params} 应该失败")
                self.assertEqual(r["error"]["code"], code, f"{params} 错码不对")

    def test_export_png_end_to_end_and_flags(self):
        # 流式导出端到端：只导 alpha 一边时，前景文件不能出现。
        import PIL.Image
        import numpy as np
        with tempfile.TemporaryDirectory() as d:
            arr = np.zeros((8, 8, 3), dtype=np.uint8)
            for i in range(2):
                PIL.Image.fromarray(arr).save(
                    os.path.join(d, "fg_%04d.png" % i))
                PIL.Image.fromarray(arr[:, :, 0]).save(
                    os.path.join(d, "alpha_%04d.png" % i))
            r = self.b.call("export", {
                "fg_pattern": os.path.join(d, "fg_%04d.png"),
                "alpha_pattern": os.path.join(d, "alpha_%04d.png"),
                "format": "png_sequence",
                "out_dir": os.path.join(d, "out"),
                "export_fg": False, "export_alpha": True,
            })
            self.assertTrue(r["ok"], r)
            self.assertEqual(r["result"]["frames"], 2)
            names = [os.path.basename(p) for p in r["result"]["files"]]
            self.assertTrue(all("alpha" in n for n in names), names)
            self.assertFalse(any("fg_" in n for n in names), names)

    def test_export_prores_returns_files_shape(self):
        # ProRes 回包必须和序列导出同形（files + frames），
        # 以前只回 out_path，界面显示“导出完成：0 帧”。
        # 真跑 ffmpeg（假 ffmpeg exit0 不写文件现在会被产物校验
        # 拦下，不能再拿它钉成功形状）。
        import shutil
        if not shutil.which("ffmpeg") or not shutil.which("ffprobe"):
            self.skipTest("没装 ffmpeg/ffprobe，跳过 ProRes 真导出")
        with tempfile.TemporaryDirectory() as d:
            import PIL.Image
            import numpy as np
            arr = np.zeros((16, 16, 3), dtype=np.uint8)
            arr[:, :, 0] = 200
            PIL.Image.fromarray(arr).save(os.path.join(d, "fg_0000.png"))
            PIL.Image.fromarray(arr[:, :, 0]).save(
                os.path.join(d, "alpha_0000.png"))
            r = self.b.call("export", {
                "fg_pattern": os.path.join(d, "fg_%04d.png"),
                "alpha_pattern": os.path.join(d, "alpha_%04d.png"),
                "format": "prores4444",
                "out_dir": os.path.join(d, "out"),
            })
            self.assertTrue(r["ok"], r)
            self.assertEqual(r["result"]["frames"], 1)
            self.assertEqual(len(r["result"]["files"]), 1)
            self.assertTrue(r["result"]["files"][0].endswith(".mov"))
            self.assertGreater(
                os.path.getsize(r["result"]["files"][0]), 0)

    def test_rvm_blocked_at_bridge(self):
        # RVM 还是 Phase 2：桥在这里直接拦，不进 runner、不假装能跑。
        r = self.b.call("matanyone2Matte", {
            "video": "/tmp/x.mp4", "mask": "/tmp/m.png",
            "model": "rvm_mobilenetv3",
        })
        self.assertFalse(r["ok"])
        self.assertEqual(r["error"]["code"], "RVM_NOT_IMPLEMENTED")

    def test_matanyone2_param_validation(self):
        # warmup 写错：以前是 runner 里 int() 炸成 traceback，
        # 现在桥先报 PARAM_INVALID。
        r = self.b.call("matanyone2Matte", {
            "video": "/tmp/x.mp4", "mask": "/tmp/m.png",
            "model": "matanyone2", "warmup": "abc",
        })
        self.assertFalse(r["ok"])
        self.assertEqual(r["error"]["code"], "PARAM_INVALID")

    def test_import_video_extracts_frames(self):
        # 导入必须把视频解成帧：以前这步根本没做，导入完去跟踪必报
        # “没有帧文件夹”。用 ffmpeg 现场造一段 2 秒测试视频。
        import shutil
        if not shutil.which("ffmpeg"):
            self.skipTest("没装 ffmpeg，跳过解帧测试")
        with tempfile.TemporaryDirectory() as d:
            video = os.path.join(d, "clip.mp4")
            subprocess.run(
                ["ffmpeg", "-y", "-v", "error", "-f", "lavfi",
                 "-i", "testsrc=duration=2:size=64x64:rate=25",
                 "-c:v", "libx264", "-pix_fmt", "yuv420p", video],
                check=True, timeout=60)
            r = self.b.call("importVideo", {"path": video})
            self.assertTrue(r["ok"], r)
            self.assertEqual(r["result"]["frame_count"], 50)
            frame_dir = r["result"]["frame_dir"]
            self.assertTrue(os.path.isdir(frame_dir))
            self.assertEqual(len(os.listdir(frame_dir)), 50)
            self.assertIn("first_frame", r["result"])


class TestBridgeHelpers(unittest.TestCase):
    """直接 import 桥模块测的小函数（不用起子进程）。"""

    def test_expand_pattern_with_brackets(self):
        # R14-4：视频名里有 [ ] 时，glob 会把它们当通配符，
        # 文件明明在却一个都找不回来。
        sys.path.insert(0, os.path.join(os.path.dirname(__file__),
                                        "..", "bridge"))
        import mattebox_bridge as b
        with tempfile.TemporaryDirectory() as d:
            sub = os.path.join(d, "clip[1]_frames")
            os.makedirs(sub)
            p = os.path.join(sub, "frame_0000.png")
            open(p, "wb").write(b"fake")
            self.assertEqual(
                b._expand_pattern(os.path.join(sub, "frame_%04d.png")),
                [p])

    def test_expand_pattern_ignores_stray_files(self):
        # R20：帧文件夹里混进 frame_0005_backup.png，裸 glob 会把它
        # 数成一帧，导出报帧数对不上。只认纯数字帧号的文件。
        sys.path.insert(0, os.path.join(os.path.dirname(__file__),
                                        "..", "bridge"))
        import mattebox_bridge as b
        with tempfile.TemporaryDirectory() as d:
            for name in ("frame_0000.png", "frame_0001.png",
                         "frame_0005_backup.png", "note.txt"):
                open(os.path.join(d, name), "wb").write(b"fake")
            self.assertEqual(
                b._expand_pattern(os.path.join(d, "frame_%04d.png")),
                [os.path.join(d, "frame_0000.png"),
                 os.path.join(d, "frame_0001.png")])
            for name in ("alpha_0000.png", "alpha_0001_x.png"):
                open(os.path.join(d, name), "wb").write(b"fake")
            self.assertEqual(
                b._expand_pattern(os.path.join(d, "alpha_%04d.png")),
                [os.path.join(d, "alpha_0000.png")])

    def test_synth_matte_input_rejects_partial_tmp(self):
        # R20：上次拼临时视频拼到一半被停掉，留下的半截文件 mtime
        # 比帧还新，以前直接复用它，抠出来是坏片还不报错。
        # 现在用 ffprobe 数帧数校验，对不上就重拼。
        import shutil
        if shutil.which("ffmpeg") is None or shutil.which("ffprobe") is None:
            self.skipTest("没有 ffmpeg/ffprobe")
        sys.path.insert(0, os.path.join(os.path.dirname(__file__),
                                        "..", "bridge"))
        import mattebox_bridge as b
        with tempfile.TemporaryDirectory() as d:
            frames_dir = os.path.join(d, "frames")
            os.makedirs(frames_dir)
            for i in range(5):
                subprocess.run(
                    ["ffmpeg", "-y", "-v", "error", "-f", "lavfi",
                     "-i", "color=c=red:s=64x48:d=0.1", "-frames:v", "1",
                     os.path.join(frames_dir, "frame_%04d.png" % i)],
                    check=True)
            # 临时视频在帧文件夹的父目录，名字带唯一哈希后缀
            # （B20：不能覆盖用户同名的 clip_matte_input.mp4）：
            user_tmp = os.path.join(d, "clip_matte_input.mp4")
            with open(user_tmp, "wb") as f:
                f.write(b"garbage-partial-video")
            got = b._synth_matte_input_video(
                frames_dir, os.path.join(d, "clip.mp4"), 25)
            tmp = got
            self.assertNotEqual(got, user_tmp)
            self.assertIn("_matte_input_", os.path.basename(got))
            with open(user_tmp, "rb") as f:
                self.assertEqual(f.read(), b"garbage-partial-video")
            # 半截临时视频（哈希名）mtime 比帧新也不能复用：
            with open(tmp, "wb") as f:
                f.write(b"garbage-partial-video")
            os.utime(tmp, None)
            got = b._synth_matte_input_video(
                frames_dir, os.path.join(d, "clip.mp4"), 25)
            self.assertEqual(got, tmp)
            proc = subprocess.run(
                ["ffprobe", "-v", "error", "-select_streams", "v:0",
                 "-show_entries", "stream=nb_frames", "-of", "csv=p=0", tmp],
                capture_output=True, text=True)
            self.assertEqual(proc.returncode, 0)
            self.assertEqual(int(proc.stdout.strip()), 5)

    def test_apply_refined_clears_stale_merged(self):
        # R20：换个更短的片子再点“应用到导出”，上次合并的多余帧
        # 还留在 refined_merged/ 里，导出会把它们也算进去，帧数对不上。
        try:
            import PIL.Image
            import numpy as np
        except ImportError:
            self.skipTest("没有 PIL/numpy")
        sys.path.insert(0, os.path.join(os.path.dirname(__file__),
                                        "..", "bridge"))
        import mattebox_bridge as b
        with tempfile.TemporaryDirectory() as d:
            matte = os.path.join(d, "matte")
            refined = os.path.join(d, "refined")
            out = os.path.join(d, "out")
            os.makedirs(matte)
            os.makedirs(refined)
            for i in range(3):
                PIL.Image.fromarray(
                    np.full((4, 4), 100, np.uint8)).save(
                        os.path.join(matte, "alpha_%04d.png" % i))
            PIL.Image.fromarray(np.full((4, 4), 200, np.uint8)).save(
                os.path.join(refined, "alpha_0001.png"))
            r = b.do_apply_refined({
                "alpha_pattern": os.path.join(matte, "alpha_%04d.png"),
                "refined_dir": refined, "out_dir": out})
            self.assertEqual(r["frames"], 3)
            # 换成只有 2 帧的片子（同名输出目录复用）再合并：
            for f in os.listdir(matte):
                os.remove(os.path.join(matte, f))
            for i in range(2):
                PIL.Image.fromarray(
                    np.full((4, 4), 100, np.uint8)).save(
                        os.path.join(matte, "alpha_%04d.png" % i))
            r2 = b.do_apply_refined({
                "alpha_pattern": os.path.join(matte, "alpha_%04d.png"),
                "refined_dir": refined, "out_dir": out})
            self.assertEqual(r2["frames"], 2)
            merged = sorted(os.listdir(os.path.join(out, "refined_merged")))
            self.assertEqual(merged, ["alpha_0000.png", "alpha_0001.png"])

    def test_no_bridge_file_over_1000_lines(self):
        # CC 2026-12-10 拆分后的回归断言：桥里任何一个文件都不许超过
        # 1000 行。一个文件只干一件事，行数一超就说明又开始往一个
        # 文件里堆了——1809 行的 mattebox_bridge.py 就是这么长出来的，
        # 当时还拿 hash 审计凑数，那是 workaround，不是修法。
        # 模板上限是 1500 行，这里收紧到 1000 行，超了先拆文件，别等。
        bridge_dir = os.path.join(os.path.dirname(__file__), "..", "bridge")
        over = []
        for name in sorted(os.listdir(bridge_dir)):
            if not name.endswith(".py"):
                continue
            path = os.path.join(bridge_dir, name)
            with open(path, encoding="utf-8") as f:
                lines = sum(1 for _ in f)
            if lines > 1000:
                over.append("%s: %d 行" % (name, lines))
        self.assertEqual(over, [], "桥文件超 1000 行，先按职责拆文件：%s" % over)

    def test_get_error_log_empty_file_not_unreadable(self):
        # R20：空日志文件不是“打不开”——文件在、能打开、没行 =
        # 这个窗口真没出过错。以前只要文件在就报 unreadable，空日志
        # 导出会说“打不开”，是错的。
        sys.path.insert(0, os.path.join(os.path.dirname(__file__),
                                        "..", "bridge"))
        import mattebox_bridge as b
        import error_log
        with tempfile.TemporaryDirectory() as d:
            # 拆分后 LOG_DIR 住在 error_log.py 里（mattebox_bridge 只重新导出
            # 它做兼容），monkey-patch 要打到新家上，打到桥上不生效。
            old_log_dir = error_log.LOG_DIR
            error_log.LOG_DIR = d
            try:
                # 空文件：
                open(os.path.join(d, "抠像.log"), "w").close()
                r = b.do_get_error_log({"window": "抠像"})
                self.assertEqual(r["count"], 0)
                self.assertFalse(r["unreadable"])
                # 有一行错的：
                with open(os.path.join(d, "抠像.log"), "w",
                          encoding="utf-8") as f:
                    f.write("[2026-12-10 10:00:00] [抠像] [export] "
                            "错码=DISK_FULL | 原因=磁盘满了\n")
                r2 = b.do_get_error_log({"window": "抠像"})
                self.assertEqual(r2["count"], 1)
                self.assertFalse(r2["unreadable"])
                # 没文件：count 0，也不算打不开：
                r3 = b.do_get_error_log({"window": "导出"})
                self.assertEqual(r3["count"], 0)
                self.assertFalse(r3["unreadable"])
            finally:
                error_log.LOG_DIR = old_log_dir


if __name__ == "__main__":
    unittest.main()
