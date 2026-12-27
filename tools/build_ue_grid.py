"""Generate the UE Extended Waves profile from pinned upstream LUT builders."""
from pathlib import Path
import json, re, shutil, subprocess, sys, tempfile

base = Path(__file__).resolve().parents[1]
root, dxc = map(Path, sys.argv[1:])
profiles = base / "profiles/Profiles"
out = profiles/"ue_waves"
p = json.loads((out/"profile.json").read_bytes())
if subprocess.check_output(["git","-C",root,"rev-parse","HEAD"],text=True).strip() != "b3ed369424f77005afe8e43825506f4f8ace7cf9":
    raise ValueError("Unexpected upstream revision")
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
        src = f.read_text(encoding="utf8")
        m = re.search(r"SV_Target.rgb = GenerateLUTOutput\((float3\([^;]+\))\);",src)
        if not m or src.count("float4 main(")!=1:
            raise ValueError(f)
        src = src[:m.start()].replace("float4 main(","uint4 main(")
        f.write_text(src+"return asuint(float4("+m[1]+",1.f));\n}\n",encoding="utf8")
        subprocess.run([dxc,"-T","ps_6_0","-HV","2018","-O3","-Qstrip_debug","-Fo",Path(tmp)/f"replay_{h}_ps.cso",f],check=True)
    subprocess.run([dxc,"-T","cs_6_6","-HV","2018","-O3","-enable-16bit-types","-I",root/"src/games/unrealengine","-Fo",Path(tmp)/"replay_436CE001_cs.cso",base/"tools/ue_grid.hlsl"],check=True)
    if {x.name[7:15] for x in Path(tmp).glob("*_ps.cso")} != {r["hash"][6:] for r in p["shaders"]}:
        raise ValueError("Builder set changed")
    for x in Path(tmp).glob("*.cso"):
        shutil.copyfile(x,out/"shaders"/x.name)
p["capabilities"].update(gpu_lut_replay=True,replay_size=32,replay_crc32="436CE001",texture_upgrades=True,replay_opt_in=True,replay_grid=True)
p["resource_rules"]=json.loads((profiles/"ue_nte/profile.json").read_bytes())["resource_rules"][:1]
p.update(notes="Experimental graded grid replay. UeUpgrade=1 required.",version="1.1.0")
for r in p["shaders"]:
    r["ue_version"]="4"
(out/"profile.json").write_text(json.dumps(p,indent=2)+"\n",encoding="utf8")
