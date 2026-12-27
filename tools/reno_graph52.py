"""Review-only DX12 dependency plans. Never authorizes a shader replacement."""
from pathlib import Path
import argparse,hashlib,json,re


def role(event,final):
    # Role names are hints only. A binding alone cannot prove color semantics.
    name=event["shader"].lower()
    if event["outputs"]==[final]:
        return "output"
    for label,pattern in (("lut",r"lut|color_?grading"),("tonemap",r"tone_?map|tone_?curve"),
                          ("ui",r"(?:^|_)(ui|hud|slate)(?:_|$)")):
        if re.search(pattern,name):
            return label
    return "unknown"


def analyze(frame):
    events=frame["passes"]
    external=frame["external"]
    final=frame["final"]
    if not 2<=len(events)<=64 or not external or final in external:
        raise ValueError("invalid boundaries")
    if any(type(x)!=int or x<=0 for x in [*external,final]):
        raise ValueError("invalid resource")
    owners={x:-1 for x in external}
    edges=[]
    nodes=[]
    for i,e in enumerate(events):
        src,dst=e["inputs"],e["outputs"]
        if (not e["shader"] or not 1<=len(src)<=32 or not 1<=len(dst)<=8 or
            any(type(x)!=int or x<=0 for x in src+dst) or
            len(set(dst))!=len(dst) or any(x in owners for x in dst) or
            e["format"]!="R16G16B16A16_FLOAT" or e["stage"]!="ps" or
            type(e["tick"])!=int or (i and e["tick"]!=events[i-1]["tick"]+1)):
            raise ValueError("unsupported pass, overwrite or operation gap")
        for slot,x in enumerate(src):
            if x not in owners:
                raise ValueError("missing producer")
            n=owners[x]
            edges.append([n,external.index(x) if n<0 else events[n]["outputs"].index(x),i,slot])
        owners.update({x:i for x in dst})
        nodes.append(dict(shader=e["shader"],hint=role(e,final),inputs=len(src),outputs=len(dst)))
    if events[-1]["outputs"]!=[final]:
        raise ValueError("wrong output")
    live={len(events)-1}
    for producer,_,consumer,_ in reversed(edges):
        if consumer in live and producer>=0:
            live.add(producer)
    if len(live)!=len(events):
        raise ValueError("disconnected passes")
    return dict(nodes=nodes,edges=edges)


def candidate(frames):
    if len(frames)<3:
        raise ValueError("need three independent observations")
    plan=analyze(frames[0])
    if any(analyze(other)!=plan for other in frames[1:]):
        raise ValueError("unstable bindings")
    return dict(api="d3d12",status="candidate",verified=False,enabled=False,**plan)


def associate(plan,folder,audit):
    """Attach only audited binaries from a single upstream profile."""
    profile=json.loads((folder/"profile.json").read_bytes())
    game=profile["id"]
    if profile["api"]!="d3d12" or game!=folder.name:
        raise ValueError("mismatched profile")
    assets=[]
    for node in plan["nodes"]:
        name=node["shader"]
        rules=[r for r in profile["shaders"] if r["id"]==name and r["stage"]=="ps"]
        rows=[r for r in audit if r["game"]==game and r["id"]==name and r["stage"]=="ps"]
        if len(rules)!=1 or len(rows)!=1 or not rows[0]["ok"] or rules[0]["hash"]!=rows[0]["hash"]:
            raise ValueError("missing, ambiguous or unaudited program: "+name)
        path=(folder/rules[0]["file"]).resolve()
        if folder.resolve() not in path.parents or path.suffix!=".cso" or not path.is_file():
            raise ValueError("missing packaged shader: "+name)
        digest=hashlib.sha256(path.read_bytes()).hexdigest()
        if digest!=rows[0]["sha256"]:
            raise ValueError("program changed: "+name)
        assets.append(dict(id=name,file=rules[0]["file"],hash=rules[0]["hash"],sha256=digest,
                           role_hint=rows[0].get("role"),enabled=False))
    return dict(plan,id=game,level=1,shaders=assets,review_required=True,
                exe_hints=profile.get("exe_names",[]),level_basis="binary audit only")


if __name__=="__main__":
    parser=argparse.ArgumentParser()
    parser.add_argument("source",type=Path)
    parser.add_argument("target",type=Path)
    parser.add_argument("--profile",type=Path)
    parser.add_argument("--audit",type=Path)
    args=parser.parse_args()
    if bool(args.profile)!=bool(args.audit):
        parser.error("provide both --profile and --audit")
    result=candidate(json.loads(args.source.read_bytes()))
    if args.profile:
        result=associate(result,args.profile,json.loads(args.audit.read_bytes()))
    with args.target.open("x",encoding="utf8") as out:
        json.dump(result,out,indent=2)
