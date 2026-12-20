# -*- coding: utf-8 -*-
"""Roto画笔单测：笔触校验/采样限点/分段所有权/后处理/冻结解冻/边界报错。

不加载模型：真实模型链路（预览/传播/精修/MatAnyone）用 fat_mis 素材
在桥级验收脚本里实测，这里钉住纯逻辑与边界行为。
"""
import os
import sys
import tempfile
import unittest

import numpy as np

sys.path.insert(0, os.path.join(os.path.dirname(__file__), "..", "bridge"))
from common import BridgeError
from roto_strokes import (BG_PROMPT_CAP, FG_PROMPT_CAP, bg_candidate_points,
                          make_refine_overlay,
                          bg_trial_accepted, cap_prompt_points,
                          normalize_model, parse_strokes, plan_segments,
                          owner_for, prompt_points_for_frame,
                          refine_strokes_for_range, sample_prompt,
                          seed_prompt_points, strokes_fingerprint)
from roto_post import (apply_frozen_post, apply_post, clear_frozen,
                       contrast_alpha, despill_rgb, feather_alpha,
                       freeze_sequence, narrow_band_merge, post_params,
                       read_frozen_manifest, reduce_chatter, shift_alpha,
                       write_base_sequence)
import roto_nodes
import roto_refine


def stroke(sid="s1", frame=25, kind="fg", radius=40, points=((740, 240), (760, 900))):
    return {"id": sid, "frame": frame, "kind": kind, "radius": radius,
            "points": [list(p) for p in points]}


class TestParseStrokes(unittest.TestCase):
    def test_empty(self):
        self.assertEqual(parse_strokes(None), [])
        self.assertEqual(parse_strokes([]), [])
        self.assertEqual(parse_strokes("[]"), [])

    def test_bad_kind_frame_radius_points(self):
        for bad in (stroke(kind="xx"), stroke(frame=-1), stroke(frame=1.5),
                    stroke(radius=0), stroke(radius=999), stroke(points=()),
                    stroke(points=((1,),)), stroke(points=(("a", 2),))):
            with self.assertRaises(BridgeError):
                parse_strokes([bad])

    def test_duplicate_ids_made_unique(self):
        out = parse_strokes([stroke("s1"), stroke("s1", frame=30)])
        self.assertNotEqual(out[0]["id"], out[1]["id"])


class TestSamplePrompt(unittest.TestCase):
    def test_point_caps(self):
        # fat_mis 实测：一笔背景笔 15 个负点把主体 mask 打成斑驳多洞，
        # 采样必须限点（前景 ≤8、背景 ≤2）。
        fg = parse_strokes([stroke()])[0]
        bg = parse_strokes([stroke(kind="bg", radius=30,
                                   points=((1850, 500), (1870, 800)))])[0]
        fg_pts, fg_labels = sample_prompt(fg, 1920, 1080)
        bg_pts, bg_labels = sample_prompt(bg, 1920, 1080)
        self.assertLessEqual(len(fg_pts), 8)
        self.assertLessEqual(len(bg_pts), 2)
        self.assertTrue(all(v == 1 for v in fg_labels))
        self.assertTrue(all(v == 0 for v in bg_labels))

    def test_points_clamped_to_frame(self):
        s = parse_strokes([stroke(points=((-50, -50), (5000, 5000)))])[0]
        pts, _ = sample_prompt(s, 1920, 1080)
        for x, y in pts:
            self.assertTrue(0 <= x <= 1919 and 0 <= y <= 1079)

    def test_prompt_points_for_frame_only_that_frame(self):
        strokes = parse_strokes([stroke(frame=25),
                                 stroke("s2", frame=30, kind="bg")])
        pts, labels = prompt_points_for_frame(strokes, 25, 1920, 1080)
        self.assertTrue(pts and all(v == 1 for v in labels))


