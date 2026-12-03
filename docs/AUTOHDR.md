# AutoHDR (first local version)

AutoHDR is an **optional** HDR10/scRGB enhancement. It is **off by default** and
does not change the existing HDR behavior until enabled.

## What it does

- Decodes the HDR10 (PQ) or scRGB frame to paper-white-relative linear.
- Estimates a local scene luminance from a 4-tap cross with a **minimum radius
  of 24 px**.
- Targets a 0.18 paper-white-relative key:
  - dark/mid content gets a gain up to **1.6×**;
  - already-bright HDR is never darkened (gain is clamped to `>= 1`);
  - the user strength blends the gain from 1.0 to the computed value.
- Moves the tone-map shoulder slightly earlier so the added brightness stays in
  range.
- Re-encodes PQ / scRGB as usual.

## Settings

```ini
[CameraFilters]
AutoHdr=0          ; 0 = off, 1 = on
AutoHdrStrength=0.5
```

Only active on HDR10 (PQ) / scRGB swap chains. SDR swap chains ignore the flag.

## UI

`Insert → PLUGINS → Camera Filters → HDR (PQ) → AutoHDR (HDR10/scRGB)`.

The standalone F12 menu exposes the same controls.

## First-version limitations

- No histogram or global scene analysis; the estimate is local (4 taps).
- No SDR-to-HDR inverse tone mapping.
- No gamut mapping, dynamic metadata, or HDR10+.
- No UI/HUD separation; the whole final frame is analyzed.
- It can lift local shadows and reduce contrast in very dark scenes; keep the
  strength moderate (0.3–0.6) for normal play.

## Verification

- `pixels_autohdr`: 100-nit HDR input stays at the same PQ value (gain 1.0).
- `pixels_autohdr-dark`: 20-nit HDR input is lifted to ~0.38 PQ (expected
  ~0.380) at strength 0.5.
- In-game: Neverness To Everness and Wuthering Waves (XeFG) both reach
  `D3D12 filter stable after 300 frames` with AutoHDR on, no device removal.

## Later 2.0 direction

A full AutoHDR mode can add a low-resolution luminance histogram, automatic
exposure, SDR→HDR inverse tone mapping, gamut mapping, UI/HUD exclusion and
per-game HDR profiles.
