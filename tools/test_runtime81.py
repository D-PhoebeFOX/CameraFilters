from pathlib import Path
import subprocess as sp,shutil,sys
from reno_native81 import ROOT,UP,OUT
def test():
    host=OUT/'host.cpp'
    source=(ROOT/'tools/test_dx11_gray.cpp').read_text()
    source=source.replace('ID3D11Device* d=nullptr;',r'''REQUIRE(LoadLibraryW(L".\\ReShade64.dll"));
    ID3D11Device* d=nullptr;''').replace('D3D_DRIVER_TYPE_WARP','D3D_DRIVER_TYPE_HARDWARE')
    host.write_text(source)
    exe=OUT/'color.exe'
    sp.run(['g++','-O2','-static','-std=c++17','-I'+str(ROOT/'src'),str(host),'-o',str(exe),'-ld3d11','-ld3dcompiler','-ldxguid'],check=True)
    for g in sys.argv[1:]:
        folder=OUT/g/'run'
        folder.mkdir(exist_ok=True)
        (folder/"ReShade.ini").write_text("[GENERAL]\nPerformanceMode=1\n")
        for f in [UP/'external/reshade/bin/x64/Release/ReShade64.dll',OUT/g/(g+'.addon64'),exe]:
            shutil.copy(f,folder)
        r=sp.run([folder/exe.name,OUT/'dmc5/embed/0x6AB2B106.cso',OUT/'seaofthieves/embed/0x84B99833.cso'],cwd=folder,capture_output=True,timeout=45)
        (folder/'readback.txt').write_bytes(r.stdout+r.stderr)
        print(g,r.returncode,r.stdout[-60:],r.stderr[:120],flush=True)
if __name__=='__main__':test()
