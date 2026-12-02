// CameraFilters - D3D11 renderer: multi-pass filters (grade, bloom, composite)
// + the ImGui menu, drawn right before the original Present.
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

#include <cstdio>
#include <cstring>
#include <mutex>
#include <vector>

#include "imgui.h"
#include "backends/imgui_impl_dx11.h"

#include "filter.h"
#include "hooks.h"
#include "i18n.h"
#include "settings.h"
#include "shaders_hlsl.h"
#include "logg.h"

namespace cfx {
namespace render {

namespace {

std::mutex g_mutex;

// Crash-loop guard (same idea as the D3D12 renderer): armed before the first
// filtered frame, cleared after a few hundred successful frames. If a previous
// session died while it was armed, the next launch starts with filters off.
bool g_guardArmed = false;
bool g_guardStable = false;
unsigned g_guardFrames = 0;

// D3DCompile loaded at runtime (d3dcompiler_47 ships with the OS and most games)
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
    PFN_D3DCompile pCompile = GetD3DCompile();
    if (!pCompile)
        return false;
    ID3DBlob* err = nullptr;
    HRESULT hr = pCompile(src, strlen(src), "CameraFilters", nullptr, nullptr, entry, profile, 0, 0, out, &err);
    if (FAILED(hr)) {
        if (err)
            err->Release();
        return false;
    }
    if (err)
        err->Release();
    return true;
}

class D3D11Renderer final : public Renderer {
public:
    D3D11Renderer() { api = RenderApi::D3D11; }

    void OnPresent(IDXGISwapChain* swapChain) override;
    void OnResize(IDXGISwapChain* swapChain) override {}

private:
    bool EnsureStatic(ID3D11Device* dev);
    bool EnsureTextures(ID3D11Device* dev, const D3D11_TEXTURE2D_DESC* bd);
    void DrawPasses(ID3D11DeviceContext* ctx, ID3D11RenderTargetView* bbRtv, const D3D11_TEXTURE2D_DESC& bd);
    void EnsureImGui(ID3D11Device* dev, ID3D11DeviceContext* ctx);
    void DestroyAll();

    ID3D11Device* dev_ = nullptr;
    ID3D11DeviceContext* ctx_ = nullptr;

    ID3D11Texture2D* srcTex_ = nullptr; // copy of the back buffer
    ID3D11ShaderResourceView* srcSrv_ = nullptr;
    ID3D11Texture2D* rt1Tex_ = nullptr; // graded full-res
    ID3D11ShaderResourceView* rt1Srv_ = nullptr;
    ID3D11RenderTargetView* rt1Rtv_ = nullptr;
    ID3D11Texture2D* bloomTex_[2] = {};
    ID3D11ShaderResourceView* bloomSrv_[2] = {};
    ID3D11RenderTargetView* bloomRtv_[2] = {};
    // Flip-model swap chains rotate between 2-4 buffers; keep one RTV per
    // buffer index instead of always using GetBuffer(0).
    static constexpr int kMaxBuffers = 4;
    ID3D11RenderTargetView* bbRtv_[kMaxBuffers] = {};
    ID3D11Texture2D* bbForRtv_[kMaxBuffers] = {};
    D3D11_TEXTURE2D_DESC fullDesc_ = {};
    D3D11_TEXTURE2D_DESC halfDesc_ = {};

    ID3D11VertexShader* vs_ = nullptr;
    ID3D11PixelShader* psFinal_ = nullptr;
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
    float peakNits_ = 1000.0f;
    unsigned long long lastPresentTime_ = 0;
    UINT lastBbIndex_ = ~0u;

