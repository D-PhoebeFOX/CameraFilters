// Coverage only. Original UE shader supplies alpha, OM computes dst*(1-alpha).
// R tracks sprite coverage, G tracks the text candidate. No scene samples.
namespace ui_layer {
struct Variant {ID3D12PipelineState* mask; unsigned channel;};
std::unordered_map<ID3D12PipelineState*,Variant> variants;
std::atomic<bool> enabled{false};
ID3D12Resource* mask=nullptr;
ID3D12DescriptorHeap* rtv=nullptr;
UINT width=0,height=0,channels=0,reported=0;
#include "ue_coverage_history.inl"
CoverageHistory history;
void release(){
    enabled=false;history={};
    for(auto& p:variants){p.first->Release();p.second.mask->Release();}
    variants.clear();
    if(mask)mask->Release();
    if(rtv)rtv->Release();
    mask=nullptr;rtv=nullptr;width=height=channels=reported=0;
}
bool prepare(ID3D12Device* dev,UINT w,UINT h){
    if(mask)return width==w&&height==h;
    if(!w||!h||w>8192||h>8192||variants.empty())return false;
    D3D12_DESCRIPTOR_HEAP_DESC hd{};hd.Type=D3D12_DESCRIPTOR_HEAP_TYPE_RTV;hd.NumDescriptors=1;
    if(!rtv&&FAILED(dev->CreateDescriptorHeap(&hd,IID_PPV_ARGS(&rtv))))return false;
    D3D12_HEAP_PROPERTIES hp{};hp.Type=D3D12_HEAP_TYPE_DEFAULT;
    D3D12_RESOURCE_DESC d{};d.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    d.Width=w;d.Height=h;d.DepthOrArraySize=d.MipLevels=d.SampleDesc.Count=1;
    d.Flags=D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;d.Format=DXGI_FORMAT_R8G8_UNORM;
    if(FAILED(dev->CreateCommittedResource(&hp,D3D12_HEAP_FLAG_NONE,&d,D3D12_RESOURCE_STATE_RENDER_TARGET,
                                         nullptr,IID_PPV_ARGS(&mask))))return false;
    dev->CreateRenderTargetView(mask,nullptr,replay::cpu(rtv));width=w;height=h;
    return true;
}
void capture(ID3D12GraphicsCommandList* list,ListState& st,UINT n,UINT first,INT base,UINT instance){
    std::lock_guard<std::recursive_mutex> lk(g_mutex);
    auto it=variants.find(st.origPso);
    if(it==variants.end()||!mask||!enabled)return;
    std::lock_guard<std::recursive_mutex> timerLock(replay::lock);
    replay::Measure measurement(list,true);
    auto target=replay::cpu(rtv);
    if(!channels){
        const float one[4]={1,1,1,1};
        list->ClearRenderTargetView(target,one,0,nullptr);
    }
    replay::binding=true;
    list->OMSetRenderTargets(1,&target,FALSE,nullptr);
    g_origSetPso(list,it->second.mask);
    g_origDrawIndexed(list,n,1,first,base,instance);
    g_origSetPso(list,st.origPso);
    list->OMSetRenderTargets(1,&st.replayRtv,FALSE,nullptr);
    replay::binding=false;
    channels|=it->second.channel;
    if((reported&channels)!=channels){
        reported|=channels;
        logg::Write("UE coverage draw channels=%u %ux%u count=%u",channels,width,height,n);
    }
}
}
