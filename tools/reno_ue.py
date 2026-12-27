"""Build isolated, trace-matched UE Extended packages without editing installed profiles."""
import argparse
import json
from pathlib import Path
import re
import shutil
import tempfile
import zipfile
from validate_ue_replay import check_shader, validate

ROOT = Path(__file__).resolve().parents[1]
PROFILES = ROOT/"profiles/Profiles"


def observations(trace):
    seen = set()
    for stage, filename in (("ps","lutdraw.txt"), ("cs","dispatch.txt")):
        path = trace/filename
        if not path.exists():
            continue
        for line in path.read_text(encoding="utf-8-sig", errors="replace").splitlines():
            m = re.fullmatch(r"crc=([a-fA-F0-9]{8})( groups=\d+,\d+,\d+)? t=\d+",line.strip())
            if m and bool(m[2]) == (stage=="cs"):
                seen.add((stage,"crc32:"+m[1].lower()))
    return seen


def build(spec, trace, dest):
    game = spec["id"]
    version = spec["ue_version"]
    if (not re.fullmatch("ue_[a-z0-9_]+",game) or (PROFILES/game).exists()
            or not re.fullmatch(r"[45](?:\.\d+){0,2}",version)):
        raise ValueError("Invalid game id, built-in profile or invalid UE version")
    for key in ("exe_names","path_hints"):
        values = spec[key]
        if not isinstance(values,list) or not values or not all(
                isinstance(x,str) and len(x.strip()) >= 3 and not set("*?").intersection(x) for x in values):
            raise ValueError(key)
    if not all(x.lower().endswith(".exe") for x in spec["exe_names"]):
        raise ValueError("exe_names")
    seen = observations(trace)
    if not seen:
        raise ValueError("Missing draw/dispatch observations")
    source = PROFILES/"ue_nte"
    profile = json.loads((source/"profile.json").read_bytes())
    cap = profile["capabilities"]
    # Only opt into a game-specific builder family on an exact signature and
    # compatible engine version. Keep NTE display controls, never its identity.
    family = "generic"
    if version.startswith("4") and ("ps","crc32:436ce001") in seen:
        family = "grid"
        source = PROFILES/"ue_waves"
    elif version == "5.4.1" and ("ps","crc32:24132875") in seen:
        family = "silver"
        source = PROFILES/"silverpalace"
    library = json.loads((source/"profile.json").read_bytes())
    profile["upstream"] = library["upstream"]
    rules = []
    for r in library["shaders"]:
        key = r["stage"], r["hash"].lower()
        if not r["enabled"] or key not in seen or r["params_register"] != -1:
            continue
        if r.get("ue_version") and not (version+".").startswith(r["ue_version"]+"."):
            continue
        check_shader(source.resolve(),r["file"],r["stage"])
        rules.append(r)
    if not rules:
        raise ValueError("No exact matches in generic UE library")
    # Never carry a game's swapchain, grid replay, UI hashes or resource rules
    # into a new adapter. Allow only known capture pairs, with explicit opt-in.
    profile.update(id=game,title=spec.get("title",game),exe_names=spec["exe_names"],
                   path_hints=spec["path_hints"],require_ue_paks=True,modules=[],steam_appid="",
                   status="experimental",verified=False,shaders=rules,version="1.0.0",
                   notes="UE trace candidates only. Confirm in game before release.")
    for k in ("replay_crc32","replay_size","replay_grid","ui_graphic_crc32","ui_text_crc32"):
        cap.pop(k,None)
    cap.update(ue_version=version,swapchain_upgrade=False,texture_upgrades=False,
               gpu_lut_replay=False,replay_opt_in=True,probe_pipeline_library=True)
    replay = []
    if spec.get("fp16") is True:
        if family=="grid":
            cap["replay_grid"]=True
            rules.sort(key=lambda r: r["hash"].lower()!="crc32:436ce001")
        for r in rules:
            crc = r["hash"][6:].upper()
            files = [f"shaders/replay_{crc}_{stage}.cso" for stage in ("ps","cs")]
            if family=="grid" and crc!="436CE001":
                files = files[:1]
            if r["stage"]!="ps" or not all((source/f).is_file() for f in files):
                raise ValueError("No tested FP16 replay pair for "+crc)
            r["ue_version"] = version
            replay.extend(files)
        cap["native_lut_clone"] = spec.get("native_lut_clone") is True
        cap.update(replay_crc32=rules[0]["hash"][6:].upper(),replay_size=32,
                   texture_upgrades=True,gpu_lut_replay=True)
    else:
        profile["resource_rules"] = []
    dest.mkdir(parents=True,exist_ok=True)
    output = dest/(game+"-experimental.zip")
    with tempfile.TemporaryDirectory() as tmp:
        folder = Path(tmp)/game
        (folder/"shaders").mkdir(parents=True)
        for name in [r["file"] for r in rules]+replay:
            shutil.copyfile(source/name,folder/name)
        shutil.copyfile(ROOT/"THIRD_PARTY/RenoDX/LICENSE",folder/"LICENSE")
        (folder/"profile.json").write_text(json.dumps(profile,indent=2),encoding="utf8")
        if replay:
            validate(folder)
        with zipfile.ZipFile(output,"x",zipfile.ZIP_DEFLATED) as z:
            for f in folder.rglob("*"):
                if f.is_file():
                    z.write(f,"CameraFilters/Profiles/"+game+"/"+f.relative_to(folder).as_posix())
    matched = {(s["stage"],s["hash"].lower()) for s in rules}
    report = [f"# {game} UE 候选适配包", f"模板 {family}", "", f"命中 {len(matched)} 项，未匹配 {len(seen-matched)} 项。仅供实机验证。",
              "FP16 重放需手动开启。" if replay else "不升级纹理，不启用重放。",""]
    for key in sorted(seen):
        report.append("- "+" ".join(key)+(" 已匹配" if key in matched else " 未匹配"))
    output.with_suffix(".zh.md").write_text("\n".join(report),encoding="utf8")
    return output


if __name__=="__main__":
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument("spec",type=Path)
    p.add_argument("trace",type=Path)
    p.add_argument("--out",type=Path,required=True)
    a=p.parse_args()
    print(build(json.loads(a.spec.read_bytes()),a.trace,a.out))
