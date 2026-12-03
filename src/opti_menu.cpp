// CameraFilters - tab inside OptiScaler's own in-game menu.
//
// OptiScaler's Plugin API is plain C and versioned by size, so the tab is drawn
// through api->* widgets instead of linking ImGui. Registering a tab (rather
// than opening a second ImGui overlay) means OptiScaler keeps ownership of the
// window proc, input, fonts, HDR and scaling.
//
// Note on localization: older OptiScaler builds create the menu font atlas from
// ImGui::GetGlyphRangesDefault() (Latin only). Current builds load
// [Menu] TTFFontPath and merge CJK glyphs on demand, so we localize the tab and
// offer a one-click button that writes TTFFontPath into OptiScaler.ini.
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
#include <string>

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
// OptiScaler.ini CJK font configuration
//
// OptiScaler loads its menu font from [Menu] UseHQFont / TTFFontPath. Its
// nightly ImGui backend loads CJK glyphs on demand, so pointing TTFFontPath at
// a system CJK font and restarting makes the tab render Chinese/Japanese.
// We never inject fonts ourselves; we only make sure the config is present.
//
// Design note: this workflow was inspired by OpenRR-ASI (TheAutomatic,
// PolyForm Noncommercial 1.0.0). The implementation below is original to
// CameraFilters; no OpenRR-ASI source code is included. See LICENSES/README.md.
// ---------------------------------------------------------------------------
bool g_optiFontReadyAtLaunch = false;
bool g_fontConfiguredPendingRestart = false;
std::string g_fontError;
ULONGLONG g_lastFontGuard = 0;

std::wstring Utf8ToWide(const char* s)
{
    if (!s || !*s)
        return {};
    const int n = MultiByteToWideChar(CP_UTF8, 0, s, -1, nullptr, 0);
    if (n <= 0)
        return {};
    std::wstring w(static_cast<size_t>(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s, -1, w.data(), n);
    w.resize(static_cast<size_t>(n - 1));
    return w;
}

std::string WideToUtf8(const std::wstring& w)
{
    if (w.empty())
        return {};
    const int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), -1, nullptr, 0, nullptr, nullptr);
    if (n <= 0)
        return {};
    std::string s(static_cast<size_t>(n), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), -1, s.data(), n, nullptr, nullptr);
    s.resize(static_cast<size_t>(n - 1));
    return s;
}

std::wstring TrimW(std::wstring s)
{
    const size_t a = s.find_first_not_of(L" \t\r\n");
    if (a == std::wstring::npos)
        return {};
    const size_t b = s.find_last_not_of(L" \t\r\n");
    return s.substr(a, b - a + 1);
}

std::wstring OptiIniPathW()
{
    std::wstring p = Utf8ToWide(settings::IniPath());
    const size_t slash = p.find_last_of(L"\\/");
    if (slash != std::wstring::npos)
        p.resize(slash + 1);
    return p + L"OptiScaler.ini";
}

std::wstring ReadIniW(const std::wstring& path, const wchar_t* section, const wchar_t* key)
{
    wchar_t buf[1024] = {};
    GetPrivateProfileStringW(section, key, L"", buf, 1024, path.c_str());
    return TrimW(buf);
}

bool WriteIniW(const std::wstring& path, const wchar_t* section, const wchar_t* key, const std::wstring& value)
{
    return WritePrivateProfileStringW(section, key, value.c_str(), path.c_str()) != FALSE;
}

bool FileExistsW(const std::wstring& path)
{
    return !path.empty() && GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES;
}

bool OptiFontReady()
{
    const std::wstring ini = OptiIniPathW();
    const std::wstring hq = ReadIniW(ini, L"Menu", L"UseHQFont");
    if (hq == L"false" || hq == L"0" || hq == L"off" || hq == L"no")
        return false;
    const std::wstring font = ReadIniW(ini, L"Menu", L"TTFFontPath");
    return !font.empty() && font != L"auto" && FileExistsW(font);
}

