// CameraFilters - shared HLSL sources (D3D11 and D3D12 use the same code,
// compiled as vs_4_0/ps_4_0 for D3D11 and vs_5_0/ps_5_0 for D3D12).
#include <string>

#include "shaders_hlsl.h"

namespace cfx {
namespace shaders {

const char* kVsSrc = R"HLSL(
void VSMain(uint id : SV_VertexID, out float4 pos : SV_Position, out float2 uv : TEXCOORD0)
{
    uv = float2((id << 1) & 2, id & 2);
    pos = float4(uv.x * 2.0 - 1.0, 1.0 - uv.y * 2.0, 0.0, 1.0);
}
)HLSL";

// Shared cbuffer + helpers --------------------------------------------------
const char* kPsHeader = R"HLSL(
Texture2D tColor : register(t10);
Texture3D tLut   : register(t11);
Texture2D tBloom : register(t12);
SamplerState sLinear : register(s10);

cbuffer CBFilters : register(b10)
{
    int   flags;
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
    float4 vignetteColor;
    float grainAmount;
    float lutSize;
    float2 texelSize;
    float bloomThreshold;
    float bloomIntensity;
    float bloomRadius;
    float dofStrength;
    float dofFocusX;
    float dofFocusY;
    float dofFocusRadius;
    float dofBlurScale;
    float hdrPaperWhite;
    float hdrPeakNits;
    float hdrBlack;
    float hdrLocal;
    float hdrLocalRadius;
    float hdrPad0;
    float hdrPad1;
    float hdrPad2;
    float lggLiftR; float lggLiftG; float lggLiftB; float lggPad0;
    float lggGammaR; float lggGammaG; float lggGammaB; float lggPad1;
    float lggGainR; float lggGainG; float lggGainB; float lggPad2;
    float levelBlack; float levelWhite; float levelMid; float curveStrength;
    float toneCurve; float clarityStrength; float clarityRadius; float debandThreshold;
    float debandRadius; float multiScaleBloom; float advancedPad0; float advancedPad1;
};

#define FLAG_SHARPEN   1
#define FLAG_VIGNETTE  2
#define FLAG_GRAIN     4
#define FLAG_LUT       8
#define FLAG_HDR       16
#define FLAG_BLOOM     32
#define FLAG_DOF       64
#define FLAG_PQ        128
#define FLAG_CAS       256
#define FLAG_DEBAND    512
#define FLAG_CLARITY   1024
#define FLAG_VIBRANCE  2048
#define FLAG_LGG       4096
#define FLAG_LEVELS    8192
#define FLAG_SRGB      16384
#define FLAG_SCRGB     32768

// SMPTE ST 2084 (PQ). 0..1 encodes 0..10000 nits.
float3 PQToLinear(float3 p)
{
    const float m1 = 2610.0 / 16384.0;
    const float m2 = 2523.0 / 4096.0 * 128.0;
    const float c1 = 3424.0 / 4096.0;
    const float c2 = 2413.0 / 4096.0 * 32.0;
    const float c3 = 2392.0 / 4096.0 * 32.0;
    float3 p2 = pow(max(p, 0.0), 1.0 / m2);
    float3 num = max(p2 - c1, 0.0);
    float3 den = max(c2 - c3 * p2, 1e-6);
    return pow(num / den, 1.0 / m1); // 1.0 = 10000 nits
}

float3 LinearToPQ(float3 L)
{
    const float m1 = 2610.0 / 16384.0;
    const float m2 = 2523.0 / 4096.0 * 128.0;
    const float c1 = 3424.0 / 4096.0;
    const float c2 = 2413.0 / 4096.0 * 32.0;
    const float c3 = 2392.0 / 4096.0 * 32.0;
    float3 Lm = pow(max(L, 0.0), m1);
    float3 num = c1 + c2 * Lm;
    float3 den = 1.0 + c3 * Lm;
    return pow(max(num / den, 0.0), m2);
}

// Paper-white-relative display linear: 1.0 = paper white, >1 = HDR headroom.
float3 ToDisplayLinear(float3 pq)
{
    return PQToLinear(pq) * (10000.0 / max(hdrPaperWhite, 1.0));
}

float3 FromDisplayLinear(float3 lin)
{
    return LinearToPQ(max(lin, 0.0) * (max(hdrPaperWhite, 1.0) / 10000.0));
}

// scRGB: 1.0 = 80 nits (DXGI convention), paper-white-relative for grading.
float3 ToDisplayLinearSCRGB(float3 c)
{
    return c * (80.0 / max(hdrPaperWhite, 1.0));
}
float3 FromDisplayLinearSCRGB(float3 c)
{
    return c * (max(hdrPaperWhite, 1.0) / 80.0);
}

float3 SRGBToLinear(float3 c)
{
    float3 lo = c / 12.92;
    float3 hi = pow(max((c + 0.055) / 1.055, 0.0), 2.4);
    return lerp(hi, lo, step(c, 0.04045));
}
float3 LinearToSRGB(float3 c)
{
    float3 lo = c * 12.92;
    float3 hi = 1.055 * pow(max(c, 0.0), 1.0 / 2.4) - 0.055;
    return lerp(hi, lo, step(c, 0.0031308));
}

float3 ApplyVibrance(float3 c, float amount)
{
    float l = dot(c, float3(0.2126, 0.7152, 0.0722));
    float sat = max(max(c.r, c.g), c.b) - min(min(c.r, c.g), c.b);
    float k = 1.0 + (amount - 1.0) * (1.0 - saturate(sat));
    return lerp(float3(l, l, l), c, k);
}

float3 ApplyLGG(float3 c)
{
    float3 lift = float3(lggLiftR, lggLiftG, lggLiftB);
    float3 gammaRgb = max(float3(lggGammaR, lggGammaG, lggGammaB), 1e-3);
    float3 gain = float3(lggGainR, lggGainG, lggGainB);
    c = c * gain + lift * (1.0 - c);
    return pow(max(c, 0.0), 1.0 / gammaRgb);
}

float3 ApplyLevels(float3 c)
{
    float b = levelBlack;
    float w = max(levelWhite, b + 1e-3);
    c = (c - b) / (w - b);
    return pow(max(c, 0.0), 1.0 / max(levelMid, 1e-3));
}

float3 ApplyToneCurve(float3 c)
{
    float3 t = c;
    if (toneCurve > 2.5)
        t = c * c * (3.0 - 2.0 * c);                 // smoothstep-ish filmic
    else if (toneCurve > 1.5)
        t = c / (1.0 + c);                            // Reinhard
    else if (toneCurve > 0.5) {
        const float a = 2.51, b = 0.03, cc = 2.43, d = 0.59, e = 0.14;
        t = saturate((c * (a * c + b)) / (c * (cc * c + d) + e)); // ACES fit
    }
    return lerp(c, t, saturate(curveStrength));
}

// Grading in paper-white-relative linear space (exposure in stops, gains for
// temperature/tint, multiplicative brightness).
float3 ApplyColorGradingLinear(float3 c)
{
    c *= exp2(exposure);
    c *= float3(exp2(temperature * 0.15), exp2(tint * 0.10), exp2(-temperature * 0.15));
    c *= (1.0 + brightness);
    c = (c - 0.5) * contrast + 0.5;
    if (flags & FLAG_VIBRANCE)
        c = ApplyVibrance(c, saturation);
    else {
        float l = dot(c, float3(0.2126, 0.7152, 0.0722));
        c = lerp(float3(l, l, l), c, saturation);
    }
    c = pow(max(c, 0.0), 1.0 / max(gamma, 1e-4));
    return max(c, 0.0);
}

// Soft-shoulder tone mapping: identity below `knee`, exponential roll-off
// above it, asymptotic to the display peak.
float3 ToneMapDisplayLinear(float3 L, float knee)
{
    float peakRel = max(max(hdrPeakNits, hdrPaperWhite), hdrPaperWhite) / max(hdrPaperWhite, 1.0);
    peakRel = max(peakRel, 1.0);
    float black = saturate(hdrBlack);
    L = max(L - black, 0.0) / max(1.0 - black, 1e-3);
    float3 over = max(L - knee, 0.0);
    float range = max(peakRel - knee, 1e-3);
    float3 soft = knee + range * (1.0 - exp(-over / range));
    return L + (soft - L) * step(1e-6, over);
}

float3 ApplyColorGrading(float3 c)
{
    c *= exp2(exposure);
    c.r += temperature * 0.08;
    c.b -= temperature * 0.08;
    c.g += tint * 0.08;
    c += brightness;
    c = (c - 0.5) * contrast + 0.5;
    if (flags & FLAG_VIBRANCE)
        c = ApplyVibrance(c, saturation);
    else {
        float luma = dot(c, float3(0.2126, 0.7152, 0.0722));
        c = lerp(float3(luma, luma, luma), c, saturation);
    }
    c = pow(max(c, 0.0), 1.0 / max(gamma, 1e-4));
    return c;
}

// Edge-preserving 3x3 average: only pixels within debandThreshold of the
// centre are averaged, so real edges survive.
float3 ApplyDeband(float2 uv, float3 c)
{
    float3 sum = 0.0;
    float wsum = 0.0;
    [unroll]
    for (int y = -1; y <= 1; ++y) {
        [unroll]
        for (int x = -1; x <= 1; ++x) {
            if (x == 0 && y == 0)
                continue;
            float3 s = tColor.SampleLevel(sLinear, uv + float2(x, y) * texelSize * max(debandRadius, 1.0), 0.0).rgb;
            float d = dot(abs(s - c), float3(0.3333333, 0.3333333, 0.3333333));
            float w = d < debandThreshold ? 1.0 : 0.0;
            sum += s * w;
            wsum += w;
        }
    }
    return wsum > 0.0 ? lerp(c, sum / wsum, 0.5) : c;
}

// Simplified contrast-adaptive sharpening (cross, 5 taps).
float3 ApplyCAS(float2 uv, float3 c)
{
    float2 o = texelSize * max(sharpenRadius, 1.0);
    float3 n = tColor.SampleLevel(sLinear, uv + float2(0.0, -1.0) * o, 0.0).rgb;
    float3 s = tColor.SampleLevel(sLinear, uv + float2(0.0, 1.0) * o, 0.0).rgb;
    float3 w = tColor.SampleLevel(sLinear, uv + float2(-1.0, 0.0) * o, 0.0).rgb;
    float3 e = tColor.SampleLevel(sLinear, uv + float2(1.0, 0.0) * o, 0.0).rgb;
    float3 avg = (n + s + w + e) * 0.25;
    float3 mn = min(min(n, s), min(w, e));
    float3 mx = max(max(n, s), max(w, e));
    float3 amp = saturate(min(mn, 1.0 - mx) / max(mx, 1e-4));
    float3 peak = -0.15 * amp + 0.30;
    return saturate(c + (c - avg) * peak * sharpenAmount);
}

// Local contrast from 4 neighbour taps.
float3 ApplyClarity(float2 uv, float3 c)
{
    float2 o = texelSize * max(clarityRadius, 1.0);
    float3 avg = (tColor.SampleLevel(sLinear, uv + float2(o.x, 0.0), 0.0).rgb +
                  tColor.SampleLevel(sLinear, uv - float2(o.x, 0.0), 0.0).rgb +
                  tColor.SampleLevel(sLinear, uv + float2(0.0, o.y), 0.0).rgb +
                  tColor.SampleLevel(sLinear, uv - float2(0.0, o.y), 0.0).rgb) * 0.25;
    float lc = dot(c, float3(0.2126, 0.7152, 0.0722));
    float la = dot(avg, float3(0.2126, 0.7152, 0.0722));
    return c + (lc - la) * clarityStrength * 2.0;
}

float3 FinishOutput(float3 c)
{
    if (flags & FLAG_HDR)
        c = max(c, 0.0);
    else
        c = saturate(c);
    return c;
}
)HLSL";

