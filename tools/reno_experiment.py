"""Offline-only shader database. No runtime profile, activation or promotion."""
import argparse,hashlib,json,re,subprocess,tempfile,zipfile
from pathlib import Path
from reno_audit import audit,reflect
from test_dx11_upstream import test

def signature(dxc,code,rule):
    binding=reflect(dxc,code,rule)
    text=subprocess.check_output([dxc,"-dumpbin",code],timeout=30).decode(errors="replace")
    targets=sorted(set(map(int,re.findall(r"(?mi)^;\s*SV_Target\s+(\d+)\s+\w+\s+\d+\s+TARGET",text))))
    registers=sorted(set(re.findall(r"(?m)^;[^\n]*?\s((?:cb|[stu])\d+(?:,space\d+)?)\s+\d+\s*$",text)))
    return dict(stage=rule["stage"],hash=rule["hash"],binding=binding,registers=registers,
                targets=targets,inputs=rule.get("mapped_fields",[]),resource_links="unverified")

def build(state,dxc,dest,source):
    meta=json.loads(state.read_bytes())
    root=(state.parent/meta["report"]).parent
    report=json.loads((root/"report.json").read_bytes())
    if report["commit"]!=meta["commit"] or (root/"delta.json").exists() and not (root/"Profiles/bulletstormfullclip").exists():
        raise ValueError("Full import required")
    if audit(state,dxc,state.parent/"audit.zh.md"):
        raise ValueError("Candidate audit failed")
    rows={x["id"]:x for x in report["games"]}
    chosen=set(meta["catalog"])
    demo="bulletstormfullclip"
    chosen.add(demo)
    dest.parent.mkdir(exist_ok=True,parents=True)
    index=dict(commit=meta["commit"],schema=1,offline_only=True,profiles={})
    with tempfile.TemporaryDirectory(dir=dest.parent) as tmp:
        tmp=Path(tmp)
        testdir=tmp/"sm5"
        revision=subprocess.check_output(["git","-C",source,"rev-parse","HEAD"],text=True).strip()
        if revision!=meta["commit"] or subprocess.check_output(["git","-C",source,"status","--porcelain","--","src"]):raise ValueError("Upstream revision mismatch")
        sample=test(root/"Profiles"/demo,testdir,source,dxc)
        output=tmp/"trial.zip"
        with zipfile.ZipFile(output,"w",zipfile.ZIP_DEFLATED) as z:
            for gid in sorted(chosen):
                if not re.fullmatch("[a-z0-9_-]+",gid): raise ValueError(gid)
                folder=root/"Profiles"/gid
                p=json.loads((folder/"profile.json").read_bytes())
                row=rows[gid]
                if (p["id"]!=gid or row["errors"] or not p["shaders"] or
                    row["compiled"]!=len(p["shaders"])): raise ValueError(gid)
                if gid!=demo:
                    entry=meta["catalog"][gid]
                    with zipfile.ZipFile(state.parent/entry["file"]) as src:
                        prefix="CameraFilters/Profiles/"+gid+"/"
                        if json.loads(src.read(prefix+"profile.json"))!=p: raise ValueError(gid)
                        for rule in p["shaders"]:
                            if src.read(prefix+rule["file"])!=(folder/rule["file"]).read_bytes():raise ValueError(gid)
                game=dict(verified=False,settings=p["settings"],resources=p["resource_rules"],
                          blockers=row["blockers"],programs=[],proxy_required=row["proxy_shaders"])
                index["profiles"][gid]=game
                for rule in p["shaders"]:
                    if not re.fullmatch(r"shaders/[\w.\-]+\.cso",rule["file"]) or not rule["enabled"]:
                        raise ValueError(rule["file"])
                    code=folder/rule["file"]
                    info=signature(dxc,code,rule)
                    for backend,path in [("dx12",code)]+([("dx11",testdir/code.name)] if gid==demo else []):
                        name=gid+"/"+backend+"/"+path.name
                        raw=path.read_bytes()
                        z.writestr(name,raw)
                        info[backend]=dict(path=name,sha256=hashlib.sha256(raw).hexdigest())
                    game["programs"].append(info)
                if gid==demo:
                    for name in ("proxy.vs.cso","proxy.ps.cso"):
                        z.write(testdir/name,gid+"/dx11/"+name)
                    game["limitations"]=["ignore_size narrowed to aspect", "256x16 rule unresolved","no game capture"]
                    game["probe"]=dict(hash="crc32:e70dcc4c",backend="dx11",result=sample)
            z.writestr("index.json",json.dumps(index,ensure_ascii=False,indent=2))
            z.write(Path(__file__).resolve().parents[1]/"THIRD_PARTY/RenoDX/LICENSE","LICENSE")
        with zipfile.ZipFile(output) as z:
            if z.testzip() or len(set(z.namelist()))!=len(z.namelist()): raise ValueError("archive")
        output.replace(dest)
    lines=["# 游戏适配离线检查","",meta["commit"],"",
           "候选仅表示可继续离线测试。编译、反射与合成绘制均不证明实机命中。试验库不由 ASI 加载。",
           "", "Bulletstorm · DX11 WARP 视频着色器 · "+sample,"",
           "| 游戏 | 编译 | 克隆规则候选/总数 | 自定义代理 | 结果 |","|---|---:|---:|---|---|"]
    for gid,row in sorted(rows.items()):
        status="隔离" if row["errors"] else "视频绘制通过，未实机验证" if gid==demo else "待实测" if gid in chosen else "待适配"
        lines.append(f'| {gid} | {row["compiled"]}/{row["shaders"]} | {row["clone_candidates"]}/{row["resource_rules"]} | {"需要" if row["proxy_shaders"] else "未识别"} | {status} |')
    lines+=["","## 着色器与管线绑定要求","","按编译产物反射。实际资源对应关系须通过游戏绘制确认。",""]
    for gid,game in index["profiles"].items():
        for item in game["programs"]:
            lines.append(f'- {gid} · {item["hash"]} · {item["stage"]} · {", ".join(item["registers"])} · RTV {item["targets"]}')
    (state.parent/"coverage.zh.md").write_text("\n".join(lines)+"\n",encoding="utf8")
    print(dest,len(chosen),"offline profiles")

if __name__=="__main__":
    ap=argparse.ArgumentParser()
    for name in ("state","dxc","dest","source"):ap.add_argument(name,type=Path)
    a=ap.parse_args()
    build(a.state.resolve(),a.dxc.resolve(),a.dest.resolve(),a.source.resolve())
