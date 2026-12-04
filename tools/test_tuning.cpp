// Locks the CPU-side slider mappings (contrast/saturation/exposure/brightness)
// so a future tuning change cannot silently make the presets washed out again.
#include <cmath>
#include <cstdio>

#include "shaders_hlsl.h"

namespace {

bool Near(float got, float want, float eps = 1e-4f)
{
    return std::fabs(got - want) <= eps;
}

} // namespace

int main()
{
    using namespace cfx::shaders;

    bool ok = true;
    auto check = [&](const char* name, float got, float want) {
        const bool pass = Near(got, want);
        if (!pass)
            ok = false;
        std::printf("%s: got %.4f, want %.4f -> %s\n", name, got, want, pass ? "PASS" : "FAIL");
    };

    check("contrast(0.0)", TuneContrast(0.0f), 0.60f);
    check("contrast(1.0)", TuneContrast(1.0f), 1.00f);
    check("contrast(1.5)", TuneContrast(1.5f), 1.20f);
    check("contrast(2.0)", TuneContrast(2.0f), 1.40f);

    check("saturation(0.0)", TuneSaturation(0.0f), 0.00f);
    check("saturation(0.5)", TuneSaturation(0.5f), 0.50f);
    check("saturation(0.75)", TuneSaturation(0.75f), 0.75f);
    check("saturation(1.0)", TuneSaturation(1.0f), 1.00f);
    check("saturation(1.5)", TuneSaturation(1.5f), 1.375f);
    check("saturation(2.0)", TuneSaturation(2.0f), 1.75f);

    check("exposure(1.0)", TuneExposure(1.0f), 0.50f);
    check("brightness(1.0)", TuneBrightness(1.0f), 0.15f);
    check("hdr-black(0.1)", TuneHdrBlack(0.1f), 0.015f);

    std::printf("RESULT: %s\n", ok ? "PASS" : "FAIL");
    return ok ? 0 : 1;
}
