// CameraFilters - D3D12 renderer (v4.1.0).
//
// The filter passes are recorded into our own command list and submitted on
// the game's command queue (captured by the ExecuteCommandLists hook) right
// before the original Present, so ordering with the game's work is guaranteed
// by the queue itself. A fence serializes allocator reuse.
//
// v4.1.0 changes:
//  * Split render sets: a same-format merged single-pass set (rt1A + variant
//    PSOs) and a two-pass set (rt1B FP16 + bloom) are kept side by side, so
//    toggling bloom/HDR options no longer rebuilds the whole pipeline or waits
//    for the GPU to idle.
//  * Bloom targets are allocated on demand, sized by BloomDownscale (1/2, 1/4
//    or 1/8) and released again after ~8 s unused.
//  * Histogram sampling renders a 64x64 R32F luminance grid on the GPU and
//    reads back 16 KiB asynchronously (no full-frame copy, no blocking wait).
//  * Lightweight final-pass shader variants (Color / Color+LUT / Detail / HDR).
//  * Per-stage GPU timestamps and CPU submit timing feed the monitor panel.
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
#include <algorithm>
#include <cstring>
#include <mutex>
#include <string>
#include <vector>

#include "texture_clone.h"
#include "clone_transfer.h"
#include <new>
#include "imgui.h"
#include "backends/imgui_impl_dx12.h"

#include "filter.h"
#include "depth_capture.h"
#include "game_hdr.h"
#include "game_hdr_d3d12.h"
#include "dx11_events.h"
#include "resource_upgrade.h"
#include "histogram.h"
#include "hooks.h"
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
    return shader_cache::Compile(src, entry, profile, out);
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

uint64_t FormatBytesPerPixel(DXGI_FORMAT fmt)
{
    switch (fmt) {
    case DXGI_FORMAT_R16G16B16A16_FLOAT:
        return 8;
    case DXGI_FORMAT_R11G11B10_FLOAT:
    case DXGI_FORMAT_R32_FLOAT:
    case DXGI_FORMAT_R10G10B10A2_UNORM:
    case DXGI_FORMAT_R8G8B8A8_UNORM:
    case DXGI_FORMAT_B8G8R8A8_UNORM:
        return 4;
    default:
        return 4;
    }
}

uint64_t TextureBytes(const D3D12_RESOURCE_DESC& d)
{
    if (d.Dimension == D3D12_RESOURCE_DIMENSION_TEXTURE3D)
        return static_cast<uint64_t>(d.Width) * d.Height * d.DepthOrArraySize * FormatBytesPerPixel(d.Format);
    return static_cast<uint64_t>(d.Width) * d.Height * FormatBytesPerPixel(d.Format);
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
            // No game-declared colour space: DXGI's default for a 10-bit swap
            // chain is G22 SDR. Never infer PQ from the HDR desktop.
            f.isPq = false;
        }
        // Advanced input override, for a PQ game whose declaration we missed.
        if (g_settings.hdrContainer == 1)
            f.isPq = true;
        else if (g_settings.hdrContainer == 2)
            f.isPq = false;
    } else if (fmt == DXGI_FORMAT_R16G16B16A16_FLOAT) {
        f.isScRgb = true;
    } else if (fmt == DXGI_FORMAT_R8G8B8A8_UNORM || fmt == DXGI_FORMAT_B8G8R8A8_UNORM) {
        f.isSrgbUnorm = true;
    }
    f.allowMerged = true; // single-pass path is implemented on D3D12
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

// CameraFilters' own renderer must not be rewritten by the UE Extended resource
// rules: its PSO RTV formats, render targets and views have to keep the exact
// formats it designed around. Every renderer entry point that touches the D3D12
// device runs with the resource-upgrade thread bypass set.
class ResourceBypassScope {
public:
    ResourceBypassScope() : prev_(resource_upgrade::ThreadBypass()) { resource_upgrade::SetThreadBypass(true); }
    ~ResourceBypassScope() { resource_upgrade::SetThreadBypass(prev_); }
    ResourceBypassScope(const ResourceBypassScope&) = delete;
    ResourceBypassScope& operator=(const ResourceBypassScope&) = delete;

private:
    bool prev_;
};

class D3D12Renderer final : public Renderer {
public:
    D3D12Renderer() { api = RenderApi::D3D12; }
    ~D3D12Renderer() override
    {
        WaitGpuIdle();
        DestroyAll();
    }

    void OnPresent(IDXGISwapChain* swapChain) override;
    void OnPreResize(IDXGISwapChain* swapChain) override;
    void OnResize(IDXGISwapChain* swapChain) override;

private:
    static constexpr int kSlots = 4;
    static constexpr int kMaxBuffers = 16;
    static constexpr int kLumaGrid = luminance_readback::kLumaGrid;

    // Descriptor heap layout (v4.1.0):
    // SRV: 0..15 back buffers, 16 rt1A (merged), 17 rt1B (two-pass),
    //      18 bloom0, 19 bloom1, 20 LUT 3D, 21..24 per-slot depth, 25.. ImGui.
    // RTV: 0..15 back buffers, 16 rt1A, 17 rt1B, 18 bloom0, 19 bloom1,
    //      20 luminance grid.
    static constexpr UINT kSrvRt1A = 16;
    static constexpr UINT kSrvRt1B = 17;
    static constexpr UINT kSrvBloom0 = 18;
    static constexpr UINT kSrvBloom1 = 19;
    static constexpr UINT kSrvLut = 20;
    static constexpr UINT kSrvDepthFirst = 21;
    static constexpr UINT kSrvImGuiFirst = kSrvDepthFirst + kSlots;
    static constexpr UINT kSrvImGuiEnd = kSrvImGuiFirst + 28;
    static constexpr UINT kSrvRealFirst = kSrvImGuiEnd; // UE proxy: SRVs of the real back buffer (output luma/readback)
    static constexpr UINT kSrvCoverage = kSrvRealFirst + kMaxBuffers;
    static constexpr UINT kSrvHeapSize = kSrvCoverage + kSlots;
    static constexpr UINT kRtvRt1A = 16;
    static constexpr UINT kRtvRt1B = 17;
    static constexpr UINT kRtvBloom0 = 18;
    static constexpr UINT kRtvBloom1 = 19;
    static constexpr UINT kRtvLuma = 20;
    static constexpr UINT kRtvHeapSize = 21;

    static constexpr UINT kCbSliceBytes = 512;
    static constexpr UINT kCbSlicesPerSlot = 3; // 0 full, 1 bloom, 2 luma
    static constexpr UINT kTsPerSlot = 7; // 5/6 bracket UE replay.       // start, after pass1, after bloom, after composite/copy, end

    bool EnsurePipeline(ID3D12Device* dev, DXGI_FORMAT fmt, UINT w, UINT h, const Settings& frameSettings);
    bool EnsureMergedTarget(ID3D12Device* dev);
    bool EnsureTwoPassTarget(ID3D12Device* dev);
    bool EnsureBloomTargets(ID3D12Device* dev, UINT w, UINT h, const Settings& s);
    void ReleaseBloomIfIdle(ULONGLONG nowMs);
    void MaybeRefreshLut(ID3D12Device* dev, ID3D12GraphicsCommandList* cl, int slot);
    void RecordPasses(ID3D12GraphicsCommandList* cl, IDXGISwapChain* swapChain, ID3D12Resource* backbuffer,
                      UINT bbIndex, int slot, UINT w, UINT h, const Settings& frameSettings, bool filterPass,
                      int lumaCapture, bool lumaExposure, bool timing, ID3D12Resource* inputBb);
    void RecordLumaPass(ID3D12GraphicsCommandList* cl, UINT sourceSrvIndex, D3D12_GPU_VIRTUAL_ADDRESS cbLumaGpu,
                        bool exposureInput);
    void EnsureImGui(ID3D12Device* dev);
    void WaitGpuIdle();
    void DestroyAll();
    void TrackVram(int64_t delta)
    {
        vramBytes_ = static_cast<uint64_t>(static_cast<int64_t>(vramBytes_) + delta);
    }

    ID3D12Device* dev_ = nullptr;
    ID3D12Device* presentDev_ = nullptr;
    ID3D12CommandQueue* queue_ = nullptr;
    ID3D12CommandAllocator* allocs_[kSlots] = {};
    ID3D12GraphicsCommandList* lists_[kSlots] = {};
    ID3D12Resource* lutStaging_[kSlots] = {};
    UINT64 slotFence_[kSlots] = {};
    int slot_ = 0;
    ID3D12Fence* fence_ = nullptr;
    HANDLE fenceEvent_ = nullptr;
    UINT64 fenceValue_ = 0;

    // GPU timestamps: kTsPerSlot per command slot.
    ID3D12QueryHeap* timestampHeap_ = nullptr;
    ID3D12Resource* timestampReadback_ = nullptr;
    UINT64 timestampFreq_ = 0;
    bool timestampPending_[kSlots] = {};
    UINT captureEnd_[kSlots] = {};
    bool replayWork_[kSlots] = {};
    float windowMs_[512]={};
    int windowCount_=0;

    ID3D12RootSignature* rootSig_ = nullptr;
    // Merged single-pass set (rt1A, swap-chain format): full + 4 variants.
    ID3D12PipelineState* psoFinalMerged_[static_cast<int>(shaders::ShaderVariant::Count)] = {};
    // Two-pass set: rt1B/bloom in internalFmt_, composite to swap-chain fmt.
    ID3D12PipelineState* psoFinalTwoPass_ = nullptr;
    ID3D12PipelineState* psoBright_ = nullptr;
    ID3D12PipelineState* psoBlurH_ = nullptr;
    ID3D12PipelineState* psoBlurV_ = nullptr;
    ID3D12PipelineState* psoBrightCompact_ = nullptr;
    ID3D12PipelineState* psoBlurHCompact_ = nullptr;
    ID3D12PipelineState* psoBlurVCompact_ = nullptr;
    ID3D12PipelineState* psoComposite_ = nullptr;
    ID3D12PipelineState* psoLuma_ = nullptr;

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
    D3D12_CPU_DESCRIPTOR_HANDLE DepthSrvCpu(UINT slot) const { return SrvCpu(kSrvDepthFirst + slot); }
    D3D12_GPU_DESCRIPTOR_HANDLE DepthSrvGpu(UINT slot) const { return SrvGpu(kSrvDepthFirst + slot); }
    D3D12_CPU_DESCRIPTOR_HANDLE RtvCpu(UINT i) const
    {
        D3D12_CPU_DESCRIPTOR_HANDLE h = rtvCpuBase_;
        h.ptr += static_cast<UINT64>(i) * rtvInc_;
        return h;
    }

    // 64x64 R32F luminance reduction + 16 KiB readback (non-blocking).
    ID3D12Resource* lumaTex_ = nullptr;
    ID3D12Resource* histReadback_ = nullptr;
    bool histPending_ = false;
    bool histCopyQueued_ = false;
    bool histForExposure_ = false;
    bool exposureActive_ = false;
    bool discardExposure_ = false;
    UINT64 histFenceValue_ = 0;
    unsigned long long lastLumSampleMs_ = 0;
    unsigned histSampleSerial_ = 0;

    ID3D12Resource* rt1A_ = nullptr;
    ID3D12Resource* rt1B_ = nullptr;
    ID3D12Resource* bloom_[2] = {};
    UINT bloomW_ = 0;
    UINT bloomH_ = 0;
    DXGI_FORMAT bloomFmt_ = DXGI_FORMAT_UNKNOWN;
    bool bloomAllocated_ = false;
    bool bloomUsedLastFrame_ = false;
    ULONGLONG bloomLastUseMs_ = 0;
    UINT64 bloomLastUseFence_ = 0;

    ID3D12Resource* white3d_ = nullptr; // 1x1x1 3D dummy for tLut
    ID3D12Resource* depthDummy_ = nullptr;
    ID3D12Resource* depthRes_[kSlots] = {};
    cfx::depth::Info depthInfo_[kSlots] = {};
    D3D12_RESOURCE_STATES depthState_[kSlots] = {};
    ID3D12Resource* lutTex_ = nullptr;
    uint64_t lutTexBytes_ = 0;
    ID3D12Resource* cbUpload_ = nullptr;
    uint8_t* cbMap_ = nullptr;
    D3D12_GPU_VIRTUAL_ADDRESS cbGpuBase_ = 0;

