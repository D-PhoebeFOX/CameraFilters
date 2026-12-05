// Regression test for the dynamic imports.
//
// The ASI must not statically depend on d3d12.dll / dxgi.dll /
// d3dcompiler_47.dll: early injection (OptiScaler loads plugins from its own
// DllMain) happens before the game's local graphics proxy is ready, and a
// static import then fails with ERROR_DLL_INIT_FAILED (0x45A).
//
// This host deliberately does NOT link d3d12/dxgi/d3dcompiler. It calls the
// __wrap_* functions directly, so a successful run proves they load the real
// DLLs on demand.
#include <windows.h>
#include <d3d12.h>
#include <d3dcompiler.h>
#include <dxgi.h>

#include <cstdio>

extern "C" HRESULT WINAPI __wrap_D3D12SerializeRootSignature(const D3D12_ROOT_SIGNATURE_DESC*, D3D_ROOT_SIGNATURE_VERSION,
                                                             ID3DBlob**, ID3DBlob**);
extern "C" HRESULT WINAPI __wrap_D3DCompile(LPCVOID, SIZE_T, LPCSTR, const D3D_SHADER_MACRO*, ID3DInclude*, LPCSTR,
                                             LPCSTR, UINT, UINT, ID3DBlob**, ID3DBlob**);
extern "C" HRESULT WINAPI __wrap_CreateDXGIFactory1(REFIID, void**);

int main()
{
    bool ok = true;

    // D3DCompile: a trivial pixel shader.
    {
        static const char kSource[] = "float4 main() : SV_Target { return 0; }";
        ID3DBlob* blob = nullptr;
        ID3DBlob* errors = nullptr;
        const HRESULT hr = __wrap_D3DCompile(kSource, sizeof(kSource) - 1, "dynimport-test", nullptr, nullptr, "main",
                                             "ps_4_0", 0, 0, &blob, &errors);
        std::printf("D3DCompile -> 0x%08X, blob=%p\n", static_cast<unsigned>(hr), static_cast<void*>(blob));
        if (FAILED(hr) || !blob)
            ok = false;
        if (blob)
            blob->Release();
        if (errors)
            errors->Release();
    }

    // CreateDXGIFactory1: used by the ImGui D3D12 backend.
    {
        IDXGIFactory1* factory = nullptr;
        const HRESULT hr = __wrap_CreateDXGIFactory1(__uuidof(IDXGIFactory1), reinterpret_cast<void**>(&factory));
        std::printf("CreateDXGIFactory1 -> 0x%08X, factory=%p\n", static_cast<unsigned>(hr),
                    static_cast<void*>(factory));
        if (FAILED(hr) || !factory)
            ok = false;
        if (factory)
            factory->Release();
    }

    // D3D12SerializeRootSignature: used when the D3D12 pipeline is created.
    {
        D3D12_ROOT_SIGNATURE_DESC desc = {};
        ID3DBlob* blob = nullptr;
        ID3DBlob* errors = nullptr;
        const HRESULT hr = __wrap_D3D12SerializeRootSignature(&desc, D3D_ROOT_SIGNATURE_VERSION_1, &blob, &errors);
        std::printf("D3D12SerializeRootSignature -> 0x%08X, blob=%p\n", static_cast<unsigned>(hr),
                    static_cast<void*>(blob));
        if (FAILED(hr) || !blob)
            ok = false;
        if (blob)
            blob->Release();
        if (errors)
            errors->Release();
    }

    std::printf("RESULT: %s\n", ok ? "PASS" : "FAIL");
    return ok ? 0 : 1;
}
