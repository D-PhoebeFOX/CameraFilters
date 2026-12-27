"""Build the RenoDX Unreal Engine (UE Extended) SM6 LUT-builder rules for Silver Palace.

Usage:
    python tools/build_ue_extended.py <RenoDX checkout> <dxc.exe>

Requires the pinned RenoDX commit. Compiles the LUT builder PS/CS HLSL from
src/games/unrealengine/lutbuilders/sm6 with the default UE Extended settings
baked into ShaderInjectData, writes .cso files under
profiles/Profiles/silverpalace/shaders/, and updates profile.json with shader
rules + UE Extended resource upgrade rules.
"""
from __future__ import annotations

import json
import re
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
OUT = ROOT / "profiles" / "Profiles" / "silverpalace"
PINNED = "bfdb52d3c75a943690ab8eb9e6716bc2ed509492"

# Defaults from src/games/unrealengine/addon.cpp (shader_injection settings)
INJECT = [
    3.0,    # tone_map_type (ToneMapType 1 * 3)
    1000.0, # tone_map_peak_nits
    203.0,  # tone_map_game_nits
    203.0,  # tone_map_ui_nits
    1.0,    # tone_map_gamma_correction (2.2)
    0.0,    # tone_map_hue_processor
    1.0,    # color_grade_strength (100 * 0.01)
    1.0,    # color_grade_exposure
    1.0,    # color_grade_highlights (50 * 0.02)
    1.0,    # color_grade_shadows
    1.0,    # color_grade_contrast
    1.0,    # color_grade_saturation
    1.0,    # color_grade_highlight_saturation
    0.0,    # color_grade_blowout (0 * 0.01)
    0.0,    # color_grade_flare (0 * 0.02)
    65.0,   # reno_drt_white_clip
    0.0,    # color_grade_color_space
    1.0,    # color_grade_hue_correction
    1.0,    # color_grade_saturation_correction
    0.5,    # color_grade_blowout_restoration (50 * 0.01)
    0.5,    # color_grade_hue_shift (50 * 0.01)
    0.0,    # processing_use_scrgb
]


