// Offline compile test for the embedded D3D11 shaders.
//
// The D3D12 pixel test proves the runtime pipeline, but D3D11 compiles the same
// source as ps_4_0, which is stricter about some intrinsic overloads. Compile
// every pass here so a shader-only change cannot break D3D11 silently.
#include <windows.h>
#include <d3d11.h>

#include <cstdio>
#include <cstring>

#include "shaders_hlsl.h"

namespace {

typedef HRESULT(WINAPI* PFN_D3DCompile)(LPCVOID, SIZE_T, LPCSTR, const void*, void*, LPCSTR, LPCSTR,
                                        UINT, UINT, void**, void**);

PFN_D3DCompile GetD3DCompile()
{
    static PFN_D3DCompile p = nullptr;
    if (p)
        return p;
    HMODULE mod = LoadLibraryW(L"d3dcompiler_47.dll");
    if (!mod)
        mod = LoadLibraryW(L"d3dcompiler_43.dll");
    if (!mod)
        return nullptr;
    p = reinterpret_cast<PFN_D3DCompile>(GetProcAddress(mod, "D3DCompile"));
    return p;
}

bool Compile(const char* name, const char* src, const char* entry, const char* profile, PFN_D3DCompile compile)
{
    void* code = nullptr;
    void* errors = nullptr;
    const HRESULT hr = compile(src, static_cast<SIZE_T>(strlen(src)), name, nullptr, nullptr, entry, profile, 0, 0,
                               &code, &errors);
    if (errors) {
        auto* blob = static_cast<ID3DBlob*>(errors);
        if (hr != S_OK)
            std::printf("%s (%s):\n%s\n", name, profile, static_cast<const char*>(blob->GetBufferPointer()));
        blob->Release();
    }
    if (code) {
        static_cast<ID3DBlob*>(code)->Release();
    }
    if (hr == S_OK)
        std::printf("%s (%s): PASS\n", name, profile);
    else
        std::printf("%s (%s): FAIL hr=0x%08X\n", name, profile, static_cast<unsigned>(hr));
    return hr == S_OK;
}

} // namespace

int main()
{
    PFN_D3DCompile compile = GetD3DCompile();
    if (!compile) {
        std::printf("D3DCompile not available\n");
        std::printf("RESULT: FAIL\n");
        return 1;
    }

    bool ok = true;
    ok = Compile("VSMain", cfx::shaders::kVsSrc, "VSMain", "vs_4_0", compile) && ok;
    ok = Compile("PSFinal", cfx::shaders::kPsFinal, "PSMain", "ps_4_0", compile) && ok;
    ok = Compile("PSBright", cfx::shaders::kPsBright, "PSMain", "ps_4_0", compile) && ok;
    ok = Compile("PSBlurH", cfx::shaders::kPsBlurH, "PSMain", "ps_4_0", compile) && ok;
    ok = Compile("PSBlurV", cfx::shaders::kPsBlurV, "PSMain", "ps_4_0", compile) && ok;
    ok = Compile("PSComposite", cfx::shaders::kPsComposite, "PSMain", "ps_4_0", compile) && ok;
    // D3D12 uses ps_5_0; compile the heavy final pass here too so a newer
    // compiler path cannot fail only at runtime.
    ok = Compile("PSFinal-D3D12", cfx::shaders::kPsFinal, "PSMain", "ps_5_0", compile) && ok;

    std::printf("RESULT: %s\n", ok ? "PASS" : "FAIL");
    return ok ? 0 : 1;
}
