// D3D12 pixel readback test.
//
// Verifies that the filter actually reaches the back buffer with the right
// shader bindings, not just that the pipeline was created. It clears the frame
// to a saturated orange, forces Saturation=0 through CameraFilters.ini, and
// checks that the presented frame came back grey.
//
// If the D3D12 root signature bound the wrong CBV register (the old b0 vs b10
// bug) or the t10 colour source pointed at the wrong descriptor, this test
// fails even though a "pipeline ready" log line appears.
#include <windows.h>

#include <d3d12.h>
#include <dxgi1_4.h>
#include <d3dx12.h>

#include <cmath>
#include <cstdio>
#include <cstring>

namespace {

const UINT kW = 64;
const UINT kH = 64;
const float kClear[4] = { 0.8f, 0.2f, 0.1f, 1.0f };
const float kBlack[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
const float kWhite[4] = { 1.0f, 1.0f, 1.0f, 1.0f };
const float kGray[4] = { 0.5f, 0.5f, 0.5f, 1.0f };
const float kRed[4] = { 1.0f, 0.0f, 0.0f, 1.0f };
// PQ(100 nits) on an HDR10 swap chain (0.5092 in 0..1 PQ code space).
const float kPq100[4] = { 0.5092f, 0.5092f, 0.5092f, 1.0f };
// PQ(1000 nits) on an HDR10 swap chain (~0.7518 in 0..1 PQ code space).
const float kPq1000[4] = { 0.7518f, 0.7518f, 0.7518f, 1.0f };
// PQ(20 nits), used to verify that AutoHDR actually lifts a dark HDR input.
const float kPq20[4] = { 0.3570f, 0.3570f, 0.3570f, 1.0f };

LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    return DefWindowProcW(hwnd, msg, wp, lp);
}

HWND CreateHiddenWindow()
{
    WNDCLASSEXW wc = {};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = &WndProc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = L"CameraFiltersPixelTest";
    RegisterClassExW(&wc);
    return CreateWindowExW(0, wc.lpszClassName, L"CameraFilters pixel test", WS_OVERLAPPEDWINDOW, 0, 0, kW, kH,
                           nullptr, nullptr, wc.hInstance, nullptr);
}

void WriteTestIni(const char* mode)
{
    // Settings are read once by LoadSettingsOnce, so this must run before the
    // ASI is loaded.
    FILE* f = nullptr;
    if (fopen_s(&f, "CameraFilters.ini", "w") != 0 || !f)
        return;
    if (strcmp(mode, "neutral") == 0) {
        fprintf(f,
                "[CameraFilters]\n"
                "Enable=1\n"
                "Exposure=0\nTemperature=0\nTint=0\nBrightness=0\n"
                "Contrast=1\nSaturation=1\nGamma=1\n"
                "SharpenAmount=0\nVignetteStrength=0\nGrainAmount=0\n"
                "BloomEnable=0\nDofEnable=0\n"
                "HdrHistogram=0\nLutPath=\n");
    } else if (strcmp(mode, "bloom") == 0 || strncmp(mode, "bloom-", 6) == 0) {
        const int ds = (strcmp(mode, "bloom-quarter") == 0 || strcmp(mode, "bloom-compact") == 0)
                           ? 4
                           : (strcmp(mode, "bloom-eighth") == 0 ? 8 : 2);
        const int compact = strcmp(mode, "bloom-compact") == 0 ? 1 : 0;
        fprintf(f,
                "[CameraFilters]\n"
                "Enable=1\n"
                "Exposure=0\nTemperature=0\nTint=0\nBrightness=0\n"
                "Contrast=1\nSaturation=1\nGamma=1\n"
                "SharpenAmount=0\nVignetteStrength=0\nGrainAmount=0\n"
                "BloomEnable=1\nBloomThreshold=0.2\nBloomIntensity=1\nBloomRadius=2\n"
                "BloomDownscale=%d\nBloomCompact=%d\n"
                "DofEnable=0\nLutPath=\n",
                ds, compact);
    } else if (strcmp(mode, "detail") == 0) {
        // Static grey + CAS sharpen: a uniform frame must stay at ~82 grey and
        // exercise the lightweight Detail single-pass shader variant.
        fprintf(f,
                "[CameraFilters]\n"
                "Enable=1\n"
                "Exposure=0\nTemperature=0\nTint=0\nBrightness=0\n"
                "Contrast=1\nSaturation=0\nGamma=1\n"
                "SharpenAmount=1\nSharpenRadius=1\nCasEnable=1\n"
                "VignetteStrength=0\nGrainAmount=0\n"
                "BloomEnable=0\nDofEnable=0\n"
                "HudProtectEnable=0\nHdrMode=0\nHdrHistogram=0\nLutPath=\n");
    } else if (strcmp(mode, "baked-lut") == 0 || strcmp(mode, "baked-lut-65") == 0) {
        // Neutral static grade math baked into the internal LUT: saturation 0
        // must give the same Rec.709 grey as the direct path (~82).
        fprintf(f,
                "[CameraFilters]\n"
                "Enable=1\n"
                "Exposure=0\nTemperature=0\nTint=0\nBrightness=0\n"
                "Contrast=1\nSaturation=0\nGamma=1\n"
                "SharpenAmount=0\nVignetteStrength=0\nGrainAmount=0\n"
                "BloomEnable=0\nDofEnable=0\n"
                "HudProtectEnable=0\nHdrMode=0\nHdrHistogram=0\n"
                "InternalLutMode=%d\nLutPath=\n",
                strcmp(mode, "baked-lut-65") == 0 ? 2 : 1);
    } else if (strcmp(mode, "cinematic-sun") == 0) {
        // White left half, black right half. The glow must bleed into the
        // black half; without the HDR-sun shader that pixel stays at 0.
        fprintf(f,
                "[CameraFilters]\n"
                "Enable=1\n"
                "Exposure=0\nTemperature=0\nTint=0\nBrightness=0\n"
                "Contrast=1\nSaturation=1\nGamma=1\n"
                "SharpenAmount=0\nVignetteStrength=0\nGrainAmount=0\n"
                "BloomEnable=0\nDofEnable=0\n"
                "HdrSun=1\nHdrSunRadius=16\nHdrSunThreshold=0.5\n"
                "ChromaAmount=0\nLensDistortion=0\nAnamorphic=0\nHalation=0\n"
                "ForceFilter=1\nLutPath=\n");
    } else if (strcmp(mode, "depth-fog") == 0 || strcmp(mode, "depth-fog-near") == 0 ||
               strcmp(mode, "depth-fog-mid") == 0 || strcmp(mode, "depth-fog-far") == 0 ||
               strcmp(mode, "depth-off") == 0 || strcmp(mode, "depth-deny") == 0) {
        fprintf(f,
                "[CameraFilters]\n"
                "Enable=1\n"
                "Exposure=0\nTemperature=0\nTint=0\nBrightness=0\n"
                "Contrast=1\nSaturation=1\nGamma=1\n"
                "SharpenAmount=0\nVignetteStrength=0\nGrainAmount=0\n"
                "BloomEnable=0\nDofEnable=0\n"
                "ToneCurve=0\nHdrMode=0\nHdrContainer=0\nHdrHistogram=0\n"
                "DepthEnable=%d\nDepthFog=1\nDepthFogStart=25\nDepthFogEnd=120\nDepthSkyTint=0\n"
                "DepthNear=0.1\nDepthFar=0\nDepthReversed=1\n"
                "ForceFilter=1\nLutPath=\n",
                strcmp(mode, "depth-off") == 0 ? 0 : 1);
    } else if (strcmp(mode, "hdr") == 0 || strcmp(mode, "hdr-exp") == 0 ||
               strcmp(mode, "autohdr") == 0 || strcmp(mode, "autohdr-dark") == 0 ||
               strcmp(mode, "autohdr-radius") == 0 || strcmp(mode, "autohdr-strong") == 0 ||
               strcmp(mode, "autohdr-fused") == 0 || strcmp(mode, "autohdr-fused-boost") == 0 ||
               strcmp(mode, "hdr-boost") == 0 || strcmp(mode, "hdr-peak") == 0 ||
               strcmp(mode, "hdr-mode1") == 0 || strcmp(mode, "hdr-mode1-neutral") == 0 ||
               strcmp(mode, "hdr-sdr") == 0 ||
               strcmp(mode, "hdr-paper") == 0 || strcmp(mode, "hdr-known-sdr") == 0 ||
               strcmp(mode, "hdr-unknown-auto") == 0 || strcmp(mode, "hdr-unknown-mode1") == 0 ||
               strcmp(mode, "hdr-unknown-autohdr") == 0 ||
               strcmp(mode, "hdr-reno") == 0 || strcmp(mode, "hdr-reno-daniele") == 0 ||
               strcmp(mode, "hdr-reno-neutwo") == 0 || strcmp(mode, "hdr-sdr-reno") == 0 ||
               strcmp(mode, "hdr-reno-black") == 0 || strcmp(mode, "hdr-reno-local") == 0 ||
               strcmp(mode, "autohdr-reno") == 0) {
        // HDR10 PQ: neutral grade, 100-nit input below the knee. hdr-exp adds
        // one slider unit of exposure (0.5 stop after TuneExposure). autohdr
        // enables the local adaptive path; 100 nits is already above the 0.18
        // target, so the gain must stay 1.0 (no darkening). hdr-mode1 forces
        // native HDR; hdr-sdr treats the PQ value as sRGB SDR.
        //
        // hdr-known-sdr declares a G22 (SDR) swap-chain colour space and then
        // selects HDR10 PQ with container=Auto. The known container must win:
        // the PQ value is graded as SDR, so this also guards against decoding
        // an SDR frame as PQ.
        const bool renoReno = strcmp(mode, "hdr-reno") == 0 || strcmp(mode, "autohdr-reno") == 0 ||
                              strcmp(mode, "hdr-sdr-reno") == 0 || strcmp(mode, "hdr-reno-black") == 0 ||
                              strcmp(mode, "hdr-reno-local") == 0;
        const bool renoDaniele = strcmp(mode, "hdr-reno-daniele") == 0;
        const bool renoNeutwo = strcmp(mode, "hdr-reno-neutwo") == 0;
        const bool renoMode = renoReno || renoDaniele || renoNeutwo;
        const int renoToneMap = renoDaniele ? 1 : (renoNeutwo ? 2 : 0);
        const int hdrMode = (strcmp(mode, "autohdr") == 0 || strcmp(mode, "autohdr-dark") == 0 ||
                             strcmp(mode, "autohdr-radius") == 0 || strcmp(mode, "autohdr-strong") == 0 ||
                             strcmp(mode, "autohdr-fused") == 0 ||
                             strcmp(mode, "autohdr-fused-boost") == 0 ||
                             strcmp(mode, "autohdr-reno") == 0 || strcmp(mode, "hdr-unknown-autohdr") == 0)
                                ? 2
                                : (strcmp(mode, "hdr-sdr") == 0 || strcmp(mode, "hdr-sdr-reno") == 0
                                       ? 3
                                       : (strcmp(mode, "hdr-unknown-auto") == 0 ? 0 : 1));
        const int hdrContainer = (strcmp(mode, "hdr-known-sdr") == 0 || strcmp(mode, "hdr-boost") == 0 ||
                                  strcmp(mode, "autohdr-fused-boost") == 0 ||
                                  strcmp(mode, "hdr-mode1-neutral") == 0 ||
                                  strcmp(mode, "hdr-unknown-auto") == 0 ||
                                  strcmp(mode, "hdr-unknown-mode1") == 0 ||
                                  strcmp(mode, "hdr-unknown-autohdr") == 0)
                                     ? 0
                                     : 1;
        const int legacyAutoHdr = hdrMode == 2 ? 1 : 0;
        // SDR promotion fixtures need a fixed paper white on every desktop.
        // 202 is within 0.001 PQ of the old 203-nit reference but explicitly
        // manual. test_perf separately checks the desktop-following default.
        const int paperWhite = strcmp(mode, "hdr-paper") == 0 ? 400 :
                               (hdrContainer == 0 && hdrMode != 0 ? 202 : 203);
        const float hdrBlack = strcmp(mode, "hdr-reno-black") == 0 ? 0.1f : 0.0f;
        const float hdrLocal = strcmp(mode, "hdr-reno-local") == 0 ? 1.0f : 0.0f;
        const int hdrLocalRadius = strcmp(mode, "autohdr-radius") == 0 ? 1 : 16;
        const float autoHdrStrength = (strcmp(mode, "autohdr-radius") == 0 ||
                                       strcmp(mode, "autohdr-strong") == 0)
                                          ? 1.0f
                                          : 0.5f;
        const float autoHdrTarget = (strcmp(mode, "autohdr-radius") == 0 ||
                                     strcmp(mode, "autohdr-strong") == 0)
                                        ? 0.30f
                                        : 0.18f;
        const int peakNits = strcmp(mode, "hdr-peak") == 0 ? 418 : 1000;
        const float hdrBoost = strcmp(mode, "hdr-boost") == 0 ? 2.5f
                               : strcmp(mode, "autohdr-fused") == 0 ? 1.0f
                                                                    : 1.5f;
        const char* hdrExtra = (strcmp(mode, "autohdr-fused") == 0 ||
                                strcmp(mode, "autohdr-fused-boost") == 0)
                                   ? "HudProtectEnable=0\n"
                                   : "";
        char renoIni[256] = {};
        if (renoMode) {
            snprintf(renoIni, sizeof(renoIni),
                     "ToneCurve=8\nCurveStrength=1\nRenoDrtScaling=0\nRenoDrtToneMap=%d\n"
                     "RenoDrtHueMethod=0\n",
                     renoToneMap);
        }
        fprintf(f,
                "[CameraFilters]\n"
                "Enable=1\n"
                "Exposure=%d\nTemperature=0\nTint=0\nBrightness=0\n"
                "Contrast=1\nSaturation=1\nGamma=1\n"
                "SharpenAmount=0\nVignetteStrength=0\nGrainAmount=0\n"
                "BloomEnable=0\nDofEnable=0\n"
                 "HdrPaperWhite=%d\nHdrPeakNits=%d\nHdrBlack=%.3f\nHdrLocal=%.2f\nHdrLocalRadius=%d\n"
                 "HdrMode=%d\nHdrContainer=%d\nAutoHdr=%d\nAutoHdrStrength=%.2f\nAutoHdrTarget=%.2f\n"
                 "HdrBoost=%.2f\n"
                 "%s"
                 "%s"
                 "ForceFilter=%d\nLutPath=\n",
                (strcmp(mode, "hdr-exp") == 0 || strcmp(mode, "hdr-known-sdr") == 0 ||
                 strcmp(mode, "hdr-unknown-auto") == 0 || strcmp(mode, "hdr-unknown-mode1") == 0)
                    ? 1
                    : 0,
                 paperWhite, peakNits, hdrBlack, hdrLocal, hdrLocalRadius, hdrMode, hdrContainer,
                  legacyAutoHdr, autoHdrStrength, autoHdrTarget, hdrBoost, hdrExtra, renoIni,
                 strcmp(mode, "hdr-mode1-neutral") == 0 ? 0 : 1);
    } else if (strcmp(mode, "advanced") == 0) {
        // All new color paths enabled but neutral: a uniform image must pass
        // through unchanged (verifies deband/CAS/clarity/vibrance/LGG wiring).
        fprintf(f,
                "[CameraFilters]\n"
                "Enable=1\n"
                "Exposure=0\nTemperature=0\nTint=0\nBrightness=0\n"
                "Contrast=1\nSaturation=1\nGamma=1\n"
                "SharpenAmount=1\nSharpenRadius=1\n"
                "CasEnable=1\nDebandEnable=1\nDebandThreshold=0.02\nDebandRadius=1\n"
                "Clarity=1\nClarityRadius=2\nVibranceMode=1\nAdvancedColor=1\n"
                "ToneCurve=1\nCurveStrength=0\n"
                "BloomEnable=0\nDofEnable=0\nLutPath=\n");
    } else if (strcmp(mode, "histogram-hdr") == 0) {
        fprintf(f,
                "[CameraFilters]\n"
                "Enable=1\n"
                "Exposure=0\nTemperature=0\nTint=0\nBrightness=0\n"
                "Contrast=1\nSaturation=0\nGamma=1\n"
                "SharpenAmount=0\nVignetteStrength=0\nGrainAmount=0\n"
                "BloomEnable=0\nDofEnable=0\n"
                "HdrMode=1\nHdrContainer=1\nHdrPaperWhite=203\nHdrPeakNits=1000\n"
                "HdrHistogram=1\nForceFilter=1\nLutPath=\n");
    } else if (strcmp(mode, "histogram") == 0) {
        fprintf(f,
                "[CameraFilters]\n"
                "Enable=1\n"
                "Exposure=0\nTemperature=0\nTint=0\nBrightness=0\n"
                "Contrast=1\nSaturation=0\nGamma=1\n"
                "SharpenAmount=0\nVignetteStrength=0\nGrainAmount=0\n"
                "BloomEnable=0\nDofEnable=0\n"
                "HdrMode=1\nHdrHistogram=1\nForceFilter=1\nLutPath=\n");
    } else if (strcmp(mode, "grain") == 0) {
        // Grain moved to the final pass; two neighbouring centre pixels must
        // still differ, and the overall level must stay near the input.
        fprintf(f,
                "[CameraFilters]\n"
                "Enable=1\n"
                "Exposure=0\nTemperature=0\nTint=0\nBrightness=0\n"
                "Contrast=1\nSaturation=1\nGamma=1\n"
                "SharpenAmount=0\nVignetteStrength=0\nGrainAmount=0.5\n"
                "BloomEnable=0\nDofEnable=0\n"
                "HudProtectEnable=0\nLutPath=\n");
    } else if (strcmp(mode, "hud") == 0) {
        // A thin saturated line on a flat background: the HUD mask must keep
        // the line coloured while the background still gets saturated to grey.
        fprintf(f,
                "[CameraFilters]\n"
                "Enable=1\n"
                "Exposure=0\nTemperature=0\nTint=0\nBrightness=0\n"
                "Contrast=1\nSaturation=0\nGamma=1\n"
                "SharpenAmount=0\nVignetteStrength=0\nGrainAmount=0\n"
                "BloomEnable=0\nDofEnable=0\n"
                "HudProtectEnable=1\nHudProtect=1\nHudMargin=0\nLutPath=\n");
    } else if (strcmp(mode, "gamut") == 0) {
        // SDR-in-HDR on a PQ swap chain with a pure BT.709 red frame. The
        // BT.709 -> BT.2020 conversion must give PQ(127.4, 14.0, 3.3 nits),
        // not the old per-channel PQ(203, 0, 0) = (0.5807, 0, 0).
        fprintf(f,
                "[CameraFilters]\n"
                "Enable=1\n"
                "Exposure=0\nTemperature=0\nTint=0\nBrightness=0\n"
                "Contrast=1\nSaturation=1\nGamma=1\n"
                "SharpenAmount=0\nVignetteStrength=0\nGrainAmount=0\n"
                "BloomEnable=0\nDofEnable=0\n"
                "HdrPaperWhite=203\nHdrPeakNits=1000\nHdrBlack=0\nHdrLocal=0\n"
                "HdrMode=3\nHdrContainer=1\nGamutMap=1\nLutPath=\n");
    } else if (strcmp(mode, "lut-bi") == 0 || strcmp(mode, "lut-tetra") == 0) {
        // An identity 2x2x2 LUT must round-trip a uniform grey exactly for both
        // the original trilinear path and the newer tetrahedral path.
        FILE* lut = nullptr;
        if (fopen_s(&lut, "cfx_test_lut.cube", "w") == 0 && lut) {
            fputs("LUT_3D_SIZE 2\n"
                  "0 0 0\n1 0 0\n0 1 0\n1 1 0\n"
                  "0 0 1\n1 0 1\n0 1 1\n1 1 1\n",
                  lut);
            fclose(lut);
        }
        fprintf(f,
                "[CameraFilters]\n"
                "Enable=1\n"
                "Exposure=0\nTemperature=0\nTint=0\nBrightness=0\n"
                "Contrast=1\nSaturation=0\nGamma=1\n"
                "SharpenAmount=0\nVignetteStrength=0\nGrainAmount=0\n"
                "BloomEnable=0\nDofEnable=0\n"
                "LutPath=cfx_test_lut.cube\nLutInterp=%d\nLutStrength=1\nLutSpace=0\n",
                strcmp(mode, "lut-tetra") == 0 ? 1 : 0);
    } else if (strcmp(mode, "toner") == 0) {
        // RenoDRT starts rolling off at 0.75 (paper-white-relative). A +1.5
        // stop exposure turns the 0.3203 grey into 0.906, which maps to ~0.876
        // (223/255) instead of the uncurved ~231/255.
        fprintf(f,
                "[CameraFilters]\n"
                "Enable=1\n"
                "Exposure=3\nTemperature=0\nTint=0\nBrightness=0\n"
                "Contrast=1\nSaturation=0\nGamma=1\n"
                "SharpenAmount=0\nVignetteStrength=0\nGrainAmount=0\n"
                "BloomEnable=0\nDofEnable=0\n"
                "ToneCurve=4\nCurveStrength=1\nLutPath=\n");
    } else if (strcmp(mode, "reno-full") == 0) {
        // RenoDRT full, luminance scaling, neutral highlights/shadows/contrast.
        // 0.906 (paper-white-relative) with a 2.0 white point maps to ~0.806.
        fprintf(f,
                "[CameraFilters]\n"
                "Enable=1\n"
                "Exposure=3\nTemperature=0\nTint=0\nBrightness=0\n"
                "Contrast=1\nSaturation=0\nGamma=1\n"
                "SharpenAmount=0\nVignetteStrength=0\nGrainAmount=0\n"
                "BloomEnable=0\nDofEnable=0\n"
                "ToneCurve=8\nCurveStrength=1\nRenoDrtMidGray=0.18\n"
                "RenoDrtDechroma=0\nRenoDrtFlare=0\nRenoDrtHueCorrection=1\n"
                "RenoDrtScaling=0\nRenoDrtWhiteClip=0\nLutPath=\n");
    } else if (strcmp(mode, "fp16-off") == 0) {
        fprintf(f,
                "[CameraFilters]\n"
                "Enable=1\n"
                "Exposure=0\nTemperature=0\nTint=0\nBrightness=0\n"
                "Contrast=1\nSaturation=0\nGamma=1\n"
                "SharpenAmount=0\nVignetteStrength=0\nGrainAmount=0\n"
                "BloomEnable=0\nDofEnable=0\n"
                "InternalFp16=0\nLutPath=\n");
    } else if (strcmp(mode, "reno-daniele") == 0 || strcmp(mode, "reno-neutwo") == 0 ||
               strcmp(mode, "reno-ictcp") == 0) {
        const int toneMap = strcmp(mode, "reno-daniele") == 0 ? 1 : (strcmp(mode, "reno-neutwo") == 0 ? 2 : 0);
        const int hueMethod = strcmp(mode, "reno-ictcp") == 0 ? 1 : 0;
        fprintf(f,
                "[CameraFilters]\n"
                "Enable=1\n"
                "Exposure=3\nTemperature=0\nTint=0\nBrightness=0\n"
                "Contrast=1\nSaturation=0\nGamma=1\n"
                "SharpenAmount=0\nVignetteStrength=0\nGrainAmount=0\n"
                "BloomEnable=0\nDofEnable=0\n"
                "ToneCurve=8\nCurveStrength=1\nRenoDrtMidGray=0.18\n"
                "RenoDrtDechroma=0\nRenoDrtFlare=0\nRenoDrtHueCorrection=1\n"
                "RenoDrtScaling=0\nRenoDrtWhiteClip=0\n"
                "RenoDrtToneMap=%d\nRenoDrtHueMethod=%d\nLutPath=\n",
                toneMap, hueMethod);
    } else if (strcmp(mode, "debug-false") == 0) {
        // False colour maps 0.32 linear luma to ~(0, 1, 0.35).
        fprintf(f,
                "[CameraFilters]\n"
                "Enable=1\n"
                "Exposure=0\nTemperature=0\nTint=0\nBrightness=0\n"
                "Contrast=1\nSaturation=0\nGamma=1\n"
                "SharpenAmount=0\nVignetteStrength=0\nGrainAmount=0\n"
                "BloomEnable=0\nDofEnable=0\n"
                "DebugView=2\nHudDebug=0\nLutPath=\n");
    } else if (strcmp(mode, "filmgrain") == 0) {
        // Coloured, density-weighted grain: neighbours must differ, and the
        // level must stay near the input instead of blowing out.
        fprintf(f,
                "[CameraFilters]\n"
                "Enable=1\n"
                "Exposure=0\nTemperature=0\nTint=0\nBrightness=0\n"
                "Contrast=1\nSaturation=0\nGamma=1\n"
                "SharpenAmount=0\nVignetteStrength=0\nGrainAmount=0.5\nGrainFilm=1\n"
                "BloomEnable=0\nDofEnable=0\n"
                "HudProtectEnable=0\nLutPath=\n");
    } else if (strcmp(mode, "filmic") == 0) {
        // Filmic tone curve on a uniform SDR image: saturation 0 produces a
        // 0.3203 grey, and the stable 1-exp(-c) curve maps it to ~0.274.
        fprintf(f,
                "[CameraFilters]\n"
                "Enable=1\n"
                "Exposure=0\nTemperature=0\nTint=0\nBrightness=0\n"
                "Contrast=1\nSaturation=0\nGamma=1\n"
                "SharpenAmount=0\nVignetteStrength=0\nGrainAmount=0\n"
                "BloomEnable=0\nDofEnable=0\n"
                "ToneCurve=3\nCurveStrength=1\nLutPath=\n");
    } else if (strcmp(mode, "dof") == 0) {
        // Uniform image + saturation 0 + DoF: blurring a flat field must keep
        // the same grey, which exercises the DoF tap loop and GradeRaw().
        fprintf(f,
                "[CameraFilters]\n"
                "Enable=1\n"
                "Exposure=0\nTemperature=0\nTint=0\nBrightness=0\n"
                "Contrast=1\nSaturation=0\nGamma=1\n"
                "SharpenAmount=0\nVignetteStrength=0\nGrainAmount=0\n"
                "BloomEnable=0\n"
                "DofEnable=1\nDofStrength=1\nDofFocusX=0.5\nDofFocusY=0.5\n"
                "DofFocusRadius=0.1\nDofBlurScale=2\nLutPath=\n");
    } else {
        // Effective transform: exposure 0, contrast 1, gamma 1, saturation 0
        // -> plain Rec.709 luma.
        fprintf(f,
                "[CameraFilters]\n"
                "Enable=1\n"
                "Exposure=0\nTemperature=0\nTint=0\nBrightness=0\n"
                "Contrast=1\nSaturation=0\nGamma=1\n"
                "SharpenAmount=0\nVignetteStrength=0\nGrainAmount=0\n"
                "BloomEnable=0\nDofEnable=0\nLutPath=\n");
    }
    fclose(f);
    // ToneCurve now defaults to RenoDRT Full (8). Modes that do not exercise a
    // tone curve must pin it off so their neutral baseline stays unchanged.
    const bool setsToneCurve = strcmp(mode, "advanced") == 0 || strcmp(mode, "toner") == 0 ||
                               strcmp(mode, "filmic") == 0 || strcmp(mode, "hdr-reno") == 0 ||
                               strcmp(mode, "hdr-reno-black") == 0 || strcmp(mode, "hdr-reno-local") == 0 ||
                               strcmp(mode, "hdr-reno-daniele") == 0 ||
                               strcmp(mode, "hdr-reno-neutwo") == 0 ||
                               strcmp(mode, "hdr-sdr-reno") == 0 ||
                               strcmp(mode, "autohdr-reno") == 0 || strncmp(mode, "reno-", 5) == 0;
    if (!setsToneCurve) {
        FILE* extra = fopen("CameraFilters.ini", "a");
        if (extra) {
            fputs("ToneCurve=0\n", extra);
            fclose(extra);
        }
    }
}

} // namespace

