// Generated from upstream; do not edit.
#pragma once

#include <QtGlobal>

enum class HotMemoryTrimDecision {
    BelowThreshold,
    Cooldown,
    GrowthHysteresis,
    Trim,
};

constexpr qint64 kHotMemoryTrimCooldownMs = 60000;
constexpr double kHotMemoryTrimMinimumGrowthMb = 8.0;
constexpr double kHotMemoryTrimMaximumGrowthMb = 30.0;

// Physical and commit pools have independent exhaustion boundaries. Missing
// platform metrics must not become zero and spuriously activate reclamation.
constexpr bool systemMemoryPoolUnderPressure(double totalMb, double availableMb,
                                            bool previouslyUnderPressure)
{
    if (totalMb <= 0.0 || availableMb < 0.0)
        return false;
    const double enterThresholdMb = qMax(512.0, totalMb * 0.05);
    const double leaveThresholdMb = qMax(768.0, totalMb * 0.08);
    return availableMb <= (previouslyUnderPressure ? leaveThresholdMb : enterThresholdMb);
}

static_assert(systemMemoryPoolUnderPressure(16384.0, 79.0, false));
static_assert(systemMemoryPoolUnderPressure(16384.0, 1000.0, true));
static_assert(!systemMemoryPoolUnderPressure(16384.0, 1000.0, false));
static_assert(!systemMemoryPoolUnderPressure(16384.0, 1400.0, true));
static_assert(!systemMemoryPoolUnderPressure(-1.0, -1.0, false));
static_assert(!systemMemoryPoolUnderPressure(16384.0, -1.0, true));

constexpr double hotMemoryTrimGrowthMb(double thresholdMb)
{
    const double proportionalGrowthMb = thresholdMb * 0.10;
    return proportionalGrowthMb > kHotMemoryTrimMinimumGrowthMb
        ? proportionalGrowthMb
        : kHotMemoryTrimMinimumGrowthMb;
}

constexpr double hotMemoryTrimMaximumRearmMb(double thresholdMb)
{
    return thresholdMb + kHotMemoryTrimMaximumGrowthMb;
}

constexpr double hotMemoryTrimNextRearmMb(double stableResidentMb, double thresholdMb)
{
    const double requestedRearmMb = stableResidentMb + hotMemoryTrimGrowthMb(thresholdMb);
    const double boundedRearmMb = requestedRearmMb < hotMemoryTrimMaximumRearmMb(thresholdMb)
        ? requestedRearmMb
        : hotMemoryTrimMaximumRearmMb(thresholdMb);
    return boundedRearmMb > thresholdMb ? boundedRearmMb : thresholdMb;
}

constexpr HotMemoryTrimDecision hotMemoryTrimDecision(
    double residentMb,
    double thresholdMb,
    double rearmMb,
    qint64 nowMs,
    qint64 lastTrimAttemptMs,
    bool systemPressureReclaim)
{
    if (systemPressureReclaim)
        return HotMemoryTrimDecision::Trim;
    if (residentMb >= hotMemoryTrimMaximumRearmMb(thresholdMb))
        return HotMemoryTrimDecision::Trim;
    if (lastTrimAttemptMs > 0
        && nowMs - lastTrimAttemptMs < kHotMemoryTrimCooldownMs) {
        return HotMemoryTrimDecision::Cooldown;
    }
    if (residentMb < thresholdMb)
        return HotMemoryTrimDecision::BelowThreshold;
    if (rearmMb >= thresholdMb && residentMb < rearmMb) {
        return HotMemoryTrimDecision::GrowthHysteresis;
    }
    return HotMemoryTrimDecision::Trim;
}

// Cross-platform behavior matrix. These assertions compile with the product,
// so Windows and Linux cannot silently acquire separate trigger semantics.
static_assert(hotMemoryTrimDecision(90.0, 80.0, -1.0, 100000, 0, false)
              == HotMemoryTrimDecision::Trim);
static_assert(hotMemoryTrimNextRearmMb(90.0, 80.0) == 98.0);
static_assert(hotMemoryTrimNextRearmMb(106.0, 80.0) == 110.0);
static_assert(hotMemoryTrimDecision(105.0, 80.0, 108.0, 115000, 100000, false)
              == HotMemoryTrimDecision::Cooldown);
static_assert(hotMemoryTrimDecision(107.0, 80.0, 108.0, 161000, 100000, false)
              == HotMemoryTrimDecision::GrowthHysteresis);
static_assert(hotMemoryTrimDecision(108.0, 80.0, 108.0, 161000, 100000, false)
              == HotMemoryTrimDecision::Trim);
static_assert(hotMemoryTrimDecision(110.0, 80.0, 108.0, 115000, 100000, false)
              == HotMemoryTrimDecision::Trim);
static_assert(hotMemoryTrimDecision(10.0, 80.0, 108.0, 100001, 100000, true)
              == HotMemoryTrimDecision::Trim);
