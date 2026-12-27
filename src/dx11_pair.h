#pragma once
#include <d3d11.h>
#include <dxgi1_4.h>
#include <atomic>
#include <new>

namespace cfx::pair11 {
// Views live on the original, but only reference the independent FP16 texture.
inline constexpr GUID srvKey={0x548faa33,0x2cd4,0x481b,{0xaf,1,7,8,2,3,8,1}};
inline constexpr GUID rtvKey={0x548faa33,0x2cd4,0x481b,{0xaf,1,7,8,2,3,8,2}};
inline constexpr GUID uavKey={0x548faa33,0x2cd4,0x481b,{0xaf,1,7,8,2,3,8,3}};
inline constexpr GUID chainKey={0xcac41254,0x2cd4,0x481b,{0xaf,1,7,8,2,3,8,4}};
struct Snapshot {
    uint64_t tick;
    uint32_t hash;
    int step;
    unsigned char params[256];
};
inline constexpr GUID producerKey={0x548faa39,0x2cd4,0x481b,{0xaf,1,7,8,2,3,8,4}};
inline constexpr GUID stampKey={0x548faa33,0x2cd4,0x481b,{0xaf,1,7,8,2,3,8,4}};
template<class T> T* get(ID3D11Resource* res,const GUID& id){
    T* v=nullptr;UINT n=sizeof(v);
    return SUCCEEDED(res->GetPrivateData(id,&n,&v))?v:nullptr;
}
// Keep the allocation charged until the last clone view is released.
inline std::atomic<uint64_t> allocated{0};
inline constexpr GUID budgetKey={0x548faa33,0x2cd4,0x481b,{0xaf,1,7,8,2,3,8,5}};
struct Charge final : IUnknown {
    std::atomic<ULONG> refs{1};
    uint64_t bytes;
    explicit Charge(uint64_t n):bytes(n){}
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id,void** out) override {
        if(!out) return E_POINTER;
        *out=nullptr;
        if(id!=__uuidof(IUnknown)) return E_NOINTERFACE;
        *out=static_cast<IUnknown*>(this);AddRef();return S_OK;
    }
    ULONG STDMETHODCALLTYPE AddRef() override {return ++refs;}
    ULONG STDMETHODCALLTYPE Release() override {
        auto n=--refs;
        if(!n){allocated-=bytes;delete this;}
        return n;
    }
};
inline bool hasRoom(uint64_t budget,uint64_t usage,uint64_t bytes){
    return !budget || (usage<budget && bytes<=(budget-usage)/2);
}
inline bool roomForClone(ID3D11Resource* resource,uint64_t bytes){
    ID3D11Device* device=nullptr;
    resource->GetDevice(&device);
    IDXGIDevice* dxgi=nullptr;
    IDXGIAdapter* adapter=nullptr;
    IDXGIAdapter3* modern=nullptr;
    DXGI_QUERY_VIDEO_MEMORY_INFO info{};
    bool ok=true;
    if(SUCCEEDED(device->QueryInterface(IID_PPV_ARGS(&dxgi))) &&
       SUCCEEDED(dxgi->GetAdapter(&adapter)) &&
       SUCCEEDED(adapter->QueryInterface(IID_PPV_ARGS(&modern))) &&
       SUCCEEDED(modern->QueryVideoMemoryInfo(0,DXGI_MEMORY_SEGMENT_GROUP_LOCAL,&info)))
        ok=hasRoom(info.Budget,info.CurrentUsage,bytes);
    if(modern) modern->Release();
    if(adapter) adapter->Release();
    if(dxgi) dxgi->Release();
    device->Release();
    return ok;
}
inline ID3D11RenderTargetView* acquire(ID3D11Resource* res){
    if(auto v=get<ID3D11RenderTargetView>(res,rtvKey)) return v;
    ID3D11Texture2D* src=nullptr;
    if(FAILED(res->QueryInterface(IID_PPV_ARGS(&src)))) return nullptr;
    D3D11_TEXTURE2D_DESC d{};
    src->GetDesc(&d);src->Release();
    const UINT required=D3D11_BIND_SHADER_RESOURCE|D3D11_BIND_RENDER_TARGET;
    if(d.Format!=DXGI_FORMAT_R8G8B8A8_UNORM || d.ArraySize!=1 || d.MipLevels!=1 ||
       d.SampleDesc.Count!=1 || d.Usage!=D3D11_USAGE_DEFAULT || d.MiscFlags ||
       d.Width*d.Height>4096u*2160u || (d.BindFlags&required)!=required) return nullptr;
    const uint64_t bytes=uint64_t(d.Width)*d.Height*8;
    if(!roomForClone(res,bytes)) return nullptr;
    if(allocated.fetch_add(bytes)+bytes>192ull*1024*1024){allocated-=bytes;return nullptr;}
    auto charge=new(std::nothrow) Charge(bytes);
    if(!charge){allocated-=bytes;return nullptr;}
    d.Format=DXGI_FORMAT_R16G16B16A16_FLOAT;
    ID3D11Device* device=nullptr;res->GetDevice(&device);
    ID3D11Texture2D* tex=nullptr;
    ID3D11RenderTargetView* rt=nullptr;
    ID3D11ShaderResourceView* sr=nullptr;
    ID3D11UnorderedAccessView* ua=nullptr;
    bool ok=SUCCEEDED(device->CreateTexture2D(&d,nullptr,&tex)) &&
        SUCCEEDED(tex->SetPrivateDataInterface(budgetKey,charge)) &&
        SUCCEEDED(device->CreateRenderTargetView(tex,nullptr,&rt)) &&
        SUCCEEDED(device->CreateShaderResourceView(tex,nullptr,&sr)) &&
        (!(d.BindFlags&D3D11_BIND_UNORDERED_ACCESS) ||
          (SUCCEEDED(device->CreateUnorderedAccessView(tex,nullptr,&ua)) &&
           SUCCEEDED(res->SetPrivateDataInterface(uavKey,ua)))) &&
        SUCCEEDED(res->SetPrivateDataInterface(srvKey,sr)) &&
        SUCCEEDED(res->SetPrivateDataInterface(rtvKey,rt));
    if(!ok){
        res->SetPrivateDataInterface(uavKey,nullptr);
        res->SetPrivateDataInterface(srvKey,nullptr);
        if(rt) rt->Release();
    }
    if(ua) ua->Release();
    if(sr) sr->Release();
    if(tex) tex->Release();
    charge->Release();
    device->Release();
    return ok?rt:nullptr;
}
}