// Final grade pass (full res) -----------------------------------------------
static const std::string s_psFinal = std::string(kPsHeader) + R"HLSL(
float3 ApplySharpen(float2 uv, float3 c)
{
    float3 blur = float3(0.0, 0.0, 0.0);
    blur += tColor.SampleLevel(sLinear, uv + float2( 1.0, 0.0) * texelSize * sharpenRadius, 0.0).rgb;
    blur += tColor.SampleLevel(sLinear, uv + float2(-1.0, 0.0) * texelSize * sharpenRadius, 0.0).rgb;
    blur += tColor.SampleLevel(sLinear, uv + float2( 0.0, 1.0) * texelSize * sharpenRadius, 0.0).rgb;
    blur += tColor.SampleLevel(sLinear, uv + float2( 0.0,-1.0) * texelSize * sharpenRadius, 0.0).rgb;
    blur *= 0.25;
    return c + (c - blur) * sharpenAmount;
}

// Grade one raw (output-encoded) colour. The centre pixel and the DoF blur
// use the same function, so both take exactly the same colour path.
float3 GradeRaw(float3 raw)
{
    const bool pq = (flags & FLAG_PQ) != 0;
    const bool srgb = (flags & FLAG_SRGB) != 0;
    const bool scrgb = (flags & FLAG_SCRGB) != 0;
    const bool linearSpace = pq || srgb || scrgb;

    float3 c = raw;
    if (pq)
        c = ToDisplayLinear(raw);
    else if (srgb)
        c = SRGBToLinear(raw);
    else if (scrgb)
        c = ToDisplayLinearSCRGB(raw);

    if (flags & FLAG_LGG)
        c = ApplyLGG(c);
    if (flags & FLAG_LEVELS)
        c = ApplyLevels(c);

    c = linearSpace ? ApplyColorGradingLinear(c) : ApplyColorGrading(c);
    if (toneCurve > 0.5)
        c = ApplyToneCurve(c);

    if (pq)
        c = FromDisplayLinear(c);
    else if (srgb)
        c = LinearToSRGB(max(c, 0.0));
    else if (scrgb)
        c = FromDisplayLinearSCRGB(c);
    return c;
}

