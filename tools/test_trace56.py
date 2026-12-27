"""Exercise production DX12 hooks, without the beta.52 host-written binding trace."""
from pathlib import Path
import os,argparse,copy,hashlib,json,shutil,subprocess,tempfile,zlib
from reno_trace56 import convert,identify,survey

ROOT=Path(__file__).resolve().parents[1]


def compile_host(host):
    sources="game_hdr_d3d12 resource_upgrade profile game_hdr json_lite depth_capture shader_cache settings logg"
    objs="buffer hook trampoline hde32 hde64"
    subprocess.run(["g++","-O2","-std=c++17","-DNDEBUG","-DCFX_GRAPH_RUNTIME","-D_WIN32_WINNT=0x0A00",
                    "-Isrc","-I3rdparty/directx","-I3rdparty/minhook/include","-include",
                    "3rdparty/directx/d3d12_mingw_uuid.h","tools/test_dx12_chain.cpp",
                    *["src/"+x+".cpp" for x in sources.split()],*["build_tmp/mh/"+x+".o" for x in objs.split()],
                    "-o",host.relative_to(ROOT),"-ld3d12","-ldxgi","-ldxguid","-luuid"],cwd=ROOT,check=True)


def reject(fn,*args):
    try:
        fn(*args)
    except ValueError:
        return
    raise AssertionError("accepted incomplete or ambiguous evidence")


