"""Run converted post-processing via actual ASI with a synthetic source CRC."""
import json,shutil,subprocess,sys,tempfile,zipfile,zlib
from pathlib import Path
from reno_database import ROOT,build


def check(folder):
    p=json.loads((folder/"candidate.json").read_bytes())
    rule,=[r for r in p["shaders"] if r["hash"]=="crc32:bcd91195"]
    with tempfile.TemporaryDirectory(dir=ROOT/"build_tmp") as temp:
        w=Path(temp)
        exe=w/"probe.exe"
        subprocess.run(["g++","-std=c++17","-static","-Isrc","tools/test_dx11_auto.cpp","-o",
                        str(exe.relative_to(ROOT)),"-ld3d11","-ld3dcompiler","-ldxguid"],cwd=ROOT,check=True)
        shutil.copy(ROOT/"CameraFilters.asi",w)
        subprocess.run([exe,"compile"],cwd=w,check=True)
        crc=zlib.crc32((w/"original.cso").read_bytes())
        (w/"CameraFilters").mkdir()
        (w/"CameraFilters.ini").write_text("[CameraFilters]\nEnable=1\nHdrWorkMode=2\n")
        p.update(id="fixture",exe_names=["probe.exe"],verified=True,enabled=True,status="stable",
                 capabilities=dict(game_hdr=True,shader_replacements=True,dx11_auto=True,dx11_instanced=True),resource_rules=[],
                 shaders=[dict(rule,hash="crc32:%08x"%crc,enabled=True,status="converted",source_slot=0,
                               target_format="R16G16B16A16_FLOAT",file="shaders/test.cso")])
        for value in (1,2,1):
            for s in p["settings"]:
                if s["key"]=="colorGradeExposure":s["default"]=value
                if s.get("binding") in ("color_grade_strength","custom_grain_strength"):s["default"]=0
            p["defaults"]={s["key"]:s["default"] for s in p["settings"]}
            prefix="CameraFilters/Profiles/fixture/"
            with zipfile.ZipFile(w/"fixture.zip","w") as z:
                z.writestr(prefix+"profile.json",json.dumps(p))
                z.write(folder/rule["file"],prefix+"shaders/test.cso")
            build(w/"CameraFilters/GameHDR.cfpak",[w/"fixture.zip"],builtin=())
            subprocess.run([exe,"exposure",str(value)],cwd=w,check=True,timeout=20)


if __name__=="__main__":
    check(Path(sys.argv[1]))
