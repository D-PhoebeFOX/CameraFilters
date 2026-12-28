#define main dx11_probe_main
#include "test_display52.cpp"
#undef main
#include <d3d12.h>
#include <d3d11on12.h>

// Offscreen proof only. No game queue interception or implicit ownership transfer.
int main(){
    ComPtr<ID3D12Device> dev;
    OK(D3D12CreateDevice(nullptr,D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(&dev)));
    D3D12_COMMAND_QUEUE_DESC q{};
    ComPtr<ID3D12CommandQueue> queue;
    OK(dev->CreateCommandQueue(&q,IID_PPV_ARGS(&queue)));
    IUnknown* queues[]={queue.Get()};
    ComPtr<ID3D11Device> d;
    ComPtr<ID3D11DeviceContext> ctx;
    OK(D3D11On12CreateDevice(dev.Get(),0,nullptr,0,queues,1,0,&d,&ctx,nullptr));
    ComPtr<ID3D11On12Device> bridge;OK(d.As(&bridge));
    Pass filter;CHECK(filter.init(d.Get()));
    for(int i=0;i<6;i++){
        bool hdr=i%2;
        D3D12_HEAP_PROPERTIES heap{};heap.Type=D3D12_HEAP_TYPE_DEFAULT;
        D3D12_RESOURCE_DESC t{};
        t.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;t.Width=128+i*16;t.Height=128;
        t.DepthOrArraySize=t.MipLevels=t.SampleDesc.Count=1;
        t.Format=hdr?DXGI_FORMAT_R10G10B10A2_UNORM:DXGI_FORMAT_R16G16B16A16_FLOAT;
        t.Flags=D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
        ComPtr<ID3D12Resource> target;
        OK(dev->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&t,D3D12_RESOURCE_STATE_COMMON,nullptr,IID_PPV_ARGS(&target)));
        D3D11_RESOURCE_FLAGS f{};f.BindFlags=D3D11_BIND_RENDER_TARGET;
        ComPtr<ID3D11Texture2D> bb;
        OK(bridge->CreateWrappedResource(target.Get(),&f,D3D12_RESOURCE_STATE_COMMON,D3D12_RESOURCE_STATE_COMMON,IID_PPV_ARGS(&bb)));
        ID3D11Resource* resources[]={bb.Get()};
        ComPtr<ID3D11RenderTargetView> rt;OK(d->CreateRenderTargetView(bb.Get(),nullptr,&rt));
        for(int j=0;j<3;j++){
            bridge->AcquireWrappedResources(resources,1);
            float x=hdr?pq(100):.5f,col[]={x,x,x,1};
            ctx->ClearRenderTargetView(rt.Get(),col);
            Grade g;g.ev=j==1?1:0;
            CHECK(filter.draw(bb.Get(),hdr?12:1,g,25)==(j==1?Result::Applied:Result::Bypass));
            CHECK(fabs(read(bb.Get(),95)[0]-(j==1?(hdr?pq(200):1.f):x))<.003f);
            CHECK(fabs(read(bb.Get(),96)[0]-x)<.003f);
            bridge->ReleaseWrappedResources(resources,1);ctx->Flush();
        }
    }
    CHECK(dev->GetDeviceRemovedReason()==S_OK);
    puts("PASS D3D11On12 18 frames");
}
