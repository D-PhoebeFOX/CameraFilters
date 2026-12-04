// CameraFilters - shared filter settings and renderer abstraction.
//
// Renderers (D3D11 / D3D12 / Vulkan) all read g_settings and implement the
// Renderer interface below; the hook layer picks the right one based on the
// device behind the swapchain and calls ApplyAndDrawMenu() before Present.
#pragma once

#include <stddef.h>
#include <stdint.h>
#include <vector>

#include "presets.h"

struct IDXGISwapChain;

namespace cfx {

enum class RenderApi {
    None = 0,
    D3D11 = 1,
    D3D12 = 2,
    Vulkan = 3,
};

struct Settings {
    bool enabled = true;

    // Color
    float exposure = 0.0f;
    float temperature = 0.0f;
    float tint = 0.0f;
    float brightness = 0.0f;
    float contrast = 1.0f;
    float saturation = 1.0f;
    float gamma = 1.0f;

    // Sharpen
    float sharpenAmount = 0.0f;
    float sharpenRadius = 1.0f;

    // Vignette
    float vignetteStrength = 0.0f;
    float vignetteRadius = 1.0f;
    float vignetteColor[4] = { 0.0f, 0.0f, 0.0f, 1.0f };

    // Film grain
    float grainAmount = 0.0f;

    // Bloom (multi-pass)
    bool bloomEnabled = false;
    float bloomThreshold = 1.0f;  // luminance above which the image blooms
    float bloomIntensity = 0.5f;  // composite weight
    float bloomRadius = 1.0f;     // blur radius scale

    // Depth of field (screen-space approximation, no game depth needed)
    bool dofEnabled = false;
    float dofStrength = 0.0f;    // 0..1 blur amount
    float dofFocusX = 0.5f;      // focus circle center (0..1)
    float dofFocusY = 0.5f;
    float dofFocusRadius = 0.25f; // focus circle radius (0..1)
    float dofBlurScale = 1.0f;    // blur radius multiplier

    // HDR10 (PQ) tone mapping. Only active on R10G10B10A2 / A2R10G10B10
    // swap chains (FLAG_PQ). paperWhite/peakNits are in nits.
    float hdrPaperWhite = 203.0f;
    // 0 = display peak (auto); otherwise a manual peak. 1000 is a safe HDR
    // default so a fresh config does not inherit a dim display peak.
    float hdrPeakNits = 1000.0f;
    float hdrBlack = 0.0f;        // 0..0.1 paper-white-relative black point
    float hdrLocal = 0.0f;        // 0..1 local adaptation (0 = neutral)
    float hdrLocalRadius = 4.0f;  // pixels

    // HDR pipeline: 0 = Auto (format-native), 1 = HDR10 PQ, 2 = AutoHDR,
    // 3 = SDR. AutoHDR is a local luminance-adaptive expansion (first version:
    // local analysis, not a histogram).
    int hdrMode = 0;
    float autoHdrStrength = 0.5f; // 0..1, used by mode 2
    float autoHdrTarget = 0.18f;  // paper-white-relative key, 0.10..0.30

    // Gamut mapping: hue/luminance-preserving compression of out-of-gamut
    // colours after grading (0 = off, 1 = full). SDR-in-HDR also converts
    // BT.709 primaries to BT.2020 so SDR does not look oversaturated.
    float gamutMap = 1.0f;

    // UI/HUD protection. Builds a stable screen-space mask (thin high-contrast
    // detail + optional soft edge band) and keeps those pixels out of grading,
    // sharpen, clarity, bloom, grain, vignette and DoF. No temporal data, so it
    // cannot ghost or flicker on its own.
    bool hudProtectEnabled = true;
    float hudProtect = 0.85f;  // 0..1 mask strength
    // Soft screen-edge band, 0..0.25. It applies to the spatial effects
    // (sharpen/clarity/bloom/grain/vignette/DoF) so edge HUD stays clean; the
    // colour grade only skips detected text/icons, so the band never leaves an
    // ungraded frame around the picture.
    float hudMargin = 0.05f;
    // When true, the edge band also skips the colour grade. This protects big
    // flat HUD panels completely, at the cost of a soft ungraded border.
    bool hudGradeEdges = false;
    // Half-rate mask sampling (2x texel step): cheaper/softer edge estimate.
    bool hudHalfRes = false;
    // Debug view: output the detected HUD mask instead of the graded frame.
    bool hudDebug = false;

    // Advanced color
    bool advancedColor = false;   // show/apply Lift/Gamma/Gain + Levels
    float lggLift[3] = { 0.0f, 0.0f, 0.0f };
    float lggGamma[3] = { 1.0f, 1.0f, 1.0f };
    float lggGain[3] = { 1.0f, 1.0f, 1.0f };
    float levelBlack = 0.0f, levelWhite = 1.0f, levelMid = 1.0f;
    int toneCurve = 0;            // 0 off, 1 ACES, 2 Reinhard, 3 filmic
    float curveStrength = 1.0f;
    float clarity = 0.0f;
    float clarityRadius = 2.0f;
    bool debandEnabled = false;
    float debandThreshold = 0.02f;
    float debandRadius = 1.0f;
    bool casEnabled = false;      // sharpen mode: false = unsharp, true = CAS
    bool vibranceMode = false;    // saturation slider: false = saturation, true = vibrance
    bool multiScaleBloom = true;
    // For UNORM swap chains whose content is actually sRGB-encoded. _SRGB
    // formats are already converted by the hardware, so this stays off there.
    bool srgbInput = false;
    // Safety net for frame generation: skip a repeat present of the same back
    // buffer within 1 ms (pathological double-present, not normal frames).
    bool fgDedup = true;
    // Enables GPU timestamp readback (D3D11/D3D12 total filter time).
    bool gpuTiming = false;

