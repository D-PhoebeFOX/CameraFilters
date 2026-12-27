// Opt-in diagnostic recorder for unmatched games. No GPU resource ownership.
namespace graph56 {
constexpr GUID idKey={0xe25251fe,0xd681,0x4425,{0xb3,1,3,4,1,6,2,8}};
constexpr GUID signatureKey={0x824ef548,0x3c54,0x4260,{0xa0,1,3,4,1,6,2,8}};
constexpr GUID shaderKey={0x824ef549,0x3c54,0x4260,{0xa0,1,3,4,1,6,2,8}};
struct Layout { unsigned count=0; struct Slot {unsigned index,offset;} slots[16]{}; };
struct Shader { unsigned crc=0,outputs=0,blend=0; };
struct View { unsigned id=0,format=0; bool volume=false; };
struct State {
    Layout layout{};
    Shader ps{};
    UINT64 gpu=0,cpu=0;
    unsigned capacity=0,list=0,count=0;
    View targets[8]{};
    unsigned step=0,previousTick=0,previousCount=0;
    View previous[8]{};
};
struct Record {
    unsigned list=0,tick=0,crc=0,n=0,m=0,blend=0;
    View inputs[16]{},outputs[8]{};
};
std::atomic<bool> active{false},guarded{false};
std::vector<unsigned> order;
bool configure(const profile::Profile& p){
    if(p.dx12GuardHashes.size()<2 || p.dx12GuardHashes.size()>8 || !p.verified ||
       p.api!="d3d12" || p.shaders.size()!=1 || p.shaders.front().stage!="ps" ||
       !p.shaders.front().enabled || p.shaders.front().hash!=p.dx12GuardHashes.back() ||
       !p.resourceRules.empty() || p.sameFormatProxy || p.requiresReShadeCallbacks)return false;
    std::vector<unsigned> sequence;
    for(auto& h:p.dx12GuardHashes){
        uint64_t value=0;bool crc=false;
        if(!ParseRuleHash(h,&crc,&value)||!crc||!value||
           std::find(sequence.begin(),sequence.end(),value)!=sequence.end())return false;
        sequence.push_back(unsigned(value));
    }
    order=std::move(sequence);
    guarded=true;
    return true;
}
std::atomic<unsigned> nextId{1};
std::mutex guard;
std::unordered_map<SIZE_T,View> views;
std::vector<Record> rows;
unsigned dropped=0;
UINT stride=0,rtStride=0,frames=0,tick=0;
std::wstring path;
template<class T> T read(ID3D12Object* obj,const GUID& key){
    T value{};UINT size=sizeof(value);
    if(!obj || FAILED(obj->GetPrivateData(key,&size,&value)) || size!=sizeof(value)) return {};
    return value;
}
unsigned identity(ID3D12Resource* res){
    if(!res)return 0;
    auto id=read<unsigned>(res,idKey);
    if(!id){
        id=nextId++;
        if(FAILED(res->SetPrivateData(idKey,sizeof(id),&id)))return 0;
    }
    return id;
}
void begin(ID3D12Device* d,const std::wstring& dir){
    std::lock_guard<std::mutex> lock(guard);
    stride=d->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
    rtStride=d->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
    path=dir+L"\\graph-"+std::to_wstring(GetCurrentProcessId())+L"-"+std::to_wstring(GetTickCount64())+L".jsonl";
    frames=tick=dropped=0;rows.clear();rows.reserve(512);views.clear();
    active=true;
}
void stop(){
    active=false;
    std::lock_guard<std::mutex> lock(guard);
    views.clear();rows.clear();
}
void view(ID3D12Resource* res,SIZE_T handle,DXGI_FORMAT fmt){
    if(!active)return;
    std::lock_guard<std::mutex> lock(guard);
    if(!res){views.erase(handle);return;}
    if(views.size()>=65536){active=false;return;}
    D3D12_RESOURCE_DESC d{};res->GetDesc(&d);
    views[handle]={identity(res),unsigned(fmt==DXGI_FORMAT_UNKNOWN?d.Format:fmt),
        d.Dimension==D3D12_RESOURCE_DIMENSION_TEXTURE3D};
}
void copy(UINT count,SIZE_T dst,SIZE_T src,D3D12_DESCRIPTOR_HEAP_TYPE type){
    if(!active || (type!=D3D12_DESCRIPTOR_HEAP_TYPE_RTV && type!=D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV))return;
    std::lock_guard<std::mutex> lock(guard);
    if(count>4096 || views.size()+count>65536){active=false;return;}
    auto step=type==D3D12_DESCRIPTOR_HEAP_TYPE_RTV?rtStride:stride;
    for(UINT i=0;i<count;++i,dst+=step,src+=step){
        auto it=views.find(src);
        if(it==views.end())views.erase(dst);
        else {auto v=it->second;views[dst]=v;}
    }
}
void signature(ID3D12RootSignature* root,const D3D12_ROOT_SIGNATURE_DESC& desc){
    Layout layout{};
    for(UINT i=0;i<desc.NumParameters;++i){
        const auto& p=desc.pParameters[i];
        if(p.ShaderVisibility!=D3D12_SHADER_VISIBILITY_PIXEL && p.ShaderVisibility!=D3D12_SHADER_VISIBILITY_ALL)continue;
        if(p.ParameterType==D3D12_ROOT_PARAMETER_TYPE_CBV || p.ParameterType==D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS)continue;
        if(i>=32 || p.ParameterType!=D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE)return;
        UINT offset=0;
        for(UINT j=0;j<p.DescriptorTable.NumDescriptorRanges;++j){
            auto& r=p.DescriptorTable.pDescriptorRanges[j];
            if(r.RangeType==D3D12_DESCRIPTOR_RANGE_TYPE_UAV || r.NumDescriptors>4096)return;
            if(r.OffsetInDescriptorsFromTableStart!=D3D12_DESCRIPTOR_RANGE_OFFSET_APPEND)offset=r.OffsetInDescriptorsFromTableStart;
            if(offset>65536)return;
            if(r.RangeType==D3D12_DESCRIPTOR_RANGE_TYPE_SRV){
                if(layout.count+r.NumDescriptors>16)return;
                for(UINT k=0;k<r.NumDescriptors;++k)layout.slots[layout.count++]={i,offset+k};
            }
            offset+=r.NumDescriptors;
        }
    }
    root->SetPrivateData(signatureKey,sizeof(layout),&layout);
}
void shader(ID3D12PipelineState* p,unsigned crc,unsigned outputs,bool blend){
    Shader data{crc,outputs,unsigned(blend)};
    if(p)p->SetPrivateData(shaderKey,sizeof(data),&data);
}
void heap(State& s,UINT n,ID3D12DescriptorHeap* const* heaps){
    s.capacity=0;
    for(UINT i=0;i<n;++i){
        D3D12_DESCRIPTOR_HEAP_DESC d{};heaps[i]->GetDesc(&d);
        if(d.Type!=D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV)continue;
        D3D12_GPU_DESCRIPTOR_HANDLE g{};D3D12_CPU_DESCRIPTOR_HANDLE c{};
        heaps[i]->GetGPUDescriptorHandleForHeapStart(&g);heaps[i]->GetCPUDescriptorHandleForHeapStart(&c);
        s.gpu=g.ptr;s.cpu=c.ptr;s.capacity=d.NumDescriptors;
    }
}
void targets(State& s,UINT count,const D3D12_CPU_DESCRIPTOR_HANDLE* rtvs,BOOL single){
    s.count=0;
    if(!rtvs || count>8)return;
    std::lock_guard<std::mutex> lock(guard);
    for(UINT i=0;i<count;++i){
        auto it=views.find(single?rtvs->ptr+i*rtStride:rtvs[i].ptr);
        if(it==views.end())return;
        s.targets[i]=it->second;
    }
    s.count=count;
}
void gap(){if(active){std::lock_guard<std::mutex> lock(guard);++tick;}}
using CbvFn=void(STDMETHODCALLTYPE*)(ID3D12Device*,const D3D12_CONSTANT_BUFFER_VIEW_DESC*,D3D12_CPU_DESCRIPTOR_HANDLE);
CbvFn originalCbv=nullptr;
void STDMETHODCALLTYPE cbv(ID3D12Device* d,const D3D12_CONSTANT_BUFFER_VIEW_DESC* desc,D3D12_CPU_DESCRIPTOR_HANDLE dst){
    if(active)view(nullptr,dst.ptr,DXGI_FORMAT_UNKNOWN);
    originalCbv(d,desc,dst);
}
template<class Signature> struct Break;
template<class C,class... Args> struct Break<void(STDMETHODCALLTYPE C::*)(Args...)>{
    inline static void* original=nullptr;
    static void STDMETHODCALLTYPE call(C* c,Args... args){
        gap();
        reinterpret_cast<void(STDMETHODCALLTYPE*)(C*,Args...)>(original)(c,args...);
    }
};
using TextureFn=void(STDMETHODCALLTYPE*)(ID3D12GraphicsCommandList*,const D3D12_TEXTURE_COPY_LOCATION*,UINT,UINT,UINT,
                                          const D3D12_TEXTURE_COPY_LOCATION*,const D3D12_BOX*);
TextureFn originalTexture=nullptr;
void STDMETHODCALLTYPE texture(ID3D12GraphicsCommandList* c,const D3D12_TEXTURE_COPY_LOCATION* dst,UINT x,UINT y,UINT z,
                               const D3D12_TEXTURE_COPY_LOCATION* src,const D3D12_BOX* box){
    if(!dst || dst->Type!=D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT)gap();
    originalTexture(c,dst,x,y,z,src,box);
}
// All intermediate draws remain native. Commit a reviewed output shader only
// after observing the complete path in this list, without editing earlier commands.
bool advance(State& s,const Record& r){
    auto fail=[&]{s.step=0;return false;};
    if(r.crc==order.front())s.step=0;
    if(s.step>=order.size() || r.crc!=order[s.step] || (s.step && s.previousTick+1!=r.tick))return fail();
    unsigned seen=0;
    for(unsigned i=0;i<r.n;++i){
        const auto src=r.inputs[i];
        if(src.format!=DXGI_FORMAT_R16G16B16A16_FLOAT || src.volume)return fail();
        for(unsigned j=0;j<r.m;++j)if(src.id==r.outputs[j].id)return fail();
        if(!s.step)continue;
        unsigned j=0;
        for(;j<s.previousCount;++j)if(src.id==s.previous[j].id)break;
        if(j==s.previousCount)return fail();
        seen|=1u<<j;
    }
    if(s.step && seen!=(1u<<s.previousCount)-1)return fail();
    for(unsigned j=0;j<r.m;++j){
        if(!r.outputs[j].id || r.outputs[j].volume || r.outputs[j].format!=DXGI_FORMAT_R16G16B16A16_FLOAT)return fail();
        for(unsigned k=0;k<j;++k)if(r.outputs[k].id==r.outputs[j].id)return fail();
        s.previous[j]=r.outputs[j];
    }
    s.previousTick=r.tick;s.previousCount=r.m;
    if(++s.step<order.size())return false;
    s.step=0;
    return r.m==1;
}
bool draw(State& s,const D3D12_GPU_DESCRIPTOR_HANDLE* tables){
    std::lock_guard<std::mutex> lock(guard);
    ++tick;
    if(guarded && (s.ps.blend || (!s.step && s.ps.crc!=order.front()))){s.step=0;return false;}
    if(!s.ps.crc || !s.count || s.ps.outputs!=s.count || !s.layout.count || !stride)return false;
    if(!s.list)s.list=nextId++;
    Record r{s.list,tick,s.ps.crc,0,s.count,s.ps.blend};
    for(UINT i=0;i<s.layout.count;++i){
        auto slot=s.layout.slots[i];
        UINT64 h=tables[slot.index].ptr;
        if(!h || h<s.gpu || (h-s.gpu)%stride)return false;
        UINT64 base=(h-s.gpu)/stride;
        if(base>=s.capacity || slot.offset>=s.capacity-base)return false;
        auto it=views.find(s.cpu+(base+slot.offset)*stride);
        if(it==views.end() || !it->second.id)return false;
        r.inputs[r.n++]=it->second;
    }
    for(UINT i=0;i<s.count;++i)r.outputs[i]=s.targets[i];
    if(guarded)return advance(s,r);
    // Keep the tail near presentation. Discarding a prefix is marked in the file.
    if(rows.size()==512){rows[dropped++%512]=r;}
    else rows.push_back(r);
    return false;
}
void flush(ID3D12Resource* output,int color){
    if(!active || guarded)return;
    std::vector<Record> batch;
    unsigned finalId=0,frame=0,lost=0;
    std::wstring file;
    {
        std::lock_guard<std::mutex> lock(guard);
        finalId=identity(output);frame=++frames;file=path;
        lost=dropped;dropped=0;rows.swap(batch);++tick;
        if(frames>=180)active=false;
    }
    if(batch.empty())return;
    if(lost)std::rotate(batch.begin(),batch.begin()+lost%512,batch.end());
    std::string text;
    auto array=[&](const View* a,unsigned n){
        text+="[";
        for(unsigned i=0;i<n;++i){
            if(i)text+=",";
            text+="["+std::to_string(a[i].id)+","+std::to_string(a[i].format)+","+(a[i].volume?"1":"0")+"]";
        }
        text+="]";
    };
    for(auto& r:batch){
        char line[200];
        snprintf(line,sizeof(line),"{\"frame\":%u,\"final\":%u,\"list\":%u,\"tick\":%u,\"hash\":\"crc32:%08x\",\"blend\":%u,\"color\":%d,\"lost\":%u,\"in\":",frame,finalId,r.list,r.tick,r.crc,r.blend,color,lost);
        text+=line;array(r.inputs,r.n);text+=",\"out\":";array(r.outputs,r.m);text+="}\n";
    }
    FILE* f=_wfopen(file.c_str(),L"ab");
    if(!f){active=false;return;}
    if(fwrite(text.data(),1,text.size(),f)!=text.size())active=false;
    fclose(f);
}
}
