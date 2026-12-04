// Shared preset table for the standalone menu and the OptiScaler tab.
// Keeping one copy here prevents the two menus from drifting apart.
#pragma once

#include "i18n.h"

namespace cfx {

struct Preset {
    i18n::Key name;
    float exposure, temperature, tint, brightness, contrast, saturation, gamma;
    float sharpen, vignette, grain;
};

// Looks tuned against the current slider mapping. These are ordinary UI
// values: what the sliders show is what the preset applies.
inline constexpr Preset kPresets[] = {
    // Default: exactly neutral; picking it removes the previous look.
    { i18n::Key::PresetPick, 0.00f, 0.00f, 0.00f, 0.00f, 1.00f, 1.00f, 1.00f, 0.00f, 0.00f, 0.00f },
    // Warm / 暖阳: golden hour, slightly lifted exposure, soft vignette.
    { i18n::Key::PresetWarm, 0.30f, 0.20f, 0.00f, 0.00f, 1.20f, 1.25f, 1.00f, 0.30f, 0.35f, 0.00f },
    // Cool / 冷调: blue hour, neutral exposure, a touch of teal tint.
    { i18n::Key::PresetCool, 0.00f, -0.20f, -0.05f, 0.00f, 1.25f, 1.30f, 1.00f, 0.20f, 0.25f, 0.00f },
    // Vintage / 复古: faded, warm, low saturation, stronger vignette + grain.
    { i18n::Key::PresetVintage, -0.05f, 0.12f, 0.00f, -0.15f, 1.30f, 0.72f, 1.05f, 0.10f, 0.55f, 0.18f },
    // Black & White / 黑白: grayscale with a contrast lift and light grain.
    { i18n::Key::PresetBW, 0.00f, 0.00f, 0.00f, 0.00f, 1.30f, 0.00f, 1.00f, 0.40f, 0.40f, 0.12f },
};

inline constexpr int kPresetCount = static_cast<int>(sizeof(kPresets) / sizeof(kPresets[0]));

} // namespace cfx
