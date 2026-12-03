// CameraFilters - D3D12 renderer.
//
// The filter passes are recorded into our own command list and submitted on
// the game's command queue (captured by the ExecuteCommandLists hook) right
// before the original Present, so ordering with the game's work is guaranteed
// by the queue itself. A fence serializes allocator reuse.
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <dxgi.h>
#include <dxgi1_4.h> // IDXGISwapChain3::GetCurrentBackBufferIndex
#include <d3d12.h>
#include <d3dx12.h>

#include <cstdio>
#include <cstring>
#include <mutex>
#include <vector>

#include "imgui.h"
#include "backends/imgui_impl_dx12.h"

#include "filter.h"
#include "hooks.h"
#include "settings.h"
#include "shaders_hlsl.h"
#include "logg.h"

namespace cfx {
namespace render {

namespace {

std::mutex g_mutex;

// Crash-loop guard state (see menu.cpp LoadSettingsFromIni). Armed before the
// first filtered frame, cleared once the filter has survived a few hundred
// frames. If the process dies in between, the next launch starts with the
// filter off instead of repeating the crash.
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

template <typename T>
void ReleaseIf(T*& p)
{
    if (p) {
        p->Release();
        p = nullptr;
    }
}

ID3D12Resource* CreateRenderTarget(ID3D12Device* dev, UINT w, UINT h, DXGI_FORMAT fmt)
{
    D3D12_RESOURCE_DESC d = {};
    d.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    d.Width = w;
    d.Height = h;
    d.DepthOrArraySize = 1;
    d.MipLevels = 1;
    d.Format = fmt;
    d.SampleDesc.Count = 1;
    d.Flags = D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
    D3D12_CLEAR_VALUE cv = {};
    cv.Format = fmt;
    cv.Color[3] = 1.0f;
    auto hp = CD3DX12_HEAP_PROPERTIES(D3D12_HEAP_TYPE_DEFAULT);
    ID3D12Resource* r = nullptr;
    if (FAILED(dev->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &d, D3D12_RESOURCE_STATE_RENDER_TARGET, &cv,
                                            IID_PPV_ARGS(&r))))
        return nullptr;
    return r;
}

class D3D12Renderer final : public Renderer {
public:
    D3D12Renderer() { api = RenderApi::D3D12; }

    void OnPresent(IDXGISwapChain* swapChain) override;
    void OnResize(IDXGISwapChain* swapChain) override;

private:
    bool EnsurePipeline(ID3D12Device* dev, DXGI_FORMAT fmt, UINT w, UINT h);
    bool EnsureLut(ID3D12Device* dev);
    void RecordPasses(ID3D12GraphicsCommandList* cl, ID3D12Resource* backbuffer, UINT bbIndex, UINT w, UINT h);
    void EnsureImGui(ID3D12Device* dev);
    void DestroyAll();

    // Descriptor heap layout. The back buffer descriptors are per swap-chain
    // buffer: a flip-model swap chain rotates between 2-4 buffers, so a single
    // descriptor slot (and GetBuffer(0) every frame) both displayed the wrong
    // buffer and rewrote a descriptor the GPU might still be reading.
    //
    // SRV: 0..3 back buffers, 4 rt1, 5 bloom0, 6 bloom1, 7 unused,
    //      8 LUT 3D (white 3D until a LUT is loaded), 9 CBV, 10..15 ImGui.
    // RTV: 0..3 back buffers, 4 rt1, 5 bloom0, 6 bloom1.
    //
    // tBloom always points at bloom0_ (a valid 2D texture); it is only sampled
    // when FLAG_BLOOM is set. tLut points at a real 3D texture, so the view
    // dimension always matches the shader declaration.
    static constexpr int kMaxBuffers = 4;
    static constexpr UINT kSrvRt1 = 4;
    static constexpr UINT kSrvBloom0 = 5;
    static constexpr UINT kSrvBloom1 = 6;
    static constexpr UINT kSrvLut = 8;
    static constexpr UINT kSrvCb = 9;
    static constexpr UINT kSrvImGuiFirst = 10;
    static constexpr UINT kRtvRt1 = 4;
    static constexpr UINT kRtvBloom0 = 5;
    static constexpr UINT kRtvBloom1 = 6;

    ID3D12Device* dev_ = nullptr;
    ID3D12CommandQueue* queue_ = nullptr;
    // Several frames in flight: a single allocator/list forced a GPU wait on
    // every Present, which serialised the whole pipeline (and was brutal with
    // frame generation). kSlots lets the CPU run ahead and only waits when a
    // slot is reused.
    static constexpr int kSlots = 4;
    ID3D12CommandAllocator* allocs_[kSlots] = {};
    ID3D12GraphicsCommandList* lists_[kSlots] = {};
    UINT64 slotFence_[kSlots] = {};
    int slot_ = 0;
    ID3D12Fence* fence_ = nullptr;
    HANDLE fenceEvent_ = nullptr;
    UINT64 fenceValue_ = 0;

    ID3D12RootSignature* rootSig_ = nullptr;
    ID3D12PipelineState* psoFinal_ = nullptr;
    ID3D12PipelineState* psoBright_ = nullptr;
    ID3D12PipelineState* psoBlurH_ = nullptr;
    ID3D12PipelineState* psoBlurV_ = nullptr;
    ID3D12PipelineState* psoComposite_ = nullptr;

    ID3D12DescriptorHeap* rtvHeap_ = nullptr;
    ID3D12DescriptorHeap* srvHeap_ = nullptr;
    UINT rtvInc_ = 0;
    UINT srvInc_ = 0;

