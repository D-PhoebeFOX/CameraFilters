# HDR modes, AutoHDR and UI/HUD protection (v2.0.0)

CameraFilters 2.0 adds a single **HDR mode** selector at the top of the HDR
section, plus gamut mapping and screen-space UI/HUD protection.

## Modes

| Mode | INI | What it does |
| --- | --- | --- |
| **Auto (recommended)** | `HdrMode=0` | Format-native: HDR10 PQ on PQ, scRGB on float, SDR on UNORM |
| **HDR10 PQ** | `HdrMode=1` | Native HDR pipeline; PQ on HDR10, scRGB on float; SDR fallback on UNORM |
| **AutoHDR** | `HdrMode=2` | Native HDR + local luminance-adaptive expansion |
| **SDR** | `HdrMode=3` | Treat the frame as sRGB SDR; on HDR10/scRGB re-encode into the HDR container |

`Auto` never enables AutoHDR by itself. AutoHDR is an explicit creative mode.

The legacy `AutoHdr=1` key is still read as `HdrMode=2`; the new key wins when
present.

## AutoHDR first-version algorithm

- Decode the source to paper-white-relative linear.
- 5-tap cross local average (center + 4 neighbours); `HdrLocalRadius` controls
  its radius (1–16 px).
- Target a paper-white-relative key, default **0.18** (`AutoHdrTarget=0.10..0.30`).
- Gain is clamped to `[1.0, 1.6]`:
  - dark/mid content is lifted;
  - already-bright HDR is never darkened.
- Highlight guard: lift falls off by up to 50% between 0.6 and 1.2 luma.
- Black guard: an all-black local patch stays black.
- Strength blends the gain from 1.0 to the computed value.
- The tone-map shoulder moves slightly earlier at higher strength.
- D3D11/D3D12 fuse this estimate into the final pass for grading, sharpen,
  LUT and DoF combinations; the estimate uses the original source luminance,
  which is the domain AutoHDR targets. Bloom, `HdrLocal` and a non-zero black
  point still use the two-pass path because they need the graded intermediate.
  Vulkan retains the two-pass implementation.
- When AutoHDR is the only mask consumer (no grade, sharpen, clarity, bloom,
  DoF, grain, vignette or LUT), `FLAG_HUD_EDGE_ONLY` skips the text taps and
  keeps only the cheap screen-edge band.

## Backend output constraints

DXGI backends (D3D11/D3D12) can switch active swap chains to HDR10 PQ. Vulkan
cannot change a created swap chain's color space in place, so `HdrMode=1/2`
only emits PQ when the Vulkan swap chain was created with an HDR10 color space.
On an SDR Vulkan swap chain the UI reports that HDR output is unavailable and
the renderer keeps SDR.

## SDR mode

`HdrMode=3` is for **SDR content presented in an HDR10/scRGB container**:

- Decode the frame as sRGB, not PQ/scRGB.
- Convert **BT.709 -> BT.2020 primaries** (this is what stops SDR from looking
  oversaturated; a pure BT.709 red becomes PQ ~(0.532, 0.327, 0.220) instead of
  the old per-channel (0.581, 0, 0)).
- Grade in linear.
- Re-encode to the container's PQ/scRGB.

For a native HDR game this will look wrong; use Auto / HDR10 PQ / AutoHDR instead.
On a real UNORM SDR swap chain, SDR mode is the normal native SDR path.

## Peak nits

`HdrPeakNits` defaults to **1000**. `0` means the display peak
(`IDXGIOutput6::MaxLuminance`, fallback 1000); the tab shows the resolved value
("Auto: 418 nits"). The CB builder clamps any resolved peak below 100 to 1000, so
a failed display query can no longer make the tone map collapse to
peak = paper white (which looked like "0 nits").

## Gamut mapping

`GamutMap` (0..1, default 1) runs after grading in linear space:

- Negative channels (the usual result of saturation/contrast) are pulled toward
  the pixel's luminance until they reach zero. This preserves hue and luma where
  per-channel clipping used to shift the colour.
- It is a no-op for in-gamut colours, so neutral content is unchanged.
- SDR-in-HDR additionally does the BT.709 -> BT.2020 primary conversion above.

## UI / HUD protection

The plugin only sees the final swap-chain image (UI already composited), and
OptiScaler's plugin API does not expose a HUD-less buffer. `HudProtectEnable`
therefore builds a **screen-space, temporal-free** mask with two cues:

1. **Short high-contrast detail surrounded by a flatter ring** — text, numbers,
   small icons. The outer ring rejects long edges (horizon, in-world lines,
   long HUD bars), which the edge band handles instead.
