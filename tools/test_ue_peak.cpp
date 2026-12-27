/* Run from repo root. g++ -std=c++17 tools/test_ue_peak.cpp -o build_tmp/peak.exe -ld3d11 -ld3dcompiler */
#include <d3d11.h>
#include <d3dcompiler.h>
#include <fstream>
#include <iostream>
#include <string>
#include <cmath>
#define OK(expr) do { if(FAILED(expr)){std::cerr<<#expr<<" failed\n";return 1;} } while(0)
int main(){
    std::ifstream file("src/shaders_hlsl.cpp");
    std::string src((std::istreambuf_iterator<char>(file)),{});
    auto start=src.find("float3 LimitUePeak(");
    auto stop=src.find("float3 FromDisplayLinear(",start);
    if(start>=stop || stop==std::string::npos)return 2;
    std::string cs="static float ueGuard; static const float hdrPeakNits=1000,hdrPaperWhite=203;\n";
    cs+=src.substr(start,stop-start);
    cs+=R"(
RWTexture2D<float4> output : register(u0);
[numthreads(1,1,1)]
void main(uint3 id:SV_DispatchThreadID){
    uint i=id.x;
    ueGuard=i==4?0:1;
    float3 c=i==0?float3(12,3,.75):i==1?float3(2,.4,0):i==2?float3(20,0,0):
             i==3?float3(8,8,8):i==4?float3(12,3,.75):float3(0,0,0);
    output[id.xy]=float4(LimitUePeak(c),1);
})";
    ID3DBlob *code=nullptr,*err=nullptr;
    auto hr=D3DCompile(cs.data(),cs.size(),nullptr,nullptr,nullptr,"main","cs_5_0",0,0,&code,&err);
    if(err)std::cerr<<(char*)err->GetBufferPointer();
    OK(hr);
    ID3D11Device *d; ID3D11DeviceContext *ctx;
    OK(D3D11CreateDevice(nullptr,D3D_DRIVER_TYPE_WARP,nullptr,0,nullptr,0,D3D11_SDK_VERSION,&d,nullptr,&ctx));
    ID3D11ComputeShader *shader;
    OK(d->CreateComputeShader(code->GetBufferPointer(),code->GetBufferSize(),nullptr,&shader));
    D3D11_TEXTURE2D_DESC desc={6,1,1,1,DXGI_FORMAT_R16G16B16A16_FLOAT,{1,0},D3D11_USAGE_DEFAULT,D3D11_BIND_UNORDERED_ACCESS,0,0};
    ID3D11Texture2D *tex,*read;
    OK(d->CreateTexture2D(&desc,nullptr,&tex));
    desc.Usage=D3D11_USAGE_STAGING;desc.BindFlags=0;desc.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
    OK(d->CreateTexture2D(&desc,nullptr,&read));
    ID3D11UnorderedAccessView *uav;
    OK(d->CreateUnorderedAccessView(tex,nullptr,&uav));
    ctx->CSSetShader(shader,nullptr,0);ctx->CSSetUnorderedAccessViews(0,1,&uav,nullptr);
    ctx->Dispatch(6,1,1);ctx->ClearState();ctx->CopyResource(read,tex);
    D3D11_MAPPED_SUBRESOURCE m;
    OK(ctx->Map(read,0,D3D11_MAP_READ,0,&m));
    const float peak=1000.f/203;
    float expected[][3]={{peak,peak/4,peak/16},{2,.4f,0},{peak,0,0},{peak,peak,peak},{12,3,.75f},{0,0,0}};
    for(int i=0;i<6;++i){
        for(int j=0;j<3;++j){
            unsigned bits=((unsigned short*)m.pData)[i*4+j];
            int exponent=(bits>>10)&31;
            float x=bits?std::ldexp(1.f+(bits&1023)/1024.f,exponent-15):0;
            if(bits>=0x7c00 || std::fabs(x-expected[i][j])>.005f)return 3;
            std::cout<<x<<" ";
        }
        std::cout<<"PASS\n";
    }
    ctx->Unmap(read,0);
    read->Release();uav->Release();tex->Release();shader->Release();code->Release();ctx->Release();d->Release();
}
