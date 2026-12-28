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
#include <vector>

#include "curve_preview.h"
#include "display_info.h"
#include "depth_capture.h"
#include "filter.h"
#include "histogram.h"
#include "game_hdr.h"
#include "perf_stats.h"
#include "hooks.h"
#include "i18n.h"
#include "hdr_labels.h"
#include "logg.h"
#include "native81.h"
#ifdef CFX_DISPLAY52
#include "display52_bridge.h"
#endif
#include "feedback.h"
#include <shellapi.h>
#include "native_controls.h"
#include "preset_store.h"
#include "presets.h"
#include "settings.h"
#include "shader_tools.h"
#include "version.h"

namespace cfx {
namespace opti_menu {

namespace {

const OptiPluginApi* g_api = nullptr;
ULONGLONG g_visibleUntil = 0;
OptiPlugin* g_plugin = nullptr;
bool g_active = false;
// Registration happens under OptiScaler's loader lock, so the diagnostic log
// (which opens a file) is deferred to the first present/draw on the render
// thread.
bool g_startupLogged = false;

char g_status[512] = { 0 };
// 0 = normal tab, 1 = full-tab tone curve / histogram preview page.
int g_previewMode = 0;
int g_presetSelection = 0;
int g_userPresetSelection = -1;
char g_userPresetName[64] = { 0 };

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

// RegisterTab runs from OptiScaler's DllMain, so it must not touch files. The
// diagnostic lines are written on the first present/draw instead.
void EnsureStartupLogged()
{
    if (!g_active || g_startupLogged || !g_api)
        return;
    g_startupLogged = true;
    logg::Write("opti_menu: registered tab in the OptiScaler menu (API v%u, size %u)", g_api->version, g_api->size);

    // Log the host module path once. When a user reports "no tab", the path /
    // folder usually identifies the OptiScaler build (fork, nightly, repack).
    HMODULE host = nullptr;
    if (GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                           reinterpret_cast<LPCWSTR>(g_api->RegisterTab), &host) &&
        host) {
        wchar_t pathW[MAX_PATH] = {};
        if (GetModuleFileNameW(host, pathW, MAX_PATH) > 0) {
            char pathU[MAX_PATH * 3] = {};
            WideCharToMultiByte(CP_UTF8, 0, pathW, -1, pathU, sizeof(pathU) - 1, nullptr, nullptr);
            logg::Write("opti_menu: host module: %s", pathU);
        }
    }
}

std::wstring PickCjkFontW(int language)
{
    wchar_t winDir[MAX_PATH] = {};
    GetWindowsDirectoryW(winDir, MAX_PATH);
    const std::wstring dir = std::wstring(winDir) + L"\\Fonts\\";
    const wchar_t* zh[] = { L"msyh.ttc", L"msyhbd.ttc", L"simhei.ttf", L"simsun.ttc", nullptr };
    const wchar_t* tw[] = { L"msjh.ttc", L"msjhbd.ttc", L"mingliu.ttc", L"kaiu.ttf", L"msyh.ttc", nullptr };
    const wchar_t* ja[] = { L"YuGothR.ttc", L"YuGothM.ttc", L"meiryo.ttc", L"msgothic.ttc", L"msmincho.ttc", nullptr };
    const wchar_t* any[] = { L"msyh.ttc", L"simhei.ttf", L"msgothic.ttc", L"malgun.ttf", L"simsun.ttc", nullptr };
    const wchar_t** primary = language == 3 ? ja : (language == 4 ? tw : zh);
    const wchar_t** lists[3] = { primary, zh, any };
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


// Presets live in presets.h so this tab and the standalone menu cannot drift.

// Preset changes crossfade over ~220 ms instead of snapping, so switching a
// look does not tear the picture. The INI is written with the final target
// immediately; only the live g_settings values are animated.
constexpr int kLookFields = 14;
float g_lookFrom[kLookFields] = {};
float g_lookTo[kLookFields] = {};
bool g_lookActive = false;
ULONGLONG g_lookStart = 0;

void ReadPresetFields(const Preset& p, float* v)
{
    v[0] = p.exposure;
    v[1] = p.temperature;
    v[2] = p.tint;
    v[3] = p.brightness;
    v[4] = p.contrast;
    v[5] = p.saturation;
    v[6] = p.gamma;
    v[7] = p.sharpen;
    v[8] = p.vignette;
    v[9] = p.grain;
    v[10] = p.highlights;
    v[11] = p.shadows;
    v[12] = p.midtoneContrast;
    v[13] = p.hueShift;
}

void ReadCurrentLook(float* v)
{
    v[0] = g_settings.exposure;
    v[1] = g_settings.temperature;
    v[2] = g_settings.tint;
    v[3] = g_settings.brightness;
    v[4] = g_settings.contrast;
    v[5] = g_settings.saturation;
    v[6] = g_settings.gamma;
    v[7] = g_settings.sharpenAmount;
    v[8] = g_settings.vignetteStrength;
    v[9] = g_settings.grainAmount;
    v[10] = g_settings.highlights;
    v[11] = g_settings.shadows;
    v[12] = g_settings.midtoneContrast;
    v[13] = g_settings.hueShift;
}

void WriteLiveLook(const float* v)
{
    g_settings.exposure = v[0];
    g_settings.temperature = v[1];
    g_settings.tint = v[2];
    g_settings.brightness = v[3];
    g_settings.contrast = v[4];
    g_settings.saturation = v[5];
    g_settings.gamma = v[6];
    g_settings.sharpenAmount = v[7];
    g_settings.vignetteStrength = v[8];
    g_settings.grainAmount = v[9];
    g_settings.highlights = v[10];
    g_settings.shadows = v[11];
    g_settings.midtoneContrast = v[12];
    g_settings.hueShift = v[13];
}

void TickLookTransition()
{
    if (!g_lookActive)
        return;
    const float durationMs = 220.0f;
    float t = static_cast<float>(GetTickCount64() - g_lookStart) / durationMs;
    if (t >= 1.0f) {
        t = 1.0f;
        g_lookActive = false;
    }
    const float e = t * t * (3.0f - 2.0f * t); // smoothstep ease
    float v[kLookFields];
    for (int i = 0; i < kLookFields; ++i)
        v[i] = g_lookFrom[i] + (g_lookTo[i] - g_lookFrom[i]) * e;
    WriteLiveLook(v);
}

void ApplyPreset(const Preset& p)
{
    Preset actual = p;
    if (p.name == i18n::Key::PresetCustom)
        filter::LoadCustomPreset(actual);

    // Persist the final target now (the sliders will settle on it).
    settings::SetFloat("Exposure", actual.exposure);
    settings::SetFloat("Temperature", actual.temperature);
    settings::SetFloat("Tint", actual.tint);
    settings::SetFloat("Brightness", actual.brightness);
    settings::SetFloat("Contrast", actual.contrast);
    settings::SetFloat("Saturation", actual.saturation);
    settings::SetFloat("Gamma", actual.gamma);
    settings::SetFloat("SharpenAmount", actual.sharpen);
    settings::SetFloat("VignetteStrength", actual.vignette);
    settings::SetFloat("GrainAmount", actual.grain);
    settings::SetFloat("Highlights", actual.highlights);
    settings::SetFloat("Shadows", actual.shadows);
    settings::SetFloat("MidtoneContrast", actual.midtoneContrast);
    settings::SetFloat("HueShift", actual.hueShift);

    // Animate the live values from whatever is on screen to the target.
    ReadCurrentLook(g_lookFrom);
    ReadPresetFields(actual, g_lookTo);
    g_lookStart = GetTickCount64();
    g_lookActive = true;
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
    // OPTI_API_HAS also checks api->size, so an older plugin API never reads a
    // field past the end of the running struct.
    if (g_api && OPTI_API_HAS(g_api, TextColored))
        g_api->TextColored(r, g, b, a, text);
}

// One-line "is the filter actually running?" indicator, shown next to the
// enable checkbox.
void RuntimeStatusLine()
{
    // The crash-guard warning already explains the disabled case.
    if (!g_settings.enabled && filter::GuardTripped())
        return;

    const auto state = filter::RuntimeStatus();
    const char* text = nullptr;
    float r = 0.65f, g = 0.65f, b = 0.65f;
    switch (state) {
    case filter::RuntimeState::Running:
        r = 0.35f;
        g = 0.85f;
        b = 0.45f;
        text = i18n::Tr3("Filter is running", "滤镜运行中", "フィルター動作中");
        break;
    case filter::RuntimeState::Disabled:
        text = i18n::Tr3("Filter is off", "滤镜已关闭", "フィルターはオフです");
        break;
    case filter::RuntimeState::Comparing:
        r = 0.35f;
        g = 0.65f;
        b = 1.0f;
        text = i18n::Tr3("Comparing (filter bypassed)", "对比中（滤镜已旁路）",
                         "比較中（フィルター一時停止）");
        break;
    case filter::RuntimeState::Passthrough:
        r = 0.55f;
        g = 0.75f;
        b = 0.95f;
        text = i18n::Tr3("Filters are neutral (zero-cost passthrough)", "滤镜全中性（零开销直通）",
                         "フィルターはニュートラル（ゼロコストでパススルー）");
        break;
    case filter::RuntimeState::WaitingForSwapchain:
        r = 1.0f;
        g = 0.65f;
        b = 0.10f;
        text = i18n::Tr3("Waiting for the game swapchain", "等待游戏交换链", "ゲームのスワップチェーン待機中");
        break;
    case filter::RuntimeState::WaitingForFirstFrame:
        r = 1.0f;
        g = 0.65f;
        b = 0.10f;
        text = i18n::Tr3("Waiting for the first filtered frame", "等待滤镜首帧", "フィルター初回フレーム待機中");
        break;
    case filter::RuntimeState::PipelineFailed:
        r = 1.0f;
        g = 0.30f;
        b = 0.30f;
        text = i18n::Tr3("Filter pipeline failed - see log", "滤镜管线失败，请查看日志",
                         "パイプライン失敗（ログ参照）");
        break;
    }
    if (!text)
        return;
    if (g_api && OPTI_API_HAS(g_api, TextColored))
        TextColored(r, g, b, 1.0f, text);
    else
        TextDisabled(text);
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
    const bool changed = g_api->SliderFloat(label, value, minValue, maxValue, format);
    if (changed)
        g_lookActive = false; // manual edit wins over the preset crossfade
    if (g_api->ItemDeactivatedAfterEdit && g_api->ItemDeactivatedAfterEdit())
        settings::SetFloat(key, *value);
}

void HelpMarker(const char* text)
{
    // Single "?" keeps the row compact next to the reset button.
    TextDisabled("?");
    Tooltip(text);
}

// Localized label for every per-control reset button. "##key" keeps the widget
// ID unique without showing the key.
const char* ResetLabel()
{
    return i18n::Tr3("Reset", "重置", "リセット");
}

void ResetFloatButton(const char* key, float* value, float defaultValue)
{
    if (!g_api || !g_api->Button)
        return;
    char label[96];
    std::snprintf(label, sizeof(label), "%s##%s", ResetLabel(), key);
    if (g_api->Button(label)) {
        *value = defaultValue;
        settings::SetFloat(key, defaultValue);
    }
}

// Slider + compact reset + help marker. The reset button writes the default
// immediately; the help marker shows a translated description on hover.
void SliderRow(const char* label, float* value, float minValue, float maxValue, const char* format,
               const char* key, float defaultValue, const char* help)
{
    Slider(label, value, minValue, maxValue, format, key);
    if (g_api->SameLine)
        g_api->SameLine();
    ResetFloatButton(key, value, defaultValue);
    if (g_api->SameLine)
        g_api->SameLine();
    HelpMarker(help);
}

void CheckboxRow(const char* label, bool* value, const char* key, bool defaultValue, const char* help)
{
    if (g_api->Checkbox && g_api->Checkbox(label, value))
        settings::SetBool(key, *value);
    if (g_api->SameLine)
        g_api->SameLine();
    if (g_api->Button) {
        char reset[96];
        std::snprintf(reset, sizeof(reset), "%s##%s", ResetLabel(), key);
        if (g_api->Button(reset)) {
            *value = defaultValue;
            settings::SetBool(key, defaultValue);
        }
    }
    if (g_api->SameLine)
        g_api->SameLine();
    HelpMarker(help);
}

void ColorRow(const char* label, float* rgba, const char* keyR, const char* keyG, const char* keyB,
              float defR, float defG, float defB, const char* help)
{
    if (g_api->ColorEdit) {
        g_api->ColorEdit(label, rgba, false);
        if (g_api->ItemDeactivatedAfterEdit && g_api->ItemDeactivatedAfterEdit()) {
            settings::SetFloat(keyR, rgba[0]);
            settings::SetFloat(keyG, rgba[1]);
            settings::SetFloat(keyB, rgba[2]);
        }
    }
    if (g_api->SameLine)
        g_api->SameLine();
    if (g_api->Button) {
        char reset[96];
        std::snprintf(reset, sizeof(reset), "%s##%s", ResetLabel(), keyR);
        if (g_api->Button(reset)) {
            rgba[0] = defR;
            rgba[1] = defG;
            rgba[2] = defB;
            settings::SetFloat(keyR, defR);
            settings::SetFloat(keyG, defG);
            settings::SetFloat(keyB, defB);
        }
    }
    if (g_api->SameLine)
        g_api->SameLine();
    HelpMarker(help);
}

const char* Help(const char* en, const char* zh, const char* ja)
{
    return i18n::Tr3(en, zh, ja);
}

void DrawImageQualitySection()
{
    Section(i18n::Tr3("Image quality boost", "画面质感提升", "画質ブースト"));

    const char* quality[] = {
        i18n::Tr3("Off", "关闭", "オフ"),
        i18n::Tr3("Performance", "性能", "パフォーマンス"),
        i18n::Tr3("Balanced", "平衡", "バランス"),
        i18n::Tr3("Quality", "质量", "品質"),
    };
    int q = g_settings.imageQuality;
    if (q < 0 || q > 3)
        q = 0;
    if (g_api->Combo &&
        g_api->Combo(i18n::Tr3("Quality preset##ImageQuality", "质感档位##ImageQuality", "画質プリセット##ImageQuality"),
                     &q, quality, 4, nullptr)) {
        g_settings.imageQuality = q;
        settings::SetInt("ImageQuality", q);
    }
    if (g_api->SameLine)
        g_api->SameLine();
    HelpMarker(i18n::Tr3(
        "Raises effect minimums without overwriting your sliders. Performance = CAS + deband; "
        "Balanced adds light bloom/grain/vignette; Quality adds wider bloom, halation/anamorphic glow and gamut expansion.",
        "在不覆盖你滑块的前提下提高效果下限。性能 = CAS + 去色带；平衡增加轻量泛光/颗粒/暗角；"
        "质量增加更宽泛光、光晕/变形光条和色域扩展。",
        "スライダーを上書きせずに効果の下限を上げます。パフォーマンス = CAS + デバンド、"
        "バランスは軽いブルーム/グレイン/ビネット、品質は広いブルーム/ハレーション/アナモルフィック/色域拡張を追加。"));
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
    if (g_api->SameLine)
        g_api->SameLine();
    if (g_api->Button) {
        if (g_api->Button(i18n::Tr3("Reset##VibranceMode", "重置##VibranceMode", "リセット##VibranceMode"))) {
            g_settings.vibranceMode = false;
            settings::SetBool("VibranceMode", false);
        }
    }
    if (g_api->SameLine)
        g_api->SameLine();
    HelpMarker(i18n::Tr3("Saturation: uniform. Vibrance: protects already-saturated colors and skin tones.",
                         "饱和度：均匀调整。鲜艳度：保护已经饱和的颜色和肤色。",
                         "彩度：均一に調整。自然な彩度：既に彩度が高い色と肌色を保護します。"));

    SliderRow(i18n::Tr(Key::Exposure), &g_settings.exposure, -3.0f, 3.0f, "%.2f", "Exposure", 0.0f,
              Help("Exposure in stops. 0 = neutral; negative darkens, positive brightens.",
                   "曝光，单位 EV。0 = 中性；负值变暗，正值变亮。",
                   "露出（EV）。0 = ニュートラル。負で暗く、正で明るくなります。"));
    CheckboxRow(i18n::Tr3("Auto exposure (histogram)", "自动曝光（直方图）", "自動露出（ヒストグラム）"),
                &g_settings.autoExposure, "AutoExposure", false,
                Help("Uses the histogram readback every 60 frames and smooths over ~0.5 s. Manual Exposure adds on top.",
                     "每 60 帧读取直方图，约 0.5 秒平滑。手动 Exposure 会叠加。",
                     "60 フレームごとのヒストグラムを使い、約 0.5 秒で平滑化します。手動 Exposure は加算されます。"));
    if (g_settings.autoExposure) {
        SliderRow(i18n::Tr3("Auto exposure strength", "自动曝光强度", "自動露出の強さ"),
                  &g_settings.autoExposureStrength, 0.0f, 1.0f, "%.2f", "AutoExposureStrength", 0.5f,
                  Help("How much of the measured adaptation is applied. 0 = off, 1 = full.",
                       "测量出的适应量应用多少。0 = 关闭，1 = 完全。",
                       "測定された適応量の適用率。0 = オフ、1 = 最大。"));
        SliderRow(i18n::Tr3("Auto exposure target", "自动曝光目标", "自動露出ターゲット"),
                  &g_settings.autoExposureTarget, 0.05f, 0.50f, "%.2f", "AutoExposureTarget", 0.18f,
                  Help("Paper-white-relative key the histogram is pulled toward. 0.18 is middle grey.",
                       "直方图趋向的纸白相对目标。0.18 是中灰。",
                       "ヒストグラムを寄せるペーパーホワイト相対ターゲット。0.18 はミドルグレー。"));
    }
    SliderRow(i18n::Tr(Key::Temperature), &g_settings.temperature, -1.0f, 1.0f, "%.2f", "Temperature", 0.0f,
              Help("Warm/cool balance. 0 = neutral.", "色温/冷暖平衡。0 = 中性。", "色温度の暖/寒バランス。0 = ニュートラル。"));
    if (g_api->SliderInt &&
        g_api->SliderInt(i18n::Tr3("White balance (K, 0 = off)", "白平衡 (K, 0 = 关闭)", "ホワイトバランス (K, 0 = オフ)"),
                         &g_settings.colorTempK, 0, 15000, "%d K"))
        settings::SetInt("ColorTempK", g_settings.colorTempK);
    if (g_api->SameLine)
        g_api->SameLine();
    HelpMarker(i18n::Tr3("Kelvin white balance. 0 uses the Temperature slider; 6500 K is neutral.",
                         "Kelvin 白平衡。0 使用 Temperature 滑块；6500 K 为中性。",
                         "ケルビン白平衡。0 は Temperature スライダー、6500 K がニュートラル。"));
    SliderRow(i18n::Tr(Key::Tint), &g_settings.tint, -1.0f, 1.0f, "%.2f", "Tint", 0.0f,
              Help("Green/magenta balance. 0 = neutral.", "绿/品红平衡。0 = 中性。", "緑/マゼンタのバランス。0 = ニュートラル。"));
    SliderRow(i18n::Tr(Key::Brightness), &g_settings.brightness, -1.0f, 1.0f, "%.2f", "Brightness", 0.0f,
              Help("Midtone lift. 0 = neutral.", "中间调提亮。0 = 中性。", "中間調の持ち上げ。0 = ニュートラル。"));
    SliderRow(i18n::Tr(Key::Contrast), &g_settings.contrast, 0.0f, 2.0f, "%.2f", "Contrast", 1.0f,
              Help("Contrast around mid-gray. Eased: 0..2 covers only +-10%, so 1.0 -> 1.1 is ~1%.",
                   "以中灰为中心的对比度。已平滑：0..2 只对应 ±10%，1.0 → 1.1 约 1%。",
                   "中間グレー中心のコントラスト。0..2 で ±10% のみ、1.0 → 1.1 は約 1% です。"));
    SliderRow(i18n::Tr(Key::Saturation), &g_settings.saturation, 0.0f, 2.0f, "%.2f", "Saturation", 1.0f,
              Help("Color intensity. Eased so small moves stay subtle; 0 = grayscale, 1 = neutral.",
                   "颜色强度。已做平滑，小幅滑动更柔和；0 = 灰度，1 = 中性。",
                   "彩度。滑らかに補正済みで小さな操作は控えめ。0 = グレースケール、1 = ニュートラル。"));
    SliderRow(i18n::Tr(Key::Gamma), &g_settings.gamma, 0.5f, 2.0f, "%.2f", "Gamma", 1.0f,
              Help("Midtone gamma. 1 = neutral.", "中间调伽马。1 = 中性。", "中間調ガンマ。1 = ニュートラル。"));
}

void DrawAdvancedColorSection()
{
    Section(i18n::Tr3("Advanced color", "高级调色", "高度な色調整"));

    CheckboxRow(i18n::Tr3("Lift / Gamma / Gain + Levels", "提升/伽马/增益 + 色阶", "リフト/ガンマ/ゲイン + レベル"),
                &g_settings.advancedColor, "AdvancedColor", false,
                i18n::Tr3("Optional three-way grading and levels on top of Exposure/Contrast.",
                          "在曝光/对比度之上可选的三向调色和色阶。",
                          "露出/コントラストに加える任意の3ウェイ調色とレベル。"));

    if (g_settings.advancedColor) {
        ColorRow(i18n::Tr3("Lift", "提升", "リフト"), g_settings.lggLift, "LggLiftR", "LggLiftG", "LggLiftB",
                 0.0f, 0.0f, 0.0f,
                 Help("Per-channel shadow lift. 0 keeps shadows neutral.",
                      "逐通道阴影提升。0 保持阴影中性。",
                      "チャンネル別シャドウリフト。0 でニュートラル。"));
        ColorRow(i18n::Tr3("Gain", "增益", "ゲイン"), g_settings.lggGain, "LggGainR", "LggGainG", "LggGainB",
                 1.0f, 1.0f, 1.0f,
                 Help("Per-channel highlight gain. 1 keeps highlights neutral.",
                      "逐通道高光增益。1 保持高光中性。",
                      "チャンネル別ハイライトゲイン。1 でニュートラル。"));
        SliderRow(i18n::Tr3("Gamma R", "伽马 R", "ガンマ R"), &g_settings.lggGamma[0], 0.2f, 3.0f, "%.2f", "LggGammaR", 1.0f,
                  Help("Red channel gamma. Smoothed to avoid abrupt color shifts.",
                       "红通道伽马。已平滑，避免颜色突变。",
                       "赤チャンネルのガンマ。急な色変化を避けるため平滑化済み。"));
        SliderRow(i18n::Tr3("Gamma G", "伽马 G", "ガンマ G"), &g_settings.lggGamma[1], 0.2f, 3.0f, "%.2f", "LggGammaG", 1.0f,
                  Help("Green channel gamma. Smoothed to avoid abrupt color shifts.",
                       "绿通道伽马。已平滑，避免颜色突变。",
                       "緑チャンネルのガンマ。急な色変化を避けるため平滑化済み。"));
        SliderRow(i18n::Tr3("Gamma B", "伽马 B", "ガンマ B"), &g_settings.lggGamma[2], 0.2f, 3.0f, "%.2f", "LggGammaB", 1.0f,
                  Help("Blue channel gamma. Smoothed to avoid abrupt color shifts.",
                       "蓝通道伽马。已平滑，避免颜色突变。",
                       "青チャンネルのガンマ。急な色変化を避けるため平滑化済み。"));
        SliderRow(i18n::Tr3("Levels black", "色阶 黑场", "レベル 黒"), &g_settings.levelBlack, 0.0f, 0.5f, "%.3f", "LevelBlack", 0.0f,
                  Help("Black input level. Raise to crush shadows.",
                       "黑场输入。提高会压暗阴影。",
                       "黒レベル入力。上げるとシャドウが潰れます。"));
        SliderRow(i18n::Tr3("Levels white", "色阶 白场", "レベル 白"), &g_settings.levelWhite, 0.5f, 2.0f, "%.2f", "LevelWhite", 1.0f,
                  Help("White input level. Lower to brighten highlights.",
                       "白场输入。降低会提亮高光。",
                       "白レベル入力。下げるとハイライトが明るくなります。"));
        SliderRow(i18n::Tr3("Levels midtone", "色阶 中间调", "レベル 中間"), &g_settings.levelMid, 0.2f, 3.0f, "%.2f", "LevelMid", 1.0f,
                  Help("Midtone gamma for the levels stage.",
                       "色阶阶段的中间调伽马。",
                       "レベル段階の中間調ガンマ。"));
    }

    const char* kCurves[] = {
        i18n::Tr3("Off", "关闭", "オフ"), "ACES", "Reinhard", "Filmic",
        "RenoDRT", "DICE", "Frostbite", i18n::Tr3("Neutral", "中性", "ニュートラル"),
        i18n::Tr3("RenoDRT Full", "RenoDRT 完整", "RenoDRT フル"),
    };
    int curve = g_settings.toneCurve;
    if (curve < 0 || curve > 8)
        curve = 0;
    if (g_api->Combo && g_api->Combo(i18n::Tr3("Tone curve / mapper", "色调曲线 / 映射", "トーンカーブ / マッパー"),
                                     &curve, kCurves, 9, nullptr)) {
        g_settings.toneCurve = curve;
        settings::SetInt("ToneCurve", curve);
    }
    if (g_api->SameLine)
        g_api->SameLine();
    if (g_api->Button && g_api->Button(i18n::Tr3("Reset##ToneCurve", "重置##ToneCurve", "リセット##ToneCurve"))) {
        g_settings.toneCurve = 8;
        settings::SetInt("ToneCurve", 8);
    }
    if (g_api->SameLine)
        g_api->SameLine();
    HelpMarker(i18n::Tr3("Creative tone curve: original ACES/Reinhard/Filmic plus RenoDRT, DICE, Frostbite and Neutral.",
                         "创意色调曲线：原 ACES/Reinhard/Filmic，以及 RenoDRT、DICE、Frostbite、中性。",
                         "クリエイティブなトーンカーブ：元の ACES/Reinhard/Filmic に RenoDRT、DICE、Frostbite、ニュートラルを追加。"));
    SliderRow(i18n::Tr3("Curve strength", "曲线强度", "カーブ強度"), &g_settings.curveStrength, 0.0f, 1.0f, "%.2f", "CurveStrength", 1.0f,
              Help("Blend between the graded image and the tone curve.",
                   "在调色结果和色调曲线之间混合。",
                   "調色結果とトーンカーブのブレンド。"));

    SliderRow(i18n::Tr3("Highlights", "高光", "ハイライト"), &g_settings.highlights, -1.0f, 1.0f, "%.2f", "Highlights", 0.0f,
              Help("Luminance-weighted highlight lift. 0 = neutral.",
                   "按亮度加权的高光提升。0 = 中性。",
                   "輝度で重み付けしたハイライトの持ち上げ。0 = ニュートラル。"));
    SliderRow(i18n::Tr3("Shadows", "阴影", "シャドウ"), &g_settings.shadows, -1.0f, 1.0f, "%.2f", "Shadows", 0.0f,
              Help("Luminance-weighted shadow lift. 0 = neutral.",
                   "按亮度加权的阴影提升。0 = 中性。",
                   "輝度で重み付けしたシャドウの持ち上げ。0 = ニュートラル。"));
    SliderRow(i18n::Tr3("Midtone contrast", "中间调对比", "中間調コントラスト"),
              &g_settings.midtoneContrast, 0.5f, 1.5f, "%.2f", "MidtoneContrast", 1.0f,
              Help("Power-law contrast around 18% grey. 1 = neutral.",
                   "围绕 18% 灰的幂律对比。1 = 中性。",
                   "18% グレーを中心にしたべき乗コントラスト。1 = ニュートラル。"));
    SliderRow(i18n::Tr3("Hue shift", "色相偏移", "色相シフト"), &g_settings.hueShift, -1.0f, 1.0f, "%.2f", "HueShift", 0.0f,
              Help("Rotate hue around the grey axis, up to +-60 degrees. 0 = neutral.",
                   "围绕灰轴旋转色相，最大 ±60°。0 = 中性。",
                   "グレー軸まわりに色相を最大 ±60° 回転。0 = ニュートラル。"));

    if (g_settings.toneCurve == 8) {
        SliderRow(i18n::Tr3("RenoDRT mid grey", "RenoDRT 中灰", "RenoDRT ミドルグレー"),
                  &g_settings.renoDrtMidGray, 0.05f, 0.35f, "%.3f", "RenoDrtMidGray", 0.18f,
                  Help("Scene-referred middle grey for the RenoDRT contrast/highlight/shadow stages.",
                       "RenoDRT 对比度/高光/阴影阶段使用的场景中灰。",
                       "RenoDRT のコントラスト/ハイライト/シャドウ段階で使うシーン中間グレー。"));
        SliderRow(i18n::Tr3("RenoDRT dechroma", "RenoDRT 去色", "RenoDRT 脱彩度"),
                  &g_settings.renoDrtDechroma, 0.0f, 1.0f, "%.2f", "RenoDrtDechroma", 0.0f,
                  Help("Removes chroma as luminance approaches the peak. 0 = off.",
                       "亮度接近峰值时去除彩度。0 = 关闭。",
                       "輝度がピークに近づくにつれて彩度を落とします。0 = オフ。"));
        SliderRow(i18n::Tr3("RenoDRT flare", "RenoDRT 光晕", "RenoDRT フレア"),
                  &g_settings.renoDrtFlare, 0.0f, 0.3f, "%.3f", "RenoDrtFlare", 0.0f,
                  Help("Shadow toe / flare in the RenoDRT contrast stage.",
                       "RenoDRT 对比阶段中的阴影 toe / 光晕。",
                       "RenoDRT コントラスト段階のシャドウ toe / フレア。"));
        SliderRow(i18n::Tr3("RenoDRT hue correction", "RenoDRT 色相修正", "RenoDRT 色相補正"),
                  &g_settings.renoDrtHueCorrection, 0.0f, 1.0f, "%.2f", "RenoDrtHueCorrection", 1.0f,
                  Help("Restores the original OkLab hue after the luminance rolloff. 1 = full.",
                       "亮度 rolloff 后用 OkLab 恢复原始色相。1 = 完全。",
                       "輝度ロールオフ後に OkLab で元の色相を復元します。1 = 完全。"));
        SliderRow(i18n::Tr3("RenoDRT white clip (0 = auto)", "RenoDRT 白点裁剪 (0 = 自动)",
                           "RenoDRT ホワイトクリップ (0 = 自動)"),
                  &g_settings.renoDrtWhiteClip, 0.0f, 16.0f, "%.2f", "RenoDrtWhiteClip", 0.0f,
                  Help("White clip in paper-white-relative units. 0 = display peak / 2.0.",
                       "纸白相对单位的白点裁剪。0 = 显示器峰值 / 2.0。",
                       "ペーパーホワイト相対のホワイトクリップ。0 = 表示ピーク / 2.0。"));
        const char* kScaling[] = { i18n::Tr3("Luminance", "亮度", "輝度"),
                                   i18n::Tr3("Per channel", "逐通道", "チャンネル別") };
        int sc = g_settings.renoDrtScaling;
        if (sc < 0 || sc > 1)
            sc = 0;
        if (g_api->Combo && g_api->Combo(i18n::Tr3("RenoDRT scaling", "RenoDRT 缩放", "RenoDRT スケーリング"),
                                         &sc, kScaling, 2, nullptr)) {
            g_settings.renoDrtScaling = sc;
            settings::SetInt("RenoDrtScaling", sc);
        }
        const char* kToneMaps[] = { "Hermite", "Daniele", "Neutwo" };
        int tm = g_settings.renoDrtToneMap;
        if (tm < 0 || tm > 2)
            tm = 0;
        if (g_api->Combo && g_api->Combo(i18n::Tr3("RenoDRT tone map", "RenoDRT 色调映射", "RenoDRT トーンマップ"),
                                         &tm, kToneMaps, 3, nullptr)) {
            g_settings.renoDrtToneMap = tm;
            settings::SetInt("RenoDrtToneMap", tm);
        }
        const char* kHueSpaces[] = { "OkLab", "ICtCp" };
        int hm = g_settings.renoDrtHueMethod;
        if (hm < 0 || hm > 1)
            hm = 0;
        if (g_api->Combo && g_api->Combo(i18n::Tr3("RenoDRT hue space", "RenoDRT 色相空间", "RenoDRT 色相空間"),
                                         &hm, kHueSpaces, 2, nullptr)) {
            g_settings.renoDrtHueMethod = hm;
            settings::SetInt("RenoDrtHueMethod", hm);
        }
    }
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
    if (g_api->SameLine)
        g_api->SameLine();
    if (g_api->Button && g_api->Button(i18n::Tr3("Reset##CasEnable", "重置##CasEnable", "リセット##CasEnable"))) {
        g_settings.casEnabled = true;
        settings::SetBool("CasEnable", true);
    }
    if (g_api->SameLine)
        g_api->SameLine();
    HelpMarker(i18n::Tr3("CAS (contrast-adaptive sharpening) is cleaner than the unsharp mask; CAS strength was increased slightly.",
                         "CAS（对比度自适应锐化）比非锐化掩膜更干净；CAS 强度已略微提高。",
                         "CAS（コントラスト適応シャープニング）はアンシャープマスクより自然。CAS 強度を少し上げました。"));

    SliderRow(i18n::Tr(Key::SharpenAmount), &g_settings.sharpenAmount, 0.0f, 5.0f, "%.2f", "SharpenAmount", 0.0f,
              Help("Sharpening strength. 0 = off; 1.0 is standard CAS; 5.0 is extreme.",
                   "锐化强度。0 = 关闭；1.0 是标准 CAS；5.0 非常强。",
                   "シャープ強度。0 = オフ、1.0 が標準 CAS、5.0 で非常に強くなります。"));
    SliderRow(i18n::Tr(Key::SharpenRadius), &g_settings.sharpenRadius, 0.5f, 3.0f, "%.1f", "SharpenRadius", 1.0f,
              Help("Sharpening sample radius. Larger = wider halos.",
                   "锐化采样半径。越大光晕越宽。",
                   "シャープのサンプル半径。大きいほどハローが広がります。"));
    TextDisabled(i18n::Tr(Key::SharpenTooltip));
}

void DrawDebandSection()
{
    Section(i18n::Tr3("Deband", "去色带", "バンディング除去"));

    CheckboxRow(i18n::Tr3("Enable deband", "启用去色带", "バンディング除去を有効にする"),
                &g_settings.debandEnabled, "DebandEnable", false,
                i18n::Tr3("Edge-preserving 3x3 average: removes gradient banding without blurring edges.",
                          "保边 3x3 平均：去除渐变条带而不会模糊边缘。",
                          "エッジ保持 3x3 平均：エッジをぼかさずグラデーションのバンディングを除去します。"));

    if (g_settings.debandEnabled) {
        SliderRow(i18n::Tr3("Threshold", "阈值", "しきい値"), &g_settings.debandThreshold, 0.0f, 0.2f, "%.3f", "DebandThreshold", 0.02f,
                  Help("Neighbour difference treated as banding. Higher = stronger.",
                       "被视为色带的最大邻域差。越高越强。",
                       "バンディングとみなす隣接差。高いほど強くなります。"));
        SliderRow(i18n::Tr3("Radius", "半径", "半径"), &g_settings.debandRadius, 1.0f, 4.0f, "%.1f", "DebandRadius", 1.0f,
                  Help("Deband sample radius.", "去色带采样半径。", "バンディング除去のサンプル半径。"));
    }
}

void DrawClaritySection()
{
    Section(i18n::Tr3("Clarity", "清晰度", "クラリティ"));

    SliderRow(i18n::Tr3("Clarity", "清晰度", "クラリティ"), &g_settings.clarity, 0.0f, 1.0f, "%.2f", "Clarity", 0.0f,
              Help("Local contrast. Adds depth without the halo of global sharpening.",
                   "局部对比度。增加层次感，没有全局锐化的光晕。",
                   "局所コントラスト。グローバルシャープのハローなしで奥行きを追加します。"));
    SliderRow(i18n::Tr3("Clarity radius", "清晰度半径", "クラリティ半径"), &g_settings.clarityRadius, 1.0f, 8.0f, "%.1f", "ClarityRadius", 2.0f,
              Help("Local contrast radius. Larger = broader depth.",
                   "局部对比度半径。越大范围越广。",
                   "局所コントラストの半径。大きいほど広範囲。"));
    TextDisabled(i18n::Tr3("Local contrast: adds depth without the halo of global sharpening.",
                           "局部对比度：增加层次感，没有全局锐化的光晕。",
                           "局所コントラスト：グローバルシャープのハローなしで奥行きを追加します。"));
}

void DrawVignetteSection()
{
    Section(i18n::Tr(Key::VignetteSection));

    SliderRow(i18n::Tr(Key::VignetteStrength), &g_settings.vignetteStrength, 0.0f, 1.0f, "%.2f", "VignetteStrength", 0.0f,
              Help("Darkening at the frame edges. 0 = off.",
                   "画面边缘压暗。0 = 关闭。",
                   "画面端の暗さ。0 = オフ。"));
    SliderRow(i18n::Tr(Key::VignetteRadius), &g_settings.vignetteRadius, 0.2f, 1.5f, "%.2f", "VignetteRadius", 1.0f,
              Help("Vignette radius. Smaller = tighter dark corners.",
                   "暗角半径。越小暗角越靠近中心。",
                   "周辺減光の半径。小さいほど中心寄り。"));
    ColorRow(i18n::Tr(Key::VignetteColor), g_settings.vignetteColor, "VignetteR", "VignetteG", "VignetteB",
             0.0f, 0.0f, 0.0f,
             Help("Vignette tint. Black is a neutral darkening.",
                  "暗角颜色。黑色是中性压暗。",
                  "周辺減光の色。黒はニュートラルな暗さ。"));
}

void DrawGrainSection()
{
    Section(i18n::Tr(Key::GrainSection));

    SliderRow(i18n::Tr(Key::GrainAmount), &g_settings.grainAmount, 0.0f, 0.5f, "%.3f", "GrainAmount", 0.0f,
              Help("Animated film grain. 0 = off.",
                   "动态胶片颗粒。0 = 关闭。",
                   "アニメーションするフィルムグレイン。0 = オフ。"));
    CheckboxRow(i18n::Tr3("Film grain model", "胶片颗粒模型", "フィルムグレインモデル"),
                &g_settings.grainFilm, "GrainFilm", false,
                Help("RenoDX-style density-weighted, coloured grain that fades in highlights.",
                     "RenoDX 风格：按密度加权、带颜色，并在高光中减弱。",
                     "RenoDX 風：濃度で重み付けし、色付きで、ハイライトでは弱まります。"));
    TextDisabled(i18n::Tr(Key::GrainTooltip));
}

void DrawHudSection()
{
    Section(i18n::Tr3("UI / HUD", "界面 / HUD", "UI / HUD"));

    CheckboxRow(i18n::Tr3("Protect HUD / UI", "保护 HUD / 界面", "HUD / UI を保護"),
                &g_settings.hudProtectEnabled, "HudProtectEnable", true,
                i18n::Tr3("Keeps text, icons and the edge HUD out of grading, sharpening, bloom, grain, vignette and DoF. Screen-space, temporal-free and feathered over 4-6 px, so it cannot ghost, flicker or leave a hard seam.",
                          "让文字、图标和边缘 HUD 不参与调色、锐化、泛光、颗粒、暗角和景深。纯屏幕空间、无时域信息，带 4–6 像素柔和过渡，不会拖影、闪烁或出现硬边。",
                          "文字・アイコン・端の HUD を調色・シャープ・ブルーム・グレイン・ビネット・DoF から除外します。スクリーンスペースのみで 4～6 px の柔らかいフェード付き。残像・ちらつき・硬い継ぎ目は出ません。"));

    if (g_settings.hudProtectEnabled) {
        SliderRow(i18n::Tr3("HUD strength", "HUD 保护强度", "HUD 保護の強さ"),
                  &g_settings.hudProtect, 0.0f, 1.0f, "%.2f", "HudProtect", 0.85f,
                  Help("How strongly protected pixels keep their original look. 1.0 = fully ungraded.",
                       "受保护像素保留原始画面的程度。1.0 = 完全不调色。",
                       "保護されたピクセルが元の見た目を保つ強さ。1.0 = 完全に未調色。"));
        SliderRow(i18n::Tr3("HUD edge band", "HUD 边缘带", "HUD エッジ帯"),
                  &g_settings.hudMargin, 0.0f, 0.25f, "%.2f", "HudMargin", 0.05f,
                  Help("Soft band at the screen edges for health bars, minimaps and corner HUD. 0 = text/icon detection only.",
                       "屏幕边缘的柔和保护带，用于血条、小地图和角落 HUD。0 = 只检测文字/图标。",
                       "体力バー・ミニマップ・隅の HUD 用の画面端の柔らかい帯。0 = 文字/アイコン検出のみ。"));
        CheckboxRow(i18n::Tr3("Edge HUD also skips the grade", "边缘 HUD 也跳过调色", "端の HUD も調色から除外"),
                    &g_settings.hudGradeEdges, "HudGradeEdges", false,
                    Help("Off: only text/icons skip the grade, so the picture has no ungraded border. On: the edge band also skips the grade (protects big flat HUD panels) but can leave a soft ungraded frame.",
                         "关闭：只有文字/图标跳过调色，画面没有未调色边框。开启：边缘带也跳过调色（保护大块 HUD 面板），但可能出现一圈柔和的未调色边框。",
                         "オフ：文字/アイコンのみ調色をスキップし、未調色の枠は出ません。オン：端の帯全体も調色をスキップ（大きな HUD パネルを保護）しますが、柔らかい未調色の枠が出ることがあります。"));
        TextDisabled(i18n::Tr3("Detection is screen-space and stable. If a bright scene detail loses the grade, lower HUD strength.",
                               "检测基于屏幕空间且稳定。如果明亮场景细节也被保护，降低“HUD 保护强度”。",
                               "検出はスクリーンスペースで安定しています。明るい風景まで保護される場合は強度を下げてください。"));
    }
    CheckboxRow(i18n::Tr3("Half-rate HUD mask", "半分辨率 HUD 遮罩", "HUD マスクを半解像度で"),
                &g_settings.hudHalfRes, "HudHalfRes", false,
                Help("Samples the mask on a 2x texel grid: softer, less sensitive to single-pixel UI and cheaper-looking edges. The debug view shows the result.",
                     "以 2 倍像素间隔计算遮罩：更柔和、对单像素 UI 不敏感，边缘更省。调试视图可查看结果。",
                     "2 倍のテクセル間隔でマスクを計算します。より滑らかで単一ピクセルの UI に敏感になりにくく、デバッグ表示で結果を確認できます。"));
    const char* kDebugViews[] = {
        i18n::Tr3("Off", "关闭", "オフ"),
        i18n::Tr3("HUD mask", "HUD 遮罩", "HUD マスク"),
        i18n::Tr3("False colour", "伪色曝光", "フォールスカラー"),
        i18n::Tr3("Depth", "深度", "深度"),
    };
    int debugView = g_settings.debugView;
    if (debugView < 0 || debugView > 3)
        debugView = 0;
    if (g_api->Combo && g_api->Combo(i18n::Tr3("Debug view", "调试视图", "デバッグ表示"),
                                     &debugView, kDebugViews, 4, nullptr)) {
        g_settings.debugView = debugView;
        g_settings.hudDebug = debugView == 1; // legacy mirror
        settings::SetInt("DebugView", debugView);
        settings::SetBool("HudDebug", g_settings.hudDebug);
    }
    if (g_api->SameLine)
        g_api->SameLine();
    HelpMarker(Help("HUD mask: red = text/icon, green = spatial, blue = edge. False colour maps log luminance.",
                    "HUD 遮罩：红 = 文字/图标，绿 = 空间，蓝 = 边缘带。伪色显示对数亮度。",
                    "HUD マスク：赤 = 文字/アイコン、緑 = 空間、青 = エッジ。フォールスカラーは対数輝度を表示します。"));
}

void DrawBloomSection()
{
    Section(i18n::Tr(Key::BloomSection));

    CheckboxRow(i18n::Tr(Key::BloomEnable), &g_settings.bloomEnabled, "BloomEnable", false,
                i18n::Tr3("Adds a soft glow around bright highlights.",
                          "在明亮高光周围增加柔和光晕。",
                          "明るいハイライトの周囲に柔らかなグローを追加します。"));
    SliderRow(i18n::Tr(Key::BloomThreshold), &g_settings.bloomThreshold, 0.5f, 3.0f, "%.2f", "BloomThreshold", 1.0f,
              Help("Luma above which bloom starts. Higher = fewer highlights bloom.",
                   "开始泛光的亮度阈值。越高泛光越少。",
                   "ブルームを始める輝度。高いほど少なくなります。"));
    SliderRow(i18n::Tr(Key::BloomIntensity), &g_settings.bloomIntensity, 0.0f, 1.5f, "%.2f", "BloomIntensity", 0.5f,
              Help("Bloom brightness added to the composite.",
                   "合成时加入的泛光亮度。",
                   "合成時に加えるブルームの明るさ。"));
    SliderRow(i18n::Tr(Key::BloomRadius), &g_settings.bloomRadius, 0.5f, 3.0f, "%.2f", "BloomRadius", 1.0f,
              Help("Bloom blur radius. Larger = wider glow.",
                   "泛光模糊半径。越大光晕越宽。",
                   "ブルームのぼかし半径。大きいほど広がります。"));
    CheckboxRow(i18n::Tr3("Multi-scale bloom", "多尺度泛光", "マルチスケールブルーム"),
                &g_settings.multiScaleBloom, "MultiScaleBloom", true,
                i18n::Tr3("Adds wider bloom taps in the composite for a softer, film-like glow.",
                          "在合成阶段增加更宽的泛光采样，形成更柔和、胶片感的光晕。",
                          "合成時に広いブルームタップを追加し、より柔らかなフィルム風のグローにします。"));
    {
        const char* br[] = {
            i18n::Tr3("Half (1/2) - high quality", "半分辨率 (1/2) - 高质量", "半分 (1/2) - 高画質"),
            i18n::Tr3("Quarter (1/4) - balanced", "四分之一 (1/4) - 均衡", "1/4 - バランス"),
            i18n::Tr3("Eighth (1/8) - performance", "八分之一 (1/8) - 性能", "1/8 - パフォーマンス"),
        };
        int bi = g_settings.bloomDownscale == 4 ? 1 : (g_settings.bloomDownscale == 8 ? 2 : 0);
        if (g_api->Combo && g_api->Combo(i18n::Tr3("Bloom resolution##BloomDownscale", "泛光分辨率##BloomDownscale",
                                                   "ブルーム解像度##BloomDownscale"), &bi, br, 3, nullptr)) {
            const int ds = bi == 1 ? 4 : (bi == 2 ? 8 : 2);
            g_settings.bloomDownscale = ds;
            settings::SetInt("BloomDownscale", ds);
        }
        if (g_api->SameLine)
            g_api->SameLine();
        HelpMarker(i18n::Tr3("Bloom working resolution. Quarter/eighth cut bloom bandwidth and pixel work 4x/16x.",
                             "泛光工作分辨率。1/4 与 1/8 把泛光带宽和像素开销降到 1/4、1/16。",
                             "ブルームの作業解像度。1/4 と 1/8 で帯域と画素負荷を 4 倍/16 倍削減します。"));
    }
    CheckboxRow(i18n::Tr3("Compact R11G11B10 bloom targets", "R11G11B10 紧凑泛光目标", "R11G11B10 コンパクトブルーム"),
                &g_settings.bloomCompact, "BloomCompact", true,
                i18n::Tr3("Half the VRAM/bandwidth of RGBA16F for bloom targets when supported.",
                          "在支持时泛光目标改用 R11G11B10，显存/带宽为 RGBA16F 的一半。",
                          "対応環境でブルームターゲットを R11G11B10 にし、VRAM/帯域を半分にします。"));
}


void DrawDepthSection()
{
    Section(i18n::Tr3("Depth atmosphere", "景深氛围", "深度アトモスフィア"));

    CheckboxRow(i18n::Tr3("Enable depth atmosphere (experimental)", "启用景深氛围（实验性）", "深度アトモスフィアを有効化（実験的）"),
                &g_settings.depthEnabled, "DepthEnable", false,
                Help("Only works when the game exposes a sampleable scene depth: D3D11/D3D12, no MSAA, and the depth view must be created after the plugin loads. UE5 titles such as NTE usually work; Vulkan, MSAA and games that hide their depth do not. The status line must show a resolution; \"no scene depth view\" means unsupported.",
                     "仅当游戏向 D3D11/D3D12 暴露可采样的场景深度时可用：不能用 MSAA，且深度视图必须在插件加载后创建。UE5 游戏（如异环）通常可用；Vulkan、MSAA、以及不暴露深度的游戏不可用。状态行必须显示分辨率；显示 no scene depth view 就表示不支持。",
                     "ゲームが D3D11/D3D12 でサンプリング可能なシーン深度を公開している場合のみ動作します。MSAA 不可、深度ビューはプラグイン読み込み後に作成される必要があります。UE5 のゲーム（NTE など）は通常動作します。Vulkan、MSAA、深度を隠すゲームでは動作しません。状態行に解像度が必要です。"));
    if (!g_settings.depthEnabled) {
        TextDisabled(cfx::depth::Status());
        return;
    }

    TextDisabled(i18n::Tr3("Distances are in metres.", "距离单位为米。", "距離の単位はメートルです。"));
    SliderRow(i18n::Tr3("Near plane", "近裁剪面", "ニアプレーン"),
              &g_settings.depthNear, 0.01f, 1.0f, "%.2f", "DepthNear", 0.10f,
              Help("Camera near plane in metres. UE defaults to 0.10 m.",
                   "相机近裁剪面，单位米。UE 默认 0.10 米。",
                   "カメラのニアプレーン（メートル）。UE の既定は 0.10m。"));
    SliderRow(i18n::Tr3("Far plane (0 = infinite)", "远裁剪面（0 = 无限远）", "ファープレーン（0 = 無限）"),
              &g_settings.depthFar, 0.0f, 5000.0f, "%.0f", "DepthFar", 0.0f,
              Help("Camera far plane in metres; 0 means an infinite far plane (UE5 default).",
                   "相机远裁剪面，单位米；0 表示无限远（UE5 默认）。",
                   "カメラのファープレーン（メートル）。0 は無限遠（UE5 既定）。"));
    SliderRow(i18n::Tr3("Depth fog", "深度雾", "深度フォグ"),
              &g_settings.depthFog, 0.0f, 1.0f, "%.2f", "DepthFog", 0.0f,
              Help("Fades distant pixels toward a neutral fog colour. Requires depth capture.",
                   "把远处像素淡入中性雾色。需要深度捕获。",
                   "遠景をニュートラルなフォグ色へフェードします。深度キャプチャが必要です。"));
    SliderRow(i18n::Tr3("Fog start (m)", "雾起点（米）", "フォグ開始（m）"),
              &g_settings.depthFogStart, 0.0f, 500.0f, "%.1f", "DepthFogStart", 25.0f,
              Help("Distance in metres where the fog starts.", "雾开始的距离（米）。",
                   "フォグが始まる距離（m）。"));
    SliderRow(i18n::Tr3("Fog end (m)", "雾终点（米）", "フォグ終了（m）"),
              &g_settings.depthFogEnd, 0.1f, 2000.0f, "%.1f", "DepthFogEnd", 120.0f,
              Help("Distance in metres where the fog is full strength.", "雾达到全强度的距离（米）。",
                   "フォグが最大になる距離（m）。"));
    SliderRow(i18n::Tr3("Sky tint", "天空染色", "空の色付け"),
              &g_settings.depthSkyTint, 0.0f, 1.0f, "%.2f", "DepthSkyTint", 0.0f,
              Help("Tints far-plane/sky pixels a cool blue. Requires depth capture.",
                   "把远平面/天空像素染成冷蓝色。需要深度捕获。",
                   "遠平面/空のピクセルをクールな青に染めます。深度キャプチャが必要です。"));
    CheckboxRow(i18n::Tr3("Depth of field", "深度景深", "深度被写界深度"),
                &g_settings.depthDofEnabled, "DepthDof", false,
                Help("Real focus blur from the captured depth buffer. Background only: pixels in front of the focus distance stay sharp. Requires depth capture.",
                     "用捕获的深度做真实景深。只模糊背景：比对焦距离更近的像素保持清晰。需要深度捕获。",
                     "キャプチャした深度で実際のぼかし。背景のみで、フォーカス距離より手前はシャープなままです。深度キャプチャが必要です。"));
    if (g_settings.depthDofEnabled) {
        SliderRow(i18n::Tr3("Focus distance (m)", "对焦距离（米）", "フォーカス距離（m）"),
                  &g_settings.depthFocus, 0.05f, 100000.0f, "%.1f", "DepthFocus", 8.0f,
                  Help("Distance in metres to keep sharp.", "保持清晰的距离（米）。",
                       "シャープに保つ距離（m）。"));
        SliderRow(i18n::Tr3("In-focus range (m)", "清晰范围（米）", "合焦範囲（m）"),
                  &g_settings.depthRange, 0.01f, 100000.0f, "%.1f", "DepthRange", 3.0f,
                  Help("Half-width of the in-focus band, in metres.", "合焦带的半宽（米）。",
                       "合焦帯の半幅（m）。"));
        SliderRow(i18n::Tr3("Max blur (pixels)", "最大模糊（像素）", "最大ぼかし（px）"),
                  &g_settings.depthBlur, 0.0f, 16.0f, "%.1f", "DepthBlur", 6.0f,
                  Help("Largest blur radius in output pixels.", "最大模糊半径（输出像素）。",
                       "最大ぼかし半径（出力ピクセル）。"));
    }
    CheckboxRow(i18n::Tr3("Depth is reversed-Z (UE5)", "深度为反向 Z（UE5）", "深度は逆 Z（UE5）"),
                &g_settings.depthReversed, "DepthReversed", true,
                Help("UE5 uses reversed-Z; turn this off for games that use normal depth.",
                     "UE5 使用反向 Z；使用普通深度的游戏请关闭。",
                     "UE5 は逆 Z を使用します。通常深度のゲームではオフにしてください。"));
    TextDisabled(cfx::depth::Status());
}

void DrawDofSection()
{
    Section(i18n::Tr(Key::DofSection));

    CheckboxRow(i18n::Tr(Key::DofEnable), &g_settings.dofEnabled, "DofEnable", false,
                i18n::Tr3("Screen-space focus blur: blurs outside the focus circle. No game depth buffer is read.",
                          "屏幕空间聚焦模糊：模糊焦点圆以外的区域，不读取游戏深度缓冲。",
                          "スクリーンスペースのフォーカスぼかし。フォーカス円の外側をぼかし、深度バッファは読みません。"));
    SliderRow(i18n::Tr(Key::DofStrength), &g_settings.dofStrength, 0.0f, 1.0f, "%.2f", "DofStrength", 0.0f,
              Help("Blur strength outside the focus circle.",
                   "焦点圆外的模糊强度。",
                   "フォーカス円外のぼかし強度。"));
    SliderRow(i18n::Tr(Key::DofFocusX), &g_settings.dofFocusX, 0.0f, 1.0f, "%.2f", "DofFocusX", 0.5f,
              Help("Focus circle center X (0 = left, 1 = right).",
                   "焦点圆中心 X（0 = 左，1 = 右）。",
                   "フォーカス円の中心 X（0 = 左、1 = 右）。"));
    SliderRow(i18n::Tr(Key::DofFocusY), &g_settings.dofFocusY, 0.0f, 1.0f, "%.2f", "DofFocusY", 0.5f,
              Help("Focus circle center Y (0 = top, 1 = bottom).",
                   "焦点圆中心 Y（0 = 上，1 = 下）。",
                   "フォーカス円の中心 Y（0 = 上、1 = 下）。"));
    SliderRow(i18n::Tr(Key::DofFocusRadius), &g_settings.dofFocusRadius, 0.02f, 0.8f, "%.2f", "DofFocusRadius", 0.25f,
              Help("Clear area radius. Larger = more of the frame stays sharp.",
                   "清晰区域半径。越大越多的画面保持清晰。",
                   "クリア領域の半径。大きいほど広範囲がシャープ。"));
    SliderRow(i18n::Tr(Key::DofBlurScale), &g_settings.dofBlurScale, 0.2f, 4.0f, "%.2f", "DofBlurScale", 1.0f,
              Help("Blur radius multiplier.", "模糊半径倍率。", "ぼかし半径の倍率。"));
    TextDisabled(i18n::Tr(Key::DofTooltip));
}

void DrawLutSection()
{
    Section(i18n::Tr(Key::LutSection));

    bool lutDeactivated = false;
    if (g_api->InputText) {
        g_api->InputText(i18n::Tr(Key::LutPath), g_settings.lutPath, sizeof(g_settings.lutPath));
        lutDeactivated = g_api->ItemDeactivatedAfterEdit && g_api->ItemDeactivatedAfterEdit();
    }
    if (g_api->SameLine)
        g_api->SameLine();
    if (g_api->Button && g_api->Button(i18n::Tr3("Reset##LutPath", "重置##LutPath", "リセット##LutPath"))) {
        g_settings.lutPath[0] = '\0';
        ReloadLut();
        lutDeactivated = false;
    }
    if (g_api->SameLine)
        g_api->SameLine();
    HelpMarker(i18n::Tr3("3D .cube LUT path. Reloaded when the field loses focus; the reset clears it.",
                         "3D .cube LUT 路径。输入框失焦时重新加载；重置按钮会清空。",
                         "3D .cube LUT のパス。フォーカスを外すと再読み込みし、リセットでクリアします。"));
    // Apply once the text field loses focus, not on every keystroke.
    if (lutDeactivated)
        ReloadLut();

    if (g_api->Button && g_api->Button(i18n::Tr(Key::LutReload)))
        ReloadLut();
    if (g_api->SameLine)
        g_api->SameLine();
    if (g_api->Button && g_api->Button(i18n::Tr(Key::LutClear))) {
        g_settings.lutPath[0] = '\0';
        ReloadLut();
    }

    const char* kInterp[] = {
        i18n::Tr3("Trilinear (original)", "三线性（原方案）", "トライリニア（元）"),
        i18n::Tr3("Tetrahedral (RenoDX)", "四面体（RenoDX）", "テトラヘドラル（RenoDX）"),
    };
    int interp = g_settings.lutInterp;
    if (interp < 0 || interp > 1)
        interp = 0;
    if (g_api->Combo && g_api->Combo(i18n::Tr3("LUT interpolation", "LUT 插值", "LUT 補間"),
                                     &interp, kInterp, 2, nullptr)) {
        g_settings.lutInterp = interp;
        settings::SetInt("LutInterp", interp);
    }
    if (g_api->SameLine)
        g_api->SameLine();
    HelpMarker(Help("Tetrahedral interpolation avoids the colour shifts of trilinear sampling near LUT cell edges.",
                    "四面体插值可避免三线性采样在 LUT 单元边缘产生的偏色。",
                    "テトラヘドラル補間は LUT セル境界付近の三線形補間による色ズレを抑えます。"));

    const char* kSpaces[] = {
        i18n::Tr3("Container (original)", "容器空间（原方案）", "コンテナ（元）"),
        "sRGB", i18n::Tr3("Display linear (RenoDX)", "显示线性（RenoDX）", "表示リニア（RenoDX）"),
    };
    int space = g_settings.lutSpace;
    if (space < 0 || space > 2)
        space = 2;
    if (g_api->Combo && g_api->Combo(i18n::Tr3("LUT colour space", "LUT 色彩空间", "LUT 色空間"),
                                     &space, kSpaces, 3, nullptr)) {
        g_settings.lutSpace = space;
        settings::SetInt("LutSpace", space);
    }
    if (g_api->SameLine)
        g_api->SameLine();
    HelpMarker(Help("Container keeps the old behaviour. sRGB / display linear convert before and after the LUT, for LUTs authored in those spaces. Display linear is the RenoDX-style default; use Container for HDR LUTs that need headroom above paper white.",
                    "容器空间保持原行为。sRGB / 显示线性会在 LUT 前后转换，适用于在这些空间中制作的 LUT。显示线性是 RenoDX 风格默认值；需要纸白以上 HDR 余量的 LUT 请用容器空间。",
                    "コンテナは従来通り。sRGB / 表示リニアは LUT の前後で変換し、その空間向け LUT に使います。"));

    SliderRow(i18n::Tr3("LUT strength", "LUT 强度", "LUT 強度"),
              &g_settings.lutStrength, 0.0f, 1.0f, "%.2f", "LutStrength", 1.0f,
              Help("Blend between the graded image and the LUT result. 1 = full LUT.",
                   "在调色结果和 LUT 结果之间混合。1 = 完全使用 LUT。",
                   "調色結果と LUT 結果のブレンド。1 = LUT を完全適用。"));

    SliderRow(i18n::Tr3("LUT brightness", "LUT 亮度", "LUT 明るさ"),
              &g_settings.lutBrightness, 0.0f, 2.0f, "%.2f", "LutBrightness", 1.0f,
              Help("Scales the sampled LUT result before it is blended back. 1 = unchanged.",
                   "在混合回图像前缩放 LUT 采样结果。1 = 不变。",
                   "ブレンド前に LUT のサンプル結果をスケールします。1 = 変更なし。"));

    {
        const char* bl[] = {
            i18n::Tr3("Baked 3D LUT: Off", "内部 3D LUT 烘焙：关闭", "ベイク 3D LUT：オフ"),
            "33^3 (fast)", "65^3 (high)",
        };
        int lm = g_settings.internalLutMode;
        if (lm < 0 || lm > 2)
            lm = 0;
        if (g_api->Combo && g_api->Combo(i18n::Tr3("Bake static grade to 3D LUT##InternalLut",
                                                   "静态调色烘焙为 3D LUT##InternalLut",
                                                   "静的グレードを 3D LUT にベイク##InternalLut"), &lm, bl, 3, nullptr)) {
            g_settings.internalLutMode = lm;
            settings::SetInt("InternalLutMode", lm);
        }
        if (g_api->SameLine)
            g_api->SameLine();
        HelpMarker(i18n::Tr3("Bakes static grade math into an internal 3D LUT (SDR inputs, no external .cube LUT / auto exposure).",
                             "把静态调色数学烘焙进内部 3D LUT（仅 SDR 输入，不与外部 .cube LUT / 自动曝光同时启用）。",
                             "静的グレード計算を内部 3D LUT にベイクします（SDR 入力専用、外部 .cube LUT や自動露出とは併用不可）。"));
    }
    if (g_status[0])
        TextDisabled(g_status);
}

void DrawAsciiCurveGrid(int mode, float strength, int cols, int rows)
{
    if (cols < 4)
        cols = 4;
    if (rows < 3)
        rows = 3;
    if (cols > 60)
        cols = 60;
    if (rows > 20)
        rows = 20;
    float samples[64] = {};
    curve_preview::Build(samples, 64, mode, strength);
    char grid[20][61];
    for (int r = 0; r < rows; ++r) {
        std::memset(grid[r], ' ', static_cast<size_t>(cols));
        grid[r][cols] = '\0';
    }
    int prevRow = -1;
    for (int x = 0; x < cols; ++x) {
        const int sample = (x * 63) / (cols - 1);
        float y = samples[sample];
        y = y < 0.0f ? 0.0f : (y > 1.0f ? 1.0f : y);
        int row = (rows - 1) - static_cast<int>(y * (rows - 1) + 0.5f);
        if (row < 0)
            row = 0;
        if (row >= rows)
            row = rows - 1;
        if (prevRow >= 0) {
            const int lo = prevRow < row ? prevRow : row;
            const int hi = prevRow < row ? row : prevRow;
            for (int r = lo; r <= hi; ++r)
                grid[r][x] = '*';
        } else {
            grid[row][x] = '*';
        }
        prevRow = row;
    }
    for (int r = 0; r < rows; ++r)
        TextDisabled(grid[r]);
    TextDisabled(i18n::Tr3("input dark -> bright", "输入 暗 -> 亮", "入力 暗 -> 明"));
}

void DrawAsciiHistogramGrid(const float* bins, int count, int cols, int rows)
{
    if (!bins || count <= 0)
        return;
    if (cols < 4)
        cols = 4;
    if (rows < 3)
        rows = 3;
    if (cols > 60)
        cols = 60;
    if (rows > 20)
        rows = 20;
    float maxv = 0.0f;
    for (int i = 0; i < count; ++i)
        maxv = bins[i] > maxv ? bins[i] : maxv;
    if (maxv <= 0.0f)
        return;
    char grid[20][61];
    for (int r = 0; r < rows; ++r) {
        std::memset(grid[r], ' ', static_cast<size_t>(cols));
        grid[r][cols] = '\0';
    }
    for (int c = 0; c < cols; ++c) {
        const int a = (c * count) / cols;
        const int b = ((c + 1) * count) / cols;
        float v = 0.0f;
        for (int i = a; i < b && i < count; ++i)
            v = bins[i] > v ? bins[i] : v;
        const float norm = v / maxv;
        for (int r = 0; r < rows; ++r) {
            if (norm >= static_cast<float>(r + 1) / static_cast<float>(rows))
                grid[(rows - 1) - r][c] = '#';
        }
    }
    for (int r = 0; r < rows; ++r)
        TextDisabled(grid[r]);
    TextDisabled(i18n::Tr3("shadow -> highlight", "阴影 -> 高光", "シャドウ -> ハイライト"));
}

// One-line ASCII sparkline. Unlike the multi-row grid this stays readable even
// when OptiScaler's menu font is proportional, because the shape is encoded in
// the glyph ramp instead of the character position.
void DrawSparkline(const float* values, int count)
{
    const char* ramp = " .:-=+*#%@";
    char line[64 + 1];
    if (!values || count <= 0)
        return;
    if (count > 64)
        count = 64;
    for (int i = 0; i < count; ++i) {
        float v = values[i];
        v = v < 0.0f ? 0.0f : (v > 1.0f ? 1.0f : v);
        line[i] = ramp[static_cast<int>(v * 9.0f + 0.5f)];
    }
    line[count] = '\0';
    TextDisabled(line);
}

// Full-tab preview page. OptiScaler's plugin API (v3) has no popup/window
// primitive, so this replaces the tab body instead of opening a floating
// modal: it gives the plots the whole panel width and a clear close button.
void DrawPreviewPage()
{
    Section(i18n::Tr3("Preview", "预览", "プレビュー"));
    if (g_api->Button && g_api->Button(i18n::Tr3("Close preview", "关闭预览", "プレビューを閉じる"))) {
        g_previewMode = 0;
        return;
    }

    TextDisabled(i18n::Tr3("Tone curve / mapper", "色调曲线 / 映射", "トーンカーブ / マッパー"));
    {
        float samples[64] = {};
        curve_preview::Build(samples, 64, g_settings.toneCurve, g_settings.curveStrength);
        DrawSparkline(samples, 64);
    }
    DrawAsciiCurveGrid(g_settings.toneCurve, g_settings.curveStrength, 46, 14);

    if (g_api->Separator)
        g_api->Separator();

    if (g_settings.hdrMode == 1 || g_settings.hdrMode == 2) {
        bool hdrHist = g_settings.hdrHistogram;
        if (g_api->Checkbox && g_api->Checkbox(i18n::Tr3("HDR luminance histogram", "HDR 亮度直方图",
                                                         "HDR 輝度ヒストグラム"),
                                               &hdrHist)) {
            g_settings.hdrHistogram = hdrHist;
            settings::SetBool("HdrHistogram", g_settings.hdrHistogram);
        }
        if (g_settings.hdrHistogram) {
            static float bins[cfx::histogram::kBins];
            if (cfx::histogram::Get(bins, cfx::histogram::kBins)) {
                char spark[64 + 1] = {};
                cfx::histogram::BuildAscii(spark, 64, bins, cfx::histogram::kBins);
                TextDisabled(spark);
                DrawAsciiHistogramGrid(bins, cfx::histogram::kBins, 46, 10);
            } else {
                TextDisabled(i18n::Tr3("Waiting for the next histogram sample...", "等待下一次直方图采样...",
                                       "次のヒストグラムサンプルを待っています..."));
            }
        } else {
            TextDisabled(i18n::Tr3("Enable the histogram to read a 64x64 HDR sample.",
                                   "启用后会读取 64×64 HDR 采样。",
                                   "有効にすると 64x64 の HDR サンプルを読み取ります。"));
        }
    }
}

void DrawGameHdrPanel();
void DrawHdrSection()
{
    Section("HDR");
    DrawGameHdrPanel();
    const gamehdr::HdrDiagnostics hd = gamehdr::Diagnostics();
    const bool universalMode = std::strcmp(hd.activeMode, "Universal HDR") == 0;
    const bool nativeMode = std::strcmp(hd.activeMode, "Native HDR") == 0;
    if (nativeMode)
        TextDisabled(i18n::Tr3(
            "Native HDR/SDR: keeps the game's own output. HDR is used only when the game itself supports and enables HDR; otherwise the game stays SDR (this mode never forces HDR). Color, LUT and effect filters still apply.",
            "原生 HDR/SDR：保留游戏自身输出。仅当游戏本身支持并开启 HDR 时才按 HDR 输出，否则保持 SDR（本模式不会强制开启 HDR）。色彩、LUT 和特效滤镜仍然生效。",
            "ネイティブ HDR/SDR: ゲーム自身の出力を保持します。ゲーム本体が HDR 対応かつ HDR 有効な場合のみ HDR となり、それ以外は SDR のままです（HDR を強制しません）。カラー/LUT/エフェクトは有効です。"));
    else if (gamehdr::UeRequested(g_settings.hdrWorkMode))
        TextDisabled(i18n::Tr3(
            "RenoDX HDR (UE Extended): Display controls remain available while waiting for a matching LUT draw. Check the current path above.",
            "RenoDX HDR（UE 扩展版）等待游戏绘制匹配的 LUT 时，显示级调节仍然有效。请以上方当前路径为准。",
            "RenoDX HDR（UE 拡張版）対応する LUT の描画を待つ間も表示調整は有効です。現在の経路は上記で確認できます。"));
    else if (gamehdr::WuwaRequested(g_settings.hdrWorkMode))
        TextDisabled(i18n::Tr3(
            "RenoDX HDR (WuWa experimental): tone mapping and 203/1000 nits are fixed by the replacement shader, so the generic HDR controls are hidden. Color, LUT and effect filters still apply.",
            "RenoDX HDR（鸣潮实验版）：色调映射与 203/1000 尼特由替换着色器固定，通用 HDR 控件已隐藏；色彩、LUT 和特效滤镜仍然生效。",
            "RenoDX HDR（鳴潮実験版）: トーンマップと 203/1000 nit は置換シェーダーで固定され、汎用 HDR 設定は非表示です。カラー/LUT/エフェクトは有効です。"));

    if (universalMode) {
    const char* hdrModes[] = {
        i18n::Tr3("Auto (recommended)", "自动（推荐）", "自動（推奨）"),
        i18n::Tr3("HDR10 PQ", "HDR10 PQ", "HDR10 PQ"),
        i18n::Tr3("AutoHDR", "自动 HDR", "オート HDR"),
        i18n::Tr3("SDR", "SDR", "SDR"),
    };
    int hdrMode = g_settings.hdrMode;
    if (hdrMode < 0 || hdrMode > 3)
        hdrMode = 0;
    if (g_api->Combo && g_api->Combo(i18n::Tr3("Output", "输出编码", "HDR モード"), &hdrMode, hdrModes, 4, nullptr)) {
        g_settings.hdrMode = hdrMode;
        settings::SetInt("HdrMode", hdrMode);
        settings::SetBool("AutoHdr", hdrMode == 2); // legacy key
    }
    if (g_api->SameLine)
        g_api->SameLine();
    if (g_api->Button && g_api->Button(i18n::Tr3("Reset##HdrMode", "重置##HdrMode", "リセット##HdrMode"))) {
        g_settings.hdrMode = 0;
        settings::SetInt("HdrMode", 0);
        settings::SetBool("AutoHdr", false);
    }
    if (g_api->SameLine)
        g_api->SameLine();
    HelpMarker(i18n::Tr3("Auto follows the swap chain; HDR10 PQ / AutoHDR / SDR force a pipeline.",
                         "自动跟随交换链；HDR10 PQ / 自动 HDR / SDR 强制使用对应管线。",
                         "自動はスワップチェーンに追従。HDR10 PQ / オート HDR / SDR は明示的に選択します。"));

    // No container dropdown: the plugin now switches the swap chain itself.
    // HDR10 PQ / AutoHDR always produce a real PQ container; SDR keeps SDR.
    TextDisabled(i18n::Tr3("HDR10 PQ / AutoHDR convert an SDR game and switch the output to HDR10 PQ. "
                           "SDR keeps the game's SDR output.",
                           "HDR10 PQ / 自动 HDR 会把 SDR 游戏转换并切换到 HDR10 PQ 输出；SDR 模式保持游戏的 SDR 输出。",
                           "HDR10 PQ / オート HDR は SDR ゲームを変換し、HDR10 PQ 出力に切り替えます。"
                           "SDR はゲームの SDR 出力を維持します。"));

    const bool showHdrTuning = g_settings.hdrMode == 1 || g_settings.hdrMode == 2;
    if (showHdrTuning) {
    SliderRow(i18n::Tr3("Paper white (nits)", "纸张白 (尼特)", "ペーパーホワイト (nit)"), &g_settings.hdrPaperWhite, 100.0f, 500.0f, "%.0f", "HdrPaperWhite", 203.0f,
              Help("HDR reference white in nits. Higher = brighter; 203 = neutral. SDR-in-HDR maps SDR white directly to this value.",
                   "HDR 参考白（尼特）。越高越亮；203 = 中性。SDR-in-HDR 会把 SDR 白直接映射到这个值。",
                   "HDR 基準白（nit）。高いほど明るくなります。203 = ニュートラル。SDR-in-HDR は SDR 白をこの値に直接マップします。"));
    SliderRow(i18n::Tr3("Peak nits (0 = auto)", "峰值尼特 (0 = 自动)", "ピーク nit (0 = 自動)"), &g_settings.hdrPeakNits, 0.0f, 4000.0f, "%.0f", "HdrPeakNits", 1000.0f,
              Help("Peak used by the tone map. 0 = display peak (auto); 1000 is the default HDR target.",
                   "色调映射使用的峰值。0 = 显示器峰值（自动）；1000 是默认 HDR 目标。",
                   "トーンマップのピーク。0 = 表示ピーク（自動）、1000 が既定の HDR ターゲットです。"));
    if (g_settings.hdrPeakNits <= 0.0f) {
        float peak = hooks::CachedDisplayPeakNits();
        char buf[96];
        if (peak >= 100.0f)
            snprintf(buf, sizeof(buf), i18n::Tr3("Auto: %.0f nits (display peak)", "自动：%.0f 尼特（显示器峰值）",
                                                 "自動：%.0f nit（表示ピーク）"),
                     peak);
        else
            snprintf(buf, sizeof(buf), "%s", i18n::Tr3("Auto: display peak", "自动：显示器峰值", "自動：表示ピーク"));
        TextDisabled(buf);
    } else {
        const auto& dinfoPeak = display_info::Get();
        if (dinfoPeak.valid && dinfoPeak.maxLuminance > 0.0f &&
            g_settings.hdrPeakNits > dinfoPeak.maxLuminance * 1.05f) {
            char warn[192];
            snprintf(warn, sizeof(warn),
                     i18n::Tr3("Peak %.0f nits is above this display (%.0f). Highlights may clip; set 0 for auto.",
                               "峰值 %.0f 尼特高于显示器（%.0f）。高光可能被裁剪；建议设为 0（自动）。",
                               "ピーク %.0f nit は表示（%.0f）を超えています。ハイライトがクリップする可能性があります。"
                               "0（自動）を推奨します。"),
                     g_settings.hdrPeakNits, dinfoPeak.maxLuminance);
            TextColored(1.0f, 0.70f, 0.20f, 1.0f, warn);
        }
    }
    SliderRow(i18n::Tr3("Black point", "黑场", "黒レベル"), &g_settings.hdrBlack, 0.0f, 0.1f, "%.3f", "HdrBlack", 0.0f,
              Help("HDR black lift. Smoothed 0.15x, so small moves stay very gentle.",
                   "HDR 黑场提升。已做 0.15 倍平滑，小幅滑动非常柔和。",
                   "HDR 黒レベルの持ち上げ。0.15 倍に平滑化済みで、小さな操作は非常に控えめです。"));
    SliderRow(i18n::Tr3("Local tone map", "局部色调映射", "ローカルトーンマップ"), &g_settings.hdrLocal, 0.0f, 1.0f, "%.2f", "HdrLocal", 0.0f,
              Help("Local highlight compression strength.",
                   "局部高光压缩强度。",
                   "ローカルハイライト圧縮の強さ。"));
    SliderRow(i18n::Tr3("Local radius (px)", "局部半径 (像素)", "ローカル半径 (px)"), &g_settings.hdrLocalRadius, 1.0f, 16.0f, "%.0f", "HdrLocalRadius", 4.0f,
              Help("Radius for local tone map and AutoHDR analysis.",
                   "局部色调映射和 AutoHDR 分析的半径。",
                   "ローカルトーンマップと AutoHDR 解析の半径。"));
    SliderRow(i18n::Tr3("AutoHDR strength", "自动 HDR 强度", "オート HDR 強度"), &g_settings.autoHdrStrength, 0.0f, 1.0f, "%.2f", "AutoHdrStrength", 0.5f,
              Help("How much AutoHDR lifts dark/mid content. Start around 0.3–0.6.",
                   "AutoHDR 提亮暗部/中间调的程度。建议从 0.3–0.6 开始。",
                   "AutoHDR が暗部/中間調を持ち上げる量。0.3–0.6 程度から。"));
    SliderRow(i18n::Tr3("AutoHDR target", "自动 HDR 目标亮度", "オート HDR ターゲット"), &g_settings.autoHdrTarget, 0.10f, 0.30f, "%.2f", "AutoHdrTarget", 0.18f,
              Help("Paper-white-relative target key for AutoHDR. 0.18 is a neutral middle gray.",
                   "AutoHDR 的目标纸白相对亮度。0.18 是中性中灰。",
                   "AutoHDR のペーパーホワイト相対ターゲット。0.18 はニュートラルなミドルグレー。"));
    SliderRow(i18n::Tr3("HDR boost (SDR -> HDR)", "HDR 提升（SDR -> HDR）", "HDR ブースト（SDR -> HDR）"),
              &g_settings.hdrBoost, 1.0f, 4.0f, "%.2f", "HdrBoost", 1.5f,
              Help("Lifts an SDR game's upper range toward the HDR peak. 1.0 keeps SDR white at paper white; 2.0 doubles it.",
                   "把 SDR 游戏的高光范围提升到 HDR 峰值。1.0 表示 SDR 白=纸张白；2.0 表示翻倍。",
                   "SDR ゲームの高輝度域を HDR ピークへ持ち上げます。1.0 で SDR 白=ペーパーホワイト、2.0 で 2 倍。"));
    SliderRow(i18n::Tr3("HDR gamut expansion", "HDR 色域扩展", "HDR 色域拡張"),
              &g_settings.gamutExpand, 0.0f, 1.0f, "%.2f", "GamutExpand", 0.0f,
              Help("Expands chroma in AP1 while preserving luminance. 0 = off. Linear output only.",
                   "在 AP1 中扩展彩度并保持亮度。0 = 关闭。仅线性输出有效。",
                   "AP1 で輝度を保ちながら彩度を拡張します。0 = オフ。リニア出力のみ。"));
    SliderRow(i18n::Tr3("Gamut mapping", "色域映射", "色域マッピング"), &g_settings.gamutMap, 0.0f, 1.0f, "%.2f", "GamutMap", 1.0f,
              Help("Hue/luma-preserving compression of out-of-gamut colours. SDR-in-HDR also converts BT.709 to BT.2020, so SDR no longer looks oversaturated.",
                   "对超出色域的颜色做保色相、保亮度压缩。SDR-in-HDR 还会把 BT.709 转到 BT.2020，SDR 不再过饱和。",
                   "色域外の色を色相・輝度を保って圧縮します。SDR-in-HDR では BT.709 を BT.2020 に変換し、過飽和を防ぎます。"));
    }

    const char* modeNote = i18n::Tr3("Auto: HDR10 PQ on PQ, scRGB on float, SDR on UNORM.",
                                     "自动：PQ 用 HDR10 PQ，浮点用 scRGB，UNORM 用 SDR。",
                                     "自動：PQ は HDR10 PQ、浮動小数点は scRGB、UNORM は SDR。");
    if (g_settings.hdrMode == 1)
        modeNote = i18n::Tr3("Force HDR10 PQ output; an SDR game is converted to HDR10 PQ.",
                             "强制 HDR10 PQ 输出；SDR 游戏会转换到 HDR10 PQ。",
                             "HDR10 PQ 出力を強制します。SDR ゲームは HDR10 PQ に変換されます。");
    else if (g_settings.hdrMode == 2)
        modeNote = i18n::Tr3("HDR10 PQ + adaptive SDR-to-HDR expansion; converts an SDR game to HDR.",
                             "HDR10 PQ + 自适应 SDR->HDR 扩展；把 SDR 游戏转换为 HDR。",
                             "HDR10 PQ + 適応 SDR→HDR 拡張。SDR ゲームを HDR に変換します。");
    else if (g_settings.hdrMode == 3)
        modeNote = i18n::Tr3("Keep the game's SDR output; a native PQ game is treated as SDR in the PQ container.",
                             "保持游戏的 SDR 输出；原生 PQ 游戏会在 PQ 容器中按 SDR 处理。",
                             "ゲームの SDR 出力を維持します。ネイティブ PQ ゲームは PQ コンテナ内で SDR として扱います。");
    TextDisabled(modeNote);

    // Resolved pipeline. The plugin owns the output container now, so the user
    // only sees "Output" and "Input" instead of a container override.
    const auto hc = hooks::HdrContainer();
    if (hc.valid) {
        char pbuf[192];
        snprintf(pbuf, sizeof(pbuf), "%s: %s | %s: %s",
                 i18n::Tr3("Output", "输出", "出力"),
                  hc.scRgb ? i18n::Tr3("scRGB", "scRGB", "scRGB")
                           : (hc.pq ? i18n::Tr3("HDR10 PQ", "HDR10 PQ", "HDR10 PQ")
                                    : i18n::Tr3("SDR", "SDR", "SDR")),
                 i18n::Tr3("Input", "输入", "入力"),
                 hc.inputPq ? i18n::Tr3("HDR10 PQ", "HDR10 PQ", "HDR10 PQ")
                            : (hc.known ? i18n::Tr3("SDR", "SDR", "SDR")
                                        : i18n::Tr3("SDR (auto)", "SDR（自动）", "SDR（自動）")));
        TextDisabled(pbuf);
        if (!hc.known && hc.tenBit && !hc.inputPq) {
            TextDisabled(i18n::Tr3("The game did not declare an HDR colour space, so Auto treats it as SDR. "
                                   "HDR10 PQ / AutoHDR will upgrade it to HDR.",
                                   "游戏未声明 HDR 色彩空间，自动模式按 SDR 处理。HDR10 PQ / 自动 HDR 会把它升级到 HDR。",
                                   "ゲームが HDR 色空間を宣言していないため、自動は SDR として扱います。"
                                   "HDR10 PQ / オート HDR は HDR にアップグレードします。"));
        }
        if ((g_settings.hdrMode == 1 || g_settings.hdrMode == 2) && !hc.pq && !hc.scRgb) {
            TextColored(1.0f, 0.70f, 0.20f, 1.0f,
                        i18n::Tr3("HDR output is not available for this swap chain; using SDR.",
                                  "此交换链不支持 HDR 输出；当前使用 SDR。",
                                  "このスワップチェーンでは HDR 出力を利用できないため、SDR を使用します。"));
        }
    }

    if (showHdrTuning) {
    // The OptiScaler plugin API has no popup/window primitive, and its panel is
    // too narrow for a readable plot. Open a full-tab preview page instead.
    if (g_api->Button) {
        const char* label = i18n::Tr3("Open preview (tone curve + histogram)##OpenPreview",
                                      "打开预览（色调曲线 + 直方图）##OpenPreview",
                                      "プレビューを開く（トーンカーブ + ヒストグラム）##OpenPreview");
        if (g_api->Button(label))
            g_previewMode = 1;
    }
    if (g_api->SameLine)
        g_api->SameLine();
    HelpMarker(i18n::Tr3("Shows the curve and HDR histogram on a full-tab page (the plugin panel cannot open "
                         "floating windows).",
                         "在整页预览中显示曲线和 HDR 直方图（插件面板无法打开浮动窗口）。",
                         "タブ全体のページでカーブと HDR ヒストグラムを表示します（プラグインパネルは"
                         "フローティングウィンドウを開けません）。"));

    if (g_settings.hdrHistogram) {
        static float bins[cfx::histogram::kBins];
        if (cfx::histogram::Get(bins, cfx::histogram::kBins)) {
            TextDisabled(i18n::Tr3("Histogram ready - open the preview to inspect it.",
                                   "直方图已就绪 - 打开预览查看。",
                                   "ヒストグラム準備完了 - プレビューで確認できます。"));
        }
    }

    // RenoDX-style display readout: peak / SDR white / HDR state.
    const auto& dinfo = display_info::Get();
    char dbuf[256];
    if (dinfo.valid) {
        snprintf(dbuf, sizeof(dbuf), "%s: %s | HDR=%d | Peak=%.0f | SDR white=%.0f | Full=%.0f",
                 i18n::Tr3("Display", "显示器", "ディスプレイ"),
                 dinfo.name[0] ? dinfo.name : "?",
                 dinfo.hdrEnabled ? 1 : 0, dinfo.maxLuminance, dinfo.sdrWhiteNits,
                 dinfo.maxFullFrameLuminance);
        TextDisabled(dbuf);
        if (g_api->Button && g_api->Button(i18n::Tr3("Use display SDR white", "使用显示器 SDR 白",
                                                     "表示の SDR 白を使用"))) {
            g_settings.hdrPaperWhite = dinfo.sdrWhiteNits > 50.0f ? dinfo.sdrWhiteNits : 203.0f;
            settings::SetFloat("HdrPaperWhite", g_settings.hdrPaperWhite);
        }
        if (g_api->SameLine)
            g_api->SameLine();
        if (g_api->Button) {
            const char* label = dinfo.hdrEnabled
                                    ? i18n::Tr3("Disable Windows HDR", "关闭 Windows HDR", "Windows HDR を無効化")
                                    : i18n::Tr3("Enable Windows HDR", "开启 Windows HDR", "Windows HDR を有効化");
            if (g_api->Button(label)) {
                IDXGISwapChain* sc = hooks::ActiveSwapChain();
                if (sc) {
                    display_info::SetHdrEnabled(sc, !dinfo.hdrEnabled);
                    snprintf(g_status, sizeof(g_status), "%s",
                             i18n::Tr3("Display HDR state changed. Restart the game if the image does not update.",
                                       "已切换显示器 HDR 状态。若画面未更新，请重启游戏。",
                                       "表示の HDR 状態を変更しました。画面が更新されない場合はゲームを再起動してください。"));
                }
            }
        }
    } else {
        TextDisabled(i18n::Tr3("Display info: waiting for the first filtered frame.",
                               "显示器信息：等待首帧滤镜画面。",
                               "表示情報：最初のフィルター済みフレームを待っています。"));
    }
    } else {
        TextDisabled(i18n::Tr3("HDR tuning controls are shown only in HDR10 PQ or AutoHDR mode.",
                               "HDR 细调参数仅在 HDR10 PQ 或自动 HDR 模式显示。",
                               "HDR 詳細設定は HDR10 PQ またはオート HDR モードで表示されます。"));
    }
    }
}

void DrawLanguageSection()
{
    Section(i18n::Tr3("Language", "语言", "言語"));

    const bool ready = g_optiFontReadyAtLaunch;
    const char* items[5] = {
        i18n::Tr3("Auto", "自动", "自動"),
        "English",
        ready ? "简体中文" : "Chinese (Simplified)",
        ready ? "日本語" : "Japanese",
        ready ? "繁體中文" : "Chinese (Traditional)",
    };
    int sel = g_settings.language;
    if (sel < 0 || sel > 4)
        sel = 0;
    if (g_api->Combo && g_api->Combo("##cfx_lang", &sel, items, 5, nullptr)) {
        g_settings.language = sel;
        settings::SetInt("Language", sel);
        i18n::SetLanguage(static_cast<i18n::Lang>(sel));
        i18n::SetCjkAvailable(ready);
    }
    if (g_api->SameLine)
        g_api->SameLine();
    if (g_api->Button && g_api->Button(i18n::Tr3("Reset##Language", "重置##Language", "リセット##Language"))) {
        g_settings.language = 0;
        settings::SetInt("Language", 0);
        i18n::SetLanguage(i18n::Lang::Auto);
        i18n::SetCjkAvailable(ready);
    }
    if (g_api->SameLine)
        g_api->SameLine();
    HelpMarker(i18n::Tr3("UI language. Auto follows Windows; CJK needs a font in OptiScaler.ini. Simplified and Traditional Chinese are separate.",
                         "界面语言。自动跟随 Windows；中日文需要 OptiScaler.ini 里的字体。简体和繁体中文是独立选项。",
                         "UI 言語。自動は Windows に追従。CJK は OptiScaler.ini のフォントが必要です。簡体字と繁体字は別々に選べます。"));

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
    const char* keys[]={"F1","F2","F3","F4","F5","F6","F7","F8","F9","F10","F11"};
    int32_t idx=g_settings.compareKey-1;
    if(g_api->Combo&&g_api->Combo(i18n::Tr3("Hold to compare","按住对比原画","比較キー"),&idx,keys,11,nullptr)){
        g_settings.compareKey=idx+1;settings::SetInt("CompareFKey",idx+1);
    }
    Section(i18n::Tr(Key::OtherSection));

    CheckboxRow(i18n::Tr3("sRGB input (UNORM swap chain)", "sRGB 输入 (UNORM 交换链)", "sRGB 入力 (UNORM スワップチェーン)"),
                &g_settings.srgbInput, "SrgbInput", false,
                i18n::Tr3("Only for R8G8B8A8_UNORM games whose output is sRGB-encoded. _SRGB formats are already converted by the GPU.",
                          "仅用于输出为 sRGB 编码的 R8G8B8A8_UNORM 游戏。_SRGB 格式已由 GPU 转换。",
                          "出力が sRGB エンコードされた R8G8B8A8_UNORM のゲーム向け。_SRGB 形式は GPU が既に変換しています。"));

    CheckboxRow(i18n::Tr3("Filter once per frame (FG dedup)", "每帧只过滤一次 (FG 去重)", "1フレーム1回のみフィルタ (FG 重複除去)"),
                &g_settings.fgDedup, "FgDedup", true,
                i18n::Tr3("Skips a repeat present of the same back buffer within 1 ms. Keeps frame generation from paying the filter cost twice.",
                          "跳过 1 毫秒内对同一后台缓冲区的重复 Present。避免帧生成重复支付滤镜开销。",
                          "1ms 以内に同じバックバッファが再 Present された場合にスキップします。フレーム生成でフィルタコストを二重に払わないようにします。"));

    {
        const char* fgItems[] = {
            i18n::Tr3("Auto (legacy rule)", "自动（沿用旧规则）", "自動（旧ルール）"),
            i18n::Tr3("Before FG - real frames only", "帧生成前 - 只处理真实帧", "FG 前 - 実フレームのみ"),
            i18n::Tr3("After FG - filter final output", "帧生成后 - 过滤最终输出", "FG 後 - 最終出力をフィルタ"),
        };
        int fm = g_settings.fgMode;
        if (fm < 0 || fm > 2)
            fm = 0;
        if (g_api->Combo && g_api->Combo(i18n::Tr3("Frame-generation filtering##FgMode", "帧生成滤镜策略##FgMode",
                                                   "フレーム生成フィルタ方針##FgMode"), &fm, fgItems, 3, nullptr)) {
            g_settings.fgMode = fm;
            g_settings.filterFgOutput = (fm == 2);
            settings::SetInt("FgMode", fm);
            settings::SetBool("FilterFgOutput", g_settings.filterFgOutput);
        }
        if (g_api->SameLine)
            g_api->SameLine();
        HelpMarker(i18n::Tr3("Before FG filters real frames once; After FG filters every final frame; Auto follows FilterFgOutput.",
                             "帧生成前只处理真实帧；帧生成后处理每个最终输出帧；自动沿用 FilterFgOutput。",
                             "FG 前は実フレームのみ、FG 後は全最終フレームを処理。自動は FilterFgOutput に従います。"));
    }
    {
        const char* budgets[] = {
            i18n::Tr3("GPU budget: Off", "GPU 毫秒预算：关闭", "GPU 予算：オフ"),
            i18n::Tr3("0.2 ms (Esports)", "0.2 ms（电竞）", "0.2 ms（eスポーツ）"),
            i18n::Tr3("0.5 ms (Performance)", "0.5 ms（性能）", "0.5 ms（パフォーマンス）"),
            i18n::Tr3("1.0 ms (Balanced)", "1.0 ms（均衡）", "1.0 ms（バランス）"),
            i18n::Tr3("2.0 ms (Quality)", "2.0 ms（画质）", "2.0 ms（画質）"),
            i18n::Tr3("Unlimited", "不限制", "無制限"),
        };
        int bm = g_settings.gpuBudgetMode;
        if (bm < 0 || bm > 5)
            bm = 0;
        if (g_api->Combo && g_api->Combo("##GpuBudgetMode", &bm, budgets, 6, nullptr)) {
            g_settings.gpuBudgetMode = bm;
            settings::SetInt("GpuBudgetMode", bm);
        }
        if (g_api->SameLine)
            g_api->SameLine();
        HelpMarker(i18n::Tr3("Caps filter GPU time. Over budget: bloom 1/4->1/8, HDR local radius, clarity/deband, HUD text mask; base grade stays. Needs GPU timing.",
                             "限制滤镜 GPU 耗时。超预算依次降级：泛光 1/4->1/8、局部 HDR 半径、清晰度/去色带、HUD 文字遮罩；基础调色保持不变。需要 GPU 计时。",
                             "フィルターの GPU 時間を上限内に抑えます。超過時はブルーム 1/4→1/8、ローカル HDR 半径、クラリティ/デバンド、HUD 文字マスクの順で下げます。GPU タイミングが必要です。"));
    }
    CheckboxRow(i18n::Tr3("Lightweight shader variants", "轻量着色器变体", "軽量シェーダーバリアント"),
                &g_settings.lightweightShaders, "LightweightShaders", true,
                i18n::Tr3("Compiles specialized Color / Color+LUT / Detail / HDR single-pass shaders with unused features removed.",
                          "编译 Color / Color+LUT / Detail / HDR 专用单 Pass 着色器，移除未使用功能块。",
                          "Color / Color+LUT / Detail / HDR 専用の単一パスシェーダーを未使用機能を削って生成します。"));
    CheckboxRow(i18n::Tr3("Adaptive quality (GPU timing)", "自适应画质（GPU 计时）",
                          "適応画質（GPU タイミング）"),
                &g_settings.adaptiveQuality, "AdaptiveQuality", false,
                Help("Lowers the selected image-quality tier when the filter's own GPU time is over ~4 ms. Requires GPU timing; off by default.",
                     "当滤镜自身 GPU 时间超过约 4 ms 时自动降低画面质感档位。需要 GPU 计时；默认关闭。",
                     "フィルター自身の GPU 時間が約 4ms を超えると画質ティアを下げます。GPU タイミングが必要で、既定はオフです。"));
    CheckboxRow(i18n::Tr3("Force filter when neutral", "中性时也强制滤镜", "ニュートラルでもフィルター"),
                &g_settings.forceFilter, "ForceFilter", false,
                i18n::Tr3("Debug/testing only. Normally every-neutral settings bypass the filter with zero extra GPU passes.",
                          "仅调试/测试。通常所有设置中性时会零开销直通，不执行滤镜。",
                          "デバッグ/テスト用。通常は全設定ニュートラル時にゼロコストでパススルーします。"));
    CheckboxRow(i18n::Tr3("FP16 intermediate targets", "FP16 中间目标", "FP16 中間ターゲット"),
                &g_settings.internalFp16, "InternalFp16", true,
                i18n::Tr3("Uses R16G16B16A16_FLOAT for the graded/bloom targets. More precision for HDR/LUT; slightly more VRAM/bandwidth. Vulkan applies the change on resize/restart.",
                          "调色/泛光中间目标改用 R16G16B16A16_FLOAT。HDR/LUT 精度更高，显存/带宽略增。Vulkan 在改分辨率/重启后生效。",
                          "調色/ブルームの中間ターゲットを R16G16B16A16_FLOAT にします。HDR/LUT の精度が上がり、VRAM/帯域が少し増えます。Vulkan はリサイズ/再起動後に反映されます。"));

    CheckboxRow(i18n::Tr3("Dump shaders on next launch", "下次启动导出着色器", "次回起動時にシェーダーを出力"),
                &g_settings.shaderDump, "ShaderDump", false,
                i18n::Tr3("Writes the embedded HLSL passes to CameraFilters_shaders/hlsl.",
                          "把内嵌 HLSL pass 写到 CameraFilters_shaders/hlsl。",
                          "埋め込み HLSL パスを CameraFilters_shaders/hlsl に書き出します。"));
    CheckboxRow(i18n::Tr3("Hot reload HLSL overrides", "热重载 HLSL 覆盖文件", "HLSL 上書きをホットリロード"),
                &g_settings.shaderHotReload, "ShaderHotReload", false,
                i18n::Tr3("D3D11/D3D12 only. Edit the dumped files and the pipeline recompiles automatically.",
                          "仅 D3D11/D3D12。编辑导出的文件后管线会自动重编译。",
                          "D3D11/D3D12 のみ。出力したファイルを編集すると自動で再コンパイルします。"));
    if (g_api->Button && g_api->Button(i18n::Tr3("Dump shaders now", "立即导出着色器", "今すぐシェーダーを出力"))) {
        shader_tools::DumpNow();
        snprintf(g_status, sizeof(g_status), "%s",
                 i18n::Tr3("Shaders dumped.", "着色器已导出。", "シェーダーを出力しました。"));
    }
    if (g_api->SameLine)
        g_api->SameLine();
    if (g_api->Button && g_api->Button(i18n::Tr3("Reload shaders", "重新加载着色器", "シェーダーを再読み込み"))) {
        shader_tools::RequestReload();
        snprintf(g_status, sizeof(g_status), "%s",
                 i18n::Tr3("Shader reload requested.", "已请求重新加载着色器。", "シェーダーの再読み込みを要求しました。"));
    }
    TextDisabled(shader_tools::Directory());

    CheckboxRow(i18n::Tr3("GPU timing (D3D11/D3D12)", "GPU 计时 (D3D11/D3D12)", "GPU タイミング (D3D11/D3D12)"),
                &g_settings.gpuTiming, "GpuTiming", false,
                i18n::Tr3("Reads timestamp queries once the GPU finishes the frame. The last total filter time is shown below.",
                          "GPU 完成一帧后读取时间戳查询，下方显示最近一次滤镜总耗时。",
                          "GPU がフレームを完了した後にタイムスタンプクエリを読み取ります。直近のフィルター合計時間を下に表示します。"));
    {
        char gpu[96];
        const float gpuMs = filter::GpuTimingMs();
        if (!filter::GpuTimingSupported())
            snprintf(gpu, sizeof(gpu), "%s",
                     i18n::Tr3("GPU timing: N/A on this backend", "GPU 计时：此渲染后端不支持",
                               "GPU タイミング：このバックエンドでは未対応"));
        else if (gpuMs > 0.0f)
            snprintf(gpu, sizeof(gpu), "GPU: %.2f ms", gpuMs);
        else
            snprintf(gpu, sizeof(gpu), "%s",
                     i18n::Tr3("GPU timing: waiting for a filtered frame", "GPU 计时：等待滤镜绘制首帧",
                               "GPU タイミング：フィルター初回フレーム待機中"));
        TextDisabled(gpu);
    }
    {
        char up[192];
        snprintf(up, sizeof(up), "%s: %s | %s: %s",
                 i18n::Tr3("Upscalers", "超分", "アップスケーラー"), hooks::UpscalerStatus(),
                 i18n::Tr3("FG output", "帧生成输出", "FG 出力"),
                 hooks::FrameGenerationActive() ? i18n::Tr3("active", "活动", "有効")
                                                : i18n::Tr3("inactive", "未活动", "無効"));
        TextDisabled(up);
    }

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
    TextDisabled(i18n::Tr3(
        "RenoDX engine shader replacements (Lumen/AO/GT-VBGI/material/RT shadows) need per-game hooks and are not part of this post-process.",
        "RenoDX 的引擎着色器替换（Lumen/AO/GT-VBGI/材质/光追阴影）需要逐游戏 Hook，不属于此外处理滤镜。",
        "RenoDX のエンジンシェーダー置換（Lumen/AO/GT-VBGI/マテリアル/RT シャドウ）はゲームごとの Hook が必要で、"
        "このポストプロセスには含まれません。"));
    snprintf(buf, sizeof(buf), "%s: %s", i18n::Tr3("INI", "INI", "INI"), settings::IniPath());
    TextDisabled(buf);
}

void DrawPerformanceSection()
{
    Section(i18n::Tr3("Performance monitor", "性能监视器", "パフォーマンスモニター"));
    const perf::Snapshot ps = perf::Get();
    static const char* kApiNames[] = { "None", "D3D11", "D3D12", "Vulkan" };
    const int apiIdx = (ps.api >= 0 && ps.api <= 3) ? ps.api : 0;
    char buf[320];
    snprintf(buf, sizeof(buf), "API: %s  |  %dx%d  |  %s", kApiNames[apiIdx], ps.width, ps.height,
             ps.filterActive ? i18n::Tr3("filtering", "滤镜中", "フィルター中")
                             : (ps.histogramOnly ? i18n::Tr3("histogram only", "仅亮度统计", "輝度統計のみ")
                                                 : i18n::Tr3("bypass", "直通", "パススルー")));
    TextDisabled(buf);
    snprintf(buf, sizeof(buf), "%s: %s  |  %s: %s", i18n::Tr3("Render path", "渲染路径", "描画パス"),
             ps.renderPath[0] ? ps.renderPath : "-", i18n::Tr3("Variant", "着色器变体", "バリアント"),
             ps.shaderVariant[0] ? ps.shaderVariant : "-");
    TextDisabled(buf);
    snprintf(buf, sizeof(buf), "%s: %d  |  %s: %d", i18n::Tr3("Shader passes", "着色器 Pass", "シェーダーパス"),
             ps.shaderPasses, i18n::Tr3("Full-screen copies", "全屏复制", "全画面コピー"), ps.fullscreenCopies);
    TextDisabled(buf);
    if (ps.timingAvailable && ps.timingEnabled) {
        if (ps.gpuTotalMs > 0.0f) {
            snprintf(buf, sizeof(buf), "GPU: %.3f ms  (%s %.3f | %s %.3f | %s %.3f | %s %.3f)", ps.gpuTotalMs,
                     i18n::Tr3("grade", "调色", "グレード"), ps.gpuGradeMs,
                     i18n::Tr3("bloom", "泛光", "ブルーム"), ps.gpuBloomMs,
                     i18n::Tr3("comp/copy", "合成/复制", "合成/コピー"), ps.gpuCompositeMs,
                     i18n::Tr3("extra", "其他", "その他"), ps.gpuExtraMs);
        } else {
            snprintf(buf, sizeof(buf), "%s", i18n::Tr3("GPU: waiting for a filtered frame", "GPU：等待滤镜帧",
                                                       "GPU：フィルターフレーム待機中"));
        }
        TextDisabled(buf);
    } else if (!ps.timingAvailable) {
        TextDisabled(i18n::Tr3("GPU timing: N/A on this backend", "GPU 计时：此渲染后端不支持",
                               "GPU タイミング：このバックエンドでは未対応"));
    } else {
        TextDisabled(i18n::Tr3("GPU timing: enable GPU timing to measure stages", "GPU 计时：开启后显示分阶段耗时",
                               "GPU タイミング：有効にするとステージ別に計測します"));
    }
    snprintf(buf, sizeof(buf), "%s: %.3f ms  |  %s: %.1f MiB", i18n::Tr3("CPU submit", "CPU 提交", "CPU 投入"),
             ps.cpuSubmitMs, i18n::Tr3("VRAM allocated", "显存占用", "VRAM 使用量"),
             static_cast<double>(ps.vramBytes) / (1024.0 * 1024.0));
    TextDisabled(buf);
    snprintf(buf, sizeof(buf), "%s: %s%s", i18n::Tr3("Histogram readback", "亮度回读", "輝度読み戻し"),
             ps.histogramMode[0] ? ps.histogramMode : i18n::Tr3("legacy 64x64 sample", "旧版 64x64 采样", "旧 64x64 サンプル"),
             ps.gpuReadbackAsync ? " (async)" : "");
    TextDisabled(buf);
    {
        const char* fgMod = ps.frameGenMode == 1 ? i18n::Tr3("before FG", "帧生成前", "FG 前")
                           : ps.frameGenMode == 2 ? i18n::Tr3("after FG", "帧生成后", "FG 後")
                                                  : i18n::Tr3("Auto", "自动", "自動");
        snprintf(buf, sizeof(buf), "%s: %s (%s)", i18n::Tr3("Frame generation", "帧生成", "フレーム生成"),
                 ps.frameGenActive ? i18n::Tr3("active", "运行中", "動作中")
                                   : i18n::Tr3("inactive", "未运行", "停止中"), fgMod);
        TextDisabled(buf);
    }
    if (ps.budgetActive) {
        snprintf(buf, sizeof(buf), "%s: %d/5 (%.1f ms target)", i18n::Tr3("GPU budget step", "GPU 预算降级档位", "GPU 予算ステップ"),
                 ps.budgetStep, static_cast<double>(filter::GpuBudgetMs(ps.budgetMode)));
        TextDisabled(buf);
    }
}

const char* LocalizedWorkModeName(const char* mode)
{
    if (!mode || !mode[0])
        return "";
    if (std::strcmp(mode, "Auto") == 0)
        return i18n::Tr3("Auto", "自动", "自動");
    if (std::strcmp(mode, "Universal HDR") == 0)
        return i18n::Tr3("Universal HDR", "通用 HDR", "汎用 HDR");
    if (std::strcmp(mode, "Game HDR") == 0)
        return i18n::Tr3("RenoDX HDR", "RenoDX HDR", "RenoDX HDR");
    if (std::strcmp(mode, "Native HDR") == 0)
        return i18n::Tr3("Native HDR/SDR", "原生 HDR/SDR", "ネイティブ HDR/SDR");
    return mode;
}

const char* LocalizedProfileTitle(const std::string& id, const std::string& title)
{
    if (id == "ue_nte")
        return i18n::Tr3("Neverness to Everness / UE Extended","异环 / UE 扩展版","異環 / UE Extended");
    if (id == "ue_waves")
        return i18n::Tr3("Wuthering Waves / RenoDX UE Extended", "鸣潮 / RenoDX UE 扩展版", "鳴潮 / RenoDX UE Extended");
    if (id == "silverpalace")
        return i18n::Tr3("Silver Palace / RenoDX UE Extended (experimental)",
                         "白银之城 / RenoDX UE Extended（实验版）",
                         "シルバーパレス / RenoDX UE Extended（実験版）");
    if (id == "wutheringwaves")
        return i18n::Tr3("Wuthering Waves / DX12 experimental", "鸣潮 / DX12 实验版", "鳴潮 / DX12 実験版");
    return title.c_str();
}

const char* LocalizedSettingLabel(const std::string& key, const std::string& fallback)
{
    if (key == "toneMapPeakNits")
        return i18n::Tr3("Peak Brightness (nits)", "峰值亮度（尼特）", "ピーク輝度 (nit)");
    if (key == "toneMapGameNits")
        return i18n::Tr3("Game Brightness (nits)", "游戏亮度（尼特）", "ゲーム輝度 (nit)");
    if (key == "ueAutoPeak")
        return i18n::Tr3("Auto peak (0/1)", "自动峰值（0 关 / 1 开）", "自動ピーク (0/1)");
    if (key == "toneMapGammaCorrection")
        return i18n::Tr3("Gamma (0 off / 1 2.2 / 2 BT.1886)", "伽马（0 关闭 / 1 2.2 / 2 BT.1886）", "ガンマ (0 オフ / 1 2.2 / 2 BT.1886)");
    if (key == "toneMapHueProcessor")
        return i18n::Tr3("Hue (0 OKLab / 1 ICtCp / 2 UCS)", "色相算法（0 OKLab / 1 ICtCp / 2 UCS）", "色相 (0 OKLab / 1 ICtCp / 2 UCS)");
    if (key == "colorGradeColorSpace")
        return i18n::Tr3("Color space (0 US / 1 JP / 2 US CRT / 3 JP CRT)", "色彩空间（0 美标 / 1 日标 / 2 美标 CRT / 3 日标 CRT）", "色空間 (0 US / 1 JP / 2 US CRT / 3 JP CRT)");
    if (key == "colorGradeSaturationCorrection")
        return i18n::Tr3("Saturation correction", "饱和度校正", "彩度補正");
    if (key == "colorGradeBlowoutRestoration")
        return i18n::Tr3("Highlight color recovery", "高光色彩恢复", "ハイライト色復元");
    if (key == "colorGradeHueShift")
        return i18n::Tr3("Hue shift", "色相偏移", "色相シフト");
    if (key == "colorGradeHighlightSaturation")
        return i18n::Tr3("Highlight saturation", "高光饱和度", "ハイライト彩度");
    if (key == "colorGradeBlowout")
        return i18n::Tr3("Highlight desaturation", "高光去色", "ハイライト脱色");
    if (key == "colorGradeFlare")
        return i18n::Tr3("Flare", "黑位眩光", "フレア");
    if (key == "renoDrtWhiteClip")
        return i18n::Tr3("White clip (0 = auto)", "白点裁剪（0 自动）", "白点（0 自動）");
    if (key == "colorGradeStrength")
        return i18n::Tr3("Grading strength", "调色强度", "調整の強さ");
    if (key == "hudGain")
        return i18n::Tr3("HUD gain (estimated)", "界面亮度（估算）", "HUD 輝度（推定）");
    if (key == "subtitleOffset")
        return i18n::Tr3("Subtitle mask offset", "字幕识别区域偏移", "字幕マスクの位置");
    if (key == "subtitleGain")
        return i18n::Tr3("Subtitle gain (estimated)", "字幕亮度（估算）", "字幕輝度（推定）");
    if (key == "toneMapUINits")
        return i18n::Tr3("UI Brightness (nits)", "UI 亮度（尼特）", "UI 輝度 (nit)");
    if (key == "toneMapHueCorrection")
        return i18n::Tr3("Highlight Preservation (%)", "高光保留（%）", "ハイライト保持 (%)");
    if (key == "colorGradeExposure")
        return i18n::Tr3("Exposure (x, 1 = neutral)", "曝光（倍率，1 = 中性）", "露出（倍率、1 = ニュートラル）");
    if (key == "colorGradeContrast")
        return i18n::Tr3("Contrast (0-2, 1 = neutral)", "对比度（0-2，1 = 中性）", "コントラスト（0-2、1 = ニュートラル）");
    if (key == "colorGradeSaturation")
        return i18n::Tr3("Saturation (0-2, 1 = neutral)", "饱和度（0-2，1 = 中性）", "彩度（0-2、1 = ニュートラル）");
    if (key == "colorGradeHighlights")
        return i18n::Tr3("Highlights (0-2, 1 = neutral)", "高光（0-2，1 = 中性）", "ハイライト（0-2、1 = ニュートラル）");
    if (key == "colorGradeShadows")
        return i18n::Tr3("Shadows (0-2, 1 = neutral)", "阴影（0-2，1 = 中性）", "シャドウ（0-2、1 = ニュートラル）");
    return hdrstats::translate(key,fallback);
}

const char* LocalizedProfileHelp(const std::string& key, const profile::SettingDef& def)
{
    if (key == "toneMapType")
        return i18n::Tr3("Tone mapper used by the profile. RenoDRT is the RenoDX default; Reset restores the profile default.",
                         "适配包使用的色调映射器。RenoDRT 为 RenoDX 默认值；重置恢复适配包默认。",
                         "プロファイルが使うトーンマッパー。RenoDRT が RenoDX の既定値です。");
    if (key == "toneMapPeakNits")
        return i18n::Tr3("Tone-map peak brightness in nits (48-4000). 1000 is the default HDR target.",
                         "色调映射峰值亮度（尼特，48-4000）。1000 为默认 HDR 目标。",
                         "トーンマップのピーク輝度 (nit、48-4000)。1000 が既定の HDR ターゲットです。");
    if (key == "toneMapGameNits")
        return i18n::Tr3("Game / paper-white brightness in nits. 203 is neutral; raise or lower to taste.",
                         "游戏纸白亮度（尼特）。203 为中性；可按喜好调整。",
                         "ゲーム（ペーパーホワイト）輝度 (nit)。203 がニュートラルです。");
    if (key == "subtitleOffset")
        return i18n::Tr3("Move the brightness mask, not the text. Negative values move it up.",
                         "调整亮度识别区域，不移动字幕。负值上移，正值下移。0.1 表示屏幕高度的 10%。",
                         "輝度マスクのみ調整します。負の値で上に移動します。");
    if (key == "hudGain" || key == "subtitleGain")
        return i18n::Tr3("Thin detail mask, lower center reserved for subtitles. 1 = off.",
                         "通过细节遮罩识别，下方中央视为字幕。可能影响场景细节，1 为原亮度。",
                         "細線を推定。下部中央は字幕。1 で無効。");
    if (key == "toneMapUINits")
        return i18n::Tr3("UI / HUD brightness in nits.", "UI / HUD 亮度（尼特）。", "UI / HUD 輝度 (nit)。");
    if (key == "toneMapHueCorrection")
        return i18n::Tr3("Highlight preservation / hue correction strength (0-100%). 100% keeps highlight hue.",
                         "高光保留 / 色相校正强度（0-100%）。100% 保留高光色相。",
                         "ハイライト保持 / 色相補正の強さ (0-100%)。100% で色相を保ちます。");
    if (key == "colorGradeExposure")
        return i18n::Tr3("Exposure multiplier (0.25-4). 1 = neutral; applied as log2 stops.",
                         "曝光倍率（0.25-4）。1 = 中性；按 log2 档位应用。",
                         "露出倍率 (0.25-4)。1 = ニュートラル（log2 段として適用）。");
    if (key == "colorGradeContrast")
        return i18n::Tr3("Contrast panel is 0-2 (1 = neutral). The applied value is smoothed to 0-1.5: above 1 moves at half speed for a gentler response.",
                         "对比度面板为 0-2（1 = 中性）。实际应用值平滑到 0-1.5：大于 1 的部分以半速变化，手感更柔和。",
                         "コントラストのパネルは 0-2（1 = ニュートラル）。実効値は 0-1.5 に滑らかに変換され、1 を超えると半分の速度で変化します。");
    if (key == "colorGradeSaturation")
        return i18n::Tr3("Saturation multiplier (0-2). 1 = neutral; 0 = grayscale, 2 = double.",
                         "饱和度倍率（0-2）。1 = 中性；0 = 灰度，2 = 两倍。",
                         "彩度倍率 (0-2)。1 = ニュートラル、0 = グレースケール、2 = 2 倍。");
    if (key == "colorGradeHighlights")
        return i18n::Tr3("Highlights multiplier (0-2). 1 = neutral; lower darkens, higher brightens highlights.",
                         "高光倍率（0-2）。1 = 中性；更小压暗高光，更大提亮高光。",
                         "ハイライト倍率 (0-2)。1 = ニュートラル。");
    if (key == "colorGradeShadows")
        return i18n::Tr3("Shadows multiplier (0-2). 1 = neutral; lower darkens, higher lifts shadows.",
                         "阴影倍率（0-2）。1 = 中性；更小压暗阴影，更大提亮阴影。",
                         "シャドウ倍率 (0-2)。1 = ニュートラル。");
    if(hdrstats::chinese()){
        thread_local char tip[384];
        snprintf(tip,sizeof(tip),"%s（范围 %g 至 %g，重置为 %g）%s",LocalizedSettingLabel(def.key,def.label),
                 double(def.minValue),double(def.maxValue),double(def.defaultValue),def.tooltip.c_str());
        return tip;
    }
    if (!def.tooltip.empty())
        return def.tooltip.c_str();
    return i18n::Tr3("Profile setting. Reset restores the default baked into the profile.",
                     "适配包参数。重置可恢复适配包内置默认值。",
                     "プロファイル設定。リセットで既定値に戻ります。");
}

const char* LocalizedCaptureStatus(const char* status)
{
    if (!status || !status[0])
        return "";
    if (std::strcmp(status, "No DX12 PSO captured after hook install") == 0)
        return i18n::Tr3("No DX12 PSO captured after hook install", "安装 Hook 后尚未捕获 DX12 PSO", "フック後に DX12 PSO を未検出");
    if (std::strcmp(status, "Waiting for next UE LUT draw") == 0)
        return i18n::Tr3("Waiting for next UE LUT draw", "等待下次 UE LUT 绘制", "次の UE LUT 描画を待機中");
    if (std::strcmp(status, "Replacement active (draws redirected)") == 0)
        return i18n::Tr3("Replacement active (draws redirected)", "替换已生效（已重定向绘制）", "置換が有効（描画をリダイレクト）");
    if (std::strcmp(status, "Replacement inactive (mode or conflict)") == 0)
        return i18n::Tr3("Replacement inactive (mode or conflict)", "替换未生效（模式或冲突）", "置換は無効（モードまたは競合）");
    if (std::strcmp(status, "PSO replaced; no redirected draw recorded") == 0)
        return i18n::Tr3("PSO replaced; no redirected draw recorded", "PSO 已替换，但尚未记录到重定向绘制", "PSO は置換済み、リダイレクト描画は未記録");
    if (std::strcmp(status, "Format incompatible") == 0)
        return i18n::Tr3("Format incompatible", "目标格式不兼容", "フォーマット非対応");
    if (std::strcmp(status, "Hash matched; PSO replacement failed") == 0)
        return i18n::Tr3("Hash matched; PSO replacement failed", "哈希命中，但替换 PSO 创建失败", "ハッシュ一致、置換 PSO の作成に失敗");
    if (std::strcmp(status, "No shader hash match") == 0)
        return i18n::Tr3("No shader hash match", "没有着色器哈希命中", "シェーダーハッシュ不一致");
    if (std::strcmp(status, "DX12 runtime not initialized (restart required)") == 0)
        return i18n::Tr3("DX12 runtime not initialized (restart required)", "DX12 运行时未初始化（需要重启游戏）", "DX12 ランタイム未初期化（再起動が必要）");
    if (std::strcmp(status, "DX12 runtime not initialized") == 0)
        return i18n::Tr3("DX12 runtime not initialized", "DX12 运行时未初始化", "DX12 ランタイム未初期化");
    return status;
}

const char* LocalizedModeReason(const char* reason)
{
    if (!reason || !reason[0])
        return "";
    if (std::strcmp(reason, "Universal HDR selected") == 0)
        return i18n::Tr3("Universal HDR selected", "已选择通用 HDR", "汎用 HDR を選択");
    if (std::strcmp(reason, "Native HDR selected: game output preserved, user filters only") == 0)
        return i18n::Tr3("Native HDR selected: game output preserved, user filters only",
                         "已选择原生 HDR/SDR：保留游戏自身输出，仅应用用户滤镜",
                         "ネイティブ HDR を選択: ゲーム出力を保持し、ユーザーフィルターのみ適用");
    if (std::strcmp(reason, "Game HDR requested but no compatible game profile is available; using Universal HDR") == 0)
        return i18n::Tr3("Game HDR requested but no compatible game profile is available; using Universal HDR",
                         "请求了 RenoDX HDR，但没有兼容的游戏适配包；改用通用 HDR",
                         "ゲーム HDR が要求されましたが対応プロファイルがありません。汎用 HDR を使用");
    if (std::strcmp(reason, "ReShade/RenoDX module detected: Game HDR disabled to avoid double hooks; using Universal HDR") == 0)
        return i18n::Tr3("ReShade/RenoDX module detected: Game HDR disabled to avoid double hooks; using Universal HDR",
                         "检测到 ReShade/RenoDX 模块：为避免双重 Hook 已禁用 RenoDX HDR；改用通用 HDR",
                         "ReShade/RenoDX を検出: 二重フックを避けるためゲーム HDR を無効化し汎用 HDR を使用");
    if (std::strncmp(reason, "External HDR tool detected (", 28) == 0)
        return i18n::Tr3("External HDR tool detected; Game HDR disabled; using Universal HDR",
                         "检测到外部 HDR 工具：已禁用 RenoDX HDR；改用通用 HDR",
                         "外部 HDR ツールを検出: ゲーム HDR を無効化し汎用 HDR を使用");
    if (std::strcmp(reason, "Game HDR active") == 0)
        return i18n::Tr3("Game HDR active", "RenoDX HDR 已生效", "ゲーム HDR が有効");
    if (std::strcmp(reason, "Waiting for matching DX11 draw") == 0)
        return i18n::Tr3("Waiting for matching DX11 draw", "等待匹配的 DX11 绘制", "一致する DX11 描画を待機中");
    if (std::strcmp(reason, "Waiting for matching DX12 draw") == 0)
        return i18n::Tr3("Waiting for matching DX12 draw", "等待匹配的 DX12 绘制", "一致する DX12 描画を待機中");
    if (std::strcmp(reason, "Game HDR active (settings-only: shaders not verified/converted for this backend yet)") == 0)
        return i18n::Tr3("Game HDR active (settings-only: shaders not verified/converted for this backend yet)",
                         "RenoDX HDR 已启用（仅设置回退：此前端着色器尚未验证/转换）",
                         "ゲーム HDR 有効（設定のみ: このバックエンド向けシェーダーは未検証/未変換）");
    if (std::strcmp(reason, "Auto: detected game profile -> Game HDR") == 0)
        return i18n::Tr3("Auto: detected game profile -> Game HDR", "自动：检测到游戏适配包 → RenoDX HDR",
                         "自動: プロファイルを検出 → ゲーム HDR");
    if (std::strcmp(reason, "Auto: detected game profile -> Game HDR (settings-only fallback; shaders pending conversion/verification)") == 0)
        return i18n::Tr3("Auto: detected game profile -> Game HDR (settings-only fallback; shaders pending conversion/verification)",
                         "自动：检测到游戏适配包 → RenoDX HDR（仅设置回退；着色器待转换/验证）",
                         "自動: プロファイルを検出 → ゲーム HDR（設定のみのフォールバック、シェーダーは変換/検証待ち）");
    if (std::strcmp(reason, "Auto: ReShade/RenoDX module detected; using Universal HDR") == 0)
        return i18n::Tr3("Auto: ReShade/RenoDX module detected; using Universal HDR",
                         "自动：检测到 ReShade/RenoDX 模块；改用通用 HDR", "自動: ReShade/RenoDX を検出。汎用 HDR を使用");
    if (std::strcmp(reason, "Auto: no game profile; using Universal HDR") == 0)
        return i18n::Tr3("Auto: no game profile; using Universal HDR", "自动：没有游戏适配包；改用通用 HDR",
                         "自動: プロファイルなし。汎用 HDR を使用");
    if (std::strcmp(reason, "Auto: profile has no Game HDR capability; using Universal HDR") == 0)
        return i18n::Tr3("Auto: profile has no Game HDR capability; using Universal HDR",
                         "自动：适配包不支持 RenoDX HDR；改用通用 HDR", "自動: プロファイルはゲーム HDR 非対応。汎用 HDR を使用");
    if (std::strcmp(reason, "Auto: profile unavailable; using Universal HDR") == 0)
        return i18n::Tr3("Auto: profile unavailable; using Universal HDR", "自动：适配包不可用；改用通用 HDR",
                         "自動: プロファイル利用不可。汎用 HDR を使用");
    return reason;
}

void DrawProfileSliderRow(const cfx::profile::SettingDef& def)
{
    using namespace cfx;
    const auto& values = gamehdr::ProfileValues();
    auto it = values.find(def.key);
    float v = static_cast<float>(it != values.end() ? it->second : def.defaultValue);
    const char* fmt = def.step >= 1.0 ? "%.0f" : "%.2f";
    char label[200];
    snprintf(label, sizeof(label), "%s##%s", LocalizedSettingLabel(def.key, def.label), def.key.c_str());
    if (g_api && g_api->SliderFloat && g_api->SliderFloat(label, &v, static_cast<float>(def.minValue),
                                                           static_cast<float>(def.maxValue), fmt)) {
        gamehdr::SetProfileValue(def.key, static_cast<double>(v), false);
    }
    if (g_api && g_api->ItemDeactivatedAfterEdit && g_api->ItemDeactivatedAfterEdit())
        gamehdr::SaveActiveProfileValues();
    if (g_api && g_api->SameLine)
        g_api->SameLine();
    if (g_api && g_api->Button) {
        char rlabel[128];
        snprintf(rlabel, sizeof(rlabel), "%s##%s", ResetLabel(), def.key.c_str());
        if (g_api->Button(rlabel)) {
            gamehdr::SetProfileValue(def.key, def.defaultValue, true);
            gamehdr::SaveActiveProfileValues();
        }
    }
    if (g_api && g_api->SameLine)
        g_api->SameLine();
    HelpMarker(LocalizedProfileHelp(def.key, def));
}

void DrawGameHdrPanel()
{
    using namespace cfx;

    const gamehdr::HdrDiagnostics d = gamehdr::Diagnostics();
    const profile::Profile* prof = gamehdr::ActiveProfile();
    char buf[480];
    const char* kWorkModes[] = {
        i18n::Tr3("Auto (profile default; WuWa needs RenoDX HDR)", "自动（按适配包默认；鸣潮需选 RenoDX HDR）",
                  "自動（プロファイル既定。鳴潮は RenoDX HDR を選択）"),
        i18n::Tr3("Universal HDR", "通用 HDR", "汎用 HDR"),
        i18n::Tr3("RenoDX HDR", "RenoDX HDR", "RenoDX HDR"),
        i18n::Tr3("Native HDR/SDR (preserve game output)", "原生 HDR/SDR（保留游戏自身输出）", "ネイティブ HDR/SDR（ゲーム出力を保持）"),
    };
    int wm = g_settings.hdrWorkMode;
    if (wm < 0 || wm > 3)
        wm = 0;
    if (g_api && g_api->Combo &&
        g_api->Combo(i18n::Tr3("Processing##HdrWorkMode", "处理方式##HdrWorkMode", "HDR モード##HdrWorkMode"), &wm,
                     kWorkModes, 4, nullptr)) {
        g_settings.hdrWorkMode = wm;
        settings::SetInt("HdrWorkMode", wm);
        gamehdr::ResolveWorkMode(wm);
    }
    TextDisabled(hdrstats::metrics());
    const auto pilot=gamehdr::TrialStatus();
    if(!pilot.id.empty()){
        char summary[256];
        snprintf(summary,sizeof(summary),"%s | %s | %s%s",pilot.id.c_str(),pilot.api.c_str(),
            pilot.level==3?"L3":pilot.level==4?"L4":i18n::Tr3("Bundled","内置","同梱"),
            pilot.pilot?i18n::Tr3(" · Experimental"," · 实验适配"," · 試験版"):"");
        TextDisabled(summary);
    }
    if(pilot.pilot){
        if(pilot.id=="seaofthieves")
            TextDisabled(i18n::Tr3("UI pass only. Scene HDR not included.","仅测试 UI 双目标，未包含场景 HDR。","UI のみ。シーン HDR は対象外です。"));
        if(pilot.id=="dmc5")
            TextDisabled(i18n::Tr3("DX11 PQ output only. Requires HDR10.","仅测试 DX11 PQ 输出，需要 HDR10。","DX11 PQ 出力のみ。HDR10 が必要です。"));
        if(pilot.recovered || pilot.failed)
            TextDisabled(i18n::Tr3("Interrupted or failed trial. Original path restored.","上次运行中断或替换失败，已停用实验适配。","中断または失敗のため試験版を停止しました。"));
        if(pilot.writeError)
            TextDisabled(i18n::Tr3("Check write permissions or another game instance.","请检查写入权限或其他游戏实例。","書き込み権限を確認してください。"));
        if(pilot.enabled && !pilot.running)
            TextDisabled(i18n::Tr3("Select RenoDX HDR and restart. Check conflicts.","请选择 RenoDX HDR 并重启游戏，检查冲突。","RenoDX HDR を選び再起動してください。"));
        if(g_api && g_api->Button && g_api->Button(pilot.enabled?i18n::Tr3("Disable experiment","停用实验适配","試験版を停止"):
                   i18n::Tr3("Enable unverified trial (restart)","开启未实机验证的适配（需重启）","未検証の試験版を有効化（再起動）")))
            gamehdr::SetTrialEnabled(!pilot.enabled);
    }
    static int exportResult=0;
    if(g_api && g_api->Button && g_api->Button(i18n::Tr3("Export HDR diagnostics","导出 HDR 诊断","HDR 診断を保存")))
        exportResult=gamehdr::ExportDiagnostics()?1:-1;
    if(exportResult>0) TextDisabled(i18n::Tr3("Game folder / CameraFilters-HDR.txt","游戏程序目录 / CameraFilters-HDR.txt","ゲームフォルダー / CameraFilters-HDR.txt"));
    if(exportResult<0) TextDisabled(i18n::Tr3("Export failed","导出失败，请检查目录权限","保存できません"));
    const char* pathLabel = nullptr;
    if (!g_settings.enabled)
        pathLabel = i18n::Tr3("Disabled","已关闭","無効");
    else if (d.replayActive)
        pathLabel = i18n::Tr3("Game HDR / FP16 replay","完整游戏级 HDR · FP16 动态 LUT","ゲーム HDR / FP16 LUT");
    else if (prof && prof->UsesUeLut() && d.settingsOnlyFallback)
        pathLabel = i18n::Tr3("UE display / waiting for LUT", "显示级 HDR · 等待 LUT 绘制", "UE 表示 / LUT 待機中");
    else if (d.settingsOnlyDesign)
        pathLabel = i18n::Tr3("RenoDX HDR (settings-only)", "RenoDX HDR（仅设置回退）", "RenoDX HDR（設定のみ）");
    else if (d.settingsOnlyFallback)
        pathLabel = i18n::Tr3("Fallback / no draw", "回退中，暂无替换绘制", "フォールバック");
    else if (d.gameHdrActive)
        pathLabel = i18n::Tr3("Game HDR / shader", "游戏级 HDR · 已命中着色器", "ゲーム HDR / シェーダー");
    else
        pathLabel = LocalizedWorkModeName(d.activeMode[0] ? d.activeMode : "Universal HDR");
    snprintf(buf, sizeof(buf), "%s: %s", i18n::Tr3("Active path", "当前路径", "現在のパス"), pathLabel);
    TextDisabled(buf);

    if (prof) {
        const char* state = d.settingsOnlyDesign
            ? i18n::Tr3("Settings-only HDR", "仅设置回退的 HDR", "設定のみの HDR")
            : d.gameHdrActive && !d.settingsOnlyFallback
            ? i18n::Tr3("Shader draw detected","已检测到替换绘制","描画を検出")
            : i18n::Tr3("No replacement draw","尚无替换绘制","置換描画なし");
        char counts[96];
        snprintf(counts, sizeof(counts), i18n::Tr3("PSO %d / Draw %d", "PSO %d / 累计绘制 %d", "PSO %d / 描画 %d"),
                 d.psoReplaced, d.drawsRedirected);
        char row[480];
        snprintf(row, sizeof(row), "%s | %s | %s", LocalizedProfileTitle(prof->id, prof->title), state, counts);
        TextDisabled(row);
        if (d.captureStatus[0]) {
            snprintf(row, sizeof(row), "DX12: %s%s%s", LocalizedCaptureStatus(d.captureStatus),
                     d.detectedFormat[0] ? " | " : "",
                     d.detectedFormat[0] ? d.detectedFormat : "");
            TextDisabled(row);
        }
        if (prof->id == "wutheringwaves")
            TextDisabled(i18n::Tr3("Experimental: choose RenoDX HDR, enable Windows HDR and restart DX12.",
                  "实验版：开启 Windows HDR，选择 RenoDX HDR 后重启 DX12 游戏。","実験版：Windows HDR と RenoDX HDR を有効にし DX12 で再起動。"));
        if (prof->id == "wutheringwaves" && wm == 2) {
            const char* info = i18n::Tr3("HDR10 PQ | 203 / 1000 nits | Fixed profile",
                                          "HDR10 PQ · 固定纸白 203 / 峰值 1000 尼特",
                                          "HDR10 PQ | 固定 203 / 1000 nit");
            TextDisabled(info);
        }
    } else if (wm == 2) {
        TextDisabled(i18n::Tr3("No matching profile. Using Universal HDR.","未匹配游戏包，当前使用通用 HDR。","プロファイルなし。汎用 HDR を使用。"));
    }
    const bool renodxMode = std::strcmp(d.activeMode, "Game HDR") == 0;
    if (prof && !prof->settings.empty() && renodxMode) {
        if (const profile::SettingDef* tm = profile::FindSetting(*prof, "toneMapType")) {
            const auto& values = gamehdr::ProfileValues();
            int cur = static_cast<int>(values.count(tm->key) ? values.at(tm->key) : tm->defaultValue);
            const int n = tm->labels.empty() ? static_cast<int>(tm->maxValue - tm->minValue + 1)
                                             : static_cast<int>(tm->labels.size());
            static std::vector<const char*> items;
            items.clear();
            for (int i = 0; i < n; ++i) {
                if (!tm->labels.empty() && static_cast<size_t>(i) < tm->labels.size())
                    items.push_back(tm->labels[static_cast<size_t>(i)].c_str());
                else {
                    static char tbuf[8][16];
                    snprintf(tbuf[i & 7], 16, "%d", i);
                    items.push_back(tbuf[i & 7]);
                }
            }
            if (cur < 0)
                cur = 0;
            if (cur >= n)
                cur = n - 1;
            if (g_api && g_api->Combo &&
                g_api->Combo(i18n::Tr3("Tone Mapper##ProfileToneMap", "色调映射器##ProfileToneMap",
                                       "トーンマッパー##ProfileToneMap"), &cur, items.data(), n, nullptr)) {
                gamehdr::SetProfileValue(tm->key, static_cast<double>(cur), true);
            }
            if (g_api && g_api->SameLine)
                g_api->SameLine();
            if (g_api && g_api->Button) {
                char rlabel[128];
                snprintf(rlabel, sizeof(rlabel), "%s##%s", ResetLabel(), tm->key.c_str());
                if (g_api->Button(rlabel)) {
                    gamehdr::SetProfileValue(tm->key, tm->defaultValue, true);
                    gamehdr::SaveActiveProfileValues();
                }
            }
            if (g_api && g_api->SameLine)
                g_api->SameLine();
            HelpMarker(LocalizedProfileHelp(tm->key, *tm));
        }
        if (prof->UsesUeLut() && profile::FindSetting(*prof,"ueAutoPeak")) {
            const auto& values = gamehdr::ProfileValues();
            const auto target = values.find("toneMapPeakNits"), mode = values.find("ueAutoPeak");
            const auto& panel = display_info::Get();
            if (target != values.end() && panel.hdrEnabled) {
                const float peak = uehdr::ResolvePeak(float(target->second),mode!=values.end() && mode->second>=0.5,panel.maxLuminance);
                char line[192];
                snprintf(line,sizeof(line),i18n::Tr3("Target %.0f nits | editing peak selects manual",
                    "生效目标 %.0f 尼特 · 调节峰值切换为手动","目標 %.0f nit · ピーク調整で手動に切替"),peak);
                TextDisabled(line);
            }
        }
        static const char* kCommon[] = {
            "ueAutoPeak", "toneMapPeakNits", "toneMapGameNits", "toneMapUINits",
            "colorGradeExposure", "colorGradeContrast", "colorGradeSaturation"
        };
        for (const char* key : kCommon) {
            if (const profile::SettingDef* def = profile::FindSetting(*prof, key))
                DrawProfileSliderRow(*def);
        }
        if (g_api && g_api->Button &&
            g_api->Button(i18n::Tr3("Reset profile values", "重置适配包参数", "プロファイル設定をリセット"))) {
            gamehdr::ResetProfileValues();
            gamehdr::SaveActiveProfileValues();
        }
        if (g_api && g_api->Checkbox) {
            static bool showAll = false;
            g_api->Checkbox(i18n::Tr3("Advanced HDR controls##ProfileAll", "高级 HDR 调节（界面、字幕与色彩）##ProfileAll",
                                      "プロファイル全設定を表示##ProfileAll"), &showAll);
            if (showAll) {
                for (const auto& def : prof->settings) {
                    bool common = false;
                    for (const char* key : kCommon)
                        if (def.key == key)
                            common = true;
                    if (strcmp(def.key.c_str(), "toneMapType") == 0)
                        common = true;
                    if (!common)
                        DrawProfileSliderRow(def);
                }
            }
        }
    }

    if (d.conflictReShade || d.conflictOtherTool || d.conflictPqMismatch) {
        snprintf(buf, sizeof(buf), "%s: %s%s%s", i18n::Tr3("HDR conflict", "HDR 冲突", "HDR 競合"), d.conflictDetail,
                 d.conflictReShade ? " [ReShade/RenoDX]" : "", d.conflictPqMismatch ? " [PQ input -> SDR output]" : "");
        TextColored(1.0f, 0.55f, 0.2f, 1.0f, buf);
    }
    static bool details = false;
    g_api->Checkbox(i18n::Tr3("Diagnostics##Hdr", "运行诊断##Hdr", "診断##Hdr"), &details);
    if (!details) return;
    TextDisabled(LocalizedModeReason(d.modeReason));
    snprintf(buf, sizeof(buf), i18n::Tr3("Rules: %d/%d | PSO: %d | Draws: %d | Fallbacks: %d | Resources: %d (%s)",
                                          "规则：%d/%d | PSO：%d | 绘制：%d | 回退：%d | 资源：%d（%s）",
                                          "ルール: %d/%d | PSO: %d | 描画: %d | フォールバック: %d | リソース: %d (%s)"),
             d.shaderRulesUsable, d.shaderRulesTotal, d.psoReplaced, d.drawsRedirected, d.fallbacks,
             d.resourcesUpgraded,
             d.resourceUpgradeActive ? i18n::Tr3("active", "已启用", "有効") : i18n::Tr3("idle", "未启用", "待機"));
    TextDisabled(buf);
    snprintf(buf, sizeof(buf), i18n::Tr3("Capture: PSO %d | PS %d | Hash matches %d | Format rejected %d | Stream %d | Library %d/%d",
                                          "捕获：PSO %d | PS %d | 哈希命中 %d | 格式拒绝 %d | Stream %d | Library %d/%d",
                                          "キャプチャ: PSO %d | PS %d | ハッシュ一致 %d | フォーマット拒否 %d | Stream %d | Library %d/%d"),
             d.psoCaptured, d.pixelShaders, d.hashMatches, d.formatRejected,
             d.streamPipelines, d.pipelineLibraries, d.libraryLoads);
    TextDisabled(buf);
    snprintf(buf, sizeof(buf), i18n::Tr3("Status: %s | Detected format: %s", "状态：%s | 检测格式：%s", "状態: %s | 検出フォーマット: %s"),
             LocalizedCaptureStatus(d.captureStatus), d.detectedFormat[0] ? d.detectedFormat : "-");
    TextDisabled(buf);
    snprintf(buf, sizeof(buf), i18n::Tr3("Profile update: %s | upstream %s", "适配包更新：%s | 上游 %s", "プロファイル更新: %s | 上流 %s"),
             d.profileUpdate, d.upstreamCommit[0] ? d.upstreamCommit : "-");
    TextDisabled(buf);
    if (d.lastReplaceError[0]) {
        char ebuf[400];
        snprintf(ebuf, sizeof(ebuf), i18n::Tr3("Last replacement error: %s", "最近替换错误：%s", "直近の置換エラー: %s"),
                 d.lastReplaceError);
        TextColored(1.0f, 0.45f, 0.35f, 1.0f, ebuf);
    }
    if (g_api && g_api->Button) {
        if (g_api->Button(i18n::Tr3("Reload profiles", "重新加载适配包", "プロファイル再読込"))) {
            gamehdr::ReloadProfiles();
            gamehdr::RefreshModuleConflicts();
        }
        if (g_api && g_api->SameLine)
            g_api->SameLine();
        if (g_api->Button(i18n::Tr3("Log diagnostics", "写诊断到日志", "診断をログへ"))) {
            cfx::logg::Write("%s", gamehdr::BuildDiagnosticsText().c_str());
        }
    }
}

void DrawSimpleTab()
{
    Section(i18n::Tr3("Quick start", "快速上手", "クイックスタート"));

    const char* quality[] = {
        i18n::Tr3("Off", "关闭", "オフ"),
        i18n::Tr3("Performance", "性能", "パフォーマンス"),
        i18n::Tr3("Balanced", "平衡", "バランス"),
        i18n::Tr3("Quality", "质量", "品質"),
    };
    int q = g_settings.imageQuality;
    if (q < 0 || q > 3)
        q = 0;
    if (g_api->Combo &&
        g_api->Combo(i18n::Tr3("Image quality boost##SimpleQuality", "画面质感提升##SimpleQuality",
                               "画質ブースト##SimpleQuality"),
                     &q, quality, 4, nullptr)) {
        g_settings.imageQuality = q;
        settings::SetInt("ImageQuality", q);
    }
    if (g_api->SameLine)
        g_api->SameLine();
    HelpMarker(i18n::Tr3(
        "Performance: CAS + deband. Balanced: adds light bloom/grain/vignette. Quality: adds wider glow and gamut expansion.",
        "性能：CAS + 去色带。平衡：增加轻量泛光/颗粒/暗角。质量：增加更宽光晕和色域扩展。",
        "パフォーマンス：CAS + デバンド。バランス：軽いブルーム/グレイン/ビネット。品質：広いグローと色域拡張。"));
    if (g_settings.imageQuality > 0)
        TextDisabled(i18n::Tr3(
            "The tier adds effects on top of the sliders below; slider values are your base settings.",
            "档位会在下方滑块的基础上叠加效果；滑块值是你的基础设置。",
            "ティアは下のスライダーに効果を追加します。スライダー値は基本設定です。"));

    const char* presetNames[kPresetCount];
    for (int i = 0; i < kPresetCount; ++i)
        presetNames[i] = i18n::Tr(kPresets[i].name);
    if (g_api->Combo &&
        g_api->Combo(i18n::Tr3("Look preset##SimpleLook", "风格预设##SimpleLook", "ルックプリセット##SimpleLook"),
                     &g_presetSelection, presetNames, kPresetCount, nullptr)) {
        if (g_presetSelection >= 0 && g_presetSelection < kPresetCount)
            ApplyPreset(kPresets[g_presetSelection]);
    }

    if (g_api->Button && g_api->Button(i18n::Tr3("Original##SimpleStyle", "原版##SimpleStyle", "オリジナル##SimpleStyle")))
        filter::ApplyStylePreset(filter::StylePreset::Original);
    if (g_api->SameLine)
        g_api->SameLine();
    if (g_api->Button && g_api->Button(i18n::Tr3("Enhanced##SimpleStyle", "增强##SimpleStyle", "強化##SimpleStyle")))
        filter::ApplyStylePreset(filter::StylePreset::Enhanced);
    if (g_api->SameLine)
        g_api->SameLine();
    if (g_api->Button && g_api->Button(i18n::Tr3("HDR style##SimpleStyle", "HDR 风格##SimpleStyle", "HDR スタイル##SimpleStyle")))
        filter::ApplyStylePreset(filter::StylePreset::HdrStyle);

    TextDisabled(i18n::Tr3(
        "Original bypasses the filter; Enhanced keeps the game's HDR mode; HDR style forces HDR10 PQ + AutoHDR.",
        "原版绕过滤镜；增强保持游戏原 HDR 模式；HDR 风格强制 HDR10 PQ + 自动 HDR。",
        "オリジナルはフィルターを迂回、強化はゲームの HDR モードを維持、HDR スタイルは HDR10 PQ + オート HDR を強制します。"));

    SliderRow(i18n::Tr(Key::Exposure), &g_settings.exposure, -3.0f, 3.0f, "%.2f", "Exposure", 0.0f,
              Help("Exposure in stops. 0 = neutral.", "曝光（EV）。0 = 中性。", "露出（EV）。0 = ニュートラル。"));
    SliderRow(i18n::Tr(Key::Contrast), &g_settings.contrast, 0.0f, 2.0f, "%.2f", "Contrast", 1.0f,
              Help("Contrast. 1 = neutral.", "对比度。1 = 中性。", "コントラスト。1 = ニュートラル。"));
    SliderRow(i18n::Tr(Key::Saturation), &g_settings.saturation, 0.0f, 2.0f, "%.2f", "Saturation", 1.0f,
              Help("Saturation. 1 = neutral.", "饱和度。1 = 中性。", "彩度。1 = ニュートラル。"));
    Section("HDR");
    DrawGameHdrPanel();
    const gamehdr::HdrDiagnostics shd = gamehdr::Diagnostics();
    const bool simpleUniversal = std::strcmp(shd.activeMode, "Universal HDR") == 0;
    const bool simpleNative = std::strcmp(shd.activeMode, "Native HDR") == 0;
    if (simpleNative)
        TextDisabled(i18n::Tr3(
                "Native HDR/SDR: keeps the game's own output. HDR is used only when the game itself supports and enables HDR; otherwise the game stays SDR (this mode never forces HDR). Color, LUT and effect filters still apply.",
                "原生 HDR/SDR：保留游戏自身输出。仅当游戏本身支持并开启 HDR 时才按 HDR 输出，否则保持 SDR（本模式不会强制开启 HDR）。色彩、LUT 和特效滤镜仍然生效。",
                "ネイティブ HDR/SDR: ゲーム自身の出力を保持します。ゲーム本体が HDR 対応かつ HDR 有効な場合のみ HDR となり、それ以外は SDR のままです（HDR を強制しません）。カラー/LUT/エフェクトは有効です。"));
    else if (gamehdr::UeRequested(g_settings.hdrWorkMode))
        TextDisabled(i18n::Tr3(
                "RenoDX HDR (UE Extended): Display controls remain available while waiting for a matching LUT draw. Check the current path above.",
                "RenoDX HDR（UE 扩展版）等待游戏绘制匹配的 LUT 时，显示级调节仍然有效。请以上方当前路径为准。",
                "RenoDX HDR（UE 拡張版）対応する LUT の描画を待つ間も表示調整は有効です。現在の経路は上記で確認できます。"));
    else if (gamehdr::WuwaRequested(g_settings.hdrWorkMode))
        TextDisabled(i18n::Tr3(
            "RenoDX HDR (WuWa experimental): tone mapping and 203/1000 nits are fixed by the replacement shader, so the generic HDR controls are hidden. Color, LUT and effect filters still apply.",
            "RenoDX HDR（鸣潮实验版）：色调映射与 203/1000 尼特由替换着色器固定，通用 HDR 控件已隐藏；色彩、LUT 和特效滤镜仍然生效。",
            "RenoDX HDR（鳴潮実験版）: トーンマップと 203/1000 nit は置換シェーダーで固定され、汎用 HDR 設定は非表示です。カラー/LUT/エフェクトは有効です。"));
    if (simpleUniversal) {
    const char* hdrModes[] = {
        i18n::Tr3("Auto (recommended)", "自动（推荐）", "自動（推奨）"),
        i18n::Tr3("HDR10 PQ", "HDR10 PQ", "HDR10 PQ"),
        i18n::Tr3("AutoHDR", "自动 HDR", "オート HDR"),
        i18n::Tr3("SDR", "SDR", "SDR"),
    };
    int hdrMode = g_settings.hdrMode;
    if (hdrMode < 0 || hdrMode > 3)
        hdrMode = 0;
    if (g_api->Combo &&
        g_api->Combo(i18n::Tr3("Output##SimpleHdr", "输出编码##SimpleHdr", "HDR モード##SimpleHdr"),
                     &hdrMode, hdrModes, 4, nullptr)) {
        g_settings.hdrMode = hdrMode;
        settings::SetInt("HdrMode", hdrMode);
        settings::SetBool("AutoHdr", hdrMode == 2);
    }
    if (g_api->SameLine)
        g_api->SameLine();
    HelpMarker(i18n::Tr3("Auto follows the game. HDR10 / AutoHDR convert an SDR game; SDR keeps SDR. On an HDR display, SDR output looks flatter than HDR10 / AutoHDR.",
                         "自动跟随游戏。HDR10 / 自动 HDR 转换 SDR 游戏；SDR 保持 SDR。",
                         "自動はゲームに追従。HDR10 / オート HDR は SDR を変換し、SDR は SDR を維持します。"));
    if (hdrMode == 1 || hdrMode == 2) {
        SliderRow(i18n::Tr3("Game brightness (paper white, nits)", "游戏亮度（纸白，尼特）",
                           "ゲームの明るさ（ペーパーホワイト、nit）"),
                  &g_settings.hdrPaperWhite, 100.0f, 500.0f, "%.0f", "HdrPaperWhite", 203.0f,
                  Help("HDR reference white. 203 nits is neutral.", "HDR 参考白。203 尼特为中性。",
                       "HDR 基準白。203 nit がニュートラル。"));
        SliderRow(i18n::Tr3("Peak brightness (0 = auto)", "峰值亮度（0 = 自动）", "ピークの明るさ（0 = 自動）"),
                  &g_settings.hdrPeakNits, 0.0f, 4000.0f, "%.0f", "HdrPeakNits", 0.0f,
                  Help("Tone-map peak. 0 uses the display peak.", "色调映射峰值。0 使用显示器峰值。",
                       "トーンマップのピーク。0 は表示ピークを使用。"));
    }
    }

    Section(i18n::Tr3("Detail","画面细节","ディテール"));
    SliderRow(i18n::Tr(Key::SharpenAmount), &g_settings.sharpenAmount, 0.0f, 5.0f, "%.2f", "SharpenAmount", 0.0f,
              Help("Sharpening strength. 0 = off.", "锐化强度。0 = 关闭。", "シャープ強度。0 = オフ。"));
    CheckboxRow(i18n::Tr(Key::BloomEnable), &g_settings.bloomEnabled, "BloomEnable", false,
                i18n::Tr3("Adds a soft glow around bright highlights.", "在亮部周围增加柔和光晕。",
                          "明るいハイライトの周囲に柔らかなグローを追加します。"));
    if (g_settings.bloomEnabled)
        SliderRow(i18n::Tr(Key::BloomIntensity), &g_settings.bloomIntensity, 0.0f, 1.5f, "%.2f", "BloomIntensity", 0.5f,
                  Help("Bloom brightness.", "泛光亮度。", "ブルームの明るさ。"));

    CheckboxRow(i18n::Tr3("CAS sharpening", "CAS 锐化", "CAS シャープ"),
                &g_settings.casEnabled, "CasEnable", true,
                Help("Contrast-adaptive sharpening; off uses the classic unsharp mask.",
                     "对比度自适应锐化；关闭则使用经典 USM。",
                     "コントラスト適応シャープ。オフで従来の USM。"));
    if (g_api->Button && g_api->Button(i18n::Tr3("Reset all settings##SimpleReset", "全部重置##SimpleReset",
                                                 "すべてリセット##SimpleReset")))
        filter::ResetToDefaults();
    TextDisabled(i18n::Tr3(
        "Turn on Advanced settings for LUT, HDR tuning, HUD, debug and shader tools.",
        "打开 Advanced settings 可调 LUT、HDR 细调、HUD、调试和着色器工具。",
        "Advanced settings で LUT、HDR 調整、HUD、デバッグ、シェーダーツールを表示します。"));
}

void DrawTab(void*)
{
    if (!g_api || !g_active)
        return;

    g_visibleUntil = GetTickCount64() + 250;
    EnsureStartupLogged();

    // Snapshot the font state BEFORE TickFontGuard can write the INI. If it
    // writes the font now, OptiScaler only loads it on the next launch, so this
    // session must stay English to avoid missing-glyph boxes.
    static bool fontReadyComputed = false;
    if (!fontReadyComputed) {
        fontReadyComputed = true;
        g_optiFontReadyAtLaunch = OptiFontReady();
        logg::Write("opti_menu: CJK font ready at first draw=%d (language=%d)",
                    g_optiFontReadyAtLaunch ? 1 : 0, g_settings.language);
    }

    TickFontGuard();
    // OptiScaler's atlas and the standalone atlas are separate; this tab can
    // only use CJK glyphs when OptiScaler loaded the configured TTF.
    i18n::SetLanguage(static_cast<i18n::Lang>(g_settings.language));
    i18n::SetCjkAvailable(g_optiFontReadyAtLaunch);

    if(g_api->Button){
        const auto st=feedback::status.load();
        if(st==feedback::Busy){
            char label[96];
            auto now=GetTickCount64(),until=feedback::deadline.load();
            snprintf(label,sizeof label,i18n::Tr3("Save now (%u s left)","提前保存（剩余 %u 秒）","今すぐ保存（残り %u 秒）"),unsigned(until>now?(until-now+999)/1000:0));
            if(g_api->Button(label))feedback::stop=true;
            TextDisabled(i18n::Tr3("Close menu and reproduce the issue.","可关闭菜单，正常游玩并复现问题。","メニューを閉じて問題を再現してください。"));
        }else{
            if(g_api->Button(i18n::Tr3("Collect HDR feedback (60 s)","反馈 / 采集绘制信息（60 秒）","HDR 診断を記録（60 秒）")))feedback::start();
            TextDisabled(i18n::Tr3("Local only. No screenshots or automatic uploads.","仅保存到本地，不截图、不自动上传。","ローカル保存のみ。画像記録・送信なし。"));
            if(st==feedback::Ready){
                auto f=feedback::output();
                TextDisabled(std::filesystem::path(f).filename().u8string().c_str());
                if(g_api->Button(i18n::Tr3("Show feedback ZIP","定位脱敏反馈 ZIP","診断 ZIP を表示"))){
                    auto args=L"/select,\""+f+L"\"";
                    ShellExecuteW(nullptr,L"open",L"explorer.exe",args.c_str(),nullptr,SW_SHOWNORMAL);
                }
            }else if(st==feedback::Failed)TextDisabled(i18n::Tr3("Cannot write report","报告写入失败","保存失敗"));
        }
        if(native81::state==native81::Standard&&native81::available){
            static int requested=0;
            const auto why=native81::reason.load();
            if(why==native81::Missing)TextDisabled(i18n::Tr3("Missing native files. Reinstall the full ZIP.","原生文件缺失，请重新解压完整安装包。","ファイル不足。再インストールしてください。"));
            if(why==native81::Integrity)TextDisabled(i18n::Tr3("File check failed. Standard mode.","文件校验失败或存在额外模块，已恢复标准路径。","ファイル検証失敗。標準モード。"));
            if(why==native81::Link||why==native81::Config)TextDisabled(i18n::Tr3("Check NTFS, old links and folder permissions. Standard mode.","已恢复标准路径，请检查 NTFS、旧链接及目录写入权限。","標準モード。NTFS と書き込み権限を確認。"));
            if(why==native81::Interrupted)TextDisabled(i18n::Tr3("Native startup interrupted. Standard mode until retry.","上次原生加载中断，已恢复标准路径。手动重试前保持停用。","読み込み中断。再試行まで標準モード。"));
            if(requested==1&&g_api->Button(i18n::Tr3("Cancel trial","取消下次试用","試行を取り消す")))requested=native81::requestStandardOnRestart()?0:-1;
            TextDisabled(i18n::Tr3("Experimental • opt in on restart. Standard filters will be replaced.","实验性 · 重启后试用，将替代常规滤镜。","実験版。再起動後に通常のフィルターを置き換えます。"));
            if(why!=native81::Missing&&requested!=1&&g_api->Button(i18n::Tr3("Try native RenoDX on restart","下次启动试用原生 RenoDX","次回 RenoDX を試す")))requested=native81::enableNext()?1:-1;
            if(requested)TextDisabled(requested>0?i18n::Tr3("Restart game","请重启游戏","再起動してください"):i18n::Tr3("Could not save","保存失败","保存失敗"));
        }
    }
    if (native81::state!=native81::Standard) {
        TextDisabled(i18n::Tr3("RenoDX HDR (experimental)", "RenoDX HDR（实验版）", "RenoDX HDR（テスト）"));
        auto state=native81::state.load();
        static int restore=0;
        if(state!=native81::Starting&&g_api->Button&&g_api->Button(i18n::Tr3("Use standard filters on restart","下次启动恢复常规滤镜","次回は通常フィルターを使用")))
            restore=native81::requestStandardOnRestart()?1:-1;
        if(restore)TextDisabled(restore>0?i18n::Tr3("Restart to apply","请重启游戏生效","再起動してください"):i18n::Tr3("Could not save","无法保存","保存できません"));
        if(state==native81::Conflict || state==native81::Failed){
            TextDisabled(state==native81::Conflict?i18n::Tr3("Blocked: runtime conflict","已停用 · 运行时冲突，已停止接管","競合を検出"):
                i18n::Tr3("Runtime failed","运行时加载失败","起動失敗"));
            return;
        }
        struct Hold { HMODULE m=nullptr; ~Hold(){if(m)FreeLibrary(m);} } h;
        if(state!=native81::Native||!GetModuleHandleExW(0,native81::addon.c_str(),&h.m)){
            TextDisabled(i18n::Tr3("Initializing / waiting for module","正在初始化，等待模块","初期化中"));
            return;
        }
#ifdef CFX_DISPLAY52
        using DisplayState=display52::State;
        auto ds=display52::status();
        if(ds!=DisplayState::Missing&&g_api->Checkbox&&g_api->SliderFloat&&g_api->Button){
            TextDisabled(i18n::Tr3("Experimental display pass. Game shader match is reported separately.",
                "实验性显示滤镜。游戏着色器命中情况请查看下方诊断。","実験的な表示処理。ゲームシェーダーの一致は別途表示します。"));
            auto c=display52::values();
            bool edited=g_api->Checkbox(i18n::Tr3("display filters##cf52","显示滤镜##cf52","表示フィルター##cf52"),&c.enabled);
            TextDisabled(ds==DisplayState::Linear?"scRGB":ds==DisplayState::PQ?"HDR10 PQ":
                ds==DisplayState::Error?i18n::Tr3("Stopped after error","异常，已停止","エラーで停止"):
                ds==DisplayState::Unsupported?i18n::Tr3("Unsupported output","输出不支持","出力非対応"):
                ds==DisplayState::Off?i18n::Tr3("Bypassed","未处理（已关闭或参数中性）","バイパス"):
                i18n::Tr3("Waiting for HDR","等待 HDR 输出","HDR 待機中"));
            if(c.enabled){
                TextDisabled(i18n::Tr3("Includes game UI. Use a display-linear LUT.","包含游戏界面，请使用显示线性 LUT。","ゲーム UI を含む。表示リニア LUT 用。"));
                if(display52::hasUiRules()){
                    edited|=g_api->Checkbox(i18n::Tr3("Protect UI (experimental)##cf52ui","自动保护界面（实验）##cf52ui","UI 保護（実験）##cf52ui"),&c.autoUi);
                    if(c.autoUi)TextDisabled(display52::uiCaptured()?
                        i18n::Tr3("Pre-UI frame captured","已采集界面绘制前的画面","UI 描画前の画面を取得"):
                        i18n::Tr3("Waiting for UI shader and active filters","等待界面着色器及非中性滤镜","UI シェーダーとフィルターを待機中"));
                }
                edited|=g_api->SliderFloat(i18n::Tr3("Keep bottom unchanged##cf52bottom","底部原色保护区##cf52bottom","下部を保護##cf52bottom"),&c.bottom,0,40,"%.0f%%");
                if(c.bottom>0)TextDisabled(i18n::Tr3("Includes scenery behind subtitles.","该区域的场景和字幕均保留原色。","字幕の背景も保護します。"));
                edited|=g_api->SliderFloat(i18n::Tr3("Exposure##cf52ev","曝光##cf52ev","露出##cf52ev"),&c.ev,-3,3,"%.2f EV");
                edited|=g_api->SliderFloat(i18n::Tr3("Contrast##cf52ct","对比度##cf52ct","コントラスト##cf52ct"),&c.contrast,0,2,"%.2f");
                edited|=g_api->SliderFloat(i18n::Tr3("Saturation##cf52sat","饱和度##cf52sat","彩度##cf52sat"),&c.saturation,0,2,"%.2f");
                edited|=g_api->SliderFloat(i18n::Tr3("Sharpen##cf52edge","锐化##cf52edge","鮮鋭度##cf52edge"),&c.edge,0,1,"%.2f");
                edited|=g_api->SliderFloat(i18n::Tr3("Reference white##cf52white","调色参考白##cf52white","基準白##cf52white"),&c.white,80,1000,"%.0f nit");
                if(g_api->InputText)g_api->InputText("LUT (.cube)##cf52path",g_settings.lutPath,sizeof(g_settings.lutPath));
                if(g_api->Button(i18n::Tr3("Load LUT##cf52load","加载 LUT##cf52load","LUT 読込##cf52load"))){
                    ReloadLut();display52::refreshLut();
                }
                if(filter::HasLut())edited|=g_api->SliderFloat(i18n::Tr3("LUT strength##cf52lut","LUT 强度##cf52lut","LUT 強度##cf52lut"),&c.strength,0,1,"%.2f");
                if(g_api->Button(i18n::Tr3("Reset display filters##cf52reset","重置显示滤镜##cf52reset","表示リセット##cf52reset"))){
                    c={};c.enabled=true;edited=true;
                }
            }
            if(edited)display52::publish(c,true);
        }
#endif
        if(native81::probe){
            auto mask=native81::probe(0,0,0), space=native81::probe(3,0,0);
            const char* cs=space==3?"HDR10 PQ":space==2?"scRGB":space==1?"SDR":space==4?"HLG":"?";
            char summary[192];
            snprintf(summary,sizeof summary,"%s | %s | CRC %u | %s: %u / UI %u / LUT %u / Post %u",
                native81::candidateName().c_str(),(mask&32)?cs:"?",native81::rules,
                i18n::Tr3("Output (5s)","输出 (5秒)","出力 (5秒)"),(mask>>1)&1,(mask>>2)&1,(mask>>3)&1,(mask>>4)&1);
            TextDisabled(summary);
            TextDisabled(!(mask&32)?i18n::Tr3("Waiting for Present","等待呈现","表示待ち"):
                (mask&2)&&(space==2||space==3)?i18n::Tr3("HDR signal and output candidate observed","检测到 HDR 信号和候选输出绘制","HDR 信号と出力候補を検出"):
                mask&31?i18n::Tr3("Partial compatibility. Check HDR output.","部分兼容，需检查 HDR 输出","部分一致。HDR 出力を確認"):
                i18n::Tr3("No recent sample match. Capture a report.","近期抽样未命中，可采集反馈","直近の一致なし。診断を記録"));
        }
        auto control=reinterpret_cast<CFControls82>(GetProcAddress(h.m,"CFControls"));
        if(!control){TextDisabled(i18n::Tr3("No bridged controls","无可桥接参数","設定なし"));return;}
        static int32_t group=0;
        const char* groups[]={i18n::Tr3("Common","常用","基本"),"HDR",i18n::Tr3("Color","调色","色調"),
                              i18n::Tr3("Filters","滤镜","フィルター"),i18n::Tr3("Game","游戏专用","ゲーム固有"),i18n::Tr3("All","全部","すべて")};
        if(g_api->Combo)g_api->Combo(i18n::Tr3("Category","分类","分類"),&group,groups,6,nullptr);
        else group=5;
        static bool all=false;
        if(g_api->Checkbox)g_api->Checkbox(i18n::Tr3("Exact input","精确输入","数値入力"),&all);
        bool reset=g_api->Button && g_api->Button(i18n::Tr3("Reset displayed controls","重置当前显示项","表示項目リセット"));
        static char query[96]{};
        if(g_api->InputText)g_api->InputText(i18n::Tr3("Search controls","搜索参数","設定を検索"),query,sizeof(query));
        bool resetAll=g_api->Button&&g_api->Button(i18n::Tr3("Reset all adjustable controls","重置全部可调参数","全設定をリセット"));
        unsigned available=0, displayed=0;
        for(unsigned i=0;i<512;i++){
            CFControl82 r{};
            int result=control(i,&r,0);
            if(!result)break;
            if(result<0||!r.enabled)continue;
            if(resetAll&&r.reset){control(i,&r,2);control(i,&r,0);}
            ++available;
            struct Field{const char *key,*zh,*ja;};
            static constexpr Field names[]={
                {"ToneMapPeakNits","峰值亮度","ピーク輝度"},
                {"ToneMapGameNits","游戏亮度","ゲーム輝度"},
                {"ToneMapUINits","UI亮度","UI輝度"},
                {"ToneMapType","色调映射","トーンマッピング"},
                {"ColorGradeExposure","曝光","露出"},
                {"ColorGradeContrast","对比度","コントラスト"},
                {"ColorGradeSaturation","饱和度","彩度"},
                {"ColorGradeShadows","阴影","シャドウ"},
                {"ColorGradeHighlights","高光","ハイライト"},
                {"ColorGradeStrength","调色强度","色調補正強度"},
                {"SettingsMode","设置模式","設定モード"},
                {"CF86_color","降低饱和度","彩度低減"},
                {"CF86_lut","暖色LUT","暖色LUT"},
                {"CF86_sharp","锐化","シャープ"},
                {"CF86_bloom","局部辉光","局所ブルーム"},
                {"ColorGradeHighlightSaturation","高光饱和度","ハイライト彩度"},
                {"ColorGradeFlare","镜头光晕","フレア"},
                {"ColorGradeBlowout","高光褪色","ハイライト脱色"},
                {"ToneMapGammaCorrection","伽马校正","ガンマ補正"},
                {"FilmGrain","胶片颗粒","フィルム粒子"},
                {"Vignette","暗角","周辺減光"},
                {"Sharpness","锐度","鮮鋭度"},
            };
            const Field* match=nullptr;
            for(auto& f:names)if(!_stricmp(f.key,r.key)){match=&f;break;}
            const int category=!_strnicmp(r.key,"ToneMap",7)?1:!_strnicmp(r.key,"ColorGrade",10)?2:
                               !_strnicmp(r.key,"CF86_",5)?3:4;
            if(query[0]){
                if(!strstr(r.label,query)&&!strstr(r.key,query)&&
                    (!match||(!strstr(match->zh,query)&&!strstr(match->ja,query))))continue;
            }else if(group==0?!match:(group!=5&&category!=group))continue;
            ++displayed;
            char label[240];snprintf(label,sizeof label,"%s##native%u",match?i18n::Tr3(r.label,match->zh,match->ja):r.label,i);
            bool changed=false;
            if(r.kind==1&&g_api->Checkbox){
                bool b=r.value!=0;changed=g_api->Checkbox(label,&b);r.value=b?1.f:0.f;
            }else if(r.kind==2&&r.count&&g_api->Combo){
                const char* options[24]{};
                for(unsigned j=0;j<r.count&&j<24;j++)options[j]=r.options[j];
                if(!_stricmp(r.key,"SettingsMode")&&r.count==3&&!strcmp(r.options[1],"Intermediate")){
                    options[0]=i18n::Tr3(r.options[0],"简单",r.options[0]);
                    options[1]=i18n::Tr3(r.options[1],"中级",r.options[1]);
                    options[2]=i18n::Tr3(r.options[2],"高级",r.options[2]);
                }
                const int32_t count=int32_t(r.count>24?24:r.count);
                int32_t x=r.value>=0&&r.value<float(count)?int32_t(r.value):0;
                changed=g_api->Combo(label,&x,options,count,nullptr);r.value=float(x);
            }else if(g_api->SliderFloat)changed=g_api->SliderFloat(label,&r.value,r.lo,r.hi,r.kind==2?"%.0f":"%.2f");
            if(all&&r.kind==0&&g_api->InputText&&g_api->Button){
                static int editing=-1;
                static char value[48]{};
                if(g_api->SameLine)g_api->SameLine();
                char id[80];snprintf(id,sizeof id,"...##exact%u",i);
                if(g_api->Button(id)){editing=int(i);snprintf(value,sizeof value,"%.7g",double(r.value));}
                if(editing==int(i)){
                    g_api->InputText("##exactValue",value,sizeof value);
                    if(g_api->Button(i18n::Tr3("Apply value","应用数值","値を適用"))){
                        char* end=nullptr;float v=strtof(value,&end);
                        if(end!=value&&!*end&&v>=r.lo&&v<=r.hi){r.value=v;changed=true;editing=-1;}
                    }
                }
            }
            if(changed)control(i,&r,1);
            if(r.reset&&g_api->Button){
                if(g_api->SameLine)g_api->SameLine();
                char button[80];snprintf(button,sizeof button,"%s##reset%u",i18n::Tr3("Reset","重置","リセット"),i);
                if(g_api->Button(button)||reset)control(i,&r,2);
            }
        }
        if(!available)TextDisabled(i18n::Tr3("No adjustable settings in this mode","当前模式没有可调参数","調整可能な項目なし"));
        else if(!displayed&&query[0])TextDisabled(i18n::Tr3("No matching settings","未找到匹配参数","該当する項目なし"));
        else if(!displayed)TextDisabled(i18n::Tr3("No controls here. Select All.","此分类无可调参数，请选择全部","項目なし。すべてを選択してください"));
        return;
    }
    // Advance the preset crossfade before the sliders read g_settings.
    TickLookTransition();

    try {
        if (g_previewMode != 0) {
            DrawPreviewPage();
            return;
        }

        Section(i18n::Tr(Key::Title));

        CheckboxRow(i18n::Tr(Key::EnableFilters), &g_settings.enabled, "Enable", true,
                    i18n::Tr(Key::EnableTooltip));
        if (!g_settings.enabled && filter::GuardTripped()) {
            TextColored(1.0f, 0.65f, 0.10f, 1.0f,
                        i18n::Tr3("Filters were turned off because the previous session ended while they were "
                                  "active. Enable them again.",
                                  "上次会话在滤镜开启时结束，已自动关闭滤镜。请重新勾选“启用相机滤镜”。",
                                  "前回のセッションがフィルター有効のまま終了したため、自動でオフになりました。"
                                  "もう一度有効にしてください。"));
        } else if (g_settings.enabled) {
            filter::ClearGuardTripped();
        }
        RuntimeStatusLine();
        {
            const auto d=gamehdr::Diagnostics();
            const auto ps=perf::Get();
            char info[320];
            snprintf(info,sizeof info,"%s | %s | %s > %s | %s %d | F%d",d.profileId[0]?d.profileId:"CameraFilters",d.activeMode,
                d.inputSpace,d.outputSpace,i18n::Tr3("Passes","渲染遍数","パス"),ps.shaderPasses,g_settings.compareKey);
            TextDisabled(info);
            if(g_settings.enabled){
                std::string list;
                if(g_settings.exposure!=0||g_settings.contrast!=1||g_settings.saturation!=1)list+=" Color";
                if(g_settings.sharpenAmount>0)list+=" Sharp";
                if(g_settings.bloomEnabled)list+=" Bloom";
                if(g_settings.dofEnabled)list+=" DoF";
                if(g_settings.grainAmount>0)list+=" Grain";
                if(g_settings.vignetteStrength>0)list+=" Vignette";
                if(!list.empty())TextDisabled(list.c_str());
            }
        }

        bool advanced = g_settings.advancedMode;
        if (g_api->Checkbox &&
            g_api->Checkbox(i18n::Tr3("Advanced settings##SimpleToggle", "高级选项##SimpleToggle",
                                      "詳細設定##SimpleToggle"), &advanced)) {
            g_settings.advancedMode = advanced;
            settings::SetBool("AdvancedMode", advanced);
        }
        if (!g_settings.advancedMode) {
            DrawSimpleTab();
            return;
        }

        static int page = 0;
        const char* pages[] = {"HDR", i18n::Tr3("Color & LUT","调色与 LUT","カラーと LUT"),
            i18n::Tr3("Detail & lens","细节与镜头","ディテールとレンズ"),
            i18n::Tr3("Depth & HUD","景深与界面","深度と HUD"),
            i18n::Tr3("Performance & tools","性能与工具","性能とツール"), i18n::Tr3("Presets", "预设管理", "プリセット")};
        g_api->Combo(i18n::Tr3("Category##CFPage","功能分类##CFPage","カテゴリ##CFPage"), &page, pages, 6, nullptr);
        if (page == 5) {
            // Presets ----------------------------------------------------------
            Section(i18n::Tr(Key::PresetSection));
            const char* presets[kPresetCount];
            for (int i = 0; i < kPresetCount; ++i)
                presets[i] = i18n::Tr(kPresets[i].name);
            if (g_api->Combo && g_api->Combo("##preset", &g_presetSelection, presets, kPresetCount, nullptr)) {
                if (g_presetSelection >= 0 && g_presetSelection < kPresetCount)
                    ApplyPreset(kPresets[g_presetSelection]);
            }
            if (g_api->SameLine)
                g_api->SameLine();
            HelpMarker(i18n::Tr(Key::PresetTooltip));
            TextDisabled(i18n::Tr(Key::PresetTooltip));
            TextDisabled(i18n::Tr3("Hold comparison key (default F10)",
                                   "按住对比键查看原画（默认 F10）", "F10 を押している間はフィルター前後を比較"));
            if (g_api->Button && g_api->Button(i18n::Tr3("Save current as Custom", "保存为自定义预设",
                                                         "現在の設定をカスタムに保存"))) {
                filter::SaveCustomPreset();
                snprintf(g_status, sizeof(g_status), "%s",
                         i18n::Tr3("Saved to Custom", "已保存到自定义预设", "カスタムに保存しました"));
            }

            // RenoDX-style global styles --------------------------------------
            TextDisabled(i18n::Tr3("Style presets", "风格预设", "スタイルプリセット"));
            if (g_api->Button && g_api->Button(i18n::Tr3("Original##Style", "原版##Style", "オリジナル##Style")))
                filter::ApplyStylePreset(filter::StylePreset::Original);
            if (g_api->SameLine)
                g_api->SameLine();
            if (g_api->Button && g_api->Button(i18n::Tr3("Enhanced##Style", "增强##Style", "強化##Style")))
                filter::ApplyStylePreset(filter::StylePreset::Enhanced);
            if (g_api->SameLine)
                g_api->SameLine();
            if (g_api->Button && g_api->Button(i18n::Tr3("HDR style##Style", "HDR 风格##Style", "HDR スタイル##Style")))
                filter::ApplyStylePreset(filter::StylePreset::HdrStyle);

            if (g_api->SameLine)
                g_api->SameLine();
            if (g_api->Button && g_api->Button(i18n::Tr3("Anime##Style", "动漫##Style", "アニメ##Style")))
                filter::ApplyStylePreset(filter::StylePreset::Anime);
            if (g_api->SameLine)
                g_api->SameLine();
            if (g_api->Button && g_api->Button(i18n::Tr3("Performance##Style", "性能##Style", "パフォーマンス##Style")))
                filter::ApplyStylePreset(filter::StylePreset::Performance);
            TextDisabled(i18n::Tr3(
                "Original bypasses the filter. Enhanced keeps the game's HDR mode. HDR style forces HDR10 PQ + AutoHDR.",
                "原版绕过滤镜；增强保持游戏原 HDR 模式；HDR 风格强制 HDR10 PQ + 自动 HDR。",
                "オリジナルはフィルターを迂回します。強化はゲームの HDR モードを維持します。"
                "HDR スタイルは HDR10 PQ + オート HDR を強制します。"));

            // Global user presets (shared across games) -------------------------
            TextDisabled(i18n::Tr3("Global user presets", "全局用户预设", "グローバルユーザープリセット"));
            preset_store::LoadAll();
            const int userCount = preset_store::Count();
            if (userCount > 0) {
                static std::vector<const char*> userNames;
                userNames.clear();
                if (userNames.capacity() < static_cast<size_t>(userCount))
                    userNames.reserve(static_cast<size_t>(userCount));
                for (int i = 0; i < userCount; ++i) {
                    const auto* e = preset_store::Get(i);
                    userNames.push_back(e ? e->name.c_str() : "?");
                }
                if (g_userPresetSelection < 0 || g_userPresetSelection >= userCount)
                    g_userPresetSelection = 0;
                if (g_api->Combo && g_api->Combo("##userpreset", &g_userPresetSelection,
                                                 userNames.data(), userCount, nullptr)) {
                    const auto* e = preset_store::Get(g_userPresetSelection);
                    if (e)
                        snprintf(g_userPresetName, sizeof(g_userPresetName), "%s", e->name.c_str());
                }
                if (g_api->Button && g_api->Button(i18n::Tr3("Load##UserPreset", "加载##UserPreset",
                                                             "読む##UserPreset"))) {
                    const auto* e = preset_store::Get(g_userPresetSelection);
                    if (e) {
                        ApplyPreset(e->values);
                        if (g_settings.autoApplyPreset)
                            settings::SetGameString("Preset", e->name.c_str());
                        snprintf(g_status, sizeof(g_status), "%s%s",
                                 i18n::Tr3("Loaded: ", "已加载：", "読み込み："), e->name.c_str());
                    }
                }
                if (g_api->SameLine)
                    g_api->SameLine();
                if (g_api->Button && g_api->Button(i18n::Tr3("Delete##UserPreset", "删除##UserPreset",
                                                             "削除##UserPreset"))) {
                    if (preset_store::Delete(g_userPresetSelection)) {
                        g_userPresetSelection = 0;
                        snprintf(g_status, sizeof(g_status), "%s",
                                 i18n::Tr3("User preset deleted.", "用户预设已删除。", "ユーザープリセットを削除しました。"));
                    }
                }
            } else {
                TextDisabled(i18n::Tr3("No user presets yet.", "还没有用户预设。", "ユーザープリセットはまだありません。"));
            }
            if (g_api->InputText)
                g_api->InputText(i18n::Tr3("Preset name", "预设名称", "プリセット名"),
                                 g_userPresetName, sizeof(g_userPresetName));
            if (g_api->Button && g_api->Button(i18n::Tr3("Save current as user preset",
                                                         "保存为全局用户预设",
                                                         "グローバルユーザープリセットとして保存"))) {
                Preset captured;
                filter::CapturePreset(captured);
                if (preset_store::Save(g_userPresetName, captured)) {
                    g_userPresetSelection = preset_store::Find(g_userPresetName);
                    if (g_settings.autoApplyPreset)
                        settings::SetGameString("Preset", g_userPresetName);
                    snprintf(g_status, sizeof(g_status), "%s%s",
                             i18n::Tr3("Saved: ", "已保存：", "保存："), g_userPresetName);
                } else {
                    snprintf(g_status, sizeof(g_status), "%s",
                             i18n::Tr3("Enter a preset name first.", "请先输入预设名称。", "先にプリセット名を入力してください。"));
                }
            }
            if (g_api->Checkbox && g_api->Checkbox(i18n::Tr3("Auto-apply for this game",
                                                             "本游戏自动应用", "このゲームで自動適用"),
                                                   &g_settings.autoApplyPreset)) {
                settings::SetBool("AutoApplyPreset", g_settings.autoApplyPreset);
                if (g_settings.autoApplyPreset && g_userPresetName[0])
                    settings::SetGameString("Preset", g_userPresetName);
            }
            if (g_api->SameLine)
                g_api->SameLine();
            HelpMarker(i18n::Tr3("Stores the selected user preset name in CameraFilters.ini [Games] and applies it at launch.",
                                 "把当前用户预设名写入 CameraFilters.ini 的 [Games]，启动时自动应用。",
                                 "選択中のユーザープリセット名を CameraFilters.ini の [Games] に保存し、起動時に適用します。"));
            TextDisabled(preset_store::PathUtf8());

            if (g_api->Button && g_api->Button(i18n::Tr(Key::SaveSettings))) {
                filter::SaveSettingsToIni();
                snprintf(g_status, sizeof(g_status), "%s", i18n::Tr(Key::SaveDone));
            }
            if (g_api->SameLine)
                g_api->SameLine();
            if (g_api->Button && g_api->Button(i18n::Tr3("Reset all", "全部重置", "すべてリセット"))) {
                filter::ResetToDefaults();
                g_presetSelection = 0;
                snprintf(g_status, sizeof(g_status), "%s", i18n::Tr(Key::ResetDone));
            }
            if (g_status[0])
                TextDisabled(g_status);

            return;
        }
        switch (page) {
        case 1: DrawColorSection(); DrawAdvancedColorSection(); DrawLutSection(); break;
        case 2: DrawImageQualitySection(); DrawSharpenSection(); DrawClaritySection();
                DrawDebandSection(); DrawBloomSection(); DrawVignetteSection(); DrawGrainSection(); break;
        case 3: DrawDepthSection(); DrawDofSection(); DrawHudSection(); break;
        case 4: DrawPerformanceSection(); DrawOtherSection(); break;
        default: DrawHdrSection(); break;
        }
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

void CancelPresetTransition()
{
    g_lookActive = false;
}

void Tick()
{
    EnsureStartupLogged();
    // DrawTab only runs while the tab is visible. Tick the preset crossfade
    // from the present hook too, so a preset applied right before closing the
    // menu does not freeze halfway.
    TickLookTransition();
}

bool Register(const OptiPluginApi* api, OptiPlugin* plugin)
{
    if (g_active)
        return true;
    if (!plugin || !HasRequiredApi(api))
        return false;

    g_api = api;
    g_plugin = plugin;

    // Keep everything OptiScaler stores for the sidebar ASCII. Some OptiScaler
    // builds/menu fonts draw the tab header with a font that has no CJK glyphs,
    // so a localized label can end up blank and the tab becomes unclickable.
    // The tab content itself is still localized.
    const bool ok = api->RegisterTab(
        plugin, "Camera Filters",
        "ReShade-style camera filters: color, sharpen, vignette, grain, bloom, DoF, LUT",
        &DrawTab, nullptr);
    if (!ok) {
        g_api = nullptr;
        g_plugin = nullptr;
        return false;
    }

    g_active = true;
    return true;
}

bool Active()
{
    return g_active;
}

bool Visible()
{
    return g_active && g_visibleUntil != 0 && GetTickCount64() < g_visibleUntil;
}

} // namespace opti_menu
} // namespace cfx