// Screen-space DoF: average the 24 raw taps first and run the colour pipeline
// once. Grading every tap separately was ~24x the ALU for the same look.
float3 ApplyDoF(float2 uv, float3 rawCenter, float3 gradedCenter)
{
    float d = distance(uv, float2(dofFocusX, dofFocusY));
    float f = smoothstep(dofFocusRadius, dofFocusRadius * 2.0, d) * dofStrength;
    if (f <= 0.001)
        return gradedCenter;

    float3 acc = rawCenter;
    float r = f * dofBlurScale * 0.012;
    [unroll]
    for (int i = 0; i < 12; ++i)
    {
        float a = i * 0.5235987756; // golden angle
        float w = 1.0 + 0.5 * float(i & 1);
        float2 off = float2(cos(a), sin(a)) * r * w;
        acc += tColor.SampleLevel(sLinear, uv + off, 0.0).rgb;
        acc += tColor.SampleLevel(sLinear, uv - off * 0.7, 0.0).rgb;
    }
    return GradeRaw(acc / 25.0);
}

float4 PSMain(float4 pos : SV_Position, float2 uv : TEXCOORD0) : SV_Target
{
    float3 raw = tColor.SampleLevel(sLinear, uv, 0.0).rgb;
    if (flags & FLAG_DEBAND)
        raw = ApplyDeband(uv, raw);

    float3 c = GradeRaw(raw);

    if (!(flags & FLAG_CAS) && (flags & FLAG_SHARPEN))
        c = ApplySharpen(uv, c);

    if (flags & FLAG_DOF)
        c = ApplyDoF(uv, raw, c);

    if (flags & FLAG_LUT)
    {
        float3 lc = clamp(c, 0.0, 1.0);
        float3 uvw = lc * ((lutSize - 1.0) / lutSize) + (0.5 / lutSize);
        c = tLut.SampleLevel(sLinear, uvw, 0.0).rgb;
    }

    if (flags & FLAG_VIGNETTE)
    {
        float d = distance(uv, float2(0.5, 0.5));
        float f = smoothstep(vignetteRadius * 0.25, vignetteRadius, d) * vignetteStrength;
        c = lerp(c, vignetteColor.rgb, saturate(f));
    }

    if (flags & FLAG_GRAIN)
    {
        float2 p = uv * float2(1920.0, 1080.0) + frame * 1.618;
        float n = frac(sin(dot(p, float2(12.9898, 78.233))) * 43758.5453);
        c += (n - 0.5) * grainAmount;
    }

    return float4(FinishOutput(c), 1.0);
}
)HLSL";
const char* kPsFinal = s_psFinal.c_str();

