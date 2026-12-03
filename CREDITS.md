# Credits and design references

CameraFilters is MIT-licensed (see `LICENSE`). This page records the projects
and people whose **ideas, APIs or techniques** shaped it. Unless a component is
listed in `THIRD_PARTY_NOTICES.md`, no source code was copied; the techniques
were reimplemented independently.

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

TheAutomatic also contributed the **v1.1.3 review/hardening PR (#1)** to
CameraFilters: Vulkan fence/UBO ring synchronization, D3D12/D3D11 resource
lifetimes and resize safety, loader-lock-safe hooks, HDR/bloom/sharpen/grain/DoF
shader fixes, `.cube` DOMAIN_MIN/MAX, C-locale settings and the CJK font
sentinel out-of-bounds fix.

## Host and plugin API

**OptiScaler — OptiScaler contributors**
<https://github.com/optiscaler/OptiScaler>

- Host application, plugin loader, in-game menu and `OptiPluginApi` v3.
- `include/optiscaler_plugin.h` is vendored from the OptiScaler Plugin SDK. The
  header carries its own `SPDX-License-Identifier: MIT` and MIT copyright, so it
  is compatible with this project's MIT license even though the OptiScaler
  application itself is GPL-3.0.

## Rendering and effects

**ReShade — crosire and contributors**
<https://github.com/crosire/reshade> (BSD-3-Clause)

- The "ReShade-style" effect order (HDR/output → color → sharpen → clarity/
  deband → bloom/DoF → vignette/grain → LUT), the `.cube` 3D LUT format and the
  preset UX are modeled on ReShade's conventions.

**AMD FidelityFX CAS**
<https://github.com/GPUOpen-Effects/FidelityFX-CAS> (MIT)

- Inspiration for contrast-adaptive sharpening. CameraFilters uses a compact
  5-tap cross implementation, not the FidelityFX shader.

**Krzysztof Narkowicz — ACES filmic tone curve fit**
<https://knarkowicz.wordpress.com/2016/01/06/aces-filmic-tone-mapping-curve/>

- The `(2.51, 0.03, 2.43, 0.59, 0.14)` ACES approximation used by the tone-curve
  option.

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
