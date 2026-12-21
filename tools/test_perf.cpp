// CameraFilters v4.1.0 - offline tests for the performance work:
//  * lightweight shader variant selection
//  * baked static-grade 3D LUT (size, math, eligibility)
//  * GPU millisecond budget degradation + hysteresis
//  * time-based auto exposure and luminance sampling schedule
//  * GPU 64x64 luma grid submit + performance snapshot plumbing
//  * bloom working resolution and zero-effect bypass rules
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "filter.h"
#include "histogram.h"
#include "luminance_readback.h"
#include "perf_stats.h"
#include "shaders_hlsl.h"

namespace {

int g_fail = 0;

void Check(const char* name, bool pass)
{
    std::printf("%s: %s\n", name, pass ? "PASS" : "FAIL");
    if (!pass)
        ++g_fail;
}

bool Near(float a, float b, float eps)
{
    return std::fabs(a - b) <= eps;
}

} // namespace

int main()
{
    using namespace cfx;
    using namespace cfx::shaders;

    CBFormatFlags fmt;
    fmt.isSrgbUnorm = true;
    fmt.allowMerged = true;
    fmt.allowAutoHdrMerged = true;

    // Windows HDR desktop: the desktop and input transfer are independent.
    {
        Settings s;
        s.hdrMode = 1;
        CBFormatFlags f{};
        f.displayHdr = true;
        f.desktopWhiteNits = 320.0f;
        f.isTenBit = f.outputPq = f.isPq = true;
        CB c{};
        auto fill = [&]() { FillCB(c, s, 0, 1920, 1080, 0, 1000.0f, f); };
        fill();
        Check("desktop-native-pq", (c.flags & FLAG_PQ) && !(c.flags & FLAG_RENODRT) &&
              !(c.flags & FLAG_SDR_IN_HDR) && c.toneCurve == 0 && c.hdrPaperWhite == 203);
        s.renoDrtToneMap = 1;
        fill();
        Check("desktop-custom-curve", (c.flags & FLAG_RENODRT) != 0);
        s.renoDrtToneMap = 0;
        f.isPq = false;
        fill();
        Check("desktop-sdr-to-pq", (c.flags & FLAG_SDR_IN_HDR) && (c.flags & FLAG_RENODRT) &&
              c.hdrPaperWhite == 320);
        s.hdrPaperWhite = 160;
        fill();
        Check("desktop-manual-white", c.hdrPaperWhite == 160);
        s.hdrPaperWhite = 203;
        f.displayHdr = false;
        fill();
        Check("desktop-sdr-no-override", c.hdrPaperWhite == 203);
        f.displayHdr = true;
        f.outputPq = f.isTenBit = false;
        f.isScRgb = true;
        s.hdrMode = 2;
        fill();
        Check("desktop-native-scrgb", (c.flags & FLAG_SCRGB) && !(c.flags & FLAG_RENODRT));
        s.hdrMode = 3;
        fill();
        Check("desktop-explicit-sdr", (c.flags & FLAG_SDR_IN_HDR) && (c.flags & FLAG_RENODRT));
    }

    // ---------------- Shader variants ----------------
    {
        Settings s;
        s.toneCurve = 0; // RenoDRT (8) is the shipped default, but the Color variant requires no tone curve.
        CB cb;
        FillCB(cb, s, 0, 1920, 1080, 0, 1000.0f, fmt);
        Check("variant-default-sdr-color", SelectShaderVariant(cb, s) == ShaderVariant::Color);
        Check("variant-color-source-distinct", std::strstr(FinalShaderSource(ShaderVariant::Color), "CFX_FLAG_MASK") != nullptr);
        Settings noLw = s;
        noLw.lightweightShaders = false;
        Check("variant-disabled-full", SelectShaderVariant(cb, noLw) == ShaderVariant::Full);

        Settings lut = s;
        FillCB(cb, lut, 0, 1920, 1080, 33, 1000.0f, fmt);
        Check("variant-lut-colorlut", SelectShaderVariant(cb, lut) == ShaderVariant::ColorLut);

        Settings sharp = s;
        sharp.sharpenAmount = 1.0f;
        FillCB(cb, sharp, 0, 1920, 1080, 0, 1000.0f, fmt);
        Check("variant-sharpen-detail", SelectShaderVariant(cb, sharp) == ShaderVariant::Detail);

        Settings reno = s;
        reno.toneCurve = 8;
        FillCB(cb, reno, 0, 1920, 1080, 0, 1000.0f, fmt);
        Check("variant-reno-hdr", SelectShaderVariant(cb, reno) == ShaderVariant::Hdr);

        Settings dof = s;
        dof.dofEnabled = true;
        dof.dofStrength = 1.0f;
        FillCB(cb, dof, 0, 1920, 1080, 0, 1000.0f, fmt);
        Check("variant-dof-full", SelectShaderVariant(cb, dof) == ShaderVariant::Full);

        Settings bloom = s;
        bloom.bloomEnabled = true;
        bloom.bloomIntensity = 0.5f;
        FillCB(cb, bloom, 0, 1920, 1080, 0, 1000.0f, fmt);
        Check("variant-bloom-two-pass-full", SelectShaderVariant(cb, bloom) == ShaderVariant::Full);
        Check("variant-reno-sharpen-full", ([&]() {
                  Settings rs = reno;
                  rs.sharpenAmount = 1.0f;
                  CB c2;
                  FillCB(c2, rs, 0, 1920, 1080, 0, 1000.0f, fmt);
                  return SelectShaderVariant(c2, rs) == ShaderVariant::Full;
              })());
    }

    // ---------------- Baked static-grade LUT ----------------
    {
        filter::ClearLut();
        Settings s;
        s.internalLutMode = 1;
        s.saturation = 0.0f;
        filter::UpdateInternalLut(s, false, false);
        Check("baked-active-sdr", filter::BakedGradeActive());
        std::vector<float> data;
        int size = 0;
        uint64_t gen = 0;
        filter::detail::GetLutSnapshot(data, size, gen);
        Check("baked-size-33", size == 33 && data.size() == static_cast<size_t>(33 * 33 * 33 * 3));
        float out[3] = {};
        const float orange[3] = { 0.8f, 0.2f, 0.1f };
        filter::EvaluateBakedLut(orange, out);
        const float luma = 0.2126f * 0.8f + 0.7152f * 0.2f + 0.0722f * 0.1f;
        Check("baked-saturation-grey", Near(out[0], luma, 0.004f) && Near(out[1], luma, 0.004f) &&
                                           Near(out[2], luma, 0.004f));
        // Exact grid node must be exact (tetrahedral interpolation identity).
        const float node[3] = { 0.25f, 0.5f, 0.75f };
        filter::EvaluateBakedLut(node, out);
        const float nodeLuma = 0.2126f * 0.25f + 0.7152f * 0.5f + 0.0722f * 0.75f;
        Check("baked-node-exact", Near(out[0], nodeLuma, 1e-4f) && Near(out[2], nodeLuma, 1e-4f));

        // Linear-space exposure: TuneExposure(1) = +0.5 stop -> sqrt(2) gain.
        Settings e;
        e.internalLutMode = 1;
        e.exposure = 1.0f;
        filter::UpdateInternalLut(e, true, false);
        Check("baked-active-linear-exposure", filter::BakedGradeActive());
        const float greyNode[3] = { 0.25f, 0.25f, 0.25f };
        filter::EvaluateBakedLut(greyNode, out);
        Check("baked-exposure-gain", Near(out[0], 0.25f * std::sqrt(2.0f), 0.006f) &&
                                         Near(out[1], 0.25f * std::sqrt(2.0f), 0.006f) &&
                                         Near(out[2], 0.25f * std::sqrt(2.0f), 0.006f));

        // 65^3 high quality mode.
        Settings hq = s;
        hq.internalLutMode = 2;
        filter::UpdateInternalLut(hq, false, false);
        filter::detail::GetLutSnapshot(data, size, gen);
        Check("baked-size-65", size == 65 && data.size() == static_cast<size_t>(65 * 65 * 65 * 3));

        // Native HDR content and auto exposure disable the baked path.
        filter::UpdateInternalLut(s, false, true);
        Check("baked-hdr-inactive", !filter::BakedGradeActive());
        filter::UpdateInternalLut(s, false, false);
        Check("baked-reactivate", filter::BakedGradeActive());
        Settings ae = s;
        ae.autoExposure = true;
        ae.autoExposureStrength = 0.5f;
        filter::UpdateInternalLut(ae, false, false);
        Check("baked-autoexposure-inactive", !filter::BakedGradeActive());

        ae.autoExposureStrength = 0.0f;
        filter::UpdateInternalLut(ae, false, false);
        Check("baked-zero-strength-active", filter::BakedGradeActive());

        // Neutral settings have nothing to bake.
        Settings neutral;
        neutral.internalLutMode = 1;
        neutral.saturation = 1.0f;
        neutral.toneCurve = 0;
        filter::UpdateInternalLut(neutral, false, false);
        Check("baked-neutral-inactive", !filter::BakedGradeActive());

        // The baked flag + bound LUT size make FillCB request the shader path.
        Settings b = s;
        filter::UpdateInternalLut(b, false, false);
        fmt.bakedGrade = filter::BakedGradeActive();
        CB cb;
        FillCB(cb, b, 0, 1920, 1080, 33, 1000.0f, fmt);
        Check("baked-fillcb-flag", (cb.flags & FLAG_BAKED_GRADE) != 0 && (cb.flags & FLAG_LUT) == 0);
        Settings b2 = b;
        b2.toneCurve = 0;
        CB cb2;
        FillCB(cb2, b2, 0, 1920, 1080, 33, 1000.0f, fmt);
        Check("baked-variant-colorlut", SelectShaderVariant(cb2, b2) == ShaderVariant::ColorLut);
        Check("baked-variant-hdr-with-reno", SelectShaderVariant(cb, b) == ShaderVariant::Hdr);
        fmt.bakedGrade = false;

        Settings off = s;
        off.internalLutMode = 0;
        filter::UpdateInternalLut(off, false, false);
        Check("baked-off-inactive", !filter::BakedGradeActive());
        Check("baked-off-snapshot-empty", ([&]() {
                  std::vector<float> d2;
                  int s2 = 0;
                  uint64_t g2 = 0;
                  filter::detail::GetLutSnapshot(d2, s2, g2);
                  return s2 == 0 && d2.empty();
              })());
    }

    // ---------------- Bloom working resolution ----------------
    {
        uint32_t w = 0, h = 0;
        ComputeBloomExtent(3840, 2160, 2, w, h);
        Check("bloom-extent-half", w == 1920 && h == 1080);
        ComputeBloomExtent(3840, 2160, 4, w, h);
        Check("bloom-extent-quarter", w == 960 && h == 540);
        ComputeBloomExtent(3840, 2160, 8, w, h);
        Check("bloom-extent-eighth", w == 480 && h == 270);
        ComputeBloomExtent(3, 3, 8, w, h);
        Check("bloom-extent-clamp", w == 1 && h == 1);
        ComputeBloomExtent(1920, 1080, 3, w, h);
        Check("bloom-extent-invalid-half", w == 960 && h == 540);
    }

    // ---------------- Zero-effect bypass ----------------
    {
        Settings s;
        s.toneCurve = 0;
        Check("bypass-neutral", !NeedsFilter(s));
        Settings ae = s;
        ae.autoExposure = true;
        ae.autoExposureStrength = 0.0f;
        Check("bypass-autoexposure-zero-strength", !NeedsFilter(ae));
        ae.autoExposureStrength = 0.5f;
        Check("needs-autoexposure", NeedsFilter(ae));
    }

    // ---------------- Time-based sampling + auto exposure ----------------
    {
        Check("sample-interval-ae", filter::LuminanceSampleIntervalMs(true) == 150u);
        Check("sample-interval-ui", filter::LuminanceSampleIntervalMs(false) == 250u);
        unsigned long long last = 0;
        Check("sample-due-first", filter::LuminanceSampleDue(1000, last, 150));
        Check("sample-skip-early", !filter::LuminanceSampleDue(1100, last, 150));
        Check("sample-due-later", filter::LuminanceSampleDue(1150, last, 150));

        filter::ResetAutoExposure();
        filter::SubmitAutoExposure(std::log2(0.02f), 0.18f, 1.0f);
        filter::AutoExposureAdvance(0.25f);
        const float gUp = filter::AutoExposureGain();
        Check("ae-dark-slow-rise", gUp > 1.05f && gUp < 1.9f);
        filter::AutoExposureAdvance(1.0f);
        const float gUpLong = filter::AutoExposureGain();
        Check("ae-dark-eventually-bright", gUpLong > gUp * 1.2f);

        filter::ResetAutoExposure();
        // Establish a high gain, then aim below it: bright adaptation is faster.
        filter::SubmitAutoExposure(std::log2(0.02f), 0.18f, 1.0f);
        for (int i = 0; i < 240; ++i)
            filter::AutoExposureAdvance(1.0f / 60.0f);
        const float gHigh = filter::AutoExposureGain();
        Settings zero;
        zero.autoExposure = true;
        zero.autoExposureStrength = 0.0f;
        zero.contrast = 1.2f;
        CB cb{};
        FillCB(cb, zero, 0, 1920, 1080, 0, 1000.0f, fmt);
        Check("zero-strength-no-stale-gain", gHigh > 1.0f && Near(cb.exposureGain, 1.0f, 1e-5f));
        filter::SubmitAutoExposure(std::log2(0.18f), 0.18f, 1.0f);
        filter::AutoExposureAdvance(0.25f);
        const float gDown = filter::AutoExposureGain();
        const float upRatio = std::log(gUp) / std::log(gHigh);
        const float downFrac = 1.0f - std::log(gDown) / std::log(gHigh);
        Check("ae-bright-faster-than-dark", downFrac > upRatio);
    }

    // ---------------- GPU budget ----------------
    {
        filter::ResetGpuBudgetState();
        filter::SetGpuTimingSupported(true);
        filter::SetGpuTimingMs(0.8f);
        Check("budget-first-returns-zero", filter::GpuBudgetStep(2, true) == 0);
        Check("budget-first-over-sample", filter::GpuBudgetStep(2, true) == 0);
        Check("budget-rises-on-over", filter::GpuBudgetStep(2, true) == 1);
        filter::ResetAutoExposure(); // Must not erase the active budget step.
        // Cooldown then another over-budget pair -> step 2.
        for (int i = 0; i < 61; ++i)
            filter::GpuBudgetStep(2, true);
        filter::GpuBudgetStep(2, true);
        Check("budget-rises-to-2", filter::GpuBudgetStep(2, true) == 2);

        Settings s;
        s.bloomEnabled = true;
        s.bloomDownscale = 2;
        s.clarity = 0.2f;
        s.debandEnabled = true;
        s.hdrLocal = 0.5f;
        s.hdrLocalRadius = 8.0f;
        ApplyGpuBudget(s, 1);
        Check("budget-step1-bloom-quarter", s.bloomDownscale == 4 && s.effectiveBudgetStep == 1);
        ApplyGpuBudget(s, 2);
        Check("budget-step2-bloom-eighth", s.bloomDownscale == 8);
        ApplyGpuBudget(s, 3);
        Check("budget-step3-hdr-radius", Near(s.hdrLocalRadius, 4.0f, 1e-4f));
        ApplyGpuBudget(s, 4);
        Check("budget-step4-detail-off", s.clarity == 0.0f && !s.debandEnabled);
        ApplyGpuBudget(s, 5);
        Check("budget-step5-low-hud", s.effectiveLowHudMask);
        CB cb;
        FillCB(cb, s, 0, 1920, 1080, 0, 1000.0f, fmt, true);
        Check("budget-step5-edge-only-flag", (cb.flags & FLAG_HUD_EDGE_ONLY) != 0);

        // Under-budget for a long window recovers gradually.
        filter::ResetGpuBudgetState();
        filter::SetGpuTimingMs(0.8f);
        filter::GpuBudgetStep(2, true);
        filter::GpuBudgetStep(2, true);
        const int stepped = filter::GpuBudgetStep(2, true); // -> step 1
        filter::SetGpuTimingMs(0.1f);
        int recovered = stepped;
        for (int i = 0; i < 330; ++i)
            recovered = filter::GpuBudgetStep(2, true);
        Check("budget-recovers-under", stepped == 1 && recovered == 0);

        // Unlimited / disabled modes never degrade.
        filter::SetGpuTimingMs(9.0f);
        Check("budget-mode-off", filter::GpuBudgetStep(0, true) == 0);
        Check("budget-mode-unlimited", filter::GpuBudgetStep(5, true) == 0);
        filter::SetGpuTimingSupported(false);
        Check("budget-no-timing", filter::GpuBudgetStep(2, false) == 0);
        filter::SetGpuTimingSupported(true);
        filter::SetGpuTimingMs(0.0f);
        filter::ResetGpuBudgetState();
    }

    // ---------------- GPU 64x64 luma grid + histogram ----------------
    {
        histogram::Reset();
        float luma[64] = {};
        for (int i = 0; i < 64; ++i)
            luma[i] = i < 32 ? 0.02f : 0.18f;
        luminance_readback::SubmitLumaGrid(luma, 64, false);
        float bins[cfx::histogram::kBins] = {};
        const bool ready = histogram::Get(bins, cfx::histogram::kBins);
        float sum = 0.0f;
        for (float v : bins)
            sum += v;
        Check("luma-grid-histogram", ready && Near(sum, 64.0f, 0.01f));
        histogram::Reset();
    }

    // ---------------- Performance snapshot ----------------
    {
        perf::SetFrame(2, 3840, 2160, "Single-pass (merged)", "Color Fast", 1, 1, true, false, true, true);
        perf::SetGpuStages(0.42f, 0.30f, 0.0f, 0.10f, 0.02f);
        perf::SetCpuSubmitMs(0.06f);
        perf::SetVramBytes(32ull * 1024 * 1024);
        perf::SetFrameGen(1, false);
        perf::SetBudget(true, 2, 1);
        perf::SetHistogramMode("GPU 64x64 luma, 16 KiB async", true);
        const perf::Snapshot ps = perf::Get();
        Check("perf-snapshot-fields", ps.api == 2 && ps.width == 3840 && ps.height == 2160 &&
                                          std::strcmp(ps.renderPath, "Single-pass (merged)") == 0 &&
                                          std::strcmp(ps.shaderVariant, "Color Fast") == 0 &&
                                          ps.shaderPasses == 1 && ps.fullscreenCopies == 1 && ps.filterActive &&
                                          ps.timingAvailable && ps.timingEnabled && Near(ps.gpuTotalMs, 0.42f, 1e-6f) &&
                                          Near(ps.gpuGradeMs, 0.30f, 1e-6f) && Near(ps.cpuSubmitMs, 0.06f, 1e-6f) &&
                                          ps.vramBytes == 32ull * 1024 * 1024 && ps.budgetActive && ps.budgetStep == 1 &&
                                          ps.gpuReadbackAsync && ps.frameGenMode == 1 && ps.frameGenActive == 0 &&
                                          ps.lightweightVariant);
    }

    std::printf("RESULT: %s\n", g_fail == 0 ? "PASS" : "FAIL");
    return g_fail == 0 ? 0 : 1;
}