    unsigned frame_ = 0;
    bool imguiInited_ = false;
};

void D3D11Renderer::DestroyAll()
{
    ReleaseIf(srcSrv_);
    ReleaseIf(srcTex_);
    ReleaseIf(rt1Srv_);
    ReleaseIf(rt1Rtv_);
    ReleaseIf(rt1Tex_);
    for (int i = 0; i < 2; ++i) {
        ReleaseIf(bloomSrv_[i]);
        ReleaseIf(bloomRtv_[i]);
        ReleaseIf(bloomTex_[i]);
    }
    for (int i = 0; i < kMaxBuffers; ++i) {
        ReleaseIf(bbRtv_[i]);
        bbForRtv_[i] = nullptr;
    }
    memset(&fullDesc_, 0, sizeof(fullDesc_));
    memset(&halfDesc_, 0, sizeof(halfDesc_));
    ReleaseIf(vs_);
    ReleaseIf(psFinal_);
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
    ReleaseIf(whiteSrv_);
    ReleaseIf(whiteTex_);
    if (imguiInited_)
        ImGui_ImplDX11_Shutdown();
    imguiInited_ = false;
    ReleaseIf(ctx_);
    ReleaseIf(dev_);
}

bool D3D11Renderer::EnsureStatic(ID3D11Device* dev)
{
    if (dev_ == dev && vs_)
        return true;
    DestroyAll();
    dev_ = dev;
    dev_->AddRef();
    dev_->GetImmediateContext(&ctx_);

    ID3DBlob* blob = nullptr;
    if (!CompileShader(shaders::kVsSrc, "VSMain", "vs_4_0", &blob))
        return false;
    bool ok = SUCCEEDED(dev->CreateVertexShader(blob->GetBufferPointer(), blob->GetBufferSize(), nullptr, &vs_));
    blob->Release();
    if (!ok)
        return false;

    struct PsEntry {
        ID3D11PixelShader** out;
        const char* src;
    };
    PsEntry entries[] = {
        { &psFinal_, shaders::kPsFinal },     { &psBright_, shaders::kPsBright },
        { &psBlurH_, shaders::kPsBlurH },     { &psBlurV_, shaders::kPsBlurV },
        { &psComposite_, shaders::kPsComposite },
    };
    for (auto& e : entries) {
        blob = nullptr;
        if (!CompileShader(e.src, "PSMain", "ps_4_0", &blob))
            return false;
        ok = SUCCEEDED(dev->CreatePixelShader(blob->GetBufferPointer(), blob->GetBufferSize(), nullptr, e.out));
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

    return vs_ && psFinal_ && psBright_ && psBlurH_ && psBlurV_ && psComposite_ && cb_ && sampler_ && rs_ && dss_ &&
           bs_;
}

bool D3D11Renderer::EnsureTextures(ID3D11Device* dev, const D3D11_TEXTURE2D_DESC* bd)
{
    if (srcTex_ && fullDesc_.Width == bd->Width && fullDesc_.Height == bd->Height &&
        fullDesc_.Format == bd->Format && fullDesc_.SampleDesc.Count == bd->SampleDesc.Count)
        return true;

    ReleaseIf(srcSrv_);
    ReleaseIf(srcTex_);
    ReleaseIf(rt1Srv_);
    ReleaseIf(rt1Rtv_);
    ReleaseIf(rt1Tex_);
    for (int i = 0; i < 2; ++i) {
        ReleaseIf(bloomSrv_[i]);
        ReleaseIf(bloomRtv_[i]);
        ReleaseIf(bloomTex_[i]);
    }
    for (int i = 0; i < kMaxBuffers; ++i) {
        ReleaseIf(bbRtv_[i]);
        bbForRtv_[i] = nullptr;
    }

    D3D11_TEXTURE2D_DESC d = *bd;
    d.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    d.MiscFlags = 0;
    d.Usage = D3D11_USAGE_DEFAULT;
    d.CPUAccessFlags = 0;
    d.MipLevels = 1;
    d.ArraySize = 1;
    if (FAILED(dev->CreateTexture2D(&d, nullptr, &srcTex_)) ||
        FAILED(dev->CreateShaderResourceView(srcTex_, nullptr, &srcSrv_)))
        return false;
    fullDesc_ = *bd;

    // Graded full-res render target
    d.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;
    if (FAILED(dev->CreateTexture2D(&d, nullptr, &rt1Tex_)) ||
        FAILED(dev->CreateShaderResourceView(rt1Tex_, nullptr, &rt1Srv_)) ||
        FAILED(dev->CreateRenderTargetView(rt1Tex_, nullptr, &rt1Rtv_)))
        return false;

    // Half-res bloom ping-pong
    D3D11_TEXTURE2D_DESC hd = d;
    hd.Width = bd->Width > 1 ? bd->Width / 2 : 1;
    hd.Height = bd->Height > 1 ? bd->Height / 2 : 1;
    for (int i = 0; i < 2; ++i) {
        if (FAILED(dev->CreateTexture2D(&hd, nullptr, &bloomTex_[i])) ||
            FAILED(dev->CreateShaderResourceView(bloomTex_[i], nullptr, &bloomSrv_[i])) ||
            FAILED(dev->CreateRenderTargetView(bloomTex_[i], nullptr, &bloomRtv_[i])))
            return false;
    }
    halfDesc_ = hd;
    return true;
}

void D3D11Renderer::EnsureImGui(ID3D11Device* dev, ID3D11DeviceContext* ctx)
{
    if (imguiInited_)
        return;
    menu::MakeCurrent();
    if (ImGui_ImplDX11_Init(dev, ctx)) {
        imguiInited_ = true;
        menu::SetActiveBackend(RenderApi::D3D11);
        logg::Write("ImGui backend initialized (D3D11)");
    } else {
        logg::Write("ImGui_ImplDX11_Init FAILED");
    }
}

void D3D11Renderer::DrawPasses(ID3D11DeviceContext* ctx, ID3D11RenderTargetView* bbRtv,
                               const D3D11_TEXTURE2D_DESC& bd)
{
    // --- LUT refresh ---------------------------------------------------------
    ID3D11ShaderResourceView* lutSrv = whiteSrv_;
    int lutSize = 1;
    if (filter::detail::IsLutDirty()) {
        std::vector<float> data;
        int size = 0;
        bool dirty = false;
        filter::detail::GetLutSnapshot(data, size, dirty);
        ReleaseIf(lutSrv_);
        ReleaseIf(lutTex_);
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
                SUCCEEDED(dev_->CreateShaderResourceView(lutTex_, nullptr, &lutSrv_)))
                lutSize_ = size;
        }
        filter::detail::MarkLutClean();
    }
    if (lutSrv_)
        lutSrv = lutSrv_;
    if (lutSize_ > 0)
        lutSize = lutSize_;

