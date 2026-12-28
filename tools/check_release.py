"""Check public documentation and, optionally, a staged Windows release ZIP."""
import argparse
import configparser
import hashlib
import json
from pathlib import Path, PurePosixPath
import re
from zipfile import ZipFile

ROOT = Path(__file__).resolve().parents[1]


def require(condition, message):
    if not condition:
        raise ValueError(message)


def check_docs():
    header = (ROOT / "src/version.h").read_text(encoding="utf-8")
    version = re.search(r'#define CFX_VERSION "([^"]+)"', header)[1]
    require(f'#define CFX_VERSION_TAG "v{version}"' in header, "Version tag mismatch")
    for path in [*ROOT.glob("*.md"), ROOT / "LICENSES/README.md",
                 ROOT / "docs/GAME_HDR_5.0.0.md", ROOT / "docs/GAMES_5.0.0.md"]:
        text = path.read_text(encoding="utf-8")
        for target in re.findall(r"\]\(([^)\s]+)\)", text):
            target = target.split("#")[0]
            if not target or target.startswith(("https://", "http://", "mailto:")):
                continue
            link = (path.parent / target).resolve()
            require(link.is_relative_to(ROOT) and link.exists(), f"{path.name}: broken link {target}")
        if path.parent == ROOT and path.name in {"README.md", "README.zh-CN.md"}:
            require(version in text and "D-PhoebeFOX" in text and "[MITNC-1.1](LICENSES/MITNC-1.1-legacy.txt)" in text, f"Stale metadata in {path.name}")
    require("LicenseRef-CameraFilters-BY-NC-1.0" in (ROOT / "LICENSE").read_text(encoding="utf-8"), "Check license metadata")
    compat = json.loads((ROOT / "compat.json").read_text(encoding="utf-8"))
    require(compat.get("component") == "cameraFilters" and compat.get("layoutSchema") == 2
            and isinstance(compat.get("minLauncherVersion"), str) and bool(compat["minLauncherVersion"]),
            "Check compat.json metadata")
    return version


def check_zip(path, version):
    prefix = "CameraFilters/Native82/"
    with ZipFile(path) as z:
        names = z.namelist()
        require(len({n.casefold() for n in names}) == len(names), "Duplicate paths")
        for n in names:
            require(not n.startswith("/") and ".." not in PurePosixPath(n).parts
                    and "\\" not in n and ":" not in n, f"Unsafe path {n}")
            require(not n.lower().endswith((".flag", ".log", ".dmp", ".key", ".pfx", ".p12"))
                    and not n.lower().startswith("camerafilters-feedback-")
                    and PurePosixPath(n).name.lower() not in {"camerafilters.ini", "reshade.ini"},
                    f"Local state in archive: {n}")
        require(z.testzip() is None, "Corrupt archive")
        require(version.encode() in z.read("CameraFilters.asi"), "ASI version mismatch")
        require(z.read("compat.json").replace(b"\r\n", b"\n")
                == (ROOT / "compat.json").read_bytes().replace(b"\r\n", b"\n"), "Stale compat.json")
        require(z.getinfo("CameraFilters/GameHDR.cfpak").file_size > 0, "Empty game database")
        for name in ["LICENSE", "LICENSES/MITNC-1.1-legacy.txt", "LICENSES/MIT-CameraFilters-legacy.txt", "LICENSES/MIT-RenoDX.txt",
                     "LICENSES/BSD-2-Clause-MinHook.txt", "THIRD_PARTY_NOTICES.md"]:
            data = z.read("CameraFilters/" + name).replace(b"\r\n", b"\n")
            require(data == (ROOT / name).read_bytes().replace(b"\r\n", b"\n"), f"Stale {name}")
        for name in ("ReShade", "RenoDX", "Frozen", "GTL"):
            require(z.getinfo(prefix + "licenses/" + name + ".txt").file_size > 0, name)
        catalog = json.loads(z.read(prefix + "catalog.json"))
        ini = configparser.ConfigParser(interpolation=None)
        ini.read_string(z.read(prefix + "catalog.ini").decode("ascii"))
        games = catalog["games"]
        require(games and set(ini["Games"].values()) == set(games), "Catalog mismatch")
        require(set(ini["SHA256"]) == set(games) | {"_runtime"}, "Checksum list mismatch")
        expected = {"CameraFilters.asi"}
        for key, digest in ini["SHA256"].items():
            file = prefix + ("runtime/ReShade-Addons.dll" if key == "_runtime" else f"{key}/{key}.addon64")
            expected.add(file)
            require(hashlib.sha256(z.read(file)).hexdigest() == digest, file)
            if key != "_runtime":
                require(games[key]["sha256"] == digest, f"Catalog hash mismatch: {key}")
        require({n for n in names if n.lower().endswith((".asi", ".addon64", ".dll", ".exe"))} == expected,
                "Unexpected binaries")
    print(f"{len(games)} modules, ZIP SHA-256 {hashlib.sha256(path.read_bytes()).hexdigest()}")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("archive", type=Path, nargs="?")
    args = parser.parse_args()
    version = check_docs()
    if args.archive:
        check_zip(args.archive, version)
    print(f"CameraFilters {version} checks passed")
