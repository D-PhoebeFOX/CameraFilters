"""Build a portable CameraFilters importer bundle from a completed sync."""
import argparse
import hashlib
import json
from pathlib import Path
import re
import zipfile
from reno_sync import verify

ROOT = Path(__file__).resolve().parents[1]


def bundle(work, output):
    state = json.loads((work/"state.json").read_bytes())
    version = re.search(r'#define CFX_VERSION "([^"]+)"', (ROOT/"src/version.h").read_text())[1]
    for entry in state["catalog"].values():
        path = (work/entry["file"]).resolve()
        if work.resolve() not in path.parents or verify(path, entry["commit"]) != entry["sha256"]:
            raise ValueError("Package mismatch")
    report = Path(state["report"])
    snapshot = [Path("state.json"),report,*(Path(e["file"]) for e in state["catalog"].values())]
    if (work/report.with_name("report.json")).is_file():
        snapshot.append(report.with_name("report.json"))
    if (work/"audit.zh.md").is_file():
        snapshot.append(Path("audit.zh.md"))
    if (work/"coverage.zh.md").is_file():
        snapshot.append(Path("coverage.zh.md"))
    if (work/"clone.zh.md").is_file():
        snapshot.append(Path("clone.zh.md"))
    if (work/"compare.zh.md").is_file():
        snapshot.append(Path("compare.zh.md"))
    for report_name in ("dx11.zh.md","dx11.json","dx11-44.zh.md","dx11-44.json","dx11-45.zh.md","dx11-45.json","settings45.json","queue45.zh.md","dx11-46.zh.md","dx11-46.json","events46.json","callbacks46.json","queue46.zh.md","dx11-47.zh.md","dx11-47.json","review47.json","queue47.zh.md","grades47.zh.md","grades47.json","callbacks47.json","dx11-48.zh.md","dx11-48.json","review48.json","queue48.zh.md","grades48.zh.md","grades48.json","callbacks48.json","settings48.json","events48.json"):
        if (work/report_name).is_file():
            snapshot.append(Path(report_name))
    snapshot.extend(sorted(f.relative_to(work) for f in work.glob("beta49-*") if f.suffix in (".json",".md") and f.is_file()))
    snapshot.extend(sorted(f.relative_to(work) for f in work.glob("beta50-*") if f.suffix in (".json",".md") and f.is_file()))
    snapshot.extend(sorted(f.relative_to(work) for f in work.glob("beta51-*") if f.suffix in (".json",".md") and f.is_file()))
    snapshot.extend(sorted(f.relative_to(work) for f in work.glob("beta52-*") if f.suffix in (".json",".md") and f.is_file()))
    snapshot.extend(sorted(f.relative_to(work) for f in work.glob("beta56-*") if f.suffix in (".json",".md") and f.is_file()))
    snapshot.extend(sorted(f.relative_to(work) for f in work.glob("beta61-*") if f.suffix in (".json",".md") and f.is_file()))
    snapshot.extend(sorted(f.relative_to(work) for f in work.glob("beta66-*") if f.suffix in (".json",".md") and f.is_file()))
    snapshot.extend(sorted(f.relative_to(work) for f in work.glob("beta71-*") if f.suffix in (".json",".md") and f.is_file()))
    snapshot.extend(sorted(f.relative_to(work) for f in work.glob("beta76-*") if f.suffix in (".json",".md") and f.is_file()))
    snapshot.extend(sorted(f.relative_to(work) for f in work.glob("beta80-*") if f.suffix in (".json",".md") and f.is_file()))
    snapshot.extend(sorted(f.relative_to(work) for f in work.glob("beta78-*") if f.suffix in (".json",".md") and f.is_file()))
    files = ["tools/test_behavior61.py","tools/test_trace56.py","tools/test_graph52.py","tools/test_graph52.hlsl","tools/test_dx12_chain.cpp","tools/test_chain_vs.hlsl","tools/test_feed50.py","tools/test_events46.py","tools/test_dx11_gray.cpp","src/dx11_events.h","tools/test_settings45.py","tools/test_dx11_candidates.py","tools/test_dx11_auto.cpp","tools/test_dx11_auto.py","tools/test_dx11_upstream.cpp","tools/test_dx11_upstream.py","src/dx11_pair.h","src/dx11_adapter.h","CameraFilters.asi","LICENSE","CREDITS.md","THIRD_PARTY_NOTICES.md",
             "docs/ENDFIELD77.md","docs/GAME_HDR_80.zh.md","docs/GAME_HDR_78.zh.md","docs/GAME_HDR_76.zh.md","docs/GAME_HDR_71.zh.md","docs/GAME_HDR_66.zh.md","docs/GAME_HDR_61.zh.md","docs/GAME_HDR_56.zh.md","docs/GAME_HDR_52.zh.md","docs/GAME_HDR_51.zh.md","docs/GAME_HDR_50.zh.md","docs/GAME_HDR_49.zh.md","docs/GAME_HDR_48.zh.md","docs/GAME_HDR_47.zh.md","docs/GAME_HDR_46.zh.md","docs/GAME_HDR_45.zh.md","docs/GAME_HDR_44.zh.md","docs/GAME_HDR_43.zh.md","docs/GAME_HDR_42.zh.md","docs/CLONE_41.zh.md","docs/CLONE_40.zh.md","docs/GAME_HDR_38.zh.md","docs/GAME_HDR_37.zh.md","docs/GAME_DATABASE_36.zh.md","docs/RENO_SYNC_33.zh.md","docs/RENO_SYNC_31.zh.md","docs/RENO_SYNC_32.zh.md","tools/test_import_delta.py",
             "tools/test_reno_layout79.py","tools/test_reno_sync.py","tools/validate_ue_replay.py","tools/test_validate_ue_replay.py",
             "tools/build_ue_profile.py","tools/ue_match.py"]
    for pattern in ("tools/reno*.py","THIRD_PARTY/RenoDX/**/*","LICENSES/**/*"):
        files.extend(p.relative_to(ROOT).as_posix() for p in ROOT.glob(pattern) if p.is_file())
    files.extend(["docs/CLONE_39.zh.md","docs/STARTUP.zh.md","docs/BETA71_REPORT.zh.md","src/version.h","tools/update_gamehdr.cpp","tools/test_trial48.cpp","tools/test_trial48.py","tools/test_catalog66.py","tools/pilot71.json","tools/test_admit71.py","tools/test_endfield76.py","tools/test_proxy76.py","tools/test_asi76.py","tools/test_update48.py"])
    files.extend(p.relative_to(ROOT).as_posix() for p in (ROOT/"profiles/Pilots").rglob("*") if p.is_file() and p.suffix in (".json",".cso") and p.name!="settings.json")
    for game in ("ue_nte","ue_waves","silverpalace"):
        root = ROOT/"profiles/Profiles"/game
        files.append((root/"profile.json").relative_to(ROOT).as_posix())
        files.extend(f.relative_to(ROOT).as_posix() for f in (root/"shaders").glob("*.cso"))
    output.parent.mkdir(exist_ok=True,parents=True)
    with zipfile.ZipFile(output,"x",zipfile.ZIP_DEFLATED) as z:
        for f in sorted(set(files)):
            z.write(ROOT/f,f)
        for rel in snapshot:
            if rel.is_absolute() or ".." in rel.parts or work.resolve() not in (work/rel).resolve().parents:
                raise ValueError("Invalid snapshot path")
            z.write(work/rel,Path("snapshots")/rel)
        # Developer evidence only. No settings, installable profiles or game content.
        if any((work/n).is_file() for n in ("beta56-cost.json","beta66-dx12.json","beta71-dx12.json")):
            audit=json.loads((work/("beta71-dx12.json" if (work/"beta71-dx12.json").exists() else "beta66-dx12.json" if (work/"beta66-dx12.json").exists() else "beta49-dx12.json")).read_bytes())
            digests={(r["game"],r["id"]):r["sha256"] for r in audit if r["ok"] and r["stage"]=="ps"}
            source=work/report.parent/"Profiles"
            if not source.is_dir() or work.resolve() not in source.resolve().parents:
                raise ValueError("Missing profile snapshot")
            for manifest in sorted(source.glob("*/profile.json")):
                obj=json.loads(manifest.read_bytes())
                if obj.get("api")!="d3d12":
                    continue
                gid=manifest.parent.name
                if gid!=obj["id"] or not re.fullmatch(r"[\w-]+",gid):
                    raise ValueError("Unexpected game ID")
                dest="snapshots/Profiles/"+gid+"/"
                rules=[]
                seen=set()
                for r in obj["shaders"]:
                    if r["stage"]!="ps":
                        continue
                    item={k:r[k] for k in ("id","hash","stage")}
                    item["file"]=""
                    path=(manifest.parent/r["file"]).resolve()
                    digest=digests.get((gid,r["id"]))
                    if digest and manifest.parent.resolve() in path.parents and path.is_file() and path.suffix==".cso":
                        data=path.read_bytes()
                        if hashlib.sha256(data).hexdigest()==digest:
                            item["file"]="shaders/"+digest+".cso"
                            if digest not in seen:
                                z.writestr(dest+item["file"],data)
                                seen.add(digest)
                    rules.append(item)
                z.writestr(dest+"profile.json",json.dumps(dict(id=gid,api="d3d12",status="audit-only",
                    exe_names=obj.get("exe_names",[]),verified=False,shaders=rules)))
                license_file=manifest.parent/"LICENSE"
                if license_file.is_file():
                    z.write(license_file,dest+"LICENSE")
        z.writestr("VERSION.txt",version+"\n"+state["commit"]+"\n")
    with zipfile.ZipFile(output) as z:
        if z.testzip() or any(name.endswith("settings.json") for name in z.namelist()):
            raise ValueError("Archive validation failed")
    print(output,hashlib.sha256(output.read_bytes()).hexdigest())


if __name__=="__main__":
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument("work",type=Path)
    parser.add_argument("output",type=Path)
    args=parser.parse_args()
    bundle(args.work,args.output)
