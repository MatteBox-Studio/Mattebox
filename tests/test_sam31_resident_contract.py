# -*- coding: utf-8 -*-
"""2026-12-20 SAM3.1 连打预览竞态 + 常驻会话复用回归。"""
import os
import unittest

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))


def read(*parts):
    with open(os.path.join(ROOT, *parts), encoding="utf-8") as fh:
        return fh.read()


class ResidentSessionTest(unittest.TestCase):
    def test_track_uses_resident_session_not_release(self):
        matte = read("bridge", "matte_tasks.py")
        self.assertIn("sam2_live.track(", matte)
        self.assertIn("模型已在显存，直接跟踪", matte)
        # 跟踪前不再无条件释放预览会话
        interval = matte.split("def _track_interval")[1].split("\ndef ")[0]
        self.assertNotIn("sam2_live.release()\n    _set_partial", interval)

    def test_session_track_command_and_progress(self):
        session = read("modules", "sam2", "session.py")
        self.assertIn("def track(self, req, emit)", session)
        self.assertIn('"event": "progress"', session)
        self.assertIn('"event": "phase"', session)
        live = read("bridge", "sam2_live.py")
        self.assertIn("def track(params", live)
        self.assertIn("session_resident", live)

    def test_detail_only_start_snaps_to_added_frame(self):
        sel = read("bridge", "selection_tracking.py")
        self.assertIn("detail_only 只贴补点帧作条件帧", sel)
        self.assertIn("payload['track_start'] = start", sel)

    def test_rapid_click_snapshot_recheck(self):
        cpp = read("ui_runtime", "cpp", "ui", "nodes",
                   "node_workspace.cpp")
        self.assertIn("previewSnapshot", cpp)
        self.assertIn("m_previewSentSnapshot", cpp)
        self.assertIn("stale", cpp)


if __name__ == "__main__":
    unittest.main()