    // --- constants -----------------------------------------------------------
    shaders::CB cb = {};
    cb.flags = 0;
    if (g_settings.sharpenAmount > 0.001f)
        cb.flags |= shaders::FLAG_SHARPEN;
    if (g_settings.vignetteStrength > 0.001f)
        cb.flags |= shaders::FLAG_VIGNETTE;
    if (g_settings.grainAmount > 0.001f)
        cb.flags |= shaders::FLAG_GRAIN;
    if (g_settings.dofEnabled && g_settings.dofStrength > 0.001f)
        cb.flags |= shaders::FLAG_DOF;
    if (lutSrv_)
        cb.flags |= shaders::FLAG_LUT;
    const bool bloomOn = g_settings.bloomEnabled && g_settings.bloomIntensity > 0.001f;
    if (bloomOn)
        cb.flags |= shaders::FLAG_BLOOM;
    if (bd.Format == DXGI_FORMAT_R10G10B10A2_UNORM) {
        cb.flags |= shaders::FLAG_HDR | shaders::FLAG_PQ;
    } else if (bd.Format == DXGI_FORMAT_R16G16B16A16_FLOAT) {
        cb.flags |= shaders::FLAG_HDR | shaders::FLAG_SCRGB;
    } else if (g_settings.srgbInput &&
               (bd.Format == DXGI_FORMAT_R8G8B8A8_UNORM || bd.Format == DXGI_FORMAT_B8G8R8A8_UNORM)) {
        cb.flags |= shaders::FLAG_SRGB;
    }
    if (g_settings.casEnabled && g_settings.sharpenAmount > 0.001f)
        cb.flags |= shaders::FLAG_CAS;
    if (g_settings.debandEnabled)
        cb.flags |= shaders::FLAG_DEBAND;
    if (g_settings.clarity > 0.001f)
        cb.flags |= shaders::FLAG_CLARITY;
    if (g_settings.vibranceMode)
        cb.flags |= shaders::FLAG_VIBRANCE;
    if (g_settings.advancedColor)
        cb.flags |= shaders::FLAG_LGG | shaders::FLAG_LEVELS;

