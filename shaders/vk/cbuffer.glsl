// Shared uniform block + samplers for the Vulkan filter shaders.
// std140 layout mirrors shaders_hlsl.h CB exactly (27 rows = 432 bytes).
layout(binding = 0, std140) uniform CBFilters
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
    vec4  vignetteColor;
    float grainAmount;
    float lutSize;
    vec2  texelSize;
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
    float autoHdrStrength;
    float autoHdrTarget;
    float hdrBoost;
    float tempGainR;
    float lggLiftR; float lggLiftG; float lggLiftB; float gamutMap;
    float lggGammaR; float lggGammaG; float lggGammaB; float tintGainG;
    float lggGainR; float lggGainG; float lggGainB; float tempGainB;
    float levelBlack; float levelWhite; float levelMid; float curveStrength;
    float toneCurve; float clarityStrength; float clarityRadius; float debandThreshold;
    float debandRadius; float multiScaleBloom; float hudProtect; float hudMargin;
    float highlights; float shadows; float midtoneContrast; float hueShift;
    float lutStrength; float lutInterp; float lutSpace; float debugView;
    float renoDrtMidGray; float renoDrtDechroma; float renoDrtFlare; float renoDrtHueCorrection;
    float renoDrtScaling; float renoDrtWhiteClip; float renoDrtToneMap; float renoDrtHueMethod;
    float lutBrightness; float chromaAmount; float lensDistortion; float hdrSun;
    float hdrSunRadius; float hdrSunThreshold; float gamutExpand;
    float anamorphic; float halation; float glowPad0; float glowPad1;
    float ditherAmount; float ditherPad0; float ditherPad1; float ditherPad2;
    float depthFog; float depthFogStart; float depthFogEnd; float depthSkyTint;
    float depthReversed; float depthAvailable; float depthNear; float depthFar;
    float depthFocus; float depthRange; float depthBlur; float depthDof;
} ubo;

layout(binding = 1) uniform sampler2D tColor;
layout(binding = 2) uniform sampler3D tLut;
layout(binding = 3) uniform sampler2D tBloom;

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
#define FLAG_AUTOHDR   65536
#define FLAG_SDR_IN_HDR 131072
#define FLAG_HUD_PROTECT 262144
#define FLAG_HUD_GRADE_EDGES 524288
#define FLAG_MERGED 1048576
#define FLAG_HUD_DEBUG 2097152
#define FLAG_HUD_HALF 4194304
#define FLAG_GRADE_EXT 8388608
#define FLAG_LUT_TETRA 16777216
#define FLAG_GRAIN_FILM 33554432
#define FLAG_RENODRT 67108864
#define FLAG_HUD_EDGE_ONLY 268435456
#define FLAG_BAKED_GRADE int(0x80000000u)

// SMPTE ST 2084 (PQ). 0..1 encodes 0..10000 nits.
vec3 PQToLinear(vec3 p)
{
    const float m1 = 2610.0 / 16384.0;
    const float m2 = 2523.0 / 4096.0 * 128.0;
    const float c1 = 3424.0 / 4096.0;
    const float c2 = 2413.0 / 4096.0 * 32.0;
    const float c3 = 2392.0 / 4096.0 * 32.0;
    vec3 p2 = pow(max(p, vec3(0.0)), vec3(1.0 / m2));
    vec3 num = max(p2 - c1, vec3(0.0));
    vec3 den = max(vec3(c2) - vec3(c3) * p2, vec3(1e-6));
    return pow(num / den, vec3(1.0 / m1));
}

vec3 LinearToPQ(vec3 L)
{
    const float m1 = 2610.0 / 16384.0;
    const float m2 = 2523.0 / 4096.0 * 128.0;
    const float c1 = 3424.0 / 4096.0;
    const float c2 = 2413.0 / 4096.0 * 32.0;
    const float c3 = 2392.0 / 4096.0 * 32.0;
    vec3 Lm = pow(max(L, vec3(0.0)), vec3(m1));
    vec3 num = vec3(c1) + vec3(c2) * Lm;
    vec3 den = vec3(1.0) + vec3(c3) * Lm;
    return pow(max(num / den, vec3(0.0)), vec3(m2));
}

vec3 ToDisplayLinear(vec3 pq)
{
    return PQToLinear(pq) * (10000.0 / max(ubo.hdrPaperWhite, 1.0));
}
vec3 FromDisplayLinear(vec3 lin)
{
    return LinearToPQ(max(lin, vec3(0.0)) * (max(ubo.hdrPaperWhite, 1.0) / 10000.0));
}
vec3 ToDisplayLinearSCRGB(vec3 c)
{
    return c * (80.0 / max(ubo.hdrPaperWhite, 1.0));
}
vec3 FromDisplayLinearSCRGB(vec3 c)
{
    return c * (max(ubo.hdrPaperWhite, 1.0) / 80.0);
}

vec3 SRGBToLinear(vec3 c)
{
    vec3 lo = c / 12.92;
    vec3 hi = pow(max((c + 0.055) / 1.055, vec3(0.0)), vec3(2.4));
    return mix(hi, lo, step(c, vec3(0.04045)));
}
vec3 LinearToSRGB(vec3 c)
{
    vec3 lo = c * 12.92;
    vec3 hi = vec3(1.055) * pow(max(c, vec3(0.0)), vec3(1.0 / 2.4)) - vec3(0.055);
    return mix(hi, lo, step(c, vec3(0.0031308)));
}

