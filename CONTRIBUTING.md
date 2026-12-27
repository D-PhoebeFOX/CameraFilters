# Contributing

Thanks for taking a look at CameraFilters.

## Building

- MinGW-w64: `build_mingw.bat` (verified with w64devkit / GCC 16).
- MSVC: run `build_msvc.bat` from an x64 Native Tools prompt.
- CMake: `cmake -B build && cmake --build build --config Release`.

## Tests

The offline tests do not need a game or OptiScaler. See the **Offline tests**
section of `README.md`. Please run at least:

- `test_opti_host` (tab registration + draw)
- `test_dup_host` (duplicate copy stays inert)
- `test_d3d12_host` (WARP device + swap chain + Present)
- `test_d3d12_pixels gray / bloom / hdr / hdr-exp / advanced`

All must print `RESULT: PASS`.

## Pull requests

- Keep changes focused; one feature/fix per PR.
- Match the existing style (C++17, no exceptions in render paths, no blocking calls
  under the loader lock).
- Do not add per-game assumptions to the generic renderer. HDR remastering that
  needs the game's internal tonemapper belongs in a separate per-game module.
- Mention the GPU/driver and the game used for testing in the PR description.

## Reports and contributions

Use the [game report form](https://github.com/D-PhoebeFOX/CameraFilters/issues/new/choose) for rendering problems and [private reporting](SECURITY.md) for vulnerabilities. Review [diagnostic privacy](PRIVACY.md) before sharing files.

Read the [contribution terms](CONTRIBUTORS.md) and [license](LICENSE) before submitting. Identify upstream revisions, authors and licenses for imported material. Share only content you have permission to redistribute. Exclude game binaries, private logs, account information and signing keys.

Run `python tools/check_release.py` with Python 3.10+ and report any untested configurations. Synthetic rendering and game-level verification should be identified separately.
