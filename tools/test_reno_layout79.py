"""Regression coverage for offline DX11 layout reporting."""
from pathlib import Path
from tempfile import TemporaryDirectory
from reno_layout79 import analyze

with TemporaryDirectory() as tmp:
    root = Path(tmp)
    for group in ("ui", "uberpost"):
        (root/group).mkdir()
        (root/group/"a.ps_5_0.hlsl").write_text(
            "cbuffer cb0 : register(b0) { float4 cb0[110]; }\n"
            "cbuffer cb1 : register(b1) { float4 cb1[25]; }")
    log = root/"test.log"
    log.write_text("".join(
        f"DX11 range crc32:{i:08x} frame=1 slot=21 rtv=28 cb={cb},0,0\n"
        for i,cb in [(1,"110,25"),(2,"112,32"),(3,"208,32"),(1,"0,0")]))
    result = analyze(root,log)
    assert not result["verified"] and len(result["observations"]) == 3
    assert result["groups"]["ui"]["ambiguous"] == 2
    assert result["groups"]["uberpost"]["compatible_lengths"] == 2
    assert not result["observations"]["00000003"]["similar"]
    print("DX11 layout report PASS")