def test(dxc,report,host=None):
    report.unlink(missing_ok=True)
    with tempfile.TemporaryDirectory(dir=ROOT/"build_tmp") as t:
        w=Path(t)
        exe=w/"probe.exe"
        if host:
            shutil.copy(host,exe)
        else:
            compile_host(exe)
        vs=w/"vertex.cso"
        subprocess.run([dxc,"-T","vs_6_0","-D","UV_SEMANTIC=TEXCOORD0",ROOT/"tools/test_chain_vs.hlsl","-Fo",vs],check=True)
        profiles=w/"Profiles"
        folder=profiles/"fixture56"
        (folder/"shaders").mkdir(parents=True)
        rows=[]
        shaders=[]
        for entry in ("splitPS","mergePS","outputPS"):
            path=folder/"shaders"/(entry+".cso")
            subprocess.run([dxc,"-T","ps_6_0","-E",entry,ROOT/"tools/test_graph52.hlsl","-Fo",path],check=True)
            data=path.read_bytes()
            rows.append(dict(game=folder.name,id=entry,file="shaders/"+path.name,stage="ps",
                        hash="crc32:%08x"%zlib.crc32(data),ok=True,sha256=hashlib.sha256(data).hexdigest()))
            shaders.append(path)
        profile=dict(id=folder.name,api="d3d12",shaders=rows[::-1])
        (folder/"profile.json").write_text(json.dumps(profile))
        for gain in (1,2,1):
            subprocess.run([exe,*shaders,vs,vs,vs,str(gain),"oracle.txt"],cwd=w,timeout=40,check=True)
        paths=sorted((w/"CameraFilters_uetrace").glob("graph-*.jsonl"))
        assert len(paths)==3
        plan=convert(paths,profiles,rows)
        assert not plan["enabled"] and not plan["verified"]
        assert [n["shader"] for n in plan["nodes"]]==["splitPS","mergePS","outputPS"]
        # Count distinct producer ports. Binding the same view to two slots is legal.
        ports={(a,b,c) for a,b,c,_ in plan["edges"]}
        assert ports=={(-1,0,0),(0,0,1),(0,1,1),(1,0,2)}
        oracle=[list(map(int,line.split())) for line in (w/"oracle.txt").read_text().splitlines()]
        for frame in plan["frames"]:
            aliases={}
            for e,(a,b,c,d) in zip(frame["passes"],oracle):
                for actual,expected in zip(e["inputs"]+e["outputs"],[a,b or a,c]+([d] if d else [])):
                    assert aliases.setdefault(actual,expected)==expected
            assert len(set(aliases.values()))==len(aliases)==5
        # Without the runtime converter, these records are not beta.52 frame definitions.
        original=[json.loads(x) for x in paths[0].read_text().splitlines()]
        assert survey(paths,rows)["output_writes"]=={"unknown":3}
        for fmt,color,label in [(10,1,"scRGB"),(24,12,"HDR10 PQ"),(28,0,"SDR"),(24,1,"unknown")]:
            probe=copy.deepcopy(original)
            probe[-1]["out"][0][1]=fmt
            probe[-1]["color"]=color
            sample=w/"signals.jsonl"
            sample.write_text("\n".join(map(json.dumps,probe))+"\n")
            assert survey([sample],rows)["output_writes"]=={label:1}
        reject(convert,paths[:2],profiles,rows)
        reject(convert,[paths[0]]*3,profiles,rows)
        for i,change in [(0,dict(out=original[1]["out"])),(0,dict(lost=1)),(1,dict(list=89)),(1,dict(tick=78)),
                         (1,dict(hash="crc32:00000000")),(2,dict(final=666)),(1,dict(out=[[5,28,0]])),
                         (1,dict(**{"in":[[123,10,0]]}))]:
            bad=copy.deepcopy(original)
            bad[i].update(change)
            altered=w/"bad.jsonl"
            altered.write_text("\n".join(map(json.dumps,bad))+"\n")
            reject(convert,[*paths[:2],altered],profiles,rows)
        assert plan["guard_proposal"]==[r["hash"] for r in rows]
        reviewed=w/"review"/"fixture56"
        (reviewed/"shaders").mkdir(parents=True)
        subprocess.run([dxc,"-T","ps_6_0","-E","reviewedPS",ROOT/"tools/test_graph52.hlsl",
                        "-Fo",reviewed/"shaders/reviewed.cso"],check=True)
        rule=dict(id="reviewed",stage="ps",status="converted",enabled=True,hash=rows[-1]["hash"],
                  params_register=-1,params_space=0,file="shaders/reviewed.cso")
        verified=dict(schema=1,id="fixture56",api="d3d12",exe_names=["probe.exe"],verified=True,status="stable",
                      capabilities=dict(game_hdr=True,shader_replacements=True,dx12_guard_hashes=plan["guard_proposal"]),
                      shaders=[rule],settings=[],resource_rules=[])
        (reviewed/"profile.json").write_text(json.dumps(verified))
        from reno_database import record
        record(reviewed,False)
        invalid=copy.deepcopy(verified)
        invalid["capabilities"]["dx12_guard_hashes"][-1]=rows[0]["hash"]
        (reviewed/"profile.json").write_text(json.dumps(invalid))
        reject(record,reviewed,False)
        (reviewed/"profile.json").write_text(json.dumps(verified))
        for case in ("complete","gap","wrong-view","recover"):
            env=dict(os.environ,CFX_PROFILE_ROOT=str(reviewed.parent),CFX_GUARD_TEST=case)
            subprocess.run([exe,*shaders,vs,vs,vs,"1","guard.txt"],env=env,cwd=w,timeout=40,check=True)
            print("guard",case,"PASS")
        shutil.copytree(folder,profiles/"duplicate")
        reject(identify,paths,profiles)
        shaders[0].write_bytes(b"modified")
        reject(convert,paths,folder,rows)
        report.write_text(json.dumps(dict(host="WARP production hooks; synthetic game",observations=3,
                 pixels=192,guard_pixels=256,negative_cases=12,oracle_matches=3,plan=plan),indent=2))
        print("Production hook capture -> profile and edge inference -> review candidate PASS")


if __name__=="__main__":
    ap=argparse.ArgumentParser()
    ap.add_argument("dxc",type=Path)
    ap.add_argument("report",type=Path)
    ap.add_argument("--host",type=Path)
    a=ap.parse_args()
    test(a.dxc,a.report,a.host)
