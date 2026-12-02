// CameraFilters - tab inside OptiScaler's own in-game menu.
//
// OptiScaler's Plugin API is plain C and versioned by size, so the tab is drawn
// through api->* widgets instead of linking ImGui. Registering a tab (rather
// than opening a second ImGui overlay) means OptiScaler keeps ownership of the
// window proc, input, fonts, HDR and scaling.
//
// Note on localization: OptiScaler builds its font atlas with
// ImGui::GetGlyphRangesDefault() (Latin only), so Chinese labels cannot be
// rendered in its menu. The tab is therefore English-only; the standalone F12
// overlay still uses the bilingual strings.
#include "opti_menu.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <cstdio>
#include <cstring>

#include "filter.h"
#include "hooks.h"
#include "i18n.h"
#include "logg.h"
#include "settings.h"
#include "version.h"

namespace cfx {
namespace opti_menu {

namespace {

const OptiPluginApi* g_api = nullptr;
OptiPlugin* g_plugin = nullptr;
bool g_active = false;

char g_status[512] = { 0 };

using i18n::Key;

// ---------------------------------------------------------------------------
// Presets (same values as the standalone menu)
// ---------------------------------------------------------------------------
struct Preset {
    Key name;
    float exposure, temperature, tint, brightness, contrast, saturation, gamma;
    float sharpen, vignette, grain;
};

const Preset kPresets[] = {
    { Key::PresetWarm, 0.15f, 0.18f, 0.00f, 0.00f, 1.05f, 1.10f, 1.00f, 0.30f, 0.40f, 0.00f },
    { Key::PresetCool, 0.00f, -0.18f, -0.05f, 0.00f, 1.08f, 1.15f, 1.00f, 0.20f, 0.30f, 0.00f },
    { Key::PresetCinematic, 0.00f, 0.05f, 0.00f, -0.02f, 1.18f, 0.85f, 1.02f, 0.40f, 0.70f, 0.08f },
    { Key::PresetVintage, -0.05f, 0.12f, 0.00f, -0.05f, 1.10f, 0.75f, 1.05f, 0.10f, 0.80f, 0.15f },
    { Key::PresetBW, 0.00f, 0.00f, 0.00f, 0.00f, 1.10f, 0.00f, 1.00f, 0.50f, 0.50f, 0.10f },
};

void ApplyPreset(const Preset& p)
{
    g_settings.exposure = p.exposure;
    g_settings.temperature = p.temperature;
    g_settings.tint = p.tint;
    g_settings.brightness = p.brightness;
    g_settings.contrast = p.contrast;
    g_settings.saturation = p.saturation;
    g_settings.gamma = p.gamma;
    g_settings.sharpenAmount = p.sharpen;
    g_settings.vignetteStrength = p.vignette;
    g_settings.grainAmount = p.grain;

    settings::SetFloat("Exposure", p.exposure);
    settings::SetFloat("Temperature", p.temperature);
    settings::SetFloat("Tint", p.tint);
    settings::SetFloat("Brightness", p.brightness);
    settings::SetFloat("Contrast", p.contrast);
    settings::SetFloat("Saturation", p.saturation);
    settings::SetFloat("Gamma", p.gamma);
    settings::SetFloat("SharpenAmount", p.sharpen);
    settings::SetFloat("VignetteStrength", p.vignette);
    settings::SetFloat("GrainAmount", p.grain);
}

// ---------------------------------------------------------------------------
// LUT
// ---------------------------------------------------------------------------
void ReloadLut()
{
    settings::SetString("LutPath", g_settings.lutPath);

    if (!g_settings.lutPath[0]) {
        filter::ClearLut();
        snprintf(g_status, sizeof(g_status), "%s", i18n::Tr(Key::LutCleared));
        return;
    }

    char err[512] = { 0 };
    if (filter::LoadLutFromFile(g_settings.lutPath, err, sizeof(err)))
        snprintf(g_status, sizeof(g_status), "%s", i18n::Tr(Key::LutLoaded));
    else
        snprintf(g_status, sizeof(g_status), "%s%s", i18n::Tr(Key::LutLoadFailed), err);
}

// ---------------------------------------------------------------------------
// Widget helpers
// ---------------------------------------------------------------------------
void Section(const char* title)
{
    if (g_api && g_api->Section)
        g_api->Section(title);
}

void TextDisabled(const char* text)
{
    if (g_api && g_api->TextDisabled)
        g_api->TextDisabled(text);
}

void Tooltip(const char* text)
{
    if (g_api && g_api->ItemTooltip)
        g_api->ItemTooltip(text);
}

// Slider that writes the value to CameraFilters.ini once the user releases it,
// instead of on every frame of the drag (WritePrivateProfileString does real
// file I/O).
void Slider(const char* label, float* value, float minValue, float maxValue, const char* format, const char* key)
{
    if (!g_api || !g_api->SliderFloat)
        return;
    g_api->SliderFloat(label, value, minValue, maxValue, format);
    if (g_api->ItemDeactivatedAfterEdit && g_api->ItemDeactivatedAfterEdit())
        settings::SetFloat(key, *value);
}

void DrawColorSection()
{
    Section(i18n::Tr(Key::ColorSection));

    // Saturation / Vibrance share one amount slider; the mode picks the formula.
    static const char* kAmountModes[] = { "Saturation", "Vibrance" };
    int amountMode = g_settings.vibranceMode ? 1 : 0;
    if (g_api->Combo && g_api->Combo("Amount mode", &amountMode, kAmountModes, 2, nullptr)) {
        g_settings.vibranceMode = amountMode == 1;
        settings::SetBool("VibranceMode", g_settings.vibranceMode);
    }
    Tooltip("Saturation: uniform. Vibrance: protects already-saturated colors and skin tones.");

    Slider(i18n::Tr(Key::Exposure), &g_settings.exposure, -3.0f, 3.0f, "%.2f", "Exposure");
    Slider(i18n::Tr(Key::Temperature), &g_settings.temperature, -1.0f, 1.0f, "%.2f", "Temperature");
    Slider(i18n::Tr(Key::Tint), &g_settings.tint, -1.0f, 1.0f, "%.2f", "Tint");
    Slider(i18n::Tr(Key::Brightness), &g_settings.brightness, -1.0f, 1.0f, "%.2f", "Brightness");
    Slider(i18n::Tr(Key::Contrast), &g_settings.contrast, 0.5f, 1.5f, "%.2f", "Contrast");
    Slider("Amount", &g_settings.saturation, 0.0f, 2.0f, "%.2f", "Saturation");
    Slider(i18n::Tr(Key::Gamma), &g_settings.gamma, 0.5f, 2.0f, "%.2f", "Gamma");
}

void DrawAdvancedColorSection()
{
    Section("Advanced color");

    bool adv = g_settings.advancedColor;
    if (g_api->Checkbox && g_api->Checkbox("Lift / Gamma / Gain + Levels", &adv)) {
        g_settings.advancedColor = adv;
        settings::SetBool("AdvancedColor", adv);
    }
    Tooltip("Optional three-way grading and levels on top of Exposure/Contrast.");

    if (g_settings.advancedColor) {
        if (g_api->ColorEdit && g_api->ColorEdit("Lift", g_settings.lggLift, false)) {
            settings::SetFloat("LggLiftR", g_settings.lggLift[0]);
            settings::SetFloat("LggLiftG", g_settings.lggLift[1]);
            settings::SetFloat("LggLiftB", g_settings.lggLift[2]);
        }
        if (g_api->ColorEdit && g_api->ColorEdit("Gain", g_settings.lggGain, false)) {
            settings::SetFloat("LggGainR", g_settings.lggGain[0]);
            settings::SetFloat("LggGainG", g_settings.lggGain[1]);
            settings::SetFloat("LggGainB", g_settings.lggGain[2]);
        }
        Slider("Gamma R", &g_settings.lggGamma[0], 0.2f, 3.0f, "%.2f", "LggGammaR");
        Slider("Gamma G", &g_settings.lggGamma[1], 0.2f, 3.0f, "%.2f", "LggGammaG");
        Slider("Gamma B", &g_settings.lggGamma[2], 0.2f, 3.0f, "%.2f", "LggGammaB");
        Slider("Levels black", &g_settings.levelBlack, 0.0f, 0.5f, "%.3f", "LevelBlack");
        Slider("Levels white", &g_settings.levelWhite, 0.5f, 2.0f, "%.2f", "LevelWhite");
        Slider("Levels midtone", &g_settings.levelMid, 0.2f, 3.0f, "%.2f", "LevelMid");
    }

    static const char* kCurves[] = { "Off", "ACES", "Reinhard", "Filmic" };
    int curve = g_settings.toneCurve;
    if (curve < 0 || curve > 3)
        curve = 0;
    if (g_api->Combo && g_api->Combo("Tone curve", &curve, kCurves, 4, nullptr)) {
        g_settings.toneCurve = curve;
        settings::SetInt("ToneCurve", curve);
    }
    Slider("Curve strength", &g_settings.curveStrength, 0.0f, 1.0f, "%.2f", "CurveStrength");
}

void DrawSharpenSection()
{
    Section(i18n::Tr(Key::SharpenSection));

    static const char* kModes[] = { "Unsharp mask", "CAS" };
    int mode = g_settings.casEnabled ? 1 : 0;
    if (g_api->Combo && g_api->Combo("Sharpen mode", &mode, kModes, 2, nullptr)) {
        g_settings.casEnabled = mode == 1;
        settings::SetBool("CasEnable", g_settings.casEnabled);
    }
    Tooltip("CAS (contrast-adaptive sharpening) is cleaner than the unsharp mask.");

    Slider(i18n::Tr(Key::SharpenAmount), &g_settings.sharpenAmount, 0.0f, 1.5f, "%.2f", "SharpenAmount");
    Slider(i18n::Tr(Key::SharpenRadius), &g_settings.sharpenRadius, 1.0f, 3.0f, "%.1f", "SharpenRadius");
    TextDisabled(i18n::Tr(Key::SharpenTooltip));
}

void DrawDebandSection()
{
    Section("Deband");

    bool on = g_settings.debandEnabled;
    if (g_api->Checkbox && g_api->Checkbox("Enable deband", &on)) {
        g_settings.debandEnabled = on;
        settings::SetBool("DebandEnable", on);
    }
    Tooltip("Edge-preserving 3x3 average: removes gradient banding without blurring edges.");

    if (g_settings.debandEnabled) {
        Slider("Threshold", &g_settings.debandThreshold, 0.0f, 0.2f, "%.3f", "DebandThreshold");
        Slider("Radius", &g_settings.debandRadius, 1.0f, 4.0f, "%.1f", "DebandRadius");
    }
}

void DrawClaritySection()
{
    Section("Clarity");

    Slider("Clarity", &g_settings.clarity, 0.0f, 1.0f, "%.2f", "Clarity");
    Slider("Clarity radius", &g_settings.clarityRadius, 1.0f, 8.0f, "%.1f", "ClarityRadius");
    TextDisabled("Local contrast: adds depth without the halo of global sharpening.");
}

void DrawVignetteSection()
{
    Section(i18n::Tr(Key::VignetteSection));

    Slider(i18n::Tr(Key::VignetteStrength), &g_settings.vignetteStrength, 0.0f, 1.0f, "%.2f", "VignetteStrength");
    Slider(i18n::Tr(Key::VignetteRadius), &g_settings.vignetteRadius, 0.2f, 1.5f, "%.2f", "VignetteRadius");

    if (g_api->ColorEdit &&
        g_api->ColorEdit(i18n::Tr(Key::VignetteColor), g_settings.vignetteColor, false)) {
        g_settings.vignetteColor[3] = 1.0f;
        if (g_api->ItemDeactivatedAfterEdit && g_api->ItemDeactivatedAfterEdit()) {
            settings::SetFloat("VignetteR", g_settings.vignetteColor[0]);
            settings::SetFloat("VignetteG", g_settings.vignetteColor[1]);
            settings::SetFloat("VignetteB", g_settings.vignetteColor[2]);
        }
    }
}

void DrawGrainSection()
{
    Section(i18n::Tr(Key::GrainSection));

    Slider(i18n::Tr(Key::GrainAmount), &g_settings.grainAmount, 0.0f, 0.5f, "%.3f", "GrainAmount");
    TextDisabled(i18n::Tr(Key::GrainTooltip));
}

void DrawBloomSection()
{
    Section(i18n::Tr(Key::BloomSection));

    bool enabled = g_settings.bloomEnabled;
    if (g_api->Checkbox && g_api->Checkbox(i18n::Tr(Key::BloomEnable), &enabled)) {
        g_settings.bloomEnabled = enabled;
        settings::SetBool("BloomEnable", enabled);
    }
    Slider(i18n::Tr(Key::BloomThreshold), &g_settings.bloomThreshold, 0.5f, 3.0f, "%.2f", "BloomThreshold");
    Slider(i18n::Tr(Key::BloomIntensity), &g_settings.bloomIntensity, 0.0f, 1.5f, "%.2f", "BloomIntensity");
    Slider(i18n::Tr(Key::BloomRadius), &g_settings.bloomRadius, 0.5f, 3.0f, "%.2f", "BloomRadius");

    bool ms = g_settings.multiScaleBloom;
    if (g_api->Checkbox && g_api->Checkbox("Multi-scale bloom", &ms)) {
        g_settings.multiScaleBloom = ms;
        settings::SetBool("MultiScaleBloom", ms);
    }
    Tooltip("Adds two wider bloom taps in the composite for a softer, film-like glow.");
}

void DrawDofSection()
{
    Section(i18n::Tr(Key::DofSection));

    bool enabled = g_settings.dofEnabled;
    if (g_api->Checkbox && g_api->Checkbox(i18n::Tr(Key::DofEnable), &enabled)) {
        g_settings.dofEnabled = enabled;
        settings::SetBool("DofEnable", enabled);
    }
    Slider(i18n::Tr(Key::DofStrength), &g_settings.dofStrength, 0.0f, 1.0f, "%.2f", "DofStrength");
    Slider(i18n::Tr(Key::DofFocusX), &g_settings.dofFocusX, 0.0f, 1.0f, "%.2f", "DofFocusX");
    Slider(i18n::Tr(Key::DofFocusY), &g_settings.dofFocusY, 0.0f, 1.0f, "%.2f", "DofFocusY");
    Slider(i18n::Tr(Key::DofFocusRadius), &g_settings.dofFocusRadius, 0.02f, 0.8f, "%.2f", "DofFocusRadius");
    Slider(i18n::Tr(Key::DofBlurScale), &g_settings.dofBlurScale, 0.2f, 4.0f, "%.2f", "DofBlurScale");
    TextDisabled(i18n::Tr(Key::DofTooltip));
}

void DrawLutSection()
{
    Section(i18n::Tr(Key::LutSection));

    bool edited = false;
    if (g_api->InputText)
        edited = g_api->InputText(i18n::Tr(Key::LutPath), g_settings.lutPath, sizeof(g_settings.lutPath));
    Tooltip(i18n::Tr(Key::LutTooltip));
    // Apply once the text field loses focus, not on every keystroke.
    if (edited && g_api->ItemDeactivatedAfterEdit && g_api->ItemDeactivatedAfterEdit())
        ReloadLut();

    if (g_api->Button && g_api->Button(i18n::Tr(Key::LutReload)))
        ReloadLut();
    if (g_api->SameLine)
        g_api->SameLine();
    if (g_api->Button && g_api->Button(i18n::Tr(Key::LutClear))) {
        g_settings.lutPath[0] = '\0';
        ReloadLut();
    }
    if (g_status[0])
        TextDisabled(g_status);
}

void DrawHdrSection()
{
    Section("HDR (PQ)");

    Slider("Paper white (nits)", &g_settings.hdrPaperWhite, 100.0f, 500.0f, "%.0f", "HdrPaperWhite");
    Slider("Peak nits (0 = auto)", &g_settings.hdrPeakNits, 0.0f, 4000.0f, "%.0f", "HdrPeakNits");
    Slider("Black point", &g_settings.hdrBlack, 0.0f, 0.1f, "%.3f", "HdrBlack");
    Slider("Local tone map", &g_settings.hdrLocal, 0.0f, 1.0f, "%.2f", "HdrLocal");
    Slider("Local radius (px)", &g_settings.hdrLocalRadius, 1.0f, 16.0f, "%.0f", "HdrLocalRadius");
    TextDisabled("Only active on HDR10 (PQ) swap chains: decodes PQ, grades in linear, soft-shoulder tone maps, re-encodes.");
}

void DrawOtherSection()
{
    Section(i18n::Tr(Key::OtherSection));

    bool srgb = g_settings.srgbInput;
    if (g_api->Checkbox && g_api->Checkbox("sRGB input (UNORM swap chain)", &srgb)) {
        g_settings.srgbInput = srgb;
        settings::SetBool("SrgbInput", srgb);
    }
    Tooltip("Only for R8G8B8A8_UNORM games whose output is sRGB-encoded. "
            "_SRGB formats are already converted by the GPU.");

    bool dedup = g_settings.fgDedup;
    if (g_api->Checkbox && g_api->Checkbox("Filter once per frame (FG dedup)", &dedup)) {
        g_settings.fgDedup = dedup;
        settings::SetBool("FgDedup", dedup);
    }
    Tooltip("Skips a repeat present of the same back buffer within 1 ms. "
            "Keeps frame generation from paying the filter cost twice.");

    // The tab has no F12/standalone entry: OptiScaler's menu font is Latin-only
    // and its plugin API cannot register a CJK font, so the tab is English.
    TextDisabled("UI language: English (OptiScaler's menu font is Latin-only).");

    long hooked = hooks::HookedSwapChainCount();
    char buf[160];
    if (hooked > 0) {
        snprintf(buf, sizeof(buf), i18n::Tr(Key::StatusHooked), static_cast<int>(hooked));
        TextDisabled(buf);
    } else {
        TextDisabled(i18n::Tr(Key::StatusNoSwapchain));
    }

    snprintf(buf, sizeof(buf), "Version: %s", CFX_VERSION);
    TextDisabled(buf);
    snprintf(buf, sizeof(buf), "INI: %s", settings::IniPath());
    TextDisabled(buf);
}

void DrawTab(void*)
{
    if (!g_api || !g_active)
        return;

    try {
        Section(i18n::Tr(Key::Title));

        bool enabled = g_settings.enabled;
        if (g_api->Checkbox && g_api->Checkbox(i18n::Tr(Key::EnableFilters), &enabled)) {
            g_settings.enabled = enabled;
            settings::SetBool("Enable", enabled);
        }
        Tooltip(i18n::Tr(Key::EnableTooltip));

        // Presets ----------------------------------------------------------
        Section(i18n::Tr(Key::PresetSection));
        static int presetSelection = 0;
        const char* presets[] = {
            i18n::Tr(Key::PresetPick),      i18n::Tr(Key::PresetWarm),    i18n::Tr(Key::PresetCool),
            i18n::Tr(Key::PresetCinematic), i18n::Tr(Key::PresetVintage), i18n::Tr(Key::PresetBW),
        };
        if (g_api->Combo && g_api->Combo("##preset", &presetSelection, presets, 6, nullptr)) {
            if (presetSelection >= 1 && presetSelection <= 5)
                ApplyPreset(kPresets[presetSelection - 1]);
            presetSelection = 0;
        }
        TextDisabled(i18n::Tr(Key::PresetTooltip));

        if (g_api->Button && g_api->Button(i18n::Tr(Key::SaveSettings))) {
            filter::SaveSettingsToIni();
            snprintf(g_status, sizeof(g_status), "%s", i18n::Tr(Key::SaveDone));
        }
        if (g_api->SameLine)
            g_api->SameLine();
        if (g_api->Button && g_api->Button("Reset all")) {
            filter::ResetToDefaults();
            snprintf(g_status, sizeof(g_status), "%s", i18n::Tr(Key::ResetDone));
        }
        if (g_status[0])
            TextDisabled(g_status);

        // ReShade-style order: output/HDR -> color/tonemap -> sharpen ->
        // clarity/deband -> bloom/DoF -> vignette/grain -> LUT -> misc.
        DrawHdrSection();
        DrawColorSection();
        DrawAdvancedColorSection();
        DrawSharpenSection();
        DrawClaritySection();
        DrawDebandSection();
        DrawBloomSection();
        DrawDofSection();
        DrawVignetteSection();
        DrawGrainSection();
        DrawLutSection();
        DrawOtherSection();
    } catch (...) {
        // A widget must never take the game down.
    }
}

bool HasRequiredApi(const OptiPluginApi* api)
{
    return api && OPTI_API_HAS(api, RegisterTab) && OPTI_API_HAS(api, Section) &&
           OPTI_API_HAS(api, SameLine) && OPTI_API_HAS(api, ItemTooltip) &&
           OPTI_API_HAS(api, ItemDeactivatedAfterEdit) && OPTI_API_HAS(api, TextDisabled) &&
           OPTI_API_HAS(api, Button) && OPTI_API_HAS(api, Checkbox) && OPTI_API_HAS(api, SliderFloat) &&
           OPTI_API_HAS(api, Combo) && OPTI_API_HAS(api, InputText) && OPTI_API_HAS(api, ColorEdit);
}

} // namespace

bool Register(const OptiPluginApi* api, OptiPlugin* plugin)
{
    if (g_active)
        return true;
    if (!plugin || !HasRequiredApi(api)) {
        logg::Write("opti_menu: OptiScaler Plugin API is too old (need RegisterTab + widget API)");
        return false;
    }

    g_api = api;
    g_plugin = plugin;

    const bool ok = api->RegisterTab(plugin, "Camera Filters",
                                     "ReShade-style camera filters: color, sharpen, vignette, grain, bloom, DoF, LUT",
                                     &DrawTab, nullptr);
    if (!ok) {
        logg::Write("opti_menu: RegisterTab failed");
        g_api = nullptr;
        g_plugin = nullptr;
        return false;
    }

    g_active = true;
    logg::Write("opti_menu: registered tab in the OptiScaler menu (API v%u, size %u)", api->version, api->size);
    return true;
}

bool Active()
{
    return g_active;
}

} // namespace opti_menu
} // namespace cfx
