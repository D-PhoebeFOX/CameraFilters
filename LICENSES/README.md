# Third-party license texts

Original CameraFilters material is now covered by MITNC-1.1 where applicable; see [`../LICENSE`](../LICENSE).

## Bundled / vendored components

| Component | Path in repo | License | Text |
| --- | --- | --- | --- |
| Dear ImGui | `3rdparty/imgui` | MIT | [`MIT-ImGui.txt`](MIT-ImGui.txt) |
| MinHook | `3rdparty/minhook` | BSD-2-Clause | [`BSD-2-Clause-MinHook.txt`](BSD-2-Clause-MinHook.txt), [`MinHook-AUTHORS.txt`](MinHook-AUTHORS.txt) |
| Microsoft DirectX-Headers | `3rdparty/directx` | MIT | [`MIT-DirectX-Headers.txt`](MIT-DirectX-Headers.txt) |
| Khronos Vulkan-Headers | `3rdparty/vulkan`, `3rdparty/vk_video` | Apache-2.0 OR MIT | [`Apache-2.0.txt`](Apache-2.0.txt), [`MIT-Vulkan-Headers.txt`](MIT-Vulkan-Headers.txt), [`Vulkan-Headers-NOTICE.md`](Vulkan-Headers-NOTICE.md) |
| OptiScaler Plugin SDK header | `include/optiscaler_plugin.h` | MIT | [`MIT-OptiScaler-Plugin-SDK.txt`](MIT-OptiScaler-Plugin-SDK.txt) |
| RenoDX (normalised Hermite rolloff) | `src/shaders_hlsl.cpp`, `shaders/vk/cbuffer.glsl` | MIT | [`MIT-RenoDX.txt`](MIT-RenoDX.txt) |

The vendored folders also contain their own `LICENSE` / `LICENSE.txt` copies
where the upstream project uses that layout.

## Design references only — no source code included

| Project | License | What was borrowed |
| --- | --- | --- |
| [OpenRR-ASI](https://github.com/TheAutomatic/OpenRR-ASI) | PolyForm Noncommercial 1.0.0 | The `OptiScaler.ini [Menu] UseHQFont / TTFFontPath` CJK font workflow (approach only) |
| [ReShade](https://github.com/crosire/reshade) | BSD-3-Clause | Effect ordering, `.cube` LUT convention, preset UX |
| [AMD FidelityFX CAS](https://github.com/GPUOpen-Effects/FidelityFX-CAS) | MIT | Contrast-adaptive sharpening concept; the shader here is a simplified independent 5-tap cross |
| [RenoDX](https://github.com/clshortfuse/renodx) | MIT | RenoDRT Hermite rolloff (adapted in the shaders) plus DICE/Frostbite/film-grain/tetrahedral-LUT/grading technique references |
| [RenoFX](https://github.com/clshortfuse/renofx) | MIT | SDR-to-HDR paper-white/peak/boost and swap-chain workflow concepts; original CameraFilters implementation |
| Krzysztof Narkowicz (ACES fit) | — | The ACES filmic tone-curve constants |

No OpenRR-ASI, ReShade, or FidelityFX source code is present in this repository
or in the released ASI. Their licenses therefore do not apply to CameraFilters;
the entries above are acknowledgements of the ideas.

## Contributions

Portions contributed by **TheAutomatic** via PR #1 (v1.1.3) and the v3.0.0
upstream commit `9ede8d0` (PR #2) are included under the original MIT license
(`MIT-CameraFilters-legacy.txt`), with copyright remaining with the contributor. See
[`../CONTRIBUTORS.md`](../CONTRIBUTORS.md).

## Build-time tools

`glslang` is used only to compile the Vulkan GLSL at build time. It is not
distributed in the repository or the ASI.
