"""Build isolated DX11 candidates. No rule becomes verified through compilation."""
from concurrent.futures import ThreadPoolExecutor
import ctypes as c
import json, re, subprocess, sys, tempfile
from pathlib import Path
from reno_review47 import apply
from reno_events46 import detect
from reno_behavior61 import marker_bindings
from reno_settings45 import enrich, transform
from reno_convert import translate, parameter_slots

def blob(ptr):
    vt=c.cast(ptr,c.POINTER(c.POINTER(c.c_void_p))).contents
    def call(i,ty):
        return c.WINFUNCTYPE(ty,c.c_void_p)(vt[i])(ptr)
    try:
        return c.string_at(call(3,c.c_void_p),call(4,c.c_size_t))
    finally:
        call(2,c.c_ulong)

def compile11(src):
    dll=c.windll.d3dcompiler_47
    out,err=c.c_void_p(),c.c_void_p()
    hr=dll.D3DCompile(src,c.c_size_t(len(src)),None,None,None,b"main",b"ps_5_0",0,0,c.byref(out),c.byref(err))
    msg=blob(err) if err else b""
    if hr<0:
        raise ValueError(msg.decode(errors="replace")[:300])
    data=blob(out)
    asm=c.c_void_p()
    if dll.D3DDisassemble(data,c.c_size_t(len(data)),0,None,c.byref(asm))<0:
        raise ValueError("disassembly failed")
    lines=blob(asm).decode(errors="replace").splitlines()
    return data,[s.strip() for s in lines if re.match(r"\s*dcl_(resource|constantbuffer|sampler|uav|output)",s)]

def prepare(text):
    text=re.sub(r",\s*space0\b","",text)
    pattern=r"cbuffer GameHdrParams\s*:\s*register\(b(\d+)(?:,\s*space\d+)?\)"
    m=re.search(pattern,text)
    slot=-1
    if m:
        used={int(i) for i in re.findall(r"register\s*\(\s*b(\d+)",re.sub(pattern,"",text))}
        slot=next((i for i in [int(m[1]),*range(13,-1,-1)] if i<14 and i not in used),-1)
        if slot<0:
            raise ValueError("no free constant slot")
        text=re.sub(pattern,f"cbuffer GameHdrParams : register(b{slot})",text)
    return "#define select(c,x,y) ((c)?(x):(y))\n"+text,slot

def recover(dxc,file,profile):
    with tempfile.TemporaryDirectory() as temp:
        pp=Path(temp)/"source.i"
        subprocess.run([dxc,"-T","ps_6_0","-HV","2018","-P","-Fi",pp,file],capture_output=True,timeout=60,check=True)
        src=pp.read_text(encoding="utf-8-sig")
    src=re.sub(r"\bcbuffer\s+shader_injection\s*:", "cbuffer CfxInjection :",src)
    settings=profile["settings"][:]
    params=profile["params"]
    clock,random=params.get("present_elapsed_ms"),params.get("present_random")
    fields=set(re.findall(r"\b(?:shader_injection|injectedData)\s*\.\s*(\w+)",src))
    missing=sorted(fields-set(parameter_slots(settings))-{clock,random})
    # Layout for offline analysis only. These slots have no confirmed runtime semantics.
    free=iter(sorted(set(range(44))-{s.get("param_slot") for s in settings}))
    for field in missing:
        slot=next(free,None)
        if slot is None:
            raise ValueError("layout exceeds 256 bytes")
        settings.append(dict(binding=field,param_slot=slot))
    data=translate(src,settings,clock,random)[0]
    return transform(data,settings),{s["binding"]:s["param_slot"] for s in settings if s.get("binding") in missing}