    cb.frame = static_cast<float>(frame_++ & 0xFFFFFF);
    cb.exposure = shaders::TuneExposure(g_settings.exposure);
    cb.temperature = g_settings.temperature;
    cb.tint = g_settings.tint;
    cb.brightness = shaders::TuneBrightness(g_settings.brightness);
    cb.contrast = g_settings.contrast;
    cb.saturation = g_settings.saturation;
    cb.gamma = g_settings.gamma;
    cb.sharpenAmount = g_settings.sharpenAmount;
    cb.sharpenRadius = g_settings.sharpenRadius;
    cb.vignetteStrength = g_settings.vignetteStrength;
    cb.vignetteRadius = g_settings.vignetteRadius;
    cb.vcR = g_settings.vignetteColor[0];
    cb.vcG = g_settings.vignetteColor[1];
    cb.vcB = g_settings.vignetteColor[2];
    cb.grainAmount = g_settings.grainAmount;
    cb.lutSize = static_cast<float>(lutSize);
    cb.tsX = bd.Width > 0 ? 1.0f / static_cast<float>(bd.Width) : 0.0f;
    cb.tsY = bd.Height > 0 ? 1.0f / static_cast<float>(bd.Height) : 0.0f;
    cb.bloomThreshold = g_settings.bloomThreshold;
    cb.bloomIntensity = g_settings.bloomIntensity;
    cb.bloomRadius = g_settings.bloomRadius;
    cb.dofStrength = g_settings.dofStrength;
    cb.dofFocusX = g_settings.dofFocusX;
    cb.dofFocusY = g_settings.dofFocusY;
    cb.dofFocusRadius = g_settings.dofFocusRadius;
    cb.dofBlurScale = g_settings.dofBlurScale;
    cb.hdrPaperWhite = g_settings.hdrPaperWhite;
    cb.hdrPeakNits = peakNits_;
    cb.hdrBlack = g_settings.hdrBlack;
    cb.hdrLocal = g_settings.hdrLocal;
    cb.hdrLocalRadius = g_settings.hdrLocalRadius;
    cb.hdrPad0 = cb.hdrPad1 = cb.hdrPad2 = 0.0f;
    cb.lggLiftR = g_settings.lggLift[0];
    cb.lggLiftG = g_settings.lggLift[1];
    cb.lggLiftB = g_settings.lggLift[2];
    cb.lggGammaR = g_settings.lggGamma[0];
    cb.lggGammaG = g_settings.lggGamma[1];
    cb.lggGammaB = g_settings.lggGamma[2];
    cb.lggGainR = g_settings.lggGain[0];
    cb.lggGainG = g_settings.lggGain[1];
    cb.lggGainB = g_settings.lggGain[2];
    cb.lggPad0 = cb.lggPad1 = cb.lggPad2 = 0.0f;
    cb.levelBlack = g_settings.levelBlack;
    cb.levelWhite = g_settings.levelWhite;
    cb.levelMid = g_settings.levelMid;
    cb.curveStrength = g_settings.curveStrength;
    cb.toneCurve = static_cast<float>(g_settings.toneCurve);
    cb.clarityStrength = g_settings.clarity;
    cb.clarityRadius = g_settings.clarityRadius;
    cb.debandThreshold = g_settings.debandThreshold;
    cb.debandRadius = g_settings.debandRadius;
    cb.multiScaleBloom = g_settings.multiScaleBloom ? 1.0f : 0.0f;
    cb.advancedPad0 = cb.advancedPad1 = 0.0f;

