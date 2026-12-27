"""Build an ASI-compatible standalone database update from a tested runtime package."""
from pathlib import Path
import hashlib, json, sys, zipfile, subprocess, tempfile


def build_update(runtime, output):
    with zipfile.ZipFile(runtime) as z:
        asi=z.read("CameraFilters.asi")
        db=z.read("CameraFilters/GameHDR.cfpak")
        manifest=dict(asi=hashlib.sha256(asi).hexdigest(),database=hashlib.sha256(db).hexdigest())
        with zipfile.ZipFile(output,"w",zipfile.ZIP_DEFLATED) as out:
            out.writestr("GameHDR-Update/manifest.json",json.dumps(manifest))
            out.writestr("GameHDR-Update/GameHDR.cfpak",db)
            root=Path(__file__).resolve().parents[1]
            with tempfile.TemporaryDirectory(dir=root/"build_tmp") as temp:
                exe=Path(temp)/"Update-GameHDR.exe"
                subprocess.run(["g++","-std=c++17","-municode","-O2","-static","-s",
                                '-DEXPECTED_ASI="'+manifest["asi"]+'"','-DEXPECTED_DB="'+manifest["database"]+'"',
                                "tools/update_gamehdr.cpp","-lbcrypt","-o",str(exe.relative_to(root))],
                               cwd=root,check=True)
                out.write(exe,"GameHDR-Update/Update-GameHDR.exe")
            for name in z.namelist():
                if name.startswith("CameraFilters/THIRD_PARTY/RenoDX/") or name.endswith("/GAME_HDR_48.zh.md"):
                    out.writestr("GameHDR-Update/"+name.split("/",1)[1],z.read(name))


if __name__=="__main__":
    build_update(*map(Path,sys.argv[1:]))