vec3 ApplyVibrance(vec3 c, float amount)
{
    float l = dot(c, vec3(0.2126, 0.7152, 0.0722));
    float sat = max(max(c.r, c.g), c.b) - min(min(c.r, c.g), c.b);
    float k = 1.0 + (amount - 1.0) * (1.0 - clamp(sat, 0.0, 1.0));
    return mix(vec3(l), c, k);
}

vec3 ApplyLGG(vec3 c)
{
    vec3 lift = vec3(ubo.lggLiftR, ubo.lggLiftG, ubo.lggLiftB);
    vec3 gammaRgb = max(vec3(ubo.lggGammaR, ubo.lggGammaG, ubo.lggGammaB), vec3(1e-3));
    vec3 gain = vec3(ubo.lggGainR, ubo.lggGainG, ubo.lggGainB);
    c = c * gain + lift * (vec3(1.0) - c);
    return pow(max(c, vec3(0.0)), vec3(1.0) / gammaRgb);
}

vec3 ApplyLevels(vec3 c)
{
    float b = ubo.levelBlack;
    float w = max(ubo.levelWhite, b + 1e-3);
    c = (c - b) / (w - b);
    return pow(max(c, vec3(0.0)), vec3(1.0 / max(ubo.levelMid, 1e-3)));
}

// Hermite-spline shoulder, the normalised form of RenoDX RenoDRT's rolloff
// (MIT, (c) Carlos Lopez). Only the scalar curve is used here.
float HermiteRolloff(float x, float targetWhite, float maxWhite)
{
    float lw = max(maxWhite, 1.001);
    float e1 = clamp(x / lw, 0.0, 1.0);
    float maxLum = clamp(targetWhite / lw, 0.0, 1.0);
    float knee = 1.5 * maxLum - 0.5;
    float t = clamp((e1 - knee) / max(1.0 - knee, 1e-6), 0.0, 1.0);
    float t2 = t * t;
    float t3 = t2 * t;
    float h00 = 2.0 * t3 - 3.0 * t2 + 1.0;
    float h10 = t3 - 2.0 * t2 + t;
    float h01 = -2.0 * t3 + 3.0 * t2;
    float rolled = h00 * knee + h10 * (1.0 - knee) + h01 * maxLum;
    float e2 = (e1 < knee) ? e1 : rolled;
    return clamp(lw * e2, 0.0, 1.0);
}

vec3 ToneMapRenoDRT(vec3 c)
{
    return vec3(HermiteRolloff(c.r, 1.0, 1.5),
                HermiteRolloff(c.g, 1.0, 1.5),
                HermiteRolloff(c.b, 1.0, 1.5));
}

vec3 ToneMapDICE(vec3 c)
{
    const float w2 = 4.0;
    c = max(c, vec3(0.0));
    return clamp(c * (vec3(1.0) + c / w2) / (vec3(1.0) + c), 0.0, 1.0);
}

vec3 ToneMapFrostbite(vec3 c)
{
    const float threshold = 0.30;
    vec3 over = max(c - vec3(threshold), vec3(0.0));
    vec3 rolled = vec3(threshold) + (1.0 - threshold) * (vec3(1.0) - exp(-over / (1.0 - threshold)));
    return mix(c, rolled, step(vec3(threshold), c));
}

// 0 off, 1 ACES, 2 Reinhard, 3 filmic, 4 RenoDRT, 5 DICE, 6 Frostbite,
// 7 Neutral. Strength blends back to the uncurved input.
vec3 ApplyToneCurve(vec3 c)
{
    // Clamp negative out-of-gamut components before evaluating rational tone
    // curves (Reinhard divides by 0 at c == -1; ACES flips sign for c < 0).
    vec3 p = max(c, vec3(0.0));
    vec3 t = p;
    if (ubo.toneCurve > 6.5)
        t = clamp(p, 0.0, 1.0);
    else if (ubo.toneCurve > 5.5)
        t = ToneMapFrostbite(p);
    else if (ubo.toneCurve > 4.5)
        t = ToneMapDICE(p);
    else if (ubo.toneCurve > 3.5)
        t = ToneMapRenoDRT(p);
    else if (ubo.toneCurve > 2.5)
        t = vec3(1.0) - exp(-p);
    else if (ubo.toneCurve > 1.5)
        t = p / (vec3(1.0) + p);
    else if (ubo.toneCurve > 0.5)
    {
        const float a = 2.51, b = 0.03, cc = 2.43, d = 0.59, e = 0.14;
        t = clamp((p * (a * p + b)) / (p * (cc * p + d) + e), 0.0, 1.0);
    }
    return mix(c, t, clamp(ubo.curveStrength, 0.0, 1.0));
}

vec3 ApplyHighlightShadow(vec3 c, float hi, float sh)
{
    float l = dot(c, vec3(0.2126, 0.7152, 0.0722));
    float shadowMask = 1.0 - smoothstep(0.0, 0.35, l);
    float highlightMask = smoothstep(0.35, 1.0, l);
    float gain = 1.0 + sh * 0.30 * shadowMask + hi * 0.30 * highlightMask;
    return max(c * gain, vec3(0.0));
}

vec3 ApplyHueShift(vec3 c, float amount)
{
    if (abs(amount) < 1e-4)
        return c;
    float angle = amount * 1.04719755;
    float ca = cos(angle);
    float sa = sin(angle);
    vec3 k = vec3(0.57735027);
    return c * ca + cross(k, c) * sa + k * dot(k, c) * (1.0 - ca);
}

vec3 ApplyMidtoneContrast(vec3 c, float amount)
{
    const float mid = 0.18;
    return vec3(mid) * pow(max(c, vec3(0.0)) / mid, vec3(amount));
}

// --- RenoDRT full pipeline --------------------------------------------------
float RenoDrtDiv(float x, float y, float fallback)
{
    return abs(y) > 1e-6 ? x / y : fallback;
}

