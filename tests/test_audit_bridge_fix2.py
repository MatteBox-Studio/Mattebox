# -*- coding: utf-8 -*-
"""桥审计修复回归（P1-1 / B1-B23 / C-P3 / H1）。"""
import errno
import os
import shutil
import sys
import tempfile
import unittest
from unittest import mock

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)),
                                "..", "bridge"))

import numpy as np  # noqa: E402
from PIL import Image  # noqa: E402

from common import BridgeError  # noqa: E402
import apply_refined  # noqa: E402
import color_nodes  # noqa: E402
import download_manager as dm  # noqa: E402
import export_validation as ev  # noqa: E402
import exporters  # noqa: E402
import loader_nodes  # noqa: E402
import matte_tasks  # noqa: E402
import mattebox_bridge as bridge  # noqa: E402
import merge_nodes  # noqa: E402
import node_outputs  # noqa: E402
import project_io  # noqa: E402
import trimap  # noqa: E402


def mk(directory, name, size=(8, 6), color=(200, 100, 50), mode="RGB"):
    os.makedirs(directory, exist_ok=True)
    path = os.path.join(directory, name)
    Image.new(mode, size, color).save(path)
    return path


def mkframes(directory, nums, **kw):
    return [mk(directory, "frame_%04d.png" % n, **kw) for n in nums]


