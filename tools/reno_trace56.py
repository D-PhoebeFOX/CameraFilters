"""Turn actual DX12 recording traces into disabled, reviewable single-game plans."""
from pathlib import Path
import argparse,json,re
from reno_graph52 import associate,candidate

FORMATS={10:"R16G16B16A16_FLOAT",24:"R10G10B10A2_UNORM",28:"R8G8B8A8_UNORM",87:"B8G8R8A8_UNORM"}


def samples(paths):
    for path in dict.fromkeys(p.resolve() for p in paths):
        groups={}
        with path.open("rb") as f:
            for line in f:
                r=json.loads(line)
                groups.setdefault(r["frame"],[]).append(r)
        for rows in groups.values():
            yield rows


def extract(rows,names):
    if any(r.get("lost") for r in rows):
        raise ValueError("incomplete frame; discarded prefix")
    final=rows[-1]["final"]
    if not final or any(r["final"]!=final for r in rows):
        raise ValueError("no identified output")
    owners={}
    for i,r in enumerate(rows):
        for x,fmt,volume in r["out"]:
            if x in owners or not x:
                raise ValueError("overwritten or unknown output")
            owners[x]=i
    if final not in owners:
        raise ValueError("output not drawn")
    last=owners[final]
    live={last}
    for i in range(last,-1,-1):
        if i not in live:
            continue
        for x,fmt,volume in rows[i]["in"]:
            if x in owners:
                j=owners[x]
                if j>=i:
                    raise ValueError("cycle or out of order")
                live.add(j)
    selected=[rows[i] for i in sorted(live)]
    if len({r["list"] for r in selected})!=1:
        raise ValueError("cross-list order not proven")
    events=[]
    external=[]
    features=[]
    for r in selected:
        if not re.fullmatch("crc32:[a-f0-9]{8}",r["hash"]):
            raise ValueError("invalid program")
        name=names.get(r["hash"])
        if not name:
            raise ValueError("unmatched shader "+r["hash"])
        src=[v[0] for v in r["in"]]
        dst=[v[0] for v in r["out"]]
        for x in src:
            if x not in owners and x not in external:
                external.append(x)
        formats=[FORMATS.get(v[1]) for v in r["out"]]
        if not formats or set(formats)!={"R16G16B16A16_FLOAT"}:
            raise ValueError("only confirmed FP16 targets accepted")
        features.append(dict(hash=r["hash"],blend=bool(r.get("blend")),color=r.get("color",-1),volume_input=any(v[2] for v in r["in"]),
                             volume_output=any(v[2] for v in r["out"]),
                             input_formats=[v[1] for v in r["in"]]))
        events.append(dict(shader=name,stage="ps",inputs=src,outputs=dst,tick=r["tick"],format=formats[0]))
    return dict(passes=events,external=external,final=final),features


def identify(paths,root):
    # Match only unique complete paths. Filenames and guessed EXE names are not evidence.
    required=set()
    for rows in samples(paths):
        frame,_=extract(rows,{r["hash"]:r["hash"] for r in rows})
        required.update(e["shader"] for e in frame["passes"])
    if not required:
        raise ValueError("no recorded path")
    return root/lookup(index_profiles(root),required)


def index_profiles(root):
    index={}
    for src in sorted(root.glob("*/profile.json")):
        p=json.loads(src.read_bytes())
        if p.get("api")!="d3d12":
            continue
        for r in p["shaders"]:
            if r["stage"]=="ps":
                entries=index.setdefault(r["hash"].lower(),{})
                game=src.parent.name
                entries[game]=r["id"] if game not in entries else None
    return index


def lookup(index,required):
    if not required:
        raise ValueError("no programs")
    choices=set.intersection(*[{g for g,n in index.get(key,{}).items() if n} for key in required])
    if len(choices)!=1:
        raise ValueError("no unique game for this set of program hashes")
    return next(iter(choices))


