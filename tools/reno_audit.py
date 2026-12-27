"""Offline QA of actual DXIL and metadata inside the candidate catalog."""
import argparse
import json
from pathlib import Path
import re
import subprocess
import tempfile
import zipfile
from reno_sync import verify
from validate_ue_replay import check_shader


def reflect(dxc, path, rule):
    check_shader(path.parent.resolve(),path.name,rule["stage"])
    dump = subprocess.check_output([dxc,"-dumpbin",path],timeout=30).decode(errors="replace")
    if re.search(r"(?mi)^;\s*injectedBuffer\s+cbuffer",dump):
        raise ValueError("残留上游注入缓冲区")
    if re.search(r"\bShaderInjectData\s+(?:injectedData|shader_injection)\b",dump):
        raise ValueError("残留上游参数结构")
    actual = re.search(r"(?mi)^;\s*GameHdrParams\s+cbuffer[^\n]*?\bcb(\d+)(?:,space(\d+))?\s+1\s*$",dump)
    if not actual:
        if re.search(r"(?m)^;\s*cbuffer GameHdrParams",dump):
            raise ValueError("无法解析参数绑定")
        return "无动态缓冲区" if rule["params_register"]<0 else "参数被编译器消除"
    if (int(actual[1]),int(actual[2] or 0)) != (rule["params_register"],rule["params_space"]):
        raise ValueError("参数寄存器与清单不一致")
    if not re.search(r"} GameHdrParams;[^\n]*Size:\s+256\b",dump):
        raise ValueError("参数布局不是 256 字节")
    return f"已核对动态参数 · b{actual[1]} / space{actual[2] or 0} · 256 字节"


def audit(state, dxc, dest):
    catalog = json.loads(state.read_bytes())["catalog"]
    rows = []
    invalid = 0
    with tempfile.TemporaryDirectory() as tmp:
        path = Path(tmp)/"program.cso"
        for gid,entry in sorted(catalog.items()):
            source = state.parent/entry["file"]
            prefix = "CameraFilters/Profiles/"+gid+"/"
            try:
                if state.parent.resolve() not in source.resolve().parents or source.name!=gid+"-test.zip":
                    raise ValueError("适配包路径不匹配")
                if verify(source,entry["commit"])!=entry["sha256"]:
                    raise ValueError("校验值不一致")
                with zipfile.ZipFile(source) as z:
                    p = json.loads(z.read(prefix+"profile.json"))
                    slots = [d["param_slot"] for d in p["settings"] if "param_slot" in d]
                    if len(set(slots))!=len(slots) or any(type(i)!=int or not 0<=i<44 for i in slots):
                        raise ValueError("扩展参数位置冲突或越界")
                    if p["params"].get("pending_events") or p["capabilities"].get("requires_reshade_callbacks"):
                        raise ValueError("存在未转换回调")
                    keys = set()
                    for rule in p["shaders"]:
                        key=rule["stage"],rule["hash"].lower()
                        if key in keys:
                            raise ValueError("重复着色器")
                        keys.add(key)
                        path.write_bytes(z.read(prefix+rule["file"]))
                        status=reflect(dxc,path,rule)
                        rows.append((gid,*key,status))
            except (KeyError,ValueError,OSError,subprocess.SubprocessError,zipfile.BadZipFile) as exc:
                rows.append((gid,"-","-","失败 "+str(exc)))
                invalid+=1
    if not catalog:
        raise ValueError("没有候选包")
    dest.write_text("\n".join(["# 候选包离线验证","",f"检查 {len(catalog)} 个包，失败 {invalid} 个。",
        "核对归档、字节码阶段及编译后参数绑定。未验证游戏的根签名、画面、帧率和实际命中情况。",
        "","|游戏|阶段|哈希|检查结果|","|---|---|---|---|",
        *["|"+"|".join(row)+"|" for row in rows]])+"\n",encoding="utf8")
    return invalid


if __name__=="__main__":
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument("state",type=Path)
    parser.add_argument("--dxc",type=Path,required=True)
    parser.add_argument("--out",type=Path,required=True)
    args=parser.parse_args()
    raise SystemExit(int(audit(args.state,args.dxc,args.out)>0))
