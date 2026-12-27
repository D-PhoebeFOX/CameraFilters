// CameraFilters v5.0.0-beta.5 - RenoDX UE Extended (Silver Palace) runtime test.
//
// Exercises the UE Extended experiment on a WARP D3D12 device:
//   * bundled silverpalace profile: 95 compiled SM6 LUT-builder rules (84 PS +
//     11 CS), 3 resource upgrade rules, upstream metadata, 9 settings
//   * pure resource-upgrade checks: PSO RTV format remap (BGRA8/R10G10B10A2 ->
//     FP16), typeless/3D texture upgrades
//   * runtime armed at Initialize in Game HDR mode, resource hooks upgrade
//     BGRA8/R10G10B10A2 render targets (2D + 3D) to FP16
//   * UE swap-chain proxy API: FP16 proxy back buffer per index, GetBuffer
//     bypass, view remap, release
//   * synthetic test rules appended to the real profile:
//       - stream PS rule: CreatePipelineState stream inspection, RTV format
//         rewrite, replacement PSO, DrawInstanced redirect (pixel readback)
//       - CS rules: legacy CreateComputePipelineState hook and stream CS
//         subobject, Dispatch-time PSO swap (UAV readback), unmatched CS control
//   * diagnostics: gameHdrActive, capture counters, stream pipelines, fallbacks
//
// Not covered here (needs the real game): whether the installed Silver Palace
// shaders hash-match the upstream LUT builder rules and the actual GetBuffer
// hook on a DXGI swap chain (the proxy cache/API is exercised directly).
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <d3d12.h>
#include <dxgi1_4.h>
#include <d3dx12.h>
#include <d3dx12_pipeline_state_stream.h>

// Not <d3dcompiler.h>: MinGW's header pulls its own d3d12shader.h which
// collides with the vendored 3rdparty/directx headers. Declare the two
// compile flags used here instead (values from the Windows SDK).
#define CFX_D3DCOMPILE_ENABLE_STRICTNESS 0x00000800u
#define CFX_D3DCOMPILE_OPTIMIZATION_LEVEL1 0x00000000u

#include <MinHook.h>

#include <cmath>
#include <cstdint>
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
#include "profile.h"
#include "resource_upgrade.h"
#include "settings.h"
#include "shaders_hlsl.h"

namespace fs = std::filesystem;

namespace cfx {
Settings g_settings;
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
                          CFX_D3DCOMPILE_OPTIMIZATION_LEVEL1 | CFX_D3DCOMPILE_ENABLE_STRICTNESS, 0, out, &err);
    if (err) {
        if (FAILED(hr))
            std::printf("  compile error: %s\n", static_cast<const char*>(err->GetBufferPointer()));
        err->Release();
    }
    return SUCCEEDED(hr) && *out != nullptr;
}

bool WriteBytes(const fs::path& path, const void* data, size_t size)
{
    std::error_code ec;
    fs::create_directories(path.parent_path(), ec);
    std::ofstream f(path, std::ios::binary | std::ios::trunc);
    f.write(static_cast<const char*>(data), static_cast<std::streamsize>(size));
    return f.good();
}

bool ReadAllBytes(const fs::path& path, std::vector<uint8_t>* out)
{
    out->clear();
    std::ifstream f(path, std::ios::binary);
    if (!f)
        return false;
    f.seekg(0, std::ios::end);
    const std::streamoff n = f.tellg();
    if (n < 0)
        return false;
    f.seekg(0, std::ios::beg);
    out->resize(static_cast<size_t>(n));
    if (n > 0)
        f.read(reinterpret_cast<char*>(out->data()), n);
    return f.good();
}

float HalfToFloat(uint16_t h)
{
    const uint32_t sign = static_cast<uint32_t>(h & 0x8000u) << 16;
    uint32_t exp = (h >> 10) & 0x1Fu;
    uint32_t mant = h & 0x3FFu;
    uint32_t bits = 0;
    if (exp == 0) {
        if (mant == 0) {
            bits = sign;
        } else {
            exp = 127 - 15 + 1;
            while ((mant & 0x400u) == 0) {
                mant <<= 1;
                --exp;
            }
            mant &= 0x3FFu;
            bits = sign | (exp << 23) | (mant << 13);
        }
    } else if (exp == 31) {
        bits = sign | 0x7F800000u | (mant << 13);
    } else {
        bits = sign | ((exp + (127 - 15)) << 23) | (mant << 13);
    }
    float f = 0.0f;
    std::memcpy(&f, &bits, sizeof(f));
    return f;
}

void ExecAndWait(ID3D12GraphicsCommandList* list, ID3D12CommandQueue* queue, ID3D12Fence* fence, HANDLE ev,
                 UINT64* fenceValue)
{
    list->Close();
    ID3D12CommandList* lists[] = { list };
    queue->ExecuteCommandLists(1, lists);
    queue->Signal(fence, ++(*fenceValue));
    if (fence->GetCompletedValue() < *fenceValue) {
        fence->SetEventOnCompletion(*fenceValue, ev);
        WaitForSingleObject(ev, 10000);
    }
}

// Graphic pipeline state stream with the subobjects needed for a fullscreen
// pass. Mirrors what UE builds through ID3D12Device2::CreatePipelineState.
struct alignas(void*) GfxStream
{
    CD3DX12_PIPELINE_STATE_STREAM_ROOT_SIGNATURE RootSignature;
    CD3DX12_PIPELINE_STATE_STREAM_VS VS;
    CD3DX12_PIPELINE_STATE_STREAM_PS PS;
    CD3DX12_PIPELINE_STATE_STREAM_BLEND_DESC BlendState;
    CD3DX12_PIPELINE_STATE_STREAM_RASTERIZER RasterizerState;
    CD3DX12_PIPELINE_STATE_STREAM_DEPTH_STENCIL DepthStencilState;
    CD3DX12_PIPELINE_STATE_STREAM_PRIMITIVE_TOPOLOGY PrimitiveTopology;
    CD3DX12_PIPELINE_STATE_STREAM_RENDER_TARGET_FORMATS RTVFormats;
    CD3DX12_PIPELINE_STATE_STREAM_SAMPLE_DESC SampleDesc;
};

struct alignas(void*) ComputeStream
{
    CD3DX12_PIPELINE_STATE_STREAM_ROOT_SIGNATURE RootSignature;
    CD3DX12_PIPELINE_STATE_STREAM_CS CS;
};

D3D12_RESOURCE_DESC Tex2DDesc(DXGI_FORMAT fmt, UINT64 w, UINT64 h, D3D12_RESOURCE_FLAGS flags)
{
    D3D12_RESOURCE_DESC d = {};
    d.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    d.Width = w;
    d.Height = h;
    d.DepthOrArraySize = 1;
    d.MipLevels = 1;
    d.Format = fmt;
    d.SampleDesc.Count = 1;
    d.Layout = D3D12_TEXTURE_LAYOUT_UNKNOWN;
    d.Flags = flags;
    return d;
}

} // namespace