def survey(paths,audit):
    roles={}
    for item in audit:
        if item["stage"]=="ps":
            roles.setdefault(item["hash"].lower(),set()).add(item.get("role","unknown"))
    programs={}
    encodings={}
    rejected={}
    count=0
    for rows in samples(paths):
        count+=1
        try:
            extract(rows,{r["hash"]:r["hash"] for r in rows})
        except ValueError as e:
            rejected[str(e)]=rejected.get(str(e),0)+1
        for row in rows:
            key=row["hash"]
            evidence=programs.setdefault(key,set())
            if any(v[2] for v in row["out"]):
                evidence.add("volume-write")
            if any(v[2] for v in row["in"]):
                evidence.add("volume-read")
            if row.get("blend"):
                evidence.add("blended-composition")
            for rid,fmt,_ in row["out"]:
                if not rid or rid!=row["final"]:
                    continue
                evidence.add("backbuffer-write")
                color=row.get("color",-1)
                name={(10,1):"scRGB",(24,12):"HDR10 PQ",(28,0):"SDR",(87,0):"SDR"}.get((fmt,color),"unknown")
                encodings[name]=encodings.get(name,0)+1
    return dict(observations=count,output_writes=encodings,rejections=rejected,
                programs={h:dict(evidence=sorted(e),role_hints=sorted(roles.get(h,()))) for h,e in programs.items()})


def convert(paths,folder,audit):
    if not (folder/"profile.json").is_file():
        folder=identify(paths,folder)
    profile=json.loads((folder/"profile.json").read_bytes())
    names={}
    for r in profile["shaders"]:
        if r["stage"]=="ps":
            key=r["hash"].lower()
            names[key]=r["id"] if key not in names else None
    frames=[]
    hints=None
    for rows in samples(paths):
        frame,features=extract(rows,names)
        if hints is not None and hints!=features:
            raise ValueError("unstable formats or program identities")
        hints=features
        frames.append(frame)
    plan=associate(candidate(frames),folder,audit)
    for node,feature,asset in zip(plan["nodes"],hints,plan["shaders"]):
        node.update(feature)
        role=asset.get("role_hint")
        if node["blend"]:
            node["composition_hint"]="alpha-blend candidate"
        if node["volume_output"]:
            node["hint"]="lut-volume-candidate"
        elif role in ("UI","LUT","色调映射"):
            node["role_hint"]=role
    # Guard supports a single terminal replacement; side inputs and fan-out require review.
    order=[hint["hash"] for hint in hints]
    events=frames[0]["passes"]
    linear=(len(order)<=8 and len(set(order))==len(order) and
            all(set(b["inputs"])==set(a["outputs"]) for a,b in zip(events,events[1:])) and
            all(not h["blend"] and not h["volume_input"] and not h["volume_output"] and set(h["input_formats"])=={10} for h in hints))
    return dict(plan,guard_proposal=order if linear else None,observations=len(frames),trace_basis="recorded bindings, not GPU submission",
                final_format="FP16",output_encoding="scRGB" if hints[-1]["color"]==1 else "unconfirmed",frames=frames)


if __name__=="__main__":
    ap=argparse.ArgumentParser()
    ap.add_argument("profile",type=Path)
    ap.add_argument("audit",type=Path)
    ap.add_argument("output",type=Path)
    ap.add_argument("traces",type=Path,nargs="+")
    ap.add_argument("--survey",action="store_true",help="report signals and rejected frames, no plan")
    args=ap.parse_args()
    paths=[f for p in args.traces for f in (sorted(p.glob("graph-*.jsonl")) if p.is_dir() else [p])]
    audit=json.loads(args.audit.read_bytes())
    result=survey(paths,audit) if args.survey else convert(paths,args.profile,audit)
    with args.output.open("x",encoding="utf8") as f:
        json.dump(result,f,indent=2,ensure_ascii=False)
