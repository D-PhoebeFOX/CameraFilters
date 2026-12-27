"""A/B replay of profile and shader lookup against an importer snapshot.
No fabricated draw/edge evidence, no game coverage claims.
"""
from reno_trace56 import index_profiles,lookup
from pathlib import Path
import hashlib,json,sys


def measure(root,audit,base):
    checked={(r["game"],r["id"]):r for r in json.loads(audit.read_bytes()) if r["ok"] and r["stage"]=="ps"}
    index=index_profiles(root)
    material={}
    for src in sorted(root.glob("*/profile.json")):
        p=json.loads(src.read_bytes())
        if p["api"]!="d3d12" or p["id"]!=src.parent.name:
            continue
        game=p["id"]
        usable={}
        for r in p["shaders"]:
            if r["stage"]!="ps":
                continue
            key=r["hash"].lower()
            a=checked.get((game,r["id"]))
            path=(src.parent/r["file"]).resolve()
            if (a and a["hash"].lower()==key and src.parent.resolve() in path.parents and
                path.suffix==".cso" and path.is_file() and hashlib.sha256(path.read_bytes()).hexdigest()==a["sha256"]):
                usable[key]=r["id"]
        if len(usable)>=2:
            material[game]=usable
    results=[]
    for game,expected in material.items():
        # Only CRCs are passed into the lookup. Retain real ambiguities instead of using the known folder.
        try:
            match=lookup(index,expected)
        except ValueError:
            match=None
        if match and (match!=game or {key:index[key][match] for key in expected}!=expected):
            raise ValueError("incorrect identification")
        results.append(dict(game=game,programs=len(expected),unique=bool(match)))
    groups=sum(r["unique"] for r in results)
    resolved=sum(r["programs"] for r in results if r["unique"])
    total=sum(r["programs"] for r in results)
    doc=dict(scope="metadata lookup, no gameplay",profiles=len(results),programs=total,
             unique=groups,resolved=resolved,unresolved=total-resolved,results=results)
    base.with_suffix(".json").write_text(json.dumps(doc,indent=2))
    lines=["# beta.56 · 适配准备工作对照","",
           "输入为本地上游快照中至少包含两条通过审计且文件摘要一致的 PS 的 DX12 配置。只给出每组原始 CRC 集合，再用文件夹和程序 ID 核对答案。没有假设这些程序实际一起绘制。","",
           "|工作项|beta.52 接口需调用者提供|beta.56 未自动解决|","|---|---:|---:|",
           f"|选择游戏目录|{len(results)}|{len(results)-groups}|",
           f"|提供不同程序 ID|{total}|{total-resolved}|","",
           "这两列是同一批元数据需要由调用者指定的项目数。原有调用者也可能已有自己的脚本。不能换算为工时、适配成功率或新增可玩游戏数。实际游戏只出现部分哈希时歧义可能增加。","",
           "|配置|受检程序|唯一匹配|","|---|---:|---|"]
    lines.extend(f'|{x["game"]}|{x["programs"]}|{"是" if x["unique"] else "否"}|' for x in results)
    base.with_suffix(".zh.md").write_text("\n".join(lines)+"\n",encoding="utf8")
    print({k:v for k,v in doc.items() if k!="results"})


if __name__=="__main__":
    measure(*(Path(s).resolve() for s in sys.argv[1:]))
