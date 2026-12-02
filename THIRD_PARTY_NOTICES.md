# Third-party notices

CameraFilters bundles or links the following third-party components. Their
licenses apply to those parts; see the upstream projects for the full texts.

| Component | Version / path | License |
| --- | --- | --- |
| Dear ImGui | `3rdparty/imgui` | MIT |
| MinHook | `3rdparty/minhook` | BSD 2-Clause |
| DirectX-Headers | `3rdparty/directx` | MIT |
| Vulkan-Headers | `3rdparty/vulkan` | Apache-2.0 |
| OptiScaler Plugin SDK header | `include/optiscaler_plugin.h` | MIT (SPDX header) |

- Dear ImGui: https://github.com/ocornut/imgui
- MinHook: https://github.com/TsudaKageyu/minhook
- DirectX-Headers: https://github.com/microsoft/DirectX-Headers
- Vulkan-Headers: https://github.com/KhronosGroup/Vulkan-Headers
- OptiScaler: https://github.com/optiscaler/OptiScaler

## Design references (no code bundled)

The following projects inspired ideas or workflows but are **not** included in
this repository or in the released ASI:

| Project | License | What was borrowed |
| --- | --- | --- |
| [OpenRR-ASI](https://github.com/TheAutomatic/OpenRR-ASI) | PolyForm Noncommercial 1.0.0 | The OptiScaler.ini `UseHQFont` / `TTFFontPath` CJK font workflow (approach only) |
| [ReShade](https://github.com/crosire/reshade) | BSD-3-Clause | Effect ordering, `.cube` LUT convention, preset UX |
| [AMD FidelityFX CAS](https://github.com/GPUOpen-Effects/FidelityFX-CAS) | MIT | Contrast-adaptive sharpening concept |
| Krzysztof Narkowicz (ACES fit) | — | The ACES filmic tone-curve constants |

See `CREDITS.md` for the full acknowledgements.

The plugin's own code is MIT; see `LICENSE`.
