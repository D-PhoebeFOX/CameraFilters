# HDR modes and AutoHDR (local build)

This branch adds a single **HDR mode** selector at the top of the HDR section.
It is **local/unpublished**; the released v1.1.3 does not contain it.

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
- 9-tap local average (center + 8 neighbours) with a minimum radius of **24 px**.
- Target a paper-white-relative key, default **0.18** (`AutoHdrTarget=0.10..0.30`).
- Gain is clamped to `[1.0, 1.6]`:
  - dark/mid content is lifted;
  - already-bright HDR is never darkened.
- Highlight guard: lift falls off by up to 50% between 0.6 and 1.2 luma.
- Black guard: an all-black local patch stays black.
- Strength blends the gain from 1.0 to the computed value.
- The tone-map shoulder moves slightly earlier at higher strength.

## SDR mode

`HdrMode=3` is for **SDR content presented in an HDR10/scRGB container**:

- Decode the frame as sRGB, not PQ/scRGB.
- Grade in linear.
- Re-encode to the container's PQ/scRGB.

For a native HDR game this will look wrong; use Auto / HDR10 PQ / AutoHDR instead.
On a real UNORM SDR swap chain, SDR mode is the normal native SDR path.

## Settings

```ini
[CameraFilters]
HdrMode=0
AutoHdrStrength=0.5
AutoHdrTarget=0.18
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
- **16/16 offline tests pass**.
- `pixels_hdr-paper`: paper white 400 -> ~0.4744 PQ.
- `pixels_filmic`: stable filmic grey ~70.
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
  content (203 nits = neutral).

## Known limitations / next steps

- Local 9-tap analysis, not a histogram or global scene analysis.
- No automatic choice of AutoHDR (Auto stays format-native).
- No gamut mapping, HDR10+ / dynamic metadata, or UI/HUD separation.
- SDR mode assumes sRGB-encoded SDR content; it cannot detect it automatically.
- 2.0 direction: low-res luminance histogram, auto exposure, SDR→HDR inverse
  tone mapping, gamut mapping, UI exclusion and per-game HDR profiles.
