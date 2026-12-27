"""Hardware D3D11 test of the exclusive backend through CameraFilters.asi."""
from reno_native81 import ROOT,UP,OUT
import subprocess as sp,shutil,tempfile
def main():
    with tempfile.TemporaryDirectory(dir=OUT) as t:
        cwd=Path(t)
        p=cwd/'CameraFilters/Native81/endfield'
        p.mkdir(parents=True)
        shutil.copy(ROOT/'CameraFilters.asi',cwd)
        shutil.copy(UP/'external/reshade/bin/x64/Release/ReShade64.dll',p/'ReShade.asi')
        shutil.copy(OUT/'endfield/endfield.addon64',p)
        (p/'enable.flag').touch()
        (p/'ReShade.ini').write_text('[GENERAL]\nPerformanceMode=1\n')
        src=(ROOT/'tools/test_dx11_gray.cpp').read_text()
        src=src.replace('ID3D11Device* d=nullptr;',r'''REQUIRE(LoadLibraryW(L".\\CameraFilters.asi"));
    for(int i=0;i<300&&!GetModuleHandleW(L"ReShade.asi");i++) Sleep(10);
    REQUIRE(GetModuleHandleW(L"ReShade.asi"));
    Sleep(750); ID3D11Device* d=nullptr;''').replace('D3D_DRIVER_TYPE_WARP','D3D_DRIVER_TYPE_HARDWARE')
        src=src.replace("OK(D3D11CreateDevice(nullptr,D3D_DRIVER_TYPE_HARDWARE,nullptr,0,nullptr,0,D3D11_SDK_VERSION,&d,nullptr,&c));", """
    HWND window=CreateWindowW(L"STATIC",L"CF probe",WS_POPUP,0,0,640,480,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);
    REQUIRE(window);
    DXGI_SWAP_CHAIN_DESC desc={};desc.OutputWindow=window;desc.Windowed=TRUE;
    desc.BufferDesc.Width=640;desc.BufferDesc.Height=480;desc.BufferDesc.Format=DXGI_FORMAT_R8G8B8A8_UNORM;
    desc.SampleDesc.Count=1;desc.BufferCount=2;desc.BufferUsage=DXGI_USAGE_RENDER_TARGET_OUTPUT;
    desc.SwapEffect=DXGI_SWAP_EFFECT_FLIP_DISCARD;
    IDXGISwapChain* sc=nullptr;
    OK(D3D11CreateDeviceAndSwapChain(nullptr,D3D_DRIVER_TYPE_HARDWARE,nullptr,0,nullptr,0,D3D11_SDK_VERSION,&desc,&sc,&d,nullptr,&c));
    """)
        i=src.index('    auto* vsCode')
        src=src[:i]+'''    auto mod=GetModuleHandleW(L"endfield.addon64");
    REQUIRE(mod);
    auto fn=(int(*)(unsigned,float*,int))GetProcAddress(mod,"CFSetting81");
    REQUIRE(fn);
    float v=0;
    for(unsigned k=0;k<6;k++){REQUIRE(fn(k,&v,0));printf("setting %u %.4f\\\\n",k,v);}
    REQUIRE(fn(3,&v,0));
    if(GetEnvironmentVariableW(L"RESTORE81",nullptr,0)){REQUIRE(std::abs(v-.75f)<.001f);v=1;}
    else {REQUIRE(std::abs(v-1.f)<.001f);v=.75f;}
    REQUIRE(fn(3,&v,1));
    float x=0;
    REQUIRE(fn(3,&x,0)&&std::abs(v-x)<.001f);
    printf("exposure %.3f PASS\\\\n",x);
    for(int j=0;j<6;j++){Sleep(450);OK(sc->Present(0,0));}
    '''+src[i:]
        (cwd/'test.cpp').write_text(src)
        exe=cwd/'Endfield.exe'
        sp.run(['g++','-O2','-static','-std=c++17','-I'+str(ROOT/'src'),str(cwd/'test.cpp'),'-o',str(exe),'-ld3d11','-ld3dcompiler','-ldxguid'],check=True)
        for step in range(2):
            env=dict(os.environ)
            if step:env['RESTORE81']='1'
            r=sp.run([exe,OUT/'dmc5/embed/0x6AB2B106.cso',OUT/'seaofthieves/embed/0x84B99833.cso'],cwd=cwd,env=env,capture_output=True,timeout=35)
            shutil.copy(p/"ReShade.ini",OUT.parent/("test"+str(step)+".ini"))
            print(r.returncode,r.stdout.decode(errors='replace'),r.stderr.decode(errors='replace'))
            for f in cwd.rglob('*.log'):shutil.copy(f,OUT.parent/('host'+str(step)+f.name))
            if r.returncode:raise RuntimeError(step)
if __name__=='__main__':
    import os
    from pathlib import Path
    main()
