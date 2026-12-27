// A reviewed compute producer may replay into u0. The original dispatch always runs.
constexpr GUID csKey={0x7efb2887,0x8c90,0x410a,{0x81,0x10,0x2f,0x32,0x51,0xc1,0x1f,0x11}};
using CS=ID3D11ComputeShader;
using MakeCS=HRESULT(STDMETHODCALLTYPE*)(Device*,const void*,SIZE_T,ID3D11ClassLinkage*,CS**);
using DispatchFn=void(STDMETHODCALLTYPE*)(Context*,UINT,UINT,UINT);
void *origCS=nullptr,*origDispatch=nullptr;
HRESULT STDMETHODCALLTYPE makeCS(Device* d,const void* data,SIZE_T size,ID3D11ClassLinkage* link,CS** out){
    auto hr=reinterpret_cast<MakeCS>(origCS)(d,data,size,link,out);
    if(FAILED(hr)||!out||!*out||link||!data||!size) return hr;
    auto p=gamehdr::ActiveProfile();
    bool crc=false;uint64_t hash=0;
    if(p && p->Dx11Eligible() && gamehdr::dx12::ParseRuleHash(p->dx11ComputeHash,&crc,&hash) &&
       crc && hash==gamehdr::dx12::HashCrc32(data,size)){
        (*out)->SetPrivateData(csKey,sizeof(hash),&hash);
        paired=true;
    }
    return hr;
}
void STDMETHODCALLTYPE dispatch(Context* c,UINT x,UINT y,UINT z){
    auto fn=reinterpret_cast<DispatchFn>(origDispatch);
    const auto tick=++serial;
    fn(c,x,y,z);
    if(!origCS || !x || !y || z!=1 || !g_settings.enabled || g_settings.hdrMode==3 ||
       (g_settings.hdrWorkMode!=0 && g_settings.hdrWorkMode!=2) || filter::CompareActive() ||
       c->GetType()!=D3D11_DEVICE_CONTEXT_IMMEDIATE) return;
    CS* shader=nullptr;UINT instances=0;
    c->CSGetShader(&shader,nullptr,&instances);
    if(!shader) return;
    uint64_t tag=0;UINT bytes=sizeof(tag);
    const auto hr=shader->GetPrivateData(csKey,&bytes,&tag);
    shader->Release();
    if(FAILED(hr)||instances) return;
    auto p=gamehdr::ActiveProfile();
    bool crc=false;uint64_t expected=0;
    if(!p||!p->Dx11Eligible()||(p->trialEnabled && g_settings.hdrWorkMode!=2)||(p->dx11Encoding && (!p->dx11Events || encoding<0))||!gamehdr::ActiveProfileConflictFree()||
       !gamehdr::dx12::ParseRuleHash(p->dx11ComputeHash,&crc,&expected)||!crc||expected!=tag) return;
    ID3D11UnorderedAccessView* views[8]={};
    c->CSGetUnorderedAccessViews(0,8,views);
    bool single=views[0]!=nullptr;
    for(UINT i=1;i<8;++i) if(views[i]){single=false;views[i]->Release();}
    if(!views[0]) return;
    D3D11_UNORDERED_ACCESS_VIEW_DESC desc{};
    views[0]->GetDesc(&desc);
    if(single && desc.ViewDimension==D3D11_UAV_DIMENSION_TEXTURE2D && desc.Format==DXGI_FORMAT_R8G8B8A8_UNORM){
        ID3D11Resource* original=nullptr;
        views[0]->GetResource(&original);
        if(auto rt=pair11::acquire(original)){
            rt->Release();
            if(auto clone=pair11::get<ID3D11UnorderedAccessView>(original,pair11::uavKey)){
                c->CSSetUnorderedAccessViews(0,1,&clone,nullptr);
                fn(c,x,y,z);
                c->CSSetUnorderedAccessViews(0,1,views,nullptr);
                ++hdrstats::submitted;
                const auto producer=uint32_t(tag);
                if(SUCCEEDED(original->SetPrivateData(pair11::producerKey,sizeof(producer),&producer)))
                    original->SetPrivateData(pair11::stampKey,sizeof(tick),&tick);
                clone->Release();
            }
        }
        original->Release();
    }
    views[0]->Release();
}

// Invalidate conservatively even if the write targets another resource.
template<unsigned Slot,class Signature> struct Mutation;
template<unsigned Slot,class C,class... Args>
struct Mutation<Slot,void(STDMETHODCALLTYPE C::*)(Args...)>{
    inline static void* trampoline=nullptr;
    static void STDMETHODCALLTYPE call(C* c,Args... args){
        if constexpr(Slot==48){
            auto invalidate=[](ID3D11Resource* dst,auto...){
                D3D11_RESOURCE_DIMENSION dim{};
                if(dst) dst->GetType(&dim);
                if(dim!=D3D11_RESOURCE_DIMENSION_BUFFER) ++serial;
            };
            invalidate(args...);
        } else ++serial;
        reinterpret_cast<void(STDMETHODCALLTYPE*)(C*,Args...)>(trampoline)(c,args...);
    }
};
template<class Attach> bool installWrites(Context* c,void** vt,void** dt,Attach attach){
    auto p=gamehdr::ActiveProfile();
    if(!p) return false;
    bool needsPair=false;
    for(auto& rule:p->shaders) needsPair|=rule.enabled && rule.dx11Pair;
    if(!needsPair) return true;
#define CFX_WATCH(index,name) {using W=Mutation<index,decltype(&Context::name)>; \
    if(!attach(vt[index],W::call,&W::trampoline)) return false;}
    CFX_WATCH(20,DrawIndexedInstanced)
    CFX_WATCH(21,DrawInstanced)
    CFX_WATCH(38,DrawAuto)
    CFX_WATCH(39,DrawIndexedInstancedIndirect)
    CFX_WATCH(40,DrawInstancedIndirect)
    CFX_WATCH(42,DispatchIndirect)
    CFX_WATCH(46,CopySubresourceRegion)
    CFX_WATCH(47,CopyResource)
    CFX_WATCH(48,UpdateSubresource)
    CFX_WATCH(50,ClearRenderTargetView)
    CFX_WATCH(51,ClearUnorderedAccessViewUint)
    CFX_WATCH(52,ClearUnorderedAccessViewFloat)
    CFX_WATCH(54,GenerateMips)
    CFX_WATCH(57,ResolveSubresource)
    CFX_WATCH(58,ExecuteCommandList)
#undef CFX_WATCH
    ID3D11DeviceContext1* extended=nullptr;
    if(SUCCEEDED(c->QueryInterface(IID_PPV_ARGS(&extended)))){
        auto table=*reinterpret_cast<void***>(extended);
        extended->Release();
#define CFX_EXT(index,name) {using W=Mutation<index,decltype(&ID3D11DeviceContext1::name)>; \
    if(!attach(table[index],W::call,&W::trampoline)) return false;}
        CFX_EXT(115,CopySubresourceRegion1)
        CFX_EXT(116,UpdateSubresource1)
        CFX_EXT(117,DiscardResource)
        CFX_EXT(118,DiscardView)
        CFX_EXT(132,ClearView)
        CFX_EXT(133,DiscardView1)
#undef CFX_EXT
    }
    return attach(vt[41],dispatch,&origDispatch) &&
        (p->dx11ComputeHash.empty() || attach(dt[18],makeCS,&origCS));
}
