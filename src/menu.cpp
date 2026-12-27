// CameraFilters - standalone ImGui menu (F12 toggle), bilingual.
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <atomic>
#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <string>
#include <vector>

#include "imgui.h"
#include "backends/imgui_impl_win32.h"
#include "backends/imgui_impl_dx11.h"
#include "backends/imgui_impl_dx12.h"
#include "backends/imgui_impl_vulkan.h"

#include "curve_preview.h"
#include "display_info.h"
#include "depth_capture.h"
#include "depth_settings.h"
#include "filter.h"
#include "histogram.h"
#include "game_hdr.h"
#include "perf_stats.h"
#include "i18n.h"
#include "hdr_labels.h"
#include "opti_menu.h"
#include "preset_store.h"
#include "presets.h"
#include "settings.h"
#include "shader_tools.h"
#include "shaders_hlsl.h"
#include "hooks.h"
#include "logg.h"

// ImGui 1.9x intentionally comments this declaration out (it drags <windows.h>
// into the header), so forward declare it here.
extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandlerEx(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam,
                                                               ImGuiIO& io);

namespace cfx {

// The one shared settings instance (declared extern in filter.h).
Settings g_settings;

namespace menu {

namespace {

HWND g_hwnd = nullptr;
bool g_initialized = false;
bool g_open = false;
bool g_standaloneEnabled = true;
ImGuiContext* g_ctx = nullptr;
ImGuiIO* g_io = nullptr;
// Cursor visibility is a process-wide counter. Track what we did so closing the
// menu (F12, the window X, or switching to the OptiScaler tab) always restores
// it instead of leaving a visible or permanently hidden cursor.
bool g_cursorShown = false;
int g_cursorShowCalls = 0;
bool g_wndProcInstalled = false;

void SyncCursor()
{
    const bool want = g_open && g_standaloneEnabled;
    if (want == g_cursorShown)
        return;
    if (want) {
        // The game may have hidden the cursor several times; raise the counter
        // until it is visible and remember how many calls to undo on close.
        g_cursorShowCalls = 0;
        int c = ShowCursor(TRUE);
        ++g_cursorShowCalls;
        while (c < 0) {
            c = ShowCursor(TRUE);
            ++g_cursorShowCalls;
        }
        g_cursorShown = true;
    } else {
        while (g_cursorShowCalls > 0) {
            ShowCursor(FALSE);
            --g_cursorShowCalls;
        }
        g_cursorShown = false;
    }
}

bool GameFocused()
{
    const HWND fg = GetForegroundWindow();
    if (!fg)
        return true; // Unknown: do not lock the user out of the menu.
    DWORD pid = 0;
    GetWindowThreadProcessId(fg, &pid);
    return pid == GetCurrentProcessId();
}

// Recursive because ImGui_ImplWin32_WndProcHandlerEx calls ReleaseCapture()
// on mouse release, synchronously reentering MenuWndProc with WM_CAPTURECHANGED.
std::recursive_mutex g_inputMutex;
std::atomic<bool> g_wantCaptureMouse{ false };
std::atomic<bool> g_wantCaptureKeyboard{ false };
RenderApi g_activeBackend = RenderApi::None;
void* g_backendOwner = nullptr;
void (*g_backendShutdown)(void*) = nullptr;
WNDPROC g_origWndProc = nullptr;
char g_lutStatus[512] = { 0 };
// True when SetupFonts merged a CJK font into the standalone atlas. The
// OptiScaler tab has its own readiness flag (its font belongs to OptiScaler).
bool g_standaloneCjk = false;
int g_presetSel = 0;
int g_userPresetSel = -1;
char g_userPresetName[64] = { 0 };

// Presets live in presets.h so the OptiScaler tab and this menu cannot drift.
void ApplyPreset(const Preset& p)
{
    // A standalone-menu preset must not be overwritten by a tab crossfade
    // that happened to still be running.
    cfx::opti_menu::CancelPresetTransition();

    Preset actual = p;
    if (p.name == i18n::Key::PresetCustom)
        filter::LoadCustomPreset(actual);

    g_settings.exposure = actual.exposure;
    g_settings.temperature = actual.temperature;
    g_settings.colorTempK = 0;
    g_settings.tint = actual.tint;
    g_settings.brightness = actual.brightness;
    g_settings.contrast = actual.contrast;
    g_settings.saturation = actual.saturation;
    g_settings.gamma = actual.gamma;
    g_settings.sharpenAmount = actual.sharpen;
    g_settings.vignetteStrength = actual.vignette;
    g_settings.grainAmount = actual.grain;
    g_settings.highlights = actual.highlights;
    g_settings.shadows = actual.shadows;
    g_settings.midtoneContrast = actual.midtoneContrast;
    g_settings.hueShift = actual.hueShift;

    settings::SetFloat("Exposure", actual.exposure);
    settings::SetFloat("Temperature", actual.temperature);
    settings::SetInt("ColorTempK", 0);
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
}

// ---------------------------------------------------------------------------
// LUT
// ---------------------------------------------------------------------------
void ReloadLut()
{
    if (!g_settings.lutPath[0]) {
        filter::ClearLut();
        snprintf(g_lutStatus, sizeof(g_lutStatus), "%s", i18n::Tr(i18n::Key::LutCleared));
        settings::SetString("LutPath", g_settings.lutPath);
        return;
    }
    char err[512] = { 0 };
    if (filter::LoadLutFromFile(g_settings.lutPath, err, sizeof(err))) {
        snprintf(g_lutStatus, sizeof(g_lutStatus), "%s", i18n::Tr(i18n::Key::LutLoaded));
    } else {
        snprintf(g_lutStatus, sizeof(g_lutStatus), "%s%s", i18n::Tr(i18n::Key::LutLoadFailed), err);
    }
    settings::SetString("LutPath", g_settings.lutPath);
}

// ---------------------------------------------------------------------------
// Fonts
// ---------------------------------------------------------------------------
bool FileExistsW(const wchar_t* path)
{
    return path && *path && GetFileAttributesW(path) != INVALID_FILE_ATTRIBUTES;
}

// Pick a system CJK font matching the selected language.
// Independent CameraFilters implementation; the OptiScaler.ini font workflow is
// inspired by OpenRR-ASI (no OpenRR-ASI code is included).
std::wstring PickCjkFontW(int language)
{
    wchar_t winDir[MAX_PATH] = {};
    GetWindowsDirectoryW(winDir, MAX_PATH);
    const std::wstring dir = std::wstring(winDir) + L"\\Fonts\\";

    static const wchar_t* kChinese[] = { L"msyh.ttc", L"msyhbd.ttc", L"simhei.ttf", L"simsun.ttc", nullptr };
    static const wchar_t* kTraditional[] = { L"msjh.ttc", L"msjhbd.ttc", L"mingliu.ttc", L"kaiu.ttf",
                                             L"msyh.ttc", nullptr };
    static const wchar_t* kJapanese[] = { L"YuGothR.ttc", L"YuGothM.ttc", L"meiryo.ttc", L"msgothic.ttc",
                                          L"msmincho.ttc", nullptr };
    static const wchar_t* kAny[] = { L"msyh.ttc", L"simhei.ttf", L"msgothic.ttc", L"malgun.ttf", L"simsun.ttc",
                                     nullptr };

    const wchar_t** primary = language == 3 ? kJapanese : (language == 4 ? kTraditional : kChinese);
    const wchar_t** secondary = kChinese;
    const wchar_t** lists[3] = { primary, secondary, kAny };
    for (const wchar_t** list : lists) {
        for (int i = 0; list[i]; ++i) {
            const std::wstring path = dir + list[i];
            if (FileExistsW(path.c_str()))
                return path;
        }
    }
    return {};
}

void SetupFonts()
{
    // The standalone overlay owns its ImGui context, so it can merge a real
    // CJK font into the built-in bitmap font. The OptiScaler tab cannot do
    // this and relies on [Menu] TTFFontPath instead (see opti_menu.cpp).
    ImGuiIO& io = ImGui::GetIO();
    io.Fonts->AddFontDefault();

    bool cjk = false;
    const int lang = static_cast<int>(i18n::Language());
    if (lang >= 2) {
        const std::wstring wide = PickCjkFontW(lang);
        if (!wide.empty()) {
            char path[1024] = {};
            WideCharToMultiByte(CP_UTF8, 0, wide.c_str(), -1, path, sizeof(path), nullptr, nullptr);
            // Use the CJK font as a complete replacement (these fonts also carry
            // Latin glyphs). MergeMode is not allowed on top of AddFontDefault
            // with an explicit size in current ImGui and asserts in debug.
            ImFont* font = io.Fonts->AddFontFromFileTTF(
                path, 17.0f, nullptr,
                lang == 3 ? io.Fonts->GetGlyphRangesJapanese()
                          : (lang == 4 ? io.Fonts->GetGlyphRangesChineseFull()
                                       : io.Fonts->GetGlyphRangesChineseSimplifiedCommon()));
            if (font) {
                io.FontDefault = font;
                cjk = true;
                logg::Write("menu: using CJK font %s", path);
            }
        }
    }
    g_standaloneCjk = cjk;
}

// ---------------------------------------------------------------------------
// Window proc hook: feed ImGui, swallow input while the menu wants it
// ---------------------------------------------------------------------------
LRESULT CALLBACK MenuWndProc(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    bool initialized = false;
    {
        std::lock_guard<std::recursive_mutex> lk(g_inputMutex);
        if (g_initialized && g_standaloneEnabled && g_io) {
            initialized = true;
            // Use WndProcHandlerEx so the window thread never mutates the
            // process-wide GImGui pointer while the render thread is drawing.
            ImGui_ImplWin32_WndProcHandlerEx(hWnd, msg, wParam, lParam, *g_io);
        }
    }
    if (initialized && g_open) {
        const bool isMouse = msg >= WM_MOUSEFIRST && msg <= WM_MOUSELAST;
        const bool isKey = msg >= WM_KEYFIRST && msg <= WM_KEYLAST;
        if ((isMouse && g_wantCaptureMouse.load(std::memory_order_relaxed)) ||
            (isKey && g_wantCaptureKeyboard.load(std::memory_order_relaxed))) {
            return 0;
        }
    }
    return g_origWndProc ? CallWindowProcW(g_origWndProc, hWnd, msg, wParam, lParam)
                         : DefWindowProcW(hWnd, msg, wParam, lParam);
}

// ---------------------------------------------------------------------------
// Menu drawing
// ---------------------------------------------------------------------------
void Slider(const char* label, float* value, float minValue, float maxValue, const char* fmt, const char* key)
{
    ImGui::SliderFloat(label, value, minValue, maxValue, fmt);
    if (ImGui::IsItemDeactivatedAfterEdit())
        settings::SetFloat(key, *value);
}

void DrawRuntimeStatusLine()
{
    // The crash-guard warning already explains the disabled case.
    if (!g_settings.enabled && filter::GuardTripped())
        return;

    const auto state = filter::RuntimeStatus();
    ImVec4 color(0.65f, 0.65f, 0.65f, 1.0f);
    const char* text = nullptr;
    switch (state) {
    case filter::RuntimeState::Running:
        color = ImVec4(0.35f, 0.85f, 0.45f, 1.0f);
        text = i18n::Tr3("Filter is running", "滤镜运行中", "フィルター動作中");
        break;
    case filter::RuntimeState::Disabled:
        text = i18n::Tr3("Filter is off", "滤镜已关闭", "フィルターはオフです");
        break;
    case filter::RuntimeState::Comparing:
        color = ImVec4(0.35f, 0.65f, 1.0f, 1.0f);
        text = i18n::Tr3("Comparing (filter bypassed)", "对比中（滤镜已旁路）",
                         "比較中（フィルター一時停止）");
        break;
    case filter::RuntimeState::Passthrough:
        color = ImVec4(0.55f, 0.75f, 0.95f, 1.0f);
        text = i18n::Tr3("Filters are neutral (zero-cost passthrough)", "滤镜全中性（零开销直通）",
                         "フィルターはニュートラル（ゼロコストでパススルー）");
        break;
    case filter::RuntimeState::WaitingForSwapchain:
        color = ImVec4(1.0f, 0.65f, 0.10f, 1.0f);
        text = i18n::Tr3("Waiting for the game swapchain", "等待游戏交换链", "ゲームのスワップチェーン待機中");
        break;
    case filter::RuntimeState::WaitingForFirstFrame:
        color = ImVec4(1.0f, 0.65f, 0.10f, 1.0f);
        text = i18n::Tr3("Waiting for the first filtered frame", "等待滤镜首帧", "フィルター初回フレーム待機中");
        break;
    case filter::RuntimeState::PipelineFailed:
        color = ImVec4(1.0f, 0.30f, 0.30f, 1.0f);
        text = i18n::Tr3("Filter pipeline failed - see log", "滤镜管线失败，请查看日志",
                         "パイプライン失敗（ログ参照）");
        break;
    }
    if (text)
        ImGui::TextColored(color, "%s", text);
}

void DrawGameHdrPanel();
void DrawSimpleBody()
{
    using i18n::Key;

    ImGui::Separator();
    ImGui::TextDisabled("%s", i18n::Tr3("Quick start", "快速上手", "クイックスタート"));

    // Image quality tier.
    const char* quality[] = {
        i18n::Tr3("Off", "关闭", "オフ"),
        i18n::Tr3("Performance", "性能", "パフォーマンス"),
        i18n::Tr3("Balanced", "平衡", "バランス"),
        i18n::Tr3("Quality", "质量", "品質"),
    };
    int q = g_settings.imageQuality;
    if (q < 0 || q > 3)
        q = 0;
    if (ImGui::Combo(i18n::Tr3("Image quality boost##SimpleQuality", "画面质感提升##SimpleQuality",
                               "画質ブースト##SimpleQuality"),
                     &q, quality, 4)) {
        g_settings.imageQuality = q;
        settings::SetInt("ImageQuality", q);
    }
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("%s", i18n::Tr3(
            "Performance: CAS + deband. Balanced: adds light bloom/grain/vignette. Quality: adds wider glow and gamut expansion.",
            "性能：CAS + 去色带。平衡：增加轻量泛光/颗粒/暗角。质量：增加更宽光晕和色域扩展。",
            "パフォーマンス：CAS + デバンド。バランス：軽いブルーム/グレイン/ビネット。品質：広いグローと色域拡張。"));
    if (g_settings.imageQuality > 0)
        ImGui::TextDisabled("%s", i18n::Tr3(
            "The tier adds effects on top of the sliders below; slider values are your base settings.",
            "档位会在下方滑块的基础上叠加效果；滑块值是你的基础设置。",
            "ティアは下のスライダーに効果を追加します。スライダー値は基本設定です。"));

    // Built-in looks (Natural, Warm, Realistic, Vivid, Vintage, B&W...).
    const char* presetNames[kPresetCount];
    for (int i = 0; i < kPresetCount; ++i)
        presetNames[i] = i18n::Tr(kPresets[i].name);
    ImGui::SetNextItemWidth(-1.0f);
    if (ImGui::Combo(i18n::Tr3("Look preset##SimpleLook", "风格预设##SimpleLook", "ルックプリセット##SimpleLook"),
                     &g_presetSel, presetNames, kPresetCount)) {
        if (g_presetSel >= 0 && g_presetSel < kPresetCount)
            ApplyPreset(kPresets[g_presetSel]);
    }

    // Styles.
    ImGui::Separator();
    if (ImGui::Button(i18n::Tr3("Original", "原版", "オリジナル")))
        filter::ApplyStylePreset(filter::StylePreset::Original);
    ImGui::SameLine();
    if (ImGui::Button(i18n::Tr3("Enhanced", "增强", "強化")))
        filter::ApplyStylePreset(filter::StylePreset::Enhanced);
    ImGui::SameLine();
    if (ImGui::Button(i18n::Tr3("HDR style", "HDR 风格", "HDR スタイル")))
        filter::ApplyStylePreset(filter::StylePreset::HdrStyle);

    ImGui::TextDisabled("%s", i18n::Tr3(
        "Original bypasses the filter; Enhanced keeps the game's HDR mode; HDR style forces HDR10 PQ + AutoHDR.",
        "原版绕过滤镜；增强保持游戏原 HDR 模式；HDR 风格强制 HDR10 PQ + 自动 HDR。",
        "オリジナルはフィルターを迂回、強化はゲームの HDR モードを維持、HDR スタイルは HDR10 PQ + オート HDR を強制します。"));

    // Basic color.
    ImGui::Separator();
    Slider(i18n::Tr(Key::Exposure), &g_settings.exposure, -3.0f, 3.0f, "%.2f", "Exposure");
    Slider(i18n::Tr(Key::Contrast), &g_settings.contrast, 0.0f, 2.0f, "%.2f", "Contrast");
    Slider(i18n::Tr(Key::Saturation), &g_settings.saturation, 0.0f, 2.0f, "%.2f", "Saturation");

    // HDR mode.
    ImGui::SeparatorText("HDR");
    DrawGameHdrPanel();
    const gamehdr::HdrDiagnostics shd = gamehdr::Diagnostics();
    const bool simpleUniversal = std::strcmp(shd.activeMode, "Universal HDR") == 0;
    const bool simpleNative = std::strcmp(shd.activeMode, "Native HDR") == 0;
    if (simpleNative)
        ImGui::TextDisabled("%s", i18n::Tr3(
                "Native HDR/SDR: keeps the game's own output. HDR is used only when the game itself supports and enables HDR; otherwise the game stays SDR (this mode never forces HDR). Color, LUT and effect filters still apply.",
                "原生 HDR/SDR：保留游戏自身输出。仅当游戏本身支持并开启 HDR 时才按 HDR 输出，否则保持 SDR（本模式不会强制开启 HDR）。色彩、LUT 和特效滤镜仍然生效。",
                "ネイティブ HDR/SDR: ゲーム自身の出力を保持します。ゲーム本体が HDR 対応かつ HDR 有効な場合のみ HDR となり、それ以外は SDR のままです（HDR を強制しません）。カラー/LUT/エフェクトは有効です。"));
    else if (gamehdr::UeRequested(g_settings.hdrWorkMode))
        ImGui::TextDisabled("%s", i18n::Tr3(
                "RenoDX HDR (UE Extended): Display controls remain available while waiting for a matching LUT draw. Check the current path above.",
                "RenoDX HDR（UE 扩展版）等待游戏绘制匹配的 LUT 时，显示级调节仍然有效。请以上方当前路径为准。",
                "RenoDX HDR（UE 拡張版）対応する LUT の描画を待つ間も表示調整は有効です。現在の経路は上記で確認できます。"));
    else if (gamehdr::WuwaRequested(g_settings.hdrWorkMode))
        ImGui::TextDisabled("%s", i18n::Tr3(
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
    if (ImGui::Combo(i18n::Tr3("Output##SimpleHdr", "输出编码##SimpleHdr", "HDR モード##SimpleHdr"),
                     &hdrMode, hdrModes, 4)) {
        g_settings.hdrMode = hdrMode;
        settings::SetInt("HdrMode", hdrMode);
        settings::SetBool("AutoHdr", hdrMode == 2);
    }
    ImGui::TextDisabled("%s", i18n::Tr3(
        "Auto follows the game. HDR10 / AutoHDR convert an SDR game to HDR; SDR keeps SDR. On an HDR display, SDR output looks flatter than HDR10 / AutoHDR.",
        "自动跟随游戏。HDR10 / 自动 HDR 会把 SDR 游戏转成 HDR；SDR 保持 SDR。",
        "自動はゲームに追従。HDR10 / オート HDR は SDR ゲームを HDR に変換し、SDR は SDR を維持します。"));
    if (hdrMode == 1 || hdrMode == 2) {
        Slider(i18n::Tr3("Game brightness (paper white, nits)", "游戏亮度（纸白，尼特）",
                         "ゲームの明るさ（ペーパーホワイト、nit）"),
               &g_settings.hdrPaperWhite, 100.0f, 500.0f, "%.0f", "HdrPaperWhite");
        Slider(i18n::Tr3("Peak brightness (0 = auto)", "峰值亮度（0 = 自动）", "ピークの明るさ（0 = 自動）"),
               &g_settings.hdrPeakNits, 0.0f, 4000.0f, "%.0f", "HdrPeakNits");
    }
    }
    // Sharpen / bloom.
    ImGui::SeparatorText(i18n::Tr3("Detail","画面细节","ディテール"));
    Slider(i18n::Tr(Key::SharpenAmount), &g_settings.sharpenAmount, 0.0f, 5.0f, "%.2f", "SharpenAmount");
    if (ImGui::Checkbox(i18n::Tr3("CAS sharpening", "CAS 锐化", "CAS シャープ"), &g_settings.casEnabled))
        settings::SetBool("CasEnable", g_settings.casEnabled);
    if (ImGui::Checkbox(i18n::Tr(Key::BloomEnable), &g_settings.bloomEnabled))
        settings::SetBool("BloomEnable", g_settings.bloomEnabled);
    if (g_settings.bloomEnabled)
        Slider(i18n::Tr(Key::BloomIntensity), &g_settings.bloomIntensity, 0.0f, 1.5f, "%.2f", "BloomIntensity");

    ImGui::Separator();
    if (ImGui::Button(i18n::Tr3("Reset all settings", "全部重置", "すべてリセット")))
        filter::ResetToDefaults();
    ImGui::TextDisabled("%s", i18n::Tr3(
        "Advanced settings (LUT, HDR tuning, HUD, debug and shader tools) are one click away.",
        "高级选项（LUT、HDR 细调、HUD、调试和着色器工具）在上面的 Advanced settings 里。",
        "詳細設定（LUT、HDR 調整、HUD、デバッグ、シェーダーツール）は上の Advanced settings にあります。"));
    ImGui::TextDisabled("%s", i18n::Tr3("Hold comparison key (default F10)",
                                        "按住对比键查看原画（默认 F10）", "F10 を押している間はフィルター前後を比較"));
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

void DrawProfileSettingSlider(const cfx::profile::SettingDef& def)
{
    using namespace cfx;
    const auto& values = gamehdr::ProfileValues();
    auto it = values.find(def.key);
    float v = static_cast<float>(it != values.end() ? it->second : def.defaultValue);
    const float lo = static_cast<float>(def.minValue);
    const float hi = static_cast<float>(def.maxValue);
    const char* fmt = def.step >= 1.0 ? "%.0f" : "%.2f";
    char label[200];
    snprintf(label, sizeof(label), "%s##%s", LocalizedSettingLabel(def.key, def.label), def.key.c_str());
    if (ImGui::SliderFloat(label, &v, lo, hi, fmt))
        gamehdr::SetProfileValue(def.key, static_cast<double>(v), false);
    if (ImGui::IsItemDeactivatedAfterEdit())
        gamehdr::SaveActiveProfileValues();
    ImGui::SameLine();
    {
        char rlabel[128];
        snprintf(rlabel, sizeof(rlabel), "%s##%s", i18n::Tr3("Reset", "重置", "リセット"), def.key.c_str());
        if (ImGui::Button(rlabel)) {
            gamehdr::SetProfileValue(def.key, def.defaultValue, true);
            gamehdr::SaveActiveProfileValues();
        }
    }
    ImGui::SameLine();
    ImGui::TextDisabled("?");
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("%s", LocalizedProfileHelp(def.key, def));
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
    if (ImGui::Combo(i18n::Tr3("Processing##HdrWorkMode", "处理方式##HdrWorkMode", "HDR モード##HdrWorkMode"), &wm,
                     kWorkModes, 4)) {
        g_settings.hdrWorkMode = wm;
        settings::SetInt("HdrWorkMode", wm);
        gamehdr::ResolveWorkMode(wm);
    }
    ImGui::TextDisabled("%s",hdrstats::metrics());
    const auto pilot=gamehdr::TrialStatus();
    if(!pilot.id.empty()){
        char summary[256];
        snprintf(summary,sizeof(summary),"%s | %s | %s%s",pilot.id.c_str(),pilot.api.c_str(),
            pilot.level==3?"L3":pilot.level==4?"L4":i18n::Tr3("Bundled","内置","同梱"),
            pilot.pilot?i18n::Tr3(" · Experimental"," · 实验适配"," · 試験版"):"");
        ImGui::TextWrapped("%s",summary);
    }
    if(pilot.pilot){
        if(pilot.id=="seaofthieves")
            ImGui::TextWrapped("%s",i18n::Tr3("UI pass only. Scene HDR not included.","仅测试 UI 双目标，未包含场景 HDR。","UI のみ。シーン HDR は対象外です。"));
        if(pilot.id=="dmc5")
            ImGui::TextWrapped("%s",i18n::Tr3("DX11 PQ output only. Requires HDR10.","仅测试 DX11 PQ 输出，需要 HDR10。","DX11 PQ 出力のみ。HDR10 が必要です。"));
        if(pilot.recovered || pilot.failed)
            ImGui::TextWrapped("%s",i18n::Tr3("Interrupted or failed trial. Original path restored.","上次运行中断或替换失败，已停用实验适配。","中断または失敗のため試験版を停止しました。"));
        if(pilot.writeError)
            ImGui::TextWrapped("%s",i18n::Tr3("Check write permissions or another game instance.","请检查写入权限或其他游戏实例。","書き込み権限を確認してください。"));
        if(pilot.enabled && !pilot.running)
            ImGui::TextWrapped("%s",i18n::Tr3("Select RenoDX HDR and restart. Check conflicts.","请选择 RenoDX HDR 并重启游戏，检查冲突。","RenoDX HDR を選び再起動してください。"));
        if(ImGui::Button(pilot.enabled?i18n::Tr3("Disable experiment","停用实验适配","試験版を停止"):
                   i18n::Tr3("Enable unverified trial (restart)","开启未实机验证的适配（需重启）","未検証の試験版を有効化（再起動）")))
            gamehdr::SetTrialEnabled(!pilot.enabled);
    }
    static int exportResult=0;
    if(ImGui::Button(i18n::Tr3("Export HDR diagnostics","导出 HDR 诊断","HDR 診断を保存")))
        exportResult=gamehdr::ExportDiagnostics()?1:-1;
    if(exportResult>0) ImGui::TextWrapped("%s",i18n::Tr3("Game folder / CameraFilters-HDR.txt","游戏程序目录 / CameraFilters-HDR.txt","ゲームフォルダー / CameraFilters-HDR.txt"));
    if(exportResult<0) ImGui::TextWrapped("%s",i18n::Tr3("Export failed","导出失败，请检查目录权限","保存できません"));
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
    ImGui::TextDisabled("%s: %s", i18n::Tr3("Active path", "当前路径", "現在のパス"), pathLabel);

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
        ImGui::TextDisabled("%s", row);
        if (d.captureStatus[0])
            ImGui::TextDisabled("DX12: %s%s%s", LocalizedCaptureStatus(d.captureStatus),
                                d.detectedFormat[0] ? " | " : "",
                                d.detectedFormat[0] ? d.detectedFormat : "");
        if (prof->id == "wutheringwaves")
            ImGui::TextDisabled("%s", i18n::Tr3("Experimental: choose RenoDX HDR, enable Windows HDR and restart DX12.",
                  "实验版：开启 Windows HDR，选择 RenoDX HDR 后重启 DX12 游戏。","実験版：Windows HDR と RenoDX HDR を有効にし DX12 で再起動。"));
        if (prof->id == "wutheringwaves" && wm == 2) {
            const char* info = i18n::Tr3("HDR10 PQ | 203 / 1000 nits | Fixed profile",
                                          "HDR10 PQ · 固定纸白 203 / 峰值 1000 尼特",
                                          "HDR10 PQ | 固定 203 / 1000 nit");
            ImGui::TextDisabled("%s", info);
        }
    } else if (wm == 2) {
        ImGui::TextDisabled("%s", i18n::Tr3("No matching profile. Using Universal HDR.","未匹配游戏包，当前使用通用 HDR。","プロファイルなし。汎用 HDR を使用。"));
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
            if (ImGui::Combo(i18n::Tr3("Tone Mapper##ProfileToneMap", "色调映射器##ProfileToneMap",
                                       "トーンマッパー##ProfileToneMap"), &cur, items.data(), n)) {
                gamehdr::SetProfileValue(tm->key, static_cast<double>(cur), true);
            }
            ImGui::SameLine();
            {
                char rlabel[128];
                snprintf(rlabel, sizeof(rlabel), "%s##%s", i18n::Tr3("Reset", "重置", "リセット"), tm->key.c_str());
                if (ImGui::Button(rlabel)) {
                    gamehdr::SetProfileValue(tm->key, tm->defaultValue, true);
                    gamehdr::SaveActiveProfileValues();
                }
            }
            ImGui::SameLine();
            ImGui::TextDisabled("?");
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("%s", LocalizedProfileHelp(tm->key, *tm));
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
                ImGui::TextDisabled("%s",line);
            }
        }
        static const char* kCommon[] = {
            "ueAutoPeak", "toneMapPeakNits", "toneMapGameNits", "toneMapUINits",
            "colorGradeExposure", "colorGradeContrast", "colorGradeSaturation"
        };
        for (const char* key : kCommon) {
            if (const profile::SettingDef* def = profile::FindSetting(*prof, key))
                DrawProfileSettingSlider(*def);
        }
        if (ImGui::Button(i18n::Tr3("Reset profile values", "重置适配包参数", "プロファイル設定をリセット"))) {
            gamehdr::ResetProfileValues();
            gamehdr::SaveActiveProfileValues();
        }
        if (ImGui::CollapsingHeader(i18n::Tr3("Advanced HDR controls", "高级 HDR 调节（界面、字幕与色彩）", "プロファイル全設定"))) {
            for (const auto& def : prof->settings) {
                bool common = false;
                for (const char* key : kCommon)
                    if (def.key == key)
                        common = true;
                if (strcmp(def.key.c_str(), "toneMapType") == 0)
                    common = true;
                if (!common)
                    DrawProfileSettingSlider(def);
            }
        }
    }