class Base(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.mkdtemp(prefix="mb-fix2-")

    def tearDown(self):
        shutil.rmtree(self.tmp, ignore_errors=True)


class TestProject(Base):
    def project(self, nodes):
        return {"format": "mattebox-project", "version": 1,
                "graph": {"nodes": nodes, "connections": [],
                          "frames": []}}

    def test_p1_1_build_outputs_roundtrip_stays_done(self):
        out = os.path.join(self.tmp, "out")
        files = mkframes(out, [0, 1])
        outputs = node_outputs.build_outputs("n1", out, {"image": files})
        # 真实形状带 node_id/out_dir/frame_count 元数据，不能误标脏。
        self.assertIn("node_id", outputs)
        path = os.path.join(self.tmp, "p.mattebox.json")
        project_io.do_save_project({"path": path, "project": self.project(
            [{"id": "n1", "type": "loader", "state": "done",
              "outputs": outputs}])})
        loaded = project_io.do_load_project({"path": path})
        node = loaded["project"]["graph"]["nodes"][0]
        self.assertEqual(node["state"], "done")
        self.assertEqual(loaded["warnings"], [])

    def test_b9_unhashable_chinese_not_crash(self):
        cases = [
            [{"id": "a", "type": ["loader"]}],
            [{"id": "a", "type": "loader", "state": ["done"]}],
        ]
        for nodes in cases:
            with self.assertRaises(BridgeError):
                project_io.validate_project(self.project(nodes))
        project = self.project([{"id": "a", "type": "loader"},
                                {"id": "b", "type": "merge"}])
        project["graph"]["connections"] = [
            {"from_node": ["a"], "from_port": "image",
             "to_node": "b", "to_port": "background"}]
        with self.assertRaises(BridgeError):
            project_io.validate_project(project)
        project = self.project([{"id": "a", "type": "loader"}])
        project["graph"]["frames"] = [{"id": "f", "node_ids": [["a"]]}]
        with self.assertRaises(BridgeError):
            project_io.validate_project(project)

    def test_b10_save_size_cap_and_running_roundtrip(self):
        path = os.path.join(self.tmp, "p.mattebox.json")
        with mock.patch.object(project_io, "MAX_PROJECT_BYTES", 10):
            with self.assertRaises(BridgeError):
                project_io.do_save_project(
                    {"path": path, "project": self.project([])})
        self.assertFalse(os.path.exists(path))
        project_io.do_save_project({"path": path, "project": self.project(
            [{"id": "a", "type": "loader", "state": "running"},
             {"id": "b", "type": "merge", "state": "paused"}])})
        loaded = project_io.do_load_project({"path": path})
        states = [n["state"] for n in loaded["project"]["graph"]["nodes"]]
        self.assertEqual(states, ["dirty", "dirty"])
        self.assertEqual(len(loaded["warnings"]), 2)

    def test_b2_load_project_not_readonly(self):
        self.assertNotIn("loadProject", bridge.READONLY_METHODS)


class TestNodeOutDirMarker(Base):
    def test_b3_unrelated_frame9999_not_deleted(self):
        src, out = self.tmp + "/src", self.tmp + "/out"
        mkframes(src, [0])
        keep = mk(out, "frame_9999.png")
        with self.assertRaises(BridgeError) as cm:
            color_nodes.do_color_corrector(
                {"input_pattern": src + "/frame_%04d.png", "out_dir": out})
        self.assertIn("拒绝清理", cm.exception.message)
        self.assertTrue(os.path.isfile(keep))

    def test_b3_first_run_marker_then_tail_cleared(self):
        src, out = self.tmp + "/src", self.tmp + "/out"
        mkframes(src, [0, 1, 2])
        color_nodes.do_color_corrector(
            {"input_pattern": src + "/frame_%04d.png", "out_dir": out})
        self.assertTrue(os.path.isfile(
            os.path.join(out, node_outputs.NODE_OUTPUT_MARKER)))
        mkframes(src, [0])  # src 仍 3 帧，改用单帧目录
        src1 = self.tmp + "/src1"
        mkframes(src1, [0])
        color_nodes.do_color_corrector(
            {"input_pattern": src1 + "/frame_%04d.png", "out_dir": out})
        frames = sorted(n for n in os.listdir(out)
                        if n.startswith("frame_"))
        self.assertEqual(frames, ["frame_0000.png"])

    def test_b16_out_dir_is_file_chinese(self):
        src = self.tmp + "/src"
        mkframes(src, [0])
        blocker = mk(self.tmp, "blocker.png")
        with self.assertRaises(BridgeError) as cm:
            color_nodes.do_color_corrector(
                {"input_pattern": src + "/frame_%04d.png",
                 "out_dir": blocker})
        self.assertIn("建不出来", cm.exception.message)
        resp = bridge._error_response(
            1, "x", {}, OSError(errno.EEXIST, "File exists"))
        self.assertEqual(resp["error"]["code"], "PATH_INVALID")


class TestMatteTasks(Base):
    def test_b1_mask_in_out_dir_not_deleted_and_missing_keeps_old(self):
        out = self.tmp + "/out"
        video = os.path.join(self.tmp, "clip.mp4")
        with open(video, "wb") as f:
            f.write(b"fake-video")
        mask = mk(out, "alpha_0000.png")
        old = mk(out, "alpha_0001.png")
        params = {"video": video, "mask": mask, "out_dir": out}
        with mock.patch.object(matte_tasks, "require_module"), \
                mock.patch.object(matte_tasks, "require_model",
                                  return_value=({}, "m.pth")), \
                mock.patch.object(matte_tasks, "_check_mask_video_size"), \
                mock.patch.object(matte_tasks, "run_runner",
                                  return_value={"ok": True}):
            matte_tasks.do_matanyone2_matte(params)
            self.assertTrue(os.path.isfile(mask))
            self.assertFalse(os.path.exists(old))
            # mask 不存在：清旧之前报错，旧结果保留
            old2 = mk(out, "fg_0000.png")
            with self.assertRaises(BridgeError):
                matte_tasks.do_matanyone2_matte(
                    {"video": video, "mask": self.tmp + "/nope.png",
                     "out_dir": out})
            self.assertTrue(os.path.isfile(old2))

    def test_b17_sam_resize_stop_not_reported_as_failure(self):
        frame_dir = self.tmp + "/frames"
        mkframes(frame_dir, [0])
        mask = mk(self.tmp + "/masks", "mask_0000.png", size=(4, 3))
        def stop(_label):
            raise BridgeError("TASK_STOPPED", "已停止")
        with mock.patch.object(matte_tasks, "require_module"), \
                mock.patch.object(matte_tasks, "require_model",
                                  return_value=({}, "m.pth")), \
                mock.patch.object(matte_tasks, "run_runner",
                                  return_value={"masks": [mask]}), \
                mock.patch.object(matte_tasks, "_check_stop", stop):
            with self.assertRaises(BridgeError) as cm:
                matte_tasks.do_sam2_track(
                    {"frame_dir": frame_dir, "points": [[1, 1]],
                     "labels": [1], "video_width": 8, "video_height": 6})
        self.assertEqual(cm.exception.code, "TASK_STOPPED")

    @unittest.skipUnless(shutil.which("ffmpeg"), "没有 ffmpeg")
    def test_b20_tmp_unique_and_fps_in_reuse_key(self):
        frames = self.tmp + "/frames"
        mkframes(frames, [0, 1])
        user = os.path.join(self.tmp, "clip_matte_input.mp4")
        with open(user, "wb") as f:
            f.write(b"user-file")
        got25 = matte_tasks._synth_matte_input_video(
            frames, os.path.join(self.tmp, "clip.mp4"), 25)
        got12 = matte_tasks._synth_matte_input_video(
            frames, os.path.join(self.tmp, "clip.mp4"), 12)
        self.assertNotEqual(got25, user)
        self.assertNotEqual(got25, got12)
        with open(user, "rb") as f:
            self.assertEqual(f.read(), b"user-file")


class TestLoader(Base):
    def test_b4_gamma_validated_unconditionally_old_kept(self):
        with self.assertRaises(BridgeError):
            loader_nodes.parse_loader_params(
                {"source_gamma": "banana", "remove_curve": False})
        src, out = self.tmp + "/src", self.tmp + "/out"
        mkframes(src, [0])
        old = mk(out, "frame_0000.png", color=(1, 2, 3))
        with self.assertRaises(BridgeError):
            loader_nodes.do_loader_node(
                {"frame_dir": src, "out_dir": out,
                 "source_gamma": "banana", "remove_curve": True,
                 "source_space": "srgb"})
        self.assertTrue(os.path.isfile(old))

    def test_b15_import_video_bad_loader_params_before_decode(self):
        with self.assertRaises(BridgeError) as cm:
            bridge.do_import_video(
                {"path": self.tmp + "/nope.mp4",
                 "source_gamma": "banana", "remove_curve": True})
        self.assertEqual(cm.exception.code, "PARAM_INVALID")
        self.assertIn("source_gamma", cm.exception.message)

    def test_b11_pixel_aspect_black_frame_and_width(self):
        src, out = self.tmp + "/src", self.tmp + "/out"
        mk(src, "frame_0000.png", size=(8, 6))
        mk(src, "frame_0002.png", size=(8, 6))
        result = loader_nodes.do_loader_node(
            {"frame_dir": src, "out_dir": out, "pixel_aspect": 2.0,
             "missing_frames": "output_black"})
        self.assertEqual(result["width"], 16)
        with Image.open(os.path.join(out, "frame_0001.png")) as img:
            self.assertEqual(img.size, (16, 6))

    def test_b12_jpg_transcoded_to_real_png(self):
        src, out = self.tmp + "/src", self.tmp + "/out"
        os.makedirs(src)
        Image.new("RGB", (8, 6), (10, 20, 30)).save(
            os.path.join(src, "frame_0000.jpg"))
        loader_nodes.do_loader_node(
            {"frames": [os.path.join(src, "frame_0000.jpg")],
             "out_dir": out})
        with Image.open(os.path.join(out, "frame_0000.png")) as img:
            self.assertEqual(img.format, "PNG")

    def test_b13_duplicate_frame_number_rejected(self):
        src = self.tmp + "/src"
        a = mk(src, "frame_0001.png")
        b = os.path.join(src, "frame_0001.jpg")
        Image.new("RGB", (8, 6)).save(b)
        with self.assertRaises(BridgeError) as cm:
            loader_nodes.do_loader_node(
                {"frames": [a, b], "out_dir": self.tmp + "/out"})
        self.assertIn("重复帧号", cm.exception.message)


class TestDownload(Base):
    def test_b5_paused_queued_resume_not_stuck(self):
        mgr = dm.DownloadManager(self.tmp, max_parallel=1)
        model = {"id": "m", "module": "x", "file": "m.pth",
                 "size_mb": None}
        os.makedirs(os.path.join(self.tmp, "x"))
        task = dm.DownloadTask(model, os.path.join(self.tmp, "x"))
        task.status = "paused"  # 排队时暂停，线程从没起过
        task._thread = None
        started = []
        task.start = lambda: started.append(True)
        mgr._tasks["m"] = task
        got = mgr.start(model)
        self.assertEqual(got.status, "downloading")
        self.assertEqual(started, [True])
        self.assertNotIn("m", mgr._queue)


class TestExport(Base):
    def _seq(self, name, nums, size=(8, 6), color=(200, 100, 50),
             mode="RGB"):
        directory = os.path.join(self.tmp, name)
        for n in nums:
            mk(directory, "frame_%04d.png" % n, size=size,
               color=color, mode=mode)
        return os.path.join(directory, "frame_%04d.png")

    def test_b6_missing_outside_segment_not_blocked(self):
        fg = self._seq("fg", [0, 2, 3])
        al = self._seq("al", [0, 2, 3], color=(255, 255, 255))
        fg_files = exporters._pattern_files(fg)
        al_files = exporters._pattern_files(al)
        with self.assertRaises(RuntimeError):
            exporters._check_export_sequences(
                fg, fg_files, al, al_files, "导出")
        # 段内（第 2、3 帧）连续：不拦
        exporters._check_export_sequences(
            fg, fg_files, al, al_files, "导出",
            in_frame=1, out_frame=2)

    @unittest.skipUnless(shutil.which("ffmpeg"), "没有 ffmpeg")
    def test_b6_prores_segment_export_despite_outside_gap(self):
        fg = self._seq("fg", [0, 2, 3])
        al = self._seq("al", [0, 2, 3], color=(255, 255, 255))
        out = os.path.join(self.tmp, "out.mov")
        exporters.export_prores4444(fg, al, out, fps=25,
                                    in_frame=1, out_frame=2)
        self.assertTrue(os.path.getsize(out) > 0)

    def test_b18_size_mismatch_chinese_before_ffmpeg(self):
        fg = self._seq("fg", [0], size=(8, 6))
        al = self._seq("al", [0], size=(4, 4), color=(255, 255, 255))
        out = os.path.join(self.tmp, "out.mov")
        with self.assertRaises(RuntimeError) as cm:
            exporters.export_prores4444(fg, al, out)
        self.assertIn("尺寸不一致", str(cm.exception))
        self.assertFalse(os.path.exists(out))

    def test_b21_prores_bt709_tags(self):
        fg = self._seq("fg", [0])
        al = self._seq("al", [0], color=(255, 255, 255))
        captured = {}
        def fake_run(cmd, **kw):
            captured["cmd"] = cmd
            import subprocess
            return subprocess.CompletedProcess(cmd, 0, "", "")
        with mock.patch.object(exporters, "_run_ffmpeg", fake_run):
            # 假 ffmpeg exit0 不写文件 = 假成功，现在中文报错；
            # 命令形状（bt709 标签）照样验。
            with self.assertRaises(RuntimeError) as cm:
                exporters.export_prores4444(
                    fg, al, os.path.join(self.tmp, "o.mov"))
            self.assertIn("产物不对", str(cm.exception))
        cmd = captured["cmd"]
        for flag in ("-color_primaries", "-color_trc", "-colorspace"):
            self.assertEqual(cmd[cmd.index(flag) + 1], "bt709")

    def test_b7_b8_16bit_and_rgba_alpha(self):
        fg_dir, al_dir, out = (self.tmp + "/fg", self.tmp + "/al",
                               self.tmp + "/out")
        os.makedirs(fg_dir); os.makedirs(al_dir)
        Image.fromarray(np.full((6, 8), 32768, np.uint16)).save(fg_dir + "/frame_0000.png")
        # RGBA alpha：RGB 全白但 alpha=0，应导 0 不是 255
        Image.new("RGBA", (8, 6), (255, 255, 255, 0)).save(
            al_dir + "/frame_0000.png")
        exporters.write_png_sequence(
            [fg_dir + "/frame_0000.png"], [al_dir + "/frame_0000.png"],
            out, "clip")
        with Image.open(out + "/clip_fg_0000.png") as img:
            self.assertAlmostEqual(img.convert("L").getpixel((0, 0)),
                                   128, delta=1)
        with Image.open(out + "/clip_alpha_0000.png") as img:
            self.assertEqual(img.convert("L").getpixel((0, 0)), 0)
        # 16 位 alpha 半灰不截白；灰度 RGB alpha 走亮度不变
        Image.fromarray(np.full((6, 8), 32768, np.uint16)).save(al_dir + "/frame_0000.png")
        self.assertAlmostEqual(
            int(exporters._read_alpha8(al_dir + "/frame_0000.png")[0, 0]),
            128, delta=1)
        Image.new("RGB", (8, 6), (200, 200, 200)).save(
            al_dir + "/frame_0000.png")
        self.assertEqual(
            int(exporters._read_alpha8(al_dir + "/frame_0000.png")[0, 0]),
            200)

    def test_c_p3_fps_half_allowed(self):
        base = {"format": "prores4444", "out_dir": self.tmp}
        self.assertEqual(
            ev._validate_export_params({**base, "fps": 0.5})[3], 0.5)
        with self.assertRaises(BridgeError):
            ev._validate_export_params({**base, "fps": 0.05})


class TestColorMerge(Base):
    def test_b7_color_node_16bit_not_white(self):
        src, out = self.tmp + "/src", self.tmp + "/out"
        os.makedirs(src)
        Image.fromarray(np.full((6, 8), 32768, np.uint16)).save(src + "/frame_0000.png")
        color_nodes.do_color_space(
            {"input_pattern": src + "/frame_%04d.png", "out_dir": out,
             "conversion": "none"})
        with Image.open(out + "/frame_0000.png") as img:
            self.assertAlmostEqual(img.convert("L").getpixel((0, 0)),
                                   128, delta=1)

    def test_b8_effect_mask_rgba_alpha_wins(self):
        bg, fg, mask, out = (self.tmp + "/bg", self.tmp + "/fg",
                             self.tmp + "/mask", self.tmp + "/out")
        mkframes(bg, [0], color=(255, 0, 0))
        mkframes(fg, [0], color=(0, 255, 0))
        os.makedirs(mask)
        Image.new("RGBA", (8, 6), (255, 255, 255, 0)).save(
            mask + "/frame_0000.png")
        merge_nodes.do_merge(
            {"background_pattern": bg + "/frame_%04d.png",
             "foreground_pattern": fg + "/frame_%04d.png",
             "effect_mask_pattern": mask + "/frame_%04d.png",
             "out_dir": out})
        with Image.open(out + "/frame_0000.png") as img:
            self.assertEqual(img.convert("RGB").getpixel((0, 0)),
                             (255, 0, 0))

    def test_b19_reference_pattern_type_checked(self):
        src = self.tmp + "/src"
        mkframes(src, [0])
        with self.assertRaises(BridgeError):
            color_nodes.do_color_corrector(
                {"input_pattern": src + "/frame_%04d.png",
                 "out_dir": self.tmp + "/out",
                 "histogram_mode": "match",
                 "reference_pattern": ["x"]})

    def test_h1_custom_primaries_object_shapes(self):
        src, out = self.tmp + "/src", self.tmp + "/out"
        mkframes(src, [0])
        srgb_obj = {"red": [0.64, 0.33], "green": [0.30, 0.60],
                    "blue": [0.15, 0.06], "white": [0.3127, 0.3290]}
        result = color_nodes.do_gamut(
            {"input_pattern": src + "/frame_%04d.png", "out_dir": out,
             "source_space": "custom", "output_space": "srgb",
             "custom_primaries": srgb_obj})
        self.assertEqual(result["frame_count"], 1)
        # rx/ry 对象形状 + 数组形状都认
        color_nodes._register_custom_space(
            {"rx": 0.64, "ry": 0.33, "gx": 0.30, "gy": 0.60,
             "bx": 0.15, "by": 0.06, "wx": 0.3127, "wy": 0.3290})
        color_nodes.color_math.SPACES.pop("custom", None)
        color_nodes._register_custom_space(
            [0.64, 0.33, 0.30, 0.60, 0.15, 0.06, 0.3127, 0.3290])
        color_nodes.color_math.SPACES.pop("custom", None)
        color_nodes._register_custom_space(
            {"primaries": {"red": {"x": 0.64, "y": 0.33},
                           "green": [0.30, 0.60],
                           "blue": [0.15, 0.06]},
             "white": [0.3127, 0.3290]})
        color_nodes.color_math.SPACES.pop("custom", None)

    def test_b22_multiply_transparent_bg_no_leak_plus_clipped(self):
        bg_rgb = np.array([[[1.0, 0.0, 0.0]]])
        bg_a = np.array([[0.0]])
        fg_rgb = np.array([[[0.0, 1.0, 0.0]]])
        fg_a = np.array([[1.0]])
        out_rgb, out_a = merge_nodes.composite(
            bg_rgb, bg_a, fg_rgb, fg_a, "multiply", 1.0)
        self.assertTrue(np.allclose(out_rgb[0, 0], [0, 1, 0]))
        self.assertEqual(out_a[0, 0], 1.0)
        bg, fg, out = self.tmp + "/bg", self.tmp + "/fg", self.tmp + "/o"
        mkframes(bg, [0], color=(255, 255, 255))
        mkframes(fg, [0], color=(255, 255, 255))
        result = merge_nodes.do_merge(
            {"background_pattern": bg + "/frame_%04d.png",
             "foreground_pattern": fg + "/frame_%04d.png",
             "operator": "plus", "out_dir": out})
        self.assertGreater(result["clipped_ratio"], 0)
        self.assertIn("限幅", result["warning"])


class TestApplyRefined(Base):
    def _setup(self):
        matte, refined, out = (self.tmp + "/matte", self.tmp + "/ref",
                               self.tmp + "/out")
        mk(matte, "alpha_0000.png", color=(128, 128, 128))
        return matte, refined, out

    def test_b14_zero_refined_warns(self):
        matte, refined, out = self._setup()
        mk(refined, "alpha_0009.png", color=(255, 255, 255))
        result = apply_refined.do_apply_refined(
            {"alpha_pattern": matte + "/alpha_%04d.png",
             "refined_dir": refined, "out_dir": out})
        self.assertEqual(result["refined_frames"], 0)
        self.assertIn("一帧精修", result["warning"])

    def test_b14_bad_matte_frame_rejected_old_merged_kept(self):
        matte, refined, out = self._setup()
        mk(refined, "alpha_0000.png", color=(255, 255, 255))
        merged = os.path.join(out, "refined_merged")
        keep = mk(merged, "alpha_0000.png", color=(9, 9, 9))
        with open(matte + "/alpha_0000.png", "wb") as f:
            f.write(b"not a png")
        with self.assertRaises(BridgeError):
            apply_refined.do_apply_refined(
                {"alpha_pattern": matte + "/alpha_%04d.png",
                 "refined_dir": refined, "out_dir": out})
        with Image.open(keep) as img:
            self.assertEqual(img.convert("RGB").getpixel((0, 0)), (9, 9, 9))


class TestTrimap(unittest.TestCase):
    def test_b23_uint8_threshold_same_as_float(self):
        mask = np.array([[127, 128]], dtype=np.uint8)
        out = trimap.make_trimap(mask, threshold=0.5,
                                 core_erode=0, outer_dilate=0)
        self.assertEqual(out.tolist(), [[0, 255]])


if __name__ == "__main__":
    unittest.main()
