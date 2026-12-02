// Dumps the prologue bytes of the functions we want to detour, to tune the
// manual detour patterns in hooks.cpp.
#include <windows.h>
#include <dxgi.h>
#include <d3d11.h>
#include <d3d12.h>
#include <cstdio>

void dump(const char* name, void* fn)
{
    unsigned char* b = (unsigned char*)fn;
    printf("%-40s @ %p : ", name, fn);
    for (int i = 0; i < 16; ++i)
        printf("%02X ", b[i]);
    printf("\n");
}

int main()
{
    IDXGIFactory* f = nullptr;
    if (SUCCEEDED(CreateDXGIFactory(__uuidof(IDXGIFactory), (void**)&f)) && f) {
        void** vt = *(void***)f;
        dump("factory.CreateSwapChain", vt[10]);
        dump("factory.CreateSwapChainForHwnd", vt[15]);
        f->Release();
    }

    ID3D11Device* dev = nullptr;
    ID3D11DeviceContext* ctx = nullptr;
    IDXGISwapChain* sc = nullptr;
    DXGI_SWAP_CHAIN_DESC sd = {};
    sd.BufferCount = 1;
    sd.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    sd.OutputWindow = GetConsoleWindow();
    sd.SampleDesc.Count = 1;
    sd.Windowed = TRUE;
    if (SUCCEEDED(D3D11CreateDeviceAndSwapChain(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, 0, nullptr, 0,
                                                D3D11_SDK_VERSION, &sd, &sc, &dev, nullptr, &ctx)) &&
        sc) {
        void** svt = *(void***)sc;
        dump("swapchain.Present", svt[8]);
        dump("swapchain.ResizeBuffers", svt[13]);
        sc->Release();
    }
    if (dev)
        dev->Release();
    if (ctx)
        ctx->Release();

    typedef HRESULT(WINAPI* FnD12)(IUnknown*, D3D_FEATURE_LEVEL, REFIID, void**);
    HMODULE d12 = LoadLibraryW(L"d3d12.dll");
    if (d12) {
        auto fn = (FnD12)GetProcAddress(d12, "D3D12CreateDevice");
        dump("D3D12CreateDevice", (void*)fn);
        ID3D12Device* d = nullptr;
        if (fn && SUCCEEDED(fn(nullptr, D3D_FEATURE_LEVEL_11_0, __uuidof(ID3D12Device), (void**)&d)) && d) {
            void** dvt = *(void***)d;
            dump("d12.CreateCommandQueue", dvt[8]);
            dump("d12.CreateCommandList", dvt[12]);
            d->Release();
        }
    }
    return 0;
}
