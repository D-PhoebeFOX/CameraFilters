"""Synthetic, temporary database only. Exercise ordinary device and draw calls."""
import hashlib, sys, json, shutil, subprocess, tempfile, zipfile, zlib
from pathlib import Path
from reno_database import build, ROOT


def infer_fixture(w,exe,p):
    from reno_trace51 import infer
    import copy
    (w/"CameraFilters.ini").write_text("[CameraFilters]\nEnable=0\n")
    subprocess.run([exe,"capture","fp16","test"],cwd=w,check=True,timeout=15)
    events=[]
    for i,line in enumerate((w/"trace.txt").read_text().splitlines()):
        name,src,dst,fmt=line.split()
        events.append(dict(hash="crc32:%08x"%zlib.crc32((w/(name+".cso")).read_bytes()),
                           input=int(src),output=int(dst),format=fmt,tick=i,slot=0))
    frames=[events[i:i+3] for i in range(0,len(events),3)]
    for change in (dict(input=99),dict(output=1),dict(tick=77),dict(slot=1),dict(format="unknown")):
        bad=copy.deepcopy(frames)
        bad[1][1].update(change)
        try:
            infer(p,bad)
        except ValueError:
            continue
        raise AssertionError("invalid trace accepted")
    result=infer(p,frames)
    assert not result["verified"] and result["status"]=="candidate"
    return result["shaders"]


