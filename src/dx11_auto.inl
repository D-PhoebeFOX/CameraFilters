// Included inside hooks.cpp. Only reviewed database profiles install these detours.
namespace auto11 {
using Context=ID3D11DeviceContext;
using Device=ID3D11Device;
using PS=ID3D11PixelShader;
using Create=HRESULT (STDMETHODCALLTYPE*)(Device*,const void*,SIZE_T,ID3D11ClassLinkage*,PS**);
using Direct=void (STDMETHODCALLTYPE*)(Context*,UINT,UINT);
using Indexed=void (STDMETHODCALLTYPE*)(Context*,UINT,UINT,INT);
void *origDevice=nullptr,*origCreate=nullptr,*origDirect=nullptr,*origIndexed=nullptr;
std::atomic<bool> armed{false};
std::atomic<int> matches{0},draws{0},skips{0};
constexpr GUID key={0x5efcff33,0xae66,0x4ecf,{0x96,0xaf,0xf6,0xd4,0x4f,0x92,0x85,0x41}};

// Developer-only observation for unmatched games. Never substitute a shader.
static std::atomic<bool> observing{false};
static std::atomic<unsigned> probeFrames{0};
static unsigned probeHashes[112]={};
static std::atomic<unsigned> probeHits[112]={};
static unsigned probeCount=0;
static bool layoutProbe=false;
static std::atomic<unsigned> layoutCount{0};
static constexpr GUID layoutKey={0x00ac7721,0xae66,0x4ecf,{0x96,0xaf,0xf6,0xd4,0x4f,0x92,0x85,0x41}};
static void observeLayout(Context* c,PS* shader,unsigned slot){
    unsigned h=0;UINT size=sizeof(h);
    if(FAILED(shader->GetPrivateData(layoutKey,&size,&h)) || !h)return;
    // One observation per shader object. Never retain shader bytecode or texture contents.
    shader->SetPrivateData(layoutKey,0,nullptr);
    if(layoutCount.fetch_add(1)>=8192)return;
    ID3D11Buffer* cb[4]={};
    UINT offsets[4]={},ranges[4]={};
    ID3D11DeviceContext1* ext=nullptr;
    if(SUCCEEDED(c->QueryInterface(IID_PPV_ARGS(&ext)))){
        ext->PSGetConstantBuffers1(0,4,cb,offsets,ranges);
        ext->Release();
    }else c->PSGetConstantBuffers(0,4,cb);
    unsigned lengths[4]={};
    for(unsigned i=0;i<4;i++)if(cb[i]){
        D3D11_BUFFER_DESC b{};cb[i]->GetDesc(&b);const UINT total=b.ByteWidth/16;
        if(offsets[i]<total){
            const UINT available=total-offsets[i];
            lengths[i]=ranges[i] && ranges[i]<available?ranges[i]:available;
        }
        cb[i]->Release();
    }
    ID3D11RenderTargetView* v=nullptr;c->OMGetRenderTargets(1,&v,nullptr);
    D3D11_RENDER_TARGET_VIEW_DESC rd={};
    if(v){v->GetDesc(&rd);v->Release();}
    logg::Write("DX11 range crc32:%08x frame=%u slot=%u rtv=%u cb=%u,%u,%u,%u",h,probeFrames.load(),slot,unsigned(rd.Format),lengths[0],lengths[1],lengths[2],lengths[3]);
}
static ULONGLONG probeStart=0;
static std::atomic<int> probeBudget{4096};
static void configureProbe(){
    if(gamehdr::ActiveProfile() || settings::GetInt("GameHdrProbe11",0)!=1) return;
    char list[1024]={};
    settings::GetString("GameHdrProbeHashes",list,sizeof(list),"");
    std::string text(list);
    unsigned count=0;
    if(text.empty() || text.size()>1007 || (text.size()+1)%9) return;
    for(size_t i=0;i<text.size();i+=9){
        bool crc=false;uint64_t h=0;
        if((i && text[i-1]!=',') || !gamehdr::dx12::ParseRuleHash("crc32:"+text.substr(i,8),&crc,&h) || !crc || !h) return;
        probeHashes[count++]=unsigned(h);
    }
    layoutProbe=settings::GetBool("GameHdrLayout11",false);
    probeStart=GetTickCount64();
    probeCount=count;
    observing.store(true);
    logg::Write("DX11 probe watch=%u read-only",count);
}
bool eligible(){
    if(observing.load()) return true;
    auto p=gamehdr::ActiveProfile();
    return p && p->Dx11Eligible();
}
std::atomic<bool> paired{false};
std::atomic<uint64_t> serial{1};
std::atomic<uint32_t> presentFrame{0};
std::atomic<uint64_t> elapsed{0};
std::atomic<int> encoding{-1};
std::atomic<bool> hdrOutput{false};
constexpr GUID markerKey={0xb6572c21,0x84d2,0x46c1,{0xa9,0x47,0x33,0x9a,0x68,0x12,0x76,0x55}};
std::atomic<bool> videoSeen{false};
std::atomic<bool> markers{false},titleSeen{false},cameraSeen{false},notCamera{false};
bool markerMatch(const std::string& spec,uint32_t hash){
    bool crc=false;uint64_t n=0;
    return !spec.empty() && gamehdr::dx12::ParseRuleHash(spec,&crc,&n) && crc && n==hash;
}
std::atomic<unsigned> variant{0};
int variantIndex(const profile::Profile& p,uint32_t hash){
    for(size_t i=0;i<p.dx11Variants.size();++i)
        if(markerMatch(p.dx11Variants[i],hash)) return static_cast<int>(i);
    return -1;
}
void flush(IDXGISwapChain* chain){
    hdrstats::lastExtras=hdrstats::submitted.exchange(0);
    hdrstats::bytes=pair11::allocated.load()+resource_upgrade::CloneBytes();
    if(markers){notCamera=!cameraSeen.exchange(false);videoSeen=false;}
    if(observing.load()){
        ++probeFrames;
        probeBudget.store(4096,std::memory_order_relaxed);
    }
    if(observing.load() && GetTickCount64()-probeStart>=900000){
        observing.store(false);
        logg::Write("DX11 probe complete");
    }
    if(armed.load(std::memory_order_relaxed)){
        static const auto start=GetTickCount64();
        DXGI_COLOR_SPACE_TYPE space=DXGI_COLOR_SPACE_CUSTOM;
        encoding=QuerySwapChainColorSpace(chain,&space)?events11::encoding(space):-1;
        DXGI_SWAP_CHAIN_DESC desc{};
        hdrOutput=encoding>=0 && chain && SUCCEEDED(chain->GetDesc(&desc)) &&
            ((encoding==1 && desc.BufferDesc.Format==DXGI_FORMAT_R10G10B10A2_UNORM) ||
             (encoding==0 && desc.BufferDesc.Format==DXGI_FORMAT_R16G16B16A16_FLOAT));
        elapsed=GetTickCount64()-start;
        ++presentFrame;
    }
    if(paired) ++serial;
    if(armed.load(std::memory_order_relaxed))
        gamehdr::ReportRuntimeStats(matches.exchange(0),draws.exchange(0),skips.exchange(0),nullptr);
}

// The original shader owns its binding. Never retain the original in this object.
struct Binding final : IUnknown {
    uint32_t shaderHash=0,previous=0;
    int step=0,last=0;
    std::atomic<ULONG> refs{1};
    PS* shader=nullptr;
    ID3D11Buffer* cb=nullptr;
    std::mutex uploadLock;
    unsigned char uploaded[256]{};
    bool uploadedOnce=false;
    std::shared_ptr<const profile::PackedAssets> assets;
    DXGI_FORMAT second=DXGI_FORMAT_UNKNOWN;
    bool pair=false;
    UINT slot=0,source=0;
    DXGI_FORMAT format=DXGI_FORMAT_UNKNOWN;
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id,void** out) override {
        if(!out) return E_POINTER;
        *out=nullptr;
        if(id!=__uuidof(IUnknown)) return E_NOINTERFACE;
        *out=static_cast<IUnknown*>(this); AddRef();return S_OK;
    }
    ULONG STDMETHODCALLTYPE AddRef() override {return ++refs;}
    ULONG STDMETHODCALLTYPE Release() override {
        ULONG n=--refs;
        if(!n) delete this;
        return n;
    }
    ~Binding(){if(shader) shader->Release(); if(cb) cb->Release();}
};
HRESULT STDMETHODCALLTYPE create(Device* d,const void* code,SIZE_T size,ID3D11ClassLinkage* link,PS** out){
    auto fn=reinterpret_cast<Create>(origCreate);
    HRESULT hr=fn(d,code,size,link,out);
    if(FAILED(hr)||!out||!*out||link||!code||!size) return hr;
    if(cfx::feedback::recording)cfx::feedback::creation(gamehdr::dx12::HashCrc32(code,size));
    auto p=gamehdr::ActiveProfile();
    if(observing.load()){
        const auto h=gamehdr::dx12::HashCrc32(code,size);
        if(layoutProbe)(*out)->SetPrivateData(layoutKey,sizeof(h),&h);
        for(unsigned i=0;i<probeCount;++i) if(probeHashes[i]==h){
            if(SUCCEEDED((*out)->SetPrivateData(markerKey,sizeof(i),&i)))
                logg::Write("DX11 probe created crc32:%08x",unsigned(h));
            break;
        }
        return hr;
    }
    if(!p||!p->Dx11Eligible()) return hr;
    const auto hash=gamehdr::dx12::HashCrc32(code,size);
    if(markerMatch(p->dx11VideoHash,hash)||markerMatch(p->dx11TitleHash,hash)||markerMatch(p->dx11CameraHash,hash)||variantIndex(*p,hash)>=0){
        if(SUCCEEDED((*out)->SetPrivateData(markerKey,sizeof(hash),&hash))) markers=true;
    }
    const profile::ShaderRule* rule=nullptr;
    for(auto& r:p->shaders){
        bool crc=false; uint64_t value=0;
        if(!r.enabled || r.stage!="ps" || r.status!="converted" ||
           !gamehdr::dx12::ParseRuleHash(r.hash,&crc,&value)||!crc||value!=hash) continue;
        if(rule) return hr;
        rule=&r;
    }
    if(!rule || rule->paramsSpace!=0 || rule->paramsRegister < -1 || rule->paramsRegister>=14 ||
       unsigned(rule->sourceSlot)>=128) return hr;
    DXGI_FORMAT fmt=rule->targetFormat=="R16G16B16A16_FLOAT"?DXGI_FORMAT_R16G16B16A16_FLOAT:
                    rule->targetFormat=="R32G32B32A32_FLOAT"?DXGI_FORMAT_R32G32B32A32_FLOAT:DXGI_FORMAT_UNKNOWN;
    if(rule->targetFormat=="R10G10B10A2_UNORM" && p->dx11Encoding && p->dx11Events && !rule->dx11Pair)
        fmt=DXGI_FORMAT_R10G10B10A2_UNORM;
    DXGI_FORMAT second=DXGI_FORMAT_UNKNOWN;
    if(!rule->secondTargetFormat.empty()){
        if(rule->dx11Pair) return hr;
        if(rule->secondTargetFormat=="R16G16B16A16_FLOAT") second=DXGI_FORMAT_R16G16B16A16_FLOAT;
        else if(rule->secondTargetFormat=="R32G32B32A32_FLOAT") second=DXGI_FORMAT_R32G32B32A32_FLOAT;
        else if(rule->secondTargetFormat=="R8G8B8A8_UNORM") second=DXGI_FORMAT_R8G8B8A8_UNORM;
        else return hr;
    }
    auto it=p->packed->find(rule->replacementFile);
    if(fmt==DXGI_FORMAT_UNKNOWN || it==p->packed->end()) return hr;
    auto& bytes=it->second;
    // Reject chains and cycles, including a replacement that is itself an input.
    auto next=gamehdr::dx12::HashCrc32(bytes.data(),bytes.size());
    for(auto& r:p->shaders){
        bool crc=false;uint64_t value=0;
        if(gamehdr::dx12::ParseRuleHash(r.hash,&crc,&value)&&crc&&value==next) return hr;
    }
    int last=0;
    uint32_t previous=0;
    if(rule->chainStep){
        unsigned seen=0;
        for(const auto& r:p->shaders){
            if(!r.enabled || !r.dx11Pair) continue;
            if(r.chainStep<1 || r.chainStep>8 || (seen & (1u<<r.chainStep)) ||
               r.targetFormat!="R16G16B16A16_FLOAT" || !r.secondTargetFormat.empty()) return hr;
            seen|=1u<<r.chainStep;
            if(last<r.chainStep) last=r.chainStep;
            if(r.chainStep==rule->chainStep-1){
                bool crc=false; uint64_t value=0;
                if(!gamehdr::dx12::ParseRuleHash(r.hash,&crc,&value)||!crc) return hr;
                previous=uint32_t(value);
            }
        }
        if(!rule->dx11Pair || last<2 || seen!=((2u<<last)-2) || !p->dx11ComputeHash.empty()) return hr;
    }
    auto b=new(std::nothrow) Binding;
    if(!b) return hr;
    b->step=rule->chainStep;b->last=last;b->previous=previous;
    b->shaderHash=hash;
    b->pair=rule->dx11Pair;b->second=second;
    b->assets=p->packed;b->slot=rule->paramsRegister;b->source=rule->sourceSlot;b->format=fmt;
    D3D11_BUFFER_DESC bd{};
    bd.ByteWidth=256; bd.BindFlags=D3D11_BIND_CONSTANT_BUFFER;
    if(SUCCEEDED(fn(d,bytes.data(),bytes.size(),nullptr,&b->shader)) && b->shader!=*out &&
       (b->slot==UINT(-1)||SUCCEEDED(d->CreateBuffer(&bd,nullptr,&b->cb))) && SUCCEEDED((*out)->SetPrivateDataInterface(key,b))){
        if(b->pair) paired=true;
        ++matches; armed=true;
        logg::Write("gamehdr: DX11 matched %08x slot=%u source=%u",hash,b->slot,b->source);
    }
    b->Release();
    return hr;
}
template<class Issue> void route(Context* c,Issue issue,unsigned slot=13){
    cfx::feedback::draw(cfx::feedback::dx11);
    if(observing.load()){
        if(probeBudget.load(std::memory_order_relaxed)<=0 ||
           c->GetType()!=D3D11_DEVICE_CONTEXT_IMMEDIATE) return issue();
        if(probeBudget.fetch_sub(1,std::memory_order_relaxed)<=0) return issue();
        PS* current=nullptr;c->PSGetShader(&current,nullptr,nullptr);
        if(current){
            if(layoutProbe)observeLayout(c,current,slot);
            unsigned i=0;UINT bytes=sizeof(i);
            if(SUCCEEDED(current->GetPrivateData(markerKey,&bytes,&i)) && bytes==sizeof(i) &&
               i<probeCount && !(probeHits[i].fetch_or(1u<<(slot%32)) & (1u<<(slot%32)))){
                ID3D11RenderTargetView* view=nullptr;
                c->OMGetRenderTargets(1,&view,nullptr);
                D3D11_RENDER_TARGET_VIEW_DESC desc={};
                if(view){view->GetDesc(&desc);view->Release();}
                logg::Write("DX11 probe draw crc32:%08x frame=%u rtv=%u slot=%u",probeHashes[i],probeFrames.load(),unsigned(desc.Format),slot);
            }
            current->Release();
        }
        return issue();
    }
    const uint64_t tick=paired.load(std::memory_order_relaxed)?++serial:0;
    if((!armed.load(std::memory_order_relaxed)&&!markers)||!g_settings.enabled||g_settings.hdrMode==3||
       (g_settings.hdrWorkMode!=0&&g_settings.hdrWorkMode!=2)||filter::CompareActive()||
       c->GetType()!=D3D11_DEVICE_CONTEXT_IMMEDIATE) return issue();
    PS* ps=nullptr;c->PSGetShader(&ps,nullptr,nullptr);
    if(!ps) return issue();
    if(markers.load(std::memory_order_relaxed)){
        uint32_t hash=0;UINT n=sizeof(hash);
        if(SUCCEEDED(ps->GetPrivateData(markerKey,&n,&hash))){
            auto active=gamehdr::ActiveProfile();
            if(active && active->Dx11Eligible() && gamehdr::ActiveProfileConflictFree()){
                const int selected=variantIndex(*active,hash);
                if(selected>=0) variant=static_cast<unsigned>(selected);
                if(markerMatch(active->dx11VideoHash,hash)) videoSeen=true;
                if(markerMatch(active->dx11TitleHash,hash)) titleSeen=true;
                if(markerMatch(active->dx11CameraHash,hash)) cameraSeen=true;
            }
        }
    }
    IUnknown* tag=nullptr;UINT size=sizeof(tag);
    if(FAILED(ps->GetPrivateData(key,&size,&tag))||!tag){ps->Release();return issue();}
    auto b=static_cast<Binding*>(tag);
    auto p=gamehdr::ActiveProfile();
    ID3D11ShaderResourceView* srv=nullptr;
    c->PSGetShaderResources(b->source,1,&srv);
    D3D11_SHADER_RESOURCE_VIEW_DESC sd{};
    if(srv) srv->GetDesc(&sd);
    ID3D11RenderTargetView* targets[D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT]={};
    c->OMGetRenderTargets(D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT,targets,nullptr);
    bool layout=targets[0]!=nullptr && (targets[1]!=nullptr)==(b->second!=DXGI_FORMAT_UNKNOWN);
    if(layout && targets[1]){
        D3D11_RENDER_TARGET_VIEW_DESC first{},second{};
        targets[0]->GetDesc(&first);targets[1]->GetDesc(&second);
        layout=first.ViewDimension==D3D11_RTV_DIMENSION_TEXTURE2D &&
               second.ViewDimension==D3D11_RTV_DIMENSION_TEXTURE2D && second.Format==b->second;
    }
    for(unsigned i=0;i<D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT;++i){
        if(!targets[i]) continue;
        if(i>1) layout=false;
        if(i) targets[i]->Release();
    }
    if(layout && b->format==DXGI_FORMAT_R10G10B10A2_UNORM){
        ID3D11Buffer* mapping=nullptr;
        c->PSGetConstantBuffers(0,1,&mapping);
        D3D11_BUFFER_DESC desc{};
        if(mapping){mapping->GetDesc(&desc);mapping->Release();}
        layout=encoding==1 && desc.ByteWidth>=16;
    }
    if(layout && sd.ViewDimension==D3D11_SRV_DIMENSION_TEXTURE2D && p && p->packed==b->assets &&
       p->Dx11Eligible() && (!p->trialEnabled || g_settings.hdrWorkMode==2) && (!p->dx11Encoding || (p->dx11Events && encoding>=0)) && gamehdr::ActiveProfileConflictFree()){
        D3D11_RENDER_TARGET_VIEW_DESC td{};
        targets[0]->GetDesc(&td);
        pair11::Snapshot snapshot{};
        ID3D11ShaderResourceView* upstream=nullptr;
        bool valid=true;
        if(b->step){
            valid=(!p->dx11Encoding || hdrOutput.load()) && td.ViewDimension==D3D11_RTV_DIMENSION_TEXTURE2D &&
                  td.Format==(b->step==b->last?b->format:DXGI_FORMAT_R8G8B8A8_UNORM);
            if(valid && b->step>1){
                ID3D11Resource* input=nullptr;
                srv->GetResource(&input);
                UINT n=sizeof(snapshot);
                if(sd.Format==DXGI_FORMAT_R8G8B8A8_UNORM &&
                   SUCCEEDED(input->GetPrivateData(pair11::chainKey,&n,&snapshot)) && n==sizeof(snapshot) &&
                   snapshot.tick && snapshot.tick+1==tick && snapshot.step==b->step-1 && snapshot.hash==b->previous)
                    upstream=pair11::get<ID3D11ShaderResourceView>(input,pair11::srvKey);
                input->Release();
                valid=upstream!=nullptr;
            }
        }
        if(!valid){
            ++hdrstats::rejected;
            ++skips;
            issue();
        } else {
            if(b->step<=1 && (b->cb || b->step)){
                const uint32_t frame=presentFrame.load();
                auto params=gamehdr::dx12::BuildParams(*p,gamehdr::ProfileValues(),float(frame));
                events11::fill(params,frame,elapsed.load(),p->dx11Encoding?encoding.load():-1,p->dx11Events);
                if(!p->dx11VideoHash.empty()) params.reserved[37]=videoSeen?1.f:0.f;
                if(!p->dx11TitleHash.empty()) params.reserved[38]=titleSeen?1.f:0.f;
                if(!p->dx11CameraHash.empty()) params.reserved[39]=notCamera?1.f:0.f;
                if(!p->dx11Variants.empty()) params.reserved[38]=float(variant.load());
                static_assert(sizeof(params)==256);
                std::memcpy(snapshot.params,&params,sizeof(params));
            }
            if(b->cb){
                auto& params=snapshot.params;
                std::lock_guard<std::mutex> guard(b->uploadLock);
                if(!b->uploadedOnce || std::memcmp(b->uploaded,&params,sizeof(params))){
                    c->UpdateSubresource(b->cb,0,nullptr,&params,0,0);
                    std::memcpy(b->uploaded,&params,sizeof(params));
                    b->uploadedOnce=true;
                }
            }
            if(b->pair && td.Format==DXGI_FORMAT_R8G8B8A8_UNORM){
                // Preserve the game's output. Replay only reviewed full-screen passes.
                issue();
                ID3D11DepthStencilView* depth=nullptr;
                c->OMGetRenderTargets(0,nullptr,&depth);
                ID3D11BlendState* blend=nullptr;UINT mask=0;
                c->OMGetBlendState(&blend,nullptr,&mask);
                ID3D11Resource* original=nullptr;
                targets[0]->GetResource(&original);
                ID3D11UnorderedAccessView* writes[8]={};
                c->OMGetRenderTargetsAndUnorderedAccessViews(0,nullptr,nullptr,0,8,writes);
                bool unsafe=false;
                for(auto v:writes) if(v){unsafe=true;v->Release();}
                ID3D11Buffer* streams[4]={};
                c->SOGetTargets(4,streams);
                for(auto v:streams) if(v){unsafe=true;v->Release();}
                auto rt=(!unsafe && !depth && !blend && mask==UINT(-1) && td.ViewDimension==D3D11_RTV_DIMENSION_TEXTURE2D)
                    ?pair11::acquire(original):nullptr;
                if(rt){
                    if(upstream) c->PSSetShaderResources(b->source,1,&upstream);
                    c->OMSetRenderTargets(1,&rt,nullptr);
                    const bool ok=dx11_adapter::submit(c,ps,b->shader,b->cb,b->slot,b->format,issue);
                    c->OMSetRenderTargets(1,targets,nullptr);
                    if(upstream) c->PSSetShaderResources(b->source,1,&srv);
                    if(ok){
                        ++hdrstats::submitted;
                        if(b->step){
                            snapshot.tick=tick;snapshot.step=b->step;snapshot.hash=b->shaderHash;
                            if(FAILED(original->SetPrivateData(pair11::chainKey,sizeof(snapshot),&snapshot))) ++hdrstats::rejected;
                            else if(upstream){
                                hdrstats::edge=(uint64_t(b->previous)<<32)|b->shaderHash;
                                ++hdrstats::links;
                            }
                        } else if(SUCCEEDED(original->SetPrivateData(pair11::producerKey,sizeof(b->shaderHash),&b->shaderHash)))
                            original->SetPrivateData(pair11::stampKey,sizeof(tick),&tick);
                    }
                    rt->Release();
                }
                if(upstream) upstream->Release();
                if(depth) depth->Release();
                if(blend) blend->Release();
                original->Release();
            } else if(b->pair){
                ID3D11Resource* original=nullptr;
                srv->GetResource(&original);
                uint64_t stamp=0;UINT size=sizeof(stamp);
                auto mapped=upstream?upstream:sd.Format==DXGI_FORMAT_R8G8B8A8_UNORM && td.Format==b->format &&
                    SUCCEEDED(original->GetPrivateData(pair11::stampKey,&size,&stamp)) && stamp && stamp+1==tick
                    ?pair11::get<ID3D11ShaderResourceView>(original,pair11::srvKey):nullptr;
                if(mapped){
                    c->PSSetShaderResources(b->source,1,&mapped);
                    auto guarded=[&]{
                        PS* bound=nullptr;c->PSGetShader(&bound,nullptr,nullptr);
                        if(bound!=b->shader) c->PSSetShaderResources(b->source,1,&srv);
                        if(bound) bound->Release();
                        issue();
                    };
                    if(dx11_adapter::submit(c,ps,b->shader,b->cb,b->slot,b->format,guarded)){
                        ++draws;
                        uint32_t producer=0; UINT length=sizeof(producer);
                        if(upstream){
                            ++hdrstats::completed;
                            ++hdrstats::links;
                            hdrstats::edge=(uint64_t(b->previous)<<32)|b->shaderHash;
                        } else if(SUCCEEDED(original->GetPrivateData(pair11::producerKey,&length,&producer))){
                            hdrstats::edge=(uint64_t(producer)<<32)|b->shaderHash;
                            ++hdrstats::links;
                        }
                    }
                    else ++skips;
                    c->PSSetShaderResources(b->source,1,&srv);
                    mapped->Release();
                } else {++skips;issue();}
                original->Release();
            } else if(dx11_adapter::submit(c,ps,b->shader,b->cb,b->slot,b->format,issue)) ++draws;
            else ++skips;
        }
    } else {++skips;issue();}
    if(targets[0]) targets[0]->Release();
    if(srv) srv->Release();
    b->Release();ps->Release();
}
void STDMETHODCALLTYPE direct(Context* c,UINT n,UINT start){
    route(c,[&]{reinterpret_cast<Direct>(origDirect)(c,n,start);});
}
void STDMETHODCALLTYPE indexed(Context* c,UINT n,UINT start,INT base){
    route(c,[&]{reinterpret_cast<Indexed>(origIndexed)(c,n,start,base);},12);
}
// Deferred contexts cannot query bound state. Record binds separately,
// never count them as executed draws or change deferred command lists.
template<bool Deferred,unsigned Slot,class Sig> struct Observe;
template<bool Deferred,unsigned Slot,class... Args>
struct Observe<Deferred,Slot,void(STDMETHODCALLTYPE Context::*)(Args...)>{
    inline static void* trampoline=nullptr;
    static void STDMETHODCALLTYPE call(Context* c,Args... args){
        auto issue=[&]{reinterpret_cast<void(STDMETHODCALLTYPE*)(Context*,Args...)>(trampoline)(c,args...);};
        if(!observing.load()){
            if constexpr(Slot==20 || Slot==21 || Slot==39 || Slot==40){
                if(armed.load() && !paired.load()){
                    auto p=gamehdr::ActiveProfile();
                    if(p && p->dx11Instanced)return route(c,issue,Slot);
                }
            }
            return issue();
        }
        if constexpr(Slot==9){
            auto record=[](PS* shader,ID3D11ClassInstance*const*,UINT){
                unsigned i=0;UINT bytes=sizeof(i);
                if(shader && SUCCEEDED(shader->GetPrivateData(markerKey,&bytes,&i)) && bytes==sizeof(i) &&
                   i<probeCount && !(probeHits[i].fetch_or(1u<<30)&(1u<<30)))
                    logg::Write("DX11 probe bound crc32:%08x deferred=1",probeHashes[i]);
            };
            if(c->GetType()==D3D11_DEVICE_CONTEXT_DEFERRED)record(args...);
            issue();
        }else route(c,issue,Slot);
    }
};
template<class Attach> bool observeMore(Device* d,void** vt,Attach attach){
#define WATCH11(i,name) {using W=Observe<false,i,decltype(&Context::name)>; if(!attach(vt[i],W::call,&W::trampoline))return false;}
    WATCH11(20,DrawIndexedInstanced)
    WATCH11(21,DrawInstanced)
    if(observing.load()) WATCH11(38,DrawAuto)
    WATCH11(39,DrawIndexedInstancedIndirect)
    WATCH11(40,DrawInstancedIndirect)
#undef WATCH11
    if(!observing.load())return true;
    Context* deferred=nullptr;
    if(SUCCEEDED(d->CreateDeferredContext(0,&deferred))){
        auto table=*reinterpret_cast<void***>(deferred);
        using Bind=Observe<true,9,decltype(&Context::PSSetShader)>;
        const bool ok=attach(table[9],Bind::call,&Bind::trampoline);
        deferred->Release();
        logg::Write("DX11 probe deferred binding hook=%d",int(ok));
    }
    return true;
}
#include "dx11_writes.inl"
void install(Device** dev,Context** ctx){
    if(!eligible()) return;
    static std::mutex lock;
    std::lock_guard<std::mutex> guard(lock);
    if(origCreate) return;
    Device* d=dev?*dev:nullptr;
    if(d) d->AddRef();
    else if(ctx&&*ctx) (*ctx)->GetDevice(&d);
    if(!d) return;
    Context* c=nullptr;d->GetImmediateContext(&c);
    auto vt=*reinterpret_cast<void***>(c);
    auto dt=*reinterpret_cast<void***>(d);
    auto attach=[](void* target,auto hook,void** orig){
        if(!*orig && MH_CreateHook(target,reinterpret_cast<void*>(hook),orig)!=MH_OK) return false;
        auto result=MH_EnableHook(target);
        return result==MH_OK||result==MH_ERROR_ENABLED;
    };
    bool ok=(observing.load()||installWrites(c,vt,dt,attach))&&attach(vt[13],direct,&origDirect)&&attach(vt[12],indexed,&origIndexed)&&attach(dt[15],create,&origCreate);
    const auto* active=gamehdr::ActiveProfile();
    if(ok && (observing.load() || (active && active->dx11Instanced &&
        std::none_of(active->shaders.begin(),active->shaders.end(),[](const auto& r){return r.dx11Pair;}))))
        ok=observeMore(d,vt,attach);
    logg::Write("gamehdr: DX11 automatic hooks ready=%d",int(ok));
    c->Release();d->Release();
}
HRESULT WINAPI device(IDXGIAdapter* a,D3D_DRIVER_TYPE t,HMODULE sw,UINT flags,const D3D_FEATURE_LEVEL* levels,
                      UINT count,UINT sdk,Device** d,D3D_FEATURE_LEVEL* level,Context** ctx){
    auto hr=reinterpret_cast<decltype(&D3D11CreateDevice)>(origDevice)(a,t,sw,flags,levels,count,sdk,d,level,ctx);
    if(SUCCEEDED(hr)) install(d,ctx);
    return hr;
}
}
