// D3D11 pixel readback test.
//
// The D3D12 test covers the shared shader source, but D3D11 has its own
// constant-buffer size and copy path. This host creates a flip-model D3D11
// swap chain, clears it to saturated orange, lets CameraFilters run, and checks
// that Saturation=0 produced a grey back buffer.
#include <windows.h>

#include <d3d11.h>
#include <dxgi1_2.h>

#include <cmath>
#include <cstdio>
#include <cstring>

namespace {

const UINT kW = 64;
const UINT kH = 64;

LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    return DefWindowProcW(hwnd, msg, wp, lp);
}

HWND CreateHiddenWindow()
{
    WNDCLASSEXW wc = {};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = &WndProc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = L"CameraFiltersD3D11PixelTest";
    RegisterClassExW(&wc);
    return CreateWindowExW(0, wc.lpszClassName, L"CameraFilters D3D11 pixel test", WS_OVERLAPPEDWINDOW, 0, 0, kW,
                           kH, nullptr, nullptr, wc.hInstance, nullptr);
}

void WriteTestIni(bool depthMode, bool depthEnabled = true, bool bloomMode = false)
{
    FILE* f = nullptr;
    if (fopen_s(&f, "CameraFilters.ini", "w") != 0 || !f)
        return;
    if (bloomMode) {
        // Two-pass bloom at quarter resolution with compact R11G11B10 targets
        // when supported. Saturation=0 turns the orange frame grey; bloom on a
        // uniform grey frame then raises the centre level above the base ~82.
        fprintf(f,
                "[CameraFilters]\n"
                "Enable=1\n"
                "Exposure=3\nTemperature=0\nTint=0\nBrightness=0\n"
                "Contrast=1\nSaturation=0\nGamma=1\n"
                "SharpenAmount=0\nVignetteStrength=0\nGrainAmount=0\n"
                "ToneCurve=0\nHdrMode=0\nHdrHistogram=0\n"
                "BloomEnable=1\nBloomThreshold=0.5\nBloomIntensity=1\nBloomRadius=2\n"
                "BloomDownscale=4\nBloomCompact=1\n"
                "HudProtectEnable=0\nDofEnable=0\nLutPath=\n");
    } else if (depthMode) {
        fprintf(f,
                "[CameraFilters]\n"
                "Enable=1\n"
                "Exposure=0\nTemperature=0\nTint=0\nBrightness=0\n"
                "Contrast=1\nSaturation=1\nGamma=1\n"
                "SharpenAmount=0\nVignetteStrength=0\nGrainAmount=0\n"
                "BloomEnable=0\nDofEnable=0\n"
                "ToneCurve=0\nHdrMode=0\nHdrContainer=0\nHdrHistogram=0\n"
                "DepthEnable=%d\nDepthFog=1\nDepthFogStart=25\nDepthFogEnd=120\nDepthSkyTint=0\n"
                "DepthNear=0.1\nDepthFar=0\nDepthReversed=1\n"
                "ForceFilter=1\nLutPath=\n", depthEnabled ? 1 : 0);
    } else {
        fprintf(f,
                "[CameraFilters]\n"
                "Enable=1\n"
                "Exposure=0\nTemperature=0\nTint=0\nBrightness=0\n"
                "Contrast=1\nSaturation=0\nGamma=1\n"
                "SharpenAmount=0\nVignetteStrength=0\nGrainAmount=0\n"
                "BloomEnable=0\nDofEnable=0\n"
                "ToneCurve=0\nHdrMode=1\nHdrHistogram=1\nForceFilter=1\nLutPath=\n");
    }
    fclose(f);
}

} // namespace

