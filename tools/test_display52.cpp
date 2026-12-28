#define NOMINMAX
#include "display52.h"
#include "filter.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <array>
namespace cfx::settings { const char* IniPath(){return "CameraFilters.ini";} }
using namespace cfx::display52;
#define CHECK(b) do{if(!(b)){fprintf(stderr,"FAIL %d: %s\n",__LINE__,#b);exit(2);}}while(0)
#define OK(b) CHECK(SUCCEEDED(b))
static Pass pass;
static Grade grade;
static unsigned calls=0,observed=0;
static std::array<float,4> pixel;
static std::array<float,4> read(ID3D11Texture2D *bb,unsigned y=0){
    ComPtr<ID3D11Device> dev;bb->GetDevice(&dev);
    ComPtr<ID3D11DeviceContext> c;dev->GetImmediateContext(&c);
    D3D11_TEXTURE2D_DESC t;bb->GetDesc(&t);
    t.Width=t.Height=1;t.Usage=D3D11_USAGE_STAGING;t.CPUAccessFlags=D3D11_CPU_ACCESS_READ;t.MiscFlags=t.BindFlags=0;
    ComPtr<ID3D11Texture2D> stage;
    OK(dev->CreateTexture2D(&t,nullptr,&stage));
    D3D11_BOX box={0,y,0,1,y+1,1};
    c->CopySubresourceRegion(stage.Get(),0,0,0,0,bb,0,&box);
    D3D11_MAPPED_SUBRESOURCE m;
    OK(c->Map(stage.Get(),0,D3D11_MAP_READ,0,&m));
    std::array<float,4> out;
    if(t.Format==DXGI_FORMAT_R16G16B16A16_FLOAT){
        auto v=(unsigned short*)m.pData;
        for(int i=0;i<4;i++){
            int e=(v[i]>>10)&31;
            CHECK(e!=31);
            out[i]=std::ldexp(float((v[i]&1023)+(e?1024:0)),(e?e:1)-25)*(v[i]&32768?-1:1);
        }
    }else{
        auto v=*(unsigned*)m.pData;
        for(int i=0;i<3;i++)out[i]=float((v>>(10*i))&1023)/1023;
        out[3]=float(v>>30)/3;
    }
    c->Unmap(stage.Get(),0);
    return out;
}
static void process(ID3D11Texture2D* bb,unsigned space){
    ComPtr<ID3D11Device> dev;bb->GetDevice(&dev);
    observed=space;
    if(!pass.dev){
        CHECK(pass.init(dev.Get()));
        char err[256]{};
        CHECK(cfx::filter::LoadLutFromFile("swap.cube",err,sizeof err));
        std::vector<float> rgb;int n;uint64_t gen;
        cfx::filter::detail::GetLutSnapshot(rgb,n,gen);
        CHECK(pass.upload(rgb,n));
        CHECK(!pass.upload({},n));
    }
    ComPtr<ID3D11DeviceContext> ctx;dev->GetImmediateContext(&ctx);
    D3D11_PRIMITIVE_TOPOLOGY before,after;
    ctx->IAGetPrimitiveTopology(&before);
    CHECK(pass.draw(bb,space,grade)==(grade.neutral()?Result::Bypass:Result::Applied));
    ctx->IAGetPrimitiveTopology(&after);CHECK(before==after);
    pixel=read(bb);++calls;
}
static void callback(IDXGISwapChain* swap,unsigned space){
    ComPtr<ID3D11Texture2D> bb;OK(swap->GetBuffer(0,IID_PPV_ARGS(&bb)));
    process(bb.Get(),space);
}
static float pq(float nits){
    double x=pow(nits/10000.,2610./16384.);
    return float(pow((3424./4096.+2413./128.*x)/(1+2392./128.*x),2523./32.));
}
static double nits(double v){
    double t=pow(v,32./2523.);
    return 10000*pow(std::max(0.,t-3424./4096.)/(2413./128.-2392./128.*t),16384./2610.);
}
static void measure(ID3D11Texture2D* bb,unsigned space,Grade g,const char* name){
    auto d=pass.dev.Get();
    ComPtr<ID3D11DeviceContext> ctx;d->GetImmediateContext(&ctx);
    D3D11_QUERY_DESC q={D3D11_QUERY_TIMESTAMP_DISJOINT,0};
    ComPtr<ID3D11Query> ticks,start,end;
    OK(d->CreateQuery(&q,&ticks));q.Query=D3D11_QUERY_TIMESTAMP;
    OK(d->CreateQuery(&q,&start));OK(d->CreateQuery(&q,&end));
    auto wait=[&](ID3D11Query* query,void* data,unsigned bytes){
        auto limit=GetTickCount64()+3000;
        HRESULT hr;
        while((hr=ctx->GetData(query,data,bytes,0))==S_FALSE){
            CHECK(GetTickCount64()<limit);Sleep(1);
        }
        OK(hr);
    };
    ComPtr<ID3D11RenderTargetView> rt;OK(d->CreateRenderTargetView(bb,nullptr,&rt));
    std::vector<double> times;
    for(int i=0;i<135;i++){
        float col[]={.5f,.35f,.2f,1};
        ctx->ClearRenderTargetView(rt.Get(),col);
        ctx->Begin(ticks.Get());ctx->End(start.Get());
        CHECK(pass.draw(bb,space,g)==(g.neutral()?Result::Bypass:Result::Applied));
        ctx->End(end.Get());ctx->End(ticks.Get());
        D3D11_QUERY_DATA_TIMESTAMP_DISJOINT info{};
        wait(ticks.Get(),&info,sizeof(info));
        CHECK(!info.Disjoint && info.Frequency);
        UINT64 a,b;wait(start.Get(),&a,sizeof(a));wait(end.Get(),&b,sizeof(b));
        if(i>=15)times.push_back(double(b-a)*1000/info.Frequency);
    }
    std::sort(times.begin(),times.end());
    printf("bench space=%u %s median=%.4f p95=%.4f ms\n",space,name,times[60],times[113]);
}
int main(int argc,char** argv){
    const bool bench=argc>1 && !strcmp(argv[1],"bench");
    const bool native=argc>1 && !bench;
    if(native){
        auto asi=LoadLibraryW(L"CameraFilters.asi");CHECK(asi);
        auto init=(void(*)())GetProcAddress(asi,"InitializeASI");CHECK(init);init();
        auto runtime=GetModuleHandleW(L"ReShade.asi");CHECK(runtime);
        auto set=(void(*)(decltype(&callback)))GetProcAddress(runtime,"CF52SetPass");CHECK(set);set(callback);
    }
    HWND hwnd=CreateWindowExW(0,L"STATIC",L"CF52",WS_OVERLAPPEDWINDOW,0,0,128,128,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);
    CHECK(hwnd);
    DXGI_SWAP_CHAIN_DESC sd={};
    sd.BufferCount=2;sd.BufferDesc.Width=bench?2560:128;sd.BufferDesc.Height=bench?1440:128;
    sd.BufferDesc.Format=DXGI_FORMAT_R16G16B16A16_FLOAT;
    sd.BufferUsage=DXGI_USAGE_RENDER_TARGET_OUTPUT;sd.OutputWindow=hwnd;
    sd.SampleDesc.Count=1;sd.Windowed=TRUE;sd.SwapEffect=DXGI_SWAP_EFFECT_FLIP_DISCARD;
    ComPtr<ID3D11Device> device;ComPtr<ID3D11DeviceContext> ctx;ComPtr<IDXGISwapChain> swap;
    OK(D3D11CreateDeviceAndSwapChain(nullptr,D3D_DRIVER_TYPE_HARDWARE,nullptr,0,nullptr,0,D3D11_SDK_VERSION,
        &sd,&swap,&device,nullptr,&ctx));
    ComPtr<IDXGISwapChain3> chain;OK(swap.As(&chain));
    for(int mode=0;mode<2;mode++){
        if(mode)OK(swap->ResizeBuffers(2,bench?2560:192,bench?1440:128,DXGI_FORMAT_R10G10B10A2_UNORM,0));
        auto space=mode?DXGI_COLOR_SPACE_RGB_FULL_G2084_NONE_P2020:DXGI_COLOR_SPACE_RGB_FULL_G10_NONE_P709;
        OK(chain->SetColorSpace1(space));
        ComPtr<ID3D11Texture2D> bb;OK(swap->GetBuffer(0,IID_PPV_ARGS(&bb)));
        ComPtr<ID3D11RenderTargetView> rt;OK(device->CreateRenderTargetView(bb.Get(),nullptr,&rt));
        auto run=[&](Grade g){
            grade=g;float u=pq(100);
            float rgba[]={mode?u:.75f,mode?u:.25f,mode?u:.125f,1};
            ctx->ClearRenderTargetView(rt.Get(),rgba);
            ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_LINELIST);
            unsigned prev=calls;
            if(native)OK(swap->Present(0,0));else process(bb.Get(),space);
            CHECK(calls==prev+1);
            printf("%s %.6f %.6f %.6f\n",observed==12?"PQ":"linear",pixel[0],pixel[1],pixel[2]);
            return pixel;
        };
        auto base=run({});
        unsigned initial=observed;
        printf("requested=%u actual=%u\n",unsigned(space),observed);
        CHECK(initial==1 || initial==12);
        if(!native)CHECK(initial==unsigned(space));
        Grade g;g.ev=1;
        auto brighter=run(g);
        CHECK(observed==initial);
        if(initial==12){
            if(!native)CHECK(fabs(base[0]-pq(100))<.002f);
            CHECK(base[0]>.01f);
            for(int i=0;i<3;i++)
                CHECK(fabs(brighter[i]-pq(float(std::min(10000.,2*nits(base[i])))))<.003f);
        }else{
            CHECK(base[0]>.01f);
            for(int i=0;i<3;i++)CHECK(fabs(brighter[i]-2*base[i])<.003f);
        }
        CHECK(base[3]==brighter[3]);
        if(initial==12){
            g={};g.contrast=0;auto mid=run(g);
            for(int i=0;i<3;i++)CHECK(fabs(mid[i]-pq(.18f*203))<.002f);
            g={};g.saturation=0;auto grey=run(g);
            CHECK(fabs(grey[0]-grey[2])<.002f);
        }
        if(!mode && initial==1){
            g={};g.saturation=0;auto grey=run(g);CHECK(fabs(grey[0]-grey[2])<.001f);
            g={};g.contrast=0;auto mid=run(g);CHECK(fabs(mid[0]-.18f*203/80)<.001f);
            g={};g.strength=1;auto lut=run(g);CHECK(fabs(lut[0]-base[2])<.002f&&fabs(lut[2]-base[0])<.002f);
        }
        CHECK(base==run({}));
        CHECK(device->GetDeviceRemovedReason()==S_OK);
        if(!native && !mode){
            // A nonuniform edge, a negative scRGB component and a value above paper white.
            float bg[]={.125f,-.25f,4.f,1.f};
            ctx->ClearRenderTargetView(rt.Get(),bg);
            unsigned short pix[]={0x3a00,0xb400,0x4400,0x3c00};
            D3D11_BOX box={0,0,0,1,1,1};
            ctx->UpdateSubresource(bb.Get(),0,&box,pix,8,8);
            auto before=read(bb.Get());
            Grade edge;edge.edge=.5f;
            CHECK(pass.draw(bb.Get(),space,edge)==Result::Applied);
            auto after=read(bb.Get());
            CHECK(after[0]>before[0]+.04f && after[1]<-.24f && after[2]>3.99f);
            CHECK(pass.draw(bb.Get(),space,{})==Result::Bypass);
            CHECK(after==read(bb.Get()));
            auto original=pass.copy.Get();
            CHECK(pass.draw(bb.Get(),space,edge)==Result::Applied && original==pass.copy.Get());
            puts("edge, signed scRGB, highlight, copy reuse PASS");
        }
        if(bench){
            Grade m;
            measure(bb.Get(),space,m,"off");
            m.saturation=.8f;
            measure(bb.Get(),space,m,"color");
            m.strength=.5f;m.edge=.4f;
            measure(bb.Get(),space,m,"combined");
        }
        if(!native){
            g.ev=1;CHECK(pass.draw(bb.Get(),DXGI_COLOR_SPACE_RGB_FULL_G22_NONE_P709,g)==Result::Unsupported);
            g.ev=NAN;CHECK(pass.draw(bb.Get(),space,g)==Result::Invalid);
        }
    }
    printf("PASS frames=%u\n",calls);
    return 0;
}
