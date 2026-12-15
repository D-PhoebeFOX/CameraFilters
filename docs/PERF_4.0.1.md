# 4.0.1 performance investigation

## Report

Several games lost about 20 fps after updating from 3.1.2 to 4.0.0.

## Cause

4.0.0 implemented the review's RenoDRT finding ("full hue correction must not be
skipped") as:

```hlsl
const bool chromaActive = dechroma > 0.001f ||
                          abs(saturation - 1.0f) > 0.001f ||
                          hueCorrection > 0.001f;
```

Defaults: `ToneCurve=8` (RenoDRT), `RenoDrtHueCorrection=1.0`, `RenoDrtScaling=0`.
So the chroma block ran for every pixel by default and performed:

1. `RenoDrtOkLabFromBT709(output)` ? 3 cube roots (`pow`),
2. `RenoDrtOkLabFromBT709(c)` for the source,
3. `RenoDrtBT709FromOkLab(lab)` ? 3 more cubes,
4. or ICtCp variants with PQ encodes/decodes when `RenoDrtHueMethod=1`.

That is roughly nine `pow` plus three matrix transforms per pixel on top of the
tone map, which matches a multi-millisecond full-screen cost at 1440p/4K.

## Why skipping it on the default path is exact

`RenoDrtFull` has two tone-map paths:

- `scaling > 0.5`: per-channel curve (`toneMap(c.r), toneMap(c.g), toneMap(c.b)`),
  which can shift hue, so hue correction is meaningful.
- default (`scaling <= 0.5`): luminance-preserving scaling, `output = c * k`
  with `k > 0` constant for the pixel.

OkLab is built from `lms' = cbrt(M1 * rgb)` and a linear matrix M2. Scaling RGB
by `k` multiplies `lms'` by `cbrt(k)`, and therefore multiplies `L`, `a`, `b`
all by `cbrt(k)`. The source and output chroma vectors are parallel:

`lab.yz(output) = cbrt(k) * lab.yz(source)`

Hue correction computes `pre = |lab.yz|`, `lerp(lab.yz, src.yz, h)` (still
parallel, same direction), then rescales to `pre`. The result is `lab.yz`
unchanged for every `h`. The only remaining chroma controls are dechroma and
saturation, which are unchanged by the fix.

So `hueActive = hueCorrection > 0.001 && scaling > 0.5`. Default settings now
skip the chroma block entirely (same zero-cost fast path as 3.1.2), while
per-channel RenoDRT ("Daniele" style) still performs the correction.

## Second fast path: HUD mask

`HudThin` samples a 5-point inner cross and a 4-point outer ring (9 taps with the
default half-rate grid) to detect text. Its result contains
`smoothstep(0.05, 0.30, innerRange)`, which is exactly 0 for
`innerRange <= 0.05`. The outer ring samples are now behind that early return;
smooth scene pixels (most of a frame) cost 5 taps instead of 9, with identical
output.

## Regression guards

`tools/test_cinematic.cpp`:

- `reno-hue-default-inactive`, `reno-hue-perchannel-active`,
  `reno-hue-zero-inactive`, `reno-default-no-chroma-work`
- `shader-hue-gated-by-scaling` (checks the shipped HLSL source)
- `shader-hud-early-out-before-ring`
- existing `pixels_reno-*`, `pixels_autohdr*`, `pixels_hud*` still pass.

## Remaining perf notes for future work

- `ToneCurve=8` RenoDRT itself still runs per pixel by default; a cheaper
  approximation or a precomputed 1D LUT is the next large win, but it changes
  the default look and was left out of this hotfix.
- The merged AutoHDR path decodes 5 wide taps per pixel. Moving the AutoHDR gain
  to the smoothed global exposure value would remove 4 decodes per pixel; it
  changes AutoHDR response and needs new reference values first.
- Optional features (bloom, cinematic glow, depth DoF, LUT) are already gated
  and off by default.
