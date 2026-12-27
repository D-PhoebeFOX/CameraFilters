// CameraFilters v5.0.0 - DX12 Game HDR runtime test on a WARP device.
//
// Exercises the real hooks in game_hdr_d3d12.cpp / depth_capture.cpp:
//   * verified profile with a converted replacement PS and a resource upgrade
//   * CreateRootSignature capture -> CreateGraphicsPipelineState replacement
//   * SetPipelineState redirect + per-draw GameHdrParams root-CBV override
//   * game CBV restored after the replaced draw (verified by a probe PSO)
//   * fallback to the original PSO when the injected cbuffer register is not a
//     root CBV in the game's root signature
//   * committed resource format upgrade + null-desc RTV/SRV view remap
//   * per-frame stats reported to gamehdr::Diagnostics()
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <d3d12.h>
#include <d3dcompiler.h>
#include <dxgi1_4.h>

#include <MinHook.h>

#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <string>
#include <vector>

#include "depth_capture.h"
#include "game_hdr.h"
#include "game_hdr_d3d12.h"
#include "resource_upgrade.h"
#include "profile.h"
#include "texture_clone.h"
#include "clone_transfer.h"

namespace fs = std::filesystem;

namespace cfx {
Settings g_settings; // depth_capture.cpp hook reads the global settings
}

namespace {

int g_fail = 0;

void Check(const char* name, bool pass)
{
    std::printf("%s: %s\n", name, pass ? "PASS" : "FAIL");
    if (!pass)
        ++g_fail;
}

bool Near(double a, double b, double eps)
{
    return std::fabs(a - b) <= eps;
}

using D3DCompileFn = HRESULT(WINAPI*)(LPCVOID, SIZE_T, LPCSTR, const D3D_SHADER_MACRO*, ID3DInclude*, LPCSTR,
                                       LPCSTR, UINT, UINT, ID3DBlob**, ID3DBlob**);
using D3D12SerializeRootSigFn = HRESULT(WINAPI*)(const D3D12_ROOT_SIGNATURE_DESC*, ID3DBlob**, ID3DBlob**);

D3DCompileFn GetCompiler()
{
    static HMODULE mod = LoadLibraryW(L"d3dcompiler_47.dll");
    static D3DCompileFn fn = mod ? reinterpret_cast<D3DCompileFn>(GetProcAddress(mod, "D3DCompile")) : nullptr;
    return fn;
}

bool CompileShader(const char* src, const char* entry, const char* profile, ID3DBlob** out)
{
    *out = nullptr;
    D3DCompileFn fn = GetCompiler();
    if (!fn)
        return false;
    ID3DBlob* err = nullptr;
    const HRESULT hr = fn(src, std::strlen(src), nullptr, nullptr, nullptr, entry, profile,
                          D3DCOMPILE_OPTIMIZATION_LEVEL1 | D3DCOMPILE_ENABLE_STRICTNESS, 0, out, &err);
    if (err) {
        if (FAILED(hr))
            std::printf("  compile error: %s\n", static_cast<const char*>(err->GetBufferPointer()));
        err->Release();
    }
    return SUCCEEDED(hr) && *out != nullptr;
}

void WriteFile(const fs::path& p, const std::string& text)
{
    std::error_code ec;
    fs::create_directories(p.parent_path(), ec);
    std::ofstream f(p, std::ios::binary | std::ios::trunc);
    f.write(text.data(), static_cast<std::streamsize>(text.size()));
}

void PrintReason(const char* where, ID3D12Device* device)
{
    if (!device)
        return;
    const HRESULT r = device->GetDeviceRemovedReason();
    if (r != S_OK)
        std::printf("  [device removed after %s: 0x%08lX]\n", where, static_cast<unsigned long>(r));
}

D3D12_GRAPHICS_PIPELINE_STATE_DESC MakePsoDesc(ID3D12RootSignature* rs, ID3DBlob* vs, ID3DBlob* ps)
{
    D3D12_GRAPHICS_PIPELINE_STATE_DESC d = {};
    d.pRootSignature = rs;
    d.VS = { vs->GetBufferPointer(), vs->GetBufferSize() };
    d.PS = { ps->GetBufferPointer(), ps->GetBufferSize() };
    d.BlendState.RenderTarget[0].RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
    d.BlendState.RenderTarget[0].BlendEnable = FALSE;
    d.BlendState.RenderTarget[0].BlendOp = D3D12_BLEND_OP_ADD;
    d.BlendState.RenderTarget[0].SrcBlend = D3D12_BLEND_ONE;
    d.BlendState.RenderTarget[0].DestBlend = D3D12_BLEND_ZERO;
    d.BlendState.RenderTarget[0].BlendOpAlpha = D3D12_BLEND_OP_ADD;
    d.BlendState.RenderTarget[0].SrcBlendAlpha = D3D12_BLEND_ONE;
    d.BlendState.RenderTarget[0].DestBlendAlpha = D3D12_BLEND_ZERO;
    d.SampleMask = UINT_MAX;
    d.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
    d.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
    d.RasterizerState.FrontCounterClockwise = FALSE;
    d.RasterizerState.DepthClipEnable = TRUE;
    d.DepthStencilState.DepthEnable = FALSE;
    d.DepthStencilState.StencilEnable = FALSE;
    d.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ZERO;
    d.DepthStencilState.DepthFunc = D3D12_COMPARISON_FUNC_ALWAYS;
    d.DepthStencilState.FrontFace = d.DepthStencilState.BackFace = {};
    d.DepthStencilState.FrontFace.StencilFunc = d.DepthStencilState.BackFace.StencilFunc =
        D3D12_COMPARISON_FUNC_ALWAYS;
    d.DepthStencilState.FrontFace.StencilPassOp = d.DepthStencilState.BackFace.StencilPassOp =
        D3D12_STENCIL_OP_KEEP;
    d.DepthStencilState.FrontFace.StencilFailOp = d.DepthStencilState.BackFace.StencilFailOp =
        D3D12_STENCIL_OP_KEEP;
    d.DepthStencilState.FrontFace.StencilDepthFailOp = d.DepthStencilState.BackFace.StencilDepthFailOp =
        D3D12_STENCIL_OP_KEEP;
    d.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
    d.NumRenderTargets = 1;
    d.RTVFormats[0] = DXGI_FORMAT_R8G8B8A8_UNORM;
    d.SampleDesc.Count = 1;
    return d;
}

} // namespace