std::wstring PickCjkFontW(int language)
{
    wchar_t winDir[MAX_PATH] = {};
    GetWindowsDirectoryW(winDir, MAX_PATH);
    const std::wstring dir = std::wstring(winDir) + L"\\Fonts\\";
    const wchar_t* zh[] = { L"msyh.ttc", L"msyhbd.ttc", L"simhei.ttf", L"simsun.ttc", nullptr };
    const wchar_t* ja[] = { L"YuGothR.ttc", L"YuGothM.ttc", L"meiryo.ttc", L"msgothic.ttc", L"msmincho.ttc", nullptr };
    const wchar_t* any[] = { L"msyh.ttc", L"simhei.ttf", L"msgothic.ttc", L"malgun.ttf", L"simsun.ttc", nullptr };
    const wchar_t** lists[3] = { language == 3 ? ja : zh, language == 3 ? zh : ja, any };
    for (const wchar_t** list : lists) {
        for (int i = 0; list[i]; ++i) {
            const std::wstring p = dir + list[i];
            if (FileExistsW(p))
                return p;
        }
    }
    return {};
}

void ConfigureCjkFont(int language, std::string& error)
{
    const std::wstring font = PickCjkFontW(language);
    if (font.empty()) {
        error = i18n::Tr3("No CJK font found in C:\\Windows\\Fonts.",
                          "在 C:\\Windows\\Fonts 中未找到 CJK 字体。",
                          "C:\\Windows\\Fonts にCJKフォントが見つかりません。");
        return;
    }
    const std::wstring ini = OptiIniPathW();
    if (!WriteIniW(ini, L"Menu", L"UseHQFont", L"true") ||
        !WriteIniW(ini, L"Menu", L"TTFFontPath", font)) {
        error = i18n::Tr3("Could not write OptiScaler.ini. Check file permissions.",
                          "无法写入 OptiScaler.ini，请检查文件权限。",
                          "OptiScaler.ini に書き込めません。権限を確認してください。");
        return;
    }
    const std::string utf8 = WideToUtf8(font);
    std::snprintf(g_settings.cjkFontPath, sizeof(g_settings.cjkFontPath), "%s", utf8.c_str());
    settings::SetString("CjkFontPath", g_settings.cjkFontPath);
    error.clear();
    logg::Write("opti_menu: configured OptiScaler.ini [Menu] TTFFontPath = %s", utf8.c_str());
}

// If OptiScaler saves its config and resets TTFFontPath to auto, put it back.
// Only runs for CJK languages with a stored path; never overrides a custom font.
void TickFontGuard()
{
    if (static_cast<int>(i18n::Language()) < 2 || !g_settings.cjkFontPath[0])
        return;
    const ULONGLONG now = GetTickCount64();
    if (now - g_lastFontGuard < 2000)
        return;
    g_lastFontGuard = now;
    const std::wstring ini = OptiIniPathW();
    const std::wstring cur = ReadIniW(ini, L"Menu", L"TTFFontPath");
    if (!cur.empty() && cur != L"auto")
        return;
    const std::wstring font = Utf8ToWide(g_settings.cjkFontPath);
    if (!FileExistsW(font))
        return;
    WriteIniW(ini, L"Menu", L"UseHQFont", L"true");
    WriteIniW(ini, L"Menu", L"TTFFontPath", font);
    logg::Write("opti_menu: restored OptiScaler.ini [Menu] TTFFontPath");
}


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