vec3 RenoDrtOkLabFromBT709(vec3 c)
{
    const mat3 m1 = transpose(mat3(
        0.4122214708, 0.5363325363, 0.0514459929,
        0.2119034982, 0.6806995451, 0.1073969566,
        0.0883024619, 0.2817188376, 0.6299787005));
    const mat3 m2 = transpose(mat3(
        0.2104542553, 0.7936177850, -0.0040720468,
        1.9779984951, -2.4285922050, 0.4505937099,
        0.0259040371, 0.7827717662, -0.8086757660));
    vec3 lms = m1 * c;
    lms = sign(lms) * pow(abs(lms), vec3(1.0 / 3.0));
    return m2 * lms;
}

vec3 RenoDrtBT709FromOkLab(vec3 lab)
{
    const mat3 m1 = transpose(mat3(
        1.0, 0.3963377774, 0.2158037573,
        1.0, -0.1055613458, -0.0638541728,
        1.0, -0.0894841775, -1.2914855480));
    const mat3 m2 = transpose(mat3(
        4.0767416621, -3.3077115913, 0.2309699292,
        -1.2684380046, 2.6097574011, -0.3413193965,
        -0.0041960863, -0.7034186147, 1.7076147010));
    vec3 lms = m1 * lab;
    lms = lms * lms * lms;
    return m2 * lms;
}

float RenoDrtHighlights(float x, float highlights, float midGray)
{
    if (abs(highlights - 1.0) < 1e-4)
        return x;
    float t = 0.0;
    if (x > midGray)
        t = clamp(log2(x / midGray) / log2(1.0 / midGray), 0.0, 1.0);
    t = t * t * t * (t * (t * 6.0 - 15.0) + 10.0);
    if (highlights > 1.0)
        return mix(x, midGray * pow(x / midGray, highlights), t);
    float b = midGray * pow(x / midGray, 2.0 - highlights);
    return RenoDrtDiv(x * x, mix(x, b, t), x);
}

float RenoDrtShadows(float x, float shadows, float midGray)
{
    if (abs(shadows - 1.0) < 1e-4)
        return x;
    float ratio = max(RenoDrtDiv(x, midGray, 0.0), 0.0);
    float baseTerm = x * midGray;
    float baseScale = RenoDrtDiv(baseTerm, ratio, 0.0);
    float shadowFloor = midGray / 16.0;
    float t = 1.0;
    if (x > shadowFloor)
        t = clamp(log2(x / midGray) / log2(shadowFloor / midGray), 0.0, 1.0);
    t = t * t * t * (t * (t * 6.0 - 15.0) + 10.0);
    if (shadows > 1.0) {
        float raised = x * (1.0 + RenoDrtDiv(baseTerm, pow(ratio, shadows), 0.0));
        float reference = x * (1.0 + baseScale);
        return x + (raised - reference) * t;
    }
    float lowered = x * (1.0 - RenoDrtDiv(baseTerm, pow(ratio, 2.0 - shadows), 0.0));
    float reference = x * (1.0 - baseScale);
    return x + (lowered - reference) * t;
}

float RenoDrtContrast(float x, float contrast, float midGray)
{
    return pow(max(x, 0.0) / midGray, contrast) * midGray;
}

float RenoDrtDaniele(float x, float peakRel, float midGray, float flare)
{
    const float n_r = 100.0;
    const float n = max(peakRel, 1.0) * 100.0;
    const float g = 1.0;
    const float c = clamp(midGray, 0.02, 0.5);
    const float c_d = 10.0;
    const float w_g = 10.013;
    const float t_1 = max(flare, 0.0);
    const float m_0 = n / n_r;
    const float m_1 = 0.5 * (m_0 + sqrt(m_0 * (m_0 + 4.0 * t_1)));
    const float r_hit = 128.0 + 128.0 * (log(m_0) / log(100.0));
    const float u = pow((r_hit / m_1) / ((r_hit / m_1) + 1.0), g);
    const float m = m_1 / u;
    const float w_i = log(n / 100.0) / log(2.0);
    const float c_t = (c_d / n_r) * (1.0 + w_i * w_g);
    const float g_ip = 0.5 * (c_t + sqrt(c_t * (c_t + 4.0 * t_1)));
    const float g_ratio = pow(max(g_ip / m, 1e-6), 1.0 / g);
    const float g_ipp2 = -m * g_ratio / max(g_ratio - 1.0, 1e-6);
    const float w_2 = c / max(g_ipp2, 1e-6);
    const float s_2 = w_2 * m_1;
    const float u_2 = pow((r_hit / m_1) / ((r_hit / m_1) + w_2), g);
    const float m_2 = m_1 / max(u_2, 1e-6);
    const float ts = pow(max(0.0, x) / max(x + s_2, 1e-6), g) * m_2;
    return max((ts * ts) / max(ts + t_1, 1e-6), 0.0);
}

float RenoDrtNeutwo(float x, float peak, float clip)
{
    const float p = max(peak, 1e-3);
    const float c = max(clip, p * 1.001);
    const float cc = c * c;
    const float pp = p * p;
    const float xx = x * x;
    return (c * p * x) / sqrt(max(xx * (cc - pp) + cc * pp, 1e-6));
}

