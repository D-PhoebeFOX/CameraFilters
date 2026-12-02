#version 450
#extension GL_GOOGLE_include_directive : require
#include "cbuffer.glsl"

layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 outColor;

void main()
{
    const float weights[5] = float[5](0.227027, 0.1945946, 0.1216216, 0.054054, 0.016216);
    vec3 c = textureLod(tColor, vUv, 0.0).rgb * weights[0];
    for (int i = 1; i < 5; ++i)
    {
        vec2 off = vec2(ubo.texelSize.x * float(i) * ubo.bloomRadius, 0.0);
        c += textureLod(tColor, vUv + off, 0.0).rgb * weights[i];
        c += textureLod(tColor, vUv - off, 0.0).rgb * weights[i];
    }
    outColor = vec4(c, 1.0);
}
