# Third-party notices

CameraFilters itself is **MIT-licensed**; see [`LICENSE`](LICENSE).
Full third-party license texts are in [`LICENSES/`](LICENSES/README.md).

## Bundled / vendored components

| Component | Path | License | Full text |
| --- | --- | --- | --- |
| Dear ImGui | `3rdparty/imgui` | MIT | `LICENSES/MIT-ImGui.txt` |
| MinHook | `3rdparty/minhook` | BSD-2-Clause | `LICENSES/BSD-2-Clause-MinHook.txt`, `LICENSES/MinHook-AUTHORS.txt` |
| Microsoft DirectX-Headers | `3rdparty/directx` | MIT | `LICENSES/MIT-DirectX-Headers.txt` |
| Khronos Vulkan-Headers | `3rdparty/vulkan`, `3rdparty/vk_video` | Apache-2.0 OR MIT | `LICENSES/Apache-2.0.txt`, `LICENSES/MIT-Vulkan-Headers.txt`, `LICENSES/Vulkan-Headers-NOTICE.md` |
| OptiScaler Plugin SDK header | `include/optiscaler_plugin.h` | MIT | `LICENSES/MIT-OptiScaler-Plugin-SDK.txt` |
| RenoDX (RenoDRT Hermite rolloff) | `src/shaders_hlsl.cpp`, `shaders/vk/cbuffer.glsl` | MIT | `LICENSES/MIT-RenoDX.txt` |
| RenoFX HDR Toolkit (SDR-to-HDR concept reference) | `src/shaders_hlsl.cpp`, `shaders/vk/final.frag` | MIT | `LICENSES/MIT-RenoFX.txt` |

The vendored folders also contain their upstream `LICENSE` / `LICENSE.txt`
copies.

## License scope (what is and is not included)

- **CameraFilters original code**: MIT (`LICENSE`).
- **OptiScaler**: the application is GPL-3.0, but **no GPL code is included**.
  Only the separately MIT-licensed Plugin SDK header is vendored, with its
  `SPDX-License-Identifier: MIT` and copyright notice retained.
- **OpenRR-ASI** (PolyForm Noncommercial 1.0.0): **no code is included**. The
  `OptiScaler.ini [Menu] UseHQFont / TTFFontPath` CJK font workflow was used as a
  design reference; `src/opti_menu.cpp` and `src/menu.cpp` are independent
  implementations written for CameraFilters.
- **ReShade** (BSD-3-Clause): **no code is included**. Effect ordering, the
  `.cube` LUT convention and preset UX are design references; `src/lut.cpp` and
  the shaders are CameraFilters implementations.
- **AMD FidelityFX CAS** (MIT): **no FidelityFX code is included**. The CAS
  shader is an independent, simplified 5-tap cross implementation; the project is
  credited for the concept only.
- **Krzysztof Narkowicz**: the ACES filmic tone-curve fit constants are
  attributed in `src/shaders_hlsl.cpp` and `shaders/vk/cbuffer.glsl`.
- **RenoDX** (MIT, Copyright (c) 2025 Carlos Lopez Jr.): the normalised
  Hermite-spline rolloff used by the optional RenoDRT curve is adapted from
  RenoDX's `src/shaders/tonemap/hermite_spline.hlsl`. DICE, Frostbite, film-grain,
  tetrahedral LUT and grading ideas are independent CameraFilters implementations
  based on the same public techniques. Full text: `LICENSES/MIT-RenoDX.txt`.
- **RenoFX HDR Toolkit** (MIT, Copyright (c) 2026 Carlos Lopez): the SDR-to-HDR
  paper-white / peak / HDR-boost model and swap-chain colour-space workflow are
  inspired by RenoFX. The CameraFilters implementation is original; no RenoFX
  source files were copied. Full text: `LICENSES/MIT-RenoFX.txt`.
- **TheAutomatic / PR #1 and v3.0.0 commit `9ede8d0` (PR #2)**: directly
  contributed code is included under the project's MIT license (inbound
  contribution); copyright remains with the contributor. See `CONTRIBUTORS.md`.
- **glslang**: build-time SPIR-V compiler only; it is not distributed in the
  repository or in the ASI.

## Design references (no code bundled)

| Project | License | What was borrowed |
| --- | --- | --- |
| [OpenRR-ASI](https://github.com/TheAutomatic/OpenRR-ASI) | PolyForm Noncommercial 1.0.0 | OptiScaler.ini `UseHQFont` / `TTFFontPath` CJK workflow (approach only) |
| [ReShade](https://github.com/crosire/reshade) | BSD-3-Clause | Effect ordering, `.cube` LUT convention, preset UX |
| [AMD FidelityFX CAS](https://github.com/GPUOpen-Effects/FidelityFX-CAS) | MIT | Contrast-adaptive sharpening concept |
| [RenoDX](https://github.com/clshortfuse/renodx) | MIT | RenoDRT Hermite rolloff (adapted), DICE/Frostbite/film-grain/tetrahedral-LUT/grading technique references |
| [RenoFX](https://github.com/clshortfuse/renofx) | MIT | SDR-to-HDR HDR-boost / paper-white / peak concept reference (original implementation) |
| Krzysztof Narkowicz (ACES fit) | — | ACES filmic tone-curve constants |

See `CREDITS.md` for the full acknowledgements.
