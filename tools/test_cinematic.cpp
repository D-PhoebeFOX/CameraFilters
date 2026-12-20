// Locks the CPU-side wiring for the cinematic effects. The pixel tests cover
// the original grade/HDR paths; this catches a dropped flag or CB field when
// the shader and renderer are edited independently.
#include <cmath>
#include <cstdio>
#include <cstring>

#include "filter.h"
#include "depth_settings.h"
#include "histogram.h"
#include "shaders_hlsl.h"

int main()
{
    using namespace cfx;
    using namespace cfx::shaders;

    Settings s;
    s.enabled = true;
    s.toneCurve = 0;
    s.hdrMode = 0;
    s.chromaAmount = 0.5f;
    s.lensDistortion = 0.2f;
    s.hdrSun = 0.5f;
    s.hdrSunRadius = 20.0f;
    s.hdrSunThreshold = 0.6f;
    s.anamorphic = 0.3f;
    s.halation = 0.4f;
    s.gamutExpand = 0.5f;

    CBFormatFlags f;
    f.isTenBit = true;
    f.colorSpaceKnown = true;
    f.isPq = false;
    f.outputPq = true;
    f.allowMerged = true;
    f.allowAutoHdrMerged = true;

    CB cb;
    FillCB(cb, s, 0, 2560, 1440, 0, 1000.0f, f);

    bool ok = true;
    auto check = [&](const char* name, bool pass) {
        std::printf("%s: %s\n", name, pass ? "PASS" : "FAIL");
        ok = ok && pass;
    };

    check("needs-filter", NeedsFilter(s));
    check("flag-chroma", (cb.flags & FLAG_CHROMA) != 0);
    check("flag-sun", (cb.flags & FLAG_HDR_SUN) != 0);
    check("cb-chroma", std::fabs(cb.chromaAmount - 0.5f) < 1e-6f);
    check("cb-lens", std::fabs(cb.lensDistortion - 0.2f) < 1e-6f);
    check("cb-sun", std::fabs(cb.hdrSun - 0.5f) < 1e-6f);
    check("cb-sun-radius", std::fabs(cb.hdrSunRadius - 20.0f) < 1e-6f);
    check("cb-sun-threshold", std::fabs(cb.hdrSunThreshold - 0.6f) < 1e-6f);
    check("cb-anamorphic", std::fabs(cb.anamorphic - 0.3f) < 1e-6f);
    check("cb-halation", std::fabs(cb.halation - 0.4f) < 1e-6f);
    check("cb-gamut-expand", std::fabs(cb.gamutExpand - 0.5f) < 1e-6f);

    // Kelvin white balance maps through the existing temperature gains.
    Settings kelvin;
    kelvin.enabled = true;
    kelvin.toneCurve = 0;
    kelvin.colorTempK = 3200;
    FillCB(cb, kelvin, 0, 2560, 1440, 0, 1000.0f, f);
    check("kelvin-warm", cb.temperature > 0.4f && cb.tempGainR > 1.0f && cb.tempGainB < 1.0f);
    check("kelvin-alone-needs-filter", NeedsFilter(kelvin));
    kelvin.colorTempK = 6500;
    FillCB(cb, kelvin, 0, 2560, 1440, 0, 1000.0f, f);
    check("kelvin-neutral", std::fabs(cb.temperature) < 1e-4f);

    // Auto exposure: a dark histogram must raise the gain, a target-level one
    // must settle near 1.0.
    filter::ResetAutoExposure();
    filter::SubmitAutoExposure(std::log2(0.02f), 0.18f, 1.0f);
    float gain = 1.0f;
    for (int i = 0; i < 120; ++i) {
        filter::AutoExposureAdvance(1.0f / 60.0f);
        gain = filter::AutoExposureGain();
    }
    check("auto-exposure-lift", gain > 1.5f);
    filter::ResetAutoExposure();
    filter::SubmitAutoExposure(std::log2(0.02f), 0.18f, 0.0f);
    for (int i = 0; i < 120; ++i) {
        filter::AutoExposureAdvance(1.0f / 60.0f);
        gain = filter::AutoExposureGain();
    }
    check("auto-exposure-strength-off", std::fabs(gain - 1.0f) < 0.01f);
    filter::ResetAutoExposure();
    filter::SubmitAutoExposure(std::log2(0.18f), 0.18f, 1.0f);
    for (int i = 0; i < 120; ++i) {
        filter::AutoExposureAdvance(1.0f / 60.0f);
        gain = filter::AutoExposureGain();
    }
    check("auto-exposure-neutral", std::fabs(gain - 1.0f) < 0.01f);

    // Image quality boost: tier 1 stays single-pass, tier 2/3 add bloom and
    // progressively more cinematic effects.
    Settings quality;
    quality.enabled = true;
    quality.toneCurve = 0;
    quality.imageQuality = 1;
    FillCB(cb, quality, 0, 2560, 1440, 0, 1000.0f, f);
    check("quality-1-cas", (cb.flags & FLAG_CAS) != 0);
    check("quality-1-deband", (cb.flags & FLAG_DEBAND) != 0);
    check("quality-1-no-bloom", (cb.flags & FLAG_BLOOM) == 0);
    quality.imageQuality = 2;
    FillCB(cb, quality, 0, 2560, 1440, 0, 1000.0f, f);
    check("quality-2-bloom", (cb.flags & FLAG_BLOOM) != 0);
    check("quality-2-grain", (cb.flags & FLAG_GRAIN) != 0);
    quality.imageQuality = 3;
    FillCB(cb, quality, 0, 2560, 1440, 0, 1000.0f, f);
    check("quality-3-bloom", (cb.flags & FLAG_BLOOM) != 0);
    check("quality-3-clarity", cb.clarityStrength > 0.001f);
    check("quality-3-no-glow", cb.hdrSun <= 0.001f && cb.halation <= 0.001f && cb.anamorphic <= 0.001f);

    // Adaptive quality must obey the requested ceiling during cooldown and
    // reset to the request when timing becomes unavailable.
    filter::SetGpuTimingSupported(true);
    filter::SetGpuTimingMs(2.0f);
    int adaptive = filter::AdaptiveQualityTier(3, true);
    filter::SetGpuTimingMs(5.0f);
    for (int i = 0; i < 121; ++i)
        adaptive = filter::AdaptiveQualityTier(3, true);
    check("adaptive-quality-lowers", adaptive <= 2);
    filter::SetGpuTimingSupported(false);
    check("adaptive-quality-no-stale-tier", filter::AdaptiveQualityTier(3, true) == 3);
    filter::SetGpuTimingSupported(true);
    filter::SetGpuTimingMs(0.0f);

    Settings lutZero;
    lutZero.enabled = true;
    lutZero.toneCurve = 0;
    lutZero.lutStrength = 0.0f;
    FillCB(cb, lutZero, 0, 2560, 1440, 32, 1000.0f, f);
    check("lut-zero-no-sample-flag", (cb.flags & FLAG_LUT) == 0);
    check("lut-zero-no-filter", !NeedsFilter(lutZero));

    Settings dither;
    dither.enabled = true;
    dither.toneCurve = 0;
    dither.ditherAmount = 0.0005f;
    FillCB(cb, dither, 0, 2560, 1440, 0, 1000.0f, f);
    check("dither-wiring", std::fabs(cb.ditherAmount - 0.0005f) < 1e-6f);
    check("dither-needs-filter", NeedsFilter(dither));

    Settings depthSettings;
    depthSettings.enabled = true;
    depthSettings.toneCurve = 0;
    depthSettings.depthEnabled = true;
    depthSettings.depthFog = 0.5f;
    depthSettings.depthSkyTint = 0.2f;
    depthSettings.depthDofEnabled = true;
    depthSettings.depthFocus = 8.0f;
    depthSettings.depthRange = 3.0f;
    depthSettings.depthBlur = 6.0f;
    depthSettings.depthNear = 0.1f;
    depthSettings.depthFar = 0.0f;
    FillCB(cb, depthSettings, 0, 2560, 1440, 0, 1000.0f, f);
    check("depth-fog-wiring", std::fabs(cb.depthFog - 0.5f) < 1e-6f);
    check("depth-sky-wiring", std::fabs(cb.depthSkyTint - 0.2f) < 1e-6f);
    check("depth-dof-wiring", cb.depthDof > 0.5f);
    check("depth-focus-wiring", std::fabs(cb.depthFocus - 8.0f) < 1e-6f);
    check("depth-blur-wiring", std::fabs(cb.depthBlur - 6.0f) < 1e-6f);
    check("depth-near-wiring", std::fabs(cb.depthNear - 0.1f) < 1e-6f);
    check("depth-far-infinite", cb.depthFar == 0.0f);
    Settings finiteFar = depthSettings;
    finiteFar.depthFar = 1000.0f;
    FillCB(cb, finiteFar, 0, 2560, 1440, 0, 1000.0f, f);
    check("depth-far-wiring", std::fabs(cb.depthFar - 1000.0f) < 1e-6f);

    Settings metricClamp;
    metricClamp.depthFogStart = 25.0f;
    metricClamp.depthFogEnd = 120.0f;
    metricClamp.depthFocus = 8.0f;
    metricClamp.depthRange = 3.0f;
    metricClamp.depthBlur = 6.0f;
    depth_settings::Clamp(metricClamp);
    check("depth-metre-clamp", metricClamp.depthFogStart == 25.0f &&
                                  metricClamp.depthFogEnd == 120.0f &&
                                  metricClamp.depthFocus == 8.0f &&
                                  metricClamp.depthRange == 3.0f &&
                                  metricClamp.depthBlur == 6.0f);
    Settings oldDepth;
    oldDepth.depthFogStart = 0.6f;
    oldDepth.depthFogEnd = 1.0f;
    oldDepth.depthFocus = 0.5f;
    oldDepth.depthRange = 0.15f;
    oldDepth.depthBlur = 0.55f;
    check("depth-old-units-detected", depth_settings::LooksLikeLegacyNormalized(oldDepth));
    depth_settings::SetMetricDefaults(oldDepth);
    depth_settings::Clamp(oldDepth);
    check("depth-migration-defaults", oldDepth.depthFogStart == 25.0f &&
                                         oldDepth.depthFogEnd == 120.0f &&
                                         oldDepth.depthFocus == 8.0f &&
                                         oldDepth.depthRange == 3.0f &&
                                         oldDepth.depthBlur == 6.0f);

    // The master switch must keep the whole depth block inert (and not make
    // the filter run) while it is off, which is the default.
    Settings depthOff = depthSettings;
    depthOff.depthEnabled = false;
    check("depth-master-off-needs-filter", !NeedsFilter(depthOff));
    FillCB(cb, depthOff, 0, 2560, 1440, 0, 1000.0f, f);
    check("depth-master-off-fog", cb.depthFog == 0.0f);
    check("depth-master-off-sky", cb.depthSkyTint == 0.0f);
    check("depth-master-off-dof", cb.depthDof == 0.0f);
    check("depth-master-off-available", cb.depthAvailable == 0.0f);
    depthOff.debugView = 3;
    f.depthAvailable = true;
    FillCB(cb, depthOff, 0, 2560, 1440, 0, 1000.0f, f);
    check("depth-debug-is-consumer", cb.depthAvailable > 0.5f && cb.debugView > 2.5f);

    // The source/input histogram and the display/output histogram stay separate.
    histogram::Reset();
    const float inputSamples[8] = { 0.02f, 0.02f, 0.02f, 0.02f, 0.02f, 0.02f, 0.02f, 0.02f };
    const float outputSamples[8] = { 0.50f, 0.50f, 0.50f, 0.50f, 0.50f, 0.50f, 0.50f, 0.50f };
    histogram::SubmitLuma(inputSamples, 8, true);
    histogram::SubmitLuma(outputSamples, 8, false);
    float inputMedian = 0.0f, outputMedian = 0.0f;
    const bool inputReady = histogram::PercentileLog2Input(0.5f, &inputMedian);
    const bool outputReady = histogram::PercentileLog2(0.5f, &outputMedian);
    check("histogram-independent-channels",
          inputReady && outputReady && inputMedian < outputMedian - 2.0f);

    // Performance regression guard: the default RenoDRT settings (hue
    // correction 1.0, luminance-preserving scaling) must not run the OkLab /
    // ICtCp round trip. Hue correction is only active on per-channel scaling.
    Settings renoDefault;
    check("reno-hue-default-inactive",
          !RenoDrtHueActive(renoDefault.renoDrtHueCorrection, renoDefault.renoDrtScaling));
    check("reno-hue-perchannel-active", RenoDrtHueActive(1.0f, 1));
    check("reno-hue-zero-inactive", !RenoDrtHueActive(0.0f, 1));
    check("reno-default-no-chroma-work",
          renoDefault.renoDrtDechroma <= 0.001f && !RenoDrtHueActive(1.0f, 0) &&
              renoDefault.renoDrtScaling == 0);
    check("shader-hue-gated-by-scaling",
          std::strstr(kPsFinal, "hueCorrection > 0.001f && scaling > 0.5f") != nullptr);
    check("shader-hud-early-out-before-ring",
          std::strstr(kPsFinal, "if (range <= 0.05)") != nullptr);

    // Neutral settings must stay off the hot path.
    Settings neutral;
    neutral.enabled = true;
    neutral.toneCurve = 0;
    neutral.hdrMode = 0;
    check("neutral-bypass", !NeedsFilter(neutral));

    std::printf("RESULT: %s\n", ok ? "PASS" : "FAIL");
    return ok ? 0 : 1;
}