class TestPlanSegments(unittest.TestCase):
    def test_both_ownership(self):
        strokes = parse_strokes([stroke(frame=25),
                                 stroke("s2", frame=40)])
        plan = plan_segments(strokes, 0, 50, "both", -1)
        self.assertEqual(plan["base_frame"], 25)
        self.assertEqual(owner_for(plan, 0), 25)
        self.assertEqual(owner_for(plan, 39), 25)
        self.assertEqual(owner_for(plan, 40), 40)
        self.assertEqual(owner_for(plan, 50), 40)

    def test_forward_backward_uncovered_frames(self):
        strokes = parse_strokes([stroke(frame=25)])
        plan = plan_segments(strokes, 0, 50, "forward", -1)
        self.assertIsNone(owner_for(plan, 0))
        self.assertEqual(owner_for(plan, 50), 25)
        plan = plan_segments(strokes, 0, 50, "backward", -1)
        self.assertEqual(owner_for(plan, 0), 25)
        self.assertIsNone(owner_for(plan, 50))

    def test_base_at_first_and_last_frame(self):
        for base in (0, 50):
            plan = plan_segments(parse_strokes([stroke(frame=base)]),
                                 0, 50, "both", -1)
            self.assertEqual(plan["base_frame"], base)
            self.assertEqual(owner_for(plan, 0), base)
            self.assertEqual(owner_for(plan, 50), base)

    def test_bg_only_correction_anchor_allowed(self):
        # AE 标准纠错：传播后在问题帧只画背景笔，作修正锚点，
        # 种子来自最近前景段，种子段缓存扩到修正帧。
        plan = plan_segments(parse_strokes(
            [stroke(frame=25), stroke("s2", 40, "bg",
                                      points=((1500, 500), (1520, 800)))]),
            0, 50, "both", -1)
        self.assertEqual(plan["base_frame"], 25)
        self.assertEqual(owner_for(plan, 39), 25)
        self.assertEqual(owner_for(plan, 40), 40)
        seg40 = [s for s in plan["segments"] if s["anchor"] == 40][0]
        seg25 = [s for s in plan["segments"] if s["anchor"] == 25][0]
        self.assertTrue(seg40["bg_only"])
        self.assertEqual(seg40["seed_anchor"], 25)
        self.assertGreaterEqual(seg25["cache_hi"], 40)

    def test_bg_only_without_fg_rejected(self):
        with self.assertRaises(BridgeError):
            plan_segments(parse_strokes(
                [stroke(frame=10, kind="bg", points=((5, 5), (9, 9)))]),
                0, 50, "both", -1)

    def test_no_anchor_strokes_rejected(self):
        with self.assertRaises(BridgeError):
            plan_segments([], 0, 50, "both", -1)
        with self.assertRaises(BridgeError):
            plan_segments(parse_strokes([stroke(kind="refine")]),
                          0, 50, "both", -1)

    def test_refine_strokes_for_range(self):
        strokes = parse_strokes([stroke(), stroke("r1", kind="refine")])
        self.assertEqual(len(refine_strokes_for_range(strokes, 0, 50)), 1)
        self.assertEqual(refine_strokes_for_range(strokes, 30, 50), [])

    def test_fingerprint_ignores_refine_and_other_anchor(self):
        a = parse_strokes([stroke(frame=25)])
        b = parse_strokes([stroke(frame=25),
                           stroke("r1", frame=25, kind="refine")])
        self.assertEqual(strokes_fingerprint(a), strokes_fingerprint(b))


