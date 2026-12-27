"""Generate the UE Extended Waves profile from pinned upstream LUT builders."""
from pathlib import Path
import json, re, shutil, subprocess, sys, tempfile

base = Path(__file__).resolve().parents[1]
root, dxc = map(Path, sys.argv[1:])
profiles = base / "profiles/Profiles"
p = json.loads((profiles/"silverpalace/profile.json").read_text(encoding="utf8"))
rev = (subprocess.check_output(["git","-C",root,"rev-parse","HEAD"],text=True).strip()
       if (root/".git").exists() else (root/"sha.txt").read_text().strip())
if rev != "bfdb52d3c75a943690ab8eb9e6716bc2ed509492":
    raise ValueError("Unexpected upstream revision")
p.update(path_hints=["wuthering","鸣潮"],require_ue_paks=True,id="ue_waves", title="Wuthering Waves / RenoDX UE Extended", version="1.0.0",
         exe_names=["Client-Win64-Shipping.exe"], shaders=[], resource_rules=[],
         notes="UE Extended display controls. No game-specific output shader, resource conversion or LUT replay.")
p["upstream"].update(path="src/games/wutheringwaves",commit=rev,authors=["Wuwano","RenoDX contributors"])
cap = p["capabilities"]
cap.pop("replay_crc32",None)
cap.update(probe_pipeline_library=True,ue_version="4",swapchain_upgrade=False,gpu_lut_replay=False,texture_upgrades=False,use_resource_cloning=False)
live = set("hudGain subtitleGain subtitleOffset toneMapType toneMapPeakNits toneMapGameNits colorGradeExposure colorGradeContrast colorGradeSaturation colorGradeHighlights colorGradeShadows colorGradeHighlightSaturation colorGradeBlowout colorGradeFlare renoDrtWhiteClip colorGradeStrength colorGradeColorSpace ueAutoPeak".split())
p["settings"] = [s for s in p["settings"] if s["key"] in live]
p["defaults"]={s["key"]:s["default"] for s in p["settings"]}
out = profiles/p["id"]
with tempfile.TemporaryDirectory() as tmp:
    d = Path(tmp)/p["upstream"]["path"]
    shutil.copytree(root/p["upstream"]["path"],d)
    shutil.copytree(root/"src/shaders",Path(tmp)/"src/shaders")
    sh = d/"shared.h"
    s = sh.read_text()
    # No extra game root parameters. Preserve the game's sampling range;
    # the shared UE display pass owns dynamic grading and HDR mapping.
    fields = re.findall(r"float (\w+);",s.split("};")[0])
    if len(fields)!=35: raise ValueError("Changed upstream layout")
    vals = dict(wuwa_tonemapper=3,wuwa_lut_strength=1,wuwa_lut_lightness=1,
                tone_map_game_nits=203,tone_map_peak_nits=1000,tone_map_ui_nits=203)
    if not vals.keys() <= set(fields): raise ValueError(fields)
    init = ",".join(str(vals.get(k,0)) for k in fields)
    sh.write_text(s[:s.index("#if ((__SHADER_TARGET_MAJOR")]+"static const ShaderInjectData shader_injection={"+init+"};\n"+s[s.index("#if (__SHADER_TARGET_MAJOR >= 6)"):])
    for f in sorted(d.glob("3_2/lutbuilder/*.ps_6_0.hlsl")):
        h = re.search(r"0x([0-9A-F]{8})",f.name)[1]
        name = "shaders/"+h+".cso"
        dest = Path(tmp)/name
        dest.parent.mkdir(exist_ok=True)
        subprocess.run([dxc,"-T","ps_6_0","-HV","2018","-O3","-Qstrip_debug","-Fo",dest,f],check=True)
        if "injected_buffer" in subprocess.check_output([dxc,"-dumpbin",dest],text=True):
            raise ValueError("Unexpected external parameters")
        p["shaders"].append(dict(id="ue_lut_"+h,stage="ps",hash="crc32:"+h,file=name,entry="main",
            params_register=-1,params_space=0,upstream_file=f.relative_to(d).as_posix(),status="converted",enabled=True))
    if len(p["shaders"])!=6: raise ValueError("Incomplete LUT set")
    shutil.copytree(Path(tmp)/"shaders",out/"shaders",dirs_exist_ok=True)
    shutil.copy(root/"LICENSE",out/"LICENSE")
    (out/"profile.json").write_text(json.dumps(p,indent=2)+"\n",encoding="utf8")