int main(int argc, char** argv)
{
    const char* mode = argc > 1 ? argv[1] : "gray";
    const bool neutral = strcmp(mode, "neutral") == 0;
    const bool bloom = strcmp(mode, "bloom") == 0 || strncmp(mode, "bloom-", 6) == 0;
    const bool cinematicSun = strcmp(mode, "cinematic-sun") == 0;
    const bool depthFog = strcmp(mode, "depth-fog") == 0;
    const bool depthNear = strcmp(mode, "depth-fog-near") == 0;
    const bool depthFogMid = strcmp(mode, "depth-fog-mid") == 0;
    const bool depthFogFar = strcmp(mode, "depth-fog-far") == 0;
    const bool depthOff = strcmp(mode, "depth-off") == 0;
    const bool depthDeny = strcmp(mode, "depth-deny") == 0;
    const bool depthMode = depthFog || depthNear || depthFogMid || depthFogFar || depthOff || depthDeny;
    const bool hdrExp = strcmp(mode, "hdr-exp") == 0;
    const bool autoHdr = strcmp(mode, "autohdr") == 0;
    const bool autoHdrDark = strcmp(mode, "autohdr-dark") == 0;
    const bool autoHdrRadius = strcmp(mode, "autohdr-radius") == 0;
    const bool autoHdrStrong = strcmp(mode, "autohdr-strong") == 0;
    const bool autoHdrFused = strcmp(mode, "autohdr-fused") == 0;
    const bool autoHdrFusedBoost = strcmp(mode, "autohdr-fused-boost") == 0;
    const bool hdrBoostTest = strcmp(mode, "hdr-boost") == 0;
    const bool hdrPeakTest = strcmp(mode, "hdr-peak") == 0;
    const bool hdrMode1Neutral = strcmp(mode, "hdr-mode1-neutral") == 0;
    const bool hdrMode1 = strcmp(mode, "hdr-mode1") == 0;
    const bool hdrSdr = strcmp(mode, "hdr-sdr") == 0;
    const bool hdrPaper = strcmp(mode, "hdr-paper") == 0;
    const bool hdrKnownSdr = strcmp(mode, "hdr-known-sdr") == 0;
    const bool hdrReno = strcmp(mode, "hdr-reno") == 0;
    const bool hdrRenoDaniele = strcmp(mode, "hdr-reno-daniele") == 0;
    const bool hdrRenoNeutwo = strcmp(mode, "hdr-reno-neutwo") == 0;
    const bool hdrSdrReno = strcmp(mode, "hdr-sdr-reno") == 0;
    const bool hdrRenoBlack = strcmp(mode, "hdr-reno-black") == 0;
    const bool hdrRenoLocal = strcmp(mode, "hdr-reno-local") == 0;
    const bool autoHdrReno = strcmp(mode, "autohdr-reno") == 0;
    const bool hdrUnknownAuto = strcmp(mode, "hdr-unknown-auto") == 0;
    const bool hdrUnknownMode1 = strcmp(mode, "hdr-unknown-mode1") == 0;
    const bool hdrUnknownAutoHdr = strcmp(mode, "hdr-unknown-autohdr") == 0;
    const bool anyHdrReno = hdrReno || hdrRenoDaniele || hdrRenoNeutwo || hdrSdrReno || autoHdrReno;
    const bool darkInput = autoHdrDark || autoHdrStrong || autoHdrFused || hdrReno ||
                           hdrRenoDaniele || hdrRenoNeutwo ||
                           hdrRenoBlack || autoHdrReno || hdrUnknownAutoHdr;
    const bool gamut = strcmp(mode, "gamut") == 0;
    const bool histogram = strcmp(mode, "histogram") == 0;
    const bool histogramHdr = strcmp(mode, "histogram-hdr") == 0;
    const bool hud = strcmp(mode, "hud") == 0;
    const bool grain = strcmp(mode, "grain") == 0;
    const bool filmic = strcmp(mode, "filmic") == 0;
    const bool lutBi = strcmp(mode, "lut-bi") == 0;
    const bool lutTetra = strcmp(mode, "lut-tetra") == 0;
    const bool toner = strcmp(mode, "toner") == 0;
    const bool debugFalse = strcmp(mode, "debug-false") == 0;
    const bool filmGrain = strcmp(mode, "filmgrain") == 0;
    const bool renoFull = strcmp(mode, "reno-full") == 0;
    const bool renoDaniele = strcmp(mode, "reno-daniele") == 0;
    const bool renoNeutwo = strcmp(mode, "reno-neutwo") == 0;
    const bool renoIctcp = strcmp(mode, "reno-ictcp") == 0;
    const bool fp16Off = strcmp(mode, "fp16-off") == 0;
    const bool hdr = strcmp(mode, "hdr") == 0 || hdrExp || autoHdr || autoHdrDark || autoHdrRadius ||
                     autoHdrStrong || autoHdrFused || autoHdrFusedBoost || hdrBoostTest || hdrPeakTest || hdrMode1Neutral ||
                     hdrRenoBlack || hdrRenoLocal ||
                     hdrMode1 || hdrSdr ||
                     hdrPaper || hdrKnownSdr || hdrUnknownAuto || hdrUnknownMode1 ||
                     hdrUnknownAutoHdr || anyHdrReno || hdrSdrReno || gamut || histogramHdr;
    const bool advanced = strcmp(mode, "advanced") == 0;
    const bool dof = strcmp(mode, "dof") == 0;
    WriteTestIni(mode);
    const char* modeName = "gray";
    if (neutral) modeName = "neutral";
    else if (hdrExp) modeName = "hdr-exp";
    else if (autoHdrDark) modeName = "autohdr-dark";
    else if (autoHdrRadius) modeName = "autohdr-radius";
    else if (autoHdrStrong) modeName = "autohdr-strong";
    else if (autoHdrFused) modeName = "autohdr-fused";
    else if (autoHdrFusedBoost) modeName = "autohdr-fused-boost";
    else if (hdrBoostTest) modeName = "hdr-boost";
    else if (hdrPeakTest) modeName = "hdr-peak";
    else if (hdrMode1Neutral) modeName = "hdr-mode1-neutral";
    else if (autoHdr) modeName = "autohdr";
    else if (hdrMode1) modeName = "hdr-mode1";
    else if (hdrSdr) modeName = "hdr-sdr";
    else if (hdrPaper) modeName = "hdr-paper";
    else if (hdrKnownSdr) modeName = "hdr-known-sdr";
    else if (hdrUnknownAuto) modeName = "hdr-unknown-auto";
    else if (hdrUnknownMode1) modeName = "hdr-unknown-mode1";
    else if (hdrUnknownAutoHdr) modeName = "hdr-unknown-autohdr";
    else if (hdrReno) modeName = "hdr-reno";
    else if (hdrRenoDaniele) modeName = "hdr-reno-daniele";
    else if (hdrRenoNeutwo) modeName = "hdr-reno-neutwo";
    else if (hdrSdrReno) modeName = "hdr-sdr-reno";
    else if (hdrRenoBlack) modeName = "hdr-reno-black";
    else if (hdrRenoLocal) modeName = "hdr-reno-local";
    else if (autoHdrReno) modeName = "autohdr-reno";
    else if (gamut) modeName = "gamut";
    else if (histogram) modeName = "histogram";
    else if (histogramHdr) modeName = "histogram-hdr";
    else if (hdr) modeName = "hdr";
    else if (bloom) modeName = "bloom";
    else if (advanced) modeName = "advanced";
    else if (filmic) modeName = "filmic";
    else if (hud) modeName = "hud";
    else if (grain) modeName = "grain";
    else if (lutBi) modeName = "lut-bi";
    else if (lutTetra) modeName = "lut-tetra";
    else if (toner) modeName = "toner";
    else if (debugFalse) modeName = "debug-false";
    else if (filmGrain) modeName = "filmgrain";
    else if (renoFull) modeName = "reno-full";
    else if (renoDaniele) modeName = "reno-daniele";
    else if (renoNeutwo) modeName = "reno-neutwo";
    else if (renoIctcp) modeName = "reno-ictcp";
    else if (fp16Off) modeName = "fp16-off";
    else if (dof) modeName = "dof";
    printf("mode = %s\n", modeName);

    HMODULE module = LoadLibraryW(L"CameraFilters.asi");
    printf("LoadLibraryW -> %p\n", module);
    if (!module)
        return 1;
    auto initialize = reinterpret_cast<void (*)()>(GetProcAddress(module, "InitializeASI"));
    if (initialize)
        initialize();

    HWND hwnd = CreateHiddenWindow();
    if (!hwnd)
        return 2;

    HMODULE dxgi = LoadLibraryW(L"dxgi.dll");
    auto createFactory2 = reinterpret_cast<HRESULT(WINAPI*)(UINT, REFIID, void**)>(
        dxgi ? GetProcAddress(dxgi, "CreateDXGIFactory2") : nullptr);
    IDXGIFactory2* factory = nullptr;
    HRESULT hr = createFactory2 ? createFactory2(0, __uuidof(IDXGIFactory2), reinterpret_cast<void**>(&factory))
                                : E_FAIL;
    if (FAILED(hr))
        return 3;

    HMODULE d3d12 = LoadLibraryW(L"d3d12.dll");
    auto createDevice = reinterpret_cast<HRESULT(WINAPI*)(IUnknown*, D3D_FEATURE_LEVEL, REFIID, void**)>(
        d3d12 ? GetProcAddress(d3d12, "D3D12CreateDevice") : nullptr);
    ID3D12Device* device = nullptr;
    hr = createDevice ? createDevice(nullptr, D3D_FEATURE_LEVEL_11_0, __uuidof(ID3D12Device),
                                     reinterpret_cast<void**>(&device))
                      : E_FAIL;
    if (FAILED(hr))
        return 4;

    ID3D12CommandQueue* queue = nullptr;
    D3D12_COMMAND_QUEUE_DESC qd = {};
    qd.Type = D3D12_COMMAND_LIST_TYPE_DIRECT;
    if (FAILED(device->CreateCommandQueue(&qd, __uuidof(ID3D12CommandQueue), reinterpret_cast<void**>(&queue))))
        return 5;

    DXGI_SWAP_CHAIN_DESC1 scd = {};
    scd.Width = kW;
    scd.Height = kH;
    scd.Format = hdr ? DXGI_FORMAT_R10G10B10A2_UNORM : DXGI_FORMAT_R8G8B8A8_UNORM;
    scd.SampleDesc.Count = 1;
    scd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    scd.BufferCount = 2;
    scd.SwapEffect = DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL; // preserves front buffer contents
    IDXGISwapChain1* swapchain = nullptr;
    if (FAILED(factory->CreateSwapChainForHwnd(queue, hwnd, &scd, nullptr, nullptr, &swapchain)))
        return 6;

    IDXGISwapChain3* sc3 = nullptr;
    swapchain->QueryInterface(__uuidof(IDXGISwapChain3), reinterpret_cast<void**>(&sc3));
    const UINT bbIndex = sc3 ? sc3->GetCurrentBackBufferIndex() : 0;
    // Declare the real container colour space for the known-SDR regression
    // test. SetColorSpace1 is hooked by the ASI, so QuerySwapChainColorSpace
    // then reports G22 instead of "unknown".
    if ((hdrKnownSdr || hdrBoostTest || hdrMode1Neutral || autoHdrFusedBoost) && sc3) {
        const HRESULT csHr = sc3->SetColorSpace1(DXGI_COLOR_SPACE_RGB_FULL_G22_NONE_P709);
        printf("SetColorSpace1(G22) -> 0x%X\n", static_cast<unsigned>(csHr));
    }
    if (sc3)
        sc3->Release();

    ID3D12Resource* backbuffer = nullptr;
    if (FAILED(swapchain->GetBuffer(bbIndex, __uuidof(ID3D12Resource), reinterpret_cast<void**>(&backbuffer))))
        return 7;

    D3D12_DESCRIPTOR_HEAP_DESC rtvHeapDesc = {};
    rtvHeapDesc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
    rtvHeapDesc.NumDescriptors = 1;
    ID3D12DescriptorHeap* rtvHeap = nullptr;
    if (FAILED(device->CreateDescriptorHeap(&rtvHeapDesc, IID_PPV_ARGS(&rtvHeap))))
        return 8;
    D3D12_CPU_DESCRIPTOR_HANDLE rtv = {};
    rtvHeap->GetCPUDescriptorHandleForHeapStart(&rtv);
    device->CreateRenderTargetView(backbuffer, nullptr, rtv);

    ID3D12CommandAllocator* allocator = nullptr;
    if (FAILED(device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&allocator))))
        return 9;
    ID3D12GraphicsCommandList* list = nullptr;
    if (FAILED(device->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, allocator, nullptr,
                                         IID_PPV_ARGS(&list))))
        return 10;
    list->Close();

    ID3D12Fence* fence = nullptr;
    if (FAILED(device->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&fence))))
        return 11;
    HANDLE fenceEvent = CreateEventW(nullptr, FALSE, FALSE, nullptr);

    // Frame 1: draw the test pattern and present. The filter runs inside
    // Present. Gray mode clears a solid orange; bloom mode puts a small white
    // square on black so the glow can be sampled outside it.
    allocator->Reset();
    list->Reset(allocator, nullptr);
    auto toRt = CD3DX12_RESOURCE_BARRIER::Transition(backbuffer, D3D12_RESOURCE_STATE_PRESENT,
                                                    D3D12_RESOURCE_STATE_RENDER_TARGET);
    list->ResourceBarrier(1, &toRt);
    if (depthFog) {
        list->ClearRenderTargetView(rtv, kClear, 0, nullptr);
    } else if (cinematicSun) {
        list->ClearRenderTargetView(rtv, kBlack, 0, nullptr);
        D3D12_RECT leftHalf = { 0, 0, static_cast<LONG>(kW / 2), static_cast<LONG>(kH) };
        list->ClearRenderTargetView(rtv, kWhite, 1, &leftHalf);
    } else if (bloom) {
        list->ClearRenderTargetView(rtv, kBlack, 0, nullptr);
        D3D12_RECT square = { static_cast<LONG>(kW / 2 - 8), static_cast<LONG>(kH / 2 - 8),
                              static_cast<LONG>(kW / 2 + 8), static_cast<LONG>(kH / 2 + 8) };
        list->ClearRenderTargetView(rtv, kWhite, 1, &square);
    } else if (hud) {
        list->ClearRenderTargetView(rtv, kGray, 0, nullptr);
        // 2 px wide, 20 px tall saturated line, away from the screen edge.
        D3D12_RECT line = { 16, 22, 18, 42 };
        list->ClearRenderTargetView(rtv, kRed, 1, &line);
    } else if (gamut) {
        // Pure BT.709 red, fed to the SDR-in-HDR path.
        list->ClearRenderTargetView(rtv, kRed, 0, nullptr);
    } else if (hdr) {
        if (hdrBoostTest || hdrMode1Neutral || autoHdrFusedBoost)
            list->ClearRenderTargetView(rtv, kWhite, 0, nullptr);
        else if (hdrPeakTest)
            list->ClearRenderTargetView(rtv, kPq1000, 0, nullptr);
        else if (hdrRenoLocal)
            list->ClearRenderTargetView(rtv, kPq1000, 0, nullptr);
        else if (autoHdrRadius) {
            list->ClearRenderTargetView(rtv, kPq20, 0, nullptr);
            D3D12_RECT brightPatch = { 28, 28, 36, 36 };
            list->ClearRenderTargetView(rtv, kPq100, 1, &brightPatch);
        } else {
            list->ClearRenderTargetView(rtv, darkInput ? kPq20 : kPq100, 0, nullptr);
        }
    } else {
        list->ClearRenderTargetView(rtv, kClear, 0, nullptr);
    }
    auto toPresent = CD3DX12_RESOURCE_BARRIER::Transition(backbuffer, D3D12_RESOURCE_STATE_RENDER_TARGET,
                                                          D3D12_RESOURCE_STATE_PRESENT);
    list->ResourceBarrier(1, &toPresent);
    list->Close();
    ID3D12CommandList* lists[] = { list };
    queue->ExecuteCommandLists(1, lists);

    hr = swapchain->Present(1, 0);
    printf("Present -> 0x%X (bbIndex=%u)\n", (unsigned)hr, bbIndex);
    if (FAILED(hr))
        return 12;

    if (depthMode) {
        // The filter hooks are installed by the first Present. Create a depth
        // target now, then present a second frame so the D3D12 depth path can
        // be exercised end to end.
        IDXGISwapChain3* sc3 = nullptr;
        swapchain->QueryInterface(__uuidof(IDXGISwapChain3), reinterpret_cast<void**>(&sc3));
        UINT bb2Index = sc3 ? sc3->GetCurrentBackBufferIndex() : bbIndex;
        ID3D12Resource* bb2 = nullptr;
        if (FAILED(swapchain->GetBuffer(bb2Index, __uuidof(ID3D12Resource), reinterpret_cast<void**>(&bb2))) ||
            !bb2)
            return 15;
        device->CreateRenderTargetView(bb2, nullptr, rtv);

        ID3D12DescriptorHeap* dsvHeap = nullptr;
        D3D12_DESCRIPTOR_HEAP_DESC dhd = {};
        dhd.Type = D3D12_DESCRIPTOR_HEAP_TYPE_DSV;
        dhd.NumDescriptors = 1;
        if (FAILED(device->CreateDescriptorHeap(&dhd, IID_PPV_ARGS(&dsvHeap))) || !dsvHeap)
            return 16;
        D3D12_CPU_DESCRIPTOR_HANDLE dsvHandle = {};
        dsvHeap->GetCPUDescriptorHandleForHeapStart(&dsvHandle);

        // NTE/UE5 uses D32_FLOAT_S8X24 and renders the scene below the output
        // resolution, so exercise exactly that: 80x80 depth for a 64x64 output.
        const D3D12_RESOURCE_FLAGS depthFlags =
            D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL |
            (depthDeny ? D3D12_RESOURCE_FLAG_DENY_SHADER_RESOURCE : D3D12_RESOURCE_FLAG_NONE);
        auto dd = CD3DX12_RESOURCE_DESC::Tex2D(DXGI_FORMAT_R32G8X24_TYPELESS, 80, 80, 1, 1, 1, 0,
                                               depthFlags);
        D3D12_CLEAR_VALUE cv = {};
        cv.Format = DXGI_FORMAT_D32_FLOAT_S8X24_UINT;
        cv.DepthStencil.Depth = 0.0f;
        auto hpD = CD3DX12_HEAP_PROPERTIES(D3D12_HEAP_TYPE_DEFAULT);
        ID3D12Resource* depthRes = nullptr;
        if (FAILED(device->CreateCommittedResource(&hpD, D3D12_HEAP_FLAG_NONE, &dd,
                                                   D3D12_RESOURCE_STATE_DEPTH_WRITE, &cv,
                                                   IID_PPV_ARGS(&depthRes))) ||
            !depthRes)
            return 17;
        D3D12_DEPTH_STENCIL_VIEW_DESC dvd = {};
        dvd.Format = DXGI_FORMAT_D32_FLOAT_S8X24_UINT;
        dvd.ViewDimension = D3D12_DSV_DIMENSION_TEXTURE2D;
        device->CreateDepthStencilView(depthRes, &dvd, dsvHandle);

        ID3D12CommandAllocator* alloc2 = nullptr;
        ID3D12GraphicsCommandList* list2 = nullptr;
        if (FAILED(device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&alloc2))) ||
            FAILED(device->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, alloc2, nullptr,
                                              IID_PPV_ARGS(&list2))))
            return 18;
        list2->Reset(alloc2, nullptr);
        auto t2rt = CD3DX12_RESOURCE_BARRIER::Transition(bb2, D3D12_RESOURCE_STATE_PRESENT,
                                                         D3D12_RESOURCE_STATE_RENDER_TARGET);
        list2->ResourceBarrier(1, &t2rt);
        list2->ClearRenderTargetView(rtv, kClear, 0, nullptr);
        // Reversed-Z, near 0.1 m, infinite far: view distance = near / depth.
        // Exercise near, 10 m, the exact 72.5 m midpoint, 80 m and the 120 m
        // endpoint. Use NTE-like D32S8 at a sub-output resolution above.
        const float clearDepth = depthNear ? 1.0f
                                 : depthFogMid ? (0.1f / 72.5f)
                                 : depthFogFar ? (0.1f / 120.0f)
                                               : 0.00125f;
        list2->ClearDepthStencilView(dsvHandle, D3D12_CLEAR_FLAG_DEPTH, clearDepth, 0, 0, nullptr);
        // Bind it several times: the capture picks the most-bound colour+depth
        // target of the frame, as it does in a real scene.
        for (int k = 0; k < 8; ++k)
            list2->OMSetRenderTargets(1, &rtv, FALSE, &dsvHandle);
        auto t2p = CD3DX12_RESOURCE_BARRIER::Transition(bb2, D3D12_RESOURCE_STATE_RENDER_TARGET,
                                                        D3D12_RESOURCE_STATE_PRESENT);
        list2->ResourceBarrier(1, &t2p);
        list2->Close();
        ID3D12CommandList* listsDepth[] = { list2 };
        queue->ExecuteCommandLists(1, listsDepth);
        hr = swapchain->Present(1, 0);
        printf("depth Present -> 0x%X\n", static_cast<unsigned>(hr));
        if (FAILED(hr))
            return 19;
        queue->Signal(fence, 2);
        if (fence->GetCompletedValue() < 2) {
            fence->SetEventOnCompletion(2, fenceEvent);
            WaitForSingleObject(fenceEvent, 5000);
        }
        list2->Release();
        alloc2->Release();
        depthRes->Release();
        dsvHeap->Release();
        if (sc3)
            sc3->Release();
        backbuffer->Release();
        backbuffer = bb2; // just-presented resource, used by readback below
    }

    if (histogram || histogramHdr) {
        for (int i = 0; i < 65; ++i) {
            swapchain->Present(1, 0);
            Sleep(16);
        }
        auto getHistogram = reinterpret_cast<int (*)(float*, int)>(
            GetProcAddress(module, "CameraFilters_GetHistogram"));
        float bins[64] = {};
        const int ready = getHistogram ? getHistogram(bins, 64) : 0;
        float sum = 0.0f;
        for (float v : bins)
            sum += v;
        printf("D3D12 histogram ready=%d sum=%.0f\n", ready, sum);
        const bool ok = ready == 1 && sum > 0.0f;
        printf("RESULT: %s\n", ok ? "PASS" : "FAIL");
        return ok ? 0 : 31;
    }

    // Read the buffer that was just presented (now the front buffer).
    const UINT rowPitch = kW * 4;
    D3D12_RESOURCE_DESC rbDesc = CD3DX12_RESOURCE_DESC::Buffer(rowPitch * kH);
    D3D12_HEAP_PROPERTIES rbHeap = CD3DX12_HEAP_PROPERTIES(D3D12_HEAP_TYPE_READBACK);
    ID3D12Resource* readback = nullptr;
    if (FAILED(device->CreateCommittedResource(&rbHeap, D3D12_HEAP_FLAG_NONE, &rbDesc,
                                               D3D12_RESOURCE_STATE_COPY_DEST, nullptr, IID_PPV_ARGS(&readback))))
        return 13;

    allocator->Reset();
    list->Reset(allocator, nullptr);
    auto toCopy = CD3DX12_RESOURCE_BARRIER::Transition(backbuffer, D3D12_RESOURCE_STATE_PRESENT,
                                                       D3D12_RESOURCE_STATE_COPY_SOURCE);
    list->ResourceBarrier(1, &toCopy);
    D3D12_TEXTURE_COPY_LOCATION dst = {};
    dst.pResource = readback;
    dst.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
    dst.PlacedFootprint.Footprint.Format = hdr ? DXGI_FORMAT_R10G10B10A2_UNORM : DXGI_FORMAT_R8G8B8A8_UNORM;
    dst.PlacedFootprint.Footprint.Width = kW;
    dst.PlacedFootprint.Footprint.Height = kH;
    dst.PlacedFootprint.Footprint.Depth = 1;
    dst.PlacedFootprint.Footprint.RowPitch = rowPitch;
    D3D12_TEXTURE_COPY_LOCATION src = {};
    src.pResource = backbuffer;
    src.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
    src.SubresourceIndex = 0;
    list->CopyTextureRegion(&dst, 0, 0, 0, &src, nullptr);
    auto backOut = CD3DX12_RESOURCE_BARRIER::Transition(backbuffer, D3D12_RESOURCE_STATE_COPY_SOURCE,
                                                       D3D12_RESOURCE_STATE_PRESENT);
    list->ResourceBarrier(1, &backOut);
    list->Close();
    ID3D12CommandList* lists2[] = { list };
    queue->ExecuteCommandLists(1, lists2);
    queue->Signal(fence, 3);
    if (fence->GetCompletedValue() < 3) {
        fence->SetEventOnCompletion(3, fenceEvent);
        WaitForSingleObject(fenceEvent, 5000);
    }

    const BYTE* data = nullptr;
    D3D12_RANGE range = { 0, rowPitch * kH };
    if (FAILED(readback->Map(0, &range, reinterpret_cast<void**>(const_cast<BYTE**>(&data)))))
        return 14;

    auto at = [&](UINT x, UINT y) {
        const BYTE* p = data + (static_cast<size_t>(y) * rowPitch) + static_cast<size_t>(x) * 4;
        return p;
    };

    if (depthNear) {
        const BYTE* p = at(kW / 2, kH / 2);
        const int r = p[0], g = p[1], b = p[2];
        readback->Unmap(0, nullptr);
        printf("D3D12 near-plane pixel = (%d,%d,%d), expected unfogged orange\n", r, g, b);
        const bool ok = r > 170 && g > 30 && g < 90 && b < 70;
        printf("RESULT: %s\n", ok ? "PASS" : "FAIL");
        return ok ? 0 : 57;
    }
    if (depthFog || depthFogMid || depthFogFar) {
        const BYTE* p = at(kW / 2, kH / 2);
        const int r = p[0], g = p[1], b = p[2];
        readback->Unmap(0, nullptr);
        printf("D3D12 depth-fog pixel = (%d,%d,%d)\n", r, g, b);
        const bool ok = depthFogFar ? (r < 165 && g > 90 && b > 90)
                        : depthFogMid ? (r > 150 && r < 195 && g > 70 && b > 70)
                                      : (r < 190 && g > 70 && b > 70);
        printf("RESULT: %s\n", ok ? "PASS" : "FAIL");
        return ok ? 0 : 56;
    }
    if (depthOff || depthDeny) {
        const BYTE* p = at(kW / 2, kH / 2);
        const int r = p[0], g = p[1], b = p[2];
        readback->Unmap(0, nullptr);
        printf("D3D12 depth disabled/deny-SRV pixel = (%d,%d,%d), expected original orange\n", r, g, b);
        const bool ok = std::abs(r - 204) <= 3 && std::abs(g - 51) <= 3 && std::abs(b - 26) <= 3;
        printf("RESULT: %s\n", ok ? "PASS" : "FAIL");
        return ok ? 0 : 58;
    }

    if (neutral) {
        const BYTE* p = at(kW / 2, kH / 2);
        const int r = p[0], g = p[1], b = p[2];
        readback->Unmap(0, nullptr);
        printf("neutral passthrough = (%d,%d,%d), expected original (204,51,26)\n", r, g, b);
        const bool ok = std::abs(r - 204) <= 2 && std::abs(g - 51) <= 2 && std::abs(b - 26) <= 2;
        printf("RESULT: %s\n", ok ? "PASS" : "FAIL");
        return ok ? 0 : 33;
    }

    if (cinematicSun) {
        const BYTE* p = at(kW / 2 + 8, kH / 2);
        const int r = p[0], g = p[1], b = p[2];
        readback->Unmap(0, nullptr);
        printf("cinematic HDR sun glow = (%d,%d,%d), expected > 5 in the black half\n", r, g, b);
        const bool ok = r > 5 && g > 2 && b > 2;
        printf("RESULT: %s\n", ok ? "PASS" : "FAIL");
        return ok ? 0 : 54;
    }

    if (hdr) {
        const BYTE* p = at(kW / 2, kH / 2);
        const unsigned int v = *reinterpret_cast<const unsigned int*>(p);
        const float r = (v & 0x3FF) / 1023.0f;
        const float g = ((v >> 10) & 0x3FF) / 1023.0f;
        const float b = ((v >> 20) & 0x3FF) / 1023.0f;
        readback->Unmap(0, nullptr);
        if (anyHdrReno) {
            // 20-nit input must survive the HDR RenoDRT path. Before the fix the
            // Hermite target fell below its knee and every shadow became 0.
            const float expected = autoHdrReno ? 0.379f : (hdrSdrReno ? 0.4307f : 0.357f);
            const char* label = autoHdrReno ? "AutoHDR+RenoDRT dark"
                                : hdrSdrReno   ? "SDR-in-HDR+RenoDRT"
                                : hdrRenoDaniele ? "HDR+RenoDRT Daniele dark"
                                : hdrRenoNeutwo  ? "HDR+RenoDRT Neutwo dark"
                                                 : "HDR+RenoDRT dark";
            printf("%s PQ centre = (%.4f, %.4f, %.4f), expected ~%.4f\n", label, r, g, b, expected);
            const bool ok = fabsf(r - expected) < 0.02f && fabsf(g - expected) < 0.02f &&
                            fabsf(b - expected) < 0.02f;
            printf("RESULT: %s\n", ok ? "PASS" : "FAIL");
            return ok ? 0 : 44;
        }
        if (hdrRenoBlack) {
            printf("HDR RenoDRT black-point PQ centre = (%.4f, %.4f, %.4f)\n", r, g, b);
            const bool ok = r > 0.36f && r < 0.40f && fabsf(r - g) < 0.01f && fabsf(r - b) < 0.01f;
            printf("RESULT: %s\n", ok ? "PASS" : "FAIL");
            return ok ? 0 : 45;
        }
        if (hdrRenoLocal) {
            printf("HDR RenoDRT local-map PQ centre = (%.4f, %.4f, %.4f)\n", r, g, b);
            const bool ok = r > 0.0f && r < 0.57f && fabsf(r - g) < 0.01f && fabsf(r - b) < 0.01f;
            printf("RESULT: %s\n", ok ? "PASS" : "FAIL");
            return ok ? 0 : 46;
        }
        if (autoHdrRadius) {
            // AutoHDR now averages over a wide screen-relative cross, so a small
            // bright patch must not pump the gain. 0.5396 is the stable lift.
            printf("AutoHDR wide-average bright-patch PQ centre = (%.4f, %.4f, %.4f), expected near 0.5396\n",
                   r, g, b);
            const bool ok = fabsf(r - 0.5396f) < 0.03f && fabsf(g - 0.5396f) < 0.03f &&
                            fabsf(b - 0.5396f) < 0.03f;
            printf("RESULT: %s\n", ok ? "PASS" : "FAIL");
            return ok ? 0 : 47;
        }
        if (autoHdrStrong) {
            printf("AutoHDR strength=1 target=0.30 dark PQ centre = (%.4f, %.4f, %.4f)\n", r, g, b);
            // The lift is capped at 1.35 so AutoHDR cannot oversaturate.
            const bool ok = r > 0.37f && r < 0.40f && fabsf(r - g) < 0.01f && fabsf(r - b) < 0.01f;
            printf("RESULT: %s\n", ok ? "PASS" : "FAIL");
            return ok ? 0 : 48;
        }
        if (autoHdrFused) {
            printf("AutoHDR fused path dark PQ centre = (%.4f, %.4f, %.4f)\n", r, g, b);
            const bool ok = r > 0.365f && r < 0.400f && fabsf(r - g) < 0.01f && fabsf(r - b) < 0.01f;
            printf("RESULT: %s\n", ok ? "PASS" : "FAIL");
            return ok ? 0 : 52;
        }
        if (autoHdrFusedBoost) {
            printf("AutoHDR fused SDR white with boost=1.5 = (%.4f, %.4f, %.4f)\n", r, g, b);
            const bool ok = r > 0.60f && r < 0.66f && fabsf(r - g) < 0.01f && fabsf(r - b) < 0.01f;
            printf("RESULT: %s\n", ok ? "PASS" : "FAIL");
            return ok ? 0 : 53;
        }
        if (hdrBoostTest) {
            printf("SDR white -> HDR PQ with boost=2.5 = (%.4f, %.4f, %.4f)\n", r, g, b);
            const bool ok = r > 0.65f && r < 0.71f && fabsf(r - g) < 0.01f && fabsf(r - b) < 0.01f;
            printf("RESULT: %s\n", ok ? "PASS" : "FAIL");
            return ok ? 0 : 49;
        }
        if (hdrMode1Neutral) {
            printf("HDR10 PQ mode with neutral grade, no ForceFilter = (%.4f, %.4f, %.4f)\n", r, g, b);
            const bool ok = r > 0.59f && r < 0.66f && fabsf(r - g) < 0.01f && fabsf(r - b) < 0.01f;
            printf("RESULT: %s\n", ok ? "PASS" : "FAIL");
            return ok ? 0 : 51;
        }
        if (hdrPeakTest) {
            printf("PQ(1000) tonemapped to peak=418 PQ = (%.4f, %.4f, %.4f)\n", r, g, b);
            const bool ok = r > 0.60f && r < 0.70f && fabsf(r - g) < 0.01f && fabsf(r - b) < 0.01f;
            printf("RESULT: %s\n", ok ? "PASS" : "FAIL");
            return ok ? 0 : 50;
        }
        if (autoHdrDark) {
            printf("AutoHDR dark PQ centre = (%.4f, %.4f, %.4f), input 0.3570, expected ~0.380\n", r, g, b);
            // 20 nits is below the 0.18 paper-white target, so AutoHDR must
            // lift it (gain 1.3 at strength 0.5) without touching the shoulder.
            const bool ok = r > 0.365f && r < 0.400f && g > 0.365f && g < 0.400f &&
                            b > 0.365f && b < 0.400f;
            printf("RESULT: %s\n", ok ? "PASS" : "FAIL");
            return ok ? 0 : 19;
        }
        if (gamut) {
            printf("SDR-in-HDR red = (%.4f, %.4f, %.4f), expected ~(0.5325, 0.3270, 0.2201)\n", r, g, b);
            // BT.709 -> BT.2020 converts (1,0,0) to (0.6274, 0.0691, 0.0164),
            // which is PQ(127.4, 14.0, 3.3 nits) at paper white 203.
            const bool ok = fabsf(r - 0.5325f) < 0.012f && fabsf(g - 0.3270f) < 0.012f &&
                            fabsf(b - 0.2201f) < 0.012f;
            printf("RESULT: %s\n", ok ? "PASS" : "FAIL");
            return ok ? 0 : 21;
        }
        // SDR input is now upgraded to PQ by HDR10 PQ / AutoHDR. The exposure
        // tests therefore land at ~0.464 (SDR-in-HDR + 0.5 stop); AutoHDR adds
        // its local lift on top.
        const float expected = hdrUnknownAutoHdr
                                   ? 0.3851f
                                   : (hdrKnownSdr || hdrUnknownMode1)
                                         ? 0.4643f
                                         : (hdrUnknownAuto
                                                ? 0.720f
                                                : (hdrExp ? 0.5380f
                                                          : (hdrSdr ? 0.4307f
                                                                    : (hdrPaper ? 0.5425f : 0.5092f))));
        printf("%s centre = (%.4f, %.4f, %.4f), expected ~%.4f\n",
               hdrSdr ? "SDR-in-HDR"
                      : (hdrPaper ? "HDR paper-400"
                                  : (hdrKnownSdr ? "10-bit known SDR -> HDR10 PQ"
                                                 : (hdrUnknownAuto ? "10-bit unknown auto -> SDR"
                                                                   : (hdrUnknownMode1
                                                                          ? "10-bit unknown HDR10 PQ -> HDR10 PQ"
                                                                          : (hdrUnknownAutoHdr
                                                                                 ? "10-bit unknown AutoHDR -> HDR10 PQ"
                                                                                 : "HDR PQ"))))),
               r, g, b, expected);
        // Neutral grade + 100-nit input below the tone-map knee must survive
        // the PQ decode/encode round trip; hdr-exp checks the 0.5-stop mapping.
        const bool ok = fabsf(r - expected) < 0.02f && fabsf(g - expected) < 0.02f &&
                        fabsf(b - expected) < 0.02f;
        printf("RESULT: %s\n", ok ? "PASS" : "FAIL");
        return ok ? 0 : 17;
    }

    if (grain) {
        const BYTE* a = at(32, 32);
        const BYTE* c = at(34, 32);
        const int ar = a[0], ag = a[1], ab = a[2];
        const int cr = c[0], cg = c[1], cb = c[2];
        readback->Unmap(0, nullptr);
        const int diff = std::abs(ar - cr) + std::abs(ag - cg) + std::abs(ab - cb);
        printf("grain A=(%d,%d,%d) B=(%d,%d,%d) diff=%d\n", ar, ag, ab, cr, cg, cb, diff);
        // Grain is +-0.25 at amount 0.5; neighbouring pixels must not be equal.
        const bool ok = diff >= 6 && ar > 100 && cr > 100;
        printf("RESULT: %s\n", ok ? "PASS" : "FAIL");
        return ok ? 0 : 23;
    }

    if (hud) {
        const BYTE* line = at(16, 32); // inside the thin red line
        const BYTE* bg = at(44, 32);   // flat background, far from the line
        const int lr = line[0], lg = line[1], lb = line[2];
        const int xr = bg[0], xg = bg[1], xb = bg[2];
        readback->Unmap(0, nullptr);
        printf("hud line = (%d,%d,%d), background = (%d,%d,%d)\n", lr, lg, lb, xr, xg, xb);
        // Saturation 0 must grey the scene but leave the thin line's colour.
        const bool lineProtected = lr > 200 && lg < 60 && lb < 60;
        const bool bgGraded = std::abs(xr - xg) <= 4 && std::abs(xr - xb) <= 4 && xr > 100 && xr < 160;
        const bool ok = lineProtected && bgGraded;
        printf("RESULT: %s\n", ok ? "PASS" : "FAIL");
        return ok ? 0 : 22;
    }

    if (lutBi || lutTetra) {
        const BYTE* px = at(kW / 2, kH / 2);
        const int r = px[0], g = px[1], b = px[2];
        readback->Unmap(0, nullptr);
        printf("%s identity LUT = (%d,%d,%d), expected ~82 grey\n",
               lutTetra ? "tetrahedral" : "trilinear", r, g, b);
        const bool ok = std::abs(r - 82) <= 3 && std::abs(g - 82) <= 3 && std::abs(b - 82) <= 3;
        printf("RESULT: %s\n", ok ? "PASS" : "FAIL");
        return ok ? 0 : 24;
    }

    if (toner) {
        const BYTE* px = at(kW / 2, kH / 2);
        const int r = px[0], g = px[1], b = px[2];
        readback->Unmap(0, nullptr);
        printf("RenoDRT grey = (%d,%d,%d), expected ~223\n", r, g, b);
        const bool ok = std::abs(r - 223) <= 3 && std::abs(g - 223) <= 3 && std::abs(b - 223) <= 3;
        printf("RESULT: %s\n", ok ? "PASS" : "FAIL");
        return ok ? 0 : 25;
    }

    if (renoFull) {
        const BYTE* px = at(kW / 2, kH / 2);
        const int r = px[0], g = px[1], b = px[2];
        readback->Unmap(0, nullptr);
        printf("RenoDRT full grey = (%d,%d,%d), expected ~224\n", r, g, b);
        const bool ok = std::abs(r - 224) <= 4 && std::abs(g - 224) <= 4 && std::abs(b - 224) <= 4;
        printf("RESULT: %s\n", ok ? "PASS" : "FAIL");
        return ok ? 0 : 28;
    }

    if (renoDaniele || renoNeutwo || renoIctcp) {
        const BYTE* px = at(kW / 2, kH / 2);
        const int r = px[0], g = px[1], b = px[2];
        readback->Unmap(0, nullptr);
        const bool grey = std::abs(r - g) <= 4 && std::abs(r - b) <= 4;
        const bool changed = std::abs(r - 204) > 3 || std::abs(g - 51) > 3 || std::abs(b - 26) > 3;
        printf("RenoDRT branch grey=(%d,%d,%d) grey=%d changed=%d\n", r, g, b, grey ? 1 : 0, changed ? 1 : 0);
        const bool ok = grey && changed && r > 10 && r < 255;
        printf("RESULT: %s\n", ok ? "PASS" : "FAIL");
        return ok ? 0 : 32;
    }

    if (fp16Off) {
        const BYTE* px = at(kW / 2, kH / 2);
        const int r = px[0], g = px[1], b = px[2];
        readback->Unmap(0, nullptr);
        printf("FP16-off grey = (%d,%d,%d), expected ~82\n", r, g, b);
        const bool ok = std::abs(r - 82) <= 3 && std::abs(g - 82) <= 3 && std::abs(b - 82) <= 3;
        printf("RESULT: %s\n", ok ? "PASS" : "FAIL");
        return ok ? 0 : 29;
    }

    if (debugFalse) {
        const BYTE* px = at(kW / 2, kH / 2);
        const int r = px[0], g = px[1], b = px[2];
        readback->Unmap(0, nullptr);
        printf("false colour = (%d,%d,%d), expected ~(0,255,90)\n", r, g, b);
        const bool ok = r < 20 && g > 220 && b > 55 && b < 130;
        printf("RESULT: %s\n", ok ? "PASS" : "FAIL");
        return ok ? 0 : 26;
    }

    if (filmGrain) {
        const BYTE* a = at(32, 32);
        const BYTE* c = at(34, 32);
        const int ar = a[0], ag = a[1], ab = a[2];
        const int cr = c[0], cg = c[1], cb = c[2];
        readback->Unmap(0, nullptr);
        const int diff = std::abs(ar - cr) + std::abs(ag - cg) + std::abs(ab - cb);
        printf("film grain A=(%d,%d,%d) B=(%d,%d,%d) diff=%d\n", ar, ag, ab, cr, cg, cb, diff);
        const bool ok = diff >= 4 && ar > 30 && ar < 170 && cr > 30 && cr < 170;
        printf("RESULT: %s\n", ok ? "PASS" : "FAIL");
        return ok ? 0 : 27;
    }

    if (advanced) {
        const BYTE* px = at(kW / 2, kH / 2);
        const int r = px[0], g = px[1], b = px[2];
        readback->Unmap(0, nullptr);
        printf("advanced uniform = (%d,%d,%d), expected (204,51,26)\n", r, g, b);
        const bool ok = std::abs(r - 204) <= 2 && std::abs(g - 51) <= 2 && std::abs(b - 26) <= 2;
        printf("RESULT: %s\n", ok ? "PASS" : "FAIL");
        return ok ? 0 : 18;
    }

    if (bloom) {
        const BYTE* glow = at(kW / 2 + 12, kH / 2); // 4 px outside the white square
        const BYTE* corner = at(2, 2);
        const int gr = glow[0], gg = glow[1], gb = glow[2];
        const int fr = corner[0], fg = corner[1], fb = corner[2];
        const int centre = at(kW / 2, kH / 2)[0];
        readback->Unmap(0, nullptr);
        printf("square centre = %d, glow(4px out) = (%d,%d,%d), far = (%d,%d,%d)\n", centre, gr, gg, gb, fr, fg,
               fb);
        // The brightpass/blur/composite chain must light up pixels outside the
        // square while leaving distant pixels untouched. At 1/8 resolution the
        // wider screen-space kernel reaches the corner of this tiny test frame.
        const bool eighth = strcmp(mode, "bloom-eighth") == 0;
        const int glowMin = eighth ? 3 : 10;
        const int farMax = eighth ? 40 : 8;
        const bool ok = centre > 240 && gr > glowMin && gg > glowMin && gb > glowMin &&
                        fr < farMax && fg < farMax && fb < farMax;
        printf("RESULT: %s\n", ok ? "PASS" : "FAIL");
        return ok ? 0 : 16;
    }

    if (filmic) {
        const BYTE* px = at(kW / 2, kH / 2);
        const int r = px[0], g = px[1], b = px[2];
        readback->Unmap(0, nullptr);
        printf("Filmic grey = (%d,%d,%d), expected ~70\n", r, g, b);
        const bool ok = std::abs(r - 70) <= 5 && std::abs(g - 70) <= 5 && std::abs(b - 70) <= 5;
        printf("RESULT: %s\n", ok ? "PASS" : "FAIL");
        return ok ? 0 : 20;
    }

    const BYTE* px = at(kW / 2, kH / 2);
    const int r = px[0], g = px[1], b = px[2];
    readback->Unmap(0, nullptr);
    printf("centre pixel = (%d, %d, %d)\n", r, g, b);

    const int maxc = r > g ? (r > b ? r : b) : (g > b ? g : b);
    const int minc = r < g ? (r < b ? r : b) : (g < b ? g : b);
    const bool grey = (maxc - minc) <= 4;
    const bool notOriginal = std::abs(r - 204) > 10 || std::abs(g - 51) > 10 || std::abs(b - 26) > 10;
    printf("saturation=0 expected ~82 grey, got (%d,%d,%d) grey=%d changed=%d\n", r, g, b, grey ? 1 : 0,
           notOriginal ? 1 : 0);

    if (grey && notOriginal && r > 60 && r < 105) {
        printf("RESULT: PASS\n");
        return 0;
    }
    printf("RESULT: FAIL\n");
    return 15;
}
