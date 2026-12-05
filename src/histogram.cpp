#include "histogram.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <mutex>

namespace cfx {
namespace histogram {
namespace {

std::mutex g_mutex;
float g_bins[kBins] = {};
bool g_ready = false;

} // namespace

void SubmitLuma(const float* luma, int count)
{
    if (!luma || count <= 0)
        return;
    float bins[kBins] = {};
    const float range = kMaxLog2 - kMinLog2;
    for (int i = 0; i < count; ++i) {
        const float l = luma[i] > 1e-8f ? luma[i] : 1e-8f;
        float t = (std::log2(l) - kMinLog2) / range;
        t = t < 0.0f ? 0.0f : (t > 1.0f ? 1.0f : t);
        int bin = static_cast<int>(t * (kBins - 1) + 0.5f);
        if (bin < 0)
            bin = 0;
        if (bin >= kBins)
            bin = kBins - 1;
        bins[bin] += 1.0f;
    }
    std::lock_guard<std::mutex> lk(g_mutex);
    std::memcpy(g_bins, bins, sizeof(g_bins));
    g_ready = true;
}

bool Get(float* out, int count)
{
    if (!out || count <= 0)
        return false;
    std::lock_guard<std::mutex> lk(g_mutex);
    if (!g_ready)
        return false;
    const int n = count < kBins ? count : kBins;
    std::memcpy(out, g_bins, sizeof(float) * static_cast<size_t>(n));
    for (int i = n; i < count; ++i)
        out[i] = 0.0f;
    return true;
}

void BuildAscii(char* out, int width, const float* bins, int count)
{
    if (!out || width <= 1 || !bins || count <= 0)
        return;
    static const char* ramp = " .:-=+*#%@";
    float maxValue = 0.0f;
    for (int i = 0; i < count; ++i)
        maxValue = bins[i] > maxValue ? bins[i] : maxValue;
    if (maxValue <= 0.0f)
        maxValue = 1.0f;
    const int columns = width - 1;
    for (int x = 0; x < columns; ++x) {
        const int a = x * count / columns;
        const int b = std::max(a + 1, (x + 1) * count / columns);
        float sum = 0.0f;
        int n = 0;
        for (int i = a; i < b && i < count; ++i) {
            sum += bins[i];
            ++n;
        }
        const float v = n > 0 ? sum / static_cast<float>(n) : 0.0f;
        int idx = static_cast<int>((v / maxValue) * 9.0f + 0.5f);
        idx = idx < 0 ? 0 : (idx > 9 ? 9 : idx);
        out[x] = ramp[idx];
    }
    out[width - 1] = '\0';
}

void Reset()
{
    std::lock_guard<std::mutex> lk(g_mutex);
    std::memset(g_bins, 0, sizeof(g_bins));
    g_ready = false;
}

} // namespace histogram
} // namespace cfx
