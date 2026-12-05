#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <d3dcompiler.h>

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <cwchar>
#include <string>
#include <vector>

#include "logg.h"
#include "shader_cache.h"
#include "shaders_dxbc.h"

namespace cfx {
namespace shader_cache {
namespace {

constexpr const char* kCacheVersion = "cfx-dxbc-v1";

uint64_t Fnv1a(uint64_t h, const void* data, size_t size)
{
    const auto* p = static_cast<const unsigned char*>(data);
    for (size_t i = 0; i < size; ++i) {
        h ^= p[i];
        h *= 1099511628211ull;
    }
    return h;
}

std::wstring CacheDir()
{
    wchar_t local[32768] = {};
    const DWORD n = GetEnvironmentVariableW(L"LOCALAPPDATA", local, 32768);
    std::wstring dir;
    if (n > 0 && n < 32768) {
        dir = local;
        dir += L"\\CameraFilters\\shadercache";
    } else {
        wchar_t exe[32768] = {};
        const DWORD len = GetModuleFileNameW(nullptr, exe, 32768);
        if (len == 0 || len >= 32768)
            return {};
        std::wstring path(exe, len);
        const size_t slash = path.find_last_of(L"\\/");
        dir = slash == std::wstring::npos ? L"." : path.substr(0, slash);
        dir += L"\\CameraFilters_shaders\\cache";
    }
    return dir;
}

void EnsureCacheDir(const std::wstring& dir)
{
    if (dir.empty())
        return;
    std::wstring parent = dir;
    const size_t slash = parent.find_last_of(L"\\/");
    if (slash != std::wstring::npos) {
        parent.resize(slash);
        CreateDirectoryW(parent.c_str(), nullptr);
    }
    CreateDirectoryW(dir.c_str(), nullptr);
}

bool ReadFileBytes(const std::wstring& path, std::vector<char>& data)
{
    HANDLE f = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                           FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE)
        return false;
    LARGE_INTEGER size = {};
    if (!GetFileSizeEx(f, &size) || size.QuadPart <= 0 || size.QuadPart > (64ll << 20)) {
        CloseHandle(f);
        return false;
    }
    data.resize(static_cast<size_t>(size.QuadPart));
    DWORD read = 0;
    const bool ok = ReadFile(f, data.data(), static_cast<DWORD>(data.size()), &read, nullptr) &&
                    read == data.size();
    CloseHandle(f);
    return ok;
}

void WriteFileBytes(const std::wstring& path, const void* data, size_t size)
{
    HANDLE f = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL,
                           nullptr);
    if (f == INVALID_HANDLE_VALUE)
        return;
    DWORD written = 0;
    WriteFile(f, data, static_cast<DWORD>(size), &written, nullptr);
    CloseHandle(f);
}

using D3DCompileFn = HRESULT(WINAPI*)(LPCVOID, SIZE_T, LPCSTR, const D3D_SHADER_MACRO*, ID3DInclude*, LPCSTR,
                                       LPCSTR, UINT, UINT, ID3DBlob**, ID3DBlob**);
using D3DCreateBlobFn = HRESULT(WINAPI*)(SIZE_T, ID3DBlob**);

HMODULE CompilerModule()
{
    static HMODULE mod = LoadLibraryW(L"d3dcompiler_47.dll");
    return mod;
}

D3DCompileFn GetCompiler()
{
    static D3DCompileFn fn = []() -> D3DCompileFn {
        HMODULE mod = CompilerModule();
        return mod ? reinterpret_cast<D3DCompileFn>(GetProcAddress(mod, "D3DCompile")) : nullptr;
    }();
    return fn;
}

D3DCreateBlobFn GetBlobFactory()
{
    static D3DCreateBlobFn fn = []() -> D3DCreateBlobFn {
        HMODULE mod = CompilerModule();
        return mod ? reinterpret_cast<D3DCreateBlobFn>(GetProcAddress(mod, "D3DCreateBlob")) : nullptr;
    }();
    return fn;
}

} // namespace

bool Compile(const char* src, const char* entry, const char* profile, ID3DBlob** out)
{
    if (!src || !entry || !profile || !out)
        return false;
    *out = nullptr;

    uint64_t hash = 1469598103934665603ull;
    hash = Fnv1a(hash, src, std::strlen(src));
    hash = Fnv1a(hash, entry, std::strlen(entry));
    hash = Fnv1a(hash, profile, std::strlen(profile));
    hash = Fnv1a(hash, kCacheVersion, std::strlen(kCacheVersion));

    const std::wstring dir = CacheDir();
    wchar_t name[64] = {};
    std::swprintf(name, 64, L"\\%016llX.dxbc", static_cast<unsigned long long>(hash));
    const std::wstring path = dir + name;

    // Shipped with the ASI: no runtime compile and no first-use hitch.
    D3DCreateBlobFn blobFactory = GetBlobFactory();
    for (const auto& blob : kEmbeddedBlobs) {
        if (blob.hash == hash && blob.data && blob.size > 0 && blobFactory) {
            ID3DBlob* outBlob = nullptr;
            if (SUCCEEDED(blobFactory(blob.size, &outBlob)) && outBlob) {
                std::memcpy(outBlob->GetBufferPointer(), blob.data, blob.size);
                *out = outBlob;
                logg::Write("shader embedded hit: %s (%s, %u bytes)", entry, profile, blob.size);
                return true;
            }
        }
    }

    if (!dir.empty()) {
        std::vector<char> cached;
        if (ReadFileBytes(path, cached) && blobFactory) {
            ID3DBlob* blob = nullptr;
            if (SUCCEEDED(blobFactory(cached.size(), &blob)) && blob) {
                std::memcpy(blob->GetBufferPointer(), cached.data(), cached.size());
                *out = blob;
                logg::Write("shader cache hit: %s (%s, %zu bytes)", entry, profile, cached.size());
                return true;
            }
        }
    }

    D3DCompileFn compile = GetCompiler();
    if (!compile)
        return false;
    ID3DBlob* err = nullptr;
    const HRESULT hr = compile(src, std::strlen(src), "CameraFilters", nullptr, nullptr, entry, profile, 0, 0,
                               out, &err);
    if (err)
        err->Release();
    if (FAILED(hr) || !*out)
        return false;

    if (!dir.empty()) {
        EnsureCacheDir(dir);
        WriteFileBytes(path, (*out)->GetBufferPointer(), (*out)->GetBufferSize());
        logg::Write("shader cache write: %s (%s, %zu bytes)", entry, profile, (*out)->GetBufferSize());
    }
    return true;
}

} // namespace shader_cache
} // namespace cfx
