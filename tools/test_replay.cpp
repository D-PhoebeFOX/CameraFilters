// D3D12 smoke test: use the production replay code with an artificial black
// input and a known native FP16 volume. No game process is required.
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <memory>
#include <mutex>
#include <unordered_map>
#include <filesystem>
#include <fstream>
#include <d3d12.h>
#include "profile.h"
#include "resource_upgrade.h"
#include "logg.h"
using namespace cfx;
bool g_ueReplace=true,g_ueUpgrade=true;
std::atomic<int> g_drawDelta{0};
std::wstring Widen(std::string s){return std::filesystem::path(s).wstring();}
bool ReadFileBytes(const std::wstring& name,std::vector<uint8_t>* dst){
    std::ifstream f(std::filesystem::path(name),std::ios::binary);
    dst->assign(std::istreambuf_iterator<char>(f),{});return !dst->empty();
}
#include "ue_replay.inl"
#include "ue_coverage_history.inl"
#define OK(x) do{if(!(x)){printf("FAIL line %d %s\n",__LINE__,#x);return 1;}}while(false)
int main(int argc,char** argv){
    const UINT n=argc>1?std::atoi(argv[1]):32;
    CoverageHistory h;
    OK(!h.advance(true,false,0)&&h.advance(true,true,1));
    OK(h.advance(true,false,9)&&h.advance(true,false,17)&&!h.advance(true,false,25));
    OK(h.advance(true,true,30)&&!h.advance(true,false,71));
    OK(h.advance(true,true,72)&&!h.advance(false,false,73)&&!h.advance(true,false,74));
    ID3D12Device* d=nullptr;
    OK(SUCCEEDED(D3D12CreateDevice(nullptr,D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(&d))));
    profile::Profile p;p.engine="Unreal Engine";p.ueExtended=p.replayLut=p.shaderReplacements=true;
    p.dir="profiles/Profiles/silverpalace";p.ueVersion="5.4.1";
    p.replayHash="24132875";
    profile::ShaderRule rule;rule.hash="crc32:24132875";rule.ueVersion="5.4.1";p.shaders.push_back(rule);
    for(int n:{16,32,64}){p.replaySize=n;OK(replay::compatible(p));}
    p.replaySize=48;OK(!replay::compatible(p));p.replaySize=32;
    p.ueVersion="5.5.0";OK(!replay::compatible(p));
    p.shaders[0].ueVersion="5.5";OK(replay::compatible(p));
    p.replayHash="../abcde";OK(!replay::compatible(p));
    p.replayHash="24132875";p.ueVersion=p.shaders[0].ueVersion="5.4.1";
    p.replaySize=n;if(argc>2)p.dir=argv[2];
    replay::init(d,p);OK(replay::ready);
    D3D12_HEAP_PROPERTIES hp{};hp.Type=D3D12_HEAP_TYPE_DEFAULT;
    D3D12_RESOURCE_DESC desc{};
    desc.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE3D;desc.Format=DXGI_FORMAT_R16G16B16A16_FLOAT;
    desc.Width=desc.Height=desc.DepthOrArraySize=n;desc.MipLevels=desc.SampleDesc.Count=1;
    desc.Flags=D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
    ID3D12Resource *lut=nullptr,*read=nullptr;
    OK(SUCCEEDED(d->CreateCommittedResource(&hp,D3D12_HEAP_FLAG_NONE,&desc,D3D12_RESOURCE_STATE_RENDER_TARGET,nullptr,IID_PPV_ARGS(&lut))));
    replay::watch(d,lut,desc);OK(replay::slots.size()==1);
    auto& a=*replay::slots.at(lut);
    D3D12_DESCRIPTOR_HEAP_DESC hd{};hd.Type=D3D12_DESCRIPTOR_HEAP_TYPE_RTV;hd.NumDescriptors=1;
    ID3D12DescriptorHeap* rtv=nullptr;OK(SUCCEEDED(d->CreateDescriptorHeap(&hd,IID_PPV_ARGS(&rtv))));
    d->CreateRenderTargetView(lut,nullptr,replay::cpu(rtv));
    hp.Type=D3D12_HEAP_TYPE_READBACK;desc={};desc.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;
    desc.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;const UINT pitch=(n*8+255)&~255u, volumeBytes=pitch*n*n;desc.Width=6*volumeBytes+128*sizeof(UINT64);desc.Height=desc.DepthOrArraySize=desc.MipLevels=desc.SampleDesc.Count=1;
    OK(SUCCEEDED(d->CreateCommittedResource(&hp,D3D12_HEAP_FLAG_NONE,&desc,D3D12_RESOURCE_STATE_COPY_DEST,nullptr,IID_PPV_ARGS(&read))));
    ID3D12CommandQueue* q;ID3D12CommandAllocator* alloc;ID3D12GraphicsCommandList* cl;ID3D12Fence* fence;
    D3D12_COMMAND_QUEUE_DESC qd{};
    OK(SUCCEEDED(d->CreateCommandQueue(&qd,IID_PPV_ARGS(&q))));
    OK(SUCCEEDED(d->CreateCommandAllocator(qd.Type,IID_PPV_ARGS(&alloc))));
    OK(SUCCEEDED(d->CreateCommandList(0,qd.Type,alloc,nullptr,IID_PPV_ARGS(&cl))));
    OK(SUCCEEDED(d->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&fence))));
    float white[4]={1,1,1,1},black[4]={};
    cl->ClearRenderTargetView(replay::cpu(rtv),white,0,nullptr);
    cl->ClearRenderTargetView(replay::cpu(a.rtv),black,0,nullptr);
    a.state=D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
    auto barrier=[&](auto from,auto to){
        D3D12_RESOURCE_BARRIER b{};
        b.Transition={lut,D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,from,to};cl->ResourceBarrier(1,&b);
    };
    barrier(D3D12_RESOURCE_STATE_RENDER_TARGET,a.state);
    auto sample=[&](UINT64 offset){
        barrier(a.state,D3D12_RESOURCE_STATE_COPY_SOURCE);
        D3D12_TEXTURE_COPY_LOCATION src{},dst{};src.pResource=lut;
        dst.pResource=read;dst.Type=D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
        dst.PlacedFootprint={offset,{DXGI_FORMAT_R16G16B16A16_FLOAT,n,n,n,pitch}};
        D3D12_BOX box={0,0,0,n,n,n};
        cl->CopyTextureRegion(&dst,0,0,0,&src,&box);
        barrier(D3D12_RESOURCE_STATE_COPY_SOURCE,a.state);
    };
    a.fresh=true;replay::configure({},true);
    OK(!replay::record(cl,418,true));a.known=true;
    OK(!replay::record(cl,418,true));sample(0);
    OK(a.live&&a.last[1]==418);
    OK(replay::record(cl,418,true)&&!replay::didWork);
    OK(replay::record(cl,1500,true)&&a.last[1]==1500);
    replay::configure({{"toneMapHueProcessor",2},{"toneMapGammaCorrection",1.9},{"colorGradeContrast",1.8},
                       {"colorGradeSaturation",2},{"toneMapGameNits",500},{"colorGradeFlare",NAN}},true);
    OK(replay::record(cl,418,true));
    OK(a.last[2]==418&&a.last[4]==2&&a.last[5]==2&&a.last[10]==1.8f&&a.last[11]==2&&a.last[14]==0);
    sample(3*volumeBytes);
    D3D12_QUERY_HEAP_DESC td{};
    td.Type=D3D12_QUERY_HEAP_TYPE_TIMESTAMP;
    td.Count=128;
    ID3D12QueryHeap* timestamps=nullptr;
    UINT64 frequency=0;
    OK(SUCCEEDED(q->GetTimestampFrequency(&frequency)) && frequency);
    OK(SUCCEEDED(d->CreateQueryHeap(&td,IID_PPV_ARGS(&timestamps))));
    for(int i=0;i<64;i++){
        const double x=(i%2)?2.:0.;
        replay::configure({{"colorGradeContrast",x},{"colorGradeSaturation",x},
            {"colorGradeHighlights",x},{"colorGradeShadows",x},{"colorGradeExposure",x*2},
            {"colorGradeHighlightSaturation",x},{"colorGradeBlowout",x},{"colorGradeFlare",x},
            {"toneMapHueProcessor",double(i%3)},{"toneMapGammaCorrection",double(i%3)}},true);
        cl->EndQuery(timestamps,D3D12_QUERY_TYPE_TIMESTAMP,i*2);
        OK(replay::record(cl,418,true)&&replay::didWork);
        cl->EndQuery(timestamps,D3D12_QUERY_TYPE_TIMESTAMP,i*2+1);
        if(i>=62)sample((i-58)*volumeBytes);
    }
    cl->ResolveQueryData(timestamps,D3D12_QUERY_TYPE_TIMESTAMP,0,128,read,6*volumeBytes);
    replay::configure({{"colorGradeExposure",1.75}},true);
    OK(replay::record(cl,418,true)&&a.last[7]==1.75f);
    OK(!replay::record(cl,418,false));sample(volumeBytes);
    OK(!replay::record(cl,418,true));sample(2*volumeBytes);
    OK(a.live&&replay::record(cl,418,true));
    replay::configure({{"toneMapType",0}},true);
    OK(!replay::record(cl,418,true)&&!a.live);
    OK(SUCCEEDED(cl->Close()));ID3D12CommandList* lists[]={cl};q->ExecuteCommandLists(1,lists);
    OK(SUCCEEDED(q->Signal(fence,1)));HANDLE event=CreateEventW(nullptr,FALSE,FALSE,nullptr);
    OK(SUCCEEDED(fence->SetEventOnCompletion(1,event)));OK(WaitForSingleObject(event,10000)==WAIT_OBJECT_0);
    OK(SUCCEEDED(d->GetDeviceRemovedReason()));
    void* ptr=nullptr;OK(SUCCEEDED(read->Map(0,nullptr,&ptr)));auto data=static_cast<unsigned short*>(ptr);
    const auto* times=reinterpret_cast<const UINT64*>(data+3*volumeBytes);
    double ms[64];
    for(int i=0;i<64;++i){
        OK(times[i*2+1]>=times[i*2]);
        ms[i]=1000.0*(times[i*2+1]-times[i*2])/frequency;
    }
    std::sort(ms,ms+64);
    printf("GPU edge=%u median=%.5f p95=%.5f max=%.5f ms\n",n,(ms[31]+ms[32])/2,ms[60],ms[63]);
    timestamps->Release();
    printf("FP16 red: active=%04x disabled=%04x re-enabled=%04x\n",data[0],data[volumeBytes/2],data[volumeBytes]);
    OK(data[0]!=0x3c00&&data[volumeBytes/2]==0x3c00&&data[volumeBytes]!=0x3c00);
    for(UINT i=0;i<6*volumeBytes/2;i++){
        if(i%(pitch/2)>=n*4)continue;
        OK((data[i]&0x7c00)!=0x7c00);
        if(i>=volumeBytes/2&&i<volumeBytes)OK(data[i]==0x3c00);
    }
    printf("64 updates, 6 full FP16 volumes finite, %u native texels restored exactly\n",n*n*n);
    read->Unmap(0,nullptr);replay::release();CloseHandle(event);
    read->Release();lut->Release();rtv->Release();cl->Release();alloc->Release();q->Release();fence->Release();d->Release();
    puts("PASS");
}
