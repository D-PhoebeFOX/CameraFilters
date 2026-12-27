from reno_database import ROOT,build
from pathlib import Path
import tempfile,subprocess,os,shutil
os.chdir(ROOT)
with tempfile.TemporaryDirectory(dir="build_tmp") as tmp:
    d=Path(tmp).absolute()
    probe=d/"probe.exe"
    subprocess.run(["g++","-std=c++17","-Isrc","-static","tools/test_database.cpp","src/profile.cpp","src/json_lite.cpp","-o",os.path.relpath(probe)],check=True)
    db=d/"GameHDR.cfpak"
    rows=build(db)
    raw=db.read_bytes()
    build(db)
    assert raw==db.read_bytes()
    def run(exe,gid):
        subprocess.run([exe,gid],cwd=d,check=True,timeout=10)
    run(probe,"none")
    backup=d/"GameHDR.previous.cfpak"
    for row in rows:
        exe=d/row["exe"][0]
        shutil.copyfile(probe,exe)
        gid=row["id"]
        db.write_bytes(raw)
        run(exe,gid)
        assert (d/"Settings"/gid/"settings.json").is_file()
        for invalid in (raw[:20],raw[:18]+bytes([raw[18]^1])+raw[19:],raw[:16+int.from_bytes(raw[8:12],"little")+row["offset"]+row["size"]-1]):
            db.write_bytes(invalid)
            run(exe,"none")
            backup.write_bytes(raw)
            run(exe,gid)
            backup.unlink()
        print(gid,"database PASS")
