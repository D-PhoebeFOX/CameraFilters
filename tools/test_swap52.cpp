#define CF52_SWAP_TEST
#include "test_asi52.cpp"
#include <d3d12.h>
#include <chrono>

static void sample12(ID3D11Texture2D* bb,unsigned space,bool after){
    CHECK(space==1||space==12);
    float x=space==1?.5f:pq(100),color[]={x,x,x,1};
    if(!after){
        ComPtr<ID3D11Device> d;bb->GetDevice(&d);
        ComPtr<ID3D11DeviceContext> ctx;d->GetImmediateContext(&ctx);
        ComPtr<ID3D11RenderTargetView> rt;OK(d->CreateRenderTargetView(bb,nullptr,&rt));
        ctx->ClearRenderTargetView(rt.Get(),color);
        return;
    }
    CHECK(fabs(read(bb,95)[0]-(space==1?1.f:pq(200)))<.003f);
    CHECK(fabs(read(bb,96)[0]-x)<.003f);
    ++calls;
}
int main(int argc,char** argv){
    auto asi=LoadLibraryW(L"CameraFilters.asi");CHECK(asi);
    auto init=(void(*)())GetProcAddress(asi,"InitializeASI");CHECK(init);init();
    auto opti=(bool(*)(const OptiPluginApi*,OptiPlugin*))GetProcAddress(asi,"OptiPluginInit");
    auto api=MakeApi();api.Checkbox=toggle;api.SliderFloat=slider;
    CHECK(opti&&opti(&api,reinterpret_cast<OptiPlugin*>(1))&&g_draw);
    auto set=(void(*)(decltype(&sample12)))GetProcAddress(asi,"CF52TestSample");CHECK(set);set(sample12);
    HWND hwnd=CreateWindowExW(0,L"STATIC",L"CF52",WS_OVERLAPPEDWINDOW,0,0,128,128,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);
    CHECK(hwnd);
    ComPtr<ID3D12Device> dev;OK(D3D12CreateDevice(nullptr,D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(&dev)));
    D3D12_COMMAND_QUEUE_DESC q{};
    ComPtr<ID3D12CommandQueue> queue;OK(dev->CreateCommandQueue(&q,IID_PPV_ARGS(&queue)));
    ComPtr<IDXGIFactory2> factory;OK(CreateDXGIFactory1(IID_PPV_ARGS(&factory)));
    DXGI_SWAP_CHAIN_DESC1 sd{};sd.Width=sd.Height=128;sd.BufferCount=2;sd.SampleDesc.Count=1;
    sd.BufferUsage=DXGI_USAGE_RENDER_TARGET_OUTPUT;sd.Format=DXGI_FORMAT_R16G16B16A16_FLOAT;sd.SwapEffect=DXGI_SWAP_EFFECT_FLIP_DISCARD;
    ComPtr<IDXGISwapChain1> swap;OK(factory->CreateSwapChainForHwnd(queue.Get(),hwnd,&sd,nullptr,nullptr,&swap));
    ComPtr<IDXGISwapChain3> chain;OK(swap.As(&chain));
    ComPtr<ID3D12Fence> fence;OK(dev->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&fence)));
    if(argc>1&&!strcmp(argv[1],"bench12")){
        set(nullptr);
        ComPtr<IDXGIFactory4> f;OK(factory.As(&f));
        ComPtr<IDXGIAdapter3> adapter;OK(f->EnumAdapterByLuid(dev->GetAdapterLuid(),IID_PPV_ARGS(&adapter)));
        unsigned serial=0;
        auto wait=[&](){
            OK(queue->Signal(fence.Get(),++serial));
            OK(fence->SetEventOnCompletion(serial,nullptr));
        };
        for(int mode=0;mode<2;mode++){
            OK(swap->ResizeBuffers(2,2560,1440,mode?DXGI_FORMAT_R10G10B10A2_UNORM:sd.Format,0));
            OK(chain->SetColorSpace1(mode?DXGI_COLOR_SPACE_RGB_FULL_G2084_NONE_P2020:DXGI_COLOR_SPACE_RGB_FULL_G10_NONE_P709));
            for(int k=0;k<3;k++){
                enabled=k==1;ev=1;bottom=0;g_draw(g_userData);CHECK(saw);
                std::vector<double> us;
                for(int i=0;i<100;i++){
                    auto start=std::chrono::steady_clock::now();
                    OK(swap->Present(0,0));
                    auto end=std::chrono::steady_clock::now();
                    wait();
                    if(i>=20)us.push_back(std::chrono::duration<double,std::micro>(end-start).count());
                }
                std::sort(us.begin(),us.end());
                DXGI_QUERY_VIDEO_MEMORY_INFO m{};
                OK(adapter->QueryVideoMemoryInfo(0,DXGI_MEMORY_SEGMENT_GROUP_LOCAL,&m));
                printf("bench12 pq=%d stage=%d present_us=%.1f p95=%.1f localMiB=%.2f\n",mode,k,us[40],us[75],double(m.CurrentUsage)/1048576.);
            }
        }
        CHECK(dev->GetDeviceRemovedReason()==S_OK);return 0;
    }
    for(unsigned i=0;i<6;i++){
        if(i)OK(swap->ResizeBuffers(2,128+i*16,128,i%2?DXGI_FORMAT_R10G10B10A2_UNORM:sd.Format,0));
        OK(chain->SetColorSpace1(i%2?DXGI_COLOR_SPACE_RGB_FULL_G2084_NONE_P2020:DXGI_COLOR_SPACE_RGB_FULL_G10_NONE_P709));
        enabled=false;g_draw(g_userData);CHECK(saw);
        OK(swap->Present(0,0));
        enabled=true;bottom=25;ev=1;g_draw(g_userData);
        OK(swap->Present(0,DXGI_PRESENT_TEST));CHECK(calls==4*i);
        for(int j=0;j<4;j++)OK(swap->Present(0,0));
        CHECK(calls==4*i+4);
        OK(queue->Signal(fence.Get(),i+1));
        OK(fence->SetEventOnCompletion(i+1,nullptr));
    }
    set(nullptr);CHECK(dev->GetDeviceRemovedReason()==S_OK);
    puts("PASS DX12 swapchain 24 frames");
}