void TextColored(float r, float g, float b, float a, const char* text)
{
    if (g_api && g_api->TextColored)
        g_api->TextColored(r, g, b, a, text);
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
    const char* kAmountModes[] = { i18n::Tr3("Saturation", "饱和度", "彩度"),
                                   i18n::Tr3("Vibrance", "鲜艳度", "自然な彩度") };
    int amountMode = g_settings.vibranceMode ? 1 : 0;
    if (g_api->Combo && g_api->Combo(i18n::Tr3("Amount mode", "强度模式", "強度モード"), &amountMode, kAmountModes, 2, nullptr)) {
        g_settings.vibranceMode = amountMode == 1;
        settings::SetBool("VibranceMode", g_settings.vibranceMode);
    }
    Tooltip(i18n::Tr3("Saturation: uniform. Vibrance: protects already-saturated colors and skin tones.",
                      "饱和度：均匀调整。鲜艳度：保护已经饱和的颜色和肤色。",
                      "彩度：均一に調整。自然な彩度：既に彩度が高い色と肌色を保護します。"));

    Slider(i18n::Tr(Key::Exposure), &g_settings.exposure, -3.0f, 3.0f, "%.2f", "Exposure");
    Slider(i18n::Tr(Key::Temperature), &g_settings.temperature, -1.0f, 1.0f, "%.2f", "Temperature");
    Slider(i18n::Tr(Key::Tint), &g_settings.tint, -1.0f, 1.0f, "%.2f", "Tint");
    Slider(i18n::Tr(Key::Brightness), &g_settings.brightness, -1.0f, 1.0f, "%.2f", "Brightness");
    Slider(i18n::Tr(Key::Contrast), &g_settings.contrast, 0.5f, 1.5f, "%.2f", "Contrast");
    Slider(i18n::Tr3("Amount", "强度", "強度"), &g_settings.saturation, 0.0f, 2.0f, "%.2f", "Saturation");
    Slider(i18n::Tr(Key::Gamma), &g_settings.gamma, 0.5f, 2.0f, "%.2f", "Gamma");
}

void DrawAdvancedColorSection()
{
    Section(i18n::Tr3("Advanced color", "高级调色", "高度な色調整"));

    bool adv = g_settings.advancedColor;
    if (g_api->Checkbox && g_api->Checkbox(i18n::Tr3("Lift / Gamma / Gain + Levels", "提升/伽马/增益 + 色阶", "リフト/ガンマ/ゲイン + レベル"), &adv)) {
        g_settings.advancedColor = adv;
        settings::SetBool("AdvancedColor", adv);
    }
    Tooltip(i18n::Tr3("Optional three-way grading and levels on top of Exposure/Contrast.",
                      "在曝光/对比度之上可选的三向调色和色阶。",
                      "露出/コントラストに加える任意の3ウェイ調色とレベル。"));

    if (g_settings.advancedColor) {
        if (g_api->ColorEdit && g_api->ColorEdit(i18n::Tr3("Lift", "提升", "リフト"), g_settings.lggLift, false)) {
            if (g_api->ItemDeactivatedAfterEdit && g_api->ItemDeactivatedAfterEdit()) {
                settings::SetFloat("LggLiftR", g_settings.lggLift[0]);
                settings::SetFloat("LggLiftG", g_settings.lggLift[1]);
                settings::SetFloat("LggLiftB", g_settings.lggLift[2]);
            }
        }
        if (g_api->ColorEdit && g_api->ColorEdit(i18n::Tr3("Gain", "增益", "ゲイン"), g_settings.lggGain, false)) {
            if (g_api->ItemDeactivatedAfterEdit && g_api->ItemDeactivatedAfterEdit()) {
                settings::SetFloat("LggGainR", g_settings.lggGain[0]);
                settings::SetFloat("LggGainG", g_settings.lggGain[1]);
                settings::SetFloat("LggGainB", g_settings.lggGain[2]);
            }
        }
        Slider(i18n::Tr3("Gamma R", "伽马 R", "ガンマ R"), &g_settings.lggGamma[0], 0.2f, 3.0f, "%.2f", "LggGammaR");
        Slider(i18n::Tr3("Gamma G", "伽马 G", "ガンマ G"), &g_settings.lggGamma[1], 0.2f, 3.0f, "%.2f", "LggGammaG");
        Slider(i18n::Tr3("Gamma B", "伽马 B", "ガンマ B"), &g_settings.lggGamma[2], 0.2f, 3.0f, "%.2f", "LggGammaB");
        Slider(i18n::Tr3("Levels black", "色阶 黑场", "レベル 黒"), &g_settings.levelBlack, 0.0f, 0.5f, "%.3f", "LevelBlack");
        Slider(i18n::Tr3("Levels white", "色阶 白场", "レベル 白"), &g_settings.levelWhite, 0.5f, 2.0f, "%.2f", "LevelWhite");
        Slider(i18n::Tr3("Levels midtone", "色阶 中间调", "レベル 中間"), &g_settings.levelMid, 0.2f, 3.0f, "%.2f", "LevelMid");
    }

    const char* kCurves[] = { i18n::Tr3("Off", "关闭", "オフ"), "ACES", "Reinhard", "Filmic" };
    int curve = g_settings.toneCurve;
    if (curve < 0 || curve > 3)
        curve = 0;
    if (g_api->Combo && g_api->Combo(i18n::Tr3("Tone curve", "色调曲线", "トーンカーブ"), &curve, kCurves, 4, nullptr)) {
        g_settings.toneCurve = curve;
        settings::SetInt("ToneCurve", curve);
    }
    Slider(i18n::Tr3("Curve strength", "曲线强度", "カーブ強度"), &g_settings.curveStrength, 0.0f, 1.0f, "%.2f", "CurveStrength");
}