    // --- save state ----------------------------------------------------------
    ID3D11RenderTargetView* rtvs[D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT] = {};
    ID3D11DepthStencilView* dsv = nullptr;
    ctx->OMGetRenderTargets(D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT, rtvs, &dsv);
    D3D11_VIEWPORT vp = {};
    UINT nv = 1;
    ctx->RSGetViewports(&nv, &vp);
    D3D11_RECT scissor = {};
    UINT ns = 1;
    ctx->RSGetScissorRects(&ns, &scissor);
    D3D11_PRIMITIVE_TOPOLOGY topo = D3D11_PRIMITIVE_TOPOLOGY_UNDEFINED;
    ctx->IAGetPrimitiveTopology(&topo);
    ID3D11InputLayout* il = nullptr;
    ctx->IAGetInputLayout(&il);
    ID3D11VertexShader* vs0 = nullptr;
    ID3D11PixelShader* ps0 = nullptr;
    ctx->VSGetShader(&vs0, nullptr, nullptr);
    ctx->PSGetShader(&ps0, nullptr, nullptr);
    ID3D11Buffer* cb0[2] = {};
    ctx->VSGetConstantBuffers(10, 1, &cb0[0]);
    ctx->PSGetConstantBuffers(10, 1, &cb0[1]);
    ID3D11ShaderResourceView* srv0[3] = {};
    ctx->PSGetShaderResources(10, 3, srv0);
    ID3D11SamplerState* smp0 = nullptr;
    ctx->PSGetSamplers(10, 1, &smp0);
    ID3D11RasterizerState* rs0 = nullptr;
    ctx->RSGetState(&rs0);
    ID3D11BlendState* bs0 = nullptr;
    FLOAT bf[4] = {};
    UINT bm = 0;
    ctx->OMGetBlendState(&bs0, bf, &bm);
    ID3D11DepthStencilState* ds0 = nullptr;
    UINT stencilRef = 0;
    ctx->OMGetDepthStencilState(&ds0, &stencilRef);

    // --- our state -------------------------------------------------------------
    D3D11_VIEWPORT fullVp = {};
    fullVp.Width = static_cast<float>(bd.Width);
    fullVp.Height = static_cast<float>(bd.Height);
    fullVp.MaxDepth = 1.0f;
    D3D11_VIEWPORT halfVp = {};
    halfVp.Width = static_cast<float>(halfDesc_.Width);
    halfVp.Height = static_cast<float>(halfDesc_.Height);
    halfVp.MaxDepth = 1.0f;

    ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ctx->IASetInputLayout(nullptr);
    ctx->VSSetShader(vs_, nullptr, 0);
    ctx->VSSetConstantBuffers(10, 1, &cb_);
    ctx->PSSetConstantBuffers(10, 1, &cb_);
    ctx->PSSetSamplers(10, 1, &sampler_);
    ctx->RSSetState(rs_);
    ctx->OMSetBlendState(bs_, nullptr, 0xFFFFFFFF);
    ctx->OMSetDepthStencilState(dss_, 0);
    ctx->RSSetScissorRects(0, nullptr);

    // pass 1: grade -> rt1
    ctx->UpdateSubresource(cb_, 0, nullptr, &cb, 0, 0);
    ctx->OMSetRenderTargets(1, &rt1Rtv_, nullptr);
    ctx->RSSetViewports(1, &fullVp);
    ctx->PSSetShader(psFinal_, nullptr, 0);
    ctx->PSSetShaderResources(10, 1, &srcSrv_);
    ctx->PSSetShaderResources(11, 1, &lutSrv);
    ctx->Draw(3, 0);

