// CameraFilters - HDR display information (RenoDX-style display management).
//
// Queries the output behind the swap chain through IDXGIOutput6 and
// DisplayConfig: peak luminance, SDR white level and the Windows HDR/advanced
// colour state. The optional setter uses DisplayConfigSetDeviceInfo; it is only
// called from the menu when the user clicks the button.
#pragma once

struct IDXGISwapChain;
struct IDXGIOutput;

namespace cfx {
namespace display_info {

struct Info {
    bool valid = false;
    bool advancedColorSupported = false;
    bool advancedColorEnabled = false;
    bool hdrEnabled = false;
    float maxLuminance = 0.0f;         // nits
    float maxFullFrameLuminance = 0.0f; // nits
    float sdrWhiteNits = 80.0f;        // Windows SDR white level
    int colorSpace = 0;                // DXGI_COLOR_SPACE_TYPE
    char name[128] = {};
};

// Cached query (refreshes at most every 2 seconds). Pass nullptr to read the
// last result. Renderers call this with their swap chain on resize / present.
Info Refresh(IDXGISwapChain* swapChain);
Info Get();
void Invalidate();

// Turns Windows advanced colour / HDR on or off for the display behind the
// swap chain. Returns false when the display does not support it or the call
// fails. Call from the UI thread.
bool SetHdrEnabled(IDXGISwapChain* swapChain, bool enabled);

} // namespace display_info
} // namespace cfx
