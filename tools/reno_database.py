"""Build deterministic GameHDR.cfpak files, excluding QA-only and user data."""
import argparse
import json
from pathlib import Path
import re
import struct
import tempfile
import zipfile
import zlib
from validate_ue_replay import validate, check_shader

ROOT = Path(__file__).resolve().parents[1]
BUNDLED = ("ue_nte", "ue_waves", "silverpalace")


def encode(data):
    return json.dumps(data, ensure_ascii=False, sort_keys=True, separators=(",",":"),allow_nan=False).encode()


def validate_targets(data, offsets, expected):
    signatures=[i for i in offsets if data[i:i+4] in (b"OSGN",b"OSG5",b"OSG1")]
    if len(signatures)!=1:
        raise ValueError("Missing or ambiguous output signature")
    i=signatures[0]
    length=struct.unpack_from("<I",data,i+4)[0]
    sig=data[i+8:i+8+length]
    prefix=0 if data[i:i+4]==b"OSGN" else 4
    stride=32 if data[i:i+4]==b"OSG1" else 24+prefix
    if len(sig)<8 or struct.unpack_from("<I",sig)[0]!=expected:
        raise ValueError("Wrong DX11 render target count")
    start=struct.unpack_from("<I",sig,4)[0]
    if start<8 or start+stride*expected>len(sig):
        raise ValueError("Invalid output signature")
    slots=set()
    for index in range(expected):
        name,semantic,_,kind,slot=struct.unpack_from("<5I",sig,start+index*stride+prefix)
        if sig[name:name+10].lower()!=b"sv_target\0" or semantic!=slot or kind!=3:
            raise ValueError("Expected floating-point SV_Target output")
        slots.add(slot)
    if slots!=set(range(expected)):
        raise ValueError("Non-contiguous render targets")


