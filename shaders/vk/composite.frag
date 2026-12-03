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
    float thin = HudThin(vUv);
    float hudSpatial = HudSpatialLevel(thin, vUv);
    float hudGrade = ((ubo.flags & FLAG_HUD_GRADE_EDGES) != 0) ? hudSpatial : HudGradeLevel(thin);
    vec3 sharpened = raw;
    if ((ubo.flags & FLAG_CAS) != 0)
        sharpened = ApplyCAS(vUv, sharpened);
    else if ((ubo.flags & FLAG_SHARPEN) != 0)
        sharpened = ApplySharpen(vUv, sharpened);
    if ((ubo.flags & FLAG_CLARITY) != 0)
        sharpened = ApplyClarity(vUv, sharpened);
    // Keep HUD/UI crisp: no sharpening halos on text, icons or the edge band.
    raw = mix(raw, sharpened, 1.0 - hudSpatial);

    vec3 c = DecodeToWorkLinear(raw);

    if (pq || scrgb)
    {
        float peakRel = max(ubo.hdrPeakNits, ubo.hdrPaperWhite) / max(ubo.hdrPaperWhite, 1.0);
        float knee = peakRel * 0.85;
        bool autoHdr = (ubo.flags & FLAG_AUTOHDR) != 0;
        float avg = 0.0;
        if (autoHdr || ubo.hdrLocal > 0.001)
        {
            // Wider 9-tap local average for AutoHDR; Local tone map keeps its radius.
            float radius = autoHdr ? max(ubo.hdrLocalRadius, 24.0) : ubo.hdrLocalRadius;
            vec2 o = ubo.texelSize * max(radius, 1.0);
            const vec3 lumaW = vec3(0.2126, 0.7152, 0.0722);
            float sum = dot(c, lumaW);
            sum += dot(DecodeToWorkLinear(textureLod(tColor, vUv + vec2(o.x, 0.0), 0.0).rgb), lumaW);
            sum += dot(DecodeToWorkLinear(textureLod(tColor, vUv - vec2(o.x, 0.0), 0.0).rgb), lumaW);
            sum += dot(DecodeToWorkLinear(textureLod(tColor, vUv + vec2(0.0, o.y), 0.0).rgb), lumaW);
            sum += dot(DecodeToWorkLinear(textureLod(tColor, vUv - vec2(0.0, o.y), 0.0).rgb), lumaW);
            sum += dot(DecodeToWorkLinear(textureLod(tColor, vUv + vec2(o.x, o.y), 0.0).rgb), lumaW);
            sum += dot(DecodeToWorkLinear(textureLod(tColor, vUv + vec2(o.x, -o.y), 0.0).rgb), lumaW);
            sum += dot(DecodeToWorkLinear(textureLod(tColor, vUv + vec2(-o.x, o.y), 0.0).rgb), lumaW);
            sum += dot(DecodeToWorkLinear(textureLod(tColor, vUv + vec2(-o.x, -o.y), 0.0).rgb), lumaW);
            avg = sum / 9.0;
        }

        if (autoHdr)
        {
            float strength = clamp(ubo.autoHdrStrength, 0.0, 1.0);
            float target = clamp(ubo.autoHdrTarget, 0.10, 0.30);
            // Lift dark/mid content toward the paper-white-relative target.
            // Never darken already-bright HDR: gain is clamped to >= 1.
            float gain = clamp(target / max(avg, 1e-4), 1.0, 1.6);
            float luma = dot(c, vec3(0.2126, 0.7152, 0.0722));
            float highlightGuard = 1.0 - smoothstep(0.6, 1.2, luma) * 0.5;
            float blackGuard = smoothstep(0.0, 0.01, avg);
            gain = 1.0 + (gain - 1.0) * highlightGuard * blackGuard;
            c *= mix(1.0, gain, strength * (1.0 - hudGrade));
            // Slightly earlier shoulder so the added brightness stays in range.
            knee = mix(knee, peakRel * 0.75, strength * 0.25);
        }

        if (ubo.hdrLocal > 0.001)
            knee = mix(peakRel * 0.85, peakRel * 0.55, clamp(avg / max(peakRel, 1e-3), 0.0, 1.0) * ubo.hdrLocal);

        // Paper white is a reference; add a mild exposure compensation so the
        // control is visible on neutral content (203 nits = neutral).
        c *= pow(203.0 / max(ubo.hdrPaperWhite, 1.0), 0.5);

        if ((ubo.flags & FLAG_BLOOM) != 0)
            c += SampleBloomWorkLinear(vUv) * ubo.bloomIntensity * (1.0 - hudSpatial);

        c = ToneMapDisplayLinear(c, knee);
        c = pq ? FromDisplayLinear(c) : FromDisplayLinearSCRGB(c);
    }
    else if (srgb)
    {
        if ((ubo.flags & FLAG_BLOOM) != 0)
            c += SampleBloomWorkLinear(vUv) * ubo.bloomIntensity * (1.0 - hudSpatial);
        c = LinearToSRGB(max(c, vec3(0.0)));
    }
    else if ((ubo.flags & FLAG_BLOOM) != 0)
    {
        c += SampleBloomWorkLinear(vUv) * ubo.bloomIntensity * (1.0 - hudSpatial);
    }

    if ((ubo.flags & FLAG_GRAIN) != 0)
    {
        vec2 p = gl_FragCoord.xy + vec2(5.588238) * mod(ubo.frame, 64.0);
        float n = fract(52.9829189 * fract(dot(p, vec2(0.06711056, 0.00583715))));
        c += (n - 0.5) * ubo.grainAmount * (1.0 - hudSpatial);
    }

    outColor = vec4(FinishOutput(c), 1.0);
}
