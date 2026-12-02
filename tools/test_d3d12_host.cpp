// D3D12 end-to-end smoke test.
//
// Loads CameraFilters.asi, creates a WARP D3D12 device + swapchain, submits a
// clear every frame and presents a few frames. Exercises the exact path that
// used to crash: device capture from CreateSwapChain -> CreateCommandQueue /
// ExecuteCommandLists hooks -> renderer created on Present.
#include <windows.h>

#include <d3d12.h>
#include <dxgi1_2.h>

#include <cstdio>

namespace {

LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    return DefWindowProcW(hwnd, msg, wp, lp);
}

HWND CreateHiddenWindow()
{
    WNDCLASSEXW wc = {};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = &WndProc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = L"CameraFiltersTestWindow";
    RegisterClassExW(&wc);
    return CreateWindowExW(0, wc.lpszClassName, L"CameraFilters test", WS_OVERLAPPEDWINDOW, 0, 0, 320, 240,
                           nullptr, nullptr, wc.hInstance, nullptr);
}

} // namespace

int main(int argc, char** argv)
{
    const wchar_t* dll = L"CameraFilters.asi";
    if (argc > 1) {
        static wchar_t path[MAX_PATH];
        MultiByteToWideChar(CP_ACP, 0, argv[1], -1, path, MAX_PATH);
        dll = path;
    }

    HMODULE module = LoadLibraryW(dll);
    printf("LoadLibraryW -> %p (err=%lu)\n", module, GetLastError());
    if (!module)
        return 1;
    auto initialize = reinterpret_cast<void (*)()>(GetProcAddress(module, "InitializeASI"));
    if (initialize)
        initialize();

    HWND hwnd = CreateHiddenWindow();
    printf("hwnd=%p\n", hwnd);
    if (!hwnd)
        return 2;

    IDXGIFactory2* factory = nullptr;
    HMODULE dxgi = LoadLibraryW(L"dxgi.dll");
    auto createFactory2 = reinterpret_cast<HRESULT(WINAPI*)(UINT, REFIID, void**)>(
        dxgi ? GetProcAddress(dxgi, "CreateDXGIFactory2") : nullptr);
    HRESULT hr = createFactory2 ? createFactory2(0, __uuidof(IDXGIFactory2), reinterpret_cast<void**>(&factory))
                                : E_FAIL;
    printf("CreateDXGIFactory2 -> 0x%X factory=%p\n", (unsigned)hr, factory);
    if (FAILED(hr))
        return 3;

    HMODULE d3d12 = LoadLibraryW(L"d3d12.dll");
    auto createDevice = reinterpret_cast<HRESULT(WINAPI*)(IUnknown*, D3D_FEATURE_LEVEL, REFIID, void**)>(
        d3d12 ? GetProcAddress(d3d12, "D3D12CreateDevice") : nullptr);
    ID3D12Device* device = nullptr;
    hr = createDevice ? createDevice(nullptr, D3D_FEATURE_LEVEL_11_0, __uuidof(ID3D12Device),
                                     reinterpret_cast<void**>(&device))
                      : E_FAIL;
    printf("D3D12CreateDevice(WARP) -> 0x%X device=%p\n", (unsigned)hr, device);
    if (FAILED(hr))
        return 4;

    ID3D12CommandQueue* queue = nullptr;
    D3D12_COMMAND_QUEUE_DESC qd = {};
    qd.Type = D3D12_COMMAND_LIST_TYPE_DIRECT;
    hr = device->CreateCommandQueue(&qd, __uuidof(ID3D12CommandQueue), reinterpret_cast<void**>(&queue));
    printf("CreateCommandQueue -> 0x%X queue=%p\n", (unsigned)hr, queue);
    if (FAILED(hr))
        return 5;

    DXGI_SWAP_CHAIN_DESC1 scd = {};
    scd.Width = 320;
    scd.Height = 240;
    scd.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    scd.SampleDesc.Count = 1;
    scd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    scd.BufferCount = 2;
    scd.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
    scd.AlphaMode = DXGI_ALPHA_MODE_UNSPECIFIED;

    IDXGISwapChain1* swapchain = nullptr;
    hr = factory->CreateSwapChainForHwnd(queue, hwnd, &scd, nullptr, nullptr, &swapchain);
    printf("CreateSwapChainForHwnd -> 0x%X swapchain=%p\n", (unsigned)hr, swapchain);
    if (FAILED(hr))
        return 6;

    ID3D12CommandAllocator* allocator = nullptr;
    hr = device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, __uuidof(ID3D12CommandAllocator),
                                        reinterpret_cast<void**>(&allocator));
    if (FAILED(hr))
        return 7;

    ID3D12GraphicsCommandList* list = nullptr;
    hr = device->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, allocator, nullptr,
                                   __uuidof(ID3D12GraphicsCommandList), reinterpret_cast<void**>(&list));
    if (FAILED(hr))
        return 8;
    list->Close();

    ID3D12Fence* fence = nullptr;
    hr = device->CreateFence(0, D3D12_FENCE_FLAG_NONE, __uuidof(ID3D12Fence), reinterpret_cast<void**>(&fence));
    if (FAILED(hr))
        return 10;
    HANDLE fenceEvent = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    UINT64 fenceValue = 0;

    for (int frame = 0; frame < 6; ++frame) {
        allocator->Reset();
        list->Reset(allocator, nullptr);
        // An empty list is enough: ExecuteCommandLists must be called before
        // Present so the queue hook can capture the game's queue. The filter
        // itself does all the rendering and barriers in its Present hook.
        list->Close();

        ID3D12CommandList* lists[] = { list };
        queue->ExecuteCommandLists(1, lists);

        hr = swapchain->Present(1, 0);
        printf("frame %d: Present -> 0x%X\n", frame, (unsigned)hr);
        if (FAILED(hr))
            return 11;

        // Wait for the GPU before resetting the allocator next frame.
        ++fenceValue;
        if (SUCCEEDED(queue->Signal(fence, fenceValue))) {
            if (fence->GetCompletedValue() < fenceValue) {
                fence->SetEventOnCompletion(fenceValue, fenceEvent);
                WaitForSingleObject(fenceEvent, 5000);
            }
        }
    }

    printf("RESULT: PASS\n");
    return 0;
}
