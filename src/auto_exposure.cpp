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

} // namespace filter
} // namespace cfx
