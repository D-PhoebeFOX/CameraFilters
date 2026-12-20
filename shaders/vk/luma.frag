#version 450
#extension GL_GOOGLE_include_directive : require
#include "cbuffer.glsl"

layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 outColor;

// 64x64 GPU luminance reduction (see kPsLuma in shaders_hlsl.cpp). Replaces
// the full-frame histogram readback: the host copies only a 64x64 R32F image.
void main()
{
    vec2 srcSize = vec2(1.0 / max(ubo.texelSize.x, 1e-9), 1.0 / max(ubo.texelSize.y, 1e-9));
    vec2 pix = floor(gl_FragCoord.xy);
    vec2 sp = min(srcSize - vec2(1.0), floor(pix * srcSize / 64.0));
    vec2 suv = (sp + 0.5) * ubo.texelSize;
    vec3 c = textureLod(tColor, suv, 0.0).rgb;
    vec3 lin;
    if ((ubo.flags & FLAG_PQ) != 0)
        lin = PQToLinear(max(c, vec3(0.0))) * (10000.0 / max(ubo.hdrPaperWhite, 1.0));
    else if ((ubo.flags & FLAG_SCRGB) != 0)
        lin = max(c, vec3(0.0)) * (80.0 / max(ubo.hdrPaperWhite, 1.0));
    else if ((ubo.flags & FLAG_SRGB) != 0)
        lin = SRGBToLinear(c);
    else
        lin = max(c, vec3(0.0));
    float l = max(dot(lin, vec3(0.2126, 0.7152, 0.0722)), 0.0);
    outColor = vec4(l, 0.0, 0.0, 1.0);
}