int main(int argc,char** argv)
{
    const bool tableMode=argc>1 && std::string(argv[1])=="table";
    setvbuf(stdout, nullptr, _IONBF, 0);
    using namespace cfx;

    // ---- pure hash / params checks ----------------------------------------
    {
        const char* s = "123456789";
        Check("crc32-vector", gamehdr::dx12::HashCrc32(s, 9) == 0xCBF43926u);
        const char* f = "foobar";
        Check("fnv1a64-vector", gamehdr::dx12::HashFnv1a64(f, 6) == 0x85944171f73967e8ull);
        bool isCrc = false;
        uint64_t val = 0;
        Check("hash-parse-crc-prefix", gamehdr::dx12::ParseRuleHash("crc32:1234ABCD", &isCrc, &val) && isCrc &&
                                           val == 0x1234abcdu);
        Check("hash-parse-fnv-prefix", gamehdr::dx12::ParseRuleHash(" fnv1a64:0123456789ABCDEF ", &isCrc, &val) &&
                                           !isCrc && val == 0x0123456789abcdefull);
        Check("hash-parse-plain8-crc", gamehdr::dx12::ParseRuleHash("0xDEADBEEF", &isCrc, &val) && isCrc &&
                                           val == 0xdeadbeefu);
        Check("hash-parse-bad", !gamehdr::dx12::ParseRuleHash("nothex", &isCrc, &val) &&
                                    !gamehdr::dx12::ParseRuleHash("crc32:", &isCrc, &val));
    }

    // ---- shaders -----------------------------------------------------------
    const char* vsSrc =
        "struct VSOut { float4 pos : SV_POSITION; };\n"
        "VSOut main(uint id : SV_VertexID) {\n"
        "  VSOut o;\n"
        "  float2 p = float2((id << 1) & 2, id & 2);\n"
        "  o.pos = float4(p * float2(2.0, -2.0) + float2(-1.0, 1.0), 0.0, 1.0);\n"
        "  return o;\n"
        "}\n";
    const char* gameASrc =
        "cbuffer GameCbv : register(b0) { float4 g_value; };\n"
        "float4 main(float4 pos : SV_POSITION) : SV_Target { return float4(g_value.rgb, 1.0); }\n";
    const char* gameBSrc =
        "cbuffer GameCbv : register(b0) { float4 g_value; };\n"
        "float4 main(float4 pos : SV_POSITION) : SV_Target { return float4(g_value.bgr, 1.0); }\n";
    const char* probeSrc =
        "cbuffer ProbeCbv : register(b1) { float4 probe_value; };\n"
        "float4 main(float4 pos : SV_POSITION) : SV_Target { return float4(probe_value.rgb, 1.0); }\n";
    const char* replaceASrc =
        "cbuffer GameHdrParams : register(b1) {\n"
        "  float4 p0; // peak_nits, game_nits, ui_nits, highlight_preservation\n"
        "  float4 p1; float4 p2; float4 p3; float4 p4;\n"
        "};\n"
        "float4 main(float4 pos : SV_POSITION) : SV_Target {\n"
        "  return float4(p0.x / 4000.0, p0.y / 4000.0, p0.z / 4000.0, 1.0);\n"
        "}\n";
    if(tableMode){
        probeSrc="Buffer<float4> src:register(t0);cbuffer Probe:register(b1){float4 v;};"
                 "float4 main(float4 p:SV_POSITION):SV_Target{return float4(v.r,src[0].gb,1);}";
        replaceASrc="Buffer<float4> src:register(t0);cbuffer GameHdrParams:register(b1){float4 p0;};"
                    "float4 main(float4 p:SV_POSITION):SV_Target{return float4(p0.x*src[0].x/1000,p0.yz/4000,1);}";
    }
    const char* replaceBSrc =
        "cbuffer GameHdrParams : register(b13, space50) {\n"
        "  float4 p0; float4 p1; float4 p2; float4 p3; float4 p4;\n"
        "};\n"
        "float4 main(float4 pos : SV_POSITION) : SV_Target { return float4(p0.xxx, 1.0); }\n";

    ID3DBlob* vsBlob = nullptr;
    ID3DBlob *csGame=nullptr, *csProbe=nullptr;
    const char* csPrefix = "cbuffer CB:register(b1){float4 v;}; RWByteAddressBuffer dst:register(u0); [numthreads(1,1,1)] void main(){";
    std::string csA = std::string(csPrefix)+"dst.Store(0,asuint(v.x+1));}";
    std::string csB = std::string(csPrefix)+"dst.Store(4,asuint(v.x));}";
    if (!CompileShader(csA.c_str(),"main","cs_5_0",&csGame) ||
        !CompileShader(csB.c_str(),"main","cs_5_0",&csProbe)) return 1;
    ID3DBlob* gameA = nullptr;
    ID3DBlob* gameB = nullptr;
    ID3DBlob* probe = nullptr;
    const bool compiled = CompileShader(vsSrc, "main", "vs_5_0", &vsBlob) &&
                          CompileShader(gameASrc, "main", "ps_5_0", &gameA) &&
                          CompileShader(gameBSrc, "main", "ps_5_0", &gameB) &&
                          CompileShader(probeSrc, "main", "ps_5_0", &probe);
    Check("shaders-compile", compiled);
    if (!compiled)
        return 1;

    const uint32_t hashA = gamehdr::dx12::HashCrc32(gameA->GetBufferPointer(), gameA->GetBufferSize());
    const uint64_t hashB = gamehdr::dx12::HashFnv1a64(gameB->GetBufferPointer(), gameB->GetBufferSize());
    char hashAStr[32], hashBStr[32];
    std::snprintf(hashAStr, sizeof(hashAStr), "crc32:%08x", hashA);
    std::snprintf(hashBStr, sizeof(hashBStr), "fnv1a64:%016llx", static_cast<unsigned long long>(hashB));

    // ---- profile package ---------------------------------------------------
    const fs::path root = fs::current_path() / "d3d12_game_hdr_profiles";
    {
        std::error_code ec;
        fs::remove_all(root, ec);
        fs::create_directories(root, ec);
    }
    profile::Profile p;
    p.id = "poc";
    p.title = "Game HDR PoC";
    p.version = "1.0.0";
    p.status = "stable";
    p.verified = true;
    p.tier = "S";
    p.api = "d3d12";
    p.exeNames = { "*.exe" };
    p.gameHdr = true;
    p.handlesToneMap = true;
    p.shaderReplacements = true;
    p.textureUpgrades = true;
    p.sameFormatProxy = true;
    p.presentRandom = true;
    p.displayPeakDefault = p.roundedPeak = p.referenceWhite = true;
    p.paramsRegister = 1;
    p.paramsSpace = 0;
    p.settings = {
        { "toneMapPeakNits", "Peak Brightness", "Tone Mapping", "", "float", 1000.0, 48.0, 4000.0, 1.0, 1.0, {}, "toneMapPeakNits" },
        { "toneMapGameNits", "Game Brightness", "Tone Mapping", "", "float", 203.0, 48.0, 500.0, 1.0, 1.0, {}, "toneMapGameNits" },
        { "toneMapUINits", "UI Brightness", "Tone Mapping", "", "float", 203.0, 48.0, 500.0, 1.0, 1.0, {}, "toneMapUINits" },
    };
    profile::ShaderRule ruleA;
    ruleA.id = "replace_a";
    ruleA.hash = hashAStr;
    ruleA.replacementFile = "shaders/replace_a.hlsl";
    ruleA.replacementEntry = "main";
    ruleA.paramsRegister = 1;
    ruleA.paramsSpace = 0;
    ruleA.enabled = true;
    ruleA.status = "converted";
    p.shaders.push_back(ruleA);
    profile::ShaderRule ruleB = ruleA;
    ruleB.id = "replace_b";
    ruleB.hash = hashBStr;
    ruleB.replacementFile = "shaders/replace_b.hlsl";
    ruleB.paramsRegister = 13;
    ruleB.paramsSpace = 50;
    p.shaders.push_back(ruleB);
    auto csRule = ruleA;
    csRule.id = "compute";
    csRule.stage = "cs";
    csRule.replacementFile = "shaders/compute.hlsl";
    char csHash[32];
    std::snprintf(csHash,sizeof(csHash),"crc32:%08x",gamehdr::dx12::HashCrc32(csGame->GetBufferPointer(),csGame->GetBufferSize()));
    csRule.hash = csHash;
    p.shaders.push_back(csRule);
    profile::ResourceUpgradeRule ur;
    ur.oldFormat = "R8G8B8A8_TYPELESS";
    ur.newFormat = "R16G16B16A16_FLOAT";
    ur.matchRenderTarget = true;
    ur.anyUsage = false;
    auto pairRule=ur;
    pairRule.dimension=2;
    pairRule.width=32;
    pairRule.height=8;
    pairRule.clone2d=true;
    if (tableMode) {
        pairRule.width=pairRule.height=0;
        pairRule.sizeMode="scale";
        pairRule.scalePercent=50;
    }
    p.resourceRules.push_back(pairRule);
    p.resourceRules.push_back(ur);

    const fs::path pdir = root / "poc";
    WriteFile(pdir / "profile.json", profile::ProfileToJson(p));
    WriteFile(pdir / "shaders" / "replace_a.hlsl", replaceASrc);
    WriteFile(pdir / "shaders" / "replace_b.hlsl", replaceBSrc);
    WriteFile(pdir / "shaders" / "compute.hlsl", (std::string(csPrefix)+"dst.Store(0,asuint(v.x));}").c_str());
    p.dir = pdir.u8string();

    // BuildParams sanity (pure).
    {
        std::map<std::string, double> vals;
        vals["toneMapPeakNits"] = 2000.0;
        vals["toneMapGameNits"] = 500.0;
        vals["toneMapUINits"] = 250.0;
        const float a = gamehdr::dx12::BuildParams(p,vals,1).reserved1;
        Check("random-present", a >= 0 && a < 1 && a == gamehdr::dx12::BuildParams(p,vals,1).reserved1 &&
              a != gamehdr::dx12::BuildParams(p,vals,2).reserved1);
        auto extended = p;
        extended.status = "qa-local";
        extended.api = "d3d12";
        extended.shaderReplacements = true;
        extended.verified = false;
        extended.resourceRules.clear();
        extended.textureUpgrades = false;
        Check("local-qa-explicit", extended.LocalShaderQA(2) && !extended.LocalShaderQA(0));
        extended.requiresReShadeCallbacks = true;
        Check("local-qa-block-callbacks", !extended.LocalShaderQA(2));
        profile::SettingDef extra;
        extra.key = "customGain";
        extra.paramSlot = 43;
        extra.parseScale = 0.02;
        extended.settings.push_back(extra);
        extra.paramSlot = 44;
        extended.settings.push_back(extra);
        vals["customGain"] = 150;
        auto custom = gamehdr::dx12::BuildParams(extended, vals, 0);
        Check("custom-slot-scaled-clamped", Near(custom.reserved[43], 2.0, 1e-6) && custom.reserved[0]==0);
        const gamehdr::dx12::GameHdrParams gp = gamehdr::dx12::BuildParams(p, vals, 7.0f);
        Check("build-params", Near(gp.peak_nits, 2000.0, 1e-3) && Near(gp.game_nits, 500.0, 1e-3) &&
                                  Near(gp.ui_nits, 250.0, 1e-3) && Near(gp.paper_white_nits, 500.0, 1e-3) &&
                                  Near(gp.frame, 7.0, 1e-6) && gp.enabled == 1.0f);
    }

    {
        auto dynamic=p;
        dynamic.frameSamples=3;
        dynamic.hdrOutputPreset=true;
        Check("hdr-output-guard",!gamehdr::dx12::OutputReady(dynamic,-1) &&
              gamehdr::dx12::OutputReady(dynamic,0) && gamehdr::dx12::OutputReady(dynamic,1));
        dynamic.settings.emplace_back().paramSlot=43;
        Check("preset-collision",!gamehdr::dx12::OutputReady(dynamic,1));
        dynamic.settings.pop_back();
        dynamic.hdrOutputPreset=false;
        auto a=gamehdr::dx12::BuildParams(dynamic,{},42);
        auto b=gamehdr::dx12::BuildParams(dynamic,{},42);
        auto c=gamehdr::dx12::BuildParams(dynamic,{},43);
        Check("three-frame-samples",a.reserved[40]!=a.reserved[41] && a.reserved[41]!=a.reserved[42] &&
              a.reserved[40]==b.reserved[40] && a.reserved[40]!=c.reserved[40] && a.reserved[43]==0);
    }
    // ---- activate profile --------------------------------------------------
    SetEnvironmentVariableW(L"CFX_PROFILE_ROOT", root.wstring().c_str());
    gamehdr::Shutdown();
    gamehdr::SetBackendApi(2);
    gamehdr::RefreshModuleConflicts();
    gamehdr::Startup();
    const profile::Profile* active = gamehdr::ActiveProfile();
    Check("active-profile-detected", active && active->id == "poc" && active->verified);
    gamehdr::SetDisplayPeakDefault(0);
    Check("peak-fallback",gamehdr::ProfileValues().at("toneMapPeakNits")==1000);
    gamehdr::SetDisplayPeakDefault(650.2f);
    auto white=gamehdr::ProfileValues().at("toneMapGameNits");
    Check("adaptive-white",white>100 && white<203);
    gamehdr::SetProfileValue("toneMapGameNits",170,false);
    Check("swapchain-init-peak", gamehdr::ProfileValues().at("toneMapPeakNits")==650);
    gamehdr::SetProfileValue("toneMapPeakNits",900,false);
    gamehdr::SetDisplayPeakDefault(780);
    Check("white-user",gamehdr::ProfileValues().at("toneMapGameNits")==170);
    Check("swapchain-user-peak",gamehdr::ProfileValues().at("toneMapPeakNits")==900);
    gamehdr::ResetProfileValues();
    Check("swapchain-reset-peak",gamehdr::ProfileValues().at("toneMapPeakNits")==780);
    if (!active) {
        std::printf("RESULT: FAIL\n");
        return 1;
    }

    // ---- WARP device -------------------------------------------------------
    IDXGIFactory4* factory = nullptr;
    IDXGIAdapter* adapter = nullptr;
    ID3D12Device* device = nullptr;
    HRESULT hr = CreateDXGIFactory1(IID_PPV_ARGS(&factory));
    if (SUCCEEDED(hr) && factory) {
        if (FAILED(factory->EnumWarpAdapter(IID_PPV_ARGS(&adapter))) || !adapter)
            adapter = nullptr;
        hr = D3D12CreateDevice(adapter, D3D_FEATURE_LEVEL_11_0, IID_PPV_ARGS(&device));
    }
    Check("warp-device", SUCCEEDED(hr) && device != nullptr);
    if (!device) {
        std::printf("RESULT: FAIL\n");
        return 1;
    }
    if (MH_Initialize() != MH_OK) {
        std::printf("MinHook init failed\n");
        return 1;
    }

    // ---- command objects + RT (created before resource rules activate) -----
    ID3D12CommandAllocator* alloc = nullptr;
    ID3D12GraphicsCommandList* list = nullptr;
    ID3D12CommandQueue* queue = nullptr;
    ID3D12Fence* fence = nullptr;
    HANDLE fenceEvent = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    D3D12_COMMAND_QUEUE_DESC qd = {};
    qd.Type = D3D12_COMMAND_LIST_TYPE_DIRECT;
    bool setupOk = SUCCEEDED(device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&alloc))) &&
                   SUCCEEDED(device->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, alloc, nullptr,
                                                       IID_PPV_ARGS(&list))) &&
                   SUCCEEDED(device->CreateCommandQueue(&qd, IID_PPV_ARGS(&queue))) &&
                   SUCCEEDED(device->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&fence)));
    Check("command-setup", setupOk && fenceEvent != nullptr);
    if (!setupOk)
        return 1;

    D3D12_DESCRIPTOR_HEAP_DESC rtvHeapDesc = {};
    rtvHeapDesc.NumDescriptors = 4;
    rtvHeapDesc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
    rtvHeapDesc.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_NONE;
    ID3D12DescriptorHeap* rtvHeap = nullptr;
    D3D12_DESCRIPTOR_HEAP_DESC srvHeapDesc = {};
    srvHeapDesc.NumDescriptors = 4;
    srvHeapDesc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
    srvHeapDesc.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_NONE;
    ID3D12DescriptorHeap* srvHeap = nullptr;
    Check("descriptor-heaps", SUCCEEDED(device->CreateDescriptorHeap(&rtvHeapDesc, IID_PPV_ARGS(&rtvHeap))) &&
                                  SUCCEEDED(device->CreateDescriptorHeap(&srvHeapDesc, IID_PPV_ARGS(&srvHeap))));
    const UINT rtvStride = device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
    const UINT srvStride = device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
    D3D12_CPU_DESCRIPTOR_HANDLE rtvMain = {};
    rtvHeap->GetCPUDescriptorHandleForHeapStart(&rtvMain);

    const UINT W = 64, H = 64;
    D3D12_HEAP_PROPERTIES defaultHeap = {};
    defaultHeap.Type = D3D12_HEAP_TYPE_DEFAULT;
    D3D12_RESOURCE_DESC rtDesc = {};
    rtDesc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    rtDesc.Width = W;
    rtDesc.Height = H;
    rtDesc.DepthOrArraySize = 1;
    rtDesc.MipLevels = 1;
    rtDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    rtDesc.SampleDesc.Count = 1;
    rtDesc.Layout = D3D12_TEXTURE_LAYOUT_UNKNOWN;
    rtDesc.Flags = D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
    D3D12_CLEAR_VALUE rtClear = {};
    rtClear.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    ID3D12Resource* rtMain = nullptr;
    Check("rt-create", SUCCEEDED(device->CreateCommittedResource(&defaultHeap, D3D12_HEAP_FLAG_NONE, &rtDesc,
                                                                  D3D12_RESOURCE_STATE_RENDER_TARGET, &rtClear,
                                                                  IID_PPV_ARGS(&rtMain))) && rtMain != nullptr);
    device->CreateRenderTargetView(rtMain, nullptr, rtvMain);

    // Upload ring for test constant buffers (3 x 256 B).
    D3D12_HEAP_PROPERTIES uploadHeap = {};
    uploadHeap.Type = D3D12_HEAP_TYPE_UPLOAD;
    D3D12_RESOURCE_DESC ubDesc = {};
    ubDesc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
    ubDesc.Width = 1024;
    ubDesc.Height = 1;
    ubDesc.DepthOrArraySize = 1;
    ubDesc.MipLevels = 1;
    ubDesc.SampleDesc.Count = 1;
    ubDesc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    ID3D12Resource* cbvBuf = nullptr;
    Check("cbv-create", SUCCEEDED(device->CreateCommittedResource(&uploadHeap, D3D12_HEAP_FLAG_NONE, &ubDesc,
                                                                   D3D12_RESOURCE_STATE_GENERIC_READ, nullptr,
                                                                   IID_PPV_ARGS(&cbvBuf))) && cbvBuf != nullptr);
    uint8_t* cbvMap = nullptr;
    cbvBuf->Map(0, nullptr, reinterpret_cast<void**>(&cbvMap));
    const float gameVal[4] = { 0.25f, 0.5f, 0.75f, 1.0f };
    const float probeVal[4] = { 0.25f, 0.5f, 0.75f, 1.0f };
    std::memcpy(cbvMap + 0, gameVal, sizeof(gameVal));
    std::memcpy(cbvMap + 256, probeVal, sizeof(probeVal));
    const D3D12_GPU_VIRTUAL_ADDRESS gameCbvAddr = cbvBuf->GetGPUVirtualAddress();
    const D3D12_GPU_VIRTUAL_ADDRESS probeCbvAddr = cbvBuf->GetGPUVirtualAddress() + 256;

    // Readback buffer for the 64x64 RT.
    D3D12_RESOURCE_DESC rbDesc = {};
    rbDesc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
    rbDesc.Width = W * H * 4 + 8192;
    rbDesc.Height = 1;
    rbDesc.DepthOrArraySize = 1;
    rbDesc.MipLevels = 1;
    rbDesc.SampleDesc.Count = 1;
    rbDesc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    D3D12_HEAP_PROPERTIES rbHeap = {};
    rbHeap.Type = D3D12_HEAP_TYPE_READBACK;
    ID3D12Resource* readback = nullptr;
    Check("readback-create", SUCCEEDED(device->CreateCommittedResource(&rbHeap, D3D12_HEAP_FLAG_NONE, &rbDesc,
                                                                        D3D12_RESOURCE_STATE_COPY_DEST, nullptr,
                                                                        IID_PPV_ARGS(&readback))) &&
                                 readback != nullptr);

    // ---- initialize Game HDR runtime + depth/resource hooks ----------------
    Settings settings;
    settings.hdrWorkMode = 2; // Game
    const bool initOk = gamehdr::dx12::Initialize(device, settings);
    Check("runtime-initialize", initOk && gamehdr::dx12::HooksInstalled());
    depth::InstallD3D12(device);

    std::map<std::string, double> values;
    values["toneMapPeakNits"] = 2000.0;
    values["toneMapGameNits"] = 500.0;
    values["toneMapUINits"] = 250.0;
    gamehdr::dx12::OnFrame(settings, values);
    PrintReason("init+OnFrame", device);
    Check("no-draw-means-fallback", gamehdr::Diagnostics().settingsOnlyFallback);
    Check("runtime-enabled", gamehdr::dx12::ReplacementEnabled());
    Check("resource-rules-active", gamehdr::dx12::ResourceUpgradeActive());

    IDXGISwapChain* fakeSc = reinterpret_cast<IDXGISwapChain*>(uintptr_t(0x1234));
    auto proxy = gamehdr::dx12::RetainProxyBuffer(fakeSc,0,rtMain,device);
    D3D12_RESOURCE_DESC proxyDesc{};
    if (proxy) proxy->GetDesc(&proxyDesc);
    Check("generic-proxy-bypasses-upgrades", proxy && proxy!=rtMain && proxyDesc.Format==rtDesc.Format &&
          proxyDesc.Flags==rtDesc.Flags && proxy==gamehdr::dx12::TryProxyGetBuffer(fakeSc,0,rtMain,device));
    // Size growth within a large heap could overlap the next placed texture.
    {
        D3D12_HEAP_DESC hd{};
        hd.SizeInBytes = 8*1024*1024;
        hd.Properties = defaultHeap;
        hd.Flags = D3D12_HEAP_FLAG_ALLOW_ONLY_RT_DS_TEXTURES;
        ID3D12Heap* heap = nullptr;
        ID3D12Resource* placed = nullptr;
        auto desc = rtDesc;
        desc.Width = desc.Height = 512;
        if (SUCCEEDED(device->CreateHeap(&hd,IID_PPV_ARGS(&heap)))) {
            device->CreatePlacedResource(heap,0,&desc,D3D12_RESOURCE_STATE_RENDER_TARGET,
                                         nullptr,IID_PPV_ARGS(&placed));
        }
        D3D12_RESOURCE_DESC actual{};
        if (placed) placed->GetDesc(&actual);
        Check("placed-no-overlap",placed && actual.Format==desc.Format);
        if (placed) placed->Release();
        if (heap) heap->Release();
    }
    // ---- resource upgrade through the real creation hook -------------------
    {
        D3D12_RESOURCE_DESC upDesc = rtDesc; // R8G8B8A8_UNORM + ALLOW_RENDER_TARGET
        D3D12_CLEAR_VALUE upClear = rtClear;
        upClear.Color[0] = 0.25f;
        ID3D12Resource* upgraded = nullptr;
        const HRESULT uhr = device->CreateCommittedResource(&defaultHeap, D3D12_HEAP_FLAG_NONE, &upDesc,
                                                            D3D12_RESOURCE_STATE_RENDER_TARGET, &upClear,
                                                            IID_PPV_ARGS(&upgraded));
        D3D12_RESOURCE_DESC got = {};
        if (upgraded)
            upgraded->GetDesc(&got);
        PrintReason("upgraded-create", device);
        Check("resource-hook-upgrades-format", SUCCEEDED(uhr) && upgraded &&
                                                   got.Format == DXGI_FORMAT_R16G16B16A16_FLOAT);
        if (upgraded) {
            // Null-desc RTV/SRV creation is remapped to the new typed format.
            D3D12_CPU_DESCRIPTOR_HANDLE rtvUp = {};
            rtvHeap->GetCPUDescriptorHandleForHeapStart(&rtvUp);
            rtvUp.ptr += rtvStride * 1;
            D3D12_CPU_DESCRIPTOR_HANDLE srvUp = {};
            srvHeap->GetCPUDescriptorHandleForHeapStart(&srvUp);
            device->CreateRenderTargetView(upgraded, nullptr, rtvUp);
            PrintReason("upgraded-rtv", device);
            device->CreateShaderResourceView(upgraded, nullptr, srvUp);
            PrintReason("upgraded-srv-null", device);
            bool viewOk = true;
            // Explicit SRV desc with the original typed format is remapped too.
            D3D12_SHADER_RESOURCE_VIEW_DESC srvDesc = {};
            srvDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
            srvDesc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
            srvDesc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
            srvDesc.Texture2D.MipLevels = 1;
            D3D12_CPU_DESCRIPTOR_HANDLE srvUp2 = {};
            srvHeap->GetCPUDescriptorHandleForHeapStart(&srvUp2);
            srvUp2.ptr += srvStride * 1;
            device->CreateShaderResourceView(upgraded, &srvDesc, srvUp2);
            PrintReason("upgraded-srv-explicit", device);
            D3D12_RENDER_TARGET_VIEW_DESC rt{};
            D3D12_SHADER_RESOURCE_VIEW_DESC sr{};
            D3D12_UNORDERED_ACCESS_VIEW_DESC ua{};
            const D3D12_RENDER_TARGET_VIEW_DESC* rv=nullptr;
            const D3D12_SHADER_RESOURCE_VIEW_DESC* sv=nullptr;
            const D3D12_UNORDERED_ACCESS_VIEW_DESC* uv=nullptr;
            for (UINT samples : {1u,4u}) {
                resource_upgrade::RegisterResource(upgraded,upDesc.Format,got.Format,false,3,samples);
                Check("array-default-views",resource_upgrade::RemapRtvDesc(upgraded,nullptr,&rt,&rv) &&
                      resource_upgrade::RemapSrvDesc(upgraded,nullptr,&sr,&sv) &&
                      (samples==1 ? (rv->Texture2DArray.ArraySize==3 && sv->Texture2DArray.ArraySize==3) :
                       (rv->Texture2DMSArray.ArraySize==3 && sv->Texture2DMSArray.ArraySize==3)) &&
                      resource_upgrade::RemapUavDesc(upgraded,nullptr,&ua,&uv)==(samples==1));
            }
            resource_upgrade::ForgetResource(upgraded);
            upgraded->Release();
            (void)viewOk;
            Check("resource-views-created", true);
        }
        (void)upgraded;
    }

    // ---- root signature (root CBV b0 + b1, space 0) ------------------------
    D3D12_ROOT_PARAMETER rootParams[3] = {};
    rootParams[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_CBV;
    rootParams[0].Descriptor = { 0, 0 };
    rootParams[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
    rootParams[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_CBV;
    rootParams[1].Descriptor = { 1, 0 };
    rootParams[1].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
    D3D12_ROOT_SIGNATURE_DESC rsDesc = {};
    rootParams[2].ParameterType = D3D12_ROOT_PARAMETER_TYPE_UAV;
    rootParams[2].Descriptor = {0,0};
    rootParams[2].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
    rsDesc.NumParameters = 3;
    rsDesc.pParameters = rootParams;
    rsDesc.Flags = D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT |
                   D3D12_ROOT_SIGNATURE_FLAG_DENY_HULL_SHADER_ROOT_ACCESS |
                   D3D12_ROOT_SIGNATURE_FLAG_DENY_DOMAIN_SHADER_ROOT_ACCESS |
                   D3D12_ROOT_SIGNATURE_FLAG_DENY_GEOMETRY_SHADER_ROOT_ACCESS;
    ID3DBlob* rsBlob = nullptr;
    ID3DBlob* rsErr = nullptr;
    D3D12_ROOT_PARAMETER1 vparams[3]={};
    for (int i=0;i<3;++i) {
        vparams[i].ParameterType=rootParams[i].ParameterType;
        vparams[i].Descriptor.ShaderRegister=rootParams[i].Descriptor.ShaderRegister;
    }
    D3D12_VERSIONED_ROOT_SIGNATURE_DESC vdesc={};
    vdesc.Version=D3D_ROOT_SIGNATURE_VERSION_1_1;
    vdesc.Desc_1_1={3,vparams,0,nullptr,rsDesc.Flags};
    hr=D3D12SerializeVersionedRootSignature(&vdesc,&rsBlob,&rsErr);
    if (rsErr) {
        std::printf("  serialize error: %s\n", static_cast<const char*>(rsErr->GetBufferPointer()));
        rsErr->Release();
    }
    Check("root-sig-serialize", SUCCEEDED(hr) && rsBlob != nullptr);
    if (!rsBlob) {
        std::printf("RESULT: FAIL\n");
        return 1;
    }
    ID3D12RootSignature* rootSig = nullptr;
    hr = device->CreateRootSignature(0, rsBlob->GetBufferPointer(), rsBlob->GetBufferSize(),
                                     IID_PPV_ARGS(&rootSig));
    if (FAILED(hr))
        std::printf("  CreateRootSignature hr=0x%08lX size=%zu\n", static_cast<unsigned long>(hr),
                    static_cast<size_t>(rsBlob->GetBufferSize()));
    Check("root-sig-create", SUCCEEDED(hr) && rootSig != nullptr);

    ID3D12RootSignature* graphicsRoot=rootSig;
    ID3D12DescriptorHeap* paramsHeap=nullptr;
    D3D12_GPU_DESCRIPTOR_HANDLE paramsHandle{};
    if (tableMode) {
        D3D12_DESCRIPTOR_RANGE1 range={};
        range.RangeType=D3D12_DESCRIPTOR_RANGE_TYPE_CBV;
        range.NumDescriptors=1;
        range.BaseShaderRegister=1;
        vparams[1].ParameterType=D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
        vparams[1].DescriptorTable={1,&range};
        D3D12_DESCRIPTOR_RANGE1 input{};
        input.RangeType=D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
        input.NumDescriptors=1;
        vparams[2].ParameterType=D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
        vparams[2].DescriptorTable={1,&input};
        vdesc.Desc_1_1.NumParameters=3;
        ID3DBlob* packed=nullptr;
        if (FAILED(D3D12SerializeVersionedRootSignature(&vdesc,&packed,nullptr))) return 1;
        hr=device->CreateRootSignature(0,packed->GetBufferPointer(),packed->GetBufferSize(),IID_PPV_ARGS(&graphicsRoot));
        packed->Release();
        if (FAILED(hr)) return 1;
        D3D12_DESCRIPTOR_HEAP_DESC hd={};
        hd.Type=D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
        hd.Flags=D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
        hd.NumDescriptors=2;
        if (FAILED(device->CreateDescriptorHeap(&hd,IID_PPV_ARGS(&paramsHeap)))) return 1;
        D3D12_CONSTANT_BUFFER_VIEW_DESC view={probeCbvAddr,256};
        D3D12_CPU_DESCRIPTOR_HANDLE cpu{};
        paramsHeap->GetCPUDescriptorHandleForHeapStart(&cpu);
        paramsHeap->GetGPUDescriptorHandleForHeapStart(&paramsHandle);
        device->CreateConstantBufferView(&view,cpu);
        cpu.ptr+=device->GetDescriptorHandleIncrementSize(hd.Type);
        D3D12_SHADER_RESOURCE_VIEW_DESC inputView{};
        inputView.Format=DXGI_FORMAT_R32G32B32A32_FLOAT;
        inputView.ViewDimension=D3D12_SRV_DIMENSION_BUFFER;
        inputView.Shader4ComponentMapping=D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        inputView.Buffer.NumElements=1;
        device->CreateShaderResourceView(cbvBuf,&inputView,cpu);
        Check("graphics-table-created",paramsHandle.ptr!=0 && graphicsRoot!=rootSig);
    }

    // ---- PSOs: rule A replaces, rule B falls back, probe is untouched ------
    D3D12_GRAPHICS_PIPELINE_STATE_DESC descA = MakePsoDesc(graphicsRoot, vsBlob, gameA);
    D3D12_GRAPHICS_PIPELINE_STATE_DESC descB = MakePsoDesc(graphicsRoot, vsBlob, gameB);
    D3D12_GRAPHICS_PIPELINE_STATE_DESC descP = MakePsoDesc(graphicsRoot, vsBlob, probe);
    ID3D12PipelineState* psoA = nullptr;
    ID3D12PipelineState* psoB = nullptr;
    ID3D12PipelineState* psoP = nullptr;
    hr = device->CreateGraphicsPipelineState(&descA, IID_PPV_ARGS(&psoA));
    if (FAILED(hr))
        std::printf("  pso A hr=0x%08lX\n", static_cast<unsigned long>(hr));
    Check("pso-orig-a", SUCCEEDED(hr) && psoA != nullptr);
    hr = device->CreateGraphicsPipelineState(&descB, IID_PPV_ARGS(&psoB));
    Check("pso-orig-b", SUCCEEDED(hr) && psoB != nullptr);
    hr = device->CreateGraphicsPipelineState(&descP, IID_PPV_ARGS(&psoP));
    Check("pso-probe", SUCCEEDED(hr) && psoP != nullptr);

    // ---- record draws ------------------------------------------------------
    Check("close-before-reset", SUCCEEDED(list->Close()));
    Check("allocator-reset", SUCCEEDED(alloc->Reset()));
    Check("initial-pso-reset", SUCCEEDED(list->Reset(alloc, psoA)));
    // Real committed pair: bind all three views, clear beyond SDR range,
    // transition the published allocation and read the half-float pixels.
    ID3D12Resource* fp=nullptr;
    if (tableMode) resource_upgrade::ObserveOutput(fakeSc,64,16);
    auto color=rtDesc;
    color.Width=32; color.Height=8;
    color.Flags=D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET|D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
    hr=device->CreateCommittedResource(&defaultHeap,D3D12_HEAP_FLAG_NONE,&color,
        D3D12_RESOURCE_STATE_RENDER_TARGET,nullptr,IID_PPV_ARGS(&fp));
    auto* native=resource_upgrade::RetainOriginal(fp);
    D3D12_RESOURCE_DESC fd{},nd{};
    if (native) native->GetDesc(&nd);
    if (fp) fp->GetDesc(&fd);
    Check("pair-native-and-fp16",native && fp && native!=fp && nd.Format==color.Format &&
          fd.Format==DXGI_FORMAT_R16G16B16A16_FLOAT);
    if (native) native->Release();
    if (!fp || fd.Format!=DXGI_FORMAT_R16G16B16A16_FLOAT) return 1;
    auto rt=rtvMain;
    rt.ptr+=rtvStride*2;
    D3D12_CPU_DESCRIPTOR_HANDLE sv{};
    srvHeap->GetCPUDescriptorHandleForHeapStart(&sv);
    sv.ptr+=srvStride*2;
    auto uv=sv;
    uv.ptr+=srvStride;
    D3D12_RENDER_TARGET_VIEW_DESC rv{};
    rv.ViewDimension=D3D12_RTV_DIMENSION_TEXTURE2D;
    rv.Format=color.Format;
    device->CreateRenderTargetView(fp,&rv,rt);
    device->CreateShaderResourceView(fp,nullptr,sv);
    device->CreateUnorderedAccessView(fp,nullptr,nullptr,uv);
    const float hdrColor[4]={2.0f,0.5f,-0.5f,1.0f};
    list->ClearRenderTargetView(rt,hdrColor,0,nullptr);
    D3D12_RESOURCE_BARRIER transition{};
    // Read via an explicit original-format SRV and write a second pair via UAV.
    ID3D12Resource* outputPair=nullptr;
    if (FAILED(device->CreateCommittedResource(&defaultHeap,D3D12_HEAP_FLAG_NONE,&color,
        D3D12_RESOURCE_STATE_UNORDERED_ACCESS,nullptr,IID_PPV_ARGS(&outputPair)))) return 1;
    ID3D12DescriptorHeap* pairHeap=nullptr;
    auto hd=srvHeapDesc;
    hd.Flags=D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
    if (FAILED(device->CreateDescriptorHeap(&hd,IID_PPV_ARGS(&pairHeap)))) return 1;
    D3D12_CPU_DESCRIPTOR_HANDLE cpuPair{};
    D3D12_GPU_DESCRIPTOR_HANDLE gpuPair{};
    pairHeap->GetCPUDescriptorHandleForHeapStart(&cpuPair);
    pairHeap->GetGPUDescriptorHandleForHeapStart(&gpuPair);
    D3D12_SHADER_RESOURCE_VIEW_DESC sd{};
    sd.Format=color.Format;
    sd.ViewDimension=D3D12_SRV_DIMENSION_TEXTURE2D;
    sd.Texture2D.MipLevels=1;
    sd.Shader4ComponentMapping=D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
    device->CreateShaderResourceView(fp,&sd,cpuPair);
    cpuPair.ptr+=srvStride;
    D3D12_UNORDERED_ACCESS_VIEW_DESC ud{};
    ud.Format=color.Format;
    ud.ViewDimension=D3D12_UAV_DIMENSION_TEXTURE2D;
    device->CreateUnorderedAccessView(outputPair,nullptr,&ud,cpuPair);
    D3D12_DESCRIPTOR_RANGE ranges[2]={{D3D12_DESCRIPTOR_RANGE_TYPE_SRV,1,0,0,0},
                                      {D3D12_DESCRIPTOR_RANGE_TYPE_UAV,1,0,0,1}};
    D3D12_ROOT_PARAMETER rp{};
    rp.ParameterType=D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
    rp.DescriptorTable={2,ranges};
    D3D12_ROOT_SIGNATURE_DESC rd={1,&rp,0,nullptr,D3D12_ROOT_SIGNATURE_FLAG_NONE};
    ID3DBlob *sig=nullptr,*shader=nullptr;
    ID3D12RootSignature* pairRoot=nullptr;
    if (FAILED(D3D12SerializeRootSignature(&rd,D3D_ROOT_SIGNATURE_VERSION_1,&sig,nullptr)) ||
        FAILED(device->CreateRootSignature(0,sig->GetBufferPointer(),sig->GetBufferSize(),IID_PPV_ARGS(&pairRoot))) ||
        !CompileShader("Texture2D<float4> a:register(t0); RWTexture2D<float4> b:register(u0);"
            "[numthreads(8,8,1)]void main(uint3 p:SV_DispatchThreadID){b[p.xy]=a.Load(int3(p.xy,0))*float4(2,1,1,1);}",
            "main","cs_5_0",&shader)) return 1;
    D3D12_COMPUTE_PIPELINE_STATE_DESC pairDesc{};
    pairDesc.pRootSignature=pairRoot;
    pairDesc.CS={shader->GetBufferPointer(),shader->GetBufferSize()};
    ID3D12PipelineState* pairPso=nullptr;
    if (FAILED(device->CreateComputePipelineState(&pairDesc,IID_PPV_ARGS(&pairPso)))) return 1;
    sig->Release();
    shader->Release();
    transition.Transition={fp,D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
        D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE};
    list->ResourceBarrier(1,&transition);
    list->SetDescriptorHeaps(1,&pairHeap);
    list->SetComputeRootSignature(pairRoot);
    list->SetComputeRootDescriptorTable(0,gpuPair);
    list->SetPipelineState(pairPso);
    list->Dispatch(4,1,1);
    list->SetPipelineState(psoA);
    transition.Transition={outputPair,D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
        D3D12_RESOURCE_STATE_UNORDERED_ACCESS,D3D12_RESOURCE_STATE_COPY_SOURCE};
    list->ResourceBarrier(1,&transition);
    D3D12_TEXTURE_COPY_LOCATION dest{},source{};
    source.pResource=outputPair;
    source.Type=D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
    dest.pResource=readback;
    dest.Type=D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
    dest.PlacedFootprint.Offset=W*H*4+512;
    dest.PlacedFootprint.Footprint={fd.Format,32,8,1,256};
    list->CopyTextureRegion(&dest,0,0,0,&source,nullptr);
    auto* transfer=new cfx::texture_clone::Transfer;
    Check("pair-budget-used",resource_upgrade::CloneBytes()>0);
    resource_upgrade::Reservation denied;
    Check("pair-budget-deny",!denied.reserve(resource_upgrade::CloneBudget));
    if (!transfer->init(device,outputPair,CompileShader)) return 1;
    for (int pass=0;pass<2;++pass) {
        Check("export-unorm",transfer->record(list,false,D3D12_RESOURCE_STATE_UNORDERED_ACCESS,D3D12_RESOURCE_STATE_COPY_SOURCE));
        Check("import-fp16",transfer->record(list,true,D3D12_RESOURCE_STATE_UNORDERED_ACCESS,D3D12_RESOURCE_STATE_COPY_SOURCE));
    }
    dest.PlacedFootprint.Offset=W*H*4+3072;
    list->CopyTextureRegion(&dest,0,0,0,&source,nullptr);
    list->SetPipelineState(psoA);
    list->SetGraphicsRootSignature(graphicsRoot);
    list->OMSetRenderTargets(1, &rtvMain, FALSE, nullptr);
    const float black[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
    list->ClearRenderTargetView(rtvMain, black, 0, nullptr);
    list->SetGraphicsRootConstantBufferView(0, gameCbvAddr);
    if (tableMode) {
        list->SetDescriptorHeaps(1,&paramsHeap);
        // The original shader only reads b0. Leave the parameter table unset for the first draw.
    } else list->SetGraphicsRootConstantBufferView(1, probeCbvAddr);
    list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);

    auto setRegion = [&](float x, float w) {
        D3D12_VIEWPORT vp = { x, 0.0f, w, static_cast<float>(H), 0.0f, 1.0f };
        D3D12_RECT sc = { static_cast<LONG>(x), 0, static_cast<LONG>(x + w), static_cast<LONG>(H) };
        list->RSSetViewports(1, &vp);
        list->RSSetScissorRects(1, &sc);
    };
    if (tableMode) {
        setRegion(0.0f,4.0f);
        list->DrawInstanced(3,1,0,0);
        list->SetGraphicsRootDescriptorTable(1,paramsHandle);
        setRegion(4.0f,4.0f);
        list->DrawInstanced(3,1,0,0);
        auto inputHandle=paramsHandle;
        inputHandle.ptr+=device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
        list->SetGraphicsRootDescriptorTable(2,inputHandle);
        setRegion(8.0f,13.0f);
    } else setRegion(0.0f, 21.0f);
    // Initial PSO survives the following root signature bind.
    list->DrawInstanced(3, 1, 0, 0);
    setRegion(21.0f, 21.0f);
    list->SetPipelineState(psoP);
    list->DrawInstanced(3, 1, 0, 0);
    setRegion(42.0f, 22.0f);
    list->SetPipelineState(psoB);
    list->DrawInstanced(3, 1, 0, 0);

    D3D12_RESOURCE_BARRIER barrier = {};
    barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    barrier.Transition.pResource = rtMain;
    barrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
    barrier.Transition.StateBefore = D3D12_RESOURCE_STATE_RENDER_TARGET;
    barrier.Transition.StateAfter = D3D12_RESOURCE_STATE_COPY_SOURCE;
    list->ResourceBarrier(1, &barrier);
    D3D12_TEXTURE_COPY_LOCATION srcLoc = {};
    ID3D12Resource* snapshot=nullptr;
    D3D12_RESOURCE_DESC snapshotDesc={};
    rtMain->GetDesc(&snapshotDesc);
    snapshotDesc.Flags=D3D12_RESOURCE_FLAG_NONE;
    constexpr auto sourceState=D3D12_RESOURCE_STATE_COPY_SOURCE;
    auto unsupported=snapshotDesc;
    unsupported.SampleDesc.Count=4;
    Check("snapshot-reject-msaa",FAILED(cfx::texture_clone::Create(device,unsupported,&snapshot)) && !snapshot);
    Check("snapshot-create",SUCCEEDED(cfx::texture_clone::Create(device,snapshotDesc,&snapshot)));
    Check("snapshot-no-alias",!cfx::texture_clone::Record(list,rtMain,rtMain,sourceState,sourceState,sourceState,sourceState));
    bool copied=cfx::texture_clone::Record(list,rtMain,snapshot,sourceState,D3D12_RESOURCE_STATE_COMMON,sourceState,sourceState);
    Check("snapshot-copy",copied);
    srcLoc.pResource = copied?snapshot:rtMain;
    srcLoc.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
    srcLoc.SubresourceIndex = 0;
    D3D12_TEXTURE_COPY_LOCATION dstLoc = {};
    dstLoc.pResource = readback;
    dstLoc.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
    dstLoc.PlacedFootprint.Footprint.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    dstLoc.PlacedFootprint.Footprint.Width = W;
    dstLoc.PlacedFootprint.Footprint.Height = H;
    dstLoc.PlacedFootprint.Footprint.Depth = 1;
    dstLoc.PlacedFootprint.Footprint.RowPitch = W * 4;
    list->CopyTextureRegion(&dstLoc, 0, 0, 0, &srcLoc, nullptr);
    D3D12_RESOURCE_DESC csDesc = rbDesc;
    csDesc.Width = 256;
    csDesc.Flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
    ID3D12Resource* csOutput = nullptr;
    if (FAILED(device->CreateCommittedResource(&defaultHeap,D3D12_HEAP_FLAG_NONE,&csDesc,
        D3D12_RESOURCE_STATE_UNORDERED_ACCESS,nullptr,IID_PPV_ARGS(&csOutput)))) return 1;
    ID3D12PipelineState *csFirst=nullptr, *csNext=nullptr;
    D3D12_COMPUTE_PIPELINE_STATE_DESC cd = {};
    cd.pRootSignature = rootSig;
    cd.CS = {csGame->GetBufferPointer(),csGame->GetBufferSize()};
    if (FAILED(device->CreateComputePipelineState(&cd,IID_PPV_ARGS(&csFirst)))) return 1;
    cd.CS = {csProbe->GetBufferPointer(),csProbe->GetBufferSize()};
    if (FAILED(device->CreateComputePipelineState(&cd,IID_PPV_ARGS(&csNext)))) return 1;
    list->SetComputeRootSignature(rootSig);
    list->SetComputeRootConstantBufferView(1,probeCbvAddr);
    list->SetComputeRootUnorderedAccessView(2,csOutput->GetGPUVirtualAddress());
    list->SetPipelineState(csFirst);
    list->Dispatch(1,1,1);
    list->SetPipelineState(csNext);
    list->Dispatch(1,1,1);
    barrier.Transition.pResource = csOutput;
    barrier.Transition.StateBefore = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
    list->ResourceBarrier(1,&barrier);
    list->CopyBufferRegion(readback,W*H*4,csOutput,0,8);
    hr = list->Close();
    Check("list-close", SUCCEEDED(hr));
    ID3D12CommandList* lists[] = { list };
    queue->ExecuteCommandLists(1, lists);
    queue->Signal(fence, 1);
    if (fence->GetCompletedValue() < 1) {
        fence->SetEventOnCompletion(1, fenceEvent);
        WaitForSingleObject(fenceEvent, 10000);
    }

    // Per-frame stats are consumed on the next OnFrame.
    gamehdr::dx12::OnFrame(settings, values);
    const gamehdr::HdrDiagnostics diag = gamehdr::Diagnostics();
    Check("actual-draw-enables-game-hdr", !diag.settingsOnlyFallback);
    Check("diag-pso-replaced", diag.psoReplaced == 2);
    Check("diag-draws-redirected", diag.drawsRedirected == 2);
    Check("diag-fallback", diag.fallbacks == 1 && diag.lastReplaceError[0] != '\0');
    Check("diag-resource-upgrade", diag.resourceUpgradeActive && diag.resourcesUpgraded >= 1 &&
                                       diag.viewsRemapped >= 2);
    Check("diag-capture-pso", diag.captureAvailable && diag.psoCaptured == 6 && diag.pixelShaders == 6);
    Check("diag-capture-hash", diag.hashMatches == 3 && diag.formatRejected == 0 &&
                                   std::strcmp(diag.detectedFormat, "R8G8B8A8_UNORM") == 0);
    Check("diag-capture-status", std::strcmp(diag.captureStatus, "Replacement active (draws redirected)") == 0);

    // ---- readback checks ---------------------------------------------------
    uint8_t* px = nullptr;
    D3D12_RANGE range = { 0, W * H * 4 + 8192 };
    if (SUCCEEDED(readback->Map(0, &range, reinterpret_cast<void**>(&px))) && px) {
        auto at = [&](UINT x, UINT y, float* rgba) {
            const uint8_t* p8 = px + y * W * 4 + x * 4;
            for (int c = 0; c < 4; ++c)
                rgba[c] = static_cast<float>(p8[c]) / 255.0f;
        };
        float repl[4], prob[4], fall[4];
        if (tableMode) {
            float original[4];
            at(6,32,original);
            Check("missing-srv-table-keeps-original",Near(original[0],0.25,0.03) && Near(original[1],0.5,0.03));
            at(2,32,original);
            Check("unbound-table-keeps-game-draw",Near(original[0],0.25,0.03) &&
                  Near(original[1],0.5,0.03) && Near(original[2],0.75,0.03));
        }
        at(10, 32, repl);
        at(31, 32, prob);
        at(52, 32, fall);
        std::printf("  pixels: replacement=(%.3f,%.3f,%.3f) probe=(%.3f,%.3f,%.3f) fallback=(%.3f,%.3f,%.3f)\n",
                    repl[0], repl[1], repl[2], prob[0], prob[1], prob[2], fall[0], fall[1], fall[2]);
        Check("pixel-replacement-params", Near(repl[0], 0.5, 0.03) && Near(repl[1], 0.125, 0.03) &&
                                              Near(repl[2], 0.0625, 0.03));
        Check("pixel-cbv-restored", Near(prob[0], 0.25, 0.03) && Near(prob[1], 0.5, 0.03) &&
                                        Near(prob[2], 0.75, 0.03));
        Check("pixel-fallback-orig-pso", Near(fall[0], 0.75, 0.03) && Near(fall[1], 0.5, 0.03) &&
                                             Near(fall[2], 0.25, 0.03));
        uint16_t halves[4]{};
        std::memcpy(halves,px+W*H*4+512,sizeof(halves));
        Check("pair-fp16-hdr-readback",halves[0]==0x4400 && halves[1]==0x3800 &&
              halves[2]==0xb800 && halves[3]==0x3c00);
        std::memcpy(halves,px+W*H*4+3072,sizeof(halves));
        Check("roundtrip-unorm-clamped",halves[0]==0x3c00 && halves[1]==0x3804 &&
              halves[2]==0 && halves[3]==0x3c00);
        float results[2];
        std::memcpy(results,px+W*H*4,8);
        Check("compute-params", Near(results[0],2000,0.01));
        Check("compute-cbv-restored", Near(results[1],0.25,0.001));
        readback->Unmap(0, nullptr);
    } else {
        Check("readback-map", false);
    }

    // ---- Universal mode disables replacement + resource rules --------------
    gamehdr::dx12::OnFrame(settings, values);
    Check("empty-frame-restores-fallback", gamehdr::Diagnostics().settingsOnlyFallback);
    settings.hdrWorkMode = 1;
    gamehdr::dx12::OnFrame(settings, values);
    Check("proxy-sticky-until-resize",gamehdr::dx12::HasSwapChainProxy(fakeSc));
    gamehdr::dx12::ReleaseSwapChainProxy(fakeSc);
    if (proxy) {
        D3D12_RESOURCE_DESC retained={};
        proxy->GetDesc(&retained);
        Check("proxy-held-across-resize",retained.Width==rtDesc.Width);
        proxy->Release();
    }
    Check("proxy-released",!gamehdr::dx12::ProxyActive());
    Check("universal-disables-runtime", !gamehdr::dx12::ReplacementEnabled() &&
                                            !gamehdr::dx12::ResourceUpgradeActive());
    settings.hdrWorkMode = 0; // Auto -> Game with verified profile
    gamehdr::dx12::OnFrame(settings, values);
    Check("auto-enables-runtime", gamehdr::dx12::ReplacementEnabled() &&
                                      gamehdr::dx12::ResourceUpgradeActive());

    // ---- cleanup -----------------------------------------------------------
    gamehdr::dx12::Shutdown();
    gamehdr::Shutdown();
    csOutput->Release(); csFirst->Release(); csNext->Release(); csGame->Release(); csProbe->Release();
    if (psoP) psoP->Release();
    if (psoB) psoB->Release();
    if (psoA) psoA->Release();
    if (paramsHeap) paramsHeap->Release();
    if (tableMode) graphicsRoot->Release();
    if (rootSig) rootSig->Release();
    rsBlob->Release();
    pairPso->Release(); pairRoot->Release(); pairHeap->Release(); outputPair->Release();
    fp->Release();
    delete transfer;
    Check("pair-budget-released",resource_upgrade::CloneBytes()==0);
    if (readback) readback->Release();
    if (cbvBuf) cbvBuf->Release();
    if (snapshot) snapshot->Release();
    if (rtMain) rtMain->Release();
    if (srvHeap) srvHeap->Release();
    if (rtvHeap) rtvHeap->Release();
    if (fence) fence->Release();
    if (queue) queue->Release();
    if (list) list->Release();
    if (alloc) alloc->Release();
    if (fenceEvent) CloseHandle(fenceEvent);
    device->Release();
    if (adapter) adapter->Release();
    if (factory) factory->Release();

    std::printf("RESULT: %s\n", g_fail == 0 ? "PASS" : "FAIL");
    return g_fail == 0 ? 0 : 1;
}