    ID3D12Resource* bbRes_[kMaxBuffers] = {};
    ID3D12Resource* bbSrvRes_[kMaxBuffers] = {}; // resource the input SRV at bbIndex currently views
    UINT64 srvHeapGeneration_ = 0;
    bool depthWasConsumer_ = false;
    UINT64 bbDescriptorGeneration_[kMaxBuffers] = {};
    UINT w_ = 0;
    UINT h_ = 0;
    DXGI_FORMAT fmt_ = DXGI_FORMAT_UNKNOWN;
    DXGI_FORMAT internalFmt_ = DXGI_FORMAT_UNKNOWN;
    unsigned shaderGen_ = 0;
    int lutSize_ = 0;
    uint64_t lutGen_ = 0;
    float peakNits_ = 1000.0f;
    unsigned long long lastPresentTime_ = 0;
    UINT lastBbIndex_ = ~0u;
    IDXGISwapChain* lastFgChain_ = nullptr;
    bool outputPq_ = false;
    bool outputColorSpaceInit_ = false;
    int colorSpaceTick_ = 0;
    unsigned frame_ = 0;
    bool imguiInited_ = false;
    bool ready_ = false;
    bool failed_ = false;
    bool fp16SupportChecked_ = false;
    bool fp16Supported_ = false;
    ID3D12Device* fp16SupportDevice_ = nullptr;
    bool r11Checked_ = false;
    bool r11Supported_ = false;
    ID3D12Device* r11Device_ = nullptr;
    bool bloomWasAllocatedState_ = false;
    UINT imguiSrvIndex_ = kSrvImGuiFirst;
    std::vector<UINT> imguiSrvFree_;
    uint64_t vramBytes_ = 0;
    HWND cachedWindow_ = nullptr;
    ULONGLONG lastWindowCheck_ = 0;
    bool windowMinimized_ = false;
    bool bloomUsedThisFrame_ = false;
    const char* lastPath_ = "";
    const char* lastVariant_ = "";
    int lastPasses_ = 0;
    int lastCopies_ = 0;

    static void SrvAlloc(ImGui_ImplDX12_InitInfo* info, D3D12_CPU_DESCRIPTOR_HANDLE* cpu, D3D12_GPU_DESCRIPTOR_HANDLE* gpu)
    {
        D3D12Renderer* self = static_cast<D3D12Renderer*>(info->UserData);
        *cpu = {};
        *gpu = {};
        if (!self || !self->srvHeap_)
            return;
        UINT i = 0;
        if (!self->imguiSrvFree_.empty()) {
            i = self->imguiSrvFree_.back();
            self->imguiSrvFree_.pop_back();
        } else if (self->imguiSrvIndex_ < kSrvImGuiEnd) {
            i = self->imguiSrvIndex_++;
        } else {
            return;
        }
        *cpu = self->SrvCpu(i);
        *gpu = self->SrvGpu(i);
    }
    static void ShutdownImGuiCb(void* p)
    {
        if (p)
            static_cast<D3D12Renderer*>(p)->ShutdownImGui();
    }
    void ShutdownImGui();
    static void SrvFree(ImGui_ImplDX12_InitInfo* info, D3D12_CPU_DESCRIPTOR_HANDLE cpu, D3D12_GPU_DESCRIPTOR_HANDLE)
    {
        D3D12Renderer* self = static_cast<D3D12Renderer*>(info->UserData);
        if (!self || !self->srvHeap_ || !self->srvInc_ || cpu.ptr < self->srvCpuBase_.ptr)
            return;
        const UINT64 offset = cpu.ptr - self->srvCpuBase_.ptr;
        if (offset % self->srvInc_ != 0)
            return;
        const UINT idx = static_cast<UINT>(offset / self->srvInc_);
        if (idx >= kSrvImGuiFirst && idx < kSrvImGuiEnd)
            self->imguiSrvFree_.push_back(idx);
    }
};

// Recheck completion even when an event is stale. If registration fails,
// poll only on this exceptional path, never reuse a busy command allocator.
static void WaitForSubmission(ID3D12Fence* fence, UINT64 target, HANDLE event)
{
    if (!target || !fence || fence->GetCompletedValue()>=target) return;
    if (event && SUCCEEDED(fence->SetEventOnCompletion(target,event))) {
        while (fence->GetCompletedValue()<target && WaitForSingleObject(event,100)==WAIT_TIMEOUT) {}
    }
    while (fence->GetCompletedValue()<target) Sleep(1);
}

void D3D12Renderer::WaitGpuIdle()
{
    WaitForSubmission(fence_,fenceValue_,fenceEvent_);
}

void D3D12Renderer::ShutdownImGui()
{
    std::lock_guard<std::recursive_mutex> lk(g_mutex);
    if (!imguiInited_)
        return;
    WaitGpuIdle();
    ImGuiContext* prevCtx = ImGui::GetCurrentContext();
    menu::MakeCurrent();
    ImGui_ImplDX12_Shutdown();
    ImGui::SetCurrentContext(prevCtx);
    imguiInited_ = false;
    imguiSrvIndex_ = kSrvImGuiFirst;
    imguiSrvFree_.clear();
    menu::ReleaseRendererBackend(this);
}

void D3D12Renderer::DestroyAll()
{
    ShutdownImGui();
    if (cbMap_) {
        cbUpload_->Unmap(0, nullptr);
        cbMap_ = nullptr;
    }
    cbGpuBase_ = 0;
    ReleaseIf(cbUpload_);
    ReleaseIf(lutTex_);
    lutTexBytes_ = 0;
    lutSize_ = 0;
    lutGen_ = 0;
    ReleaseIf(histReadback_);
    ReleaseIf(lumaTex_);
    histPending_ = false;
    histCopyQueued_ = false;
    histFenceValue_ = 0;
    lastLumSampleMs_ = 0;
    ReleaseIf(white3d_);
    ReleaseIf(depthDummy_);
    for (int i = 0; i < kSlots; ++i) {
        ReleaseIf(depthRes_[i]);
        depthInfo_[i] = cfx::depth::Info{};
        depthState_[i] = static_cast<D3D12_RESOURCE_STATES>(0);
    }
    ReleaseIf(bloom_[1]);
    ReleaseIf(bloom_[0]);
    bloomAllocated_ = false;
    bloomW_ = bloomH_ = 0;
    bloomFmt_ = DXGI_FORMAT_UNKNOWN;
    bloomLastUseMs_ = 0;
    bloomLastUseFence_ = 0;
    bloomUsedLastFrame_ = false;
    ReleaseIf(rt1B_);
    ReleaseIf(rt1A_);
    ReleaseIf(srvHeap_);
    ReleaseIf(rtvHeap_);
    for (auto& p : psoFinalMerged_)
        ReleaseIf(p);
    ReleaseIf(psoFinalTwoPass_);
    ReleaseIf(psoBright_);
    ReleaseIf(psoBlurH_);
    ReleaseIf(psoBlurV_);
    ReleaseIf(psoBrightCompact_);
    ReleaseIf(psoBlurHCompact_);
    ReleaseIf(psoBlurVCompact_);
    ReleaseIf(psoComposite_);
    ReleaseIf(psoLuma_);
    ReleaseIf(rootSig_);
    for (int i = 0; i < kSlots; ++i) {
        ReleaseIf(lutStaging_[i]);
        ReleaseIf(lists_[i]);
        ReleaseIf(allocs_[i]);
        slotFence_[i] = 0;
    }
    slot_ = 0;
    ReleaseIf(timestampReadback_);
    ReleaseIf(timestampHeap_);
    timestampFreq_ = 0;
    filter::SetGpuTimingMs(0.0f);
    for (int i = 0; i < kSlots; ++i)
        timestampPending_[i] = false;
    ReleaseIf(fence_);
    if (fenceEvent_) {
        CloseHandle(fenceEvent_);
        fenceEvent_ = nullptr;
    }
    ReleaseIf(dev_);
    ReleaseIf(presentDev_);
    for (int i = 0; i < kMaxBuffers; ++i) {
        ReleaseIf(bbRes_[i]);
        bbSrvRes_[i] = nullptr;
        bbDescriptorGeneration_[i] = 0;
    }
    vramBytes_ = 0;
    ready_ = false;
}