void DrawSharpenSection()
{
    Section(i18n::Tr(Key::SharpenSection));

    const char* kModes[] = { i18n::Tr3("Unsharp mask", "非锐化掩膜", "アンシャープマスク"), "CAS" };
    int mode = g_settings.casEnabled ? 1 : 0;
    if (g_api->Combo && g_api->Combo(i18n::Tr3("Sharpen mode", "锐化模式", "シャープモード"), &mode, kModes, 2, nullptr)) {
        g_settings.casEnabled = mode == 1;
        settings::SetBool("CasEnable", g_settings.casEnabled);
    }
    Tooltip(i18n::Tr3("CAS (contrast-adaptive sharpening) is cleaner than the unsharp mask.",
                      "CAS（对比度自适应锐化）比非锐化掩膜更干净。",
                      "CAS（コントラスト適応シャープニング）はアンシャープマスクより自然です。"));

    Slider(i18n::Tr(Key::SharpenAmount), &g_settings.sharpenAmount, 0.0f, 1.5f, "%.2f", "SharpenAmount");
    Slider(i18n::Tr(Key::SharpenRadius), &g_settings.sharpenRadius, 1.0f, 3.0f, "%.1f", "SharpenRadius");
    TextDisabled(i18n::Tr(Key::SharpenTooltip));
}

void DrawDebandSection()
{
    Section(i18n::Tr3("Deband", "去色带", "バンディング除去"));

    bool on = g_settings.debandEnabled;
    if (g_api->Checkbox && g_api->Checkbox(i18n::Tr3("Enable deband", "启用去色带", "バンディング除去を有効にする"), &on)) {
        g_settings.debandEnabled = on;
        settings::SetBool("DebandEnable", on);
    }
    Tooltip(i18n::Tr3("Edge-preserving 3x3 average: removes gradient banding without blurring edges.",
                      "保边 3x3 平均：去除渐变条带而不会模糊边缘。",
                      "エッジ保持 3x3 平均：エッジをぼかさずグラデーションのバンディングを除去します。"));

    if (g_settings.debandEnabled) {
        Slider(i18n::Tr3("Threshold", "阈值", "しきい値"), &g_settings.debandThreshold, 0.0f, 0.2f, "%.3f", "DebandThreshold");
        Slider(i18n::Tr3("Radius", "半径", "半径"), &g_settings.debandRadius, 1.0f, 4.0f, "%.1f", "DebandRadius");
    }
}

