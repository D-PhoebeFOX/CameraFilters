"""Summarize observed DX11 calls without granting profile verification."""
import json,sys
from pathlib import Path
from reno_probe76 import evidence

def summarize(folder,log,dest):
    p=json.loads((folder/"candidate.json").read_bytes())
    shaders={s["hash"]:s for s in p["shaders"]}
    if len(shaders)!=len(p["shaders"]):
        raise ValueError("Ambiguous hashes")
    info=evidence(log,shaders)
    names={12:"DrawIndexed",13:"Draw",20:"DrawIndexedInstanced",21:"DrawInstanced",
           38:"DrawAuto",39:"DrawIndexedInstancedIndirect",40:"DrawInstancedIndirect"}
    lines=["# DX11 实机采样 · "+p["id"],"",
           f'创建 {len(info["created"])}，绘制 {len(info["draws"])}，延迟绑定 {len(info["deferred_bindings"])}。仅观察原始着色器。',"",
           "|程序|首次记录帧|RTV 格式编号|绘制方式|","|---|---:|---:|---|"]
    for h in info["created"]:
        row=info["draws"].get(h,{})
        slots=info["draw_slots"].get(h,[])
        lines.append("|{}|{}|{}|{}|".format(shaders[h]["upstream_file"],row.get("frame","-"),row.get("rtv","-"),
             ", ".join(names.get(x,"未知") for x in slots) or "未观察到"))
    groups={}
    for h,r in shaders.items():
        group=r["upstream_file"].split("/")[0]
        entry=groups.setdefault(group,dict(total=0,created=0,drawn=0))
        entry["total"]+=1
        entry["created"]+=int(h in info["created"])
        entry["drawn"]+=int(h in info["draws"])
    info["groups"]=groups
    lines+=["","|上游目录|程序|创建|绘制|","|---|---:|---:|---:|"]
    lines.extend("|{}|{}|{}|{}|".format(k,v["total"],v["created"],v["drawn"]) for k,v in sorted(groups.items()))
    dest.write_text("\n".join(lines)+"\n",encoding="utf8")
    dest.with_suffix(".json").write_text(json.dumps(info,indent=2))

if __name__=="__main__":
    summarize(*map(Path,sys.argv[1:]))