def main(argv):
    if len(argv) < 3:
        print("usage: build_ue_extended.py <RenoDX checkout> <dxc.exe>")
        return 2
    upstream = Path(argv[1]).resolve()
    dxc = Path(argv[2]).resolve()
    if not (upstream / "src" / "games" / "unrealengine" / "addon.cpp").exists():
        print(f"error: {upstream} does not look like a RenoDX checkout")
        return 2
    if not dxc.exists():
        print(f"error: dxc not found: {dxc}")
        return 2
    rev = ""
    if (upstream / ".git").exists():
        try:
            rev = subprocess.check_output(["git", "-C", str(upstream), "rev-parse", "HEAD"], text=True).strip()
        except Exception:
            rev = ""
    if rev and rev != PINNED:
        print(f"error: expected RenoDX {PINNED}, found {rev}")
        return 2

    library = len(argv) == 5 and argv[3] == "--library"
    if len(argv) != 3 and not library:
        raise SystemExit("Optional: --library NEW_DIRECTORY")
    destination = Path(argv[4]).resolve() if library else OUT
    if library and destination.exists():
        raise SystemExit("Library destination must be new")
    (ROOT / "build_tmp").mkdir(exist_ok=True)
    shader_dir = destination / "shaders"
    shader_dir.mkdir(parents=True, exist_ok=True)
    rules = []
    failed = []
    with tempfile.TemporaryDirectory(prefix="cfx_ue_", dir=str(ROOT / "build_tmp")) as tmp:
        tmp = Path(tmp)
        shutil.copytree(upstream / "src" / "games" / "unrealengine", tmp / "src" / "games" / "unrealengine")
        shutil.copytree(upstream / "src" / "shaders", tmp / "src" / "shaders")
        shared = tmp / "src" / "games" / "unrealengine" / "shared.h"
        s = shared.read_text(encoding="utf-8")
        start = s.index("#if ((__SHADER_TARGET_MAJOR == 5")
        end_marker = "ShaderInjectData shader_injection : packoffset(c0);\n}"
        end = s.index(end_marker, start) + len(end_marker)
        values = ",".join(f"{v}f" for v in INJECT)
        replacement = f"static const ShaderInjectData shader_injection = {{{values}}};"
        shared.write_text(s[:start] + replacement + s[end:], encoding="utf-8")

        src_dir = tmp / "src" / "games" / "unrealengine" / "lutbuilders" / "sm6"
        # Silver Palace local LUT builder replacements (not in upstream RenoDX):
        # tools/ue_extended_local/lutbuilder_0x24132875.ps_6_6.hlsl is a
        # mechanically transpiled UE 5.4.1 LUT builder (DXIL IR -> HLSL) with
        # the standard RenoDX UE Extended hooks injected.
        local_dir = ROOT / "tools" / "ue_extended_local"
        local_names = set()
        if not library and local_dir.is_dir():
            for lf in sorted(local_dir.glob("*.hlsl")):
                shutil.copyfile(lf, src_dir / lf.name)
                local_names.add(lf.name)
        for f in sorted(src_dir.glob("*.hlsl")):
            m = re.match(r"^(.*)_?0x([0-9A-Fa-f]{8})\.(ps|cs)_(\d_\d)\.hlsl$", f.name)
            if not m:
                continue
            prefix, hexhash, stage, sm = m.groups()
            target = f"{stage}_{sm}"
            out = shader_dir / (hexhash.upper() + ".cso")
            cmd = [str(dxc), "-T", target, "-E", "main", "-HV", "2018", "-O3", "-Qstrip_debug"]
            sm_major, sm_minor = (int(x) for x in sm.split("_"))
            if sm_major > 6 or (sm_major == 6 and sm_minor >= 2):
                cmd.append("-enable-16bit-types")
            cmd += ["-Fo", str(out), str(f)]
            r = subprocess.run(cmd, capture_output=True, text=True, encoding="utf-8", errors="replace")
            if r.returncode != 0 or not out.exists():
                failed.append((f.name, (r.stderr or r.stdout or "").strip()[-800:]))
                if out.exists():
                    out.unlink()
                continue
            rule = {
                "id": ("ue_lut_" if prefix.startswith("lutbuilder") else f"ue_{prefix}_") + hexhash.upper(),
                "stage": stage,
                "hash": "crc32:" + hexhash.lower(),
                "file": f"shaders/{hexhash.upper()}.cso",
                "entry": "main",
                "params_register": -1,
                "params_space": 0,
                "upstream_file": f"lutbuilders/sm6/{f.name}",
                "upstream_hash": "0x" + hexhash.upper(),
                "status": "converted",
                "enabled": True,
            }
            if f.name in local_names:
                rule["source"] = "local"
                if "24132875" in f.name:
                    rule["ue_version"] = "5.4.1"
                rule["source_file"] = f"tools/ue_extended_local/{f.name}"
                rule.pop("upstream_file", None)
                rule.pop("upstream_hash", None)
            rules.append(rule)
    print(f"compiled {len(rules)} shaders, failed {len(failed)}")
    for name, err in failed[:20]:
        first = err.replace("\n", " | ")[-420:]
        print("  FAIL", name, first)
    if failed:
        return 1

    if library:
        if not rules:
            raise SystemExit("No compatible upstream LUT builders")
        manifest = {"commit": rev or None, "expected_commit": PINNED, "shaders": rules}
        (destination / "library.json").write_text(json.dumps(manifest, indent=2), encoding="utf8")
        return 0

    profile_path = OUT / "profile.json"
    prof = json.loads(profile_path.read_text(encoding="utf-8"))
    prof["title"] = "Silver Palace / RenoDX UE Extended (experimental)"
    prof["upstream"] = {
        "repo": "https://github.com/clshortfuse/renodx",
        "commit": rev or PINNED,
        "path": "src/games/unrealengine",
        "authors": ["Carlos Lopez (clshortfuse)", "RenoDX contributors"],
        "license": "MIT",
    }
    prof["shaders"] = rules
    # The CameraFilters present pass is the final swap-chain pass (the UE
    # replacement LUT builders do not tone map straight to the swap chain), so
    # the profile must NOT claim the replacement shader handles tone mapping.
    prof["capabilities"].update({
        "ue_extended": True, "ue_version": "5.4.1",
        "game_hdr": True,
        "handles_tonemap": False,
        "shader_replacements": True,
        "texture_upgrades": True,
        "swapchain_upgrade": True,
        "requires_pq_output": True,
        "force_pipeline_cloning": True,
        "use_resource_cloning": True,
    })
    # RenoDX UE Extended resource upgrade for Silver Palace: only the 32^3
    # R10G10B10A2 LUT volume is upgraded to FP16 (the generic upstream UE
    # Extended target). Broad 2D BGRA8/R10 render-target upgrades are NOT
    # enabled: UE mixes upgraded and non-upgraded targets in Copy commands and
    # PSO RTV formats, which crashed the game (CopyCommandList->Close
    # E_INVALIDARG) without resource/view cloning.
    prof["resource_rules"] = [
        {"old_format": "R10G10B10A2_UNORM", "new_format": "R16G16B16A16_FLOAT", "width": 32, "height": 32,
         "depth": 32, "dimension": "3d", "usage": "any", "any_usage": True, "render_target": False, "shader_resource": False,
         "unordered_access": False, "ignore_size": False},
    ]
    # Color grade sliders use the compact 0-2 scale (1 = neutral) so the
    # profile panel is not hypersensitive next to CameraFilters' own controls.
    scale_keys = ("colorGradeContrast", "colorGradeSaturation", "colorGradeHighlights", "colorGradeShadows")
    for sdef in prof.get("settings", []):
        if sdef.get("key") in scale_keys:
            sdef.update({"min": 0.0, "max": 2.0, "default": 1.0, "step": 0.01, "parse": 1.0,
                         "tooltip": "0-2 scale, 1 = neutral (RenoDX color grade multiplier)."})
        elif sdef.get("key") == "colorGradeExposure":
            sdef.update({"min": 0.25, "max": 4.0, "default": 1.0, "step": 0.01, "parse": 1.0,
                         "tooltip": "Exposure multiplier, 1 = neutral (mapped to stops as log2)."})
    defaults = prof.get("defaults", {})
    for key in scale_keys:
        if key in defaults:
            defaults[key] = 1.0
    prof["version"] = "1.8.0"
    prof["params"] = {"register": 13, "space": 50}
    prof["notes"] = ("Silver Palace / RenoDX UE Extended experimental profile (v5.0.0-beta.15-silver). "
                     "Dynamic replay is specific to CRC 24132875 and requires both replay shaders. 94 shader rules are compiled from RenoDX src/games/unrealengine/lutbuilders/sm6 with "
                     "default UE Extended settings baked in (ToneMapType=3/RenoDRT, peak 1000, game 203, "
                     "hue correction 100, gamma 2.2); 1 extra rule (crc32:24132875) is the Silver Palace "
                     "LUT builder (UE 5.4.1) transpiled from its DXIL into tools/ue_extended_local/ and compiled "
                     "with the same RenoDX hooks, so the LUT Builder capture log identifies which shader to "
                     "replace. Resource upgrade: the 32x32x32 R10G10B10A2 3D LUT volume "
                     "-> R16G16B16A16_FLOAT (generic UE Extended target). Color grade sliders "
                     "(Contrast/Saturation/Highlights/Shadows) use a 0-2 scale with 1 = neutral; Exposure is a "
                     "multiplier (1 = neutral). The CameraFilters present pass reads the same-format swap-chain "
                     "proxy and writes HDR10 PQ (experimental, dynamic display controls with separate highlight chroma LUT). "
                     "Generated by tools/build_ue_extended.py.")
    profile_path.write_text(json.dumps(prof, indent=2, ensure_ascii=False) + "\n", encoding="utf-8")
    print("profile updated:", profile_path, "rules:", len(rules))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
