# -*- coding: utf-8 -*-
"""粗选「蒙版叠加」恢复契约测试（2026-12-19）。

用户报：点选后有叠加颜色，点到别的节点再回来就没了。根因是换节点
clearPointPreview 清掉预览遮罩，回来时没人重新触发点选预览。
钉住接线：切回粗选（viewNode）、拨开叠加开关、切视图、切帧、
播放停下后 planNodePreview，都必须走 restoreSelectMaskOverlay；
恢复逻辑本身必须守住：播放中不算、叠加关着不算、正式结果直接画
不重算、没提示点的帧不贴旧遮罩、preview_on_click 关着不重算。
"""
import os
import unittest

ROOT = os.path.join(os.path.dirname(__file__), "..")


def read(*parts):
    with open(os.path.join(ROOT, *parts), encoding="utf-8") as fh:
        return fh.read()


def function_body(source, signature):
    start = source.index(signature)
    nxt = source.find("\nvoid NodeWorkspace::", start + len(signature))
    return source[start:] if nxt < 0 else source[start:nxt]


class TestMaskTintRestoreWiring(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.ws = read("ui_runtime", "cpp", "ui", "nodes",
                      "node_workspace.cpp")
        cls.tools = read("ui_runtime", "cpp", "ui", "nodes",
                         "node_workspace_tools.cpp")
        cls.preview = read("ui_runtime", "cpp", "ui", "nodes",
                           "node_workspace_preview.cpp")

    def test_view_node_restores_overlay(self):
        body = function_body(self.ws, "void NodeWorkspace::viewNode")
        self.assertIn("restoreSelectMaskOverlay()", body)

    def test_toggle_and_view_change_restore_overlay(self):
        self.assertIn("maskTintChanged", self.ws)
        toggle = self.ws[self.ws.index("maskTintChanged"):]
        self.assertIn("restoreSelectMaskOverlay()",
                      toggle[:toggle.index("maskTintStyleChanged")])
        view = self.ws[self.ws.index("viewChanged"):]
        self.assertIn("restoreSelectMaskOverlay()",
                      view[:view.index("toolActivated")])

    def test_frame_change_restores_overlay(self):
        body = function_body(self.ws, "void NodeWorkspace::onFrameChanged")
        self.assertIn("restoreSelectMaskOverlay()", body)

    def test_playback_stop_restores_via_plan(self):
        body = function_body(self.preview,
                             "void NodeWorkspace::planNodePreview")
        self.assertIn("restoreSelectMaskOverlay()", body)

    def test_restore_guards(self):
        body = function_body(
            self.tools, "void NodeWorkspace::restoreSelectMaskOverlay")
        # 播放中不逐帧触发 SAM 预览
        self.assertIn("isPlaying()", body)
        # 原片视图叠加关着不算
        self.assertIn("maskTintEnabled()", body)
        # 点选即时预览关着不重算
        self.assertIn("preview_on_click", body)
        # 当前帧预览还在不重算
        self.assertIn("m_previewFrame == frame", body)
        # 正式结果（Done）直接画，不无谓重算
        self.assertIn("NodeState::Done", body)
        self.assertIn("QFileInfo::exists(formal)", body)
        # 没提示点的帧不贴旧遮罩、不空算
        self.assertIn("if (!hasPrompt)", body)
        # 真正恢复走既有点选预览通道
        self.assertIn("schedulePointPreview()", body)


if __name__ == "__main__":
    unittest.main()