float RenoDrtToneMapCurve(float x, float method, float peakRel, float midGray, float flare, float white)
{
    if (method > 1.5)
        return RenoDrtNeutwo(x, max(peakRel, 1.0), max(white, max(peakRel, 1.0) * 1.001));
    if (method > 0.5) {
        const float v = RenoDrtDaniele(x, peakRel, midGray, flare);
        const float vp = RenoDrtDaniele(peakRel, peakRel, midGray, flare);
        const float t = clamp(v / max(vp, 1e-4), 0.0, 1.0);
        return peakRel > 2.0 ? t * peakRel : t;
    }
    // SDR keeps the 1.5x-headroom mapping into paper white. A large HDR peak
    // (peak / paper white > 2) pushes the normalised target below the knee and
    // the old curve returns 0 for every shadow; anchor HDR at the display peak
    // with a 1.5x shoulder so shadows/midtones stay identity.
    const float w = max(white, 1.0);
    if (w > 2.0)
        return HermiteRolloff(x, w, w * 1.5);
    return HermiteRolloff(x, 1.0, w);
}

vec3 RenoDrtIctcpFromBT709(vec3 c)
{
    const mat3 lmsMat = transpose(mat3(
        0.295764088, 0.623072445, 0.0811667516,
        0.156191974, 0.727251648, 0.116557933,
        0.0351022854, 0.156589955, 0.808302998));
    const mat3 iptMat = transpose(mat3(
        0.4, 0.4, 0.2,
        4.455, -4.851, 0.396,
        0.8056, 0.3572, -1.1628));
    vec3 lms = max(lmsMat * c, vec3(0.0));
    vec3 plms = LinearToPQ(lms / 100.0);
    return iptMat * plms;
}

vec3 RenoDrtBT709FromIctcp(vec3 ictcp)
{
    const mat3 iptInv = transpose(mat3(
        1.0, 0.09756893, 0.20522643,
        1.0, -0.11387649, 0.13321716,
        1.0, 0.03261511, -0.67688718));
    const mat3 bt709Mat = transpose(mat3(
        6.17353248, -5.32089900, 0.147354885,
        -1.32403194, 2.56026983, -0.236238613,
        -0.0115983877, -0.264921456, 1.27652633));
    vec3 plms = iptInv * ictcp;
    vec3 lms = PQToLinear(plms) * 100.0;
    return bt709Mat * lms;
}

vec3 RenoDrtFull(vec3 c, float peakRel, float midGray, float exposureGain,
                 float highlights, float shadows, float contrast, float saturation,
                 float dechroma, float flare, float hueCorrection, float scaling,
                 float whiteClip, float toneMapMethod, float hueMethod)
{
    c = max(c, vec3(0.0));
    midGray = clamp(midGray, 0.02, 0.5);
    float yOriginal = dot(c, vec3(0.2126, 0.7152, 0.0722));
    float y = yOriginal * exposureGain;
    y = RenoDrtHighlights(y, highlights, midGray);
    y = RenoDrtShadows(y, shadows, midGray);

    if (abs(contrast - 1.0) > 1e-4 || abs(flare) > 1e-6) {
        float yn = RenoDrtDiv(y, midGray, 0.0);
        float cf = RenoDrtDiv(yn + flare, yn, 1.0);
        cf = mix(cf, 1.0, clamp(yn, 0.0, 1.0));
        y = RenoDrtContrast(y, contrast * cf, midGray);
    }

    float white = whiteClip > 0.01 ? whiteClip : max(peakRel, 1.0);
    vec3 result;
    if (scaling > 0.5) {
        result = vec3(RenoDrtToneMapCurve(c.r * exposureGain, toneMapMethod, peakRel, midGray, flare, white),
                      RenoDrtToneMapCurve(c.g * exposureGain, toneMapMethod, peakRel, midGray, flare, white),
                      RenoDrtToneMapCurve(c.b * exposureGain, toneMapMethod, peakRel, midGray, flare, white));
    } else {
        float yNew = y > 0.0 ? RenoDrtToneMapCurve(y, toneMapMethod, peakRel, midGray, flare, white) : 0.0;
        float scale = yOriginal > 0.0 ? yNew / yOriginal : (yNew > 0.0 ? 1.0 : 0.0);
        result = c * scale;
    }

    // Hue correction is the identity on the luminance-preserving scaling path
    // (output = k * input keeps OkLab a/b parallel), so only run it with
    // per-channel tone mapping.
    bool hueActive = hueCorrection > 0.001 && scaling > 0.5;
    if (dechroma > 0.001 || abs(saturation - 1.0) > 0.001 || hueActive) {
        bool useIctcp = hueMethod > 0.5;
        vec3 lab = useIctcp ? RenoDrtIctcpFromBT709(result) : RenoDrtOkLabFromBT709(result);
        if (dechroma > 0.001) {
            float t = clamp(pow(RenoDrtDiv(yOriginal, white, 0.0), 1.0 - dechroma), 0.0, 1.0);
            lab.yz *= mix(1.0, 0.0, t);
        }
        lab.yz *= saturation;
        if (hueActive) {
            vec3 srcLab = useIctcp ? RenoDrtIctcpFromBT709(c) : RenoDrtOkLabFromBT709(c);
            float pre = length(lab.yz);
            lab.yz = mix(lab.yz, srcLab.yz, clamp(hueCorrection, 0.0, 1.0));
            float post = length(lab.yz);
            lab.yz *= RenoDrtDiv(pre, post, 1.0);
        }
        result = useIctcp ? RenoDrtBT709FromIctcp(lab) : RenoDrtBT709FromOkLab(lab);
    }
    return max(result, vec3(0.0));
}

