"""Compare identical upstream program sets before and after behavior import."""
import json,sys
from pathlib import Path
from reno_behavior61 import frame_bindings,marker_bindings
from renodx_importer import parse_resource_rules


def tests():
    src="random::Use(fdw_reason);"+"".join("random::binds.push_back(&shader_injection."+x+");" for x in ("a","b","c"))
    assert frame_bindings(src,[])=={"a":40,"b":41,"c":42}
    assert not frame_bindings(src,[dict(param_slot=42)])
    assert not frame_bindings(src.replace(".b",".a"),[])
    assert not frame_bindings(src+"shader_injection.b=2;",[])
    assert not frame_bindings(src.replace("fdw_reason","other"),[])
    marker="bool f(reshade::api::command_list*){shader_injection.hasLoadedTitleMenu=true;return true;} CustomShaderEntryCallback(0xABCDEF12,f)"
    assert marker_bindings(marker,[])["hasLoadedTitleMenu"]["slot"]==38
    assert not marker_bindings(marker.replace("return true","return false"),[])
    assert not marker_bindings(marker,[dict(param_slot=38)])
    rule="swap_chain_upgrade_targets.push_back({.old_format=r8g8b8a8_unorm,.new_format=r16g16b16a16_float,.use_resource_view_cloning=true,.aspect_ratio=Target::BACK_BUFFER});"
    assert parse_resource_rules(rule)[0]["view_clone_requested"]
    assert parse_resource_rules(rule.replace("true","condition"))[0]["unresolved"]
    assert parse_resource_rules(rule.replace(".aspect_ratio",".resource_tag=1,.aspect_ratio"))[0]["unresolved"]


def report(old,new,dest):
    tests()
    def load(folder):return json.loads((folder/"report.json").read_bytes())
    before,after=load(old),load(new)
    assert before["commit"]==after["commit"]
    rows=[]
    for game in after["games"]:
        gid=game["id"]
        a,b=[json.loads((folder/"Profiles"/gid/"profile.json").read_bytes()) for folder in (old,new)]
        keys=lambda p:sorted((s["stage"],s["hash"],s["id"]) for s in p["shaders"])
        assert keys(a)==keys(b)
        def metrics(p):
            return [len(p["shaders"]),sum(s["status"]=="converted" and s["file"].endswith(".cso") for s in p["shaders"]),
                    len(p["params"]["pending_events"]),sum(bool(r.get("clone_2d")) for r in p["resource_rules"])]
        x,y=metrics(a),metrics(b)
        assert y[1]==game["compiled"]
        rows.append(dict(game=gid,before=x,after=y,review=game["manual_review"]))
    text=["# beta.61 · 同源配置对照","","仅统计本次重导入的配置。编译结果不代表真实游戏适配。","",
          "|游戏|程序数|已编译|待处理事件|克隆候选|仍需审核|","|---|---:|---:|---:|---:|---|"]
    for item in rows:
        a,b=item["before"],item["after"]
        text.append("|"+item["game"]+"|"+str(a[0])+"|"+"|".join(f"{x} → {y}" for x,y in zip(a[1:],b[1:]))+"|"+("是" if item["review"] else "否")+"|")
    dest.with_suffix(".zh.md").write_text("\n".join(text)+"\n",encoding="utf8")
    dest.with_suffix(".json").write_text(json.dumps(dict(commit=after["commit"],rows=rows),indent=2))
    for key in ["before","after"]:
        metrics=[r[key] for r in rows]
        print(key,len(rows),list(map(sum,zip(*metrics))),sum(a==b and not c for a,b,c,d in metrics))


if __name__=="__main__":
    report(*map(Path,sys.argv[1:]))