2. **Soft screen-edge band** (`HudMargin`, default **0.05**) — health bars,
   minimap, corner HUD. The band is applied only to the **spatial** effects
   (sharpen/CAS, clarity, bloom, grain, vignette, DoF), because applying it to
   the colour grade would leave an ungraded frame around the picture. The colour
   grade and LUT skip **detected text/icons** only. Set `HudGradeEdges=1` if you
   want the edge band to skip the grade too (protects big flat HUD panels, but a
   soft ungraded frame can appear).

Both the thin mask and the edge band are **feathered**: the mask fades over
roughly 4–6 px around a glyph instead of cutting at its edge, and the band ramps
over its whole margin, so protected and graded pixels blend instead of showing a
hard seam.

For performance the thin mask is computed **once per frame in the grading/final
pass** (9 taps at the default half-rate, 13 at full rate). The two-pass
composite only uses the cheap edge band, and grain was moved into the grading
pass, so HUD protection costs roughly one mask per frame instead of two. In the
merged single-pass path sharpen/clarity use the same full text mask as the
grade.

Protected pixels skip grading, gamut compression, LUT, sharpen/CAS, clarity,
bloom, grain, vignette and DoF (and AutoHDR gain). Because there is no temporal
accumulation, the mask cannot ghost; if a bright scene detail loses the grade,
lower `HudProtect`.

This is deliberately conservative: a false positive only makes a small scene
area skip the grade, while a false negative looks like the old behaviour. Large
flat HUD panels are only covered by the edge band (spatial effects), not by the
thin-detail detector. True per-pixel HUD exclusion needs the engine's HUD-less
colour or a UI mask, which the current OptiScaler API does not provide.

## Settings

```ini
[CameraFilters]
HdrMode=0
HdrPeakNits=1000
AutoHdrStrength=0.5
AutoHdrTarget=0.18
GamutMap=1
HudProtectEnable=1
HudProtect=0.85
HudMargin=0.05
HudGradeEdges=0
```

## UI

`Insert → PLUGINS → Camera Filters → HDR (PQ) → HDR mode`.

The standalone F12 menu has the same combo.

## Verification

- `pixels_hdr`: Auto mode, 100-nit PQ input stays at 0.5092.
- `pixels_hdr-mode1`: forced HDR10 PQ stays at 0.5092.
- `pixels_hdr-sdr`: sRGB SDR in an HDR10 container -> ~0.4307 PQ.
- `pixels_autohdr`: 100-nit input stays at 0.5092 (gain 1).
- `pixels_autohdr-dark`: 20-nit input -> ~0.380 PQ at strength 0.5.
- `pixels_hdr-paper`: paper white 400 -> ~0.5425 PQ (higher paper white is
  brighter).
- `pixels_filmic`: stable filmic grey ~70.
- `pixels_hud`: a thin red line stays (255,0,0) while the background is graded
  to (128,128,128) — the mask protects the line only.
- `pixels_gamut`: BT.709 red in SDR-in-HDR -> PQ (0.532, 0.327, 0.220).
- **18/18 offline tests pass**.
- Neverness To Everness: `HdrMode=2` and `HdrMode=3` both reach
  `D3D12 filter stable after 300 frames`, no device removal.
- Wuthering Waves: AutoHDR + XeFG stable.

## Related UI / parameter polish

- Every adjustable tab control has an **R** reset button and a **?** help marker
  with a translated tooltip.
- Saturation label fixed (was "Amount").
- Contrast, HDR black and LGG gamma are mapped more gently in the CB builder.
- Filmic uses a stable `1 - exp(-c)` shoulder.
- CAS strength is slightly higher.
- Paper white applies a mild exposure compensation so it is visible on neutral
  content; **higher paper white is brighter** (203 nits = neutral). SDR-in-HDR
  maps SDR white directly to paper white instead.

## Known limitations / next steps

- Local 9-tap analysis, not a histogram or global scene analysis.
- No automatic choice of AutoHDR (Auto stays format-native).
- No HDR10+ / dynamic metadata.
- UI/HUD exclusion is screen-space and heuristic; true exclusion needs a
  HUD-less buffer or UI mask, which the OptiScaler plugin API does not expose.
- SDR mode assumes sRGB-encoded SDR content; it cannot detect it automatically.
- 2.0 direction: low-res luminance histogram, auto exposure, SDR→HDR inverse
  tone mapping, per-game HDR profiles, and (if OptiScaler exposes it) a real
  HUD-less/UI-mask source.
