# -*- coding: utf-8 -*-
"""CorridorKey 2.0 进度并入契约：第一阶段占前 50%、逐帧出图占后
50%，整体单调不回退、终点 100%，阶段文案随 PROGRESS 上报。

背景（2026-12-23）：2.0 第一阶段整段预处理约 6 分半期间进度恒
0%，看起来像挂死。vendor runtime 三个循环加了可选 progress 回调，
ck2_runner._ProgressMapper 把两阶段映射到虚拟总量 2×帧数。
"""
import contextlib
import importlib.util
import io
import os
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
CODE = os.path.dirname(HERE)


def load_ck2_runner():
    path = os.path.join(CODE, "modules", "modelzoo", "ck2_runner.py")
    spec = importlib.util.spec_from_file_location("ck2_runner", path)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


def collect(mapper, actions):
    """跑 actions 并解析 stderr 的 PROGRESS 行 -> [(done,total,stage)]。"""
    buf = io.StringIO()
    with contextlib.redirect_stderr(buf):
        for action in actions:
            action(mapper)
    rows = []
    for line in buf.getvalue().splitlines():
        if line.startswith("PROGRESS "):
            parts = line.split()
            rows.append((int(parts[1]), int(parts[2]),
                         parts[4] if len(parts) > 4 else ""))
    return rows


class TestProgressMapper(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.ck2 = load_ck2_runner()

    def assert_monotonic_to_100(self, rows, total_frames):
        self.assertTrue(rows)
        dones = [r[0] for r in rows]
        self.assertEqual(dones, sorted(dones), "进度回退: %r" % rows)
        self.assertTrue(all(r[1] == 2 * total_frames for r in rows))
        self.assertEqual(rows[-1][0], 2 * total_frames, "终点不是 100%")

    def test_low_vram_two_phases_monotonic_to_100(self):
        # 低显存：RVM -> 基础模型 -> Hann 窗口 -> 逐帧出图，先后跑。
        total = 81
        actions = [lambda m: m.emit_initial()]
        for done in (8, 40, 81):
            actions.append(lambda m, d=done: m.stage1("rvm", d, total))
        for done in (4, 40, 81):
            actions.append(
                lambda m, d=done: m.stage1("foundations", d, total))
        for done in (1, 10, 20):
            actions.append(lambda m, d=done: m.stage1("stage1", d, 20))
        # 第一阶段跑完应正好到 50%（虚拟 T/2T），writer 还没开始。
        actions.append(lambda m: self.assertEqual(m._last_virtual, total))
        for done in (1, 40, 81):
            actions.append(lambda m, d=done: m.writer(d))
        actions.append(lambda m: m.finish())
        rows = collect(self.ck2._ProgressMapper(total), actions)
        self.assert_monotonic_to_100(rows, total)
        stages = [r[2] for r in rows]
        self.assertIn("预处理·RVM", stages)
        self.assertIn("预处理·基础模型", stages)
        self.assertIn("预处理·第一阶段", stages)
        self.assertEqual(stages[-1], "逐帧出图")
        # 第一阶段期间进度必须真的在走（不再恒 0%）。
        self.assertGreater(rows[3][0], 0)

    def test_absent_foundations_weight_redistributed(self):
        # 非低显存：无基础模型预处理，stage1 首次上报时判定缺席，
        # 权重摊给 RVM/Hann，第一阶段跑完仍正好 50%。
        total = 51
        actions = [lambda m: m.emit_initial(),
                   lambda m: m.stage1("rvm", total, total),
                   lambda m: m.stage1("stage1", 5, 10),
                   lambda m: m.stage1("stage1", 10, 10),
                   lambda m: self.assertEqual(m._last_virtual, total),
                   lambda m: m.writer(total),
                   lambda m: m.finish()]
        rows = collect(self.ck2._ProgressMapper(total), actions)
        self.assert_monotonic_to_100(rows, total)

    def test_interleaved_writer_never_goes_backwards(self):
        # 非低显存交错出帧：writer 在第一阶段中途就开始报，
        # 两项一起涨，单调且终点 100%。
        total = 40
        actions = [lambda m: m.emit_initial(),
                   lambda m: m.stage1("rvm", total, total)]
        for window in range(1, 11):
            actions.append(
                lambda m, w=window: m.stage1("stage1", w, 10))
            actions.append(
                lambda m, w=window: m.writer(min(total, w * 4)))
        actions.append(lambda m: m.finish())
        rows = collect(self.ck2._ProgressMapper(total), actions)
        self.assert_monotonic_to_100(rows, total)


class TestProgressWiring(unittest.TestCase):
    """接线契约：vendor 三个循环都报、桥转发 stage、界面认 stage。"""

    def read(self, *parts):
        with open(os.path.join(CODE, *parts), encoding="utf-8") as f:
            return f.read()

    def test_vendor_loops_report_progress(self):
        runtime = self.read("modules", "modelzoo", "ck2_vendor",
                            "corridorkey", "runtime.py")
        for stage in ('"rvm"', '"foundations"', '"stage1"'):
            self.assertIn("_report_progress(progress, %s" % stage, runtime)
        self.assertIn("progress=None", runtime)
        self.assertIn("vendored patch", runtime)

    def test_bridge_forwards_stage(self):
        task_control = self.read("bridge", "task_control.py")
        self.assertIn('detail = {"stage": parts[4]}', task_control)


if __name__ == "__main__":
    unittest.main()
