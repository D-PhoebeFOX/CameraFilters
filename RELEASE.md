# Release checklist / 发布检查清单

## Scope

`CameraFilters-core-only` from GitHub Actions is a development artifact. A full Game HDR release also needs the game database, shared runtime, game modules, configuration catalog, guides and licenses. Keep previously published ZIPs immutable. Fix packaging in a new version.

## Source and build

1. Review upstream revisions, changes to bundled code and license notices. Check the rights to redistribute each new asset. Preserve prior MIT and third-party notices. Include the complete current LICENSE and LICENSES/MITNC-1.1-legacy.txt. Keep both SPDX identifiers intact and display the required credit in distribution materials.
2. Align both macros in `src/version.h` with the changelog, both READMEs and release notes. Run `python tools/check_release.py` (Python 3.10+).
3. From a clean checkout on Windows x64 run `build_mingw.bat` or `build_msvc.bat` from the x64 developer prompt. Run `tools/run_tests.bat` with MinGW-w64. Require exit 0, a nonempty test suite and zero failures. Review CI logs for skipped tests.
4. For a self-signed build run the command below once **before** grading. It creates a temporary signing key. Do not distribute private keys, install a trust root or describe this as a trusted publisher signature.

~~~powershell
powershell -NoProfile -File tools/sign_pe.ps1 -Path CameraFilters.asi
Get-AuthenticodeSignature -LiteralPath CameraFilters.asi
~~~

## Full native bundle

The maintainer pipeline requires a prepared workspace. A fresh clone alone lacks compiled upstream modules and the WARP fixtures. See `tools/reno_headless83.py`, `tools/reno_fuse86.py` and `tools/reno_release50.py` for the pinned inputs and paths. Validate provenance before running third-party builds.

1. Confirm the catalog in `tools/native50.ini`, production runtime, test runtime and module hashes. Review changes to executable names and controls. Exclude failed modules. Do not ship activation flags.
2. Run `python tools/reno_grade47.py build_tmp/dx76` on the exact ASI to ship. Regrade after any binary change.
3. Run `python tools/reno_release50.py`. Inspect the fresh `build_tmp/v50/route.json` and `controls.json`. Require registration, exclusive routing, readback and clean exit for every module. The WARP harness uses a test runtime. It cannot certify real games or display output.
4. Run `python tools/check_release.py dist/CameraFilters-vX.Y.Z-win64.zip` with the actual version. Verify the extracted ASI matches the signed input. Check clean install, upgrade, disable and uninstall in a separate test directory. Document which game/API/GPU combinations were actually tested and which remain unknown.

## GitHub

Create a draft on the reviewed commit. Upload the full ZIP with its SHA-256 in the notes. Check the uploaded asset digest, target commit, links and known limitations before publishing. Verify the resulting tag and download. Publishing or editing a public release can trigger the RedOtter notification workflow.
