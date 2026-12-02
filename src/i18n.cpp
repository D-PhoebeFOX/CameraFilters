// CameraFilters - UI strings (English).
#include <cstddef>

#include "i18n.h"

namespace cfx {
namespace i18n {

namespace {

const char* kEnglish[] = {
    "Camera Filters",            // Title
    "Enable camera filters",     // EnableFilters
    "Filters are applied to the final frame before Present", // EnableTooltip
    "Presets",                   // PresetSection
    "Pick preset...",            // PresetPick
    "Warm",                      // PresetWarm
    "Cool",                      // PresetCool
    "Cinematic",                 // PresetCinematic
    "Vintage",                   // PresetVintage
    "Black & White",             // PresetBW
    "Presets override color/sharpen/vignette/grain parameters only", // PresetTooltip
    "Color",                     // ColorSection
    "Exposure",                  // Exposure
    "Temperature",               // Temperature
    "Tint",                      // Tint
    "Brightness",                // Brightness
    "Contrast",                  // Contrast
    "Saturation",                // Saturation
    "Gamma",                     // Gamma
    "Sharpen",                   // SharpenSection
    "Sharpen amount",            // SharpenAmount
    "Sharpen radius",            // SharpenRadius
    "Unsharp mask applied on the final frame", // SharpenTooltip
    "Vignette",                  // VignetteSection
    "Vignette strength",         // VignetteStrength
    "Vignette radius",           // VignetteRadius
    "Vignette color",            // VignetteColor
    "Film grain",                // GrainSection
    "Grain amount",              // GrainAmount
    "Animated noise, random per frame", // GrainTooltip
    "Bloom",                     // BloomSection
    "Enable bloom",              // BloomEnable
    "Bloom threshold",           // BloomThreshold
    "Bloom intensity",           // BloomIntensity
    "Bloom radius",              // BloomRadius
    "Depth of field",            // DofSection
    "Enable DoF",                // DofEnable
    "DoF strength",              // DofStrength
    "Focus X",                   // DofFocusX
    "Focus Y",                   // DofFocusY
    "Focus radius",              // DofFocusRadius
    "Blur scale",                // DofBlurScale
    "Screen-space approximation: blurs everything outside the focus circle (no game depth buffer needed)", // DofTooltip
    "LUT (.cube)",               // LutSection
    "LUT file path",             // LutPath
    "Reload LUT",                // LutReload
    "Clear LUT",                 // LutClear
    "3D .cube file, e.g. the LUTs used by Reshade", // LutTooltip
    "LUT loaded",                // LutLoaded
    "LUT load failed: ",         // LutLoadFailed
    "LUT cleared",               // LutCleared
    "Other",                     // OtherSection
    "Save settings",             // SaveSettings
    "Settings saved",            // SaveDone
    "Reset defaults",            // ResetDefaults
    "Defaults restored",         // ResetDone
    "Hooked %d swapchain(s)",    // StatusHooked
    "No swapchain captured yet (injected when the game creates its D3D11 device)", // StatusNoSwapchain
    "D3D11 renderer: skip",      // StatusD3D11Only
    "API",                       // ApiLabel
    "F12: toggle menu",          // MenuHint
    "Insert: open OptiScaler menu -> Camera Filters", // MenuHintPlugin
};

static_assert(sizeof(kEnglish) / sizeof(kEnglish[0]) == static_cast<size_t>(Key::KeyCount),
              "English string table out of sync");

} // namespace

const char* Tr(Key key)
{
    const size_t idx = static_cast<size_t>(key);
    if (idx >= static_cast<size_t>(Key::KeyCount))
        return "";
    return kEnglish[idx];
}

} // namespace i18n
} // namespace cfx
