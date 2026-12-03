## CameraFilters v2.0.1

Performance update for **CameraFilters 2.0** (HDR modes + AutoHDR, gamut mapping,
UI/HUD protection, rebuilt presets, localized UI). See the
[v2.0.0 release](https://github.com/D-PhoebeFOX/CameraFilters/releases/tag/v2.0.0)
for the full feature list.

### What changed

**Grade + tone map are merged into one full-resolution pass** on D3D11 and D3D12:

- Before: `final` (decode → grade → encode → `rt1`) then `composite` (read `rt1`
  → sharpen/clarity → decode → tone map → encode → back buffer).
- Now: one `final` pass does decode → sharpen/CAS/clarity → DoF/grade → gamut →
  **tone map → display encode** → vignette/grain → `rt1`; the renderer then does
  a cheap `rt1 → back buffer` copy (D3D11 writes the back buffer directly).

The merged path is used when **bloom, LUT, AutoHDR and HDR local tone mapping are
off**; those still use the two-pass path (they need the graded half-res source or
graded analysis). **Vulkan keeps the two-pass path** for now.

DoF, deband, sharpen/CAS, clarity, vignette, grain and HUD protection all stay in
the merged pass.

### Measured

Neverness To Everness (D3D12 / HDR10 PQ), title screen, `Saturation=1.1`,
`Contrast=1.3`, `SharpenAmount=0.2`, HUD protection on:

| Build | FPS |
| --- | --- |
| Two-pass, similar look | ~175 |
| **Merged single-pass (this release)** | **188.0** |

The log prints the active path once, e.g. `D3D12 path: single-pass (merged)` or
`two-pass`.

### Verification

- **19/19 offline tests pass** (`tools\run_tests.bat`); most pixel tests now
  exercise the merged path, while `pixels_bloom` and `pixels_autohdr*` cover the
  two-pass fallback.
- GitHub Actions: `main` and `v2.0.1` builds are green.
- Neverness To Everness: `D3D12 filter stable after 300 frames`, no device
  removal.

### Install

1. OptiScaler **v0.9.5+** or a nightly built after **2026-11-03**.
2. Copy `CameraFilters.asi` to `<game>\OptiScaler\plugins\`.
3. In `OptiScaler.ini`:
   ```ini
   [Plugins]
   LoadAsiPlugins=true
   ```
4. Remove any old `CameraFilters.asi` from the game root.
5. Press **Insert → PLUGINS → Camera Filters**.

### Known limitations

- The merged path is D3D11/D3D12 only; Vulkan stays two-pass.
- Bloom, LUT, AutoHDR and HDR local tone keep the two-pass pipeline.
- UI/HUD exclusion is a screen-space heuristic (OptiScaler's plugin API does not
  expose a HUD-less buffer or UI mask).
- SDR mode assumes sRGB-encoded SDR content.

### SHA-256

```
CameraFilters.asi               D8C4A50D07E495295D7C84BDA00AA3EF8EBEAF38A8D8E95E98E5F1289AD97BC6
CameraFilters-v2.0.1-win64.zip  B63425FCE5450420B5B5DBF6131CF57C807CE134FEE739D5153727FB68634FC8
```

See `README.md`, `docs/AUTOHDR.md` and `docs/PERFORMANCE.md` for details.
