from reno_database import ROOT,build
from pathlib import Path
import tempfile,subprocess,shutil,json


def test():
    with tempfile.TemporaryDirectory(dir=ROOT/"build_tmp") as tmp:
        d=Path(tmp)
        exe=d/"SoTGame.exe"
        subprocess.run(["g++","-std=c++17","-static","-D_WIN32_WINNT=0x0A00","-Isrc","-I3rdparty/directx",
                        "-include","3rdparty/directx/d3d12_mingw_uuid.h","tools/test_trial48.cpp",
                        "src/json_lite.cpp","src/profile.cpp","src/game_hdr.cpp","src/logg.cpp",
                        "-o",str(exe.relative_to(ROOT))],cwd=ROOT,check=True)
        pilot=d/"seaofthieves"
        shutil.copytree(ROOT/"profiles/Pilots/seaofthieves",pilot)
        db=d/"CameraFilters/GameHDR.cfpak"
        build(db,pilots=[pilot])
        def run(action):
            r=subprocess.run([exe,action],cwd=d,timeout=10)
            assert r.returncode==(42 if action=="interrupt" else 0),action
            assert "candidate=seaofthieves" in (d/"CameraFilters-HDR.txt").read_text(encoding="utf8")
            print(action,"PASS")
        for action in ("off","enable","auto","on","interrupt","recover","reject","recover","disable","off","enable"):
            run(action)
        meta=pilot/"profile.json"
        p=json.loads(meta.read_bytes())
        p["version"]="next"
        meta.write_text(json.dumps(p))
        build(db,pilots=[pilot])
        run("off")
        p["shaders"][0]["tested_sha256"]="0"*64
        meta.write_text(json.dumps(p))
        try:
            build(db,pilots=[pilot])
        except ValueError:
            return
        raise AssertionError("untested shader accepted")


if __name__=="__main__":
    test()