void D3D12Renderer::MaybeRefreshLut(ID3D12Device* dev, ID3D12GraphicsCommandList* cl, int slot)
{
    if (filter::detail::LutGeneration() == lutGen_)
        return;

    std::vector<float> data;
    int size = 0;
    uint64_t gen = 0;
    filter::detail::GetLutSnapshot(data, size, gen);

    // LUT changes are rare user actions (load/bake); waiting here is cheaper
    // than juggling in-flight descriptors.
    WaitGpuIdle();
    ReleaseIf(lutTex_);
    TrackVram(-static_cast<int64_t>(lutTexBytes_));
    lutTexBytes_ = 0;
    ReleaseIf(lutStaging_[slot]);
    lutSize_ = 0;

    if (size >= 2 && !data.empty()) {
        D3D12_RESOURCE_DESC d = {};
        d.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE3D;
        d.Width = static_cast<UINT64>(size);
        d.Height = static_cast<UINT>(size);
        d.DepthOrArraySize = static_cast<UINT16>(size);
        d.MipLevels = 1;
        d.Format = DXGI_FORMAT_R32G32B32A32_FLOAT;
        d.SampleDesc.Count = 1;

        D3D12_PLACED_SUBRESOURCE_FOOTPRINT fp = {};
        UINT numRows = 0;
        UINT64 rowBytes = 0;
        UINT64 totalBytes = 0;
        dev->GetCopyableFootprints(&d, 0, 1, 0, &fp, &numRows, &rowBytes, &totalBytes);

        auto dhp = CD3DX12_HEAP_PROPERTIES(D3D12_HEAP_TYPE_DEFAULT);
        auto uhp = CD3DX12_HEAP_PROPERTIES(D3D12_HEAP_TYPE_UPLOAD);
        auto sbd = CD3DX12_RESOURCE_DESC::Buffer(totalBytes);

        ID3D12Resource* tex = nullptr;
        ID3D12Resource* staging = nullptr;
        if (SUCCEEDED(dev->CreateCommittedResource(&dhp, D3D12_HEAP_FLAG_NONE, &d,
                                                   D3D12_RESOURCE_STATE_COPY_DEST, nullptr, IID_PPV_ARGS(&tex))) &&
            SUCCEEDED(dev->CreateCommittedResource(&uhp, D3D12_HEAP_FLAG_NONE, &sbd,
                                                   D3D12_RESOURCE_STATE_GENERIC_READ, nullptr,
                                                   IID_PPV_ARGS(&staging)))) {
            BYTE* mapped = nullptr;
            if (SUCCEEDED(staging->Map(0, nullptr, reinterpret_cast<void**>(&mapped))) && mapped) {
                const UINT64 slicePitch = static_cast<UINT64>(fp.Footprint.RowPitch) * fp.Footprint.Height;
                for (int z = 0; z < size; ++z) {
                    for (int y = 0; y < size; ++y) {
                        float* dstRow = reinterpret_cast<float*>(
                            mapped + fp.Offset + static_cast<UINT64>(z) * slicePitch +
                            static_cast<UINT64>(y) * fp.Footprint.RowPitch);
                        const size_t srcBase =
                            (static_cast<size_t>(z) * size * size + static_cast<size_t>(y) * size) * 3;
                        for (int x = 0; x < size; ++x) {
                            dstRow[x * 4 + 0] = data[srcBase + x * 3 + 0];
                            dstRow[x * 4 + 1] = data[srcBase + x * 3 + 1];
                            dstRow[x * 4 + 2] = data[srcBase + x * 3 + 2];
                            dstRow[x * 4 + 3] = 1.0f;
                        }
                    }
                }
                staging->Unmap(0, nullptr);

                D3D12_TEXTURE_COPY_LOCATION dstLoc = {};
                dstLoc.pResource = tex;
                dstLoc.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
                dstLoc.SubresourceIndex = 0;

                D3D12_TEXTURE_COPY_LOCATION srcLoc = {};
                srcLoc.pResource = staging;
                srcLoc.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
                srcLoc.PlacedFootprint = fp;

                cl->CopyTextureRegion(&dstLoc, 0, 0, 0, &srcLoc, nullptr);
                auto barrier = CD3DX12_RESOURCE_BARRIER::Transition(tex, D3D12_RESOURCE_STATE_COPY_DEST,
                                                                    D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
                cl->ResourceBarrier(1, &barrier);

                dev->CreateShaderResourceView(tex, nullptr, SrvCpu(kSrvLut));
                lutTex_ = tex;
                lutTexBytes_ = TextureBytes(d);
                TrackVram(static_cast<int64_t>(lutTexBytes_));
                lutStaging_[slot] = staging;
                lutSize_ = size;
                tex = nullptr;
                staging = nullptr;
            }
        }
        ReleaseIf(tex);
        ReleaseIf(staging);
    }

    if (lutSize_ == 0 && white3d_) {
        dev->CreateShaderResourceView(white3d_, nullptr, SrvCpu(kSrvLut));
    }
    lutGen_ = gen;
}

bool D3D12Renderer::EnsureMergedTarget(ID3D12Device* dev)
{
    if (rt1A_)
        return true;
    rt1A_ = CreateRenderTarget(dev, w_, h_, fmt_);
    if (!rt1A_)
        return false;
    dev->CreateShaderResourceView(rt1A_, nullptr, SrvCpu(kSrvRt1A));
    dev->CreateRenderTargetView(rt1A_, nullptr, RtvCpu(kRtvRt1A));
    D3D12_RESOURCE_DESC d = {};
    rt1A_->GetDesc(&d);
    TrackVram(static_cast<int64_t>(TextureBytes(d)));
    return true;
}

bool D3D12Renderer::EnsureTwoPassTarget(ID3D12Device* dev)
{
    if (rt1B_)
        return true;
    rt1B_ = CreateRenderTarget(dev, w_, h_, internalFmt_);
    if (!rt1B_)
        return false;
    dev->CreateShaderResourceView(rt1B_, nullptr, SrvCpu(kSrvRt1B));
    dev->CreateRenderTargetView(rt1B_, nullptr, RtvCpu(kRtvRt1B));
    D3D12_RESOURCE_DESC d = {};
    rt1B_->GetDesc(&d);
    TrackVram(static_cast<int64_t>(TextureBytes(d)));
    return true;
}

bool D3D12Renderer::EnsureBloomTargets(ID3D12Device* dev, UINT w, UINT h, const Settings& s)
{
    UINT bw = 1, bh = 1;
    shaders::ComputeBloomExtent(w, h, s.bloomDownscale, bw, bh);
    const bool compact = s.bloomCompact && internalFmt_ == DXGI_FORMAT_R16G16B16A16_FLOAT && r11Supported_;
    const DXGI_FORMAT bfmt = compact ? DXGI_FORMAT_R11G11B10_FLOAT : internalFmt_;
    if (bloomAllocated_ && bloomW_ == bw && bloomH_ == bh && bloomFmt_ == bfmt)
        return true;
    if (bloomAllocated_ || bloom_[0] || bloom_[1]) {
        // Changing bloom size/format: let in-flight frames finish before the
        // descriptors are rewritten.
        WaitGpuIdle();
        TrackVram(-static_cast<int64_t>(bloomW_) * bloomH_ * FormatBytesPerPixel(bloomFmt_) * 2);
        ReleaseIf(bloom_[1]);
        ReleaseIf(bloom_[0]);
        bloomAllocated_ = false;
        bloomW_ = bloomH_ = 0;
        bloomFmt_ = DXGI_FORMAT_UNKNOWN;
    }
    bloom_[0] = CreateRenderTarget(dev, bw, bh, bfmt);
    bloom_[1] = CreateRenderTarget(dev, bw, bh, bfmt);
    if (!bloom_[0] || !bloom_[1]) {
        ReleaseIf(bloom_[1]);
        ReleaseIf(bloom_[0]);
        return false;
    }
    dev->CreateShaderResourceView(bloom_[0], nullptr, SrvCpu(kSrvBloom0));
    dev->CreateShaderResourceView(bloom_[1], nullptr, SrvCpu(kSrvBloom1));
    dev->CreateRenderTargetView(bloom_[0], nullptr, RtvCpu(kRtvBloom0));
    dev->CreateRenderTargetView(bloom_[1], nullptr, RtvCpu(kRtvBloom1));
    bloomW_ = bw;
    bloomH_ = bh;
    bloomFmt_ = bfmt;
    bloomAllocated_ = true;
    bloomLastUseMs_ = GetTickCount64();
    TrackVram(static_cast<int64_t>(bw) * bh * FormatBytesPerPixel(bfmt) * 2);
    return true;
}

void D3D12Renderer::ReleaseBloomIfIdle(ULONGLONG nowMs)
{
    if (!bloomAllocated_ || bloomUsedLastFrame_)
        return;
    if (bloomLastUseMs_ && nowMs - bloomLastUseMs_ < 8000)
        return;
    if (bloomLastUseFence_ && fence_ && fence_->GetCompletedValue() < bloomLastUseFence_)
        return;
    TrackVram(-static_cast<int64_t>(bloomW_) * bloomH_ * FormatBytesPerPixel(bloomFmt_) * 2);
    ReleaseIf(bloom_[1]);
    ReleaseIf(bloom_[0]);
    bloomAllocated_ = false;
    bloomW_ = bloomH_ = 0;
    bloomFmt_ = DXGI_FORMAT_UNKNOWN;
    // Re-bind legal dummy descriptors so composite never sees a stale SRV.
    if (dev_ && depthDummy_) {
        dev_->CreateShaderResourceView(depthDummy_, nullptr, SrvCpu(kSrvBloom0));
        dev_->CreateShaderResourceView(depthDummy_, nullptr, SrvCpu(kSrvBloom1));
    }
}

bool D3D12Renderer::EnsurePipeline(ID3D12Device* dev, DXGI_FORMAT fmt, UINT w, UINT h,
                                   const Settings& frameSettings)
{
    const unsigned gen = shader_tools::ReloadGeneration();
    if (fp16SupportDevice_ != dev) {
        fp16SupportDevice_ = dev;
        fp16SupportChecked_ = false;
    }
    if (!fp16SupportChecked_) {
        D3D12_FEATURE_DATA_FORMAT_SUPPORT fs = {};
        fs.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
        const UINT needed = D3D12_FORMAT_SUPPORT1_RENDER_TARGET | D3D12_FORMAT_SUPPORT1_SHADER_SAMPLE;
        fp16Supported_ = SUCCEEDED(dev->CheckFeatureSupport(D3D12_FEATURE_FORMAT_SUPPORT, &fs, sizeof(fs))) &&
                         (fs.Support1 & needed) == needed;
        fp16SupportChecked_ = true;
    }
    if (r11Device_ != dev) {
        r11Device_ = dev;
        r11Checked_ = false;
    }
    if (!r11Checked_) {
        D3D12_FEATURE_DATA_FORMAT_SUPPORT fs = {};
        fs.Format = DXGI_FORMAT_R11G11B10_FLOAT;
        const UINT needed = D3D12_FORMAT_SUPPORT1_RENDER_TARGET | D3D12_FORMAT_SUPPORT1_SHADER_SAMPLE;
        r11Supported_ = SUCCEEDED(dev->CheckFeatureSupport(D3D12_FEATURE_FORMAT_SUPPORT, &fs, sizeof(fs))) &&
                        (fs.Support1 & needed) == needed;
        r11Checked_ = true;
    }
    const DXGI_FORMAT requestedInternal =
        (frameSettings.internalFp16 && fp16Supported_) ? DXGI_FORMAT_R16G16B16A16_FLOAT : fmt;

    if (ready_ && dev_ == dev && fmt_ == fmt && internalFmt_ == requestedInternal && w_ == w && h_ == h &&
        shaderGen_ == gen)
        return true;
    if (failed_ && dev_ == dev && fmt_ == fmt && internalFmt_ == requestedInternal && w_ == w && h_ == h &&
        shaderGen_ == gen)
        return false;
    WaitGpuIdle();
    DestroyAll();
    failed_ = false;
    dev_ = dev;
    dev_->AddRef();
    fmt_ = fmt;
    internalFmt_ = requestedInternal;
    shaderGen_ = gen;
    w_ = w;
    h_ = h;

    auto fail = [this](const char* what, long hr) {
        failed_ = true;
        logg::Write("D3D12 pipeline FAILED at %s (hr=0x%08lX fmt=%d %ux%u); camera filters stay off",
                    what, static_cast<unsigned long>(static_cast<unsigned>(hr)), static_cast<int>(fmt_), w_, h_);
        return false;
    };

    ID3DBlob* vsBlob = nullptr;
    const std::string vsSrc = shader_tools::Source("vs", shaders::kVsSrc);
    if (!CompileShader(vsSrc.c_str(), "VSMain", "vs_5_0", &vsBlob))
        return fail("vertex shader compile", 0);

    D3D12_DESCRIPTOR_RANGE srvRanges[4] = {};
    for (int i = 0; i < 4; ++i) {
        srvRanges[i].RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
        srvRanges[i].NumDescriptors = 1;
        srvRanges[i].BaseShaderRegister = 10 + i;
        srvRanges[i].RegisterSpace = 0;
        srvRanges[i].OffsetInDescriptorsFromTableStart = D3D12_DESCRIPTOR_RANGE_OFFSET_APPEND;
    }
    D3D12_ROOT_PARAMETER params[5] = {};
    params[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_CBV;
    params[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
    params[0].Descriptor.RegisterSpace = 0;
    params[0].Descriptor.ShaderRegister = 10;
    for (int i = 0; i < 4; ++i) {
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
    rsDesc.NumParameters = 5;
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

    auto makePso = [&](ID3D12PipelineState** out, const char* name, const char* src, DXGI_FORMAT rtvFormat) -> bool {
        ID3DBlob* psBlob = nullptr;
        const std::string source = shader_tools::Source(name, src);
        if (!CompileShader(source.c_str(), "PSMain", "ps_5_0", &psBlob))
            return false;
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
        d.RTVFormats[0] = rtvFormat;
        d.SampleDesc.Count = 1;
        HRESULT psoHr = stack_guard::Run([&]() {
            ResourceBypassScope bypass;
            return dev->CreateGraphicsPipelineState(&d, IID_PPV_ARGS(out));
        });
        psBlob->Release();
        if (FAILED(psoHr)) {
            logg::Write("D3D12 PSO %s failed hr=0x%08lX rtv=%d", name,
                        static_cast<unsigned long>(static_cast<unsigned>(psoHr)), static_cast<int>(rtvFormat));
            return false;
        }
        return true;
    };

    static const char* kVariantNames[static_cast<int>(shaders::ShaderVariant::Count)] = {
        "final", "final_color", "final_colut", "final_detail", "final_hdr"
    };
    for (int i = 0; i < static_cast<int>(shaders::ShaderVariant::Count); ++i) {
        if (!makePso(&psoFinalMerged_[i], kVariantNames[i],
                     shaders::FinalShaderSource(static_cast<shaders::ShaderVariant>(i)), fmt_)) {
            vsBlob->Release();
            return fail("merged final PSO", 0);
        }
    }
    if (!makePso(&psoFinalTwoPass_, "final", shaders::kPsFinal, internalFmt_) ||
        !makePso(&psoBright_, "bright", shaders::kPsBright, internalFmt_) ||
        !makePso(&psoBlurH_, "blurh", shaders::kPsBlurH, internalFmt_) ||
        !makePso(&psoBlurV_, "blurv", shaders::kPsBlurV, internalFmt_) ||
        !makePso(&psoComposite_, "composite", shaders::kPsComposite, fmt_) ||
        !makePso(&psoLuma_, "luma", shaders::kPsLuma, DXGI_FORMAT_R32_FLOAT)) {
        vsBlob->Release();
        return fail("pipeline state object", 0);
    }
    if (r11Supported_) {
        if (!makePso(&psoBrightCompact_, "bright", shaders::kPsBright, DXGI_FORMAT_R11G11B10_FLOAT) ||
            !makePso(&psoBlurHCompact_, "blurh", shaders::kPsBlurH, DXGI_FORMAT_R11G11B10_FLOAT) ||
            !makePso(&psoBlurVCompact_, "blurv", shaders::kPsBlurV, DXGI_FORMAT_R11G11B10_FLOAT)) {
            // Optional optimization: fall back to the internal-format bloom set.
            r11Supported_ = false;
            ReleaseIf(psoBrightCompact_);
            ReleaseIf(psoBlurHCompact_);
            ReleaseIf(psoBlurVCompact_);
        }
    }
    vsBlob->Release();

    for (int i = 0; i < kSlots; ++i) {
        HRESULT sh = dev->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&allocs_[i]));
        if (SUCCEEDED(sh))
            sh = dev->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, allocs_[i], nullptr, IID_PPV_ARGS(&lists_[i]));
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

    D3D12_DESCRIPTOR_HEAP_DESC rtvDesc = {};
    rtvDesc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
    rtvDesc.NumDescriptors = kRtvHeapSize;
    rtvDesc.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_NONE;
    HRESULT hh = dev->CreateDescriptorHeap(&rtvDesc, IID_PPV_ARGS(&rtvHeap_));
    if (FAILED(hh))
        return fail("RTV heap", hh);
    D3D12_DESCRIPTOR_HEAP_DESC srvDesc = {};
    srvDesc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
    srvDesc.NumDescriptors = kSrvHeapSize;
    srvDesc.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
    hh = dev->CreateDescriptorHeap(&srvDesc, IID_PPV_ARGS(&srvHeap_));
    if (FAILED(hh))
        return fail("SRV heap", hh);
    if (++srvHeapGeneration_ == 0)
        ++srvHeapGeneration_;
    rtvInc_ = dev->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
    srvInc_ = dev->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
    srvHeap_->GetCPUDescriptorHandleForHeapStart(&srvCpuBase_);
    srvHeap_->GetGPUDescriptorHandleForHeapStart(&srvGpuBase_);
    rtvHeap_->GetCPUDescriptorHandleForHeapStart(&rtvCpuBase_);
    imguiSrvIndex_ = kSrvImGuiFirst;
    imguiSrvFree_.clear();

    // 64x64 R32F luminance target + 16 KiB readback buffer.
    {
        D3D12_RESOURCE_DESC ld = CD3DX12_RESOURCE_DESC::Tex2D(DXGI_FORMAT_R32_FLOAT, kLumaGrid, kLumaGrid, 1, 1);
        ld.Flags = D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
        D3D12_CLEAR_VALUE lcv = {};
        lcv.Format = DXGI_FORMAT_R32_FLOAT;
        auto dhp = CD3DX12_HEAP_PROPERTIES(D3D12_HEAP_TYPE_DEFAULT);
        if (FAILED(dev->CreateCommittedResource(&dhp, D3D12_HEAP_FLAG_NONE, &ld, D3D12_RESOURCE_STATE_RENDER_TARGET,
                                                &lcv, IID_PPV_ARGS(&lumaTex_))))
            return fail("luma target", 0);
        dev->CreateRenderTargetView(lumaTex_, nullptr, RtvCpu(kRtvLuma));
        auto rhp = CD3DX12_HEAP_PROPERTIES(D3D12_HEAP_TYPE_READBACK);
        auto rbd = CD3DX12_RESOURCE_DESC::Buffer(static_cast<UINT64>(kLumaGrid) * kLumaGrid * sizeof(float));
        if (FAILED(dev->CreateCommittedResource(&rhp, D3D12_HEAP_FLAG_NONE, &rbd, D3D12_RESOURCE_STATE_COPY_DEST,
                                                nullptr, IID_PPV_ARGS(&histReadback_))))
            return fail("luma readback", 0);
    }

    // 1x1x1 3D dummy for tLut (declared Texture3D in the shader).
    D3D12_RESOURCE_DESC w3 = {};
    w3.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE3D;
    w3.Width = w3.Height = w3.DepthOrArraySize = 1;
    w3.MipLevels = 1;
    w3.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    w3.SampleDesc.Count = 1;
    auto dhp = CD3DX12_HEAP_PROPERTIES(D3D12_HEAP_TYPE_DEFAULT);
    if (FAILED(dev->CreateCommittedResource(&dhp, D3D12_HEAP_FLAG_NONE, &w3, D3D12_RESOURCE_STATE_COMMON,
                                            nullptr, IID_PPV_ARGS(&white3d_))))
        return fail("white 3D dummy", 0);
    dev->CreateShaderResourceView(white3d_, nullptr, SrvCpu(kSrvLut));

    {
        auto dd = CD3DX12_RESOURCE_DESC::Tex2D(DXGI_FORMAT_R32_FLOAT, 1, 1, 1, 1);
        const HRESULT depthHr = dev->CreateCommittedResource(
            &dhp, D3D12_HEAP_FLAG_NONE, &dd, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,
            nullptr, IID_PPV_ARGS(&depthDummy_));
        if (FAILED(depthHr) || !depthDummy_)
            return fail("depth dummy", depthHr);
        for (UINT i = 0; i < static_cast<UINT>(kSlots); ++i) {
            dev->CreateShaderResourceView(depthDummy_, nullptr, DepthSrvCpu(i));
            depthState_[i] = static_cast<D3D12_RESOURCE_STATES>(0);
        }
        dev->CreateShaderResourceView(depthDummy_, nullptr, SrvCpu(kSrvBloom0));
        dev->CreateShaderResourceView(depthDummy_, nullptr, SrvCpu(kSrvBloom1));
    }

    for (UINT i = 0; i < static_cast<UINT>(kMaxBuffers); ++i) {
        if (bbRes_[i]) {
            dev->CreateRenderTargetView(bbRes_[i], nullptr, RtvCpu(i));
            dev->CreateShaderResourceView(bbRes_[i], nullptr, SrvCpu(i));
        }
    }

    static constexpr UINT kCbTotalBytes = kSlots * kCbSlicesPerSlot * kCbSliceBytes;
    auto uhp = CD3DX12_HEAP_PROPERTIES(D3D12_HEAP_TYPE_UPLOAD);
    auto ubd = CD3DX12_RESOURCE_DESC::Buffer(kCbTotalBytes);
    HRESULT ch = dev->CreateCommittedResource(&uhp, D3D12_HEAP_FLAG_NONE, &ubd, D3D12_RESOURCE_STATE_GENERIC_READ,
                                              nullptr, IID_PPV_ARGS(&cbUpload_));
    if (FAILED(ch))
        return fail("constant buffer", ch);
    if (FAILED(cbUpload_->Map(0, nullptr, reinterpret_cast<void**>(&cbMap_))))
        return fail("constant buffer map", 0);
    cbGpuBase_ = cbUpload_->GetGPUVirtualAddress();

    // DestroyAll resets the frequency, so query after rebuilding the pipeline.
    if (queue_ && FAILED(queue_->GetTimestampFrequency(&timestampFreq_)))
        timestampFreq_ = 0;
    // Optional GPU timing: kTsPerSlot timestamps per command slot.
    D3D12_QUERY_HEAP_DESC qh = {};
    qh.Type = D3D12_QUERY_HEAP_TYPE_TIMESTAMP;
    qh.Count = kSlots * kTsPerSlot;
    if (SUCCEEDED(dev->CreateQueryHeap(&qh, IID_PPV_ARGS(&timestampHeap_)))) {
        auto rhp = CD3DX12_HEAP_PROPERTIES(D3D12_HEAP_TYPE_READBACK);
        auto rbd = CD3DX12_RESOURCE_DESC::Buffer(kSlots * kTsPerSlot * sizeof(UINT64));
        if (FAILED(dev->CreateCommittedResource(&rhp, D3D12_HEAP_FLAG_NONE, &rbd,
                                                D3D12_RESOURCE_STATE_COPY_DEST, nullptr,
                                                IID_PPV_ARGS(&timestampReadback_)))) {
            ReleaseIf(timestampHeap_);
        }
    } else {
        timestampHeap_ = nullptr;
    }
    filter::SetGpuTimingSupported(timestampHeap_ && timestampReadback_ && timestampFreq_ != 0);

    ready_ = true;
    failed_ = false;
    logg::Write("D3D12 pipeline ready (fmt=%d internal=%d %ux%u, %d slots, bloomCompact=%d)",
                static_cast<int>(fmt_), static_cast<int>(internalFmt_), w_, h_, kSlots, r11Supported_ ? 1 : 0);
    return true;
}

void D3D12Renderer::EnsureImGui(ID3D12Device* dev)
{
    if (imguiInited_)
        return;
    menu::MakeCurrent();
    menu::ClaimRendererBackend(this, &D3D12Renderer::ShutdownImGuiCb);
    ImGui_ImplDX12_InitInfo info;
    info.Device = dev;
    info.CommandQueue = queue_;
    info.NumFramesInFlight = kSlots;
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
        menu::ReleaseRendererBackend(this);
        logg::Write("ImGui_ImplDX12_Init FAILED");
    }
}

void D3D12Renderer::RecordLumaPass(ID3D12GraphicsCommandList* cl, UINT sourceSrvIndex, D3D12_GPU_VIRTUAL_ADDRESS cbLumaGpu,
                                   bool exposureInput)
{
    cl->SetGraphicsRootConstantBufferView(0, cbLumaGpu);
    cl->SetGraphicsRootDescriptorTable(1, SrvGpu(sourceSrvIndex));
    D3D12_CPU_DESCRIPTOR_HANDLE hLuma = RtvCpu(kRtvLuma);
    cl->OMSetRenderTargets(1, &hLuma, FALSE, nullptr);
    D3D12_VIEWPORT vp = { 0.0f, 0.0f, static_cast<float>(kLumaGrid), static_cast<float>(kLumaGrid), 0.0f, 1.0f };
    D3D12_RECT sc = { 0, 0, kLumaGrid, kLumaGrid };
    cl->RSSetViewports(1, &vp);
    cl->RSSetScissorRects(1, &sc);
    cl->SetPipelineState(psoLuma_);
    cl->DrawInstanced(3, 1, 0, 0);

    auto l0 = CD3DX12_RESOURCE_BARRIER::Transition(lumaTex_, D3D12_RESOURCE_STATE_RENDER_TARGET,
                                                    D3D12_RESOURCE_STATE_COPY_SOURCE);
    cl->ResourceBarrier(1, &l0);
    D3D12_TEXTURE_COPY_LOCATION src = {};
    src.pResource = lumaTex_;
    src.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
    src.SubresourceIndex = 0;
    D3D12_TEXTURE_COPY_LOCATION dst = {};
    dst.pResource = histReadback_;
    dst.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
    dst.PlacedFootprint.Footprint.Format = DXGI_FORMAT_R32_FLOAT;
    dst.PlacedFootprint.Footprint.Width = kLumaGrid;
    dst.PlacedFootprint.Footprint.Height = kLumaGrid;
    dst.PlacedFootprint.Footprint.Depth = 1;
    dst.PlacedFootprint.Footprint.RowPitch = static_cast<UINT>(kLumaGrid) * sizeof(float);
    cl->CopyTextureRegion(&dst, 0, 0, 0, &src, nullptr);
    auto l1 = CD3DX12_RESOURCE_BARRIER::Transition(lumaTex_, D3D12_RESOURCE_STATE_COPY_SOURCE,
                                                    D3D12_RESOURCE_STATE_RENDER_TARGET);
    cl->ResourceBarrier(1, &l1);

    histCopyQueued_ = true;
    histForExposure_ = exposureInput;
}

void D3D12Renderer::RecordPasses(ID3D12GraphicsCommandList* cl, IDXGISwapChain* swapChain, ID3D12Resource* backbuffer,
                                 UINT bbIndex, int slot, UINT w, UINT h, const Settings& s, bool filterPass,
                                 int lumaCapture, bool lumaExposure, bool timing, ID3D12Resource* inputBb)
{
    const auto& dinfo = display_info::Refresh(swapChain);
    if (dinfo.hdrEnabled) gamehdr::SetDisplayPeakDefault(dinfo.maxLuminance);
    auto fmtFlags = ResolveDxgiFormatFlags(swapChain, fmt_);
    // UE Extended proxy: inputBb is the FP16 swap-chain proxy the game rendered
    // into (gamma-encoded SDR values); `backbuffer` is only our real HDR10
    // output surface. The present pass therefore acts as the swap-chain pass.
    const bool proxyInput = inputBb != nullptr && inputBb != backbuffer;
    ID3D12Resource* const inputRes = proxyInput ? inputBb : backbuffer;
    // The proxy normally carries the game's SDR swap-chain image. Native
    // HDR/SDR preserves the game's own output: when the game declared PQ or
    // scRGB, keep its real flags (HDR stays HDR); otherwise keep the SDR
    // interpretation so an SDR game stays SDR and is never promoted to HDR.
    const bool nativeKeepGameHdr = proxyInput && s.hdrWorkMode == 3 && (fmtFlags.isPq || fmtFlags.isScRgb);
    if (proxyInput && !nativeKeepGameHdr) {
        fmtFlags.isSrgbUnorm = true;
        fmtFlags.isPq = false;
        fmtFlags.isScRgb = false;
        fmtFlags.colorSpaceKnown = false;
    }
    if (!filterPass) {
        // Histogram-only / menu-only: never touch the swap-chain colour space
        // or build filter constants. A due sample reads the raw back buffer
        // with its input container flags.
        lastPath_ = lumaCapture ? "Histogram only" : "Menu only";
        lastVariant_ = "";
        lastPasses_ = 0;
        lastCopies_ = 0;
        fmtFlags.outputPq = false;
        gamehdr::UpdatePath(fmtFlags, s.hdrMode);
        if (timing)
            cl->EndQuery(timestampHeap_, D3D12_QUERY_TYPE_TIMESTAMP, slot * kTsPerSlot);
        if (proxyInput) {
            // Raw proxy -> real back-buffer blit: used when the filter master
            // switch is off / compare-bypassed, or when a neutral Native /
            // Universal mode needs no filter pass but the game still renders
            // into the proxy. No colour conversion, no tone map.
            auto c0 = CD3DX12_RESOURCE_BARRIER::Transition(inputRes, D3D12_RESOURCE_STATE_PRESENT,
                                                           D3D12_RESOURCE_STATE_COPY_SOURCE);
            auto c1 = CD3DX12_RESOURCE_BARRIER::Transition(backbuffer, D3D12_RESOURCE_STATE_PRESENT,
                                                           D3D12_RESOURCE_STATE_COPY_DEST);
            D3D12_RESOURCE_BARRIER cc[] = { c0, c1 };
            cl->ResourceBarrier(2, cc);
            cl->CopyResource(backbuffer, inputRes);
            auto c2 = CD3DX12_RESOURCE_BARRIER::Transition(inputRes, D3D12_RESOURCE_STATE_COPY_SOURCE,
                                                           D3D12_RESOURCE_STATE_PRESENT);
            auto c3 = CD3DX12_RESOURCE_BARRIER::Transition(backbuffer, D3D12_RESOURCE_STATE_COPY_DEST,
                                                           D3D12_RESOURCE_STATE_RENDER_TARGET);
            D3D12_RESOURCE_BARRIER cc2[] = { c2, c3 };
            cl->ResourceBarrier(2, cc2);
            if (lumaCapture == 0)
                lastPath_ = "Proxy passthrough";
        }
        if (lumaCapture == 0) {
            if (timing) {
                for (UINT q = 1; q < 5; ++q)
                    cl->EndQuery(timestampHeap_, D3D12_QUERY_TYPE_TIMESTAMP, slot * kTsPerSlot + q);
            }
            return;
        }
        int lf = 0;
        if (fmtFlags.isPq)
            lf |= shaders::FLAG_PQ;
        else if (fmtFlags.isScRgb)
            lf |= shaders::FLAG_SCRGB;
        else
            lf |= shaders::FLAG_SRGB;
        shaders::CB cbLumaOnly = {};
        cbLumaOnly.flags = lf;
        cbLumaOnly.tsX = w > 0 ? 1.0f / static_cast<float>(w) : 0.0f;
        cbLumaOnly.tsY = h > 0 ? 1.0f / static_cast<float>(h) : 0.0f;
        cbLumaOnly.hdrPaperWhite = s.hdrPaperWhite;
        const UINT lumaSliceOnly = static_cast<UINT>(slot) * kCbSlicesPerSlot + 2;
        memcpy(cbMap_ + static_cast<size_t>(lumaSliceOnly) * kCbSliceBytes, &cbLumaOnly, sizeof(cbLumaOnly));
        const D3D12_GPU_VIRTUAL_ADDRESS cbLumaGpuOnly =
            cbGpuBase_ + static_cast<UINT64>(lumaSliceOnly) * kCbSliceBytes;
        auto lb0 = CD3DX12_RESOURCE_BARRIER::Transition(inputRes, D3D12_RESOURCE_STATE_PRESENT,
                                                        D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
        cl->ResourceBarrier(1, &lb0);
        ID3D12DescriptorHeap* lumaHeaps[] = { srvHeap_ };
        cl->SetDescriptorHeaps(1, lumaHeaps);
        cl->SetGraphicsRootSignature(rootSig_);
        cl->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        if (timing) {
            // Include an optional passthrough copy in the first stage.
            cl->EndQuery(timestampHeap_, D3D12_QUERY_TYPE_TIMESTAMP, slot * kTsPerSlot + 1);
            cl->EndQuery(timestampHeap_, D3D12_QUERY_TYPE_TIMESTAMP, slot * kTsPerSlot + 2);
            cl->EndQuery(timestampHeap_, D3D12_QUERY_TYPE_TIMESTAMP, slot * kTsPerSlot + 3);
        }
        RecordLumaPass(cl, bbIndex, cbLumaGpuOnly, lumaExposure);
        auto lr0 = CD3DX12_RESOURCE_BARRIER::Transition(inputRes, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,
                                                        proxyInput ? D3D12_RESOURCE_STATE_PRESENT
                                                                   : D3D12_RESOURCE_STATE_RENDER_TARGET);
        cl->ResourceBarrier(1, &lr0);
        if (timing)
            cl->EndQuery(timestampHeap_, D3D12_QUERY_TYPE_TIMESTAMP, slot * kTsPerSlot + 4);
        return;
    }
    const int hdrMode = (s.hdrMode >= 0 && s.hdrMode <= 3) ? s.hdrMode : 0;
    const bool legacyWantPq = fmtFlags.isTenBit && !fmtFlags.isScRgb &&
                              (hdrMode == 1 || hdrMode == 2 || ((hdrMode == 0 || hdrMode == 3) && fmtFlags.isPq));
    const bool wantPq = gamehdr::DesiredOutputPq(s, fmtFlags, legacyWantPq);
    if (fmtFlags.isScRgb) {
        outputPq_ = false;
        outputColorSpaceInit_ = true;
    } else if (!outputColorSpaceInit_ || wantPq != outputPq_) {
        bool ok = hooks::SetAllSwapChainsColorSpace(wantPq);
        if (ok) {
            outputPq_ = wantPq;
        } else {
            outputPq_ = CurrentOutputIsPq(swapChain, fmtFlags.isPq);
            logg::Write("HDR output: request %s unavailable; keeping current %s output",
                        wantPq ? "HDR10 PQ" : "SDR", outputPq_ ? "HDR10 PQ" : "SDR");
        }
        outputColorSpaceInit_ = true;
        logg::Write("HDR output: %s (input %s, mode %d)", outputPq_ ? "HDR10 PQ" : "SDR",
                    fmtFlags.isPq ? "HDR10 PQ" : "SDR", hdrMode);
    }
    fmtFlags.outputPq = outputPq_;
    if (!fmtFlags.isScRgb && (hooks::ColorSpaceDirty() || ++colorSpaceTick_ >= 600)) {
        colorSpaceTick_ = 0;
        if (!hooks::ColorSpaceMatches(outputPq_) && !hooks::SetAllSwapChainsColorSpace(outputPq_)) {
            outputPq_ = CurrentOutputIsPq(swapChain, fmtFlags.isPq);
            fmtFlags.outputPq = outputPq_;
        }
    }
    hooks::SetHdrContainerState(fmtFlags.colorSpaceKnown, fmtFlags.isPq, outputPq_, fmtFlags.isTenBit,
                                fmtFlags.displayHdr, fmtFlags.isScRgb);
    gamehdr::UpdatePath(fmtFlags, s.hdrMode);

    gamehdr::dx12::SetPqReady(fmtFlags.displayHdr && outputPq_ && fmtFlags.isTenBit && !fmtFlags.isPq);
    // Baked static-grade LUT (v4.1.0): update before the LUT refresh so the
    // texture slot and FillCB agree on which table is bound this frame.
    const bool linearSpaceShader = outputPq_ || fmtFlags.isScRgb || (fmtFlags.isSrgbUnorm && s.srgbInput);
    const bool hdrContent = gamehdr::WuwaRequested(s.hdrWorkMode) || gamehdr::UeRequested(s.hdrWorkMode) ||
                            fmtFlags.isScRgb || (outputPq_ && fmtFlags.isPq && hdrMode != 3);
    filter::UpdateInternalLut(s, linearSpaceShader, hdrContent);
    MaybeRefreshLut(dev_, cl, slot);
    fmtFlags.bakedGrade = filter::BakedGradeActive() && lutSize_ >= 2;

    // Auto exposure / histogram sampling flags for this frame.
    const bool outputHistogramRequested = s.hdrHistogram && (s.hdrMode == 1 || s.hdrMode == 2);
    const bool autoExposureRequested = s.autoExposure && s.autoExposureStrength > 0.001f;

    depth::SetTargetSize(w, h);
    ID3D12Resource* depthNow = nullptr;
    cfx::depth::Info depthInfo = {};
    D3D12_RESOURCE_STATES depthState = static_cast<D3D12_RESOURCE_STATES>(0);
    const bool depthConsumer = s.debugView == 3 ||
                               (s.depthEnabled &&
                                (s.depthFog > 0.001f || s.depthSkyTint > 0.001f || s.depthDofEnabled));
    bool depthOk = filterPass && depthConsumer && cfx::depth::GetD3D12(dev_, &depthNow, &depthInfo, &depthState);
    if (depthOk && (!depthInfo.valid || !depthInfo.stateKnown ||
                    (depthInfo.srvFormat != DXGI_FORMAT_R32_FLOAT &&
                     depthInfo.srvFormat != DXGI_FORMAT_R32_FLOAT_X8X24_TYPELESS &&
                     depthInfo.srvFormat != DXGI_FORMAT_R24_UNORM_X8_TYPELESS &&
                     depthInfo.srvFormat != DXGI_FORMAT_R16_UNORM)))
        depthOk = false;
    if (depthOk) {
        const bool sameDepth = depthRes_[slot] == depthNow &&
                               depthInfo_[slot].srvFormat == depthInfo.srvFormat &&
                               depthInfo_[slot].width == depthInfo.width &&
                               depthInfo_[slot].height == depthInfo.height;
        if (!sameDepth) {
            ReleaseIf(depthRes_[slot]);
            D3D12_SHADER_RESOURCE_VIEW_DESC sd = {};
            sd.Format = depthInfo.srvFormat;
            sd.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
            sd.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
            sd.Texture2D.MipLevels = 1;
            dev_->CreateShaderResourceView(depthNow, &sd, DepthSrvCpu(slot));
            depthRes_[slot] = depthNow;
            depthInfo_[slot] = depthInfo;
        } else {
            depthNow->Release();
        }
        depthState_[slot] = depthState;
    } else {
        if (depthNow)
            depthNow->Release();
        if (depthRes_[slot]) {
            ReleaseIf(depthRes_[slot]);
            depthInfo_[slot] = cfx::depth::Info{};
            depthState_[slot] = static_cast<D3D12_RESOURCE_STATES>(0);
            if (depthDummy_)
                dev_->CreateShaderResourceView(depthDummy_, nullptr, DepthSrvCpu(slot));
        }
        if (!depthConsumer && depthWasConsumer_) {
            for (int i = 0; i < kSlots; ++i) {
                if (!depthRes_[i])
                    continue;
                ReleaseIf(depthRes_[i]);
                depthInfo_[i] = cfx::depth::Info{};
                depthState_[i] = static_cast<D3D12_RESOURCE_STATES>(0);
                if (depthDummy_)
                    dev_->CreateShaderResourceView(depthDummy_, nullptr, DepthSrvCpu(static_cast<UINT>(i)));
            }
        }
    }
    depthWasConsumer_ = depthConsumer;
    fmtFlags.depthAvailable = depthOk;

    const float autoPeak = (dinfo.hdrEnabled && dinfo.maxLuminance > 0.0f) ? dinfo.maxLuminance : peakNits_;
    // FillCB applies manual overrides after resolving game-profile controls.

    shaders::CB cbFull = {};
    shaders::FillCB(cbFull, s, frame_++, w, h, lutSize_, autoPeak, fmtFlags, true);
    if (cbFull.padRow3c > 0) {
        static thread_local float lastPeak=-1, lastGain=-1, lastSpace=-1, lastPaper=-1;
        static thread_local bool lastReplay=false;
        static thread_local ULONGLONG lastLog=0;
        if ((lastPeak!=cbFull.hdrPeakNits || lastGain!=cbFull.exposureGain ||
             lastPaper!=cbFull.hdrPaperWhite || lastSpace!=cbFull.padRow3c || lastReplay!=s.ueToneMapped)
            && GetTickCount64()-lastLog>=1000) {
            lastLog=GetTickCount64();
            lastPeak=cbFull.hdrPeakNits; lastGain=cbFull.exposureGain; lastSpace=cbFull.padRow3c;
            lastPaper=cbFull.hdrPaperWhite; lastReplay=s.ueToneMapped;
            logg::Write("UE display panel=%.1f peak=%.1f white=%.1f spaceId=%.0f LUT=%d presentGain=%.3f curve=%.0f PQ=%d",
                autoPeak,lastPeak,lastPaper,lastSpace-1,int(lastReplay),lastGain,cbFull.toneCurve,int(fmtFlags.outputPq));
        }
    }
    bool bloomOn = filterPass && (cbFull.flags & shaders::FLAG_BLOOM) != 0;
    const bool merged = (cbFull.flags & shaders::FLAG_MERGED) != 0;

    // The merged path has an unused bloom SRV. Bind inverse coverage
    // only for this draw; other backends and bloom retain the old mask.
    bool needCoverage=merged && proxyInput && cbFull.padRow3c>0 &&
                      (cbFull.padRow3a!=0 || cbFull.padRow3b!=0);
    auto* coverage=gamehdr::dx12::ConsumeCoverage(dev_,w,h,needCoverage);
    if(coverage){
        dev_->CreateShaderResourceView(coverage,nullptr,SrvCpu(kSrvCoverage+slot));
        cbFull.padRow3c+=8.0f;
        if(!s.hudProtectEnabled)cbFull.flags&=~shaders::FLAG_HUD_PROTECT;
    }
    // Target planning: merged uses rt1A (swap-chain format); two-pass uses
    // rt1B + lazily allocated bloom targets. A failed allocation degrades to
    // no bloom instead of disabling the whole filter.
    if (filterPass) {
        if (merged) {
            if (!proxyInput && !EnsureMergedTarget(dev_))
                bloomOn = false;
        } else {
            if (!EnsureTwoPassTarget(dev_))
                bloomOn = false;
            if (bloomOn && !EnsureBloomTargets(dev_, w, h, s)) {
                bloomOn = false;
                cbFull.flags &= ~shaders::FLAG_BLOOM;
            }
        }
    }
    if (!bloomOn)
        cbFull.flags &= ~shaders::FLAG_BLOOM;

    shaders::ShaderVariant variant = shaders::ShaderVariant::Full;
    int passCount = 0;
    int copies = 0;
    if (filterPass) {
        variant = merged ? shaders::SelectShaderVariant(cbFull, s) : shaders::ShaderVariant::Full;
        passCount = 1 + (bloomOn ? 3 : 0) + (merged ? 0 : 1);
        copies = merged && !proxyInput ? 1 : 0;
    }
    static const char* kVariantNames[static_cast<int>(shaders::ShaderVariant::Count)] = {
        "Full", "Color Fast", "Color LUT", "Detail", "HDR"
    };
    if (!filterPass) {
        lastPath_ = lumaCapture ? "Histogram only" : "Menu only";
        lastVariant_ = "";
        lastPasses_ = 0;
        lastCopies_ = 0;
    } else {
        lastPath_ = merged ? (proxyInput ? "Single-pass (proxy direct)" : "Single-pass (merged)") : "Two-pass";
        lastVariant_ = kVariantNames[static_cast<int>(variant)];
        lastPasses_ = passCount;
        lastCopies_ = copies;
    }

    const UINT baseSlice = static_cast<UINT>(slot) * kCbSlicesPerSlot;
    const UINT fullSlice = baseSlice;
    const UINT bloomSlice = baseSlice + 1;
    const UINT lumaSlice = baseSlice + 2;
    memcpy(cbMap_ + static_cast<size_t>(fullSlice) * kCbSliceBytes, &cbFull, sizeof(cbFull));

    UINT bloomW = 1, bloomH = 1;
    if (bloomOn) {
        shaders::ComputeBloomExtent(w, h, s.bloomDownscale, bloomW, bloomH);
        shaders::CB cbHalf = cbFull;
        cbHalf.tsX = 1.0f / static_cast<float>(bloomW);
        cbHalf.tsY = 1.0f / static_cast<float>(bloomH);
        memcpy(cbMap_ + static_cast<size_t>(bloomSlice) * kCbSliceBytes, &cbHalf, sizeof(cbHalf));
    }

    int lumaFlags = 0;
    {
        bool pq = false, scrgb = false;
        if (lumaCapture == 1 && filterPass) {
            pq = fmtFlags.isPq;
            scrgb = fmtFlags.isScRgb;
        } else if (lumaCapture == 2) {
            pq = shaders::IsPqOutput(g_settings, fmtFlags);
            scrgb = fmtFlags.isScRgb;
        } else {
            pq = fmtFlags.isPq && !fmtFlags.outputPq ? true : shaders::IsPqOutput(g_settings, fmtFlags);
            scrgb = fmtFlags.isScRgb;
            if (fmtFlags.isTenBit && !fmtFlags.isPq) {
                // 10-bit SDR swap chain: encoded sRGB values unless output is PQ.
                pq = shaders::IsPqOutput(g_settings, fmtFlags);
            }
        }
        if (pq)
            lumaFlags |= shaders::FLAG_PQ;
        else if (scrgb)
            lumaFlags |= shaders::FLAG_SCRGB;
        else
            lumaFlags |= shaders::FLAG_SRGB;
    }
    shaders::CB cbLuma = {};
    cbLuma.flags = lumaFlags;
    cbLuma.tsX = w > 0 ? 1.0f / static_cast<float>(w) : 0.0f;
    cbLuma.tsY = h > 0 ? 1.0f / static_cast<float>(h) : 0.0f;
    cbLuma.hdrPaperWhite = cbFull.hdrPaperWhite;
    memcpy(cbMap_ + static_cast<size_t>(lumaSlice) * kCbSliceBytes, &cbLuma, sizeof(cbLuma));

    const D3D12_GPU_VIRTUAL_ADDRESS cbFullGpu = cbGpuBase_ + static_cast<UINT64>(fullSlice) * kCbSliceBytes;
    const D3D12_GPU_VIRTUAL_ADDRESS cbBloomGpu = cbGpuBase_ + static_cast<UINT64>(bloomSlice) * kCbSliceBytes;
    const D3D12_GPU_VIRTUAL_ADDRESS cbLumaGpu = cbGpuBase_ + static_cast<UINT64>(lumaSlice) * kCbSliceBytes;

    D3D12_VIEWPORT fullVp = { 0.0f, 0.0f, static_cast<float>(w), static_cast<float>(h), 0.0f, 1.0f };
    D3D12_VIEWPORT bloomVp = { 0.0f, 0.0f, static_cast<float>(bloomW), static_cast<float>(bloomH), 0.0f, 1.0f };
    D3D12_RECT fullSc = { 0, 0, static_cast<LONG>(w), static_cast<LONG>(h) };
    D3D12_RECT bloomSc = { 0, 0, static_cast<LONG>(bloomW), static_cast<LONG>(bloomH) };

    if (!filterPass && lumaCapture == 0) {
        // Nothing to draw this frame (histogram not due yet, filter bypassed).
        if (timing)
            cl->EndQuery(timestampHeap_, D3D12_QUERY_TYPE_TIMESTAMP, slot * kTsPerSlot + 4);
        return;
    }

    // Input surface (the real back buffer, or the UE FP16 proxy): PRESENT -> SRV
    auto b0 = CD3DX12_RESOURCE_BARRIER::Transition(inputRes, D3D12_RESOURCE_STATE_PRESENT,
                                                   D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
    cl->ResourceBarrier(1, &b0);

    if (timing)
        cl->EndQuery(timestampHeap_, D3D12_QUERY_TYPE_TIMESTAMP, slot * kTsPerSlot + 0);

    ID3D12DescriptorHeap* heaps[] = { srvHeap_ };
    cl->SetDescriptorHeaps(1, heaps);
    cl->SetGraphicsRootSignature(rootSig_);
    cl->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);

    // Input histogram sample (64x64 luma from the raw back buffer).
    if (lumaCapture == 1)
        RecordLumaPass(cl, bbIndex, cbLumaGpu, lumaExposure);

    if (!filterPass) {
        // Histogram-only path: no filter pass; leave the back buffer as a
        // render target for the optional menu and final PRESENT transition.
        auto r0 = CD3DX12_RESOURCE_BARRIER::Transition(inputRes, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,
                                                       proxyInput ? D3D12_RESOURCE_STATE_PRESENT
                                                                  : D3D12_RESOURCE_STATE_RENDER_TARGET);
        cl->ResourceBarrier(1, &r0);
        if (timing)
            cl->EndQuery(timestampHeap_, D3D12_QUERY_TYPE_TIMESTAMP, slot * kTsPerSlot + 4);
        return;
    }

    const D3D12_RESOURCE_STATES depthOriginal = depthState_[slot];
    auto beginDepth = [&]() {
        if (depthOk && depthRes_[slot] &&
            !(depthState_[slot] & D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE)) {
            auto b = CD3DX12_RESOURCE_BARRIER::Transition(depthRes_[slot], depthState_[slot],
                                                           D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
            cl->ResourceBarrier(1, &b);
            depthState_[slot] = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
        }
    };
    auto endDepth = [&]() {
        if (depthOk && depthRes_[slot] && depthState_[slot] != depthOriginal) {
            auto b = CD3DX12_RESOURCE_BARRIER::Transition(depthRes_[slot], depthState_[slot], depthOriginal);
            cl->ResourceBarrier(1, &b);
            depthState_[slot] = depthOriginal;
        }
    };
    beginDepth();

    cl->SetGraphicsRootConstantBufferView(0, cbFullGpu);
    cl->SetGraphicsRootDescriptorTable(2, SrvGpu(kSrvLut));
    if(coverage){
        auto b=CD3DX12_RESOURCE_BARRIER::Transition(coverage,D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
        cl->ResourceBarrier(1,&b);
    }
    cl->SetGraphicsRootDescriptorTable(3, SrvGpu(coverage ? kSrvCoverage+slot : kSrvBloom0));
    cl->SetGraphicsRootDescriptorTable(4, DepthSrvGpu(slot));
    cl->SetGraphicsRootDescriptorTable(1, SrvGpu(bbIndex));

    // Optional A/B path. Preserve the same formats and final states, but
    // avoid writing to the swap chain through COPY_DEST after grading.
    static const bool copyFirst = settings::GetInt("UeCopyFirst",0)!=0;
    const bool direct = merged && !proxyInput && copyFirst &&
        cfx::texture_clone::Record(cl,backbuffer,rt1A_,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,
            D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
    if(direct){
        cl->SetGraphicsRootDescriptorTable(1,SrvGpu(kSrvRt1A));
        lastPath_ = "Single-pass (copy first)";
    }
    // The UE proxy is a separate input, so a merged pass can render
    // straight to the real backbuffer without a full-resolution copy.
    if(merged && proxyInput){
        auto b=CD3DX12_RESOURCE_BARRIER::Transition(backbuffer,D3D12_RESOURCE_STATE_PRESENT,
                                                     D3D12_RESOURCE_STATE_RENDER_TARGET);
        cl->ResourceBarrier(1,&b);
        static bool reported=false;
        if(!reported){reported=true;logg::Write("UE merged direct output: proxy SRV -> swapchain RTV");}
    }
    D3D12_CPU_DESCRIPTOR_HANDLE hRt1 = RtvCpu(merged ? ((proxyInput || direct) ? bbIndex : kRtvRt1A) : kRtvRt1B);
    cl->OMSetRenderTargets(1, &hRt1, FALSE, nullptr);
    cl->RSSetViewports(1, &fullVp);
    cl->RSSetScissorRects(1, &fullSc);
    cl->SetPipelineState(merged ? psoFinalMerged_[static_cast<int>(variant)] : psoFinalTwoPass_);
    cl->DrawInstanced(3, 1, 0, 0);

    if (timing)
        cl->EndQuery(timestampHeap_, D3D12_QUERY_TYPE_TIMESTAMP, slot * kTsPerSlot + 1);

    if(coverage){
        auto b=CD3DX12_RESOURCE_BARRIER::Transition(coverage,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,D3D12_RESOURCE_STATE_RENDER_TARGET);
        cl->ResourceBarrier(1,&b);
    }
    if (merged && (proxyInput || direct)) {
        if(direct){
            auto b=CD3DX12_RESOURCE_BARRIER::Transition(rt1A_,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,
                                                        D3D12_RESOURCE_STATE_RENDER_TARGET);
            cl->ResourceBarrier(1,&b);
        }
        if(timing){
            cl->EndQuery(timestampHeap_,D3D12_QUERY_TYPE_TIMESTAMP,slot*kTsPerSlot+2);
            cl->EndQuery(timestampHeap_,D3D12_QUERY_TYPE_TIMESTAMP,slot*kTsPerSlot+3);
        }
    } else if (merged) {
        // The final pass already tone mapped/encoded into rt1A (swap-chain
        // format); a same-format copy hands it to the back buffer. Direct
        // rendering into the back buffer while sampling it is not legal in
        // D3D12; eliminating this copy needs an OptiScaler output texture API.
        auto m0 = CD3DX12_RESOURCE_BARRIER::Transition(rt1A_, D3D12_RESOURCE_STATE_RENDER_TARGET,
                                                       D3D12_RESOURCE_STATE_COPY_SOURCE);
        auto m1 = CD3DX12_RESOURCE_BARRIER::Transition(backbuffer, proxyInput ? D3D12_RESOURCE_STATE_PRESENT
                                                                               : D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,
                                                       D3D12_RESOURCE_STATE_COPY_DEST);
        D3D12_RESOURCE_BARRIER m01[] = { m0, m1 };
        cl->ResourceBarrier(2, m01);
        cl->CopyResource(backbuffer, rt1A_);
        auto m2 = CD3DX12_RESOURCE_BARRIER::Transition(rt1A_, D3D12_RESOURCE_STATE_COPY_SOURCE,
                                                       D3D12_RESOURCE_STATE_RENDER_TARGET);
        auto m3 = CD3DX12_RESOURCE_BARRIER::Transition(backbuffer, D3D12_RESOURCE_STATE_COPY_DEST,
                                                       D3D12_RESOURCE_STATE_RENDER_TARGET);
        D3D12_RESOURCE_BARRIER m23[] = { m2, m3 };
        cl->ResourceBarrier(2, m23);
        if (timing) {
            cl->EndQuery(timestampHeap_, D3D12_QUERY_TYPE_TIMESTAMP, slot * kTsPerSlot + 2);
            cl->EndQuery(timestampHeap_, D3D12_QUERY_TYPE_TIMESTAMP, slot * kTsPerSlot + 3);
        }
    } else {
        auto b1 = CD3DX12_RESOURCE_BARRIER::Transition(rt1B_, D3D12_RESOURCE_STATE_RENDER_TARGET,
                                                       D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
        cl->ResourceBarrier(1, &b1);

        if (bloomOn) {
            const bool compact = bloomFmt_ == DXGI_FORMAT_R11G11B10_FLOAT;
            ID3D12PipelineState* psoBrightUse = compact ? psoBrightCompact_ : psoBright_;
            ID3D12PipelineState* psoBlurHUse = compact ? psoBlurHCompact_ : psoBlurH_;
            ID3D12PipelineState* psoBlurVUse = compact ? psoBlurVCompact_ : psoBlurV_;

            cl->SetGraphicsRootDescriptorTable(1, SrvGpu(kSrvRt1B));
            D3D12_CPU_DESCRIPTOR_HANDLE hBloom0 = RtvCpu(kRtvBloom0);
            cl->OMSetRenderTargets(1, &hBloom0, FALSE, nullptr);
            cl->RSSetViewports(1, &bloomVp);
            cl->RSSetScissorRects(1, &bloomSc);
            cl->SetPipelineState(psoBrightUse);
            cl->DrawInstanced(3, 1, 0, 0);

            cl->SetGraphicsRootConstantBufferView(0, cbBloomGpu);
            auto b2 = CD3DX12_RESOURCE_BARRIER::Transition(bloom_[0], D3D12_RESOURCE_STATE_RENDER_TARGET,
                                                           D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
            cl->ResourceBarrier(1, &b2);
            cl->SetGraphicsRootDescriptorTable(1, SrvGpu(kSrvBloom0));
            D3D12_CPU_DESCRIPTOR_HANDLE hBloom1 = RtvCpu(kRtvBloom1);
            cl->OMSetRenderTargets(1, &hBloom1, FALSE, nullptr);
            cl->SetPipelineState(psoBlurHUse);
            cl->DrawInstanced(3, 1, 0, 0);

            auto b3 = CD3DX12_RESOURCE_BARRIER::Transition(bloom_[1], D3D12_RESOURCE_STATE_RENDER_TARGET,
                                                           D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
            auto b4 = CD3DX12_RESOURCE_BARRIER::Transition(bloom_[0], D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,
                                                           D3D12_RESOURCE_STATE_RENDER_TARGET);
            D3D12_RESOURCE_BARRIER b34[] = { b3, b4 };
            cl->ResourceBarrier(2, b34);
            cl->SetGraphicsRootDescriptorTable(1, SrvGpu(kSrvBloom1));
            cl->OMSetRenderTargets(1, &hBloom0, FALSE, nullptr);
            cl->SetPipelineState(psoBlurVUse);
            cl->DrawInstanced(3, 1, 0, 0);

            auto b5 = CD3DX12_RESOURCE_BARRIER::Transition(bloom_[0], D3D12_RESOURCE_STATE_RENDER_TARGET,
                                                           D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
            cl->ResourceBarrier(1, &b5);
            cl->SetGraphicsRootConstantBufferView(0, cbFullGpu);
        }
        if (timing)
            cl->EndQuery(timestampHeap_, D3D12_QUERY_TYPE_TIMESTAMP, slot * kTsPerSlot + 2);

        // Composite rt1B (+bloom) -> back buffer
        auto b6 = CD3DX12_RESOURCE_BARRIER::Transition(backbuffer, proxyInput ? D3D12_RESOURCE_STATE_PRESENT
                                                                               : D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,
                                                       D3D12_RESOURCE_STATE_RENDER_TARGET);
        cl->ResourceBarrier(1, &b6);
        cl->SetGraphicsRootDescriptorTable(1, SrvGpu(kSrvRt1B));
        D3D12_CPU_DESCRIPTOR_HANDLE hBb = RtvCpu(bbIndex);
        cl->OMSetRenderTargets(1, &hBb, FALSE, nullptr);
        cl->RSSetViewports(1, &fullVp);
        cl->RSSetScissorRects(1, &fullSc);
        cl->SetPipelineState(psoComposite_);
        cl->DrawInstanced(3, 1, 0, 0);
        if (timing)
            cl->EndQuery(timestampHeap_, D3D12_QUERY_TYPE_TIMESTAMP, slot * kTsPerSlot + 3);

        auto b7 = CD3DX12_RESOURCE_BARRIER::Transition(rt1B_, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,
                                                       D3D12_RESOURCE_STATE_RENDER_TARGET);
        cl->ResourceBarrier(1, &b7);
        if (bloomOn) {
            auto b8 = CD3DX12_RESOURCE_BARRIER::Transition(bloom_[0], D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,
                                                           D3D12_RESOURCE_STATE_RENDER_TARGET);
            auto b9 = CD3DX12_RESOURCE_BARRIER::Transition(bloom_[1], D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,
                                                           D3D12_RESOURCE_STATE_RENDER_TARGET);
            D3D12_RESOURCE_BARRIER b89[] = { b8, b9 };
            cl->ResourceBarrier(2, b89);
        }
    }

    // Output histogram sample: read the final back buffer pixels.
    if (lumaCapture == 2) {
        auto s0 = CD3DX12_RESOURCE_BARRIER::Transition(backbuffer, D3D12_RESOURCE_STATE_RENDER_TARGET,
                                                       D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
        cl->ResourceBarrier(1, &s0);
        RecordLumaPass(cl, proxyInput ? (kSrvRealFirst + bbIndex) : bbIndex, cbLumaGpu, lumaExposure);
        auto s1 = CD3DX12_RESOURCE_BARRIER::Transition(backbuffer, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,
                                                       D3D12_RESOURCE_STATE_RENDER_TARGET);
        cl->ResourceBarrier(1, &s1);
    }

    if (proxyInput) {
        // Hand the proxy back to the game in the state UE left it in before
        // Present (the game transitions its back buffer to PRESENT).
        auto pr = CD3DX12_RESOURCE_BARRIER::Transition(inputRes, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,
                                                       D3D12_RESOURCE_STATE_PRESENT);
        cl->ResourceBarrier(1, &pr);
    }

    endDepth();
    if (timing)
        cl->EndQuery(timestampHeap_, D3D12_QUERY_TYPE_TIMESTAMP, slot * kTsPerSlot + 4);

    bloomUsedThisFrame_ = bloomOn;
}

void D3D12Renderer::OnPreResize(IDXGISwapChain*)
{
    std::lock_guard<std::recursive_mutex> lk(g_mutex);
    ResourceBypassScope bypassScope;
    outputColorSpaceInit_ = false;
    colorSpaceTick_ = 0;
    WaitGpuIdle();
    DestroyAll();
    failed_ = false;
}

void D3D12Renderer::OnResize(IDXGISwapChain*)
{
    std::lock_guard<std::recursive_mutex> lk(g_mutex);
    ResourceBypassScope bypassScope;
    outputColorSpaceInit_ = false;
    colorSpaceTick_ = 0;
    failed_ = false;
}

void D3D12Renderer::OnPresent(IDXGISwapChain* swapChain)
{
    std::lock_guard<std::recursive_mutex> lk(g_mutex);
    ResourceBypassScope bypassScope;
    if (!swapChain)
        return;
    LARGE_INTEGER qpcFreq = {}, qpcStart = {};
    QueryPerformanceFrequency(&qpcFreq);
    QueryPerformanceCounter(&qpcStart);
    const ULONGLONG nowMs = GetTickCount64();

    // Minimized-window detection (checked twice a second). Non-essential
    // luminance sampling pauses while the game is minimized.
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
    const bool histSetting = autoExposureOn ||
                             (g_settings.hdrHistogram && (hdrMode == 1 || hdrMode == 2));
    const bool histVisible = histSetting &&
                             (autoExposureOn || wantMenu || opti_menu::Visible() || g_settings.forceFilter);
    Settings frameSettings = shaders::EffectiveSettings(g_settings);
    if (autoExposureOn != exposureActive_) {
        exposureActive_ = autoExposureOn;
        filter::ResetAutoExposure();
        discardExposure_ = histPending_ && histForExposure_;
        lastLumSampleMs_ = 0;
    }
    const bool enabledNow = g_settings.enabled && !filter::CompareActive();
    // UE Extended proxy: if the game's GetBuffer received an FP16 proxy for
    // this swap chain, the game renders into it and this pass must always move
    // the frame to the real swap-chain back buffer.
    const bool proxyInUse = gamehdr::dx12::HasSwapChainProxy(swapChain);
    const bool gameRequested = gamehdr::WuwaRequested(frameSettings.hdrWorkMode) ||
                               gamehdr::UeRequested(frameSettings.hdrWorkMode);
    // filterWanted runs the full filter shader. proxyInUse without
    // filterWanted (master switch off, compare bypass, or neutral Native /
    // Universal mode) still needs command work, but only a raw proxy -> real
    // back-buffer blit - never the filter.
    const bool filterWanted = enabledNow && (gameRequested || shaders::NeedsFilter(frameSettings));
    const bool filterNeeded = filterWanted || proxyInUse;
    if (gamehdr::dx12::HooksInstalled()) {
        if(!filterWanted)gamehdr::dx12::ConsumeCoverage(nullptr,0,0,false);
        auto runtimeSettings = frameSettings;
        runtimeSettings.enabled = enabledNow;
        if(gamehdr::dx12::GraphTracing()){
            IDXGISwapChain3* chain=nullptr;
            ID3D12Resource* output=nullptr;
            if(SUCCEEDED(swapChain->QueryInterface(IID_PPV_ARGS(&chain)))){
                chain->GetBuffer(chain->GetCurrentBackBufferIndex(),IID_PPV_ARGS(&output));
                chain->Release();
            }
            DXGI_COLOR_SPACE_TYPE color=DXGI_COLOR_SPACE_CUSTOM;
            const bool known=hooks::QueryGameSwapChainColorSpace(swapChain,&color) ||
                             hooks::QuerySwapChainColorSpace(swapChain,&color);
            gamehdr::dx12::FlushGraph(output,known?int(color):-1);
            if(output)output->Release();
        }
        int outputEncoding=-1;
        const auto* presetProfile=gamehdr::ActiveProfile();
        if(presetProfile && presetProfile->hdrOutputPreset){
            DXGI_COLOR_SPACE_TYPE outputSpace=DXGI_COLOR_SPACE_CUSTOM;
            if(hooks::QuerySwapChainColorSpace(swapChain,&outputSpace))
                outputEncoding=events11::encoding(outputSpace);
        }
        gamehdr::dx12::OnFrame(runtimeSettings, gamehdr::ProfileValues(),outputEncoding);
    }
    const bool histSampling = enabledNow && histVisible && !windowMinimized_;
    const bool wantWork = filterNeeded || (enabledNow && histVisible && !filterNeeded);
    const bool restoreOnly = !wantWork && gamehdr::dx12::UeRestorePending();
    const bool needPipeline = wantWork || wantMenu || restoreOnly;

    if (wantWork || uiVisible)
        display_info::Refresh(swapChain);
    if (!wantWork && g_guardArmed) {
        g_guardArmed = false;
        g_guardStable = false;
        g_guardFrames = 0;
        settings::SetInt("FilterGuard", 0);
    }
    if (!filterWanted) {
        // HDR10 PQ is only ours while the filter pass actually draws. Restore
        // the game's colour space for disabled-filter blits (and for
        // histogram-only / menu-only frames) so a disabled filter really shows
        // the game's original output.
        hooks::RestoreGameSwapChainsColorSpace();
        outputColorSpaceInit_ = false;
        outputPq_ = false;
        colorSpaceTick_ = 0;
    }
    if (!needPipeline)
        return; // zero-overhead passthrough

    shader_tools::Poll();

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
    if (!presentDev_) {
        if (FAILED(swapChain->GetDevice(__uuidof(ID3D12Device), reinterpret_cast<void**>(&presentDev_))) ||
            !presentDev_) {
            static bool logged = false;
            if (!logged) {
                logged = true;
                logg::Write("D3D12 renderer: could not get the swap chain's device, skipping");
            }
            return;
        }
    }
    ID3D12Device* dev = presentDev_;
    dev->AddRef();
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
    queue_ = queue;
    peakNits_ = g_settings.hdrPeakNits > 0.0f ? g_settings.hdrPeakNits : hooks::QueryDisplayPeakNits(swapChain);

    UINT bbIndex = 0;
    IDXGISwapChain3* sc3 = nullptr;
    if (SUCCEEDED(swapChain->QueryInterface(__uuidof(IDXGISwapChain3),
                                            reinterpret_cast<void**>(&sc3))) && sc3) {
        bbIndex = sc3->GetCurrentBackBufferIndex();
        sc3->Release();
    }
    if (bbIndex >= static_cast<UINT>(kMaxBuffers)) {
        dev->Release();
        return;
    }
    ID3D12Resource* bb = bbRes_[bbIndex];
    if (!bb) {
        // Always fetch the real swap-chain back buffer here; the UE proxy hook
        // would otherwise hand us the FP16 proxy the game renders into.
        gamehdr::dx12::SetGetBufferBypass(true);
        const HRESULT gbHr = swapChain->GetBuffer(bbIndex, __uuidof(ID3D12Resource), reinterpret_cast<void**>(&bb));
        gamehdr::dx12::SetGetBufferBypass(false);
        if (FAILED(gbHr) || !bb) {
            dev->Release();
            return;
        }
        bbRes_[bbIndex] = bb;
    }
    bb->AddRef();
    D3D12_RESOURCE_DESC bd = {};
    bb->GetDesc(&bd);

    // Frame-generation dedup: skip a repeat present of the same back buffer on
    // the same swap chain within 1.5 ms. OptiScaler's plugin API does not
    // expose generated-frame ids, so this stays a conservative heuristic.
    if (g_settings.fgDedup) {
        FILETIME ft = {};
        GetSystemTimePreciseAsFileTime(&ft);
        const unsigned long long now =
            (static_cast<unsigned long long>(ft.dwHighDateTime) << 32) | ft.dwLowDateTime;
        if (bbIndex == lastBbIndex_ && swapChain == lastFgChain_ && now - lastPresentTime_ < 15000ULL) {
            bb->Release();
            dev->Release();
            return;
        }
        lastPresentTime_ = now;
        lastBbIndex_ = bbIndex;
        lastFgChain_ = swapChain;
    }

    const ULONGLONG perfNow = GetTickCount64();
    const bool wasReady = ready_;
    const ULONGLONG pipelineStart = perfNow;
    if (!EnsurePipeline(dev, bd.Format, static_cast<UINT>(bd.Width), bd.Height, frameSettings)) {
        if (filterNeeded)
            filter::NotifyPipelineFailed();
        dev->Release();
        bb->Release();
        return;
    }
    if (!wasReady) {
        logg::Write("D3D12 pipeline init took %llu ms (readback=%d freq=%llu timestamps=%d %ux%u)", GetTickCount64() - pipelineStart,
                    histReadback_ ? 1 : 0, timestampFreq_, timestampReadback_ ? 1 : 0, w_, h_);
    }
    if (filterNeeded)
        filter::ClearPipelineFailed();
    dev->Release();
    dev = nullptr;

    if (!bbRes_[bbIndex]) {
        bb->AddRef();
        bbRes_[bbIndex] = bb;
    }
    ID3D12Resource* proxyIn = nullptr;
    if (proxyInUse) {
        proxyIn = gamehdr::dx12::GetProxyBackBuffer(swapChain, bbIndex);
        if (!proxyIn)
            logg::Write("D3D12 renderer: proxy swap chain has no proxy buffer for index %u", bbIndex);
    }
    ID3D12Resource* inputSrvRes = proxyIn ? proxyIn : bb;
    if (bbDescriptorGeneration_[bbIndex] != srvHeapGeneration_) {
        dev_->CreateRenderTargetView(bb, nullptr, RtvCpu(bbIndex));
        bbSrvRes_[bbIndex] = nullptr;
        bbDescriptorGeneration_[bbIndex] = srvHeapGeneration_;
    }
    if (bbSrvRes_[bbIndex] != inputSrvRes) {
        // Input SRV = proxy (when active) or the real back buffer; the output
        // RTV stays on the real back buffer. When proxied, keep a second SRV
        // of the real back buffer for the output histogram sample.
        dev_->CreateShaderResourceView(inputSrvRes, nullptr, SrvCpu(bbIndex));
        if (proxyIn)
            dev_->CreateShaderResourceView(bb, nullptr, SrvCpu(kSrvRealFirst + bbIndex));
        bbSrvRes_[bbIndex] = inputSrvRes;
    }

    const int slot = slot_++ % kSlots;
    ID3D12CommandAllocator* alloc = allocs_[slot];
    ID3D12GraphicsCommandList* list = lists_[slot];
    WaitForSubmission(fence_,slotFence_[slot],fenceEvent_);

    // Non-blocking histogram poll: map the 64x64 luma grid only after the
    // copy's fence completed; otherwise leave it pending and skip a sample.
    if (histPending_ && histReadback_ && fence_->GetCompletedValue() >= histFenceValue_) {
        D3D12_RANGE range = { 0, static_cast<SIZE_T>(kLumaGrid) * kLumaGrid * sizeof(float) };
        void* mapped = nullptr;
        if (SUCCEEDED(histReadback_->Map(0, &range, &mapped)) && mapped) {
            luminance_readback::SubmitLumaGrid(static_cast<const float*>(mapped), kLumaGrid * kLumaGrid,
                                               histForExposure_);
            float avgLog2 = 0.0f;
            if (autoExposureOn && histForExposure_ && !discardExposure_ && histogram::PercentileLog2Input(0.50f, &avgLog2))
                filter::SubmitAutoExposure(avgLog2, g_settings.autoExposureTarget,
                                           g_settings.autoExposureStrength);
            D3D12_RANGE written = { 0, 0 };
            histReadback_->Unmap(0, &written);
            histPending_ = false;
        }
    }

    // Read the previous use of this slot's GPU timestamps.
    if (timestampPending_[slot] && timestampReadback_ && timestampFreq_) {
        const SIZE_T off = static_cast<SIZE_T>(slot) * kTsPerSlot * sizeof(UINT64);
        D3D12_RANGE range = { off, off + kTsPerSlot * sizeof(UINT64) };
        void* p = nullptr;
        if (SUCCEEDED(timestampReadback_->Map(0, &range, &p)) && p) {
            const char* base = static_cast<const char*>(p);
            UINT64 t[kTsPerSlot] = {};
            memcpy(t, base + off, sizeof(t));
            const double scale = 1000.0 / static_cast<double>(timestampFreq_);
            double uiMs=0;
            const double captureMs = gamehdr::dx12::ReadCaptureMs(captureEnd_[slot],scale,uiMs);
            if (t[4] > t[0] && t[6]>=t[5] && t[0]>=t[6]) {
                const double replayMs = (t[6]-t[5])*scale;
                const float total = static_cast<float>((t[4] - t[5]) * scale + captureMs + uiMs);
                if(g_settings.perfLog && ++windowCount_<=512){
                    windowMs_[windowCount_-1]=total;
                    if(windowCount_==512){
                        std::sort(windowMs_,windowMs_+512);
                        logg::Write("HDR GPU frames=512 p50=%.4f p95=%.4f p99=%.4f max=%.4f ms",windowMs_[255],windowMs_[486],windowMs_[506],windowMs_[511]);
                        windowCount_=0;
                    }
                }
                if(g_settings.perfLog && (uiMs>0 || captureMs>0 || replayWork_[slot] || total>1.0f)){
                    static ULONGLONG lastSpike=0;
                    const auto now=GetTickCount64();
                    if(captureMs>0 || replayWork_[slot] || now-lastSpike>=1000){
                        logg::Write("HDR GPU total=%.4f capture=%.4f ui=%.4f replay=%.4f passes=%.4f grade=%.4f copyOrBloom=%.4f composite=%.4f tail=%.4f ms",
                            total,captureMs,uiMs,replayMs,(t[4]-t[6])*scale,(t[1]-t[0])*scale,(t[2]-t[1])*scale,
                            (t[3]-t[2])*scale,(t[4]-t[3])*scale);
                        lastSpike=now;
                    }
                }
                const float grade = t[1] > t[0] ? static_cast<float>((t[1] - t[0]) * scale) : 0.0f;
                const float bloom = t[2] > t[1] ? static_cast<float>((t[2] - t[1]) * scale) : 0.0f;
                const float comp = t[3] > t[2] ? static_cast<float>((t[3] - t[2]) * scale) : 0.0f;
                const float extra = t[4] > t[3] ? static_cast<float>((t[4] - t[3]) * scale) : 0.0f;
                filter::SetGpuTimingMs(total);
                perf::SetGpuStages(total, grade, bloom, comp, extra + static_cast<float>(captureMs+uiMs+(t[0]-t[5])*scale));
            }
            D3D12_RANGE empty = { 0, 0 };
            timestampReadback_->Unmap(0, &empty);
        }
        timestampPending_[slot] = false;
    }
    ReleaseIf(lutStaging_[slot]);

    // Time-based luminance sampling (auto exposure ~6.7 Hz, histogram ~4 Hz).
    int lumaCapture = 0;
    bool lumaExposure = false;
    if (histSampling && !histPending_ && filter::LuminanceSampleDue(nowMs, lastLumSampleMs_,
                                                                   filter::LuminanceSampleIntervalMs(autoExposureOn))) {
        discardExposure_ = false;
        const bool outputHistRequested = (uiVisible || g_settings.forceFilter) && g_settings.hdrHistogram && (hdrMode == 1 || hdrMode == 2);
        const bool sampleForExposure =
            autoExposureOn && (!outputHistRequested || ((histSampleSerial_++ & 1u) == 0u));
        lumaCapture = sampleForExposure ? 1 : 2;
        lumaExposure = sampleForExposure;
        if (!filterNeeded)
            lumaCapture = 1; // no filter output: the back buffer is both input and output
    }

    if (FAILED(alloc->Reset()) || FAILED(list->Reset(alloc, nullptr))) {
        bb->Release();
        return;
    }

    const bool timing = g_settings.gpuTiming && timestampHeap_ && timestampReadback_ && timestampFreq_;
    bool hasRecordedDraw = false;
    if (restoreOnly)
        gamehdr::dx12::UpdateUeLut(list,0,false);
    if (wantWork) {
        if (filterWanted && !g_guardArmed) {
            settings::SetInt("FilterGuard", 1);
            g_guardArmed = true;
        }
        const auto& panel=display_info::Refresh(swapChain);
        if(timing)list->EndQuery(timestampHeap_,D3D12_QUERY_TYPE_TIMESTAMP,slot*kTsPerSlot+5);
        frameSettings.ueToneMapped=gamehdr::dx12::UpdateUeLut(list,panel.maxLuminance,filterWanted && panel.hdrEnabled);
        if(timing){
            list->EndQuery(timestampHeap_,D3D12_QUERY_TYPE_TIMESTAMP,slot*kTsPerSlot+6);
            captureEnd_[slot]=gamehdr::dx12::CaptureCount(&replayWork_[slot]);
        }
        RecordPasses(list, swapChain, bb, bbIndex, slot, static_cast<UINT>(bd.Width), bd.Height, frameSettings,
                     filterWanted, lumaCapture, lumaExposure, timing, proxyIn);
        if (filterWanted)
            filter::NotifyFilteredFrame();
        hasRecordedDraw = filterNeeded || lumaCapture != 0;
        if (timing) {
            list->ResolveQueryData(timestampHeap_, D3D12_QUERY_TYPE_TIMESTAMP, slot * kTsPerSlot, kTsPerSlot,
                                   timestampReadback_,
                                   static_cast<UINT64>(slot) * kTsPerSlot * sizeof(UINT64));
            timestampPending_[slot] = true;
        }
    }

    if (wantMenu) {
        ImGuiContext* prevCtx = ImGui::GetCurrentContext();
        menu::MakeCurrent();
        EnsureImGui(dev_);
        if (imguiInited_) {
            if (!hasRecordedDraw) {
                auto b0 = CD3DX12_RESOURCE_BARRIER::Transition(bb, D3D12_RESOURCE_STATE_PRESENT,
                                                               D3D12_RESOURCE_STATE_RENDER_TARGET);
                list->ResourceBarrier(1, &b0);
                hasRecordedDraw = true;
            }
            D3D12_CPU_DESCRIPTOR_HANDLE hBb = RtvCpu(bbIndex);
            list->OMSetRenderTargets(1, &hBb, FALSE, nullptr);
            D3D12_VIEWPORT vp = { 0.0f, 0.0f, static_cast<float>(bd.Width), static_cast<float>(bd.Height),
                                  0.0f, 1.0f };
            D3D12_RECT sc = { 0, 0, static_cast<LONG>(bd.Width), static_cast<LONG>(bd.Height) };
            list->RSSetViewports(1, &vp);
            list->RSSetScissorRects(1, &sc);
            ID3D12DescriptorHeap* heaps[] = { srvHeap_ };
            list->SetDescriptorHeaps(1, heaps);
            menu::NewFrame();
            ImGui_ImplDX12_RenderDrawData(ImGui::GetDrawData(), list);
        }
        ImGui::SetCurrentContext(prevCtx);
    }

    if (hasRecordedDraw) {
        auto bf = CD3DX12_RESOURCE_BARRIER::Transition(bb, D3D12_RESOURCE_STATE_RENDER_TARGET,
                                                       D3D12_RESOURCE_STATE_PRESENT);
        list->ResourceBarrier(1, &bf);
    }

    list->Close();
    ID3D12CommandList* lists[] = { list };
    queue_->ExecuteCommandLists(1, lists);
    queue_->Signal(fence_, ++fenceValue_);
    slotFence_[slot] = fenceValue_;
    if (histCopyQueued_) {
        histFenceValue_ = fenceValue_;
        histCopyQueued_ = false;
        histPending_ = true;
    }
    if (bloomUsedThisFrame_) {
        bloomUsedLastFrame_ = true;
        bloomLastUseFence_ = fenceValue_;
        bloomLastUseMs_ = nowMs;
    } else {
        bloomUsedLastFrame_ = false;
        if (bloomAllocated_ && nowMs - bloomLastUseMs_ >= 8000 && bloomLastUseFence_ != 0 &&
            fence_ && fence_->GetCompletedValue() >= bloomLastUseFence_)
            ReleaseBloomIfIdle(nowMs);
    }
    // Publish the monitor snapshot.
    perf::SetFrame(static_cast<int>(RenderApi::D3D12), static_cast<int>(bd.Width), static_cast<int>(bd.Height),
                   lastPath_, lastVariant_, lastPasses_, lastCopies_, filterWanted,
                   !filterWanted && !proxyInUse && lumaCapture != 0, timing,
                   timestampHeap_ != nullptr && timestampReadback_ != nullptr);
    perf::SetVramBytes(vramBytes_);
    perf::SetFrameGen(g_settings.fgMode, hooks::FrameGenerationActive());
    perf::SetBudget(g_settings.gpuBudgetMode != 0 && filter::GpuTimingSupported(), g_settings.gpuBudgetMode,
                    frameSettings.effectiveBudgetStep);
    if (histReadback_) {
        static bool loggedHistMode = false;
        if (!loggedHistMode) {
            loggedHistMode = true;
            perf::SetHistogramMode("GPU 64x64 luma, 16 KiB async", true);
        }
    }
    LARGE_INTEGER qpcEnd = {};
    QueryPerformanceCounter(&qpcEnd);
    if (qpcFreq.QuadPart > 0)
        perf::SetCpuSubmitMs(static_cast<float>((qpcEnd.QuadPart - qpcStart.QuadPart) * 1000.0 /
                                                static_cast<double>(qpcFreq.QuadPart)));

    if (proxyIn)
        proxyIn->Release();
    bb->Release();

    if (filterWanted && !g_guardStable && ++g_guardFrames >= 60) {
        g_guardStable = true;
        settings::SetInt("FilterGuard", 0);
        logg::Write("D3D12 filter stable after %u frames; crash guard cleared", g_guardFrames);
    }
}

} // namespace

Renderer* CreateD3D12Renderer(IDXGISwapChain*, ID3D12Device*)
{
    filter::SetGpuTimingSupported(true);
    gamehdr::SetBackendApi(static_cast<int>(RenderApi::D3D12));
    return new D3D12Renderer();
}

// Explicit adapter API. No automatic interception of unrelated game copies.
extern "C" __declspec(dllexport) texture_clone::Transfer* CameraFilters_CreateTransfer(ID3D12Resource* fp)
{
    ID3D12Device* dev=nullptr;
    if (!fp || FAILED(fp->GetDevice(IID_PPV_ARGS(&dev)))) return nullptr;
    auto* pass=new(std::nothrow) texture_clone::Transfer;
    if (pass && !pass->init(dev,fp,CompileShader)) { delete pass; pass=nullptr; }
    dev->Release();
    return pass;
}

extern "C" __declspec(dllexport) BOOL CameraFilters_RecordTransfer(texture_clone::Transfer* pass,
    ID3D12GraphicsCommandList* list, BOOL toFloat,D3D12_RESOURCE_STATES nativeState,D3D12_RESOURCE_STATES floatState)
{
    return pass && pass->record(list,toFloat!=FALSE,nativeState,floatState);
}

extern "C" __declspec(dllexport) void CameraFilters_ReleaseTransfer(texture_clone::Transfer* pass)
{
    delete pass;
}

} // namespace render
} // namespace cfx
