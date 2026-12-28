// CameraFilters - D3D11 renderer (v4.1.0).
//
// Multi-pass filter (grade, bloom, composite) + the ImGui menu, drawn right
// before the original Present. v4.1.0 adds lightweight shader variants,
// on-demand / quarter-or-eighth-res / R11G11B10 bloom targets, a 64x64 GPU
// luminance reduction with a 16 KiB async readback, time-based exposure
// sampling, baked static-grade LUT support and per-stage GPU timestamps.
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <dxgi.h>
#include <dxgi1_4.h> // IDXGISwapChain3::GetCurrentBackBufferIndex
#include <d3d11.h>
#include "dx11_adapter.h"

#include <cstdio>
#include <cstring>
#include <mutex>
#include <string>
#include <vector>

#include "imgui.h"
#include "backends/imgui_impl_dx11.h"

#include "filter.h"
#include "game_hdr.h"
#include "histogram.h"
#include "depth_capture.h"
#include "hooks.h"
#include "i18n.h"
#include "perf_stats.h"
#include "settings.h"
#include "display_info.h"
#include "luminance_readback.h"
#include "shader_tools.h"
#include "shaders_hlsl.h"
#include "logg.h"
#include "opti_menu.h"
#include "shader_cache.h"
#include "stack_guard.h"

namespace cfx {
namespace render {

namespace {

std::recursive_mutex g_mutex;

// Crash-loop guard (same idea as the D3D12 renderer).
bool g_guardArmed = false;
bool g_guardStable = false;
unsigned g_guardFrames = 0;

typedef HRESULT(WINAPI* PFN_D3DCompile)(LPCVOID, SIZE_T, LPCSTR, const D3D_SHADER_MACRO*, ID3DInclude*, LPCSTR, LPCSTR,
                                        UINT, UINT, ID3DBlob**, ID3DBlob**);
PFN_D3DCompile GetD3DCompile()
{
    static PFN_D3DCompile p = nullptr;
    if (p)
        return p;
    HMODULE mod = LoadLibraryW(L"d3dcompiler_47.dll");
    if (!mod)
        mod = LoadLibraryW(L"d3dcompiler_43.dll");
    if (!mod)
        return nullptr;
    p = reinterpret_cast<PFN_D3DCompile>(GetProcAddress(mod, "D3DCompile"));
    return p;
}

template <typename T>
void ReleaseIf(T*& p)
{
    if (p) {
        p->Release();
        p = nullptr;
    }
}

bool CompileShader(const char* src, const char* entry, const char* profile, ID3DBlob** out)
{
    return shader_cache::Compile(src, entry, profile, out);
}

shaders::CBFormatFlags ResolveDxgiFormatFlags(IDXGISwapChain* sc, DXGI_FORMAT fmt)
{
    shaders::CBFormatFlags f;
    const auto& dinfo = display_info::Get();
    f.displayHdr = dinfo.valid && dinfo.hdrEnabled;
    f.desktopWhiteNits = dinfo.sdrWhiteNits;
    if (fmt == DXGI_FORMAT_R10G10B10A2_UNORM) {
        f.isTenBit = true;
        DXGI_COLOR_SPACE_TYPE cs = DXGI_COLOR_SPACE_RGB_FULL_G22_NONE_P709;
        if (hooks::QueryGameSwapChainColorSpace(sc, &cs)) {
            f.colorSpaceKnown = true;
            f.isPq = (cs == DXGI_COLOR_SPACE_RGB_FULL_G2084_NONE_P2020 ||
                      cs == DXGI_COLOR_SPACE_RGB_STUDIO_G2084_NONE_P2020);
        } else {
            f.isPq = false;
        }
        if (g_settings.hdrContainer == 1)
            f.isPq = true;
        else if (g_settings.hdrContainer == 2)
            f.isPq = false;
    } else if (fmt == DXGI_FORMAT_R16G16B16A16_FLOAT) {
        f.isScRgb = true;
    } else if (fmt == DXGI_FORMAT_R8G8B8A8_UNORM || fmt == DXGI_FORMAT_B8G8R8A8_UNORM) {
        f.isSrgbUnorm = true;
    }
    f.allowMerged = true;
    f.allowAutoHdrMerged = true;
    return f;
}

bool CurrentOutputIsPq(IDXGISwapChain* sc, bool fallback)
{
    DXGI_COLOR_SPACE_TYPE cs = DXGI_COLOR_SPACE_RGB_FULL_G22_NONE_P709;
    if (!hooks::QuerySwapChainColorSpace(sc, &cs))
        return fallback;
    return cs == DXGI_COLOR_SPACE_RGB_FULL_G2084_NONE_P2020 ||
           cs == DXGI_COLOR_SPACE_RGB_STUDIO_G2084_NONE_P2020;
}

uint64_t FormatBytesPerPixel(DXGI_FORMAT fmt)
{
    switch (fmt) {
    case DXGI_FORMAT_R16G16B16A16_FLOAT:
    case DXGI_FORMAT_R16G16B16A16_TYPELESS:
        return 8;
    default:
        return 4;
    }
}

class D3D11Renderer final : public Renderer {
public:
    D3D11Renderer() { api = RenderApi::D3D11; }
    ~D3D11Renderer() override { DestroyAll(); }

    void OnPresent(IDXGISwapChain* swapChain) override;
    void OnPreResize(IDXGISwapChain* swapChain) override;
    void OnResize(IDXGISwapChain* swapChain) override {}

private:
    bool EnsureStatic(ID3D11Device* dev);
    void EnsureTimingQueries(ID3D11Device* dev);
    bool EnsureTextures(ID3D11Device* dev, const D3D11_TEXTURE2D_DESC* bd, const Settings& frameSettings);
    bool EnsureBloomTextures(ID3D11Device* dev, const D3D11_TEXTURE2D_DESC& bd, const Settings& s);
    void ReleaseBloom();
    void DrawPasses(ID3D11DeviceContext* ctx, IDXGISwapChain* swapChain, ID3D11RenderTargetView* bbRtv,
                    ID3D11ShaderResourceView* bbSrv, ID3D11Texture2D* bbTex, const D3D11_TEXTURE2D_DESC& bd,
                    const Settings& frameSettings, bool filterPass, int lumaCapture, bool lumaExposure, bool timing);
    void EnsureImGui(ID3D11Device* dev, ID3D11DeviceContext* ctx);
    void ShutdownImGui();
    static void ShutdownImGuiCb(void* p)
    {
        if (p)
            static_cast<D3D11Renderer*>(p)->ShutdownImGui();
    }
    void DestroyAll();
    void TrackVram(int64_t delta)
    {
        vramBytes_ = static_cast<uint64_t>(static_cast<int64_t>(vramBytes_) + delta);
    }

    ID3D11Device* dev_ = nullptr;
    ID3D11DeviceContext* ctx_ = nullptr;
    ID3D11Device* presentDev_ = nullptr;
    ID3D11DeviceContext* presentCtx_ = nullptr;

    ID3D11Texture2D* srcTex_ = nullptr; // copy of the back buffer
    ID3D11ShaderResourceView* srcSrv_ = nullptr;
    ID3D11Texture2D* rt1Tex_ = nullptr; // graded full-res (two-pass)
    ID3D11ShaderResourceView* rt1Srv_ = nullptr;
    ID3D11RenderTargetView* rt1Rtv_ = nullptr;
    ID3D11Texture2D* bloomTex_[2] = {};
    ID3D11ShaderResourceView* bloomSrv_[2] = {};
    ID3D11RenderTargetView* bloomRtv_[2] = {};
    UINT bloomW_ = 0;
    UINT bloomH_ = 0;
    DXGI_FORMAT bloomFmt_ = DXGI_FORMAT_UNKNOWN;
    bool bloomAllocated_ = false;
    bool bloomUsedThisFrame_ = false;
    ULONGLONG bloomLastUseMs_ = 0;
    ID3D11ShaderResourceView* depthDummy_ = nullptr;
    ID3D11Texture2D* blackDummyTex_ = nullptr;
    ID3D11ShaderResourceView* blackDummySrv_ = nullptr;
    ID3D11RenderTargetView* bbRtv_ = nullptr;
    ID3D11ShaderResourceView* bbSrv_ = nullptr;
    ID3D11Texture2D* bbForRtv_ = nullptr;
    ID3D11Texture2D* bbCache_ = nullptr;
    D3D11_TEXTURE2D_DESC fullDesc_ = {};
    D3D11_TEXTURE2D_DESC halfDesc_ = {};
    bool internalFp16_ = false;
    bool internalFp16Requested_ = false;
    ID3D11Device* fp16SupportDevice_ = nullptr;
    bool fp16SupportChecked_ = false;
    bool fp16Supported_ = false;
    ID3D11Device* r11Device_ = nullptr;
    bool r11Checked_ = false;
    bool r11Supported_ = false;
    unsigned shaderGen_ = 0;

