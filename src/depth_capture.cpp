#include "depth_capture.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <string>
#include <unordered_map>
#include <unordered_set>

#include <MinHook.h>

#include "filter.h"
#include "logg.h"

namespace cfx {
namespace depth {
namespace {

// A scene depth buffer is bound for almost every opaque draw. A post-process,
// thumbnail or shadow depth is bound once or twice. Picking the most-bound
// colour+depth target of the frame is how ReShade's depth detection works, and
// it is what stops us from sampling a recycled render target that only happens
// to match the output size.
constexpr unsigned kMinBinds = 6;
constexpr unsigned kRecheckFrames = 120;
constexpr unsigned kStaleFrames = 240;
constexpr size_t kMaxEntries = 256;

std::mutex g_mutex;
std::string g_status = "depth: inactive";
std::atomic<unsigned> g_targetW{ 0 };
std::atomic<unsigned> g_targetH{ 0 };
unsigned g_frame = 0;

DXGI_FORMAT DepthSrvFormat(DXGI_FORMAT f)
{
    switch (f) {
    case DXGI_FORMAT_D32_FLOAT:
    case DXGI_FORMAT_R32_TYPELESS:
        return DXGI_FORMAT_R32_FLOAT;
    case DXGI_FORMAT_D24_UNORM_S8_UINT:
    case DXGI_FORMAT_R24G8_TYPELESS:
        return DXGI_FORMAT_R24_UNORM_X8_TYPELESS;
    case DXGI_FORMAT_D32_FLOAT_S8X24_UINT:
    case DXGI_FORMAT_R32G8X24_TYPELESS:
        return DXGI_FORMAT_R32_FLOAT_X8X24_TYPELESS;
    case DXGI_FORMAT_D16_UNORM:
    case DXGI_FORMAT_R16_TYPELESS:
        return DXGI_FORMAT_R16_UNORM;
    default:
        return DXGI_FORMAT_UNKNOWN;
    }
}

bool DepthEffectsEnabled()
{
    return cfx::g_settings.depthEnabled &&
           (cfx::g_settings.depthFog > 0.001f || cfx::g_settings.depthSkyTint > 0.001f ||
            cfx::g_settings.depthDofEnabled);
}

// The scene depth is often rendered below the swap-chain resolution (TSR,
// DLSS, dynamic resolution), so an exact size match rejects the real scene.
// Accept anything with the same aspect ratio and a sane area instead; shadow
// atlases are square/oblong and are already excluded because they are bound
// without a colour render target.
bool SizeAcceptable(unsigned w, unsigned h)
{
    const unsigned tw = g_targetW.load(std::memory_order_relaxed);
    const unsigned th = g_targetH.load(std::memory_order_relaxed);
    if (!tw || !th || !w || !h)
        return false;
    const double aspect = static_cast<double>(tw) / static_cast<double>(th);
    const double a = static_cast<double>(w) / static_cast<double>(h);
    if (std::fabs(a - aspect) > 0.02 * aspect)
        return false;
    const double area = static_cast<double>(w) * static_cast<double>(h);
    const double out = static_cast<double>(tw) * static_cast<double>(th);
    return area * 4.0 >= out && area <= out * 4.0;
}

// Only keep depth targets that could be the scene depth. This bounds how many
// resources we hold references to (a full-res depth is ~14 MB).
bool WorthHolding(unsigned w, unsigned h)
{
    if (!w || !h)
        return false;
    const unsigned tw = g_targetW.load(std::memory_order_relaxed);
    const unsigned th = g_targetH.load(std::memory_order_relaxed);
    if (tw && th)
        return SizeAcceptable(w, h);
    return w >= 640 && h >= 360;
}

struct Entry {
    Info info;
    unsigned count = 0;
    unsigned lastFrame = 0;
    unsigned resolvedFrame = 0;
    unsigned resolvedW = 0;
    unsigned resolvedH = 0;
    ID3D11Texture2D* tex = nullptr;              // D3D11 (held)
    ID3D11ShaderResourceView* srv = nullptr;     // D3D11 (held)
    ID3D12Resource* res = nullptr;               // D3D12 (held)
};

void ReleaseEntry(Entry& e)
{
    if (e.srv) {
        e.srv->Release();
        e.srv = nullptr;
    }
    if (e.tex) {
        e.tex->Release();
        e.tex = nullptr;
    }
    if (e.res) {
        e.res->Release();
        e.res = nullptr;
    }
}

template <typename Map>
void PruneLocked(Map& map)
{
    for (auto it = map.begin(); it != map.end();) {
        if (it->second.lastFrame + kStaleFrames < g_frame) {
            ReleaseEntry(it->second);
            it = map.erase(it);
        } else {
            ++it;
        }
    }
    while (map.size() > kMaxEntries) {
        auto oldest = map.begin();
        for (auto it = map.begin(); it != map.end(); ++it) {
            if (it->second.lastFrame < oldest->second.lastFrame)
                oldest = it;
        }
        ReleaseEntry(oldest->second);
        map.erase(oldest);
    }
}

Entry* PickBestLocked(std::unordered_map<size_t, Entry>& map, unsigned* countOut)
{
    Entry* best = nullptr;
    unsigned bestCount = 0;
    for (auto& kv : map) {
        if (!kv.second.info.valid || !kv.second.info.width)
            continue;
        if (kv.second.count > bestCount) {
            bestCount = kv.second.count;
            best = &kv.second;
        }
    }
    if (countOut)
        *countOut = bestCount;
    return best;
}

void ResetCountsLocked(std::unordered_map<size_t, Entry>& map)
{
    for (auto& kv : map)
        kv.second.count = 0;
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

std::unordered_map<size_t, Entry> g_e11;
ID3D11ShaderResourceView* g_active11 = nullptr;
Info g_activeInfo11;
unsigned g_miss11 = 0;

bool CaptureD3D11Locked(ID3D11DepthStencilView* dsv, bool hasColor)
{
    const size_t key = reinterpret_cast<size_t>(dsv);
    auto it = g_e11.find(key);
    const unsigned tw = g_targetW.load(std::memory_order_relaxed);
    const unsigned th = g_targetH.load(std::memory_order_relaxed);
    // Resolve on first use, when the output size changes (the first frames
    // have no size yet), and occasionally afterwards in case the game
    // recycled the descriptor for another texture.
    const bool wantResolve = it == g_e11.end() || it->second.resolvedW != tw ||
                             it->second.resolvedH != th ||
                             g_frame - it->second.resolvedFrame > kRecheckFrames;
    if (!wantResolve) {
        Entry& e = it->second;
        e.lastFrame = g_frame;
        if (e.info.valid && hasColor)
            e.count++;
        return e.info.valid;
    }

    ID3D11Resource* res = nullptr;
    dsv->GetResource(&res);
    if (!res)
        return false;
    ID3D11Texture2D* tex = nullptr;
    const bool qi = SUCCEEDED(res->QueryInterface(__uuidof(ID3D11Texture2D), reinterpret_cast<void**>(&tex))) && tex;
    res->Release();
    if (!qi)
        return false;

    D3D11_TEXTURE2D_DESC td = {};
    tex->GetDesc(&td);
    const DXGI_FORMAT srvFmt = DepthSrvFormat(td.Format);

    bool usable = td.SampleDesc.Count == 1 && td.ArraySize == 1 && SizeAcceptable(td.Width, td.Height) &&
                  srvFmt != DXGI_FORMAT_UNKNOWN;

    Entry e;
    e.lastFrame = g_frame;
    e.resolvedFrame = g_frame;
    e.resolvedW = tw;
    e.resolvedH = th;
    if (usable) {
        ID3D11Device* dev = nullptr;
        dsv->GetDevice(&dev);
        ID3D11ShaderResourceView* srv = nullptr;
        if (dev) {
            D3D11_SHADER_RESOURCE_VIEW_DESC sd = {};
            sd.Format = srvFmt;
            sd.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
            sd.Texture2D.MipLevels = 1;
            if (FAILED(dev->CreateShaderResourceView(tex, &sd, &srv)))
                srv = nullptr;
            dev->Release();
        }
        if (srv) {
            e.info.width = td.Width;
            e.info.height = td.Height;
            e.info.srvFormat = srvFmt;
            e.info.valid = true;
            e.srv = srv;
            e.tex = tex; // transfer the reference
            e.count = hasColor ? 1 : 0;
            if (it != g_e11.end()) {
                ReleaseEntry(it->second);
                it->second = e;
            } else {
                g_e11[key] = e;
            }
            return true;
        }
    }
    tex->Release();
    if (it != g_e11.end()) {
        ReleaseEntry(it->second);
        it->second = e;
    } else {
        g_e11[key] = e;
    }
    return false;
}

void CaptureD3D11(ID3D11DepthStencilView* dsv, bool hasColor)
{
    if (!dsv)
        return;
    std::lock_guard<std::mutex> lk(g_mutex);
    CaptureD3D11Locked(dsv, hasColor);
}

void STDMETHODCALLTYPE OMSetRenderTargetsHook(ID3D11DeviceContext* ctx, UINT numViews,
                                              ID3D11RenderTargetView* const* rtvs,
                                              ID3D11DepthStencilView* dsv)
{
    if (DepthEffectsEnabled())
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
    if (DepthEffectsEnabled())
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

std::unordered_map<size_t, Entry> g_e12;                 // key: DSV descriptor pointer
std::unordered_map<size_t, unsigned> g_state12;          // key: resource pointer
std::unordered_set<size_t> g_held12;                     // resources we hold an AddRef on
ID3D12Resource* g_active12 = nullptr;
Info g_activeInfo12;
D3D12_RESOURCE_STATES g_activeState12 = D3D12_RESOURCE_STATE_DEPTH_WRITE;
unsigned g_miss12 = 0;
unsigned g_warnFrame = 0;
std::atomic<unsigned> g_createCalls{ 0 };
std::atomic<unsigned> g_omsCalls{ 0 };

// Engines such as UE5 copy the DSV descriptor into a per-frame heap before
// binding it, so the handle seen by OMSetRenderTargets is not the one seen by
// CreateDepthStencilView and bind counting can never match. Score candidates
// by format and area instead: the scene depth is the largest 32-bit depth
// target with the output aspect ratio. 16-bit depths are shadow maps.
int DepthScore(const Entry& e)
{
    int s = 0;
    switch (e.info.srvFormat) {
    case DXGI_FORMAT_R32_FLOAT:
        s = 300;
        break;
    case DXGI_FORMAT_R32_FLOAT_X8X24_TYPELESS:
        s = 280;
        break;
    case DXGI_FORMAT_R24_UNORM_X8_TYPELESS:
        s = 180;
        break;
    case DXGI_FORMAT_R16_UNORM:
        s = 60;
        break;
    default:
        s = 0;
        break;
    }
    const unsigned long long area =
        static_cast<unsigned long long>(e.info.width) * static_cast<unsigned long long>(e.info.height);
    s += static_cast<int>(std::min<unsigned long long>(area / 8192ull, 300ull));
    return s;
}

Entry* PickBest12Locked()
{
    Entry* best = nullptr;
    int bestScore = -1;
    for (auto& kv : g_e12) {
        Entry& e = kv.second;
        if (!e.info.valid || !e.res || !e.info.width)
            continue;
        const int s = DepthScore(e);
        if (s > bestScore || (s == bestScore && best && reinterpret_cast<size_t>(e.res) <
                                                        reinterpret_cast<size_t>(best->res))) {
            bestScore = s;
            best = &e;
        }
    }
    return best;
}

void STDMETHODCALLTYPE CreateDSVHook(ID3D12Device* device, ID3D12Resource* resource,
                                     const D3D12_DEPTH_STENCIL_VIEW_DESC* desc,
                                     D3D12_CPU_DESCRIPTOR_HANDLE dest)
{
    if (g_origCreateDSV)
        g_origCreateDSV(device, resource, desc, dest);
    g_createCalls.fetch_add(1, std::memory_order_relaxed);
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
    if (!WorthHolding(static_cast<unsigned>(rd.Width), static_cast<unsigned>(rd.Height)))
        return;

    std::lock_guard<std::mutex> lk(g_mutex);
    const size_t key = static_cast<size_t>(dest.ptr);
    if (rd.DepthOrArraySize == 1 && g_createCalls.load(std::memory_order_relaxed) <= 40) {
        logg::Write("depth: 2D dsv %ux%u texFmt=%u dsvFmt=%u srvFmt=%u", static_cast<unsigned>(rd.Width),
                    static_cast<unsigned>(rd.Height), static_cast<unsigned>(rd.Format),
                    static_cast<unsigned>(dsvFmt), static_cast<unsigned>(srvFmt));
    }
    auto it = g_e12.find(key);
    if (it != g_e12.end()) {
        ReleaseEntry(it->second);
        it->second = Entry{};
    }
    Entry& e = g_e12[key];
    e.res = resource;
    resource->AddRef();
    g_held12.insert(reinterpret_cast<size_t>(resource));
    e.info.width = static_cast<unsigned>(rd.Width);
    e.info.height = rd.Height;
    e.info.srvFormat = srvFmt;
    e.info.valid = true;
    e.resolvedFrame = g_frame;
    e.lastFrame = g_frame;
}

void STDMETHODCALLTYPE OMSetRenderTargets12Hook(ID3D12GraphicsCommandList* list, UINT numRtvs,
                                                const D3D12_CPU_DESCRIPTOR_HANDLE* rtvs, BOOL singleHandle,
                                                const D3D12_CPU_DESCRIPTOR_HANDLE* dsv)
{
    g_omsCalls.fetch_add(1, std::memory_order_relaxed);
    if (DepthEffectsEnabled() && dsv && dsv->ptr && numRtvs > 0) {
        std::lock_guard<std::mutex> lk(g_mutex);
        auto it = g_e12.find(static_cast<size_t>(dsv->ptr));
        if (it != g_e12.end() && it->second.info.valid) {
            Entry& e = it->second;
            if (SizeAcceptable(e.info.width, e.info.height)) {
                e.count++;
                e.lastFrame = g_frame;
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
    std::lock_guard<std::mutex> lk(g_mutex);
    for (UINT i = 0; i < count; ++i) {
        const auto& b = barriers[i];
        if (b.Type != D3D12_RESOURCE_BARRIER_TYPE_TRANSITION || !b.Transition.pResource)
            continue;
        const size_t key = reinterpret_cast<size_t>(b.Transition.pResource);
        if (g_held12.find(key) != g_held12.end())
            g_state12[key] = static_cast<unsigned>(b.Transition.StateAfter);
    }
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
    std::string toLog;
    bool ok = false;
    {
        std::lock_guard<std::mutex> lk(g_mutex);
        unsigned bestCount = 0;
        Entry* best = PickBestLocked(g_e11, &bestCount);
        if (!best || bestCount < kMinBinds) {
            // Fall back to the same size/format scoring as D3D12: some engines
            // never bind a depth-stencil view the way we can see.
            Entry* scored = nullptr;
            int bestScore = 0;
            for (auto& kv : g_e11) {
                if (!kv.second.info.valid || !kv.second.srv)
                    continue;
                const int s = DepthScore(kv.second);
                if (s > bestScore) {
                    bestScore = s;
                    scored = &kv.second;
                }
            }
            if (scored) {
                best = scored;
                bestCount = 0;
            }
        }
        if (best && best->srv) {
            best->lastFrame = g_frame;
            g_miss11 = 0;
            if (g_active11 != best->srv) {
                if (g_active11)
                    g_active11->Release();
                g_active11 = best->srv;
                g_active11->AddRef();
                g_activeInfo11 = best->info;
                char buf[160];
                std::snprintf(buf, sizeof(buf), "depth: D3D11 %ux%u fmt=%u%s",
                              g_activeInfo11.width, g_activeInfo11.height,
                              static_cast<unsigned>(g_activeInfo11.srvFormat),
                              bestCount ? " (scene)" : "");
                g_status = buf;
                toLog = buf;
            }
        } else if (g_active11 && ++g_miss11 > 2) {
            g_active11->Release();
            g_active11 = nullptr;
            g_activeInfo11 = Info{};
            g_status = "depth: D3D11 inactive";
            toLog = g_status;
        }
        if (g_active11) {
            g_active11->AddRef();
            *srv = g_active11;
            if (info)
                *info = g_activeInfo11;
            ok = true;
        }
        ResetCountsLocked(g_e11);
        ++g_frame;
        PruneLocked(g_e11);
    }
    if (!toLog.empty())
        logg::Write("%s", toLog.c_str());
    return ok;
}

bool GetD3D12(ID3D12Resource** resource, Info* info, D3D12_RESOURCE_STATES* state)
{
    if (!resource)
        return false;
    *resource = nullptr;
    std::string toLog;
    bool ok = false;
    {
        std::lock_guard<std::mutex> lk(g_mutex);
        Entry* best = PickBest12Locked();
        if (!best && g_frame - g_warnFrame >= 300) {
            g_warnFrame = g_frame;
            char buf[192];
            std::snprintf(buf, sizeof(buf),
                          "depth: no scene depth view yet (%u candidates, output %ux%u, "
                          "dsvCalls=%u omsCalls=%u)",
                          static_cast<unsigned>(g_e12.size()),
                          g_targetW.load(std::memory_order_relaxed),
                          g_targetH.load(std::memory_order_relaxed),
                          g_createCalls.load(std::memory_order_relaxed),
                          g_omsCalls.load(std::memory_order_relaxed));
            toLog = buf;
        }
        if (best && best->res) {
            best->lastFrame = g_frame; // keep the chosen view alive
            // Stay on the current view unless another one is clearly better;
            // flipping between equally good candidates would make the fog
            // pulse every frame.
            bool keepActive = false;
            if (g_active12) {
                for (auto& kv : g_e12) {
                    if (kv.second.res == g_active12) {
                        keepActive = DepthScore(kv.second) + 20 >= DepthScore(*best);
                        kv.second.lastFrame = g_frame;
                        break;
                    }
                }
            }
            g_miss12 = 0;
            if (!keepActive && g_active12 != best->res) {
                if (g_active12)
                    g_active12->Release();
                g_active12 = best->res;
                g_active12->AddRef();
                g_activeInfo12 = best->info;
                auto st = g_state12.find(reinterpret_cast<size_t>(g_active12));
                g_activeState12 = st != g_state12.end()
                                      ? static_cast<D3D12_RESOURCE_STATES>(st->second)
                                      : D3D12_RESOURCE_STATE_DEPTH_WRITE;
                char buf[160];
                std::snprintf(buf, sizeof(buf), "depth: D3D12 %ux%u fmt=%u (scene)",
                              g_activeInfo12.width, g_activeInfo12.height,
                              static_cast<unsigned>(g_activeInfo12.srvFormat));
                g_status = buf;
                toLog = buf;
            }
        } else if (g_active12 && ++g_miss12 > 2) {
            g_active12->Release();
            g_active12 = nullptr;
            g_activeInfo12 = Info{};
            g_activeState12 = D3D12_RESOURCE_STATE_DEPTH_WRITE;
            g_status = "depth: D3D12 inactive";
            toLog = g_status;
        }
        if (g_active12) {
            g_active12->AddRef();
            *resource = g_active12;
            if (info)
                *info = g_activeInfo12;
            if (state)
                *state = g_activeState12;
            ok = true;
        }
        ResetCountsLocked(g_e12);
        ++g_frame;
        PruneLocked(g_e12);
        // Keep the state set in sync with the resources we still hold.
        g_held12.clear();
        for (const auto& kv : g_e12) {
            if (kv.second.res)
                g_held12.insert(reinterpret_cast<size_t>(kv.second.res));
        }
        for (auto it = g_state12.begin(); it != g_state12.end();) {
            if (g_held12.find(it->first) == g_held12.end())
                it = g_state12.erase(it);
            else
                ++it;
        }
    }
    if (!toLog.empty())
        logg::Write("%s", toLog.c_str());
    return ok;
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


