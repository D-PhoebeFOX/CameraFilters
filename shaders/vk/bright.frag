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
    // rt1 is already graded (and output-encoded by the final pass). Decode it
    // to paper-white linear, threshold, and re-encode. Grading it a second time
    // here used to double-apply exposure/saturation to the bloom source.
    vec3 c = textureLod(tColor, vUv, 0.0).rgb;
    if (pq)
        c = ToDisplayLinear(c);
    else if (srgb)
        c = SRGBToLinear(c);
    else if (scrgb)
        c = ToDisplayLinearSCRGB(c);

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
