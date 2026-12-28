#include "depth_capture.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <limits>
#include <mutex>
#include <string>
#include <unordered_map>
#include <unordered_set>

#include <MinHook.h>

#include "filter.h"
#include "game_hdr.h"
#include "game_hdr_d3d12.h"
#include "logg.h"
#include "resource_upgrade.h"

namespace cfx {
namespace depth {
namespace {

// A scene depth buffer is bound for almost every opaque draw. A post-process,
// thumbnail or shadow depth is bound once or twice. Picking the most-bound
// colour+depth target of the frame is how ReShade's depth detection works, and
// it is what stops us from sampling a recycled render target that only happens
// to match the output size.
constexpr unsigned kStaleFrames = 240;
constexpr unsigned kMinBinds = 6;
constexpr size_t kMaxEntries = 8;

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
    return cfx::g_settings.debugView == 3 ||
           (cfx::g_settings.depthEnabled &&
            (cfx::g_settings.depthFog > 0.001f || cfx::g_settings.depthSkyTint > 0.001f ||
             cfx::g_settings.depthDofEnabled));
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
    ID3D12Device* device = nullptr;             // D3D12 owner (held)
    D3D12_RESOURCE_FLAGS resourceFlags = D3D12_RESOURCE_FLAG_NONE;
    D3D12_RESOURCE_STATES resourceState = D3D12_RESOURCE_STATE_COMMON;
    bool resourceStateKnown = false;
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
    if (e.device) {
        e.device->Release();
        e.device = nullptr;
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
                             it->second.resolvedH != th;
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
using CreateCommittedResourceFn = HRESULT(STDMETHODCALLTYPE*)(
    ID3D12Device*, const D3D12_HEAP_PROPERTIES*, D3D12_HEAP_FLAGS, const D3D12_RESOURCE_DESC*,
    D3D12_RESOURCE_STATES, const D3D12_CLEAR_VALUE*, REFIID, void**);
using CreatePlacedResourceFn = HRESULT(STDMETHODCALLTYPE*)(
    ID3D12Device*, ID3D12Heap*, UINT64, const D3D12_RESOURCE_DESC*, D3D12_RESOURCE_STATES,
    const D3D12_CLEAR_VALUE*, REFIID, void**);
using OMSetRenderTargets12Fn = void(STDMETHODCALLTYPE*)(ID3D12GraphicsCommandList*, UINT,
                                                       const D3D12_CPU_DESCRIPTOR_HANDLE*, BOOL,
                                                       const D3D12_CPU_DESCRIPTOR_HANDLE*);
using ResourceBarrier12Fn = void(STDMETHODCALLTYPE*)(ID3D12GraphicsCommandList*, UINT,
                                                     const D3D12_RESOURCE_BARRIER*);

CreateDSVFn g_origCreateDSV = nullptr;
CreateCommittedResourceFn g_origCreateCommitted = nullptr;
CreatePlacedResourceFn g_origCreatePlaced = nullptr;
OMSetRenderTargets12Fn g_origOMS12 = nullptr;
ResourceBarrier12Fn g_origBarrier12 = nullptr;
std::atomic<bool> g_d3d12Installed{ false };
std::atomic<bool> g_d3d12BarrierHookActive{ false };

std::unordered_map<size_t, Entry> g_e12;                 // key: DSV descriptor pointer
struct ResourceState {
    D3D12_RESOURCE_STATES state = D3D12_RESOURCE_STATE_COMMON;
    D3D12_RESOURCE_FLAGS flags = D3D12_RESOURCE_FLAG_NONE;
    ID3D12Device* device = nullptr; // raw; resource entry owns the COM reference
    unsigned long long recordSequence = 0;
    bool known = false;
};
std::unordered_map<size_t, ResourceState> g_state12;     // key: resource pointer
ID3D12Resource* g_active12 = nullptr;
ID3D12Device* g_activeDevice12 = nullptr;
Info g_activeInfo12;
D3D12_RESOURCE_STATES g_activeState12 = D3D12_RESOURCE_STATE_DEPTH_WRITE;
unsigned g_miss12 = 0;
unsigned g_warnFrame = 0;
std::atomic<unsigned> g_createCalls{ 0 };
std::atomic<unsigned long long> g_barrierSequence{ 0 };

bool PotentialSceneDepth(const D3D12_RESOURCE_DESC& rd)
{
    if (rd.Dimension != D3D12_RESOURCE_DIMENSION_TEXTURE2D || rd.SampleDesc.Count != 1 ||
        rd.DepthOrArraySize != 1 || !(rd.Flags & D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL) ||
        (rd.Flags & D3D12_RESOURCE_FLAG_DENY_SHADER_RESOURCE))
        return false;
    return WorthHolding(static_cast<unsigned>(rd.Width), static_cast<unsigned>(rd.Height));
}

void TrackResourceState(ID3D12Device* device, ID3D12Resource* resource,
                        D3D12_RESOURCE_STATES initial, const D3D12_RESOURCE_DESC& desc)
{
    if (!device || !resource || !PotentialSceneDepth(desc))
        return;
    std::lock_guard<std::mutex> lk(g_mutex);
    ResourceState st;
    st.state = initial;
    st.flags = desc.Flags;
    st.device = device;
    st.recordSequence = g_barrierSequence.load(std::memory_order_relaxed);
    st.known = true;
    g_state12[reinterpret_cast<size_t>(resource)] = st;
    while (g_state12.size() > 256) {
        // Prefer dropping records that do not belong to a live candidate, so a
        // long session cannot evict the state of the active scene depth.
        auto isCandidate = [&](size_t key) {
            for (const auto& kv : g_e12)
                if (reinterpret_cast<size_t>(kv.second.res) == key)
                    return true;
            return false;
        };
        auto oldest = g_state12.end();
        for (auto it = g_state12.begin(); it != g_state12.end(); ++it) {
            if (isCandidate(it->first))
                continue;
            if (oldest == g_state12.end() || it->second.recordSequence < oldest->second.recordSequence)
                oldest = it;
        }
        if (oldest == g_state12.end())
            break;
        g_state12.erase(oldest);
    }
}

HRESULT STDMETHODCALLTYPE CreateCommittedResourceHook(
    ID3D12Device* device, const D3D12_HEAP_PROPERTIES* heapProps, D3D12_HEAP_FLAGS heapFlags,
    const D3D12_RESOURCE_DESC* desc, D3D12_RESOURCE_STATES initialState,
    const D3D12_CLEAR_VALUE* clearValue, REFIID riid, void** resourceOut)
{
    // Game HDR resource upgrade rules transform the creation desc before the
    // real call; non-matching resources pass through untouched. If creating the
    // upgraded resource fails, fall back to the original desc so a rule can
    // never turn into a creation failure for the game.
    D3D12_RESOURCE_DESC newDesc = {};
    D3D12_CLEAR_VALUE newClear = {};
    bool hasNewClear = false;
    const D3D12_RESOURCE_DESC* useDesc = desc;
    const D3D12_CLEAR_VALUE* useClear = clearValue;
    bool paired=false;
    bool upgraded = false;
    DXGI_FORMAT oldFmt = desc ? desc->Format : DXGI_FORMAT_UNKNOWN;
    if (desc && resource_upgrade::IsActive() &&
        resource_upgrade::TransformCreate(desc, clearValue, &newDesc, &newClear, &hasNewClear,&paired)) {
        useDesc = &newDesc;
        if (hasNewClear)
            useClear = &newClear;
        upgraded = true;
    }
    // Publish only one resource to the caller. All barriers, copies and views
    // then use the same physical allocation. The original remains untouched.
    ID3D12Resource* original=nullptr;
    resource_upgrade::Reservation reservation;
    if (paired && upgraded) {
        if (!resourceOut || !heapProps || heapProps->Type!=D3D12_HEAP_TYPE_DEFAULT ||
            heapFlags!=D3D12_HEAP_FLAG_NONE || !IsEqualIID(riid,__uuidof(ID3D12Resource))) {
            upgraded=false;
            useDesc=desc;
            useClear=clearValue;
        } else {
            HRESULT base=g_origCreateCommitted(device,heapProps,heapFlags,desc,initialState,clearValue,
                                                IID_PPV_ARGS(&original));
            if (FAILED(base) || !original) { *resourceOut=nullptr;return FAILED(base)?base:E_FAIL; }
            newDesc.Alignment=0;
            D3D12_RESOURCE_ALLOCATION_INFO info{};
#if defined(_MSC_VER)
            info=device->GetResourceAllocationInfo(0,1,&newDesc);
#else
            device->GetResourceAllocationInfo(&info,0,1,&newDesc);
#endif
            if (!reservation.reserve(info.SizeInBytes)) {
                *resourceOut=original;
                return S_OK;
            }
        }
    }
    HRESULT hr = g_origCreateCommitted
                     ? g_origCreateCommitted(device, heapProps, heapFlags, useDesc, initialState, useClear, riid,
                                             resourceOut)
                     : E_FAIL;
    if (original) {
        auto* target=SUCCEEDED(hr)?static_cast<ID3D12Resource*>(*resourceOut):nullptr;
        if (!reservation.publish(target) || !resource_upgrade::AttachOriginal(target,original)) {
            if (target) target->Release();
            *resourceOut=original;
            logg::Write("clone2d: allocation or pairing failed, retained native resource");
            return S_OK;
        }
        original->Release();
    }
    if (FAILED(hr) && upgraded) {
        logg::Write("resource_upgrade: committed %s -> %s (%ux%u depth=%u) failed hr=0x%08lX; keeping original",
                    resource_upgrade::NameFromFormat(oldFmt), resource_upgrade::NameFromFormat(useDesc->Format),
                    static_cast<unsigned>(useDesc->Width), useDesc->Height, useDesc->DepthOrArraySize,
                    static_cast<unsigned long>(hr));
        if (resourceOut)
            *resourceOut = nullptr;
        useDesc = desc;
        useClear = clearValue;
        upgraded = false;
        hr = g_origCreateCommitted
                 ? g_origCreateCommitted(device, heapProps, heapFlags, useDesc, initialState, useClear, riid,
                                         resourceOut)
                 : E_FAIL;
    }
    if (SUCCEEDED(hr) && useDesc && resourceOut && *resourceOut) {
        ID3D12Resource* resource = nullptr;
        if (SUCCEEDED(reinterpret_cast<IUnknown*>(*resourceOut)->QueryInterface(
                IID_PPV_ARGS(&resource))) && resource) {
            TrackResourceState(device, resource, initialState, *useDesc);
            if (upgraded) {
                if (!paired) resource_upgrade::RegisterResource(resource, oldFmt, useDesc->Format,
                                                   useDesc->Dimension == D3D12_RESOURCE_DIMENSION_TEXTURE3D,
                                                   useDesc->DepthOrArraySize, useDesc->SampleDesc.Count);
                gamehdr::dx12::WatchUeVolume(device,resource,*useDesc);
                gamehdr::ReportResourcesUpgraded(1, 0);
                logg::Write("resource_upgrade: committed %s -> %s (%ux%u depth=%u dim=%d flags=0x%X)",
                            resource_upgrade::NameFromFormat(oldFmt),
                            resource_upgrade::NameFromFormat(useDesc->Format),
                            static_cast<unsigned>(useDesc->Width), useDesc->Height, useDesc->DepthOrArraySize,
                            static_cast<int>(useDesc->Dimension), static_cast<unsigned>(useDesc->Flags));
            } else {
                resource_upgrade::ForgetResource(resource);
                if (useDesc->Dimension == D3D12_RESOURCE_DIMENSION_TEXTURE3D &&
                    useDesc->Format == DXGI_FORMAT_R16G16B16A16_FLOAT)
                    gamehdr::dx12::WatchUeVolume(device, resource, *useDesc);
            }
            resource->Release();
        }
    }
    return hr;
}

HRESULT STDMETHODCALLTYPE CreatePlacedResourceHook(
    ID3D12Device* device, ID3D12Heap* heap, UINT64 heapOffset, const D3D12_RESOURCE_DESC* desc,
    D3D12_RESOURCE_STATES initialState, const D3D12_CLEAR_VALUE* clearValue, REFIID riid,
    void** resourceOut)
{
    D3D12_RESOURCE_DESC newDesc = {};
    D3D12_CLEAR_VALUE newClear = {};
    bool hasNewClear = false;
    const D3D12_RESOURCE_DESC* useDesc = desc;
    const D3D12_CLEAR_VALUE* useClear = clearValue;
    bool upgraded = false;
    DXGI_FORMAT oldFmt = desc ? desc->Format : DXGI_FORMAT_UNKNOWN;
    if (desc && resource_upgrade::IsActive() &&
        resource_upgrade::TransformCreate(desc, clearValue, &newDesc, &newClear, &hasNewClear)) {
        useDesc = &newDesc;
        if (hasNewClear)
            useClear = &newClear;
        upgraded = true;
    }
    // A successful CreatePlacedResource only proves it fits in the heap,
    // not that it fits before the next game allocation.
    if (upgraded) {
        D3D12_RESOURCE_ALLOCATION_INFO original{}, replacement{};
#if defined(_MSC_VER) || !defined(_WIN32)
        original = device->GetResourceAllocationInfo(0,1,desc);
        replacement = device->GetResourceAllocationInfo(0,1,useDesc);
#else
        device->GetResourceAllocationInfo(&original,0,1,desc);
        device->GetResourceAllocationInfo(&replacement,0,1,useDesc);
#endif
        if (original.SizeInBytes == UINT64_MAX || replacement.SizeInBytes > original.SizeInBytes ||
            !replacement.Alignment || heapOffset % replacement.Alignment) {
            useDesc = desc;
            useClear = clearValue;
            upgraded = false;
        }
    }
    HRESULT hr = g_origCreatePlaced
                     ? g_origCreatePlaced(device, heap, heapOffset, useDesc, initialState, useClear, riid,
                                          resourceOut)
                     : E_FAIL;
    if (FAILED(hr) && upgraded) {
        // The engine sized this heap/offset for the original format (e.g. a
        // 32^3 R10G10B10A2 LUT); the FP16 resource does not fit, so keep the
        // original format instead of failing the game's resource creation.
        logg::Write("resource_upgrade: placed %s -> %s (%ux%u depth=%u) failed hr=0x%08lX; keeping original",
                    resource_upgrade::NameFromFormat(oldFmt), resource_upgrade::NameFromFormat(useDesc->Format),
                    static_cast<unsigned>(useDesc->Width), useDesc->Height, useDesc->DepthOrArraySize,
                    static_cast<unsigned long>(hr));
        if (resourceOut)
            *resourceOut = nullptr;
        useDesc = desc;
        useClear = clearValue;
        upgraded = false;
        hr = g_origCreatePlaced
                 ? g_origCreatePlaced(device, heap, heapOffset, useDesc, initialState, useClear, riid,
                                      resourceOut)
                 : E_FAIL;
    }
    if (SUCCEEDED(hr) && useDesc && resourceOut && *resourceOut) {
        ID3D12Resource* resource = nullptr;
        if (SUCCEEDED(reinterpret_cast<IUnknown*>(*resourceOut)->QueryInterface(
                IID_PPV_ARGS(&resource))) && resource) {
            TrackResourceState(device, resource, initialState, *useDesc);
            if (upgraded) {
                resource_upgrade::RegisterResource(resource, oldFmt, useDesc->Format,
                                                   useDesc->Dimension == D3D12_RESOURCE_DIMENSION_TEXTURE3D,
                                                   useDesc->DepthOrArraySize, useDesc->SampleDesc.Count);
                gamehdr::ReportResourcesUpgraded(1, 0);
                logg::Write("resource_upgrade: placed %s -> %s (%ux%u depth=%u dim=%d flags=0x%X)",
                            resource_upgrade::NameFromFormat(oldFmt),
                            resource_upgrade::NameFromFormat(useDesc->Format),
                            static_cast<unsigned>(useDesc->Width), useDesc->Height, useDesc->DepthOrArraySize,
                            static_cast<int>(useDesc->Dimension), static_cast<unsigned>(useDesc->Flags));
            } else {
                resource_upgrade::ForgetResource(resource);
            }
            resource->Release();
        }
    }
    return hr;
}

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
    if (!SizeAcceptable(e.info.width, e.info.height))
        return -1;
    const unsigned tw = g_targetW.load(std::memory_order_relaxed);
    const unsigned th = g_targetH.load(std::memory_order_relaxed);
    const double area = static_cast<double>(e.info.width) * e.info.height;
    const double outputArea = static_cast<double>(tw) * th;
    const double ratio = area / std::max(outputArea, 1.0);
    // Games commonly render at 50-70% per axis before upscaling. Prefer that
    // range over an old, oversized depth target after a resolution change.
    const double scale = std::log2(std::max(ratio, 1e-6));
    s -= static_cast<int>(std::fabs(scale - std::log2(0.45)) * 80.0);
    return s;
}

Entry* PickBest12Locked()
{
    Entry* best = nullptr;
    int bestScore = -1;
    for (auto& kv : g_e12) {
        Entry& e = kv.second;
        if (!e.info.valid || !e.res || !e.device || !e.resourceStateKnown || !e.info.width)
            continue;
        const int s = DepthScore(e);
        if (s > bestScore ||
            (s == bestScore && best && e.resolvedFrame > best->resolvedFrame)) {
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
    if (!PotentialSceneDepth(rd))
        return;
    const DXGI_FORMAT dsvFmt = desc ? desc->Format : rd.Format;
    const DXGI_FORMAT srvFmt = DepthSrvFormat(dsvFmt);
    if (srvFmt == DXGI_FORMAT_UNKNOWN)
        return;
    if (!WorthHolding(static_cast<unsigned>(rd.Width), static_cast<unsigned>(rd.Height)))
        return;

    std::lock_guard<std::mutex> lk(g_mutex);
    const size_t key = reinterpret_cast<size_t>(resource);
    if (rd.DepthOrArraySize == 1 && g_createCalls.load(std::memory_order_relaxed) <= 40) {
        logg::Write("depth: 2D dsv %ux%u texFmt=%u dsvFmt=%u srvFmt=%u", static_cast<unsigned>(rd.Width),
                    static_cast<unsigned>(rd.Height), static_cast<unsigned>(rd.Format),
                    static_cast<unsigned>(dsvFmt), static_cast<unsigned>(srvFmt));
    }
    Entry& e = g_e12[key];
    if (e.res != resource) {
        ReleaseEntry(e);
        e.res = resource;
        resource->AddRef();
        e.device = device;
        device->AddRef();
    }
    e.info.width = static_cast<unsigned>(rd.Width);
    e.info.height = rd.Height;
    e.info.srvFormat = srvFmt;
    e.resourceFlags = rd.Flags;
    const auto stateIt = g_state12.find(reinterpret_cast<size_t>(resource));
    if (stateIt != g_state12.end() && stateIt->second.device == device) {
        e.resourceState = stateIt->second.state;
        e.resourceStateKnown = stateIt->second.known;
        e.info.stateKnown = stateIt->second.known;
    }
    // Unknown initial state is never guessed. A later explicitly consistent
    // transition can make this candidate usable.
    e.info.stateKnown = e.resourceStateKnown;
    e.info.valid = e.resourceStateKnown;
    e.resolvedFrame = g_frame;
    e.lastFrame = g_frame;
    while (g_e12.size() > kMaxEntries) {
        auto victim = g_e12.end();
        int victimScore = std::numeric_limits<int>::max();
        for (auto candidate = g_e12.begin(); candidate != g_e12.end(); ++candidate) {
            if (candidate->second.res == g_active12)
                continue;
            int score = DepthScore(candidate->second);
            if (score < victimScore ||
                (score == victimScore && victim != g_e12.end() &&
                 candidate->second.resolvedFrame < victim->second.resolvedFrame)) {
                victim = candidate;
                victimScore = score;
            }
        }
        if (victim == g_e12.end())
            break;
        const size_t resourceKey = victim->first;
        ReleaseEntry(victim->second);
        g_e12.erase(victim);
        g_state12.erase(resourceKey);
    }
}

void STDMETHODCALLTYPE OMSetRenderTargets12Hook(ID3D12GraphicsCommandList* list, UINT numRtvs,
                                                const D3D12_CPU_DESCRIPTOR_HANDLE* rtvs, BOOL singleHandle,
                                                const D3D12_CPU_DESCRIPTOR_HANDLE* dsv)
{
    if (g_origOMS12)
        g_origOMS12(list, numRtvs, rtvs, singleHandle, dsv);
    gamehdr::dx12::OnOMSetRenderTargets(list, numRtvs, rtvs, singleHandle,dsv);
}

void STDMETHODCALLTYPE ResourceBarrier12Hook(ID3D12GraphicsCommandList* list, UINT count,
                                             const D3D12_RESOURCE_BARRIER* barriers)
{
    if (g_origBarrier12)
        g_origBarrier12(list, count, barriers);
    if (!barriers || !count)
        return;
    gamehdr::dx12::ObserveUeTransitions(count,barriers);
    std::lock_guard<std::mutex> lk(g_mutex);
        for (UINT i = 0; i < count; ++i) {
        const auto& b = barriers[i];
        if (b.Type != D3D12_RESOURCE_BARRIER_TYPE_TRANSITION || !b.Transition.pResource)
            continue;
        const size_t key = reinterpret_cast<size_t>(b.Transition.pResource);
        auto it = g_state12.find(key);
        if (it == g_state12.end())
            continue;
        auto& state = it->second;
        const auto seq = g_barrierSequence.fetch_add(1, std::memory_order_relaxed) + 1;
        if (b.Transition.Subresource != D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES ||
            b.Flags != D3D12_RESOURCE_BARRIER_FLAG_NONE) {
            state.known = false;
        } else if (!state.known) {
            // The game may have transitioned while depth effects were off.
            // Re-seed only from the explicit StateBefore on this barrier.
            state.state = b.Transition.StateAfter;
            state.known = true;
            state.recordSequence = seq;
        } else if (state.state == b.Transition.StateBefore) {
            state.state = b.Transition.StateAfter;
            state.recordSequence = seq;
        } else {
            // Recorded state does not match the state the command list says it
            // is transitioning from. It may be another queue or an out-of-order
            // list; fail closed instead of guessing.
            state.known = false;
        }
        for (auto& kv : g_e12) {
            if (kv.second.res == b.Transition.pResource) {
                kv.second.resourceState = state.state;
                kv.second.resourceStateKnown = state.known;
                kv.second.info.stateKnown = state.known;
                kv.second.info.valid = state.known;
                kv.second.lastFrame = g_frame;
            }
        }
    }
}

bool IsInLoadedModule(const void* addr)
{
    HMODULE mod = nullptr;
    return addr &&
           GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                              reinterpret_cast<LPCWSTR>(addr), &mod) != 0 &&
           mod != nullptr;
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
    g_d3d12BarrierHookActive.store(false, std::memory_order_release);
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
    tramp = nullptr;
    // ID3D12Device: CreateCommittedResource = 27, CreatePlacedResource = 29.
    if (MH_CreateHook(vt[27], reinterpret_cast<void*>(&CreateCommittedResourceHook), &tramp) == MH_OK) {
        g_origCreateCommitted = reinterpret_cast<CreateCommittedResourceFn>(tramp);
        MH_EnableHook(vt[27]);
        logg::Write("depth: D3D12 CreateCommittedResource state hook installed");
    }
    tramp = nullptr;
    if (MH_CreateHook(vt[29], reinterpret_cast<void*>(&CreatePlacedResourceHook), &tramp) == MH_OK) {
        g_origCreatePlaced = reinterpret_cast<CreatePlacedResourceFn>(tramp);
        MH_EnableHook(vt[29]);
        logg::Write("depth: D3D12 CreatePlacedResource state hook installed");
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
        if (!IsInLoadedModule(lvt[46])) {
            logg::Write("depth: D3D12 OMSetRenderTargets skipped (non-module stub %p)", lvt[46]);
        } else {
            tramp = nullptr;
            MH_STATUS st = MH_CreateHook(lvt[46], reinterpret_cast<void*>(&OMSetRenderTargets12Hook), &tramp);
            if (st == MH_OK) {
                g_origOMS12 = reinterpret_cast<OMSetRenderTargets12Fn>(tramp);
                MH_EnableHook(lvt[46]);
                logg::Write("depth: D3D12 OMSetRenderTargets hook installed (%p)", lvt[46]);
            } else {
                logg::Write("depth: D3D12 OMSetRenderTargets hook failed status=%d (%p)", static_cast<int>(st), lvt[46]);
            }
        }
        if (!IsInLoadedModule(lvt[26])) {
            logg::Write("depth: D3D12 ResourceBarrier skipped (non-module stub %p)", lvt[26]);
        } else {
            tramp = nullptr;
            MH_STATUS st = MH_CreateHook(lvt[26], reinterpret_cast<void*>(&ResourceBarrier12Hook), &tramp);
            if (st == MH_OK) {
                g_origBarrier12 = reinterpret_cast<ResourceBarrier12Fn>(tramp);
                if (MH_EnableHook(lvt[26]) == MH_OK) {
                    g_d3d12BarrierHookActive.store(true, std::memory_order_release);
                } else {
                    logg::Write("depth: D3D12 ResourceBarrier enable failed (%p)", lvt[26]);
                }
            } else {
                logg::Write("depth: D3D12 ResourceBarrier hook failed status=%d (%p)", static_cast<int>(st), lvt[26]);
            }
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

bool GetD3D12(ID3D12Device* expectedDevice, ID3D12Resource** resource, Info* info,
              D3D12_RESOURCE_STATES* state)
{
    if (!resource || !expectedDevice || !DepthEffectsEnabled())
        return false;
    *resource = nullptr;
    if (!g_d3d12BarrierHookActive.load(std::memory_order_acquire))
        return false;
    std::string toLog;
    bool ok = false;
    {
        std::lock_guard<std::mutex> lk(g_mutex);
        Entry* best = PickBest12Locked();
        auto stateIsSampleable = [](D3D12_RESOURCE_STATES rs) {
            return rs == D3D12_RESOURCE_STATE_DEPTH_WRITE ||
                   rs == D3D12_RESOURCE_STATE_DEPTH_READ ||
                   rs == D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE ||
                   rs == (D3D12_RESOURCE_STATE_DEPTH_READ |
                          D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
        };
        if (best && (best->device != expectedDevice || !best->resourceStateKnown ||
                     (best->resourceFlags & D3D12_RESOURCE_FLAG_DENY_SHADER_RESOURCE) ||
                     !stateIsSampleable(best->resourceState)))
            best = nullptr;

        Entry* selected = best;
        if (best && g_active12) {
            for (auto& kv : g_e12) {
                Entry& current = kv.second;
                if (current.res != g_active12 || current.device != expectedDevice)
                    continue;
                // A newly created candidate signals a changed scene/size. Do
                // not pin the prior level's depth merely because its score is
                // close to the new candidate.
                const bool keepCurrent = current.resolvedFrame >= best->resolvedFrame &&
                                         DepthScore(current) + 20 >= DepthScore(*best) &&
                                         current.resourceStateKnown &&
                                         stateIsSampleable(current.resourceState);
                if (keepCurrent)
                    selected = &current;
                break;
            }
        }

        if (selected) {
            g_miss12 = 0;
            const bool changed = g_active12 != selected->res || g_activeDevice12 != selected->device;
            if (changed) {
                if (g_active12)
                    g_active12->Release();
                if (g_activeDevice12)
                    g_activeDevice12->Release();
                g_active12 = selected->res;
                g_active12->AddRef();
                g_activeDevice12 = selected->device;
                g_activeDevice12->AddRef();
                g_activeInfo12 = selected->info;
            }
            // Same resource may be in different legal states on successive
            // frames. Read the current, validated state every call.
            g_activeState12 = selected->resourceState;
            if (changed) {
                char buf[160];
                std::snprintf(buf, sizeof(buf), "depth: D3D12 %ux%u fmt=%u (scene,state-known)",
                              selected->info.width, selected->info.height,
                              static_cast<unsigned>(selected->info.srvFormat));
                g_status = buf;
                toLog = buf;
            }
            g_activeInfo12 = selected->info;
            g_activeInfo12.stateKnown = true;
            g_activeInfo12.valid = true;
            g_activeState12 = selected->resourceState;
            g_active12->AddRef();
            *resource = g_active12;
            if (info)
                *info = g_activeInfo12;
            if (state)
                *state = g_activeState12;
            ok = true;
        } else if (g_active12 && ++g_miss12 > 1) {
            g_active12->Release();
            g_active12 = nullptr;
            if (g_activeDevice12)
                g_activeDevice12->Release();
            g_activeDevice12 = nullptr;
            g_activeInfo12 = Info{};
            g_activeState12 = static_cast<D3D12_RESOURCE_STATES>(0);
            g_status = "depth: D3D12 inactive (state unknown or unsupported)";
            toLog = g_status;
        } else if (g_frame - g_warnFrame >= 300) {
            g_warnFrame = g_frame;
            char buf[192];
            std::snprintf(buf, sizeof(buf),
                          "depth: no safe scene depth (%u candidates, output %ux%u, "
                          "dsvCalls=%u barriers=%llu)",
                          static_cast<unsigned>(g_e12.size()),
                          g_targetW.load(std::memory_order_relaxed),
                          g_targetH.load(std::memory_order_relaxed),
                          g_createCalls.load(std::memory_order_relaxed),
                          g_barrierSequence.load(std::memory_order_relaxed));
            g_status = buf;
            toLog = buf;
        }
        ++g_frame;
        // Keep only the best few candidates plus the current selection. The
        // map is resource-keyed, so repeated DSV views for one resource do not
        // accumulate duplicate references.
        while (g_e12.size() > kMaxEntries) {
            auto victim = g_e12.end();
            int victimScore = std::numeric_limits<int>::max();
            for (auto it = g_e12.begin(); it != g_e12.end(); ++it) {
                if (it->second.res == g_active12)
                    continue;
                const int score = DepthScore(it->second);
                if (score < victimScore) {
                    victim = it;
                    victimScore = score;
                }
            }
            if (victim == g_e12.end())
                break;
            const size_t key = victim->first;
            ReleaseEntry(victim->second);
            g_e12.erase(victim);
            g_state12.erase(key);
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
    // Turning the depth effects off must also drop the cached capture, not only
    // stop using it: otherwise the last scene depth (and its SRV) stays alive
    // for the rest of the session. Called once per present, so guard the lock.
    static std::atomic<bool> s_released{ true };
    if (DepthEffectsEnabled()) {
        s_released.store(false, std::memory_order_relaxed);
        return;
    }
    if (s_released.exchange(true, std::memory_order_relaxed))
        return;
    std::lock_guard<std::mutex> lk(g_mutex);
    if (g_active11) {
        g_active11->Release();
        g_active11 = nullptr;
        g_activeInfo11 = Info{};
    }
    if (g_active12) {
        g_active12->Release();
        g_active12 = nullptr;
    }
    if (g_activeDevice12) {
        g_activeDevice12->Release();
        g_activeDevice12 = nullptr;
    }
    g_activeInfo12 = Info{};
    g_activeState12 = static_cast<D3D12_RESOURCE_STATES>(0);
    g_status = "depth: inactive";
}

} // namespace depth
} // namespace cfx


