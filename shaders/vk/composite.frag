#version 450
#extension GL_GOOGLE_include_directive : require
#include "cbuffer.glsl"

layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 outColor;

void main()
{
    bool pq = (ubo.flags & FLAG_PQ) != 0;
    bool srgb = (ubo.flags & FLAG_SRGB) != 0;
    bool scrgb = (ubo.flags & FLAG_SCRGB) != 0;

    vec3 raw = textureLod(tColor, vUv, 0.0).rgb;
    if ((ubo.flags & FLAG_CAS) != 0)
        raw = ApplyCAS(vUv, raw);
    if ((ubo.flags & FLAG_CLARITY) != 0)
        raw = ApplyClarity(vUv, raw);

    vec3 c = raw;
    if (pq)
        c = ToDisplayLinear(raw);
    else if (srgb)
        c = SRGBToLinear(raw);
    else if (scrgb)
        c = ToDisplayLinearSCRGB(raw);

    if (pq || scrgb)
    {
        float peakRel = max(max(ubo.hdrPeakNits, ubo.hdrPaperWhite), ubo.hdrPaperWhite) / max(ubo.hdrPaperWhite, 1.0);
        float knee = peakRel * 0.85;
        if (pq && ubo.hdrLocal > 0.001)
        {
            vec2 o = ubo.texelSize * max(ubo.hdrLocalRadius, 1.0);
            float l0 = dot(ToDisplayLinear(textureLod(tColor, vUv + vec2(o.x, 0.0), 0.0).rgb),
                           vec3(0.2126, 0.7152, 0.0722));
            float l1 = dot(ToDisplayLinear(textureLod(tColor, vUv - vec2(o.x, 0.0), 0.0).rgb),
                           vec3(0.2126, 0.7152, 0.0722));
            float l2 = dot(ToDisplayLinear(textureLod(tColor, vUv + vec2(0.0, o.y), 0.0).rgb),
                           vec3(0.2126, 0.7152, 0.0722));
            float l3 = dot(ToDisplayLinear(textureLod(tColor, vUv - vec2(0.0, o.y), 0.0).rgb),
                           vec3(0.2126, 0.7152, 0.0722));
            float avg = (l0 + l1 + l2 + l3) * 0.25;
            knee = mix(peakRel * 0.85, peakRel * 0.55, clamp(avg / max(peakRel, 1e-3), 0.0, 1.0) * ubo.hdrLocal);
        }

        if ((ubo.flags & FLAG_BLOOM) != 0)
        {
            vec3 b;
            if (ubo.multiScaleBloom > 0.5)
            {
                vec2 o = ubo.texelSize * 6.0;
                b = ToDisplayLinear(textureLod(tBloom, vUv, 0.0).rgb) * 0.5 +
                    ToDisplayLinear(textureLod(tBloom, vUv + vec2(o.x, 0.0), 0.0).rgb) * 0.25 +
                    ToDisplayLinear(textureLod(tBloom, vUv - vec2(o.x, 0.0), 0.0).rgb) * 0.25;
            }
            else
            {
                b = ToDisplayLinear(textureLod(tBloom, vUv, 0.0).rgb);
            }
            c += b * ubo.bloomIntensity;
        }

        c = ToneMapDisplayLinear(c, knee);
        c = pq ? FromDisplayLinear(c) : FromDisplayLinearSCRGB(c);
    }
    else if (srgb)
    {
        if ((ubo.flags & FLAG_BLOOM) != 0)
            c += SRGBToLinear(textureLod(tBloom, vUv, 0.0).rgb) * ubo.bloomIntensity;
        c = LinearToSRGB(max(c, vec3(0.0)));
    }
    else if ((ubo.flags & FLAG_BLOOM) != 0)
    {
        vec3 b = textureLod(tBloom, vUv, 0.0).rgb;
        c += b * ubo.bloomIntensity;
    }

    outColor = vec4(FinishOutput(c), 1.0);
}
