"""Build the end-user OptiScaler archive. No developer tools or game folders."""
import argparse
from pathlib import Path
import re
import tempfile
import zipfile
from reno_database import ROOT,build


def package(output,releases=(),pilots=()):
    version=re.search(r'#define CFX_VERSION "([^"]+)"',(ROOT/"src/version.h").read_text()).group(1)
    asi=ROOT/"CameraFilters.asi"
    if version.encode() not in asi.read_bytes():
        raise ValueError("Rebuild CameraFilters.asi first")
    files=["LICENSE","CONTRIBUTORS.md","PRIVACY.md","CREDITS.md","THIRD_PARTY_NOTICES.md","docs/GAME_DATABASE_36.zh.md","docs/CLONE_39.zh.md","docs/STARTUP.zh.md","docs/ENDFIELD77.md","docs/GAME_HDR_80_1.zh.md","docs/GAME_HDR_80.zh.md","docs/GAME_HDR_78.zh.md","docs/GAME_HDR_76.zh.md","docs/GAME_HDR_71.zh.md","docs/GAME_HDR_66.zh.md","docs/GAME_HDR_61.zh.md","docs/GAME_HDR_56.zh.md","docs/GAME_HDR_52.zh.md","docs/GAME_HDR_51.zh.md","docs/GAME_HDR_50.zh.md","docs/GAME_HDR_49.zh.md","docs/GAME_HDR_48.zh.md","docs/GAME_HDR_47.zh.md","docs/GAME_HDR_46.zh.md","docs/GAME_HDR_45.zh.md","docs/GAME_HDR_44.zh.md","docs/GAME_HDR_43.zh.md","docs/GAME_HDR_42.zh.md","docs/CLONE_41.zh.md","docs/CLONE_40.zh.md","docs/GAME_HDR_38.zh.md","docs/GAME_HDR_37.zh.md"]
    if version.startswith(("5.0.", "5.1.")):
        files = [p for p in files if not p.startswith("docs/")]
    for pattern in ("LICENSES/**/*","THIRD_PARTY/RenoDX/**/*"):
        files.extend(p.relative_to(ROOT).as_posix() for p in ROOT.glob(pattern) if p.is_file())
    output.parent.mkdir(parents=True,exist_ok=True)
    with tempfile.TemporaryDirectory(dir=output.parent) as tmp:
        database=Path(tmp)/"GameHDR.cfpak"
        archive=Path(tmp)/"runtime.zip"
        index=build(database,releases,pilots=pilots)
        with zipfile.ZipFile(archive,"x",zipfile.ZIP_DEFLATED) as z:
            z.write(asi,asi.name)
            if (ROOT/"compat.json").is_file():
                z.write(ROOT/"compat.json","compat.json")
            z.write(database,"CameraFilters/GameHDR.cfpak")
            for f in sorted(files):
                z.write(ROOT/f,"CameraFilters/"+f)
            for release in releases:
                with zipfile.ZipFile(release) as src:
                    for path in src.namelist():
                        if path.endswith("/LICENSE"):
                            z.writestr("CameraFilters/LICENSES/"+path.split("/")[-2]+".txt",src.read(path))
        with zipfile.ZipFile(archive) as z:
            if z.testzip() or any("Profiles/" in n or n.endswith("settings.json") for n in z.namelist()):
                raise ValueError("Unexpected runtime contents")
        archive.replace(output)
        print(version,[entry["id"] for entry in index],output)


if __name__=="__main__":
    ap=argparse.ArgumentParser(description=__doc__)
    ap.add_argument("output",type=Path)
    ap.add_argument("--release",type=Path,action="append",default=[])
    ap.add_argument("--reviewed-dir",type=Path,help="Merge reviewed release archives in this directory")
    ap.add_argument("--pilot",type=Path,action="append",default=[])
    ap.add_argument("--grades",type=Path)
    args=ap.parse_args()
    if args.reviewed_dir:
        if not args.reviewed_dir.is_dir():
            ap.error("Reviewed directory does not exist")
        args.release.extend(sorted(args.reviewed_dir.glob("*.zip")))
    if args.grades:
        if args.pilot or args.release:
            ap.error("Automatic admission cannot mix with manual inputs")
        from reno_admit71 import auto,digest
        pilots,evidence=auto(args.grades)
        args.output.parent.mkdir(exist_ok=True,parents=True)
        with tempfile.TemporaryDirectory(dir=args.output.resolve().parent) as d:
            tmp=Path(d)/"runtime.zip"
            package(tmp,pilots=pilots)
            with zipfile.ZipFile(tmp) as z:
                if digest(z.read("CameraFilters.asi"))!=evidence["asi_sha256"]:
                    raise ValueError("ASI changed while packaging")
            tmp.replace(args.output)
        import json
        args.output.with_suffix(".admission.json").write_text(json.dumps(evidence,indent=2),encoding="utf8")
    else:
        package(args.output,args.release,args.pilot)
