// CameraFilters - optional depth capture for the D3D11/D3D12 backends.
//
// The filter only sees the final image; this module captures the depth-stencil
// resource the game already binds so depth fog/sky and (later) depth DoF can be
// evaluated in the final pass. It is intentionally best-effort: when the game
// uses MSAA, arrays or an unusual state, the renderer simply gets no depth and
// the depth effects stay off.
#pragma once

#include <windows.h>
#include <d3d11.h>
#include <d3d12.h>

namespace cfx {
namespace depth {

struct Info {
    unsigned width = 0;
    unsigned height = 0;
    DXGI_FORMAT srvFormat = DXGI_FORMAT_UNKNOWN;
    bool valid = false;
    bool stateKnown = false;
};

// Installs the depth-view/command-list hooks once. Safe to call repeatedly.
void InstallD3D11(ID3D11DeviceContext* context);
void InstallD3D12(ID3D12Device* device);
// Tells the capture which output size is the real scene. Depth views from
// shadow atlases or editor thumbnails are ignored when they do not match.
void SetTargetSize(unsigned width, unsigned height);

// Returns an AddRef'd SRV/resource and its description. The caller releases it.
bool GetD3D11(ID3D11ShaderResourceView** srv, Info* info);
bool GetD3D12(ID3D12Device* expectedDevice, ID3D12Resource** resource, Info* info,
              D3D12_RESOURCE_STATES* state);

// Human-readable capture status for the menu.
const char* Status();

} // namespace depth
} // namespace cfx
