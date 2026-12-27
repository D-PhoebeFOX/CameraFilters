# Credits and design references

Eligible original work in this revision uses the [CameraFilters Attribution and NonCommercial License 1.0](LICENSE). Commercial use requires separate prior written permission. Anthropic and its affiliates receive no rights when they meet the incorporated Excluded Party criteria. Previous [MIT](LICENSES/MIT-CameraFilters-legacy.txt) and [MITNC-1.1](LICENSES/MITNC-1.1-legacy.txt) grants and third-party licenses remain unchanged.

 This page records the projects
and people whose **ideas, APIs or techniques** shaped it. Unless a component is
listed in `THIRD_PARTY_NOTICES.md`, no source code was copied; the techniques
were reimplemented independently.

## v5.0.0 Game HDR

- **RenoDX** — <https://github.com/clshortfuse/renodx>, MIT, Copyright (c) 2025
  Carlos Lopez Jr. and the RenoDX game-adapter maintainers. The Game HDR profile
  packages (`profiles/Profiles/*`), their settings schemas, shader hash
  inventory, resource upgrade rules and the converted replacement shaders under
  `shaders/game_hdr/converted/` and `shaders/game_hdr/renodx_compat.hlsl` are
  derived from RenoDX game adapters at commit
  `bfdb52d3c75a943690ab8eb9e6716bc2ed509492`. Adapter authors are recorded in
  each profile (`upstream.authors`). See `THIRD_PARTY/RenoDX/ATTRIBUTION.md` and
  `THIRD_PARTY/RenoDX/PORTED_GAMES.md`.
- **The Automatic** — the v3.1.2 review and PR #1 that shaped CameraFilters'
  HDR/colour-space handling, descriptor lifetimes and depth safety; the HDR work
  modes and native-HDR protection in 5.0.0 build directly on that foundation.
  Thank you again for the careful review.
- **Codex (OpenAI)** — the static review and v5.0.0 Game HDR roadmap that
  specified the profile package model, DX12 shader replacement/resource upgrade
  runtime, RenoDX Importer, UI/diagnostics and performance-sharing requirements.
  The GPU frame-time impact of Game HDR is still unmeasured in-game.

## Multilingual UI

**OpenRR-ASI — TheAutomatic**
<https://github.com/TheAutomatic/OpenRR-ASI>

The Chinese/Japanese font workflow is adapted from OpenRR-ASI's "zero-hook CJK
font" approach:

- read `OptiScaler.ini` `[Menu] UseHQFont` / `TTFFontPath`;
- when CJK is selected and no font is configured, offer a one-click button that
  writes a system CJK font path;
- ask for a restart, and fall back to English until the new font is loaded;
- keep a small guard that restores the path if OptiScaler rewrites it to `auto`.

OpenRR-ASI is distributed under the **PolyForm Noncommercial License 1.0.0**.
Only the approach and the OptiScaler.ini key names were reused; no OpenRR-ASI
source code is included in CameraFilters. Thank you to TheAutomatic for
documenting the host limitation and the workaround so clearly.

TheAutomatic also authored the **v3.1.2 branch review** that shaped 4.0.0:
depth-state and descriptor lifetimes, the colour-space restoration model, the
two-pass effect ownership, auto-exposure input/output separation, unit/clamp
mismatches and the low-cost performance list. Every item is tracked in
`docs/REVIEW_RESPONSE_4.0.0.md`. Thank you for another unusually careful review.

TheAutomatic's 3.1.2 review also shaped the 4.0.x correctness and depth-safety
work that 4.1.0 builds on; credit for that review stays here with the project.

## v4.1.0 performance review

The 4.1.0 performance work (GPU 64x64 luminance reduction, asynchronous readback
audit, on-demand bloom and pipeline scope split, time-based exposure, shader
variants, baked static-grade LUT, GPU millisecond budget and the performance
monitor panel) is based on a static performance and architecture review by
**Codex (OpenAI)**. The GPU frame-time figures remain estimates until measured
in-game with the new monitor.