    D3D12_CPU_DESCRIPTOR_HANDLE srvCpuBase_ = {};
    D3D12_GPU_DESCRIPTOR_HANDLE srvGpuBase_ = {};
    D3D12_CPU_DESCRIPTOR_HANDLE rtvCpuBase_ = {};

    D3D12_CPU_DESCRIPTOR_HANDLE SrvCpu(UINT i) const
    {
        D3D12_CPU_DESCRIPTOR_HANDLE h = srvCpuBase_;
        h.ptr += static_cast<UINT64>(i) * srvInc_;
        return h;
    }
    D3D12_GPU_DESCRIPTOR_HANDLE SrvGpu(UINT i) const
    {
        D3D12_GPU_DESCRIPTOR_HANDLE h = srvGpuBase_;
        h.ptr += static_cast<UINT64>(i) * srvInc_;
        return h;
    }
    D3D12_CPU_DESCRIPTOR_HANDLE RtvCpu(UINT i) const
    {
        D3D12_CPU_DESCRIPTOR_HANDLE h = rtvCpuBase_;
        h.ptr += static_cast<UINT64>(i) * rtvInc_;
        return h;
    }

    ID3D12Resource* rt1_ = nullptr;
    ID3D12Resource* bloom0_ = nullptr;
    ID3D12Resource* bloom1_ = nullptr;
    ID3D12Resource* white3d_ = nullptr; // 1x1x1 white, 3D: dummy for tLut
    ID3D12Resource* lutTex_ = nullptr;
    ID3D12Resource* cbUpload_ = nullptr;
    shaders::CB* cbMap_ = nullptr;

    // Back buffer resources the per-index descriptors currently point at.
    ID3D12Resource* bbRes_[kMaxBuffers] = {};
    UINT w_ = 0;
    UINT h_ = 0;
    DXGI_FORMAT fmt_ = DXGI_FORMAT_UNKNOWN;
    int lutSize_ = 0;
    float peakNits_ = 1000.0f;
    unsigned long long lastPresentTime_ = 0;
    UINT lastBbIndex_ = ~0u;
    unsigned frame_ = 0;
    bool imguiInited_ = false;
    bool ready_ = false;
    // Set when pipeline creation failed for the current device/format/size.
    // OnPresent is called every frame, so without this the failed setup (five
    // shader compiles + resource creation) would be retried on every Present.
    bool failed_ = false;
    int imguiSrvIndex_ = static_cast<int>(kSrvImGuiFirst);

