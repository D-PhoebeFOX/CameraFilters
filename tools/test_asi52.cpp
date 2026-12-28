#define main test_opti_main
#include "test_opti_host.cpp"
#undef main
#undef NOMINMAX
#define main test_display_main
#include "test_display52.cpp"
#undef main
static bool enabled=false,saw=false,load=false,reset=false;
static std::array<float,4> above,below;
static float bottom=0;
static bool supplyMask=false;
static float ev=0,contrast=1,sat=1,strength=0;
static void observe(IDXGISwapChain* swap,unsigned space){
    ComPtr<ID3D11Texture2D> bb;OK(swap->GetBuffer(0,IID_PPV_ARGS(&bb)));
    if(supplyMask){
        constexpr GUID key{0x65427291,0x360c,0x4493,{0x91,0xd2,0xe6,0x56,0x81,0xec,0x29,0x72}};
        ComPtr<ID3D11Device> d;bb->GetDevice(&d);
        D3D11_TEXTURE2D_DESC t;bb->GetDesc(&t);
        t.Format=DXGI_FORMAT_R8_UNORM;t.BindFlags=D3D11_BIND_SHADER_RESOURCE;t.MiscFlags=0;
        std::vector<unsigned char> pixels(t.Width*t.Height);
        pixels[95*t.Width]=255;
        D3D11_SUBRESOURCE_DATA data={pixels.data(),t.Width,0};
        ComPtr<ID3D11Texture2D> mask;OK(d->CreateTexture2D(&t,&data,&mask));
        OK(swap->SetPrivateDataInterface(key,mask.Get()));
    }
    pixel=read(bb.Get());above=read(bb.Get(),95);below=read(bb.Get(),96);observed=space;++calls;
}
static bool toggle(const char* label,bool* b){
    if(!strstr(label,"##cf52"))return false;
    saw=true;
    if(*b==enabled)return false;
    *b=enabled;return true;
}
static bool slider(const char* label,float* v,float,float,const char*){
    float target;
    if(strstr(label,"##cf52bottom"))target=bottom;
    else if(strstr(label,"##cf52ev"))target=ev;
    else if(strstr(label,"##cf52ct"))target=contrast;
    else if(strstr(label,"##cf52sat"))target=sat;
    else if(strstr(label,"##cf52lut"))target=strength;
    else return false;
    if(*v==target)return false;
    *v=target;return true;
}
static bool button(const char* label){
    return (load&&strstr(label,"##cf52load"))||(reset&&strstr(label,"##cf52reset"));
}
static bool path(const char* label,char* out,size_t n){
    if(!load||!strstr(label,"##cf52path"))return false;
    snprintf(out,n,"swap.cube");return true;
}
#ifndef CF52_SWAP_TEST
int main(int argc,char**argv){
    CHECK(argc==2);
    bool packaged=!strncmp(argv[1],"package",7);
    bool eligible=!strcmp(argv[1],"approved")||!strcmp(argv[1],"package-on");
    auto asi=LoadLibraryW(L"CameraFilters.asi");CHECK(asi);
    auto init=(void(*)())GetProcAddress(asi,"InitializeASI");CHECK(init);init();
    auto opti=(bool(*)(const OptiPluginApi*,OptiPlugin*))GetProcAddress(asi,"OptiPluginInit");
    auto api=MakeApi();api.Checkbox=toggle;api.SliderFloat=slider;api.Button=button;api.InputText=path;
    CHECK(opti&&opti(&api,reinterpret_cast<OptiPlugin*>(1))&&g_draw);
    auto watch=(bool(*)(decltype(&observe)))GetProcAddress(asi,"CF52TestObserve");
    if(packaged){CHECK(!watch);}else{CHECK(watch&&watch(observe)==eligible); }
    HWND hwnd=CreateWindowExW(0,L"STATIC",L"CF52",WS_OVERLAPPEDWINDOW,0,0,128,128,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);
    CHECK(hwnd);
    DXGI_SWAP_CHAIN_DESC sd={};
    sd.BufferCount=2;sd.BufferDesc.Width=128;sd.BufferDesc.Height=128;sd.BufferDesc.Format=DXGI_FORMAT_R16G16B16A16_FLOAT;
    sd.BufferUsage=DXGI_USAGE_RENDER_TARGET_OUTPUT;sd.OutputWindow=hwnd;sd.SampleDesc.Count=1;sd.Windowed=TRUE;sd.SwapEffect=DXGI_SWAP_EFFECT_FLIP_DISCARD;
    ComPtr<ID3D11Device> dev;ComPtr<ID3D11DeviceContext> ctx;ComPtr<IDXGISwapChain> swap;
    OK(D3D11CreateDeviceAndSwapChain(nullptr,D3D_DRIVER_TYPE_HARDWARE,nullptr,0,nullptr,0,D3D11_SDK_VERSION,&sd,&swap,&dev,nullptr,&ctx));
    ComPtr<IDXGISwapChain3> chain;OK(swap.As(&chain));
    g_draw(g_userData);CHECK(saw==eligible);
    if(packaged){puts("PASS package menu");return 0;}
    if(!eligible){puts("PASS ownership bypass");return 0;}
    for(int i=0;i<6;i++){
        bool pqMode=i%2;
        if(i)OK(swap->ResizeBuffers(2,128+16*i,128,pqMode?DXGI_FORMAT_R10G10B10A2_UNORM:DXGI_FORMAT_R16G16B16A16_FLOAT,0));
        OK(chain->SetColorSpace1(pqMode?DXGI_COLOR_SPACE_RGB_FULL_G2084_NONE_P2020:DXGI_COLOR_SPACE_RGB_FULL_G10_NONE_P709));
        ComPtr<ID3D11Texture2D> bb;OK(swap->GetBuffer(0,IID_PPV_ARGS(&bb)));
        ComPtr<ID3D11RenderTargetView> rt;OK(dev->CreateRenderTargetView(bb.Get(),nullptr,&rt));
        ComPtr<ID3D11PixelShader> ui;
        bool paint=false;
        if(!pqMode&&GetModuleHandleW(L"FarCry5.exe"))OK(dev->CreatePixelShader(cf52ps,sizeof(cf52ps),nullptr,&ui));
        auto frame=[&](){
            g_draw(g_userData);
            float rgba[]={pqMode?pq(100):.75f,pqMode?pq(100):.25f,pqMode?pq(100):.125f,1};
            ctx->ClearRenderTargetView(rt.Get(),rgba);
            if(paint){
                ctx->OMSetRenderTargets(1,rt.GetAddressOf(),nullptr);
                ctx->PSSetShader(ui.Get(),nullptr,0);
                ctx->OMSetRenderTargets(0,nullptr,nullptr);
                D3D11_BOX box={0,95,0,1,96,1};
                unsigned short data[]={0x3800,0x3800,0x3800,0x3c00};
                ctx->UpdateSubresource(bb.Get(),0,&box,data,8,8);
                ctx->PSSetShader(nullptr,nullptr,0);
            }
            unsigned prev=calls;OK(swap->Present(0,0));CHECK(calls==prev+1);
            CHECK(observed==12||observed==1);return pixel;
        };
        enabled=false;ev=0;sat=1;strength=0;
        auto original=frame();
        auto actual=observed;
        // Some native modules explicitly override the requested transfer function.
        auto expectedSpace=GetModuleHandleW(L"ffxiv_dx11.exe")?12u:GetModuleHandleW(L"DyingLightGame.exe")?1u:pqMode?12u:1u;
        CHECK(actual==expectedSpace);
        enabled=true;ev=1;auto bright=frame();
        printf("cycle=%d base=%.5f ev=%.5f\n",i,original[0],bright[0]);
        printf("requested=%d actual=%u\n",pqMode?12:1,actual);
        CHECK(actual==observed&&original[0]>.01f);
        for(int k=0;k<3;k++){
            double expected=actual==12?pq(float(std::min(10000.,2*nits(original[k])))):2*original[k];
            CHECK(fabs(bright[k]-expected)<.004);
        }
        bottom=25;CHECK(frame()==bright&&above==bright&&below==original);
        supplyMask=true;bottom=0;CHECK(frame()==bright&&below==bright);
        supplyMask=false;CHECK(frame()==bright&&above==original&&below==bright);
        CHECK(frame()==bright&&above==bright);
        if(ui){
            paint=true;CHECK(frame()==bright&&below==bright);
            printf("UI sample=%.4f\n",above[0]);CHECK(fabs(above[0]-.5f)<.002f);
            paint=false;CHECK(frame()==bright&&above==bright);
        }
        enabled=false;CHECK(frame()==original);
        enabled=true;CHECK(frame()==bright);
        ev=0;sat=0;auto grey=frame();CHECK(fabs(grey[0]-grey[2])<.002f);
        sat=1;
        if(actual==1){
            load=true;strength=1;auto lut=frame();load=false;
            CHECK(fabs(lut[0]-original[2])<.002f&&fabs(lut[2]-original[0])<.002f);
        }
        reset=true;CHECK(frame()==original);reset=false;strength=0;
    }
    CHECK(dev->GetDeviceRemovedReason()==S_OK);
    printf("PASS frames=%u\n",calls);
}
#endif