void DrawClaritySection()
{
    Section(i18n::Tr3("Clarity", "清晰度", "クラリティ"));

    Slider(i18n::Tr3("Clarity", "清晰度", "クラリティ"), &g_settings.clarity, 0.0f, 1.0f, "%.2f", "Clarity");
    Slider(i18n::Tr3("Clarity radius", "清晰度半径", "クラリティ半径"), &g_settings.clarityRadius, 1.0f, 8.0f, "%.1f", "ClarityRadius");
    TextDisabled(i18n::Tr3("Local contrast: adds depth without the halo of global sharpening.",
                           "局部对比度：增加层次感，没有全局锐化的光晕。",
                           "局所コントラスト：グローバルシャープのハローなしで奥行きを追加します。"));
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
    if (g_api->Checkbox && g_api->Checkbox(i18n::Tr3("Multi-scale bloom", "多尺度泛光", "マルチスケールブルーム"), &ms)) {
        g_settings.multiScaleBloom = ms;
        settings::SetBool("MultiScaleBloom", ms);
    }
    Tooltip(i18n::Tr3("Adds two wider bloom taps in the composite for a softer, film-like glow.",
                      "在合成阶段增加两个更宽的泛光采样，形成更柔和、胶片感的光晕。",
                      "合成時に広いブルームタップを2つ追加し、より柔らかなフィルム風のグローにします。"));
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
    Section(i18n::Tr3("HDR (PQ)", "HDR (PQ)", "HDR (PQ)"));

    const char* hdrModes[] = {
        i18n::Tr3("Auto (recommended)", "自动（推荐）", "自動（推奨）"),
        i18n::Tr3("HDR10 PQ", "HDR10 PQ", "HDR10 PQ"),
        i18n::Tr3("AutoHDR", "自动 HDR", "オート HDR"),
        i18n::Tr3("SDR", "SDR", "SDR"),
    };
    int hdrMode = g_settings.hdrMode;
    if (hdrMode < 0 || hdrMode > 3)
        hdrMode = 0;
    if (g_api->Combo && g_api->Combo(i18n::Tr3("HDR mode", "HDR 模式", "HDR モード"), &hdrMode, hdrModes, 4, nullptr)) {
        g_settings.hdrMode = hdrMode;
        settings::SetInt("HdrMode", hdrMode);
        settings::SetBool("AutoHdr", hdrMode == 2); // legacy key
    }

    Slider(i18n::Tr3("Paper white (nits)", "纸张白 (尼特)", "ペーパーホワイト (nit)"), &g_settings.hdrPaperWhite, 100.0f, 500.0f, "%.0f", "HdrPaperWhite");
    Slider(i18n::Tr3("Peak nits (0 = auto)", "峰值尼特 (0 = 自动)", "ピーク nit (0 = 自動)"), &g_settings.hdrPeakNits, 0.0f, 4000.0f, "%.0f", "HdrPeakNits");
    Slider(i18n::Tr3("Black point", "黑场", "黒レベル"), &g_settings.hdrBlack, 0.0f, 0.1f, "%.3f", "HdrBlack");
    Slider(i18n::Tr3("Local tone map", "局部色调映射", "ローカルトーンマップ"), &g_settings.hdrLocal, 0.0f, 1.0f, "%.2f", "HdrLocal");
    Slider(i18n::Tr3("Local radius (px)", "局部半径 (像素)", "ローカル半径 (px)"), &g_settings.hdrLocalRadius, 1.0f, 16.0f, "%.0f", "HdrLocalRadius");
    Slider(i18n::Tr3("AutoHDR strength", "自动 HDR 强度", "オート HDR 強度"), &g_settings.autoHdrStrength, 0.0f, 1.0f, "%.2f", "AutoHdrStrength");
    Slider(i18n::Tr3("AutoHDR target", "自动 HDR 目标亮度", "オート HDR ターゲット"), &g_settings.autoHdrTarget, 0.10f, 0.30f, "%.2f", "AutoHdrTarget");

    const char* modeNote = i18n::Tr3("Auto: HDR10 PQ on PQ, scRGB on float, SDR on UNORM.",
                                     "自动：PQ 用 HDR10 PQ，浮点用 scRGB，UNORM 用 SDR。",
                                     "自動：PQ は HDR10 PQ、浮動小数点は scRGB、UNORM は SDR。");
    if (g_settings.hdrMode == 1)
        modeNote = i18n::Tr3("Native HDR: PQ on HDR10, scRGB on float; falls back to SDR on UNORM.",
                             "原生 HDR：HDR10 用 PQ，浮点用 scRGB；UNORM 回退到 SDR。",
                             "ネイティブ HDR：HDR10 は PQ、浮動小数点は scRGB。UNORM は SDR にフォールバック。");
    else if (g_settings.hdrMode == 2)
        modeNote = i18n::Tr3("Local adaptive HDR expansion; HDR10/scRGB only; falls back to SDR on UNORM.",
                             "局部自适应 HDR 扩展；仅 HDR10/scRGB；UNORM 回退到 SDR。",
                             "局所適応 HDR 拡張。HDR10/scRGB のみ。UNORM は SDR にフォールバック。");
    else if (g_settings.hdrMode == 3)
        modeNote = i18n::Tr3("Treat the frame as sRGB SDR; on HDR10/scRGB it re-encodes into the HDR container.",
                             "把画面当作 sRGB SDR；在 HDR10/scRGB 上会重新编码到 HDR 容器。",
                             "フレームを sRGB SDR として扱い、HDR10/scRGB では HDR コンテナに再エンコードします。");
    TextDisabled(modeNote);
}