class TestPromptCap(unittest.TestCase):
    def test_multi_bg_strokes_globally_capped(self):
        strokes = parse_strokes(
            [stroke(frame=25)]
            + [stroke("b%d" % i, 25, "bg", radius=30,
                      points=((1400 + i * 90, 300), (1420 + i * 90, 800)))
               for i in range(6)])
        pts, labels = prompt_points_for_frame(strokes, 25, 1920, 1080)
        self.assertLessEqual(labels.count(1), FG_PROMPT_CAP)
        self.assertLessEqual(labels.count(0), BG_PROMPT_CAP)

    def test_cap_keeps_bg_far_from_fg_and_spread(self):
        fg = [[800.0, 500.0], [820.0, 800.0]]
        bg = [[900.0, 500.0], [905.0, 505.0], [1800.0, 200.0],
              [1750.0, 900.0], [200.0, 150.0], [950.0, 850.0]]
        pts, labels = cap_prompt_points(fg + bg, [1, 1] + [0] * len(bg))
        kept_bg = [p for p, l in zip(pts, labels) if l == 0]
        self.assertEqual(len(kept_bg), BG_PROMPT_CAP)
        # 贴近前景的负点被舍弃（会在主体上打洞，fat_mis 实测），
        # 远而摊开的点被保留
        self.assertNotIn([905.0, 505.0], kept_bg)
        self.assertIn([1800.0, 200.0], kept_bg)

    def test_bg_candidates_last_stroke_first_nearest_rep(self):
        strokes = parse_strokes(
            [stroke(frame=31)]
            + [stroke("b%d" % i, 31, "bg", radius=24,
                      points=((200 + i * 300, 200), (200 + i * 300, 600)))
               for i in range(4)])
        fg_pts, _ = prompt_points_for_frame(
            [s for s in strokes if s["kind"] == "fg"], 31, 1920, 1080)
        cands = bg_candidate_points(strokes, 31, 1920, 1080, fg_pts)
        self.assertEqual(len(cands), 4)
        # 后画的笔优先（最后一笔 x=1100 在最前）
        self.assertEqual(cands[0][0], 1100.0)

    def test_bg_trial_accepted_rejects_distant_mass_removal(self):
        prev = np.zeros((1080, 1920), dtype=bool)
        prev[100:1000, 500:1100] = True
        baseline = int(prev.sum())
        # 毒点：远处候选一次删掉主体一大块（斑驳）→ 拒绝
        toxic = prev.copy()
        toxic[200:800, 550:800] = False
        self.assertFalse(bg_trial_accepted(
            prev, toxic, [1800.0, 200.0], baseline, 1920))
        # 好点：只删一小条边缘 → 接受
        mild = prev.copy()
        mild[100:1000, 500:506] = False
        self.assertTrue(bg_trial_accepted(
            prev, mild, [228.0, 430.0], baseline, 1920))
        # 局部纠错：删除集中在候选点附近（压掉多选物体）→ 接受
        local = prev.copy()
        local[400:700, 900:1100] = False
        self.assertTrue(bg_trial_accepted(
            prev, local, [1000.0, 550.0], baseline, 1920))

    def test_seed_prompt_points_inside_mask_avoid_bg(self):
        mask = np.zeros((200, 300), dtype=bool)
        mask[40:170, 80:220] = True
        pts = seed_prompt_points(mask, avoid_points=[[210.0, 100.0]])
        self.assertTrue(pts)
        for x, y in pts:
            self.assertTrue(mask[int(y), int(x)])
            self.assertGreater(
                ((x - 210.0) ** 2 + (y - 100.0) ** 2) ** 0.5, 40.0)


