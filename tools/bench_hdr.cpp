// Hardware microbenchmark for the shared SM5 final pass, no swapchain or frame pacing.
#include <d3d11.h>
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <vector>
#include "filter.h"
#include "game_hdr.h"
#include "shaders_hlsl.h"
#include "shaders_dxbc.h"
using namespace cfx;
using namespace cfx::shader_cache;
static void check(HRESULT hr) { if(FAILED(hr)){printf("HRESULT %08lx\n",hr); exit(2);} }
int main(){
 gamehdr::SetBackendApi(2);gamehdr::Startup(0);
 if(!gamehdr::ActiveProfile() || !gamehdr::ActiveProfile()->UsesUeLut())return 5;
 gamehdr::ResetProfileValues();gamehdr::SetProfileValue("toneMapPeakNits",418,false);
 ID3D11Device* d; ID3D11DeviceContext* c;
 check(D3D11CreateDevice(nullptr,D3D_DRIVER_TYPE_HARDWARE,nullptr,0,nullptr,0,D3D11_SDK_VERSION,&d,nullptr,&c));
 IDXGIDevice* dx; check(d->QueryInterface(IID_PPV_ARGS(&dx))); IDXGIAdapter* a;check(dx->GetAdapter(&a));
 DXGI_ADAPTER_DESC ad; check(a->GetDesc(&ad));printf("%ls\n",ad.Description);
 ID3D11VertexShader* vs; ID3D11PixelShader* ps;
 check(d->CreateVertexShader(kVs5,sizeof kVs5,nullptr,&vs));
 check(d->CreatePixelShader(kFinal5,sizeof kFinal5,nullptr,&ps));
 c->VSSetShader(vs,nullptr,0); c->PSSetShader(ps,nullptr,0); c->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
 D3D11_SAMPLER_DESC sd={}; sd.Filter=D3D11_FILTER_MIN_MAG_MIP_LINEAR;sd.AddressU=sd.AddressV=sd.AddressW=D3D11_TEXTURE_ADDRESS_CLAMP;
 ID3D11SamplerState* sm;check(d->CreateSamplerState(&sd,&sm));c->PSSetSamplers(10,1,&sm);
 D3D11_BUFFER_DESC bd={};bd.ByteWidth=sizeof(shaders::CB);bd.BindFlags=D3D11_BIND_CONSTANT_BUFFER;
 ID3D11Buffer* buf;check(d->CreateBuffer(&bd,nullptr,&buf));c->PSSetConstantBuffers(10,1,&buf);
 ID3D11Query *q,*start,*stop; D3D11_QUERY_DESC qd={D3D11_QUERY_TIMESTAMP_DISJOINT,0};
 check(d->CreateQuery(&qd,&q));qd.Query=D3D11_QUERY_TIMESTAMP;check(d->CreateQuery(&qd,&start));check(d->CreateQuery(&qd,&stop));
 for(UINT h:{1080u,1440u,2160u}){
 UINT w=h*16/9;
 D3D11_TEXTURE2D_DESC td={w,h,1,1,DXGI_FORMAT_R10G10B10A2_UNORM,{1,0},D3D11_USAGE_DEFAULT,D3D11_BIND_SHADER_RESOURCE|D3D11_BIND_RENDER_TARGET};
 std::vector<unsigned> pixels(w*h);unsigned rng=1;for(auto &p:pixels)p=(rng=rng*1664525+1013904223)|0xc0000000u;
 D3D11_SUBRESOURCE_DATA data={pixels.data(),w*4,0}; ID3D11Texture2D *in,*out; check(d->CreateTexture2D(&td,&data,&in)); check(d->CreateTexture2D(&td,nullptr,&out));
 ID3D11ShaderResourceView* srv;check(d->CreateShaderResourceView(in,nullptr,&srv)); c->PSSetShaderResources(10,1,&srv);
 ID3D11RenderTargetView* rt;check(d->CreateRenderTargetView(out,nullptr,&rt));c->OMSetRenderTargets(1,&rt,nullptr);
 D3D11_VIEWPORT vp={0,0,float(w),float(h),0,1};c->RSSetViewports(1,&vp);
 unsigned long long baseline=0;
 std::vector<unsigned> reference(w*h),stress(w*h);
 for(int mode:{0,1,2,3,4,5,6}){
 gamehdr::ResetProfileValues();
 gamehdr::SetProfileValue("toneMapPeakNits",418,false);
 if(mode==4||mode==5){
    for(const char* key:{"colorGradeContrast","colorGradeSaturation","colorGradeHighlights","colorGradeShadows","colorGradeExposure","colorGradeFlare","colorGradeBlowout"})
        gamehdr::SetProfileValue(key,10000,false);
 }

 gamehdr::SetProfileValue("colorGradeHighlightSaturation",mode==1||mode==2?0.5:1.0,false);
 gamehdr::SetProfileValue("subtitleGain",mode==2?0.7:1.0,false);
 Settings s{};s.enabled=true;s.toneCurve=8;s.hdrMode=1;s.hdrPaperWhite=203;s.hdrPeakNits=418;s.effectiveGameHdr=s.effectiveGameHdrRequiresPq=true;
 s.hudProtectEnabled=false;s.hdrLocal=0;
 shaders::CBFormatFlags f{};f.outputPq=f.isTenBit=f.allowMerged=f.colorSpaceKnown=true;
 shaders::CB cb{};shaders::FillCB(cb,s,0,w,h,0,418,f,true); c->UpdateSubresource(buf,0,nullptr,&cb,0,0);
 if(!cb.padRow3c||!(cb.flags&shaders::FLAG_MERGED)||!(cb.flags&shaders::FLAG_RENODRT)||!(cb.flags&shaders::FLAG_PQ)){printf("unexpected flags %x\n",cb.flags);return 3;}
 std::vector<double> samples;
 for(int i=0;i<25;i++){
 c->Begin(q);c->End(start);for(int j=0;j<16;j++)c->Draw(3,0);c->End(stop);c->End(q);
 auto read=[&](ID3D11Query* query,auto& val){HRESULT hr;while((hr=c->GetData(query,&val,sizeof val,0))==S_FALSE)Sleep(0);check(hr);};
 D3D11_QUERY_DATA_TIMESTAMP_DISJOINT t;read(q,t);UINT64 l,r;read(start,l);read(stop,r);
 if(i>=5&&!t.Disjoint)samples.push_back(1000.*(r-l)/t.Frequency/16);
 }
 if(samples.empty())return 4;std::sort(samples.begin(),samples.end());
 D3D11_TEXTURE2D_DESC rd=td;rd.Usage=D3D11_USAGE_STAGING;rd.BindFlags=0;rd.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
 ID3D11Texture2D* stage;check(d->CreateTexture2D(&rd,nullptr,&stage));c->CopyResource(stage,out);
 D3D11_MAPPED_SUBRESOURCE map;check(c->Map(stage,0,D3D11_MAP_READ,0,&map));
 unsigned long long sum=0;
 for(UINT y=0;y<h;++y){
 auto row=reinterpret_cast<unsigned*>(static_cast<char*>(map.pData)+y*map.RowPitch);
 for(UINT x=0;x<w;++x){
    auto index=y*w+x;
    unsigned value=row[x]&0x3fffffffu;
    sum+=value;
    if(mode==0)reference[index]=value;
    if(mode==4)stress[index]=value;
    if(((mode==3||mode==6)&&value!=reference[index])||(mode==5&&value!=stress[index]))return 7;
 }
 }
 c->Unmap(stage,0);stage->Release();
 if(!mode)baseline=sum;
 printf("sum=%llu ",sum);
 if(!sum || (mode==4&&sum==baseline) || (mode==3&&sum!=baseline) || ((mode==1||mode==2)&&sum==baseline))return 6;
 printf("%up mode=%d batches=%zu median=%.4f ms p95=%.4f ms\n",h,mode,samples.size(),samples[samples.size()/2],samples[(samples.size()*95-1)/100]);
 }
 in->Release();out->Release();srv->Release();rt->Release();
 }
 c->ClearState();return 0;
}
