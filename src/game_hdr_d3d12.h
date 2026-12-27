// CameraFilters - DX12 Game HDR shader-replacement runtime (v4.3.0 / v5.0.0).
//
// Hooks the captured ID3D12Device's CreateRootSignature / CreateGraphicsPipelineState
// and the command-list pipeline/root-CBV/draw methods. When a Game HDR profile
// is active and the replacement shader bytecode matches the incoming PS hash,
// the draw is executed with the replacement PSO and the per-frame GameHdrParams
// constant buffer temporarily bound to the profile's root CBV parameter; the
// game's own CBV binding is restored after the draw. Any failure falls back to
// the original PSO.
#pragma once

#include <d3d12.h>
#include <dxgi.h>

#include <cstdint>
#include <map>
#include <string>

#include "filter.h"
#include "profile.h"

namespace cfx {
namespace gamehdr {
namespace dx12 {

// (/GameHdrParams cbuffer layout, 64 floats / 256 bytes; see game_hdr_params.hlsl)
//  float4 p0: peak_nits, game_nits, ui_nits, highlight_preservation
//  float4 p1: contrast, saturation, exposure, tone_mapper
//  float4 p2: highlights, shadows, blowout, flare
//  float4 p3: gamma_correction, paper_white_nits, lut_strength, ui_scale_blend
//  float4 p4: enabled, frame, reserved, reserved
struct GameHdrParams {
    float peak_nits = 1000.0f;
    float game_nits = 203.0f;
    float ui_nits = 203.0f;
    float highlight_preservation = 1.0f;
    float contrast = 1.0f;
    float saturation = 1.0f;
    float exposure = 1.0f;
    float tone_mapper = 3.0f;
    float highlights = 1.0f;
    float shadows = 1.0f;
    float blowout = 0.0f;
    float flare = 0.0f;
    float gamma_correction = 0.0f;
    float paper_white_nits = 203.0f;
    float lut_strength = 1.0f;
    float ui_scale_blend = 1.0f;
    float enabled = 1.0f;
    float frame = 0.0f;
    float reserved0 = 0.0f;
    float reserved1 = 0.0f;
    float reserved[44] = {};
};
static_assert(sizeof(GameHdrParams) == 256, "GameHdrParams must stay 256 bytes");

// Installs the DX12 hooks once for `device` and loads the active profile's
// shader rules. `s` supplies the requested HDR work mode and profile state.
bool Initialize(ID3D12Device* device, const Settings& s);
void Shutdown();
bool HooksInstalled();
bool GraphTracing();
void FlushGraph(ID3D12Resource* output,int color=-1);
void SetPqReady(bool ready);
// Call once per presented frame: updates the params ring buffer, the hook
// enable state, and the active resource upgrade rules.
void OnFrame(const Settings& s, const std::map<std::string, double>& profileValues, int outputEncoding=-1);
bool OutputReady(const profile::Profile&,int);
bool ReplacementEnabled();
bool ResourceUpgradeActive();

// Hash helpers shared with the importer/tests.
uint64_t HashFnv1a64(const void* data, size_t size);
uint32_t HashCrc32(const void* data, size_t size);
bool ParseRuleHash(const std::string& spec, bool* isCrc32, uint64_t* value);
// Builds the parameter block from profile values (pure, testable).
GameHdrParams BuildParams(const profile::Profile& p, const std::map<std::string, double>& values, float frame);

// Same-format DX12 swap-chain proxy. CameraFilters reads the proxy and writes
// the real buffer, including a passthrough copy while filters are bypassed.
bool ProxyActive();
// Creates/caches a same-format proxy for (swapChain, index). Returns a borrowed
// pointer (the cache owns a reference) or nullptr when proxying is inactive.
// `device` should be the swap chain's own ID3D12Device (the game may create a
// secondary swap chain on another device); nullptr falls back to the captured
// runtime device.
ID3D12Resource* AcquireProxyBackBuffer(IDXGISwapChain* swapChain, UINT index, UINT width, UINT height,
                                       DXGI_FORMAT realFormat, ID3D12Device* device = nullptr,
                                       D3D12_RESOURCE_FLAGS flags = D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET);
// Returns an AddRef'd proxy back buffer (caller releases), or nullptr.
ID3D12Resource* GetProxyBackBuffer(IDXGISwapChain* swapChain, UINT index);
// True when at least one proxy buffer was served for this swap chain (the game
// is rendering into the proxy and the present pass must copy it out).
bool HasSwapChainProxy(IDXGISwapChain* swapChain);
void ReleaseSwapChainProxy(IDXGISwapChain* swapChain);
// Called by the IDXGISwapChain::GetBuffer hook: returns a borrowed FP16 proxy
// for the real back buffer `real`, or nullptr to pass the real buffer through.
// Owned reference for the GetBuffer hook, safe across concurrent resize.
ID3D12Resource* RetainProxyBuffer(IDXGISwapChain*, UINT, ID3D12Resource*, ID3D12Device*);
ID3D12Resource* TryProxyGetBuffer(IDXGISwapChain* swapChain, UINT index, ID3D12Resource* real,
                                  ID3D12Device* device = nullptr);
// Thread-local bypass so CameraFilters' own GetBuffer call (and resize paths)
// can fetch the real swap-chain back buffer instead of the proxy.
void SetGetBufferBypass(bool bypass);
bool GetBufferBypass();
// Called from depth_capture.cpp's OMSetRenderTargets command-list hook: tracks
// whether the list currently renders into the upgraded 3D LUT volume (PS-side
// LUT Builder capture diagnostics).
void WatchUeVolume(ID3D12Device*,ID3D12Resource*,const D3D12_RESOURCE_DESC&);
void ObserveUeTransitions(UINT,const D3D12_RESOURCE_BARRIER*);
UINT CaptureCount(bool* work);
double ReadCaptureMs(UINT end,double scale,double& uiMs);
ID3D12Resource* ConsumeCoverage(ID3D12Device*,UINT,UINT,bool);
bool UeRestorePending();
bool UpdateUeLut(ID3D12GraphicsCommandList*,float,bool);
void OnOMSetRenderTargets(ID3D12GraphicsCommandList* list, UINT numRtvs,
                          const D3D12_CPU_DESCRIPTOR_HANDLE* rtvs, BOOL singleRange, const D3D12_CPU_DESCRIPTOR_HANDLE* dsv=nullptr);

} // namespace dx12
} // namespace gamehdr
} // namespace cfx
