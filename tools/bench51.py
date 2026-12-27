"""Hidden-window D3D11 benchmark. Instrumented test ASI confined to build_tmp."""
from pathlib import Path
import subprocess as sp, statistics
root=Path(__file__).resolve().parents[1]
d=root/'build_tmp/v51/bench'
d.mkdir(exist_ok=True,parents=True)
link=next(l.split() for l in (root/'build_mingw.bat').read_text().splitlines() if l.startswith('g++ -shared'))
link[link.index('CameraFilters.asi')]=str(d/'CameraFilters.asi')
(d/'meter.cpp').write_text('#include <cstdio>\n#include "perf_stats.h"\nextern "C" __declspec(dllexport) float measure51(){auto x=cfx::perf::Get();static int count=0;if(++count==120)std::printf("path=%s shader=%s passes=%d copies=%d active=%d\\n",x.renderPath,x.shaderVariant,x.shaderPasses,x.fullscreenCopies,int(x.filterActive));return x.filterActive?(x.timingAvailable?x.gpuTotalMs:-1.f):0.f;}')
sp.run(['g++','-O2','-std=c++17','-Isrc','-c',str(d/'meter.cpp'),'-o',str(d/'meter.o')],cwd=root,check=True)
sp.run(link[:2]+[str(d/'meter.o')]+link[2:],cwd=root,check=True)
s=(root/'tools/test_d3d11_pixels.cpp').read_text(encoding='utf8')
s=s[:s.index('    const int frames =')].replace('kW = 64','kW = 2560').replace('kH = 64','kH = 1440').replace('WriteTestIni(depthMode, !depthOff, bloom);','')
s+="""
    auto meter=(float(*)())GetProcAddress(module,"measure51");
    HMODULE runtime=GetModuleHandleW(L"ReShade.asi");
    auto status=(unsigned(*)(unsigned,unsigned,unsigned))GetProcAddress(runtime,"CFStatus51");
    auto report=(unsigned(*)(char*,unsigned))GetProcAddress(runtime,"CFReport50");
    if(argc>1 && (!runtime||!status||!report))return 11;
    if(!meter&&argc==1)return 9;
    if(argc>1)report(nullptr,0);
    for(int i=0;i<150;i++){
        context->ClearRenderTargetView(rtv,orange);
        if(FAILED(swapChain->Present(0,0)))return 10;
        Sleep(8);
        if(argc==1&&i>=30)printf("ms %.6f\\n",meter());
    }
    if(argc>1){
        char buf[4096]{};
        if(!report(buf,sizeof(buf)))return 12;
        puts(buf);
        if(!(status(0,0,0)&32)||!status(4,0,0))return 13;
        Sleep(5200);
        if(status(0,0,0))return 14;
    }
    return 0;
}
"""
(d/'bench.cpp').write_text(s,encoding='utf8')
sp.run(['g++','-O2','-std=c++17','-static',str(d/'bench.cpp'),'-o',str(d/'bench.exe'),'-ld3d11','-ldxgi','-ldxguid','-luuid'],check=True)
cube=d/'test.cube'
cube.write_text('LUT_3D_SIZE 2\n'+''.join(f'{x} {y} {z*.9}\n' for z in range(2) for y in range(2) for x in range(2)))
for mode in ('off','color','default_curve','combined'):
    ini=f'[CameraFilters]\nEnable={int(mode!="off")}\nGpuTiming=1\nSaturation=0.7\nHdrMode=0\nHdrHistogram=0\n'
    if mode=='color':ini+='ToneCurve=0\n'
    if mode=='combined':ini+=f'SharpenAmount=0.5\nLutPath={cube}\n'
    (d/'CameraFilters.ini').write_text(ini)
    proc=sp.run([d/'bench.exe'],cwd=d,timeout=25,capture_output=True,check=True)
    for line in proc.stdout.splitlines():
        if line.startswith(b'path='):print(line.decode())
    if b'back-buffer views failed' in (d/'CameraFilters.bench.exe.log').read_bytes():raise RuntimeError('view creation regression')
    values=[float(l.split()[1]) for l in proc.stdout.splitlines() if l.startswith(b'ms ')]
    if len(values)!=120 or any(v<0 for v in values) or (mode!='off' and min(values)<=0):raise ValueError((mode,values[:10]))
    if mode=='off':
        if any(values):raise ValueError('filter still active')
        print('off: filter inactive, no timing')
        continue
    print(mode,'median' ,statistics.median(values),'p95',sorted(values)[113],flush=True)

import shutil, tempfile, zipfile, sys
if len(sys.argv)>1:
    with tempfile.TemporaryDirectory(dir=d) as t:
        folder=Path(t)
        with zipfile.ZipFile(sys.argv[1]) as z:
            for entry in z.namelist():
                if entry=='CameraFilters.asi' or entry.startswith(('CameraFilters/Native82/tempopo/','CameraFilters/Native82/runtime/','CameraFilters/Native82/catalog.')):
                    z.extract(entry,folder)
        (folder/'CameraFilters/Native82/tempopo/enable.flag').touch()
        exe=folder/'Tempopo.exe'
        shutil.copy2(d/'bench.exe',exe)
        sp.run([exe,'native'],cwd=folder,timeout=35,check=True)
