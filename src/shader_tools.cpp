// CameraFilters - embedded shader dump / override loader.
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <string>

#include "filter.h"
#include "logg.h"
#include "settings.h"
#include "shader_tools.h"
#include "shaders_hlsl.h"

namespace cfx {
namespace shader_tools {
namespace {

std::filesystem::path g_dir;
std::uint64_t g_lastSignature = 1469598103934665603ull;
ULONGLONG g_lastPoll = 0;
std::atomic<unsigned> g_generation{ 0 };
std::string g_dirUtf8;
std::mutex g_mutex;

std::wstring ToWide(const std::string& utf8)
{
    if (utf8.empty())
        return {};
    const int n = MultiByteToWideChar(CP_UTF8, 0, utf8.c_str(), -1, nullptr, 0);
    if (n <= 0)
        return {};
    std::wstring w(static_cast<size_t>(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, utf8.c_str(), -1, w.data(), n);
    w.resize(static_cast<size_t>(n - 1));
    return w;
}

std::string ToUtf8(const std::wstring& w)
{
    if (w.empty())
        return {};
    const int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), -1, nullptr, 0, nullptr, nullptr);
    if (n <= 0)
        return {};
    std::string s(static_cast<size_t>(n), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), -1, s.data(), n, nullptr, nullptr);
    s.resize(static_cast<size_t>(n - 1));
    return s;
}

std::filesystem::path ResolveDir()
{
    std::wstring ini = ToWide(settings::IniPath());
    std::filesystem::path dir = ini.empty() ? std::filesystem::current_path() : std::filesystem::path(ini).parent_path();
    return dir / L"CameraFilters_shaders";
}

bool WriteFile(const std::filesystem::path& path, const char* data)
{
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    if (!out)
        return false;
    out << data;
    return out.good();
}

std::uint64_t FolderSignature(const std::filesystem::path& dir)
{
    std::uint64_t sig = 1469598103934665603ull; // FNV-1a offset
    std::error_code ec;
    if (!std::filesystem::exists(dir, ec))
        return sig;
    for (const auto& entry : std::filesystem::directory_iterator(dir, ec)) {
        if (ec)
            break;
        const std::string name = entry.path().filename().string();
        for (unsigned char ch : name) {
            sig ^= ch;
            sig *= 1099511628211ull;
        }
        const auto size = entry.file_size(ec);
        if (!ec) {
            sig ^= static_cast<std::uint64_t>(size);
            sig *= 1099511628211ull;
        }
        const auto t = entry.last_write_time(ec);
        if (!ec) {
            sig ^= static_cast<std::uint64_t>(t.time_since_epoch().count());
            sig *= 1099511628211ull;
        }
    }
    return sig;
}

void DumpAll()
{
    std::error_code ec;
    const auto hlsl = g_dir / L"hlsl";
    std::filesystem::create_directories(hlsl, ec);

    struct Entry {
        const char* name;
        const char* src;
    };
    const Entry entries[] = {
        { "vs.hlsl", shaders::kVsSrc },
        { "final.hlsl", shaders::kPsFinal },
        { "bright.hlsl", shaders::kPsBright },
        { "blurh.hlsl", shaders::kPsBlurH },
        { "blurv.hlsl", shaders::kPsBlurV },
        { "composite.hlsl", shaders::kPsComposite },
    };
    for (const auto& e : entries)
        WriteFile(hlsl / e.name, e.src);

    WriteFile(g_dir / L"README.txt",
              "CameraFilters shader overrides\n"
              "===============================\n\n"
              "D3D11/D3D12 read hlsl/<name>.hlsl when the game starts and, if\n"
              "ShaderHotReload=1, when a file changes. Edit at your own risk:\n"
              "a compile error is logged and the old shader stays active.\n"
              "Vulkan uses precompiled SPIR-V and does not hot-reload HLSL.\n"
              "Use the 'Reload shaders' button in the Other section to apply\n"
              "changes without restarting (D3D11/D3D12).\n");

    g_lastSignature = FolderSignature(hlsl);
    logg::Write("shader dump: %s", g_dirUtf8.c_str());
}

} // namespace

void Initialize()
{
    std::lock_guard<std::mutex> lk(g_mutex);
    g_dir = ResolveDir();
    g_dirUtf8 = ToUtf8(g_dir.wstring());
    if (g_settings.shaderDump)
        DumpAll();
    else if (g_settings.shaderHotReload)
        g_lastSignature = FolderSignature(g_dir / L"hlsl");
}

void DumpNow()
{
    std::lock_guard<std::mutex> lk(g_mutex);
    if (g_dir.empty())
        g_dir = ResolveDir();
    g_dirUtf8 = ToUtf8(g_dir.wstring());
    DumpAll();
}

void Poll()
{
    const ULONGLONG now = GetTickCount64();
    std::lock_guard<std::mutex> lk(g_mutex);
    if (now - g_lastPoll < 500)
        return;
    g_lastPoll = now;
    if (!g_settings.shaderHotReload)
        return;

    const auto hlsl = g_dir / L"hlsl";
    const std::uint64_t sig = FolderSignature(hlsl);
    if (sig != g_lastSignature) {
        g_lastSignature = sig;
        const unsigned gen = ++g_generation;
        logg::Write("shader hot reload: generation %u", gen);
    }
}

void RequestReload()
{
    const unsigned gen = ++g_generation;
    logg::Write("shader reload requested: generation %u", gen);
}

unsigned ReloadGeneration()
{
    return g_generation.load();
}

std::string Source(const char* name, const char* fallback)
{
    // Only honour the override folder while hot reload is explicitly enabled,
    // so a stale dump from an older build cannot silently replace new shaders.
    if (g_settings.shaderHotReload && name && *name) {
        std::lock_guard<std::mutex> lk(g_mutex);
        const auto path = g_dir / L"hlsl" / ToWide(std::string(name) + ".hlsl");
        std::ifstream in(path, std::ios::binary);
        if (in) {
            std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
            if (!text.empty())
                return text;
        }
    }
    return fallback ? fallback : "";
}

const char* Directory()
{
    return g_dirUtf8.c_str();
}

} // namespace shader_tools
} // namespace cfx
