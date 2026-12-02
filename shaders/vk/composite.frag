#version 450
#extension GL_GOOGLE_include_directive : require
#include "cbuffer.glsl"

layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 outColor;

vec3 SampleBloomWorkLinear(vec2 uv)
{
    vec3 c0 = DecodeToWorkLinear(textureLod(tBloom, uv, 0.0).rgb);
    if (ubo.multiScaleBloom > 0.5)
    {
        vec2 o = ubo.texelSize * 6.0;
        vec3 cx1 = DecodeToWorkLinear(textureLod(tBloom, uv + vec2(o.x, 0.0), 0.0).rgb);
        vec3 cx2 = DecodeToWorkLinear(textureLod(tBloom, uv - vec2(o.x, 0.0), 0.0).rgb);
        vec3 cy1 = DecodeToWorkLinear(textureLod(tBloom, uv + vec2(0.0, o.y), 0.0).rgb);
        vec3 cy2 = DecodeToWorkLinear(textureLod(tBloom, uv - vec2(0.0, o.y), 0.0).rgb);
        return c0 * 0.4 + (cx1 + cx2 + cy1 + cy2) * 0.15;
    }
    return c0;
}

void main()
{
    bool pq = (ubo.flags & FLAG_PQ) != 0;
    bool srgb = (ubo.flags & FLAG_SRGB) != 0;
    bool scrgb = (ubo.flags & FLAG_SCRGB) != 0;

    vec3 raw = textureLod(tColor, vUv, 0.0).rgb;
    if ((ubo.flags & FLAG_CAS) != 0)
        raw = ApplyCAS(vUv, raw);
    else if ((ubo.flags & FLAG_SHARPEN) != 0)
        raw = ApplySharpen(vUv, raw);
    if ((ubo.flags & FLAG_CLARITY) != 0)
        raw = ApplyClarity(vUv, raw);

    vec3 c = DecodeToWorkLinear(raw);

    if (pq || scrgb)
    {
        float peakRel = max(ubo.hdrPeakNits, ubo.hdrPaperWhite) / max(ubo.hdrPaperWhite, 1.0);
        float knee = peakRel * 0.85;
        if (ubo.hdrLocal > 0.001)
        {
            vec2 o = ubo.texelSize * max(ubo.hdrLocalRadius, 1.0);
            float l0 = dot(DecodeToWorkLinear(textureLod(tColor, vUv + vec2(o.x, 0.0), 0.0).rgb),
                           vec3(0.2126, 0.7152, 0.0722));
            float l1 = dot(DecodeToWorkLinear(textureLod(tColor, vUv - vec2(o.x, 0.0), 0.0).rgb),
                           vec3(0.2126, 0.7152, 0.0722));
            float l2 = dot(DecodeToWorkLinear(textureLod(tColor, vUv + vec2(0.0, o.y), 0.0).rgb),
                           vec3(0.2126, 0.7152, 0.0722));
            float l3 = dot(DecodeToWorkLinear(textureLod(tColor, vUv - vec2(0.0, o.y), 0.0).rgb),
                           vec3(0.2126, 0.7152, 0.0722));
            float avg = (l0 + l1 + l2 + l3) * 0.25;
            knee = mix(peakRel * 0.85, peakRel * 0.55, clamp(avg / max(peakRel, 1e-3), 0.0, 1.0) * ubo.hdrLocal);
        }

        if ((ubo.flags & FLAG_BLOOM) != 0)
            c += SampleBloomWorkLinear(vUv) * ubo.bloomIntensity;

        c = ToneMapDisplayLinear(c, knee);
        c = pq ? FromDisplayLinear(c) : FromDisplayLinearSCRGB(c);
    }
    else if (srgb)
    {
        if ((ubo.flags & FLAG_BLOOM) != 0)
            c += SampleBloomWorkLinear(vUv) * ubo.bloomIntensity;
        c = LinearToSRGB(max(c, vec3(0.0)));
    }
    else if ((ubo.flags & FLAG_BLOOM) != 0)
    {
        c += SampleBloomWorkLinear(vUv) * ubo.bloomIntensity;
    }

    if ((ubo.flags & FLAG_GRAIN) != 0)
    {
        vec2 p = gl_FragCoord.xy + vec2(5.588238) * mod(ubo.frame, 64.0);
        float n = fract(52.9829189 * fract(dot(p, vec2(0.06711056, 0.00583715))));
        c += (n - 0.5) * ubo.grainAmount;
    }

    outColor = vec4(FinishOutput(c), 1.0);
}
