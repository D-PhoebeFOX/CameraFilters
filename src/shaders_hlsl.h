// CameraFilters - shared HLSL sources and the constant buffer layout used by
// the D3D11 and D3D12 renderers (identical layout in both APIs).
#pragma once

#include <stdint.h>

namespace cfx {
struct Settings;

namespace shaders {

extern const char* kVsSrc;     // fullscreen triangle
extern const char* kPsFinal;   // color grade + DoF + LUT + vignette
extern const char* kPsBright;  // bloom brightpass (writes half-res)
extern const char* kPsBlurH;   // separable gaussian, horizontal
extern const char* kPsBlurV;   // separable gaussian, vertical
extern const char* kPsComposite; // sharpen/CAS + clarity + bloom + HDR tonemap + grain

enum {
    FLAG_SHARPEN = 1,
    FLAG_VIGNETTE = 2,
    FLAG_GRAIN = 4,
    FLAG_LUT = 8,
    FLAG_HDR = 16,
    FLAG_BLOOM = 32,
    FLAG_DOF = 64,
    FLAG_PQ = 128,
    FLAG_CAS = 256,
    FLAG_DEBAND = 512,
    FLAG_CLARITY = 1024,
    FLAG_VIBRANCE = 2048,
    FLAG_LGG = 4096,
    FLAG_LEVELS = 8192,
    FLAG_SRGB = 16384,
    FLAG_SCRGB = 32768,
    FLAG_AUTOHDR = 65536,
    FLAG_SDR_IN_HDR = 131072,
    FLAG_HUD_PROTECT = 262144,
    FLAG_HUD_GRADE_EDGES = 524288,
    // Single-pass path: the final pass also tone maps and encodes for display,
    // so the composite is skipped (renderer copies rt1 to the back buffer).
    FLAG_MERGED = 1048576,
    FLAG_HUD_DEBUG = 2097152,
    FLAG_HUD_HALF = 4194304,
    FLAG_GRADE_EXT = 8388608,   // highlights/shadows/midtone/hue active
    FLAG_LUT_TETRA = 16777216,  // tetrahedral LUT interpolation
    FLAG_GRAIN_FILM = 33554432, // RenoDX-style film grain
    FLAG_RENODRT = 67108864,    // RenoDRT already produced display-relative output
    FLAG_AUTOHDR_LUMA_ALPHA = 134217728, // FP16 intermediate stores post-grade luma in alpha
    FLAG_HUD_EDGE_ONLY = 268435456, // AutoHDR is the only mask consumer: skip the text taps
    FLAG_CHROMA = 536870912, // radial chromatic aberration
    FLAG_HDR_SUN = 1073741824, // screen-space highlight glow
};

// Matches the HLSL cbuffer CBFilters layout exactly (352 bytes).
struct CB {
    int flags;
    float frame;
    float exposure;
    float temperature;
    float tint;
    float brightness;
    float contrast;
    float saturation;
    float gamma;
    float sharpenAmount;
    float sharpenRadius;
    float vignetteStrength;
    float vignetteRadius;
    float padRow3a;
    float padRow3b;
    float padRow3c;
    float vcR;
    float vcG;
    float vcB;
    float exposureGain; // precomputed exp2(TuneExposure(exposure))
    float grainAmount;
    float lutSize;
    float tsX;
    float tsY;
    float bloomThreshold;
    float bloomIntensity;
    float bloomRadius;
    float dofStrength;
    float dofFocusX;
    float dofFocusY;
    float dofFocusRadius;
    float dofBlurScale;
    // HDR10 (PQ) / scRGB tone mapping. paperWhite/peakNits are in nits;
    // black/local are 0..1 paper-white-relative.
    float hdrPaperWhite;
    float hdrPeakNits;
    float hdrBlack;
    float hdrLocal;
    float hdrLocalRadius;
    float autoHdrStrength;
    float autoHdrTarget;
    float hdrBoost;
    // Precomputed white-balance gains (linear path): R/B from temperature,
    // G from tint. Saves 4 exp2 calls per pixel.
    float tempGainR;
    // Advanced color: lift/gamma/gain (RGB), levels, tone curve, clarity,
    // deband and multi-scale bloom.
    float lggLiftR, lggLiftG, lggLiftB, gamutMap;
    float lggGammaR, lggGammaG, lggGammaB, tintGainG;
    float lggGainR, lggGainG, lggGainB, tempGainB;
    float levelBlack, levelWhite, levelMid, curveStrength;
    float toneCurve, clarityStrength, clarityRadius, debandThreshold;
    float debandRadius, multiScaleBloom, hudProtect, hudMargin;
    // RenoDX-inspired additions. Neutral defaults keep the old image.
    float highlights, shadows, midtoneContrast, hueShift;
    float lutStrength, lutInterp, lutSpace, debugView;
    float renoDrtMidGray, renoDrtDechroma, renoDrtFlare, renoDrtHueCorrection;
    float renoDrtScaling, renoDrtWhiteClip, renoDrtToneMap, renoDrtHueMethod;
    float lutBrightness, chromaAmount, lensDistortion, hdrSun;
    float hdrSunRadius, hdrSunThreshold, gamutExpand;
    float anamorphic, halation, glowPad0, glowPad1;
    float ditherAmount, ditherPad0, ditherPad1, ditherPad2;
    float depthFog, depthFogStart, depthFogEnd, depthSkyTint;
    float depthReversed, depthAvailable, depthNear, depthFar;
    float depthFocus, depthRange, depthBlur, depthDof;
};
// The D3D12 ring buffer still aligns every slice to 256 bytes.
static_assert(sizeof(CB) == 432, "CB layout must match the HLSL cbuffer");
static_assert(sizeof(CB) <= 512, "D3D12 CB slice must hold the whole struct");

// Perceptual smoothing applied on the CPU before values reach the shader.
// The UI keeps a readable range, but exposure/brightness are scaled down so a
// small slider move no longer turns the image into a flashbang (worst case on
// an HDR/PQ swap chain, where old values added in PQ space were huge).
inline float TuneExposure(float v)
{
    return v * 0.5f; // slider +-3 -> +-1.5 stops
}
inline float TuneBrightness(float v)
{
    return v * 0.15f; // slider +-1 -> +-0.15 in shader space
}
// UI mappings: the sliders keep their readable ranges while the shader gets a
// scaled value, so small drags do not crush the image. The range is wide
// enough that presets and manual tweaks can be seen without maxing out.
inline float TuneContrast(float v)
{
    // UI 0..2 -> 0.60..1.40; still gentler than 1:1, but a 1.0 -> 1.1 drag is
    // ~4% (was ~1%) and presets have visible headroom again.
    return 1.0f + (v - 1.0f) * 0.40f;
}
inline float TuneHdrBlack(float v)
{
    // The shader compresses the whole range by 1/(1-black), so even 0.05 was
    // very visible. 0.15x makes the slider gentle across its whole travel.
    return v * 0.15f; // 0..0.1 -> 0..0.015
}
inline float TuneLggGamma(float v)
{
    return 1.0f + (v - 1.0f) * 0.4f; // 0.2..3.0 -> 0.68..1.8
}
// Saturation: 0 stays grayscale and 1 stays neutral, but the useful travel is
// restored. Desaturation is now 1:1 (0.75 is 0.75 again) and the upper half
// reaches 1.75 at the right end instead of 1.5.
inline float TuneSaturation(float v)
{
    if (v <= 0.0f)
        return 0.0f;
    if (v <= 1.0f)
        return v;
    float t = (v > 2.0f ? 2.0f : v) - 1.0f; // 0..1
    return 1.0f + t * 0.75f;                // 1 -> 1, 2 -> 1.75
}

struct CBFormatFlags {
    bool isPq = false;
    bool isScRgb = false;
    bool isSrgbUnorm = false;
    // 10-bit swap chain format. Used only to let an explicit HdrMode override
    // the conservative SDR color-space fallback when SetColorSpace1 was missed.
    bool isTenBit = false;
    // True when QuerySwapChainColorSpace (DXGI) / the Vulkan format list gave
    // us the real container colour space. This describes the *game's input*,
    // not the container we ask DXGI to present.
    bool colorSpaceKnown = false;
    // Display HDR state, used only for diagnostics / the UI readout.
    bool displayHdr = false;
    // The output container we encode into. True = HDR10 PQ (the renderer has
    // switched the swap chain with SetColorSpace1), false = SDR/G22.
    bool outputPq = false;
    // Renderer supports the single-pass display path (final writes rt1, then a
    // cheap copy to the back buffer). Vulkan stays two-pass for now.
    bool allowMerged = false;
    // D3D11/D3D12 final shaders can evaluate AutoHDR's local estimate from the
    // original input. Backends without that path must keep the composite pass.
    bool allowAutoHdrMerged = false;
    // The full-resolution intermediate can carry post-grade luma in alpha,
    // avoiding four RGB PQ decodes in the AutoHDR composite.
    bool autoHdrLumaAlpha = false;
    // True when the renderer has a real depth SRV for this frame.
    bool depthAvailable = false;
};

// Shared constant-buffer builder used by D3D11, D3D12, and Vulkan renderers.
void FillCB(CB& cb, const Settings& s, uint32_t frame, uint32_t width, uint32_t height,
            int lutSize, float peakNits, const CBFormatFlags& fmtFlags, bool alreadyEffective = false);

// True when at least one effect would change the image. When false the
// renderers bypass the filter completely (zero extra GPU passes).
bool NeedsFilter(const Settings& s);
// Resolve additive quality and adaptive tier once per frame. Renderers use the
// same snapshot for resource planning and shader constants.
Settings EffectiveSettings(const Settings& s);
// True when AutoHDR can be fused into the final pass. The fused estimate uses
// the original source luminance (D3D11/D3D12), which lets grading, sharpen,
// LUT, DoF and the other final-pass effects stay single-pass. Bloom and HDR
// local tone mapping are still excluded by FillCB because they need the graded
// source.
bool CanMergeAutoHdr(const Settings& s);

// Effective PQ output decision. SetColorSpace1 is not always observed, so a
// 10-bit UNORM swap chain defaults to SDR unless the user explicitly selects
// HDR10/AutoHDR. Shared by FillCB and the histogram readback paths.
bool IsPqOutput(const Settings& s, const CBFormatFlags& fmtFlags);

// RenoDRT hue correction only changes pixels on the per-channel tone-map path
// (RenoDrtScaling != 0). With the default luminance-preserving scaling the
// output is a scalar multiple of the input, so OkLab chroma stays parallel and
// the hue correction is an exact identity; the shader skips the whole chroma
// block there. Keep this predicate and the HLSL/GLSL condition in sync.
inline bool RenoDrtHueActive(float hueCorrection, int scaling)
{
    return scaling != 0 && hueCorrection > 0.001f;
}

} // namespace shaders
} // namespace cfx
