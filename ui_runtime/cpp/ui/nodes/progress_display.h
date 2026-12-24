#pragma once

// 状态栏进度显示的纯逻辑（无 Qt 依赖，可独立编译测试）：
// - 时长格式几H几M几S（Hashimoto 2026-12-23：04:28 这种看不明白）；
// - 桥进度事件稀疏（块级）时，在真实进度点之间平滑推进显示值，
//   但封顶在推断的下一个真实里程碑之前，不造假越过；真实事件
//   到达即对齐。显示值单调不回退（阶段重置除外，见 observe）。

#include <algorithm>
#include <cmath>
#include <string>

namespace mattebox::nodes::progress_display {

// 毫秒 -> "45S" / "4M28S" / "1H44M28S" / "25H0M0S"。
// 不足 1 小时不显示 H，不足 1 分钟只显示 S；四舍五入到秒。
inline std::string formatDurationMs(long long ms)
{
    const long long sec = (std::max<long long>)(0, (ms + 500) / 1000);
    const long long h = sec / 3600;
    const long long m = (sec % 3600) / 60;
    const long long s = sec % 60;
    if (h > 0)
        return std::to_string(h) + "H" + std::to_string(m) + "M"
            + std::to_string(s) + "S";
    if (m > 0)
        return std::to_string(m) + "M" + std::to_string(s) + "S";
    return std::to_string(s) + "S";
}

// 状态栏整数百分比：向下取整，100 只在真实进度到 100 时出现，
// 插值逼近里程碑（如 7.99%）不会提前显示成 8%。
inline int displayPercentInt(double percent)
{
    if (percent >= 100.0)
        return 100;
    return (std::max)(0, int(std::floor((std::max)(0.0, percent))));
}

class ProgressInterpolator {
public:
    void reset()
    {
        m_real = -1.0;
        m_display = 0.0;
        m_prevDelta = 0.0;
        m_prevIntervalMs = 0;
        m_lastRealElapsedMs = -1;
        m_cap = 100.0;
    }

    // 真实进度事件到达：对齐显示值，并推断下一个里程碑封顶。
    // frame/total 是桥报的帧计数（虚拟帧也算），用来推断下一步长；
    // 上一步的真实增量也作步长参考，取较大者（块级事件一步跨多帧）。
    void observe(double percent, long long elapsedMs, int frame, int total)
    {
        percent = std::clamp(percent, 0.0, 100.0);
        if (m_real >= 0.0 && percent + 0.001 < m_real) {
            // 阶段重置（如精修第二步进度从头报）：重新锚定，
            // 显示跟随真实值，不拿旧阶段的单调性卡住新阶段。
            m_prevDelta = 0.0;
            m_prevIntervalMs = 0;
            m_display = percent;
        } else if (m_real >= 0.0 && percent > m_real) {
            m_prevDelta = percent - m_real;
            if (m_lastRealElapsedMs >= 0 && elapsedMs > m_lastRealElapsedMs)
                m_prevIntervalMs = elapsedMs - m_lastRealElapsedMs;
        }
        m_real = percent;
        m_lastRealElapsedMs = elapsedMs;
        m_display = (std::max)(m_display, percent);
        if (percent >= 100.0) {
            m_display = 100.0;
            m_cap = 100.0;
            return;
        }
        double cap = percent;
        if (total > 1 && frame >= 0 && frame < total)
            cap = (std::max)(cap, double(frame + 1) * 100.0 / double(total));
        if (m_prevDelta > 0.0)
            cap = (std::max)(cap, percent + m_prevDelta);
        // 没有任何步长信息（第一个事件又无帧计数）时不插值，
        // 只靠已用时间心跳证明活着，不编造进度。
        m_cap = (std::min)(100.0, cap);
    }

    // 心跳时取显示值：从真实点向封顶线性推进，速率按上一步
    // 真实间隔估；无间隔参考时按整体平均速率估。封顶前停住，
    // 等真实事件对齐。elapsedMs 用扣除暂停的运行时间，暂停自动冻结。
    double displayAt(long long elapsedMs)
    {
        if (m_real < 0.0)
            return m_display;
        if (m_real >= 100.0 || m_cap <= m_real)
            return m_display = (std::max)(m_display, m_real);
        const long long dt = (std::max<long long>)(
            0, elapsedMs - m_lastRealElapsedMs);
        double expectedMs = double(m_prevIntervalMs);
        if (expectedMs <= 0.0 && m_real > 0.5 && m_lastRealElapsedMs > 0)
            expectedMs = double(m_lastRealElapsedMs) / m_real
                * (m_cap - m_real);
        if (expectedMs <= 0.0)
            return m_display;
        const double fraction = (std::min)(1.0, double(dt) / expectedMs);
        double target = m_real + (m_cap - m_real) * fraction;
        if (m_cap < 100.0)
            target = (std::min)(target, m_cap - 0.01);
        m_display = (std::max)(m_display, target);
        return m_display;
    }

    double realPercent() const { return m_real; }
    double capPercent() const { return m_cap; }

private:
    double m_real = -1.0;
    double m_display = 0.0;
    double m_prevDelta = 0.0;
    long long m_prevIntervalMs = 0;
    long long m_lastRealElapsedMs = -1;
    double m_cap = 100.0;
};

} // namespace mattebox::nodes::progress_display
