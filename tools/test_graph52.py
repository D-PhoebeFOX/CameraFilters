from pathlib import Path
import copy,hashlib,json,subprocess,sys,tempfile
from reno_graph52 import candidate,associate

ROOT=Path(__file__).resolve().parents[1]


def run(dxc,report):
    report.unlink(missing_ok=True)
    frames=[]
    with tempfile.TemporaryDirectory(dir=ROOT/"build_tmp") as tmp:
        host=Path(tmp)/"graph.exe"
        subprocess.run(["g++","-std=c++17","-static","-I3rdparty/directx","-include",
                        "3rdparty/directx/d3d12_mingw_uuid.h","tools/test_dx12_chain.cpp",
                        "-o",host.relative_to(ROOT),"-ld3d12","-ldxgi","-ldxguid","-luuid"],cwd=ROOT,check=True)
        vs=Path(tmp)/"vertex.cso"
        subprocess.run([dxc,"-T","vs_6_0","-D","UV_SEMANTIC=TEXCOORD0",ROOT/"tools/test_chain_vs.hlsl","-Fo",vs],check=True)
        names=["splitPS","mergePS","outputPS"]
        shaders=[]
        for name in names:
            path=Path(tmp)/(name+".cso")
            subprocess.run([dxc,"-T","ps_6_0","-E",name,ROOT/"tools/test_graph52.hlsl","-Fo",path],check=True)
            shaders.append(path)
        for gain in (1,2,1):
            trace=Path(tmp)/"bindings.txt"
            subprocess.run([host,*shaders,vs,vs,vs,str(gain),trace],check=True,timeout=30)
            events=[]
            for i,line in enumerate(trace.read_text().splitlines()):
                a,b,c,d=map(int,line.split())
                events.append(dict(tick=i,shader=names[i],inputs=[a,b] if b else [a],
                                   outputs=[c,d] if d else [c],format="R16G16B16A16_FLOAT",stage="ps"))
            frames.append(dict(external=[1],final=4,passes=events))
        fixture=Path(tmp)/"fixture"
        fixture.mkdir()
        rules=[]
        for i,path in enumerate(shaders):
            data=path.read_bytes()
            (fixture/path.name).write_bytes(data)
            rules.append(dict(game="fixture",id=names[i],file=path.name,stage="ps",hash="crc32:%08x"%i,
                              ok=True,sha256=hashlib.sha256(data).hexdigest()))
        (fixture/"profile.json").write_text(json.dumps(dict(id="fixture",api="d3d12",shaders=rules)))
        reviewed=associate(candidate(frames),fixture,rules)
        assert not reviewed["enabled"] and all(not r["enabled"] for r in reviewed["shaders"])
        (fixture/shaders[1].name).write_bytes(b"changed")
        try:
            associate(candidate(frames),fixture,rules)
        except ValueError:
            print("changed shader rejected PASS")
        else:
            raise AssertionError("changed shader accepted")
    plan=candidate(frames)
    assert plan["edges"]==[[-1,0,0,0],[0,0,1,0],[0,1,1,1],[1,0,2,0]]
    for change in (dict(inputs=[2,99]),dict(inputs=[5,2]),dict(outputs=[2]),dict(tick=10),
                   dict(format="R8G8B8A8_UNORM"),dict(outputs=[3,3]),dict(inputs=[1])):
        bad=copy.deepcopy(frames)
        bad[-1]["passes"][1].update(change)
        try:
            candidate(bad)
        except ValueError:
            continue
        raise AssertionError(change)
    report.write_text(json.dumps(dict(host="WARP DX12",pixels=192,rejections=7,frames=frames,plan=plan),indent=2))
    print("DX12 graph rejection 7/7 PASS")


if __name__=="__main__":
    run(*(Path(p).resolve() for p in sys.argv[1:]))