    if (d.conflictReShade || d.conflictOtherTool || d.conflictPqMismatch) {
        ImGui::TextColored(ImVec4(1.0f, 0.55f, 0.2f, 1.0f), "%s: %s%s%s",
                           i18n::Tr3("HDR conflict", "HDR 冲突", "HDR 競合"), d.conflictDetail,
                           d.conflictReShade ? " [ReShade/RenoDX]" : "",
                           d.conflictPqMismatch ? " [PQ input -> SDR output]" : "");
    }
    if (ImGui::CollapsingHeader(i18n::Tr3("HDR diagnostics", "HDR 渲染路径诊断", "HDR 描画パス診断"))) {
        ImGui::TextDisabled("%s", LocalizedModeReason(d.modeReason));
        ImGui::TextDisabled(i18n::Tr3("Rules: %d/%d usable | PSO replaced: %d | Draws: %d | Fallbacks: %d",
                                      "规则：%d/%d 可用 | PSO 已替换：%d | 绘制：%d | 回退：%d",
                                      "ルール: %d/%d 有効 | PSO 置換: %d | 描画: %d | フォールバック: %d"),
                            d.shaderRulesUsable, d.shaderRulesTotal, d.psoReplaced, d.drawsRedirected, d.fallbacks);
        ImGui::TextDisabled(i18n::Tr3("Resource upgrades: %s (%d resources, %d views)",
                                      "资源升级：%s（%d 个资源，%d 个视图）",
                                      "リソース昇格: %s（%d リソース、%d ビュー）"),
                            d.resourceUpgradeActive ? i18n::Tr3("active", "已启用", "有効")
                                                    : i18n::Tr3("idle", "未启用", "待機"),
                            d.resourcesUpgraded, d.viewsRemapped);
        ImGui::TextDisabled(i18n::Tr3("Capture: PSO %d | PS %d | Hash matches %d | Format rejected %d | Stream %d | Library %d/%d",
                                      "捕获：PSO %d | PS %d | 哈希命中 %d | 格式拒绝 %d | Stream %d | Library %d/%d",
                                      "キャプチャ: PSO %d | PS %d | ハッシュ一致 %d | フォーマット拒否 %d | Stream %d | Library %d/%d"),
                            d.psoCaptured, d.pixelShaders, d.hashMatches, d.formatRejected,
                            d.streamPipelines, d.pipelineLibraries, d.libraryLoads);
        ImGui::TextDisabled(i18n::Tr3("Status: %s | Detected format: %s", "状态：%s | 检测格式：%s", "状態: %s | 検出フォーマット: %s"),
                            LocalizedCaptureStatus(d.captureStatus),
                            d.detectedFormat[0] ? d.detectedFormat : "-");
        ImGui::TextDisabled(i18n::Tr3("Profile update: %s | upstream %s", "适配包更新：%s | 上游 %s", "プロファイル更新: %s | 上流 %s"),
                            d.profileUpdate, d.upstreamCommit[0] ? d.upstreamCommit : "-");
        if (d.lastReplaceError[0])
            ImGui::TextColored(ImVec4(1.0f, 0.45f, 0.35f, 1.0f),
                               i18n::Tr3("Last replacement error: %s", "最近替换错误：%s", "直近の置換エラー: %s"),
                               d.lastReplaceError);
        if (ImGui::Button(i18n::Tr3("Reload profiles", "重新加载适配包", "プロファイル再読込"))) {
            gamehdr::ReloadProfiles();
            gamehdr::RefreshModuleConflicts();
        }
        ImGui::SameLine();
        if (ImGui::Button(i18n::Tr3("Log diagnostics", "写诊断到日志", "診断をログへ"))) {
            cfx::logg::Write("%s", gamehdr::BuildDiagnosticsText().c_str());
        }
    }
}

void DrawPerfPanel()
{
    const perf::Snapshot ps = perf::Get();
    static const char* kApiNames[] = { "None", "D3D11", "D3D12", "Vulkan" };
    const int apiIdx = (ps.api >= 0 && ps.api <= 3) ? ps.api : 0;
    ImGui::SeparatorText(i18n::Tr3("Performance monitor", "性能监视器", "パフォーマンスモニター"));
    ImGui::TextDisabled("API: %s  |  %dx%d  |  %s", kApiNames[apiIdx], ps.width, ps.height,
                        ps.filterActive ? i18n::Tr3("filtering", "滤镜中", "フィルター中")
                                        : (ps.histogramOnly ? i18n::Tr3("histogram only", "仅亮度统计", "輝度統計のみ")
                                                            : i18n::Tr3("bypass", "直通", "パススルー")));
    ImGui::TextDisabled("%s: %s  |  %s: %s", i18n::Tr3("Render path", "渲染路径", "描画パス"),
                        ps.renderPath[0] ? ps.renderPath : "-", i18n::Tr3("Variant", "着色器变体", "バリアント"),
                        ps.shaderVariant[0] ? ps.shaderVariant : "-");
    ImGui::TextDisabled("%s: %d  |  %s: %d", i18n::Tr3("Shader passes", "着色器 Pass", "シェーダーパス"),
                        ps.shaderPasses, i18n::Tr3("Full-screen copies", "全屏复制", "全画面コピー"),
                        ps.fullscreenCopies);
    if (ps.timingAvailable && ps.timingEnabled) {
        if (ps.gpuTotalMs > 0.0f) {
            ImGui::TextDisabled("GPU: %.3f ms  (%s %.3f | %s %.3f | %s %.3f | %s %.3f)", ps.gpuTotalMs,
                                i18n::Tr3("grade", "调色", "グレード"), ps.gpuGradeMs,
                                i18n::Tr3("bloom", "泛光", "ブルーム"), ps.gpuBloomMs,
                                i18n::Tr3("comp/copy", "合成/复制", "合成/コピー"), ps.gpuCompositeMs,
                                i18n::Tr3("extra", "其他", "その他"), ps.gpuExtraMs);
        } else {
            ImGui::TextDisabled("%s", i18n::Tr3("GPU: waiting for a filtered frame", "GPU：等待滤镜帧",
                                                "GPU：フィルターフレーム待機中"));
        }
    } else if (!ps.timingAvailable) {
        ImGui::TextDisabled("%s", i18n::Tr3("GPU timing: N/A on this backend", "GPU 计时：此渲染后端不支持",
                                            "GPU タイミング：このバックエンドでは未対応"));
    } else {
        ImGui::TextDisabled("%s", i18n::Tr3("GPU timing: enable GPU timing to measure stages",
                                            "GPU 计时：开启 GPU 计时后显示分阶段耗时",
                                            "GPU タイミング：有効にするとステージ別に計測します"));
    }
    ImGui::TextDisabled("%s: %.3f ms  |  %s: %.1f MiB", i18n::Tr3("CPU submit", "CPU 提交", "CPU 投入"),
                        ps.cpuSubmitMs, i18n::Tr3("VRAM allocated", "显存占用", "VRAM 使用量"),
                        static_cast<double>(ps.vramBytes) / (1024.0 * 1024.0));
    ImGui::TextDisabled("%s: %s%s", i18n::Tr3("Histogram readback", "亮度回读", "輝度読み戻し"),
                        ps.histogramMode[0] ? ps.histogramMode : i18n::Tr3("legacy 64x64 sample", "旧版 64x64 采样",
                                                                           "旧 64x64 サンプル"),
                        ps.gpuReadbackAsync ? " (async)" : "");
    {
        const char* fgMod = ps.frameGenMode == 1 ? i18n::Tr3("before FG", "帧生成前", "FG 前")
                           : ps.frameGenMode == 2 ? i18n::Tr3("after FG", "帧生成后", "FG 後")
                                                  : i18n::Tr3("Auto", "自动", "自動");
        ImGui::TextDisabled("%s: %s (%s)", i18n::Tr3("Frame generation", "帧生成", "フレーム生成"),
                            ps.frameGenActive ? i18n::Tr3("active", "运行中", "動作中")
                                              : i18n::Tr3("inactive", "未运行", "停止中"), fgMod);
    }
    if (ps.budgetActive) {
        ImGui::TextDisabled("%s: %d/5 (%.1f ms target)", i18n::Tr3("GPU budget step", "GPU 预算降级档位", "GPU 予算ステップ"),
                            ps.budgetStep, static_cast<double>(filter::GpuBudgetMs(ps.budgetMode)));
    }
}

void DrawMenu()
{
    using i18n::Key;
    // The standalone atlas and OptiScaler's atlas are independent; make sure
    // Tr() reflects this overlay's glyph coverage while we draw.
    i18n::SetCjkAvailable(g_standaloneCjk);
    ImGui::SetNextWindowSize(ImVec2(560, 640), ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowPos(ImVec2(60, 60), ImGuiCond_FirstUseEver);
    const float maxH = ImGui::GetIO().DisplaySize.y > 240.0f ? ImGui::GetIO().DisplaySize.y - 120.0f : 240.0f;
    ImGui::SetNextWindowSizeConstraints(ImVec2(420, 320), ImVec2(FLT_MAX, maxH));
    if (!ImGui::Begin(i18n::Tr(Key::Title), &g_open, ImGuiWindowFlags_None)) {
        ImGui::End();
        SyncCursor();
        return;
    }

    bool enabled = g_settings.enabled;
    if (ImGui::Checkbox(i18n::Tr(Key::EnableFilters), &enabled)) {
        g_settings.enabled = enabled;
        settings::SetBool("Enable", enabled);
    }
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("%s", i18n::Tr(Key::EnableTooltip));
    if (!g_settings.enabled && filter::GuardTripped())
        ImGui::TextColored(ImVec4(1.0f, 0.65f, 0.10f, 1.0f), "%s",
                           i18n::Tr3("Filters were turned off because the previous session ended while they "
                                     "were active. Enable them again.",
                                     "上次会话在滤镜开启时结束，已自动关闭滤镜。请重新勾选“启用相机滤镜”。",
                                     "前回のセッションがフィルター有効のまま終了したため、自動でオフになりました。"
                                     "もう一度有効にしてください。"));
    else if (g_settings.enabled)
        filter::ClearGuardTripped();
    DrawRuntimeStatusLine();


    bool advanced = g_settings.advancedMode;
    if (ImGui::Checkbox(i18n::Tr3("Advanced settings##SimpleToggle", "高级选项##SimpleToggle",
                                  "詳細設定##SimpleToggle"), &advanced)) {
        g_settings.advancedMode = advanced;
        settings::SetBool("AdvancedMode", advanced);
    }
    if (!g_settings.advancedMode) {
        DrawSimpleBody();
        ImGui::End();
        SyncCursor();
        return;
    }

    // Presets --------------------------------------------------------------
    if (ImGui::CollapsingHeader("HDR", ImGuiTreeNodeFlags_DefaultOpen)) {
        DrawGameHdrPanel();
        const gamehdr::HdrDiagnostics hd = gamehdr::Diagnostics();
        const bool universalMode = std::strcmp(hd.activeMode, "Universal HDR") == 0;
        const bool nativeMode = std::strcmp(hd.activeMode, "Native HDR") == 0;
        if (nativeMode)
            ImGui::TextDisabled("%s", i18n::Tr3(
                "Native HDR/SDR: keeps the game's own output. HDR is used only when the game itself supports and enables HDR; otherwise the game stays SDR (this mode never forces HDR). Color, LUT and effect filters still apply.",
                "原生 HDR/SDR：保留游戏自身输出。仅当游戏本身支持并开启 HDR 时才按 HDR 输出，否则保持 SDR（本模式不会强制开启 HDR）。色彩、LUT 和特效滤镜仍然生效。",
                "ネイティブ HDR/SDR: ゲーム自身の出力を保持します。ゲーム本体が HDR 対応かつ HDR 有効な場合のみ HDR となり、それ以外は SDR のままです（HDR を強制しません）。カラー/LUT/エフェクトは有効です。"));
        else if (gamehdr::UeRequested(g_settings.hdrWorkMode))
            ImGui::TextDisabled("%s", i18n::Tr3(
                "RenoDX HDR (UE Extended): Display controls remain available while waiting for a matching LUT draw. Check the current path above.",
                "RenoDX HDR（UE 扩展版）等待游戏绘制匹配的 LUT 时，显示级调节仍然有效。请以上方当前路径为准。",
                "RenoDX HDR（UE 拡張版）対応する LUT の描画を待つ間も表示調整は有効です。現在の経路は上記で確認できます。"));
        else if (gamehdr::WuwaRequested(g_settings.hdrWorkMode))
            ImGui::TextDisabled("%s", i18n::Tr3(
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
        if (ImGui::Combo(i18n::Tr3("Output", "输出编码", "HDR モード"), &hdrMode, hdrModes, 4)) {
            g_settings.hdrMode = hdrMode;
            settings::SetInt("HdrMode", hdrMode);
            settings::SetBool("AutoHdr", hdrMode == 2); // legacy key
        }
        ImGui::TextDisabled("%s", i18n::Tr3(
            "HDR10 PQ / AutoHDR convert an SDR game and switch the output to HDR10 PQ. SDR keeps SDR; on an HDR display it will look flatter than HDR10 / AutoHDR.",
            "HDR10 PQ / 自动 HDR 会把 SDR 游戏转换并切换到 HDR10 PQ 输出；SDR 模式保持 SDR。",
            "HDR10 PQ / オート HDR は SDR ゲームを変換し、HDR10 PQ 出力に切り替えます。SDR は SDR を維持します。"));

        const bool showHdrTuning = g_settings.hdrMode == 1 || g_settings.hdrMode == 2;
        if (showHdrTuning) {
        Slider(i18n::Tr3("Paper white (nits)", "纸张白 (尼特)", "ペーパーホワイト (nit)"),
               &g_settings.hdrPaperWhite, 100.0f, 500.0f, "%.0f", "HdrPaperWhite");
        Slider(i18n::Tr3("Peak nits (0 = auto)", "峰值尼特 (0 = 自动)", "ピーク nit (0 = 自動)"),
               &g_settings.hdrPeakNits, 0.0f, 4000.0f, "%.0f", "HdrPeakNits");
        if (g_settings.hdrPeakNits > 0.0f) {
            const auto& dp = display_info::Get();
            if (dp.valid && dp.maxLuminance > 0.0f && g_settings.hdrPeakNits > dp.maxLuminance * 1.05f) {
                ImGui::TextColored(ImVec4(1.0f, 0.70f, 0.20f, 1.0f), "%s",
                                   i18n::Tr3("Peak is above this display. Highlights may clip; set 0 for auto.",
                                             "峰值高于显示器。高光可能被裁剪；建议设为 0（自动）。",
                                             "ピークが表示を超えています。ハイライトがクリップする可能性があります。"
                                             "0（自動）を推奨します。"));
            }
        }
        Slider(i18n::Tr3("Black point", "黑场", "黒レベル"),
               &g_settings.hdrBlack, 0.0f, 0.1f, "%.3f", "HdrBlack");
        Slider(i18n::Tr3("Local tone map", "局部色调映射", "ローカルトーンマップ"),
               &g_settings.hdrLocal, 0.0f, 1.0f, "%.2f", "HdrLocal");
        Slider(i18n::Tr3("Local radius (px)", "局部半径 (像素)", "ローカル半径 (px)"),
               &g_settings.hdrLocalRadius, 1.0f, 16.0f, "%.0f", "HdrLocalRadius");

        Slider(i18n::Tr3("AutoHDR strength", "自动 HDR 强度", "オート HDR 強度"),
               &g_settings.autoHdrStrength, 0.0f, 1.0f, "%.2f", "AutoHdrStrength");
        Slider(i18n::Tr3("AutoHDR target", "自动 HDR 目标亮度", "オート HDR ターゲット"),
               &g_settings.autoHdrTarget, 0.10f, 0.30f, "%.2f", "AutoHdrTarget");
        Slider(i18n::Tr3("HDR boost (SDR -> HDR)", "HDR 提升（SDR -> HDR）", "HDR ブースト（SDR -> HDR）"),
               &g_settings.hdrBoost, 1.0f, 4.0f, "%.2f", "HdrBoost");
        Slider(i18n::Tr3("Gamut mapping", "色域映射", "色域マッピング"),
               &g_settings.gamutMap, 0.0f, 1.0f, "%.2f", "GamutMap");
        Slider(i18n::Tr3("HDR gamut expansion", "HDR 色域扩展", "HDR 色域拡張"),
               &g_settings.gamutExpand, 0.0f, 1.0f, "%.2f", "GamutExpand");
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
        ImGui::TextDisabled("%s", modeNote);

        const auto hc = hooks::HdrContainer();
        if (hc.valid) {
            ImGui::TextDisabled("%s: %s | %s: %s", i18n::Tr3("Pipeline", "管线", "パイプライン"),
                                hc.scRgb ? i18n::Tr3("scRGB", "scRGB", "scRGB")
                                         : (hc.pq ? i18n::Tr3("HDR10 PQ", "HDR10 PQ", "HDR10 PQ")
                                                  : (hc.tenBit ? i18n::Tr3("SDR (10-bit container)", "SDR（10 位容器）",
                                                                "SDR（10bit コンテナ）")
                                                               : i18n::Tr3("SDR (8-bit)", "SDR（8 位）", "SDR（8bit）"))),
                                i18n::Tr3("container", "容器", "コンテナ"),
                                hc.known ? i18n::Tr3("declared", "已声明", "宣言済み")
                                         : i18n::Tr3("not declared", "未声明", "未宣言"));
            if ((g_settings.hdrMode == 1 || g_settings.hdrMode == 2) && !hc.pq && !hc.scRgb) {
                ImGui::TextColored(ImVec4(1.0f, 0.70f, 0.20f, 1.0f), "%s",
                                   i18n::Tr3("HDR output is not available for this swap chain; using SDR.",
                                             "此交换链无法使用 HDR 输出，当前已回退到 SDR。",
                                             "このスワップチェーンでは HDR 出力を利用できないため、SDR にフォールバックしています。"));
            }
        }

        if (showHdrTuning) {
        static float curvePreview[64];
        curve_preview::Build(curvePreview, 64, g_settings.toneCurve, g_settings.curveStrength);
        ImGui::PlotLines(i18n::Tr3("Tone curve preview", "色调曲线预览", "トーンカーブプレビュー"),
                         curvePreview, 64, 0, nullptr, 0.0f, 1.0f, ImVec2(0, 72));

        if (ImGui::Checkbox(i18n::Tr3("HDR luminance histogram", "HDR 亮度直方图", "HDR 輝度ヒストグラム"),
                            &g_settings.hdrHistogram))
            settings::SetBool("HdrHistogram", g_settings.hdrHistogram);
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("%s", i18n::Tr3(
                "Reads back a 64x64 sample of the final frame about once per second while this menu is open and plots -10..+6 stops around paper white.",
                "每秒左右回读最终画面的 64x64 采样，显示纸白附近 -10..+6 档的分布。",
                "最終フレームの 64x64 サンプルを約1秒ごとに読み戻し、ペーパーホワイト基準 -10..+6 段の分布を表示します。"));
        if (g_settings.hdrHistogram) {
            static float bins[cfx::histogram::kBins];
            if (cfx::histogram::Get(bins, cfx::histogram::kBins)) {
                float maxv = 1.0f;
                for (float v : bins)
                    maxv = v > maxv ? v : maxv;
                ImGui::PlotHistogram("##hdrhist", bins, cfx::histogram::kBins, 0, nullptr, 0.0f, maxv,
                                     ImVec2(0, 80));
            } else {
                ImGui::TextDisabled("%s", i18n::Tr3("Histogram: waiting for a filtered frame.",
                                                   "直方图：等待滤镜帧。", "ヒストグラム：フィルター済みフレーム待ち。"));
            }
        }

        const auto& dinfo = display_info::Get();
        char dbuf[256];
        if (dinfo.valid) {
            snprintf(dbuf, sizeof(dbuf), "%s: %s | HDR=%d | Peak=%.0f | SDR white=%.0f | Full=%.0f",
                     i18n::Tr3("Display", "显示器", "ディスプレイ"),
                     dinfo.name[0] ? dinfo.name : "?",
                     dinfo.hdrEnabled ? 1 : 0, dinfo.maxLuminance, dinfo.sdrWhiteNits,
                     dinfo.maxFullFrameLuminance);
            ImGui::TextDisabled("%s", dbuf);
            if (ImGui::Button(i18n::Tr3("Use display SDR white", "使用显示器 SDR 白", "表示の SDR 白を使用"))) {
                g_settings.hdrPaperWhite = dinfo.sdrWhiteNits > 50.0f ? dinfo.sdrWhiteNits : 203.0f;
                settings::SetFloat("HdrPaperWhite", g_settings.hdrPaperWhite);
            }
            ImGui::SameLine();
            const char* hdrLabel = dinfo.hdrEnabled
                                       ? i18n::Tr3("Disable Windows HDR", "关闭 Windows HDR", "Windows HDR を無効化")
                                       : i18n::Tr3("Enable Windows HDR", "开启 Windows HDR", "Windows HDR を有効化");
            if (ImGui::Button(hdrLabel)) {
                IDXGISwapChain* sc = hooks::ActiveSwapChain();
                if (sc) {
                    display_info::SetHdrEnabled(sc, !dinfo.hdrEnabled);
                    snprintf(g_lutStatus, sizeof(g_lutStatus), "%s",
                             i18n::Tr3("Display HDR state changed. Restart the game if the image does not update.",
                                       "已切换显示器 HDR 状态。若画面未更新，请重启游戏。",
                                       "表示の HDR 状態を変更しました。画面が更新されない場合はゲームを再起動してください。"));
                }
            }
        } else {
            ImGui::TextDisabled("%s", i18n::Tr3("Display info: waiting for the first filtered frame.",
                                                "显示器信息：等待首帧滤镜画面。",
                                                "表示情報：最初のフィルター済みフレームを待っています。"));
        }
        } else {
            ImGui::TextDisabled("%s", i18n::Tr3(
                "HDR tuning controls are shown only in HDR10 PQ or AutoHDR mode.",
                "HDR 细调参数仅在 HDR10 PQ 或自动 HDR 模式显示。",
                "HDR 詳細設定は HDR10 PQ またはオート HDR モードで表示されます。"));
        }
        }
    }

    if (ImGui::CollapsingHeader(i18n::Tr(Key::PresetSection), ImGuiTreeNodeFlags_None)) {
        const char* presetNames[kPresetCount];
        for (int i = 0; i < kPresetCount; ++i)
            presetNames[i] = i18n::Tr(kPresets[i].name);
        if (ImGui::Combo("##preset", &g_presetSel, presetNames, kPresetCount)) {
            if (g_presetSel >= 0 && g_presetSel < kPresetCount)
                ApplyPreset(kPresets[g_presetSel]);
        }
        ImGui::TextDisabled("%s", i18n::Tr(Key::PresetTooltip));
        ImGui::TextDisabled("%s", i18n::Tr3("Hold comparison key (default F10)",
                                            "按住对比键查看原画（默认 F10）", "F10 を押している間はフィルター前後を比較"));
        if (ImGui::Button(i18n::Tr3("Save current as Custom", "保存为自定义预设",
                                    "現在の設定をカスタムに保存"))) {
            filter::SaveCustomPreset();
            SetStatus(i18n::Tr3("Saved to Custom", "已保存到自定义预设", "カスタムに保存しました"));
        }

        ImGui::Separator();
        ImGui::TextDisabled("%s", i18n::Tr3("Style presets (RenoDX-style)", "风格预设（RenoDX 风格）",
                                            "スタイルプリセット（RenoDX 風）"));
        if (ImGui::Button(i18n::Tr3("Original", "原版", "オリジナル")))
            filter::ApplyStylePreset(filter::StylePreset::Original);
        ImGui::SameLine();
        if (ImGui::Button(i18n::Tr3("Enhanced", "增强", "強化")))
            filter::ApplyStylePreset(filter::StylePreset::Enhanced);
        ImGui::SameLine();
        if (ImGui::Button(i18n::Tr3("HDR style", "HDR 风格", "HDR スタイル")))
            filter::ApplyStylePreset(filter::StylePreset::HdrStyle);

        ImGui::SameLine();
        if (ImGui::Button(i18n::Tr3("Anime", "动漫", "アニメ")))
            filter::ApplyStylePreset(filter::StylePreset::Anime);
        ImGui::SameLine();
        if (ImGui::Button(i18n::Tr3("Performance", "性能", "パフォーマンス")))
            filter::ApplyStylePreset(filter::StylePreset::Performance);
        ImGui::TextDisabled("%s", i18n::Tr3(
            "Original bypasses the filter. Enhanced keeps the game's HDR mode. HDR style forces HDR10 PQ + AutoHDR.",
            "原版绕过滤镜；增强保持游戏原 HDR 模式；HDR 风格强制 HDR10 PQ + 自动 HDR。",
            "オリジナルはフィルターを迂回します。強化はゲームの HDR モードを維持します。"
            "HDR スタイルは HDR10 PQ + オート HDR を強制します。"));

        ImGui::Separator();
        ImGui::TextDisabled("%s", i18n::Tr3("Global user presets", "全局用户预设", "グローバルユーザープリセット"));
        preset_store::LoadAll();
        const int userCount = preset_store::Count();
        if (userCount > 0) {
            static std::vector<const char*> names;
            names.clear();
            if (names.capacity() < static_cast<size_t>(userCount))
                names.reserve(static_cast<size_t>(userCount));
            for (int i = 0; i < userCount; ++i) {
                const auto* e = preset_store::Get(i);
                names.push_back(e ? e->name.c_str() : "?");
            }
            if (g_userPresetSel < 0 || g_userPresetSel >= userCount)
                g_userPresetSel = 0;
            if (ImGui::Combo("##userpreset", &g_userPresetSel, names.data(), userCount)) {
                const auto* e = preset_store::Get(g_userPresetSel);
                if (e)
                    snprintf(g_userPresetName, sizeof(g_userPresetName), "%s", e->name.c_str());
            }
            if (ImGui::Button(i18n::Tr3("Load user preset", "加载用户预设", "ユーザープリセットを読む"))) {
                const auto* e = preset_store::Get(g_userPresetSel);
                if (e) {
                    ApplyPreset(e->values);
                    if (g_settings.autoApplyPreset)
                        settings::SetGameString("Preset", e->name.c_str());
                    snprintf(g_lutStatus, sizeof(g_lutStatus), "%s%s",
                             i18n::Tr3("Loaded: ", "已加载：", "読み込み："), e->name.c_str());
                }
            }
            ImGui::SameLine();
            if (ImGui::Button(i18n::Tr3("Delete##UserPreset", "删除##UserPreset", "削除##UserPreset"))) {
                if (preset_store::Delete(g_userPresetSel)) {
                    g_userPresetSel = 0;
                    snprintf(g_lutStatus, sizeof(g_lutStatus), "%s",
                             i18n::Tr3("User preset deleted.", "用户预设已删除。", "ユーザープリセットを削除しました。"));
                }
            }
        } else {
            ImGui::TextDisabled("%s", i18n::Tr3("No user presets yet.", "还没有用户预设。", "ユーザープリセットはまだありません。"));
        }
        ImGui::InputText(i18n::Tr3("Preset name", "预设名称", "プリセット名"),
                         g_userPresetName, sizeof(g_userPresetName));
        if (ImGui::Button(i18n::Tr3("Save current as user preset", "保存为全局用户预设",
                                    "グローバルユーザープリセットとして保存"))) {
            Preset captured;
            filter::CapturePreset(captured);
            if (preset_store::Save(g_userPresetName, captured)) {
                g_userPresetSel = preset_store::Find(g_userPresetName);
                if (g_settings.autoApplyPreset)
                    settings::SetGameString("Preset", g_userPresetName);
                snprintf(g_lutStatus, sizeof(g_lutStatus), "%s%s",
                         i18n::Tr3("Saved: ", "已保存：", "保存："), g_userPresetName);
            } else {
                snprintf(g_lutStatus, sizeof(g_lutStatus), "%s",
                         i18n::Tr3("Enter a preset name first.", "请先输入预设名称。", "先にプリセット名を入力してください。"));
            }
        }
        if (ImGui::Checkbox(i18n::Tr3("Auto-apply for this game", "本游戏自动应用", "このゲームで自動適用"),
                            &g_settings.autoApplyPreset)) {
            settings::SetBool("AutoApplyPreset", g_settings.autoApplyPreset);
            if (g_settings.autoApplyPreset && g_userPresetName[0])
                settings::SetGameString("Preset", g_userPresetName);
        }
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("%s", i18n::Tr3(
                "Stores the selected user preset name in CameraFilters.ini [Games] and applies it at launch.",
                "把当前用户预设名写入 CameraFilters.ini 的 [Games]，启动时自动应用。",
                "選択中のユーザープリセット名を CameraFilters.ini の [Games] に保存し、起動時に適用します。"));
        ImGui::TextDisabled("%s", preset_store::PathUtf8());
    }

    // Image quality boost ------------------------------------------------------
    if (ImGui::CollapsingHeader(i18n::Tr3("Image quality boost", "画面质感提升", "画質ブースト"),
                                ImGuiTreeNodeFlags_None)) {
        const char* quality[] = {
            i18n::Tr3("Off", "关闭", "オフ"),
            i18n::Tr3("Performance", "性能", "パフォーマンス"),
            i18n::Tr3("Balanced", "平衡", "バランス"),
            i18n::Tr3("Quality", "质量", "品質"),
        };
        int q = g_settings.imageQuality;
        if (q < 0 || q > 3)
            q = 0;
        if (ImGui::Combo(i18n::Tr3("Quality preset##ImageQuality", "质感档位##ImageQuality", "画質プリセット##ImageQuality"),
                         &q, quality, 4)) {
            g_settings.imageQuality = q;
            settings::SetInt("ImageQuality", q);
        }
        ImGui::TextDisabled("%s", i18n::Tr3(
            "Raises effect minimums without overwriting your sliders. Performance = CAS + deband; "
            "Balanced adds light bloom/grain/vignette; Quality adds wider bloom, halation/anamorphic glow and gamut expansion.",
            "在不覆盖你滑块的前提下提高效果下限。性能 = CAS + 去色带；平衡增加轻量泛光/颗粒/暗角；"
            "质量增加更宽泛光、光晕/变形光条和色域扩展。",
            "スライダーを上書きせずに効果の下限を上げます。パフォーマンス = CAS + デバンド、"
            "バランスは軽いブルーム/グレイン/ビネット、品質は広いブルーム/ハレーション/アナモルフィック/色域拡張を追加。"));
    }

    // Color ----------------------------------------------------------------
    if (ImGui::CollapsingHeader(i18n::Tr(Key::ColorSection), ImGuiTreeNodeFlags_None)) {
        Slider(i18n::Tr(Key::Exposure), &g_settings.exposure, -3.0f, 3.0f, "%.2f", "Exposure");
        if (ImGui::Checkbox(i18n::Tr3("Auto exposure (histogram)", "自动曝光（直方图）", "自動露出（ヒストグラム）"),
                            &g_settings.autoExposure))
            settings::SetBool("AutoExposure", g_settings.autoExposure);
        if (g_settings.autoExposure) {
            Slider(i18n::Tr3("Auto exposure strength", "自动曝光强度", "自動露出の強さ"),
                   &g_settings.autoExposureStrength, 0.0f, 1.0f, "%.2f", "AutoExposureStrength");
            Slider(i18n::Tr3("Auto exposure target", "自动曝光目标", "自動露出ターゲット"),
                   &g_settings.autoExposureTarget, 0.05f, 0.50f, "%.2f", "AutoExposureTarget");
            ImGui::TextDisabled("%s", i18n::Tr3(
                "Uses the histogram readback every 60 frames; smooths over ~0.5 s. Manual Exposure adds on top.",
                "每 60 帧读取一次直方图，约 0.5 秒平滑。手动 Exposure 会叠加。",
                "60 フレームごとのヒストグラムを使用し、約 0.5 秒で平滑化します。手動 Exposure は加算されます。"));
        }
        Slider(i18n::Tr(Key::Temperature), &g_settings.temperature, -1.0f, 1.0f, "%.2f", "Temperature");
        if (ImGui::SliderInt(i18n::Tr3("White balance (K, 0 = off)", "白平衡 (K, 0 = 关闭)", "ホワイトバランス (K, 0 = オフ)"),
                             &g_settings.colorTempK, 0, 15000))
            settings::SetInt("ColorTempK", g_settings.colorTempK);
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("%s", i18n::Tr3(
                "Kelvin white balance. 0 uses the Temperature slider; 6500 K is neutral.",
                "Kelvin 白平衡。0 使用 Temperature 滑块；6500 K 为中性。",
                "ケルビン白平衡。0 は Temperature スライダーを使用し、6500 K がニュートラルです。"));
        Slider(i18n::Tr(Key::Tint), &g_settings.tint, -1.0f, 1.0f, "%.2f", "Tint");
        Slider(i18n::Tr(Key::Brightness), &g_settings.brightness, -1.0f, 1.0f, "%.2f", "Brightness");
        Slider(i18n::Tr(Key::Contrast), &g_settings.contrast, 0.0f, 2.0f, "%.2f", "Contrast");
        Slider(i18n::Tr(Key::Saturation), &g_settings.saturation, 0.0f, 2.0f, "%.2f", "Saturation");
        Slider(i18n::Tr(Key::Gamma), &g_settings.gamma, 0.5f, 2.0f, "%.2f", "Gamma");
    }

    // RenoDX-inspired grading ------------------------------------------------
    if (ImGui::CollapsingHeader(i18n::Tr3("RenoDX-style grading", "RenoDX 风格调色", "RenoDX 風の色調整"),
                                ImGuiTreeNodeFlags_None)) {
        const char* curves[] = {
            i18n::Tr3("Off", "关闭", "オフ"),
            "ACES", "Reinhard", "Filmic",
            "RenoDRT", "DICE", "Frostbite",
            i18n::Tr3("Neutral", "中性", "ニュートラル"),
            i18n::Tr3("RenoDRT Full", "RenoDRT 完整", "RenoDRT フル"),
        };
        int curve = g_settings.toneCurve;
        if (curve < 0 || curve > 8)
            curve = 0;
        if (ImGui::Combo(i18n::Tr3("Tone curve / mapper", "色调曲线 / 映射", "トーンカーブ / マッパー"),
                         &curve, curves, 9)) {
            g_settings.toneCurve = curve;
            settings::SetInt("ToneCurve", curve);
        }
        Slider(i18n::Tr3("Curve strength", "曲线强度", "カーブ強度"),
               &g_settings.curveStrength, 0.0f, 1.0f, "%.2f", "CurveStrength");
        Slider(i18n::Tr3("Highlights", "高光", "ハイライト"),
               &g_settings.highlights, -1.0f, 1.0f, "%.2f", "Highlights");
        Slider(i18n::Tr3("Shadows", "阴影", "シャドウ"),
               &g_settings.shadows, -1.0f, 1.0f, "%.2f", "Shadows");
        Slider(i18n::Tr3("Midtone contrast", "中间调对比", "中間調コントラスト"),
               &g_settings.midtoneContrast, 0.5f, 1.5f, "%.2f", "MidtoneContrast");
        Slider(i18n::Tr3("Hue shift", "色相偏移", "色相シフト"),
               &g_settings.hueShift, -1.0f, 1.0f, "%.2f", "HueShift");
        if (g_settings.toneCurve == 8) {
            Slider(i18n::Tr3("RenoDRT mid grey", "RenoDRT 中灰", "RenoDRT ミドルグレー"),
                   &g_settings.renoDrtMidGray, 0.05f, 0.35f, "%.3f", "RenoDrtMidGray");
            Slider(i18n::Tr3("RenoDRT dechroma", "RenoDRT 去色", "RenoDRT 脱彩度"),
                   &g_settings.renoDrtDechroma, 0.0f, 1.0f, "%.2f", "RenoDrtDechroma");
            Slider(i18n::Tr3("RenoDRT flare", "RenoDRT 光晕", "RenoDRT フレア"),
                   &g_settings.renoDrtFlare, 0.0f, 0.3f, "%.3f", "RenoDrtFlare");
            Slider(i18n::Tr3("RenoDRT hue correction", "RenoDRT 色相修正", "RenoDRT 色相補正"),
                   &g_settings.renoDrtHueCorrection, 0.0f, 1.0f, "%.2f", "RenoDrtHueCorrection");
            Slider(i18n::Tr3("RenoDRT white clip (0 = auto)", "RenoDRT 白点裁剪 (0 = 自动)",
                             "RenoDRT ホワイトクリップ (0 = 自動)"),
                   &g_settings.renoDrtWhiteClip, 0.0f, 16.0f, "%.2f", "RenoDrtWhiteClip");
            const char* scaling[] = { i18n::Tr3("Luminance", "亮度", "輝度"),
                                      i18n::Tr3("Per channel", "逐通道", "チャンネル別") };
            int sc = g_settings.renoDrtScaling;
            if (sc < 0 || sc > 1)
                sc = 0;
            if (ImGui::Combo(i18n::Tr3("RenoDRT scaling", "RenoDRT 缩放", "RenoDRT スケーリング"),
                             &sc, scaling, 2)) {
                g_settings.renoDrtScaling = sc;
                settings::SetInt("RenoDrtScaling", sc);
            }
            const char* toneMaps[] = { "Hermite", "Daniele", "Neutwo" };
            int tm = g_settings.renoDrtToneMap;
            if (tm < 0 || tm > 2)
                tm = 0;
            if (ImGui::Combo(i18n::Tr3("RenoDRT tone map", "RenoDRT 色调映射", "RenoDRT トーンマップ"),
                             &tm, toneMaps, 3)) {
                g_settings.renoDrtToneMap = tm;
                settings::SetInt("RenoDrtToneMap", tm);
            }
            const char* hueMethods[] = { "OkLab", "ICtCp" };
            int hm = g_settings.renoDrtHueMethod;
            if (hm < 0 || hm > 1)
                hm = 0;
            if (ImGui::Combo(i18n::Tr3("RenoDRT hue space", "RenoDRT 色相空间", "RenoDRT 色相空間"),
                             &hm, hueMethods, 2)) {
                g_settings.renoDrtHueMethod = hm;
                settings::SetInt("RenoDrtHueMethod", hm);
            }
        }
        ImGui::TextDisabled("%s", i18n::Tr3(
            "Neutral values reproduce the original CameraFilters grade. RenoDRT / DICE / Frostbite are creative tone curves.",
            "中性值等同原 CameraFilters 调色。RenoDRT / DICE / Frostbite 是创意色调曲线。",
            "ニュートラル値は元の CameraFilters 調色と同じです。RenoDRT / DICE / Frostbite はクリエイティブなトーンカーブです。"));
    }

    // Sharpen ----------------------------------------------------------------
    if (ImGui::CollapsingHeader(i18n::Tr(Key::SharpenSection), ImGuiTreeNodeFlags_None)) {
        Slider(i18n::Tr(Key::SharpenAmount), &g_settings.sharpenAmount, 0.0f, 5.0f, "%.2f", "SharpenAmount");
        Slider(i18n::Tr(Key::SharpenRadius), &g_settings.sharpenRadius, 0.5f, 3.0f, "%.1f", "SharpenRadius");
        ImGui::TextDisabled("%s", i18n::Tr(Key::SharpenTooltip));
    }

    // Vignette ----------------------------------------------------------------
    if (ImGui::CollapsingHeader(i18n::Tr(Key::VignetteSection), ImGuiTreeNodeFlags_None)) {
        Slider(i18n::Tr(Key::VignetteStrength), &g_settings.vignetteStrength, 0.0f, 1.0f, "%.2f", "VignetteStrength");
        Slider(i18n::Tr(Key::VignetteRadius), &g_settings.vignetteRadius, 0.2f, 1.5f, "%.2f", "VignetteRadius");
        ImGui::ColorEdit3(i18n::Tr(Key::VignetteColor), g_settings.vignetteColor);
        if (ImGui::IsItemDeactivatedAfterEdit()) {
            settings::SetFloat("VignetteR", g_settings.vignetteColor[0]);
            settings::SetFloat("VignetteG", g_settings.vignetteColor[1]);
            settings::SetFloat("VignetteB", g_settings.vignetteColor[2]);
        }
    }

    // Grain --------------------------------------------------------------------
    if (ImGui::CollapsingHeader(i18n::Tr(Key::GrainSection), ImGuiTreeNodeFlags_None)) {
        Slider(i18n::Tr(Key::GrainAmount), &g_settings.grainAmount, 0.0f, 0.5f, "%.3f", "GrainAmount");
        if (ImGui::Checkbox(i18n::Tr3("Film grain model", "胶片颗粒模型", "フィルムグレインモデル"),
                            &g_settings.grainFilm))
            settings::SetBool("GrainFilm", g_settings.grainFilm);
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("%s", i18n::Tr3(
                "RenoDX-style density-weighted, coloured grain that fades in highlights.",
                "RenoDX 风格：按密度加权、带颜色，并在高光中减弱。",
                "RenoDX 風：濃度で重み付けし、色付きで、ハイライトでは弱まります。"));
        ImGui::TextDisabled("%s", i18n::Tr(Key::GrainTooltip));
    }

    // Bloom ---------------------------------------------------------------------
    if (ImGui::CollapsingHeader(i18n::Tr(Key::BloomSection), ImGuiTreeNodeFlags_None)) {
        bool b = g_settings.bloomEnabled;
        if (ImGui::Checkbox(i18n::Tr(Key::BloomEnable), &b)) {
            g_settings.bloomEnabled = b;
            settings::SetBool("BloomEnable", b);
        }
        Slider(i18n::Tr(Key::BloomThreshold), &g_settings.bloomThreshold, 0.5f, 3.0f, "%.2f", "BloomThreshold");
        Slider(i18n::Tr(Key::BloomIntensity), &g_settings.bloomIntensity, 0.0f, 1.5f, "%.2f", "BloomIntensity");
        Slider(i18n::Tr(Key::BloomRadius), &g_settings.bloomRadius, 0.5f, 3.0f, "%.2f", "BloomRadius");
        {
            const char* br[] = {
                i18n::Tr3("Half (1/2) - high quality", "半分辨率 (1/2) - 高质量", "半分 (1/2) - 高画質"),
                i18n::Tr3("Quarter (1/4) - balanced", "四分之一 (1/4) - 均衡", "1/4 - バランス"),
                i18n::Tr3("Eighth (1/8) - performance", "八分之一 (1/8) - 性能", "1/8 - パフォーマンス"),
            };
            int bi = g_settings.bloomDownscale == 4 ? 1 : (g_settings.bloomDownscale == 8 ? 2 : 0);
            if (ImGui::Combo(i18n::Tr3("Bloom resolution##BloomDownscale", "泛光分辨率##BloomDownscale",
                                        "ブルーム解像度##BloomDownscale"), &bi, br, 3)) {
                const int ds = bi == 1 ? 4 : (bi == 2 ? 8 : 2);
                g_settings.bloomDownscale = ds;
                settings::SetInt("BloomDownscale", ds);
            }
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("%s", i18n::Tr3(
                    "Working resolution of the bloom blur/composite. Quarter and eighth cut bloom bandwidth and pixel work 4x/16x.",
                    "泛光模糊/合成的工作分辨率。1/4 与 1/8 可把泛光带宽和像素开销降到 1/4、1/16。",
                    "ブルームの作業解像度。1/4 と 1/8 で帯域と画素負荷を 4 倍/16 倍削減します。"));
        }
        if (ImGui::Checkbox(i18n::Tr3("Compact R11G11B10 bloom targets", "R11G11B10 紧凑泛光目标",
                                       "R11G11B10 コンパクトブルーム"), &g_settings.bloomCompact))
            settings::SetBool("BloomCompact", g_settings.bloomCompact);
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("%s", i18n::Tr3(
                "Uses half the VRAM/bandwidth of RGBA16F for bloom when supported (no alpha or negative values needed).",
                "在支持时泛光目标改用 R11G11B10，显存/带宽为 RGBA16F 的一半（泛光不需要 alpha 或负值）。",
                "対応環境でブルームターゲットを R11G11B10 にし、VRAM/帯域を半分にします。"));
    }


    // Depth atmosphere ----------------------------------------------------------
    if (ImGui::CollapsingHeader(i18n::Tr3("Depth atmosphere", "景深氛围", "深度アトモスフィア"))) {
        if (ImGui::Checkbox(i18n::Tr3("Enable depth atmosphere (experimental)##DepthMaster",
                                      "启用景深氛围（实验性）##DepthMaster",
                                      "深度アトモスフィアを有効化（実験的）##DepthMaster"),
                            &g_settings.depthEnabled))
            settings::SetBool("DepthEnable", g_settings.depthEnabled);
        ImGui::TextDisabled("%s", i18n::Tr3(
            "Only works when the game exposes a sampleable scene depth: D3D11/D3D12, no MSAA, and "
            "the depth view must be created after the plugin loads. UE5 titles such as NTE usually "
            "work; Vulkan, MSAA and games that hide their depth do not. The status line below must "
            "show a resolution; \"no scene depth view\" means the game is not supported.",
            "仅当游戏向 D3D11/D3D12 暴露可采样的场景深度时可用：不能用 MSAA，且深度视图必须在插件加载后创建。"
            "UE5 游戏（如异环）通常可用；Vulkan、MSAA、以及不暴露深度的游戏不可用。"
            "下面状态行必须显示分辨率；显示 no scene depth view 就表示当前游戏不支持。",
            "ゲームが D3D11/D3D12 でサンプリング可能なシーン深度を公開している場合のみ動作します。"
            "MSAA 不可、深度ビューはプラグイン読み込み後に作成される必要があります。"
            "UE5 のゲーム（NTE など）は通常動作します。Vulkan、MSAA、深度を隠すゲームでは動作しません。"
            "下の状態行に解像度が表示される必要があります。no scene depth view は未対応を意味します。"));
        if (!g_settings.depthEnabled) {
            ImGui::TextDisabled("%s", cfx::depth::Status());
        } else {
        ImGui::TextDisabled("%s", i18n::Tr3(
            "Distances are in metres.",
            "距离单位为米。",
            "距離の単位はメートルです。"));
        Slider(i18n::Tr3("Near plane", "近裁剪面", "ニアプレーン"),
               &g_settings.depthNear, 0.01f, 1.0f, "%.2f", "DepthNear");
        Slider(i18n::Tr3("Far plane (0 = infinite)", "远裁剪面（0 = 无限远）", "ファープレーン（0 = 無限）"),
               &g_settings.depthFar, 0.0f, 5000.0f, "%.0f", "DepthFar");
        if (ImGui::Checkbox(i18n::Tr3("Depth is reversed-Z (UE5)", "深度为反向 Z（UE5）",
                                      "深度は逆 Z（UE5）"), &g_settings.depthReversed))
            settings::SetBool("DepthReversed", g_settings.depthReversed);

        Slider(i18n::Tr3("Depth fog", "深度雾", "深度フォグ"),
               &g_settings.depthFog, 0.0f, 1.0f, "%.2f", "DepthFog");
        Slider(i18n::Tr3("Fog start (m)", "雾起点（米）", "フォグ開始（m）"),
               &g_settings.depthFogStart, 0.0f, 500.0f, "%.1f", "DepthFogStart");
        Slider(i18n::Tr3("Fog end (m)", "雾终点（米）", "フォグ終了（m）"),
               &g_settings.depthFogEnd, 0.1f, 2000.0f, "%.1f", "DepthFogEnd");
        Slider(i18n::Tr3("Sky tint", "天空染色", "空の色付け"),
               &g_settings.depthSkyTint, 0.0f, 1.0f, "%.2f", "DepthSkyTint");
        if (ImGui::Checkbox(i18n::Tr3("Depth of field", "深度景深", "深度被写界深度"),
                            &g_settings.depthDofEnabled))
            settings::SetBool("DepthDof", g_settings.depthDofEnabled);
        if (g_settings.depthDofEnabled) {
            Slider(i18n::Tr3("Focus distance (m)", "对焦距离（米）", "フォーカス距離（m）"),
                   &g_settings.depthFocus, 0.05f, 100000.0f, "%.1f", "DepthFocus");
            Slider(i18n::Tr3("In-focus range (m)", "清晰范围（米）", "合焦範囲（m）"),
                   &g_settings.depthRange, 0.01f, 100000.0f, "%.1f", "DepthRange");
            Slider(i18n::Tr3("Max blur (pixels)", "最大模糊（像素）", "最大ぼかし（px）"),
                   &g_settings.depthBlur, 0.0f, 16.0f, "%.1f", "DepthBlur");
            ImGui::TextDisabled("%s", i18n::Tr3(
                "Background-only blur: anything in front of the focus distance stays sharp.",
                "只模糊背景：比对焦距离更近的东西保持清晰。",
                "背景のみぼかします。フォーカス距離より手前はシャープなままです。"));
        }
        ImGui::TextDisabled("%s", cfx::depth::Status());
        }
    }


    // Depth of field -------------------------------------------------------------
    if (ImGui::CollapsingHeader(i18n::Tr(Key::DofSection), ImGuiTreeNodeFlags_None)) {
        bool b = g_settings.dofEnabled;
        if (ImGui::Checkbox(i18n::Tr(Key::DofEnable), &b)) {
            g_settings.dofEnabled = b;
            settings::SetBool("DofEnable", b);
        }
        Slider(i18n::Tr(Key::DofStrength), &g_settings.dofStrength, 0.0f, 1.0f, "%.2f", "DofStrength");
        Slider(i18n::Tr(Key::DofFocusX), &g_settings.dofFocusX, 0.0f, 1.0f, "%.2f", "DofFocusX");
        Slider(i18n::Tr(Key::DofFocusY), &g_settings.dofFocusY, 0.0f, 1.0f, "%.2f", "DofFocusY");
        Slider(i18n::Tr(Key::DofFocusRadius), &g_settings.dofFocusRadius, 0.02f, 0.8f, "%.2f", "DofFocusRadius");
        Slider(i18n::Tr(Key::DofBlurScale), &g_settings.dofBlurScale, 0.2f, 4.0f, "%.2f", "DofBlurScale");
        ImGui::TextDisabled("%s", i18n::Tr(Key::DofTooltip));
    }

    // HDR10 (PQ) tone mapping -------------------------------------------------
    // UI / HUD --------------------------------------------------------------------
    if (ImGui::CollapsingHeader(i18n::Tr3("UI / HUD", "界面 / HUD", "UI / HUD"),
                                ImGuiTreeNodeFlags_None)) {
        if (ImGui::Checkbox(i18n::Tr3("Protect HUD / UI", "保护 HUD / 界面", "HUD / UI を保護"),
                            &g_settings.hudProtectEnabled))
            settings::SetBool("HudProtectEnable", g_settings.hudProtectEnabled);
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("%s", i18n::Tr3(
                "Keeps text, icons and the edge HUD out of grading/sharpening/grain/vignette/DoF.",
                "让文字、图标和边缘 HUD 不参与调色、锐化、颗粒、暗角和景深。",
                "文字・アイコン・端の HUD を調色・シャープ・グレイン・ビネット・DoF から除外します。"));
        Slider(i18n::Tr3("HUD strength", "HUD 保护强度", "HUD 保護の強さ"),
               &g_settings.hudProtect, 0.0f, 1.0f, "%.2f", "HudProtect");
        Slider(i18n::Tr3("HUD edge band", "HUD 边缘带", "HUD エッジ帯"),
               &g_settings.hudMargin, 0.0f, 0.25f, "%.2f", "HudMargin");
        if (ImGui::Checkbox(i18n::Tr3("Edge HUD also skips the grade", "边缘 HUD 也跳过调色", "端の HUD も調色から除外"),
                            &g_settings.hudGradeEdges))
            settings::SetBool("HudGradeEdges", g_settings.hudGradeEdges);
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("%s", i18n::Tr3(
                "Off: no ungraded border. On: big flat HUD panels keep their colour, but a soft frame can show.",
                "关闭：没有未调色边框。开启：大块 HUD 面板保留原色，但可能出现一圈柔和边框。",
                "オフ：未調色の枠なし。オン：大きな HUD パネルは元の色を保ちますが、柔らかい枠が出ることがあります。"));
    }
    if (ImGui::Checkbox(i18n::Tr3("Half-rate HUD mask", "半分辨率 HUD 遮罩", "HUD マスクを半解像度で"),
                        &g_settings.hudHalfRes))
        settings::SetBool("HudHalfRes", g_settings.hudHalfRes);
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("%s", i18n::Tr3(
            "Samples the mask on a 2x texel grid: softer and less sensitive to single-pixel UI.",
            "以 2 倍像素间隔计算遮罩：更柔和，对单像素 UI 不敏感。",
            "2 倍のテクセル間隔でマスクを計算します。より滑らかで単一ピクセルの UI に敏感になりにくくなります。"));
    const char* debugViews[] = {
        i18n::Tr3("Off", "关闭", "オフ"),
        i18n::Tr3("HUD mask", "HUD 遮罩", "HUD マスク"),
        i18n::Tr3("False colour", "伪色曝光", "フォールスカラー"),
        i18n::Tr3("Depth", "深度", "深度"),
    };
    int debugView = g_settings.debugView;
    if (debugView < 0 || debugView > 3)
        debugView = 0;
    if (ImGui::Combo(i18n::Tr3("Debug view", "调试视图", "デバッグ表示"),
                     &debugView, debugViews, 4)) {
        g_settings.debugView = debugView;
        g_settings.hudDebug = debugView == 1; // legacy mirror
        settings::SetInt("DebugView", debugView);
        settings::SetBool("HudDebug", g_settings.hudDebug);
    }
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("%s", i18n::Tr3(
            "HUD mask: red = text/icon, green = spatial, blue = edge. False colour maps log luminance. Depth shows linear scene depth (white = near, black = 100 m, blue = sky, magenta = no depth).",
            "HUD 遮罩：红 = 文字/图标，绿 = 空间，蓝 = 边缘带。伪色显示对数亮度。深度显示线性场景深度（白 = 近，黑 = 100 米，蓝 = 天空，洋红 = 无深度）。",
            "HUD マスク：赤 = テキスト/アイコン、緑 = 空間、青 = エッジ。フォールスカラーは対数輝度。深度は線形深度（白 = 近、黒 = 100m、青 = 空、マゼンタ = 深度なし）。"));

    // LUT -------------------------------------------------------------------------
    if (ImGui::CollapsingHeader(i18n::Tr(Key::LutSection), ImGuiTreeNodeFlags_None)) {
        ImGui::InputText(i18n::Tr(Key::LutPath), g_settings.lutPath, sizeof(g_settings.lutPath));
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("%s", i18n::Tr(Key::LutTooltip));
        if (ImGui::IsItemDeactivatedAfterEdit())
            ReloadLut();
        if (ImGui::Button(i18n::Tr(Key::LutReload)))
            ReloadLut();
        ImGui::SameLine();
        if (ImGui::Button(i18n::Tr(Key::LutClear))) {
            g_settings.lutPath[0] = '\0';
            ReloadLut();
        }
        const char* interpModes[] = {
            i18n::Tr3("Trilinear (original)", "三线性（原方案）", "トライリニア（元）"),
            i18n::Tr3("Tetrahedral (RenoDX)", "四面体（RenoDX）", "テトラヘドラル（RenoDX）"),
        };
        int interp = g_settings.lutInterp;
        if (interp < 0 || interp > 1)
            interp = 1;
        if (ImGui::Combo(i18n::Tr3("LUT interpolation", "LUT 插值", "LUT 補間"),
                         &interp, interpModes, 2)) {
            g_settings.lutInterp = interp;
            settings::SetInt("LutInterp", interp);
        }
        const char* lutSpaces[] = {
            i18n::Tr3("Container (original)", "容器空间（原方案）", "コンテナ（元）"),
            "sRGB", i18n::Tr3("Display linear (RenoDX)", "显示线性（RenoDX）", "表示リニア（RenoDX）"),
        };
        int space = g_settings.lutSpace;
        if (space < 0 || space > 2)
            space = 2;
        if (ImGui::Combo(i18n::Tr3("LUT colour space", "LUT 色彩空间", "LUT 色空間"),
                         &space, lutSpaces, 3)) {
            g_settings.lutSpace = space;
            settings::SetInt("LutSpace", space);
        }
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("%s", i18n::Tr3(
                "Display linear is the RenoDX-style default. For HDR LUTs that need headroom above paper white, use Container.",
                "显示线性是 RenoDX 风格默认值。需要保留纸白以上 HDR 余量的 LUT 请用容器空间。",
                "表示リニアは RenoDX 風の既定値です。ペーパーホワイト超えの HDR 余裕が必要な LUT はコンテナを使ってください。"));
        Slider(i18n::Tr3("LUT strength", "LUT 强度", "LUT 強度"),
               &g_settings.lutStrength, 0.0f, 1.0f, "%.2f", "LutStrength");
        Slider(i18n::Tr3("LUT brightness", "LUT 亮度", "LUT 明るさ"),
               &g_settings.lutBrightness, 0.0f, 2.0f, "%.2f", "LutBrightness");
        ImGui::TextDisabled("%s", g_lutStatus);
    }

    // Other --------------------------------------------------------------------------
    if (ImGui::CollapsingHeader(i18n::Tr(Key::OtherSection), ImGuiTreeNodeFlags_None)) {
        if (ImGui::Button(i18n::Tr(Key::SaveSettings))) {
            filter::SaveSettingsToIni();
            snprintf(g_lutStatus, sizeof(g_lutStatus), "%s", i18n::Tr(Key::SaveDone));
        }
        ImGui::SameLine();
        if (ImGui::Button(i18n::Tr(Key::ResetDefaults))) {
            filter::ResetToDefaults();
            g_presetSel = 0;
            snprintf(g_lutStatus, sizeof(g_lutStatus), "%s", i18n::Tr(Key::ResetDone));
        }
        if (ImGui::Checkbox(i18n::Tr3("Adaptive quality (GPU timing)", "自适应画质（GPU 计时）",
                                      "適応画質（GPU タイミング）"), &g_settings.adaptiveQuality))
            settings::SetBool("AdaptiveQuality", g_settings.adaptiveQuality);
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("%s", i18n::Tr3(
                "Lowers the selected image-quality tier when the filter's own GPU time is over ~4 ms. Requires GPU timing; off by default.",
                "当滤镜自身 GPU 时间超过约 4 ms 时自动降低画面质感档位。需要 GPU 计时；默认关闭。",
                "フィルター自身の GPU 時間が約 4ms を超えると画質ティアを下げます。GPU タイミングが必要で、既定はオフです。"));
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
            if (ImGui::Combo("##GpuBudgetMode", &bm, budgets, 6)) {
                g_settings.gpuBudgetMode = bm;
                settings::SetInt("GpuBudgetMode", bm);
            }
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("%s", i18n::Tr3(
                    "Caps the filter's own GPU time. Over budget it degrades step by step: bloom 1/4 -> 1/8, HDR local radius, clarity/deband, then HUD text mask; base grade stays untouched. Needs GPU timing.",
                    "限制滤镜自身 GPU 耗时。超预算时依次降级：泛光 1/4 -> 1/8、局部 HDR 半径、清晰度/去色带、HUD 文字遮罩；基础调色保持不变。需要 GPU 计时。",
                    "フィルター自身の GPU 時間を上限内に抑えます。超過時はブルーム 1/4→1/8、ローカル HDR 半径、クラリティ/デバンド、HUD 文字マスクの順で段階的に下げます。GPU タイミングが必要です。"));
        }
        if (ImGui::Checkbox(i18n::Tr3("Force filter when neutral", "中性时也强制滤镜", "ニュートラルでもフィルター"),
                            &g_settings.forceFilter))
            settings::SetBool("ForceFilter", g_settings.forceFilter);
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("%s", i18n::Tr3(
                "Debug/testing only. Normally every-neutral settings bypass the filter with zero extra GPU passes.",
                "仅调试/测试。通常所有设置中性时会零开销直通，不执行滤镜。",
                "デバッグ/テスト用。通常は全設定ニュートラル時にゼロコストでパススルーします。"));
        {
            const char* fgItems[] = {
                i18n::Tr3("Auto (legacy rule)", "自动（沿用旧规则）", "自動（旧ルール）"),
                i18n::Tr3("Before FG - real frames only", "帧生成前 - 只处理真实帧", "FG 前 - 実フレームのみ"),
                i18n::Tr3("After FG - filter final output", "帧生成后 - 过滤最终输出", "FG 後 - 最終出力をフィルタ"),
            };
            int fm = g_settings.fgMode;
            if (fm < 0 || fm > 2)
                fm = 0;
            if (ImGui::Combo(i18n::Tr3("Frame-generation filtering##FgMode", "帧生成滤镜策略##FgMode",
                                        "フレーム生成フィルタ方針##FgMode"), &fm, fgItems, 3)) {
                g_settings.fgMode = fm;
                g_settings.filterFgOutput = (fm == 2);
                settings::SetInt("FgMode", fm);
                settings::SetBool("FilterFgOutput", g_settings.filterFgOutput);
            }
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("%s", i18n::Tr3(
                    "Before FG filters real frames once and lets generated frames inherit the look (lowest cost). After FG filters every final frame. Auto follows the legacy FilterFgOutput switch.",
                    "帧生成前只处理真实帧，生成帧继承画面（开销最低）；帧生成后处理每个最终输出帧；自动沿用旧的 FilterFgOutput 开关。",
                    "FG 前は実フレームのみを処理し生成フレームは見た目を継承（最低コスト）。FG 後は全最終フレームを処理。自動は旧 FilterFgOutput に従います。"));
        }
        if (ImGui::Checkbox(i18n::Tr3("Lightweight shader variants", "轻量着色器变体", "軽量シェーダーバリアント"),
                            &g_settings.lightweightShaders))
            settings::SetBool("LightweightShaders", g_settings.lightweightShaders);
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("%s", i18n::Tr3(
                "Compiles Color / Color+LUT / Detail / HDR single-pass variants with unused features removed (smaller, lower register pressure). Falls back to Full automatically.",
                "编译 Color / Color+LUT / Detail / HDR 单 Pass 变体，移除未使用的功能块（更小、寄存器压力更低），不满足条件时自动回退完整版。",
                "Color / Color+LUT / Detail / HDR の単一パス版を未使用機能を削って生成します（小型化・レジスタ負荷減）。条件外は Full に戻ります。"));
        {
            const char* bl[] = {
                i18n::Tr3("Baked 3D LUT: Off", "内部 3D LUT 烘焙：关闭", "ベイク 3D LUT：オフ"),
                "33^3 (fast)", "65^3 (high)",
            };
            int lm = g_settings.internalLutMode;
            if (lm < 0 || lm > 2)
                lm = 0;
            if (ImGui::Combo(i18n::Tr3("Bake static grade to 3D LUT##InternalLut", "静态调色烘焙为 3D LUT##InternalLut",
                                        "静的グレードを 3D LUT にベイク##InternalLut"), &lm, bl, 3)) {
                g_settings.internalLutMode = lm;
                settings::SetInt("InternalLutMode", lm);
            }
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("%s", i18n::Tr3(
                    "Bakes exposure/temperature/contrast/saturation/gamma/LGG/levels/midtone/hue into an internal 3D LUT sampled in one fetch. SDR inputs only; disabled while a user .cube LUT or auto exposure is active.",
                    "把曝光/色温/对比度/饱和度/Gamma/LGG/色阶/中间调/色相烘焙进内部 3D LUT，每像素一次采样代替多次 pow。仅 SDR 输入；使用外部 .cube LUT 或自动曝光时不启用。",
                    "露出/色温/コントラスト/彩度/ガンマ/LGG/レベル/中間調/色相を内部 3D LUT にベイクし 1 回のサンプルで置換。SDR 入力専用で、外部 .cube LUT や自動露出とは併用しません。"));
        }
        if (ImGui::Checkbox(i18n::Tr3("FP16 intermediate targets", "FP16 中间目标", "FP16 中間ターゲット"),
                            &g_settings.internalFp16))
            settings::SetBool("InternalFp16", g_settings.internalFp16);
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("%s", i18n::Tr3(
                "Uses R16G16B16A16_FLOAT for the graded/bloom targets. More precision for HDR/LUT; slightly more VRAM/bandwidth. Vulkan applies the change on resize/restart.",
                "调色/泛光中间目标改用 R16G16B16A16_FLOAT。HDR/LUT 精度更高，显存/带宽略增。Vulkan 在改分辨率/重启后生效。",
                "調色/ブルームの中間ターゲットを R16G16B16A16_FLOAT にします。HDR/LUT の精度が上がり、VRAM/帯域が少し増えます。Vulkan はリサイズ/再起動後に反映されます。"));

        if (ImGui::Checkbox(i18n::Tr3("Dump shaders on next launch", "下次启动导出着色器", "次回起動時にシェーダーを出力"),
                            &g_settings.shaderDump))
            settings::SetBool("ShaderDump", g_settings.shaderDump);
        if (ImGui::Checkbox(i18n::Tr3("Hot reload HLSL overrides", "热重载 HLSL 覆盖文件", "HLSL 上書きをホットリロード"),
                            &g_settings.shaderHotReload))
            settings::SetBool("ShaderHotReload", g_settings.shaderHotReload);
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("%s", i18n::Tr3(
                "D3D11/D3D12 only. Edit CameraFilters_shaders/hlsl/*.hlsl; Vulkan uses precompiled SPIR-V.",
                "仅 D3D11/D3D12。编辑 CameraFilters_shaders/hlsl/*.hlsl；Vulkan 使用预编译 SPIR-V。",
                "D3D11/D3D12 のみ。CameraFilters_shaders/hlsl/*.hlsl を編集してください。Vulkan はプリコンパイル済み SPIR-V を使用します。"));
        if (ImGui::Button(i18n::Tr3("Dump shaders now", "立即导出着色器", "今すぐシェーダーを出力"))) {
            shader_tools::DumpNow();
            snprintf(g_lutStatus, sizeof(g_lutStatus), "%s", i18n::Tr3("Shaders dumped.", "着色器已导出。",
                                                                      "シェーダーを出力しました。"));
        }
        ImGui::SameLine();
        if (ImGui::Button(i18n::Tr3("Reload shaders", "重新加载着色器", "シェーダーを再読み込み"))) {
            shader_tools::RequestReload();
            snprintf(g_lutStatus, sizeof(g_lutStatus), "%s", i18n::Tr3("Shader reload requested.", "已请求重新加载着色器。",
                                                                      "シェーダーの再読み込みを要求しました。"));
        }
        ImGui::TextDisabled("%s", shader_tools::Directory());

        // Status
        long hooked = hooks::HookedSwapChainCount();
        if (hooked > 0) {
            char buf[128];
            snprintf(buf, sizeof(buf), i18n::Tr(Key::StatusHooked), (int)hooked);
            ImGui::TextDisabled("%s", buf);
        } else {
            ImGui::TextDisabled("%s", i18n::Tr(Key::StatusNoSwapchain));
        }
        {
            char up[192];
            snprintf(up, sizeof(up), "%s: %s | %s: %s",
                     i18n::Tr3("Upscalers", "超分", "アップスケーラー"), hooks::UpscalerStatus(),
                     i18n::Tr3("FG output", "帧生成输出", "FG 出力"),
                     hooks::FrameGenerationActive() ? i18n::Tr3("active", "活动", "有効")
                                                    : i18n::Tr3("inactive", "未活动", "無効"));
            ImGui::TextDisabled("%s", up);
        }
        const char* apiName = "None";
        switch (g_activeBackend) {
        case RenderApi::D3D11:
            apiName = "D3D11";
            break;
        case RenderApi::D3D12:
            apiName = "D3D12";
            break;
        case RenderApi::Vulkan:
            apiName = "Vulkan";
            break;
        default:
            break;
        }
        ImGui::TextDisabled("%s: %s", i18n::Tr(Key::ApiLabel), apiName);
        ImGui::TextDisabled("%s", i18n::Tr3(
            "RenoDX engine shader replacements (Lumen/AO/GT-VBGI/material/RT shadows) need per-game hooks and are not part of this post-process.",
            "RenoDX 的引擎着色器替换（Lumen/AO/GT-VBGI/材质/光追阴影）需要逐游戏 Hook，不属于此外处理滤镜。",
            "RenoDX のエンジンシェーダー置換（Lumen/AO/GT-VBGI/マテリアル/RT シャドウ）はゲームごとの Hook が必要で、"
            "このポストプロセスには含まれません。"));
        ImGui::TextDisabled("INI: %s", settings::IniPath());

        if (ImGui::Checkbox(i18n::Tr3("GPU timing (D3D11/D3D12)", "GPU 计时 (D3D11/D3D12)",
                                     "GPU タイミング (D3D11/D3D12)"),
                            &g_settings.gpuTiming))
            settings::SetBool("GpuTiming", g_settings.gpuTiming);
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
            ImGui::TextDisabled("%s", gpu);
        }
    }

    DrawPerfPanel();
    ImGui::TextDisabled("%s", i18n::Tr(Key::MenuHint));
    ImGui::End();
    SyncCursor();
}

} // namespace

// ---------------------------------------------------------------------------
// Public API
// ---------------------------------------------------------------------------
namespace {

// Fallback: find a visible window of this process (for games that bypassed
// the create hooks and never gave us an HWND).
DWORD g_enumPid = 0;

BOOL CALLBACK EnumWindowsProc(HWND h, LPARAM l)
{
    DWORD p = 0;
    GetWindowThreadProcessId(h, &p);
    if (p == g_enumPid && IsWindowVisible(h)) {
        *reinterpret_cast<HWND*>(l) = h;
        return FALSE;
    }
    return TRUE;
}

HWND FindGameWindow()
{
    HWND found = nullptr;
    g_enumPid = GetCurrentProcessId();
    EnumWindows(&EnumWindowsProc, reinterpret_cast<LPARAM>(&found));
    return found;
}

} // namespace

void Init(void* window)
{
    if (!g_standaloneEnabled) {
        logg::Write("menu::Init skipped (standalone overlay disabled, OptiScaler owns the menu)");
        return;
    }
    if (g_initialized || !window) {
        logg::Write("menu::Init skipped (initialized=%d, hwnd=%p)", g_initialized ? 1 : 0, window);
        return;
    }
    g_hwnd = static_cast<HWND>(window);

    // OptiScaler may already own an ImGui context on this thread. Create ours,
    // set everything up, then hand the thread-local current context back.
    ImGuiContext* prevCtx = ImGui::GetCurrentContext();

    IMGUI_CHECKVERSION();
    g_ctx = ImGui::CreateContext();
    ImGui::SetCurrentContext(g_ctx);
    ImGui::StyleColorsDark();
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr; // no imgui.ini clutter in the game folder
    io.LogFilename = nullptr;
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    SetupFonts();
    logg::Write("menu: fonts ready (CJK %s)", g_standaloneCjk ? "on" : "off");

    if (!ImGui_ImplWin32_Init(g_hwnd)) {
        logg::Write("menu: ImGui_ImplWin32_Init FAILED (hwnd=%p)", g_hwnd);
        ImGui::DestroyContext(g_ctx);
        g_ctx = nullptr;
        g_io = nullptr;
        ImGui::SetCurrentContext(prevCtx);
        return;
    }

    {
        std::lock_guard<std::recursive_mutex> lk(g_inputMutex);
        g_io = &io;
        g_initialized = true;
    }
    g_origWndProc = reinterpret_cast<WNDPROC>(
        SetWindowLongPtrW(g_hwnd, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(&MenuWndProc)));
    g_wndProcInstalled = true;
    logg::Write("menu: initialized (hwnd=%p, wndproc hook installed)", g_hwnd);

    // Settings are already loaded by the install worker before hooks/renderers
    // exist. Reloading here would overwrite any live changes with stale INI
    // values when the standalone overlay is initialized lazily.
    ImGui::SetCurrentContext(prevCtx);
}

void PollHotkey()
{
    // Never react while another application is foreground (alt-tabbed, Steam
    // overlay, etc.). Keep the edge state in sync so returning focus cannot
    // fire a spurious toggle.
    static bool down = false;
    const bool focused = GameFocused();
    const bool f12 = (GetAsyncKeyState(VK_F12) & 0x8000) != 0;

    // Compare key must work in both the standalone and OptiScaler-tab paths.
    filter::SetCompareActive(focused && (GetAsyncKeyState(VK_F1 + g_settings.compareKey - 1) & 0x8000) != 0);

    if (!focused) {
        down = f12;
        return;
    }

    if (!g_standaloneEnabled)
        return;

    if (f12 && !down) {
        g_open = !g_open;
        SyncCursor();
        logg::Write("hotkey: menu %s", g_open ? "OPENED" : "closed");
    }
    down = f12;

    // If we never captured a window (games that bypassed the create hooks),
    // retry discovery once a second so the menu can still come up.
    if (!g_initialized) {
        static ULONGLONG lastTry = 0;
        const ULONGLONG t = GetTickCount64();
        if (t - lastTry > 1000) {
            lastTry = t;
            HWND h = FindGameWindow();
            if (h) {
                logg::Write("menu: fallback window discovery found hwnd=%p", h);
                Init(h);
            }
        }
    }
}

bool IsOpen()
{
    // Never report "open" before ImGui/our context exists: the renderers use
    // this to decide whether to create their ImGui backend, and doing that on
    // OptiScaler's context would be fatal.
    return g_standaloneEnabled && g_open && g_initialized;
}

void SetStandaloneEnabled(bool enabled, bool logChange)
{
    if (g_standaloneEnabled == enabled)
        return;
    g_standaloneEnabled = enabled;
    if (enabled) {
        // If the menu had been initialized before being disabled, re-install
        // its window proc. If Init never ran (the usual OptiScaler case), the
        // PollHotkey fallback initializes it on the next frame.
        if (g_initialized && g_hwnd && !g_wndProcInstalled) {
            g_origWndProc = reinterpret_cast<WNDPROC>(
                SetWindowLongPtrW(g_hwnd, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(&MenuWndProc)));
            g_wndProcInstalled = true;
        }
        SyncCursor();
        if (logChange)
            logg::Write("menu: standalone overlay enabled");
        return;
    }

    g_open = false;
    SyncCursor();
    // Give the window proc back to the game/OptiScaler, but only if ours is
    // still the top subclass. Another overlay may have subclassed after us;
    // restoring our stored predecessor in that case would clobber its proc.
    // Leaving ours installed is safe: MenuWndProc forwards untouched while
    // g_standaloneEnabled is false.
    if (g_initialized && g_hwnd && g_wndProcInstalled &&
        reinterpret_cast<WNDPROC>(GetWindowLongPtrW(g_hwnd, GWLP_WNDPROC)) == &MenuWndProc) {
        SetWindowLongPtrW(g_hwnd, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(g_origWndProc));
        g_origWndProc = nullptr;
        g_wndProcInstalled = false;
    }
    if (logChange)
        logg::Write("menu: standalone overlay disabled (OptiScaler owns the menu)");
}

bool StandaloneEnabled()
{
    return g_standaloneEnabled;
}

void SetActiveBackend(RenderApi api)
{
    g_activeBackend = api;
}

void ClaimRendererBackend(void* owner, void (*shutdownFn)(void*))
{
    if (g_backendOwner && g_backendOwner != owner) {
        void* prevOwner = g_backendOwner;
        auto prevShutdown = g_backendShutdown;
        g_backendOwner = nullptr;
        g_backendShutdown = nullptr;
        g_activeBackend = RenderApi::None;
        if (prevShutdown)
            prevShutdown(prevOwner);
    }
    g_backendOwner = owner;
    g_backendShutdown = shutdownFn;
}

void ReleaseRendererBackend(void* owner)
{
    if (g_backendOwner == owner) {
        g_backendOwner = nullptr;
        g_backendShutdown = nullptr;
        g_activeBackend = RenderApi::None;
    }
}

void MakeCurrent()
{
    if (g_ctx)
        ImGui::SetCurrentContext(g_ctx);
}

void NewFrame()
{
    if (!g_initialized || !g_standaloneEnabled)
        return;

    MakeCurrent();

    switch (g_activeBackend) {
    case RenderApi::D3D11:
        ImGui_ImplDX11_NewFrame();
        break;
#ifdef CFX_HAVE_DX12_BACKEND
    case RenderApi::D3D12:
        ImGui_ImplDX12_NewFrame();
        break;
#endif
#ifdef CFX_HAVE_VULKAN_BACKEND
    case RenderApi::Vulkan:
        ImGui_ImplVulkan_NewFrame();
        break;
#endif
    default:
        break;
    }
    {
        std::lock_guard<std::recursive_mutex> lk(g_inputMutex);
        ImGui_ImplWin32_NewFrame();
        ImGui::NewFrame();
        g_wantCaptureMouse.store(ImGui::GetIO().WantCaptureMouse, std::memory_order_relaxed);
        g_wantCaptureKeyboard.store(ImGui::GetIO().WantCaptureKeyboard, std::memory_order_relaxed);
    }

    if (g_open)
        DrawMenu();

    ImGui::Render();
}

void* Window()
{
    return g_hwnd;
}

void SetStatus(const char* text)
{
    if (text)
        snprintf(g_lutStatus, sizeof(g_lutStatus), "%s", text);
}

} // namespace menu

// ---------------------------------------------------------------------------
// Settings <-> INI bridge (declared in filter.h under cfx::filter)
// ---------------------------------------------------------------------------
namespace filter {

namespace {
bool g_guardTripped = false;
std::atomic<unsigned long long> g_lastFilteredTick{ 0 };
std::atomic<bool> g_pipelineFailed{ false };
std::atomic<bool> g_compareActive{ false };
}

void LoadSettingsFromIni()
{
    using namespace cfx::settings;
    g_settings.enabled = GetBool("Enable", true);
    g_settings.imageQuality = GetInt("ImageQuality", 0);
    g_settings.advancedMode = GetBool("AdvancedMode", false);
    g_settings.adaptiveQuality = GetBool("AdaptiveQuality", false);

    // Crash-loop guard. The renderer arms FilterGuard=1 just before its first
    // filtered frame and clears it after a few successful frames. If a previous
    // session ended while it was still armed, the filter is started disabled
    // for one launch so the game always boots; the tab can re-enable it.
    if (GetInt("FilterGuard", 0) != 0) {
        g_settings.enabled = false;
        g_guardTripped = true;
        SetInt("FilterGuard", 0);
        logg::Write("CameraFilters: previous session ended while the filter was active; starting with filters "
                    "OFF (enable them in the tab to try again)");
    }

    g_settings.exposure = GetFloat("Exposure", 0.0f);
    g_settings.autoExposure = GetBool("AutoExposure", false);
    g_settings.autoExposureStrength = GetFloat("AutoExposureStrength", 0.5f);
    g_settings.autoExposureTarget = GetFloat("AutoExposureTarget", 0.18f);
    g_settings.temperature = GetFloat("Temperature", 0.0f);
    g_settings.colorTempK = GetInt("ColorTempK", 0);
    g_settings.tint = GetFloat("Tint", 0.0f);
    g_settings.brightness = GetFloat("Brightness", 0.0f);
    g_settings.contrast = GetFloat("Contrast", 1.0f);
    g_settings.saturation = GetFloat("Saturation", 1.0f);
    g_settings.gamma = GetFloat("Gamma", 1.0f);
    g_settings.sharpenAmount = GetFloat("SharpenAmount", 0.0f);
    g_settings.sharpenRadius = GetFloat("SharpenRadius", 1.0f);
    g_settings.vignetteStrength = GetFloat("VignetteStrength", 0.0f);
    g_settings.vignetteRadius = GetFloat("VignetteRadius", 1.0f);
    g_settings.vignetteColor[0] = GetFloat("VignetteR", 0.0f);
    g_settings.vignetteColor[1] = GetFloat("VignetteG", 0.0f);
    g_settings.vignetteColor[2] = GetFloat("VignetteB", 0.0f);
    g_settings.vignetteColor[3] = 1.0f;
    g_settings.grainAmount = GetFloat("GrainAmount", 0.0f);
    g_settings.grainFilm = GetBool("GrainFilm", false);
    g_settings.bloomEnabled = GetBool("BloomEnable", false);
    g_settings.bloomThreshold = GetFloat("BloomThreshold", 1.0f);
    g_settings.bloomIntensity = GetFloat("BloomIntensity", 0.5f);
    g_settings.bloomRadius = GetFloat("BloomRadius", 1.0f);
    g_settings.chromaAmount = GetFloat("ChromaAmount", 0.0f);
    g_settings.lensDistortion = GetFloat("LensDistortion", 0.0f);
    g_settings.hdrSun = GetFloat("HdrSun", 0.0f);
    g_settings.hdrSunRadius = GetFloat("HdrSunRadius", 12.0f);
    g_settings.hdrSunThreshold = GetFloat("HdrSunThreshold", 0.75f);
    g_settings.anamorphic = GetFloat("Anamorphic", 0.0f);
    g_settings.halation = GetFloat("Halation", 0.0f);
    g_settings.ditherAmount = GetFloat("DitherAmount", 0.0f);
    g_settings.depthEnabled = GetBool("DepthEnable", false);
    g_settings.depthFog = GetFloat("DepthFog", 0.0f);
    g_settings.depthFogStart = GetFloat("DepthFogStart", 25.0f);
    g_settings.depthFogEnd = GetFloat("DepthFogEnd", 120.0f);
    g_settings.depthSkyTint = GetFloat("DepthSkyTint", 0.0f);
    g_settings.depthReversed = GetBool("DepthReversed", true);
    g_settings.depthNear = GetFloat("DepthNear", 0.10f);
    g_settings.depthFar = GetFloat("DepthFar", 0.0f);
    g_settings.depthDofEnabled = GetBool("DepthDof", false);
    g_settings.depthFocus = GetFloat("DepthFocus", 8.0f);
    g_settings.depthRange = GetFloat("DepthRange", 3.0f);
    g_settings.depthBlur = GetFloat("DepthBlur", 6.0f);
    // 3.1.2 moved the depth values from normalized 0..1 to metres/pixels.
    // A config written by an older build has no marker and stores 0..1 values,
    // which would fog the near field if read as metres. Reset the depth block
    // once so an existing setup keeps looking sane.
    {
        if (!GetBool("DepthUnitsMetric", false) &&
            depth_settings::LooksLikeLegacyNormalized(g_settings)) {
            depth_settings::SetMetricDefaults(g_settings);
            SetFloat("DepthFogStart", g_settings.depthFogStart);
            SetFloat("DepthFogEnd", g_settings.depthFogEnd);
            SetFloat("DepthFocus", g_settings.depthFocus);
            SetFloat("DepthRange", g_settings.depthRange);
            SetFloat("DepthBlur", g_settings.depthBlur);
            SetFloat("DepthNear", g_settings.depthNear);
            SetFloat("DepthFar", g_settings.depthFar);
        }
        if (!GetBool("DepthUnitsMetric", false))
            SetBool("DepthUnitsMetric", true);
    }
    g_settings.dofEnabled = GetBool("DofEnable", false);
    g_settings.dofStrength = GetFloat("DofStrength", 0.0f);
    g_settings.dofFocusX = GetFloat("DofFocusX", 0.5f);
    g_settings.dofFocusY = GetFloat("DofFocusY", 0.5f);
    g_settings.dofFocusRadius = GetFloat("DofFocusRadius", 0.25f);
    g_settings.dofBlurScale = GetFloat("DofBlurScale", 1.0f);
    // Per-game override first; the global key remains the default for a game
    // that has not been tuned yet.
    g_settings.hdrPaperWhite = GetGameFloat("HdrPaperWhite", GetFloat("HdrPaperWhite", 203.0f));
    g_settings.hdrPeakNits = GetGameFloat("HdrPeakNits", GetFloat("HdrPeakNits", 1000.0f));
    g_settings.hdrBlack = GetFloat("HdrBlack", 0.0f);
    g_settings.hdrLocal = GetFloat("HdrLocal", 0.0f);
    g_settings.hdrLocalRadius = GetFloat("HdrLocalRadius", 4.0f);
    // HdrMode is the new control. Older local builds wrote AutoHdr=1; keep it
    // as a migration path so existing test configs still work.
    g_settings.hdrMode = GetInt("HdrMode", GetBool("AutoHdr", false) ? 2 : 0);
    g_settings.hdrWorkMode = GetInt("HdrWorkMode", 0);
    if (g_settings.hdrMode < 0 || g_settings.hdrMode > 3)
        g_settings.hdrMode = 0;
    g_settings.hdrContainer = GetInt("HdrContainer", 0);
    if (g_settings.hdrContainer < 0 || g_settings.hdrContainer > 2)
        g_settings.hdrContainer = 0;
    g_settings.autoHdrStrength = GetFloat("AutoHdrStrength", 0.5f);
    g_settings.autoHdrTarget = GetFloat("AutoHdrTarget", 0.18f);
    g_settings.hdrBoost = GetFloat("HdrBoost", 1.5f);
    g_settings.gamutMap = GetFloat("GamutMap", 1.0f);
    g_settings.gamutExpand = GetFloat("GamutExpand", 0.0f);
    g_settings.hudProtectEnabled = GetBool("HudProtectEnable", true);
    g_settings.hudProtect = GetFloat("HudProtect", 0.85f);
    g_settings.hudMargin = GetFloat("HudMargin", 0.05f);
    g_settings.hudGradeEdges = GetBool("HudGradeEdges", false);
    g_settings.hudHalfRes = GetBool("HudHalfRes", true);
    g_settings.debugView = GetInt("DebugView", 0);
    g_settings.hudDebug = GetBool("HudDebug", g_settings.debugView == 1);
    // Older configs only know HudDebug; migrate it into the selector.
    if (g_settings.debugView == 0 && g_settings.hudDebug)
        g_settings.debugView = 1;
    if (g_settings.debugView < 0 || g_settings.debugView > 3) {
        logg::Write("settings: DebugView=%d removed; reset to 0", g_settings.debugView);
        g_settings.debugView = 0;
    }
    g_settings.advancedColor = GetBool("AdvancedColor", false);
    g_settings.lggLift[0] = GetFloat("LggLiftR", 0.0f);
    g_settings.lggLift[1] = GetFloat("LggLiftG", 0.0f);
    g_settings.lggLift[2] = GetFloat("LggLiftB", 0.0f);
    g_settings.lggGamma[0] = GetFloat("LggGammaR", 1.0f);
    g_settings.lggGamma[1] = GetFloat("LggGammaG", 1.0f);
    g_settings.lggGamma[2] = GetFloat("LggGammaB", 1.0f);
    g_settings.lggGain[0] = GetFloat("LggGainR", 1.0f);
    g_settings.lggGain[1] = GetFloat("LggGainG", 1.0f);
    g_settings.lggGain[2] = GetFloat("LggGainB", 1.0f);
    g_settings.levelBlack = GetFloat("LevelBlack", 0.0f);
    g_settings.levelWhite = GetFloat("LevelWhite", 1.0f);
    g_settings.levelMid = GetFloat("LevelMid", 1.0f);
    g_settings.toneCurve = GetInt("ToneCurve", 8);
    g_settings.curveStrength = GetFloat("CurveStrength", 1.0f);
    g_settings.highlights = GetFloat("Highlights", 0.0f);
    g_settings.shadows = GetFloat("Shadows", 0.0f);
    g_settings.midtoneContrast = GetFloat("MidtoneContrast", 1.0f);
    g_settings.hueShift = GetFloat("HueShift", 0.0f);
    g_settings.renoDrtMidGray = GetFloat("RenoDrtMidGray", 0.18f);
    g_settings.renoDrtDechroma = GetFloat("RenoDrtDechroma", 0.0f);
    g_settings.renoDrtFlare = GetFloat("RenoDrtFlare", 0.0f);
    g_settings.renoDrtHueCorrection = GetFloat("RenoDrtHueCorrection", 1.0f);
    g_settings.renoDrtScaling = GetInt("RenoDrtScaling", 0);
    g_settings.renoDrtWhiteClip = GetFloat("RenoDrtWhiteClip", 0.0f);
    g_settings.renoDrtToneMap = GetInt("RenoDrtToneMap", 0);
    g_settings.renoDrtHueMethod = GetInt("RenoDrtHueMethod", 0);
    g_settings.clarity = GetFloat("Clarity", 0.0f);
    g_settings.clarityRadius = GetFloat("ClarityRadius", 2.0f);
    g_settings.debandEnabled = GetBool("DebandEnable", false);
    g_settings.debandThreshold = GetFloat("DebandThreshold", 0.02f);
    g_settings.debandRadius = GetFloat("DebandRadius", 1.0f);
    g_settings.casEnabled = GetBool("CasEnable", true);
    g_settings.vibranceMode = GetBool("VibranceMode", false);
    g_settings.multiScaleBloom = GetBool("MultiScaleBloom", true);
    g_settings.srgbInput = GetBool("SrgbInput", false);
    g_settings.fgDedup = GetBool("FgDedup", true);
    g_settings.filterFgOutput = GetBool("FilterFgOutput", false);
    g_settings.autoApplyPreset = GetBool("AutoApplyPreset", false);
    g_settings.internalFp16 = GetBool("InternalFp16", true);
    g_settings.shaderDump = GetBool("ShaderDump", false);
    g_settings.shaderHotReload = GetBool("ShaderHotReload", false);
    g_settings.hdrHistogram = GetBool("HdrHistogram", false);
    g_settings.forceFilter = GetBool("ForceFilter", false);
    g_settings.gpuTiming = GetBool("GpuTiming", false);
    g_settings.perfLog = GetBool("PerfLog", false);
    g_settings.bloomDownscale = GetInt("BloomDownscale", 2);
    g_settings.bloomCompact = GetBool("BloomCompact", true);
    g_settings.internalLutMode = GetInt("InternalLutMode", 0);
    g_settings.fgMode = GetInt("FgMode", 0);
    g_settings.gpuBudgetMode = GetInt("GpuBudgetMode", 0);
    g_settings.lightweightShaders = GetBool("LightweightShaders", true);
    // Legacy FilterFgOutput=1 means "filter the FG output chain"; carry it
    // into FgMode=After when FgMode itself was never written.
    if (g_settings.filterFgOutput && g_settings.fgMode == 0 &&
        settings::GetInt("FgMode", -1) < 0)
        g_settings.fgMode = 2;
    GetString("LutPath", g_settings.lutPath, sizeof(g_settings.lutPath), "");
    g_settings.lutInterp = GetInt("LutInterp", 1);
    g_settings.lutStrength = GetFloat("LutStrength", 1.0f);
    g_settings.lutBrightness = GetFloat("LutBrightness", 1.0f);
    g_settings.lutSpace = GetInt("LutSpace", 2);
    g_settings.compareKey = std::clamp(GetInt("CompareFKey",10),1,11);
    g_settings.language = GetInt("Language", 0);
    if (g_settings.language < 0 || g_settings.language > 4)
        g_settings.language = 0;
    GetString("CjkFontPath", g_settings.cjkFontPath, sizeof(g_settings.cjkFontPath), "");
    i18n::SetLanguage(static_cast<i18n::Lang>(g_settings.language));

    // Per-game user preset: overlay it after the normal INI values. This is an
    // explicit opt-in, so a shared ASI can keep a different look per game.
    if (g_settings.autoApplyPreset) {
        char presetName[64] = {};
        GetGameString("Preset", presetName, sizeof(presetName), "");
        const int idx = preset_store::Find(presetName);
        if (const auto* entry = preset_store::Get(idx))
            ApplyPresetValues(entry->values, false);
    }

    // Clamp to the current (gentle) slider ranges. Older ini files may contain
    // values from the much wider ranges (e.g. Exposure=5), which would look
    // like a flashbang on the first frame otherwise.
    auto clamp = [](float v, float lo, float hi) {
        if (!(v == v))
            return lo;
        return v < lo ? lo : (v > hi ? hi : v);
    };
    g_settings.exposure = clamp(g_settings.exposure, -3.0f, 3.0f);
    g_settings.imageQuality = std::max(0, std::min(3, g_settings.imageQuality));
    g_settings.autoExposureStrength = clamp(g_settings.autoExposureStrength, 0.0f, 1.0f);
    g_settings.autoExposureTarget = clamp(g_settings.autoExposureTarget, 0.05f, 0.50f);
    g_settings.temperature = clamp(g_settings.temperature, -1.0f, 1.0f);
    g_settings.colorTempK = std::max(0, std::min(15000, g_settings.colorTempK));
    g_settings.tint = clamp(g_settings.tint, -1.0f, 1.0f);
    g_settings.brightness = clamp(g_settings.brightness, -1.0f, 1.0f);
    g_settings.contrast = clamp(g_settings.contrast, 0.0f, 2.0f);
    g_settings.saturation = clamp(g_settings.saturation, 0.0f, 2.0f);
    g_settings.gamma = clamp(g_settings.gamma, 0.5f, 2.0f);
    g_settings.sharpenAmount = clamp(g_settings.sharpenAmount, 0.0f, 5.0f);
    g_settings.sharpenRadius = clamp(g_settings.sharpenRadius, 0.5f, 3.0f);
    g_settings.vignetteStrength = clamp(g_settings.vignetteStrength, 0.0f, 1.0f);
    g_settings.vignetteRadius = clamp(g_settings.vignetteRadius, 0.2f, 1.5f);
    for (int i = 0; i < 3; ++i)
        g_settings.vignetteColor[i] = clamp(g_settings.vignetteColor[i], 0.0f, 1.0f);
    g_settings.grainAmount = clamp(g_settings.grainAmount, 0.0f, 0.5f);
    g_settings.bloomThreshold = clamp(g_settings.bloomThreshold, 0.5f, 3.0f);
    g_settings.bloomIntensity = clamp(g_settings.bloomIntensity, 0.0f, 1.5f);
    g_settings.bloomRadius = clamp(g_settings.bloomRadius, 0.5f, 3.0f);
    g_settings.chromaAmount = clamp(g_settings.chromaAmount, 0.0f, 1.0f);
    g_settings.lensDistortion = clamp(g_settings.lensDistortion, -1.0f, 1.0f);
    g_settings.hdrSun = clamp(g_settings.hdrSun, 0.0f, 1.0f);
    g_settings.hdrSunRadius = clamp(g_settings.hdrSunRadius, 1.0f, 32.0f);
    g_settings.hdrSunThreshold = clamp(g_settings.hdrSunThreshold, 0.05f, 1.0f);
    g_settings.anamorphic = clamp(g_settings.anamorphic, 0.0f, 1.0f);
    g_settings.halation = clamp(g_settings.halation, 0.0f, 1.0f);
    g_settings.ditherAmount = clamp(g_settings.ditherAmount, 0.0f, 0.004f);
    depth_settings::Clamp(g_settings);
    g_settings.dofStrength = clamp(g_settings.dofStrength, 0.0f, 1.0f);
    g_settings.dofFocusX = clamp(g_settings.dofFocusX, 0.0f, 1.0f);
    g_settings.dofFocusY = clamp(g_settings.dofFocusY, 0.0f, 1.0f);
    g_settings.dofFocusRadius = clamp(g_settings.dofFocusRadius, 0.02f, 0.8f);
    g_settings.dofBlurScale = clamp(g_settings.dofBlurScale, 0.2f, 4.0f);
    g_settings.hdrPaperWhite = clamp(g_settings.hdrPaperWhite, 100.0f, 500.0f);
    g_settings.hdrPeakNits = clamp(g_settings.hdrPeakNits, 0.0f, 4000.0f);
    g_settings.hdrBlack = clamp(g_settings.hdrBlack, 0.0f, 0.1f);
    g_settings.hdrLocal = clamp(g_settings.hdrLocal, 0.0f, 1.0f);
    g_settings.hdrLocalRadius = clamp(g_settings.hdrLocalRadius, 1.0f, 16.0f);
    g_settings.autoHdrStrength = clamp(g_settings.autoHdrStrength, 0.0f, 1.0f);
    g_settings.autoHdrTarget = clamp(g_settings.autoHdrTarget, 0.10f, 0.30f);
    g_settings.hdrBoost = clamp(g_settings.hdrBoost, 1.0f, 4.0f);
    g_settings.hdrContainer = std::max(0, std::min(2, g_settings.hdrContainer));
    g_settings.hdrWorkMode = std::max(0, std::min(3, g_settings.hdrWorkMode));
    g_settings.effectiveGameHdr = false;
    g_settings.effectiveGameHdrShader = false;
    g_settings.effectiveGameHdrRequiresPq = false;
    g_settings.effectiveNativeHdr = false;
    if (g_settings.bloomDownscale != 4 && g_settings.bloomDownscale != 8)
        g_settings.bloomDownscale = 2;
    g_settings.internalLutMode = std::max(0, std::min(2, g_settings.internalLutMode));
    g_settings.fgMode = std::max(0, std::min(2, g_settings.fgMode));
    g_settings.gpuBudgetMode = std::max(0, std::min(5, g_settings.gpuBudgetMode));
    g_settings.effectiveLowHudMask = false;
    g_settings.effectiveBudgetStep = 0;
    g_settings.effectiveBakedGrade = false;
    g_settings.gamutMap = clamp(g_settings.gamutMap, 0.0f, 1.0f);
    g_settings.gamutExpand = clamp(g_settings.gamutExpand, 0.0f, 1.0f);
    g_settings.hudProtect = clamp(g_settings.hudProtect, 0.0f, 1.0f);
    g_settings.hudMargin = clamp(g_settings.hudMargin, 0.0f, 0.25f);
    for (int i = 0; i < 3; ++i) {
        g_settings.lggLift[i] = clamp(g_settings.lggLift[i], -0.5f, 0.5f);
        g_settings.lggGamma[i] = clamp(g_settings.lggGamma[i], 0.2f, 3.0f);
        g_settings.lggGain[i] = clamp(g_settings.lggGain[i], 0.0f, 2.0f);
    }
    g_settings.levelBlack = clamp(g_settings.levelBlack, 0.0f, 0.5f);
    g_settings.levelWhite = clamp(g_settings.levelWhite, 0.5f, 2.0f);
    g_settings.levelMid = clamp(g_settings.levelMid, 0.2f, 3.0f);
    if (g_settings.toneCurve < 0 || g_settings.toneCurve > 8)
        g_settings.toneCurve = 0;
    g_settings.curveStrength = clamp(g_settings.curveStrength, 0.0f, 1.0f);
    g_settings.highlights = clamp(g_settings.highlights, -1.0f, 1.0f);
    g_settings.shadows = clamp(g_settings.shadows, -1.0f, 1.0f);
    g_settings.midtoneContrast = clamp(g_settings.midtoneContrast, 0.5f, 1.5f);
    g_settings.hueShift = clamp(g_settings.hueShift, -1.0f, 1.0f);
    g_settings.renoDrtMidGray = clamp(g_settings.renoDrtMidGray, 0.05f, 0.35f);
    g_settings.renoDrtDechroma = clamp(g_settings.renoDrtDechroma, 0.0f, 1.0f);
    g_settings.renoDrtFlare = clamp(g_settings.renoDrtFlare, 0.0f, 0.3f);
    g_settings.renoDrtHueCorrection = clamp(g_settings.renoDrtHueCorrection, 0.0f, 1.0f);
    if (g_settings.renoDrtScaling < 0 || g_settings.renoDrtScaling > 1)
        g_settings.renoDrtScaling = 0;
    g_settings.renoDrtWhiteClip = clamp(g_settings.renoDrtWhiteClip, 0.0f, 16.0f);
    if (g_settings.renoDrtToneMap < 0 || g_settings.renoDrtToneMap > 2)
        g_settings.renoDrtToneMap = 0;
    if (g_settings.renoDrtHueMethod < 0 || g_settings.renoDrtHueMethod > 1)
        g_settings.renoDrtHueMethod = 0;
    g_settings.clarity = clamp(g_settings.clarity, 0.0f, 1.0f);
    g_settings.clarityRadius = clamp(g_settings.clarityRadius, 1.0f, 8.0f);
    g_settings.debandThreshold = clamp(g_settings.debandThreshold, 0.0f, 0.2f);
    g_settings.debandRadius = clamp(g_settings.debandRadius, 1.0f, 4.0f);
    if (g_settings.lutInterp < 0 || g_settings.lutInterp > 1)
        g_settings.lutInterp = 1;
    g_settings.lutStrength = clamp(g_settings.lutStrength, 0.0f, 1.0f);
    g_settings.lutBrightness = clamp(g_settings.lutBrightness, 0.0f, 2.0f);
    if (g_settings.lutSpace < 0 || g_settings.lutSpace > 2)
        g_settings.lutSpace = 2;

    // Auto-load a configured LUT (data only; textures are created by the renderer).
    if (g_settings.lutPath[0]) {
        char err[512] = { 0 };
        if (filter::LoadLutFromFile(g_settings.lutPath, err, sizeof(err)))
            menu::SetStatus(i18n::Tr(i18n::Key::LutLoaded));
        else {
            char buf[640];
            snprintf(buf, sizeof(buf), "%s%s", i18n::Tr(i18n::Key::LutLoadFailed), err);
            menu::SetStatus(buf);
        }
    }

    // Standalone overlay is a fallback for OptiScaler builds that do not render
    // plugin tabs. OptiPluginInit disables it immediately when the tab
    // registers (without reading the INI under the loader lock); this worker
    // applies the saved override once the INI is safely readable.
    if (GetBool("StandaloneMenu", false)) {
        menu::SetStandaloneEnabled(true);
        logg::Write("menu: standalone overlay forced by StandaloneMenu=1");
    } else if (cfx::opti_menu::Active()) {
        menu::SetStandaloneEnabled(false);
    }
}

void SaveSettingsToIni()
{
    using namespace cfx::settings;
    SetBool("Enable", g_settings.enabled);
    SetInt("ImageQuality", g_settings.imageQuality);
    SetBool("AdvancedMode", g_settings.advancedMode);
    SetBool("AdaptiveQuality", g_settings.adaptiveQuality);
    SetFloat("Exposure", g_settings.exposure);
    SetBool("AutoExposure", g_settings.autoExposure);
    SetFloat("AutoExposureStrength", g_settings.autoExposureStrength);
    SetFloat("AutoExposureTarget", g_settings.autoExposureTarget);
    SetFloat("Temperature", g_settings.temperature);
    SetInt("ColorTempK", g_settings.colorTempK);
    SetFloat("Tint", g_settings.tint);
    SetFloat("Brightness", g_settings.brightness);
    SetFloat("Contrast", g_settings.contrast);
    SetFloat("Saturation", g_settings.saturation);
    SetFloat("Gamma", g_settings.gamma);
    SetFloat("SharpenAmount", g_settings.sharpenAmount);
    SetFloat("SharpenRadius", g_settings.sharpenRadius);
    SetFloat("VignetteStrength", g_settings.vignetteStrength);
    SetFloat("VignetteRadius", g_settings.vignetteRadius);
    SetFloat("VignetteR", g_settings.vignetteColor[0]);
    SetFloat("VignetteG", g_settings.vignetteColor[1]);
    SetFloat("VignetteB", g_settings.vignetteColor[2]);
    SetFloat("GrainAmount", g_settings.grainAmount);
    SetBool("GrainFilm", g_settings.grainFilm);
    SetBool("BloomEnable", g_settings.bloomEnabled);
    SetFloat("BloomThreshold", g_settings.bloomThreshold);
    SetFloat("BloomIntensity", g_settings.bloomIntensity);
    SetFloat("BloomRadius", g_settings.bloomRadius);
    SetFloat("ChromaAmount", g_settings.chromaAmount);
    SetFloat("LensDistortion", g_settings.lensDistortion);
    SetFloat("HdrSun", g_settings.hdrSun);
    SetFloat("HdrSunRadius", g_settings.hdrSunRadius);
    SetFloat("HdrSunThreshold", g_settings.hdrSunThreshold);
    SetFloat("Anamorphic", g_settings.anamorphic);
    SetFloat("Halation", g_settings.halation);
    SetFloat("DitherAmount", g_settings.ditherAmount);
    SetBool("DepthEnable", g_settings.depthEnabled);
    SetFloat("DepthFog", g_settings.depthFog);
    SetFloat("DepthFogStart", g_settings.depthFogStart);
    SetFloat("DepthFogEnd", g_settings.depthFogEnd);
    SetFloat("DepthSkyTint", g_settings.depthSkyTint);
    SetBool("DepthReversed", g_settings.depthReversed);
    SetFloat("DepthNear", g_settings.depthNear);
    SetFloat("DepthFar", g_settings.depthFar);
    SetBool("DepthDof", g_settings.depthDofEnabled);
    SetFloat("DepthFocus", g_settings.depthFocus);
    SetFloat("DepthRange", g_settings.depthRange);
    SetFloat("DepthBlur", g_settings.depthBlur);
    SetBool("DepthUnitsMetric", true);
    SetBool("DofEnable", g_settings.dofEnabled);
    SetFloat("DofStrength", g_settings.dofStrength);
    SetFloat("DofFocusX", g_settings.dofFocusX);
    SetFloat("DofFocusY", g_settings.dofFocusY);
    SetFloat("DofFocusRadius", g_settings.dofFocusRadius);
    SetFloat("DofBlurScale", g_settings.dofBlurScale);
    SetFloat("HdrPaperWhite", g_settings.hdrPaperWhite);
    SetFloat("HdrPeakNits", g_settings.hdrPeakNits);
    SetFloat("HdrBlack", g_settings.hdrBlack);
    SetFloat("HdrLocal", g_settings.hdrLocal);
    SetFloat("HdrLocalRadius", g_settings.hdrLocalRadius);
    SetInt("HdrMode", g_settings.hdrMode);
    SetInt("HdrWorkMode", g_settings.hdrWorkMode);
    SetInt("HdrContainer", g_settings.hdrContainer);
    SetBool("AutoHdr", g_settings.hdrMode == 2); // legacy key
    SetFloat("AutoHdrStrength", g_settings.autoHdrStrength);
    SetFloat("AutoHdrTarget", g_settings.autoHdrTarget);
    SetFloat("HdrBoost", g_settings.hdrBoost);
    SetFloat("GamutMap", g_settings.gamutMap);
    SetFloat("GamutExpand", g_settings.gamutExpand);
    SetBool("HudProtectEnable", g_settings.hudProtectEnabled);
    SetFloat("HudProtect", g_settings.hudProtect);
    SetFloat("HudMargin", g_settings.hudMargin);
    SetBool("HudGradeEdges", g_settings.hudGradeEdges);
    SetBool("HudHalfRes", g_settings.hudHalfRes);
    SetInt("DebugView", g_settings.debugView);
    SetBool("HudDebug", g_settings.debugView == 1 || g_settings.hudDebug);
    SetBool("AdvancedColor", g_settings.advancedColor);
    SetFloat("LggLiftR", g_settings.lggLift[0]);
    SetFloat("LggLiftG", g_settings.lggLift[1]);
    SetFloat("LggLiftB", g_settings.lggLift[2]);
    SetFloat("LggGammaR", g_settings.lggGamma[0]);
    SetFloat("LggGammaG", g_settings.lggGamma[1]);
    SetFloat("LggGammaB", g_settings.lggGamma[2]);
    SetFloat("LggGainR", g_settings.lggGain[0]);
    SetFloat("LggGainG", g_settings.lggGain[1]);
    SetFloat("LggGainB", g_settings.lggGain[2]);
    SetFloat("LevelBlack", g_settings.levelBlack);
    SetFloat("LevelWhite", g_settings.levelWhite);
    SetFloat("LevelMid", g_settings.levelMid);
    SetInt("ToneCurve", g_settings.toneCurve);
    SetFloat("CurveStrength", g_settings.curveStrength);
    SetFloat("Highlights", g_settings.highlights);
    SetFloat("Shadows", g_settings.shadows);
    SetFloat("MidtoneContrast", g_settings.midtoneContrast);
    SetFloat("HueShift", g_settings.hueShift);
    SetFloat("RenoDrtMidGray", g_settings.renoDrtMidGray);
    SetFloat("RenoDrtDechroma", g_settings.renoDrtDechroma);
    SetFloat("RenoDrtFlare", g_settings.renoDrtFlare);
    SetFloat("RenoDrtHueCorrection", g_settings.renoDrtHueCorrection);
    SetInt("RenoDrtScaling", g_settings.renoDrtScaling);
    SetFloat("RenoDrtWhiteClip", g_settings.renoDrtWhiteClip);
    SetInt("RenoDrtToneMap", g_settings.renoDrtToneMap);
    SetInt("RenoDrtHueMethod", g_settings.renoDrtHueMethod);
    SetFloat("Clarity", g_settings.clarity);
    SetFloat("ClarityRadius", g_settings.clarityRadius);
    SetBool("DebandEnable", g_settings.debandEnabled);
    SetFloat("DebandThreshold", g_settings.debandThreshold);
    SetFloat("DebandRadius", g_settings.debandRadius);
    SetBool("CasEnable", g_settings.casEnabled);
    SetBool("VibranceMode", g_settings.vibranceMode);
    SetBool("MultiScaleBloom", g_settings.multiScaleBloom);
    SetBool("SrgbInput", g_settings.srgbInput);
    SetBool("FgDedup", g_settings.fgDedup);
    SetBool("FilterFgOutput", g_settings.filterFgOutput);
    SetBool("AutoApplyPreset", g_settings.autoApplyPreset);
    SetBool("InternalFp16", g_settings.internalFp16);
    SetBool("ShaderDump", g_settings.shaderDump);
    SetBool("ShaderHotReload", g_settings.shaderHotReload);
    SetBool("HdrHistogram", g_settings.hdrHistogram);
    SetBool("ForceFilter", g_settings.forceFilter);
    SetBool("GpuTiming", g_settings.gpuTiming);
    SetBool("PerfLog", g_settings.perfLog);
    SetInt("BloomDownscale", g_settings.bloomDownscale);
    SetBool("BloomCompact", g_settings.bloomCompact);
    SetInt("InternalLutMode", g_settings.internalLutMode);
    SetInt("FgMode", g_settings.fgMode);
    SetInt("GpuBudgetMode", g_settings.gpuBudgetMode);
    SetBool("LightweightShaders", g_settings.lightweightShaders);
    SetString("LutPath", g_settings.lutPath);
    SetInt("LutInterp", g_settings.lutInterp);
    SetFloat("LutStrength", g_settings.lutStrength);
    SetFloat("LutBrightness", g_settings.lutBrightness);
    SetInt("LutSpace", g_settings.lutSpace);
    SetInt("CompareFKey",g_settings.compareKey);
    SetInt("Language", g_settings.language);
    SetString("CjkFontPath", g_settings.cjkFontPath);
    settings::Save();
}

void ResetToDefaults()
{
    cfx::opti_menu::CancelPresetTransition();
    g_guardTripped = false;
    // Language and the CJK font path are UI preferences, not image settings.
    // Preserve them (and apply the language immediately) so Reset does not
    // silently switch the overlay back to Auto/English.
    const int language = g_settings.language;
    const bool advancedMode = g_settings.advancedMode;
    const bool adaptiveQuality = g_settings.adaptiveQuality;
    char cjkFont[sizeof(g_settings.cjkFontPath)];
    memcpy(cjkFont, g_settings.cjkFontPath, sizeof(cjkFont));
    g_settings = Settings();
    g_settings.language = language;
    g_settings.advancedMode = advancedMode;
    g_settings.adaptiveQuality = adaptiveQuality;
    memcpy(g_settings.cjkFontPath, cjkFont, sizeof(g_settings.cjkFontPath));
    i18n::SetLanguage(static_cast<i18n::Lang>(g_settings.language));
    SaveSettingsToIni();
    filter::ResetAutoExposure();
    filter::ClearLut();
    g_settings.lutPath[0] = '\0';
    settings::SetString("LutPath", g_settings.lutPath);
}

void ApplyStylePreset(StylePreset style)
{
    cfx::opti_menu::CancelPresetTransition();
    g_guardTripped = false;

    // Keep UI preferences; replace only the image pipeline.
    const int language = g_settings.language;
    const bool autoApply = g_settings.autoApplyPreset;
    const bool advancedMode = g_settings.advancedMode;
    const bool adaptiveQuality = g_settings.adaptiveQuality;
    char cjkFont[sizeof(g_settings.cjkFontPath)];
    memcpy(cjkFont, g_settings.cjkFontPath, sizeof(cjkFont));
    g_settings = Settings();
    g_settings.language = language;
    g_settings.autoApplyPreset = autoApply;
    g_settings.advancedMode = advancedMode;
    g_settings.adaptiveQuality = adaptiveQuality;
    memcpy(g_settings.cjkFontPath, cjkFont, sizeof(g_settings.cjkFontPath));

    if (style == StylePreset::Original) {
        // True passthrough: the renderers restore the game colour space and
        // perform no GPU passes.
        g_settings.enabled = false;
    } else if (style == StylePreset::Enhanced) {
        g_settings.enabled = true;
        g_settings.hdrMode = 0; // auto: native HDR stays HDR, SDR stays SDR
        g_settings.toneCurve = 8; // RenoDRT Full
        g_settings.curveStrength = 1.0f;
        g_settings.gamutMap = 1.0f;
        g_settings.hdrPaperWhite = 203.0f;
        g_settings.hdrPeakNits = 0.0f; // display peak
        g_settings.contrast = 1.15f;
        g_settings.saturation = 1.10f;
        g_settings.highlights = 0.05f;
        g_settings.sharpenAmount = 0.20f;
        g_settings.casEnabled = true;
        g_settings.bloomEnabled = true;
        g_settings.bloomThreshold = 1.0f;
        g_settings.bloomIntensity = 0.25f;
        g_settings.grainAmount = 0.012f;
        g_settings.grainFilm = true;
    } else if (style == StylePreset::HdrStyle) {
        g_settings.enabled = true;
        g_settings.hdrMode = 2; // HDR10 PQ + AutoHDR expansion
        g_settings.autoHdrStrength = 0.5f;
        g_settings.autoHdrTarget = 0.18f;
        g_settings.hdrBoost = 2.0f;
        g_settings.hdrPaperWhite = 203.0f;
        g_settings.hdrPeakNits = 0.0f; // display peak
        g_settings.toneCurve = 8;
        g_settings.curveStrength = 1.0f;
        g_settings.gamutMap = 1.0f;
        g_settings.contrast = 1.05f;
        g_settings.saturation = 1.05f;
        g_settings.highlights = 0.10f;
        g_settings.sharpenAmount = 0.15f;
        g_settings.casEnabled = true;
        g_settings.bloomEnabled = true;
        g_settings.bloomThreshold = 1.0f;
        g_settings.bloomIntensity = 0.20f;
        g_settings.grainAmount = 0.008f;
        g_settings.grainFilm = true;

        g_settings.halation = 0.15f;
    } else if (style == StylePreset::Anime) {
        g_settings.enabled = true;
        g_settings.hdrMode = 0;
        g_settings.toneCurve = 8;
        g_settings.curveStrength = 1.0f;
        g_settings.gamutMap = 1.0f;
        g_settings.gamutExpand = 0.25f;
        g_settings.contrast = 1.10f;
        g_settings.saturation = 1.25f;
        g_settings.highlights = 0.05f;
        g_settings.sharpenAmount = 0.35f;
        g_settings.sharpenRadius = 0.75f;
        g_settings.casEnabled = true;
        g_settings.clarity = 0.15f;
        g_settings.bloomEnabled = true;
        g_settings.bloomThreshold = 1.0f;
        g_settings.bloomIntensity = 0.20f;
        g_settings.chromaAmount = 0.05f;
    } else if (style == StylePreset::Performance) {
        // Cheapest useful look: no RenoDRT, no gamut work, no HUD mask, no
        // bloom/grain, one merged pass with a light CAS sharpen.
        g_settings.enabled = true;
        g_settings.hdrMode = 0;
        g_settings.toneCurve = 0;
        g_settings.gamutMap = 0.0f;
        g_settings.hudProtectEnabled = false;
        g_settings.sharpenAmount = 0.20f;
        g_settings.casEnabled = true;
        g_settings.bloomEnabled = false;
        g_settings.grainAmount = 0.0f;
        g_settings.chromaAmount = 0.0f;
        g_settings.lensDistortion = 0.0f;
        g_settings.hdrSun = 0.0f;
        g_settings.anamorphic = 0.0f;
        g_settings.halation = 0.0f;
    }

    SaveSettingsToIni();
    filter::ResetAutoExposure();
    if (!g_settings.lutPath[0]) {
        filter::ClearLut();
        settings::SetString("LutPath", g_settings.lutPath);
    }
}

bool GuardTripped()
{
    return g_guardTripped;
}

void ClearGuardTripped()
{
    g_guardTripped = false;
}

void NotifyFilteredFrame()
{
    // A completed filtered frame also means the pipeline recovered.
    g_pipelineFailed.store(false, std::memory_order_relaxed);
    g_lastFilteredTick.store(GetTickCount64(), std::memory_order_relaxed);
}

void NotifyPipelineFailed()
{
    g_pipelineFailed.store(true, std::memory_order_relaxed);
}

void ClearPipelineFailed()
{
    g_pipelineFailed.store(false, std::memory_order_relaxed);
}

bool CompareActive()
{
    return g_compareActive.load(std::memory_order_relaxed) != 0;
}

void SetCompareActive(bool active)
{
    g_compareActive.store(active, std::memory_order_relaxed);
}


void CapturePreset(Preset& out)
{
    out.name = i18n::Key::PresetPick;
    out.exposure = g_settings.exposure;
    out.temperature = g_settings.temperature;
    out.tint = g_settings.tint;
    out.brightness = g_settings.brightness;
    out.contrast = g_settings.contrast;
    out.saturation = g_settings.saturation;
    out.gamma = g_settings.gamma;
    out.sharpen = g_settings.sharpenAmount;
    out.vignette = g_settings.vignetteStrength;
    out.grain = g_settings.grainAmount;
    out.highlights = g_settings.highlights;
    out.shadows = g_settings.shadows;
    out.midtoneContrast = g_settings.midtoneContrast;
    out.hueShift = g_settings.hueShift;
}

void ApplyPresetValues(const Preset& p, bool persist)
{
    g_settings.exposure = p.exposure;
    g_settings.temperature = p.temperature;
    g_settings.colorTempK = 0;
    g_settings.tint = p.tint;
    g_settings.brightness = p.brightness;
    g_settings.contrast = p.contrast;
    g_settings.saturation = p.saturation;
    g_settings.gamma = p.gamma;
    g_settings.sharpenAmount = p.sharpen;
    g_settings.vignetteStrength = p.vignette;
    g_settings.grainAmount = p.grain;
    g_settings.highlights = p.highlights;
    g_settings.shadows = p.shadows;
    g_settings.midtoneContrast = p.midtoneContrast;
    g_settings.hueShift = p.hueShift;
    if (persist) {
        // Persist only the preset-controlled fields. The old full save rewrote
        // every INI key (~70 profile calls) on the render thread whenever a
        // preset was selected, which could cause a visible UI/disk hitch.
        settings::SetFloat("Exposure", p.exposure);
        settings::SetFloat("Temperature", p.temperature);
        settings::SetInt("ColorTempK", 0);
        settings::SetFloat("Tint", p.tint);
        settings::SetFloat("Brightness", p.brightness);
        settings::SetFloat("Contrast", p.contrast);
        settings::SetFloat("Saturation", p.saturation);
        settings::SetFloat("Gamma", p.gamma);
        settings::SetFloat("SharpenAmount", p.sharpen);
        settings::SetFloat("VignetteStrength", p.vignette);
        settings::SetFloat("GrainAmount", p.grain);
        settings::SetFloat("Highlights", p.highlights);
        settings::SetFloat("Shadows", p.shadows);
        settings::SetFloat("MidtoneContrast", p.midtoneContrast);
        settings::SetFloat("HueShift", p.hueShift);
        settings::Save();
    }
}

void SaveCustomPreset()
{
    using namespace settings;
    SetFloat("CustomExposure", g_settings.exposure);
    SetFloat("CustomTemperature", g_settings.temperature);
    SetFloat("CustomTint", g_settings.tint);
    SetFloat("CustomBrightness", g_settings.brightness);
    SetFloat("CustomContrast", g_settings.contrast);
    SetFloat("CustomSaturation", g_settings.saturation);
    SetFloat("CustomGamma", g_settings.gamma);
    SetFloat("CustomSharpen", g_settings.sharpenAmount);
    SetFloat("CustomVignette", g_settings.vignetteStrength);
    SetFloat("CustomGrain", g_settings.grainAmount);
    SetFloat("CustomHighlights", g_settings.highlights);
    SetFloat("CustomShadows", g_settings.shadows);
    SetFloat("CustomMidtoneContrast", g_settings.midtoneContrast);
    SetFloat("CustomHueShift", g_settings.hueShift);
    SetBool("CustomSaved", true);
}

bool LoadCustomPreset(Preset& out)
{
    using namespace settings;
    auto clamp = [](float v, float lo, float hi) {
        if (!(v == v))
            return lo;
        return v < lo ? lo : (v > hi ? hi : v);
    };
    out.name = i18n::Key::PresetCustom;
    out.exposure = clamp(GetFloat("CustomExposure", g_settings.exposure), -3.0f, 3.0f);
    out.temperature = clamp(GetFloat("CustomTemperature", g_settings.temperature), -1.0f, 1.0f);
    out.tint = clamp(GetFloat("CustomTint", g_settings.tint), -1.0f, 1.0f);
    out.brightness = clamp(GetFloat("CustomBrightness", g_settings.brightness), -1.0f, 1.0f);
    out.contrast = clamp(GetFloat("CustomContrast", g_settings.contrast), 0.0f, 2.0f);
    out.saturation = clamp(GetFloat("CustomSaturation", g_settings.saturation), 0.0f, 2.0f);
    out.gamma = clamp(GetFloat("CustomGamma", g_settings.gamma), 0.5f, 2.0f);
    out.sharpen = clamp(GetFloat("CustomSharpen", g_settings.sharpenAmount), 0.0f, 5.0f);
    out.vignette = clamp(GetFloat("CustomVignette", g_settings.vignetteStrength), 0.0f, 1.0f);
    out.grain = clamp(GetFloat("CustomGrain", g_settings.grainAmount), 0.0f, 0.5f);
    out.highlights = clamp(GetFloat("CustomHighlights", 0.0f), -1.0f, 1.0f);
    out.shadows = clamp(GetFloat("CustomShadows", 0.0f), -1.0f, 1.0f);
    out.midtoneContrast = clamp(GetFloat("CustomMidtoneContrast", 1.0f), 0.5f, 1.5f);
    out.hueShift = clamp(GetFloat("CustomHueShift", 0.0f), -1.0f, 1.0f);
    return GetBool("CustomSaved", false);
}

RuntimeState RuntimeStatus()
{
    if (!g_settings.enabled)
        return RuntimeState::Disabled;
    if (g_compareActive.load(std::memory_order_relaxed))
        return RuntimeState::Comparing;
    if (!shaders::NeedsFilter(g_settings))
        return RuntimeState::Passthrough;
    if (g_pipelineFailed.load(std::memory_order_relaxed))
        return RuntimeState::PipelineFailed;

    // A recent filtered frame is the strongest signal and works for every
    // backend (Vulkan does not use the DXGI swapchain counter).
    const unsigned long long last = g_lastFilteredTick.load(std::memory_order_relaxed);
    if (last != 0 && GetTickCount64() - last <= 3000)
        return RuntimeState::Running;
    if (hooks::HookedSwapChainCount() <= 0)
        return RuntimeState::WaitingForSwapchain;
    return RuntimeState::WaitingForFirstFrame;
}


} // namespace filter
} // namespace cfx
