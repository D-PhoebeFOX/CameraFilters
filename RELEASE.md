# Release checklist

Publishing CameraFilters to GitHub. The repository is source-only; the compiled ASI
is attached to the GitHub release (or published as a `dist/` artifact).

## 1. Version

Edit `src/version.h`:

```cpp
#define CFX_VERSION "4.1.2"
#define CFX_VERSION_TAG "v4.1.2"
```

Update `CHANGELOG.md` with the new section.

## 2. Build

```bat
build_mingw.bat
```

or MSVC:

```bat
build_msvc.bat
```

Output: `CameraFilters.asi`.

Both backend build scripts regenerate `src/shaders_dxbc.h` from the current HLSL
before compiling the ASI.

## 3. Test

Run the offline tests from `README.md` (Offline tests) and confirm every one prints
`RESULT: PASS`, especially:

- `test_d3d12_pixels gray`
- `test_d3d12_pixels bloom`
- `test_d3d12_pixels hdr`
- `test_d3d12_pixels hdr-exp`
- `test_d3d12_pixels advanced`
- `test_opti_host`, `test_dup_host`, `test_d3d12_host`

## 4. Package the release

Create `dist/` and put these files in it:

```
CameraFilters.asi
CameraFilters.example.ini
README.md
README.zh-CN.md
CREDITS.md
CONTRIBUTORS.md
LICENSE
THIRD_PARTY_NOTICES.md
LICENSES/
docs/ARCHITECTURE.md
docs/PERFORMANCE.md
```

Then optionally self-sign `dist\CameraFilters.asi` before zipping (ephemeral certificate, no trust-store changes):

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File tools\sign_pe.ps1 -Path dist
```

Then zip it as `CameraFilters-v4.1.2-win64.zip` (the `dist/` folder is git-ignored).

Also create a source zip for the release page if desired (exclude `build_tmp/`,
`3rdparty/downloads/`, logs and binaries).

## 5. SHA-256

```powershell
Get-FileHash dist\CameraFilters.asi -Algorithm SHA256
Get-FileHash CameraFilters-v4.1.2-win64.zip -Algorithm SHA256
```

Put the hashes in the release notes.

## 6. GitHub

1. Create the repository and push the source (the ASI is ignored by `.gitignore`).
2. Create a tag: `git tag v4.0.0 && git push origin v4.0.0`.
3. Draft a release for the tag:
    - Title: `CameraFilters v4.0.0`
   - Body: copy the matching `CHANGELOG.md` section + install steps + SHA-256.
   - Attach `CameraFilters-v2.2.1-win64.zip`.
4. Suggested repository description:
   `ReShade-style camera filters for OptiScaler 鈥?color, CAS, deband, bloom, DoF, LUT and HDR10 tone mapping.`
5. Suggested topics: `optiscaler`, `reshade`, `hdr`, `camera-filters`, `d3d11`,
   `d3d12`, `vulkan`, `modding`.

## 7. Sanity checks before publishing

- Fresh clone builds with `build_mingw.bat`.
- `CameraFilters.ini` is not committed.
- `3rdparty/downloads/` is not committed.
- No game-specific paths or user names in the source.
- `README.md` states the OptiScaler version requirement and the HDR/RenoDX
  limitation.
