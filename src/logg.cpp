// CameraFilters - diagnostic log (CameraFilters.<exe>.log next to the game exe).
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
#include <io.h>
#include <fcntl.h>
#include <string>

#include "logg.h"

namespace cfx {
namespace logg {

namespace {

std::mutex g_mutex;
FILE* g_file = nullptr;
constexpr DWORD kMaxPath = 32768;
char process[1100]={};
bool closed=false;
ULONGLONG g_t0 = 0;

FILE* EnsureFile()
{
    if (g_file)
        return g_file;
    if (closed) return nullptr;
    std::wstring full(kMaxPath, L'\0');
    auto n = GetModuleFileNameW(nullptr, full.data(), kMaxPath);
    if (!n || n >= kMaxPath) return nullptr;
    full.resize(n);
    auto off=full.find_last_of(L'\\')+1;
    auto leaf=full.substr(off);
    WideCharToMultiByte(CP_UTF8,0,leaf.c_str(),-1,process,sizeof(process),nullptr,nullptr);
    auto base=full.substr(0,off)+L"CameraFilters."+leaf.substr(0,180);
    auto current=base+L".log";
    auto open=[](const std::wstring& name){
        return CreateFileW(name.c_str(),GENERIC_WRITE,FILE_SHARE_READ,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);
    };
    MoveFileExW(current.c_str(),(base+L".previous.log").c_str(),MOVEFILE_REPLACE_EXISTING);
    HANDLE h=open(current);
    if (h==INVALID_HANDLE_VALUE)
        h=open(base+L"."+std::to_wstring(GetCurrentProcessId())+L"."+std::to_wstring(GetTickCount64())+L".log");
    if (h==INVALID_HANDLE_VALUE) return nullptr;
    int fd=_open_osfhandle(reinterpret_cast<intptr_t>(h),_O_BINARY|_O_WRONLY);
    if (fd<0) {CloseHandle(h);return nullptr;}
    FILE* f=_fdopen(fd,"wb");
    if (!f) {_close(fd);return nullptr;}
    g_t0=GetTickCount64();
    g_file=f;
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
    SYSTEMTIME now{};
    GetLocalTime(&now);
    fprintf(f,"[%04d-%02d-%02d %02d:%02d:%02d.%03d %s PID=%lu] [%6llu ms] %s\n",
        now.wYear,now.wMonth,now.wDay,now.wHour,now.wMinute,now.wSecond,now.wMilliseconds,
        process,GetCurrentProcessId(),static_cast<unsigned long long>(t),msg);
    fflush(f);
}

void Shutdown()
{
    std::lock_guard<std::mutex> lk(g_mutex);
    closed=true;
    if (g_file) {
        fclose(g_file);
        g_file = nullptr;
    }
}

} // namespace logg
} // namespace cfx
