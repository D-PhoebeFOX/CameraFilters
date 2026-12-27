"""Run offline gates and record evidence per shader, never promote a game automatically."""
from pathlib import Path
import hashlib, json, subprocess, sys, tempfile
from test_dx11_candidates import verify

ROOT=Path(__file__).resolve().parents[1]
PASSES=[
    ("dmc5","ConvertRec2020PS_0x6AB2B106"),
    ("seaofthieves","final_0x84B99833"),
    ("grimdawn","tqa_video_0xC8F0C45C"),
    ("mafiade","videos2_0x00D96EAE"),
    ("p5r_archive","Copy_0xB6E26AC7"),
]


def grade(dest):
    dest=dest.resolve()
    for name in ("grades.json","grades.zh.md"):
        (dest/name).unlink(missing_ok=True)
    rows=json.loads((dest/"audit.json").read_bytes())
    def fingerprint():
        paths=[ROOT/"CameraFilters.asi",dest/"audit.json"]+[dest/g/(n+".cso") for g,n in PASSES]
        return [hashlib.sha256(path.read_bytes()).hexdigest() for path in paths]
    before=fingerprint()
    verify(dest)
    with tempfile.TemporaryDirectory(dir=ROOT/"build_tmp") as tmp:
        exe=Path(tmp)/"sample.exe"
        subprocess.run(["g++","-std=c++17","-Isrc","tools/test_dx11_gray.cpp","-o",
                        str(exe.relative_to(ROOT)),"-ld3d11","-ld3dcompiler","-ldxguid"],cwd=ROOT,check=True)
        subprocess.run([exe,*[dest/game/(name+".cso") for game,name in PASSES]],check=True,timeout=40)
        subprocess.run([sys.executable,ROOT/"tools/test_dx11_auto.py",dest],cwd=ROOT,check=True,timeout=180)
    result=[]
    for r in rows:
        key=r["game"],r["id"]
        level=0
        digest=None
        if r["ok"]:
            digest=hashlib.sha256((dest/key[0]/(key[1]+".cso")).read_bytes()).hexdigest()
            level=3 if key in PASSES else 1
        result.append(dict(game=key[0],shader=key[1],level=level,sha256=digest,
                           pending_fields=sorted(r.get("unresolved",{})),verified=False))
    if before!=fingerprint() or sum(r["level"]==3 for r in result)!=len(PASSES):
        raise ValueError("Readback inputs changed or incomplete")
    report=dict(asi_sha256=hashlib.sha256((ROOT/"CameraFilters.asi").read_bytes()).hexdigest(),programs=result)
    lines=["# DX11 逐程序验证报告 · beta.80","",
           "等级仅对应本次产物中单个程序的最高通过项。L3 采用合成原始哈希及测试宿主，L4 需要真实游戏验证。本工具不能自动授予 L4。","",
           "|等级|最高通过项|程序数|","|---|---|---:|"]
    for i,label in enumerate(["未通过编译","编译及 WARP 创建","像素回读","ASI 自动替换及回读","实机验证"]):
        lines.append(f"|L{i}|{label}|{sum(r['level']==i for r in result)}|")
    lines+=["","|游戏配置|已回读的程序|等级|","|---|---|---|"]
    for r in result:
        if r["level"]>=2:
            lines.append(f"|{r['game']}|{r['shader']}|L{r['level']}|")
    (dest/"grades.json").write_text(json.dumps(report,indent=2),encoding="utf8")
    (dest/"grades.zh.md").write_text("\n".join(lines)+"\n",encoding="utf8")


if __name__=="__main__":
    grade(Path(sys.argv[1]))
