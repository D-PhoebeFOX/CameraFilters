// CameraFilters - HDR display information and optional advanced-colour toggle.
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <dxgi1_6.h>

#include <cstring>
#include <mutex>
#include <string>
#include <vector>

#include "display_info.h"
#include "logg.h"

namespace cfx {
namespace display_info {
namespace {

Info g_info;
Info g_lastLogged;
ULONGLONG g_lastQuery = 0;
IDXGISwapChain* g_lastSwapChain = nullptr;
std::mutex g_mutex;

std::string WideToUtf8(const wchar_t* w)
{
    if (!w || !*w)
        return {};
    const int n = WideCharToMultiByte(CP_UTF8, 0, w, -1, nullptr, 0, nullptr, nullptr);
    if (n <= 0)
        return {};
    std::string s(static_cast<size_t>(n), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w, -1, s.data(), n, nullptr, nullptr);
    s.resize(static_cast<size_t>(n - 1));
    return s;
}

struct TargetPath {
    LUID adapterId = {};
    UINT32 targetId = 0;
    bool found = false;
};

TargetPath FindTarget(const wchar_t* gdiDeviceName)
{
    TargetPath result;
    if (!gdiDeviceName || !*gdiDeviceName)
        return result;

    UINT32 pathCount = 0;
    UINT32 modeCount = 0;
    if (GetDisplayConfigBufferSizes(QDC_ONLY_ACTIVE_PATHS, &pathCount, &modeCount) != ERROR_SUCCESS)
        return result;
    std::vector<DISPLAYCONFIG_PATH_INFO> paths(pathCount);
    std::vector<DISPLAYCONFIG_MODE_INFO> modes(modeCount);
    if (QueryDisplayConfig(QDC_ONLY_ACTIVE_PATHS, &pathCount, paths.data(), &modeCount, modes.data(), nullptr) !=
        ERROR_SUCCESS)
        return result;

    for (UINT32 i = 0; i < pathCount; ++i) {
        DISPLAYCONFIG_SOURCE_DEVICE_NAME source = {};
        source.header.type = DISPLAYCONFIG_DEVICE_INFO_GET_SOURCE_NAME;
        source.header.size = sizeof(source);
        source.header.adapterId = paths[i].sourceInfo.adapterId;
        source.header.id = paths[i].sourceInfo.id;
        if (DisplayConfigGetDeviceInfo(&source.header) != ERROR_SUCCESS)
            continue;
        if (wcscmp(source.viewGdiDeviceName, gdiDeviceName) != 0)
            continue;
        result.adapterId = paths[i].targetInfo.adapterId;
        result.targetId = paths[i].targetInfo.id;
        result.found = true;
        break;
    }
    return result;
}

} // namespace

Info Refresh(IDXGISwapChain* swapChain)
{
    const ULONGLONG now = GetTickCount64();
    {
        std::lock_guard<std::mutex> lk(g_mutex);
        if (swapChain && swapChain != g_lastSwapChain) {
            g_lastSwapChain = swapChain;
            g_info.valid = false;
        }
        if (g_info.valid && now - g_lastQuery < 2000)
            return g_info;
        g_lastQuery = now;
    }

    Info info;
    wchar_t gdiName[CCHDEVICENAME] = {};

    if (swapChain) {
        IDXGIOutput* output = nullptr;
        if (SUCCEEDED(swapChain->GetContainingOutput(&output)) && output) {
            IDXGIOutput6* out6 = nullptr;
            if (SUCCEEDED(output->QueryInterface(__uuidof(IDXGIOutput6), reinterpret_cast<void**>(&out6))) && out6) {
                DXGI_OUTPUT_DESC1 desc = {};
                if (SUCCEEDED(out6->GetDesc1(&desc))) {
                    info.maxLuminance = desc.MaxLuminance;
                    info.maxFullFrameLuminance = desc.MaxFullFrameLuminance;
                    info.colorSpace = static_cast<int>(desc.ColorSpace);
                    const std::string name = WideToUtf8(desc.DeviceName);
                    strncpy_s(info.name, sizeof(info.name), name.c_str(), _TRUNCATE);
                    wcsncpy_s(gdiName, desc.DeviceName, _TRUNCATE);
                }
                out6->Release();
            }
            output->Release();
        }
    }

    const TargetPath path = FindTarget(gdiName);
    if (path.found) {
        DISPLAYCONFIG_GET_ADVANCED_COLOR_INFO ac = {};
        ac.header.type = DISPLAYCONFIG_DEVICE_INFO_GET_ADVANCED_COLOR_INFO;
        ac.header.size = sizeof(ac);
        ac.header.adapterId = path.adapterId;
        ac.header.id = path.targetId;
        if (DisplayConfigGetDeviceInfo(&ac.header) == ERROR_SUCCESS) {
            info.advancedColorSupported = ac.advancedColorSupported != 0;
            info.advancedColorEnabled = ac.advancedColorEnabled != 0;
        }

        DISPLAYCONFIG_SDR_WHITE_LEVEL white = {};
        white.header.type = DISPLAYCONFIG_DEVICE_INFO_GET_SDR_WHITE_LEVEL;
        white.header.size = sizeof(white);
        white.header.adapterId = path.adapterId;
        white.header.id = path.targetId;
        if (DisplayConfigGetDeviceInfo(&white.header) == ERROR_SUCCESS && white.SDRWhiteLevel > 0) {
            // DisplayConfig reports SDR white in units of 1/1000 * 80 nits.
            float nits = static_cast<float>(white.SDRWhiteLevel) / 1000.0f * 80.0f;
            if (nits > 199.0f && nits < 201.0f)
                nits = 203.0f; // Windows reports the common 200-nit default
            info.sdrWhiteNits = nits;
        }
    }

    info.hdrEnabled = info.advancedColorEnabled &&
                      (info.colorSpace == DXGI_COLOR_SPACE_RGB_FULL_G2084_NONE_P2020 ||
                       info.colorSpace == DXGI_COLOR_SPACE_RGB_FULL_G10_NONE_P709);
    info.valid = true;
    {
        std::lock_guard<std::mutex> lk(g_mutex);
        const bool changed = !g_lastLogged.valid || g_lastLogged.hdrEnabled != info.hdrEnabled ||
                             g_lastLogged.advancedColorEnabled != info.advancedColorEnabled ||
                             g_lastLogged.advancedColorSupported != info.advancedColorSupported ||
                             g_lastLogged.maxLuminance != info.maxLuminance ||
                             g_lastLogged.maxFullFrameLuminance != info.maxFullFrameLuminance ||
                             g_lastLogged.sdrWhiteNits != info.sdrWhiteNits ||
                             g_lastLogged.colorSpace != info.colorSpace ||
                             std::strcmp(g_lastLogged.name, info.name) != 0;
        g_info = info;
        if (changed) {
            g_lastLogged = info;
            logg::Write("display: %s peak=%.0f (full=%.0f) sdrWhite=%.0f hdr=%d supported=%d colorSpace=%d",
                        info.name[0] ? info.name : "?", info.maxLuminance, info.maxFullFrameLuminance,
                        info.sdrWhiteNits, info.hdrEnabled ? 1 : 0, info.advancedColorSupported ? 1 : 0,
                        info.colorSpace);
        }
    }
    return info;
}

Info Get()
{
    std::lock_guard<std::mutex> lk(g_mutex);
    return g_info;
}

void Invalidate()
{
    std::lock_guard<std::mutex> lk(g_mutex);
    g_info.valid = false;
    g_lastQuery = 0;
}

bool SetHdrEnabled(IDXGISwapChain* swapChain, bool enabled)
{
    if (!swapChain)
        return false;

    wchar_t gdiName[CCHDEVICENAME] = {};
    IDXGIOutput* output = nullptr;
    if (SUCCEEDED(swapChain->GetContainingOutput(&output)) && output) {
        IDXGIOutput6* out6 = nullptr;
        if (SUCCEEDED(output->QueryInterface(__uuidof(IDXGIOutput6), reinterpret_cast<void**>(&out6))) && out6) {
            DXGI_OUTPUT_DESC1 desc = {};
            if (SUCCEEDED(out6->GetDesc1(&desc)))
                wcsncpy_s(gdiName, desc.DeviceName, _TRUNCATE);
            out6->Release();
        }
        output->Release();
    }

    const TargetPath path = FindTarget(gdiName);
    if (!path.found)
        return false;

    // Windows 11 exposes SET_HDR_STATE (type 16). Try it first; Windows 10
    // falls back to SET_ADVANCED_COLOR_STATE.
    struct SetHdrState {
        DISPLAYCONFIG_DEVICE_INFO_HEADER header;
        union {
            struct {
                UINT32 enableHdr : 1;
                UINT32 reserved : 31;
            };
            UINT32 value;
        };
    };
    SetHdrState hdr = {};
    hdr.header.type = static_cast<DISPLAYCONFIG_DEVICE_INFO_TYPE>(16);
    hdr.header.size = sizeof(hdr);
    hdr.header.adapterId = path.adapterId;
    hdr.header.id = path.targetId;
    hdr.enableHdr = enabled ? 1u : 0u;
    const LONG hdrRc = DisplayConfigSetDeviceInfo(&hdr.header);
    if (hdrRc == ERROR_SUCCESS) {
        logg::Write("display: set HDR state=%d -> ok", enabled ? 1 : 0);
        Invalidate();
        return true;
    }

    DISPLAYCONFIG_SET_ADVANCED_COLOR_STATE set = {};
    set.header.type = DISPLAYCONFIG_DEVICE_INFO_SET_ADVANCED_COLOR_STATE;
    set.header.size = sizeof(set);
    set.header.adapterId = path.adapterId;
    set.header.id = path.targetId;
    set.enableAdvancedColor = enabled ? 1u : 0u;
    const LONG rc = DisplayConfigSetDeviceInfo(&set.header);
    logg::Write("display: set HDR state=%d via advanced-color -> %ld (hdr-state rc=%ld)",
                enabled ? 1 : 0, rc, hdrRc);
    Invalidate();
    return rc == ERROR_SUCCESS;
}

} // namespace display_info
} // namespace cfx
