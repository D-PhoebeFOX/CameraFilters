"""Poll upstream and create isolated, incremental CameraFilters QA artifacts."""
import argparse
import hashlib
import json
from pathlib import Path
import subprocess
import sys
import tempfile
import time
import zipfile

ROOT = Path(__file__).resolve().parent
URL = "https://github.com/clshortfuse/renodx.git"


def git(repo, *args):
    return subprocess.check_output(["git", "-C", repo, *args], text=True, timeout=600).strip()


def save(path, obj):
    tmp = path.with_suffix(".tmp")
    tmp.write_text(json.dumps(obj, ensure_ascii=False, indent=2), encoding="utf8")
    tmp.replace(path)


def fingerprint(dxc):
    h = hashlib.sha256()
    for f in [dxc, ROOT/"renodx_importer.py", ROOT/"reno_convert.py", ROOT/"reno_behavior61.py", ROOT/"validate_ue_replay.py", Path(__file__)]:
        h.update(f.read_bytes())
    return h.hexdigest()


def verify(package, revision):
    gid = package.name.removesuffix("-test.zip")
    prefix = f"CameraFilters/Profiles/{gid}/"
    with zipfile.ZipFile(package) as archive:
        profile = json.loads(archive.read(prefix+"profile.json"))
        if (profile["id"] != gid or profile["verified"] is not False or
                profile["upstream"]["commit"] != revision or not profile["shaders"]):
            raise ValueError("Invalid QA profile: "+gid)
        expected = {prefix+"profile.json", prefix+"LICENSE"}
        for rule in profile["shaders"]:
            name = rule["file"]
            if (rule["stage"] not in ("ps","cs") or not rule["enabled"] or
                    name != "shaders/"+rule["id"]+".cso" or
                    any(x in rule["id"] for x in "/\\:") or
                    not archive.read(prefix+name).startswith(b"DXBC")):
                raise ValueError("Invalid shader: "+gid)
            expected.add(prefix+name)
        if sorted(expected) != sorted(archive.namelist()) or archive.testzip():
            raise ValueError("Unexpected archive content: "+gid)
    return hashlib.sha256(package.read_bytes()).hexdigest()


def sync(work, dxc, source=None, force=False):
    work.mkdir(parents=True, exist_ok=True)
    if source is None:
        source = work/"renodx"
        if not source.exists():
            subprocess.run(["git", "clone", "--depth=2", "--single-branch", URL, source], check=True, timeout=900)
        if git(source, "remote", "get-url", "origin") != URL:
            raise ValueError("Unexpected upstream")
        remote = git(source, "ls-remote", "origin", "HEAD").split()[0]
        if git(source, "rev-parse", "HEAD") != remote:
            subprocess.run(["git","-C",source,"fetch","origin","HEAD"],check=True,timeout=900)
            git(source,"checkout","--detach","FETCH_HEAD")
    if git(source,"status","--porcelain","--","src"):
        raise ValueError("Source tree has local edits")
    head = git(source,"rev-parse","HEAD")
    state = work/"state.json"
    old = json.loads(state.read_bytes()) if state.exists() else {}
    tool = fingerprint(dxc)
    base = old.get("commit") if not force and old.get("tool") == tool else None
    if base == head:
        print("上游及工具无变化", head)
        return
    if base and subprocess.run(["git","-C",source,"cat-file","-e",base+"^{commit}"]).returncode:
        base = None
    run = Path(tempfile.mkdtemp(dir=work, prefix=head[:12]+"-"))
    out = run/"output"
    args = [sys.executable, ROOT/"renodx_importer.py", "--auto", "--upstream", source,
            "--out", out, "--dxc", dxc, "--converted-dir", run/"empty"]
    args += ["--since", base] if base else ["--all"]
    with (run/"build.log").open("wb") as log:
        result = subprocess.run(args, stdout=log, stderr=subprocess.STDOUT)
    delta = out/"delta.json"
    changes = json.loads(delta.read_bytes()) if delta.exists() else {}
    report = out/"report.json"
    if result.returncode not in (0,1) or (not report.exists() and changes.get("games") != []):
        raise RuntimeError(f"Import interrupted, see {run}")
    data = json.loads(report.read_bytes()) if report.exists() else {"games": [], "commit":head}
    if data["commit"] != head or git(source,"rev-parse","HEAD") != head or git(source,"status","--porcelain","--","src"):
        raise ValueError("Upstream changed during build")
    rows = data["games"]
    if result.returncode and not any(r["errors"] for r in rows):
        raise RuntimeError(f"Unexpected failure, see {run}")
    catalog = old.get("catalog", {}) if base else {}
    for gid in changes.get("removed", []) + [r["id"] for r in rows]:
        catalog.pop(gid, None)
    packages = []
    for file in sorted((out/"packages").glob("*-test.zip")):
        gid = file.name.removesuffix("-test.zip")
        catalog[gid] = {"file":file.relative_to(work).as_posix(), "sha256":verify(file,head), "commit":head}
        packages.append(gid)
    summary = [f"# 上游同步 {head[:12]}", "", f"本轮扫描 {len(rows)} 款，编译通过 {sum(r['compiled'] for r in rows)} 个着色器。",
               "新增游戏 · "+(", ".join(changes.get("added", [])) or ("首次全量扫描" if not base else "无")),
               "移除游戏 · "+(", ".join(changes.get("removed", [])) or "无"),
               "待实测包 · "+(", ".join(packages) or "无"),
               "隔离 · "+(", ".join(r["id"] for r in rows if r["errors"]) or "无"),""]
    zh = out/"report.zh.md"
    zh.write_text("\n\n".join(summary)+(zh.read_text(encoding="utf8") if zh.exists() else ""),encoding="utf8")
    new = {"commit":head,"tool":tool,"catalog":catalog,"report":zh.relative_to(work).as_posix()}
    save(run/"manifest.json",new)
    save(state,new)
    print(zh)


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("--work",type=Path,default=ROOT.parent/"build_tmp/reno-sync")
    p.add_argument("--source",type=Path,help="Offline mode: clean local checkout, no fetch")
    p.add_argument("--dxc",type=Path,required=True)
    p.add_argument("--force",action="store_true")
    p.add_argument("--watch",type=int,default=0,help="Poll every N minutes")
    a = p.parse_args()
    if a.watch < 0 or not a.dxc.is_file():
        p.error("Invalid interval or DXC path")
    while True:
        try:
            sync(a.work.resolve(),a.dxc.resolve(),a.source.resolve() if a.source else None,a.force)
            a.force = False
        except (subprocess.SubprocessError, OSError, ValueError, RuntimeError) as error:
            if not a.watch:
                raise
            print(error,file=sys.stderr)
        if not a.watch:
            return
        time.sleep(a.watch*60)


if __name__ == "__main__":
    main()
