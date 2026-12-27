"""Run DX12 WARP readback against a specific importer snapshot."""
import re,json,hashlib,subprocess,sys,tempfile
from pathlib import Path
from reno_grade47 import PASSES,ROOT

def input_semantic(dxc,file):
    info=subprocess.run([dxc,"-dumpbin",file],capture_output=True,check=True,timeout=15).stdout.decode("utf8")
    signature=info.split("Output signature:",1)[0]
    rows=re.findall(r"^;\s+(\w+)\s+(\d+)\s+([xyzw]+)\s+(\d+)\s+\w+\s+(\w+)",signature,re.M)
    if (len(rows)!=2 or rows[0]!=("SV_Position","0","xyzw","0","float") or
        rows[1][0] not in ("TEXCOORD","VDATA") or rows[1][1]!="0" or
        rows[1][2] not in ("xy","xyzw") or rows[1][3:]!=("1","float")):
        raise ValueError("unsupported vertex interface: "+str(rows))
    return rows[1][0]+"0"


def run(profiles,audit,dxc,report):
    report.unlink(missing_ok=True)
    rows={(r["game"],r["id"]):r for r in json.loads(audit.read_bytes())}
    files=[]
    evidence=[]
    for key in PASSES[2:]:
        game,name=key
        file=profiles/game/"shaders"/(name+".cso")
        digest=hashlib.sha256(file.read_bytes()).hexdigest()
        if not rows[key]["ok"] or rows[key]["sha256"]!=digest:
            raise ValueError("not the audited binary: "+name)
        files.append(file.resolve())
        evidence.append(dict(semantic=input_semantic(dxc,file),game=game,shader=name,sha256=digest,level=2,verified=False,
                             input_texture=len(files)-1,output_texture=len(files)))
    with tempfile.TemporaryDirectory(dir=ROOT/"build_tmp") as tmp:
        exe=Path(tmp)/"chain.exe"
        subprocess.run(["g++","-std=c++17","-static","-I3rdparty/directx","-include",
                        "3rdparty/directx/d3d12_mingw_uuid.h","tools/test_dx12_chain.cpp",
                        "-o",exe.relative_to(ROOT),"-ld3d12","-ldxgi","-ldxguid","-luuid"],cwd=ROOT,check=True)
        for semantic in sorted({item["semantic"] for item in evidence}):
            target=Path(tmp)/(semantic+".cso")
            subprocess.run([dxc,"-T","vs_6_0","-D","UV_SEMANTIC="+semantic,
                            ROOT/"tools/test_chain_vs.hlsl","-Fo",target],check=True)
        files.extend(Path(tmp)/(item["semantic"]+".cso") for item in evidence)
        subprocess.run([exe,*files],check=True,timeout=30)
    report.write_text(json.dumps(dict(host="synthetic WARP DX12",pixels=48,passes=evidence),indent=2))

if __name__=="__main__":
    run(*(Path(s).resolve() for s in sys.argv[1:]))