int main(int argc, char** argv)
{
    const bool histogram = argc > 1 && strcmp(argv[1], "histogram") == 0;
    const bool depthOff = argc > 1 && strcmp(argv[1], "depth-off") == 0;
    const bool depthDeny = argc > 1 && strcmp(argv[1], "depth-deny") == 0;
    const bool depthFog = argc > 1 && (strcmp(argv[1], "depth-fog") == 0 ||
                                       strcmp(argv[1], "depth-fog-mid") == 0 ||
                                       strcmp(argv[1], "depth-fog-far") == 0);
    const bool depthNear = argc > 1 && strcmp(argv[1], "depth-fog-near") == 0;
    const bool bloom = argc > 1 && strcmp(argv[1], "bloom") == 0;
    const bool depthMode = depthFog || depthNear || depthOff || depthDeny;
    const bool depthFogMid = argc > 1 && strcmp(argv[1], "depth-fog-mid") == 0;
    const bool depthFogFar = argc > 1 && strcmp(argv[1], "depth-fog-far") == 0;
    WriteTestIni(depthMode, !depthOff, bloom);

    HMODULE module = LoadLibraryW(L"CameraFilters.asi");
    std::printf("LoadLibraryW -> %p\n", module);
    if (!module)
        return 1;
    auto initialize = reinterpret_cast<void (*)()>(GetProcAddress(module, "InitializeASI"));
    if (initialize)
        initialize();

    HWND hwnd = CreateHiddenWindow();
    if (!hwnd)
        return 2;

    DXGI_SWAP_CHAIN_DESC sd = {};
    sd.BufferCount = 2;
    sd.BufferDesc.Width = kW;
    sd.BufferDesc.Height = kH;
    sd.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    sd.OutputWindow = hwnd;
    sd.SampleDesc.Count = 1;
    sd.Windowed = TRUE;
    sd.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;

    ID3D11Device* device = nullptr;
    ID3D11DeviceContext* context = nullptr;
    IDXGISwapChain* swapChain = nullptr;
    D3D_FEATURE_LEVEL featureLevel = D3D_FEATURE_LEVEL_11_0;
    HRESULT hr = D3D11CreateDeviceAndSwapChain(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0, nullptr, 0,
                                               D3D11_SDK_VERSION, &sd, &swapChain, &device, &featureLevel, &context);
    std::printf("D3D11CreateDeviceAndSwapChain -> hr=0x%08X\n", static_cast<unsigned>(hr));
    if (FAILED(hr))
        return 3;

    ID3D11Texture2D* backbuffer = nullptr;
    hr = swapChain->GetBuffer(0, __uuidof(ID3D11Texture2D), reinterpret_cast<void**>(&backbuffer));
    if (FAILED(hr) || !backbuffer)
        return 4;

    ID3D11RenderTargetView* rtv = nullptr;
    hr = device->CreateRenderTargetView(backbuffer, nullptr, &rtv);
    if (FAILED(hr) || !rtv)
        return 5;

    ID3D11Texture2D* depthTex = nullptr;
    ID3D11DepthStencilView* dsv = nullptr;
    if (depthMode) {
        D3D11_TEXTURE2D_DESC dd = {};
        dd.Width = kW;
        dd.Height = kH;
        dd.MipLevels = 1;
        dd.ArraySize = 1;
        dd.Format = DXGI_FORMAT_R32_TYPELESS;
        dd.SampleDesc.Count = 1;
        dd.Usage = D3D11_USAGE_DEFAULT;
        dd.BindFlags = D3D11_BIND_DEPTH_STENCIL |
                       ((argc > 1 && strcmp(argv[1], "depth-deny") != 0)
                            ? D3D11_BIND_SHADER_RESOURCE : 0u);
        if (FAILED(device->CreateTexture2D(&dd, nullptr, &depthTex)) || !depthTex)
            return 5;
        D3D11_DEPTH_STENCIL_VIEW_DESC dv = {};
        dv.Format = DXGI_FORMAT_D32_FLOAT;
        dv.ViewDimension = D3D11_DSV_DIMENSION_TEXTURE2D;
        if (FAILED(device->CreateDepthStencilView(depthTex, &dv, &dsv)) || !dsv)
            return 5;
        // Reversed-Z, near = 0.1 m, infinite far plane, so view distance is
        // near / depth. Cover near, 10 m, the exact 72.5 m midpoint, 80 m,
        // and the 120 m full-fog endpoint.
        const float clearDepth = depthNear ? 1.0f
                                 : depthFogMid ? (0.1f / 72.5f)
                                 : depthFogFar ? (0.1f / 120.0f)
                                               : 0.00125f;
        context->ClearDepthStencilView(dsv, D3D11_CLEAR_DEPTH, clearDepth, 0);
    }

    const float orange[4] = { 0.8f, 0.2f, 0.1f, 1.0f };
    context->ClearRenderTargetView(rtv, orange);
    context->OMSetRenderTargets(1, &rtv, dsv);

    // The Present hook applies the filter, then calls the original Present.
    const int frames = histogram ? 66 : 4;
    for (int i = 0; i < frames; ++i) {
        if (depthMode) {
            // The capture picks the most-bound colour+depth target of the
            // frame, exactly like a real scene, so bind it several times.
            for (int k = 0; k < 8; ++k)
                context->OMSetRenderTargets(1, &rtv, dsv);
        }
        swapChain->Present(1, 0);
        Sleep(16);
    }
    rtv->Release();

    if (histogram) {
        auto getHistogram = reinterpret_cast<int (*)(float*, int)>(
            GetProcAddress(module, "CameraFilters_GetHistogram"));
        float bins[64] = {};
        const int ready = getHistogram ? getHistogram(bins, 64) : 0;
        float sum = 0.0f;
        for (float v : bins)
            sum += v;
        std::printf("histogram ready=%d sum=%.0f\n", ready, sum);
        const bool ok = ready == 1 && sum > 0.0f;
        backbuffer->Release();
        swapChain->Release();
        context->Release();
        device->Release();
        std::printf("RESULT: %s\n", ok ? "PASS" : "FAIL");
        return ok ? 0 : 10;
    }

    backbuffer->Release();
    hr = swapChain->GetBuffer(0, __uuidof(ID3D11Texture2D), reinterpret_cast<void**>(&backbuffer));
    if (FAILED(hr) || !backbuffer)
        return 6;

    D3D11_TEXTURE2D_DESC desc = {};
    backbuffer->GetDesc(&desc);
    desc.Usage = D3D11_USAGE_STAGING;
    desc.BindFlags = 0;
    desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    desc.MiscFlags = 0;
    ID3D11Texture2D* staging = nullptr;
    hr = device->CreateTexture2D(&desc, nullptr, &staging);
    if (FAILED(hr) || !staging)
        return 7;

    context->CopyResource(staging, backbuffer);
    D3D11_MAPPED_SUBRESOURCE mapped = {};
    hr = context->Map(staging, 0, D3D11_MAP_READ, 0, &mapped);
    if (FAILED(hr))
        return 8;

    const BYTE* row = static_cast<const BYTE*>(mapped.pData) + (kH / 2) * mapped.RowPitch;
    const BYTE* px = row + (kW / 2) * 4;
    const int r = px[0], g = px[1], b = px[2];
    context->Unmap(staging, 0);
    staging->Release();
    backbuffer->Release();
    if (dsv)
        dsv->Release();
    if (depthTex)
        depthTex->Release();
    swapChain->Release();
    context->Release();
    device->Release();

    if (depthFog) {
        std::printf("D3D11 depth-fog pixel = (%d,%d,%d)\n", r, g, b);
        const bool ok = depthFogFar ? (r < 165 && g > 90 && b > 90)
                        : depthFogMid ? (r > 150 && r < 195 && g > 70 && b > 70)
                                      : (r < 190 && g > 70 && b > 70);
        std::printf("RESULT: %s\n", ok ? "PASS" : "FAIL");
        return ok ? 0 : 55;
    }
    if (depthNear || depthOff || depthDeny) {
        std::printf("D3D11 near-plane pixel = (%d,%d,%d), expected unfogged orange\n", r, g, b);
        const bool ok = r > 170 && g > 30 && g < 90 && b < 70;
        std::printf("RESULT: %s\n", ok ? "PASS" : "FAIL");
        return ok ? 0 : 56;
    }

    if (bloom) {
        std::printf("D3D11 bloom centre pixel = (%d,%d,%d)\n", r, g, b);
        const bool grey = std::abs(r - g) <= 4 && std::abs(r - b) <= 4;
        const bool ok = grey && r > 240 && r < 256;
        std::printf("RESULT: %s\n", ok ? "PASS" : "FAIL");
        return ok ? 0 : 57;
    }

    std::printf("D3D11 centre pixel = (%d,%d,%d), expected ~82 grey\n", r, g, b);
    const int maxc = r > g ? (r > b ? r : b) : (g > b ? g : b);
    const int minc = r < g ? (r < b ? r : b) : (g < b ? g : b);
    const bool grey = (maxc - minc) <= 4;
    const bool changed = std::abs(r - 204) > 10 || std::abs(g - 51) > 10 || std::abs(b - 26) > 10;
    const bool ok = grey && changed && r > 60 && r < 105;
    std::printf("grey=%d changed=%d\n", grey ? 1 : 0, changed ? 1 : 0);
    std::printf("RESULT: %s\n", ok ? "PASS" : "FAIL");
    return ok ? 0 : 9;
}
