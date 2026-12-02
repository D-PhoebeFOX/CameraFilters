// Regression test host: loads CameraFilters.asi, calls InitializeASI, and then
// REALLY calls CreateDXGIFactory through a static import - exercising the
// IAT-patch + MinHook chain (the exact path that used to stack-overflow).
#include <windows.h>
#include <dxgi.h>
#include <cstdio>

int main()
{
    printf("loading CameraFilters.asi...\n");
    HMODULE m = LoadLibraryW(L"CameraFilters.asi");
    printf("LoadLibrary -> %p\n", m);
    if (m) {
        auto init = reinterpret_cast<void (*)()>(GetProcAddress(m, "InitializeASI"));
        if (init)
            init();
    }

    printf("calling CreateDXGIFactory (static import)...\n");
    IDXGIFactory* factory = nullptr;
    HRESULT hr = CreateDXGIFactory(__uuidof(IDXGIFactory), reinterpret_cast<void**>(&factory));
    printf("CreateDXGIFactory -> hr=0x%X factory=%p\n", static_cast<unsigned>(hr), factory);
    if (factory)
        factory->Release();

    printf("done. sleeping 3s for the hook worker...\n");
    Sleep(2500);
    return 0;
}