def test():
    with tempfile.TemporaryDirectory(dir=ROOT/"build_tmp") as tmp:
        w=Path(tmp)
        exe=w/"probe.exe"
        subprocess.run(["g++","-std=c++17","-static","-Isrc","tools/test_dx11_auto.cpp",
                        "-o",str(exe.relative_to(ROOT)),"-ld3d11","-ld3dcompiler","-ldxguid"],cwd=ROOT,check=True)
        shutil.copy(ROOT/"CameraFilters.asi",w)
        from reno_convert import translate
        encoding=dict(key="SwapChainEncoding",binding="swap_chain_encoding",type="int",
                      default=4,min=0,max=5,param_slot=0,parse_scale=1)
        src=("cbuffer C:register(b13){ShaderInjectData shader_injection;};"
             "float4 main():SV_Target{return 0.5+shader_injection.swap_chain_encoding_color_space"
             "+(shader_injection.swap_chain_encoding==5.f?1.f:0.f);}")
        code=translate(src,[encoding],encoding_from_setting=True)[0]
        (w/"derived.hlsl").write_text(code.replace(", space0",""))
        subprocess.run([exe,"compile"],cwd=w,check=True)
        crc=zlib.crc32((w/"original.cso").read_bytes())
        (w/"CameraFilters").mkdir()
        (w/"CameraFilters.ini").write_text("[CameraFilters]\nSkipVulkanHooks=1\nGameHdrProbe11=1\nGameHdrLayout11=1\nGameHdrProbeHashes=%08x\n"%crc)
        subprocess.run([exe,"observe","original"],cwd=w,check=True,timeout=15)
        trace="".join(f.read_text(errors="replace") for f in w.glob("CameraFilters*.log"))
        for expected in ("Vulkan hooks disabled","DX11 probe created crc32:%08x"%crc,"DX11 probe draw crc32:%08x"%crc):
            if expected not in trace:
                raise ValueError("Missing "+expected)
        for marker in ["DX11 range crc32:%08x"%crc,"cb=32,0,0,0"]+["slot="+str(n) for n in (12,13,20,21,39,40)]+["bound crc32:%08x deferred=1"%crc]:
            if marker not in trace: raise ValueError("missing "+marker)
        print("read-only DX11 probe PASS",flush=True)
        colors={"grimdawn":"tqa_video_0xC8F0C45C","mafiade":"videos2_0x00D96EAE","p5r_archive":"Copy_0xB6E26AC7"}
        modes=["video","multi","variant","pq","linear","markers"]
        if len(sys.argv)>1:
            shutil.copy(Path(sys.argv[1])/"seaofthieves/final_0x84B99833.cso",w/"sea.cso")
            shutil.copy(Path(sys.argv[1])/"dmc5/ConvertRec2020PS_0x6AB2B106.cso",w/"dmc.cso")
            for game,shader in colors.items():
                shutil.copy(Path(sys.argv[1])/game/(shader+".cso"),w/(game+".cso"))
            modes[:0]=["dmc","sea",*colors]
        for mode in modes+["derive4","derive5","event","unknown","scale","plain","pair","match","format","disabled","universal","miss"]:
            rule=dict(id="fixture",stage="ps",hash="crc32:%08x"%(crc ^ int(mode=="miss")),
                      file="shaders/test.cso",params_register=-1 if mode=="plain" or mode in colors else 13,params_space=0,source_slot=0,
                      target_format="R32G32B32A32_FLOAT" if mode=="format" else "R16G16B16A16_FLOAT",
                      dx11_pair=mode=="pair",enabled=True,status="converted")
            p=dict(schema=1,id="fixture",name="Fixture",exe_names=["probe.exe"],status="stable",
                   verified=True,api="d3d11",capabilities=dict(game_hdr=True,shader_replacements=True,
                   dx11_auto=True),shaders=[rule],settings=[],resource_rules=[])
            if mode=="sea":
                rule.update(params_register=-1,second_target_format="R16G16B16A16_FLOAT")
            if mode=="dmc":
                rule.update(params_register=-1,target_format="R10G10B10A2_UNORM")
                p["capabilities"].update(dx11_events=True,dx11_encoding=True)
            if mode=="video":
                p["capabilities"]["dx11_video_hash"]="crc32:%08x"%zlib.crc32((w/"title.cso").read_bytes())
            if mode=="variant":
                shutil.copy(w/"markers.cso",w/"variant.cso")
                p["capabilities"]["dx11_variant_hashes"]=["crc32:%08x"%zlib.crc32((w/name).read_bytes()) for name in ("title.cso","camera.cso")]
            if mode=="markers":
                for marker in ("title","camera"):
                    p["capabilities"]["dx11_"+marker+"_hash"]="crc32:%08x"%zlib.crc32((w/(marker+".cso")).read_bytes())
            if mode in ("event","unknown"):
                p["capabilities"].update(dx11_events=True,dx11_encoding=mode=="unknown")
            if mode in ("derive4","derive5"):
                p["settings"]=[dict(encoding,default=int(mode[-1]))]
                shutil.copy(w/"derived.cso",w/(mode+".cso"))
            if mode=="scale":
                p["settings"]=[dict(key="FxBloom",binding="custom_bloom",type="float",
                     default=50,min=0,max=100,param_slot=0,parse_scale=0.02)]
            if mode=="multi":
                for step,filename in enumerate(("title.cso","camera.cso"),1):
                    p["shaders"].append(dict(rule,id="step"+str(step),
                        file="shaders/step%d.cso"%step,hash="crc32:%08x"%zlib.crc32((w/filename).read_bytes())))
                p["shaders"]=infer_fixture(w,exe,p)
            if mode=="pair":
                p["capabilities"]["dx11_compute_hash"]="crc32:%08x"%zlib.crc32((w/"producer.cso").read_bytes())
            with zipfile.ZipFile(w/"fixture.zip","w") as z:
                prefix="CameraFilters/Profiles/fixture/"
                z.writestr(prefix+"profile.json",json.dumps(p))
                if mode=="multi":
                    for stage in p["shaders"][1:]:
                        z.write(w/"test.cso",prefix+stage["file"])
                z.write(w/(mode+".cso" if mode in colors or mode in ("video","variant","dmc","markers","sea","event","scale","plain","derive4","derive5") else "test.cso"),prefix+rule["file"])
            build(w/"CameraFilters/GameHDR.cfpak",[w/"fixture.zip"],builtin=())
            if mode=="sea":
                p.update(status="pilot",verified=False,level=3)
                rule["tested_sha256"]=hashlib.sha256((w/"sea.cso").read_bytes()).hexdigest()
                pilot=w/"fixture"
                (pilot/"shaders").mkdir(parents=True)
                shutil.copy(w/"sea.cso",pilot/rule["file"])
                (pilot/"profile.json").write_text(json.dumps(p))
                row,=build(w/"CameraFilters/GameHDR.cfpak",builtin=(),pilots=[pilot])
                settings=w/"CameraFilters/Settings/fixture"
                settings.mkdir(parents=True,exist_ok=True)
                consent=settings/("pilot-"+row["crc"]+".on")
                (w/"CameraFilters.ini").write_text("[CameraFilters]\nEnable=1\nHdrWorkMode=2\n")
                subprocess.run([exe,"observe","original"],cwd=w,check=True,timeout=15)
                consent.write_text("enabled")
                subprocess.run([exe,"sea","test"],cwd=w,check=True,timeout=15)
                assert not consent.with_suffix(".running").exists()
                consent.with_suffix(".running").write_text("")
                subprocess.run([exe,"observe","original"],cwd=w,check=True,timeout=15)
                print("pilot opt-in + clean shutdown + recovery PASS",flush=True)
                build(w/"CameraFilters/GameHDR.cfpak",[w/"fixture.zip"],builtin=())
            if mode=="plain":
                reviewed=w/"reviewed"
                reviewed.mkdir()
                shutil.copy(w/"fixture.zip",reviewed)
                subprocess.run([sys.executable,ROOT/"tools/reno_database.py",w/"merged.cfpak",
                                "--reviewed-dir",reviewed],check=True,stdout=subprocess.DEVNULL)
                assert b'"id":"fixture"' in (w/"merged.cfpak").read_bytes()
                rule["unresolved"]={"unknown":1}
                with zipfile.ZipFile(w/"bad.zip","w") as bad:
                    bad.writestr(prefix+"profile.json",json.dumps(p))
                    bad.write(w/"plain.cso",prefix+rule["file"])
                try:
                    build(w/"bad.cfpak",[w/"bad.zip"],builtin=())
                except ValueError as exc:
                    assert "Invalid DX11 rule" in str(exc)
                else:
                    raise AssertionError("unresolved shader was accepted")
            (w/"CameraFilters.ini").write_text("[CameraFilters]\nEnable=%d\nHdrWorkMode=%d\n"%
                                                (mode!="disabled",mode=="universal"))
            print(mode,flush=True)
            try:
                subprocess.run([exe]+(["multi","fp16","test"] if mode=="multi" else ["color",mode] if mode in colors else ["sea","test"] if mode=="sea" else [mode,"present","frame","sample"] if mode in ("video","variant","dmc","markers","event","pq","linear") else ["chain","fp16","test"] if mode=="pair" else [] if mode in ("match","plain","scale","derive4","derive5") else ["expected","original"]),cwd=w,check=True,timeout=15)
            except Exception:
                for log in w.rglob("*.log"):
                    print(log.read_text(errors="replace")[-2500:])
                raise


if __name__=="__main__":
    test()
