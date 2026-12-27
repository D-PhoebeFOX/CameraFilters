"""Reconcile a lab catalog against source, emit disabled DX11 candidates and observe real hashes."""
from pathlib import Path
from renodx_importer import resource_plan
from reno_dx11_candidates import prepare,compile11
from test_dx11_candidates import verify
from concurrent.futures import ThreadPoolExecutor
import argparse,hashlib,json,re,zipfile,subprocess


def evidence(log,watch):
    created=set()
    draws={}
    bound=set()
    calls={}
    if log:
        for line in log.read_text(encoding="utf8",errors="replace").splitlines():
            match=re.search(r"DX11 probe (created|draw|bound) (crc32:[0-9a-f]{8})(?: frame=(\d+) rtv=(\d+)(?: slot=(\d+))?)?",line)
            if not match or match[2] not in watch:
                continue
            if match[1]=="created":
                created.add(match[2])
            elif match[1]=="bound" and match[2] in created:
                bound.add(match[2])
            elif match[2] in created and match[3]:
                calls.setdefault(match[2],set()).add(int(match[5] or 0))
                draws.setdefault(match[2],dict(frame=int(match[3]),rtv=int(match[4])))
    return dict(created=sorted(created),draws=draws,deferred_bindings=sorted(bound),draw_slots={k:sorted(v) for k,v in calls.items()},verified=False)


def run(a):
    dest=a.dest.resolve()
    dest.mkdir(parents=True,exist_ok=True)
    games={}
    with zipfile.ZipFile(a.lab) as z:
        revision=json.loads(z.read("index.json"))["commit"]
        def git(*args):
            return subprocess.check_output(["git","-C",a.source,*args],text=True).strip()
        if git("rev-parse","HEAD")!=revision or git("status","--porcelain","--","src"):
            raise ValueError("Source mismatch")
        for name in z.namelist():
            if not name.endswith("/candidate.json"):
                continue
            p=json.loads(z.read(name))
            gid=p["id"]
            if (not re.fullmatch(r"[\w-]+",gid) or name!=gid+"/candidate.json" or gid in games or
                p["verified"] or p["enabled"] or p["upstream"]["commit"]!=revision):
                raise ValueError(gid)
            for r in p["shaders"]:
                if (r["enabled"] or not re.fullmatch(r"[\w.-]+",r["id"]) or
                    hashlib.sha256(z.read(gid+"/"+r["file"])).hexdigest()!=r["sha256"]):
                    raise ValueError("Invalid lab asset")
            rules=resource_plan((a.source/"src/games"/gid/"addon.cpp").read_text(encoding="utf-8-sig",errors="replace"))
            p["resource_rules"]=rules
            games[gid]=dict(programs=len(p["shaders"]),clones=sum(bool(r.get("clone_2d")) for r in rules),
                unresolved=sum(bool(r["unresolved"]) for r in rules),old_clones=sum(bool(r.get("clone_2d")) for r in json.loads(z.read(name))["resource_rules"]),
                callbacks=p["capabilities"].get("requires_reshade_callbacks",False),verified=False)
            if gid==a.game:
                target=p
    if a.game not in games:
        raise ValueError("Missing candidate")
    from reno_convert import SLOTS
    names=("toneMapPeakNits","toneMapGameNits","toneMapUINits","toneMapHueCorrection",
           "colorGradeContrast","colorGradeSaturation","colorGradeExposure","toneMapType",
           "colorGradeHighlights","colorGradeShadows","colorGradeBlowout","colorGradeFlare",
           "toneMapGammaCorrection")
    for item in target["settings"]:
        index=SLOTS.get(item.get("binding"))
        if index is not None and index<len(names) and "param_slot" not in item and item["key"]!=names[index]:
            for x in target["settings"]:
                if x is item or x["key"].casefold()!=names[index].casefold():
                    continue
                if "param_slot" not in x:
                    raise ValueError("Ambiguous settings alias")
                x["original_key"]=x["key"]
                x["key"]="extraSlot"+str(x["param_slot"])
            item["original_key"]=item["key"]
            item["key"]=names[index]
    defaults=target["defaults"]
    target["defaults"]={s["key"]:defaults.get(s.get("original_key",s["key"]),s["default"]) for s in target["settings"]}
    if len({k.casefold() for k in target["defaults"]})!=len(target["settings"]):
        raise ValueError("Duplicate settings")
    root=dest/a.game
    root.mkdir(exist_ok=True)
    shaders=[s for s in target["shaders"] if s["stage"]=="ps" and s.get("upstream_sm")=="5_0"]
    watch={s["hash"] for s in shaders}
    if (not 1<=len(watch)<=112 or len(watch)!=len(shaders) or
        not all(re.fullmatch("crc32:[0-9a-f]{8}",x) for x in watch)):
        raise ValueError("Ambiguous or oversized watch list")
    (dest/"probe.ini").write_text("GameHdrProbe11=1\nGameHdrProbeHashes="+",".join(sorted(x[6:] for x in watch))+"\n")
    def compile_one(s):
        f=s["id"]+".hlsl"
        path=a.audit/a.game/f
        if not path.is_file():
            path=a.original/a.game/"shaders"/f
        src,slot=prepare(path.read_text(encoding="utf8"))
        data,bindings=compile11(src.encode())
        filename=s["id"]+".cso"
        (root/filename).write_bytes(data)
        s.update(file=filename,sha256=hashlib.sha256(data).hexdigest(),params_register=slot,params_space=0)
        return dict(game=a.game,id=s["id"],hash=s["hash"],bindings=bindings,ok=True,verified=False)
    with ThreadPoolExecutor(max_workers=4) as pool:
        rows=list(pool.map(compile_one,shaders))
    (dest/"audit.json").write_text(json.dumps(rows,indent=2))
    verify(dest)
    target.update(api="d3d11",shaders=shaders,omitted_stages=[r["hash"] for r in target["shaders"] if r not in shaders])
    (root/"candidate.json").write_text(json.dumps(target,ensure_ascii=False,indent=2),encoding="utf8")
    report=dict(commit=revision,games=games,target=a.game,probe=evidence(a.log,watch))
    (dest/"review.json").write_text(json.dumps(report,indent=2))
    print(len(games),sum(g["old_clones"] for g in games.values()),sum(g["clones"] for g in games.values()),games[a.game])


if __name__=="__main__":
    parser=argparse.ArgumentParser()
    for arg in ("lab","source","original","audit","dest"):
        parser.add_argument(arg,type=Path)
    parser.add_argument("game")
    parser.add_argument("--log",type=Path)
    run(parser.parse_args())
