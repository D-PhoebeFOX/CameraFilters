// CameraFilters - histogram-driven auto exposure state.
//
// Kept in its own translation unit so the shader/CB builder can call
// AutoExposureGain() without pulling in the whole menu implementation.
#include <algorithm>
#include <atomic>
#include <cmath>

#include "filter.h"

namespace cfx {
namespace filter {
namespace {

std::atomic<float> g_targetLog{ 0.0f };
std::atomic<float> g_currentLog{ 0.0f };
std::atomic<float> g_gpuTimingMs{ 0.0f };
std::atomic<bool> g_gpuTimingSupported{ false };

} // namespace

void SubmitAutoExposure(float averageLog2, float target, float strength)
{
    const float safeTarget = target > 0.001f ? target : 0.18f;
    float delta = std::log2(safeTarget) - averageLog2;
    delta = std::max(-2.5f, std::min(2.5f, delta));
    delta *= std::max(0.0f, std::min(1.0f, strength));
    g_targetLog.store(delta, std::memory_order_relaxed);
}

float AutoExposureGain()
{
    const float target = g_targetLog.load(std::memory_order_relaxed);
    float current = g_currentLog.load(std::memory_order_relaxed);
    // ~0.5 s at 60 fps with a small deadband, so a noisy histogram does not
    // make the image "breathe". The clamp keeps a bad frame from flashing.
    float diff = target - current;
    if (std::fabs(diff) < 0.03f)
        diff = 0.0f;
    current += diff * 0.035f;
    current = std::max(-2.5f, std::min(2.5f, current));
    g_currentLog.store(current, std::memory_order_relaxed);
    return std::exp2(current);
}

void ResetAutoExposure()
{
    g_targetLog.store(0.0f, std::memory_order_relaxed);
    g_currentLog.store(0.0f, std::memory_order_relaxed);
}

void SetGpuTimingMs(float ms)
{
    g_gpuTimingMs.store(ms, std::memory_order_relaxed);
}

float GpuTimingMs()
{
    return g_gpuTimingMs.load(std::memory_order_relaxed);
}

void SetGpuTimingSupported(bool supported)
{
    g_gpuTimingSupported.store(supported, std::memory_order_relaxed);
}

bool GpuTimingSupported()
{
    return g_gpuTimingSupported.load(std::memory_order_relaxed);
}

int AdaptiveQualityTier(int requested, bool enabled)
{
    static std::atomic<int> g_tier{ 0 };
    static std::atomic<int> g_lastRequested{ 0 };
    static std::atomic<unsigned> g_cooldown{ 0 };
    const int want = std::max(0, std::min(3, requested));
    if (!enabled || want <= 1 || !GpuTimingSupported()) {
        g_tier.store(want, std::memory_order_relaxed);
        g_lastRequested.store(want, std::memory_order_relaxed);
        g_cooldown.store(0, std::memory_order_relaxed);
        return want;
    }
    int current = g_tier.load(std::memory_order_relaxed);
    if (g_lastRequested.exchange(want, std::memory_order_relaxed) != want || current == 0)
        current = want;
    unsigned cooldown = g_cooldown.load(std::memory_order_relaxed);
    if (cooldown > 0) {
        g_cooldown.store(cooldown - 1, std::memory_order_relaxed);
        current = std::min(current, want);
        g_tier.store(current, std::memory_order_relaxed);
        return current;
    }

    const float ms = GpuTimingMs();
    if (!(ms > 0.0f) || !std::isfinite(ms)) {
        // A disabled/unsupported/stale timer is not evidence that the GPU has
        // spare budget. Keep the requested tier and discard old timing state.
        current = want;
        g_tier.store(current, std::memory_order_relaxed);
        g_cooldown.store(0, std::memory_order_relaxed);
        return current;
    }
    if (ms > 4.0f && current > 1)
        --current;
    else if (ms < 1.5f && current < want)
        ++current;
    current = std::min(current, want);
    g_tier.store(current, std::memory_order_relaxed);
    g_cooldown.store(120, std::memory_order_relaxed); // ~2 s at 60 fps
    return current;
}

} // namespace filter
} // namespace cfx
