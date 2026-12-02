// CameraFilters - renderer dispatch (DX path). The Vulkan renderer lives in
// vulkan_renderer.cpp.
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <dxgi.h>
#include <d3d11.h>
#include <d3d12.h>

#include "filter.h"
#include "hooks.h"
#include "render.h"

namespace cfx {
namespace render {

// Defined in d3d11_renderer.cpp / d3d12_renderer.cpp.
Renderer* CreateD3D11Renderer(IDXGISwapChain* swapChain, ID3D11Device* device);
Renderer* CreateD3D12Renderer(IDXGISwapChain* swapChain, ID3D12Device* device);

Renderer* CreateForSwapChain(IDXGISwapChain* swapChain)
{
    if (!swapChain)
        return nullptr;

    ID3D11Device* dev11 = nullptr;
    if (SUCCEEDED(swapChain->GetDevice(__uuidof(ID3D11Device), reinterpret_cast<void**>(&dev11)))) {
        Renderer* r = CreateD3D11Renderer(swapChain, dev11);
        dev11->Release();
        return r;
    }

    ID3D12Device* dev12 = nullptr;
    if (SUCCEEDED(swapChain->GetDevice(__uuidof(ID3D12Device), reinterpret_cast<void**>(&dev12)))) {
        Renderer* r = CreateD3D12Renderer(swapChain, dev12);
        dev12->Release();
        return r;
    }
    return nullptr;
}

} // namespace render
} // namespace cfx
