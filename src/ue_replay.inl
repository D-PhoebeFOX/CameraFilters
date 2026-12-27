// Included inside gamehdr::dx12 anonymous namespace. GPU-only replay of a
// 32^3 UE graphics LUT. All resources have a stable lifetime until teardown.
namespace replay {
D3D12_CPU_DESCRIPTOR_HANDLE cpu(ID3D12DescriptorHeap* heap){
    D3D12_CPU_DESCRIPTOR_HANDLE h{};
    heap->GetCPUDescriptorHandleForHeapStart(&h);
    return h;
}
D3D12_GPU_DESCRIPTOR_HANDLE gpu(ID3D12DescriptorHeap* heap){
    D3D12_GPU_DESCRIPTOR_HANDLE h{};
    heap->GetGPUDescriptorHandleForHeapStart(&h);
    return h;
}
using Params = std::array<float,24>;
struct Slot {
    ID3D12Resource *game=nullptr, *input=nullptr, *native=nullptr, *output=nullptr;
    ID3D12DescriptorHeap *rtv=nullptr, *table=nullptr;
    bool valid=false,fresh=false, live=false, known=false, reported=false;
    D3D12_RESOURCE_STATES state=D3D12_RESOURCE_STATE_COMMON;
    ID3D12PipelineState* compute=nullptr; // borrowed from replay pipelines
    Params last{};
    ~Slot(){
        if(table)table->Release();
        if(rtv)rtv->Release();
        for(auto p:{game,input,native,output})if(p)p->Release();
    }
};
std::recursive_mutex lock;
std::vector<uint8_t> capture;
ID3D12RootSignature* root=nullptr;
ID3D12PipelineState* pipeline=nullptr;
std::unordered_map<uint32_t,std::vector<uint8_t>> gridCaptures;
std::unordered_map<uint32_t,ID3D12PipelineState*> variants;
std::atomic<ID3D12Resource*> tracked[8]{};
std::atomic<bool> ready{false};
std::unordered_map<ID3D12Resource*,std::unique_ptr<Slot>> slots;
std::unordered_map<SIZE_T,Slot*> handles;
thread_local bool binding=false;
Params params{};
bool requested=false, didWork=false, autoPeak=false;
std::atomic<bool> timing{false};
// Resolve on the game DIRECT list. Recycle slots after delayed readback
// under the same-queue submission assumption as the UE LUT copies.
constexpr UINT maxSamples=1024;
UINT written=0,consumed=0;
ID3D12QueryHeap* queries=nullptr;
ID3D12Resource* readback=nullptr;
bool isUi[maxSamples]={};
struct Measure {
    ID3D12GraphicsCommandList* list;
    UINT start=0;
    Measure(ID3D12GraphicsCommandList* cl,bool ui):list(nullptr){
        if(!timing||!queries||!readback||written-consumed>=maxSamples||
           cl->GetType()!=D3D12_COMMAND_LIST_TYPE_DIRECT)return;
        list=cl;start=(written%maxSamples)*2;isUi[start/2]=ui;
        list->EndQuery(queries,D3D12_QUERY_TYPE_TIMESTAMP,start);
    }
    ~Measure(){
        if(!list)return;
        list->EndQuery(queries,D3D12_QUERY_TYPE_TIMESTAMP,start+1);
        list->ResolveQueryData(queries,D3D12_QUERY_TYPE_TIMESTAMP,start,2,readback,start*sizeof(UINT64));
        ++written;
    }
};
void release(){
    std::lock_guard<std::recursive_mutex> guard(lock);
    ready=false;for(auto& r:tracked)r.store(nullptr);handles.clear();slots.clear();capture.clear();
    if(queries)queries->Release();
    if(readback)readback->Release();
    queries=nullptr;readback=nullptr;written=consumed=0;timing=false;
    if(root)root->Release();
    for(auto& v:variants)v.second->Release();
    variants.clear();gridCaptures.clear();
    if(pipeline)pipeline->Release();
    root=nullptr;pipeline=nullptr;requested=false;
}
bool allowNativeClone=false;
UINT edge=32;
uint32_t lutCrc=0,graphicCrc=0,textCrc=0;
uint32_t parseCrc(const std::string& s){
    if(s.size()!=8 || s.find_first_not_of("0123456789abcdefABCDEF")!=std::string::npos)return 0;
    return static_cast<uint32_t>(std::strtoul(s.c_str(),nullptr,16));
}
bool compatible(const profile::Profile& p){
    if(p.replaySize!=16 && p.replaySize!=32 && p.replaySize!=64)return false;
    const auto hash=parseCrc(p.replayHash);
    if(!hash || !p.UsesUeLut() || !p.replayLut)return false;
    for(const auto& r:p.shaders){
        if(r.enabled && r.status=="converted" && r.stage=="ps" && r.hash.rfind("crc32:",0)==0 &&
           parseCrc(r.hash.substr(6))==hash && !r.ueVersion.empty() &&
           cfx::uehdr::MatchesVersion(p.ueVersion,r.ueVersion))return true;
    }
    return false;
}
void init(ID3D12Device* dev,const profile::Profile& p){
    if(!g_ueUpgrade || !g_ueReplace || !compatible(p))return;
    allowNativeClone=p.nativeLutClone;
    edge=static_cast<UINT>(p.replaySize);
    lutCrc=parseCrc(p.replayHash);
    graphicCrc=parseCrc(p.uiGraphicHash);textCrc=parseCrc(p.uiTextHash);
    if(!graphicCrc||!textCrc||graphicCrc==textCrc||graphicCrc==lutCrc||textCrc==lutCrc)
        graphicCrc=textCrc=0;
    logg::Write("UE profile version=%s LUT=%08X UI=%s",p.ueVersion.c_str(),lutCrc,graphicCrc?"coverage":"stable");
    std::vector<uint8_t> cs;
    const auto path=Widen(p.dir)+L"/shaders/replay_"+Widen(p.replayHash)+(edge==32?L"_":L"_"+std::to_wstring(edge)+L"_");
    if(!ReadProfileBytes(p,path+L"ps.cso",&capture)||!ReadProfileBytes(p,path+L"cs.cso",&cs))return;
    D3D12_COMPUTE_PIPELINE_STATE_DESC d{};
    HRESULT hr=dev->CreateRootSignature(0,cs.data(),cs.size(),IID_PPV_ARGS(&root));
    if(SUCCEEDED(hr)){
        d.pRootSignature=root;d.CS={cs.data(),cs.size()};
        hr=dev->CreateComputePipelineState(&d,IID_PPV_ARGS(&pipeline));
    }
    if(FAILED(hr)){logg::Write("UE replay init failed hr=%08lx",hr);release();return;}
    // A variant may share the capture shader only for an identical compiled layout.
    for(const auto& r:p.shaders){
        if(!r.enabled || r.status!="converted" || r.stage!="ps" || r.hash.rfind("crc32:",0)!=0 ||
           r.ueVersion.empty() || !cfx::uehdr::MatchesVersion(p.ueVersion,r.ueVersion))continue;
        auto id=parseCrc(r.hash.substr(6));
        if(!id||id==lutCrc||variants.count(id))continue;
        wchar_t hex[9]={};
        swprintf(hex,9,L"%08X",id);
        auto prefix=Widen(p.dir)+L"/shaders/replay_"+hex+(edge==32?L"_":L"_"+std::to_wstring(edge)+L"_");
        std::vector<uint8_t> ps,code;
        // Grid builders sample distinct game textures but store the same linear RGB layout.
        if(p.replayGrid){
            if(!ReadProfileBytes(p,prefix+L"ps.cso",&ps)){release();return;}
            gridCaptures.emplace(id,std::move(ps));
            continue;
        }
        if(!ReadProfileBytes(p,prefix+L"ps.cso",&ps)||ps!=capture||!ReadProfileBytes(p,prefix+L"cs.cso",&code))continue;
        d.CS={code.data(),code.size()};
        ID3D12PipelineState* variant=nullptr;
        if(SUCCEEDED(dev->CreateComputePipelineState(&d,IID_PPV_ARGS(&variant))) && variant)
            variants.emplace(id,variant);
    }
    logg::Write("UE replay compatible builders=%zu",1+variants.size()+gridCaptures.size());
    D3D12_QUERY_HEAP_DESC qh{};qh.Type=D3D12_QUERY_HEAP_TYPE_TIMESTAMP;qh.Count=2*maxSamples;
    if(SUCCEEDED(dev->CreateQueryHeap(&qh,IID_PPV_ARGS(&queries)))){
        D3D12_HEAP_PROPERTIES hp{};hp.Type=D3D12_HEAP_TYPE_READBACK;
        D3D12_RESOURCE_DESC b{};b.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;b.Width=maxSamples*16;
        b.Height=b.DepthOrArraySize=b.MipLevels=b.SampleDesc.Count=1;b.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
        dev->CreateCommittedResource(&hp,D3D12_HEAP_FLAG_NONE,&b,D3D12_RESOURCE_STATE_COPY_DEST,nullptr,IID_PPV_ARGS(&readback));
    }
    ready=true;
    logg::Write("UE replay initialized (GPU constants, native backup, %u^3 FP16)",edge);
}
void watch(ID3D12Device* dev,ID3D12Resource* game,const D3D12_RESOURCE_DESC& d){
    if(!ready||resource_upgrade::ThreadBypass()||d.Dimension!=D3D12_RESOURCE_DIMENSION_TEXTURE3D||d.Width!=edge||d.Height!=edge||
       d.DepthOrArraySize!=edge||d.MipLevels!=1||d.Format!=DXGI_FORMAT_R16G16B16A16_FLOAT||
       !(d.Flags&D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET))return;
    std::lock_guard<std::recursive_mutex> guard(lock);
    if(!ready||slots.size()>=8||slots.count(game))return;
    // Native FP16 volumes need no format rewriting. Keep room for upgraded
    // resources and only capture a native target when a matched LUT PSO draws.
    const bool native=!resource_upgrade::IsUpgradedTexture3D(game);
    if(native && (!allowNativeClone || slots.size()>=2 ||
       (d.Flags&D3D12_RESOURCE_FLAG_DENY_SHADER_RESOURCE)))return;
    struct Bypass { bool old=resource_upgrade::ThreadBypass();
        Bypass(){resource_upgrade::SetThreadBypass(true);}
        ~Bypass(){resource_upgrade::SetThreadBypass(old);} } bypass;
    auto item=std::make_unique<Slot>();auto& a=*item;
    D3D12_HEAP_PROPERTIES hp{};hp.Type=D3D12_HEAP_TYPE_DEFAULT;hp.CreationNodeMask=hp.VisibleNodeMask=1;
    auto make=[&](ID3D12Resource** res,DXGI_FORMAT fmt,D3D12_RESOURCE_FLAGS flags,D3D12_RESOURCE_STATES state){
        auto desc=d;desc.Format=fmt;desc.Flags=flags;
        return SUCCEEDED(dev->CreateCommittedResource(&hp,D3D12_HEAP_FLAG_NONE,&desc,state,nullptr,IID_PPV_ARGS(res)));
    };
    if(!make(&a.input,DXGI_FORMAT_R32G32B32A32_UINT,D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET,D3D12_RESOURCE_STATE_RENDER_TARGET)||
       !make(&a.native,d.Format,D3D12_RESOURCE_FLAG_NONE,D3D12_RESOURCE_STATE_COPY_DEST)||
       !make(&a.output,d.Format,D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS,D3D12_RESOURCE_STATE_UNORDERED_ACCESS))return;
    D3D12_DESCRIPTOR_HEAP_DESC hd{};hd.Type=D3D12_DESCRIPTOR_HEAP_TYPE_RTV;hd.NumDescriptors=1;
    if(FAILED(dev->CreateDescriptorHeap(&hd,IID_PPV_ARGS(&a.rtv))))return;
    dev->CreateRenderTargetView(a.input,nullptr,cpu(a.rtv));
    hd.Type=D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;hd.Flags=D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;hd.NumDescriptors=2;
    if(FAILED(dev->CreateDescriptorHeap(&hd,IID_PPV_ARGS(&a.table))))return;
    auto h=cpu(a.table);
    dev->CreateShaderResourceView(a.input,nullptr,h);
    h.ptr+=dev->GetDescriptorHandleIncrementSize(hd.Type);
    dev->CreateUnorderedAccessView(a.output,nullptr,nullptr,h);
    game->AddRef();a.game=game;slots[game]=std::move(item);tracked[slots.size()-1].store(game);
    logg::Write("UE replay volume registered count=%zu nativeClone=%d",slots.size(),int(native));
}
void configure(const std::map<std::string,double>& v,bool on){
    if(!ready)return;
    auto get=[&](const char* k,float def,float lo,float hi){
        auto it=v.find(k);
        return it!=v.end()&&std::isfinite(it->second)?std::clamp(float(it->second),lo,hi):def;
    };
    // Profile values are already normalized to upstream shader units.
    std::lock_guard<std::recursive_mutex> guard(lock);
    autoPeak=get("ueAutoPeak",0,0,1)>=.5f;
    requested=on && get("toneMapType",3,0,4)==3;
    params={3,get("toneMapPeakNits",1000,100,4000),get("toneMapGameNits",203,100,500),
        get("toneMapUINits",203,40,500),std::round(get("toneMapGammaCorrection",1,0,2)),std::round(get("toneMapHueProcessor",0,0,2)),
        get("colorGradeStrength",1,0,1),get("colorGradeExposure",1,.25f,4),
        get("colorGradeHighlights",1,.05f,2),get("colorGradeShadows",1,.05f,2),
        get("colorGradeContrast",1,.05f,2),get("colorGradeSaturation",1,0,2),
        get("colorGradeHighlightSaturation",1,0,2),get("colorGradeBlowout",0,0,.95f),
        get("colorGradeFlare",0,0,.3f),get("renoDrtWhiteClip",65,0,100),0,
        get("toneMapHueCorrection",100,0,100)*.01f,get("colorGradeSaturationCorrection",1,0,1),
        get("colorGradeBlowoutRestoration",.5f,0,1),get("colorGradeHueShift",.5f,0,1),0};
    if(params[15]<.01f)params[15]=65;
}
bool record(ID3D12GraphicsCommandList* cl,float peak,bool enabled){
    if(!ready)return false;
    std::lock_guard<std::recursive_mutex> guard(lock);
    didWork=false;
    auto next=params;
    next[1]=uehdr::ResolvePeak(next[1],autoPeak,peak);
    next[2]=std::min(next[2],next[1]);
    // The backbuffer was rendered BEFORE these copies. Only suppress the
    // present tone mapper when the game was already sampling a live LUT.
    bool applied=false;
    auto transition=[&](ID3D12Resource* r,D3D12_RESOURCE_STATES before,D3D12_RESOURCE_STATES after){
        if(before==after)return;
        D3D12_RESOURCE_BARRIER b{};b.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        b.Transition={r,D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,before,after};
        cl->ResourceBarrier(1,&b);
    };
    for(auto& pair:slots){
        auto& a=*pair.second;
        if(!a.fresh&&!a.valid)continue;
        const bool want=enabled&&requested;
        if(!a.known||!(a.state&(D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE|D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE)))continue;
        if(a.fresh){
            a.reported=false;
            didWork=true;
            transition(a.game,a.state,D3D12_RESOURCE_STATE_COPY_SOURCE);
            cl->CopyResource(a.native,a.game);
            transition(a.game,D3D12_RESOURCE_STATE_COPY_SOURCE,a.state);
            a.live=false;a.fresh=false;a.valid=true;
        }
        if(!want){
            if(a.live){
                didWork=true;
                transition(a.native,D3D12_RESOURCE_STATE_COPY_DEST,D3D12_RESOURCE_STATE_COPY_SOURCE);
                transition(a.game,a.state,D3D12_RESOURCE_STATE_COPY_DEST);
                cl->CopyResource(a.game,a.native);
                transition(a.game,D3D12_RESOURCE_STATE_COPY_DEST,a.state);
                transition(a.native,D3D12_RESOURCE_STATE_COPY_SOURCE,D3D12_RESOURCE_STATE_COPY_DEST);
                a.live=false;a.reported=false;logg::Write("UE replay restored original LUT");
            }
            continue;
        }
        applied |= a.live;
        if(a.live&&a.last==next)continue;
        didWork=true;
        transition(a.input,D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
        cl->SetDescriptorHeaps(1,&a.table);
        cl->SetComputeRootSignature(root);
        cl->SetComputeRoot32BitConstants(0,24,next.data(),0);
        cl->SetComputeRootDescriptorTable(1,gpu(a.table));
        cl->SetPipelineState(a.compute ? a.compute : pipeline);
        cl->Dispatch(edge/4,edge/4,edge/4);
        transition(a.input,D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE,D3D12_RESOURCE_STATE_RENDER_TARGET);
        transition(a.output,D3D12_RESOURCE_STATE_UNORDERED_ACCESS,D3D12_RESOURCE_STATE_COPY_SOURCE);
        transition(a.game,a.state,D3D12_RESOURCE_STATE_COPY_DEST);
        cl->CopyResource(a.game,a.output);
        transition(a.game,D3D12_RESOURCE_STATE_COPY_DEST,a.state);
        transition(a.output,D3D12_RESOURCE_STATE_COPY_SOURCE,D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
        if(!a.live)g_drawDelta.fetch_add(1,std::memory_order_relaxed);
        if(!a.reported){
            logg::Write("UE replay dispatched peak=%.1f white=%.1f exposure=%.3f saturation=%.3f highlightSat=%.3f",
                        next[1],next[2],next[7],next[11],next[12]);
            a.reported=true;
        }
        a.last=next;a.live=true;
    }
    return applied;
}
} // namespace replay
