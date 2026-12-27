#include <windows.h>
#include <d3dcompiler.h>
#include "dx11_adapter.h"
#include <cstdio>
#include <fstream>
#include <string>
#include <cmath>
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
    REQUIRE(argc==3 || argc==6 || argc==5);
    ID3D11Device* d=nullptr;
    ID3D11DeviceContext* c=nullptr;
    OK(D3D11CreateDevice(nullptr,D3D_DRIVER_TYPE_WARP,nullptr,0,nullptr,0,D3D11_SDK_VERSION,&d,nullptr,&c));
    auto* vsCode=compile("void main(uint i:SV_VertexID,out float4 a:TEXCOORD0,out float4 b:TEXCOORD1,out float4 p:SV_Position){a=0.5;b=1;p=float4(i==1?3:-1,i==2?3:-1,0,1);}","vs_5_0");
    if(argc==5) {
        vsCode->Release();
        vsCode=compile("void main(uint i:SV_VertexID,out float4 p:SV_Position,out float4 a:TEXCOORD0,out float4 b:TEXCOORD1,out float4 c:TEXCOORD2,out float4 d:TEXCOORD3){a=1;b=c=d=0.5;p=float4(i==1?3:-1,i==2?3:-1,0,1);}","vs_5_0");
    }
    ID3D11VertexShader* vs=nullptr;
    OK(d->CreateVertexShader(vsCode->GetBufferPointer(),vsCode->GetBufferSize(),nullptr,&vs));
    c->VSSetShader(vs,nullptr,0);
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
    bd.ByteWidth=512;
    bd.BindFlags=D3D11_BIND_CONSTANT_BUFFER;
    ID3D11Buffer* cb=nullptr;
    OK(d->CreateBuffer(&bd,nullptr,&cb));
    c->PSSetConstantBuffers(0,1,&cb);
    td.Usage=D3D11_USAGE_DEFAULT;td.CPUAccessFlags=0;td.BindFlags=D3D11_BIND_RENDER_TARGET;
    ID3D11Texture2D* second=nullptr;
    OK(d->CreateTexture2D(&td,nullptr,&second));
    ID3D11RenderTargetView* rt[2]={target,nullptr};
    OK(d->CreateRenderTargetView(second,nullptr,&rt[1]));
    auto check=[&](ID3D11Texture2D* texture,float expected,float tolerance){
        c->CopyResource(read,texture);
        D3D11_MAPPED_SUBRESOURCE m{};
        OK(c->Map(read,0,D3D11_MAP_READ,0,&m));
        for(int y=0;y<4;++y){
            float* row=(float*)((char*)m.pData+y*m.RowPitch);
            for(int x=0;x<4;++x)for(int k=0;k<3;++k){
                float v=row[4*x+k];
                if(!std::isfinite(v)||fabs(v-expected)>tolerance){
                    printf("observed %f expected %f\n",v,expected);
                    std::exit(1);
                }
            }
        }
        float value=*(float*)m.pData;
        c->Unmap(read,0);
        return value;
    };
    if(argc==5){
        // Synthetic inputs for the imported UI and post-processing pair.
        c->PSSetShaderResources(1,1,&view);
        c->PSSetShaderResources(2,1,&view);
        c->PSSetSamplers(1,1,&sampler);
        float base[440]={},aux[128]={},values[64]={};
        base[24]=1; base[436]=1;
        aux[28]=1.f/1024;aux[29]=1.f/32;aux[30]=31;aux[31]=1;
        auto bind=[&](UINT index,float* v,UINT size){
            ID3D11Buffer* buf=nullptr;
            bd.ByteWidth=size;
            D3D11_SUBRESOURCE_DATA init={v,0,0};
            OK(d->CreateBuffer(&bd,&init,&buf));
            c->PSSetConstantBuffers(index,1,&buf);
            buf->Release();
        };
        bind(0,base,sizeof(base));bind(1,aux,sizeof(aux));
        std::ifstream params(argv[3],std::ios::binary);
        REQUIRE(params.read((char*)values,sizeof(values)));
        for(int i=1;i<=3;++i){
            std::ifstream file(argv[i==3?4:i],std::ios::binary);
            std::string data((std::istreambuf_iterator<char>(file)),{});
            ID3D11PixelShader* ps=nullptr;
            OK(d->CreatePixelShader(data.data(),data.size(),nullptr,&ps));
            c->PSSetShader(ps,nullptr,0);ps->Release();
            float results[3]={};
            for(int k=0;k<3;++k){
                values[33]=i==1 && k==1?0.f:1.f;
                values[6]=i==2 && k==1?2.f:1.f;
                values[47]=i==3 && k==1?5.f:4.f;
                bind(13,values,sizeof(values));
                c->Draw(3,0);
                c->CopyResource(read,output);
                D3D11_MAPPED_SUBRESOURCE m{};
                OK(c->Map(read,0,D3D11_MAP_READ,0,&m));
                results[k]=*(float*)m.pData;
                c->Unmap(read,0);
                check(output,i==1?values[33]*.5f:results[k],.001f);
            }
            printf("stage %d %.6f -> %.6f -> %.6f\n",i,results[0],results[1],results[2]);
            REQUIRE(results[0]==results[2] && (i==1 || results[1]>results[0]+.001f));
        }
        return 0;
    }
    for(int game=1;game<argc;game++){
        std::ifstream stream(argv[game],std::ios::binary);
        std::string code((std::istreambuf_iterator<char>(stream)),{});
        ID3D11PixelShader* ps=nullptr;
        OK(d->CreatePixelShader(code.data(),code.size(),nullptr,&ps));
        c->PSSetShader(ps,nullptr,0);
        if(game>2){
            c->OMSetRenderTargets(1,rt,nullptr);
            float color[]={.125f,.5f,.875f,1.f};
            c->UpdateSubresource(in,0,nullptr,color,16,16);
            for(int frame=0;frame<12;++frame){
                float sentinel[]={-1,-1,-1,-1};
                c->ClearRenderTargetView(target,sentinel);
                c->Draw(3,0);
                c->CopyResource(read,output);
                D3D11_MAPPED_SUBRESOURCE m{};
                OK(c->Map(read,0,D3D11_MAP_READ,0,&m));
                for(int y=0;y<4;++y){
                    auto row=(float*)((char*)m.pData+m.RowPitch*y);
                    for(int x=0;x<4;++x) for(int k=0;k<4;++k){
                        float expected=color[game==3 && k<3?2-k:k];
                        REQUIRE(fabs(row[x*4+k]-expected)<0.0001f);
                    }
                }
                c->Unmap(read,0);
            }
            printf("color pass %d PASS\n",game);
            ps->Release();
            continue;
        }
        c->OMSetRenderTargets(game,rt,nullptr);
        float values[128]={};
        values[0]=200;values[2]=1000;values[92]=400;values[93]=2.2f;
        c->UpdateSubresource(cb,0,nullptr,values,0,0);
        const float baseline[2][3]={{0.410712f,0.509771f,0.579135f},{0.241976f,0.427186f,0.579135f}};
        unsigned index=0;
        for(float level:{0.18f,0.5f,1.f}){
            float rgba[]={level,level,level,1.f};
            c->UpdateSubresource(in,0,nullptr,rgba,16,16);
            float ref=0;
            for(int i=0;i<12;i++){
                float clear[4]={-1,-1,-1,-1};
                c->ClearRenderTargetView(target,clear);
                if(game==2)c->ClearRenderTargetView(rt[1],clear);
                c->Draw(3,0);
                float v=check(output,i?ref:baseline[game-1][index],i?0.0001f:0.002f);
                if(!i)ref=v;
                if(game==2)check(second,level,0.0001f);
            }
            ++index;
            printf("pass %d gray %.2f PQ %.6f\n",game,level,ref);
        }
        if(game==2){
            float transparent[]={1,1,1,0};
            float sentinel[]={0.25f,0.25f,0.25f,1};
            c->UpdateSubresource(in,0,nullptr,transparent,16,16);
            for(auto t:rt)c->ClearRenderTargetView(t,sentinel);
            c->Draw(3,0);
            check(output,.25f,.0001f);
            check(second,.25f,.0001f);
            puts("transparent UI discard PASS");
        }
        ps->Release();
    }
    return 0;
}