class TestRefineBatchAndPreview(unittest.TestCase):
    def _params(self, tmp):
        return {"out_dir": tmp, "frame_dir": tmp,
                "strokes": parse_strokes([
                    stroke(frame=1),
                    stroke("r1", 1, "refine", radius=20,
                           points=((20, 20), (40, 20)))]),
                "refine_model": "vitmatte_base_hf",
                "trimap_erode": 10, "trimap_dilate": 10,
                "refine_band": 6, "despill": True,
                "despill_strength": 85, "despill_radius": 12,
                "feather": 0, "contrast": 1.0, "shift_edge": 0,
                "reduce_chatter": 0.0}

    def test_batch_single_runner_call_and_cache(self):
        from PIL import Image
        calls = []

        def fake_runner(module, payload, expected_frames=None,
                        expected_size=None):
            calls.append((module, payload))
            for item in payload["batch"]:
                Image.fromarray(
                    np.full((64, 64), 128, np.uint8), "L").save(item["out"])
            return {"ok": True, "load_ms": 100.0,
                    "infer_ms": [10.0] * len(payload["batch"]),
                    "model_loads": 1}

        with tempfile.TemporaryDirectory() as tmp:
            for i in range(3):
                Image.fromarray(np.zeros((64, 64, 3), np.uint8),
                                "RGB").save(
                                    os.path.join(tmp, "frame_%04d.png" % i))
            params = self._params(tmp)
            reader = roto_nodes._frame_source({}, None, tmp, 3)
            base = np.zeros((64, 64), dtype=np.float32)
            base[16:48, 16:48] = 1.0
            jobs = []
            for frame in range(3):
                job = roto_nodes._prepare_refine_job(
                    tmp, params, "srckey", reader, frame, base, None,
                    64, 64, "")
                self.assertIsNotNone(job)
                jobs.append(job)
            original = roto_refine.run_runner
            roto_refine.run_runner = fake_runner
            try:
                stats = roto_nodes._run_refine_jobs(
                    jobs, params, "model-path", "", 64, 64)
                # 第二轮同指纹应全命中缓存，不再调 runner。
                jobs2 = [roto_nodes._prepare_refine_job(
                    tmp, params, "srckey", reader, f, base, None,
                    64, 64, "") for f in range(3)]
                stats2 = roto_nodes._run_refine_jobs(
                    jobs2, params, "model-path", "", 64, 64)
            finally:
                roto_refine.run_runner = original
                reader.close()
            self.assertEqual(len(calls), 1)          # 一次批量调用
            self.assertEqual(len(calls[0][1]["batch"]), 3)
            self.assertEqual(stats["model_loads"], 1)
            self.assertEqual(stats2["cache_hits"], 3)
            self.assertEqual(stats2["computed"], 0)
            for a, b in zip(jobs, jobs2):
                self.assertTrue(np.allclose(a["merged"], b["merged"]))

    def test_refine_preview_bridge_method(self):
        from PIL import Image

        def fake_runner(module, payload, expected_frames=None,
                        expected_size=None):
            for item in payload["batch"]:
                alpha = np.zeros((64, 64), np.uint8)
                alpha[16:48, 16:48] = 255
                alpha[16:48, 14:16] = 128     # 轮廓外软边（飞发）
                Image.fromarray(alpha, "L").save(item["out"])
            return {"ok": True, "load_ms": 50.0, "infer_ms": [5.0],
                    "model_loads": 1}

        with tempfile.TemporaryDirectory() as tmp:
            for i in range(3):
                img = np.zeros((64, 64, 3), np.uint8)
                img[..., 1] = 200
                Image.fromarray(img, "RGB").save(
                    os.path.join(tmp, "frame_%04d.png" % i))
            base_path = os.path.join(tmp, "base.png")
            base = np.zeros((64, 64), np.uint8)
            base[16:48, 16:48] = 255
            Image.fromarray(base, "L").save(base_path)
            params = self._params(tmp)
            params.update({"frame_idx": 1, "base_mask_path": base_path,
                           "refine_enable": True})
            original_runner = roto_refine.run_runner
            original_model = roto_nodes._refine_model
            roto_refine.run_runner = fake_runner
            roto_nodes._refine_model = lambda p: ({"family": ""}, "mp")
            try:
                out = roto_nodes.do_roto_refine_preview(params)
                out2 = roto_nodes.do_roto_refine_preview(params)
            finally:
                roto_refine.run_runner = original_runner
                roto_nodes._refine_model = original_model
            self.assertTrue(os.path.isfile(out["mask"]))
            self.assertTrue(os.path.isfile(out["fg"]))
            self.assertGreater(out["soft_pixels"], 0)
            self.assertFalse(out["cache_hit"])
            self.assertTrue(out2["cache_hit"])   # 整段跑将命中同一缓存