// lutSpace: 0 = container, 1 = sRGB, 2 = display linear.
vec3 LutSpaceFromContainer(vec3 c)
{
    if (ubo.lutSpace > 1.5)
    {
        if ((ubo.flags & FLAG_PQ) != 0)
            return ToDisplayLinear(c);
        if ((ubo.flags & FLAG_SCRGB) != 0)
            return ToDisplayLinearSCRGB(c);
        return SRGBToLinear(c);
    }
    if (ubo.lutSpace > 0.5)
    {
        if ((ubo.flags & FLAG_PQ) != 0)
            return LinearToSRGB(ToDisplayLinear(c));
        if ((ubo.flags & FLAG_SCRGB) != 0)
            return LinearToSRGB(ToDisplayLinearSCRGB(c));
        return c;
    }
    return c;
}

vec3 LutSpaceToContainer(vec3 c)
{
    if (ubo.lutSpace > 1.5)
    {
        if ((ubo.flags & FLAG_PQ) != 0)
            return FromDisplayLinear(c);
        if ((ubo.flags & FLAG_SCRGB) != 0)
            return FromDisplayLinearSCRGB(c);
        return LinearToSRGB(max(c, vec3(0.0)));
    }
    if (ubo.lutSpace > 0.5)
    {
        if ((ubo.flags & FLAG_PQ) != 0)
            return FromDisplayLinear(SRGBToLinear(c));
        if ((ubo.flags & FLAG_SCRGB) != 0)
            return FromDisplayLinearSCRGB(SRGBToLinear(c));
        return c;
    }
    return c;
}

vec3 SampleLutTetrahedral(vec3 c)
{
    float n = max(ubo.lutSize, 2.0);
    float o = 1.0 / n;
    vec3 coord = clamp(c, 0.0, 1.0) * (n - 1.0);
    vec3 i0 = floor(coord);
    vec3 f = coord - i0;
    vec3 p000 = (i0 + 0.5) * o;
    vec3 p100 = (min(i0 + vec3(1.0, 0.0, 0.0), vec3(n - 1.0)) + 0.5) * o;
    vec3 p010 = (min(i0 + vec3(0.0, 1.0, 0.0), vec3(n - 1.0)) + 0.5) * o;
    vec3 p001 = (min(i0 + vec3(0.0, 0.0, 1.0), vec3(n - 1.0)) + 0.5) * o;
    vec3 p110 = (min(i0 + vec3(1.0, 1.0, 0.0), vec3(n - 1.0)) + 0.5) * o;
    vec3 p101 = (min(i0 + vec3(1.0, 0.0, 1.0), vec3(n - 1.0)) + 0.5) * o;
    vec3 p011 = (min(i0 + vec3(0.0, 1.0, 1.0), vec3(n - 1.0)) + 0.5) * o;
    vec3 p111 = (min(i0 + vec3(1.0, 1.0, 1.0), vec3(n - 1.0)) + 0.5) * o;
    vec3 c000 = textureLod(tLut, p000, 0.0).rgb;
    if (f.r >= f.g)
    {
        if (f.g >= f.b) {
            vec3 c100 = textureLod(tLut, p100, 0.0).rgb;
            vec3 c110 = textureLod(tLut, p110, 0.0).rgb;
            vec3 c111 = textureLod(tLut, p111, 0.0).rgb;
            return c000 + f.r * (c100 - c000) + f.g * (c110 - c100) + f.b * (c111 - c110);
        }
        if (f.r >= f.b) {
            vec3 c100 = textureLod(tLut, p100, 0.0).rgb;
            vec3 c101 = textureLod(tLut, p101, 0.0).rgb;
            vec3 c111 = textureLod(tLut, p111, 0.0).rgb;
            return c000 + f.r * (c100 - c000) + f.b * (c101 - c100) + f.g * (c111 - c101);
        }
        vec3 c001 = textureLod(tLut, p001, 0.0).rgb;
        vec3 c101 = textureLod(tLut, p101, 0.0).rgb;
        vec3 c111 = textureLod(tLut, p111, 0.0).rgb;
        return c000 + f.b * (c001 - c000) + f.r * (c101 - c001) + f.g * (c111 - c101);
    }
    if (f.b >= f.g) {
        vec3 c001 = textureLod(tLut, p001, 0.0).rgb;
        vec3 c011 = textureLod(tLut, p011, 0.0).rgb;
        vec3 c111 = textureLod(tLut, p111, 0.0).rgb;
        return c000 + f.b * (c001 - c000) + f.g * (c011 - c001) + f.r * (c111 - c011);
    }
    if (f.b >= f.r) {
        vec3 c010 = textureLod(tLut, p010, 0.0).rgb;
        vec3 c011 = textureLod(tLut, p011, 0.0).rgb;
        vec3 c111 = textureLod(tLut, p111, 0.0).rgb;
        return c000 + f.g * (c010 - c000) + f.b * (c011 - c010) + f.r * (c111 - c011);
    }
    vec3 c010 = textureLod(tLut, p010, 0.0).rgb;
    vec3 c110 = textureLod(tLut, p110, 0.0).rgb;
    vec3 c111 = textureLod(tLut, p111, 0.0).rgb;
    return c000 + f.g * (c010 - c000) + f.r * (c110 - c010) + f.b * (c111 - c110);
}

vec3 SampleLut(vec3 c)
{
    c = clamp(c, 0.0, 1.0);
    if ((ubo.flags & FLAG_LUT_TETRA) != 0)
        return SampleLutTetrahedral(c);
    vec3 uvw = c * ((ubo.lutSize - 1.0) / ubo.lutSize) + (0.5 / ubo.lutSize);
    return textureLod(tLut, uvw, 0.0).rgb;
}

