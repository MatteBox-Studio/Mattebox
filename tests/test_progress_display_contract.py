# -*- coding: utf-8 -*-
"""状态栏进度体验契约（2026-12-23 Hashimoto）：
1) 已用/预计剩余/总耗时格式几H几M几S，不再 04:28 / 1:44:28；
2) 已用每秒持续走（UI 1 秒心跳，不等桥稀疏事件）；
3) 百分比在真实进度点之间平滑推进，封顶不越过推断的下一
   真实里程碑，真实事件到达对齐，单调不回退。

纯逻辑在 ui/nodes/progress_display.h（无 Qt 依赖）：有 C++ 编译器
时真编译跑断言，没有则退到源码契约检查并明说跳过。
"""
import os
import shutil
import subprocess
import tempfile
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
CODE = os.path.dirname(HERE)
HEADER = os.path.join(CODE, "ui_runtime", "cpp", "ui", "nodes",
                      "progress_display.h")

CPP_TEST = r"""
#include "progress_display.h"
#include <cassert>
#include <cmath>
#include <iostream>
using namespace mattebox::nodes::progress_display;
bool near(double a, double b) { return std::abs(a - b) < 1e-9; }
int main() {
    // 格式边界
    assert(formatDurationMs(0) == "0S");
    assert(formatDurationMs(45000) == "45S");
    assert(formatDurationMs(268000) == "4M28S");
    assert(formatDurationMs(6268000) == "1H44M28S");
    assert(formatDurationMs(90000000LL) == "25H0M0S");
    assert(formatDurationMs(3599600) == "1H0M0S");
    // 整数百分比向下取整，100 只在真实到 100
    assert(displayPercentInt(7.99) == 7);
    assert(displayPercentInt(99.99) == 99);
    assert(displayPercentInt(100) == 100);
    // 块级稀疏事件：4% 后平滑逼近但不越过推断里程碑 8%
    ProgressInterpolator p;
    p.observe(0, 0, 0, 162);
    assert(p.displayAt(60000) < 1.0);
    p.observe(4, 80000, 6, 162);
    double prev = p.displayAt(80000);
    for (long long t = 81000; t <= 300000; t += 1000) {
        double d = p.displayAt(t);
        assert(d >= prev);   // 单调
        assert(d < 8.0);     // 封顶不越里程碑
        prev = d;
    }
    assert(prev > 7.9);      // 确实在平滑推进，不是卡住
    p.observe(8, 300000, 13, 162);
    assert(near(p.displayAt(300000), 8));  // 真实事件对齐
    // 上一步间隔 220s/增量 4：半程约 10%
    assert(std::abs(p.displayAt(410000) - 10.0) < 0.2);
    assert(p.displayAt(900000) < 12.0);
    p.observe(100, 1000000, 162, 162);
    assert(near(p.displayAt(1000000), 100));
    // 阶段重置重新锚定
    p.observe(10, 1100000, 1, 10);
    assert(near(p.displayAt(1100000), 10));
    // 无步长信息不编造进度
    ProgressInterpolator q;
    q.observe(0, 0, 0, 0);
    assert(near(q.displayAt(120000), 0));
    std::cout << "all ok\n";
}
"""


def read(*parts):
    with open(os.path.join(CODE, *parts), encoding="utf-8") as f:
        return f.read()


class TestProgressDisplayLogic(unittest.TestCase):
    def test_pure_logic_compiled(self):
        compiler = shutil.which("g++") or shutil.which("clang++")
        if not compiler:
            self.skipTest("无 g++/clang++，纯逻辑编译断言跳过"
                          "（源码契约仍查）")
        with tempfile.TemporaryDirectory() as tmp:
            src = os.path.join(tmp, "t.cpp")
            exe = os.path.join(tmp, "t")
            with open(src, "w", encoding="utf-8") as f:
                f.write(CPP_TEST)
            subprocess.run(
                [compiler, "-std=c++17", "-Wall", "-Wextra",
                 "-I" + os.path.dirname(HEADER), src, "-o", exe],
                check=True, capture_output=True, text=True)
            out = subprocess.run([exe], check=True, capture_output=True,
                                 text=True)
            self.assertIn("all ok", out.stdout)


class TestProgressWiring(unittest.TestCase):
    def test_format_unified_hms(self):
        header = read("ui_runtime", "cpp", "ui", "nodes",
                      "progress_display.h")
        for token in ('"H"', '"M"', '"S"', "formatDurationMs"):
            self.assertIn(token, header)
        runner = read("ui_runtime", "cpp", "ui", "nodes",
                      "node_runner.cpp")
        # 已用/预计剩余/总耗时统一走 formatDuration -> formatDurationMs
        self.assertIn("progress_display::formatDurationMs", runner)
        self.assertIn("预计剩余 %2", runner)
        self.assertIn("总耗时 %1", runner)
        # 旧冒号格式已移除
        self.assertNotIn('QStringLiteral("%1:%2")', runner)
        self.assertNotIn('QStringLiteral("%1:%2:%3")', runner)

    def test_heartbeat_one_second(self):
        runner = read("ui_runtime", "cpp", "ui", "nodes",
                      "node_runner.cpp")
        self.assertIn("m_progressHeartbeat.setInterval(1000)", runner)
        self.assertIn("onProgressHeartbeat", runner)
        self.assertIn("m_progressHeartbeat.start()", runner)
        self.assertIn("m_progressHeartbeat.stop()", runner)
        # 心跳用插值显示值并重算 timingSuffix（已用/ETA 每秒更新）
        self.assertIn("m_progressInterp.displayAt(runElapsedMs())",
                      runner)
        self.assertIn("emitProgressStatus(display)", runner)

    def test_real_events_anchor_interpolator(self):
        runner = read("ui_runtime", "cpp", "ui", "nodes",
                      "node_runner.cpp")
        self.assertIn("m_progressInterp.observe(percent, runElapsedMs()",
                      runner)
        header = read("ui_runtime", "cpp", "ui", "nodes",
                      "progress_display.h")
        self.assertIn("m_cap - 0.01", header)  # 封顶不越里程碑
        cmake = read("ui_runtime", "cpp", "CMakeLists.txt")
        self.assertIn("ui/nodes/progress_display.h", cmake)


if __name__ == "__main__":
    unittest.main()
