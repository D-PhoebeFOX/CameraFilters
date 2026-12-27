"""Prepare an explicit local QA ZIP or promote the tested package offline."""
import argparse
import hashlib
import json
from pathlib import Path
import re
import zipfile
from reno_sync import verify

CHECKS = ("dx12_replacement_draws", "hdr_output", "parameter_response",
          "ui_and_subtitles", "toggle_restore", "scene_changes", "performance")


def prepare(state, game, exe, dest, review=None):
    if not re.fullmatch(r"[\w.-]+",game) or not re.fullmatch(r"[\w .()-]+\.exe",exe,re.I):
        raise ValueError("Expected game ID and exact executable basename")
    item = json.loads(state.read_bytes())["catalog"][game]
    source = state.parent/item["file"]
    if (source.name != game+"-test.zip" or verify(source,item["commit"]) != item["sha256"]):
        raise ValueError("Catalog mismatch")
    identity = {"game":game,"exe":exe,"commit":item["commit"],"sha256":item["sha256"]}
    if review is not None:
        evidence = json.loads(review.read_bytes())
        if (any(evidence.get(k) != v for k,v in identity.items()) or
                any(evidence.get(k) is not True for k in CHECKS) or
                not str(evidence.get("game_build") or "").strip() or
                not str(evidence.get("test_notes") or "").strip()):
            raise ValueError("Review incomplete or not for this build")
    dest.mkdir(parents=True,exist_ok=True)
    tag = game+"-"+item["commit"][:12]+"-"+item["sha256"][:8]
    output = dest/(tag+("-release.zip" if review else "-qa.zip"))
    name = f"CameraFilters/Profiles/{game}/profile.json"
    with zipfile.ZipFile(source) as z:
        p = json.loads(z.read(name))
        c = p["capabilities"]
        if p["resource_rules"] or any(c.get(k) for k in (
                "requires_reshade_callbacks","use_resource_cloning","force_pipeline_cloning","texture_upgrades")):
            raise ValueError("Manual port required")
        p.update(status="stable" if review else "qa-local", verified=bool(review),
                 exe_names=[exe], api="d3d12", version=item["commit"][:12],
                 notes="CameraFilters beta.33+ / "+("Reviewed" if review else "Local QA only"))
        with zipfile.ZipFile(output,"x",zipfile.ZIP_DEFLATED) as result:
            for entry in z.namelist():
                result.writestr(entry,json.dumps(p,indent=2) if entry==name else z.read(entry))
    if review is None:
        template = dict(identity,game_build="",test_notes="",**dict.fromkeys(CHECKS,False))
        with (dest/(tag+"-review.json")).open("x",encoding="utf8") as file:
            json.dump(template,file,indent=2)
    print(output,hashlib.sha256(output.read_bytes()).hexdigest())
    return output


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("state",type=Path)
    parser.add_argument("game")
    parser.add_argument("exe")
    parser.add_argument("--out",type=Path,required=True)
    parser.add_argument("--review",type=Path,help="Completed real-game QA record for local release ZIP")
    args = parser.parse_args()
    prepare(args.state,args.game,args.exe,args.out,args.review)