vec3 ApplyLut(vec3 c, float hudGrade)
{
    vec3 before = c;
    // In scRGB container space the signal is linear nits/80, so values above
    // 1.0 would clip against the [0, 1] LUT. Shape through PQ for sampling,
    // then decode back, so highlight detail survives.
    bool scrgbContainer = (ubo.flags & FLAG_SCRGB) != 0 && ubo.lutSpace < 0.5;
    vec3 shaped = scrgbContainer ? FromDisplayLinear(ToDisplayLinearSCRGB(c)) : c;
    vec3 sampled = SampleLut(LutSpaceFromContainer(shaped));
    sampled *= max(ubo.lutBrightness, 0.0);
    sampled = LutSpaceToContainer(sampled);
    if (scrgbContainer)
        sampled = FromDisplayLinearSCRGB(ToDisplayLinear(sampled));
    c = mix(before, sampled, clamp(ubo.lutStrength, 0.0, 1.0));
    return mix(c, before, clamp(hudGrade, 0.0, 1.0));
}

vec3 ApplyFilmGrain(vec3 c, vec2 p, float frameNo, float amount)
{
    float l = dot(c, vec3(0.2126, 0.7152, 0.0722));
    float density = clamp(1.0 - l, 0.0, 1.0);
    vec2 q = p + vec2(37.0, 17.0) * mod(frameNo, 64.0);
    float n0 = fract(52.9829189 * fract(dot(q, vec2(0.06711056, 0.00583715))));
    float n1 = fract(52.9829189 * fract(dot(q + vec2(19.0, 7.0), vec2(0.06711056, 0.00583715))));
    float n2 = fract(52.9829189 * fract(dot(q + vec2(41.0, 29.0), vec2(0.06711056, 0.00583715))));
    vec3 grain = vec3(n0, n1, n2) - 0.5;
    float weight = (0.35 + 0.65 * density) * amount;
    return c + grain * weight;
}

vec3 FalseColor(float t)
{
    t = clamp(t, 0.0, 1.0);
    if (t < 0.20)
        return mix(vec3(0.0, 0.0, 0.15), vec3(0.0, 0.0, 1.0), t / 0.20);
    if (t < 0.40)
        return mix(vec3(0.0, 0.0, 1.0), vec3(0.0, 1.0, 1.0), (t - 0.20) / 0.20);
    if (t < 0.60)
        return mix(vec3(0.0, 1.0, 1.0), vec3(0.0, 1.0, 0.0), (t - 0.40) / 0.20);
    if (t < 0.75)
        return mix(vec3(0.0, 1.0, 0.0), vec3(1.0, 1.0, 0.0), (t - 0.60) / 0.15);
    if (t < 0.88)
        return mix(vec3(1.0, 1.0, 0.0), vec3(1.0, 0.35, 0.0), (t - 0.75) / 0.13);
    return mix(vec3(1.0, 0.35, 0.0), vec3(1.0, 1.0, 1.0), (t - 0.88) / 0.12);
}

vec3 ApplyColorGradingLinear(vec3 c)
{
    // Gains are precomputed on the CPU (FillCB), so no exp2 per pixel here.
    c *= ubo.vignetteColor.a;
    c *= vec3(ubo.tempGainR, ubo.tintGainG, ubo.tempGainB);
    c *= (1.0 + ubo.brightness);
    c = (c - 0.5) * ubo.contrast + 0.5;
    if ((ubo.flags & FLAG_VIBRANCE) != 0)
        c = ApplyVibrance(c, ubo.saturation);
    else
    {
        float l = dot(c, vec3(0.2126, 0.7152, 0.0722));
        c = mix(vec3(l), c, ubo.saturation);
    }
    if (abs(ubo.gamma - 1.0) > 1e-4)
        c = pow(max(c, vec3(0.0)), vec3(1.0 / max(ubo.gamma, 1e-4)));
    // Leave out-of-gamut negative components intact for GamutMapLinear / scRGB.
    return c;
}

vec3 DecodeToWorkLinear(vec3 c)
{
    // Used for rt1 / bloom, which are always encoded as the native container
    // format. SDR-in-HDR decoding happens only in GradeRaw().
    if ((ubo.flags & FLAG_PQ) != 0)
        return ToDisplayLinear(c);
    if ((ubo.flags & FLAG_SCRGB) != 0)
        return ToDisplayLinearSCRGB(c);
    if ((ubo.flags & FLAG_SRGB) != 0)
        return SRGBToLinear(c);
    return c;
}

vec3 ToneMapDisplayLinear(vec3 L, float knee)
{
    float peakRel = max(ubo.hdrPeakNits, ubo.hdrPaperWhite) / max(ubo.hdrPaperWhite, 1.0);
    peakRel = max(peakRel, 1.0);
    float black = clamp(ubo.hdrBlack, 0.0, 1.0);
    L = max(L - vec3(black), vec3(0.0)) / max(1.0 - black, 1e-3);
    vec3 over = max(L - vec3(knee), vec3(0.0));
    float range = max(peakRel - knee, 1e-3);
    vec3 soft = vec3(knee) + vec3(range) * (vec3(1.0) - exp(-over / range));
    return mix(L, soft, step(vec3(1e-6), over));
}

vec3 ApplyColorGrading(vec3 c)
{
    c *= ubo.vignetteColor.a;
    c.r += ubo.temperature * 0.08;
    c.b -= ubo.temperature * 0.08;
    c.g += ubo.tint * 0.08;
    c += ubo.brightness;
    c = (c - 0.5) * ubo.contrast + 0.5;
    if ((ubo.flags & FLAG_VIBRANCE) != 0)
        c = ApplyVibrance(c, ubo.saturation);
    else
    {
        float luma = dot(c, vec3(0.2126, 0.7152, 0.0722));
        c = mix(vec3(luma), c, ubo.saturation);
    }
    if (abs(ubo.gamma - 1.0) > 1e-4)
        c = pow(max(c, vec3(0.0)), vec3(1.0 / max(ubo.gamma, 1e-4)));
    return c;
}

