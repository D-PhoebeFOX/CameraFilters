"""Publish a static database index or compare one to a local installation. Never installs files."""
import subprocess, tempfile, shutil, os
import argparse, hashlib, json, re, urllib.request, urllib.parse, zipfile
from pathlib import Path


def digest(data):
    return hashlib.sha256(data).hexdigest()


def make(package):
    with zipfile.ZipFile(package) as z:
        meta=json.loads(z.read("GameHDR-Update/manifest.json"))
        if digest(z.read("GameHDR-Update/GameHDR.cfpak"))!=meta["database"]:
            raise ValueError("database digest mismatch")
    return dict(schema=1,artifact=package.name,sha256=digest(package.read_bytes()),
                size=package.stat().st_size,**meta)


def openssl(*args):
    tool=shutil.which("openssl") or str(Path(os.environ.get("ProgramFiles","C:/Program Files"))/"Git/usr/bin/openssl.exe")
    subprocess.run([tool,*args],check=True,timeout=30)


def read(source,key=None,signature=None):
    if bool(key)!=bool(signature) or (source.startswith("https://") and not key):
        raise ValueError("supply trusted local --key and detached --signature")
    if source.startswith("https://"):
        class NoRedirect(urllib.request.HTTPRedirectHandler):
            def redirect_request(self,*args):
                return None
        with urllib.request.build_opener(NoRedirect()).open(source,timeout=10) as f:
            raw=f.read(16385)
    else:
        if "://" in source:
            raise ValueError("HTTPS required")
        with Path(source).open("rb") as f:
            raw=f.read(16385)
    if len(raw)>16384:
        raise ValueError("oversize index")
    if key:
        with tempfile.TemporaryDirectory() as tmp:
            message=Path(tmp)/"index.json"
            message.write_bytes(raw)
            openssl("dgst","-sha256","-verify",key,"-signature",signature,message)
    obj=json.loads(raw)
    if obj.get("schema")!=1 or not re.fullmatch(r"CameraFilters-[\w.-]+-database\.zip",obj["artifact"]):
        raise ValueError("invalid database index")
    if not all(re.fullmatch("[a-f0-9]{64}",obj[k]) for k in ("sha256","asi","database")):
        raise ValueError("invalid digest")
    return obj


def compare(meta,plugins):
    if digest((plugins/"CameraFilters.asi").read_bytes())!=meta["asi"]:
        return "incompatible ASI"
    db=plugins/"CameraFilters/GameHDR.cfpak"
    if db.exists() and digest(db.read_bytes())==meta["database"]:
        return "current"
    return "different database: "+meta["artifact"]


if __name__=="__main__":
    ap=argparse.ArgumentParser()
    ap.add_argument("command",choices=["make","check","verify"])
    ap.add_argument("source")
    ap.add_argument("path",type=Path)
    ap.add_argument("--key",type=Path)
    ap.add_argument("--signature",type=Path)
    a=ap.parse_args()
    if a.command=="make":
        a.path.write_text(json.dumps(make(Path(a.source)),indent=2),encoding="utf8")
    elif a.command=="check":
        print(compare(read(a.source,a.key,a.signature),a.path))
    elif make(a.path)!=read(a.source,a.key,a.signature):
        raise ValueError("package differs from index")
    else:
        print("package matches index")
