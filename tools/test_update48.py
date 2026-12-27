"""Exercise update/rollback in a temporary plugin directory only."""
from pathlib import Path
import subprocess,tempfile,zipfile,sys
from reno_database import ROOT,build


def test(archive):
    with tempfile.TemporaryDirectory(dir=ROOT/"build_tmp") as tmp:
        root=Path(tmp)
        with zipfile.ZipFile(archive) as src:
            src.extractall(root)
        folder=root/"GameHDR-Update"
        active=root/"CameraFilters/GameHDR.cfpak"
        previous=active.with_name("GameHDR.previous.cfpak")
        build(active)
        before=active.read_bytes()
        after=(folder/"GameHDR.cfpak").read_bytes()
        assert before!=after
        ini=root/"CameraFilters.ini"
        values=root/"CameraFilters/Settings/ue_waves/settings.json"
        values.parent.mkdir(parents=True)
        ini.write_bytes(b"[CameraFilters]\nEnable=0\n")
        values.write_bytes(b'{"values":{"test":0.83}}')
        def run(*args,success=True):
            result=subprocess.run([folder/"Update-GameHDR.exe",*args],capture_output=True,timeout=30)
            assert (result.returncode==0)==success,result.stderr
            assert ini.read_bytes()==b"[CameraFilters]\nEnable=0\n"
            assert values.read_bytes()==b'{"values":{"test":0.83}}'
        asi=root/"CameraFilters.asi"
        asi.write_bytes(b"old")
        run(success=False)
        assert active.read_bytes()==before
        asi.write_bytes((ROOT/"CameraFilters.asi").read_bytes())
        run()
        run()
        assert active.read_bytes()==after and previous.read_bytes()==before
        previous.write_bytes(before+b"broken")
        run("--rollback",success=False)
        assert active.read_bytes()==after
        previous.write_bytes(before)
        run("--rollback")
        assert active.read_bytes()==before and previous.read_bytes()==after
        (folder/"GameHDR.cfpak").write_bytes(after[:-1])
        run(success=False)
        assert active.read_bytes()==before
        print("update + rollback + settings + mismatch + corruption PASS")


if __name__=="__main__":
    test(Path(sys.argv[1]))
