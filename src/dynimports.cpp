// CameraFilters - optional-DLL imports resolved at call time.
//
// The ASI is injected very early in some games (OptiScaler loads plugins from
// its own DllMain, before the game's graphics backend is initialized). A static
// import of the game-local d3d12.dll / d3dcompiler_47.dll / dxgi.dll makes
// LoadLibrary(CameraFilters.asi) fail with ERROR_DLL_INIT_FAILED (0x45A) before
// we can install a single hook. That looked like "only D3D12 injection works".
//
// The build links these symbols with -Wl,--wrap=<symbol>; the linker redirects
// every reference (including the ImGui DX11/DX12 backends) to the matching
// __wrap_* function below. Each one loads the real DLL on first use, so the ASI
// itself has no load-time dependency on a graphics DLL.
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <d3d12.h>
#include <d3dcompiler.h>
#include <dxgi.h>

#include "logg.h"

namespace {

HMODULE LoadFirst(const wchar_t* const* names, int count)
{
    for (int i = 0; i < count; ++i) {
        HMODULE mod = GetModuleHandleW(names[i]);
        if (!mod)
            mod = LoadLibraryW(names[i]);
        if (mod)
            return mod;
    }
    return nullptr;
}

} // namespace

extern "C" HRESULT WINAPI __wrap_D3D12SerializeRootSignature(const D3D12_ROOT_SIGNATURE_DESC* desc,
                                                             D3D_ROOT_SIGNATURE_VERSION version,
                                                             ID3DBlob** blob, ID3DBlob** errorBlob)
{
    using Fn = HRESULT(WINAPI*)(const D3D12_ROOT_SIGNATURE_DESC*, D3D_ROOT_SIGNATURE_VERSION, ID3DBlob**,
                               ID3DBlob**);
    static const wchar_t* kNames[] = { L"d3d12.dll" };
    static Fn fn = reinterpret_cast<Fn>(
        []() -> void* {
            HMODULE mod = LoadFirst(kNames, 1);
            return mod ? reinterpret_cast<void*>(GetProcAddress(mod, "D3D12SerializeRootSignature")) : nullptr;
        }());
    if (!fn) {
        cfx::logg::Write("d3d12.dll!D3D12SerializeRootSignature unavailable");
        return E_FAIL;
    }
    return fn(desc, version, blob, errorBlob);
}

extern "C" HRESULT WINAPI __wrap_D3DCompile(LPCVOID src, SIZE_T srcSize, LPCSTR sourceName,
                                             const D3D_SHADER_MACRO* defines, ID3DInclude* include,
                                             LPCSTR entryPoint, LPCSTR target, UINT flags1, UINT flags2,
                                             ID3DBlob** code, ID3DBlob** errors)
{
    using Fn = HRESULT(WINAPI*)(LPCVOID, SIZE_T, LPCSTR, const D3D_SHADER_MACRO*, ID3DInclude*, LPCSTR, LPCSTR,
                               UINT, UINT, ID3DBlob**, ID3DBlob**);
    static const wchar_t* kNames[] = { L"d3dcompiler_47.dll", L"d3dcompiler_43.dll", L"d3dcompiler.dll" };
    static Fn fn = reinterpret_cast<Fn>(
        []() -> void* {
            HMODULE mod = LoadFirst(kNames, 3);
            return mod ? reinterpret_cast<void*>(GetProcAddress(mod, "D3DCompile")) : nullptr;
        }());
    if (!fn) {
        cfx::logg::Write("d3dcompiler_47.dll!D3DCompile unavailable");
        return E_FAIL;
    }
    return fn(src, srcSize, sourceName, defines, include, entryPoint, target, flags1, flags2, code, errors);
}

extern "C" HRESULT WINAPI __wrap_CreateDXGIFactory1(REFIID riid, void** factory)
{
    using Fn = HRESULT(WINAPI*)(REFIID, void**);
    static const wchar_t* kNames[] = { L"dxgi.dll" };
    static Fn fn = reinterpret_cast<Fn>(
        []() -> void* {
            HMODULE mod = LoadFirst(kNames, 1);
            return mod ? reinterpret_cast<void*>(GetProcAddress(mod, "CreateDXGIFactory1")) : nullptr;
        }());
    if (!fn) {
        cfx::logg::Write("dxgi.dll!CreateDXGIFactory1 unavailable");
        return E_FAIL;
    }
    return fn(riid, factory);
}
