"""Compare feedback-v1 with local RenoDX sources. No network or execution of reports."""
from collections import Counter
from pathlib import Path
import argparse, re, json

def analyze(report, folder):
    candidates = {}
    for p in folder.rglob("*.hlsl"):
        m = re.search(r"0x([0-9a-f]{8})(?![0-9a-f])", p.name, re.I)
        if m:
            candidates.setdefault(m[1].upper(), []).append(p.relative_to(folder).as_posix())
    called, created = Counter(), Counter()
    for line in report.splitlines():
        row = re.fullmatch(r"[0-9a-fA-F]+ (?:draw|indexed|dispatch) ([0-9A-F]{8}) \d+ \d+ \d+ (\d{1,20})", line)
        if row:
            called[row[1]] += int(row[2])
        row = re.fullmatch(r"created_ps ([0-9A-F]{8}) (\d{1,20})", line)
        if row:
            created[row[1]] += int(row[2])
    return dict(draw_dispatch_calls=sum(called.values()),
                observed={k:dict(calls=called[k],files=candidates[k]) for k in sorted(called.keys() & candidates.keys())},
                created_only=sorted((created.keys() & candidates.keys()) - called.keys()),
                unseen=sorted(candidates.keys()-called.keys()-created.keys()),
                top_unknown=Counter({k:v for k,v in called.items() if k not in candidates}).most_common(30),
                caution="CRC matches are leads only. Missing hashes do not prove incompatibility. Check stage, version and output separately.")

if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("report", type=Path)
    parser.add_argument("game_source_dir", type=Path)
    a = parser.parse_args()
    if not a.game_source_dir.is_dir() or a.report.stat().st_size > 4*1024*1024:
        parser.error("Expected a game source folder and a report up to 4 MiB")
    print(json.dumps(analyze(a.report.read_text(encoding="utf-8-sig"),a.game_source_dir),indent=2))