    // ImGui SRV descriptor allocator callbacks (slots from our shader-visible heap).
    static void SrvAlloc(ImGui_ImplDX12_InitInfo* info, D3D12_CPU_DESCRIPTOR_HANDLE* cpu, D3D12_GPU_DESCRIPTOR_HANDLE* gpu)
    {
        D3D12Renderer* self = static_cast<D3D12Renderer*>(info->UserData);
        *cpu = {};
        *gpu = {};
        if (!self || !self->srvHeap_ || self->imguiSrvIndex_ >= 16)
            return;
        D3D12_CPU_DESCRIPTOR_HANDLE base = {};
        D3D12_GPU_DESCRIPTOR_HANDLE gbase = {};
        self->srvHeap_->GetCPUDescriptorHandleForHeapStart(&base);
        self->srvHeap_->GetGPUDescriptorHandleForHeapStart(&gbase);
        const UINT i = self->imguiSrvIndex_++;
        *cpu = { base.ptr + i * static_cast<UINT64>(self->srvInc_) };
        *gpu = { gbase.ptr + i * static_cast<UINT64>(self->srvInc_) };
    }
    static void SrvFree(ImGui_ImplDX12_InitInfo*, D3D12_CPU_DESCRIPTOR_HANDLE, D3D12_GPU_DESCRIPTOR_HANDLE) {}
};

void D3D12Renderer::DestroyAll()
{
    if (imguiInited_) {
        ImGuiContext* prevCtx = ImGui::GetCurrentContext();
        menu::MakeCurrent();
        ImGui_ImplDX12_Shutdown();
        ImGui::SetCurrentContext(prevCtx);
    }
    imguiInited_ = false;
    if (cbMap_) {
        cbUpload_->Unmap(0, nullptr);
        cbMap_ = nullptr;
    }
    ReleaseIf(cbUpload_);
    ReleaseIf(lutTex_);
    ReleaseIf(white3d_);
    ReleaseIf(bloom1_);
    ReleaseIf(bloom0_);
    ReleaseIf(rt1_);
    ReleaseIf(srvHeap_);
    ReleaseIf(rtvHeap_);
    ReleaseIf(psoComposite_);
    ReleaseIf(psoBlurV_);
    ReleaseIf(psoBlurH_);
    ReleaseIf(psoBright_);
    ReleaseIf(psoFinal_);
    ReleaseIf(rootSig_);
    for (int i = 0; i < kSlots; ++i) {
        ReleaseIf(lists_[i]);
        ReleaseIf(allocs_[i]);
        slotFence_[i] = 0;
    }
    slot_ = 0;
    ReleaseIf(fence_);
    // queue_ is borrowed from hooks, not owned: keep it so the very first
    // frame (where EnsurePipeline runs after queue_ was assigned) can submit.
    if (fenceEvent_) {
        CloseHandle(fenceEvent_);
        fenceEvent_ = nullptr;
    }
    ReleaseIf(dev_);
    for (int i = 0; i < kMaxBuffers; ++i)
        bbRes_[i] = nullptr;
    ready_ = false;
}

bool D3D12Renderer::EnsureLut(ID3D12Device* dev)
{
    if (!filter::detail::IsLutDirty())
        return true;
    std::vector<float> data;
    int size = 0;
    bool dirty = false;
    filter::detail::GetLutSnapshot(data, size, dirty);
    ReleaseIf(lutTex_);
    lutSize_ = 0;

    if (size >= 2 && !data.empty()) {
        std::vector<float> rgba(static_cast<size_t>(size) * size * size * 4);
        for (size_t i = 0; i < rgba.size() / 4; ++i) {
            rgba[i * 4 + 0] = data[i * 3 + 0];
            rgba[i * 4 + 1] = data[i * 3 + 1];
            rgba[i * 4 + 2] = data[i * 3 + 2];
            rgba[i * 4 + 3] = 1.0f;
        }
        const UINT64 rowBytes = static_cast<UINT64>(size) * 4 * sizeof(float);
        const UINT64 sliceBytes = rowBytes * size;

        // Small 3D LUT in an upload heap: WriteToSubresource fills it directly.
        D3D12_RESOURCE_DESC d = {};
        d.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE3D;
        d.Width = static_cast<UINT64>(size);
        d.Height = size;
        d.DepthOrArraySize = static_cast<UINT16>(size);
        d.MipLevels = 1;
        d.Format = DXGI_FORMAT_R32G32B32A32_FLOAT;
        d.SampleDesc.Count = 1;
        auto hp = CD3DX12_HEAP_PROPERTIES(D3D12_HEAP_TYPE_UPLOAD);
        if (SUCCEEDED(dev->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &d,
                                                   D3D12_RESOURCE_STATE_GENERIC_READ, nullptr,
                                                   IID_PPV_ARGS(&lutTex_)))) {
            if (SUCCEEDED(lutTex_->WriteToSubresource(0, nullptr, rgba.data(),
                                                      static_cast<UINT>(rowBytes), static_cast<UINT>(sliceBytes)))) {
                dev->CreateShaderResourceView(lutTex_, nullptr, SrvCpu(kSrvLut));
                lutSize_ = size;
            } else {
                ReleaseIf(lutTex_);
            }
        }
    }
    if (lutSize_ == 0 && white3d_) {
        // Keep a valid Texture3D bound when no LUT is loaded.
        dev->CreateShaderResourceView(white3d_, nullptr, SrvCpu(kSrvLut));
    }
    filter::detail::MarkLutClean();
    return true;
}

bool D3D12Renderer::EnsurePipeline(ID3D12Device* dev, DXGI_FORMAT fmt, UINT w, UINT h)
{
    if (ready_ && dev_ == dev && fmt_ == fmt && w_ == w && h_ == h)
        return true;
    // Never retry a configuration that already failed on every Present.
    if (failed_ && dev_ == dev && fmt_ == fmt && w_ == w && h_ == h)
        return false;
    DestroyAll();
    failed_ = false;
    dev_ = dev;
    dev_->AddRef();
    fmt_ = fmt;
    w_ = w;
    h_ = h;

    auto fail = [this](const char* what, long hr) {
        failed_ = true;
        logg::Write("D3D12 pipeline FAILED at %s (hr=0x%08lX fmt=%d %ux%u); camera filters stay off",
                    what, static_cast<unsigned long>(static_cast<unsigned>(hr)), static_cast<int>(fmt_), w_, h_);
        return false;
    };

    ID3DBlob* vsBlob = nullptr;
    if (!CompileShader(shaders::kVsSrc, "VSMain", "vs_5_0", &vsBlob))
        return fail("vertex shader compile", 0);

    // Root signature: CBV(b10) + three single-descriptor SRV tables
    // (t10, t11, t12) + static sampler(s10).
    //
    // The constant buffer register MUST match the shader. shaders_hlsl.cpp
    // declares `cbuffer CBFilters : register(b10)`, and the D3D11 renderer
    // binds it at slot 10 as well. Using b0 here made every
    // CreateGraphicsPipelineState fail (E_INVALIDARG), so EnsurePipeline
    // returned false, OnPresent retried it every frame, and each retry
    // recompiled all five shaders - that was the ~10 FPS report.
    //
    // One descriptor table per texture (instead of one 3-descriptor table)
    // lets each pass point tColor at the resource it actually needs (back
    // buffer, rt1, bloom0, bloom1) without rewriting descriptors that a
    // frame still in flight may be reading.
    D3D12_DESCRIPTOR_RANGE srvRanges[3] = {};
    for (int i = 0; i < 3; ++i) {
        srvRanges[i].RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
        srvRanges[i].NumDescriptors = 1;
        srvRanges[i].BaseShaderRegister = 10 + i;
        srvRanges[i].RegisterSpace = 0;
        srvRanges[i].OffsetInDescriptorsFromTableStart = D3D12_DESCRIPTOR_RANGE_OFFSET_APPEND;
    }

    D3D12_ROOT_PARAMETER params[4] = {};
    params[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_CBV;
    params[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
    params[0].Descriptor.RegisterSpace = 0;
    params[0].Descriptor.ShaderRegister = 10;
    for (int i = 0; i < 3; ++i) {
        params[1 + i].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
        params[1 + i].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
        params[1 + i].DescriptorTable.NumDescriptorRanges = 1;
        params[1 + i].DescriptorTable.pDescriptorRanges = &srvRanges[i];
    }

    D3D12_STATIC_SAMPLER_DESC sampler = {};
    sampler.Filter = D3D12_FILTER_MIN_MAG_MIP_LINEAR;
    sampler.AddressU = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
    sampler.AddressV = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
    sampler.AddressW = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
    sampler.ShaderRegister = 10;
    sampler.ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;

    D3D12_ROOT_SIGNATURE_DESC rsDesc = {};
    rsDesc.NumParameters = 4;
    rsDesc.pParameters = params;
    rsDesc.NumStaticSamplers = 1;
    rsDesc.pStaticSamplers = &sampler;
    rsDesc.Flags = D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT;

    ID3DBlob* rsBlob = nullptr;
    ID3DBlob* rsErr = nullptr;
    HRESULT rsHr = D3D12SerializeRootSignature(&rsDesc, D3D_ROOT_SIGNATURE_VERSION_1, &rsBlob, &rsErr);
    if (SUCCEEDED(rsHr))
        rsHr = dev->CreateRootSignature(0, rsBlob->GetBufferPointer(), rsBlob->GetBufferSize(), IID_PPV_ARGS(&rootSig_));
    if (FAILED(rsHr)) {
        if (rsErr)
            rsErr->Release();
        if (rsBlob)
            rsBlob->Release();
        vsBlob->Release();
        return fail("root signature", rsHr);
    }
    if (rsErr)
        rsErr->Release();
    rsBlob->Release();

    struct PsEntry {
        ID3D12PipelineState** out;
        const char* src;
    };
    PsEntry entries[] = {
        { &psoFinal_, shaders::kPsFinal },     { &psoBright_, shaders::kPsBright },
        { &psoBlurH_, shaders::kPsBlurH },     { &psoBlurV_, shaders::kPsBlurV },
        { &psoComposite_, shaders::kPsComposite },
    };
    for (auto& e : entries) {
        ID3DBlob* psBlob = nullptr;
        if (!CompileShader(e.src, "PSMain", "ps_5_0", &psBlob)) {
            vsBlob->Release();
            return fail("pixel shader compile", 0);
        }
        D3D12_GRAPHICS_PIPELINE_STATE_DESC d = {};
        d.pRootSignature = rootSig_;
        d.VS = { vsBlob->GetBufferPointer(), vsBlob->GetBufferSize() };
        d.PS = { psBlob->GetBufferPointer(), psBlob->GetBufferSize() };
        d.BlendState = CD3DX12_BLEND_DESC(D3D12_DEFAULT);
        d.SampleMask = UINT_MAX;
        d.RasterizerState = CD3DX12_RASTERIZER_DESC(D3D12_DEFAULT);
        d.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
        d.DepthStencilState.DepthEnable = FALSE;
        d.DepthStencilState.StencilEnable = FALSE;
        d.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
        d.NumRenderTargets = 1;
        d.RTVFormats[0] = fmt;
        d.SampleDesc.Count = 1;
        HRESULT psoHr = dev->CreateGraphicsPipelineState(&d, IID_PPV_ARGS(e.out));
        if (FAILED(psoHr)) {
            psBlob->Release();
            vsBlob->Release();
            return fail("pipeline state object", psoHr);
        }
        psBlob->Release();
    }
    vsBlob->Release();

    // Command machinery. We submit on the GAME's command queue (captured by
    // hooks), so ordering with the game's rendering is guaranteed and no
    // cross-queue corruption can happen. Each slot has its own allocator/list
    // and a fence value, so only a slot that is still in flight is waited on.
    for (int i = 0; i < kSlots; ++i) {
        HRESULT sh = dev->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&allocs_[i]));
        if (SUCCEEDED(sh))
            sh = dev->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, allocs_[i], nullptr,
                                        IID_PPV_ARGS(&lists_[i]));
        if (FAILED(sh))
            return fail("command list", sh);
        lists_[i]->Close();
        slotFence_[i] = 0;
    }
    slot_ = 0;
    HRESULT fh = dev->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&fence_));
    if (FAILED(fh))
        return fail("fence", fh);
    fenceEvent_ = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    fenceValue_ = 0;

    // Heaps
    D3D12_DESCRIPTOR_HEAP_DESC rtvDesc = {};
    rtvDesc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
    rtvDesc.NumDescriptors = 8;
    rtvDesc.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_NONE;
    HRESULT hh = dev->CreateDescriptorHeap(&rtvDesc, IID_PPV_ARGS(&rtvHeap_));
    if (FAILED(hh))
        return fail("RTV heap", hh);
    D3D12_DESCRIPTOR_HEAP_DESC srvDesc = {};
    srvDesc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
    srvDesc.NumDescriptors = 16;
    srvDesc.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
    hh = dev->CreateDescriptorHeap(&srvDesc, IID_PPV_ARGS(&srvHeap_));
    if (FAILED(hh))
        return fail("SRV heap", hh);
    rtvInc_ = dev->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
    srvInc_ = dev->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);

    // Descriptor layouts (see the constants in the class):
    //   SRV 0..3 back buffers, 4 rt1, 5 bloom0, 6 bloom1, 7 white 2D,
    //       8 LUT 3D (white 3D until a LUT is loaded), 9 CBV, 10..15 ImGui.
    //   RTV 0..3 back buffers, 4 rt1, 5 bloom0, 6 bloom1.
    srvHeap_->GetCPUDescriptorHandleForHeapStart(&srvCpuBase_);
    srvHeap_->GetGPUDescriptorHandleForHeapStart(&srvGpuBase_);
    rtvHeap_->GetCPUDescriptorHandleForHeapStart(&rtvCpuBase_);
    imguiSrvIndex_ = static_cast<int>(kSrvImGuiFirst);

    // Intermediate textures
    rt1_ = CreateRenderTarget(dev, w, h, fmt);
    bloom0_ = CreateRenderTarget(dev, w > 1 ? w / 2 : 1, h > 1 ? h / 2 : 1, fmt);
    bloom1_ = CreateRenderTarget(dev, w > 1 ? w / 2 : 1, h > 1 ? h / 2 : 1, fmt);
    if (!rt1_ || !bloom0_ || !bloom1_)
        return fail("intermediate textures", 0);
    dev->CreateShaderResourceView(rt1_, nullptr, SrvCpu(kSrvRt1));
    dev->CreateShaderResourceView(bloom0_, nullptr, SrvCpu(kSrvBloom0));
    dev->CreateShaderResourceView(bloom1_, nullptr, SrvCpu(kSrvBloom1));
    dev->CreateRenderTargetView(rt1_, nullptr, RtvCpu(kRtvRt1));
    dev->CreateRenderTargetView(bloom0_, nullptr, RtvCpu(kRtvBloom0));
    dev->CreateRenderTargetView(bloom1_, nullptr, RtvCpu(kRtvBloom1));

    // 1x1x1 3D dummy for tLut (declared Texture3D in the shader). It only has
    // to be a *valid 3D view*: it is never sampled (FLAG_LUT is set only when
    // a real LUT was loaded), and EnsureLut replaces the descriptor when one
    // is. A DEFAULT-heap texture avoids the upload-heap 3D restrictions that
    // made CreateCommittedResource return E_INVALIDARG.
    D3D12_RESOURCE_DESC w3 = {};
    w3.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE3D;
    w3.Width = w3.Height = w3.DepthOrArraySize = 1;
    w3.MipLevels = 1;
    w3.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    w3.SampleDesc.Count = 1;
    auto dhp = CD3DX12_HEAP_PROPERTIES(D3D12_HEAP_TYPE_DEFAULT);
    HRESULT wh = dev->CreateCommittedResource(&dhp, D3D12_HEAP_FLAG_NONE, &w3, D3D12_RESOURCE_STATE_COMMON,
                                              nullptr, IID_PPV_ARGS(&white3d_));
    if (FAILED(wh))
        return fail("white 3D dummy", wh);
    dev->CreateShaderResourceView(white3d_, nullptr, SrvCpu(kSrvLut));

    // Constant buffer (upload heap, persistently mapped). A root CBV must be
    // backed by at least 256 bytes: the GPU reads in 256-byte granules, and a
    // 128-byte buffer (the raw sizeof(CB)) can fault and remove the device.
    static constexpr UINT kCbBytes = 256;
    auto uhp = CD3DX12_HEAP_PROPERTIES(D3D12_HEAP_TYPE_UPLOAD);
    auto ubd = CD3DX12_RESOURCE_DESC::Buffer(kCbBytes);
    HRESULT ch = dev->CreateCommittedResource(&uhp, D3D12_HEAP_FLAG_NONE, &ubd,
                                              D3D12_RESOURCE_STATE_GENERIC_READ, nullptr,
                                              IID_PPV_ARGS(&cbUpload_));
    if (FAILED(ch))
        return fail("constant buffer", ch);
    if (FAILED(cbUpload_->Map(0, nullptr, reinterpret_cast<void**>(&cbMap_))))
        return fail("constant buffer map", 0);
    D3D12_CONSTANT_BUFFER_VIEW_DESC cbDesc = {};
    cbDesc.BufferLocation = cbUpload_->GetGPUVirtualAddress();
    cbDesc.SizeInBytes = kCbBytes;
    dev->CreateConstantBufferView(&cbDesc, SrvCpu(kSrvCb));

    EnsureLut(dev);
    ready_ = true;
    failed_ = false;
    logg::Write("D3D12 pipeline ready (fmt=%d %ux%u, %d command slots)", static_cast<int>(fmt_), w_, h_, kSlots);
    return true;
}