TheAutomatic also contributed the **v1.1.3 review/hardening PR (#1)** to
CameraFilters: Vulkan fence/UBO ring synchronization, D3D12/D3D11 resource
lifetimes and resize safety, loader-lock-safe hooks, HDR/bloom/sharpen/grain/DoF
shader fixes, `.cube` DOMAIN_MIN/MAX, C-locale settings and the CJK font
sentinel out-of-bounds fix.

## Independent code review

**Matheus Ferreira de Souza ([@MatheusFerreiraS](https://github.com/MatheusFerreiraS))**

The v3.0.0 stability work is based on his full independent review of v2.2.1
([issue #1](https://github.com/TheAutomatic/CameraFilters/issues/1)): ImGui
thread safety, Vulkan orientation/queue/semaphore handling, D3D12 swap-chain and
descriptor lifetimes, unload/hook races, HDR gamut/LUT/color-space correctness,
LUT allocation limits, build/CI hygiene, and the long list of smaller findings.
His severity triage and concrete reproductions made every fix verifiable.
Thank you!

Several of the v3.0.0 fixes were first drafted in
[TheAutomatic/CameraFilters PR #2](https://github.com/TheAutomatic/CameraFilters/pull/2),
upstream commit [`9ede8d0`](https://github.com/TheAutomatic/CameraFilters/commit/9ede8d089221dc5ce1f753fbcb48a6dc307e6c53)
(MIT), and were merged/extended here. Thank you, **TheAutomatic**.

## Host and plugin API

**OptiScaler — OptiScaler contributors**
<https://github.com/optiscaler/OptiScaler>

- Host application, plugin loader, in-game menu and `OptiPluginApi` v3.
- `include/optiscaler_plugin.h` is vendored from the OptiScaler Plugin SDK. The
  header carries its own `SPDX-License-Identifier: MIT` and MIT copyright. The OptiScaler
  application itself is GPL-3.0.

## Rendering and effects

**ReShade — crosire and contributors**
<https://github.com/crosire/reshade> (BSD-3-Clause)

The optional native backend bundles a modified ReShade runtime (Patrick Mours and contributors, BSD-3-Clause, 4a50d1eddace85734871d91792ff214f13f66c01) and RenoDX modules (Carlos Lopez Jr. and contributors, MIT, b3ed369424f77005afe8e43825506f4f8ace7cf9). See CameraFilters/Native82/licenses/.

**AMD FidelityFX CAS**
<https://github.com/GPUOpen-Effects/FidelityFX-CAS> (MIT)

- Inspiration for contrast-adaptive sharpening. CameraFilters uses a compact
  5-tap cross implementation, not the FidelityFX shader.

**Krzysztof Narkowicz — ACES filmic tone curve fit**
<https://knarkowicz.wordpress.com/2016/01/06/aces-filmic-tone-mapping-curve/>

- The `(2.51, 0.03, 2.43, 0.59, 0.14)` ACES approximation used by the tone-curve
  option.

**RenoDX — RenoDRT Hermite rolloff and HDR tooling ideas**
<https://github.com/clshortfuse/renodx> (MIT, Copyright (c) 2025 Carlos Lopez Jr.)

- The normalised Hermite-spline rolloff used by the optional RenoDRT tone curve
  is adapted from RenoDX's `src/shaders/tonemap/hermite_spline.hlsl`.
- DICE / Frostbite curve selection, density-weighted film grain, tetrahedral LUT
  interpolation and the highlight/shadow grading controls are independent
  implementations based on the same public techniques.
- Full license text: `LICENSES/MIT-RenoDX.txt`.

**RenoFX HDR Toolkit — SDR-to-HDR concepts**
<https://github.com/clshortfuse/renofx> (MIT, Copyright (c) 2026 Carlos Lopez)

- Inspired the paper-white / peak / HDR-boost model used when CameraFilters
  upgrades an SDR game to HDR10 PQ, and the "always present through the current
  swap chain" colour-space workflow.
- The CameraFilters implementation is original; no RenoFX shader source was
  copied. Its MIT notice is included at `LICENSES/MIT-RenoFX.txt`.

**Erik Reinhard et al. — Reinhard tone mapping**

- The `c / (1 + c)` Reinhard curve.

**SMPTE ST 2084 (PQ)**

- The HDR10 transfer function used to decode/encode PQ swap chains.

**Golden-angle spiral sampling**

- The DoF kernel uses the common golden-angle spiral (12 pairs of taps) for a
  stable, low-banding blur without a depth buffer.

## Libraries

| Project | License | Use |
| --- | --- | --- |
| [Dear ImGui](https://github.com/ocornut/imgui) | MIT | Standalone F12 overlay |
| [MinHook](https://github.com/TsudaKageyu/minhook) | BSD-2-Clause | Inline hooks |
| [DirectX-Headers](https://github.com/microsoft/DirectX-Headers) | MIT | D3D12 headers |
| [Vulkan-Headers](https://github.com/KhronosGroup/Vulkan-Headers) | Apache-2.0 | Vulkan headers |
| [glslang](https://github.com/KhronosGroup/glslang) | Apache-2.0 / BSD | Build-time SPIR-V compiler (not shipped) |

See `THIRD_PARTY_NOTICES.md` for the bundled components and their full license
names.
