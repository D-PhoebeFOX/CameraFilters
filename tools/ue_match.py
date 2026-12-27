"""Match recorded PS LUT draws and CS dispatches to an isolated RenoDX UE library."""
import argparse
import collections
import json
from pathlib import Path
import re
from validate_ue_replay import check_shader


def match(library, draws, dispatches):
    manifest = json.loads((library / "library.json").read_text(encoding="utf8"))
    index = {}
    for rule in manifest["shaders"]:
        key = (rule["stage"], rule["hash"].lower())
        if key in index:
            raise ValueError(f"Ambiguous rule {key}")
        check_shader(library.resolve(), rule["file"], rule["stage"])
        index[key] = rule
    report = []
    for stage, trace in (("ps", draws), ("cs", dispatches)):
        if not trace:
            continue
        counts = collections.Counter()
        for line in trace.read_text(encoding="utf-8-sig", errors="replace").splitlines():
            m = re.fullmatch(r"crc=([a-fA-F0-9]{8})(?: groups=(\d+,\d+,\d+))? t=\d+", line.strip())
            if not m or bool(m[2]) != (stage == "cs"):
                continue
            counts[("crc32:" + m[1].lower(), m[2])] += 1
        for (crc, groups), count in counts.most_common():
            rule = index.get((stage, crc))
            report.append(dict(stage=stage, hash=crc, groups=groups, count=count,
                               candidate=rule["file"] if rule else None))
    return dict(commit=manifest.get("commit"), verified=False, observations=report)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("library", type=Path)
    parser.add_argument("--draws", type=Path)
    parser.add_argument("--dispatches", type=Path)
    parser.add_argument("--out", required=True, type=Path)
    args = parser.parse_args()
    result = match(args.library, args.draws, args.dispatches)
    with args.out.open("x", encoding="utf8") as f:
        json.dump(result, f, indent=2)
    raise SystemExit(0 if any(r["candidate"] for r in result["observations"]) else 1)
