"""Build a private opt-in validation bundle. No production admission changes."""
from pathlib import Path
import re,zipfile,hashlib,json,sys,subprocess as sp,tempfile,shutil
from reno_native81 import ROOT,UP,OUT,FROZEN,PIN
RS=UP/'external/reshade'
ARCHIVE=ROOT/'dist/CameraFilters-beta.81-native-lab.zip'
def mapping():
    pairs=re.findall(r'\{L"([^"]+\.exe)",L"(\w+)"\}',(ROOT/'src/native81.h').read_text())
    return {game:exe for exe,game in reversed(pairs)}
def pack():
    games=mapping()
    if len(games)!=18:raise ValueError(games)
    with tempfile.TemporaryDirectory(dir=OUT) as t:
        base=Path(t)/'base.zip'
        sp.run([sys.executable,'tools/reno_runtime.py',base,'--grades','build_tmp/dx76/grades.json'],cwd=ROOT,check=True)
        with zipfile.ZipFile(base,'a',compression=zipfile.ZIP_DEFLATED) as z:
            info={}
            for game,exe in games.items():
                folder=OUT/game
                log=(folder/'run/ReShade.log').read_text(errors='replace')
                if 'Registered add-on "RenoDX' not in log:raise ValueError(game)
                path='CameraFilters/Native81/'+game+'/'
                dll=folder/(game+'.addon64')
                if dll.read_bytes()!=(folder/'run'/dll.name).read_bytes():raise ValueError('stale host')
                z.write(dll,path+dll.name)
                z.write(RS/'bin/x64/Release/ReShade64.dll',path+'ReShade.asi')
                z.writestr(path+'enable.flag','Private test only. Remove this flag to restore standard mode on restart.')
                info[game]=dict(probe=exe,sha256=hashlib.sha256(dll.read_bytes()).hexdigest(),verified=False)
            z.writestr('CameraFilters/Native81/catalog.json',json.dumps(dict(commit=PIN,games=info),indent=2))
            for name,f in [('RenoDX',UP/'LICENSE'),('ReShade',RS/'LICENSE.md'),('Frozen',FROZEN.parent/'LICENSE'),('GTL',UP/'external/gtl/LICENSE')]:
                z.write(f,'CameraFilters/Native81/licenses/'+name+'.txt')
            for f in list((RS/'deps').glob('*/LICENSE*'))+list((UP/'external/gtl/licenses').glob('*')):
                if f.is_file():z.write(f,'CameraFilters/Native81/licenses/'+f.parent.name+'/'+f.name)
            z.write(ROOT/'docs/NATIVE81.zh.md','CameraFilters/NATIVE81.zh.md')
        with zipfile.ZipFile(base) as z:
            if z.testzip():raise ValueError('zip')
        shutil.copy2(base,ARCHIVE)
def test():
    results={}
    with tempfile.TemporaryDirectory(dir=OUT) as t:
        cwd=Path(t)
        with zipfile.ZipFile(ARCHIVE) as z:z.extractall(cwd)
        source=(ROOT/'tools/test_dx11_gray.cpp').read_text()
        source=source.replace('ID3D11Device* d=nullptr;',r'''REQUIRE(LoadLibraryW(L".\\CameraFilters.asi"));
    for(int i=0;i<250 && !GetModuleHandleW(L"ReShade.asi");++i)Sleep(10);
    REQUIRE(GetModuleHandleW(L"ReShade.asi"));
    Sleep(650);
    ID3D11Device* d=nullptr;''').replace('D3D_DRIVER_TYPE_WARP','D3D_DRIVER_TYPE_HARDWARE')
        (cwd/'host.cpp').write_text(source)
        host=cwd/'host.exe'
        sp.run(['g++','-O2','-static','-std=c++17','-I'+str(ROOT/'src'),str(cwd/'host.cpp'),'-o',str(host),'-ld3d11','-ld3dcompiler','-ldxguid'],check=True)
        for g,name in mapping().items():
            exe=cwd/name
            shutil.copy(host,exe)
            folder=cwd/'CameraFilters/Native81'/g
            # ReShade ASI uses its own module directory for the default config.
            try:
                r=sp.run([exe,OUT/'dmc5/embed/0x6AB2B106.cso',OUT/'seaofthieves/embed/0x84B99833.cso'],cwd=cwd,capture_output=True,timeout=25)
                log=(folder/'ReShade.log').read_text(errors='replace')
                trace=(cwd/('CameraFilters.'+name+'.log')).read_text(errors='replace')
                results[g]=dict(exit=r.returncode,registered='Registered add-on "RenoDX' in log,exclusive='exclusive state=2' in trace and 'hooks-begin' not in trace,readback=b'transparent UI discard PASS' in r.stdout)
            except Exception as err:results[g]=dict(error=str(err))
            print(g,results[g],flush=True)
            (OUT.parent/'route.json').write_text(json.dumps(results,indent=2))
    if not all(x==dict(exit=0,registered=True,exclusive=True,readback=True) for x in results.values()):raise ValueError('route')
if __name__=='__main__':
    pack()
    test()
