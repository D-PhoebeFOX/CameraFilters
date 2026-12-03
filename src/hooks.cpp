// CameraFilters for OptiScaler - IAT hook + vtable swap implementation.
// Captures D3D11/D3D12/Vulkan devices and dispatches frame work to the
// matching renderer. All hooks chain through the previous value, so
// OptiScaler's own hooks keep working.
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <psapi.h>
#include <dxgi.h>
#include <dxgi1_6.h> // IDXGIOutput6 / IDXGISwapChain4 (HDR luminance)
#include <d3d11.h>
#include <d3d12.h>
#include <vulkan/vulkan.h>

#include <cstring>
#include <mutex>
#include <unordered_map>
#include <vector>

#include "hooks.h"
#include "render.h"
#include "filter.h"
#include "logg.h"
#include "MinHook.h"

#ifndef STDMETHODCALLTYPE
#define STDMETHODCALLTYPE __stdcall
#endif

namespace cfx {
namespace hooks {

namespace {

#ifndef IMAGE_ORDINAL_FLAG64
#define IMAGE_ORDINAL_FLAG64 0x8000000000000000ULL
#endif

std::mutex g_mutex; // guards everything below
bool g_installed = false;
long g_hookedCount = 0;

// Chain targets. When OptiScaler (or another tool) was already hooked into a
// slot, we chain into its wrapper instead of the export.
void* g_origD3D11CreateDeviceAndSwapChain = nullptr;
void* g_origCreateDXGIFactory = nullptr;
void* g_origCreateDXGIFactory1 = nullptr;
void* g_origCreateDXGIFactory2 = nullptr;
void* g_origD3D12CreateDevice = nullptr;
void* g_origVkCreateInstance = nullptr;
void* g_origVkGetInstanceProcAddr = nullptr;
void* g_origVkGetDeviceProcAddr = nullptr;
void* g_origVkCreateDevice = nullptr;
void* g_origVkGetDeviceQueue = nullptr;
void* g_origVkQueuePresentKHR = nullptr;
void* g_origVkCreateWin32SurfaceKHR = nullptr;
void* g_origVkCreateSwapchainKHR = nullptr;

// Per-instance originals replaced by GLOBAL MinHook trampolines: instead of
// swapping object vfptrs (detected by anti-cheat), we inline-hook the code
// the vtable entries point to (same class of patch as the export hooks above).
void* g_origPresentFn = nullptr;
void* g_origPresent1Fn = nullptr; // IDXGISwapChain1::Present1 (vtable idx 22, flip-model)
void* g_origResizeFn = nullptr;
void* g_origResize1Fn = nullptr; // IDXGISwapChain3::ResizeBuffers1 (used by UE5/XeFG)
void* g_origFactoryCreateSC = nullptr;
void* g_origFactoryCreateSCHwnd = nullptr;
void* g_origD3D12CreateQueueFn = nullptr;
void* g_origD3D12ExecuteListsFn = nullptr;
bool g_presentHooked = false;
bool g_factoryHooked = false;
bool g_d3d12QueueHooked = false;
// True while the plugin creates a throw-away DIRECT queue on the game's
// device (to hook ExecuteCommandLists). That queue is released right away, so
// it must never be stored in g_d3d12.queue: a dangling queue pointer there
// crashes the first Present.
bool g_probeActive = false;

// Captured API contexts
D3D12Capture g_d3d12;
VulkanCapture g_vk;

// Cached renderers per swapchain
std::unordered_map<IDXGISwapChain*, render::Renderer*> g_renderers;

// The first presenting swap chain is the game's main one. Frame-generation
// plugins (OptiScaler FG, XeFG, FSR FG) create a secondary swap chain with
// their own DIRECT queue and present the final image there. Once that secondary
// starts presenting we filter only it: the primary is the FG input, and
// filtering both would apply the grade twice.
IDXGISwapChain* g_primarySwapChain = nullptr;
IDXGISwapChain* g_filterSwapChain = nullptr;

// Queue captured for each swap chain. FG's queue must be used for FG's
// swap chain; mixing the two removes the device (WuWa 0x887A002B).
std::unordered_map<IDXGISwapChain*, ID3D12CommandQueue*> g_d3d12Queues;

// NOTE: there is deliberately NO IAT patching layer here. When OptiScaler (or
// another hooking tool) runs alongside us, IAT patches and inline hooks on the
// same exports can form an infinite call cycle (observed as endless
// "hkCreateDXGIFactory2 Caller: CameraFilters.asi" in OptiScaler.log).
// MinHook inline hooks alone chain linearly and cover every call path.

// ---------------------------------------------------------------------------
// Forward declarations
// ---------------------------------------------------------------------------
void HookSwapChainMethods(IDXGISwapChain* sc);
void HookFactoryMethods(IDXGIFactory* factory);
void EnsureInlineHooks(bool allowLoad);
bool TryManualDetour(void* target, void* detour, void** origOut);
void HookD3D12QueueMethods(ID3D12CommandQueue* queue);
void EnsureD3D12QueueHooks();
HRESULT STDMETHODCALLTYPE CreateCommandQueueHook(ID3D12Device*, const D3D12_COMMAND_QUEUE_DESC*, REFIID, void**);
void STDMETHODCALLTYPE ExecuteCommandListsHook(ID3D12CommandQueue*, UINT, ID3D12CommandList* const*);

VKAPI_ATTR VkResult VKAPI_CALL MyVkCreateDevice(VkPhysicalDevice, const VkDeviceCreateInfo*,
                                                const VkAllocationCallbacks*, VkDevice*);
VKAPI_ATTR VkResult VKAPI_CALL MyVkCreateWin32SurfaceKHR(VkInstance, const VkWin32SurfaceCreateInfoKHR*,
                                                         const VkAllocationCallbacks*, VkSurfaceKHR*);
VKAPI_ATTR VkResult VKAPI_CALL MyVkCreateSwapchainKHR(VkDevice, const VkSwapchainCreateInfoKHR*,
                                                      const VkAllocationCallbacks*, VkSwapchainKHR*);
VKAPI_ATTR void VKAPI_CALL MyVkGetDeviceQueue(VkDevice, uint32_t, uint32_t, VkQueue*);
VKAPI_ATTR VkResult VKAPI_CALL MyVkQueuePresentKHR(VkQueue, const VkPresentInfoKHR*);

// ---------------------------------------------------------------------------
// Renderer dispatch
// ---------------------------------------------------------------------------
render::Renderer* GetRendererFor(IDXGISwapChain* sc)
{
    bool skip = false;
    {
        std::lock_guard<std::mutex> lk(g_mutex);
        if (!g_primarySwapChain)
            g_primarySwapChain = sc;
        // The first *secondary* swap chain that presents is the frame
        // generation output; from then on it is the only one we filter.
        if (sc != g_primarySwapChain && !g_filterSwapChain)
            g_filterSwapChain = sc;
        const IDXGISwapChain* active = g_filterSwapChain ? g_filterSwapChain : g_primarySwapChain;
        skip = sc != active;
        if (!skip) {
            auto it = g_renderers.find(sc);
            if (it != g_renderers.end())
                return it->second;
        }
    }
    if (skip) {
        static bool logged = false;
        if (!logged) {
            logged = true;
            logg::Write("skipping swapchain=%p (not the active output)", sc);
        }
        return nullptr;
    }
    render::Renderer* r = render::CreateForSwapChain(sc);
    if (r) {
        logg::Write("renderer created for swapchain=%p api=%d", sc, static_cast<int>(r->api));
        std::lock_guard<std::mutex> lk(g_mutex);
        g_renderers[sc] = r;
    }
    return r;
}

// ---------------------------------------------------------------------------
// DXGI / D3D11 hook implementations
// ---------------------------------------------------------------------------
HRESULT STDMETHODCALLTYPE PresentHook(IDXGISwapChain* This, UINT SyncInterval, UINT Flags)
{
    if ((Flags & DXGI_PRESENT_TEST) == 0) {
        static bool logged = false;
        if (!logged) {
            logged = true;
            logg::Write("first Present intercepted (DXGI swapchain=%p)", This);
        }
        menu::PollHotkey();
        render::Renderer* r = GetRendererFor(This);
        if (r)
            r->OnPresent(This);
    }

    auto fn = reinterpret_cast<HRESULT(STDMETHODCALLTYPE*)(IDXGISwapChain*, UINT, UINT)>(g_origPresentFn);
    if (!fn)
        return S_OK;
    return fn(This, SyncInterval, Flags);
}

// Flip-model swapchains present through IDXGISwapChain1::Present1 (vtable
// index 22); MinGW's dxgi.h lacks those types, so the ABI is passed as void*.
HRESULT STDMETHODCALLTYPE Present1Hook(void* This, UINT SyncInterval, UINT PresentFlags,
                                       const void* pPresentParameters)
{
    IDXGISwapChain* sc = static_cast<IDXGISwapChain*>(This);
    if ((PresentFlags & DXGI_PRESENT_TEST) == 0) {
        static bool logged = false;
        if (!logged) {
            logged = true;
            logg::Write("first Present1 intercepted (DXGI swapchain=%p)", This);
        }
        menu::PollHotkey();
        render::Renderer* r = GetRendererFor(sc);
        if (r)
            r->OnPresent(sc);
    }

    auto fn = reinterpret_cast<HRESULT(STDMETHODCALLTYPE*)(void*, UINT, UINT, const void*)>(g_origPresent1Fn);
    if (!fn)
        return S_OK;
    return fn(This, SyncInterval, PresentFlags, pPresentParameters);
}

HRESULT STDMETHODCALLTYPE ResizeBuffersHook(IDXGISwapChain* This, UINT BufferCount, UINT Width, UINT Height,
                                            DXGI_FORMAT NewFormat, UINT SwapChainFlags)
{
    auto fn = reinterpret_cast<HRESULT(STDMETHODCALLTYPE*)(IDXGISwapChain*, UINT, UINT, UINT, DXGI_FORMAT, UINT)>(
        g_origResizeFn);
    HRESULT hr = fn ? fn(This, BufferCount, Width, Height, NewFormat, SwapChainFlags) : S_OK;
    if (SUCCEEDED(hr)) {
        render::Renderer* r = GetRendererFor(This);
        if (r)
            r->OnResize(This);
    }
    return hr;
}

// UE5 calls ResizeBuffers1 (IDXGISwapChain3, vtable index 39), not
// ResizeBuffers. Without this the renderer kept descriptors/resources for the
// old buffers across a resize, which is a classic device-removal source.
HRESULT STDMETHODCALLTYPE ResizeBuffers1Hook(IDXGISwapChain* This, UINT BufferCount, UINT Width, UINT Height,
                                             DXGI_FORMAT NewFormat, UINT SwapChainFlags, const UINT* pCreationNodeMask,
                                             IUnknown* const* ppPresentQueue)
{
    auto fn = reinterpret_cast<HRESULT(STDMETHODCALLTYPE*)(IDXGISwapChain*, UINT, UINT, UINT, DXGI_FORMAT, UINT,
                                                           const UINT*, IUnknown* const*)>(g_origResize1Fn);
    HRESULT hr = fn ? fn(This, BufferCount, Width, Height, NewFormat, SwapChainFlags, pCreationNodeMask, ppPresentQueue)
                    : S_OK;
    if (SUCCEEDED(hr)) {
        render::Renderer* r = GetRendererFor(This);
        if (r)
            r->OnResize(This);
    }
    return hr;
}

HRESULT STDMETHODCALLTYPE FactoryCreateSwapChainHook(IDXGIFactory* This, IUnknown* pDevice, DXGI_SWAP_CHAIN_DESC* pDesc,
                                                     IDXGISwapChain** ppSwapChain)
{
    auto fn = reinterpret_cast<HRESULT(STDMETHODCALLTYPE*)(IDXGIFactory*, IUnknown*, DXGI_SWAP_CHAIN_DESC*,
                                                           IDXGISwapChain**)>(g_origFactoryCreateSC);
    HRESULT hr = fn ? fn(This, pDevice, pDesc, ppSwapChain) : E_FAIL;
    if (SUCCEEDED(hr)) {
        if (pDesc && pDesc->OutputWindow)
            menu::Init(pDesc->OutputWindow);
        // Capture the D3D12 device without ever patching d3d12.dll.
        if (pDevice) {
            ID3D12Device* d12 = nullptr;
            if (SUCCEEDED(pDevice->QueryInterface(__uuidof(ID3D12Device), reinterpret_cast<void**>(&d12)))) {
                bool stored = false;
                {
                    std::lock_guard<std::mutex> lk(g_mutex);
                    if (!g_d3d12.device) {
                        g_d3d12.device = d12; // keep the reference
                        stored = true;
                    }
                }
                if (stored) {
                    logg::Write("D3D12 device captured from CreateSwapChain (%p)", d12);
                    // Now that a real device is known, hook its command queue.
                    EnsureD3D12QueueHooks();
                } else {
                    // A frame-generation/helper swap chain must never replace
                    // the game's device reference.
                    d12->Release();
                }
            }
        }
        if (ppSwapChain && *ppSwapChain)
            HookSwapChainMethods(*ppSwapChain);
    }
    return hr;
}

// DXGI 1.2 types are missing from some MinGW dxgi.h headers; the ABI here is
// all pointers, so pass them as void*.
HRESULT STDMETHODCALLTYPE FactoryCreateSwapChainForHwndHook(IDXGIFactory* This, IUnknown* pDevice, HWND hWnd,
                                                            const void* pDesc, const void* pFullscreenDesc,
                                                            IDXGIOutput* pRestrictToOutput, void** ppSwapChain)
{
    auto fn = reinterpret_cast<HRESULT(STDMETHODCALLTYPE*)(IDXGIFactory*, IUnknown*, HWND, const void*, const void*,
                                                           IDXGIOutput*, void**)>(g_origFactoryCreateSCHwnd);
    HRESULT hr = fn ? fn(This, pDevice, hWnd, pDesc, pFullscreenDesc, pRestrictToOutput, ppSwapChain) : E_FAIL;
    if (SUCCEEDED(hr)) {
        if (hWnd)
            menu::Init(hWnd);
        // Capture the D3D12 device without ever patching d3d12.dll.
        // CreateSwapChainForHwnd passes the COMMAND QUEUE as pDevice (unlike
        // CreateSwapChain, which passes the device), so fall back to
        // ID3D12CommandQueue::GetDevice.
        //
        // The queue passed here is THE queue the swap chain presents on. It is
        // the only queue our filter may submit to: other DIRECT queues created
        // later belong to frame-gen/NR plugins and may even live on another
        // device. Capturing it here avoids guessing in CreateCommandQueue.
        if (pDevice) {
            ID3D12Device* d12 = nullptr;
            ID3D12CommandQueue* q12 = nullptr;
            bool fromQueue = false;
            if (FAILED(pDevice->QueryInterface(__uuidof(ID3D12Device), reinterpret_cast<void**>(&d12)))) {
                if (SUCCEEDED(pDevice->QueryInterface(__uuidof(ID3D12CommandQueue), reinterpret_cast<void**>(&q12)))) {
                    q12->GetDevice(__uuidof(ID3D12Device), reinterpret_cast<void**>(&d12));
                    fromQueue = true;
                }
            }
            if (fromQueue && q12 && ppSwapChain && *ppSwapChain) {
                // Remember which queue this swap chain presents on. FG's
                // secondary swap chain gets its own queue; the renderer must
                // submit there, not on the game's primary queue.
                D3D12_COMMAND_QUEUE_DESC qd = {};
                q12->GetDesc(&qd);
                if (qd.Type == D3D12_COMMAND_LIST_TYPE_DIRECT) {
                    std::lock_guard<std::mutex> lk(g_mutex);
                    g_d3d12Queues[static_cast<IDXGISwapChain*>(*ppSwapChain)] = q12;
                } else {
                    logg::Write("swap chain queue is not DIRECT (type=%d); the filter will not use it",
                                static_cast<int>(qd.Type));
                }
            }
            if (d12) {
                bool stored = false;
                {
                    std::lock_guard<std::mutex> lk(g_mutex);
                    if (!g_d3d12.device) {
                        g_d3d12.device = d12; // keep the reference
                        stored = true;
                        if (fromQueue && q12) {
                            // Only a DIRECT queue can take our graphics command
                            // list. (Exotic compute-queue swap chains fall back
                            // to the ExecuteCommandLists capture.)
                            D3D12_COMMAND_QUEUE_DESC qd = {};
                            q12->GetDesc(&qd);
                            if (qd.Type == D3D12_COMMAND_LIST_TYPE_DIRECT)
                                g_d3d12.queue = q12; // borrowed: owned by the swap chain
                            else
                                logg::Write("D3D12 swap chain queue is not DIRECT (type=%d); not used for the filter",
                                            static_cast<int>(qd.Type));
                        }
                    }
                }
                if (stored) {
                    logg::Write("D3D12 device captured from CreateSwapChainForHwnd (%p)%s", d12,
                                fromQueue ? ", swap chain queue captured too" : "");
                    if (fromQueue && q12) {
                        // The exact queue is known: hook ExecuteCommandLists on
                        // it directly. The old probe-queue trick is not needed.
                        HookD3D12QueueMethods(q12);
                    }
                    EnsureD3D12QueueHooks();
                } else {
                    // Frame-generation swap chains can pass their own queue.
                    // Keeping the first (game) device/queue is what prevents
                    // the filter from submitting on the FG queue.
                    d12->Release();
                    logg::Write("D3D12 secondary swap chain ignored for device/queue capture (first one kept)");
                }
                if (fromQueue && q12)
                    q12->Release(); // g_d3d12.queue is borrowed, no AddRef
            } else if (q12) {
                q12->Release();
            }
        }
        if (ppSwapChain && *ppSwapChain)
            HookSwapChainMethods(static_cast<IDXGISwapChain*>(*ppSwapChain));
    }
    return hr;
}

HRESULT WINAPI MyD3D11CreateDeviceAndSwapChain(IDXGIAdapter* pAdapter, D3D_DRIVER_TYPE DriverType, HMODULE Software,
                                               UINT Flags, const D3D_FEATURE_LEVEL* pFeatureLevels, UINT FeatureLevels,
                                               UINT SDKVersion, const DXGI_SWAP_CHAIN_DESC* pSwapChainDesc,
                                               IDXGISwapChain** ppSwapChain, ID3D11Device** ppDevice,
                                               D3D_FEATURE_LEVEL* pFeatureLevel,
                                               ID3D11DeviceContext** ppImmediateContext)
{
    typedef HRESULT(WINAPI* Fn)(IDXGIAdapter*, D3D_DRIVER_TYPE, HMODULE, UINT, const D3D_FEATURE_LEVEL*, UINT, UINT,
                                const DXGI_SWAP_CHAIN_DESC*, IDXGISwapChain**, ID3D11Device**, D3D_FEATURE_LEVEL*,
                                ID3D11DeviceContext**);
    Fn fn = reinterpret_cast<Fn>(g_origD3D11CreateDeviceAndSwapChain);
    if (!fn)
        return E_FAIL;
    HRESULT hr = fn(pAdapter, DriverType, Software, Flags, pFeatureLevels, FeatureLevels, SDKVersion, pSwapChainDesc,
                    ppSwapChain, ppDevice, pFeatureLevel, ppImmediateContext);
    if (SUCCEEDED(hr)) {
        if (pSwapChainDesc && pSwapChainDesc->OutputWindow)
            menu::Init(pSwapChainDesc->OutputWindow);
        if (ppSwapChain && *ppSwapChain)
            HookSwapChainMethods(*ppSwapChain);
    }
    return hr;
}

HRESULT WINAPI MyCreateDXGIFactory(REFIID riid, void** ppFactory)
{
    static bool once = false;
    if (!once) {
        once = true;
        logg::Write("CreateDXGIFactory hit");
    }
    typedef HRESULT(WINAPI* Fn)(REFIID, void**);
    Fn fn = reinterpret_cast<Fn>(g_origCreateDXGIFactory);
    if (!fn)
        return E_FAIL;
    HRESULT hr = fn(riid, ppFactory);
    logg::Write("CreateDXGIFactory returned hr=0x%X factory=%p", (unsigned)hr,
                (ppFactory ? *ppFactory : nullptr));
    if (SUCCEEDED(hr) && ppFactory && *ppFactory)
        HookFactoryMethods(reinterpret_cast<IDXGIFactory*>(*ppFactory));
    return hr;
}

HRESULT WINAPI MyCreateDXGIFactory1(REFIID riid, void** ppFactory)
{
    static bool once = false;
    if (!once) {
        once = true;
        logg::Write("CreateDXGIFactory1 hit");
    }
    typedef HRESULT(WINAPI* Fn)(REFIID, void**);
    Fn fn = reinterpret_cast<Fn>(g_origCreateDXGIFactory1);
    if (!fn)
        return E_FAIL;
    HRESULT hr = fn(riid, ppFactory);
    if (SUCCEEDED(hr) && ppFactory && *ppFactory)
        HookFactoryMethods(reinterpret_cast<IDXGIFactory*>(*ppFactory));
    return hr;
}

HRESULT WINAPI MyCreateDXGIFactory2(UINT Flags, REFIID riid, void** ppFactory)
{
    static bool once = false;
    if (!once) {
        once = true;
        logg::Write("CreateDXGIFactory2 hit");
    }
    typedef HRESULT(WINAPI* Fn)(UINT, REFIID, void**);
    Fn fn = reinterpret_cast<Fn>(g_origCreateDXGIFactory2);
    if (!fn)
        return E_FAIL;
    HRESULT hr = fn(Flags, riid, ppFactory);
    if (SUCCEEDED(hr) && ppFactory && *ppFactory)
        HookFactoryMethods(reinterpret_cast<IDXGIFactory*>(*ppFactory));
    return hr;
}

// ---------------------------------------------------------------------------
// D3D12: pass-through only. Inline-hooking D3D12CreateDevice hangs protected
// games (NTE), so the device is captured from the factory's CreateSwapChain
// pDevice parameter instead (see the factory hooks below).
// ---------------------------------------------------------------------------
HRESULT WINAPI MyD3D12CreateDevice(IUnknown* pAdapter, D3D_FEATURE_LEVEL MinimumFeatureLevel, REFIID riid,
                                   void** ppDevice)
{
    typedef HRESULT(WINAPI* Fn)(IUnknown*, D3D_FEATURE_LEVEL, REFIID, void**);
    Fn fn = reinterpret_cast<Fn>(g_origD3D12CreateDevice);
    if (!fn)
        return E_FAIL;
    return fn(pAdapter, MinimumFeatureLevel, riid, ppDevice);
}

// ---------------------------------------------------------------------------
// D3D12 command queue capture. The CreateCommandQueue/ExecuteCommandLists
// vtable code hooks are installed on the game's real device, captured from the
// factory's CreateSwapChain pDevice parameter. (The previous version created a
// throw-away WARP device for this, which forced D3D12 into D3D11-only games and
// could hang during device creation.)
// ---------------------------------------------------------------------------
// A command list created on one ID3D12Device can only be submitted to a queue
// of the SAME device. Other ASI plugins (dlssnr-amd, frame-generation
// wrappers) create their own DIRECT queues on their own devices; storing one
// of those as "the game queue" makes the filter submit a game-device command
// list to a foreign queue and removes the device on the first frame.
bool QueueMatchesCapturedDevice(ID3D12CommandQueue* q)
{
    if (!q)
        return false;
    if (!g_d3d12.device)
        return true; // nothing to compare against yet
    ID3D12Device* d = nullptr;
    if (FAILED(q->GetDevice(__uuidof(ID3D12Device), reinterpret_cast<void**>(&d))) || !d)
        return false;
    const bool same = (d == g_d3d12.device);
    d->Release();
    return same;
}

HRESULT STDMETHODCALLTYPE CreateCommandQueueHook(ID3D12Device* This, const D3D12_COMMAND_QUEUE_DESC* pDesc, REFIID riid,
                                                 void** ppCommandQueue)
{
    auto fn = reinterpret_cast<HRESULT(STDMETHODCALLTYPE*)(ID3D12Device*, const D3D12_COMMAND_QUEUE_DESC*, REFIID,
                                                           void**)>(g_origD3D12CreateQueueFn);
    HRESULT hr = fn ? fn(This, pDesc, riid, ppCommandQueue) : E_FAIL;
    if (SUCCEEDED(hr) && ppCommandQueue && *ppCommandQueue) {
        static bool logged = false;
        if (!logged) {
            logged = true;
            logg::Write("D3D12 CreateCommandQueue hit");
        }
        ID3D12CommandQueue* q = static_cast<ID3D12CommandQueue*>(*ppCommandQueue);
        // Only a DIRECT queue can take our graphics command list, and only the
        // FIRST one that belongs to the swap chain's device is kept. Never
        // overwrite it: later DIRECT queues belong to other plugins/tools.
        if (!g_probeActive && pDesc && pDesc->Type == D3D12_COMMAND_LIST_TYPE_DIRECT) {
            std::lock_guard<std::mutex> lk(g_mutex);
            if (!g_d3d12.queue) {
                if (QueueMatchesCapturedDevice(q)) {
                    g_d3d12.queue = q;
                    logg::Write("D3D12 command queue captured (%p, same device)", q);
                } else {
                    logg::Write("D3D12 CreateCommandQueue ignored (%p: different device)", q);
                }
            }
        }
        HookD3D12QueueMethods(q);
    }
    return hr;
}

void HookD3D12QueueMethods(ID3D12CommandQueue* queue)
{
    if (!queue || g_d3d12QueueHooked)
        return;
    void** vt = *reinterpret_cast<void***>(queue);
    void* execute = vt[10]; // ID3D12CommandQueue::ExecuteCommandLists
    if (!execute)
        return;
    if (TryManualDetour(execute, reinterpret_cast<void*>(&ExecuteCommandListsHook), &g_origD3D12ExecuteListsFn)) {
        logg::Write("detour: ID3D12CommandQueue::ExecuteCommandLists (manual, no freeze)");
    } else {
        logg::Write("manual detour mismatch: ID3D12CommandQueue::ExecuteCommandLists, falling back to MinHook");
        LPVOID tramp = nullptr;
        if (MH_CreateHook(execute, reinterpret_cast<void*>(&ExecuteCommandListsHook), &tramp) == MH_OK) {
            g_origD3D12ExecuteListsFn = tramp;
            MH_EnableHook(execute);
            logg::Write("inline hook: ID3D12CommandQueue::ExecuteCommandLists (MinHook)");
        } else {
            logg::Write("inline hook FAILED: ID3D12CommandQueue::ExecuteCommandLists");
        }
    }
    g_d3d12QueueHooked = g_origD3D12ExecuteListsFn != nullptr;
}

void STDMETHODCALLTYPE ExecuteCommandListsHook(ID3D12CommandQueue* This, UINT NumCommandLists,
                                               ID3D12CommandList* const* ppCommandLists)
{
    auto fn = reinterpret_cast<void(STDMETHODCALLTYPE*)(ID3D12CommandQueue*, UINT, ID3D12CommandList* const*)>(
        g_origD3D12ExecuteListsFn);
    if (fn)
        fn(This, NumCommandLists, ppCommandLists);

    // Only needed until a DIRECT queue has been identified. Kept out of the
    // steady-state path: GetDesc on every submit is wasted work, and it is
    // unsafe during device teardown.
    bool needQueue = false;
    {
        std::lock_guard<std::mutex> lk(g_mutex);
        needQueue = g_d3d12.queue == nullptr;
    }
    if (needQueue && This) {
        D3D12_COMMAND_QUEUE_DESC desc = {};
        This->GetDesc(&desc); // returns void, fills desc
        if (desc.Type == D3D12_COMMAND_LIST_TYPE_DIRECT) {
            std::lock_guard<std::mutex> lk(g_mutex);
            if (!g_d3d12.queue && QueueMatchesCapturedDevice(This))
                g_d3d12.queue = This; // game's graphics queue
        }
    }
}

void EnsureD3D12QueueHooks()
{
    static bool busy = false;
    if (g_d3d12QueueHooked || busy)
        return;
    busy = true;

    // Use the game's real device (captured from CreateSwapChain's pDevice).
    // The old code created a throw-away WARP device here, inside the
    // CreateDXGIFactory detour: that forced the D3D12 runtime into D3D11-only
    // games and could hang for a long time on machines without a usable
    // D3D12/WARP adapter.
    ID3D12Device* dev = nullptr;
    {
        std::lock_guard<std::mutex> lk(g_mutex);
        dev = g_d3d12.device; // borrowed, AddRef'd for the process lifetime
    }
    if (!dev) {
        busy = false;
        return; // retried once the swapchain hands us the device
    }

    void** vt = *reinterpret_cast<void***>(dev);
    void* createQueue = vt[8]; // ID3D12Device::CreateCommandQueue (class-wide code)
    if (createQueue && !g_origD3D12CreateQueueFn) {
        if (TryManualDetour(createQueue, reinterpret_cast<void*>(&CreateCommandQueueHook),
                            &g_origD3D12CreateQueueFn)) {
            logg::Write("detour: ID3D12Device::CreateCommandQueue (manual, no freeze)");
        } else {
            logg::Write("manual detour mismatch: ID3D12Device::CreateCommandQueue, falling back to MinHook");
            LPVOID tramp = nullptr;
            if (MH_CreateHook(createQueue, reinterpret_cast<void*>(&CreateCommandQueueHook), &tramp) == MH_OK) {
                g_origD3D12CreateQueueFn = tramp;
                MH_EnableHook(createQueue);
                logg::Write("inline hook: ID3D12Device::CreateCommandQueue (MinHook)");
            } else {
                logg::Write("inline hook FAILED: ID3D12Device::CreateCommandQueue");
            }
        }
    }

    // The game usually created its queue before the swapchain, so the
    // CreateCommandQueue hook above never saw it. Create one temporary DIRECT
    // queue on the real device to get the ExecuteCommandLists vtable entry
    // hooked; the game's own queue is then captured on its first submit.
    if (!g_d3d12QueueHooked) {
        ID3D12CommandQueue* q = nullptr;
        D3D12_COMMAND_QUEUE_DESC qd = {};
        qd.Type = D3D12_COMMAND_LIST_TYPE_DIRECT;
        g_probeActive = true; // never store this queue in g_d3d12.queue
        HRESULT hr = dev->CreateCommandQueue(&qd, __uuidof(ID3D12CommandQueue), reinterpret_cast<void**>(&q));
        g_probeActive = false;
        if (SUCCEEDED(hr) && q) {
            HookD3D12QueueMethods(q);
            q->Release();
        } else {
            logg::Write("D3D12: temporary queue creation failed (hr=0x%X)", (unsigned)hr);
        }
    }

    busy = false;
}

// ---------------------------------------------------------------------------
// Vulkan hook implementations
// ---------------------------------------------------------------------------
// Resolves a Vulkan entry point through the ORIGINAL dispatch chain (the
// MinHook trampolines), falling back to the loader DLL export.
void* ResolveVkFunction(const char* name)
{
    auto gi = reinterpret_cast<PFN_vkGetInstanceProcAddr>(g_origVkGetInstanceProcAddr);
    auto gd = reinterpret_cast<PFN_vkGetDeviceProcAddr>(g_origVkGetDeviceProcAddr);
    void* fn = nullptr;
    if (gi && g_vk.instance != VK_NULL_HANDLE)
        fn = reinterpret_cast<void*>(gi(g_vk.instance, name));
    if (!fn && gd && g_vk.device != VK_NULL_HANDLE)
        fn = reinterpret_cast<void*>(gd(g_vk.device, name));
    if (!fn) {
        HMODULE l = GetModuleHandleW(L"vulkan-1.dll");
        if (l)
            fn = reinterpret_cast<void*>(GetProcAddress(l, name));
    }
    return fn;
}

VKAPI_ATTR VkResult VKAPI_CALL MyVkCreateInstance(const VkInstanceCreateInfo* pCreateInfo,
                                                  const VkAllocationCallbacks* pAllocator, VkInstance* pInstance)
{
    auto fn = reinterpret_cast<PFN_vkCreateInstance>(g_origVkCreateInstance);
    if (!fn)
        return VK_ERROR_INITIALIZATION_FAILED;
    VkResult r = fn(pCreateInfo, pAllocator, pInstance);
    if (r == VK_SUCCESS && pInstance && *pInstance) {
        std::lock_guard<std::mutex> lk(g_mutex);
        if (g_vk.instance == VK_NULL_HANDLE)
            g_vk.instance = *pInstance;
    }
    return r;
}

VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL MyVkGetInstanceProcAddr(VkInstance instance, const char* pName)
{
    auto fn = reinterpret_cast<PFN_vkGetInstanceProcAddr>(g_origVkGetInstanceProcAddr);
    PFN_vkVoidFunction result = fn ? fn(instance, pName) : nullptr;
    if (pName) {
        VkInstance ours;
        {
            std::lock_guard<std::mutex> lk(g_mutex);
            ours = g_vk.instance;
        }
        if (ours != VK_NULL_HANDLE && instance == ours) {
            if (strcmp(pName, "vkCreateDevice") == 0)
                return reinterpret_cast<PFN_vkVoidFunction>(&MyVkCreateDevice);
            if (strcmp(pName, "vkCreateWin32SurfaceKHR") == 0)
                return reinterpret_cast<PFN_vkVoidFunction>(&MyVkCreateWin32SurfaceKHR);
        }
    }
    return result;
}

VKAPI_ATTR VkResult VKAPI_CALL MyVkCreateDevice(VkPhysicalDevice physicalDevice, const VkDeviceCreateInfo* pCreateInfo,
                                                const VkAllocationCallbacks* pAllocator, VkDevice* pDevice)
{
    auto fn = reinterpret_cast<PFN_vkCreateDevice>(g_origVkCreateDevice);
    if (!fn)
        fn = reinterpret_cast<PFN_vkCreateDevice>(ResolveVkFunction("vkCreateDevice"));
    if (!fn)
        return VK_ERROR_INITIALIZATION_FAILED;
    VkResult r = fn(physicalDevice, pCreateInfo, pAllocator, pDevice);
    if (r == VK_SUCCESS && pDevice && *pDevice) {
        std::lock_guard<std::mutex> lk(g_mutex);
        if (g_vk.device == VK_NULL_HANDLE) {
            g_vk.physicalDevice = physicalDevice;
            g_vk.device = *pDevice;
            g_vk.graphicsQueueFamily =
                pCreateInfo && pCreateInfo->queueCreateInfoCount > 0
                    ? pCreateInfo->pQueueCreateInfos[0].queueFamilyIndex
                    : UINT32_MAX;
        }
    }
    return r;
}

VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL MyVkGetDeviceProcAddr(VkDevice device, const char* pName)
{
    auto fn = reinterpret_cast<PFN_vkGetDeviceProcAddr>(g_origVkGetDeviceProcAddr);
    PFN_vkVoidFunction result = fn ? fn(device, pName) : nullptr;
    if (pName) {
        VkDevice ours;
        {
            std::lock_guard<std::mutex> lk(g_mutex);
            ours = g_vk.device;
        }
        if (ours != VK_NULL_HANDLE && device == ours) {
            if (strcmp(pName, "vkGetDeviceQueue") == 0)
                return reinterpret_cast<PFN_vkVoidFunction>(&MyVkGetDeviceQueue);
            if (strcmp(pName, "vkCreateSwapchainKHR") == 0) {
                PFN_vkVoidFunction real = result;
                std::lock_guard<std::mutex> lk(g_mutex);
                if (real)
                    memcpy(&g_origVkCreateSwapchainKHR, &real, sizeof(real));
                return reinterpret_cast<PFN_vkVoidFunction>(&MyVkCreateSwapchainKHR);
            }
            if (strcmp(pName, "vkQueuePresentKHR") == 0) {
                // Keep the real entry so PresentVulkan can call it.
                PFN_vkVoidFunction real = result;
                std::lock_guard<std::mutex> lk(g_mutex);
                if (real)
                    memcpy(&g_origVkQueuePresentKHR, &real, sizeof(real));
                return reinterpret_cast<PFN_vkVoidFunction>(&MyVkQueuePresentKHR);
            }
        }
    }
    return result;
}

VKAPI_ATTR void VKAPI_CALL MyVkGetDeviceQueue(VkDevice device, uint32_t queueFamilyIndex, uint32_t queueIndex,
                                              VkQueue* pQueue)
{
    auto fn = reinterpret_cast<PFN_vkGetDeviceQueue>(g_origVkGetDeviceQueue);
    if (!fn)
        fn = reinterpret_cast<PFN_vkGetDeviceQueue>(ResolveVkFunction("vkGetDeviceQueue"));
    if (fn)
        fn(device, queueFamilyIndex, queueIndex, pQueue);
    if (pQueue && *pQueue) {
        std::lock_guard<std::mutex> lk(g_mutex);
        if (device == g_vk.device && queueFamilyIndex == g_vk.graphicsQueueFamily &&
            g_vk.graphicsQueue == VK_NULL_HANDLE)
            g_vk.graphicsQueue = *pQueue;
    }
}

VKAPI_ATTR VkResult VKAPI_CALL MyVkQueuePresentKHR(VkQueue queue, const VkPresentInfoKHR* pPresentInfo)
{
    PFN_vkQueuePresentKHR original = nullptr;
    {
        std::lock_guard<std::mutex> lk(g_mutex);
        memcpy(&original, &g_origVkQueuePresentKHR, sizeof(original));
    }
    if (!original)
        original = reinterpret_cast<PFN_vkQueuePresentKHR>(ResolveVkFunction("vkQueuePresentKHR"));
    if (!original || !pPresentInfo)
        return original ? original(queue, pPresentInfo) : VK_ERROR_INITIALIZATION_FAILED;

    // Vulkan presents never go through the DXGI Present hook, so the hotkey
    // must be polled here too.
    menu::PollHotkey();

    // Initialize the Vulkan renderer once the device + queue are known (idempotent).
    {
        VkInstance instance;
        VkPhysicalDevice phys;
        VkDevice device;
        uint32_t family;
        VkQueue gq;
        HWND window;
        {
            std::lock_guard<std::mutex> lk(g_mutex);
            instance = g_vk.instance;
            phys = g_vk.physicalDevice;
            device = g_vk.device;
            family = g_vk.graphicsQueueFamily;
            gq = g_vk.graphicsQueue;
            window = g_vk.window;
        }
        if (device != VK_NULL_HANDLE && gq != VK_NULL_HANDLE)
            render::InitVulkan(instance, phys, device, family, gq, window);
    }

    return render::PresentVulkan(queue, pPresentInfo, original);
}

VKAPI_ATTR VkResult VKAPI_CALL MyVkCreateWin32SurfaceKHR(VkInstance instance,
                                                         const VkWin32SurfaceCreateInfoKHR* pCreateInfo,
                                                         const VkAllocationCallbacks* pAllocator,
                                                         VkSurfaceKHR* pSurface)
{
    auto fn = reinterpret_cast<PFN_vkCreateWin32SurfaceKHR>(g_origVkCreateWin32SurfaceKHR);
    if (!fn)
        fn = reinterpret_cast<PFN_vkCreateWin32SurfaceKHR>(ResolveVkFunction("vkCreateWin32SurfaceKHR"));
    if (!fn)
        return VK_ERROR_INITIALIZATION_FAILED;
    VkResult r = fn(instance, pCreateInfo, pAllocator, pSurface);
    if (r == VK_SUCCESS && pCreateInfo && pCreateInfo->hwnd)
        menu::Init(pCreateInfo->hwnd);
    return r;
}

VKAPI_ATTR VkResult VKAPI_CALL MyVkCreateSwapchainKHR(VkDevice device, const VkSwapchainCreateInfoKHR* pCreateInfo,
                                                      const VkAllocationCallbacks* pAllocator,
                                                      VkSwapchainKHR* pSwapchain)
{
    PFN_vkCreateSwapchainKHR fn = nullptr;
    {
        std::lock_guard<std::mutex> lk(g_mutex);
        memcpy(&fn, &g_origVkCreateSwapchainKHR, sizeof(fn));
    }
    if (!fn)
        fn = reinterpret_cast<PFN_vkCreateSwapchainKHR>(ResolveVkFunction("vkCreateSwapchainKHR"));
    if (!fn)
        return VK_ERROR_INITIALIZATION_FAILED;

    // Add SAMPLED so we can read the presented frame; TRANSFER_SRC as a safety
    // for future copies. Standard overlay practice.
    VkSwapchainCreateInfoKHR info = *pCreateInfo;
    info.imageUsage |= VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT;

    VkResult r = fn(device, &info, pAllocator, pSwapchain);
    if (r == VK_SUCCESS && pSwapchain && *pSwapchain) {
        std::lock_guard<std::mutex> lk(g_mutex);
        g_vk.swapchain = *pSwapchain;
        g_vk.swapchainFormat = pCreateInfo->imageFormat;
        g_vk.swapchainExtent = pCreateInfo->imageExtent;
    }
    return r;
}

// ---------------------------------------------------------------------------
// Vtable code hooks. We prefer a tiny hand-written detour that patches only a
// standard 5-byte MSVC prologue and NEVER suspends other threads - MinHook's
// Freeze/Thaw can deadlock when called from inside a game's RHI init chain.
// ---------------------------------------------------------------------------
bool TryManualDetour(void* target, void* detour, void** origOut)
{
    const BYTE* t = static_cast<const BYTE*>(target);
    // Two safe 5-byte prologue patterns:
    //   A: mov [rsp+imm8], r64  (48 89 ?? 24 xx)  - e.g. Present
    //   B: push rbp; push rbx; push rsi; push rdi (40 55 53 56 57) - e.g. factory methods
    const bool patternA = t[0] == 0x48 && t[1] == 0x89 && t[3] == 0x24 &&
                          (t[2] == 0x5C || t[2] == 0x4C || t[2] == 0x54 || t[2] == 0x74 || t[2] == 0x7C ||
                           t[2] == 0x6C);
    const bool patternB = t[0] == 0x40 && t[1] == 0x55 && t[2] == 0x53 && t[3] == 0x56 && t[4] == 0x57;
    if (!patternA && !patternB)
        return false;
    const intptr_t rel = reinterpret_cast<intptr_t>(detour) - (reinterpret_cast<intptr_t>(t) + 5);
    if (rel < INT32_MIN || rel > INT32_MAX)
        return false;

    BYTE* tramp = static_cast<BYTE*>(
        VirtualAlloc(nullptr, 32, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE));
    if (!tramp)
        return false;
    memcpy(tramp, t, 5);
    // Jump back to target+5 with an ABSOLUTE indirect jump. A 32-bit relative
    // jump only works if VirtualAlloc happened to place the trampoline within
    // +-2 GB of the target, which is not guaranteed (and silently jumped into
    // garbage when it did not).
    //   FF 25 00 00 00 00   jmp qword ptr [rip+0]
    //   <8-byte absolute address>
    tramp[5] = 0xFF;
    tramp[6] = 0x25;
    *reinterpret_cast<int32_t*>(tramp + 7) = 0;
    *reinterpret_cast<void**>(tramp + 11) = const_cast<BYTE*>(t + 5);

    DWORD old = 0;
    VirtualProtect(target, 5, PAGE_EXECUTE_READWRITE, &old);
    const_cast<BYTE*>(t)[0] = 0xE9;
    *reinterpret_cast<int32_t*>(const_cast<BYTE*>(t) + 1) = static_cast<int32_t>(rel);
    VirtualProtect(target, 5, old, &old);
    FlushInstructionCache(GetCurrentProcess(), target, 5);

    *origOut = tramp;
    return true;
}

// The D3D12 queue hooks are installed on demand, once the game's real device
// is known (captured from the factory's CreateSwapChain pDevice).

void HookSwapChainMethods(IDXGISwapChain* sc)
{
    if (!sc || g_presentHooked)
        return;
    void** vt = *reinterpret_cast<void***>(sc);
    void* present = vt[8];
    void* present1 = vt[22]; // IDXGISwapChain1::Present1 (flip-model)
    void* resize = vt[13];
    void* resize1 = vt[39]; // IDXGISwapChain3::ResizeBuffers1 (UE5 / XeFG)
    if (!present || !resize)
        return;
    if (TryManualDetour(present, reinterpret_cast<void*>(&PresentHook), &g_origPresentFn)) {
        ++g_hookedCount;
        logg::Write("detour: IDXGISwapChain::Present (manual, no freeze)");
    } else {
        logg::Write("manual detour mismatch: IDXGISwapChain::Present, falling back to MinHook");
        LPVOID tramp = nullptr;
        if (MH_CreateHook(present, reinterpret_cast<void*>(&PresentHook), &tramp) == MH_OK) {
            g_origPresentFn = tramp;
            MH_EnableHook(present);
            ++g_hookedCount;
            logg::Write("inline hook: IDXGISwapChain::Present (MinHook)");
        } else {
            logg::Write("inline hook FAILED: IDXGISwapChain::Present");
        }
    }
    if (present1 && present1 != present) {
        if (TryManualDetour(present1, reinterpret_cast<void*>(&Present1Hook), &g_origPresent1Fn)) {
            logg::Write("detour: IDXGISwapChain1::Present1 (manual, no freeze)");
        } else {
            logg::Write("manual detour mismatch: IDXGISwapChain1::Present1, falling back to MinHook");
            LPVOID tramp = nullptr;
            if (MH_CreateHook(present1, reinterpret_cast<void*>(&Present1Hook), &tramp) == MH_OK) {
                g_origPresent1Fn = tramp;
                MH_EnableHook(present1);
                logg::Write("inline hook: IDXGISwapChain1::Present1 (MinHook)");
            } else {
                logg::Write("inline hook FAILED: IDXGISwapChain1::Present1");
            }
        }
    } else if (present1) {
        logg::Write("Present1 == Present (no separate hook needed)");
    }
    if (!g_origResizeFn) {
        LPVOID tramp = nullptr;
        if (MH_CreateHook(resize, reinterpret_cast<void*>(&ResizeBuffersHook), &tramp) == MH_OK) {
            g_origResizeFn = tramp;
            MH_EnableHook(resize);
        }
    }
    if (resize1 && resize1 != resize && !g_origResize1Fn) {
        LPVOID tramp = nullptr;
        if (MH_CreateHook(resize1, reinterpret_cast<void*>(&ResizeBuffers1Hook), &tramp) == MH_OK) {
            g_origResize1Fn = tramp;
            MH_EnableHook(resize1);
            logg::Write("inline hook: IDXGISwapChain3::ResizeBuffers1");
        }
    }
    g_presentHooked = g_origPresentFn != nullptr;
}

void HookFactoryMethods(IDXGIFactory* factory)
{
    if (!factory || g_factoryHooked)
        return;
    void** vt = *reinterpret_cast<void***>(factory);
    void* create = vt[10];
    void* createHwnd = vt[15];
    if (!create || !createHwnd)
        return;
    if (TryManualDetour(create, reinterpret_cast<void*>(&FactoryCreateSwapChainHook), &g_origFactoryCreateSC)) {
        logg::Write("detour: IDXGIFactory::CreateSwapChain (manual, no freeze)");
    } else {
        logg::Write("manual detour mismatch: IDXGIFactory::CreateSwapChain, falling back to MinHook");
        LPVOID tramp = nullptr;
        if (MH_CreateHook(create, reinterpret_cast<void*>(&FactoryCreateSwapChainHook), &tramp) == MH_OK) {
            g_origFactoryCreateSC = tramp;
            MH_EnableHook(create);
            logg::Write("inline hook: IDXGIFactory::CreateSwapChain (MinHook)");
        } else {
            logg::Write("inline hook FAILED: IDXGIFactory::CreateSwapChain");
        }
    }
    if (TryManualDetour(createHwnd, reinterpret_cast<void*>(&FactoryCreateSwapChainForHwndHook),
                        &g_origFactoryCreateSCHwnd)) {
        logg::Write("detour: IDXGIFactory::CreateSwapChainForHwnd (manual, no freeze)");
    } else {
        logg::Write("manual detour mismatch: IDXGIFactory::CreateSwapChainForHwnd, falling back to MinHook");
        LPVOID tramp = nullptr;
        if (MH_CreateHook(createHwnd, reinterpret_cast<void*>(&FactoryCreateSwapChainForHwndHook), &tramp) == MH_OK) {
            g_origFactoryCreateSCHwnd = tramp;
            MH_EnableHook(createHwnd);
            logg::Write("inline hook: IDXGIFactory::CreateSwapChainForHwnd (MinHook)");
        } else {
            logg::Write("inline hook FAILED: IDXGIFactory::CreateSwapChainForHwnd");
        }
    }
    g_factoryHooked = g_origFactoryCreateSC != nullptr || g_origFactoryCreateSCHwnd != nullptr;
}

// ---------------------------------------------------------------------------
// MinHook inline hooks: patch the exported function entry points themselves,
// so games that resolve functions dynamically (GetProcAddress / delay-load /
// late-loaded engine DLLs, e.g. UE5's D3D12RHI) are caught too.
// ---------------------------------------------------------------------------
struct InlineTarget {
    const wchar_t* dll;
    const char* name;
    void* hookFn;
    void** origSlot;
};

InlineTarget g_inlineTargets[] = {
    { L"dxgi.dll", "CreateDXGIFactory", reinterpret_cast<void*>(&MyCreateDXGIFactory), &g_origCreateDXGIFactory },
    { L"dxgi.dll", "CreateDXGIFactory1", reinterpret_cast<void*>(&MyCreateDXGIFactory1), &g_origCreateDXGIFactory1 },
    { L"dxgi.dll", "CreateDXGIFactory2", reinterpret_cast<void*>(&MyCreateDXGIFactory2), &g_origCreateDXGIFactory2 },
    { L"d3d11.dll", "D3D11CreateDeviceAndSwapChain", reinterpret_cast<void*>(&MyD3D11CreateDeviceAndSwapChain),
      &g_origD3D11CreateDeviceAndSwapChain },
    // NOTE: d3d12.dll exports are deliberately NOT inline-hooked - patching
    // D3D12CreateDevice hangs protected games (NTE). The D3D12 device is
    // captured from the factory's CreateSwapChain pDevice parameter instead,
    // and the renderer uses its own command queue.
    { L"vulkan-1.dll", "vkCreateInstance", reinterpret_cast<void*>(&MyVkCreateInstance), &g_origVkCreateInstance },
    { L"vulkan-1.dll", "vkGetInstanceProcAddr", reinterpret_cast<void*>(&MyVkGetInstanceProcAddr),
      &g_origVkGetInstanceProcAddr },
    { L"vulkan-1.dll", "vkGetDeviceProcAddr", reinterpret_cast<void*>(&MyVkGetDeviceProcAddr),
      &g_origVkGetDeviceProcAddr },
};

void InlineHookOne(InlineTarget& t, bool allowLoad)
{
    HMODULE mod = GetModuleHandleW(t.dll);
    if (!mod) {
        if (!allowLoad)
            return;
        mod = LoadLibraryW(t.dll);
        if (!mod)
            return;
    }
    void* target = reinterpret_cast<void*>(GetProcAddress(mod, t.name));
    if (!target)
        return;
    LPVOID tramp = nullptr;
    MH_STATUS st = MH_CreateHook(target, t.hookFn, &tramp);
    if (st == MH_OK) {
        // ALWAYS take the MH trampoline: calling the raw export address after
        // MH patched it would recurse into our own hook and blow the stack.
        *t.origSlot = tramp;
        MH_EnableHook(target);
        logg::Write("inline hook: %ls!%s", t.dll, t.name);
    } else if (st != MH_ERROR_ALREADY_CREATED) {
        logg::Write("inline hook FAILED: %ls!%s (status=%d)", t.dll, t.name, (int)st);
    }
}

void EnsureInlineHooks(bool allowLoad)
{
    for (auto& t : g_inlineTargets)
        InlineHookOne(t, allowLoad);
}

// ---------------------------------------------------------------------------
// Late module loading (LdrRegisterDllNotification, Windows 8+)
// ---------------------------------------------------------------------------
typedef struct _CFX_UNICODE_STRING {
    USHORT Length;
    USHORT MaximumLength;
    PWSTR Buffer;
} CFX_UNICODE_STRING;

typedef struct _CFX_LDR_DLL_LOADED_NOTIFICATION_DATA {
    ULONG Flags;
    CFX_UNICODE_STRING* FullDllName;
    CFX_UNICODE_STRING* BaseDllName;
    PVOID DllBase;
    ULONG SizeOfImage;
} CFX_LDR_DLL_LOADED_NOTIFICATION_DATA;

typedef struct _CFX_LDR_DLL_UNLOADED_NOTIFICATION_DATA {
    ULONG Flags;
    CFX_UNICODE_STRING* FullDllName;
    CFX_UNICODE_STRING* BaseDllName;
    PVOID DllBase;
    ULONG SizeOfImage;
} CFX_LDR_DLL_UNLOADED_NOTIFICATION_DATA;

typedef union _CFX_LDR_DLL_NOTIFICATION_DATA {
    CFX_LDR_DLL_LOADED_NOTIFICATION_DATA Loaded;
    CFX_LDR_DLL_UNLOADED_NOTIFICATION_DATA Unloaded;
} CFX_LDR_DLL_NOTIFICATION_DATA;

typedef VOID(NTAPI* CFX_PLDR_DLL_NOTIFICATION_FUNCTION)(ULONG, CFX_LDR_DLL_NOTIFICATION_DATA*, PVOID);

#define CFX_LDR_DLL_NOTIFICATION_REASON_LOADED 1

typedef LONG CFX_NTSTATUS; // NTSTATUS may be missing from MinGW's public headers

PVOID g_ldrCookie = nullptr;

VOID NTAPI OnDllNotification(ULONG reason, CFX_LDR_DLL_NOTIFICATION_DATA* data, PVOID /*context*/)
{
    if (reason != CFX_LDR_DLL_NOTIFICATION_REASON_LOADED || !data)
        return;

    // Module name for logging.
    wchar_t name[96] = {};
    if (data->Loaded.BaseDllName && data->Loaded.BaseDllName->Buffer) {
        size_t n = data->Loaded.BaseDllName->Length / sizeof(wchar_t);
        if (n > 90)
            n = 90;
        memcpy(name, data->Loaded.BaseDllName->Buffer, n * sizeof(wchar_t));
    }

    // Inline-hook a target DLL as soon as it loads (its exports exist now).
    if (name[0]) {
        const wchar_t* targets[] = { L"d3d11.dll", L"d3d12.dll", L"dxgi.dll", L"vulkan-1.dll" };
        for (const wchar_t* t : targets) {
            if (_wcsicmp(name, t) == 0) {
                logg::Write("target dll loaded: %ls (inline hooking)", name);
                std::lock_guard<std::mutex> lk(g_mutex);
                for (auto& it : g_inlineTargets) {
                    if (_wcsicmp(it.dll, t) == 0)
                        InlineHookOne(it, true);
                }
                break;
            }
        }
    }
}

} // namespace

// ---------------------------------------------------------------------------
// Public API
// ---------------------------------------------------------------------------
bool Install(bool allowLoadModules)
{
    MH_Initialize();

    {
        std::lock_guard<std::mutex> lk(g_mutex);
        if (g_installed)
            return true;
        g_installed = true;
    }

    // Inline hooks on everything already loaded (dxgi always is; the rest get
    // hooked here only outside DllMain, otherwise from OnDllNotification when
    // they load).
    EnsureInlineHooks(allowLoadModules);
    logg::Write("hooks: inline hook layer installed");

    // Register the loader watch WITHOUT holding g_mutex: a concurrent LoadLibrary
    // holds the loader lock while its notification callback waits for g_mutex,
    // which would deadlock against this call needing the loader lock.
    HMODULE ntdll = GetModuleHandleW(L"ntdll.dll");
    if (ntdll) {
        auto reg = reinterpret_cast<CFX_NTSTATUS(NTAPI*)(ULONG, CFX_PLDR_DLL_NOTIFICATION_FUNCTION, PVOID, PVOID*)>(
            GetProcAddress(ntdll, "LdrRegisterDllNotification"));
        if (reg) {
            CFX_NTSTATUS st = reg(0, &OnDllNotification, nullptr, &g_ldrCookie);
            logg::Write("LdrRegisterDllNotification -> %ld", (long)st);
        } else {
            logg::Write("LdrRegisterDllNotification NOT FOUND");
        }
    }
    return true;
}

long HookedSwapChainCount()
{
    std::lock_guard<std::mutex> lk(g_mutex);
    return g_hookedCount;
}

float QueryDisplayPeakNits(IDXGISwapChain* sc)
{
    static float cached = 0.0f;
    if (cached > 0.0f)
        return cached;

    float peak = 0.0f;
    if (sc) {
        // IDXGISwapChain4 only exposes SetHDRMetaData (no getter); the
        // display's MaxLuminance is the tone mapping target. Log the display
        // peak once for diagnostics.
        IDXGIOutput* out = nullptr;
        if (SUCCEEDED(sc->GetContainingOutput(&out)) && out) {
            IDXGIOutput6* out6 = nullptr;
            if (SUCCEEDED(out->QueryInterface(__uuidof(IDXGIOutput6), reinterpret_cast<void**>(&out6))) && out6) {
                DXGI_OUTPUT_DESC1 d = {};
                if (SUCCEEDED(out6->GetDesc1(&d)))
                    peak = d.MaxLuminance;
                out6->Release();
            }
            out->Release();
        }
    }

    if (peak <= 0.0f)
        peak = 1000.0f;
    cached = peak;
    logg::Write("HDR display peak: %.0f nits (tone mapping target)", peak);
    return peak;
}

const D3D12Capture* D3D12()
{
    return &g_d3d12;
}

ID3D12CommandQueue* D3D12QueueForSwapChain(IDXGISwapChain* swapChain)
{
    std::lock_guard<std::mutex> lk(g_mutex);
    auto it = g_d3d12Queues.find(swapChain);
    if (it != g_d3d12Queues.end())
        return it->second;
    return g_d3d12.queue;
}

const VulkanCapture* Vulkan()
{
    return &g_vk;
}

} // namespace hooks
} // namespace cfx
