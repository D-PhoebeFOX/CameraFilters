// CameraFilters - diagnostic log (CameraFilters.log next to the game exe).
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <cwchar>
#include <mutex>
#include <string>

#include "logg.h"

namespace cfx {
namespace logg {

namespace {

std::mutex g_mutex;
FILE* g_file = nullptr;
constexpr DWORD kMaxPath = 32768;
wchar_t g_path[kMaxPath] = {};
ULONGLONG g_t0 = 0;

FILE* EnsureFile()
{
    if (g_file)
        return g_file;
    if (!g_path[0]) {
        wchar_t exePath[kMaxPath] = {};
        const DWORD exeLen = GetModuleFileNameW(nullptr, exePath, kMaxPath);
        if (exeLen == 0 || exeLen >= kMaxPath)
            exePath[kMaxPath - 1] = L'\0';
        wcscpy_s(g_path, exePath);
        wchar_t* slash = wcsrchr(g_path, L'\\');
        if (slash)
            slash[1] = L'\0';
        wcscat_s(g_path, L"CameraFilters.log");
        g_t0 = GetTickCount64();
    }

    // Keep the log bounded across sessions. A single very long session can
    // still exceed this; the next launch rotates it.
    WIN32_FILE_ATTRIBUTE_DATA fad = {};
    if (GetFileAttributesExW(g_path, GetFileExInfoStandard, &fad)) {
        const unsigned long long size =
            (static_cast<unsigned long long>(fad.nFileSizeHigh) << 32) | fad.nFileSizeLow;
        if (size > 8ull * 1024ull * 1024ull) {
            std::wstring oldPath = g_path;
            oldPath += L".old";
            DeleteFileW(oldPath.c_str());
            MoveFileW(g_path, oldPath.c_str());
        }
    }

    FILE* f = nullptr;
    f = _wfopen(g_path, L"ab");
    g_file = f;
    return f;
}

} // namespace

void Write(const char* fmt, ...)
{
    std::lock_guard<std::mutex> lk(g_mutex);
    FILE* f = EnsureFile();
    if (!f)
        return;
    char msg[1024];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(msg, sizeof(msg), fmt, ap);
    va_end(ap);
    ULONGLONG t = GetTickCount64() - g_t0;
    fprintf(f, "[%6llu ms] %s\n", static_cast<unsigned long long>(t), msg);
    fflush(f);
}

void Shutdown()
{
    std::lock_guard<std::mutex> lk(g_mutex);
    if (g_file) {
        fclose(g_file);
        g_file = nullptr;
    }
}

} // namespace logg
} // namespace cfx