vec3 ApplyDeband(vec2 uv, vec3 c)
{
    vec2 o = ubo.texelSize * max(ubo.debandRadius, 1.0);
    vec3 s0 = textureLod(tColor, uv + vec2(o.x, 0.0), 0.0).rgb;
    vec3 s1 = textureLod(tColor, uv - vec2(o.x, 0.0), 0.0).rgb;
    vec3 s2 = textureLod(tColor, uv + vec2(0.0, o.y), 0.0).rgb;
    vec3 s3 = textureLod(tColor, uv - vec2(0.0, o.y), 0.0).rgb;
    vec3 d3 = vec3(0.3333333);
    float w0 = dot(abs(s0 - c), d3) < ubo.debandThreshold ? 1.0 : 0.0;
    float w1 = dot(abs(s1 - c), d3) < ubo.debandThreshold ? 1.0 : 0.0;
    float w2 = dot(abs(s2 - c), d3) < ubo.debandThreshold ? 1.0 : 0.0;
    float w3 = dot(abs(s3 - c), d3) < ubo.debandThreshold ? 1.0 : 0.0;
    vec3 sum = s0 * w0 + s1 * w1 + s2 * w2 + s3 * w3;
    float wsum = w0 + w1 + w2 + w3;
    return wsum > 0.0 ? mix(c, sum / wsum, 0.5) : c;
}

vec3 ApplySharpen(vec2 uv, vec3 c)
{
    vec2 o = ubo.texelSize * max(ubo.sharpenRadius, 0.5);
    vec3 blur = (textureLod(tColor, uv + vec2(o.x, 0.0), 0.0).rgb +
                 textureLod(tColor, uv - vec2(o.x, 0.0), 0.0).rgb +
                 textureLod(tColor, uv + vec2(0.0, o.y), 0.0).rgb +
                 textureLod(tColor, uv - vec2(0.0, o.y), 0.0).rgb) * 0.25;
    return c + (c - blur) * ubo.sharpenAmount;
}

// Independent CameraFilters implementation inspired by AMD FidelityFX CAS
// (MIT); no FidelityFX source code is included.
vec3 ApplyCAS(vec2 uv, vec3 c)
{
    vec2 o = ubo.texelSize * max(ubo.sharpenRadius, 0.5);
    vec3 n = textureLod(tColor, uv + vec2(0.0, -1.0) * o, 0.0).rgb;
    vec3 s = textureLod(tColor, uv + vec2(0.0, 1.0) * o, 0.0).rgb;
    vec3 w = textureLod(tColor, uv + vec2(-1.0, 0.0) * o, 0.0).rgb;
    vec3 e = textureLod(tColor, uv + vec2(1.0, 0.0) * o, 0.0).rgb;
    vec3 avg = (n + s + w + e) * 0.25;
    vec3 mn = min(min(n, s), min(w, e));
    vec3 mx = max(max(n, s), max(w, e));
    float scale = ((ubo.flags & FLAG_SCRGB) != 0) ? max(max(max(mx.r, mx.g), mx.b), 1.0) : 1.0;
    vec3 mnN = mn / scale;
    vec3 mxN = mx / scale;
    vec3 amp = clamp(min(mnN, vec3(1.0) - mxN) / max(mxN, vec3(1e-4)), 0.0, 1.0);
    vec3 peak = -0.15 * amp + 0.42;
    vec3 outC = c + (c - avg) * peak * ubo.sharpenAmount;
    return ((ubo.flags & FLAG_HDR) != 0) ? max(outC, vec3(0.0)) : clamp(outC, 0.0, 1.0);
}

vec3 ApplyClarity(vec2 uv, vec3 c)
{
    vec2 o = ubo.texelSize * max(ubo.clarityRadius, 1.0);
    vec3 avg = (textureLod(tColor, uv + vec2(o.x, 0.0), 0.0).rgb +
                textureLod(tColor, uv - vec2(o.x, 0.0), 0.0).rgb +
                textureLod(tColor, uv + vec2(0.0, o.y), 0.0).rgb +
                textureLod(tColor, uv - vec2(0.0, o.y), 0.0).rgb) * 0.25;
    float lc = dot(c, vec3(0.2126, 0.7152, 0.0722));
    float la = dot(avg, vec3(0.2126, 0.7152, 0.0722));
    return c + (lc - la) * ubo.clarityStrength * 2.0;
}

vec3 FinishOutput(vec3 c)
{
    if ((ubo.flags & FLAG_HDR) != 0)
        c = max(c, vec3(0.0));
    else
        c = clamp(c, 0.0, 1.0);
    return c;
}

// --- Gamut mapping ---------------------------------------------------------
// BT.709/sRGB primaries -> BT.2020 primaries in linear light. Every row sums
// to 1, so neutral greys stay neutral. Prevents SDR content from looking
// oversaturated when it is re-encoded into an HDR10 (BT.2020) container.
vec3 BT709ToBT2020(vec3 c)
{
    return vec3(dot(c, vec3(0.6274, 0.3293, 0.0433)),
                dot(c, vec3(0.0691, 0.9195, 0.0114)),
                dot(c, vec3(0.0164, 0.0880, 0.8956)));
}

vec3 BT2020ToBT709(vec3 c)
{
    return vec3(dot(c, vec3(1.66051121, -0.58771059, -0.07280062)),
                dot(c, vec3(-0.12456141, 1.13296051, -0.00839911)),
                dot(c, vec3(-0.01816769, -0.10056060, 1.11872828)));
}

