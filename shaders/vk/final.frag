#version 450
#extension GL_GOOGLE_include_directive : require
#include "cbuffer.glsl"

layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 outColor;

// Grade one raw (output-encoded) colour. The centre pixel and the DoF blur
// use the same function, so both take exactly the same colour path.
vec3 GradeRaw(vec3 rawCol, float hud)
{
    bool pq = (ubo.flags & FLAG_PQ) != 0;
    bool srgb = (ubo.flags & FLAG_SRGB) != 0;
    bool scrgb = (ubo.flags & FLAG_SCRGB) != 0;
    bool sdrInHdr = (ubo.flags & FLAG_SDR_IN_HDR) != 0;
    bool linearSpace = pq || srgb || scrgb;

    vec3 c = rawCol;
    if (sdrInHdr)
        c = BT709ToBT2020(SRGBToLinear(rawCol)); // BT.709 -> BT.2020 primaries
    else if (pq)
        c = ToDisplayLinear(rawCol);
    else if (srgb)
        c = SRGBToLinear(rawCol);
    else if (scrgb)
        c = ToDisplayLinearSCRGB(rawCol);

    // Ungraded reference for HUD/UI pixels (still in the correct primaries).
    vec3 base = c;

    if ((ubo.flags & FLAG_LGG) != 0)
        c = ApplyLGG(c);
    if ((ubo.flags & FLAG_LEVELS) != 0)
        c = ApplyLevels(c);

    c = linearSpace ? ApplyColorGradingLinear(c) : ApplyColorGrading(c);
    if (linearSpace)
        c = GamutMapLinear(c, ubo.gamutMap);
    if (ubo.toneCurve > 0.5)
        c = ApplyToneCurve(c);

    // Keep HUD/UI out of the grade (and out of the gamut compression).
    c = mix(c, base, clamp(hud, 0.0, 1.0));

    if (sdrInHdr)
        c = pq ? FromDisplayLinear(c) : FromDisplayLinearSCRGB(c);
    else if (pq)
        c = FromDisplayLinear(c);
    else if (srgb)
        c = LinearToSRGB(max(c, vec3(0.0)));
    else if (scrgb)
        c = FromDisplayLinearSCRGB(c);
    return c;
}

// Screen-space DoF: average the 24 raw taps first and run the colour pipeline
// once. Uses true golden-angle spiral and aspect-corrected circular bokeh.
vec3 ApplyDoF(vec2 uv, vec3 rawCenter, float hudGrade, float hudSpatial)
{
    float aspect = ubo.texelSize.y > 0.0 ? (ubo.texelSize.y / max(ubo.texelSize.x, 1e-6)) : 1.0;
    vec2 delta = uv - vec2(ubo.dofFocusX, ubo.dofFocusY);
    delta.x *= aspect;
    float d = length(delta);
    float f = smoothstep(ubo.dofFocusRadius, ubo.dofFocusRadius * 2.0, d) * ubo.dofStrength;
    if (f <= 0.001)
        return GradeRaw(rawCenter, hudGrade);

    vec3 acc = rawCenter;
    float r = f * ubo.dofBlurScale * 0.012;
    for (int i = 0; i < 12; ++i)
    {
        float a = float(i) * 2.39996323; // golden angle (~137.5 deg)
        float w = 1.0 + 0.5 * float(i & 1);
        vec2 off = vec2(cos(a) / aspect, sin(a)) * r * w;
        acc += textureLod(tColor, uv + off, 0.0).rgb;
        acc += textureLod(tColor, uv - off * 0.7, 0.0).rgb;
    }
    // HUD/UI stays sharp: blend back to the centre sample before grading.
    vec3 avg = mix(acc / 25.0, rawCenter, hudSpatial);
    return GradeRaw(avg, hudGrade);
}

void main()
{
    vec3 raw = textureLod(tColor, vUv, 0.0).rgb;
    float thin = HudThin(vUv);
    float hudSpatial = HudSpatialLevel(thin, vUv);
    float hudGrade = ((ubo.flags & FLAG_HUD_GRADE_EDGES) != 0) ? hudSpatial : HudGradeLevel(thin);
    if ((ubo.flags & FLAG_DEBAND) != 0)
        raw = ApplyDeband(vUv, raw);

    vec3 c = ((ubo.flags & FLAG_DOF) != 0) ? ApplyDoF(vUv, raw, hudGrade, hudSpatial)
                                          : GradeRaw(raw, hudGrade);

    if ((ubo.flags & FLAG_LUT) != 0)
    {
        vec3 beforeLut = c;
        vec3 lc = clamp(c, 0.0, 1.0);
        vec3 uvw = lc * ((ubo.lutSize - 1.0) / ubo.lutSize) + (0.5 / ubo.lutSize);
        c = texture(tLut, uvw).rgb;
        c = mix(c, beforeLut, hudGrade);
    }

    if ((ubo.flags & FLAG_VIGNETTE) != 0)
    {
        float d = distance(vUv, vec2(0.5));
        float f = smoothstep(ubo.vignetteRadius * 0.25, ubo.vignetteRadius, d) * ubo.vignetteStrength;
        f *= (1.0 - hudSpatial);
        c = mix(c, ubo.vignetteColor.rgb, clamp(f, 0.0, 1.0));
    }

    // Grain lives here now, so the composite pass does not need the expensive
    // HUD mask (it only uses the cheap edge band there).
    if ((ubo.flags & FLAG_GRAIN) != 0)
    {
        vec2 p = gl_FragCoord.xy + vec2(5.588238) * mod(ubo.frame, 64.0);
        float n = fract(52.9829189 * fract(dot(p, vec2(0.06711056, 0.00583715))));
        c += (n - 0.5) * ubo.grainAmount * (1.0 - hudSpatial);
    }

    outColor = vec4(FinishOutput(c), 1.0);
}