// Bloom brightpass (writes half-res RT) --------------------------------------
static const std::string s_psBright = std::string(kPsHeader) + R"HLSL(
float4 PSMain(float4 pos : SV_Position, float2 uv : TEXCOORD0) : SV_Target
{
    const bool pq = (flags & FLAG_PQ) != 0;
    const bool srgb = (flags & FLAG_SRGB) != 0;
    const bool scrgb = (flags & FLAG_SCRGB) != 0;
    // rt1 is already graded (and output-encoded by the final pass). Decode it to
    // paper-white linear, threshold, and re-encode. Grading it a second time
    // here used to double-apply exposure/saturation to the bloom source.
    float3 c = tColor.SampleLevel(sLinear, uv, 0.0).rgb;
    if (pq)
        c = ToDisplayLinear(c);
    else if (srgb)
        c = SRGBToLinear(c);
    else if (scrgb)
        c = ToDisplayLinearSCRGB(c);

    float luma = dot(c, float3(0.2126, 0.7152, 0.0722));
    float w = saturate((luma - bloomThreshold) / max(bloomThreshold, 1e-4));
    c *= w;
    if (pq)
        c = FromDisplayLinear(c);
    else if (srgb)
        c = LinearToSRGB(max(c, 0.0));
    else if (scrgb)
        c = FromDisplayLinearSCRGB(c);
    return float4(FinishOutput(c), 1.0);
}
)HLSL";
const char* kPsBright = s_psBright.c_str();

