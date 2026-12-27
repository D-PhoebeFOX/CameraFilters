#include <windows.h>
#include <d3dcompiler.h>
#include "dx11_adapter.h"
#include "dx11_pair.h"
#include "dx11_events.h"
#include <cstdio>
#include <fstream>
#include <string>
#include <cmath>
#include <map>
#include <cstdlib>

#define REQUIRE(x) do {if(!(x)){std::fprintf(stderr,"check failed line %d: %s\n",__LINE__,#x);std::exit(1);}}while(0)
#define OK(x) REQUIRE(SUCCEEDED(x))
static ID3DBlob* compile(const std::string& src,const char* target){
    ID3DBlob *out=nullptr,*err=nullptr;
    HRESULT hr=D3DCompile(src.data(),src.size(),nullptr,nullptr,nullptr,"main",target,0,0,&out,&err);
    if(FAILED(hr) && err) std::fprintf(stderr,"%s",(char*)err->GetBufferPointer());
    if(err)err->Release();
    OK(hr);
    return out;
}
int main(int argc,char** argv){
    auto* psCode=compile("float4 main():SV_Target{return 0.25;}","ps_5_0");
    if(argc==2){
        auto* repl=compile("Texture2D<float4> src:register(t0);cbuffer P:register(b13){float4 params;}float4 main():SV_Target{return src.Load(int3(0,0,0))+params.x/1000;}","ps_5_0");
        auto save=[](ID3DBlob* b,const char* name){
            std::ofstream out(name,std::ios::binary);
            out.write((char*)b->GetBufferPointer(),b->GetBufferSize());
            REQUIRE(out.good());
        };
        save(compile("Texture2D<float4> src:register(t0);float4 main():SV_Target{return src.Load(int3(0,0,0))+1;}","ps_5_0"),"plain.cso");
        save(compile("RWTexture2D<float4> dst:register(u0);[numthreads(1,1,1)] void main(uint3 i:SV_DispatchThreadID){dst[i.xy]=2.0;}","cs_5_0"),"producer.cso");
        save(compile("Texture2D<float4> src:register(t0);cbuffer P:register(b13){float4 values[16];}float4 main():SV_Target{return src.Load(int3(0,0,0))+values[5].x;}","ps_5_0"),"scale.cso");
        save(compile("cbuffer P:register(b13){float4 values[16];}float4 main():SV_Target{return values[15].x+1;}","ps_5_0"),"event.cso");
        save(compile("float4 main():SV_Target{return 0.33;}","ps_5_0"),"title.cso");
        save(compile("float4 main():SV_Target{return 0.44;}","ps_5_0"),"camera.cso");
        save(compile("cbuffer P:register(b13){float4 v[16];}float4 main():SV_Target{return v[14].z+2*v[14].w;}","ps_5_0"),"markers.cso");
        save(compile("cbuffer P:register(b13){float4 v[16];}float4 main():SV_Target{return v[14].y;}","ps_5_0"),"video.cso");
        std::ifstream derived("derived.hlsl");
        if(derived){
            std::string code((std::istreambuf_iterator<char>(derived)),std::istreambuf_iterator<char>());
            save(compile(code,"ps_5_0"),"derived.cso");
        }
        save(psCode,"original.cso");save(repl,"test.cso");
        return 0;
    }
    auto library=LoadLibraryW(L".\\CameraFilters.asi");
    REQUIRE(library);
    auto init=reinterpret_cast<void(*)()>(GetProcAddress(library,"InitializeASI"));
    REQUIRE(init);init();Sleep(1500);
    ID3D11Device* d=nullptr;
    ID3D11DeviceContext* c=nullptr;
    IDXGISwapChain* chain=nullptr;
    bool dmc=argc==5 && std::string(argv[1])=="dmc";
    REQUIRE(cfx::pair11::hasRoom(100,60,20) && !cfx::pair11::hasRoom(100,60,21));
    if(argc==5){
        DXGI_SWAP_CHAIN_DESC sc{};
        sc.BufferDesc.Width=640;sc.BufferDesc.Height=480;
        sc.BufferDesc.Format=DXGI_FORMAT_R8G8B8A8_UNORM;
        bool pq=dmc||std::string(argv[1])=="pq";
        bool linear=std::string(argv[1])=="linear";
        if(pq||linear){
            sc.SwapEffect=DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL;
            sc.BufferDesc.Format=pq?DXGI_FORMAT_R10G10B10A2_UNORM:DXGI_FORMAT_R16G16B16A16_FLOAT;
        }
        sc.BufferCount=2;sc.BufferUsage=DXGI_USAGE_RENDER_TARGET_OUTPUT;
        sc.SampleDesc.Count=1;sc.Windowed=TRUE;
        sc.OutputWindow=CreateWindowW(L"STATIC",L"frame test",WS_OVERLAPPEDWINDOW,0,0,640,480,nullptr,nullptr,nullptr,nullptr);
        REQUIRE(sc.OutputWindow);
        OK(D3D11CreateDeviceAndSwapChain(nullptr,D3D_DRIVER_TYPE_WARP,nullptr,0,nullptr,0,D3D11_SDK_VERSION,&sc,&chain,&d,nullptr,&c));
        if(pq||linear){
            IDXGISwapChain3* swap=nullptr;
            OK(chain->QueryInterface(IID_PPV_ARGS(&swap)));
            auto cs=pq?DXGI_COLOR_SPACE_RGB_FULL_G2084_NONE_P2020:DXGI_COLOR_SPACE_RGB_FULL_G10_NONE_P709;
            UINT support=0;
            OK(swap->CheckColorSpaceSupport(cs,&support));
            if(support&DXGI_SWAP_CHAIN_COLOR_SPACE_SUPPORT_FLAG_PRESENT) OK(swap->SetColorSpace1(cs));
            if(!dmc){for(int frame=0;frame<3;++frame){
                ID3D11Texture2D *back=nullptr,*staging=nullptr;
                OK(chain->GetBuffer(0,IID_PPV_ARGS(&back)));
                ID3D11RenderTargetView* rt=nullptr;
                OK(d->CreateRenderTargetView(back,nullptr,&rt));
                float color[]={.5f,.5f,.5f,1};
                c->ClearRenderTargetView(rt,color);
                D3D11_TEXTURE2D_DESC desc{};
                back->GetDesc(&desc);
                desc.Usage=D3D11_USAGE_STAGING;desc.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
                desc.MiscFlags=0;desc.BindFlags=0;
                OK(d->CreateTexture2D(&desc,nullptr,&staging));
                c->CopyResource(staging,back);
                D3D11_MAPPED_SUBRESOURCE m{};
                OK(c->Map(staging,0,D3D11_MAP_READ,0,&m));
                if(pq) REQUIRE((*(UINT*)m.pData&1023)==512);
                else REQUIRE(*(unsigned short*)m.pData==0x3800);
                c->Unmap(staging,0);
                staging->Release();rt->Release();back->Release();
                OK(chain->Present(0,0));
            }
            printf("swapchain %s present capability=%u\n",argv[1],support);
            return 0;}
        }
    } else OK(D3D11CreateDevice(nullptr,D3D_DRIVER_TYPE_WARP,nullptr,0,nullptr,0,D3D11_SDK_VERSION,&d,nullptr,&c));
    auto* vsCode=compile("void main(uint i:SV_VertexID,out float4 a:TEXCOORD0,out float4 b:TEXCOORD1,out float4 p:SV_Position){a=0.5;b=1;p=float4(i==1?3:-1,i==2?3:-1,0,1);}","vs_5_0");
    ID3D11VertexShader* vs=nullptr;
    OK(d->CreateVertexShader(vsCode->GetBufferPointer(),vsCode->GetBufferSize(),nullptr,&vs));
    c->VSSetShader(vs,nullptr,0);
    ID3D11PixelShader* original=nullptr;
    OK(d->CreatePixelShader(psCode->GetBufferPointer(),psCode->GetBufferSize(),nullptr,&original));
    c->PSSetShader(original,nullptr,0);
    c->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    D3D11_VIEWPORT vp={0,0,4,4,0,1};
    c->RSSetViewports(1,&vp);
    D3D11_RASTERIZER_DESC raster{};
    raster.CullMode=D3D11_CULL_NONE;
    raster.FillMode=D3D11_FILL_SOLID;
    raster.DepthClipEnable=TRUE;
    ID3D11RasterizerState* state=nullptr;
    OK(d->CreateRasterizerState(&raster,&state));
    c->RSSetState(state);
    D3D11_TEXTURE2D_DESC td{};
    td.Width=td.Height=td.ArraySize=td.MipLevels=td.SampleDesc.Count=1;
    td.Format=DXGI_FORMAT_R32G32B32A32_FLOAT;
    td.BindFlags=D3D11_BIND_SHADER_RESOURCE;
    float sample[]={0.5f,0.5f,0.5f,1.f};
    D3D11_SUBRESOURCE_DATA data={sample,16,16};
    ID3D11Texture2D *in=nullptr,*output=nullptr,*read=nullptr;
    OK(d->CreateTexture2D(&td,&data,&in));
    ID3D11ShaderResourceView* view=nullptr;
    OK(d->CreateShaderResourceView(in,nullptr,&view));
    c->PSSetShaderResources(0,1,&view);
    D3D11_SAMPLER_DESC sd{};
    sd.AddressU=sd.AddressV=sd.AddressW=D3D11_TEXTURE_ADDRESS_CLAMP;
    sd.ComparisonFunc=D3D11_COMPARISON_NEVER;
    sd.MaxAnisotropy=1;
    ID3D11SamplerState* sampler=nullptr;
    OK(d->CreateSamplerState(&sd,&sampler));
    c->PSSetSamplers(0,1,&sampler);
    td.Format=dmc?DXGI_FORMAT_R10G10B10A2_UNORM:DXGI_FORMAT_R16G16B16A16_FLOAT;
    td.Width=td.Height=4;
    td.BindFlags=D3D11_BIND_RENDER_TARGET|D3D11_BIND_SHADER_RESOURCE;
    OK(d->CreateTexture2D(&td,nullptr,&output));
    ID3D11RenderTargetView* target=nullptr;
    OK(d->CreateRenderTargetView(output,nullptr,&target));
    c->OMSetRenderTargets(1,&target,nullptr);
    td.BindFlags=0;
    td.Usage=D3D11_USAGE_STAGING;
    td.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
    OK(d->CreateTexture2D(&td,nullptr,&read));
    D3D11_BUFFER_DESC bd{};
    bd.ByteWidth=256;
    bd.BindFlags=D3D11_BIND_CONSTANT_BUFFER;
    ID3D11Buffer* globals=nullptr;
    OK(d->CreateBuffer(&bd,nullptr,&globals));
    c->PSSetConstantBuffers(13,1,&globals);
    UINT indices[]={0,1,2};
    bd.ByteWidth=sizeof(indices);bd.BindFlags=D3D11_BIND_INDEX_BUFFER;
    ID3D11Buffer* ib=nullptr;
    D3D11_SUBRESOURCE_DATA idata={indices,0,0};
    OK(d->CreateBuffer(&bd,&idata,&ib));
    c->IASetIndexBuffer(ib,DXGI_FORMAT_R32_UINT,0);
    unsigned short rgb[3]{};
    auto probe=[&](bool source,bool indexed,int kind=0){
        ID3D11ShaderResourceView* tex=source?view:nullptr;
        c->PSSetShaderResources(0,1,&tex);
        if(kind==1){
            if(indexed)c->DrawIndexedInstanced(3,1,0,0,0);else c->DrawInstanced(3,1,0,0);
        }else if(kind==2){
            UINT args[]={3,1,0,0,0};
            D3D11_BUFFER_DESC desc={};desc.ByteWidth=sizeof(args);desc.MiscFlags=D3D11_RESOURCE_MISC_DRAWINDIRECT_ARGS;
            D3D11_SUBRESOURCE_DATA init={args,0,0};
            ID3D11Buffer* indirect=nullptr;
            OK(d->CreateBuffer(&desc,&init,&indirect));
            if(indexed)c->DrawIndexedInstancedIndirect(indirect,0);else c->DrawInstancedIndirect(indirect,0);
            indirect->Release();
        }else if(indexed)c->DrawIndexed(3,0,0);else c->Draw(3,0);
        ID3D11PixelShader* restored=nullptr;
        ID3D11Buffer* bound=nullptr;
        c->PSGetShader(&restored,nullptr,nullptr);
        c->PSGetConstantBuffers(13,1,&bound);
        REQUIRE(restored==original && bound==globals);
        restored->Release();bound->Release();
        c->CopyResource(read,output);
        D3D11_MAPPED_SUBRESOURCE mapped{};
        OK(c->Map(read,0,D3D11_MAP_READ,0,&mapped));
        memcpy(rgb,mapped.pData,sizeof(rgb));
        auto result=rgb[0];
        c->Unmap(read,0);
        return result;
    };
    if(argc==3 && std::string(argv[1])=="observe"){
        ID3D11DeviceContext1* ranged=nullptr;
        OK(c->QueryInterface(IID_PPV_ARGS(&ranged)));
        ID3D11Buffer* backing=nullptr;
        D3D11_BUFFER_DESC large={};large.ByteWidth=4096;large.BindFlags=D3D11_BIND_CONSTANT_BUFFER;
        OK(d->CreateBuffer(&large,nullptr,&backing));
        UINT start=16,length=32;
        ranged->PSSetConstantBuffers1(0,1,&backing,&start,&length);
        c->DrawInstanced(3,1,0,0);
        ID3D11Buffer* observed=nullptr;
        UINT offset=0,count=0;
        ranged->PSGetConstantBuffers1(0,1,&observed,&offset,&count);
        REQUIRE(observed==backing && offset==start && count==length);
        observed->Release();backing->Release();ranged->Release();
        c->DrawIndexedInstanced(3,1,0,0,0);
        UINT args[]={3,1,0,0,0};
        D3D11_BUFFER_DESC desc={};desc.ByteWidth=sizeof(args);desc.MiscFlags=D3D11_RESOURCE_MISC_DRAWINDIRECT_ARGS;
        D3D11_SUBRESOURCE_DATA init={args,0,0};
        ID3D11Buffer* indirect=nullptr;
        OK(d->CreateBuffer(&desc,&init,&indirect));
        c->DrawIndexedInstancedIndirect(indirect,0);
        c->DrawInstancedIndirect(indirect,0);
        indirect->Release();
        ID3D11DeviceContext* deferred=nullptr;
        OK(d->CreateDeferredContext(0,&deferred));
        deferred->PSSetShader(original,nullptr,0);
        deferred->Release();
    }
    if(argc==3 && std::string(argv[1])=="exposure"){
        float base[440]={},aux[128]={};
        base[436]=1.f;aux[28]=1.f/1024;aux[29]=1.f/32;aux[30]=31;aux[31]=1;
        auto bind=[&](UINT i,float* data,UINT size){
            D3D11_BUFFER_DESC desc={};
            desc.BindFlags=D3D11_BIND_CONSTANT_BUFFER;desc.ByteWidth=size;
            D3D11_SUBRESOURCE_DATA init={data,0,0};
            ID3D11Buffer* buffer=nullptr;
            OK(d->CreateBuffer(&desc,&init,&buffer));
            c->PSSetConstantBuffers(i,1,&buffer);buffer->Release();
        };
        bind(0,base,sizeof(base));bind(1,aux,sizeof(aux));
        c->PSSetShaderResources(1,1,&view);c->PSSetShaderResources(2,1,&view);
        c->PSSetSamplers(1,1,&sampler);
        unsigned expected=std::string(argv[2])=="2"?0x3c00:0x3800;
        unsigned direct=probe(true,false),indexed=probe(true,true);
        printf("ASI post exposure %s: %04x %04x\n",argv[2],direct,indexed);
        REQUIRE(direct==indexed && direct+1>=expected && direct<=expected+1);
        for(int kind=1;kind<=2;++kind)for(bool idx:{false,true}){
            REQUIRE(probe(false,idx,kind)==0x3400);
            REQUIRE(probe(true,idx,kind)==direct);
        }
        puts("instanced and indirect exposure + fallback PASS");
        REQUIRE(probe(false,false)==0x3400);
        return 0;
    }
    if(dmc){
        float mapping[64]={200,1,1000};
        c->UpdateSubresource(globals,0,nullptr,mapping,0,0);
        c->PSSetConstantBuffers(0,1,&globals);
        REQUIRE((probe(true,false)&1023)==256);
        OK(chain->Present(0,0));
        c->OMSetRenderTargets(1,&target,nullptr);
        auto v=probe(true,false)&1023;
        printf("DMC5 PQ %u\n",v);
        REQUIRE(v>=520 && v<=523);
        ID3D11Buffer* empty=nullptr;
        c->PSSetConstantBuffers(0,1,&empty);
        REQUIRE((probe(true,false)&1023)==256);
        return 0;
    }
    if(argc==3 && std::string(argv[1])=="color"){
        float color[]={.125f,.5f,.875f,1};
        c->UpdateSubresource(in,0,nullptr,color,16,16);
        bool swap=std::string(argv[2])=="grimdawn";
        for(bool indexed:{false,true}){
            probe(true,indexed);
            REQUIRE(rgb[0]==(swap?0x3b00:0x3000) && rgb[1]==0x3800 && rgb[2]==(swap?0x3000:0x3b00));
            REQUIRE(probe(false,indexed)==0x3400);
        }
        printf("%s color PASS\n",argv[2]);
        return 0;
    }
    if(argc==3 && std::string(argv[1])=="sea"){
        REQUIRE(probe(true,false)==0x3400);
        td.Usage=D3D11_USAGE_DEFAULT;td.BindFlags=D3D11_BIND_RENDER_TARGET;td.CPUAccessFlags=0;
        ID3D11Texture2D* aux=nullptr;
        ID3D11RenderTargetView* rt[2]={target,nullptr};
        OK(d->CreateTexture2D(&td,nullptr,&aux));
        OK(d->CreateRenderTargetView(aux,nullptr,&rt[1]));
        c->OMSetRenderTargets(2,rt,nullptr);
        float values[96]={};values[92]=400;values[93]=2.2f;
        D3D11_SUBRESOURCE_DATA init={values,0,0};
        bd.ByteWidth=sizeof(values);bd.BindFlags=D3D11_BIND_CONSTANT_BUFFER;
        ID3D11Buffer* cb0=nullptr;
        OK(d->CreateBuffer(&bd,&init,&cb0));
        c->PSSetConstantBuffers(0,1,&cb0);
        auto pq=probe(true,true);
        c->CopyResource(read,aux);
        D3D11_MAPPED_SUBRESOURCE m{};
        OK(c->Map(read,0,D3D11_MAP_READ,0,&m));
        auto raw=*(unsigned short*)m.pData;
        c->Unmap(read,0);
        printf("MRT %04x %04x\n",pq,raw);
        REQUIRE(pq>=0x36d4 && pq<=0x36d8 && raw==0x3800);
        c->OMSetRenderTargets(1,rt,nullptr);
        REQUIRE(probe(true,false)==0x3400);
        return 0;
    }
    if(chain && (std::string(argv[1])=="video" || std::string(argv[1])=="markers" || std::string(argv[1])=="variant")){
        auto signal=[&](const char* name){
            std::ifstream file(name,std::ios::binary);
            std::string code((std::istreambuf_iterator<char>(file)),{});
            ID3D11PixelShader* marker=nullptr;
            OK(d->CreatePixelShader(code.data(),code.size(),nullptr,&marker));
            c->PSSetShader(marker,nullptr,0);
            c->Draw(3,0);
            c->PSSetShader(original,nullptr,0);
            marker->Release();
        };
        auto present=[&]{
            OK(chain->Present(0,0));
            c->OMSetRenderTargets(1,&target,nullptr);
        };
        REQUIRE(probe(true,false)==0);
        if(std::string(argv[1])=="video"){
            signal("title.cso");REQUIRE(probe(true,false)==0x3c00);
            REQUIRE(probe(true,true)==0x3c00);
            present();REQUIRE(probe(true,false)==0);
            signal("camera.cso");REQUIRE(probe(true,false)==0);
            puts("video marker + reset PASS");return 0;
        }
        if(std::string(argv[1])=="variant"){
            signal("camera.cso");REQUIRE(probe(true,false)==0x3c00);
            signal("title.cso");REQUIRE(probe(true,false)==0);
            puts("variant PASS");return 0;
        }
        signal("title.cso");
        REQUIRE(probe(true,false)==0x3c00);
        present();
        REQUIRE(probe(true,false)==0x4200);
        signal("camera.cso");present();
        REQUIRE(probe(true,false)==0x3c00);
        present();
        REQUIRE(probe(true,false)==0x4200);
        puts("title and camera transitions PASS");
        return 0;
    }
    if(chain){
        unsigned first=probe(true,false);
        REQUIRE(first>=0x3c00 && first<=0x4000 && probe(true,false)==first);
        OK(chain->Present(0,0));
        c->OMSetRenderTargets(1,&target,nullptr);
        unsigned second=probe(true,false);
        printf("present %04x -> %04x\n",first,second);
        REQUIRE(second>=0x3c00 && second<=0x4000 && second!=first);
        REQUIRE(cfx::events11::encoding(DXGI_COLOR_SPACE_RGB_FULL_G2084_NONE_P2020)==1);
        REQUIRE(cfx::events11::encoding(DXGI_COLOR_SPACE_RGB_FULL_G10_NONE_P709)==0);
        REQUIRE(cfx::events11::encoding(DXGI_COLOR_SPACE_RGB_FULL_G22_NONE_P709)==-1);
        return 0;
    }
    auto initial=view;
    if(argc==4){
        td.Usage=D3D11_USAGE_DEFAULT;td.CPUAccessFlags=0;
        td.Format=DXGI_FORMAT_R8G8B8A8_UNORM;
        td.BindFlags=D3D11_BIND_RENDER_TARGET|D3D11_BIND_SHADER_RESOURCE|D3D11_BIND_UNORDERED_ACCESS;
        ID3D11Texture2D* low=nullptr;
        OK(d->CreateTexture2D(&td,nullptr,&low));
        ID3D11RenderTargetView* lowRt=nullptr;
        ID3D11ShaderResourceView* lowSr=nullptr;
        OK(d->CreateRenderTargetView(low,nullptr,&lowRt));
        OK(d->CreateShaderResourceView(low,nullptr,&lowSr));
        bool capture=std::string(argv[1])=="capture";
        if(capture || std::string(argv[1])=="multi"){
            ID3D11Texture2D* middle=nullptr;
            ID3D11RenderTargetView* midRt=nullptr;
            ID3D11ShaderResourceView* midView=nullptr;
            OK(d->CreateTexture2D(&td,nullptr,&middle));
            OK(d->CreateRenderTargetView(middle,nullptr,&midRt));
            OK(d->CreateShaderResourceView(middle,nullptr,&midView));
            ID3D11PixelShader *first=nullptr,*second=nullptr;
            auto a=compile("float4 main():SV_Target{return 0.33;}","ps_5_0");
            auto b=compile("float4 main():SV_Target{return 0.44;}","ps_5_0");
            OK(d->CreatePixelShader(a->GetBufferPointer(),a->GetBufferSize(),nullptr,&first));
            OK(d->CreatePixelShader(b->GetBufferPointer(),b->GetBufferSize(),nullptr,&second));
            if(capture){
                std::map<ID3D11Resource*,unsigned> resources;
                std::ofstream trace("trace.txt");
                auto observe=[&](const char* name){
                    ID3D11ShaderResourceView* read=nullptr;
                    ID3D11RenderTargetView* write=nullptr;
                    c->PSGetShaderResources(0,1,&read);
                    c->OMGetRenderTargets(1,&write,nullptr);
                    REQUIRE(read && write);
                    ID3D11Resource *src=nullptr,*dst=nullptr;
                    read->GetResource(&src);write->GetResource(&dst);
                    for(auto res:{src,dst})if(!resources.count(res))resources.emplace(res,unsigned(resources.size()+1));
                    D3D11_RENDER_TARGET_VIEW_DESC desc{};
                    write->GetDesc(&desc);
                    REQUIRE(desc.Format==DXGI_FORMAT_R16G16B16A16_FLOAT || desc.Format==DXGI_FORMAT_R8G8B8A8_UNORM);
                    trace<<name<<" "<<resources.at(src)<<" "<<resources.at(dst)<<" "
                         <<(desc.Format==DXGI_FORMAT_R16G16B16A16_FLOAT?"R16G16B16A16_FLOAT":"R8G8B8A8_UNORM")<<"\n";
                    read->Release();write->Release();src->Release();dst->Release();
                    c->Draw(3,0);
                };
                for(int frame=0;frame<3;frame++){
                    c->PSSetShaderResources(0,1,&initial);
                    c->OMSetRenderTargets(1,&lowRt,nullptr);
                    c->PSSetShader(first,nullptr,0);observe("title");
                    c->OMSetRenderTargets(1,&midRt,nullptr);
                    c->PSSetShaderResources(0,1,&lowSr);
                    c->PSSetShader(second,nullptr,0);observe("camera");
                    c->OMSetRenderTargets(1,&target,nullptr);
                    c->PSSetShaderResources(0,1,&midView);
                    c->PSSetShader(original,nullptr,0);observe("original");
                }
                return 0;
            }
            for(int i=0;i<8;i++){
                float clear[4]={};
                c->PSSetShaderResources(0,1,&initial);
                c->OMSetRenderTargets(1,&lowRt,nullptr);
                c->PSSetShader(first,nullptr,0);
                if(i!=1)c->Draw(3,0);
                if(i==2)c->ClearRenderTargetView(lowRt,clear);
                c->OMSetRenderTargets(1,&midRt,nullptr);
                c->PSSetShaderResources(0,1,i==3?&initial:&lowSr);
                c->PSSetShader(second,nullptr,0);
                if(i!=4)c->DrawIndexed(3,0,0);
                if(i==5)c->ClearRenderTargetView(midRt,clear);
                c->OMSetRenderTargets(1,&target,nullptr);
                c->PSSetShader(original,nullptr,0);
                view=i==6?lowSr:midView;
                auto value=probe(true,false);
                printf("three-stage %d %04x\n",i,value);
                REQUIRE(value==((i==0||i==7)?0x4300:0x3400));
                REQUIRE(probe(true,true)==0x3400);
            }
            return 0;
        }
        for(int i=0;i<3;i++){
            c->OMSetRenderTargets(1,&lowRt,nullptr);
            c->PSSetShaderResources(0,1,&view);
            c->Draw(3,0);
            ID3D11RenderTargetView* restored=nullptr;
            c->OMGetRenderTargets(1,&restored,nullptr);
            REQUIRE(restored==lowRt);restored->Release();
            c->OMSetRenderTargets(1,&target,nullptr);
            view=lowSr;
            auto high=probe(true,true);
            printf("chain %04x\n",high);
            REQUIRE(high==0x4100);
            ID3D11ShaderResourceView* bound=nullptr;
            c->PSGetShaderResources(0,1,&bound);
            REQUIRE(bound==lowSr);bound->Release();
            REQUIRE(probe(true,false)==0x3400);
            auto ua=cfx::pair11::get<ID3D11UnorderedAccessView>(low,cfx::pair11::uavKey);
            REQUIRE(ua);
            ID3D11Resource* clone=nullptr;
            ua->GetResource(&clone);
            float clear[4]={4,4,4,4};
            c->ClearUnorderedAccessViewFloat(ua,clear);
            c->CopyResource(read,clone);
            D3D11_MAPPED_SUBRESOURCE m{};
            OK(c->Map(read,0,D3D11_MAP_READ,0,&m));
            REQUIRE(*(unsigned short*)m.pData==0x4400);
            c->Unmap(read,0);clone->Release();ua->Release();
            td.BindFlags=0;td.Usage=D3D11_USAGE_STAGING;td.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
            ID3D11Texture2D* raw=nullptr;
            OK(d->CreateTexture2D(&td,nullptr,&raw));
            c->CopyResource(raw,low);
            OK(c->Map(raw,0,D3D11_MAP_READ,0,&m));
            REQUIRE(*(unsigned char*)m.pData==64);
            c->Unmap(raw,0);raw->Release();
            view=initial;
        }
        ID3D11UnorderedAccessView* originalUav=nullptr;
        OK(d->CreateUnorderedAccessView(low,nullptr,&originalUav));
        std::ifstream stream("producer.cso",std::ios::binary);
        std::string code((std::istreambuf_iterator<char>(stream)),{});
        ID3D11ComputeShader* cs=nullptr;
        OK(d->CreateComputeShader(code.data(),code.size(),nullptr,&cs));
        c->CSSetShader(cs,nullptr,0);
        ID3D11Texture2D* copy=nullptr;
        td.Usage=D3D11_USAGE_DEFAULT;td.CPUAccessFlags=0;
        td.BindFlags=D3D11_BIND_SHADER_RESOURCE;
        OK(d->CreateTexture2D(&td,nullptr,&copy));
        ID3D11DeviceContext1* ext=nullptr;
        OK(c->QueryInterface(IID_PPV_ARGS(&ext)));
        for(int i=0;i<11;i++){
            c->PSSetShaderResources(0,1,&initial);
            c->CSSetUnorderedAccessViews(0,1,&originalUav,nullptr);
            c->Dispatch(4,4,1);
            ID3D11UnorderedAccessView* check=nullptr;
            c->CSGetUnorderedAccessViews(0,1,&check);
            REQUIRE(check==originalUav);check->Release();
            ID3D11UnorderedAccessView* empty=nullptr;
            c->CSSetUnorderedAccessViews(0,1,&empty,nullptr);
            float zero[4]={};
            if(i==1)c->ClearRenderTargetView(lowRt,zero);
            if(i==2)c->CopyResource(low,copy);
            if(i==3)c->ClearUnorderedAccessViewFloat(originalUav,zero);
            if(i==5)ext->ClearView(lowRt,zero,nullptr,0);
            if(i==6)ext->CopySubresourceRegion1(low,0,0,0,0,copy,0,nullptr,0);
            if(i==7)ext->DiscardView(lowRt);
            if(i==8)ext->DiscardResource(low);
            if(i==9)ext->DiscardView1(lowRt,nullptr,0);
            if(i==10){UINT pixels[16]={};ext->UpdateSubresource1(low,0,nullptr,pixels,16,64,0);}
            view=lowSr;
            auto v=probe(true,false);
            printf("dispatch %d %04x\n",i,v);
            REQUIRE(v==((i==0||i==4)?0x4200:0x3400));
        }
        return 0;
    }
    auto a=probe(false,false),b=probe(true,false),f=probe(false,true),r=probe(true,true);
    printf("FP16 missing=%04x direct=%04x missingIndexed=%04x indexed=%04x\n",a,b,f,r);
    td.Usage=D3D11_USAGE_DEFAULT;
    td.BindFlags=D3D11_BIND_RENDER_TARGET;
    td.CPUAccessFlags=0;
    ID3D11Texture2D* extra=nullptr;
    ID3D11RenderTargetView* rt[2]={target,nullptr};
    OK(d->CreateTexture2D(&td,nullptr,&extra));
    OK(d->CreateRenderTargetView(extra,nullptr,&rt[1]));
    c->OMSetRenderTargets(2,rt,nullptr);
    REQUIRE(probe(true,false)==0x3400);
    c->OMSetRenderTargets(1,&target,nullptr);
    REQUIRE(probe(true,false)==b);
    unsigned expected=argc==3?0x3400:0x3e00;
    REQUIRE(a==0x3400 && f==a && b==expected && r==expected);
    return 0;
}
