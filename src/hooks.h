// CameraFilters - hook layer public API + API capture structs.
#pragma once

#include <windows.h>
#include <dxgi1_4.h>
#include <d3d12.h>
#ifndef VK_USE_PLATFORM_WIN32_KHR
#define VK_USE_PLATFORM_WIN32_KHR
#endif
#include <vulkan/vulkan.h>

namespace cfx {
namespace hooks {

// Installs all hooks (DXGI/D3D11/D3D12/Vulkan capture + swapchain present).
// Call once at startup. allowLoadModules=false keeps the install passive: DLLs
// that are not loaded yet are hooked later through LdrRegisterDllNotification
// or on the first DXGI factory call. Keep it false so the plugin never forces
// d3d11/d3d12/vulkan into a process that does not use them.
bool Install(bool allowLoadModules);

// Unregisters loader notifications on dynamic DLL unload.
void Shutdown();

// Number of IDXGISwapChain present hooks currently installed.
long HookedSwapChainCount();

// Display peak luminance in nits (IDXGIOutput6), cached. Returns 1000 when the
// output cannot be queried (flip-model/hidden windows). Used as the HDR tone
// mapping target when the user leaves "Peak nits" on Auto.
float QueryDisplayPeakNits(IDXGISwapChain* swapChain);
// Swap chain currently being filtered (FG output when active, otherwise the
// primary game swap chain). May be null on Vulkan or before the first present.
IDXGISwapChain* ActiveSwapChain();
// Detected upscalers / frame-generation modules (DLSS, Streamline, FSR, XeSS).
const char* UpscalerStatus();
// True while a secondary (frame-generation) output swap chain owns the filter.
bool FrameGenerationActive();

// Invalidates the cached display peak luminance (called on resize / display change).
void InvalidateDisplayPeakNits();

// Cached display peak without touching a swap chain (0 = not queried yet).
// Used by the menu to show what "0 = auto" resolves to.
float CachedDisplayPeakNits();

// Returns true if IDXGISwapChain3::SetColorSpace1 was explicitly called on
// `swapChain`, writing the recorded color space to `outColorSpace`.
bool QuerySwapChainColorSpace(IDXGISwapChain* swapChain, DXGI_COLOR_SPACE_TYPE* outColorSpace);

// The colour space the *game* declared, ignoring CameraFilters' own output
// switch. Used to decide whether the input frame is SDR or native PQ.
bool QueryGameSwapChainColorSpace(IDXGISwapChain* swapChain, DXGI_COLOR_SPACE_TYPE* outColorSpace);

// Switches one swap chain (or every active swap chain, including OptiScaler's
// frame-generation output) to HDR10 PQ or SDR/G22. Returns false when the
// format/display does not support the requested space.
bool SetSwapChainColorSpace(IDXGISwapChain* swapChain, bool pq);
bool SetAllSwapChainsColorSpace(bool pq);
// True when the game (or a new FG swap chain) changed the declared colour
// space since the last re-assert. Renderers use this instead of calling
// SetColorSpace1 every N frames.
bool ColorSpaceDirty();
void ClearColorSpaceDirty();
// True when the primary and frame-generation swap chains already use the
// requested space. Used to skip redundant SetColorSpace1 calls, which can make
// the display briefly re-sync (a visible flash) even when nothing changed.
bool ColorSpaceMatches(bool pq);
// Restore each active output to the colour space last requested by the game.
// If the game never declared one, restore DXGI's SDR/G22 default.
bool RestoreGameSwapChainsColorSpace();

// Last resolved HDR/container state, published by the active backend for the
// menu readout. `pq` is the pipeline decision (after the container override and
// the display fallback), `known` is true when the container colour space was
// actually observed.
struct HdrContainerState {
    bool valid = false;
    bool known = false;   // the game declared its input colour space
    bool inputPq = false; // the game's input is HDR10 PQ
    bool pq = false;      // our output is HDR10 PQ
    bool scRgb = false;   // output remains linear scRGB
    bool tenBit = false;
    bool displayHdr = false;
};
void SetHdrContainerState(bool known, bool inputPq, bool outputPq, bool tenBit, bool displayHdr, bool scRgb);
HdrContainerState HdrContainer();

// D3D12 context. The device is captured from the factory's CreateSwapChain
// pDevice parameter; the command queue via the CreateCommandQueue code hook
// (installed with a WARP probe device at the first factory hit - never inside
// the game's RHI init chain). Pointers are borrowed.
struct D3D12Capture {
    ID3D12Device* device = nullptr;          // AddRef'd, valid for process lifetime
    ID3D12CommandQueue* queue = nullptr;     // game's queue (used by the renderer)
};
const D3D12Capture* D3D12();

// Queue associated with a specific swap chain. Frame generation creates a
// secondary swap chain with its own DIRECT queue; submitting on the primary
// queue for that swap chain hangs the device (WuWa 0x887A002B). Returns the
// captured queue for `swapChain`, falling back to the global game queue.
ID3D12CommandQueue* D3D12QueueForSwapChain(IDXGISwapChain* swapChain);

// Vulkan context captured from vkCreateDevice / vkGetDeviceQueue /
// vkCreateWin32SurfaceKHR / vkCreateSwapchainKHR.
struct VulkanCapture {
    VkInstance instance = VK_NULL_HANDLE;
    VkPhysicalDevice physicalDevice = VK_NULL_HANDLE;
    VkDevice device = VK_NULL_HANDLE;
    uint32_t graphicsQueueFamily = UINT32_MAX;
    VkQueue graphicsQueue = VK_NULL_HANDLE;
    HWND window = nullptr;
    // Swapchain (created with SAMPLED|TRANSFER_SRC usage added by our hook so
    // the renderer can read the presented frame).
    VkSwapchainKHR swapchain = VK_NULL_HANDLE;
    VkFormat swapchainFormat = VK_FORMAT_UNDEFINED;
    VkColorSpaceKHR swapchainColorSpace = VK_COLOR_SPACE_SRGB_NONLINEAR_KHR;
    VkExtent2D swapchainExtent = {};
};
const VulkanCapture* Vulkan();

// Returns true if the queue family of `queue` was recorded from vkGetDeviceQueue(2).
bool QueryVulkanQueueFamily(VkQueue queue, uint32_t* outFamily);

} // namespace hooks
} // namespace cfx