    // 64x64 R32F GPU luminance reduction + 16 KiB staging readback.
    ID3D11Texture2D* lumaTex_ = nullptr;
    ID3D11RenderTargetView* lumaRtv_ = nullptr;
    ID3D11Texture2D* lumaStaging_ = nullptr;
    ID3D11Query* histEvent_ = nullptr;
    bool histPending_ = false;
    bool histForExposure_ = false;
    bool exposureActive_ = false;
    bool discardExposure_ = false;
    unsigned long long lastLumSampleMs_ = 0;
    unsigned histSampleSerial_ = 0;

    ID3D11VertexShader* vs_ = nullptr;
    ID3D11PixelShader* psFinalVariant_[static_cast<int>(shaders::ShaderVariant::Count)] = {};
    ID3D11PixelShader* psLuma_ = nullptr;
    ID3D11PixelShader* psBright_ = nullptr;
    ID3D11PixelShader* psBlurH_ = nullptr;
    ID3D11PixelShader* psBlurV_ = nullptr;
    ID3D11PixelShader* psComposite_ = nullptr;
    ID3D11Buffer* cb_ = nullptr;
    ID3D11SamplerState* sampler_ = nullptr;
    ID3D11RasterizerState* rs_ = nullptr;
    ID3D11DepthStencilState* dss_ = nullptr;
    ID3D11BlendState* bs_ = nullptr;

    ID3D11Texture3D* lutTex_ = nullptr;
    ID3D11ShaderResourceView* lutSrv_ = nullptr;
    ID3D11Texture3D* whiteTex_ = nullptr;
    ID3D11ShaderResourceView* whiteSrv_ = nullptr;
    int lutSize_ = 0;
    uint64_t lutGen_ = 0;
    uint64_t lutTexBytes_ = 0;
    float peakNits_ = 1000.0f;
    unsigned long long lastPresentTime_ = 0;
    IDXGISwapChain* lastChain_ = nullptr;
    bool outputPq_ = false;
    bool outputColorSpaceInit_ = false;
    bool lastRequestedPq_ = false;
    ULONGLONG nextColorRetry_ = 0;
    int colorSpaceTick_ = 0;
    unsigned frame_ = 0;
    bool imguiInited_ = false;

    ID3D11Query* timestampDisjoint_ = nullptr;
    ID3D11Query* timestampStart_ = nullptr;
    ID3D11Query* timestampPass1_ = nullptr;
    ID3D11Query* timestampBloom_ = nullptr;
    ID3D11Query* timestampComposite_ = nullptr;
    ID3D11Query* timestampEnd_ = nullptr;
    bool timestampPending_ = false;

