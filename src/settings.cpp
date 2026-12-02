// CameraFilters - standalone INI settings (CameraFilters.ini next to the game exe).
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <cstdlib>
#include <cstring>
#include <cwchar>
#include <string>
#include <vector>

#include "settings.h"

namespace cfx {
namespace settings {

namespace {

wchar_t g_iniPathW[MAX_PATH] = {};
char g_iniPathUtf8[MAX_PATH] = {};
const wchar_t* kSection = L"CameraFilters";

std::wstring ToWide(const char* utf8)
{
    int len = MultiByteToWideChar(CP_UTF8, 0, utf8, -1, nullptr, 0);
    if (len <= 0)
        return {};
    std::wstring w(static_cast<size_t>(len), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, utf8, -1, w.data(), len);
    w.resize(static_cast<size_t>(len - 1));
    return w;
}

std::string ToUtf8(const wchar_t* wide)
{
    int len = WideCharToMultiByte(CP_UTF8, 0, wide, -1, nullptr, 0, nullptr, nullptr);
    if (len <= 0)
        return {};
    std::string s(static_cast<size_t>(len), '\0');
    WideCharToMultiByte(CP_UTF8, 0, wide, -1, s.data(), len, nullptr, nullptr);
    s.resize(static_cast<size_t>(len - 1));
    return s;
}

} // namespace

void Load()
{
    wchar_t exePath[MAX_PATH] = {};
    GetModuleFileNameW(nullptr, exePath, MAX_PATH);
    wcscpy_s(g_iniPathW, exePath);
    wchar_t* slash = wcsrchr(g_iniPathW, L'\\');
    if (slash)
        slash[1] = L'\0';
    wcscat_s(g_iniPathW, L"CameraFilters.ini");
    std::string utf8 = ToUtf8(g_iniPathW);
    strncpy_s(g_iniPathUtf8, utf8.c_str(), sizeof(g_iniPathUtf8) - 1);
}

void Save()
{
    if (g_iniPathW[0])
        WritePrivateProfileStringW(nullptr, nullptr, nullptr, g_iniPathW); // flush
}

void Shutdown()
{
    Save();
}

const char* IniPath()
{
    return g_iniPathUtf8;
}

float GetFloat(const char* key, float defaultValue)
{
    std::wstring k = ToWide(key);
    wchar_t buf[64] = {};
    if (!GetPrivateProfileStringW(kSection, k.c_str(), L"", buf, 64, g_iniPathW) || !buf[0])
        return defaultValue;
    return static_cast<float>(wcstod(buf, nullptr));
}

int GetInt(const char* key, int defaultValue)
{
    std::wstring k = ToWide(key);
    wchar_t buf[64] = {};
    if (!GetPrivateProfileStringW(kSection, k.c_str(), L"", buf, 64, g_iniPathW) || !buf[0])
        return defaultValue;
    return static_cast<int>(wcstol(buf, nullptr, 10));
}

bool GetBool(const char* key, bool defaultValue)
{
    return GetInt(key, defaultValue ? 1 : 0) != 0;
}

void GetString(const char* key, char* out, size_t outSize, const char* defaultValue)
{
    std::wstring k = ToWide(key);
    std::wstring def = ToWide(defaultValue);
    std::vector<wchar_t> buf(1024);
    GetPrivateProfileStringW(kSection, k.c_str(), def.c_str(), buf.data(), static_cast<DWORD>(buf.size()),
                             g_iniPathW);
    std::string utf8 = ToUtf8(buf.data());
    strncpy_s(out, outSize, utf8.c_str(), _TRUNCATE);
}

void SetFloat(const char* key, float value)
{
    std::wstring k = ToWide(key);
    wchar_t v[64] = {};
    swprintf_s(v, L"%.9g", value);
    WritePrivateProfileStringW(kSection, k.c_str(), v, g_iniPathW);
}

void SetInt(const char* key, int value)
{
    std::wstring k = ToWide(key);
    wchar_t v[64] = {};
    swprintf_s(v, L"%d", value);
    WritePrivateProfileStringW(kSection, k.c_str(), v, g_iniPathW);
}

void SetBool(const char* key, bool value)
{
    SetInt(key, value ? 1 : 0);
}

void SetString(const char* key, const char* value)
{
    std::wstring k = ToWide(key);
    std::wstring v = ToWide(value);
    WritePrivateProfileStringW(kSection, k.c_str(), v.c_str(), g_iniPathW);
}

} // namespace settings
} // namespace cfx
