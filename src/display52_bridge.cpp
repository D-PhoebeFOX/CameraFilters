#include "display52_bridge.h"
#include "display52.h"
#include "native81.h"
#include "filter.h"
#include "settings.h"
#include <memory>
#include <atomic>
#include <mutex>
#include "game_hdr_d3d12.h"
#include <d3d12.h>
#include <d3d11on12.h>

namespace cfx::display52 {
namespace {
struct Lut { std::vector<float> rgb; int n=0; uint64_t gen=0; };
struct Snapshot { Controls controls; std::shared_ptr<const Lut> lut; };
std::shared_ptr<const Snapshot> published;
std::atomic<State> current{State::Missing};
std::atomic<ULONGLONG> last{0};
std::atomic<bool> active{false};
std::mutex writer;
const struct Field {const char* name;float Controls::*value;} fields[]={
    {"Display52Bottom",&Controls::bottom},{"Display52EV",&Controls::ev},{"Display52Contrast",&Controls::contrast},
    {"Display52Saturation",&Controls::saturation},{"Display52Lut",&Controls::strength},
    {"Display52Edge",&Controls::edge},{"Display52White",&Controls::white}
};
Grade grade(const Controls& c){
    return {c.ev,c.contrast,c.saturation,c.strength,c.edge,c.white/80.f};
}
// Lifetime follows the actual DXGI object. DX12 wrappers must be dropped before ResizeBuffers.
constexpr GUID cacheKey{0xcbd3b806,0x51a4,0x4126,{0x8d,0x30,0xba,0x31,0x95,0xdb,0xd6,0xd4}};
std::atomic<IDXGISwapChain*> owner{nullptr};
// A recognised UI shader can only snapshot the previously observed primary back buffer.
constexpr GUID markerKey{0x5823c5f1,0x9421,0x4227,{0xa5,0x41,0x27,0xdc,0x50,0xb6,0x40,0x53}};
constexpr GUID sceneKey{0x5f2de661,0xd4d2,0x42e9,{0x95,0x8c,0x71,0x92,0x2d,0x54,0x47,0x39}};
constexpr GUID readyKey{0xc563927d,0x5591,0x4fa1,{0x8b,0x27,0x21,0x8e,0xba,0x75,0x23,0x24}};
using UiRegister=void(*)(bool(*)(const void*,SIZE_T),void(*)(ID3D11DeviceContext*,ID3D11PixelShader*));
UiRegister uiRegister=nullptr;
std::vector<uint32_t> uiHashes;
std::atomic<bool> marked{false};
std::atomic<ULONGLONG> uiLast{0};
bool identify(const void* bytes,SIZE_T size) noexcept {
    if(!bytes||!size)return false;
    auto hash=gamehdr::dx12::HashCrc32(bytes,size);
    if(std::find(uiHashes.begin(),uiHashes.end(),hash)==uiHashes.end())return false;
    marked=true;
    return true;
}
void capture(ID3D11DeviceContext* ctx,ID3D11PixelShader* ps) noexcept {
    if(!marked.load(std::memory_order_relaxed))return;
    UINT marker=0,n=sizeof(marker);
    if(FAILED(ps->GetPrivateData(markerKey,&n,&marker))||!marker||ctx->GetType()!=D3D11_DEVICE_CONTEXT_IMMEDIATE)return;
    ComPtr<ID3D11RenderTargetView> rt;ctx->OMGetRenderTargets(1,&rt,nullptr);
    if(!rt)return;
    ComPtr<ID3D11Resource> target;rt->GetResource(&target);
    UINT ready=1;n=sizeof(ready);
    if(FAILED(target->GetPrivateData(readyKey,&n,&ready))||ready)return;
    ComPtr<ID3D11Texture2D> scene;n=sizeof(void*);
    if(FAILED(target->GetPrivateData(sceneKey,&n,scene.GetAddressOf()))||!scene)return;
    ctx->CopyResource(scene.Get(),target.Get());
    ready=1;target->SetPrivateData(readyKey,sizeof(ready),&ready);
}
ComPtr<ID3D11Texture2D> consumeScene(ID3D11Texture2D* bb){
    ComPtr<ID3D11Texture2D> scene;
    UINT ready=0,n=sizeof(ready);
    if(FAILED(bb->GetPrivateData(readyKey,&n,&ready))){
        D3D11_TEXTURE2D_DESC t{};bb->GetDesc(&t);
        if(t.SampleDesc.Count!=1||t.ArraySize!=1||t.MipLevels!=1||
           (t.Format!=DXGI_FORMAT_R16G16B16A16_FLOAT&&t.Format!=DXGI_FORMAT_R10G10B10A2_UNORM))return {};
        t.BindFlags=D3D11_BIND_SHADER_RESOURCE;t.MiscFlags=t.CPUAccessFlags=0;t.Usage=D3D11_USAGE_DEFAULT;
        ComPtr<ID3D11Device> d;bb->GetDevice(&d);
        if(FAILED(d->CreateTexture2D(&t,nullptr,&scene))||FAILED(bb->SetPrivateDataInterface(sceneKey,scene.Get())))return {};
        ready=0;
    }else if(ready){
        n=sizeof(void*);bb->GetPrivateData(sceneKey,&n,scene.GetAddressOf());
    }
    UINT reset=0;bb->SetPrivateData(readyKey,sizeof(reset),&reset);
    return ready?scene:ComPtr<ID3D11Texture2D>{};
}
struct Cache final : IUnknown {
    std::atomic<ULONG> refs{1};
    IDXGISwapChain* identity;
    Pass pass;
    ComPtr<ID3D11On12Device> interop;
    ComPtr<ID3D11DeviceContext> ctx;
    ComPtr<ID3D12CommandQueue> queue;
    ComPtr<ID3D11Texture2D> wrapped[16];
    std::shared_ptr<const Lut> uploaded;
    explicit Cache(IDXGISwapChain* s):identity(s){}
    ~Cache(){
        if(ctx){
            for(auto& item:wrapped)item.Reset();
            ctx->Flush();
        }
        auto old=identity;owner.compare_exchange_strong(old,nullptr);}
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id,void** p) override {
        if(!p)return E_POINTER;
        *p=nullptr;
        if(id!=__uuidof(IUnknown))return E_NOINTERFACE;
        *p=static_cast<IUnknown*>(this); AddRef();return S_OK;
    }
    ULONG STDMETHODCALLTYPE AddRef() override {return ++refs;}
    ULONG STDMETHODCALLTYPE Release() override {auto left=--refs;if(!left)delete this;return left;}
};
#ifdef CFX_DISPLAY52_TEST
using Observer=void(*)(IDXGISwapChain*,unsigned);
Observer observer=nullptr;
using Sample=void(*)(ID3D11Texture2D*,unsigned,bool);
Sample sample12=nullptr;
extern "C" __declspec(dllexport) void CF52TestSample(Sample fn){sample12=fn;}
#endif
State render(IDXGISwapChain* sc,unsigned space,const Snapshot& s,ID3D12CommandQueue* queue,ID3D11Texture2D* mask){
    ComPtr<Cache> cache;
    UINT bytes=sizeof(Cache*);
    if(FAILED(sc->GetPrivateData(cacheKey,&bytes,cache.GetAddressOf()))||!cache){
        cache.Attach(new Cache(sc));
        ComPtr<ID3D11Device> device;
        if(queue){
            ComPtr<ID3D12Device> dev;
            IUnknown* queues[]={queue};
            D3D12_COMMAND_QUEUE_DESC desc{};queue->GetDesc(&desc);if(desc.Type!=D3D12_COMMAND_LIST_TYPE_DIRECT||
               FAILED(queue->GetDevice(IID_PPV_ARGS(&dev)))||
               FAILED(D3D11On12CreateDevice(dev.Get(),0,nullptr,0,queues,1,0,&device,&cache->ctx,nullptr))||
               FAILED(device.As(&cache->interop)))return State::Error;
            cache->queue=queue;
        }else if(FAILED(sc->GetDevice(IID_PPV_ARGS(&device))))return State::Error;
        if(device->GetCreationFlags()&D3D11_CREATE_DEVICE_SINGLETHREADED)return State::Error;
        if(!cache->pass.init(device.Get())||FAILED(sc->SetPrivateDataInterface(cacheKey,cache.Get())))return State::Error;
    }
    if(cache->identity!=sc||cache->queue.Get()!=queue)return State::Error;
    ComPtr<ID3D11Texture2D> bb;
    struct ReleaseWrapped {
        Cache* c;
        ComPtr<ID3D11Texture2D>& tex;
        bool acquired=false;
        ~ReleaseWrapped(){
            if(!acquired)return;
            ID3D11Resource* r[]={tex.Get()};
            c->interop->ReleaseWrappedResources(r,1);
            tex.Reset();c->ctx->Flush();
        }
    } release{cache.Get(),bb};
    if(queue){
        ComPtr<IDXGISwapChain3> chain;
        ComPtr<ID3D12Resource> target;
        D3D11_RESOURCE_FLAGS flags{};flags.BindFlags=D3D11_BIND_RENDER_TARGET;
        if(FAILED(sc->QueryInterface(IID_PPV_ARGS(&chain))))return State::Error;
        const UINT index=chain->GetCurrentBackBufferIndex();
        if(index>=16)return State::Unsupported;
        auto& slot=cache->wrapped[index];
        if(!slot){
            if(FAILED(chain->GetBuffer(index,IID_PPV_ARGS(&target)))||
               FAILED(cache->interop->CreateWrappedResource(target.Get(),&flags,D3D12_RESOURCE_STATE_PRESENT,
                   D3D12_RESOURCE_STATE_PRESENT,IID_PPV_ARGS(&slot))))return State::Error;
        }
        bb=slot;
        ID3D11Resource* r[]={bb.Get()};
        cache->interop->AcquireWrappedResources(r,1);release.acquired=true;
    }else if(FAILED(sc->GetBuffer(0,IID_PPV_ARGS(&bb))))return State::Error;
    if(s.controls.strength>0 && cache->uploaded!=s.lut){
        if(!s.lut||!cache->pass.upload(s.lut->rgb,s.lut->n))return State::Error;
        cache->uploaded=s.lut;
    }
#ifdef CFX_DISPLAY52_TEST
    if(queue&&sample12)sample12(bb.Get(),space,false);
#endif
    ComPtr<ID3D11Texture2D> scene;
    if(!queue&&uiRegister&&marked){
        if(s.controls.autoUi)scene=consumeScene(bb.Get());
        else {
            UINT ready=0,bytes=sizeof(ready);
            if(SUCCEEDED(bb->GetPrivateData(readyKey,&bytes,&ready))){
                bb->SetPrivateDataInterface(sceneKey,nullptr);bb->SetPrivateData(readyKey,0,nullptr);
            }
        }
    }
    auto result=cache->pass.draw(bb.Get(),space,grade(s.controls),s.controls.bottom,
        mask?mask:scene.Get(),!mask&&scene);
#ifdef CFX_DISPLAY52_TEST
    if(queue&&sample12)sample12(bb.Get(),space,true);
#endif
    if(result==Result::Unsupported)return State::Unsupported;
    if(result!=Result::Applied)return State::Error;
    if(scene&&!mask)uiLast=GetTickCount64();
    return space==DXGI_COLOR_SPACE_RGB_FULL_G10_NONE_P709?State::Linear:State::PQ;
}
void present(IDXGISwapChain* sc,unsigned space,ID3D12CommandQueue* queue) noexcept {
#ifdef CFX_DISPLAY52_TEST
    struct Observe {IDXGISwapChain* s;unsigned cs;~Observe(){if(observer)observer(s,cs);}} notify{sc,space};
#endif
    if(!sc)return;
    // Optional per-present UI coverage from a DX11 integration. Never reuse last frame's mask.
    ComPtr<ID3D11Texture2D> mask;
    if(!queue){
        constexpr GUID key{0x65427291,0x360c,0x4493,{0x91,0xd2,0xe6,0x56,0x81,0xec,0x29,0x72}};
        ComPtr<IUnknown> item;
        UINT bytes=sizeof(IUnknown*);
        if(SUCCEEDED(sc->GetPrivateData(key,&bytes,item.GetAddressOf()))&&item){
            sc->SetPrivateDataInterface(key,nullptr);
            if(FAILED(item.As(&mask)))return;
        }
    }
    if(!active.load(std::memory_order_acquire)){
        if(owner.load()==sc){
            if(uiRegister&&!queue){
                ComPtr<ID3D11Texture2D> bb;
                if(SUCCEEDED(sc->GetBuffer(0,IID_PPV_ARGS(&bb)))){
                    bb->SetPrivateDataInterface(sceneKey,nullptr);bb->SetPrivateData(readyKey,0,nullptr);
                }
            }
            sc->SetPrivateDataInterface(cacheKey,nullptr);
        }
        return;
    }
    try{
        if(owner.load()!=sc){
            if(owner.load())return;
            DXGI_SWAP_CHAIN_DESC d{};
            if(FAILED(sc->GetDesc(&d))||!d.OutputWindow||GetAncestor(d.OutputWindow,GA_ROOT)!=d.OutputWindow||
               (GetWindowLongPtrW(d.OutputWindow,GWL_EXSTYLE)&WS_EX_TOOLWINDOW))return;
#ifndef CFX_DISPLAY52_TEST
            if(!IsWindowVisible(d.OutputWindow)||GetAncestor(GetForegroundWindow(),GA_ROOT)!=d.OutputWindow)return;
#endif
            IDXGISwapChain* empty=nullptr;
            if(!owner.compare_exchange_strong(empty,sc))return;
        }
        auto s=std::atomic_load(&published);
        if(!s||!s->controls.enabled||grade(s->controls).neutral())return;
        current=render(sc,space,*s,queue,mask.Get());
        last=GetTickCount64();
    }catch(...){current=State::Error;}
    if(current==State::Error){
        active=false;
        sc->SetPrivateDataInterface(cacheKey,nullptr);
        auto old=sc;owner.compare_exchange_strong(old,nullptr);
    }
}
}
bool hasUiRules(){return uiRegister!=nullptr;}
bool uiCaptured(){auto stamp=uiLast.load();return stamp&&GetTickCount64()-stamp<1500;}
Controls values(){auto s=std::atomic_load(&published);return s?s->controls:Controls{};}
State status(){
    State st=current.load();
    if((st==State::Linear||st==State::PQ)&&GetTickCount64()-last.load()>5000)return State::Waiting;
    return st;
}
void publish(Controls c,bool persist){
    std::lock_guard<std::mutex> lock(writer);
    if(!grade(c).valid()||!(c.bottom>=0&&c.bottom<=40))c={};
    auto old=std::atomic_load(&published);
    auto next=std::make_shared<Snapshot>();
    next->controls=c;
    if(c.strength>0){
        if(old&&old->lut&&old->lut->gen==filter::detail::LutGeneration())next->lut=old->lut;
        else if(!filter::LutSnapshotIsBaked()){
            auto lut=std::make_shared<Lut>();
            filter::detail::GetLutSnapshot(lut->rgb,lut->n,lut->gen);
            if(lut->n>=2 && lut->n<=128)next->lut=lut;
        }
        if(!next->lut)next->controls.strength=0;
    }
    if(persist){
        for(auto& f:fields)if(!old||old->controls.*f.value!=next->controls.*f.value)
            settings::SetGameFloat(f.name,next->controls.*f.value);
        if(!old||old->controls.autoUi!=c.autoUi)settings::SetGameFloat("Display52AutoUI",c.autoUi?1:0);
        if(!old||old->controls.enabled!=c.enabled)settings::SetGameFloat("Display52Enable",c.enabled?1:0);
    }
    bool on=c.enabled&&!grade(next->controls).neutral();
    std::atomic_store(&published,std::shared_ptr<const Snapshot>(next));
    current=on?State::Waiting:State::Off;active=on;
    if(!on||!c.autoUi)uiLast=0;
    if(uiRegister)uiRegister(identify,on&&c.autoUi?capture:nullptr);
}
void refreshLut(){publish(values(),false);}
void attach(){
    if(native81::state!=native81::Native||!native81::runtimeHandle)return;
    using Register=void(*)(void(*)(IDXGISwapChain*,unsigned));
    auto set=reinterpret_cast<Register>(GetProcAddress(native81::runtimeHandle,"CF52SetPass"));
    if(!set)return;
    auto name=native81::candidateName();
    std::wstring id(name.begin(),name.end());
    auto index=native81::candidate+L"..\\catalog.ini";
    wchar_t expected[80]{},actual[80]{};
    if(GetPrivateProfileStringW(L"Display52",id.c_str(),L"",expected,80,index.c_str())!=64||
       GetPrivateProfileStringW(L"SHA256",id.c_str(),L"",actual,80,index.c_str())!=64||
       _wcsicmp(expected,actual))return;
    wchar_t hashes[256]{};
    if(GetPrivateProfileStringW(L"Display52UI",id.c_str(),L"",hashes,256,index.c_str())){
        wchar_t* token=nullptr;
        for(auto h=wcstok(hashes,L",",&token);h;h=wcstok(nullptr,L",",&token)){
            if(wcslen(h)==8&&wcsspn(h,L"0123456789abcdefABCDEF")==8)uiHashes.push_back(wcstoul(h,nullptr,16));
        }
        if(!uiHashes.empty())uiRegister=reinterpret_cast<UiRegister>(GetProcAddress(native81::runtimeHandle,"CF52Ui"));
    }
    Controls c;
    for(auto& f:fields)c.*f.value=settings::GetGameFloat(f.name,c.*f.value);
    c.autoUi=settings::GetGameFloat("Display52AutoUI",0)==1;
    c.enabled=settings::GetGameFloat("Display52Enable",0)==1;
    publish(c,false);
    set([](IDXGISwapChain* sc,unsigned space){present(sc,space,nullptr);});
    using Register12=void(*)(decltype(&present));
    auto dx12=reinterpret_cast<Register12>(GetProcAddress(native81::runtimeHandle,"CF52SetDX12"));
    wchar_t approved[80]{};
    using RegisterReset=void(*)(void(*)(IDXGISwapChain*));
    auto reset=reinterpret_cast<RegisterReset>(GetProcAddress(native81::runtimeHandle,"CF52SetReset"));
    if(reset&&dx12&&GetPrivateProfileStringW(L"Display52DX12",id.c_str(),L"",approved,80,index.c_str())==64&&
       !_wcsicmp(actual,approved)){
        reset([](IDXGISwapChain* sc){if(sc)sc->SetPrivateDataInterface(cacheKey,nullptr);});
        dx12(present);
    }
}
#ifdef CFX_DISPLAY52_TEST
extern "C" __declspec(dllexport) bool CF52TestObserve(Observer fn){
    observer=fn;return status()!=State::Missing;
}
#endif
}
