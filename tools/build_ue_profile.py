"""Build UE display profiles from the bundled generic RenoDX LUT library."""
import json
from pathlib import Path
import shutil
import sys
from validate_ue_replay import check_shader

profiles = Path(__file__).resolve().parents[1] / "profiles/Profiles"


def build(spec):
    base = profiles / "silverpalace"
    source = json.loads((base / "profile.json").read_text(encoding="utf8"))
    display = json.loads((profiles / "ue_waves/profile.json").read_text(encoding="utf8"))
    game = spec["id"]
    if not game.startswith("ue_") or not game.replace("_","").isalnum() or game in ("ue_waves", "ue_nte"):
        raise ValueError("Invalid profile id")
    if spec["ue_version"] not in ("4", "5") or not spec["exe_names"] or not spec["path_hints"]:
        raise ValueError("Incomplete game detection")
    folder = profiles / game
    if folder.exists(): raise FileExistsError(folder)
    rules = []
    seen = set()
    for rule in source["shaders"]:
        if not rule.get("upstream_file","").startswith("lutbuilders/sm6/"):
            continue
        if not rule["enabled"] or rule["status"] != "converted":
            continue
        key = rule["stage"], rule["hash"].lower()
        if key in seen or "24132875" in key[1]:
            raise ValueError(key)
        seen.add(key)
        check_shader(base.resolve(), rule["file"], rule["stage"])
        rules.append(rule)
    if not rules:
        raise ValueError("No compatible SM6 rules")
    display.update(id=game, title=spec["title"], exe_names=spec["exe_names"],
                   path_hints=spec["path_hints"], upstream=source["upstream"], shaders=rules,
                   notes="Generic UE SM6 candidates only. Exact shader matches required. No volume upgrade or replay.")
    # The display defaults are shared, but Waves replay and resource rules are not.
    display["resource_rules"] = []
    cap = display["capabilities"]
    cap.update(texture_upgrades=False,gpu_lut_replay=False,swapchain_upgrade=False)
    for field in ("replay_size","replay_grid","replay_crc32","replay_opt_in"):
        cap.pop(field,None)
    display["capabilities"]["ue_version"] = spec["ue_version"]
    display["capabilities"]["probe_pipeline_library"] = spec.get("probe_pipeline_library",False)
    (folder/"shaders").mkdir(parents=True,exist_ok=True)
    for r in rules:
        shutil.copyfile(base/r["file"],folder/r["file"])
    shutil.copyfile(profiles.parents[1]/"THIRD_PARTY/RenoDX/LICENSE",folder/"LICENSE")
    (folder/"profile.json").write_text(json.dumps(display,indent=2)+"\n",encoding="utf8")
    print(game,len(rules),"rules")


if __name__ == "__main__":
    build(json.loads(Path(sys.argv[1]).read_text(encoding="utf-8-sig")))