void D3D12Renderer::EnsureImGui(ID3D12Device* dev)
{
    if (imguiInited_)
        return;
    menu::MakeCurrent();
    ImGui_ImplDX12_InitInfo info;
    info.Device = dev;
    info.CommandQueue = queue_;
    info.NumFramesInFlight = 2;
    info.RTVFormat = fmt_;
    info.DSVFormat = DXGI_FORMAT_UNKNOWN;
    info.UserData = this;
    info.SrvDescriptorHeap = srvHeap_;
    info.SrvDescriptorAllocFn = &D3D12Renderer::SrvAlloc;
    info.SrvDescriptorFreeFn = &D3D12Renderer::SrvFree;
    if (ImGui_ImplDX12_Init(&info)) {
        imguiInited_ = true;
        menu::SetActiveBackend(RenderApi::D3D12);
        logg::Write("ImGui backend initialized (D3D12)");
    } else {
        logg::Write("ImGui_ImplDX12_Init FAILED");
    }
}

void D3D12Renderer::RecordPasses(ID3D12GraphicsCommandList* cl, ID3D12Resource* backbuffer, UINT bbIndex,
                                 UINT w, UINT h)
{
    // Fill the constant buffer (upload heap, no barrier needed).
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
    if (lutSize_ > 0)
        cb.flags |= shaders::FLAG_LUT;
    const bool bloomOn = g_settings.bloomEnabled && g_settings.bloomIntensity > 0.001f;
    if (bloomOn)
        cb.flags |= shaders::FLAG_BLOOM;
    if (fmt_ == DXGI_FORMAT_R10G10B10A2_UNORM) {
        cb.flags |= shaders::FLAG_HDR | shaders::FLAG_PQ; // HDR10 PQ
    } else if (fmt_ == DXGI_FORMAT_R16G16B16A16_FLOAT) {
        cb.flags |= shaders::FLAG_HDR | shaders::FLAG_SCRGB; // linear HDR
    } else if (g_settings.srgbInput &&
               (fmt_ == DXGI_FORMAT_R8G8B8A8_UNORM || fmt_ == DXGI_FORMAT_B8G8R8A8_UNORM)) {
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
    cb.lutSize = static_cast<float>(lutSize_ > 0 ? lutSize_ : 1);
    cb.tsX = w > 0 ? 1.0f / static_cast<float>(w) : 0.0f;
    cb.tsY = h > 0 ? 1.0f / static_cast<float>(h) : 0.0f;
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
    memcpy(cbMap_, &cb, sizeof(cb));

    const UINT hw = w > 1 ? w / 2 : 1;
    const UINT hh = h > 1 ? h / 2 : 1;
    D3D12_VIEWPORT fullVp = { 0.0f, 0.0f, static_cast<float>(w), static_cast<float>(h), 0.0f, 1.0f };
    D3D12_VIEWPORT halfVp = { 0.0f, 0.0f, static_cast<float>(hw), static_cast<float>(hh), 0.0f, 1.0f };
    D3D12_RECT fullSc = { 0, 0, static_cast<LONG>(w), static_cast<LONG>(h) };
    D3D12_RECT halfSc = { 0, 0, static_cast<LONG>(hw), static_cast<LONG>(hh) };

    // Back buffer: PRESENT -> SRV
    auto b0 = CD3DX12_RESOURCE_BARRIER::Transition(backbuffer, D3D12_RESOURCE_STATE_PRESENT,
                                                   D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
    cl->ResourceBarrier(1, &b0);

    ID3D12DescriptorHeap* heaps[] = { srvHeap_ };
    cl->SetDescriptorHeaps(1, heaps);
    cl->SetGraphicsRootSignature(rootSig_);
    cl->SetGraphicsRootConstantBufferView(0, cbUpload_->GetGPUVirtualAddress());
    // t11 (LUT) and t12 (bloom) are constant for the whole frame; only t10
    // (the colour source) changes between passes. tBloom is only read when
    // FLAG_BLOOM is set, and then bloom0_ holds the blurred result.
    cl->SetGraphicsRootDescriptorTable(2, SrvGpu(kSrvLut));
    cl->SetGraphicsRootDescriptorTable(3, SrvGpu(kSrvBloom0));
    cl->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);

    // Pass 1: grade -> rt1 (reads the current back buffer)
    cl->SetGraphicsRootDescriptorTable(1, SrvGpu(bbIndex));
    D3D12_CPU_DESCRIPTOR_HANDLE hRt1 = RtvCpu(kRtvRt1);
    cl->OMSetRenderTargets(1, &hRt1, FALSE, nullptr);
    cl->RSSetViewports(1, &fullVp);
    cl->RSSetScissorRects(1, &fullSc);
    cl->SetPipelineState(psoFinal_);
    cl->DrawInstanced(3, 1, 0, 0);

    // rt1: RT -> SRV
    auto b1 = CD3DX12_RESOURCE_BARRIER::Transition(rt1_, D3D12_RESOURCE_STATE_RENDER_TARGET,
                                                   D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
    cl->ResourceBarrier(1, &b1);

    if (bloomOn) {
        // Pass 2: brightpass rt1 -> bloom0
        cl->SetGraphicsRootDescriptorTable(1, SrvGpu(kSrvRt1));
        D3D12_CPU_DESCRIPTOR_HANDLE hBloom0 = RtvCpu(kRtvBloom0);
        cl->OMSetRenderTargets(1, &hBloom0, FALSE, nullptr);
        cl->RSSetViewports(1, &halfVp);
        cl->RSSetScissorRects(1, &halfSc);
        cl->SetPipelineState(psoBright_);
        cl->DrawInstanced(3, 1, 0, 0);

        // Pass 3: blurH bloom0 -> bloom1
        auto b2 = CD3DX12_RESOURCE_BARRIER::Transition(bloom0_, D3D12_RESOURCE_STATE_RENDER_TARGET,
                                                       D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
        cl->ResourceBarrier(1, &b2);
        cl->SetGraphicsRootDescriptorTable(1, SrvGpu(kSrvBloom0));
        D3D12_CPU_DESCRIPTOR_HANDLE hBloom1 = RtvCpu(kRtvBloom1);
        cl->OMSetRenderTargets(1, &hBloom1, FALSE, nullptr);
        cl->SetPipelineState(psoBlurH_);
        cl->DrawInstanced(3, 1, 0, 0);

        // Pass 4: blurV bloom1 -> bloom0
        auto b3 = CD3DX12_RESOURCE_BARRIER::Transition(bloom1_, D3D12_RESOURCE_STATE_RENDER_TARGET,
                                                       D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
        auto b4 = CD3DX12_RESOURCE_BARRIER::Transition(bloom0_, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,
                                                       D3D12_RESOURCE_STATE_RENDER_TARGET);
        D3D12_RESOURCE_BARRIER barriers34[] = { b3, b4 };
        cl->ResourceBarrier(2, barriers34);
        cl->SetGraphicsRootDescriptorTable(1, SrvGpu(kSrvBloom1));
        D3D12_CPU_DESCRIPTOR_HANDLE hBloom0b = RtvCpu(kRtvBloom0);
        cl->OMSetRenderTargets(1, &hBloom0b, FALSE, nullptr);
        cl->SetPipelineState(psoBlurV_);
        cl->DrawInstanced(3, 1, 0, 0);

        // bloom0: RT -> SRV for the composite
        auto b5 = CD3DX12_RESOURCE_BARRIER::Transition(bloom0_, D3D12_RESOURCE_STATE_RENDER_TARGET,
                                                       D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
        cl->ResourceBarrier(1, &b5);
    }

    // Pass 5: composite rt1 (+bloom) -> back buffer
    auto b6 = CD3DX12_RESOURCE_BARRIER::Transition(backbuffer, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,
                                                   D3D12_RESOURCE_STATE_RENDER_TARGET);
    cl->ResourceBarrier(1, &b6);
    cl->SetGraphicsRootDescriptorTable(1, SrvGpu(kSrvRt1));
    D3D12_CPU_DESCRIPTOR_HANDLE hBb = RtvCpu(bbIndex);
    cl->OMSetRenderTargets(1, &hBb, FALSE, nullptr);
    cl->RSSetViewports(1, &fullVp);
    cl->RSSetScissorRects(1, &fullSc);
    cl->SetPipelineState(psoComposite_);
    cl->DrawInstanced(3, 1, 0, 0);
    // Normalize intermediate states for the next frame.
    auto b7 = CD3DX12_RESOURCE_BARRIER::Transition(rt1_, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,
                                                   D3D12_RESOURCE_STATE_RENDER_TARGET);
    cl->ResourceBarrier(1, &b7);
    if (bloomOn) {
        auto b8 = CD3DX12_RESOURCE_BARRIER::Transition(bloom0_, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,
                                                       D3D12_RESOURCE_STATE_RENDER_TARGET);
        auto b9 = CD3DX12_RESOURCE_BARRIER::Transition(bloom1_, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,
                                                       D3D12_RESOURCE_STATE_RENDER_TARGET);
        D3D12_RESOURCE_BARRIER barriers89[] = { b8, b9 };
        cl->ResourceBarrier(2, barriers89);
    }
}

void D3D12Renderer::OnResize(IDXGISwapChain*)
{
    // ResizeBuffers invalidates every back buffer; wait for our in-flight
    // submissions before dropping the descriptors/resources that reference them.
    std::lock_guard<std::mutex> lk(g_mutex);
    if (fence_ && fenceValue_) {
        fence_->SetEventOnCompletion(fenceValue_, fenceEvent_);
        WaitForSingleObject(fenceEvent_, INFINITE);
    }
    for (int i = 0; i < kSlots; ++i)
        slotFence_[i] = 0;
    DestroyAll();
    failed_ = false;
}

void D3D12Renderer::OnPresent(IDXGISwapChain* swapChain)
{
    std::lock_guard<std::mutex> lk(g_mutex);
    if (!swapChain)
        return;

    // Each swap chain may present on its own queue (OptiScaler FG creates a
    // secondary swap chain with a dedicated DIRECT queue). Submit there, not on
    // the primary queue, or the device is removed on the first FG frame.
    ID3D12CommandQueue* queue = hooks::D3D12QueueForSwapChain(swapChain);
    if (!queue) {
        static bool logged = false;
        if (!logged) {
            logged = true;
            logg::Write("D3D12 renderer: no game command queue captured yet, skipping");
        }
        return;
    }

    // The back buffer and the command list must belong to the same D3D12
    // device as the queue we are about to submit on. Another plugin's queue
    // (dlssnr / frame gen) uses a different device; submitting there removes
    // the device. Refuse instead of crashing.
    ID3D12Device* dev = nullptr;
    if (FAILED(swapChain->GetDevice(__uuidof(ID3D12Device), reinterpret_cast<void**>(&dev))) || !dev) {
        static bool logged = false;
        if (!logged) {
            logged = true;
            logg::Write("D3D12 renderer: could not get the swap chain's device, skipping");
        }
        return;
    }
    ID3D12Device* qdev = nullptr;
    const bool sameDevice =
        SUCCEEDED(queue->GetDevice(__uuidof(ID3D12Device), reinterpret_cast<void**>(&qdev))) && qdev == dev;
    if (qdev)
        qdev->Release();
    if (!sameDevice) {
        static bool logged = false;
        if (!logged) {
            logged = true;
            logg::Write("D3D12 renderer: captured queue (%p) is on a different device than the swap chain; "
                        "skipping the filter instead of removing the device",
                        queue);
        }
        dev->Release();
        return;
    }
    // dev has one reference for this call; EnsurePipeline keeps its own.
    queue_ = queue;
    peakNits_ = g_settings.hdrPeakNits > 0.0f ? g_settings.hdrPeakNits : hooks::QueryDisplayPeakNits(swapChain);

    // A flip-model swap chain rotates between 2-4 back buffers. Filtering
    // buffer 0 unconditionally both displayed the wrong image and overwrote a
    // descriptor the GPU could still be reading; ask DXGI which buffer the
    // application just rendered into.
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

    ID3D12Resource* bb = nullptr;
    if (FAILED(swapChain->GetBuffer(bbIndex, __uuidof(ID3D12Resource), reinterpret_cast<void**>(&bb))) || !bb) {
        dev->Release();
        return;
    }
    D3D12_RESOURCE_DESC bd = {};
    bb->GetDesc(&bd);

    // Frame-generation safety net: a repeat present of the same back buffer
    // within 1 ms is a duplicate, not a new game frame.
    if (g_settings.fgDedup) {
        FILETIME ft = {};
        GetSystemTimePreciseAsFileTime(&ft);
        const unsigned long long now =
            (static_cast<unsigned long long>(ft.dwHighDateTime) << 32) | ft.dwLowDateTime;
        if (bbIndex == lastBbIndex_ && now - lastPresentTime_ < 10000ULL) {
            bb->Release();
            return;
        }
        lastPresentTime_ = now;
        lastBbIndex_ = bbIndex;
    }

    if (!EnsurePipeline(dev, bd.Format, static_cast<UINT>(bd.Width), bd.Height)) {
        dev->Release();
        bb->Release();
        return;
    }
    dev->Release(); // the pipeline keeps its own reference
    dev = nullptr;

    // Descriptors are per back-buffer index and only written when the resource
    // actually changes (resize), never for a descriptor an in-flight frame uses.
    if (bbRes_[bbIndex] != bb) {
        dev_->CreateRenderTargetView(bb, nullptr, RtvCpu(bbIndex));
        dev_->CreateShaderResourceView(bb, nullptr, SrvCpu(bbIndex));
        bbRes_[bbIndex] = bb;
    }

    const bool wantFilter = g_settings.enabled;
    const bool wantMenu = menu::IsOpen();
    if (!wantFilter && !wantMenu) {
        bb->Release();
        return; // nothing to draw: leave the frame completely untouched
    }

    // Pick the next slot. Only wait if that slot's submission from kSlots
    // presents ago is still in flight; otherwise the CPU runs ahead.
    const int slot = slot_++ % kSlots;
    ID3D12CommandAllocator* alloc = allocs_[slot];
    ID3D12GraphicsCommandList* list = lists_[slot];
    if (slotFence_[slot] && fence_->GetCompletedValue() < slotFence_[slot]) {
        fence_->SetEventOnCompletion(slotFence_[slot], fenceEvent_);
        WaitForSingleObject(fenceEvent_, INFINITE);
    }

    if (FAILED(alloc->Reset()) || FAILED(list->Reset(alloc, nullptr))) {
        bb->Release();
        return;
    }

    bool drew = false;
    if (wantFilter) {
        if (!g_guardArmed) {
            settings::SetInt("FilterGuard", 1);
            g_guardArmed = true;
        }
        RecordPasses(list, bb, bbIndex, static_cast<UINT>(bd.Width), bd.Height); // ends with back buffer in RT state
        drew = true;
    }

    if (wantMenu) {
        // OptiScaler owns its own ImGui context on this thread. Switch to ours
        // for the duration of our frame and restore theirs afterwards.
        ImGuiContext* prevCtx = ImGui::GetCurrentContext();
        menu::MakeCurrent();
        EnsureImGui(dev_);
        if (imguiInited_) {
            if (!drew) {
                // Make the back buffer renderable for ImGui.
                auto b0 = CD3DX12_RESOURCE_BARRIER::Transition(bb, D3D12_RESOURCE_STATE_PRESENT,
                                                               D3D12_RESOURCE_STATE_RENDER_TARGET);
                list->ResourceBarrier(1, &b0);
                drew = true;
            }
            menu::NewFrame();
            ImGui_ImplDX12_RenderDrawData(ImGui::GetDrawData(), list);
        }
        ImGui::SetCurrentContext(prevCtx);
    }

    if (drew) {
        // Restore the back buffer to PRESENT for the real Present call.
        auto bf = CD3DX12_RESOURCE_BARRIER::Transition(bb, D3D12_RESOURCE_STATE_RENDER_TARGET,
                                                       D3D12_RESOURCE_STATE_PRESENT);
        list->ResourceBarrier(1, &bf);
    }

    list->Close();
    ID3D12CommandList* lists[] = { list };
    queue_->ExecuteCommandLists(1, lists);
    queue_->Signal(fence_, ++fenceValue_);
    slotFence_[slot] = fenceValue_;
    bb->Release();

    if (!g_guardStable && ++g_guardFrames >= 300) {
        g_guardStable = true;
        settings::SetInt("FilterGuard", 0);
        logg::Write("D3D12 filter stable after %u frames; crash guard cleared", g_guardFrames);
    }

    // Lightweight diagnostics: an initial 10 FPS report turned out to be a
    // per-frame pipeline rebuild, which is now logged at creation time. This
    // line lets a future report show the actual present rate.
    static ULONGLONG windowStart = 0;
    static unsigned windowFrames = 0;
    ++windowFrames;
    const ULONGLONG nowTick = GetTickCount64();
    if (windowStart == 0) {
        windowStart = nowTick;
    } else if (nowTick - windowStart >= 10000) {
        logg::Write("D3D12 filter: %u presents in %llu ms", windowFrames,
                    static_cast<unsigned long long>(nowTick - windowStart));
        windowStart = nowTick;
        windowFrames = 0;
    }
}

} // namespace

Renderer* CreateD3D12Renderer(IDXGISwapChain* swapChain, ID3D12Device*)
{
    return new D3D12Renderer();
}

} // namespace render
} // namespace cfx
