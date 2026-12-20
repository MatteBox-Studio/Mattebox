# -*- coding: utf-8 -*-
"""节点面板中键拖动平移契约测试（2026-12-19）。

用户报：节点面板中键不能拖动面板了。合成中键事件实测空画布/
节点上/工具条上都能平移，但旧代码有三条吞中键的路：
放置跟手时中键按下直接 return、拖动状态残留时中键被
「拖动中不打断」挡掉、按下事件被窗口激活/子控件吞掉后
移动事件再也进不了 Pan。钉住修复：中键按下优先于放置与
拖动状态；中键按住移动时若不在 Pan 且左键没按着，从移动
补进 Pan；放置跟手移动不挡 Pan 平移。
"""
import os
import unittest

ROOT = os.path.join(os.path.dirname(__file__), "..")


def read(*parts):
    with open(os.path.join(ROOT, *parts), encoding="utf-8") as fh:
        return fh.read()


class TestMiddleButtonPan(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.src = read("ui_runtime", "cpp", "ui", "nodes",
                       "node_canvas_input.cpp")
        press = cls.src.index("void NodeCanvas::mousePressEvent")
        move = cls.src.index("void NodeCanvas::mouseMoveEvent")
        release = cls.src.index("void NodeCanvas::mouseReleaseEvent")
        cls.press = cls.src[press:move]
        cls.move = cls.src[move:release]

    def test_middle_press_before_placement(self):
        self.assertLess(
            self.press.index("event->button() == Qt::MiddleButton"),
            self.press.index("if (!m_placementType.isEmpty())"))

    def test_middle_press_before_drag_guard(self):
        self.assertLess(
            self.press.index("event->button() == Qt::MiddleButton"),
            self.press.index("if (m_drag != DragMode::None)"))

    def test_middle_held_move_recovers_pan(self):
        self.assertIn("event->buttons().testFlag(Qt::MiddleButton)",
                      self.move)
        self.assertIn("m_drag != DragMode::Pan", self.move)
        self.assertIn("!event->buttons().testFlag(Qt::LeftButton)",
                      self.move)

    def test_placement_move_does_not_block_pan(self):
        self.assertIn(
            "if (!m_placementType.isEmpty() && m_drag != DragMode::Pan)",
            self.move)

    def test_pan_move_applies_delta(self):
        self.assertIn(
            "m_pan = m_panStart + (event->position() - m_dragStartWidget);",
            self.move)


if __name__ == "__main__":
    unittest.main()
