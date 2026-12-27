"""Compare feedback-v1 with local RenoDX sources. No network or execution of reports."""
from collections import Counter
from pathlib import Path
import argparse, re, json, configparser


def resolve_game(report, root):
    # Treat report text as untrusted. Only the local catalog selects a directory.
    catalog = configparser.ConfigParser(interpolation=None)
    catalog.read(Path(__file__).with_name("native50.ini"), encoding="ascii")
    exe = re.search(r"^exe=([^\r\n]{1,255})$", report, re.M)
    game = catalog["Games"].get(exe[1]) if exe else None
    if not game or not re.fullmatch(r"[a-z0-9_-]+", game):
        raise ValueError("Unknown executable. Specify a local game source folder.")
    reported = re.search(r"^native_candidate=(\S+)", report, re.M)
    if reported and reported[1] not in (game, "none"):
        raise ValueError("Executable and candidate disagree")
    if game in catalog["Markers"] and (not reported or reported[1] != game):
        raise ValueError("Ambiguous executable without marker confirmation")
    folder = (root / game).resolve()
    if folder.parent != root.resolve() or not folder.is_dir():
        raise ValueError("Missing local source: " + game)
    return folder


def quality(report, rows):
    def number(key):
        value = re.search(r"(?:^| )" + key + r"=(\d{1,20})(?=\s|$)", report, re.M)
        return int(value[1]) if value else None
    fields = {key:number(key) for key in ("elapsed_ms","presents","unknown","dropped","created_ps_dropped","rows")}
    warnings = []
    if not rows:
        warnings.append("No native draw rows. Check module state and graphics API.")
    if fields["rows"] is not None and rows != fields["rows"]:
        warnings.append("Truncated or malformed report")
    if any(fields[k] for k in ("dropped","created_ps_dropped","unknown")):
        warnings.append("Incomplete shader coverage")
    if not fields["presents"]:
        warnings.append("No confirmed presentation")
    return dict(**fields, parsed_rows=rows, warnings=warnings)


def analyze(report, folder):
    candidates = {}
    for p in folder.rglob("*.hlsl"):
        m = re.search(r"0x([0-9a-f]{8})(?![0-9a-f])", p.name, re.I)
        if m:
            candidates.setdefault(m[1].upper(), []).append(p.relative_to(folder).as_posix())
    called, created = Counter(), Counter()
    rows = 0
    for line in report.splitlines():
        row = re.fullmatch(r"[0-9a-fA-F]+ (?:draw|indexed|dispatch) ([0-9A-F]{8}) \d+ \d+ \d+ (\d{1,20})", line)
        if row:
            rows += 1
            called[row[1]] += int(row[2])
        row = re.fullmatch(r"created_ps ([0-9A-F]{8}) (\d{1,20})", line)
        if row:
            created[row[1]] += int(row[2])
    total = sum(called.values())
    matched = sum(called[k] for k in called.keys() & candidates.keys())
    return dict(game=folder.name, capture=quality(report, rows),
                matching_calls=matched, draw_dispatch_calls=total,
                recorded_crc_match_fraction=matched/total if total else None,
                observed={k:dict(calls=called[k],files=candidates[k]) for k in sorted(called.keys() & candidates.keys())},
                created_only=sorted((created.keys() & candidates.keys()) - called.keys()),
                unseen=sorted(candidates.keys()-called.keys()-created.keys()),
                top_unknown=Counter({k:v for k,v in called.items() if k not in candidates}).most_common(30),
                caution="CRC matches are leads only. Missing hashes do not prove incompatibility. Check stage, version and output separately.")

if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("report", type=Path)
    parser.add_argument("game_source_dir", type=Path, nargs="?")
    parser.add_argument("--games", type=Path, default=Path(__file__).resolve().parents[1]/"build_tmp/reno28/src/games")
    a = parser.parse_args()
    if a.report.stat().st_size > 4*1024*1024:
        parser.error("Report exceeds 4 MiB")
    report = a.report.read_text(encoding="utf-8-sig")
    try:
        folder = a.game_source_dir or resolve_game(report, a.games)
    except ValueError as error:
        parser.error(str(error))
    if not folder.is_dir():
        parser.error("Missing game source folder")
    result = analyze(report, folder)
    result["executable_version"] = next((v for v in re.findall(r"^exe_version=([0-9.]{1,64})$",report,re.M)), None)
    print(json.dumps(result,indent=2))
