// Locks the CPU-side slider mappings (contrast/saturation/exposure/brightness)
// so a future tuning change cannot silently make the presets washed out again.
#include <cmath>
#include <cstdio>

#include "presets.h"
#include "filter.h"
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
    check("default CAS", cfx::Settings().casEnabled ? 1.0f : 0.0f, 1.0f);

    // Every preset must stay inside the slider ranges it writes to.
    auto range = [&](const char* name, float value, float lo, float hi) {
        if (value < lo - 1e-4f || value > hi + 1e-4f) {
            ok = false;
            std::printf("FAIL %s: %.4f outside [%.2f, %.2f]\n", name, value, lo, hi);
        }
    };
    for (int i = 0; i < cfx::kPresetCount; ++i) {
        const cfx::Preset& p = cfx::kPresets[i];
        char label[64];
        std::snprintf(label, sizeof(label), "preset[%d].exposure", i);
        range(label, p.exposure, -3.0f, 3.0f);
        std::snprintf(label, sizeof(label), "preset[%d].temperature", i);
        range(label, p.temperature, -1.0f, 1.0f);
        std::snprintf(label, sizeof(label), "preset[%d].tint", i);
        range(label, p.tint, -1.0f, 1.0f);
        std::snprintf(label, sizeof(label), "preset[%d].brightness", i);
        range(label, p.brightness, -1.0f, 1.0f);
        std::snprintf(label, sizeof(label), "preset[%d].contrast", i);
        range(label, p.contrast, 0.0f, 2.0f);
        std::snprintf(label, sizeof(label), "preset[%d].saturation", i);
        range(label, p.saturation, 0.0f, 2.0f);
        std::snprintf(label, sizeof(label), "preset[%d].gamma", i);
        range(label, p.gamma, 0.5f, 2.0f);
        std::snprintf(label, sizeof(label), "preset[%d].sharpen", i);
        range(label, p.sharpen, 0.0f, 1.0f);
        std::snprintf(label, sizeof(label), "preset[%d].vignette", i);
        range(label, p.vignette, 0.0f, 1.0f);
        std::snprintf(label, sizeof(label), "preset[%d].grain", i);
        range(label, p.grain, 0.0f, 0.5f);
        std::snprintf(label, sizeof(label), "preset[%d].highlights", i);
        range(label, p.highlights, -1.0f, 1.0f);
        std::snprintf(label, sizeof(label), "preset[%d].shadows", i);
        range(label, p.shadows, -1.0f, 1.0f);
        std::snprintf(label, sizeof(label), "preset[%d].midtoneContrast", i);
        range(label, p.midtoneContrast, 0.5f, 1.5f);
        std::snprintf(label, sizeof(label), "preset[%d].hueShift", i);
        range(label, p.hueShift, -1.0f, 1.0f);
    }

    // Locked look ranges (effective values after the UI easing).
    const cfx::Preset& warm = cfx::kPresets[3];
    check("warm-contrast", TuneContrast(warm.contrast), 1.06f);
    check("warm-saturation", TuneSaturation(warm.saturation), 1.1125f);
    const cfx::Preset& cool = cfx::kPresets[4];
    check("cool-contrast", TuneContrast(cool.contrast), 1.072f);
    check("cool-saturation", TuneSaturation(cool.saturation), 1.075f);
    const cfx::Preset& vivid = cfx::kPresets[5];
    check("vivid-contrast", TuneContrast(vivid.contrast), 1.152f);
    check("vivid-saturation", TuneSaturation(vivid.saturation), 1.3525f);
    const cfx::Preset& vintage = cfx::kPresets[6];
    check("vintage-contrast", TuneContrast(vintage.contrast), 0.94f);
    check("vintage-saturation", TuneSaturation(vintage.saturation), 0.78f);
    const cfx::Preset& bw = cfx::kPresets[7];
    check("bw-contrast", TuneContrast(bw.contrast), 1.14f);
    check("bw-saturation", TuneSaturation(bw.saturation), 0.0f);

    static_assert(sizeof(CB) == 352, "CB layout changed; update the Vulkan UBO and D3D12 slice size");
    static_assert(sizeof(CB) <= 512, "D3D12 constant-buffer slices are 512 bytes");

    // Keep the enum/table order in sync with the menus.
    if (cfx::kPresets[0].name != cfx::i18n::Key::PresetPick ||
        cfx::kPresets[1].name != cfx::i18n::Key::PresetNatural ||
        cfx::kPresets[2].name != cfx::i18n::Key::PresetRealistic ||
        cfx::kPresets[3].name != cfx::i18n::Key::PresetWarm ||
        cfx::kPresets[4].name != cfx::i18n::Key::PresetCool ||
        cfx::kPresets[5].name != cfx::i18n::Key::PresetVivid ||
        cfx::kPresets[6].name != cfx::i18n::Key::PresetVintage ||
        cfx::kPresets[7].name != cfx::i18n::Key::PresetBW ||
        cfx::kPresets[8].name != cfx::i18n::Key::PresetCustom) {
        ok = false;
        std::printf("FAIL preset order\n");
    }

    std::printf("RESULT: %s\n", ok ? "PASS" : "FAIL");
    return ok ? 0 : 1;
}
