from pathlib import Path
import json,struct,sys,subprocess
from reno_convert import parameter_slots


def test(root,exe):
    p=json.loads((root/"candidate.json").read_bytes())
    slots=parameter_slots(p["settings"])
    assert slots["swap_chain_encoding"]==47
    values=[0.0]*64
    for s in p["settings"]:
        if s.get("binding") in slots:
            values[slots[s["binding"]]]=s["default"]*s.get("parse_scale",1)
    assert slots["ui_visibility"]==33 and slots["color_grade_exposure"]==6
    values[slots["color_grade_strength"]]=0
    values[slots["custom_grain_strength"]]=0
    (exe.parent/"fixture.bin").write_bytes(struct.pack("<64f",*values))
    paths=[]
    for h in ("9325952c","bcd91195"):
        r,=[s for s in p["shaders"] if s["hash"]=="crc32:"+h]
        assert r["params_register"]==13
        paths.append(root/r["file"])
    subprocess.run([exe,*paths,exe.parent/"fixture.bin",root/"proxy.ps.cso"],check=True)


if __name__=="__main__":
    test(*map(Path,sys.argv[1:]))
