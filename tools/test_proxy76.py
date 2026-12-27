from pathlib import Path
import json,subprocess,sys,re
from reno_convert import translate
from reno_dx11_candidates import prepare,compile11

def build(game,root,dxc):
    p=json.loads((root/"candidate.json").read_bytes())
    source=game/"swap_chain_proxy_pixel_shader.ps_5_x.hlsl"
    import tempfile
    with tempfile.TemporaryDirectory() as d:
        pp=Path(d)/"proxy.i"
        subprocess.run([dxc,"-T","ps_6_0","-P","-Fi",pp,source],check=True)
        data=pp.read_text(encoding="utf-8-sig")
    data=re.sub(r"\bcbuffer\s+shader_injection\s*:","cbuffer CfxInjection :",data)
    # This pass is D3D-only. The optional OpenGL vertical flip is always off.
    data=data.replace("shader_injection.custom_flip_uv_y","0.f")
    code=translate(data,p["settings"],encoding_from_setting=p["params"]["encoding_from_setting"])[0]
    src,slot=prepare(code)
    blob,bindings=compile11(src.encode())
    if slot!=13:raise ValueError(slot)
    (root/"proxy.ps.cso").write_bytes(blob)
    print(bindings)

if __name__=="__main__":
    build(*map(Path,sys.argv[1:]))
