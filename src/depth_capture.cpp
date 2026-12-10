#include "depth_capture.h"

#include <atomic>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <string>
#include <unordered_map>

#include <MinHook.h>

#include "filter.h"
#include "logg.h"

namespace cfx {
namespace depth {
namespace {

std::mutex g_mutex;
std::string g_status = "depth: inactive";
std::atomic<unsigned> g_targetW{ 0 };
std::atomic<unsigned> g_targetH{ 0 };

DXGI_FORMAT DepthSrvFormat(DXGI_FORMAT f)
{
    switch (f) {
    case DXGI_FORMAT_D32_FLOAT:
    case DXGI_FORMAT_R32_TYPELESS:
        return DXGI_FORMAT_R32_FLOAT;
    case DXGI_FORMAT_D24_UNORM_S8_UINT:
    case DXGI_FORMAT_R24G8_TYPELESS:
        return DXGI_FORMAT_R24_UNORM_X8_TYPELESS;
    case DXGI_FORMAT_D16_UNORM:
    case DXGI_FORMAT_R16_TYPELESS:
        return DXGI_FORMAT_R16_UNORM;
    default:
        return DXGI_FORMAT_UNKNOWN;
    }
}

void SetStatus(const char* text)
{
    std::lock_guard<std::mutex> lk(g_mutex);
    g_status = text ? text : "";
}

bool DepthEffectsEnabled()
{
    return cfx::g_settings.depthFog > 0.001f || cfx::g_settings.depthSkyTint > 0.001f ||
           cfx::g_settings.depthDofEnabled;
}

// ---------------------------------------------------------------------------
// D3D11
// ---------------------------------------------------------------------------
using OMSetRenderTargetsFn = void(STDMETHODCALLTYPE*)(ID3D11DeviceContext*, UINT,
                                                      ID3D11RenderTargetView* const*, ID3D11DepthStencilView*);
using OMSetRenderTargetsAndUAVFn = void(STDMETHODCALLTYPE*)(ID3D11DeviceContext*, UINT,
                                                            ID3D11RenderTargetView* const*,
                                                            ID3D11DepthStencilView*, UINT, UINT,
                                                            ID3D11UnorderedAccessView* const*, const UINT*);

OMSetRenderTargetsFn g_origOMS = nullptr;
OMSetRenderTargetsAndUAVFn g_origOMSUAV = nullptr;
std::atomic<bool> g_d3d11Installed{ false };

ID3D11ShaderResourceView* g_d3d11Srv = nullptr;
ID3D11Texture2D* g_d3d11Tex = nullptr;
Info g_d3d11Info;

void CaptureD3D11(ID3D11DepthStencilView* dsv, bool hasColor)
{
    if (!dsv)
        return;
    static bool loggedOnce = false;
    if (!loggedOnce) {
        loggedOnce = true;
        logg::Write("depth: D3D11 OMSet hit dsv=%p", dsv);
    }
    ID3D11Resource* res = nullptr;
    dsv->GetResource(&res);
    if (!res)
        return;
    ID3D11Texture2D* tex = nullptr;
    if (FAILED(res->QueryInterface(__uuidof(ID3D11Texture2D), reinterpret_cast<void**>(&tex))) || !tex) {
        logg::Write("depth: D3D11 QI texture failed");
        res->Release();
        return;
    }
    D3D11_TEXTURE2D_DESC td = {};
    tex->GetDesc(&td);
    const unsigned tw = g_targetW.load(std::memory_order_relaxed);
    const unsigned th = g_targetH.load(std::memory_order_relaxed);
    if ((!hasColor && tw && th) || (tw && th && (td.Width != tw || td.Height != th))) {
        tex->Release();
        res->Release();
        return;
    }
    const DXGI_FORMAT srvFmt = DepthSrvFormat(td.Format);
    if (td.SampleDesc.Count != 1 || td.ArraySize != 1 || srvFmt == DXGI_FORMAT_UNKNOWN) {
        logg::Write("depth: D3D11 skip fmt=%u samples=%u array=%u srv=%u", (unsigned)td.Format,
                    td.SampleDesc.Count, td.ArraySize, (unsigned)srvFmt);
        tex->Release();
        res->Release();
        return;
    }

    {
        std::lock_guard<std::mutex> lk(g_mutex);
        if (g_d3d11Tex == tex && g_d3d11Srv && g_d3d11Info.width == td.Width &&
            g_d3d11Info.height == td.Height && g_d3d11Info.srvFormat == srvFmt) {
            tex->Release();
            res->Release();
            return;
        }
    }

    ID3D11Device* dev = nullptr;
    dsv->GetDevice(&dev);
    if (!dev) {
        tex->Release();
        res->Release();
        return;
    }
    D3D11_SHADER_RESOURCE_VIEW_DESC sd = {};
    sd.Format = srvFmt;
    sd.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
    sd.Texture2D.MipLevels = 1;
    ID3D11ShaderResourceView* srv = nullptr;
    if (FAILED(dev->CreateShaderResourceView(tex, &sd, &srv))) {
        logg::Write("depth: D3D11 CreateSRV failed srvFmt=%u texFmt=%u", (unsigned)srvFmt,
                    (unsigned)td.Format);
        dev->Release();
        tex->Release();
        res->Release();
        return;
    }

    {
        std::lock_guard<std::mutex> lk(g_mutex);
        if (g_d3d11Srv)
            g_d3d11Srv->Release();
        if (g_d3d11Tex)
            g_d3d11Tex->Release();
        g_d3d11Srv = srv;
        g_d3d11Tex = tex; // transfer the QI reference to the cache
        g_d3d11Info.width = td.Width;
        g_d3d11Info.height = td.Height;
        g_d3d11Info.srvFormat = srvFmt;
        g_d3d11Info.valid = true;
        char buf[128];
        std::snprintf(buf, sizeof(buf), "depth: D3D11 captured %ux%u fmt=%u", td.Width, td.Height,
                      static_cast<unsigned>(srvFmt));
        g_status = buf;
    }
    dev->Release();
    res->Release();
}

void STDMETHODCALLTYPE OMSetRenderTargetsHook(ID3D11DeviceContext* ctx, UINT numViews,
                                              ID3D11RenderTargetView* const* rtvs,
                                              ID3D11DepthStencilView* dsv)
{
    if (!DepthEffectsEnabled()) {
        if (g_origOMS)
            g_origOMS(ctx, numViews, rtvs, dsv);
        return;
    }
    CaptureD3D11(dsv, numViews > 0);
    if (g_origOMS)
        g_origOMS(ctx, numViews, rtvs, dsv);
}

void STDMETHODCALLTYPE OMSetRenderTargetsAndUAVHook(ID3D11DeviceContext* ctx, UINT numViews,
                                                    ID3D11RenderTargetView* const* rtvs,
                                                    ID3D11DepthStencilView* dsv, UINT uavStart, UINT numUavs,
                                                    ID3D11UnorderedAccessView* const* uavs,
                                                    const UINT* initialCounts)
{
    if (!DepthEffectsEnabled()) {
        if (g_origOMSUAV)
            g_origOMSUAV(ctx, numViews, rtvs, dsv, uavStart, numUavs, uavs, initialCounts);
        return;
    }
    CaptureD3D11(dsv, numViews > 0);
    if (g_origOMSUAV)
        g_origOMSUAV(ctx, numViews, rtvs, dsv, uavStart, numUavs, uavs, initialCounts);
}

// ---------------------------------------------------------------------------
// D3D12
// ---------------------------------------------------------------------------
using CreateDSVFn = void(STDMETHODCALLTYPE*)(ID3D12Device*, ID3D12Resource*,
                                             const D3D12_DEPTH_STENCIL_VIEW_DESC*,
                                             D3D12_CPU_DESCRIPTOR_HANDLE);
using OMSetRenderTargets12Fn = void(STDMETHODCALLTYPE*)(ID3D12GraphicsCommandList*, UINT,
                                                       const D3D12_CPU_DESCRIPTOR_HANDLE*, BOOL,
                                                       const D3D12_CPU_DESCRIPTOR_HANDLE*);
using ResourceBarrier12Fn = void(STDMETHODCALLTYPE*)(ID3D12GraphicsCommandList*, UINT,
                                                     const D3D12_RESOURCE_BARRIER*);

CreateDSVFn g_origCreateDSV = nullptr;
OMSetRenderTargets12Fn g_origOMS12 = nullptr;
ResourceBarrier12Fn g_origBarrier12 = nullptr;
std::atomic<bool> g_d3d12Installed{ false };

struct Entry {
    ID3D12Resource* resource = nullptr;
    Info info;
};

std::unordered_map<size_t, Entry> g_entries;
ID3D12Resource* g_d3d12Current = nullptr;
Info g_d3d12Info;
std::atomic<unsigned> g_d3d12State{ 0 };

void STDMETHODCALLTYPE CreateDSVHook(ID3D12Device* device, ID3D12Resource* resource,
                                     const D3D12_DEPTH_STENCIL_VIEW_DESC* desc,
                                     D3D12_CPU_DESCRIPTOR_HANDLE dest)
{
    if (g_origCreateDSV)
        g_origCreateDSV(device, resource, desc, dest);
    if (!resource || !dest.ptr)
        return;
    D3D12_RESOURCE_DESC rd = {};
    resource->GetDesc(&rd);
    if (rd.Dimension != D3D12_RESOURCE_DIMENSION_TEXTURE2D || rd.SampleDesc.Count != 1 ||
        rd.DepthOrArraySize != 1)
        return;
    const DXGI_FORMAT dsvFmt = desc ? desc->Format : rd.Format;
    const DXGI_FORMAT srvFmt = DepthSrvFormat(dsvFmt);
    if (srvFmt == DXGI_FORMAT_UNKNOWN)
        return;
    Entry e;
    e.resource = resource;
    resource->AddRef();
    e.info.width = static_cast<unsigned>(rd.Width);
    e.info.height = rd.Height;
    e.info.srvFormat = srvFmt;
    e.info.valid = true;
    std::lock_guard<std::mutex> lk(g_mutex);
    auto it = g_entries.find(static_cast<size_t>(dest.ptr));
    if (it != g_entries.end() && it->second.resource)
        it->second.resource->Release();
    g_entries[static_cast<size_t>(dest.ptr)] = e;
}

void STDMETHODCALLTYPE OMSetRenderTargets12Hook(ID3D12GraphicsCommandList* list, UINT numRtvs,
                                                const D3D12_CPU_DESCRIPTOR_HANDLE* rtvs, BOOL singleHandle,
                                                const D3D12_CPU_DESCRIPTOR_HANDLE* dsv)
{
    if (!DepthEffectsEnabled()) {
        if (g_origOMS12)
            g_origOMS12(list, numRtvs, rtvs, singleHandle, dsv);
        return;
    }
    if (dsv && dsv->ptr) {
        std::lock_guard<std::mutex> lk(g_mutex);
        auto it = g_entries.find(static_cast<size_t>(dsv->ptr));
        if (it != g_entries.end() && it->second.resource) {
            const unsigned tw = g_targetW.load(std::memory_order_relaxed);
            const unsigned th = g_targetH.load(std::memory_order_relaxed);
            bool usable = true;
            if (tw && th && (it->second.info.width != tw || it->second.info.height != th))
                usable = false;
            if (numRtvs == 0 && tw && th)
                usable = false;
            if (usable) {
                if (g_d3d12Current)
                    g_d3d12Current->Release();
                it->second.resource->AddRef();
                g_d3d12Current = it->second.resource;
                g_d3d12Info = it->second.info;
                g_d3d12State.store(static_cast<unsigned>(D3D12_RESOURCE_STATE_DEPTH_WRITE),
                                   std::memory_order_relaxed);
                char buf[128];
                std::snprintf(buf, sizeof(buf), "depth: D3D12 captured %ux%u fmt=%u", g_d3d12Info.width,
                              g_d3d12Info.height, static_cast<unsigned>(g_d3d12Info.srvFormat));
                g_status = buf;
            }
        }
    }
    if (g_origOMS12)
        g_origOMS12(list, numRtvs, rtvs, singleHandle, dsv);
}

void STDMETHODCALLTYPE ResourceBarrier12Hook(ID3D12GraphicsCommandList* list, UINT count,
                                             const D3D12_RESOURCE_BARRIER* barriers)
{
    if (g_origBarrier12)
        g_origBarrier12(list, count, barriers);
    if (!DepthEffectsEnabled() || !barriers || !count)
        return;
    ID3D12Resource* current = nullptr;
    {
        std::lock_guard<std::mutex> lk(g_mutex);
        current = g_d3d12Current;
        if (current)
            current->AddRef();
    }
    if (!current)
        return;
    for (UINT i = 0; i < count; ++i) {
        const auto& b = barriers[i];
        if (b.Type == D3D12_RESOURCE_BARRIER_TYPE_TRANSITION && b.Transition.pResource == current)
            g_d3d12State.store(static_cast<unsigned>(b.Transition.StateAfter), std::memory_order_relaxed);
    }
    current->Release();
}

} // namespace

void InstallD3D11(ID3D11DeviceContext* context)
{
    if (!context || g_d3d11Installed.exchange(true))
        return;
    void** vt = *reinterpret_cast<void***>(context);
    if (!vt) {
        g_d3d11Installed.store(false);
        return;
    }
    LPVOID tramp = nullptr;
    if (MH_CreateHook(vt[33], reinterpret_cast<void*>(&OMSetRenderTargetsHook), &tramp) == MH_OK) {
        g_origOMS = reinterpret_cast<OMSetRenderTargetsFn>(tramp);
        MH_EnableHook(vt[33]);
        logg::Write("depth: D3D11 OMSetRenderTargets hook installed");
    } else {
        logg::Write("depth: D3D11 OMSetRenderTargets hook failed");
    }
    tramp = nullptr;
    if (MH_CreateHook(vt[34], reinterpret_cast<void*>(&OMSetRenderTargetsAndUAVHook), &tramp) == MH_OK) {
        g_origOMSUAV = reinterpret_cast<OMSetRenderTargetsAndUAVFn>(tramp);
        MH_EnableHook(vt[34]);
        logg::Write("depth: D3D11 OMSetRenderTargetsAndUAV hook installed");
    }
}

void InstallD3D12(ID3D12Device* device)
{
    if (!device || g_d3d12Installed.exchange(true))
        return;
    void** vt = *reinterpret_cast<void***>(device);
    if (!vt) {
        g_d3d12Installed.store(false);
        return;
    }
    LPVOID tramp = nullptr;
    if (MH_CreateHook(vt[21], reinterpret_cast<void*>(&CreateDSVHook), &tramp) == MH_OK) {
        g_origCreateDSV = reinterpret_cast<CreateDSVFn>(tramp);
        MH_EnableHook(vt[21]);
        logg::Write("depth: D3D12 CreateDepthStencilView hook installed");
    }

    // Hook the command-list methods through a throw-away list. They are
    // class-wide code, so the game's lists inherit the detours.
    ID3D12CommandAllocator* alloc = nullptr;
    ID3D12GraphicsCommandList* list = nullptr;
    if (SUCCEEDED(device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&alloc))) &&
        alloc &&
        SUCCEEDED(device->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, alloc, nullptr,
                                            IID_PPV_ARGS(&list))) &&
        list) {
        void** lvt = *reinterpret_cast<void***>(list);
        tramp = nullptr;
        if (MH_CreateHook(lvt[46], reinterpret_cast<void*>(&OMSetRenderTargets12Hook), &tramp) == MH_OK) {
            g_origOMS12 = reinterpret_cast<OMSetRenderTargets12Fn>(tramp);
            MH_EnableHook(lvt[46]);
        }
        tramp = nullptr;
        if (MH_CreateHook(lvt[26], reinterpret_cast<void*>(&ResourceBarrier12Hook), &tramp) == MH_OK) {
            g_origBarrier12 = reinterpret_cast<ResourceBarrier12Fn>(tramp);
            MH_EnableHook(lvt[26]);
        }
        list->Close();
        list->Release();
    }
    if (alloc)
        alloc->Release();
}

