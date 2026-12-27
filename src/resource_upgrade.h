// CameraFilters - Game HDR resource upgrade rules (v4.3.0 / v5.0.0).
//
// Profile packages can upgrade intermediate game textures (for example a
// typeless R8G8B8A8 render target to R16G16B16A16_FLOAT) so replaced game
// shaders can keep HDR lighting data above 1.0 until the tone map. The rule
// engine is pure and unit-tested; the DX12 runtime hook calls
// TransformResourceDesc before creation and remaps views afterwards.
#pragma once

#include <d3d12.h>

#include <string>
#include <vector>

#include "profile.h"

namespace cfx {
namespace resource_upgrade {

DXGI_FORMAT FormatFromName(const std::string& name);
const char* NameFromFormat(DXGI_FORMAT fmt);
// Family ignores TYPELESS / UNORM / UNORM_SRGB / FLOAT / SNORM variants.
int FormatFamily(DXGI_FORMAT fmt);
// Typed view format to use when a resource in `newResourceFormat` replaces a
// view that was created for `oldRequestedFormat` (which belonged to the old
// resource format family).
DXGI_FORMAT RemapViewFormat(DXGI_FORMAT oldRequestedFormat, DXGI_FORMAT oldResourceFormat,
                            DXGI_FORMAT newResourceFormat);

struct RuleSet {
    std::vector<profile::ResourceUpgradeRule> rules;
    bool enabled = false;
    UINT outputWidth=0,outputHeight=0;
};
void ObserveOutput(const void* chain,UINT width,UINT height);
void ResizeOutput(const void* chain,UINT width,UINT height);
void ForgetOutput(const void* chain);

// Returns the matching rule or nullptr. `usageFlags`: bit0 render target,
// bit1 shader resource, bit2 unordered access.
const profile::ResourceUpgradeRule* MatchRule(const RuleSet& set, const D3D12_RESOURCE_DESC& desc);

// Applies the first matching rule to a texture description. Pure function.
bool TransformResourceDesc(const RuleSet& set, const D3D12_RESOURCE_DESC* desc,
                           const D3D12_CLEAR_VALUE* clearValue, D3D12_RESOURCE_DESC* outDesc,
                           D3D12_CLEAR_VALUE* outClear, bool* hasClear, DXGI_FORMAT* oldOut = nullptr,
                           DXGI_FORMAT* newOut = nullptr);

// ---- runtime active rule set / upgraded-resource registry ------------------
void SetActiveRules(const RuleSet& set);
void UpdateRules(const std::vector<profile::ResourceUpgradeRule>* rules);
RuleSet GetActiveRules();
bool IsActive();
// Called from the DX12 creation hooks (depth_capture.cpp).
// A dedicated clone owns its original allocation for its entire COM lifetime.
constexpr UINT64 CloneBudget=256ull<<20;
UINT64 CloneBytes();
struct Reservation {
    UINT64 bytes=0;
    Reservation()=default;
    Reservation(const Reservation&)=delete;
    Reservation& operator=(const Reservation&)=delete;
    ~Reservation();
    bool reserve(UINT64 amount);
    bool publish(ID3D12Resource* target);
};
bool AttachOriginal(ID3D12Resource* clone, ID3D12Resource* original);
ID3D12Resource* RetainOriginal(ID3D12Resource* clone);
bool TransformCreate(const D3D12_RESOURCE_DESC* desc, const D3D12_CLEAR_VALUE* clearValue,
                     D3D12_RESOURCE_DESC* outDesc, D3D12_CLEAR_VALUE* outClear, bool* hasClear, bool* clone = nullptr);
// `is3d` must come from the caller's creation desc (TransformCreate): unit
// tests register fake pointers, so this function never dereferences `res`.
void RegisterResource(ID3D12Resource* res, DXGI_FORMAT oldFormat, DXGI_FORMAT newFormat, bool is3d = false,
                      UINT slices = 1, UINT samples = 1);
void ForgetResource(ID3D12Resource* res);
// View remapping helpers: return true and fill *outDesc / *tmp when the resource
// was upgraded and the view format must change.
bool RemapSrvDesc(ID3D12Resource* res, const D3D12_SHADER_RESOURCE_VIEW_DESC* in,
                  D3D12_SHADER_RESOURCE_VIEW_DESC* tmp, const D3D12_SHADER_RESOURCE_VIEW_DESC** out, bool live=false);
bool RemapRtvDesc(ID3D12Resource* res, const D3D12_RENDER_TARGET_VIEW_DESC* in,
                  D3D12_RENDER_TARGET_VIEW_DESC* tmp, const D3D12_RENDER_TARGET_VIEW_DESC** out, bool live=false);
bool RemapUavDesc(ID3D12Resource* res, const D3D12_UNORDERED_ACCESS_VIEW_DESC* in,
                  D3D12_UNORDERED_ACCESS_VIEW_DESC* tmp, const D3D12_UNORDERED_ACCESS_VIEW_DESC** out, bool live=false);
// PSO RTV format for a render target format when active rules upgrade that
// format family (UE Extended BGRA8/R10G10B10A2 -> FP16). Returns `fmt`
// unchanged if no rule applies.
DXGI_FORMAT RemapPsoRtvFormat(DXGI_FORMAT fmt);
// Thread-local bypass for CameraFilters' own D3D12 renderer (d3d12_renderer.cpp):
// while set, the UE Extended rules leave resources, views and PSO formats alone.
void SetThreadBypass(bool bypass);
bool ThreadBypass();
// True when `res` is a registered texture-3D upgrade (the 32^3 LUT volume).
bool IsUpgradedTexture3D(ID3D12Resource* res);
void ClearRegistry();

} // namespace resource_upgrade
} // namespace cfx
