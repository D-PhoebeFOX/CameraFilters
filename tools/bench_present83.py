"""Compare Present wall time on an off-screen DX11 swap chain, without game add-ons."""
from pathlib import Path
import tempfile, subprocess as sp, shutil
from reno_headless83 import DLL, SOURCE, STAGE

HOST = r"""
#include <windows.h>
#include <d3d11.h>
#include <algorithm>
#include <cstdio>
#include <chrono>
int main(int argc,char** argv) {
    if(argc==2 && !LoadLibraryW(L".\\ReShade.asi"))return 2;
    Sleep(500);
    HWND win=CreateWindowW(L"STATIC",L"CF timing",WS_POPUP,0,0,640,480,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);
    if(!win)return 3;
    DXGI_SWAP_CHAIN_DESC desc={};
    desc.OutputWindow=win;desc.Windowed=TRUE;desc.BufferDesc.Width=640;desc.BufferDesc.Height=480;
    desc.BufferDesc.Format=DXGI_FORMAT_R8G8B8A8_UNORM;
    desc.SampleDesc.Count=1;desc.BufferCount=2;desc.BufferUsage=DXGI_USAGE_RENDER_TARGET_OUTPUT;
    desc.SwapEffect=DXGI_SWAP_EFFECT_FLIP_DISCARD;
    ID3D11Device* dev=nullptr;ID3D11DeviceContext* ctx=nullptr;IDXGISwapChain* sc=nullptr;
    if(FAILED(D3D11CreateDeviceAndSwapChain(nullptr,D3D_DRIVER_TYPE_HARDWARE,nullptr,0,nullptr,0,
        D3D11_SDK_VERSION,&desc,&sc,&dev,nullptr,&ctx)))return 4;
    using clock=std::chrono::steady_clock;
    double samples[500];
    int occluded=0;
    for(int i=-100;i<500;i++){
        auto start=clock::now();
        HRESULT result=sc->Present(0,0);
        double us=std::chrono::duration<double,std::micro>(clock::now()-start).count();
        if(FAILED(result))return 5;
        if(i>=0){samples[i]=us;occluded+=result==DXGI_STATUS_OCCLUDED;}
    }
    std::sort(samples,samples+500);
    printf("median_us=%.2f p95_us=%.2f occluded=%d\n",samples[250],samples[475],occluded);
    sc->Release();ctx->Release();dev->Release();DestroyWindow(win);
}
"""
def run():
    with tempfile.TemporaryDirectory(dir=STAGE.parent) as t:
        path=Path(t)
        (path/'bench.cpp').write_text(HOST)
        sp.run(['g++','-O2','-static','bench.cpp','-o','bench.exe','-ld3d11'],cwd=path,check=True)
        for n,key in enumerate(['bare','stock','lean','lean','stock','bare']):
            cwd=path/str(n)
            cwd.mkdir()
            shutil.copy(path/'bench.exe',cwd)
            args=[cwd/'bench.exe']
            if key!='bare':
                shutil.copy(DLL if key=='lean' else SOURCE/'bin/x64/Release/ReShade64.dll',cwd/'ReShade.asi')
                args.append(key)
                (cwd/'ReShade.ini').write_text('[GENERAL]\nPerformanceMode=1\n')
            r=sp.run(args,cwd=cwd,check=True,capture_output=True,text=True,timeout=30)
            if key!='bare':
                log=(cwd/'ReShade.log').read_text(errors='replace')
                assert 'runtime environment' in log and 'RenoDX' not in log
                assert ('CameraFilters: add-on only' in log)==(key=='lean')
            print(key,r.stdout.strip(),flush=True)
if __name__=='__main__':run()