class TestPost(unittest.TestCase):
    def _alpha(self):
        a = np.zeros((64, 64), dtype=np.float32)
        a[16:48, 16:48] = 1.0
        return a

    def test_shift_edge_direction(self):
        a = self._alpha()
        self.assertGreater((shift_alpha(a, 4) > 0.5).sum(),
                           (a > 0.5).sum())
        self.assertLess((shift_alpha(a, -4) > 0.5).sum(),
                        (a > 0.5).sum())
        self.assertTrue(np.array_equal(shift_alpha(a, 0), a))

    def test_feather_only_edge_band(self):
        a = self._alpha()
        f = feather_alpha(a, 4)
        self.assertEqual(float(f[32, 32]), 1.0)
        self.assertEqual(float(f[0, 0]), 0.0)
        self.assertTrue(((f > 0.03) & (f < 0.97)).any())

    def test_contrast(self):
        a = np.array([[0.25, 0.75]], dtype=np.float32)
        c = contrast_alpha(a, 2.0)
        self.assertLess(float(c[0, 0]), 0.25)
        self.assertGreater(float(c[0, 1]), 0.75)
        self.assertTrue(np.allclose(contrast_alpha(a, 1.0), a))
        ends = contrast_alpha(np.array([[0.0, 1.0]], dtype=np.float32), 0.5)
        self.assertEqual(float(ends[0, 0]), 0.0)
        self.assertEqual(float(ends[0, 1]), 1.0)

    def test_reduce_chatter_groups_not_mixed(self):
        a0 = np.zeros((8, 8), dtype=np.float32)
        a1 = np.ones((8, 8), dtype=np.float32)
        same = reduce_chatter({0: a0, 1: a1}, {0: ("s", False),
                                                1: ("s", False)}, 0.5)
        self.assertGreater(float(same[0].mean()), 0.0)
        diff = reduce_chatter({0: a0, 1: a1}, {0: ("a", False),
                                                1: ("b", False)}, 0.5)
        self.assertEqual(float(diff[0].mean()), 0.0)
        self.assertEqual(float(diff[1].mean()), 1.0)


class TestNarrowBandMerge(unittest.TestCase):
    def _scene(self):
        base = np.zeros((64, 64), dtype=np.float32)
        base[16:48, 16:48] = 1.0          # 实心主体
        vit = np.full((64, 64), 0.4, dtype=np.float32)  # ViTMatte 整片发灰
        vit[20:24, 8:16] = 0.6            # 轮廓外飞发丝
        region = np.zeros((64, 64), dtype=bool)
        region[8:56, 8:56] = True         # 精修笔区域
        return base, vit, region

    def test_deep_interior_stays_solid(self):
        base, vit, region = self._scene()
        merged = narrow_band_merge(base, vit, region, 8)
        self.assertEqual(float(merged[32, 32]), 1.0)   # 马尾不再发灰
        self.assertGreater(float(merged[20, 17]), 0.39)  # 边缘带用精修值
        self.assertLess(float(merged[20, 17]), 0.45)

    def test_flyaway_outside_contour_kept(self):
        base, vit, region = self._scene()
        merged = narrow_band_merge(base, vit, region, 8)
        self.assertGreater(float(merged[21, 12]), 0.5)  # 飞发丝保住

    def test_outside_region_untouched_and_band_zero(self):
        base, vit, region = self._scene()
        merged = narrow_band_merge(base, vit, region, 0)
        self.assertEqual(float(merged[32, 32]), 1.0)
        self.assertEqual(float(merged[2, 2]), 0.0)     # 区域外不动
        self.assertGreater(float(merged[21, 12]), 0.5)  # 带宽 0 仍补轮廓外

    def test_wider_band_reaches_deeper(self):
        base, vit, region = self._scene()
        narrow = narrow_band_merge(base, vit, region, 2)
        wide = narrow_band_merge(base, vit, region, 20)
        self.assertEqual(float(narrow[32, 24]), 1.0)
        self.assertLess(float(wide[32, 24]), 0.6)


