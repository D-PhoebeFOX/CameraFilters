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
    vec3 c = textureLod(tColor, vUv, 0.0).rgb;
    if (pq)
        c = ApplyColorGradingLinear(ToDisplayLinear(c));
    else if (srgb)
        c = ApplyColorGradingLinear(SRGBToLinear(c));
    else if (scrgb)
        c = ApplyColorGradingLinear(ToDisplayLinearSCRGB(c));
    else
        c = ApplyColorGrading(c);

    float luma = dot(c, vec3(0.2126, 0.7152, 0.0722));
    float w = clamp((luma - ubo.bloomThreshold) / max(ubo.bloomThreshold, 1e-4), 0.0, 1.0);
    c *= w;
    if (pq)
        c = FromDisplayLinear(c);
    else if (srgb)
        c = LinearToSRGB(max(c, vec3(0.0)));
    else if (scrgb)
        c = FromDisplayLinearSCRGB(c);
    outColor = vec4(FinishOutput(c), 1.0);
}
