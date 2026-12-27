"""Offline SM5 compilation audit of converted RenoDX profile trees on Windows."""
import ctypes as c
import json
import re
import sys
from pathlib import Path


def compile_ps(path):
    if not path.is_file():
        return "missing"
    src = b"#define select(c,x,y) ((c)?(x):(y))\n" + re.sub(rb",\s*space0\b", b"", path.read_bytes())
    code, error = c.c_void_p(), c.c_void_p()
    try:
        result = c.windll.d3dcompiler_47.D3DCompile(src, c.c_size_t(len(src)), None, None, None,
            b"main", b"ps_5_0", 0, 0, c.byref(code), c.byref(error))
        if result >= 0 and code:
            return "ok"
        if error:
            vt = c.cast(error, c.POINTER(c.POINTER(c.c_void_p))).contents
            msg = c.string_at(c.WINFUNCTYPE(c.c_void_p, c.c_void_p)(vt[3])(error))
            match = re.search(rb"error (X\d+)", msg)
            if match:
                return match[1].decode()
        return "failed"
    finally:
        for blob in (code, error):
            if blob:
                vt = c.cast(blob, c.POINTER(c.POINTER(c.c_void_p))).contents
                c.WINFUNCTYPE(c.c_ulong, c.c_void_p)(vt[2])(blob)


def audit(work):
    rows = {}
    profiles = sorted(work.glob("*/output/Profiles/*/profile.json"))
    if not profiles:
        raise ValueError("No converted profiles")
    for file in profiles:
        profile = json.loads(file.read_bytes())
        rules = profile["shaders"]
        entries = {}
        for rule in rules:
            if rule.get("stage") != "ps" or rule.get("upstream_sm") != "5_0":
                continue
            name = rule.get("file", "")
            if not re.fullmatch(r"shaders/[\w.-]+\.cso", name):
                entries[rule["id"]] = "missing"
                continue
            if rule.get("params_space") != 0 or not 0 <= rule.get("params_register", -1) < 14:
                entries[rule["id"]] = "register"
                continue
            entries[rule["id"]] = compile_ps((file.parent/name).with_suffix(".hlsl"))
        if entries:
            rows[profile["id"]] = (len(rules), entries)
    total = sum(len(v) for _, v in rows.values())
    ok = sum(list(v.values()).count("ok") for _, v in rows.values())
    lines = ["# DX11 离线编译检查", "",
             f"扫描 {len(profiles)} 份配置，{len(rows)} 份含 PS 5.0 候选。{ok}/{total} 项通过。",
             "仅测试转换源码在寄存器空间 0、b0 至 b13 下的编译。未确认游戏 API、资源绑定或画面。", "",
             "|游戏|通过 / 候选|全部规则|未通过原因|","|---|---:|---:|---|"]
    for gid, (count, entries) in sorted(rows.items()):
        reasons = ", ".join(sorted(set(entries.values()) - {"ok"}))
        lines.append(f'|{gid}|{list(entries.values()).count("ok")}/{len(entries)}|{count}|{reasons}|')
    (work/"dx11.zh.md").write_text("\n".join(lines)+"\n", encoding="utf8")
    (work/"dx11.json").write_text(json.dumps(rows, indent=2), encoding="utf8")
    print(len(profiles), len(rows), ok, total)


if __name__ == "__main__":
    audit(Path(sys.argv[1]))