class TestDespill(unittest.TestCase):
    def _scene(self):
        alpha = np.zeros((64, 64), dtype=np.float32)
        alpha[16:48, 16:48] = 1.0
        rgb = np.zeros((64, 64, 3), dtype=np.float32)
        rgb[..., 0] = 0.2
        rgb[..., 1] = 0.9   # 全图绿溢（含高 alpha 边缘与深内部绿衣）
        rgb[..., 2] = 0.2
        return rgb, alpha

    def test_high_alpha_edge_suppressed(self):
        rgb, alpha = self._scene()
        out = despill_rgb(rgb, alpha, True, 100, 12)
        # 旧公式 alpha=1 权重为 0 压不到；新公式边缘带全压。
        self.assertLessEqual(float(out[32, 17, 1]), 0.25)

    def test_deep_interior_green_preserved(self):
        rgb, alpha = self._scene()
        out = despill_rgb(rgb, alpha, True, 100, 12)
        self.assertGreater(float(out[32, 32, 1]), 0.8)  # 绿衣内部不动

    def test_soft_pixel_far_from_edge_suppressed(self):
        rgb, alpha = self._scene()
        alpha[32, 32] = 0.5
        out = despill_rgb(rgb, alpha, True, 100, 4)
        self.assertLess(float(out[32, 32, 1]), 0.5)

    def test_disabled_and_zero_strength_unchanged(self):
        rgb, alpha = self._scene()
        self.assertTrue(np.array_equal(
            despill_rgb(rgb, alpha, False, 100, 12), rgb))
        self.assertTrue(np.array_equal(
            despill_rgb(rgb, alpha, True, 0, 12), rgb))

    def test_default_strength_reduces_spill(self):
        rgb, alpha = self._scene()
        out = despill_rgb(rgb, alpha, True, 85, 12)
        self.assertLess(float(out[32, 16, 1]), 0.35)


class TestFreeze(unittest.TestCase):
    def test_freeze_unfreeze_roundtrip(self):
        from PIL import Image
        with tempfile.TemporaryDirectory() as tmp:
            for i in range(3):
                Image.fromarray(np.full((8, 8), 200, np.uint8), "L").save(
                    os.path.join(tmp, "alpha_%04d.png" % i))
                Image.fromarray(np.zeros((8, 8, 4), np.uint8), "RGBA").save(
                    os.path.join(tmp, "fg_%04d.png" % i))
            frozen = freeze_sequence({"out_dir": tmp, "frame_count": 3},
                                     "fp-test")
            self.assertEqual(len(frozen["alpha_files"]), 3)
            manifest = read_frozen_manifest(tmp)
            self.assertTrue(manifest)
            self.assertTrue(clear_frozen(tmp))
            self.assertFalse(os.path.isdir(os.path.join(tmp, "frozen")))
            self.assertFalse(clear_frozen(tmp))


class TestRefineErase(unittest.TestCase):
    def test_erase_subtracts_refine_region(self):
        strokes = parse_strokes([
            stroke("s1", frame=0, kind="refine", radius=20,
                   points=((50, 50), (150, 50))),
            stroke("s2", frame=0, kind="refine_erase", radius=20,
                   points=((50, 50), (90, 50))),
        ])
        overlay = make_refine_overlay(strokes, 200, 100)
        region = overlay[..., 3] > 40
        self.assertFalse(region[50, 60])   # 擦掉的左段不再精修
        self.assertTrue(region[50, 140])   # 没擦的右段保留

    def test_erase_all_returns_base_without_model(self):
        strokes = parse_strokes([
            stroke("s1", frame=0, kind="refine", radius=20,
                   points=((50, 50), (150, 50))),
            stroke("s2", frame=0, kind="refine_erase", radius=30,
                   points=((40, 50), (160, 50))),
        ])
        base = np.zeros((100, 200), np.float32)
        base[20:80, 60:140] = 1.0

        class Reader:
            def rgb(self, frame):
                return np.zeros((100, 200, 3), np.uint8)
        params = {"strokes": strokes, "refine_model": "vitmatte_base_hf",
                  "trimap_erode": 10, "trimap_dilate": 10,
                  "refine_band": 6}
        with tempfile.TemporaryDirectory() as tmp:
            job = roto_refine._prepare_refine_job(
                tmp, params, "src", Reader(), 0, base, None, 200, 100, "")
        self.assertIsNotNone(job)
        self.assertTrue(job.get("erased_all"))
        self.assertTrue(np.array_equal(job["merged"], base))