// Separable gaussian blur (half-res, 9 taps) ----------------------------------
static const std::string s_psBlurH = std::string(kPsHeader) + R"HLSL(
float4 PSMain(float4 pos : SV_Position, float2 uv : TEXCOORD0) : SV_Target
{
    const float weights[5] = { 0.227027, 0.1945946, 0.1216216, 0.054054, 0.016216 };
    float3 c = tColor.SampleLevel(sLinear, uv, 0.0).rgb * weights[0];
    [unroll]
    for (int i = 1; i < 5; ++i)
    {
        float2 off = float2(texelSize.x * float(i) * bloomRadius, 0.0);
        c += tColor.SampleLevel(sLinear, uv + off, 0.0).rgb * weights[i];
        c += tColor.SampleLevel(sLinear, uv - off, 0.0).rgb * weights[i];
    }
    return float4(c, 1.0);
}
)HLSL";
const char* kPsBlurH = s_psBlurH.c_str();

static const std::string s_psBlurV = std::string(kPsHeader) + R"HLSL(
float4 PSMain(float4 pos : SV_Position, float2 uv : TEXCOORD0) : SV_Target
{
    const float weights[5] = { 0.227027, 0.1945946, 0.1216216, 0.054054, 0.016216 };
    float3 c = tColor.SampleLevel(sLinear, uv, 0.0).rgb * weights[0];
    [unroll]
    for (int i = 1; i < 5; ++i)
    {
        float2 off = float2(0.0, texelSize.y * float(i) * bloomRadius);
        c += tColor.SampleLevel(sLinear, uv + off, 0.0).rgb * weights[i];
        c += tColor.SampleLevel(sLinear, uv - off, 0.0).rgb * weights[i];
    }
    return float4(c, 1.0);
}
)HLSL";
const char* kPsBlurV = s_psBlurV.c_str();