def build(work,source,dxc,dest):
    dest.mkdir(parents=True,exist_ok=True)
    jobs=[]
    mappings={}
    events={}
    reviewed={}
    for f in sorted(work.glob("*/output/Profiles/*/profile.json")):
        p=json.loads(f.read_bytes())
        if p["id"]!=f.parent.name:
            raise ValueError("profile directory mismatch")
        if any(not r["file"] and r.get("upstream_sm")=="5_0" for r in p["shaders"]):
            mappings[p["id"]]=enrich(p,source/"src/games"/p["id"])
        addon=source/"src/games"/p["id"]/"addon.cpp"
        if addon.exists():
            code=addon.read_text(encoding="utf-8-sig",errors="replace")
            shared=addon.parent/"shared.h"
            if shared.exists():
                aliases=re.findall(r"(?m)^\s*#define\s+CUSTOM_RANDOM\s+shader_injection\.(\w+)\s*$",shared.read_text(encoding="utf-8-sig",errors="replace"))
                if len(aliases)==1:
                    code=re.sub(r"\bCUSTOM_RANDOM\b","shader_injection."+aliases[0],code)
            fields=detect(code,p)
            if fields:
                events[p["id"]]=fields
                p["settings"].extend(dict(binding=k,param_slot=v) for k,v in fields.items())
        markers=marker_bindings(code,p["settings"]) if addon.exists() else {}
        additions=apply(addon.parent,p)
        for field,item in markers.items():
            if any(s.get("param_slot")==item["slot"] or s.get("binding")==field for s in p["settings"]):
                continue
            additions[item["capability"]]=item["hash"]
            p["settings"].append(dict(binding=field,param_slot=item["slot"]))
        if additions:
            reviewed[p["id"]]=additions
        jobs.extend((f.parent,p,r) for r in p["shaders"] if r.get("stage")=="ps" and r.get("upstream_sm")=="5_0")
    def one(job):
        folder,p,r=job
        gid=p["id"]
        row=dict(game=gid,id=r["id"],hash=r["hash"],verified=False,group="missing" if not r["file"] else
                 "register" if r["params_space"] or r["params_register"]<0 else "baseline")
        try:
            if not re.fullmatch(r"[\w.-]+",r["id"]) or gid!=folder.name:
                raise ValueError("invalid id")
            if r["file"]:
                path=(folder/r["file"]).with_suffix(".hlsl").resolve()
                if folder.resolve() not in path.parents:
                    raise ValueError("invalid path")
                text=path.read_text(encoding="utf8")
            else:
                game=(source/"src/games"/gid).resolve()
                file=(game/r["upstream_file"]).resolve()
                if game not in file.parents:
                    raise ValueError("invalid source")
                text,row["unresolved"]=recover(dxc,file,p)
            src,row["slot"]=prepare(text)
            data,row["bindings"]=compile11(src.encode())
            out=dest/gid
            out.mkdir(exist_ok=True)
            (out/(r["id"]+".cso")).write_bytes(data)
            row["ok"]=True
        except (ValueError,OSError,subprocess.SubprocessError) as e:
            row.update(ok=False,error=str(e))
        return row
    with ThreadPoolExecutor(max_workers=5) as pool:
        rows=list(pool.map(one,jobs))
    (dest/"review47.json").write_text(json.dumps(reviewed,indent=2),encoding="utf8")
    (dest/"events46.json").write_text(json.dumps(events,indent=2),encoding="utf8")
    (dest/"settings45.json").write_text(json.dumps(mappings,ensure_ascii=False,indent=2),encoding="utf8")
    (dest/"audit.json").write_text(json.dumps(rows,ensure_ascii=False,indent=2),encoding="utf8")
    report(rows,dest)
    for group in ("baseline","register","missing"):
        subset=[r for r in rows if r["group"]==group]
        print(group,len(subset),sum(r["ok"] for r in subset),sum(bool(r.get("unresolved")) for r in subset))

def report(rows,dest):
    lines=["# DX11 PS 5.0 兼容性检查 · beta.49","",
           "仅供离线筛选。成功编译不等于通过游戏验证。含临时参数槽的程序禁止发布。",
           "资源、常量缓冲区、采样器和输出声明见配套 JSON 的 bindings 字段。","",
           "|游戏|编译通过 / 候选|含临时槽|无注入缓冲区|","|---|---:|---:|---:|"]
    for game in sorted({r["game"] for r in rows}):
        group=[r for r in rows if r["game"]==game]
        ok=sum(r["ok"] for r in group)
        pending=sum(bool(r.get("unresolved")) for r in group)
        plain=sum(r.get("slot")==-1 for r in group)
        lines.append(f"|{game}|{ok}/{len(group)}|{pending}|{plain}|")
    (dest/"audit.zh.md").write_text("\n".join(lines)+"\n",encoding="utf8")

if __name__=="__main__":
    build(*map(Path,sys.argv[1:]))
