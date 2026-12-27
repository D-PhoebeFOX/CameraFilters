"""Compare observed D3D11 constant buffer ranges with declared CB extents. No inferred replacement."""
from pathlib import Path
import json,re,sys
from collections import defaultdict

def analyze(source,log):
    shapes=defaultdict(list)
    for group in ("uberpost","ui"):
        for f in sorted((source/group).glob("*.ps_5_0.hlsl")):
            data=f.read_text(encoding="utf-8-sig")
            shape=tuple(sorted((int(slot),int(n)) for slot,n in re.findall(
                r"cbuffer\s+cb\d+\s*:\s*register\(b([0-3])\)\s*\{\s*float4\s+cb\d+\[(\d+)\]",data)))
            if shape:
                shapes[shape].append(group+"/"+f.name)
    seen={}
    for m in re.finditer(r"DX11 range crc32:([0-9a-f]{8}) frame=(\d+) slot=(\d+) rtv=(\d+) cb=(\d+,\d+,\d+,\d+)",log.read_text(errors="replace")):
        h,frame,slot,rtv,cb=m.groups()
        sizes=list(map(int,cb.split(",")))
        equal=[n for shape,names in shapes.items() if all(sizes[i] in (count,((count+15)//16)*16) for i,count in shape) for n in names]
        seen.setdefault(h,dict(frame=int(frame),slot=int(slot),rtv=int(rtv),cb=sizes,similar=equal))
    groups={}
    for group in ("uberpost","ui"):
        layouts={shape for shape,names in shapes.items() if any(n.startswith(group+"/") for n in names)}
        hits=[h for h,row in seen.items() if any(n.startswith(group+"/") for n in row["similar"])]
        groups[group]=dict(declarations=sorted(layouts),compatible_lengths=len(hits),
                           ambiguous=sum(len(seen[h]["similar"])>1 for h in hits))
    return dict(verified=False,groups=groups,observations=seen,declared=sum(map(len,shapes.values())))

if __name__=="__main__":
    source,log,dest=map(Path,sys.argv[1:])
    result=analyze(source,log)
    dest.write_text(json.dumps(result,indent=2))
    rows=result["observations"]
    print(result["declared"],len(rows),sum(bool(v["similar"]) for v in rows.values()))
