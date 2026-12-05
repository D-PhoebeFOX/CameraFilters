// CameraFilters - renderer entry points (DX + Vulkan).
#pragma once

#ifndef VK_USE_PLATFORM_WIN32_KHR
#define VK_USE_PLATFORM_WIN32_KHR
#endif
#include <vulkan/vulkan.h>

#include "filter.h"

struct IDXGISwapChain;

namespace cfx {
namespace render {

// Creates the renderer matching the device behind the swapchain
// (D3D11 or D3D12; returns null for other device types). May return null while
// the D3D12 command queue has not been captured yet - callers retry every frame.
render::Renderer* CreateForSwapChain(IDXGISwapChain* swapChain);

// Vulkan renderer (no IDXGISwapChain involved; driven from the
// vkQueuePresentKHR hook). Idempotent.
void InitVulkan(VkInstance instance, VkPhysicalDevice physicalDevice, VkDevice device,
                uint32_t graphicsQueueFamily, VkQueue graphicsQueue, void* window);

// Called from our vkQueuePresentKHR hook. Records the filter passes + menu into
// a command buffer, submits it on `queue` waiting on the original semaphores,
// then calls `original` with a rewritten present info that waits on our own
// semaphore instead.
VkResult PresentVulkan(VkQueue queue, const VkPresentInfoKHR* pPresentInfo, PFN_vkQueuePresentKHR original);

// Tears down the Vulkan renderer before the game destroys our tracked
// VkDevice (device recreation / TDR recovery).
void DestroyVulkan();

} // namespace render
} // namespace cfx
