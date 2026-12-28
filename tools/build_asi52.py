"""Generate an isolated lab ASI using the release toolchain, never replace the release ASI."""
from pathlib import Path
import subprocess as sp,sys,shutil
root=Path(__file__).resolve().parents[1]
lab=root/'build_tmp/v52'
lab.mkdir(exist_ok=True,parents=True)
shader=root/'src/display52.hlsl'
for stage in ('vs','ps'):
    header=lab/('display52'+stage+'.h')
    if not header.exists() or header.stat().st_mtime<shader.stat().st_mtime:
        fxc=shutil.which("fxc")
        if not fxc:raise SystemExit("Run in x64 VS Developer Command Prompt for FXC")
        sp.run([fxc,'/nologo','/T',stage+'_5_0','/E',stage,'/O3','/Fh',header,'/Vn','cf52'+stage,shader],check=True)
test='--test' in sys.argv
out='instrumented' if test else 'lab'
(lab/out/'objs').mkdir(exist_ok=True,parents=True)
flags='-DCFX_DISPLAY52 -Ibuild_tmp/v52 '+('-DCFX_DISPLAY52_TEST ' if test else '')
source=(root/'build_mingw.bat').read_text()
source=source.replace('%~dp0',str(root)+'\\').replace('set "CFX_FLAGS=', 'set "CFX_FLAGS='+flags)
source=source.replace('CFX_SRC=main ', 'CFX_SRC=display52_bridge main ').replace(r'g++ -shared build_tmp\objs\main.o',r'g++ -shared build_tmp\objs\display52_bridge.o build_tmp\objs\main.o')
source=source.replace(r'build_tmp\objs',rf'build_tmp\v52\{out}\objs').replace('CameraFilters.asi',rf'build_tmp\v52\{out}\CameraFilters.asi')
if '--fast' in sys.argv:
    source='\n'.join(l for l in source.splitlines() if l.startswith(('set "CFX_FLAGS','g++ -shared')))
    source=source.replace('g++ -shared',r'''for %%s in (main opti_menu display52_bridge) do (
 g++ %CFX_FLAGS% -c src\%%s.cpp -o build_tmp\v52\OUT\objs\%%s.o || exit /b 1
)
g++ -shared'''.replace('OUT',out))
bat=lab/out/'build.cmd'
bat.write_text(source+'\n')
sp.run(['cmd','/c',str(bat)],cwd=root,check=True)
