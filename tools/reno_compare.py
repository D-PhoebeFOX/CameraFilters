"""Compare two complete offline builds of the same RenoDX revision."""
import argparse
import json
from pathlib import Path

LABELS = {"display_peak_default":"显示器峰值","rounded_peak":"峰值取整及默认回退",
          "reference_white_203":"HLG 参考白","empty_present":"空帧回调",
          "elapsed_ms":"逐帧计时","frame_random":"逐帧随机数"}


def load(state):
    meta=json.loads(state.read_bytes())
    report=json.loads((state.parent/meta["report"]).with_name("report.json").read_bytes())
    if meta["commit"]!=report["commit"]:
        raise ValueError("Revision mismatch")
    return meta,{r["id"]:r for r in report["games"]}


def compare(before,after,out):
    old,a=load(before)
    new,b=load(after)
    if old["commit"]!=new["commit"] or a.keys()!=b.keys() or not a:
        raise ValueError("Compare full builds with matching revisions and game IDs")
    added=set(new["catalog"])-set(old["catalog"])
    removed=set(old["catalog"])-set(new["catalog"])
    regressions=[]
    lines=["# RenoDX 离线转换对比","",f"上游提交 {old['commit']}，比较 {len(b)} 个游戏目录。",
           "统计按目录去重，同一游戏可能命中多种回调。编译与事件识别均不能代替游戏内验证。","",
           "|项目|上轮|本轮|","|---|---:|---:|"]
    for label,fn in [("已编译着色器",lambda r:r["compiled"]),
                     ("回调待适配",lambda r:r["custom_callbacks"]=="REVIEW"),
                     ("资源克隆待适配",lambda r:any("资源克隆" in x for x in r["blockers"])),
                     ("存在错误",lambda r:bool(r["errors"]))]:
        lines.append(f"|{label}|{sum(map(fn,a.values()))}|{sum(map(fn,b.values()))}|")
    for event,label in LABELS.items():
        counts=[sum(event in r["mapped_events"] for r in rows.values()) for rows in (a,b)]
        lines.append(f"|{label}|{counts[0]}|{counts[1]}|")
    lines.extend([f"|待验证包|{len(old['catalog'])}|{len(new['catalog'])}|","",
                  "新增待验证包为 "+(", ".join(sorted(added)) or "无"),
                  "","移出待验证包为 "+(", ".join(sorted(removed)) or "无"),"",
                  "## 回调变化与仍需处理的项目",""])
    for gid in sorted(b):
        x,y=a[gid],b[gid]
        gained=set(y["mapped_events"])-set(x["mapped_events"])
        lost=set(x["mapped_events"])-set(y["mapped_events"])
        if lost or y["compiled"]<x["compiled"] or (not x["errors"] and y["errors"]):
            regressions.append(gid)
        if gained or lost:
            delta=", ".join(sign+LABELS.get(k,k) for sign,events in [("+",gained),("-",lost)] for k in sorted(events))
            lines.append(f"- {gid} · {delta} · "+("，".join(y["blockers"]) or "需实机验证"))
    lines.extend(["","## 需排查的回调丢失、编译数下降或新增错误","",", ".join(regressions) or "无"])
    out.write_text("\n".join(lines)+"\n",encoding="utf8")
    return bool(regressions or removed)


if __name__=="__main__":
    parser=argparse.ArgumentParser(description=__doc__)
    for key in ("before","after","out"):
        parser.add_argument(key,type=Path)
    args=parser.parse_args()
    raise SystemExit(compare(args.before,args.after,args.out))