def record(folder, builtin, pilot=False):
    p=json.loads((folder/"profile.json").read_bytes())
    gid=p["id"]
    if gid!=folder.name or not re.fullmatch("[a-z0-9_][a-z0-9_-]{0,95}",gid):
        raise ValueError("Invalid ID")
    if pilot:
        cap=p["capabilities"]
        if (gid in BUNDLED or p.get("verified") is not False or p.get("status")!="pilot" or
            p.get("level")!=3 or p.get("api") not in ("d3d11","d3d12") or
            bool(cap.get("dx11_auto"))!=(p["api"]=="d3d11") or not cap.get("game_hdr") or
            not cap.get("shader_replacements") or p.get("resource_rules") or
            any(cap.get(k) for k in ("ue_extended","gpu_lut_replay","texture_upgrades","swapchain_upgrade",
                "requires_reshade_callbacks","force_pipeline_cloning","use_resource_cloning"))):
            raise ValueError("Invalid experimental profile")
    elif not builtin and (p.get("verified") is not True or p.get("status")!="stable" or gid in BUNDLED):
        raise ValueError("Only reviewed release packages may be added")
    if not p.get("exe_names") or not all(re.fullmatch(r"[^\\/:*?]+\.exe",x,re.I) for x in p["exe_names"]):
        raise ValueError("Exact executable name required")
    if p["capabilities"].get("gpu_lut_replay"):
        validate(folder)
    assets={}
    def add(name,stage):
        if not re.fullmatch(r"shaders/[\w.-]+\.cso",name,re.ASCII):
            raise ValueError(name)
        check_shader(folder.resolve(),name,stage)
        assets[name]=(folder/name).read_bytes()
    cap=p["capabilities"]
    if "dx12_guard_hashes" in cap:
        path=cap["dx12_guard_hashes"]
        if (not p.get("verified") or p.get("api")!="d3d12" or not isinstance(path,list) or
            not 2<=len(path)<=8 or any(not isinstance(h,str) or not re.fullmatch(r"crc32:[a-f0-9]{8}",h)
            or h=="crc32:00000000" for h in path) or len(set(path))!=len(path) or p.get("resource_rules") or
            len(p["shaders"])!=1 or p["shaders"][0]["hash"]!=path[-1] or
            not p["shaders"][0].get("enabled") or p["shaders"][0].get("stage")!="ps" or
            any(cap.get(k) for k in ("ue_extended","requires_reshade_callbacks","same_format_proxy"))):
            raise ValueError("Invalid guarded DX12 output")
    auto = p["capabilities"].get("dx11_auto", False)
    if auto and (p.get("api") != "d3d11" or p.get("resource_rules") or
                 any(p["capabilities"].get(k) for k in ("ue_extended", "texture_upgrades",
                     "requires_reshade_callbacks", "force_pipeline_cloning", "use_resource_cloning"))):
        raise ValueError("Unsupported DX11 pipeline")
    events=p["capabilities"].get("dx11_events")
    if events and (not auto or any(s.get("param_slot",-1)>=40 for s in p.get("settings",[]))):
        raise ValueError("DX11 frame events require slots 40-43")
    if p["capabilities"].get("dx11_encoding") and not events:
        raise ValueError("DX11 encoding requires frame events")
    samples=cap.get("frame_samples",0)
    if type(samples) is not int or not 0<=samples<=3 or any(
            40<=s.get("param_slot",-1)<40+samples for s in p.get("settings",[])):
        raise ValueError("Invalid frame sample count or occupied slot")
    for marker,slot in (("title",38),("camera",39),("video",37)):
        spec=p["capabilities"].get("dx11_"+marker+"_hash")
        if spec and (not auto or not re.fullmatch(r"crc32:[0-9a-fA-F]{8}",spec) or
                     any(s.get("param_slot")==slot for s in p.get("settings",[]))):
            raise ValueError("Invalid DX11 marker or occupied slot")
    variants=p["capabilities"].get("dx11_variant_hashes",[])
    if variants and (not auto or not isinstance(variants,list) or len(variants)>32 or
       any(not isinstance(x,str) or not re.fullmatch(r"crc32:[0-9a-f]{8}",x) for x in variants) or
       len(set(variants))!=len(variants) or p["capabilities"].get("dx11_title_hash") or
       any(s.get("param_slot")==38 for s in p.get("settings",[]))):
        raise ValueError("Invalid DX11 variant list or slot conflict")
    compute=p["capabilities"].get("dx11_compute_hash")
    if compute and (not auto or not re.fullmatch(r"crc32:[0-9a-fA-F]{8}",compute) or
                    not any(r.get("enabled") and r.get("dx11_pair") for r in p["shaders"])):
        raise ValueError("DX11 compute requires a paired consumer and explicit CRC32")
    steps=[r.get("dx11_chain_step",0) for r in p["shaders"] if r["enabled"] and r.get("dx11_pair")]
    if any("dx11_chain_step" in r and r["enabled"] for r in p["shaders"]):
        if (not auto or compute or not 2<=len(steps)<=8 or
            any(type(step) is not int for step in steps) or sorted(steps)!=list(range(1,len(steps)+1)) or
            any("dx11_chain_step" in r and not r.get("dx11_pair") for r in p["shaders"] if r["enabled"])):
            raise ValueError("Invalid DX11 chain: require one complete ordered FP16 path")
    hashes=set()
    for rule in p["shaders"]:
        if rule["enabled"]:
            add(rule["file"],rule["stage"])
            if auto:
                key=rule.get("hash","").lower()
                if (not re.fullmatch(r"crc32:[0-9a-f]{8}",key) or key in hashes or
                    rule.get("stage")!="ps" or rule.get("status")!="converted" or
                    rule.get("params_space")!=0 or not -1<=rule.get("params_register",-2)<14 or
                    not 0<=rule.get("source_slot",-1)<128 or
                    (rule.get("dx11_pair") and rule.get("target_format")!="R16G16B16A16_FLOAT") or
                    rule.get("unresolved") or
                    (rule.get("target_format")=="R10G10B10A2_UNORM" and not p["capabilities"].get("dx11_encoding")) or
                    rule.get("target_format") not in ("R16G16B16A16_FLOAT","R32G32B32A32_FLOAT","R10G10B10A2_UNORM")):
                    raise ValueError("Invalid DX11 rule: "+key)
                second=rule.get("second_target_format")
                if second and (rule.get("dx11_pair") or second not in (
                        "R16G16B16A16_FLOAT","R32G32B32A32_FLOAT","R8G8B8A8_UNORM")):
                    raise ValueError("Invalid DX11 second output")
                hashes.add(key)
                data=assets[rule["file"]]
                chunks=struct.unpack_from("<I",data,28)[0]
                offsets=struct.unpack_from(f"<{chunks}I",data,32)
                validate_targets(data,offsets,2 if second else 1)
                if not any(data[i:i+4]==b"SHEX" and struct.unpack_from("<I",data,i+8)[0]==0x50
                           for i in offsets):
                    raise ValueError("Expected a PS 5.0 DXBC program")
    if auto and any(f"crc32:{zlib.crc32(data):08x}" in hashes for data in assets.values()):
        raise ValueError("Recursive DX11 replacement")
    if p["capabilities"].get("gpu_lut_replay"):
        for f in sorted((folder/"shaders").glob("replay_*.cso")):
            add("shaders/"+f.name,f.stem[-2:])
    if not assets or len(assets)>4096:
        raise ValueError("Missing or excessive assets")
    meta=encode(p)
    blob=bytearray(struct.pack("<II",len(meta),len(assets))+meta)
    for name,data in sorted(assets.items()):
        key=name.encode()
        if len(key)>240 or len(data)>16<<20:
            raise ValueError(name)
        blob.extend(struct.pack("<II",len(key),len(data))+key+data)
    if len(blob)>64<<20:
        raise ValueError("Profile too large")
    if pilot:
        import hashlib
        for rule in p["shaders"]:
            if rule["enabled"] and (rule.get("unresolved") or rule.get("status")!="converted" or
                rule.get("tested_sha256")!=hashlib.sha256(assets[rule["file"]]).hexdigest()):
                raise ValueError("Untested pilot program")
    return dict(id=gid,exe=p["exe_names"],size=len(blob),crc=str(zlib.crc32(blob)),
                level=3 if pilot else 4 if p.get("verified") else 0,api=p.get("api","any")),blob


