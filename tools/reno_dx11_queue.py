"""Generate a conservative DX11 triage list, never mark a candidate verified."""
import json, sys
from collections import Counter, defaultdict
from pathlib import Path


def classify(work, dest):
    rows=json.loads((dest/"audit.json").read_bytes())
    event_file=dest/"events46.json"
    events=json.loads(event_file.read_bytes()) if event_file.exists() else {}
    by_game=defaultdict(list)
    fields=Counter()
    for r in rows:
        by_game[r["game"]].append(r)
        fields.update(r.get("unresolved",{}).keys())
    lines=["# beta.49 · DX11 验证队列","",
           "仅用于安排验证顺序。配置中的 API 可能来自 DX12 导入默认值。PS 5.0 不能证明游戏实际使用 DX11。",
           "先确认真实 API、EXE 和绘制哈希，再核对资源、回调及 HDR 输出。任何一项未验证均不进入玩家库。",""]
    candidates=[]
    for f in sorted(work.glob("*/output/Profiles/*/profile.json")):
        p=json.loads(f.read_bytes())
        group=by_game.get(p["id"])
        if not group:
            continue
        flags=[]
        cap=p["capabilities"]
        if events.get(p["id"]):
            flags.append("动态槽位及输出模式")
        if any(not r["ok"] or r.get("unresolved") for r in group):
            flags.append("参数或编译")
        if any(sum(b.startswith("dcl_output o") for b in r.get("bindings",[]))>1 for r in group):
            flags.append("多目标格式与数量")
        if all(r.get("slot")==-1 for r in group):
            flags.append("无注入参数")
        if len(group)!=len(p["shaders"]):
            flags.append("其他阶段或模型")
        if not p.get("exe_names"):
            flags.append("进程名")
        if cap.get("requires_reshade_callbacks") or p["params"].get("pending_events"):
            flags.append("额外回调")
        if cap.get("force_pipeline_cloning"):
            flags.append("管线克隆")
        if cap.get("texture_upgrades") or cap.get("use_resource_cloning") or p.get("resource_rules"):
            flags.append("资源升级")
        if cap.get("swapchain_upgrade"):
            flags.append("交换链")
        if cap.get("present_random") or cap.get("present_elapsed_ms"):
            flags.append("帧参数")
        if any(not any("resource_texture2d " in b for b in r.get("bindings",[])) for r in group):
            flags.append("非标准输入")
        candidates.append((len(flags),len(group),p["id"],flags))
    candidates.sort()
    lines+=["|配置|PS 数量|额外核查项|","|---|---:|---|"]
    for _,n,g,flags in candidates:
        lines.append(f"|{g}|{n}|{'、'.join(flags) or '基础验证'}|")
    lines+=["","## 未映射字段与涉及程序数",""]
    lines.extend(f"- {key} · {n}" for key,n in fields.most_common())
    (dest/"queue.zh.md").write_text("\n".join(lines)+"\n",encoding="utf8")
    print("programs",len(rows),"pending",sum(bool(r.get("unresolved")) for r in rows),
          "fields",len(fields),"games",len(candidates),"no extra flags",sum(not r[0] for r in candidates))


if __name__=="__main__":
    classify(*map(Path,sys.argv[1:]))
