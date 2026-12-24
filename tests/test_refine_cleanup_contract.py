# -*- coding: utf-8 -*-
"""2026-12-21 精修清理契约（2026-12-22 精修加 PixelMatte HiDream-8B FP8）：
精修 ViTMatte-B + PixelMatte PRX-7B + HiDream-8B FP8，
单图模型归「参考单帧抠图」，已移除模型不出现在目录/下拉，
旧工程选已挪走/已移除模型明确报错不静默换。"""
import os
import sys
import unittest

ROOT = os.path.join(os.path.dirname(__file__), "..")
sys.path.insert(0, os.path.join(ROOT, "bridge"))


def read(*parts):
    with open(os.path.join(ROOT, *parts), encoding="utf-8") as fh:
        return fh.read()


class TestRefineCleanup(unittest.TestCase):
    def test_refine_dropdown_only_three_models(self):
        from models_catalog import MODELS
        refine = [m["id"] for m in MODELS
                  if "refine" in (m.get("nodes") or [])]
        self.assertEqual(sorted(refine),
                         ["pixelmatte_hidream8b", "pixelmatte_prx7b",
                          "vitmatte_base_hf"])

    def test_ref_frame_node_models(self):
        from models_catalog import MODELS
        ref = [m["id"] for m in MODELS
               if "refFrame" in (m.get("nodes") or [])]
        self.assertEqual(sorted(ref), ["auto_birefnet", "auto_birefnet_hr",
                                       "auto_lucida"])

    def test_removed_models_not_in_catalog(self):
        from models_catalog import by_id
        self.assertIsNone(by_id("sdmatte"))
        self.assertIsNone(by_id("sdmatte_plus"))

    def test_old_project_moved_model_errors(self):
        import matte_tasks
        from common import BridgeError
        for model_id in ("birefnet_hf", "lucida", "sdmatte_plus",
                         "vitmatte_small"):
            with self.assertRaises(BridgeError) as ctx:
                matte_tasks.do_vitmatte_refine({"model": model_id})
            self.assertEqual(ctx.exception.code, "MODEL_UNSUPPORTED")
            self.assertIn("不会", ctx.exception.message)

    def test_ref_frame_registered_everywhere(self):
        from project_io import KNOWN_NODE_TYPES, NODE_PORTS
        self.assertIn("refFrame", KNOWN_NODE_TYPES)
        self.assertEqual(NODE_PORTS["refFrame"],
                         ({"image", "effect_mask"}, {"fg", "alpha"}))
        types = read("ui_runtime", "cpp", "ui", "nodes", "node_types.h")
        self.assertIn("参考单帧抠图", types)
        runner = read("modules", "modelzoo", "runner.py")
        self.assertIn('"pixelmatte_prx7b": ("pixelmatte", "run")', runner)
        self.assertIn('"pixelmatte_hidream8b": ("pixelmatte", "run")',
                      runner)


if __name__ == "__main__":
    unittest.main()