int main(int argc, char** argv)
{
    setvbuf(stdout, nullptr, _IONBF, 0);
    using namespace cfx;

    // ---- real bundled Silver Palace profile --------------------------------
    const fs::path src = argc > 1 ? fs::path(argv[1]) : fs::path("profiles/Profiles/silverpalace");
    profile::Profile srcProf;
    std::string err;
    const bool srcLoaded = profile::LoadProfileDir(src.u8string(), &srcProf, &err);
    std::printf("  source profile: %s (load=%d shaders=%zu rules=%zu err=%s)\n", src.u8string().c_str(),
                srcLoaded ? 1 : 0, srcProf.shaders.size(), srcProf.resourceRules.size(), err.c_str());
    const bool nte=argc>2 && std::string(argv[2])=="--nte";
    if (nte || (argc>2 && std::string(argv[2])=="--waves")) {
        if (!srcLoaded || !srcProf.UsesUeLut() || srcProf.id!=(nte?"ue_nte":"ue_waves") ||
            srcProf.shaders.size()!=(nte?94:6) || srcProf.resourceRules.size()!=1) return 1;
        Check("game path isolated",!profile::MatchesGameName(srcProf,srcProf.exeNames.at(0),{}));
        Check("profile replay policy", nte ? (srcProf.replayOptIn && srcProf.replayLut && srcProf.textureUpgrades && srcProf.replayHash=="84D27EB9") : (srcProf.replayGrid && srcProf.replayOptIn && srcProf.replayHash=="436CE001" && srcProf.replayLut && srcProf.textureUpgrades && srcProf.probePipelineLibrary));
        IDXGIFactory4* factory=nullptr;
        IDXGIAdapter* warp=nullptr;
        ID3D12Device* dev=nullptr;
        if(FAILED(CreateDXGIFactory1(IID_PPV_ARGS(&factory))) ||
           FAILED(factory->EnumWarpAdapter(IID_PPV_ARGS(&warp))) ||
           FAILED(D3D12CreateDevice(warp,D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(&dev)))) return 4;
        ID3DBlob* blob=nullptr;
        std::vector<uint8_t> vs,gs;
        if(!ReadAllBytes(src.parent_path().parent_path().parent_path()/"tools/waves_vs.cso",&vs)||
           !ReadAllBytes(src.parent_path().parent_path().parent_path()/"tools/waves_gs.cso",&gs))return 5;
        CD3DX12_DESCRIPTOR_RANGE ranges[4];
        CD3DX12_ROOT_PARAMETER params[4];
        ranges[0].Init(D3D12_DESCRIPTOR_RANGE_TYPE_CBV,13,0);
        ranges[1].Init(D3D12_DESCRIPTOR_RANGE_TYPE_SRV,32,0);
        ranges[2].Init(D3D12_DESCRIPTOR_RANGE_TYPE_SAMPLER,16,0);
        ranges[3].Init(D3D12_DESCRIPTOR_RANGE_TYPE_UAV,8,0);
        for(int i=0;i<4;++i)params[i].InitAsDescriptorTable(1,&ranges[i],D3D12_SHADER_VISIBILITY_ALL);
        CD3DX12_ROOT_SIGNATURE_DESC rd(4,params);
        ID3D12RootSignature* rs=nullptr;
        if(FAILED(D3D12SerializeRootSignature(&rd,D3D_ROOT_SIGNATURE_VERSION_1,&blob,nullptr)) ||
           FAILED(dev->CreateRootSignature(0,blob->GetBufferPointer(),blob->GetBufferSize(),IID_PPV_ARGS(&rs))))return 6;
        for(const auto& r:srcProf.shaders) {
            std::vector<uint8_t> data;
            if ((r.stage!="ps" && !(nte && r.stage=="cs")) || r.id.find("ue_lut_")!=0 || !r.enabled ||
                !ReadAllBytes(src/r.replacementFile,&data) || data.size()<32 || memcmp(data.data(),"DXBC",4)) return 1;
            if (r.stage=="cs") {
                D3D12_COMPUTE_PIPELINE_STATE_DESC cs{};
                cs.pRootSignature=rs;cs.CS={data.data(),data.size()};
                ID3D12PipelineState* obj=nullptr;
                if(FAILED(dev->CreateComputePipelineState(&cs,IID_PPV_ARGS(&obj)))){printf("Failed %s\n",r.id.c_str());return 8;}
                obj->Release(); continue;
            }
            D3D12_GRAPHICS_PIPELINE_STATE_DESC desc{};
            desc.pRootSignature=rs;
            desc.VS={vs.data(),vs.size()};
            desc.GS={gs.data(),gs.size()};
            desc.PS={data.data(),data.size()};
            desc.DepthStencilState=CD3DX12_DEPTH_STENCIL_DESC(D3D12_DEFAULT);desc.DepthStencilState.DepthEnable=FALSE;
            desc.SampleMask=UINT_MAX;desc.SampleDesc.Count=1;
            desc.PrimitiveTopologyType=D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
            desc.BlendState=CD3DX12_BLEND_DESC(D3D12_DEFAULT);
            desc.RasterizerState=CD3DX12_RASTERIZER_DESC(D3D12_DEFAULT);
            desc.NumRenderTargets=1;desc.RTVFormats[0]=DXGI_FORMAT_R10G10B10A2_UNORM;
            ID3D12PipelineState* obj=nullptr;
            if(FAILED(dev->CreateGraphicsPipelineState(&desc,IID_PPV_ARGS(&obj)))){printf("Failed %s\n",r.id.c_str());return 7;}
            obj->Release();
        }
        rs->Release();blob->Release();
        dev->Release();warp->Release();factory->Release();
        Check(nte?"94 UE SM6 pipelines":"six UE LUT pipelines without injected CBV",true);
        auto root=fs::current_path()/(nte?"nte_test_profiles":"waves_test_profiles");
        auto dir=root/"waves_fixture";
        fs::create_directories(dir);
        fs::copy(src/"shaders",dir/"shaders",fs::copy_options::recursive|fs::copy_options::overwrite_existing);
        srcProf.id="waves_fixture"; // bypass the production game path check only in this fixture
        srcProf.pathHints.clear(); srcProf.requireUePaks=false;
        srcProf.exeNames={"*.exe"};
        auto json=profile::ProfileToJson(srcProf);
        if(!WriteBytes(dir/"profile.json",json.data(),json.size())) return 1;
        SetEnvironmentVariableW(L"CFX_PROFILE_ROOT",root.wstring().c_str());
        gamehdr::SetBackendApi(2);
        gamehdr::Startup(2);
        Check("UE only",gamehdr::UeRequested(2) && !gamehdr::WuwaRequested(2));
        Settings s{}; s.enabled=true; s.hdrWorkMode=2;
        shaders::CBFormatFlags f{}; f.isTenBit=f.displayHdr=f.outputPq=f.colorSpaceKnown=true;
        auto sdr=f; sdr.displayHdr=sdr.outputPq=false;
        Check("SDR desktop",!gamehdr::DesiredOutputPq(s,sdr,true));
        auto cb=[&](){shaders::CB out{};shaders::FillCB(out,s,0,2560,1440,0,418,f,true);return out;};
        gamehdr::ResetProfileValues();
        auto a=cb();
        gamehdr::ReportRuntimeStats(1,1,0,nullptr);
        gamehdr::SetProfileValue("colorGradeExposure",0.5,false);
        gamehdr::SetProfileValue("colorGradeContrast",1.5,false);
        auto b=cb();
        Check("live grade", b.exposureGain<a.exposureGain && b.contrast>a.contrast);
        Check("PQ once", (b.flags&shaders::FLAG_SDR_IN_HDR) && (b.flags&shaders::FLAG_PQ) && b.hdrPeakNits<=418);
        for(int i=0;i<20;i++){
            gamehdr::ReportUeReplacementState(false);
            gamehdr::ReportUeReplacementState(true);
            auto c=cb();
            auto diag=gamehdr::Diagnostics();
            if(std::string(diag.activeMode)!="Game HDR" || diag.gameHdrActive ||
               c.exposureGain!=b.exposureGain || c.contrast!=b.contrast) return 2;
            gamehdr::ReportRuntimeStats(0,1,0,nullptr);
            if(!gamehdr::Diagnostics().gameHdrActive) return 3;
        }
        Check("20 reactivation cycles",true);
        gamehdr::Shutdown();
        std::printf("RESULT: %s\n",g_fail?"FAIL":"PASS");
        return g_fail?1:0;
    }
    Check("source-profile-load",
          srcLoaded && srcProf.error.empty() && srcProf.id == "silverpalace" && srcProf.shaders.size() == 95 &&
              srcProf.resourceRules.size() == 1 && srcProf.resourceRules[0].dimension == 3 &&
              srcProf.resourceRules[0].width == 32 && srcProf.resourceRules[0].height == 32 &&
              !srcProf.resourceRules[0].ignoreSize && !srcProf.verified && !srcProf.handlesToneMap &&
              srcProf.requiresPqOutput && profile::HasUsableShader(srcProf));
    Check("ue-version-filter",uehdr::MatchesVersion("5.4.1","5.4") && uehdr::MatchesVersion("4.27","4")
        && !uehdr::MatchesVersion("5.40","5.4") && !uehdr::MatchesVersion("5.4.2","5.4.1")
        && !uehdr::MatchesVersion("5..1","5") && !uehdr::MatchesVersion("6.0",""));
    int csoOk = 0, csoBad = 0;
    for (const auto& sr : srcProf.shaders) {
        std::vector<uint8_t> bytes;
        if (ReadAllBytes(src / sr.replacementFile, &bytes) && bytes.size() > 32 && std::memcmp(bytes.data(), "DXBC", 4) == 0)
            ++csoOk;
        else
            ++csoBad;
    }
    Check("source-shaders-dxbc", csoOk == 95 && csoBad == 0);
    bool localLutRule = false;
    for (const auto& sr : srcProf.shaders)
        if (sr.hash == "crc32:24132875" && sr.stage == "ps" && sr.replacementFile == "shaders/24132875.cso" &&
            sr.enabled)
            localLutRule = true;
    Check("source-profile-silverpalace-lut-rule", localLutRule);
    if (!srcLoaded) {
        std::printf("RESULT: FAIL\n");
        return 1;
    }

    // ---- synthetic test shaders --------------------------------------------
    const char* vsSrc =
        "struct VSOut { float4 pos : SV_POSITION; };\n"
        "VSOut main(uint id : SV_VertexID) {\n"
        "  VSOut o;\n"
        "  float2 p = float2((id << 1) & 2, id & 2);\n"
        "  o.pos = float4(p * float2(2.0, -2.0) + float2(-1.0, 1.0), 0.0, 1.0);\n"
        "  return o;\n"
        "}\n";
    const char* psOrigSrc =
        "float4 main(float4 pos : SV_POSITION) : SV_Target { return float4(0.25, 0.25, 0.25, 1.0); }\n";
    const char* psReplSrc =
        "float4 main(float4 pos : SV_POSITION) : SV_Target { return float4(0.75, 0.75, 0.75, 1.0); }\n";
    const char* csOrigSrc =
        "RWByteAddressBuffer o : register(u0);\n"
        "[numthreads(1,1,1)] void main() { o.Store(0, 1u); }\n";
    const char* csReplSrc =
        "RWByteAddressBuffer o : register(u0);\n"
        "[numthreads(1,1,1)] void main() { o.Store(0, 7u); }\n";
    const char* csOtherSrc =
        "RWByteAddressBuffer o : register(u0);\n"
        "[numthreads(1,1,1)] void main() { o.Store(4, 3u); }\n";

    ID3DBlob* vsBlob = nullptr;
    ID3DBlob* psOrig = nullptr;
    ID3DBlob* psRepl = nullptr;
    ID3DBlob* csOrig = nullptr;
    ID3DBlob* csRepl = nullptr;
    ID3DBlob* csOther = nullptr;
    const bool compiled = CompileShader(vsSrc, "main", "vs_5_0", &vsBlob) &&
                          CompileShader(psOrigSrc, "main", "ps_5_0", &psOrig) &&
                          CompileShader(psReplSrc, "main", "ps_5_0", &psRepl) &&
                          CompileShader(csOrigSrc, "main", "cs_5_0", &csOrig) &&
                          CompileShader(csReplSrc, "main", "cs_5_0", &csRepl) &&
                          CompileShader(csOtherSrc, "main", "cs_5_0", &csOther);
    Check("test-shaders-compile", compiled);
    if (!compiled) {
        std::printf("RESULT: FAIL\n");
        return 1;
    }

    // ---- temp profile root: real profile + two synthetic rules -------------
    const fs::path root = fs::current_path() / "ue_extended_profiles";
    const fs::path pdir = root / "silverpalace";
    {
        std::error_code ec;
        fs::remove_all(root, ec);
        fs::create_directories(root, ec);
        fs::copy(src, pdir, fs::copy_options::recursive, ec);
        if (ec)
            std::printf("  copy error: %s\n", ec.message().c_str());
    }
    profile::Profile p = srcProf;
    p.exeNames = { "*.exe" };
    p.dir = pdir.u8string();
    auto addRule = [&](const char* id, const char* stage, ID3DBlob* orig, ID3DBlob* repl) -> bool {
        char hash[32] = {};
        std::snprintf(hash, sizeof(hash), "crc32:%08X",
                      gamehdr::dx12::HashCrc32(orig->GetBufferPointer(), orig->GetBufferSize()));
        profile::ShaderRule r;
        r.id = id;
        r.stage = stage;
        r.hash = hash;
        r.replacementFile = std::string("shaders/") + id + ".cso";
        r.replacementEntry = "main";
        r.paramsRegister = -1;
        r.paramsSpace = 0;
        r.status = "converted";
        r.enabled = true;
        p.shaders.push_back(r);
        return WriteBytes(pdir / r.replacementFile, repl->GetBufferPointer(), repl->GetBufferSize());
    };
    const bool rulesWritten = addRule("test_ps_replace", "ps", psOrig, psRepl) &&
                              addRule("test_cs_replace", "cs", csOrig, csRepl);
    {
        const std::string j = profile::ProfileToJson(p);
        Check("temp-profile-written", rulesWritten && WriteBytes(pdir / "profile.json", j.data(), j.size()));
    }
    {
        profile::Profile reload;
        std::string rerr;
        const bool ok = profile::LoadProfileDir(pdir.u8string(), &reload, &rerr);
        int ps = 0, cs = 0, testOk = 0;
        for (const auto& sr : reload.shaders) {
            if (sr.stage == "ps")
                ++ps;
            else if (sr.stage == "cs")
                ++cs;
            if (sr.id == "test_ps_replace" && sr.stage == "ps" && sr.enabled && sr.status == "converted" &&
                sr.hash.rfind("crc32:", 0) == 0)
                ++testOk;
            if (sr.id == "test_cs_replace" && sr.stage == "cs" && sr.enabled && sr.status == "converted" &&
                sr.hash.rfind("crc32:", 0) == 0)
                ++testOk;
        }
        const profile::SettingDef* cdef = profile::FindSetting(reload, "colorGradeContrast");
        const profile::SettingDef* sdef = profile::FindSetting(reload, "colorGradeSaturation");
        Check("temp-profile-reload", ok && reload.error.empty() && reload.shaders.size() == 97 && ps == 85 &&
                                         cs == 12 && testOk == 2 && reload.resourceRules.size() == 1 &&
                                         reload.resourceRules[0].dimension == 3);
        Check("temp-profile-grade-range",
              cdef && sdef && Near(cdef->defaultValue, 1.0, 1e-9) && Near(cdef->minValue, 0.0, 1e-9) &&
                  Near(cdef->maxValue, 2.0, 1e-9) && Near(cdef->parseScale, 1.0, 1e-9) && cdef->step <= 0.01 + 1e-9 &&
                  Near(sdef->defaultValue, 1.0, 1e-9) && Near(sdef->maxValue, 2.0, 1e-9) &&
                  Near(sdef->parseScale, 1.0, 1e-9));
    }

    // Older beta.5 settings.json used the upstream 0..100 scale for Contrast,
    // Saturation, Highlights and Shadows; the runtime migrates them on load.
    {
        const char* legacySettings =
            "{\n  \"schema\": 1,\n  \"profile\": \"silverpalace\",\n  \"values\": {\n"
            "    \"toneMapType\": 3.0,\n    \"toneMapPeakNits\": 1000.0,\n    \"toneMapGameNits\": 203.0,\n"
            "    \"toneMapHueCorrection\": 100.0,\n    \"colorGradeExposure\": 1.0,\n"
            "    \"colorGradeContrast\": 50.0,\n    \"colorGradeSaturation\": 30.0,\n"
            "    \"colorGradeHighlights\": 100.0,\n    \"colorGradeShadows\": 50.0\n  }\n}\n";
        Check("legacy-settings-written", WriteBytes(pdir / "settings.json", legacySettings, std::strlen(legacySettings)));
    }

    // ---- pure resource_upgrade checks (profile rules: 3D LUT only) ---------
    {
        resource_upgrade::RuleSet rs;
        rs.rules = p.resourceRules;
        rs.enabled = true;
        resource_upgrade::SetActiveRules(rs);
        // The 3D LUT rule never rewrites PSO RTV formats (2D RTV families keep
        // their formats so the engine's render targets stay valid).
        Check("rtv-remap-3d-rule-skipped",
              resource_upgrade::RemapPsoRtvFormat(DXGI_FORMAT_R10G10B10A2_UNORM) == DXGI_FORMAT_R10G10B10A2_UNORM &&
                  resource_upgrade::RemapPsoRtvFormat(DXGI_FORMAT_B8G8R8A8_UNORM) == DXGI_FORMAT_B8G8R8A8_UNORM &&
                  resource_upgrade::RemapPsoRtvFormat(DXGI_FORMAT_R16G16B16A16_FLOAT) == DXGI_FORMAT_R16G16B16A16_FLOAT);
        D3D12_RESOURCE_DESC out = {};
        D3D12_CLEAR_VALUE clr = {}, outClr = {};
        bool hasClr = false;
        DXGI_FORMAT oldF = DXGI_FORMAT_UNKNOWN, newF = DXGI_FORMAT_UNKNOWN;
        D3D12_RESOURCE_DESC lut3d = {};
        lut3d.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE3D;
        lut3d.Width = 32;
        lut3d.Height = 32;
        lut3d.DepthOrArraySize = 32;
        lut3d.MipLevels = 1;
        lut3d.Format = DXGI_FORMAT_R10G10B10A2_UNORM;
        lut3d.SampleDesc.Count = 1;
        lut3d.Layout = D3D12_TEXTURE_LAYOUT_UNKNOWN;
        lut3d.Flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
        Check("transform-r10-3d-lut",
              resource_upgrade::TransformResourceDesc(rs, &lut3d, nullptr, &out, &outClr, &hasClr, &oldF, &newF) &&
                  out.Format == DXGI_FORMAT_R16G16B16A16_FLOAT &&
                  out.Dimension == D3D12_RESOURCE_DIMENSION_TEXTURE3D && out.DepthOrArraySize == 32 &&
                  oldF == DXGI_FORMAT_R10G10B10A2_UNORM && newF == DXGI_FORMAT_R16G16B16A16_FLOAT);
        D3D12_RESOURCE_DESC lutSmall = lut3d;
        lutSmall.DepthOrArraySize = 16;
        Check("transform-r10-32x32x16-unchanged",
              !resource_upgrade::TransformResourceDesc(rs, &lutSmall, nullptr, &out, &outClr, &hasClr));
        lutSmall.Width = 16;
        lutSmall.Height = 16;
        lutSmall.DepthOrArraySize = 16;
        Check("transform-r10-3d-other-size-unchanged",
              !resource_upgrade::TransformResourceDesc(rs, &lutSmall, nullptr, &out, &outClr, &hasClr));
        D3D12_RESOURCE_DESC r10rt =
            Tex2DDesc(DXGI_FORMAT_R10G10B10A2_UNORM, 2560, 1440, D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET);
        Check("transform-r10-2d-rt-unchanged",
              !resource_upgrade::TransformResourceDesc(rs, &r10rt, nullptr, &out, &outClr, &hasClr));
        D3D12_RESOURCE_DESC bgraTypeless =
            Tex2DDesc(DXGI_FORMAT_B8G8R8A8_TYPELESS, 256, 256, D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET);
        D3D12_RESOURCE_DESC bgraSrv = Tex2DDesc(DXGI_FORMAT_B8G8R8A8_UNORM, 256, 256, D3D12_RESOURCE_FLAG_NONE);
        Check("transform-bgra8-unchanged",
              !resource_upgrade::TransformResourceDesc(rs, &bgraTypeless, &clr, &out, &outClr, &hasClr) &&
                  !resource_upgrade::TransformResourceDesc(rs, &bgraSrv, nullptr, &out, &outClr, &hasClr));
        // Synthetic 2D family rules still exercise the PSO RTV remap helper
        // (used by opt-in / future resource-view-cloning upgrades).
        resource_upgrade::RuleSet rs2d;
        profile::ResourceUpgradeRule rT, rU, rR;
        rT.oldFormat = "B8G8R8A8_TYPELESS";
        rT.newFormat = "R16G16B16A16_FLOAT";
        rT.matchRenderTarget = true;
        rT.ignoreSize = true;
        rU.oldFormat = "B8G8R8A8_UNORM";
        rU.newFormat = "R16G16B16A16_FLOAT";
        rU.matchRenderTarget = true;
        rU.ignoreSize = true;
        rR.oldFormat = "R10G10B10A2_UNORM";
        rR.newFormat = "R16G16B16A16_FLOAT";
        rR.matchRenderTarget = true;
        rR.ignoreSize = true;
        rs2d.rules = { rT, rU, rR };
        rs2d.enabled = true;
        resource_upgrade::SetActiveRules(rs2d);
        Check("rtv-remap-2d-family",
              resource_upgrade::RemapPsoRtvFormat(DXGI_FORMAT_B8G8R8A8_UNORM) == DXGI_FORMAT_R16G16B16A16_FLOAT &&
                  resource_upgrade::RemapPsoRtvFormat(DXGI_FORMAT_B8G8R8A8_TYPELESS) ==
                      DXGI_FORMAT_R16G16B16A16_FLOAT &&
                  resource_upgrade::RemapPsoRtvFormat(DXGI_FORMAT_R10G10B10A2_UNORM) ==
                      DXGI_FORMAT_R16G16B16A16_FLOAT &&
                  resource_upgrade::RemapPsoRtvFormat(DXGI_FORMAT_R8G8B8A8_UNORM) == DXGI_FORMAT_R8G8B8A8_UNORM &&
                  resource_upgrade::RemapPsoRtvFormat(DXGI_FORMAT_R16G16B16A16_FLOAT) ==
                      DXGI_FORMAT_R16G16B16A16_FLOAT);
        resource_upgrade::SetActiveRules(resource_upgrade::RuleSet{});
    }

    // ---- activate the Silver Palace profile (Auto requested) --------------
    SetEnvironmentVariableW(L"CFX_PROFILE_ROOT", root.wstring().c_str());
    gamehdr::dx12::Shutdown();
    gamehdr::Shutdown();
    gamehdr::SetBackendApi(2);
    gamehdr::RefreshModuleConflicts();
    gamehdr::Startup(0); // Auto (the default): Silver Palace resolves to Game HDR
    const profile::Profile* active = gamehdr::ActiveProfile();
    std::printf("  active profile: %s (shaders=%zu)\n", active ? active->id.c_str() : "(none)",
                active ? active->shaders.size() : 0);
    Check("active-profile-detected", active && active->id == "silverpalace" && !active->verified &&
                                         active->shaders.size() == 97);
    if (!active) {
        std::printf("RESULT: FAIL\n");
        return 1;
    }
    Check("ue-mode-request", gamehdr::UeRequested(0) && gamehdr::UeRequested(2) && !gamehdr::UeRequested(1) &&
                                 !gamehdr::UeRequested(3));
    {
        const auto& vals = gamehdr::ProfileValues();
        auto get = [&](const char* k) {
            auto it = vals.find(k);
            return it != vals.end() ? it->second : -999.0;
        };
        std::printf("  migrated legacy settings: contrast=%.3f saturation=%.3f highlights=%.3f shadows=%.3f\n",
                    get("colorGradeContrast"), get("colorGradeSaturation"), get("colorGradeHighlights"),
                    get("colorGradeShadows"));
        // 0..100 legacy values scale by 0.02: 50 -> 1.0 (neutral), 30 -> 0.6,
        // 100 -> 2.0. Values already in 0..2 (e.g. 1 -> 1) stay as they are.
        Check("legacy-settings-migrated",
              Near(get("colorGradeContrast"), 1.0, 1e-6) && Near(get("colorGradeSaturation"), 0.6, 1e-6) &&
                  Near(get("colorGradeHighlights"), 2.0, 1e-6) && Near(get("colorGradeShadows"), 1.0, 1e-6));
        gamehdr::SetProfileValue("colorGradeContrast",1.25,false);
        Check("snapshot-pinned-before-refresh",Near(get("colorGradeContrast"),1.0,1e-6));
        Check("snapshot-visible-on-refresh",Near(gamehdr::ProfileValues().at("colorGradeContrast"),1.25,1e-6));
        gamehdr::ResetProfileValues();
        const auto& resetVals = gamehdr::ProfileValues();
        auto getReset = [&](const char* k) {
            auto it = resetVals.find(k);
            return it != resetVals.end() ? it->second : -999.0;
        };
        Check("profile-reset-defaults",
              Near(getReset("colorGradeContrast"), 1.0, 1e-6) && Near(getReset("colorGradeSaturation"), 1.0, 1e-6) &&
                  Near(getReset("colorGradeHighlights"), 1.0, 1e-6) && Near(getReset("colorGradeShadows"), 1.0, 1e-6));
    }

    // ---- WARP device -------------------------------------------------------
    IDXGIFactory4* factory = nullptr;
    IDXGIAdapter* adapter = nullptr;
    ID3D12Device* device = nullptr;
    HRESULT hr = CreateDXGIFactory1(IID_PPV_ARGS(&factory));
    if (SUCCEEDED(hr) && factory) {
        if (argc > 2 && std::string(argv[2]) == "--hardware") {
            if (FAILED(factory->EnumAdapters(0,&adapter)) || !adapter) return 1;
            DXGI_ADAPTER_DESC gpu{};
            if (FAILED(adapter->GetDesc(&gpu)) || gpu.VendorId == 0x1414) return 1;
            std::printf("GPU: %ls\n",gpu.Description);
        } else if (FAILED(factory->EnumWarpAdapter(IID_PPV_ARGS(&adapter))) || !adapter)
            return 1;
        hr = D3D12CreateDevice(adapter, D3D_FEATURE_LEVEL_11_0, IID_PPV_ARGS(&device));
    }
    Check("d3d12-device", SUCCEEDED(hr) && device != nullptr);
    if (!device) {
        std::printf("RESULT: FAIL\n");
        return 1;
    }
    D3D12_QUERY_HEAP_DESC qh{};
    qh.Type = D3D12_QUERY_HEAP_TYPE_TIMESTAMP;
    qh.Count = 5;
    ID3D12QueryHeap* heap = nullptr;
    Check("gpu-timestamp-query-iid", SUCCEEDED(device->CreateQueryHeap(&qh,IID_PPV_ARGS(&heap))) && heap);
    if (heap) heap->Release();
    if (MH_Initialize() != MH_OK) {
        std::printf("MinHook init failed\n");
        return 1;
    }

    ID3D12CommandAllocator* alloc = nullptr;
    ID3D12GraphicsCommandList* list = nullptr;
    ID3D12CommandQueue* queue = nullptr;
    ID3D12Fence* fence = nullptr;
    HANDLE fenceEvent = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    D3D12_COMMAND_QUEUE_DESC qd = {};
    qd.Type = D3D12_COMMAND_LIST_TYPE_DIRECT;
    const bool setupOk =
        SUCCEEDED(device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&alloc))) &&
        SUCCEEDED(device->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, alloc, nullptr, IID_PPV_ARGS(&list))) &&
        SUCCEEDED(device->CreateCommandQueue(&qd, IID_PPV_ARGS(&queue))) &&
        SUCCEEDED(device->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&fence)));
    Check("command-setup", setupOk && fenceEvent != nullptr);
    if (!setupOk)
        return 1;
    UINT64 fenceValue = 0;

    // ---- initialize UE Extended runtime ------------------------------------
    Settings settings;
    // Auto (default in a fresh ini): resolves to Game HDR for Silver Palace
    // and must arm the UE Extended runtime at startup with no manual ini edit.
    settings.hdrWorkMode = 0;
    cfx::settings::Load();
    if (argc > 2 && std::string(argv[2]) == "--trace") {
        gamehdr::Shutdown();
        cfx::settings::SetInt("UeTraceLut",1);
        const bool initialized = gamehdr::dx12::Initialize(device,settings);
        cfx::settings::SetInt("UeTraceLut",0);
        if (!initialized) return 1;
        gamehdr::dx12::OnFrame(settings,{});
        Check("trace-no-profile", !gamehdr::ActiveProfile() && !resource_upgrade::IsActive());
        ID3DBlob* code=nullptr;
        if (!CompileShader("[numthreads(1,1,1)] void main() {}", "main","cs_5_0",&code)) return 1;
        D3D12_ROOT_SIGNATURE_DESC rd{};
        ID3DBlob* blob=nullptr;
        if (FAILED(D3D12SerializeRootSignature(&rd,D3D_ROOT_SIGNATURE_VERSION_1,&blob,nullptr))) return 1;
        ID3D12RootSignature* rs=nullptr;
        if (FAILED(device->CreateRootSignature(0,blob->GetBufferPointer(),blob->GetBufferSize(),IID_PPV_ARGS(&rs)))) return 1;
        D3D12_COMPUTE_PIPELINE_STATE_DESC cd{};
        cd.pRootSignature=rs;
        cd.CS={code->GetBufferPointer(),code->GetBufferSize()};
        ID3D12PipelineState* state=nullptr;
        if (FAILED(device->CreateComputePipelineState(&cd,IID_PPV_ARGS(&state)))) return 1;
        const auto dir=fs::current_path()/"CameraFilters_uetrace";
        const auto file=dir/"dispatch.txt";
        auto previous=fs::exists(file)?fs::file_size(file):0;
        list->SetComputeRootSignature(rs);
        list->SetPipelineState(state);
        list->Dispatch(8,8,8);
        Check("trace-command-close",SUCCEEDED(list->Close()));
        Check("trace-only-dispatch",fs::exists(file)&&fs::file_size(file)>previous);
        Check("trace-no-code",!fs::exists(dir/"index.txt")&&!fs::exists(dir/"ps_all.bin"));
        gamehdr::dx12::Shutdown();
        std::printf("RESULT: %s\n", g_fail ? "FAIL":"PASS");
        return g_fail ? 1:0;
    }
    cfx::settings::SetInt("UeDump", 1); // dump diagnostics are opt-in; enable for this test
    const bool initOk = gamehdr::dx12::Initialize(device, settings);
    Check("runtime-initialize", initOk && gamehdr::dx12::HooksInstalled());
    if (!initOk) {
        std::printf("RESULT: FAIL\n");
        return 1;
    }
    depth::InstallD3D12(device);
    Check("ue-armed-at-init",
          gamehdr::dx12::ReplacementEnabled() && gamehdr::dx12::ResourceUpgradeActive() &&
              gamehdr::dx12::ProxyActive() && gamehdr::UeRequested(0));
    {
        const gamehdr::HdrDiagnostics d = gamehdr::Diagnostics();
        Check("diag-rule-counts", d.shaderRulesTotal == 97 && d.shaderRulesUsable == 97 &&
                                      d.resourceUpgradeActive && !d.settingsOnlyDesign);
    }

    // ---- resource upgrades through the real creation hooks -----------------
    // Only the 32^3 R10G10B10A2 3D LUT volume may be upgraded. 2D BGRA8/R10
    // render targets stay untouched: UE mixes upgraded and non-upgraded targets
    // in copy commands / PSO RTV formats (which crashed the game in beta.6).
    D3D12_HEAP_PROPERTIES defaultHeap = {};
    defaultHeap.Type = D3D12_HEAP_TYPE_DEFAULT;
    auto createAndGet = [&](const D3D12_RESOURCE_DESC& desc, D3D12_RESOURCE_STATES st, ID3D12Resource** outRes,
                            D3D12_RESOURCE_DESC* outDesc) -> HRESULT {
        *outRes = nullptr;
        std::memset(outDesc, 0, sizeof(*outDesc));
        const HRESULT h = device->CreateCommittedResource(&defaultHeap, D3D12_HEAP_FLAG_NONE, &desc, st, nullptr,
                                                          IID_PPV_ARGS(outRes));
        if (*outRes)
            (*outRes)->GetDesc(outDesc);
        return h;
    };

    D3D12_RESOURCE_DESC rtDesc =
        Tex2DDesc(DXGI_FORMAT_B8G8R8A8_TYPELESS, 256, 256, D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET);
    ID3D12Resource* bgraTypelessRes = nullptr;
    D3D12_RESOURCE_DESC got = {};
    hr = createAndGet(rtDesc, D3D12_RESOURCE_STATE_RENDER_TARGET, &bgraTypelessRes, &got);
    Check("hook-keeps-bgra8-typeless-rt",
          SUCCEEDED(hr) && bgraTypelessRes && got.Format == DXGI_FORMAT_B8G8R8A8_TYPELESS);

    D3D12_RESOURCE_DESC lutDesc = {};
    lutDesc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE3D;
    lutDesc.Width = 32;
    lutDesc.Height = 32;
    lutDesc.DepthOrArraySize = 32;
    lutDesc.MipLevels = 1;
    lutDesc.Format = DXGI_FORMAT_R10G10B10A2_UNORM;
    lutDesc.SampleDesc.Count = 1;
    lutDesc.Layout = D3D12_TEXTURE_LAYOUT_UNKNOWN;
    lutDesc.Flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
    ID3D12Resource* upLut3d = nullptr;
    D3D12_RESOURCE_DESC got3 = {};
    hr = createAndGet(lutDesc, D3D12_RESOURCE_STATE_COMMON, &upLut3d, &got3);
    Check("hook-upgrades-r10-3d-lut",
          SUCCEEDED(hr) && upLut3d && got3.Format == DXGI_FORMAT_R16G16B16A16_FLOAT &&
              got3.Dimension == D3D12_RESOURCE_DIMENSION_TEXTURE3D && got3.DepthOrArraySize == 32 &&
              got3.Width == 32 && got3.Height == 32);

    D3D12_RESOURCE_DESC lutSmallDesc = lutDesc;
    lutSmallDesc.Width = 16;
    lutSmallDesc.Height = 16;
    lutSmallDesc.DepthOrArraySize = 16;
    ID3D12Resource* smallLut = nullptr;
    D3D12_RESOURCE_DESC gotSmall = {};
    hr = createAndGet(lutSmallDesc, D3D12_RESOURCE_STATE_COMMON, &smallLut, &gotSmall);
    Check("hook-keeps-other-3d-r10", SUCCEEDED(hr) && smallLut && gotSmall.Format == DXGI_FORMAT_R10G10B10A2_UNORM);

    D3D12_RESOURCE_DESC r10rtDesc =
        Tex2DDesc(DXGI_FORMAT_R10G10B10A2_UNORM, 2560, 1440, D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET);
    ID3D12Resource* r10rt = nullptr;
    D3D12_RESOURCE_DESC gotR10 = {};
    hr = createAndGet(r10rtDesc, D3D12_RESOURCE_STATE_RENDER_TARGET, &r10rt, &gotR10);
    Check("hook-keeps-r10-2d-rt", SUCCEEDED(hr) && r10rt && gotR10.Format == DXGI_FORMAT_R10G10B10A2_UNORM);

    D3D12_RESOURCE_DESC bgraDesc =
        Tex2DDesc(DXGI_FORMAT_B8G8R8A8_UNORM, 64, 64, D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET);
    ID3D12Resource* upBgra = nullptr;
    D3D12_RESOURCE_DESC got2 = {};
    hr = createAndGet(bgraDesc, D3D12_RESOURCE_STATE_RENDER_TARGET, &upBgra, &got2);
    Check("hook-keeps-bgra8-rt", SUCCEEDED(hr) && upBgra && got2.Format == DXGI_FORMAT_B8G8R8A8_UNORM);

    // Non-render-target BGRA8 stays untouched.
    D3D12_RESOURCE_DESC plainDesc = Tex2DDesc(DXGI_FORMAT_B8G8R8A8_UNORM, 32, 24, D3D12_RESOURCE_FLAG_NONE);
    ID3D12Resource* plainBgra = nullptr;
    D3D12_RESOURCE_DESC gotPlain = {};
    hr = createAndGet(plainDesc, D3D12_RESOURCE_STATE_COMMON, &plainBgra, &gotPlain);
    Check("hook-keeps-non-rt-bgra8", SUCCEEDED(hr) && plainBgra && gotPlain.Format == DXGI_FORMAT_B8G8R8A8_UNORM);

    // RTV descriptor heap for the remap / draw tests.
    D3D12_DESCRIPTOR_HEAP_DESC rtvHeapDesc = {};
    rtvHeapDesc.NumDescriptors = 4;
    rtvHeapDesc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
    ID3D12DescriptorHeap* rtvHeap = nullptr;
    hr = device->CreateDescriptorHeap(&rtvHeapDesc, IID_PPV_ARGS(&rtvHeap));
    D3D12_CPU_DESCRIPTOR_HANDLE rtvBase = {};
    if (rtvHeap)
        rtvHeap->GetCPUDescriptorHandleForHeapStart(&rtvBase);
    Check("rtv-heap", SUCCEEDED(hr) && rtvHeap != nullptr);

    // 3D view remap of the upgraded LUT volume: a null-desc UAV must become a
    // TEXTURE3D UAV in the new FP16 format (this is how the LUT builder CS
    // writes the LUT; 3D RTVs are not used by the game).
    {
        D3D12_DESCRIPTOR_HEAP_DESC lutUavHeapDesc = {};
        lutUavHeapDesc.NumDescriptors = 1;
        lutUavHeapDesc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
        lutUavHeapDesc.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_NONE;
        ID3D12DescriptorHeap* lutUavHeap = nullptr;
        if (SUCCEEDED(device->CreateDescriptorHeap(&lutUavHeapDesc, IID_PPV_ARGS(&lutUavHeap))) && lutUavHeap &&
            upLut3d) {
            D3D12_CPU_DESCRIPTOR_HANDLE cpu = {};
            lutUavHeap->GetCPUDescriptorHandleForHeapStart(&cpu);
            device->CreateUnorderedAccessView(upLut3d, nullptr, nullptr, cpu);
            lutUavHeap->Release();
        }
        D3D12_UNORDERED_ACCESS_VIEW_DESC uavIn = {};
        uavIn.Format = DXGI_FORMAT_R10G10B10A2_UNORM;
        uavIn.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE3D;
        uavIn.Texture3D.MipSlice = 0;
        uavIn.Texture3D.FirstWSlice = 0;
        uavIn.Texture3D.WSize = static_cast<UINT>(-1);
        D3D12_UNORDERED_ACCESS_VIEW_DESC uavTmp = {};
        const D3D12_UNORDERED_ACCESS_VIEW_DESC* uavOut = nullptr;
        Check("lut-uav-remap-3d",
              upLut3d && resource_upgrade::RemapUavDesc(upLut3d, &uavIn, &uavTmp, &uavOut) && uavOut &&
                  uavOut->Format == DXGI_FORMAT_R16G16B16A16_FLOAT &&
                  uavOut->ViewDimension == D3D12_UAV_DIMENSION_TEXTURE3D);
    }

    // ---- UE swap-chain proxy API -------------------------------------------
    {
        int dummy = 0;
        IDXGISwapChain* fakeSc = reinterpret_cast<IDXGISwapChain*>(&dummy);
        Check("proxy-inactive-without-buffers",
              !gamehdr::dx12::HasSwapChainProxy(fakeSc) &&
                  gamehdr::dx12::GetProxyBackBuffer(fakeSc, 0) == nullptr);
        ID3D12Resource* proxy0 =
            gamehdr::dx12::AcquireProxyBackBuffer(fakeSc, 0, 64, 64, DXGI_FORMAT_B8G8R8A8_UNORM);
        D3D12_RESOURCE_DESC pd = {};
        if (proxy0)
            proxy0->GetDesc(&pd);
        // beta.7: the proxy keeps the real back-buffer format (no format
        // surgery), so the game's views/PSOs/copies stay valid.
        Check("proxy-create-same-format",
              proxy0 && pd.Format == DXGI_FORMAT_B8G8R8A8_UNORM && pd.Width == 64 && pd.Height == 64 &&
                  (pd.Flags & D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET) && gamehdr::dx12::HasSwapChainProxy(fakeSc));
        ID3D12Resource* same0 = gamehdr::dx12::GetProxyBackBuffer(fakeSc, 0);
        Check("proxy-cached", same0 == proxy0 && gamehdr::dx12::AcquireProxyBackBuffer(fakeSc, 0, 64, 64,
                                                                                       DXGI_FORMAT_B8G8R8A8_UNORM) ==
                                                           proxy0);
        if (same0)
            same0->Release();
        D3D12_RENDER_TARGET_VIEW_DESC rtvIn = {};
        rtvIn.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
        rtvIn.ViewDimension = D3D12_RTV_DIMENSION_TEXTURE2D;
        D3D12_RENDER_TARGET_VIEW_DESC rtvTmp = {};
        const D3D12_RENDER_TARGET_VIEW_DESC* rtvOut = nullptr;
        Check("proxy-view-not-remapped",
              proxy0 && !resource_upgrade::RemapRtvDesc(proxy0, &rtvIn, &rtvTmp, &rtvOut) && rtvOut == nullptr);
        if (proxy0) {
            const D3D12_CPU_DESCRIPTOR_HANDLE h = rtvBase;
            device->CreateRenderTargetView(proxy0, nullptr, h);
        }
        // TryProxyGetBuffer mirrors the GetBuffer hook: real buffer desc drives
        // the proxy dimensions; the bypass flag passes the real buffer through.
        ID3D12Resource* p1 = gamehdr::dx12::TryProxyGetBuffer(fakeSc, 1, plainBgra);
        D3D12_RESOURCE_DESC pd1 = {};
        if (p1)
            p1->GetDesc(&pd1);
        ID3D12Resource* tmp1 = gamehdr::dx12::GetProxyBackBuffer(fakeSc, 1);
        Check("proxy-getbuffer-try",
              p1 && pd1.Format == DXGI_FORMAT_B8G8R8A8_UNORM && pd1.Width == 32 && pd1.Height == 24 &&
                  pd1.Flags == gotPlain.Flags && tmp1 == p1);
        if (tmp1)
            tmp1->Release();
        gamehdr::dx12::SetGetBufferBypass(true);
        const bool bypassOn = gamehdr::dx12::GetBufferBypass();
        const bool bypassNoop = gamehdr::dx12::TryProxyGetBuffer(fakeSc, 2, plainBgra) == nullptr &&
                                gamehdr::dx12::GetProxyBackBuffer(fakeSc, 2) == nullptr;
        gamehdr::dx12::SetGetBufferBypass(false);
        Check("proxy-bypass", bypassOn && bypassNoop && !gamehdr::dx12::GetBufferBypass());
        // Switching the work mode or turning the master filter off while the
        // game holds a proxy must keep the proxy transport alive (so the
        // present pass never reads a stale buffer -> frozen picture), while
        // the UE replacement / resource upgrades disarm.
        settings.enabled = true;
        settings.hdrWorkMode = 1;
        gamehdr::dx12::OnFrame(settings, {});
        const bool stickyUniversal = !gamehdr::dx12::ReplacementEnabled() &&
                                     !gamehdr::dx12::ResourceUpgradeActive() &&
                                     gamehdr::dx12::ProxyActive() &&
                                     gamehdr::dx12::TryProxyGetBuffer(fakeSc, 1, plainBgra) == p1;
        settings.hdrWorkMode = 0;
        gamehdr::dx12::OnFrame(settings, {});
        const bool rearmed = gamehdr::dx12::ReplacementEnabled() &&
                             gamehdr::dx12::ResourceUpgradeActive() &&
                             gamehdr::dx12::ProxyActive();
        settings.enabled = false;
        gamehdr::dx12::OnFrame(settings, {});
        const bool offDisarms = !gamehdr::dx12::ReplacementEnabled() &&
                                !gamehdr::dx12::ResourceUpgradeActive() &&
                                gamehdr::dx12::ProxyActive();
        settings.enabled = true;
        gamehdr::dx12::OnFrame(settings, {});
        const bool onRearms = gamehdr::dx12::ReplacementEnabled() &&
                              gamehdr::dx12::ResourceUpgradeActive() &&
                              gamehdr::dx12::ProxyActive();
        std::printf("  proxy-sticky: universal=%d rearmed=%d filterOff=%d filterOn=%d\n",
                    stickyUniversal ? 1 : 0, rearmed ? 1 : 0, offDisarms ? 1 : 0, onRearms ? 1 : 0);
        Check("proxy-sticky-mode-switch", stickyUniversal && rearmed);
        Check("filter-off-disarms-ue", offDisarms && onRearms);
        gamehdr::dx12::ReleaseSwapChainProxy(fakeSc);
        Check("proxy-release", !gamehdr::dx12::HasSwapChainProxy(fakeSc) &&
                                   gamehdr::dx12::GetProxyBackBuffer(fakeSc, 0) == nullptr &&
                                   gamehdr::dx12::GetProxyBackBuffer(fakeSc, 1) == nullptr);
    }

    // ---- root signatures ---------------------------------------------------
    ID3D12RootSignature* rsGfx = nullptr;
    {
        D3D12_ROOT_SIGNATURE_DESC rd = {};
        rd.NumParameters = 0;
        rd.pParameters = nullptr;
        rd.Flags = D3D12_ROOT_SIGNATURE_FLAG_NONE;
        ID3DBlob* blob = nullptr;
        ID3DBlob* rerr = nullptr;
        hr = D3D12SerializeRootSignature(&rd, D3D_ROOT_SIGNATURE_VERSION_1, &blob, &rerr);
        if (rerr)
            rerr->Release();
        if (SUCCEEDED(hr) && blob) {
            hr = device->CreateRootSignature(0, blob->GetBufferPointer(), blob->GetBufferSize(),
                                             IID_PPV_ARGS(&rsGfx));
            blob->Release();
        }
    }
    Check("root-sig-gfx", rsGfx != nullptr);

    ID3D12RootSignature* rsCompute = nullptr;
    {
        D3D12_DESCRIPTOR_RANGE range = {};
        range.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_UAV;
        range.NumDescriptors = 1;
        range.BaseShaderRegister = 0;
        range.RegisterSpace = 0;
        range.OffsetInDescriptorsFromTableStart = 0;
        D3D12_ROOT_PARAMETER param = {};
        param.ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
        param.DescriptorTable.NumDescriptorRanges = 1;
        param.DescriptorTable.pDescriptorRanges = &range;
        param.ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
        D3D12_ROOT_SIGNATURE_DESC rd = {};
        rd.NumParameters = 1;
        rd.pParameters = &param;
        rd.Flags = D3D12_ROOT_SIGNATURE_FLAG_NONE;
        ID3DBlob* blob = nullptr;
        ID3DBlob* rerr = nullptr;
        hr = D3D12SerializeRootSignature(&rd, D3D_ROOT_SIGNATURE_VERSION_1, &blob, &rerr);
        if (rerr)
            rerr->Release();
        if (SUCCEEDED(hr) && blob) {
            hr = device->CreateRootSignature(0, blob->GetBufferPointer(), blob->GetBufferSize(),
                                             IID_PPV_ARGS(&rsCompute));
            blob->Release();
        }
    }
    Check("root-sig-compute", rsCompute != nullptr);

    ID3D12Device2* dev2 = nullptr;
    {
        static const GUID iidDev2 = { 0x30baa41e, 0xb15b, 0x475c, { 0xa0, 0xbb, 0x1a, 0xf5, 0xc5, 0xb6, 0x43, 0x28 } };
        if (FAILED(device->QueryInterface(iidDev2, reinterpret_cast<void**>(&dev2))))
            dev2 = nullptr;
    }
    Check("device2", dev2 != nullptr);

    // ---- compute UAV buffer + readback -------------------------------------
    ID3D12Resource* uavBuf = nullptr;
    ID3D12Resource* uavReadback = nullptr;
    ID3D12DescriptorHeap* uavHeap = nullptr;
    D3D12_GPU_DESCRIPTOR_HANDLE uavGpu = {};
    {
        D3D12_HEAP_PROPERTIES hp = {};
        hp.Type = D3D12_HEAP_TYPE_DEFAULT;
        D3D12_RESOURCE_DESC bd = CD3DX12_RESOURCE_DESC::Buffer(256, D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS);
        HRESULT h1 = device->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &bd,
                                                     D3D12_RESOURCE_STATE_UNORDERED_ACCESS, nullptr,
                                                     IID_PPV_ARGS(&uavBuf));
        D3D12_HEAP_PROPERTIES rhp = {};
        rhp.Type = D3D12_HEAP_TYPE_READBACK;
        D3D12_RESOURCE_DESC rbd = CD3DX12_RESOURCE_DESC::Buffer(256);
        HRESULT h2 = device->CreateCommittedResource(&rhp, D3D12_HEAP_FLAG_NONE, &rbd, D3D12_RESOURCE_STATE_COPY_DEST,
                                                     nullptr, IID_PPV_ARGS(&uavReadback));
        D3D12_DESCRIPTOR_HEAP_DESC hd = {};
        hd.NumDescriptors = 1;
        hd.Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
        hd.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
        HRESULT h3 = device->CreateDescriptorHeap(&hd, IID_PPV_ARGS(&uavHeap));
        if (SUCCEEDED(h3) && uavHeap) {
            uavHeap->GetGPUDescriptorHandleForHeapStart(&uavGpu);
            D3D12_CPU_DESCRIPTOR_HANDLE cpu = {};
            uavHeap->GetCPUDescriptorHandleForHeapStart(&cpu);
            D3D12_UNORDERED_ACCESS_VIEW_DESC ud = {};
            ud.Format = DXGI_FORMAT_R32_TYPELESS;
            ud.ViewDimension = D3D12_UAV_DIMENSION_BUFFER;
            ud.Buffer.FirstElement = 0;
            ud.Buffer.NumElements = 64;
            ud.Buffer.Flags = D3D12_BUFFER_UAV_FLAG_RAW;
            device->CreateUnorderedAccessView(uavBuf, nullptr, &ud, cpu);
        }
        Check("uav-setup", SUCCEEDED(h1) && SUCCEEDED(h2) && SUCCEEDED(h3) && uavBuf && uavReadback && uavHeap);
    }

    // ---- compute PSOs: legacy hook + stream CS + unmatched control ---------
    ID3D12PipelineState* csPsoOrig = nullptr;
    ID3D12PipelineState* csPsoOther = nullptr;
    ID3D12PipelineState* csPsoStream = nullptr;
    {
        D3D12_COMPUTE_PIPELINE_STATE_DESC cd = {};
        cd.pRootSignature = rsCompute;
        cd.CS = { csOrig->GetBufferPointer(), csOrig->GetBufferSize() };
        hr = device->CreateComputePipelineState(&cd, IID_PPV_ARGS(&csPsoOrig));
        if (FAILED(hr))
            std::printf("  compute pso (rule) hr=0x%08lX\n", static_cast<unsigned long>(hr));
        Check("cs-pso-legacy-rule", csPsoOrig != nullptr);
        D3D12_COMPUTE_PIPELINE_STATE_DESC cd2 = cd;
        cd2.CS = { csOther->GetBufferPointer(), csOther->GetBufferSize() };
        hr = device->CreateComputePipelineState(&cd2, IID_PPV_ARGS(&csPsoOther));
        Check("cs-pso-legacy-other", csPsoOther != nullptr);
        if (dev2) {
            ComputeStream cs;
            cs.RootSignature = rsCompute;
            cs.CS = D3D12_SHADER_BYTECODE{ csOrig->GetBufferPointer(), csOrig->GetBufferSize() };
            D3D12_PIPELINE_STATE_STREAM_DESC sd = { sizeof(cs), &cs };
            hr = dev2->CreatePipelineState(&sd, IID_PPV_ARGS(&csPsoStream));
            if (FAILED(hr))
                std::printf("  compute pso stream hr=0x%08lX\n", static_cast<unsigned long>(hr));
            Check("cs-pso-stream-rule", csPsoStream != nullptr);
        }
    }

    // ---- graphics stream PSO with a BGRA8 RTV format -----------------------
    const UINT kW = 32, kH = 32;
    ID3D12Resource* rt = nullptr;
    ID3D12Resource* rtReadback = nullptr;
    ID3D12PipelineState* gfxPsoStream = nullptr;
    {
        D3D12_HEAP_PROPERTIES hp = {};
        hp.Type = D3D12_HEAP_TYPE_DEFAULT;
        D3D12_RESOURCE_DESC d = Tex2DDesc(DXGI_FORMAT_R16G16B16A16_FLOAT, kW, kH, D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET);
        D3D12_CLEAR_VALUE cv = {};
        cv.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
        cv.Color[3] = 1.0f;
        hr = device->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &d, D3D12_RESOURCE_STATE_RENDER_TARGET, &cv,
                                             IID_PPV_ARGS(&rt));
        D3D12_HEAP_PROPERTIES rhp = {};
        rhp.Type = D3D12_HEAP_TYPE_READBACK;
        D3D12_RESOURCE_DESC rbd = CD3DX12_RESOURCE_DESC::Buffer(static_cast<UINT64>(kW) * 8 * kH);
        HRESULT h2 = device->CreateCommittedResource(&rhp, D3D12_HEAP_FLAG_NONE, &rbd, D3D12_RESOURCE_STATE_COPY_DEST,
                                                     nullptr, IID_PPV_ARGS(&rtReadback));
        Check("gfx-rt-setup", SUCCEEDED(hr) && rt && SUCCEEDED(h2) && rtReadback);
        if (rt && rtvHeap)
            device->CreateRenderTargetView(rt, nullptr, rtvBase);
        if (dev2 && rsGfx && rt) {
            GfxStream gs;
            gs.RootSignature = rsGfx;
            gs.VS = D3D12_SHADER_BYTECODE{ vsBlob->GetBufferPointer(), vsBlob->GetBufferSize() };
            gs.PS = D3D12_SHADER_BYTECODE{ psOrig->GetBufferPointer(), psOrig->GetBufferSize() };
            CD3DX12_BLEND_DESC blend(D3D12_DEFAULT);
            gs.BlendState = blend;
            CD3DX12_RASTERIZER_DESC rast(D3D12_DEFAULT);
            rast.CullMode = D3D12_CULL_MODE_NONE;
            rast.DepthClipEnable = TRUE;
            gs.RasterizerState = rast;
            CD3DX12_DEPTH_STENCIL_DESC ds(D3D12_DEFAULT);
            ds.DepthEnable = FALSE;
            gs.DepthStencilState = ds;
            gs.PrimitiveTopology = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
            D3D12_RT_FORMAT_ARRAY fmts = {};
            fmts.NumRenderTargets = 1;
            fmts.RTFormats[0] = DXGI_FORMAT_B8G8R8A8_UNORM;
            gs.RTVFormats = fmts;
            D3D12_PIPELINE_STATE_STREAM_DESC sd = { sizeof(gs), &gs };
            hr = dev2->CreatePipelineState(&sd, IID_PPV_ARGS(&gfxPsoStream));
            if (FAILED(hr))
                std::printf("  gfx pso stream hr=0x%08lX\n", static_cast<unsigned long>(hr));
            Check("gfx-pso-stream-rule", gfxPsoStream != nullptr);
        }
    }

    // ---- execute: two compute dispatches (matched + control) ---------------
    list->Close();
    alloc->Reset();
    list->Reset(alloc, nullptr);
    {
        ID3D12DescriptorHeap* heaps[] = { uavHeap };
        list->SetComputeRootSignature(rsCompute);
        list->SetDescriptorHeaps(1, heaps);
        list->SetComputeRootDescriptorTable(0, uavGpu);
        list->SetPipelineState(csPsoOrig); // matched: Dispatch swaps in replacement (writes 7 at [0])
        list->Dispatch(1, 1, 1);
        list->SetPipelineState(csPsoOther); // control: no replacement (writes 3 at [4])
        list->Dispatch(1, 1, 1);
        if (csPsoStream) {
            list->SetPipelineState(csPsoStream); // stream CS matched: writes 7 at [0]
            list->Dispatch(1, 1, 1);
        }
        auto toCopy = CD3DX12_RESOURCE_BARRIER::Transition(uavBuf, D3D12_RESOURCE_STATE_UNORDERED_ACCESS,
                                                           D3D12_RESOURCE_STATE_COPY_SOURCE);
        list->ResourceBarrier(1, &toCopy);
    }
    ExecAndWait(list, queue, fence, fenceEvent, &fenceValue);

    alloc->Reset();
    list->Reset(alloc, nullptr);
    list->CopyBufferRegion(uavReadback, 0, uavBuf, 0, 256);
    ExecAndWait(list, queue, fence, fenceEvent, &fenceValue);
    {
        uint32_t* p32 = nullptr;
        D3D12_RANGE range = { 0, 256 };
        uint32_t v0 = 0, v4 = 0;
        if (SUCCEEDED(uavReadback->Map(0, &range, reinterpret_cast<void**>(&p32))) && p32) {
            v0 = p32[0];
            v4 = p32[1];
            uavReadback->Unmap(0, nullptr);
        }
        std::printf("  compute UAV readback: [0]=%u (expect 7) [4]=%u (expect 3)\n", v0, v4);
        Check("cs-dispatch-replacement", v0 == 7 && v4 == 3);
    }

    // ---- execute: graphics stream PS replacement draw ----------------------
    alloc->Reset();
    list->Reset(alloc, nullptr);
    {
        // Scatter a repeated source across two adjacent RTV slots and gather
        // into a non-adjacent slot. Exercise implicit one-element ranges.
        const SIZE_T inc=device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
        D3D12_CPU_DESCRIPTOR_HANDLE sources[]={rtvBase,rtvBase};
        D3D12_CPU_DESCRIPTOR_HANDLE pair={rtvBase.ptr+inc};
        UINT two=2;
        device->CopyDescriptors(1,&pair,&two,2,sources,nullptr,D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
        D3D12_CPU_DESCRIPTOR_HANDLE rtv={rtvBase.ptr+3*inc};
        D3D12_CPU_DESCRIPTOR_HANDLE last={pair.ptr+inc};
        device->CopyDescriptors(1,&rtv,nullptr,1,&last,nullptr,D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
        D3D12_VIEWPORT vp = { 0.0f, 0.0f, static_cast<float>(kW), static_cast<float>(kH), 0.0f, 1.0f };
        D3D12_RECT sc = { 0, 0, static_cast<LONG>(kW), static_cast<LONG>(kH) };
        list->SetGraphicsRootSignature(rsGfx);
        list->OMSetRenderTargets(1, &rtv, FALSE, nullptr);
        list->RSSetViewports(1, &vp);
        list->RSSetScissorRects(1, &sc);
        list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        list->SetPipelineState(gfxPsoStream); // matched PS -> replacement (writes 0.75)
        list->DrawInstanced(3, 1, 0, 0);
        auto toSrc = CD3DX12_RESOURCE_BARRIER::Transition(rt, D3D12_RESOURCE_STATE_RENDER_TARGET,
                                                          D3D12_RESOURCE_STATE_COPY_SOURCE);
        list->ResourceBarrier(1, &toSrc);
        D3D12_TEXTURE_COPY_LOCATION srcLoc = {};
        srcLoc.pResource = rt;
        srcLoc.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
        srcLoc.SubresourceIndex = 0;
        D3D12_TEXTURE_COPY_LOCATION dstLoc = {};
        dstLoc.pResource = rtReadback;
        dstLoc.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
        dstLoc.PlacedFootprint.Footprint.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
        dstLoc.PlacedFootprint.Footprint.Width = kW;
        dstLoc.PlacedFootprint.Footprint.Height = kH;
        dstLoc.PlacedFootprint.Footprint.Depth = 1;
        dstLoc.PlacedFootprint.Footprint.RowPitch = kW * 8;
        list->CopyTextureRegion(&dstLoc, 0, 0, 0, &srcLoc, nullptr);
    }
    ExecAndWait(list, queue, fence, fenceEvent, &fenceValue);
    {
        uint8_t* px = nullptr;
        D3D12_RANGE range = { 0, kW * 8 * kH };
        float r = 0.0f, g = 0.0f, b = 0.0f;
        if (SUCCEEDED(rtReadback->Map(0, &range, reinterpret_cast<void**>(&px))) && px) {
            const uint8_t* p0 = px + 16 * (kW * 8) + 16 * 8;
            uint16_t h[3] = {};
            std::memcpy(h, p0, sizeof(h));
            r = HalfToFloat(h[0]);
            g = HalfToFloat(h[1]);
            b = HalfToFloat(h[2]);
            rtReadback->Unmap(0, nullptr);
        }
        std::printf("  PS stream replacement pixel: (%.3f, %.3f, %.3f) expect 0.750\n", r, g, b);
        Check("ps-stream-draw-replacement", Near(r, 0.75, 0.01) && Near(g, 0.75, 0.01) && Near(b, 0.75, 0.01));
    }

    // ---- UE LUT-builder shader dump diagnostics ---------------------------
    {
        char crcHex[16];
        std::snprintf(crcHex, sizeof(crcHex), "%08X",
                      gamehdr::dx12::HashCrc32(csOrig->GetBufferPointer(), csOrig->GetBufferSize()));
        const fs::path dumpDir = fs::current_path() / "CameraFilters_uedump";
        std::vector<uint8_t> dumped;
        const bool csoOk = ReadAllBytes(dumpDir / (std::string("cs_") + crcHex + ".cso"), &dumped) &&
                           dumped.size() == csOrig->GetBufferSize() &&
                           std::memcmp(dumped.data(), csOrig->GetBufferPointer(), dumped.size()) == 0;
        std::vector<uint8_t> idx, disp;
        const bool idxOk =
            ReadAllBytes(dumpDir / "index.txt", &idx) &&
            std::string(idx.begin(), idx.end()).find(std::string("crc=") + crcHex + " size=") != std::string::npos;
        const bool dispOk =
            ReadAllBytes(dumpDir / "dispatch.txt", &disp) &&
            std::string(disp.begin(), disp.end()).find(std::string("crc=") + crcHex + " groups=1,1,1") !=
                std::string::npos;
        std::printf("  shader dump: cso=%d index=%d dispatch=%d (crc=%s)\n", csoOk ? 1 : 0, idxOk ? 1 : 0,
                    dispOk ? 1 : 0, crcHex);
        Check("shader-dump-cs-cso", csoOk);
        Check("shader-dump-index", idxOk);
        Check("shader-dump-dispatch", dispOk);

        // PS dump: the game's LUT builder is a pixel shader drawing into the
        // 3D LUT RTV, so unique PS bytecodes go to ps_all.bin (+ ps_index.txt).
        const uint32_t psCrc = gamehdr::dx12::HashCrc32(psOrig->GetBufferPointer(), psOrig->GetBufferSize());
        char psHex[16];
        std::snprintf(psHex, sizeof(psHex), "%08X", psCrc);
        std::vector<uint8_t> psIdx, psBin;
        const bool psIdxOk =
            ReadAllBytes(dumpDir / "ps_index.txt", &psIdx) &&
            std::string(psIdx.begin(), psIdx.end()).find(std::string("crc=") + psHex + " size=") != std::string::npos;
        const bool psBinRead = ReadAllBytes(dumpDir / "ps_all.bin", &psBin);
        bool psFound = false;
        size_t off = 0;
        while (psBinRead && off + 8 <= psBin.size()) {
            uint32_t c = 0, n = 0;
            std::memcpy(&c, psBin.data() + off, 4);
            std::memcpy(&n, psBin.data() + off + 4, 4);
            if (c == psCrc && n == psOrig->GetBufferSize() && off + 8 + n <= psBin.size() &&
                std::memcmp(psBin.data() + off + 8, psOrig->GetBufferPointer(), n) == 0) {
                psFound = true;
                break;
            }
            off += 8 + n;
        }
        std::printf("  ps dump: index=%d bytes=%d (crc=%s)\n", psIdxOk ? 1 : 0, psFound ? 1 : 0, psHex);
        Check("shader-dump-ps-index", psIdxOk);
        Check("shader-dump-ps-bytes", psFound);
    }

    // ---- diagnostics after the frame ---------------------------------------
    gamehdr::dx12::OnFrame(settings, {});
    {
        const gamehdr::HdrDiagnostics d = gamehdr::Diagnostics();
        std::printf("  diag: active=%d fallback=%d pso=%d draws=%d resources=%d captured=%d ps=%d hash=%d stream=%d "
                    "fallbacks=%d\n",
                    d.gameHdrActive ? 1 : 0, d.settingsOnlyFallback ? 1 : 0, d.psoReplaced, d.drawsRedirected,
                    d.resourcesUpgraded, d.psoCaptured, d.pixelShaders, d.hashMatches, d.streamPipelines, d.fallbacks);
        Check("diag-ue-active", d.gameHdrActive && !d.settingsOnlyFallback && !d.settingsOnlyDesign);
        Check("diag-pso-draw-counts", d.psoReplaced == 3 && d.drawsRedirected == 3 && d.fallbacks == 0);
        Check("diag-resource-upgrade", d.resourceUpgradeActive && d.resourcesUpgraded == 1 && d.viewsRemapped >= 1);
        // pixelShaders = unique shader hashes seen (csOrig, csOther, psOrig).
        Check("diag-capture", d.captureAvailable && d.psoCaptured == 4 && d.pixelShaders == 3 && d.hashMatches == 3 &&
                                  d.streamPipelines == 2);
        Check("diag-capture-status", std::strcmp(d.captureStatus, "Replacement active (draws redirected)") == 0);
    }
    // The Silver Palace LUT builder is not drawn every frame; the active
    // state must persist across no-draw frames while RenoDX HDR stays armed.
    gamehdr::dx12::OnFrame(settings, {});
    {
        const gamehdr::HdrDiagnostics d2 = gamehdr::Diagnostics();
        Check("diag-ue-active-persists", d2.gameHdrActive && !d2.settingsOnlyFallback &&
              (std::strcmp(d2.modeReason, "Game HDR active") == 0 ||
               std::strcmp(d2.modeReason, "Auto: detected game profile -> Game HDR") == 0));
        settings.enabled = false;
        gamehdr::dx12::OnFrame(settings, {});
        const gamehdr::HdrDiagnostics dOff = gamehdr::Diagnostics();
        Check("diag-ue-disabled-when-filter-off", !dOff.gameHdrActive && dOff.settingsOnlyFallback);
        settings.enabled = true;
        gamehdr::dx12::OnFrame(settings, {});
        const gamehdr::HdrDiagnostics dOn = gamehdr::Diagnostics();
        Check("diag-ue-wait-after-reenable", !dOn.gameHdrActive && dOn.settingsOnlyFallback);
        gamehdr::ReportRuntimeStats(0,1,0,nullptr);
        Check("diag-ue-fresh-draw", gamehdr::Diagnostics().gameHdrActive);
    }
    gamehdr::dx12::OnFrame(settings, {});

    // ---- present-pass settings mapping (UE swap-chain pass) ----------------
    {
        Settings eff = settings; // Auto
        eff.hdrBoost = 2.5f;     // stale CameraFilters extras from an older ini
        eff.hdrLocal = 0.5f;
        eff.hdrBlack = 0.05f;
        eff.gamutExpand = 0.3f;
        eff.autoHdrStrength = 0.5f;
        eff.exposure = 0.3f;
        shaders::CBFormatFlags ff;
        ff.isTenBit = true;
        gamehdr::ApplyHdrMode(eff, ff);
        std::printf("  apply-hdr-mode: toneCurve=%d peak=%.0f paper=%.0f contrast=%.3f sat=%.3f hi=%.3f sh=%.3f "
                    "exp=%.3f boost=%.2f local=%.2f\n",
                    eff.toneCurve, eff.hdrPeakNits, eff.hdrPaperWhite, eff.contrast, eff.saturation, eff.highlights,
                    eff.shadows, eff.exposure, eff.hdrBoost, eff.hdrLocal);
        Check("apply-hdr-mode-ue",
              eff.effectiveGameHdr && !eff.effectiveGameHdrShader && eff.effectiveGameHdrRequiresPq &&
                  eff.toneCurve == 8 && Near(eff.hdrPeakNits, 1000.0, 1.0) && Near(eff.hdrPaperWhite, 203.0, 1.0) &&
                  Near(eff.renoDrtHueCorrection, 1.0, 1e-4) && Near(eff.contrast, 1.0, 1e-4) &&
                  Near(eff.saturation, 1.0, 1e-4) && Near(eff.highlights, 0.0, 1e-4) && Near(eff.shadows, 0.0, 1e-4) &&
                  Near(eff.exposure, 0.0, 1e-4) && Near(eff.hdrBoost, 1.0, 1e-4) && Near(eff.hdrLocal, 0.0, 1e-4) &&
                  Near(eff.hdrBlack, 0.0, 1e-4) && Near(eff.gamutExpand, 0.0, 1e-4) &&
                  Near(eff.autoHdrStrength, 0.0, 1e-4));
        // Direct 0-2 color-grade scale mapping (1 = neutral): Saturation maps
        // 1:1, Exposure is a linear multiplier -> log2 stops, and Contrast is
        // softened above 1 (panel 0..2 -> applied 0..1.5): 1.5 -> 1.25.
        gamehdr::SetProfileValue("colorGradeContrast", 1.5, false);
        gamehdr::SetProfileValue("colorGradeSaturation", 1.2, false);
        gamehdr::SetProfileValue("colorGradeExposure", 2.0, false);
        gamehdr::SetProfileValue("colorGradeHighlights", 1.25, false);
        gamehdr::SetProfileValue("colorGradeShadows", 0.75, false);
        gamehdr::SetProfileValue("colorGradeHighlightSaturation", 0.5, false);
        gamehdr::SetProfileValue("subtitleGain", 0.7, false);
        Settings eff2 = settings;
        eff2.hdrBoost = 2.5f;
        gamehdr::ApplyHdrMode(eff2, ff);
        shaders::CB cb{};
        shaders::FillCB(cb,eff2,1,1920,1080,0,1000,ff,true);
        Check("ue-dynamic-lut", Near(cb.ueChromaLut[0],1,1e-5) && Near(cb.ueChromaLut[15],0.5,1e-5));
        Check("ue-independent-gains", Near(cb.padRow3a,0,1e-5) && Near(cb.padRow3b,-0.3,1e-5));
        Check("apply-hdr-mode-ue-range",
              Near(eff2.contrast, 1.25, 1e-4) && Near(eff2.saturation, 1.1, 1e-4) && Near(eff2.exposure, 1.0, 1e-3) &&
                  Near(eff2.highlights, 0.25, 1e-4) && Near(eff2.shadows, -0.25, 1e-4) &&
                  Near(eff2.hdrBoost, 1.0, 1e-4));
        gamehdr::SetProfileValue("colorGradeContrast", 2.0, false);
        Settings effMax = settings;
        gamehdr::ApplyHdrMode(effMax, ff);
        Check("apply-hdr-mode-ue-contrast-soft-max", Near(effMax.contrast, 1.5, 1e-4));
        gamehdr::SetProfileValue("colorGradeContrast", 0.5, false);
        Settings effLow = settings;
        gamehdr::ApplyHdrMode(effLow, ff);
        Check("apply-hdr-mode-ue-contrast-low", Near(effLow.contrast, 0.5, 1e-4));
        gamehdr::ResetProfileValues();
        Settings eff3 = settings;
        gamehdr::ApplyHdrMode(eff3, ff);
        shaders::FillCB(cb,eff3,2,1920,1080,0,1000,ff,true);
        shaders::CBFormatFlags panel = ff;
        panel.outputPq = panel.displayHdr = panel.colorSpaceKnown = true;
        panel.desktopWhiteNits = 280;
        shaders::FillCB(cb,eff3,3,2560,1440,0,418,panel,true);
        Check("ue-panel-peak-game-white", Near(cb.hdrPeakNits,418,1e-4) && Near(cb.hdrPaperWhite,203,1e-4));
        gamehdr::SetProfileValue("ueAutoPeak",1,false);
        shaders::FillCB(cb,eff3,4,2560,1440,0,1400,panel,true);
        Check("ue-bright-panel",Near(cb.hdrPeakNits,1400,1e-4));
        gamehdr::SetProfileValue("toneMapPeakNits",1000,false);
        shaders::FillCB(cb,eff3,5,3840,2160,0,1436,panel,true);
        Check("manual-1000-on-1436",Near(cb.hdrPeakNits,1000,1e-4));
        gamehdr::SetProfileValue("toneMapPeakNits",870,false);
        gamehdr::SetProfileValue("ueAutoPeak",1,false);
        shaders::FillCB(cb,eff3,6,3840,2160,0,1436,panel,true);
        Check("auto-over-custom",Near(cb.hdrPeakNits,1436,1e-4));
        gamehdr::SetProfileValue("ueAutoPeak",0,false);
        shaders::FillCB(cb,eff3,7,3840,2160,0,1436,panel,true);
        Check("manual-restored",Near(cb.hdrPeakNits,870,1e-4));
        gamehdr::SetProfileValue("colorGradeExposure",2.01,false);
        Settings baked=eff3;
        baked.ueToneMapped=true;
        shaders::FillCB(cb,baked,8,3840,2160,0,1436,panel,true);
        Check("live-lut-no-double-exposure",Near(cb.exposureGain,1,1e-4) && cb.toneCurve==0);
        gamehdr::ResetProfileValues();
        gamehdr::SetProfileValue("toneMapGameNits",225,false);
        shaders::FillCB(cb,eff3,4,2560,1440,0,418,panel,true);
        Check("ue-ui-stable-225",Near(cb.padRow3a,0,1e-5)&&Near(cb.padRow3b,0,1e-5));
        gamehdr::SetProfileValue("toneMapGameNits",203,false);
        gamehdr::SetProfileValue("toneMapUINits",101.5,false);
        shaders::FillCB(cb,eff3,4,2560,1440,0,418,panel,true);
        Check("ue-ui-white-independent",Near(cb.padRow3a,-0.5,1e-4)&&Near(cb.padRow3b,0,1e-5));
        gamehdr::SetProfileValue("toneMapUINits",203,false);
        gamehdr::SetProfileValue("toneMapPeakNits",350,false);
        shaders::FillCB(cb,eff3,4,2560,1440,0,418,panel,true);
        Check("ue-lower-peak", Near(cb.hdrPeakNits,350,1e-4));
        gamehdr::ResetProfileValues();
        Check("ue-dynamic-reset", Near(cb.ueChromaLut[15],1,1e-5) && Near(cb.padRow3b,0,1e-5));
        Check("apply-hdr-mode-ue-reset", Near(eff3.contrast, 1.0, 1e-4) && Near(eff3.saturation, 1.0, 1e-4) &&
                                             Near(eff3.exposure, 0.0, 1e-4));
    }

    // ---- mode switching ----------------------------------------------------
    settings.hdrWorkMode = 1; // Universal -> UE runtime disarmed
    gamehdr::dx12::OnFrame(settings, {});
    Check("universal-disarms-ue", !gamehdr::dx12::ReplacementEnabled() && !gamehdr::dx12::ResourceUpgradeActive() &&
                                      !gamehdr::dx12::ProxyActive());
    settings.hdrWorkMode = 0; // Auto (default) -> re-arms
    gamehdr::dx12::OnFrame(settings, {});
    Check("auto-rearms-ue", gamehdr::dx12::ReplacementEnabled() && gamehdr::dx12::ResourceUpgradeActive() &&
                                gamehdr::dx12::ProxyActive());
    settings.hdrWorkMode = 2;
    gamehdr::dx12::OnFrame(settings, {});
    Check("game-rearms-ue", gamehdr::dx12::ReplacementEnabled() && gamehdr::dx12::ResourceUpgradeActive() &&
                                gamehdr::dx12::ProxyActive());
    settings.hdrWorkMode = 3; // Native HDR -> hook-free fallback
    gamehdr::dx12::OnFrame(settings, {});
    Check("native-disarms-ue", !gamehdr::dx12::ReplacementEnabled() && !gamehdr::dx12::ResourceUpgradeActive() &&
                                   !gamehdr::dx12::ProxyActive());
    settings.hdrWorkMode = 0;
    gamehdr::dx12::OnFrame(settings, {});

    // ---- cleanup -----------------------------------------------------------
    if (gfxPsoStream)
        gfxPsoStream->Release();
    if (csPsoStream)
        csPsoStream->Release();
    if (csPsoOther)
        csPsoOther->Release();
    if (csPsoOrig)
        csPsoOrig->Release();
    if (rtReadback)
        rtReadback->Release();
    if (rt)
        rt->Release();
    if (uavHeap)
        uavHeap->Release();
    if (uavReadback)
        uavReadback->Release();
    if (uavBuf)
        uavBuf->Release();
    if (rsCompute)
        rsCompute->Release();
    if (rsGfx)
        rsGfx->Release();
    if (rtvHeap)
        rtvHeap->Release();
    if (upBgra)
        upBgra->Release();
    if (upLut3d)
        upLut3d->Release();
    if (r10rt)
        r10rt->Release();
    if (smallLut)
        smallLut->Release();
    if (bgraTypelessRes)
        bgraTypelessRes->Release();
    if (plainBgra)
        plainBgra->Release();
    gamehdr::dx12::Shutdown();
    gamehdr::Shutdown();

    std::printf("RESULT: %s\n", g_fail == 0 ? "PASS" : "FAIL");
    return g_fail == 0 ? 0 : 1;
}
