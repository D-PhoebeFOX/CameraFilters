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
    REQUIRE(argc==7);
    auto library=LoadLibraryW(L".\\CameraFilters.asi");
    REQUIRE(library);
    auto draw=reinterpret_cast<decltype(&cfx::dx11_adapter::draw)>(GetProcAddress(library,"CameraFilters_Draw11"));
    REQUIRE(draw);
    ID3D11Device* d=nullptr;
    ID3D11DeviceContext* c=nullptr;
    OK(D3D11CreateDevice(nullptr,D3D_DRIVER_TYPE_WARP,nullptr,0,nullptr,0,D3D11_SDK_VERSION,&d,nullptr,&c));
    ID3D11PixelShader* video=nullptr;
    for(int i=1;i<=4;i++){
        std::ifstream file(argv[i],std::ios::binary);
        std::string source((std::istreambuf_iterator<char>(file)),{});
        auto* code=compile(source,"ps_5_0");
        ID3D11PixelShader* shader=nullptr;
        OK(d->CreatePixelShader(code->GetBufferPointer(),code->GetBufferSize(),nullptr,&shader));
        std::ofstream out(std::string(argv[i])+".cso",std::ios::binary);
        out.write((char*)code->GetBufferPointer(),code->GetBufferSize());
        REQUIRE(out.good());
        if(std::string(argv[i]).find("E70DCC4C")!=std::string::npos)video=shader;
        else shader->Release();
        code->Release();
    }
    REQUIRE(video);
    auto* vsCode=compile("void main(uint i:SV_VertexID,out float4 a:TEXCOORD0,out float4 b:TEXCOORD1,out float4 p:SV_Position){a=0.5;b=1;p=float4(i==1?3:-1,i==2?3:-1,0,1);}","vs_5_0");
    ID3D11VertexShader* vs=nullptr;
    OK(d->CreateVertexShader(vsCode->GetBufferPointer(),vsCode->GetBufferSize(),nullptr,&vs));
    c->VSSetShader(vs,nullptr,0);
    auto* psCode=compile("float4 main():SV_Target{return 0.25;}","ps_5_0");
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
    ID3D11Buffer *globals=nullptr,*params=nullptr;
    OK(d->CreateBuffer(&bd,nullptr,&globals));
    OK(d->CreateBuffer(&bd,nullptr,&params));
    float values[64]={};
    values[27]=1;
    c->UpdateSubresource(globals,0,nullptr,values,0,0);
    c->PSSetConstantBuffers(0,1,&globals);
    c->PSSetConstantBuffers(13,1,&globals);
    values[27]=0;
    auto probe=[&](float nits,bool match){
        values[22]=nits; values[23]=203;
        c->UpdateSubresource(params,0,nullptr,values,0,0);
        BOOL applied=draw(c,original,video,params,13,match?td.Format:DXGI_FORMAT_R8G8B8A8_UNORM,3,0);
        REQUIRE(bool(applied)==match);
        ID3D11PixelShader* restored=nullptr;
        ID3D11Buffer* bound=nullptr;
        c->PSGetShader(&restored,nullptr,nullptr);
        c->PSGetConstantBuffers(13,1,&bound);
        REQUIRE(restored==original && bound==globals);
        restored->Release();bound->Release();
        c->CopyResource(read,output);
        D3D11_MAPPED_SUBRESOURCE mapped{};
        OK(c->Map(read,0,D3D11_MAP_READ,0,&mapped));
        float result=((float*)mapped.pData)[0];
        c->Unmap(read,0);
        return result;
    };
    float a=probe(203,true),b=probe(406,true),f=probe(406,false),r=probe(203,true);
    printf("neutral %.6f double %.6f fallback %.6f reset %.6f\n",a,b,f,r);
    REQUIRE(fabs(a-.5)<.001 && fabs(b-.68584)<.002 && fabs(f-.25)<.001 && fabs(a-r)<.001);
    auto load=[&](int index,const char* model){
        std::ifstream file(argv[index],std::ios::binary);
        std::string src((std::istreambuf_iterator<char>(file)),{});
        auto code=compile(src,model);
        std::ofstream out(std::string(argv[index])+".cso",std::ios::binary);
        out.write((char*)code->GetBufferPointer(),code->GetBufferSize());
        REQUIRE(out.good());
        return code;
    };
    auto *proxyVS=load(5,"vs_5_0"),*proxyPS=load(6,"ps_5_0");
    ID3D11VertexShader* finalVS=nullptr;
    ID3D11PixelShader* finalPS=nullptr;
    OK(d->CreateVertexShader(proxyVS->GetBufferPointer(),proxyVS->GetBufferSize(),nullptr,&finalVS));
    OK(d->CreatePixelShader(proxyPS->GetBufferPointer(),proxyPS->GetBufferSize(),nullptr,&finalPS));
    ID3D11ShaderResourceView* intermediate=nullptr;
    OK(d->CreateShaderResourceView(output,nullptr,&intermediate));
    ID3D11Texture2D* display=nullptr;
    td.Usage=D3D11_USAGE_DEFAULT;
    td.CPUAccessFlags=0;
    td.BindFlags=D3D11_BIND_RENDER_TARGET;
    OK(d->CreateTexture2D(&td,nullptr,&display));
    ID3D11RenderTargetView* finalRT=nullptr;
    OK(d->CreateRenderTargetView(display,nullptr,&finalRT));
    auto chain=[&](float nits){
        c->PSSetShaderResources(0,1,&view);
        c->OMSetRenderTargets(1,&target,nullptr);
        c->VSSetShader(vs,nullptr,0);
        values[20]=1;values[21]=1000;
        probe(nits,true);
        c->OMSetRenderTargets(1,&finalRT,nullptr);
        c->PSSetShaderResources(0,1,&intermediate);
        c->VSSetShader(finalVS,nullptr,0);
        REQUIRE(draw(c,original,finalPS,params,13,td.Format,3,0));
        c->CopyResource(read,display);
        D3D11_MAPPED_SUBRESOURCE mapped{};
        OK(c->Map(read,0,D3D11_MAP_READ,0,&mapped));
        float x=((float*)mapped.pData)[0];
        c->Unmap(read,0);
        return x;
    };
    float lo=chain(203),hi=chain(406);
    printf("scRGB %.6f %.6f\n",lo,hi);
    REQUIRE(fabs(lo-.21404114*203/80)<.002 && fabs(hi-2*lo)<.002);
    c->ClearState();
    c->Flush();

}
