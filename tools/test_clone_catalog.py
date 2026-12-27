"""Run the native matcher against individual candidates from a full offline run."""
import json
from pathlib import Path
import subprocess
import sys

state=Path(sys.argv[1]).resolve()
folder=(state.parent/json.loads(state.read_bytes())["report"]).parent
report=json.loads((folder/"report.json").read_bytes())
rows=[x for x in report["games"] if x.get("clone_candidates")]
eligible=[x for x in rows if not x["errors"]]
if not eligible:
    raise SystemExit("No non-quarantined clone rules")
paths=[folder/"Profiles"/x["id"] for x in eligible]
root=Path(__file__).resolve().parents[1]
exe="build_tmp/test_catalog41.exe"
subprocess.run(["g++","-municode","-std=c++17","-D_WIN32_WINNT=0x0A00","-Isrc","-I3rdparty/directx",
                "tools/test_clone_catalog.cpp","src/profile.cpp","src/json_lite.cpp",
                "src/resource_upgrade.cpp","-o",exe],cwd=root,check=True)
result=subprocess.run([root/exe,*paths],cwd=root,check=True,capture_output=True,text=True)
if result.stdout.count(" PASS")!=sum(x["clone_candidates"] for x in eligible):
    raise ValueError("Mismatch between the importer report and parsed profile")
print(result.stdout)
lines=["# beta.41 离屏纹理规则验证","",report["commit"],"",
       "仅对通过解析且未隔离的单条规则运行 C++ 资源描述模拟。未验证游戏绘制、其他规则组合、PSO 或帧生成。","",
       "| 游戏 ID | 编译成功 | 候选规则 / 全部规则 | 匹配测试 |","|---|---:|---:|---|"]
for row in rows:
    details=[line for line in result.stdout.splitlines() if line.startswith(row["id"]+" ")]
    status="已隔离" if row["errors"] else "，".join(line.split(" ",1)[1] for line in details)
    lines.append(f'| {row["id"]} | {row["compiled"]}/{row["shaders"]} | {row["clone_candidates"]}/{row["resource_rules"]} | {status} |')
(state.parent/"clone.zh.md").write_text("\n".join(lines)+"\n",encoding="utf8")