bool GetD3D11(ID3D11ShaderResourceView** srv, Info* info)
{
    if (!srv)
        return false;
    *srv = nullptr;
    std::lock_guard<std::mutex> lk(g_mutex);
    if (!g_d3d11Srv || !g_d3d11Info.valid)
        return false;
    g_d3d11Srv->AddRef();
    *srv = g_d3d11Srv;
    if (info)
        *info = g_d3d11Info;
    return true;
}

bool GetD3D12(ID3D12Resource** resource, Info* info, D3D12_RESOURCE_STATES* state)
{
    if (!resource)
        return false;
    *resource = nullptr;
    std::lock_guard<std::mutex> lk(g_mutex);
    if (!g_d3d12Current || !g_d3d12Info.valid)
        return false;
    g_d3d12Current->AddRef();
    *resource = g_d3d12Current;
    if (info)
        *info = g_d3d12Info;
    if (state)
        *state = static_cast<D3D12_RESOURCE_STATES>(g_d3d12State.load(std::memory_order_relaxed));
    return true;
}

const char* Status()
{
    std::lock_guard<std::mutex> lk(g_mutex);
    return g_status.c_str();
}

void SetTargetSize(unsigned width, unsigned height)
{
    g_targetW.store(width, std::memory_order_relaxed);
    g_targetH.store(height, std::memory_order_relaxed);
}

} // namespace depth
} // namespace cfx