class TestFreezeDecoupled(unittest.TestCase):
    def _setup(self, tmp, count=3):
        from PIL import Image
        frames = list(range(count))
        alphas, rgbs = {}, {}
        for i in frames:
            a = np.zeros((64, 64), np.float32)
            a[16:48, 16:48] = 1.0
            alphas[i] = a
            rgb = np.zeros((64, 64, 3), np.float32)
            rgb[..., 1] = 0.9  # 绿溢
            rgbs[i] = rgb
            Image.fromarray((a * 255).astype(np.uint8), "L").save(
                os.path.join(tmp, "alpha_%04d.png" % i))
            Image.fromarray(np.zeros((64, 64, 4), np.uint8), "RGBA").save(
                os.path.join(tmp, "fg_%04d.png" % i))
        write_base_sequence(tmp, frames, rgbs, alphas)
        return frames

    def test_post_change_after_freeze_without_repropagate(self):
        from PIL import Image
        with tempfile.TemporaryDirectory() as tmp:
            self._setup(tmp)
            params = {"out_dir": tmp, "frame_count": 3, "feather": 0,
                      "despill": True, "despill_strength": 85}
            frozen = freeze_sequence(params, "fp", seg_fingerprint="seg1",
                                     groups=[[0, False]] * 3)
            self.assertEqual(frozen["version"], 2)
            before = np.asarray(Image.open(
                os.path.join(tmp, "frozen", "alpha_0000.png")))
            out = apply_frozen_post(
                dict(params, feather=8), "seg1")
            self.assertTrue(out["applied"])
            self.assertFalse(out["propagated"])
            after = np.asarray(Image.open(
                os.path.join(tmp, "frozen", "alpha_0000.png")))
            self.assertFalse(np.array_equal(before, after))
            # 软边出现（羽化生效），实心内部仍实心
            self.assertTrue(((after > 10) & (after < 245)).any())
            self.assertEqual(int(after[32, 32]), 255)
            # 同参数再套：不变、不重写
            again = apply_frozen_post(dict(params, feather=8), "seg1")
            self.assertFalse(again["applied"])
            self.assertTrue(again["unchanged"])

    def test_seg_change_rejected_and_legacy_v1_explained(self):
        with tempfile.TemporaryDirectory() as tmp:
            self._setup(tmp)
            params = {"out_dir": tmp, "frame_count": 3}
            freeze_sequence(params, "fp", seg_fingerprint="seg1")
            with self.assertRaises(BridgeError):
                apply_frozen_post(dict(params, feather=4), "seg2")
        with tempfile.TemporaryDirectory() as tmp:
            # 旧版冻结：没有基础序列 → v1，改后处理明说不套用
            from PIL import Image
            for i in range(2):
                Image.fromarray(np.full((8, 8), 200, np.uint8), "L").save(
                    os.path.join(tmp, "alpha_%04d.png" % i))
                Image.fromarray(np.zeros((8, 8, 4), np.uint8),
                                "RGBA").save(
                    os.path.join(tmp, "fg_%04d.png" % i))
            frozen = freeze_sequence({"out_dir": tmp, "frame_count": 2},
                                     "fp-old")
            self.assertEqual(frozen["version"], 1)
            with self.assertRaises(BridgeError) as ctx:
                apply_frozen_post({"out_dir": tmp, "feather": 4}, "seg")
            self.assertIn("旧版冻结", str(ctx.exception))

    def test_seg_fingerprint_excludes_post(self):
        base = {"strokes": [], "model": "sam2.1_hiera_base_plus",
                "feather": 0, "despill_strength": 85}
        changed_post = dict(base, feather=12, despill_strength=0,
                            contrast=2.0, shift_edge=3,
                            reduce_chatter=0.5)
        self.assertEqual(roto_nodes._seg_fingerprint(base),
                         roto_nodes._seg_fingerprint(changed_post))
        changed_seg = dict(base, strokes=[stroke()])
        self.assertNotEqual(roto_nodes._seg_fingerprint(base),
                            roto_nodes._seg_fingerprint(changed_seg))
        self.assertEqual(post_params({})["despill_strength"], 85)