    // LUT
    char lutPath[520] = { 0 };

    // Localization. 0 = Auto, 1 = English, 2 = Chinese, 3 = Japanese.
    int language = 0;
    // Font written to OptiScaler.ini [Menu] TTFFontPath (empty = not set).
    char cjkFontPath[520] = { 0 };
};

// Written by the menu thread, read by the present thread. Plain values only;
// a torn read is at worst one frame of stale values.
extern Settings g_settings;

namespace filter {

// Loads settings from the INI (called once at startup).
void LoadSettingsFromIni();
// Writes current settings to the INI.
void SaveSettingsToIni();
// Resets to defaults and persists.
void ResetToDefaults();
// True when the crash guard disabled the filter at startup because the previous
// session ended while it was still filtering. The tab shows a warning so the
// user knows why the image is unchanged.
bool GuardTripped();
// Clears the startup warning once the user has re-enabled the filter.
void ClearGuardTripped();

// One-line runtime state for the menu (shown next to the enable checkbox).
enum class RuntimeState : int {
    Disabled = 0,
    WaitingForSwapchain,
    WaitingForFirstFrame,
    Running,
    PipelineFailed,
    Comparing,
};
RuntimeState RuntimeStatus();
// Called by each renderer when a frame was actually filtered. The menu uses
// the timestamp to distinguish "running" from "enabled but nothing drawn yet".
void NotifyFilteredFrame();
void NotifyPipelineFailed();
void ClearPipelineFailed();

// Saved custom preset (the "Custom" entry in the preset combo).
void SaveCustomPreset();
bool LoadCustomPreset(Preset& out);

// Hold F10 / the compare key to bypass the filter for a before/after look.
bool CompareActive();
void SetCompareActive(bool active);

// Last measured GPU time for the filter passes (milliseconds, 0 = no data).
void SetGpuTimingMs(float ms);
float GpuTimingMs();
// False on backends without GPU timing support (currently Vulkan).
void SetGpuTimingSupported(bool supported);
bool GpuTimingSupported();

// LUT management (parsed on the UI thread, textures created lazily by the renderer).
bool LoadLutFromFile(const char* utf8Path, char* errOut, size_t errSize);
void ClearLut();
bool HasLut();

// Internal snapshot API used by renderers (kept out of the public surface).
namespace detail {
uint64_t LutGeneration();
void GetLutSnapshot(std::vector<float>& outData, int& outSize, uint64_t& outGeneration);
} // namespace detail

} // namespace filter

namespace render {

// A graphics-API specific filter pipeline. Created by the hook layer when the
// swapchain's device type becomes known. All methods are called on the thread
// that presents (usually the game's render thread).
struct Renderer {
    RenderApi api = RenderApi::None;

    // Called from the Present hook before the original Present. Applies the
    // filter passes and draws the menu when it is open.
    virtual void OnPresent(IDXGISwapChain* swapChain) = 0;

    // Called from ResizeBuffers / ResizeBuffers1 BEFORE the original call so
    // renderers can release all outstanding back-buffer references (required
    // by DXGI before ResizeBuffers succeeds).
    virtual void OnPreResize(IDXGISwapChain*) {}

    // Called from the ResizeBuffers / ResizeBuffers1 hook AFTER it succeeds.
    virtual void OnResize(IDXGISwapChain* swapChain) = 0;

    virtual ~Renderer() = default;
};

// Creates the renderer for the device behind the swapchain (or returns null).
Renderer* CreateForSwapChain(IDXGISwapChain* swapChain);

} // namespace render

// Menu (ImGui) --------------------------------------------------------------
namespace menu {

// Initializes ImGui + the Win32 backend once (needs the game window).
// Called by the hook layer when the game window becomes known.
void Init(void* window);

// Makes our ImGui context current. OptiScaler also creates an ImGui context on
// the render thread, so every backend call must switch back to ours first.
void MakeCurrent();

// Enables/disables the standalone F12 overlay. Disabled when OptiScaler
// registered our tab in its own menu, so there is only one ImGui context and
// one window-proc hook in the process.
// logChange=false is used from loader-lock contexts (OptiPluginInit), where
// even opening the log file is unsafe.
void SetStandaloneEnabled(bool enabled, bool logChange = true);
bool StandaloneEnabled();

// Polls the F12 hotkey; called from the present hook every frame.
void PollHotkey();

// True when the menu is open.
bool IsOpen();

// Selects which render backend NewFrame() drives (set by the active renderer).
void SetActiveBackend(RenderApi api);

// Claims / releases ownership of the shared ImGui renderer backend. Claiming
// automatically shuts down any previously active renderer's ImGui backend first
// so switching between primary and FG swap chains never double-initializes ImGui.
void ClaimRendererBackend(void* owner, void (*shutdownFn)(void*));
void ReleaseRendererBackend(void* owner);

// Starts a frame, draws the menu, and calls ImGui::Render().
// Must be followed by the active backend's RenderDrawData on the same thread.
void NewFrame();

// Returns the game window used for input.
void* Window();

// Shows a status line in the LUT section (e.g. load results, save confirmations).
void SetStatus(const char* text);

} // namespace menu

} // namespace cfx
