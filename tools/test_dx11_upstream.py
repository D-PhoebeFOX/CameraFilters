"""Compile imported Bulletstorm shaders and run the video pass on D3D11 WARP."""
import json,shutil
from reno_convert import convert
from pathlib import Path
import re
import subprocess
import sys
import tempfile
from validate_ue_replay import check_shader

ROOT=Path(__file__).resolve().parents[1]

def test(folder,dest,source,dxc):
    profile=json.loads((folder/"profile.json").read_bytes())
    assert profile["id"]=="bulletstormfullclip" and len(profile["shaders"])==4
    dest.mkdir(parents=True,exist_ok=True)
    with tempfile.TemporaryDirectory(dir=ROOT/"build_tmp") as tmp:
        work=Path(tmp)
        subprocess.run(["g++","-std=c++17","-Isrc","tools/test_dx11_upstream.cpp","-o",
            str(work.relative_to(ROOT)/"render.exe"),"-ld3d11","-ld3dcompiler","-ldxguid"],cwd=ROOT,check=True)
        shutil.copy(ROOT/"CameraFilters.asi",work)
        names=[]
        for rule in profile["shaders"]:
            assert rule["stage"]=="ps" and rule["params_register"]==13 and rule["params_space"]==0
            assert re.fullmatch(r"shaders/[a-zA-Z0-9_]+\.cso",rule["file"])
            src=(folder/rule["file"]).with_suffix(".hlsl")
            text=re.sub(r",\s*space0\s*\)",")",src.read_text(encoding="utf8"))
            name=src.name
            (work/name).write_text("#define select(c,x,y) ((c)?(x):(y))\n"+text,encoding="utf8")
            names.append(name)
        game=source/"src/games/bulletstormfullclip"
        shutil.copyfile(game/"swap_chain_proxy_vertex_shader.vs_5_0.hlsl",work/"proxy.vs")
        proxy=work/"proxy.ps"
        rule={"stage":"ps","upstream_sm":"5_0"}
        convert(dxc,game/"swap_chain_proxy_pixel_shader.ps_5_0.hlsl",proxy,rule,profile["settings"],random_field=profile["params"]["present_random"])
        assert rule["params_register"]==13 and rule["params_space"]==0
        proxy.write_text("#define select(c,x,y) ((c)?(x):(y))\n"+re.sub(r",\s*space0\s*\)",")",proxy.read_text(encoding="utf8")),encoding="utf8")
        names.extend(["proxy.vs","proxy.ps"])
        result=subprocess.run([work/"render.exe",*names],cwd=work,text=True,stdout=subprocess.PIPE)
        print(result.stdout.strip())
        result.check_returncode()
        for rule,name in zip(profile["shaders"],names):
            check_shader(work.resolve(),name+".cso","ps")
            (dest/Path(rule["file"]).name).write_bytes((work/(name+".cso")).read_bytes())
        for name in ("proxy.vs.cso","proxy.ps.cso"):
            shutil.copyfile(work/name,dest/name)
        (dest/"readback.txt").write_text(result.stdout,encoding="utf8")
        return result.stdout.strip()

if __name__=="__main__":
    test(*(Path(arg).resolve() for arg in sys.argv[1:]))