    if (bloomOn) {
        // pass 2: brightpass rt1 -> bloom[0] (half res)
        ctx->OMSetRenderTargets(1, &bloomRtv_[0], nullptr);
        ctx->RSSetViewports(1, &halfVp);
        ctx->PSSetShader(psBright_, nullptr, 0);
        ctx->PSSetShaderResources(10, 1, &rt1Srv_);
        ctx->Draw(3, 0);

        // pass 3/4: separable blur with half-res texel size
        cb.tsX = halfDesc_.Width > 0 ? 1.0f / static_cast<float>(halfDesc_.Width) : 0.0f;
        cb.tsY = halfDesc_.Height > 0 ? 1.0f / static_cast<float>(halfDesc_.Height) : 0.0f;
        ctx->UpdateSubresource(cb_, 0, nullptr, &cb, 0, 0);
        ctx->OMSetRenderTargets(1, &bloomRtv_[1], nullptr);
        ctx->PSSetShader(psBlurH_, nullptr, 0);
        ctx->PSSetShaderResources(10, 1, &bloomSrv_[0]);
        ctx->Draw(3, 0);
        ctx->OMSetRenderTargets(1, &bloomRtv_[0], nullptr);
        ctx->PSSetShader(psBlurV_, nullptr, 0);
        ctx->PSSetShaderResources(10, 1, &bloomSrv_[1]);
        ctx->Draw(3, 0);

        cb.tsX = fullDesc_.Width > 0 ? 1.0f / static_cast<float>(fullDesc_.Width) : 0.0f;
        cb.tsY = fullDesc_.Height > 0 ? 1.0f / static_cast<float>(fullDesc_.Height) : 0.0f;
        ctx->UpdateSubresource(cb_, 0, nullptr, &cb, 0, 0);
    }

    // pass 5: composite rt1 (+ bloom) -> back buffer
    ctx->OMSetRenderTargets(1, &bbRtv, nullptr);
    ctx->RSSetViewports(1, &fullVp);
    ctx->PSSetShader(psComposite_, nullptr, 0);
    ctx->PSSetShaderResources(10, 1, &rt1Srv_);
    // tBloom is a Texture2D; bloom0 is always a valid 2D view (unused when
    // bloom is off). Never bind the 3D white dummy here.
    ctx->PSSetShaderResources(12, 1, &bloomSrv_[0]);
    ctx->Draw(3, 0);

    // --- restore state ------------------------------------------------------------
    ctx->OMSetRenderTargets(D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT, rtvs, dsv);
    ctx->RSSetViewports(1, &vp);
    ctx->RSSetScissorRects(1, &scissor);
    ctx->IASetPrimitiveTopology(topo);
    ctx->IASetInputLayout(il);
    ctx->VSSetShader(vs0, nullptr, 0);
    ctx->PSSetShader(ps0, nullptr, 0);
    ctx->VSSetConstantBuffers(10, 1, &cb0[0]);
    ctx->PSSetConstantBuffers(10, 1, &cb0[1]);
    ctx->PSSetShaderResources(10, 3, srv0);
    ctx->PSSetSamplers(10, 1, &smp0);
    ctx->RSSetState(rs0);
    ctx->OMSetBlendState(bs0, bf, bm);
    ctx->OMSetDepthStencilState(ds0, stencilRef);

