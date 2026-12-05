#version 450
#extension GL_GOOGLE_include_directive : require
#include "cbuffer.glsl"

layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 outColor;

vec3 SampleBloomWorkLinear(vec2 uv)
{
    // Blend the encoded taps first and decode once: 1 PQ decode instead of 5.
    vec3 e0 = textureLod(tBloom, uv, 0.0).rgb;
    if (ubo.multiScaleBloom > 0.5)
    {
        vec2 o = ubo.texelSize * 6.0;
        vec3 ex1 = textureLod(tBloom, uv + vec2(o.x, 0.0), 0.0).rgb;
        vec3 ex2 = textureLod(tBloom, uv - vec2(o.x, 0.0), 0.0).rgb;
        vec3 ey1 = textureLod(tBloom, uv + vec2(0.0, o.y), 0.0).rgb;
        vec3 ey2 = textureLod(tBloom, uv - vec2(0.0, o.y), 0.0).rgb;
        return DecodeToWorkLinear(e0 * 0.4 + (ex1 + ex2 + ey1 + ey2) * 0.15);
    }
    return DecodeToWorkLinear(e0);
}

void main()
{
    // The final pass already produced the debug mask; only blit it through.
    if ((ubo.flags & FLAG_HUD_DEBUG) != 0)
    {
        outColor = vec4(textureLod(tColor, vUv, 0.0).rgb, 1.0);
        return;
    }

    // Single-pass path: final.frag already graded, tone mapped, encoded and
    // applied LUT/vignette/grain into rt1. This pass is only the blit into the
    // swapchain, so it must not run the composite work again.
    if ((ubo.flags & FLAG_MERGED) != 0)
    {
        outColor = vec4(textureLod(tColor, vUv, 0.0).rgb, 1.0);
        return;
    }

    bool pq = (ubo.flags & FLAG_PQ) != 0;
    bool srgb = (ubo.flags & FLAG_SRGB) != 0;
    bool scrgb = (ubo.flags & FLAG_SCRGB) != 0;

    vec3 raw = textureLod(tColor, vUv, 0.0).rgb;
    // The thin HUD mask is computed once in the final pass; this pass only needs
    // the cheap edge band, so it adds no texture taps.
    float hudSpatial = clamp(HudEdgeBand(vUv) * clamp(ubo.hudProtect, 0.0, 1.0), 0.0, 1.0);
    float hudGrade = hudSpatial;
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
            // 5-tap cross: enough for a local average at a 24 px radius and much
            // cheaper than decoding 9 PQ taps.
            float sum = dot(c, lumaW);
            sum += dot(DecodeToWorkLinear(textureLod(tColor, vUv + vec2(o.x, 0.0), 0.0).rgb), lumaW);
            sum += dot(DecodeToWorkLinear(textureLod(tColor, vUv - vec2(o.x, 0.0), 0.0).rgb), lumaW);
            sum += dot(DecodeToWorkLinear(textureLod(tColor, vUv + vec2(0.0, o.y), 0.0).rgb), lumaW);
            sum += dot(DecodeToWorkLinear(textureLod(tColor, vUv - vec2(0.0, o.y), 0.0).rgb), lumaW);
            avg = sum / 5.0;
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

        if ((ubo.flags & FLAG_RENODRT) == 0)
        {
            // Native HDR: higher paper white = brighter (203 = neutral). SDR-in-HDR
            // already maps SDR white to paper white in FromDisplayLinear.
            if ((ubo.flags & FLAG_SDR_IN_HDR) == 0)
                c *= pow(max(ubo.hdrPaperWhite, 1.0) / 203.0, 0.5);

            if ((ubo.flags & FLAG_BLOOM) != 0)
                c += SampleBloomWorkLinear(vUv) * ubo.bloomIntensity * (1.0 - hudSpatial);

            c = ToneMapDisplayLinear(c, knee);
        }
        if (((ubo.flags & FLAG_RENODRT) != 0) && ((ubo.flags & FLAG_BLOOM) != 0))
            c += SampleBloomWorkLinear(vUv) * ubo.bloomIntensity * (1.0 - hudSpatial);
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

    outColor = vec4(FinishOutput(c), 1.0);
}
