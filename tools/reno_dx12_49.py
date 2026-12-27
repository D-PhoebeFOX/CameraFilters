"""Recompile recoverable DX12 programs. Report static stage hints, never infer live execution order."""
import collections, hashlib, json, re, subprocess, sys
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
from reno_convert import convert
from reno_output71 import extend
from reno_recover66 import recover_random
from reno_behavior61 import settings_with_events
from reno_settings45 import enrich, transform
from reno_review47 import apply
from reno_audit import reflect


def role(name):
    for label,pattern in [("UI",r"(^|[/_.-])(ui|hud|subtitle|slate|widget)"),
                          ("LUT",r"lut|colorgrading"),
                          ("色调映射",r"tone.?map|toner"),
                          ("输出",r"output|present|final|rec2020|swapchain|pqencode"),
                          ("后处理",r"bloom|fxaa|smaa|sharpen|motionblur|grain|dof|vignette")]:
        if re.search(pattern,name,re.I):
            return label
    return "未知"


def build(work,source,dxc,dest):
    jobs=[]
    dest.mkdir(parents=True,exist_ok=True)
    for f in sorted(work.glob("*/output/Profiles/*/profile.json")):
        p=json.loads(f.read_bytes())
        gid=p["id"]
        if gid!=f.parent.name or not re.fullmatch(r"[\w-]+",gid):
            raise ValueError(gid)
        game=source/"src/games"/gid
        field=recover_random((game/"addon.cpp").read_text(encoding="utf-8-sig",errors="replace"),p)
        if field:
            p["params"]["present_random"]=field
            p["capabilities"]["present_random"]=True
        extras=enrich(p,game)
        if gid in ("atelierryzadx","masseffectle"):
            extras+=apply(game,p).get("settings",[])
        extend((game/"addon.cpp").read_text(encoding="utf-8-sig",errors="replace"),p)
        (dest/gid).mkdir(exist_ok=True)
        (dest/gid/"extra.json").write_text(json.dumps(extras,indent=2),encoding="utf8")
        (dest/gid/"metadata.json").write_text(json.dumps(dict(settings=p["settings"],params=p["params"],
            capabilities=p["capabilities"],random_recovery=field),ensure_ascii=False),encoding="utf8")
        jobs.extend((f.parent,game,p,r) for r in p["shaders"])

    def one(job):
        folder,game,p,r=job
        gid=p["id"]
        row=dict(game=gid,id=r["id"],stage=r["stage"],hash=r["hash"],verified=False,
                 role=role(r["upstream_file"]),recovered=not r["file"],ok=False)
        try:
            if r["stage"] not in ("ps","cs") or not re.fullmatch(r"[\w.-]+",r["id"]):
                raise ValueError("unsupported stage or id")
            if r["file"]:
                path=(folder/r["file"]).resolve()
                if folder.resolve() not in path.parents:
                    raise ValueError("invalid asset")
            else:
                src=(game/r["upstream_file"]).resolve()
                if game.resolve() not in src.parents:
                    raise ValueError("invalid upstream path")
                hlsl=dest/gid/(r["id"]+".hlsl")
                params=p["params"]
                convert(dxc,src,hlsl,r,settings_with_events(p),params.get("present_elapsed_ms"),params.get("present_random"),params.get("encoding_from_setting",False))
                hlsl.write_text(transform(hlsl.read_text(encoding="utf8"),p["settings"]),encoding="utf8")
                path=hlsl.with_suffix(".cso")
                model=r["auto_model"]
                flags=["-enable-16bit-types"] if model[3:]>="6_2" else []
                subprocess.run([dxc,"-T",model,"-HV","2018","-E","main",*flags,"-Fo",path,hlsl],
                               capture_output=True,timeout=90,check=True)
            binding=reflect(dxc,path,r)
            row.update(file=path.name,ok=True,abi=binding,register=r["params_register"],space=r["params_space"],
                       sha256=hashlib.sha256(path.read_bytes()).hexdigest())
        except (OSError,ValueError,subprocess.SubprocessError) as e:
            row["error"]=str(e)[:180] if isinstance(e,ValueError) else type(e).__name__
        return row

    with ThreadPoolExecutor(max_workers=5) as pool:
        rows=list(pool.map(one,jobs))
    (dest/"dx12.json").write_text(json.dumps(rows,ensure_ascii=False,indent=2),encoding="utf8")
    groups=collections.defaultdict(list)
    for r in rows:
        groups[r["game"]].append(r)
    lines=["# beta.71 · DX12 离线管线分析","","按源文件名推测功能，未确认实际执行顺序和资源依赖。通过项已检查编译产物和参数绑定。未进行游戏验证。","",
           "|配置|通过 / 总数|新增通过|候选功能及数量|","|---|---:|---:|---|"]
    for gid,group in sorted(groups.items()):
        counts=collections.Counter(r["role"] for r in group if r["ok"])
        new=sum(r["ok"] and r["recovered"] for r in group)
        lines.append(f"|{gid}|{sum(counts.values())}/{len(group)}|{new}|"+", ".join(f"{k} {v}" for k,v in counts.items())+"|")
    (dest/"dx12.zh.md").write_text("\n".join(lines)+"\n",encoding="utf8")
    print(len(groups),len(rows),collections.Counter((r["stage"],r["recovered"],r["ok"]) for r in rows))


if __name__=="__main__":
    build(*(Path(x).resolve() for x in sys.argv[1:]))
