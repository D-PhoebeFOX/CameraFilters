#version 450
#extension GL_GOOGLE_include_directive : require
#include "cbuffer.glsl"

layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 outColor;

vec3 ApplySharpen(vec2 uv, vec3 c)
{
    vec3 blur = vec3(0.0);
    blur += textureLod(tColor, uv + vec2( 1.0, 0.0) * ubo.texelSize * ubo.sharpenRadius, 0.0).rgb;
    blur += textureLod(tColor, uv + vec2(-1.0, 0.0) * ubo.texelSize * ubo.sharpenRadius, 0.0).rgb;
    blur += textureLod(tColor, uv + vec2( 0.0, 1.0) * ubo.texelSize * ubo.sharpenRadius, 0.0).rgb;
    blur += textureLod(tColor, uv + vec2( 0.0,-1.0) * ubo.texelSize * ubo.sharpenRadius, 0.0).rgb;
    blur *= 0.25;
    return c + (c - blur) * ubo.sharpenAmount;
}

// Grade one raw (output-encoded) colour. The centre pixel and the DoF blur
// use the same function, so both take exactly the same colour path.
vec3 GradeRaw(vec3 rawCol)
{
    bool pq = (ubo.flags & FLAG_PQ) != 0;
    bool srgb = (ubo.flags & FLAG_SRGB) != 0;
    bool scrgb = (ubo.flags & FLAG_SCRGB) != 0;
    bool linearSpace = pq || srgb || scrgb;

    vec3 c = rawCol;
    if (pq)
        c = ToDisplayLinear(rawCol);
    else if (srgb)
        c = SRGBToLinear(rawCol);
    else if (scrgb)
        c = ToDisplayLinearSCRGB(rawCol);

    if ((ubo.flags & FLAG_LGG) != 0)
        c = ApplyLGG(c);
    if ((ubo.flags & FLAG_LEVELS) != 0)
        c = ApplyLevels(c);

    c = linearSpace ? ApplyColorGradingLinear(c) : ApplyColorGrading(c);
    if (ubo.toneCurve > 0.5)
        c = ApplyToneCurve(c);

    if (pq)
        c = FromDisplayLinear(c);
    else if (srgb)
        c = LinearToSRGB(max(c, vec3(0.0)));
    else if (scrgb)
        c = FromDisplayLinearSCRGB(c);
    return c;
}

// Screen-space DoF: average the 24 raw taps first and run the colour pipeline
// once. Grading every tap separately was ~24x the ALU for the same look.
vec3 ApplyDoF(vec2 uv, vec3 rawCenter, vec3 gradedCenter)
{
    float d = distance(uv, vec2(ubo.dofFocusX, ubo.dofFocusY));
    float f = smoothstep(ubo.dofFocusRadius, ubo.dofFocusRadius * 2.0, d) * ubo.dofStrength;
    if (f <= 0.001)
        return gradedCenter;

    vec3 acc = rawCenter;
    float r = f * ubo.dofBlurScale * 0.012;
    for (int i = 0; i < 12; ++i)
    {
        float a = float(i) * 0.5235987756; // golden angle
        float w = 1.0 + 0.5 * float(i & 1);
        vec2 off = vec2(cos(a), sin(a)) * r * w;
        acc += textureLod(tColor, uv + off, 0.0).rgb;
        acc += textureLod(tColor, uv - off * 0.7, 0.0).rgb;
    }
    return GradeRaw(acc / 25.0);
}

void main()
{
    vec3 raw = textureLod(tColor, vUv, 0.0).rgb;
    if ((ubo.flags & FLAG_DEBAND) != 0)
        raw = ApplyDeband(vUv, raw);

    vec3 c = GradeRaw(raw);

    if ((ubo.flags & FLAG_CAS) == 0 && (ubo.flags & FLAG_SHARPEN) != 0)
        c = ApplySharpen(vUv, c);

    if ((ubo.flags & FLAG_DOF) != 0)
        c = ApplyDoF(vUv, raw, c);

    if ((ubo.flags & FLAG_LUT) != 0)
    {
        vec3 lc = clamp(c, 0.0, 1.0);
        vec3 uvw = lc * ((ubo.lutSize - 1.0) / ubo.lutSize) + (0.5 / ubo.lutSize);
        c = texture(tLut, uvw).rgb;
    }

    if ((ubo.flags & FLAG_VIGNETTE) != 0)
    {
        float d = distance(vUv, vec2(0.5));
        float f = smoothstep(ubo.vignetteRadius * 0.25, ubo.vignetteRadius, d) * ubo.vignetteStrength;
        c = mix(c, ubo.vignetteColor.rgb, clamp(f, 0.0, 1.0));
    }

    if ((ubo.flags & FLAG_GRAIN) != 0)
    {
        vec2 p = vUv * vec2(1920.0, 1080.0) + ubo.frame * 1.618;
        float n = fract(sin(dot(p, vec2(12.9898, 78.233))) * 43758.5453);
        c += (n - 0.5) * ubo.grainAmount;
    }

    outColor = vec4(FinishOutput(c), 1.0);
}
