"""Infer one conservative DX11 chain from repeated observed resource bindings."""
import copy,json,re,sys
from pathlib import Path


def infer(profile,frames):
    candidate=copy.deepcopy(profile)
    rules={r["hash"].lower():r for r in candidate["shaders"] if r["enabled"]}
    if (candidate.get("api")!="d3d11" or not candidate["capabilities"].get("dx11_auto") or
        candidate["capabilities"].get("dx11_compute_hash") or
        len(rules)!=sum(bool(r["enabled"]) for r in candidate["shaders"]) or
        not 2<=len(rules)<=8 or len(frames)<3):
        raise ValueError("need 3+ observations of a unique DX11 PS path")
    order=None
    for frame in frames:
        path=[]
        writes=set()
        previous=None
        if len(frame)!=len(rules):
            raise ValueError("incomplete observation")
        for i,event in enumerate(frame):
            key=event["hash"].lower()
            rule=rules.get(key)
            src,dst=event["input"],event["output"]
            expected="R16G16B16A16_FLOAT" if i==len(frame)-1 else "R8G8B8A8_UNORM"
            if (not rule or not re.fullmatch("crc32:[0-9a-f]{8}",key) or rule["stage"]!="ps" or
                rule.get("target_format")!="R16G16B16A16_FLOAT" or rule.get("second_target_format") or
                key in path or event["slot"]!=rule["source_slot"] or event["format"]!=expected or
                type(src)!=int or type(dst)!=int or min(src,dst)<=0 or src==dst or dst in writes or
                dst==frame[0]["input"] or (i and (src!=previous or event["tick"]!=frame[i-1]["tick"]+1))):
                raise ValueError("ambiguous or broken resource dependency")
            path.append(key)
            writes.add(dst)
            previous=dst
        if order and path!=order:
            raise ValueError("unstable program order")
        order=path
    for step,key in enumerate(order,1):
        rules[key].update(dx11_pair=True,dx11_chain_step=step)
    candidate.update(verified=False,status="candidate",level=0)
    return candidate


if __name__=="__main__":
    profile,trace,output=map(Path,sys.argv[1:])
    result=infer(json.loads(profile.read_bytes()),json.loads(trace.read_bytes()))
    with output.open("x",encoding="utf8") as stream:
        json.dump(result,stream,ensure_ascii=False,indent=2)