def build(output, releases=(), builtin=BUNDLED, pilots=()):
    records = {}
    for gid in builtin:
        if gid not in BUNDLED:
            raise ValueError(gid)
        records[gid]=record(ROOT/"profiles/Profiles"/gid,True)
    for archive in releases:
        with tempfile.TemporaryDirectory() as tmp, zipfile.ZipFile(archive) as z:
            for item in z.infolist():
                if not re.fullmatch(r"CameraFilters/Profiles/[a-z0-9_-]+/(?:LICENSE|profile\.json|shaders/[\w.-]+\.cso)",item.filename,re.ASCII):
                    raise ValueError(item.filename)
            if sum(i.file_size for i in z.infolist())>64<<20 or len(set(z.namelist()))!=len(z.namelist()):
                raise ValueError("Invalid release archive")
            z.extractall(tmp)
            folder,=list((Path(tmp)/"CameraFilters/Profiles").iterdir())
            if folder.name in records:
                raise ValueError("Duplicate profile")
            records[folder.name]=record(folder,False)
    for folder in pilots:
        meta,blob=record(folder,False,True)
        names={x.lower() for x in meta["exe"]}
        if meta["id"] in records or any(names.intersection(x.lower() for x in m["exe"]) for m,_ in records.values()):
            raise ValueError("Ambiguous pilot ID or executable")
        records[meta["id"]]=(meta,blob)
    index=[]
    payload=bytearray()
    for gid,(meta,blob) in sorted(records.items()):
        index.append(dict(meta,offset=len(payload)))
        payload.extend(blob)
    raw=encode(index)
    if not index or len(raw)>1<<20 or len(payload)>1<<30:
        raise ValueError("Database limits exceeded")
    output.parent.mkdir(parents=True,exist_ok=True)
    with tempfile.NamedTemporaryFile(dir=output.parent,delete=False) as f:
        f.write(struct.pack("<8sII",b"CFPAK001",len(raw),zlib.crc32(raw)))
        f.write(raw)
        f.write(payload)
    Path(f.name).replace(output)
    return index


if __name__=="__main__":
    ap=argparse.ArgumentParser(description=__doc__)
    ap.add_argument("output",type=Path)
    ap.add_argument("--release",type=Path,action="append",default=[])
    ap.add_argument("--reviewed-dir",type=Path,help="Merge reviewed release archives in this directory")
    ap.add_argument("--pilot",type=Path,action="append",default=[])
    args=ap.parse_args()
    if args.reviewed_dir:
        if not args.reviewed_dir.is_dir():
            ap.error("Reviewed directory does not exist")
        args.release.extend(sorted(args.reviewed_dir.glob("*.zip")))
    print(build(args.output,args.release,pilots=args.pilot))