    for (auto* p : rtvs)
        ReleaseIf(p);
    ReleaseIf(dsv);
    ReleaseIf(il);
    ReleaseIf(vs0);
    ReleaseIf(ps0);
    ReleaseIf(cb0[0]);
    ReleaseIf(cb0[1]);
    ReleaseIf(srv0[0]);
    ReleaseIf(srv0[1]);
    ReleaseIf(srv0[2]);
    ReleaseIf(smp0);
    ReleaseIf(rs0);
    ReleaseIf(bs0);
    ReleaseIf(ds0);
}

void D3D11Renderer::OnPresent(IDXGISwapChain* swapChain)
{
    std::lock_guard<std::mutex> lk(g_mutex);
    if (!swapChain)
        return;

    ID3D11Device* dev = nullptr;
    if (FAILED(swapChain->GetDevice(__uuidof(ID3D11Device), reinterpret_cast<void**>(&dev))))
        return; // not a D3D11 swapchain
    ID3D11DeviceContext* ctx = nullptr;
    dev->GetImmediateContext(&ctx);
    peakNits_ = g_settings.hdrPeakNits > 0.0f ? g_settings.hdrPeakNits : hooks::QueryDisplayPeakNits(swapChain);

    // Flip-model swap chains rotate between 2-4 back buffers. GetBuffer(0) is
    // not necessarily the buffer the application just rendered into, so ask
    // DXGI for the current index and keep an RTV per index.
    UINT bbIndex = 0;
    {
        IDXGISwapChain3* sc3 = nullptr;
        if (SUCCEEDED(swapChain->QueryInterface(__uuidof(IDXGISwapChain3), reinterpret_cast<void**>(&sc3))) && sc3) {
            bbIndex = sc3->GetCurrentBackBufferIndex();
            sc3->Release();
        }
    }
    if (bbIndex >= static_cast<UINT>(kMaxBuffers))
        bbIndex = 0;

    ID3D11Texture2D* bb = nullptr;
    HRESULT hr = swapChain->GetBuffer(bbIndex, __uuidof(ID3D11Texture2D), reinterpret_cast<void**>(&bb));
    if (SUCCEEDED(hr) && bb) {
        D3D11_TEXTURE2D_DESC bd = {};
        bb->GetDesc(&bd);

        if (g_settings.fgDedup) {
            FILETIME ft = {};
            GetSystemTimePreciseAsFileTime(&ft);
            const unsigned long long now =
                (static_cast<unsigned long long>(ft.dwHighDateTime) << 32) | ft.dwLowDateTime;
            if (bbIndex == lastBbIndex_ && now - lastPresentTime_ < 10000ULL) {
                bb->Release();
                ctx->Release();
                dev->Release();
                return;
            }
            lastPresentTime_ = now;
            lastBbIndex_ = bbIndex;
        }

        if (bd.SampleDesc.Count == 1 && EnsureStatic(dev) && EnsureTextures(dev, &bd)) {
            if (bbForRtv_[bbIndex] != bb) {
                ReleaseIf(bbRtv_[bbIndex]);
                bbForRtv_[bbIndex] = nullptr;
                if (SUCCEEDED(dev->CreateRenderTargetView(bb, nullptr, &bbRtv_[bbIndex])))
                    bbForRtv_[bbIndex] = bb;
            }
            if (bbRtv_[bbIndex] && g_settings.enabled) {
                if (!g_guardArmed) {
                    settings::SetInt("FilterGuard", 1);
                    g_guardArmed = true;
                }
                ctx->CopyResource(srcTex_, bb);
                DrawPasses(ctx, bbRtv_[bbIndex], bd);
                if (!g_guardStable && ++g_guardFrames >= 300) {
                    g_guardStable = true;
                    settings::SetInt("FilterGuard", 0);
                    logg::Write("D3D11 filter stable after %u frames; crash guard cleared", g_guardFrames);
                }
            }
        }
        bb->Release();
    }

    // Menu overlay (drawn above the filtered frame, before the real Present).
    if (menu::IsOpen()) {
        // OptiScaler owns its own ImGui context on this thread; switch to ours
        // and restore theirs afterwards.
        ImGuiContext* prevCtx = ImGui::GetCurrentContext();
        menu::MakeCurrent();
        EnsureImGui(dev, ctx);
        if (imguiInited_) {
            menu::NewFrame();
            ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
        }
        ImGui::SetCurrentContext(prevCtx);
    }

    ctx->Release();
    dev->Release();
}

} // namespace

// ---------------------------------------------------------------------------
// Factory used by CreateForSwapChain (render.cpp)
// ---------------------------------------------------------------------------
Renderer* CreateD3D11Renderer(IDXGISwapChain* swapChain, ID3D11Device*)
{
    return new D3D11Renderer();
}

} // namespace render
} // namespace cfx
