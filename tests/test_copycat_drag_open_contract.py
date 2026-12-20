# -*- coding: utf-8 -*-
"""CopyCat 打开模型路径 + 拖训练节点填模型契约测试
（2026-12-19 Hashimoto 提出）。

1. 训练节点「选数据目录」右边「打开模型路径」按钮：
   资源管理器打开数据目录，目录不存在先创建再打开，
   创建失败中文提示，不点了没反应。
2. 拖样本训练节点到样本推理节点/其模型路径框：自动找
   数据目录下最新 *_latest.mbcat 填推理模型路径并重算
   单帧；找不到中文提示且不改原路径；多个取最新修改
   并在状态栏说明。普通拖节点移动/多选/Shift 抽出
   不误触发（落点判定钉在这里，界面行为人工验收）。
"""
import os
import unittest

ROOT = os.path.join(os.path.dirname(__file__), "..")


def read(*parts):
    with open(os.path.join(ROOT, *parts), encoding="utf-8") as fh:
        return fh.read()


NODES = ("ui_runtime", "cpp", "ui", "nodes")


class TestOpenModelPathButton(unittest.TestCase):
    def test_button_next_to_pick_data_dir(self):
        src = read(*NODES, "node_param_panel.cpp")
        pick = src.index('addPick(QStringLiteral("选数据目录")')
        block = src[pick:pick + 1600]
        self.assertIn("打开模型路径", block)
        self.assertIn("copycatOpenDataDirRequested", block)

    def test_workspace_opens_creates_or_reports(self):
        src = read(*NODES, "node_workspace_copycat.cpp")
        self.assertIn("onCopycatOpenDataDir", src)
        self.assertIn("QDesktopServices::openUrl", src)
        self.assertIn("mkpath", src)  # 不存在先创建再打开
        self.assertIn("已创建并在资源管理器打开", src)
        self.assertIn("创建不了", src)  # 失败中文提示

    def test_signal_wired(self):
        panel_h = read(*NODES, "node_param_panel.h")
        self.assertIn("copycatOpenDataDirRequested", panel_h)
        workspace = read(*NODES, "node_workspace_copycat.cpp")
        self.assertIn("onCopycatOpenDataDir", workspace)


class TestDragTrainNodeToInference(unittest.TestCase):
    def test_canvas_drop_target_judgement(self):
        src = read(*NODES, "node_canvas_input.cpp")
        self.assertIn("copycatDropTargetAt", src)
        # 只认单选拖一个训练节点，Shift 抽出不算投放。
        self.assertIn("m_selection.size() != 1", src)
        self.assertIn("m_shiftExtracted", src)
        self.assertIn('QStringLiteral("copycatTrain")', src)
        self.assertIn('QStringLiteral("copycatInference")', src)
        # 微调位置（<=12 屏幕像素）不算投放，防误触发。
        self.assertIn("> 12", src)
        # 投放后训练节点还原原位，不是挪到推理节点上。
        self.assertIn("copycatTrainDropped", src)
        self.assertIn("m_dragNodeStarts", src)

    def test_path_box_target_registered(self):
        panel = read(*NODES, "node_param_panel.cpp")
        self.assertIn("m_modelFileEdit = edit", panel)
        self.assertIn("inferenceModelFileDropTarget", panel)
        workspace = read(*NODES, "node_workspace_copycat.cpp")
        self.assertIn("setModelFileDropTarget", workspace)
        self.assertIn("onCopycatTrainDropped", workspace)

    def test_workspace_finds_latest_or_reports(self):
        src = read(*NODES, "node_workspace_copycat.cpp")
        self.assertIn("onCopycatTrainDropped", src)
        self.assertIn('QStringLiteral("_latest.mbcat")', src)
        self.assertIn("lastModified()", src)  # 多个取最新修改
        self.assertIn("已取最新", src)  # 状态栏说明填的哪个
        self.assertIn("还没训出模型", src)  # 找不到中文提示
        self.assertIn("模型路径没改", src)  # 不改原路径
        self.assertIn('QStringLiteral("model_file")', src)
        # 拖到路径框时面板已显示推理节点，填完强制刷新，
        # 路径框文字不能停在旧路径。
        self.assertIn("m_paramPanel->refresh()", src)

    def test_panel_stays_on_inference_during_drag(self):
        # 按下训练节点不能立刻把推理路径框顶掉：选中信号
        # 暂缓到松手，拖到路径框才有落点。
        src = read(*NODES, "node_canvas_input.cpp")
        self.assertIn("m_deferSelectionEmit = true", src)
        self.assertIn("flushDeferredSelection", src)
        canvas = read(*NODES, "node_canvas.cpp")
        self.assertIn("flushDeferredSelection", canvas)

    def test_drop_highlight_painted(self):
        src = read(*NODES, "node_canvas_paint.cpp")
        self.assertIn("m_copycatDropTarget", src)


if __name__ == "__main__":
    unittest.main()