class TestBridgeBoundaries(unittest.TestCase):
    def _frame_dir(self, tmp, count=3):
        from PIL import Image
        for i in range(count):
            Image.fromarray(np.zeros((32, 32, 3), np.uint8), "RGB").save(
                os.path.join(tmp, "frame_%04d.png" % i))
        return tmp

    def test_no_strokes_rejected(self):
        with tempfile.TemporaryDirectory() as tmp:
            self._frame_dir(tmp)
            with self.assertRaises(BridgeError):
                roto_nodes.do_roto_brush(
                    {"out_dir": tmp, "frame_dir": tmp, "strokes": []})

    def test_bg_only_preview_rejected(self):
        with tempfile.TemporaryDirectory() as tmp:
            self._frame_dir(tmp)
            with self.assertRaises(BridgeError):
                roto_nodes.do_roto_preview(
                    {"out_dir": tmp, "frame_dir": tmp, "frame_idx": 1,
                     "strokes": [stroke(frame=1, kind="bg",
                                        points=((5, 5), (9, 9)))]})

    def test_freeze_without_result_rejected(self):
        with tempfile.TemporaryDirectory() as tmp:
            with self.assertRaises(BridgeError):
                roto_nodes.do_roto_freeze({"out_dir": tmp})

    def test_model_aliases(self):
        self.assertEqual(normalize_model("matanyone"), "matanyone2")
        self.assertEqual(normalize_model("sam3"), "sam3.1")
        self.assertEqual(normalize_model(None), "sam2.1_hiera_base_plus")
        with self.assertRaises(BridgeError):
            normalize_model("no-such-model")



class TestQueryWhitelistContract(unittest.TestCase):
    """界面走 sendQueryRequest 的 roto 方法必须在 C++ 查询白名单里。

    2026-12-18 GUI 实测抓到：rotoBrushRefinePreview 只注册了 Python
    桥、C++ kQueries 漏加，界面精修笔松手直接报「预览未发出」，
    桥级单测全过也发现不了。钉住三处名单一致。
    """

    def test_roto_query_methods_whitelisted_in_cpp(self):
        root = os.path.join(os.path.dirname(__file__), "..")
        with open(os.path.join(
                root, "ui_runtime", "cpp", "runtime",
                "mattebox_bridge_client.cpp"), encoding="utf-8") as fh:
            cpp = fh.read()
        with open(os.path.join(root, "bridge", "mattebox_bridge.py"),
                  encoding="utf-8") as fh:
            bridge = fh.read()
        for method in ("rotoBrushPreview", "rotoBrushRefinePreview",
                       "rotoBrushUnfreeze", "rotoBrushApplyPost"):
            self.assertIn('QStringLiteral("%s")' % method, cpp, method)
            self.assertIn('"%s"' % method, bridge, method)


class TestNoUndefinedNames(unittest.TestCase):
    """拆文件漏 import 的 NameError 只有真跑才爆，桥级 mock 测不出。

    2026-12-18 GUI 实测连抓三处：roto_refine 漏 require_module/
    require_model、roto_segments 漏 PREVIEW_MODEL_FOR/strokes_at。
    用 AST 静态扫 roto 桥文件，未定义名直接红。
    """

    def test_roto_bridge_files_have_no_undefined_names(self):
        import ast
        import builtins
        root = os.path.join(os.path.dirname(__file__), "..", "bridge")
        for name in ("roto_nodes", "roto_refine", "roto_segments",
                     "roto_strokes", "roto_post"):
            with open(os.path.join(root, name + ".py"),
                      encoding="utf-8") as fh:
                tree = ast.parse(fh.read())
            defined = set(dir(builtins))
            for node in ast.walk(tree):
                if isinstance(node, (ast.FunctionDef, ast.AsyncFunctionDef,
                                     ast.ClassDef)):
                    defined.add(node.name)
                elif isinstance(node, ast.Import):
                    for alias in node.names:
                        defined.add((alias.asname or alias.name).split(".")[0])
                elif isinstance(node, ast.ImportFrom):
                    for alias in node.names:
                        defined.add(alias.asname or alias.name)
                elif isinstance(node, ast.arg):
                    defined.add(node.arg)
                elif isinstance(node, ast.Name) and isinstance(
                        node.ctx, ast.Store):
                    defined.add(node.id)
                elif isinstance(node, ast.ExceptHandler) and node.name:
                    defined.add(node.name)
            used = {node.id for node in ast.walk(tree)
                    if isinstance(node, ast.Name)
                    and isinstance(node.ctx, ast.Load)}
            self.assertEqual(sorted(used - defined), [], name)


if __name__ == "__main__":
    unittest.main()