    uint64_t vramBytes_ = 0;
    HWND cachedWindow_ = nullptr;
    ULONGLONG lastWindowCheck_ = 0;
    bool windowMinimized_ = false;
    const char* lastPath_ = "";
    const char* lastVariant_ = "";
    int lastPasses_ = 0;
    int lastCopies_ = 0;
};

void D3D11Renderer::OnPreResize(IDXGISwapChain*)
{
    std::lock_guard<std::recursive_mutex> lk(g_mutex);
    outputColorSpaceInit_ = false;
    colorSpaceTick_ = 0;
    ReleaseIf(bbRtv_);
    ReleaseIf(bbSrv_);
    ReleaseIf(bbCache_);
    bbForRtv_ = nullptr;
    if (ctx_) {
        ctx_->OMSetRenderTargets(0, nullptr, nullptr);
        ctx_->Flush();
    }
}

void D3D11Renderer::ShutdownImGui()
{
    std::lock_guard<std::recursive_mutex> lk(g_mutex);
    if (!imguiInited_)
        return;
    ImGuiContext* prevCtx = ImGui::GetCurrentContext();
    menu::MakeCurrent();
    ImGui_ImplDX11_Shutdown();
    ImGui::SetCurrentContext(prevCtx);
    imguiInited_ = false;
    menu::ReleaseRendererBackend(this);
}

void D3D11Renderer::ReleaseBloom()
{
    for (int i = 0; i < 2; ++i) {
        ReleaseIf(bloomSrv_[i]);
        ReleaseIf(bloomRtv_[i]);
        ReleaseIf(bloomTex_[i]);
    }
    if (bloomAllocated_ && dev_)
        TrackVram(-static_cast<int64_t>(bloomW_) * bloomH_ * FormatBytesPerPixel(bloomFmt_) * 2);
    bloomAllocated_ = false;
    bloomW_ = bloomH_ = 0;
    bloomFmt_ = DXGI_FORMAT_UNKNOWN;
}

void D3D11Renderer::DestroyAll()
{
    std::lock_guard<std::recursive_mutex> lk(g_mutex);
    ShutdownImGui();
    ReleaseBloom();
    ReleaseIf(srcSrv_);
    ReleaseIf(srcTex_);
    ReleaseIf(rt1Srv_);
    ReleaseIf(rt1Rtv_);
    ReleaseIf(rt1Tex_);
    ReleaseIf(lumaTex_);
    ReleaseIf(lumaRtv_);
    ReleaseIf(lumaStaging_);
    ReleaseIf(histEvent_);
    histPending_ = false;
    lastLumSampleMs_ = 0;
    ReleaseIf(bbRtv_);
    ReleaseIf(bbSrv_);
    ReleaseIf(bbCache_);
    bbForRtv_ = nullptr;
    memset(&fullDesc_, 0, sizeof(fullDesc_));
    memset(&halfDesc_, 0, sizeof(halfDesc_));
    ReleaseIf(vs_);
    for (auto& p : psFinalVariant_)
        ReleaseIf(p);
    ReleaseIf(psLuma_);
    ReleaseIf(psBright_);
    ReleaseIf(psBlurH_);
    ReleaseIf(psBlurV_);
    ReleaseIf(psComposite_);
    ReleaseIf(cb_);
    ReleaseIf(sampler_);
    ReleaseIf(rs_);
    ReleaseIf(dss_);
    ReleaseIf(bs_);
    ReleaseIf(lutSrv_);
    ReleaseIf(lutTex_);
    lutSize_ = 0;
    lutGen_ = 0;
    lutTexBytes_ = 0;
    ReleaseIf(whiteSrv_);
    ReleaseIf(whiteTex_);
    ReleaseIf(depthDummy_);
    ReleaseIf(blackDummySrv_);
    ReleaseIf(blackDummyTex_);
    ReleaseIf(timestampEnd_);
    ReleaseIf(timestampComposite_);
    ReleaseIf(timestampBloom_);
    ReleaseIf(timestampPass1_);
    ReleaseIf(timestampStart_);
    ReleaseIf(timestampDisjoint_);
    timestampPending_ = false;
    if (imguiInited_) {
        ImGuiContext* prevCtx = ImGui::GetCurrentContext();
        menu::MakeCurrent();
        ImGui_ImplDX11_Shutdown();
        ImGui::SetCurrentContext(prevCtx);
    }
    imguiInited_ = false;
    ReleaseIf(ctx_);
    ReleaseIf(dev_);
    ReleaseIf(presentCtx_);
    ReleaseIf(presentDev_);
    vramBytes_ = 0;
}

bool D3D11Renderer::EnsureStatic(ID3D11Device* dev)
{
    const unsigned gen = shader_tools::ReloadGeneration();
    if (dev_ == dev && vs_ && psFinalVariant_[0] && psLuma_ && psBright_ && psBlurH_ && psBlurV_ && psComposite_ &&
        cb_ && sampler_ && rs_ && dss_ && bs_ && whiteSrv_ && lumaTex_ && lumaStaging_ && shaderGen_ == gen)
        return true;
    DestroyAll();
    shaderGen_ = gen;
    dev_ = dev;
    dev_->AddRef();
    dev_->GetImmediateContext(&ctx_);

    ID3DBlob* blob = nullptr;
    const std::string vsSrc = shader_tools::Source("vs", shaders::kVsSrc);
    if (!CompileShader(vsSrc.c_str(), "VSMain", "vs_4_0", &blob))
        return false;
    bool ok = SUCCEEDED(stack_guard::Run([&]() {
        return dev->CreateVertexShader(blob->GetBufferPointer(), blob->GetBufferSize(), nullptr, &vs_);
    }));
    blob->Release();
    if (!ok)
        return false;

    struct PsEntry {
        ID3D11PixelShader** out;
        const char* name;
        const char* src;
    };
    PsEntry entries[] = {
        { &psFinalVariant_[0], "final", shaders::kPsFinal },
        { &psFinalVariant_[1], "final_color", shaders::kPsFinalColor },
        { &psFinalVariant_[2], "final_colut", shaders::kPsFinalColorLut },
        { &psFinalVariant_[3], "final_detail", shaders::kPsFinalDetail },
        { &psFinalVariant_[4], "final_hdr", shaders::kPsFinalHdr },
        { &psLuma_, "luma", shaders::kPsLuma },
        { &psBright_, "bright", shaders::kPsBright },
        { &psBlurH_, "blurh", shaders::kPsBlurH },
        { &psBlurV_, "blurv", shaders::kPsBlurV },
        { &psComposite_, "composite", shaders::kPsComposite },
    };
    for (auto& e : entries) {
        blob = nullptr;
        const std::string src = shader_tools::Source(e.name, e.src);
        if (!CompileShader(src.c_str(), "PSMain", "ps_4_0", &blob))
            return false;
        ok = SUCCEEDED(stack_guard::Run([&]() {
            return dev->CreatePixelShader(blob->GetBufferPointer(), blob->GetBufferSize(), nullptr, e.out);
        }));
        blob->Release();
        if (!ok)
            return false;
    }

    D3D11_SAMPLER_DESC sd = {};
    sd.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
    sd.AddressU = D3D11_TEXTURE_ADDRESS_CLAMP;
    sd.AddressV = D3D11_TEXTURE_ADDRESS_CLAMP;
    sd.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
    sd.MaxLOD = D3D11_FLOAT32_MAX;
    dev->CreateSamplerState(&sd, &sampler_);

    D3D11_RASTERIZER_DESC rd = {};
    rd.FillMode = D3D11_FILL_SOLID;
    rd.CullMode = D3D11_CULL_NONE;
    rd.DepthClipEnable = TRUE;
    dev->CreateRasterizerState(&rd, &rs_);

    D3D11_DEPTH_STENCIL_DESC dd = {};
    dd.DepthEnable = FALSE;
    dd.StencilEnable = FALSE;
    dev->CreateDepthStencilState(&dd, &dss_);

    D3D11_BLEND_DESC bd = {};
    bd.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
    dev->CreateBlendState(&bd, &bs_);

    D3D11_BUFFER_DESC cbd = {};
    cbd.ByteWidth = sizeof(shaders::CB);
    cbd.Usage = D3D11_USAGE_DEFAULT;
    cbd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    dev->CreateBuffer(&cbd, nullptr, &cb_);

    // Neutral 1x1x1 white 3D texture used when no LUT is loaded.
    D3D11_TEXTURE3D_DESC td = {};
    td.Width = td.Height = td.Depth = 1;
    td.MipLevels = 1;
    td.Format = DXGI_FORMAT_R32G32B32A32_FLOAT;
    td.Usage = D3D11_USAGE_DEFAULT;
    td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    float white[4] = { 1.0f, 1.0f, 1.0f, 1.0f };
    D3D11_SUBRESOURCE_DATA init = {};
    init.pSysMem = white;
    init.SysMemPitch = sizeof(white);
    init.SysMemSlicePitch = sizeof(white);
    if (SUCCEEDED(dev->CreateTexture3D(&td, &init, &whiteTex_)))
        dev->CreateShaderResourceView(whiteTex_, nullptr, &whiteSrv_);

    // 1x1 dummy depth SRV so t13 always has a valid binding.
    {
        D3D11_TEXTURE2D_DESC dd2 = {};
        dd2.Width = 1;
        dd2.Height = 1;
        dd2.MipLevels = 1;
        dd2.ArraySize = 1;
        dd2.Format = DXGI_FORMAT_R32_FLOAT;
        dd2.SampleDesc.Count = 1;
        dd2.Usage = D3D11_USAGE_IMMUTABLE;
        dd2.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        const float farValue = 1.0f;
        D3D11_SUBRESOURCE_DATA data = {};
        data.pSysMem = &farValue;
        data.SysMemPitch = sizeof(farValue);
        ID3D11Texture2D* depthDummyTex = nullptr;
        if (SUCCEEDED(dev->CreateTexture2D(&dd2, &data, &depthDummyTex)) && depthDummyTex) {
            dev->CreateShaderResourceView(depthDummyTex, nullptr, &depthDummy_);
            depthDummyTex->Release();
        }
    }
    // 1x1 initialized black SRV bound to tBloom when bloom is off.
    {
        D3D11_TEXTURE2D_DESC dd2 = {};
        dd2.Width = dd2.Height = 1;
        dd2.MipLevels = dd2.ArraySize = 1;
        dd2.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
        dd2.SampleDesc.Count = 1;
        dd2.Usage = D3D11_USAGE_IMMUTABLE;
        dd2.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        const uint16_t zero[4] = { 0, 0, 0, 0 };
        D3D11_SUBRESOURCE_DATA data = {};
        data.pSysMem = zero;
        data.SysMemPitch = sizeof(zero);
        if (SUCCEEDED(dev->CreateTexture2D(&dd2, &data, &blackDummyTex_)) && blackDummyTex_)
            dev->CreateShaderResourceView(blackDummyTex_, nullptr, &blackDummySrv_);
    }

    // 64x64 R32F luminance target and its small staging texture.
    {
        D3D11_TEXTURE2D_DESC ld = {};
        ld.Width = ld.Height = luminance_readback::kLumaGrid;
        ld.MipLevels = 1;
        ld.ArraySize = 1;
        ld.Format = DXGI_FORMAT_R32_FLOAT;
        ld.SampleDesc.Count = 1;
        ld.Usage = D3D11_USAGE_DEFAULT;
        ld.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
        if (SUCCEEDED(dev->CreateTexture2D(&ld, nullptr, &lumaTex_)))
            dev->CreateRenderTargetView(lumaTex_, nullptr, &lumaRtv_);
        ld.Usage = D3D11_USAGE_STAGING;
        ld.BindFlags = 0;
        ld.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        if (SUCCEEDED(dev->CreateTexture2D(&ld, nullptr, &lumaStaging_))) {
            D3D11_QUERY_DESC qd = {};
            qd.Query = D3D11_QUERY_EVENT;
            if (FAILED(dev->CreateQuery(&qd, &histEvent_)))
                histEvent_ = nullptr;
        }
    }

    return vs_ && psFinalVariant_[0] && psLuma_ && psBright_ && psBlurH_ && psBlurV_ && psComposite_ && cb_ &&
           sampler_ && rs_ && dss_ && bs_ && whiteSrv_ && depthDummy_ && blackDummySrv_ && lumaTex_ &&
           lumaRtv_ && lumaStaging_;
}

void D3D11Renderer::EnsureTimingQueries(ID3D11Device* dev)
{
    if (timestampDisjoint_ || !dev)
        return;
    D3D11_QUERY_DESC d = {};
    d.Query = D3D11_QUERY_TIMESTAMP_DISJOINT;
    if (FAILED(dev->CreateQuery(&d, &timestampDisjoint_))) {
        filter::SetGpuTimingSupported(false);
        return;
    }
    d.Query = D3D11_QUERY_TIMESTAMP;
    ID3D11Query** qs[] = { &timestampStart_, &timestampPass1_, &timestampBloom_, &timestampComposite_, &timestampEnd_ };
    for (auto* q : qs) {
        if (FAILED(dev->CreateQuery(&d, q))) {
            ReleaseIf(timestampEnd_);
            ReleaseIf(timestampComposite_);
            ReleaseIf(timestampBloom_);
            ReleaseIf(timestampPass1_);
            ReleaseIf(timestampStart_);
            ReleaseIf(timestampDisjoint_);
            filter::SetGpuTimingSupported(false);
            return;
        }
    }
}

bool D3D11Renderer::EnsureTextures(ID3D11Device* dev, const D3D11_TEXTURE2D_DESC* bd,
                                   const Settings& frameSettings)
{
    if (srcTex_ && srcSrv_ && rt1Tex_ && rt1Srv_ && rt1Rtv_ && fullDesc_.Width == bd->Width &&
        fullDesc_.Height == bd->Height && fullDesc_.Format == bd->Format &&
        fullDesc_.SampleDesc.Count == bd->SampleDesc.Count &&
        internalFp16Requested_ == frameSettings.internalFp16)
        return true;

    ReleaseIf(srcSrv_);
    ReleaseIf(srcTex_);
    ReleaseIf(rt1Srv_);
    ReleaseIf(rt1Rtv_);
    ReleaseIf(rt1Tex_);
    ReleaseIf(bbRtv_);
    ReleaseIf(bbSrv_);
    ReleaseIf(bbCache_);
    bbForRtv_ = nullptr;
    memset(&fullDesc_, 0, sizeof(fullDesc_));

    D3D11_TEXTURE2D_DESC d = *bd;
    d.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    d.MiscFlags = 0;
    d.Usage = D3D11_USAGE_DEFAULT;
    d.CPUAccessFlags = 0;
    d.MipLevels = 1;
    d.ArraySize = 1;
    HRESULT th = dev->CreateTexture2D(&d, nullptr, &srcTex_);
    if (FAILED(th)) {
        logg::Write("D3D11 EnsureTextures: srcTex failed hr=0x%X (%ux%u fmt=%d)", (unsigned)th, d.Width, d.Height,
                    (int)d.Format);
        return false;
    }
    if (FAILED(dev->CreateShaderResourceView(srcTex_, nullptr, &srcSrv_)))
        return false;
    fullDesc_ = *bd;

    internalFp16Requested_ = frameSettings.internalFp16;
    internalFp16_ = internalFp16Requested_;
    if (internalFp16_) {
        if (fp16SupportDevice_ != dev) {
            fp16SupportDevice_ = dev;
            fp16SupportChecked_ = false;
        }
        if (!fp16SupportChecked_) {
            UINT support = 0;
            const UINT needed = D3D11_FORMAT_SUPPORT_RENDER_TARGET | D3D11_FORMAT_SUPPORT_SHADER_SAMPLE;
            fp16Supported_ = SUCCEEDED(dev->CheckFormatSupport(DXGI_FORMAT_R16G16B16A16_FLOAT, &support)) &&
                             (support & needed) == needed;
            fp16SupportChecked_ = true;
        }
        if (!fp16Supported_)
            internalFp16_ = false;
    }
    const DXGI_FORMAT internalFmt = internalFp16_ ? DXGI_FORMAT_R16G16B16A16_TYPELESS : bd->Format;
    const DXGI_FORMAT viewFmt = internalFp16_ ? DXGI_FORMAT_R16G16B16A16_FLOAT : bd->Format;
    d.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;
    d.Format = internalFmt;
    D3D11_SHADER_RESOURCE_VIEW_DESC sd = {};
    sd.Format = viewFmt;
    sd.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
    sd.Texture2D.MipLevels = 1;
    D3D11_RENDER_TARGET_VIEW_DESC rd = {};
    rd.Format = viewFmt;
    rd.ViewDimension = D3D11_RTV_DIMENSION_TEXTURE2D;
    const D3D11_SHADER_RESOURCE_VIEW_DESC* sdp = internalFp16_ ? &sd : nullptr;
    const D3D11_RENDER_TARGET_VIEW_DESC* rdp = internalFp16_ ? &rd : nullptr;
    if (FAILED(dev->CreateTexture2D(&d, nullptr, &rt1Tex_)) ||
        FAILED(dev->CreateShaderResourceView(rt1Tex_, sdp, &rt1Srv_)) ||
        FAILED(dev->CreateRenderTargetView(rt1Tex_, rdp, &rt1Rtv_)))
        return false;
    TrackVram(static_cast<int64_t>(d.Width) * d.Height * FormatBytesPerPixel(viewFmt) * 2);
    // The bloom target depends on the internal format; recreate lazily.
    ReleaseBloom();
    return true;
}

bool D3D11Renderer::EnsureBloomTextures(ID3D11Device* dev, const D3D11_TEXTURE2D_DESC& bd, const Settings& s)
{
    UINT bw = 1, bh = 1;
    shaders::ComputeBloomExtent(bd.Width, bd.Height, s.bloomDownscale, bw, bh);
    if (r11Device_ != dev) {
        r11Device_ = dev;
        r11Checked_ = false;
    }
    if (!r11Checked_) {
        UINT support = 0;
        const UINT needed = D3D11_FORMAT_SUPPORT_RENDER_TARGET | D3D11_FORMAT_SUPPORT_SHADER_SAMPLE;
        r11Supported_ = SUCCEEDED(dev->CheckFormatSupport(DXGI_FORMAT_R11G11B10_FLOAT, &support)) &&
                        (support & needed) == needed;
        r11Checked_ = true;
    }
    const bool compact = s.bloomCompact && internalFp16_ && r11Supported_;
    const DXGI_FORMAT fmt = compact ? DXGI_FORMAT_R11G11B10_FLOAT
                                    : (internalFp16_ ? DXGI_FORMAT_R16G16B16A16_FLOAT : bd.Format);
    if (bloomAllocated_ && bloomW_ == bw && bloomH_ == bh && bloomFmt_ == fmt)
        return true;
    ReleaseBloom();

    D3D11_TEXTURE2D_DESC hd = {};
    hd.Width = bw;
    hd.Height = bh;
    hd.MipLevels = 1;
    hd.ArraySize = 1;
    hd.Format = fmt;
    hd.SampleDesc.Count = 1;
    hd.Usage = D3D11_USAGE_DEFAULT;
    hd.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;
    for (int i = 0; i < 2; ++i) {
        if (FAILED(dev->CreateTexture2D(&hd, nullptr, &bloomTex_[i])) ||
            FAILED(dev->CreateShaderResourceView(bloomTex_[i], nullptr, &bloomSrv_[i])) ||
            FAILED(dev->CreateRenderTargetView(bloomTex_[i], nullptr, &bloomRtv_[i]))) {
            ReleaseBloom();
            return false;
        }
    }
    bloomW_ = bw;
    bloomH_ = bh;
    bloomFmt_ = fmt;
    bloomAllocated_ = true;
    bloomLastUseMs_ = GetTickCount64();
    halfDesc_ = hd;
    TrackVram(static_cast<int64_t>(bw) * bh * FormatBytesPerPixel(fmt) * 2);
    return true;
}

void D3D11Renderer::EnsureImGui(ID3D11Device* dev, ID3D11DeviceContext* ctx)
{
    if (imguiInited_)
        return;
    menu::MakeCurrent();
    menu::ClaimRendererBackend(this, &D3D11Renderer::ShutdownImGuiCb);
    if (ImGui_ImplDX11_Init(dev, ctx)) {
        imguiInited_ = true;
        menu::SetActiveBackend(RenderApi::D3D11);
        logg::Write("ImGui backend initialized (D3D11)");
    } else {
        menu::ReleaseRendererBackend(this);
        logg::Write("ImGui_ImplDX11_Init FAILED");
    }
}

void D3D11Renderer::DrawPasses(ID3D11DeviceContext* ctx, IDXGISwapChain* swapChain, ID3D11RenderTargetView* bbRtv,
                               ID3D11ShaderResourceView* bbSrv, ID3D11Texture2D* bbTex, const D3D11_TEXTURE2D_DESC& bd,
                               const Settings& s, bool filterPass, int lumaCapture, bool lumaExposure, bool timing)
{
    // --- format flags / HDR container ---------------------------------------
    const auto& dinfo = display_info::Refresh(swapChain);
    auto fmtFlags = ResolveDxgiFormatFlags(swapChain, bd.Format);
    fmtFlags.autoHdrLumaAlpha = internalFp16_;
    const int hdrMode = (g_settings.hdrMode >= 0 && g_settings.hdrMode <= 3) ? g_settings.hdrMode : 0;
    if (!filterPass) {
        // Histogram-only / menu-only: never switch the swap-chain colour space.
        outputPq_ = false;
        fmtFlags.outputPq = false;
    } else {
        const bool legacyWantPq = fmtFlags.isTenBit && !fmtFlags.isScRgb &&
                                  (hdrMode == 1 || hdrMode == 2 || ((hdrMode == 0 || hdrMode == 3) && fmtFlags.isPq));
        const bool wantPq = gamehdr::DesiredOutputPq(s, fmtFlags, legacyWantPq);
        if (fmtFlags.isScRgb) {
            outputPq_ = false;
            outputColorSpaceInit_ = true;
            nextColorRetry_ = 0;
        } else if (!outputColorSpaceInit_ || wantPq != lastRequestedPq_ ||
                   (wantPq != outputPq_ && GetTickCount64() >= nextColorRetry_)) {
            lastRequestedPq_ = wantPq;
            bool ok = hooks::SetAllSwapChainsColorSpace(wantPq);
            if (ok) {
                outputPq_ = wantPq;
            } else {
                outputPq_ = CurrentOutputIsPq(swapChain, fmtFlags.isPq);
                logg::Write("HDR output: request %s unavailable; keeping current %s output",
                            wantPq ? "HDR10 PQ" : "SDR", outputPq_ ? "HDR10 PQ" : "SDR");
            }
            nextColorRetry_ = ok ? 0 : GetTickCount64()+2000;
            outputColorSpaceInit_ = true;
            logg::Write("HDR output: %s (input %s, mode %d)", outputPq_ ? "HDR10 PQ" : "SDR",
                        fmtFlags.isPq ? "HDR10 PQ" : "SDR", hdrMode);
        }
        fmtFlags.outputPq = outputPq_;
        if (!fmtFlags.isScRgb && wantPq==outputPq_ && (hooks::ColorSpaceDirty() || ++colorSpaceTick_ >= 600)) {
            colorSpaceTick_ = 0;
            if (!hooks::ColorSpaceMatches(outputPq_) && !hooks::SetAllSwapChainsColorSpace(outputPq_)) {
                outputPq_ = CurrentOutputIsPq(swapChain, fmtFlags.isPq);
                fmtFlags.outputPq = outputPq_;
            }
        }
        hooks::SetHdrContainerState(fmtFlags.colorSpaceKnown, fmtFlags.isPq, outputPq_, fmtFlags.isTenBit,
                                    fmtFlags.displayHdr, fmtFlags.isScRgb);
    }
    gamehdr::UpdatePath(fmtFlags, s.hdrMode);

    // --- baked static grade LUT + user LUT refresh ---------------------------
    const bool linearSpaceShader = outputPq_ || fmtFlags.isScRgb || (fmtFlags.isSrgbUnorm && s.srgbInput);
    const bool hdrContent = fmtFlags.isScRgb || (outputPq_ && fmtFlags.isPq && hdrMode != 3);
    filter::UpdateInternalLut(s, linearSpaceShader, hdrContent);
    if (filter::detail::LutGeneration() != lutGen_) {
        std::vector<float> data;
        int size = 0;
        uint64_t gen = 0;
        filter::detail::GetLutSnapshot(data, size, gen);
        ReleaseIf(lutSrv_);
        ReleaseIf(lutTex_);
        if (lutTexBytes_) {
            TrackVram(-static_cast<int64_t>(lutTexBytes_));
            lutTexBytes_ = 0;
        }
        lutSize_ = 0;
        if (size >= 2 && !data.empty()) {
            D3D11_TEXTURE3D_DESC td = {};
            td.Width = td.Height = td.Depth = static_cast<UINT>(size);
            td.MipLevels = 1;
            td.Format = DXGI_FORMAT_R32G32B32A32_FLOAT;
            td.Usage = D3D11_USAGE_DEFAULT;
            td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
            std::vector<float> rgba(static_cast<size_t>(size) * size * size * 4);
            for (size_t i = 0; i < rgba.size() / 4; ++i) {
                rgba[i * 4 + 0] = data[i * 3 + 0];
                rgba[i * 4 + 1] = data[i * 3 + 1];
                rgba[i * 4 + 2] = data[i * 3 + 2];
                rgba[i * 4 + 3] = 1.0f;
            }
            D3D11_SUBRESOURCE_DATA init = {};
            init.pSysMem = rgba.data();
            init.SysMemPitch = static_cast<UINT>(size * 4 * sizeof(float));
            init.SysMemSlicePitch = static_cast<UINT>(size * size * 4 * sizeof(float));
            if (SUCCEEDED(dev_->CreateTexture3D(&td, &init, &lutTex_)) &&
                SUCCEEDED(dev_->CreateShaderResourceView(lutTex_, nullptr, &lutSrv_))) {
                lutSize_ = size;
                lutTexBytes_ = static_cast<uint64_t>(size) * size * size * 16;
                TrackVram(static_cast<int64_t>(lutTexBytes_));
            }
        }
        lutGen_ = gen;
    }
    fmtFlags.bakedGrade = filter::BakedGradeActive() && lutSize_ >= 2;
    ID3D11ShaderResourceView* lutSrv = lutSrv_ ? lutSrv_ : whiteSrv_;

    depth::SetTargetSize(bd.Width, bd.Height);
    ID3D11ShaderResourceView* depthSrv = nullptr;
    depth::Info depthInfo = {};
    const bool depthConsumer = s.debugView == 3 ||
                               (s.depthEnabled &&
                                (s.depthFog > 0.001f || s.depthSkyTint > 0.001f || s.depthDofEnabled));
    const bool depthOk = filterPass && depthConsumer && depth::GetD3D11(&depthSrv, &depthInfo);
    if (!depthOk) {
        depthSrv = depthDummy_;
        if (depthSrv)
            depthSrv->AddRef();
    }
    fmtFlags.depthAvailable = depthOk && depthSrv != nullptr;

    const float autoPeak = (dinfo.hdrEnabled && dinfo.maxLuminance > 0.0f) ? dinfo.maxLuminance : peakNits_;
    const float effectivePeak = g_settings.hdrPeakNits > 0.0f ? g_settings.hdrPeakNits : autoPeak;
    shaders::CB cb = {};
    shaders::FillCB(cb, s, frame_++, bd.Width, bd.Height, lutSize_, effectivePeak, fmtFlags, true);
    bool bloomOn = filterPass && (cb.flags & shaders::FLAG_BLOOM) != 0;
    const bool merged = (cb.flags & shaders::FLAG_MERGED) != 0;
    if (bloomOn && !EnsureBloomTextures(dev_, bd, s)) {
        bloomOn = false;
        cb.flags &= ~shaders::FLAG_BLOOM;
    }
    if (!bloomOn)
        cb.flags &= ~shaders::FLAG_BLOOM;

    shaders::ShaderVariant variant = shaders::ShaderVariant::Full;
    if (filterPass) {
        variant = merged ? shaders::SelectShaderVariant(cb, s) : shaders::ShaderVariant::Full;
        const int passCount = 1 + (bloomOn ? 3 : 0) + (merged ? 0 : 1);
        lastPath_ = merged ? "Single-pass (merged)" : "Two-pass";
        lastVariant_ = shaders::ShaderVariantName(variant);
        lastPasses_ = passCount;
        lastCopies_ = 1; // D3D11 copies the back buffer to srcTex_ before reading it
    } else if (lumaCapture != 0) {
        lastPath_ = "Histogram only";
        lastVariant_ = "";
        lastPasses_ = 0;
        lastCopies_ = 0;
    } else {
        lastPath_ = "Menu only";
        lastVariant_ = "";
        lastPasses_ = 0;
        lastCopies_ = 0;
    }

    // --- save state ----------------------------------------------------------
    ID3D11RenderTargetView* rtvs[D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT] = {};
    ID3D11DepthStencilView* dsv = nullptr;
    ID3D11UnorderedAccessView* uavs[D3D11_PS_CS_UAV_REGISTER_COUNT] = {};
    ctx->OMGetRenderTargetsAndUnorderedAccessViews(D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT, rtvs, &dsv, 0,
                                                   D3D11_PS_CS_UAV_REGISTER_COUNT, uavs);
    D3D11_VIEWPORT vps[D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE] = {};
    UINT nv = D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE;
    ctx->RSGetViewports(&nv, vps);
    D3D11_RECT scissors[D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE] = {};
    UINT ns = D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE;
    ctx->RSGetScissorRects(&ns, scissors);
    D3D11_PRIMITIVE_TOPOLOGY topo = D3D11_PRIMITIVE_TOPOLOGY_UNDEFINED;
    ctx->IAGetPrimitiveTopology(&topo);
    ID3D11InputLayout* il = nullptr;
    ctx->IAGetInputLayout(&il);
    ID3D11VertexShader* vs0 = nullptr;
    ID3D11PixelShader* ps0 = nullptr;
    ID3D11GeometryShader* gs0 = nullptr;
    ID3D11HullShader* hs0 = nullptr;
    ID3D11DomainShader* ds0 = nullptr;
    ID3D11ClassInstance* vsI[256] = {};
    ID3D11ClassInstance* psI[256] = {};
    ID3D11ClassInstance* gsI[256] = {};
    ID3D11ClassInstance* hsI[256] = {};
    ID3D11ClassInstance* dsI[256] = {};
    UINT vsN = 256, psN = 256, gsN = 256, hsN = 256, dsN = 256;
    ctx->VSGetShader(&vs0, vsI, &vsN);
    ctx->PSGetShader(&ps0, psI, &psN);
    ctx->GSGetShader(&gs0, gsI, &gsN);
    ctx->HSGetShader(&hs0, hsI, &hsN);
    ctx->DSGetShader(&ds0, dsI, &dsN);
    ID3D11Buffer* cb0[2] = {};
    ctx->VSGetConstantBuffers(10, 1, &cb0[0]);
    ctx->PSGetConstantBuffers(10, 1, &cb0[1]);
    ID3D11ShaderResourceView* srv0[4] = {};
    ctx->PSGetShaderResources(10, 4, srv0);
    ID3D11SamplerState* smp0 = nullptr;
    ctx->PSGetSamplers(10, 1, &smp0);
    ID3D11RasterizerState* rs0 = nullptr;
    ctx->RSGetState(&rs0);
    ID3D11BlendState* bs0 = nullptr;
    FLOAT bf[4] = {};
    UINT bm = 0;
    ctx->OMGetBlendState(&bs0, bf, &bm);
    ID3D11DepthStencilState* ds0State = nullptr;
    UINT stencilRef = 0;
    ctx->OMGetDepthStencilState(&ds0State, &stencilRef);

    // --- our state -------------------------------------------------------------
    D3D11_VIEWPORT fullVp = {};
    fullVp.Width = static_cast<float>(bd.Width);
    fullVp.Height = static_cast<float>(bd.Height);
    fullVp.MaxDepth = 1.0f;
    D3D11_VIEWPORT bloomVp = {};
    bloomVp.Width = static_cast<float>(bloomW_);
    bloomVp.Height = static_cast<float>(bloomH_);
    bloomVp.MaxDepth = 1.0f;
    D3D11_VIEWPORT lumaVp = {};
    lumaVp.Width = static_cast<float>(luminance_readback::kLumaGrid);
    lumaVp.Height = static_cast<float>(luminance_readback::kLumaGrid);
    lumaVp.MaxDepth = 1.0f;

    ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ctx->IASetInputLayout(nullptr);
    ctx->VSSetShader(vs_, nullptr, 0);
    ctx->GSSetShader(nullptr, nullptr, 0);
    ctx->HSSetShader(nullptr, nullptr, 0);
    ctx->DSSetShader(nullptr, nullptr, 0);
    ctx->VSSetConstantBuffers(10, 1, &cb_);
    ctx->PSSetConstantBuffers(10, 1, &cb_);
    ctx->PSSetSamplers(10, 1, &sampler_);
    ctx->RSSetState(rs_);
    ctx->OMSetBlendState(bs_, nullptr, 0xFFFFFFFF);
    ctx->OMSetDepthStencilState(dss_, 0);
    ctx->RSSetScissorRects(0, nullptr);

    // 64x64 luminance reduction pass. The source SRV is in slot 10.
    auto drawLuma = [&](ID3D11ShaderResourceView* source, bool exposure, bool outputSpace) {
        shaders::CB cbLuma = {};
        bool pq = false, scrgb = false;
        if (outputSpace) {
            pq = outputPq_;
            scrgb = fmtFlags.isScRgb;
        } else {
            pq = fmtFlags.isPq;
            scrgb = fmtFlags.isScRgb;
        }
        // Matches the legacy CPU decode: PQ, scRGB, else sRGB transfer for all
        // 8/10-bit containers and linear pass-through for FP16 scRGB.
        if (pq)
            cbLuma.flags |= shaders::FLAG_PQ;
        else if (scrgb)
            cbLuma.flags |= shaders::FLAG_SCRGB;
        else
            cbLuma.flags |= shaders::FLAG_SRGB;
        cbLuma.tsX = bd.Width > 0 ? 1.0f / static_cast<float>(bd.Width) : 0.0f;
        cbLuma.tsY = bd.Height > 0 ? 1.0f / static_cast<float>(bd.Height) : 0.0f;
        cbLuma.hdrPaperWhite = cb.hdrPaperWhite;
        ctx->UpdateSubresource(cb_, 0, nullptr, &cbLuma, 0, 0);
        ctx->OMSetRenderTargets(1, &lumaRtv_, nullptr);
        ctx->RSSetViewports(1, &lumaVp);
        ctx->PSSetShader(psLuma_, nullptr, 0);
        ctx->PSSetShaderResources(10, 1, &source);
        ctx->Draw(3, 0);
        ctx->CopySubresourceRegion(lumaStaging_, 0, 0, 0, 0, lumaTex_, 0, nullptr);
        if (histEvent_) {
            ctx->End(histEvent_);
            histPending_ = true;
            histForExposure_ = exposure;
        }
    };

    if (timing)
        ctx->End(timestampStart_);

    // Input histogram sample reads the raw back-buffer copy before filtering.
    if (lumaCapture == 1 && srcSrv_)
        drawLuma(srcSrv_, lumaExposure, false);

    if (filterPass) {
        // pass 1: grade -> rt1 (two-pass) or directly to the back buffer (merged)
        ctx->UpdateSubresource(cb_, 0, nullptr, &cb, 0, 0);
        ctx->OMSetRenderTargets(1, merged ? &bbRtv : &rt1Rtv_, nullptr);
        ctx->RSSetViewports(1, &fullVp);
        ctx->PSSetShader(psFinalVariant_[static_cast<int>(variant)], nullptr, 0);
        ctx->PSSetShaderResources(10, 1, &srcSrv_);
        ctx->PSSetShaderResources(11, 1, &lutSrv);
        if (depthSrv)
            ctx->PSSetShaderResources(13, 1, &depthSrv);
        ctx->Draw(3, 0);
        if (timing)
            ctx->End(timestampPass1_);

        if (!merged) {
            if (bloomOn) {
                // pass 2: brightpass rt1 -> bloom[0]
                ctx->OMSetRenderTargets(1, &bloomRtv_[0], nullptr);
                ctx->RSSetViewports(1, &bloomVp);
                ctx->PSSetShader(psBright_, nullptr, 0);
                ctx->PSSetShaderResources(10, 1, &rt1Srv_);
                ctx->Draw(3, 0);

                // pass 3/4: separable blur at the bloom working resolution
                cb.tsX = bloomW_ > 0 ? 1.0f / static_cast<float>(bloomW_) : 0.0f;
                cb.tsY = bloomH_ > 0 ? 1.0f / static_cast<float>(bloomH_) : 0.0f;
                ctx->UpdateSubresource(cb_, 0, nullptr, &cb, 0, 0);
                ctx->OMSetRenderTargets(1, &bloomRtv_[1], nullptr);
                ctx->PSSetShader(psBlurH_, nullptr, 0);
                ctx->PSSetShaderResources(10, 1, &bloomSrv_[0]);
                ctx->Draw(3, 0);
                ctx->OMSetRenderTargets(1, &bloomRtv_[0], nullptr);
                ctx->PSSetShader(psBlurV_, nullptr, 0);
                ctx->PSSetShaderResources(10, 1, &bloomSrv_[1]);
                ctx->Draw(3, 0);

                cb.tsX = bd.Width > 0 ? 1.0f / static_cast<float>(bd.Width) : 0.0f;
                cb.tsY = bd.Height > 0 ? 1.0f / static_cast<float>(bd.Height) : 0.0f;
                ctx->UpdateSubresource(cb_, 0, nullptr, &cb, 0, 0);
            }
            if (timing)
                ctx->End(timestampBloom_);

            // pass 5: composite rt1 (+ bloom) -> back buffer
            ctx->OMSetRenderTargets(1, &bbRtv, nullptr);
            ctx->RSSetViewports(1, &fullVp);
            ctx->PSSetShader(psComposite_, nullptr, 0);
            ctx->PSSetShaderResources(10, 1, &rt1Srv_);
            ID3D11ShaderResourceView* bloomInput = (bloomOn && bloomSrv_[0]) ? bloomSrv_[0] : blackDummySrv_;
            ctx->PSSetShaderResources(12, 1, &bloomInput);
            if (depthSrv)
                ctx->PSSetShaderResources(13, 1, &depthSrv);
            ctx->Draw(3, 0);
            if (timing)
                ctx->End(timestampComposite_);
        } else if (timing) {
            ctx->End(timestampBloom_);
            ctx->End(timestampComposite_);
        }
    } else if (timing) {
        ctx->End(timestampBloom_);
        ctx->End(timestampComposite_);
    }

    // Output histogram sample reads the filtered back buffer. D3D11 swap-chain
    // back buffers are normally not SRV-bindable, so the fallback copies the
    // finished frame into srcTex_ (only on the rare output sample, ~4 Hz) and
    // reduces that copy to 64x64 on the GPU. Auto exposure never takes this
    // path: it samples the pre-filter srcTex_ copy.
    if (lumaCapture == 2 && filterPass) {
        ID3D11ShaderResourceView* nulls = nullptr;
        ctx->PSSetShaderResources(13, 1, &nulls);
        if (bbSrv_) {
            drawLuma(bbSrv_, lumaExposure, true);
        } else if (bbTex && srcTex_) {
            ID3D11RenderTargetView* noRtv = nullptr;
            ctx->OMSetRenderTargets(1, &noRtv, nullptr);
            ctx->CopyResource(srcTex_, bbTex);
            drawLuma(srcSrv_, lumaExposure, true);
        }
    }

    // Clear our SRV bindings before restoring to prevent D3D11 RTV/SRV hazards.
    ID3D11ShaderResourceView* nullSrvs[4] = {};
    ctx->PSSetShaderResources(10, 4, nullSrvs);

    // --- restore state ------------------------------------------------------------
    ctx->OMSetRenderTargetsAndUnorderedAccessViews(D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT, rtvs, dsv, 0,
                                                   D3D11_PS_CS_UAV_REGISTER_COUNT, uavs, nullptr);
    ctx->RSSetViewports(nv, vps);
    ctx->RSSetScissorRects(ns, scissors);
    ctx->IASetPrimitiveTopology(topo);
    ctx->IASetInputLayout(il);
    ctx->VSSetShader(vs0, vsI, vsN);
    ctx->PSSetShader(ps0, psI, psN);
    ctx->GSSetShader(gs0, gsI, gsN);
    ctx->HSSetShader(hs0, hsI, hsN);
    ctx->DSSetShader(ds0, dsI, dsN);
    ctx->VSSetConstantBuffers(10, 1, &cb0[0]);
    ctx->PSSetConstantBuffers(10, 1, &cb0[1]);
    ctx->PSSetShaderResources(10, 4, srv0);
    ctx->PSSetSamplers(10, 1, &smp0);
    ctx->RSSetState(rs0);
    ctx->OMSetBlendState(bs0, bf, bm);
    ctx->OMSetDepthStencilState(ds0State, stencilRef);

    for (auto* p : rtvs)
        ReleaseIf(p);
    ReleaseIf(dsv);
    for (auto* p : uavs)
        ReleaseIf(p);
    for (auto* p : vsI)
        ReleaseIf(p);
    for (auto* p : psI)
        ReleaseIf(p);
    for (auto* p : gsI)
        ReleaseIf(p);
    for (auto* p : hsI)
        ReleaseIf(p);
    for (auto* p : dsI)
        ReleaseIf(p);
    ReleaseIf(il);
    ReleaseIf(vs0);
    ReleaseIf(ps0);
    ReleaseIf(gs0);
    ReleaseIf(hs0);
    ReleaseIf(ds0);
    ReleaseIf(cb0[0]);
    ReleaseIf(cb0[1]);
    for (auto* p : srv0)
        ReleaseIf(p);
    if (depthSrv)
        depthSrv->Release();
    ReleaseIf(smp0);
    ReleaseIf(rs0);
    ReleaseIf(bs0);
    ReleaseIf(ds0State);

    bloomUsedThisFrame_ = bloomOn;
}

void D3D11Renderer::OnPresent(IDXGISwapChain* swapChain)
{
    std::lock_guard<std::recursive_mutex> lk(g_mutex);
    if (!swapChain)
        return;
    LARGE_INTEGER qpcFreq = {}, qpcStart = {};
    QueryPerformanceFrequency(&qpcFreq);
    QueryPerformanceCounter(&qpcStart);
    const ULONGLONG nowMs = GetTickCount64();

    if (nowMs - lastWindowCheck_ >= 500) {
        lastWindowCheck_ = nowMs;
        DXGI_SWAP_CHAIN_DESC scd = {};
        if (SUCCEEDED(swapChain->GetDesc(&scd)) && scd.OutputWindow)
            cachedWindow_ = scd.OutputWindow;
        windowMinimized_ = cachedWindow_ && IsWindow(cachedWindow_) && IsIconic(cachedWindow_);
    }

    const bool wantMenu = menu::IsOpen();
    const bool uiVisible = wantMenu || opti_menu::Visible();
    const int hdrMode = (g_settings.hdrMode >= 0 && g_settings.hdrMode <= 3) ? g_settings.hdrMode : 0;
    const bool autoExposureOn = g_settings.autoExposure && g_settings.autoExposureStrength > 0.001f;
    const bool histSetting = autoExposureOn || (g_settings.hdrHistogram && (hdrMode == 1 || hdrMode == 2));
    const bool histVisible = histSetting && (autoExposureOn || wantMenu || opti_menu::Visible() ||
                                             g_settings.forceFilter);
    const Settings frameSettings = shaders::EffectiveSettings(g_settings);
    if (autoExposureOn != exposureActive_) {
        exposureActive_ = autoExposureOn;
        filter::ResetAutoExposure();
        discardExposure_ = histPending_ && histForExposure_;
        lastLumSampleMs_ = 0;
    }
    const bool enabledNow = g_settings.enabled && !filter::CompareActive();
    const bool filterNeeded = enabledNow && shaders::NeedsFilter(frameSettings);
    const bool histSampling = enabledNow && histVisible && !windowMinimized_;
    const bool wantWork = filterNeeded || (enabledNow && histVisible && !filterNeeded);
    const bool needPipeline = wantWork || wantMenu;

    if (wantWork || uiVisible)
        display_info::Refresh(swapChain);
    if (!wantWork && g_guardArmed) {
        g_guardArmed = false;
        g_guardStable = false;
        g_guardFrames = 0;
        settings::SetInt("FilterGuard", 0);
    }
    if (!filterNeeded) {
        hooks::RestoreGameSwapChainsColorSpace();
        outputColorSpaceInit_ = false;
        outputPq_ = false;
        colorSpaceTick_ = 0;
    }
    if (!needPipeline)
        return;

    shader_tools::Poll();

    if (!presentDev_) {
        if (FAILED(swapChain->GetDevice(__uuidof(ID3D11Device), reinterpret_cast<void**>(&presentDev_))) ||
            !presentDev_)
            return;
        presentDev_->GetImmediateContext(&presentCtx_);
        if (!presentCtx_) {
            ReleaseIf(presentDev_);
            return;
        }
    }
    ID3D11Device* dev = presentDev_;
    dev->AddRef();
    ID3D11DeviceContext* ctx = presentCtx_;
    ctx->AddRef();
    peakNits_ = g_settings.hdrPeakNits > 0.0f ? g_settings.hdrPeakNits : hooks::QueryDisplayPeakNits(swapChain);

    // Non-blocking histogram poll: the 64x64 R32F staging texture is mapped
    // only after its event query completed.
    if (histPending_ && histEvent_ && lumaStaging_ &&
        ctx->GetData(histEvent_, nullptr, 0, D3D11_ASYNC_GETDATA_DONOTFLUSH) == S_OK) {
        histPending_ = false;
        D3D11_MAPPED_SUBRESOURCE mapped = {};
        if (SUCCEEDED(ctx->Map(lumaStaging_, 0, D3D11_MAP_READ, 0, &mapped)) && mapped.pData) {
            luminance_readback::SubmitLumaGrid(static_cast<const float*>(mapped.pData),
                                               luminance_readback::kLumaGrid * luminance_readback::kLumaGrid,
                                               histForExposure_);
            float avgLog2 = 0.0f;
            if (autoExposureOn && histForExposure_ && !discardExposure_ && histogram::PercentileLog2Input(0.50f, &avgLog2))
                filter::SubmitAutoExposure(avgLog2, g_settings.autoExposureTarget,
                                           g_settings.autoExposureStrength);
            ctx->Unmap(lumaStaging_, 0);
        }
    }

    if (timestampPending_ && timestampDisjoint_) {
        D3D11_QUERY_DATA_TIMESTAMP_DISJOINT dj = {};
        if (ctx->GetData(timestampDisjoint_, &dj, sizeof(dj), D3D11_ASYNC_GETDATA_DONOTFLUSH) == S_OK) {
            timestampPending_ = false;
            if (!dj.Disjoint && dj.Frequency) {
                UINT64 t[5] = {};
                if (ctx->GetData(timestampStart_, &t[0], sizeof(UINT64), 0) == S_OK &&
                    ctx->GetData(timestampPass1_, &t[1], sizeof(UINT64), 0) == S_OK &&
                    ctx->GetData(timestampBloom_, &t[2], sizeof(UINT64), 0) == S_OK &&
                    ctx->GetData(timestampComposite_, &t[3], sizeof(UINT64), 0) == S_OK &&
                    ctx->GetData(timestampEnd_, &t[4], sizeof(UINT64), 0) == S_OK && t[4] > t[0]) {
                    const double scale = 1000.0 / static_cast<double>(dj.Frequency);
                    const float total = static_cast<float>((t[4] - t[0]) * scale);
                    filter::SetGpuTimingMs(total);
                    perf::SetGpuStages(total,
                                       t[1] > t[0] ? static_cast<float>((t[1] - t[0]) * scale) : 0.0f,
                                       t[2] > t[1] ? static_cast<float>((t[2] - t[1]) * scale) : 0.0f,
                                       t[3] > t[2] ? static_cast<float>((t[3] - t[2]) * scale) : 0.0f,
                                       t[4] > t[3] ? static_cast<float>((t[4] - t[3]) * scale) : 0.0f);
                }
            }
        }
    }

    ID3D11Texture2D* bb = bbCache_;
    if (!bb) {
        HRESULT hr = swapChain->GetBuffer(0, __uuidof(ID3D11Texture2D), reinterpret_cast<void**>(&bb));
        if (FAILED(hr) || !bb) {
            ctx->Release();
            dev->Release();
            return;
        }
        bbCache_ = bb;
    }
    bb->AddRef();
    if (bb) {
        D3D11_TEXTURE2D_DESC bd = {};
        bb->GetDesc(&bd);

        if (g_settings.fgDedup) {
            FILETIME ft = {};
            GetSystemTimePreciseAsFileTime(&ft);
            const unsigned long long now =
                (static_cast<unsigned long long>(ft.dwHighDateTime) << 32) | ft.dwLowDateTime;
            if (swapChain == lastChain_ && now - lastPresentTime_ < 15000ULL) {
                bb->Release();
                ctx->Release();
                dev->Release();
                return;
            }
            lastPresentTime_ = now;
            lastChain_ = swapChain;
        }

        if (bbForRtv_ != bb || !bbRtv_) {
            ReleaseIf(bbRtv_);
            ReleaseIf(bbSrv_);
            bbForRtv_ = nullptr;
            HRESULT rh = dev->CreateRenderTargetView(bb, nullptr, &bbRtv_);
            // Optional for luma capture. Render-only buffers use the existing copy path.
            HRESULT sh = SUCCEEDED(rh) && (bd.BindFlags & D3D11_BIND_SHADER_RESOURCE)
                             ? dev->CreateShaderResourceView(bb, nullptr, &bbSrv_) : S_FALSE;
            if (SUCCEEDED(rh)) {
                bbForRtv_ = bb;
                if (FAILED(sh)) logg::Write("D3D11 luma using copy fallback hr=0x%X", (unsigned)sh);
            } else {
                logg::Write("D3D11 back-buffer views failed hr=0x%X/0x%X fmt=%d", (unsigned)rh, (unsigned)sh,
                            (int)bd.Format);
                bbSrv_ = nullptr;
            }
        }

        if (needPipeline && bd.SampleDesc.Count == 1 && EnsureStatic(dev) &&
            EnsureTextures(dev, &bd, frameSettings) && bbRtv_) {
            const bool timing = g_settings.gpuTiming && timestampDisjoint_ && timestampStart_ && timestampPass1_ &&
                                timestampBloom_ && timestampComposite_ && timestampEnd_ && !timestampPending_;
            if (g_settings.gpuTiming)
                EnsureTimingQueries(dev);
            if (timing)
                ctx->Begin(timestampDisjoint_);

            // Time-based luminance sampling (auto exposure ~6.7 Hz, histogram ~4 Hz).
            int lumaCapture = 0;
            bool lumaExposure = false;
            if (histSampling && !histPending_ && histEvent_ &&
                filter::LuminanceSampleDue(nowMs, lastLumSampleMs_,
                                           filter::LuminanceSampleIntervalMs(autoExposureOn))) {
                discardExposure_ = false;
                const bool outputHistRequested = (uiVisible || g_settings.forceFilter) && g_settings.hdrHistogram && (hdrMode == 1 || hdrMode == 2);
                const bool sampleForExposure =
                    autoExposureOn && (!outputHistRequested || ((histSampleSerial_++ & 1u) == 0u));
                lumaCapture = sampleForExposure ? 1 : 2;
                lumaExposure = sampleForExposure;
                if (!filterNeeded)
                    lumaCapture = 1;
            }

            if (filterNeeded || lumaCapture != 0) {
                ctx->CopyResource(srcTex_, bb);
                DrawPasses(ctx, swapChain, bbRtv_, bbSrv_, bb, bd, frameSettings, filterNeeded, lumaCapture,
                           lumaExposure, timing);
            } else {
                lastPath_ = "Menu only";
                lastVariant_ = "";
                lastPasses_ = 0;
                lastCopies_ = 0;
            }

            if (timing) {
                ctx->End(timestampEnd_);
                ctx->End(timestampDisjoint_);
                timestampPending_ = true;
            }
            if (filterNeeded && !g_guardArmed) {
                settings::SetInt("FilterGuard", 1);
                g_guardArmed = true;
            }
            if (filterNeeded)
                filter::NotifyFilteredFrame();
            if (bloomUsedThisFrame_)
                bloomLastUseMs_ = nowMs;
            bloomUsedThisFrame_ = false;
            if (bloomAllocated_ && bloomLastUseMs_ && nowMs - bloomLastUseMs_ >= 8000)
                ReleaseBloom();

            perf::SetFrame(static_cast<int>(RenderApi::D3D11), static_cast<int>(bd.Width), static_cast<int>(bd.Height),
                           lastPath_, lastVariant_, lastPasses_, lastCopies_, filterNeeded,
                           !filterNeeded && lumaCapture != 0, timing,
                           timestampDisjoint_ && timestampStart_ && timestampEnd_);
            perf::SetVramBytes(vramBytes_);
            perf::SetFrameGen(g_settings.fgMode, hooks::FrameGenerationActive());
            perf::SetBudget(g_settings.gpuBudgetMode != 0 && filter::GpuTimingSupported(), g_settings.gpuBudgetMode,
                            frameSettings.effectiveBudgetStep);
            static bool loggedHistMode = false;
            if (!loggedHistMode && lumaStaging_) {
                loggedHistMode = true;
                perf::SetHistogramMode("GPU 64x64 luma, 16 KiB async", true);
            }
            if (!g_guardStable && filterNeeded && ++g_guardFrames >= 60) {
                g_guardStable = true;
                settings::SetInt("FilterGuard", 0);
                logg::Write("D3D11 filter stable after %u frames; crash guard cleared", g_guardFrames);
            }
        } else if (filterNeeded || needPipeline) {
            if (bd.SampleDesc.Count != 1) {
                static bool loggedMsaa = false;
                if (!loggedMsaa) {
                    loggedMsaa = true;
                    logg::Write("D3D11 filter skipped: MSAA swapchain (SampleDesc.Count=%u)", bd.SampleDesc.Count);
                }
            }
            if (filterNeeded)
                filter::NotifyPipelineFailed();
        }
        bb->Release();
    }

    // Menu overlay (drawn above the filtered frame, before the real Present).
    if (wantMenu && bbRtv_) {
        ID3D11RenderTargetView* savedRtvs[D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT] = {};
        ID3D11DepthStencilView* savedDsv = nullptr;
        ID3D11UnorderedAccessView* savedUavs[D3D11_PS_CS_UAV_REGISTER_COUNT] = {};
        ctx->OMGetRenderTargetsAndUnorderedAccessViews(D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT, savedRtvs, &savedDsv,
                                                       0, D3D11_PS_CS_UAV_REGISTER_COUNT, savedUavs);
        ctx->OMSetRenderTargets(1, &bbRtv_, nullptr);
        ImGuiContext* prevCtx = ImGui::GetCurrentContext();
        menu::MakeCurrent();
        EnsureImGui(dev, ctx);
        if (imguiInited_) {
            menu::NewFrame();
            ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
        }
        ImGui::SetCurrentContext(prevCtx);
        ctx->OMSetRenderTargetsAndUnorderedAccessViews(D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT, savedRtvs, savedDsv, 0,
                                                       D3D11_PS_CS_UAV_REGISTER_COUNT, savedUavs, nullptr);
        for (auto* p : savedRtvs)
            ReleaseIf(p);
        ReleaseIf(savedDsv);
        for (auto* p : savedUavs)
            ReleaseIf(p);
    }

    ReleaseIf(bbRtv_);
    ReleaseIf(bbSrv_);
    ReleaseIf(bbCache_);
    bbForRtv_ = nullptr;

    LARGE_INTEGER qpcEnd = {};
    QueryPerformanceCounter(&qpcEnd);
    if (qpcFreq.QuadPart > 0)
        perf::SetCpuSubmitMs(static_cast<float>((qpcEnd.QuadPart - qpcStart.QuadPart) * 1000.0 /
                                                static_cast<double>(qpcFreq.QuadPart)));
    ctx->Release();
    dev->Release();
}

} // namespace

Renderer* CreateD3D11Renderer(IDXGISwapChain*, ID3D11Device*)
{
    filter::SetGpuTimingSupported(true);
    gamehdr::SetBackendApi(static_cast<int>(RenderApi::D3D11));
    return new D3D11Renderer();
}

extern "C" __declspec(dllexport) BOOL CameraFilters_Draw11(ID3D11DeviceContext* ctx,
    ID3D11PixelShader* expected,ID3D11PixelShader* replacement,ID3D11Buffer* params,
    UINT slot,DXGI_FORMAT format,UINT count,UINT first)
{
    return dx11_adapter::draw(ctx,expected,replacement,params,slot,format,count,first);
}
} // namespace render
} // namespace cfx