void DrawLanguageSection()
{
    Section(i18n::Tr3("Language", "语言", "言語"));

    const bool ready = g_optiFontReadyAtLaunch;
    const char* items[4] = {
        i18n::Tr3("Auto", "自动", "自動"),
        "English",
        ready ? "中文" : "Chinese",
        ready ? "日本語" : "Japanese",
    };
    int sel = g_settings.language;
    if (sel < 0 || sel > 3)
        sel = 0;
    if (g_api->Combo && g_api->Combo("##cfx_lang", &sel, items, 4, nullptr)) {
        g_settings.language = sel;
        settings::SetInt("Language", sel);
        i18n::SetLanguage(static_cast<i18n::Lang>(sel));
        i18n::SetCjkAvailable(ready);
    }

    if (!ready) {
        TextColored(0.95f, 0.78f, 0.25f, 1.0f,
                    i18n::Tr3("OptiScaler's built-in font has Latin glyphs only. Configure "
                              "[Menu] TTFFontPath in OptiScaler.ini and restart to display this language.",
                              "OptiScaler 内置字体只有拉丁字形。请配置 OptiScaler.ini 的 [Menu] TTFFontPath 并重启游戏以显示该语言。",
                              "OptiScaler の内蔵フォントはラテン文字のみです。OptiScaler.ini の [Menu] TTFFontPath を設定してゲームを再起動してください。"));
        if (g_api->Button && g_api->Button(i18n::Tr3("Configure CJK Font in OptiScaler.ini",
                                                     "在 OptiScaler.ini 中配置 CJK 字体",
                                                     "OptiScaler.ini にCJKフォントを設定"))) {
            g_fontError.clear();
            // Resolve Auto to the actual system language so a Japanese Windows
            // gets Yu Gothic rather than a Chinese-only font.
            const int target = static_cast<int>(i18n::Language());
            ConfigureCjkFont(target >= 2 ? target : 2, g_fontError);
            if (g_fontError.empty())
                g_fontConfiguredPendingRestart = true;
        }
        if (g_fontConfiguredPendingRestart) {
            TextColored(0.45f, 0.85f, 0.45f, 1.0f,
                        i18n::Tr3("Updated OptiScaler.ini ([Menu] TTFFontPath). Restart the game to display non-Latin text.",
                                  "已更新 OptiScaler.ini（[Menu] TTFFontPath）。重启游戏即可显示中文。",
                                  "OptiScaler.ini（[Menu] TTFFontPath）を更新しました。ゲームを再起動すると日本語が表示されます。"));
        }
        if (!g_fontError.empty())
            TextColored(0.95f, 0.45f, 0.45f, 1.0f, g_fontError.c_str());
    } else {
        TextDisabled(i18n::Tr3("CJK font loaded from OptiScaler.ini.",
                               "已从 OptiScaler.ini 加载 CJK 字体。",
                               "OptiScaler.ini からCJKフォントを読み込みました。"));
    }
}

