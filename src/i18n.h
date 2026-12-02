// CameraFilters - UI strings (English).
#pragma once

namespace cfx {
namespace i18n {

// All menu strings as enum keys. The table lives in i18n.cpp.
enum class Key {
    Title,
    EnableFilters,
    EnableTooltip,
    PresetSection,
    PresetPick,
    PresetWarm,
    PresetCool,
    PresetCinematic,
    PresetVintage,
    PresetBW,
    PresetTooltip,
    ColorSection,
    Exposure,
    Temperature,
    Tint,
    Brightness,
    Contrast,
    Saturation,
    Gamma,
    SharpenSection,
    SharpenAmount,
    SharpenRadius,
    SharpenTooltip,
    VignetteSection,
    VignetteStrength,
    VignetteRadius,
    VignetteColor,
    GrainSection,
    GrainAmount,
    GrainTooltip,
    BloomSection,
    BloomEnable,
    BloomThreshold,
    BloomIntensity,
    BloomRadius,
    DofSection,
    DofEnable,
    DofStrength,
    DofFocusX,
    DofFocusY,
    DofFocusRadius,
    DofBlurScale,
    DofTooltip,
    LutSection,
    LutPath,
    LutReload,
    LutClear,
    LutTooltip,
    LutLoaded,
    LutLoadFailed,
    LutCleared,
    OtherSection,
    SaveSettings,
    SaveDone,
    ResetDefaults,
    ResetDone,
    StatusHooked,
    StatusNoSwapchain,
    StatusD3D11Only,
    ApiLabel,
    MenuHint,
    MenuHintPlugin,
    KeyCount,
};

// Returns the string for the given key.
const char* Tr(Key key);

} // namespace i18n
} // namespace cfx