// Final composite (graded full-res + bloom, writes the back buffer) -----------
static const std::string s_psComposite = std::string(kPsHeader) + R"HLSL(
float4 PSMain(float4 pos : SV_Position, float2 uv : TEXCOORD0) : SV_Target
{
    const bool pq = (flags & FLAG_PQ) != 0;
    const bool srgb = (flags & FLAG_SRGB) != 0;
    const bool scrgb = (flags & FLAG_SCRGB) != 0;

    float3 raw = tColor.SampleLevel(sLinear, uv, 0.0).rgb;
    if (flags & FLAG_CAS)
        raw = ApplyCAS(uv, raw);
    if (flags & FLAG_CLARITY)
        raw = ApplyClarity(uv, raw);

    float3 c = raw;
    if (pq)
        c = ToDisplayLinear(raw);
    else if (srgb)
        c = SRGBToLinear(raw);
    else if (scrgb)
        c = ToDisplayLinearSCRGB(raw);

    if (pq || scrgb)
    {
        float peakRel = max(max(hdrPeakNits, hdrPaperWhite), hdrPaperWhite) / max(hdrPaperWhite, 1.0);
        float knee = peakRel * 0.85;
        if (pq && hdrLocal > 0.001)
        {
            float2 o = texelSize * max(hdrLocalRadius, 1.0);
            float l0 = dot(ToDisplayLinear(tColor.SampleLevel(sLinear, uv + float2(o.x, 0.0), 0.0).rgb),
                           float3(0.2126, 0.7152, 0.0722));
            float l1 = dot(ToDisplayLinear(tColor.SampleLevel(sLinear, uv - float2(o.x, 0.0), 0.0).rgb),
                           float3(0.2126, 0.7152, 0.0722));
            float l2 = dot(ToDisplayLinear(tColor.SampleLevel(sLinear, uv + float2(0.0, o.y), 0.0).rgb),
                           float3(0.2126, 0.7152, 0.0722));
            float l3 = dot(ToDisplayLinear(tColor.SampleLevel(sLinear, uv - float2(0.0, o.y), 0.0).rgb),
                           float3(0.2126, 0.7152, 0.0722));
            float avg = (l0 + l1 + l2 + l3) * 0.25;
            knee = lerp(peakRel * 0.85, peakRel * 0.55, saturate(avg / max(peakRel, 1e-3)) * hdrLocal);
        }

        if (flags & FLAG_BLOOM)
        {
            float3 b;
            if (multiScaleBloom > 0.5)
            {
                float2 o = texelSize * 6.0;
                b = ToDisplayLinear(tBloom.SampleLevel(sLinear, uv, 0.0).rgb) * 0.5 +
                    ToDisplayLinear(tBloom.SampleLevel(sLinear, uv + float2(o.x, 0.0), 0.0).rgb) * 0.25 +
                    ToDisplayLinear(tBloom.SampleLevel(sLinear, uv - float2(o.x, 0.0), 0.0).rgb) * 0.25;
            }
            else
            {
                b = ToDisplayLinear(tBloom.SampleLevel(sLinear, uv, 0.0).rgb);
            }
            c += b * bloomIntensity;
        }

        c = ToneMapDisplayLinear(c, knee);
        c = pq ? FromDisplayLinear(c) : FromDisplayLinearSCRGB(c);
    }
    else if (srgb)
    {
        if (flags & FLAG_BLOOM)
            c += SRGBToLinear(tBloom.SampleLevel(sLinear, uv, 0.0).rgb) * bloomIntensity;
        c = LinearToSRGB(max(c, 0.0));
    }
    else if (flags & FLAG_BLOOM)
    {
        float3 b = tBloom.SampleLevel(sLinear, uv, 0.0).rgb;
        c += b * bloomIntensity;
    }

    return float4(FinishOutput(c), 1.0);
}
)HLSL";
const char* kPsComposite = s_psComposite.c_str();

} // namespace shaders
} // namespace cfx
