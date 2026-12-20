# -*- coding: utf-8 -*-
"""三条待改契约测试（2026-12-19 Hashimoto 批准）。

1. 样本推理模型路径拖拽：路径框 acceptLocalFileDrops +
   画布 dropEvent 命中 copycatInference 才填，非 .mbcat
   提示不乱填。
2. 添加节点快捷键 Ctrl+Space（Shift+Space 备用防输入法吞）。
3. 训练「保留检查点」开关默认关（桥清理行为在
   test_copycat.py 真训练覆盖，这里钉参数登记）。
"""
import os
import unittest

ROOT = os.path.join(os.path.dirname(__file__), "..")


def read(*parts):
    with open(os.path.join(ROOT, *parts), encoding="utf-8") as fh:
        return fh.read()


class TestModelFileDrop(unittest.TestCase):
    def test_param_panel_path_drop(self):
        src = read("ui_runtime", "cpp", "ui", "nodes",
                   "node_param_panel.cpp")
        self.assertIn("acceptLocalFileDrops", src)
        self.assertIn('QStringLiteral(".mbcat")', src)
        self.assertIn("不是 .mbcat 模型文件", src)
        self.assertIn("applyParam(key, path)", src)

    def test_canvas_drop_on_inference_node(self):
        src = read("ui_runtime", "cpp", "ui", "nodes",
                   "node_canvas_input.cpp")
        self.assertIn("void NodeCanvas::dropEvent", src)
        self.assertIn("copycatInference", src)
        self.assertIn('QStringLiteral("model_file")', src)
        canvas = read("ui_runtime", "cpp", "ui", "nodes",
                      "node_canvas.cpp")
        self.assertIn("setAcceptDrops(true)", canvas)


class TestAddNodeShortcut(unittest.TestCase):
    def test_ctrl_space_primary(self):
        src = read("ui_runtime", "cpp", "ui", "windows",
                   "mattebox_shortcuts.cpp")
        add = src.index('"add_tool"')
        block = src[add:add + 400]
        self.assertIn('"Ctrl+Space"', block)
        self.assertIn('"Shift+Space"', block)  # 备用键保留
        self.assertLess(block.index('"Ctrl+Space"'),
                        block.index('"Shift+Space"'))

    def test_no_other_ctrl_space(self):
        # Ctrl+Space 只登记给 add_tool，不与现有快捷键冲突。
        src = read("ui_runtime", "cpp", "ui", "windows",
                   "mattebox_shortcuts.cpp")
        self.assertEqual(src.count('"Ctrl+Space"'), 1)


class TestKeepCheckpointsParam(unittest.TestCase):
    def test_param_registered_default_off(self):
        src = read("ui_runtime", "cpp", "ui", "nodes",
                   "node_types_copycat.h")
        self.assertIn('"keep_checkpoints"', src)
        self.assertIn("保留检查点", src)
        block = src[src.index('"keep_checkpoints"'):]
        self.assertIn("false", block[:80])

    def test_bridge_reads_switch(self):
        src = read("bridge", "copycat_nodes.py")
        self.assertIn('"keep_checkpoints"', src)
        self.assertIn("已清理训练文件夹", src)
        common = read("bridge", "common.py")
        self.assertIn('"keep_checkpoints"', common)


if __name__ == "__main__":
    unittest.main()
