"""Hardware D3D11 test of the exclusive backend through CameraFilters.asi."""
from reno_native81 import ROOT,UP
OUT=ROOT/'build_tmp/b82/modules'
import subprocess as sp,shutil,tempfile,os
from pathlib import Path
from reno_headless83 import DLL
LAB=ROOT/"build_tmp/b83"
def main(stock=False, probe=False):
    with tempfile.TemporaryDirectory(dir=OUT) as t:
        cwd=Path(t)
        p=cwd/'CameraFilters/Native82/endfield'
        p.mkdir(parents=True)
        shutil.copy(ROOT/'CameraFilters.asi',cwd)
        shutil.copy(ROOT/'tools/native82.ini',p.parent/'catalog.ini')
        (p.parent/'runtime').mkdir()
        shutil.copy(UP/'external/reshade/bin/x64/Release/ReShade64.dll' if stock else DLL,p.parent/'runtime/ReShade-Addons.dll')
        if probe:shutil.copy(LAB/'probe.addon64',p)
        shutil.copy(OUT/'endfield/endfield.addon64',p)
        (p/'enable.flag').touch()
        (p/'ReShade.ini').write_text('[GENERAL]\nPerformanceMode=1\n[INPUT]\nKeyOverlay=36,0,0,0\n')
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
    auto fn=(CFControls82)GetProcAddress(mod,"CFControls");
    REQUIRE(fn);
    CFControl82 row{};
    int index=-1;
    for(unsigned k=0;k<512;k++){
        int r=fn(k,&row,0);
        if(!r)break;
        if(r>0 && !strcmp(row.key,"SettingsMode")){row.value=1;REQUIRE(fn(k,&row,1)==1);}
        if(r>0 && !strcmp(row.key,"ColorGradeExposure")){index=k;break;}
    }
    REQUIRE(index>=0);
    if(GetEnvironmentVariableW(L"RESTORE81",nullptr,0)){REQUIRE(std::abs(row.value-.75f)<.001f);row.value=1;}
    else {REQUIRE(std::abs(row.value-1.f)<.001f);row.value=.75f;}
    float expected=row.value;
    REQUIRE(fn(index,&row,1)==1 && fn(index,&row,0)==1 && std::abs(expected-row.value)<.001f);
    printf("exposure %.3f PASS\\n",row.value);
    if(GetEnvironmentVariableW(L"PROBE83",nullptr,0)){
        auto monitor=GetModuleHandleW(L"probe.addon64");
        REQUIRE(monitor);
        auto read=(unsigned(*)(unsigned))GetProcAddress(monitor,"CheckFrame");
        REQUIRE(read);
        for(int j=0;j<14;j++){
            if(j==1 || j==2) PostMessageW(window,j==1?WM_KEYDOWN:WM_KEYUP,VK_HOME,j==1?0x01470001:0xc1470001);
            MSG msg{};
            while(PeekMessageW(&msg,nullptr,0,0,PM_REMOVE))DispatchMessageW(&msg);
            Sleep(25);OK(sc->Present(0,0));
        }
        printf("frames=%u overlays=%u opened=%u\\n",read(0),read(1),read(2));
        REQUIRE(read(0)>=10);
        if(GetEnvironmentVariableW(L"STOCK83",nullptr,0)){REQUIRE(read(1)>0 && read(2)>0);}
        else {REQUIRE(!read(1) && !read(2));}
    }else{
        for(int j=0;j<60;j++){OK(sc->Present(0,0));}
        LARGE_INTEGER hz,a,b;QueryPerformanceFrequency(&hz);
        double samples[300];
        for(double &t:samples){
            QueryPerformanceCounter(&a);
            OK(sc->Present(0,0));
            QueryPerformanceCounter(&b);
            t=1e6*(b.QuadPart-a.QuadPart)/hz.QuadPart;
        }
        std::sort(samples,samples+300);
        printf("Present us median=%.2f p95=%.2f\\n",samples[150],samples[285]);
    }
    for(int j=0;j<6;j++){Sleep(450);OK(sc->Present(0,0));}
    '''+src[i:]
        (cwd/'test.cpp').write_text('#include <algorithm>\n#include "native_controls.h"\n'+src)
        exe=cwd/'Endfield.exe'
        sp.run(['g++','-O2','-static','-std=c++17','-I'+str(ROOT/'src'),str(cwd/'test.cpp'),'-o',str(exe),'-ld3d11','-ld3dcompiler','-ldxguid'],check=True)
        for step in range(1 if probe else 2):
            env=dict(os.environ)
            if stock:env['STOCK83']='1'
            if probe:env['PROBE83']='1'
            if step:env['RESTORE81']='1'
            r=sp.run([exe,OUT/'dmc5/embed/0x6AB2B106.cso',OUT/'seaofthieves/embed/0x84B99833.cso'],cwd=cwd,env=env,capture_output=True,timeout=35)
            shutil.copy(p/"ReShade.ini",LAB/("test"+str(step)+".ini"))
            print(r.returncode,r.stdout.decode(errors='replace'),r.stderr.decode(errors='replace'))
            for f in cwd.rglob('*.log'):shutil.copy(f,LAB/('host'+str(stock)+str(probe)+str(step)+f.name))
            if r.returncode:raise RuntimeError(step)
if __name__=='__main__':
    import sys
    main('--stock' in sys.argv,'--probe' in sys.argv)
