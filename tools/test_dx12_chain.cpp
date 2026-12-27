// Standalone WARP test. Each draw samples the previous pass's output.
#include <windows.h>
#include <d3d12.h>
#include <dxgi1_4.h>
#ifdef CFX_GRAPH_RUNTIME
#include <MinHook.h>
#include "depth_capture.h"
#include "game_hdr_d3d12.h"
#include "game_hdr.h"
#include "settings.h"
namespace cfx { Settings g_settings; }
#endif
#include <d3dx12.h>

#include <fstream>
#include <vector>
#include <map>
#include <cstring>
#include <cstdlib>
#include <cstdio>
#define CHECK(x) do{HRESULT hr_=(x);if(FAILED(hr_)){printf("line %d hr %lx\n",__LINE__,hr_);return 1;}}while(0)
int main(int argc,char** argv){
    if(argc!=7 && argc!=9)return 2;
    const bool graph=argc==9;
    bool expectOverride=false,broken=false,wrongView=false;
    float gain=graph?float(atoi(argv[7])):1;
    std::ofstream trace;
    if(graph)trace.open(argv[8]);
    IDXGIFactory4* factory=nullptr;
    IDXGIAdapter* warp=nullptr;
    ID3D12Device* d=nullptr;
    CHECK(CreateDXGIFactory1(IID_PPV_ARGS(&factory)));
    CHECK(factory->EnumWarpAdapter(IID_PPV_ARGS(&warp)));
    CHECK(D3D12CreateDevice(warp,D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(&d)));
#ifdef CFX_GRAPH_RUNTIME
    using namespace cfx;
    if(MH_Initialize()!=MH_OK)return 6;
    settings::Load();
    const bool review=std::getenv("CFX_GUARD_TEST")!=nullptr;
    settings::SetInt("GameHdrGraphTrace",!review);
    if(review){
        g_settings.enabled=true;g_settings.hdrWorkMode=2;
        gamehdr::SetBackendApi(2);
        gamehdr::RefreshModuleConflicts();
        gamehdr::Startup();
        if(!gamehdr::ActiveProfile())return 8;
        broken=std::string(std::getenv("CFX_GUARD_TEST"))=="gap";
        wrongView=std::string(std::getenv("CFX_GUARD_TEST"))=="wrong-view";
        expectOverride=!broken && !wrongView;
    }
    depth::InstallD3D12(d);
    if(!gamehdr::dx12::Initialize(d,g_settings)||gamehdr::dx12::GraphTracing()==review)return 7;
    if(review && !gamehdr::dx12::ReplacementEnabled())return 9;
#endif
    ID3D12CommandQueue* queue=nullptr;
    ID3D12CommandAllocator* allocator=nullptr;
    ID3D12GraphicsCommandList* cmd=nullptr;
    D3D12_COMMAND_QUEUE_DESC q{};
    CHECK(d->CreateCommandQueue(&q,IID_PPV_ARGS(&queue)));
    CHECK(d->CreateCommandAllocator(q.Type,IID_PPV_ARGS(&allocator)));
    CHECK(d->CreateCommandList(0,q.Type,allocator,nullptr,IID_PPV_ARGS(&cmd)));
    CD3DX12_DESCRIPTOR_RANGE range(D3D12_DESCRIPTOR_RANGE_TYPE_SRV,1,0);
    CD3DX12_DESCRIPTOR_RANGE extra(D3D12_DESCRIPTOR_RANGE_TYPE_SRV,1,1);
    CD3DX12_ROOT_PARAMETER table[3];
    table[0].InitAsDescriptorTable(1,&range,D3D12_SHADER_VISIBILITY_PIXEL);
    table[1].InitAsDescriptorTable(1,&extra,D3D12_SHADER_VISIBILITY_PIXEL);
    table[2].InitAsConstants(1,0,0,D3D12_SHADER_VISIBILITY_PIXEL);
    CD3DX12_STATIC_SAMPLER_DESC sampler(0,D3D12_FILTER_MIN_MAG_MIP_POINT,
        D3D12_TEXTURE_ADDRESS_MODE_CLAMP,D3D12_TEXTURE_ADDRESS_MODE_CLAMP,D3D12_TEXTURE_ADDRESS_MODE_CLAMP);
    CD3DX12_ROOT_SIGNATURE_DESC desc(graph?3:1,table,1,&sampler);
    ID3DBlob *blob=nullptr;
    ID3D12RootSignature* root=nullptr;
    CHECK(D3D12SerializeRootSignature(&desc,D3D_ROOT_SIGNATURE_VERSION_1,&blob,nullptr));
    CHECK(d->CreateRootSignature(0,blob->GetBufferPointer(),blob->GetBufferSize(),IID_PPV_ARGS(&root)));
    ID3D12DescriptorHeap *rt=nullptr,*srv=nullptr;
    D3D12_DESCRIPTOR_HEAP_DESC hd{D3D12_DESCRIPTOR_HEAP_TYPE_RTV,5};
    CHECK(d->CreateDescriptorHeap(&hd,IID_PPV_ARGS(&rt)));
    hd.Type=D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
    hd.Flags=D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
    CHECK(d->CreateDescriptorHeap(&hd,IID_PPV_ARGS(&srv)));
    D3D12_CPU_DESCRIPTOR_HANDLE r{},s{}; rt->GetCPUDescriptorHandleForHeapStart(&r);srv->GetCPUDescriptorHandleForHeapStart(&s);
    D3D12_GPU_DESCRIPTOR_HANDLE g{}; srv->GetGPUDescriptorHandleForHeapStart(&g);
    auto stride=d->GetDescriptorHandleIncrementSize(hd.Type);
    auto heap=CD3DX12_HEAP_PROPERTIES(D3D12_HEAP_TYPE_READBACK);
    auto buf=CD3DX12_RESOURCE_DESC::Buffer(4096);
    ID3D12Resource *read=nullptr,*tex[5]{};
    CHECK(d->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&buf,D3D12_RESOURCE_STATE_COPY_DEST,nullptr,IID_PPV_ARGS(&read)));
    heap=CD3DX12_HEAP_PROPERTIES(D3D12_HEAP_TYPE_DEFAULT);
    const auto fmt=graph?DXGI_FORMAT_R16G16B16A16_FLOAT:DXGI_FORMAT_R32G32B32A32_FLOAT;
    auto td=CD3DX12_RESOURCE_DESC::Tex2D(fmt,4,4,1,1,1,0,D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET);
    cmd->SetDescriptorHeaps(1,&srv);
    cmd->SetGraphicsRootSignature(root);
    cmd->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    D3D12_VIEWPORT vp{0,0,4,4,0,1};
    D3D12_RECT rect{0,0,4,4};
    cmd->RSSetViewports(1,&vp);
    cmd->RSSetScissorRects(1,&rect);
    auto rtStride=d->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
    auto extraRt=r;extraRt.ptr+=4*rtStride;
    auto extraCpu=s;extraCpu.ptr+=4*stride;
    auto extraGpu=g;extraGpu.ptr+=4*stride;
    std::map<UINT64,int> reads,writes;
    auto views=[&](int id,D3D12_CPU_DESCRIPTOR_HANDLE out,D3D12_CPU_DESCRIPTOR_HANDLE in,UINT64 gpu){
        d->CreateRenderTargetView(tex[id],nullptr,out);
        d->CreateShaderResourceView(tex[id],nullptr,in);
        reads[gpu]=id+1;writes[out.ptr]=id+1;
    };
    if(graph){
        CHECK(d->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&td,D3D12_RESOURCE_STATE_RENDER_TARGET,nullptr,IID_PPV_ARGS(&tex[4])));
        views(4,extraRt,extraCpu,extraGpu.ptr);
    }
    const auto gpuBase=g.ptr;
    for(int i=0;i<4;i++){
        CHECK(d->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&td,D3D12_RESOURCE_STATE_RENDER_TARGET,nullptr,IID_PPV_ARGS(&tex[i])));
        views(i,r,s,gpuBase+i*stride);
        auto transition=[&](D3D12_RESOURCE_STATES a,D3D12_RESOURCE_STATES b){
            auto bar=CD3DX12_RESOURCE_BARRIER::Transition(tex[i],a,b);
            cmd->ResourceBarrier(1,&bar);
        };
        if(!i){
            float color[]={.125f,.5f,.875f,1};
            cmd->ClearRenderTargetView(r,color,0,nullptr);
            transition(D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
        }else{
            std::ifstream file(argv[i],std::ios::binary);
            std::vector<char> code((std::istreambuf_iterator<char>(file)),{});
            D3D12_GRAPHICS_PIPELINE_STATE_DESC p{};
            p.pRootSignature=root;
            std::ifstream vsFile(argv[3+i],std::ios::binary);
            std::vector<char> vs((std::istreambuf_iterator<char>(vsFile)),{});
            p.VS={vs.data(),vs.size()};
            p.PS={code.data(),code.size()};
            p.SampleMask=UINT_MAX;
            p.BlendState=CD3DX12_BLEND_DESC(D3D12_DEFAULT);
            p.RasterizerState=CD3DX12_RASTERIZER_DESC(D3D12_DEFAULT);
            p.RasterizerState.CullMode=D3D12_CULL_MODE_NONE;
            p.PrimitiveTopologyType=D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
            p.NumRenderTargets=1;p.RTVFormats[0]=fmt;p.SampleDesc.Count=1;
            const bool split=graph && i==1,merge=graph && i==2;
            if(split){p.NumRenderTargets=2;p.RTVFormats[1]=fmt;}
            ID3D12PipelineState* state=nullptr;
            printf("pass %d size %zu\n",i,code.size());CHECK(d->CreateGraphicsPipelineState(&p,IID_PPV_ARGS(&state)));
            cmd->SetPipelineState(state);
            cmd->SetGraphicsRootDescriptorTable(0,g);
            D3D12_CPU_DESCRIPTOR_HANDLE outputs[]={r,extraRt};
            if(graph){
                auto other=merge?extraGpu:g;
                if(wrongView && i==3)other=extraGpu;
                cmd->SetGraphicsRootDescriptorTable(1,other);
                UINT bits;memcpy(&bits,&gain,sizeof(bits));
                cmd->SetGraphicsRoot32BitConstant(2,bits,0);
                trace<<reads.at(g.ptr)<<" "<<(merge?reads.at(other.ptr):0)<<" "
                     <<writes.at(outputs[0].ptr)<<" "<<(split?writes.at(outputs[1].ptr):0)<<"\n";
            }
            cmd->OMSetRenderTargets(p.NumRenderTargets,outputs,FALSE,nullptr);
            cmd->DrawInstanced(3,1,0,0);
            if(broken && i==2)cmd->DrawInstanced(3,1,0,0);
            if(split){
                auto bar=CD3DX12_RESOURCE_BARRIER::Transition(tex[4],D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_COPY_SOURCE);
                cmd->ResourceBarrier(1,&bar);
                D3D12_PLACED_SUBRESOURCE_FOOTPRINT aux{3072,{fmt,4,4,1,256}};
                CD3DX12_TEXTURE_COPY_LOCATION to(read,aux),from(tex[4],0u);
                cmd->CopyTextureRegion(&to,0,0,0,&from,nullptr);
                bar=CD3DX12_RESOURCE_BARRIER::Transition(tex[4],D3D12_RESOURCE_STATE_COPY_SOURCE,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
                cmd->ResourceBarrier(1,&bar);
            }
            transition(D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_COPY_SOURCE);
            D3D12_PLACED_SUBRESOURCE_FOOTPRINT fp{UINT64(i-1)*1024,{fmt,4,4,1,256}};
            CD3DX12_TEXTURE_COPY_LOCATION dst(read,fp),source(tex[i],0u);
            cmd->CopyTextureRegion(&dst,0,0,0,&source,nullptr);
            transition(D3D12_RESOURCE_STATE_COPY_SOURCE,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
            g.ptr+=stride;
        }
        s.ptr+=stride;r.ptr+=d->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
    }
    CHECK(cmd->Close());
    ID3D12CommandList* lists[]={cmd};
    queue->ExecuteCommandLists(1,lists);
    ID3D12Fence* fence=nullptr;
    CHECK(d->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&fence)));
    CHECK(queue->Signal(fence,1));
    HANDLE done=CreateEvent(nullptr,FALSE,FALSE,nullptr);
    CHECK(fence->SetEventOnCompletion(1,done));
    if(WaitForSingleObject(done,10000)!=WAIT_OBJECT_0 || fence->GetCompletedValue()!=1)return 3;
    CloseHandle(done);
