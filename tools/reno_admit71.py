"""Admit exact, reviewed DX11 pilot manifests only after current ASI readback."""
import hashlib,json
from pathlib import Path
from reno_database import ROOT,record,encode


def digest(data):
    return hashlib.sha256(data).hexdigest()


def select(report,asi,folders,policy):
    if report["asi_sha256"]!=digest(asi.read_bytes()):
        raise ValueError("Stale ASI evidence")
    evidence={}
    for row in report["programs"]:
        key=row["game"],row["shader"]
        if key in evidence:
            raise ValueError("Duplicate shader evidence")
        evidence[key]=row
    admitted=[]
    results={}
    for folder in sorted(folders):
        gid=folder.name
        try:
            p=json.loads((folder/"profile.json").read_bytes())
            if gid!=p["id"] or p["api"]!="d3d11" or not p["shaders"]:
                raise ValueError("invalid manifest")
            record(folder,False,True)
            for s in p["shaders"]:
                r=evidence.get((gid,s["id"]))
                if not r or r["level"]!=3 or r["verified"] is not False or r["pending_fields"] or r["sha256"]!=s["tested_sha256"]:
                    raise ValueError("missing exact readback or unresolved fields")
            if gid not in policy:
                results[gid]="lab-only"
                continue
            if digest(encode(p))!=policy[gid]:
                raise ValueError("manifest changed")
            admitted.append(folder)
            results[gid]="opt-in"
        except (OSError,KeyError,TypeError,ValueError) as e:
            results[gid]="isolated: "+str(e)
    return admitted,results


def auto(path):
    data=path.read_bytes()
    report=json.loads(data)
    policy=json.loads((ROOT/"tools/pilot71.json").read_bytes())
    pilots,results=select(report,ROOT/"CameraFilters.asi",
                          [p for p in (ROOT/"profiles/Pilots").iterdir() if p.is_dir()],policy)
    print(results)
    return pilots,dict(asi_sha256=report["asi_sha256"],grades_sha256=digest(data),results=results)
