## CameraFilters v2.0.0

ReShade-style camera filters for OptiScaler. A **Camera Filters** tab is added to
OptiScaler's in-game menu (**Insert → PLUGINS → Camera Filters**).

2.0 is the **HDR + UI/HUD** release: unified HDR modes with AutoHDR, gamut
mapping, screen-space UI/HUD protection, rebuilt presets, a localized UI and a
large performance pass.

### Highlights

**HDR modes / AutoHDR**

- One **HDR mode** selector: **Auto / HDR10 PQ / AutoHDR / SDR** (`HdrMode`).
  Auto stays format-native (PQ on HDR10, scRGB on float, SDR on UNORM).
- **AutoHDR** (`HdrMode=2`) is an explicit local luminance-adaptive mode with a
  target key (`AutoHdrTarget`, default 0.18), highlight and pure-black guards,
  and a gain clamped to `[1.0, 1.6]` (never darkens bright HDR).
- **SDR** mode (`HdrMode=3`) re-encodes sRGB SDR into an HDR10/scRGB container.
- **Peak nits** defaults to **1000**; `0` means the display peak (the tab shows
  the resolved value) and values below 100 are clamped to 1000, so a failed
  display query can no longer collapse the tone map.
- Paper white now applies a mild exposure compensation; the Filmic curve uses a
  stable `1 - exp(-c)` shoulder.

**Gamut mapping**

- `GamutMap` (0..1) compresses out-of-gamut (negative) channels toward luminance
  after grading, preserving hue and luma.
- SDR-in-HDR converts **BT.709 → BT.2020 primaries**, so SDR no longer looks
  oversaturated in an HDR10 container.

**UI / HUD protection**

- `HudProtectEnable` / `HudProtect` / `HudMargin` / `HudGradeEdges`.
- Screen-space, temporal-free, **feathered** mask: short high-contrast glyphs and
  icons, plus an optional soft screen-edge band. A 12 px outer ring rejects long
  edges (horizon, in-world lines, long bars).
- Protected pixels skip grading, LUT, gamut compression, sharpen/CAS, clarity,
  bloom, grain, vignette, DoF and AutoHDR gain. No ghosting or flicker.
- `HudGradeEdges=1` also keeps big flat HUD panels out of the colour grade (at
  the cost of a soft ungraded frame).

**Presets / UI**

- Presets rebuilt: **Default / Cinematic / Natural / Realistic**; Default is
  exactly neutral. Applying a preset crossfades over ~220 ms.
- Every control has a localized reset button (`Reset` / `重置` / `リセット`) and
  a **?** help marker with a translated description.
- Saturation label fixed; contrast is much gentler (UI 0..2 → shader
  0.90..1.10); saturation, HDR black and LGG gamma are eased.
- CAS / sharpen range is now **0–5**.

**Performance**

- HUD mask computed once per frame in the grading pass (13 taps instead of 42);
  the composite uses only the cheap edge band.
- DoF 24 → 12 taps, deband 8 → 4, HDR local/AutoHDR 9 → 5, bloom 5 PQ decodes
  → 1, gamma `pow` skipped at gamma = 1.
- In-game (Neverness To Everness, D3D12 HDR10) the title screen is back to
  ~181 FPS from ~177–179 (pre-HUD baseline ~182).

### Verification

- **19/19 offline tests pass** (`tools\run_tests.bat`).
- Neverness To Everness: `HdrMode=2` and `HdrMode=3` both reach
  `D3D12 filter stable after 300 frames`, no device removal.
- Wuthering Waves: AutoHDR + XeFG stable.
- Arknights Endfield: plugin loads and the Camera Filters tab is registered.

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

The zip also contains `CameraFilters.example.ini`, the READMEs, `docs/`, and the
third-party license texts.

### Language / CJK font

Open **Other → Language** and pick **Auto**, **English**, **中文** or **日本語**.
If OptiScaler has no CJK font yet, press **Configure CJK Font in OptiScaler.ini**;
the plugin writes `[Menu] UseHQFont=true` and a `TTFFontPath` to a system font,
then restart. Until then the tab falls back to English.

### Known limitations

- Local analysis only; no histogram/global scene analysis.
- No HDR10+ / dynamic metadata.
- UI/HUD exclusion is a screen-space heuristic; OptiScaler's plugin API does not
  expose a HUD-less buffer or UI mask, so true per-pixel exclusion is not
  possible yet. Large flat HUD panels are covered by the edge band (spatial
  effects) only.
- SDR mode assumes sRGB-encoded SDR content; it cannot detect that automatically.

### Credits

- **TheAutomatic / OpenRR-ASI** — CJK font workflow and the v1.1.3
  review/hardening PR #1.
- **ReShade / crosire** — effect ordering, `.cube` LUT, preset UX.
- **OptiScaler** — host + MIT plugin SDK header.
- **AMD FidelityFX CAS**, **Krzysztof Narkowicz** (ACES fit), Dear ImGui,
  MinHook, DirectX-Headers, Vulkan-Headers.

See `CREDITS.md` and `THIRD_PARTY_NOTICES.md`.

### SHA-256

```
CameraFilters.asi               5C99403587A054E689A12BB4606F798B5DCE6484C804159BE481424ED3DEAEAB
CameraFilters-v2.0.0-win64.zip  97C2C24C35CAFE8D81CA6404B254FB24ADB64AE29774C922A6992B80DBDFE65C
```

See `README.md` for build, tests and troubleshooting, and `docs/AUTOHDR.md` for
the HDR modes, AutoHDR algorithm, gamut mapping and HUD mask details.