void DrawOtherSection()
{
    Section(i18n::Tr(Key::OtherSection));

    bool srgb = g_settings.srgbInput;
    if (g_api->Checkbox && g_api->Checkbox(i18n::Tr3("sRGB input (UNORM swap chain)", "sRGB 输入 (UNORM 交换链)", "sRGB 入力 (UNORM スワップチェーン)"), &srgb)) {
        g_settings.srgbInput = srgb;
        settings::SetBool("SrgbInput", srgb);
    }
    Tooltip(i18n::Tr3("Only for R8G8B8A8_UNORM games whose output is sRGB-encoded. "
                      "_SRGB formats are already converted by the GPU.",
                      "仅用于输出为 sRGB 编码的 R8G8B8A8_UNORM 游戏。"
                      "_SRGB 格式已由 GPU 转换。",
                      "出力が sRGB エンコードされた R8G8B8A8_UNORM のゲーム向け。"
                      "_SRGB 形式は GPU が既に変換しています。"));

    bool dedup = g_settings.fgDedup;
    if (g_api->Checkbox && g_api->Checkbox(i18n::Tr3("Filter once per frame (FG dedup)", "每帧只过滤一次 (FG 去重)", "1フレーム1回のみフィルタ (FG 重複除去)"), &dedup)) {
        g_settings.fgDedup = dedup;
        settings::SetBool("FgDedup", dedup);
    }
    Tooltip(i18n::Tr3("Skips a repeat present of the same back buffer within 1 ms. "
                      "Keeps frame generation from paying the filter cost twice.",
                      "跳过 1 毫秒内对同一后台缓冲区的重复 Present。"
                      "避免帧生成重复支付滤镜开销。",
                      "1ms 以内に同じバックバッファが再 Present された場合にスキップします。"
                      "フレーム生成でフィルタコストを二重に払わないようにします。"));

    // The tab has no F12/standalone entry: OptiScaler's menu font is Latin-only
    // unless [Menu] TTFFontPath points at a CJK font (see DrawLanguageSection).
    DrawLanguageSection();

    long hooked = hooks::HookedSwapChainCount();
    char buf[160];
    if (hooked > 0) {
        snprintf(buf, sizeof(buf), i18n::Tr(Key::StatusHooked), static_cast<int>(hooked));
        TextDisabled(buf);
    } else {
        TextDisabled(i18n::Tr(Key::StatusNoSwapchain));
    }

    snprintf(buf, sizeof(buf), "%s: %s", i18n::Tr3("Version", "版本", "バージョン"), CFX_VERSION);
    TextDisabled(buf);
    snprintf(buf, sizeof(buf), "%s: %s", i18n::Tr3("INI", "INI", "INI"), settings::IniPath());
    TextDisabled(buf);
}

void DrawTab(void*)
{
    if (!g_api || !g_active)
        return;

    TickFontGuard();
    // OptiScaler's atlas and the standalone atlas are separate; this tab can
    // only use CJK glyphs when OptiScaler loaded the configured TTF.
    i18n::SetLanguage(static_cast<i18n::Lang>(g_settings.language));
    i18n::SetCjkAvailable(g_optiFontReadyAtLaunch);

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
        if (g_api->Button && g_api->Button(i18n::Tr3("Reset all", "全部重置", "すべてリセット"))) {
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

    // Font readiness decides whether non-Latin text is safe to emit, so set the
    // language before registering the tab (its description is localized too).
    g_optiFontReadyAtLaunch = OptiFontReady();
    i18n::SetLanguage(static_cast<i18n::Lang>(g_settings.language));
    i18n::SetCjkAvailable(g_optiFontReadyAtLaunch);
    logg::Write("opti_menu: CJK font ready at launch=%d (language=%d)", g_optiFontReadyAtLaunch ? 1 : 0,
                g_settings.language);

    const bool ok = api->RegisterTab(
        plugin, "Camera Filters",
        i18n::Tr3("ReShade-style camera filters: color, sharpen, vignette, grain, bloom, DoF, LUT",
                  "ReShade 风格相机滤镜：颜色、锐化、暗角、颗粒、泛光、景深、LUT",
                  "ReShade 風カメラフィルター：色、シャープ、周辺減光、粒子、ブルーム、被写界深度、LUT"),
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
