#pragma once
#include <d3dx12_core.h>
#include <d3dx12_barriers.h>
#include "resource_upgrade.h"

namespace cfx::texture_clone {
// One immutable descriptor pair and two format-specific pipelines. The caller
// owns the DIRECT list and keeps this object alive until its last fence.
class Transfer {
    ID3D12Resource* tex[2]{};
    ID3D12DescriptorHeap *srv=nullptr,*rtv=nullptr;
    ID3D12RootSignature* root=nullptr;
    ID3D12PipelineState* pipeline[2]{};
    D3D12_GPU_DESCRIPTOR_HANDLE inputs[2]{};
    D3D12_CPU_DESCRIPTOR_HANDLE outputs[2]{};
    UINT width=0,height=0;
public:
    Transfer()=default;
    Transfer(const Transfer&)=delete;
    Transfer& operator=(const Transfer&)=delete;
    ~Transfer(){
        for(auto* p:pipeline) if(p) p->Release();
        if(root) root->Release();
        if(srv) srv->Release();
        if(rtv) rtv->Release();
        for(auto* t:tex) if(t) t->Release();
    }
    template<class Compiler>
    bool init(ID3D12Device* dev,ID3D12Resource* fp,Compiler compile){
        if(!dev || !fp || tex[0]) return false;
        struct Scope {
            bool prior=resource_upgrade::ThreadBypass();
            Scope(){resource_upgrade::SetThreadBypass(true);}
            ~Scope(){resource_upgrade::SetThreadBypass(prior);}
        } scope;
        tex[0]=resource_upgrade::RetainOriginal(fp);
        if(!tex[0]) return false;
        tex[1]=fp;
        fp->AddRef();
        D3D12_RESOURCE_DESC d[2]{};
        for(UINT i=0;i<2;i++){
            tex[i]->GetDesc(&d[i]);
            if(!(d[i].Flags&D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET) ||
               (d[i].Flags&D3D12_RESOURCE_FLAG_DENY_SHADER_RESOURCE)) return false;
        }
        if(d[0].Format!=DXGI_FORMAT_R8G8B8A8_UNORM && d[0].Format!=DXGI_FORMAT_B8G8R8A8_UNORM &&
           d[0].Format!=DXGI_FORMAT_R16G16B16A16_UNORM && d[0].Format!=DXGI_FORMAT_R10G10B10A2_UNORM) return false;
        width=UINT(d[0].Width);height=d[0].Height;
        D3D12_DESCRIPTOR_HEAP_DESC h={D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV,2,D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE,0};
        if(FAILED(dev->CreateDescriptorHeap(&h,IID_PPV_ARGS(&srv)))) return false;
        h.Type=D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
        h.Flags=D3D12_DESCRIPTOR_HEAP_FLAG_NONE;
        if(FAILED(dev->CreateDescriptorHeap(&h,IID_PPV_ARGS(&rtv)))) return false;
        D3D12_CPU_DESCRIPTOR_HANDLE cpu{};
        srv->GetCPUDescriptorHandleForHeapStart(&cpu);
        srv->GetGPUDescriptorHandleForHeapStart(&inputs[0]);
        rtv->GetCPUDescriptorHandleForHeapStart(&outputs[0]);
        UINT stride=dev->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
        inputs[1].ptr=inputs[0].ptr+stride;
        outputs[1].ptr=outputs[0].ptr+dev->GetDescriptorHandleIncrementSize(h.Type);
        D3D12_DESCRIPTOR_RANGE range={D3D12_DESCRIPTOR_RANGE_TYPE_SRV,1,0,0,0};
        D3D12_ROOT_PARAMETER param{};
        param.ParameterType=D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
        param.DescriptorTable={1,&range};
        param.ShaderVisibility=D3D12_SHADER_VISIBILITY_PIXEL;
        D3D12_ROOT_SIGNATURE_DESC rd={1,&param,0,nullptr,D3D12_ROOT_SIGNATURE_FLAG_NONE};
        ID3DBlob* sig=nullptr;
        if(FAILED(D3D12SerializeRootSignature(&rd,D3D_ROOT_SIGNATURE_VERSION_1,&sig,nullptr))) return false;
        HRESULT hr=dev->CreateRootSignature(0,sig->GetBufferPointer(),sig->GetBufferSize(),IID_PPV_ARGS(&root));
        sig->Release();
        if(FAILED(hr)) return false;
        ID3DBlob *vs=nullptr,*ps=nullptr;
        if(!compile("float4 main(uint i:SV_VertexID):SV_Position{return float4(i==1?3:-1,i==2?3:-1,0,1);}","main","vs_5_0",&vs)) return false;
        if(!compile("Texture2D<float4> t:register(t0);float4 main(float4 p:SV_Position):SV_Target{return t.Load(int3(p.xy,0));}","main","ps_5_0",&ps)){
            vs->Release();return false;
        }
        D3D12_GRAPHICS_PIPELINE_STATE_DESC p{};
        p.pRootSignature=root;
        p.VS={vs->GetBufferPointer(),vs->GetBufferSize()};
        p.PS={ps->GetBufferPointer(),ps->GetBufferSize()};
        p.BlendState=CD3DX12_BLEND_DESC(D3D12_DEFAULT);
        p.RasterizerState=CD3DX12_RASTERIZER_DESC(D3D12_DEFAULT);
        p.RasterizerState.CullMode=D3D12_CULL_MODE_NONE;
        p.SampleMask=UINT_MAX;
        p.SampleDesc.Count=1;
        p.PrimitiveTopologyType=D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
        p.NumRenderTargets=1;
        for(UINT i=0;i<2;i++){
            dev->CreateShaderResourceView(tex[i],nullptr,cpu);
            dev->CreateRenderTargetView(tex[i],nullptr,outputs[i]);
            cpu.ptr+=stride;
            p.RTVFormats[0]=d[i].Format;
            hr=dev->CreateGraphicsPipelineState(&p,IID_PPV_ARGS(&pipeline[i]));
            if(FAILED(hr)) break;
        }
        vs->Release();ps->Release();
        return SUCCEEDED(hr);
    }
    bool record(ID3D12GraphicsCommandList* list,bool toFloat,D3D12_RESOURCE_STATES nativeState,D3D12_RESOURCE_STATES floatState){
        if(!list || !pipeline[1] || list->GetType()!=D3D12_COMMAND_LIST_TYPE_DIRECT) return false;
        const UINT dst=toFloat?1:0,src=1-dst;
        D3D12_RESOURCE_STATES states[]={nativeState,floatState};
        D3D12_RESOURCE_BARRIER b[2]{};
        UINT n=0;
        for(UINT i=0;i<2;i++){
            auto target=i==dst?D3D12_RESOURCE_STATE_RENDER_TARGET:D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
            if(states[i]!=target) b[n++]=CD3DX12_RESOURCE_BARRIER::Transition(tex[i],states[i],target);
        }
        if(n) list->ResourceBarrier(n,b);
        list->SetDescriptorHeaps(1,&srv);
        list->SetGraphicsRootSignature(root);
        list->SetGraphicsRootDescriptorTable(0,inputs[src]);
        list->SetPipelineState(pipeline[dst]);
        list->OMSetRenderTargets(1,&outputs[dst],FALSE,nullptr);
        D3D12_VIEWPORT vp={0,0,float(width),float(height),0,1};
        D3D12_RECT sc={0,0,LONG(width),LONG(height)};
        list->RSSetViewports(1,&vp);
        list->RSSetScissorRects(1,&sc);
        list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        list->DrawInstanced(3,1,0,0);
        for(UINT i=0;i<n;i++) std::swap(b[i].Transition.StateBefore,b[i].Transition.StateAfter);
        if(n) list->ResourceBarrier(n,b);
        return true;
    }
};
}
