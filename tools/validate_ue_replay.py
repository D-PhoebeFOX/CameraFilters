"""Offline preflight for UE Extended GPU replay profiles. No game required."""
import argparse
import json
import re
import struct
from pathlib import Path


def require(ok, reason):
    if not ok:
        raise ValueError(reason)


def check_shader(root, name, stage):
    path = (root / name).resolve()
    require(root in path.parents, f"Outside profile: {name}")
    data = path.read_bytes()
    require(data[:4] == b"DXBC" and len(data) >= 32, name)
    size, count = struct.unpack_from("<II", data, 24)
    require(size == len(data) and 32 + count * 4 <= size, name)
    kinds = []
    for i in range(count):
        off, = struct.unpack_from("<I", data, 32 + i * 4)
        require(32 + count * 4 <= off <= size - 8, name)
        tag, length = struct.unpack_from("<4sI", data, off)
        require(off + 8 + length <= size, name)
        if tag in (b"DXIL", b"SHEX", b"SHDR"):
            require(length >= 4, name)
            kinds.append(struct.unpack_from("<H", data, off + 10)[0])
    require(stage in ("ps", "cs") and kinds == [{"ps": 0, "cs": 5}[stage]],
            f"Wrong or missing {stage} program in {name}")


def validate(root):
    root = root.resolve()
    p = json.loads((root / "profile.json").read_text(encoding="utf-8-sig"))
    c = p["capabilities"]
    require(c["ue_extended"] and c["gpu_lut_replay"], "Replay disabled")
    version = c["ue_version"]
    require(re.fullmatch(r"[45](?:\.\d+){0,2}", version), "Invalid UE version")
    crc = c["replay_crc32"]
    edge = c.get("replay_size", 32)
    require(type(edge) is int and edge in (16, 32, 64), "Invalid replay_size")
    suffix = "" if edge == 32 else f"_{edge}"
    ids = [crc]
    if "ui_graphic_crc32" in c or "ui_text_crc32" in c:
        ids.extend([c["ui_graphic_crc32"], c["ui_text_crc32"]])
    require(all(re.fullmatch("[a-fA-F0-9]{8}", x) and int(x, 16) for x in ids)
            and len(set(map(str.lower, ids))) == len(ids), "Invalid or duplicate CRC")
    seen = set()
    matched = False
    for r in p["shaders"]:
        if not r.get("enabled", True):
            continue
        key = r["stage"], r["hash"].lower()
        require(key not in seen and r["status"] == "converted", str(key))
        seen.add(key)
        check_shader(root, r["file"], r["stage"])
        if key == ("ps", "crc32:" + crc.lower()):
            matched = (version + ".").startswith(r["ue_version"] + ".")
    require(matched, "No compatible LUT builder")
    for stage in ("ps", "cs"):
        check_shader(root, f"shaders/replay_{crc}{suffix}_{stage}.cso", stage)
    primary = (root / f"shaders/replay_{crc}{suffix}_ps.cso").read_bytes()
    for rule in p["shaders"]:
        if not rule.get("enabled",True) or rule["stage"]!="ps" or not rule.get("ue_version"):
            continue
        key=rule["hash"].lower()
        if not re.fullmatch(r"crc32:[0-9a-f]{8}",key) or key=="crc32:"+crc.lower():
            continue
        stem="shaders/replay_"+key[6:].upper()+suffix
        files=[stem+"_"+stage+".cso" for stage in ("ps","cs")]
        if c.get("replay_grid"):
            require((version+".").startswith(rule["ue_version"]+"."),"Incompatible grid variant")
            check_shader(root,files[0],"ps")
            continue
        if not any((root / f).exists() for f in files): continue
        require((version+".").startswith(rule["ue_version"]+"."),"Incompatible replay variant")
        for f,stage in zip(files,("ps","cs")):
            check_shader(root,f,stage)
        require((root / files[0]).read_bytes()==primary,"Different replay capture layout")
    return len(seen)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("profile", type=Path)
    args = parser.parse_args()
    try:
        print(f"PASS: {validate(args.profile)} enabled shaders and replay PS/CS")
    except (KeyError, TypeError, ValueError, OSError) as error:
        parser.error(str(error))