// Hue- and luminance-preserving out-of-gamut compression. Negative channels
// (the usual result of saturation/contrast) are pulled toward the pixel's
// luminance until they reach zero, so per-channel clipping no longer shifts the
// hue. amt = 0 leaves the colour untouched.
vec3 GamutMapLinear(vec3 c, float amt)
{
    amt = clamp(amt, 0.0, 1.0);
    if (amt <= 0.001)
        return c;
    float l = dot(c, vec3(0.2126, 0.7152, 0.0722));
    float mn = min(min(c.r, c.g), c.b);
    if (mn >= 0.0)
        return c;
    float t = clamp(l / max(l - mn, 1e-6), 0.0, 1.0);
    vec3 mapped = mix(vec3(l), c, t);
    return mix(c, mapped, amt);
}

// --- UI/HUD protection mask ------------------------------------------------
float SampleLuma(vec2 uv)
{
    return dot(textureLod(tColor, uv, 0.0).rgb, vec3(0.2126, 0.7152, 0.0722));
}

// Short high-contrast detail surrounded by a flatter ring: text, numbers and
// small icons. The outer ring rejects long edges, and the wider inner taps give
// the mask a soft feather. Returns 0..1 before the strength slider.
float HudThin(vec2 uv)
{
    if ((ubo.flags & FLAG_HUD_PROTECT) == 0)
        return 0.0;

    // Half-rate mode evaluates the same pattern on a 2x texel grid, which
    // smooths single-pixel UI noise and makes the mask behave like a half-res
    // buffer without a separate target.
    vec2 t = ubo.texelSize * (((ubo.flags & FLAG_HUD_HALF) != 0) ? 2.0 : 1.0);
    float c0 = SampleLuma(uv);
    float mn = c0;
    float mx = c0;
    float v;
    if ((ubo.flags & FLAG_HUD_HALF) != 0) {
        // Half-rate: four inner taps on the 2x grid (9 taps total, down from 13).
        v = SampleLuma(uv + vec2( 2.0,  0.0) * t); mn = min(mn, v); mx = max(mx, v);
        v = SampleLuma(uv + vec2(-2.0,  0.0) * t); mn = min(mn, v); mx = max(mx, v);
        v = SampleLuma(uv + vec2( 0.0,  2.0) * t); mn = min(mn, v); mx = max(mx, v);
        v = SampleLuma(uv + vec2( 0.0, -2.0) * t); mn = min(mn, v); mx = max(mx, v);
    } else {
        // Full-rate: inner detail along the axes at 2 px and 5 px.
        v = SampleLuma(uv + vec2( 2.0,  0.0) * t); mn = min(mn, v); mx = max(mx, v);
        v = SampleLuma(uv + vec2(-2.0,  0.0) * t); mn = min(mn, v); mx = max(mx, v);
        v = SampleLuma(uv + vec2( 0.0,  2.0) * t); mn = min(mn, v); mx = max(mx, v);
        v = SampleLuma(uv + vec2( 0.0, -2.0) * t); mn = min(mn, v); mx = max(mx, v);
        v = SampleLuma(uv + vec2( 5.0,  0.0) * t); mn = min(mn, v); mx = max(mx, v);
        v = SampleLuma(uv + vec2(-5.0,  0.0) * t); mn = min(mn, v); mx = max(mx, v);
        v = SampleLuma(uv + vec2( 0.0,  5.0) * t); mn = min(mn, v); mx = max(mx, v);
        v = SampleLuma(uv + vec2( 0.0, -5.0) * t); mn = min(mn, v); mx = max(mx, v);
    }

    // Outer ring at 12 px (axes only): flat = short glyph, high-contrast = long edge.
    float o0 = SampleLuma(uv + vec2( 12.0,  0.0) * t);
    float o1 = SampleLuma(uv + vec2(-12.0,  0.0) * t);
    float o2 = SampleLuma(uv + vec2( 0.0,  12.0) * t);
    float o3 = SampleLuma(uv + vec2( 0.0, -12.0) * t);
    float outerAvg = (o0 + o1 + o2 + o3) * 0.25;
    float outerMax = max(max(o0, o1), max(o2, o3));
    float outerMin = min(min(o0, o1), min(o2, o3));
    float outerRange = outerMax - outerMin;

    float range = mx - mn;
    // Wider smoothsteps keep partial values on the feather instead of snapping.
    return smoothstep(0.03, 0.22, abs(c0 - outerAvg)) *
           smoothstep(0.05, 0.30, range) *
           (1.0 - smoothstep(0.12, 0.45, outerRange));
}

// Soft screen-edge band (health bars, minimap, corner HUD). The ramp runs over
// the whole margin so it fades into the picture instead of ending in a line.
float HudEdgeBand(vec2 uv)
{
    if ((ubo.flags & FLAG_HUD_PROTECT) == 0 || ubo.hudMargin <= 0.001)
        return 0.0;
    vec2 e = abs(uv - vec2(0.5));
    return smoothstep(0.5 - ubo.hudMargin, 0.5, max(e.x, e.y));
}

// Text/icons only, for the colour grade and LUT: a wide edge band here would
// leave an ungraded frame, which is visible with a strong grade.
float HudGradeLevel(float thin)
{
    return clamp(thin * clamp(ubo.hudProtect, 0.0, 1.0), 0.0, 1.0);
}

// Text/icons + edge band, for sharpen, clarity, bloom, grain, vignette and DoF.
float HudSpatialLevel(float thin, vec2 uv)
{
    return clamp(max(thin, HudEdgeBand(uv)) * clamp(ubo.hudProtect, 0.0, 1.0), 0.0, 1.0);
}
