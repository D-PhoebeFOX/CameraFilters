#version 450
#extension GL_GOOGLE_include_directive : require
#include "cbuffer.glsl"

layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 outColor;

void main()
{
    const float w0 = 0.227027;
    const float w1 = 0.3162162;
    const float o1 = 1.3846154;
    const float w2 = 0.070270;
    const float o2 = 3.2307692;
    vec3 c = textureLod(tColor, vUv, 0.0).rgb * w0;
    vec2 off1 = vec2(ubo.texelSize.x * o1 * ubo.bloomRadius, 0.0);
    vec2 off2 = vec2(ubo.texelSize.x * o2 * ubo.bloomRadius, 0.0);
    c += textureLod(tColor, vUv + off1, 0.0).rgb * w1;
    c += textureLod(tColor, vUv - off1, 0.0).rgb * w1;
    c += textureLod(tColor, vUv + off2, 0.0).rgb * w2;
    c += textureLod(tColor, vUv - off2, 0.0).rgb * w2;
    outColor = vec4(c, 1.0);
}
