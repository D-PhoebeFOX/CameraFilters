// CameraFilters - CPU-side tone-curve preview (matches the creative curve
// modes, not the full color pipeline). Used by ImGui PlotLines and the
// OptiScaler tab's text sparkline so the menu does not need a shader pass.
#pragma once

#include <cmath>
#include <cstddef>

namespace cfx {
namespace curve_preview {

inline float Sat(float x)
{
    return x < 0.0f ? 0.0f : (x > 1.0f ? 1.0f : x);
}

inline float HermiteRolloff(float x, float targetWhite, float maxWhite)
{
    const float lw = maxWhite > 1.001f ? maxWhite : 1.001f;
    const float e1 = Sat(x / lw);
    const float maxLum = Sat(targetWhite / lw);
    const float knee = 1.5f * maxLum - 0.5f;
    const float t = Sat((e1 - knee) / (1.0f - knee > 1e-6f ? 1.0f - knee : 1e-6f));
    const float t2 = t * t;
    const float t3 = t2 * t;
    const float h00 = 2.0f * t3 - 3.0f * t2 + 1.0f;
    const float h10 = t3 - 2.0f * t2 + t;
    const float h01 = -2.0f * t3 + 3.0f * t2;
    const float rolled = h00 * knee + h10 * (1.0f - knee) + h01 * maxLum;
    const float e2 = e1 < knee ? e1 : rolled;
    return Sat(lw * e2);
}

inline float Curve(float x, int mode, float strength)
{
    x = x < 0.0f ? 0.0f : x;
    float t = x;
    switch (mode) {
    case 1: {
        const float a = 2.51f, b = 0.03f, c = 2.43f, d = 0.59f, e = 0.14f;
        t = Sat((x * (a * x + b)) / (x * (c * x + d) + e));
        break;
    }
    case 2:
        t = x / (1.0f + x);
        break;
    case 3:
        t = 1.0f - std::exp(-x);
        break;
    case 4:
    case 8:
        t = HermiteRolloff(x, 1.0f, 2.0f);
        break;
    case 5:
        t = Sat(x * (1.0f + x * 0.25f) / (1.0f + x));
        break;
    case 6: {
        const float threshold = 0.30f;
        t = x < threshold ? x : threshold + (1.0f - threshold) * (1.0f - std::exp(-(x - threshold) / (1.0f - threshold)));
        break;
    }
    case 7:
        t = Sat(x);
        break;
    default:
        t = x;
        break;
    }
    return x + (t - x) * Sat(strength);
}

inline void Build(float* out, int count, int mode, float strength)
{
    if (!out || count <= 0)
        return;
    for (int i = 0; i < count; ++i) {
        const float x = std::exp2(-8.0f + 10.0f * static_cast<float>(i) / static_cast<float>(count - 1));
        out[i] = Curve(x, mode, strength);
    }
}

inline void BuildAscii(char* out, int width, int mode, float strength)
{
    if (!out || width <= 1)
        return;
    static const char* ramp = " .:-=+*#%@";
    for (int i = 0; i < width - 1; ++i) {
        const float x = std::exp2(-8.0f + 10.0f * static_cast<float>(i) / static_cast<float>(width - 2));
        const float y = Sat(Curve(x, mode, strength));
        const int idx = static_cast<int>(y * 9.0f + 0.5f);
        out[i] = ramp[idx < 0 ? 0 : (idx > 9 ? 9 : idx)];
    }
    out[width - 1] = '\0';
}

} // namespace curve_preview
} // namespace cfx
