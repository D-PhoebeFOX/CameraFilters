// CameraFilters - shared 3D .cube LUT parser (API independent).
// Renderers poll GetParsedLut() and rebuild their texture when dirty.
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <vector>
#include <wchar.h>

#include "filter.h"

namespace cfx {
namespace filter {

namespace {

struct LutState {
    std::vector<float> data; // size*size*size*3, r fastest
    int size = 0;
    bool dirty = true;
};
LutState g_lut;
std::mutex g_lutMutex;

bool StartsWithCI(const char* s, const char* prefix)
{
    while (*prefix) {
        char a = static_cast<char>(tolower(static_cast<unsigned char>(*s)));
        char b = static_cast<char>(tolower(static_cast<unsigned char>(*prefix)));
        if (!*s || a != b)
            return false;
        ++s;
        ++prefix;
    }
    return true;
}

} // namespace

bool LoadLutFromFile(const char* utf8Path, char* errOut, size_t errSize)
{
    if (errOut && errSize)
        errOut[0] = '\0';

    int wlen = MultiByteToWideChar(CP_UTF8, 0, utf8Path, -1, nullptr, 0);
    if (wlen <= 0) {
        if (errOut && errSize)
            snprintf(errOut, errSize, "invalid path encoding");
        return false;
    }
    std::vector<wchar_t> wbuf(static_cast<size_t>(wlen));
    MultiByteToWideChar(CP_UTF8, 0, utf8Path, -1, wbuf.data(), wlen);

    FILE* f = _wfopen(wbuf.data(), L"rb");
    if (!f) {
        if (errOut && errSize)
            snprintf(errOut, errSize, "cannot open file: %s", utf8Path);
        return false;
    }

    std::vector<float> data;
    int size = 0;
    bool sawSize = false;
    char line[512];
    while (fgets(line, sizeof(line), f)) {
        char* s = line;
        while (*s == ' ' || *s == '\t')
            ++s;
        if (!*s || *s == '\n' || *s == '\r' || *s == '#')
            continue;
        if (StartsWithCI(s, "LUT_3D_SIZE")) {
            size = atoi(s + 11);
            sawSize = true;
            continue;
        }
        if (StartsWithCI(s, "LUT_1D_SIZE")) {
            fclose(f);
            if (errOut && errSize)
                snprintf(errOut, errSize, "1D LUTs are not supported, use a 3D .cube file");
            return false;
        }
        if (StartsWithCI(s, "DOMAIN_MIN") || StartsWithCI(s, "DOMAIN_MAX") || StartsWithCI(s, "TITLE"))
            continue;
        float r = 0, g = 0, b = 0;
        if (sscanf(s, "%f %f %f", &r, &g, &b) == 3) {
            data.push_back(r);
            data.push_back(g);
            data.push_back(b);
        }
    }
    fclose(f);

    if (!sawSize || size < 2 || size > 256) {
        if (errOut && errSize)
            snprintf(errOut, errSize, "missing or invalid LUT_3D_SIZE (2..256 supported)");
        return false;
    }
    if (static_cast<long long>(data.size()) != static_cast<long long>(size) * size * size * 3) {
        if (errOut && errSize)
            snprintf(errOut, errSize, "data point count does not match LUT_3D_SIZE");
        return false;
    }

    {
        std::lock_guard<std::mutex> lk(g_lutMutex);
        g_lut.data.swap(data);
        g_lut.size = size;
        g_lut.dirty = true;
    }
    return true;
}

void ClearLut()
{
    std::lock_guard<std::mutex> lk(g_lutMutex);
    g_lut.data.clear();
    g_lut.size = 0;
    g_lut.dirty = true;
}

bool HasLut()
{
    std::lock_guard<std::mutex> lk(g_lutMutex);
    return !g_lut.data.empty();
}

// Internal accessors for the renderers (declared here, not in filter.h).
namespace detail {

bool IsLutDirty()
{
    std::lock_guard<std::mutex> lk(g_lutMutex);
    return g_lut.dirty;
}

void GetLutSnapshot(std::vector<float>& outData, int& outSize, bool& dirty)
{
    std::lock_guard<std::mutex> lk(g_lutMutex);
    outData = g_lut.data;
    outSize = g_lut.size;
    dirty = g_lut.dirty;
}

void MarkLutClean()
{
    std::lock_guard<std::mutex> lk(g_lutMutex);
    g_lut.dirty = false;
}

} // namespace detail

} // namespace filter
} // namespace cfx
