"""Build a disabled offline candidate archive from a full, single-revision scan."""
import collections, hashlib, json, re, sys, zipfile
from pathlib import Path


def read(path):
    return json.loads(path.read_bytes())


def key(r):
    return (r["game"],r["id"],r["stage"],r["hash"])


def index(rows):
    result={key(r):r for r in rows}
    if len(rows)!=len(result):
        raise ValueError("Duplicate audit record")
    return result


def checked(root,path,digest):
    path=path.resolve()
    if root.resolve() not in path.parents or path.suffix!=".cso":
        raise ValueError("Invalid bytecode path")
    data=path.read_bytes()
    if hashlib.sha256(data).hexdigest()!=digest:
        raise ValueError("Bytecode mismatch")
    return data


def grade(info,rows,listed):
    if not rows:
        return "无程序"
    if not all(r["ok"] for r in rows):
        return "隔离"
    if len({(r["stage"],r["hash"].lower()) for r in rows})!=len(rows):
        return "哈希冲突"
    if (listed and not info["errors"] and not info["blockers"] and not info["manual_review"]
            and info["custom_callbacks"]!="REVIEW" and info["resource_compatibility"]=="PASS"):
        return "待实测"
    return "需复核"


def build(work,audit,baseline,dest):
    state=read(work/"state.json")
    root=(work/state["report"]).parent
    report=read(root/"report.json")
    if report["commit"]!=state["commit"] or state.get("base"):
        raise ValueError("Full scan required")
    rows=index(read(audit/"dx12.json"))
    old=index(read(baseline))
    common=rows.keys() & old.keys()
    if not common:
        raise ValueError("No comparable programs")
    before=collections.defaultdict(list)
    after=collections.defaultdict(list)
    for k in common:
        before[k[0]].append(old[k]["ok"])
        after[k[0]].append(rows[k]["ok"])
    newly_complete=sorted(g for g in after if all(after[g]) and not all(before[g]))
    regressed=sorted(g for g in after if all(before[g]) and not all(after[g]))
    gains=sum(rows[k]["ok"] and not old[k]["ok"] for k in common)
    lost=sum(old[k]["ok"] and not rows[k]["ok"] for k in common)
    errors=collections.Counter()
    games={}
    hashes={}
    temp=dest.with_suffix(".partial")
    dest.parent.mkdir(parents=True,exist_ok=True)
    with zipfile.ZipFile(temp,"w",zipfile.ZIP_DEFLATED) as z:
        z.write(Path(__file__).resolve().parents[1]/"THIRD_PARTY/RenoDX/LICENSE","LICENSE")
        for info in report["games"]:
            gid=info["id"]
            if not re.fullmatch(r"[\w-]+",gid) or gid in games:
                raise ValueError(gid)
            folder=root/"Profiles"/gid
            if not (folder/"profile.json").exists() and info["errors"] and gid not in state["catalog"]:
                games[gid]=dict(status="导入失败",api="-",first=info["compiled"],total=info["shaders"],
                    passed=0,errors={},blockers=info["blockers"],review=True,import_errors=info["errors"])
                errors["未生成有效配置"]+=info["shaders"]
                continue
            p=read(folder/"profile.json")
            if p["upstream"]["commit"]!=state["commit"] or p["id"]!=gid or info["shaders"]!=len(p["shaders"]):
                raise ValueError(gid)
            group=[rows.pop((gid,s["id"],s["stage"],s["hash"])) for s in p["shaders"]]
            status=grade(info,group,gid in state["catalog"])
            bad=collections.Counter(r["error"] for r in group if not r["ok"])
            errors.update(bad)
            games[gid]=dict(status=status,api=p["api"],first=info["compiled"],total=len(group),
                passed=sum(r["ok"] for r in group),errors=bad,blockers=info["blockers"],
                review=info["manual_review"],import_errors=info["errors"])
            if status not in ("待实测","需复核"):
                continue
            p.update(read(audit/gid/"metadata.json"))
            p.update(enabled=False,verified=False,status="offline",requires_review=True)
            for s,r in zip(p["shaders"],group):
                if not re.fullmatch(r"[\w.-]+",s["id"]) or r["recovered"]!=bool(not s["file"]):
                    raise ValueError(gid)
                base=audit/gid if r["recovered"] else folder
                path=base/(s["id"]+".cso" if r["recovered"] else s["file"])
                data=checked(base,path,r["sha256"])
                s.update(params_register=r["register"],params_space=r["space"],file="shaders/"+s["id"]+".cso",enabled=False,sha256=r["sha256"],status="offline")
                name=gid+"/"+s["file"]
                if name in hashes:
                    raise ValueError(name)
                hashes[name]=r["sha256"]
                z.writestr(name,data)
            z.writestr(gid+"/candidate.json",json.dumps(p,ensure_ascii=False))
        if rows:
            raise ValueError("Orphan audit records")
        counts=collections.Counter(g["status"] for g in games.values())
        stats=dict(commit=state["commit"],games=games,counts=counts,errors=errors,
                   compared=len(common),baseline_size=len(old),newly_complete=newly_complete,regressed=regressed,gained=gains,lost=lost)
        raw=json.dumps(stats,ensure_ascii=False,indent=2)
        z.writestr("index.json",raw)
    with zipfile.ZipFile(temp) as z:
        if z.testzip() or any(hashlib.sha256(z.read(n)).hexdigest()!=h for n,h in hashes.items()):
            raise ValueError("Archive verification failed")
    temp.replace(dest)
    first,passed,total=[sum(g[k] for g in games.values()) for k in ("first","passed","total")]
    lines=["# beta.71 自动移植报告","",f'上游 {state["commit"]}，共 {len(games)} 个配置，首轮编译 {first}，复核后通过 {passed}/{total}。',
        f"与历史审计按游戏、程序、阶段和哈希匹配 {len(common)}/{len(old)} 项，新增通过 {gains}，退步 {lost}。",
        "共同程序全部通过的新增配置 · "+(", ".join(newly_complete) or "无"),
        "共同程序不再全部通过的配置 · "+(", ".join(regressed) or "无"),
        "，".join(f"{k} {v}" for k,v in counts.items()),"","所有候选默认禁用。待实测表示通过静态筛选，不代表游戏内可用。","","## 未通过程序的主要原因",""]
    lines.extend(f"- {n} 项 · {e}" for e,n in errors.most_common(12))
    lines+=["","| 配置 | API | 首轮 | 复核通过 / 总数 | 分级 |","|---|---|---:|---:|---|"]
    lines.extend(f'|{gid}|{g["api"]}|{g["first"]}|{g["passed"]}/{g["total"]}|{g["status"]}|' for gid,g in sorted(games.items()))
    (work/"beta71-report.json").write_text(raw,encoding="utf8")
    (work/"beta71-report.zh.md").write_text("\n".join(lines)+"\n",encoding="utf8")
    print(*lines[2:7],sep="\n")


if __name__=="__main__":
    build(*(Path(x).resolve() for x in sys.argv[1:]))