#ifdef CFX_GRAPH_RUNTIME
    gamehdr::dx12::FlushGraph(tex[3]);
    gamehdr::dx12::Shutdown();
    MH_DisableHook(MH_ALL_HOOKS);MH_Uninitialize();
#endif
    void* data=nullptr;
    CHECK(read->Map(0,nullptr,&data));
    if(graph){
        const unsigned short rgb[]={0x3000,0x3800,0x3b00};
        for(int y=0;y<16;y++)for(int x=0;x<4;x++){
            auto v=static_cast<unsigned short*>(data)+128*y+x*4;
            int pass=y/4;
            for(int channel=0;channel<3;channel++){
                int base=(pass==1||pass==2)?0x3c00:rgb[pass==3?2-channel:channel];
                int expected=base+(gain==2?1024*(pass==3?1:pass+1):0);
                if(pass==2 && expectOverride)expected+=1024;
                if(v[channel]!=expected){printf("pass %d expected %x got %x\n",pass,expected,v[channel]);return 5;}
            }
        }
        read->Unmap(0,nullptr);
        printf("FP16 MRT gain %.0f 64/64 PASS\n",gain);
        return 0;
    }
    for(int y=0;y<12;y++)for(int x=0;x<4;x++){
        auto v=static_cast<float*>(data)+64*y+x*4;
        if(v[0]!=.875f||v[1]!=.5f||v[2]!=.125f){
            printf("pass %d RGB %f %f %f\n",1+y/4,v[0],v[1],v[2]);return 4;
        }
    }
    read->Unmap(0,nullptr);
    puts("DX12 chained PS RGB 48/48 PASS");
}
