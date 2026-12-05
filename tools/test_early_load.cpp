// Early-injection regression test.
//
// OptiScaler loads ASI plugins from its own DllMain, before the game's local
// d3d12/dxgi proxy may be initialized. A static import of d3d12.dll made
// LoadLibrary(CameraFilters.asi) fail with ERROR_DLL_INIT_FAILED (0x45A).
//
// This host links nothing graphics-related and only loads the ASI. It must
// succeed without bringing d3d12.dll into the process.
#include <windows.h>

#include <cstdio>

int main()
{
    const HMODULE before = GetModuleHandleW(L"d3d12.dll");
    SetLastError(0);
    HMODULE asi = LoadLibraryW(L"CameraFilters.asi");
    const DWORD err = GetLastError();
    const HMODULE after = GetModuleHandleW(L"d3d12.dll");

    std::printf("LoadLibrary(CameraFilters.asi) -> %p, error=%lu (0x%lX)\n", static_cast<void*>(asi),
                static_cast<unsigned long>(err), static_cast<unsigned long>(err));
    std::printf("d3d12.dll before=%p after=%p\n", static_cast<void*>(before), static_cast<void*>(after));

    const bool ok = asi != nullptr && before == nullptr && after == nullptr;
    if (asi)
        FreeLibrary(asi);
    std::printf("RESULT: %s\n", ok ? "PASS" : "FAIL");
    return ok ? 0 : 1;
}
