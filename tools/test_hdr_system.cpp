#include <algorithm>
// CameraFilters v5.0.0 - offline tests for the Game HDR system:
// JSON, profile packages, detection, HDR work modes / output policy, native
// HDR protection, conflict scanning, resource upgrade rules and the RenoDX
// Importer outputs (fixture + bundled profiles).
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <string>
#include <vector>

#include "game_hdr.h"
#include "json_lite.h"
#include "profile.h"
#include "resource_upgrade.h"
#include "shaders_hlsl.h"

namespace fs = std::filesystem;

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

void WriteFile(const fs::path& p, const std::string& text)
{
    std::error_code ec;
    fs::create_directories(p.parent_path(), ec);
    std::ofstream f(p, std::ios::binary | std::ios::trunc);
    f.write(text.data(), static_cast<std::streamsize>(text.size()));
}

cfx::profile::Profile MakeTestProfile()
{
    using namespace cfx::profile;
    Profile p;
    p.id = "gamea";
    p.title = "Game A";
    p.version = "1.0.0";
    p.status = "imported";
    p.verified = false;
    p.tier = "A";
    p.api = "any";
    p.exeNames = { "*.exe", "gamea.exe" };
    p.upstreamCommit = "0123456789abcdef";
    p.gameHdr = true;
    p.handlesToneMap = true;
    p.uiBrightness = true;
    p.highlightRecovery = true;
    p.settings = {
        { "toneMapType", "Tone Mapper", "Tone Mapping", "", "int", 3.0, 0.0, 4.0, 1.0, 1.0, { "Vanilla", "None", "ACES", "RenoDRT" }, "toneMapType" },
        { "toneMapPeakNits", "Peak Brightness", "Tone Mapping", "", "float", 1000.0, 48.0, 4000.0, 1.0, 1.0, {}, "toneMapPeakNits" },
        { "toneMapGameNits", "Game Brightness", "Tone Mapping", "", "float", 203.0, 48.0, 500.0, 1.0, 1.0, {}, "toneMapGameNits" },
        { "toneMapUINits", "UI Brightness", "Tone Mapping", "", "float", 203.0, 48.0, 500.0, 1.0, 1.0, {}, "toneMapUINits" },
        { "colorGradeContrast", "Contrast", "Color Grading", "", "float", 50.0, 0.0, 100.0, 1.0, 0.02, {}, "colorGradeContrast" },
        { "colorGradeSaturation", "Saturation", "Color Grading", "", "float", 50.0, 0.0, 100.0, 1.0, 0.02, {}, "colorGradeSaturation" },
    };
    ShaderRule r;
    r.id = "tonemapper_0x1234ABCD";
    r.stage = "ps";
    r.hash = "crc32:1234abcd";
    r.replacementFile = "shaders/tonemapper_0x1234ABCD.hlsl";
    r.replacementEntry = "main";
    r.upstreamFile = "tonemapper_0x1234ABCD.ps_5_0.hlsl";
    r.upstreamHash = "0x1234ABCD";
    r.paramsRegister = 13;
    r.paramsSpace = 50;
    r.enabled = true;
    r.status = "needs-conversion";
    p.shaders.push_back(r);
    ResourceUpgradeRule ur;
    ur.oldFormat = "R8G8B8A8_TYPELESS";
    ur.newFormat = "R16G16B16A16_FLOAT";
    ur.matchRenderTarget = true;
    ur.anyUsage = false;
    p.resourceRules.push_back(ur);
    return p;
}

} // namespace

int main(int argc, char** argv)
{
    using namespace cfx;
    std::string importerOut;
    std::string bundledDir;
    for (int i = 1; i + 1 < argc; ++i) {
        if (std::strcmp(argv[i], "--importer-out") == 0)
            importerOut = argv[i + 1];
        if (std::strcmp(argv[i], "--bundled-profiles") == 0)
            bundledDir = argv[i + 1];
    }

    // ---------------- JSON ----------------
    {
        json::Value v;
        std::string err;
        const bool ok = json::Value::Parse(
            "{\"a\": 1, \"b\": [true, \"x\\n\\u4e2d\"], \"c\": {\"n\": -2.5e1}, \"d\": null}", &v, &err);
        Check("json-parse", ok && !err.size());
        Check("json-number", v.GetInt("a") == 1 && v.Get("c").GetNumber("n") < -24.9);
        Check("json-array", v.Get("b").Size() == 2 && v.Get("b").At(0).AsBool() &&
                                v.Get("b").At(1).AsString() == std::string("x\n\xE4\xB8\xAD"));
        Check("json-null", v.Get("d").IsNull());
        json::Value bad;
        Check("json-reject-bad", !json::Value::Parse("{\"a\": }", &bad, &err) && err.size() > 0);
        json::Value out;
        Check("json-roundtrip", json::Value::Parse(v.Dump(), &out) && out.Dump() == v.Dump());
    }

    // ---------------- profile package / settings ----------------
    const fs::path tmp = fs::current_path() / "hdr_system_test_profiles";
    {
        std::error_code ec;
        fs::remove_all(tmp, ec);
        fs::create_directories(tmp, ec);
        profile::Profile p = MakeTestProfile();
        const std::string dir = (tmp / "gamea").u8string();
        WriteFile(tmp / "gamea" / "profile.json", profile::ProfileToJson(p));
        profile::Profile loaded;
        std::string err;
        Check("profile-load", profile::LoadProfileDir(dir, &loaded, &err) && loaded.id == "gamea");
        Check("profile-settings-count", loaded.settings.size() == 6 && profile::HasUsableShader(loaded) == false);
        Check("profile-settings-json-roundtrip", profile::ProfileFromJsonText(profile::ProfileToJson(loaded), &p, &err));
        std::map<std::string, double> vals = profile::DefaultProfileValues(loaded);
        Check("profile-defaults", Near(vals["toneMapType"], 3.0, 1e-9) &&
                                      Near(profile::ShaderValue(loaded, vals, "colorGradeContrast"), 1.0, 1e-9));
        vals["toneMapGameNits"] = 260.0;
        Check("profile-save-values", profile::SaveProfileValues(loaded, vals, &err));
        std::map<std::string, double> readBack;
        Check("profile-load-values", profile::LoadProfileValues(loaded, readBack, &err) &&
                                         Near(readBack["toneMapGameNits"], 260.0, 1e-9));
        vals["toneMapGameNits"] = 9999.0; // clamp on load
        profile::SaveProfileValues(loaded, vals, &err);
        profile::LoadProfileValues(loaded, readBack, &err);
        Check("profile-values-clamp", Near(readBack["toneMapGameNits"], 500.0, 1e-9));
        fs::remove(tmp / "gamea" / "settings.json", ec);

        // Detection helper
        std::vector<profile::Profile> list = { loaded, MakeTestProfile() };
        list[1].id = "other";
        list[1].exeNames = { "other.exe" };
        list[0].exeNames = { "gamea.exe" };
        Check("detect-match", profile::DetectGame(list, "C:\\\\Games\\\\GameA.exe", {}) == &list[0]);
        Check("detect-no-match", profile::DetectGame(list, "unknown.exe", {}) == nullptr);
        profile::Profile mod = loaded;
        mod.exeNames.clear();
        mod.modules = { "someengine.dll" };
        Check("detect-module", profile::MatchesGameName(mod, "anything.exe", { "game.exe", "SomeEngine.dll" }) &&
                                   !profile::MatchesGameName(mod, "anything.exe", { "game.exe" }));
        const char* badJson = "{\"id\":\"x\"}";
        profile::Profile badp;
        Check("profile-reject-no-exe", !profile::ProfileFromJsonText(badJson, &badp, &err));
    }

    // ---------------- HDR work modes / output policy / native protection ----------------
    {
        SetEnvironmentVariableW(L"CFX_PROFILE_ROOT", tmp.wstring().c_str());
        gamehdr::Shutdown();
        gamehdr::SetBackendApi(2);
        gamehdr::RefreshModuleConflicts();
        gamehdr::Startup(2);
        const profile::Profile* active = gamehdr::ActiveProfile();
        Check("startup-detects-fixture-profile", active && active->id == "gamea");
        Check("startup-game-detected", gamehdr::Diagnostics().gameDetected);
        {
            const gamehdr::HdrDiagnostics sd = gamehdr::Diagnostics();
            Check("startup-logs-selected-mode", std::strcmp(sd.requestedMode, "Game HDR") == 0 &&
                                                    std::strcmp(sd.activeMode, "Game HDR") == 0 &&
                                                    sd.settingsOnlyDesign);
        }
        Check("mode-auto-game", gamehdr::ResolveWorkMode(0) == gamehdr::HdrWorkMode::Game);
        Check("mode-universal", gamehdr::ResolveWorkMode(1) == gamehdr::HdrWorkMode::Universal);
        Check("mode-game", gamehdr::ResolveWorkMode(2) == gamehdr::HdrWorkMode::Game);
        Check("mode-native", gamehdr::ResolveWorkMode(3) == gamehdr::HdrWorkMode::Native);

        shaders::CBFormatFlags f;
        f.isSrgbUnorm = true;
        f.allowMerged = true;
        f.allowAutoHdrMerged = true;

        // Settings-only Game HDR mapping (verified=false -> no shader injection).
        Settings s;
        s.hdrWorkMode = 2;
        s.toneCurve = 0;
        gamehdr::ApplyHdrMode(s, f);
        Check("game-settings-only-fallback", s.effectiveGameHdr && !s.effectiveGameHdrShader && s.toneCurve == 8);
        Check("game-settings-only-peak", Near(s.hdrPeakNits, 1000.0, 1e-3) && Near(s.hdrPaperWhite, 203.0, 1e-3));
        Check("game-settings-only-contrast", Near(s.contrast, 1.0, 0.01) && Near(s.saturation, 1.0, 0.01));
        gamehdr::SetProfileValue("colorGradeContrast", 75.0, false);
        gamehdr::SetProfileValue("colorGradeSaturation", 75.0, false);
        s = Settings();
        s.hdrWorkMode = 2;
        gamehdr::ApplyHdrMode(s, f);
        // Color grade mapping: 75 on the 0..100 / 0.02 profile scale = 1.5x.
        // Saturation maps straight; Contrast softens values above 1 to half
        // speed (panel 0..2 -> applied 0..1.5, 1 = neutral): 1.5 -> 1.25.
        Check("game-settings-only-user-values", Near(s.contrast, 1.25, 0.01) && Near(s.saturation, 1.5, 0.01));
        gamehdr::SetProfileValue("colorGradeContrast", 100.0, false); // panel 2 -> applied 1.5
        s = Settings();
        s.hdrWorkMode = 2;
        gamehdr::ApplyHdrMode(s, f);
        Check("game-settings-only-contrast-max", Near(s.contrast, 1.5, 0.01));
        gamehdr::SetProfileValue("colorGradeContrast", 25.0, false); // panel 0.5 -> applied 0.5
        s = Settings();
        s.hdrWorkMode = 2;
        gamehdr::ApplyHdrMode(s, f);
        Check("game-settings-only-contrast-low", Near(s.contrast, 0.5, 0.01));
        gamehdr::ResetProfileValues();

        // Universal leaves the HDR settings untouched.
        Settings u;
        u.hdrWorkMode = 1;
        u.toneCurve = 4;
        u.exposure = 0.5f;
        u.hdrMode = 2;
        gamehdr::ApplyHdrMode(u, f);
        Check("universal-untouched", u.toneCurve == 4 && Near(u.exposure, 0.5, 1e-6) && u.hdrMode == 2 &&
                                        !u.effectiveGameHdr && !u.effectiveNativeHdr);

        // Native HDR protects an already display-referred HDR frame.
        Settings n;
        n.hdrWorkMode = 3;
        n.toneCurve = 8; // stock RenoDRT
        n.hdrBoost = 2.5f;
        n.hdrMode = 2;
        n.hdrLocal = 0.4f;
        n.hdrBlack = 0.05f;
        n.gamutExpand = 0.3f;
        shaders::CBFormatFlags fpq;
        fpq.isTenBit = true;
        fpq.isPq = true;
        fpq.colorSpaceKnown = true;
        fpq.outputPq = true;
        fpq.displayHdr = true;
        gamehdr::ApplyHdrMode(n, fpq);
        Check("native-hdr-protects", n.toneCurve == 0 && n.hdrMode == 0 && Near(n.hdrBoost, 1.0, 1e-6) &&
                                        Near(n.hdrLocal, 0.0, 1e-6) && Near(n.hdrBlack, 0.0, 1e-6) &&
                                        Near(n.gamutExpand, 0.0, 1e-6) && n.effectiveNativeHdr);
        Check("native-hdr-diagnostic", gamehdr::NativeHdrProtectionActive(n, fpq));

        // Output container policy.
        shaders::CBFormatFlags fsdr10;
        fsdr10.isTenBit = true;
        fsdr10.isSrgbUnorm = true;
        fsdr10.colorSpaceKnown = true;
        Settings q;
        q.hdrWorkMode = 3;
        Check("pq-native-no-promote", !gamehdr::DesiredOutputPq(q, fsdr10, true));
        shaders::CBFormatFlags fpqIn = fpq;
        Check("pq-native-keeps-pq", gamehdr::DesiredOutputPq(q, fpqIn, false));
        q.hdrWorkMode = 1;
        Check("pq-universal-legacy", gamehdr::DesiredOutputPq(q, fsdr10, true));

        // Diagnostics content.
        gamehdr::UpdatePath(fpq, 0);
        const gamehdr::HdrDiagnostics d = gamehdr::Diagnostics();
        Check("diagnostics-profile", d.profileAvailable && std::strcmp(d.profileId, "gamea") == 0 &&
                                         d.gameHdrCapable && !d.reShadeRequired && d.shaderRulesTotal == 1 &&
                                         d.shaderRulesUsable == 0);
        Check("diagnostics-path", std::strcmp(d.inputSpace, "HDR10 PQ") == 0 &&
                                      std::strcmp(d.outputSpace, "HDR10 PQ") == 0 && d.nativeHdrProtection);
        Check("diagnostics-text", gamehdr::BuildDiagnosticsText().find("ReShade required: No") != std::string::npos);

        // Capture diagnostics / replacement status (v5.0.0-wuwa.2).
        {
            gamehdr::HdrCaptureStats cs;
            cs.psoCaptured = 3852;
            cs.pixelShaders = 2147;
            cs.hashMatches = 6;
            cs.formatRejected = 6;
            cs.streamPipelines = 12;
            cs.streamParseFailures = 1;
            cs.pipelineLibraries = 2;
            cs.libraryLoads = 5;
            std::snprintf(cs.lastFormat, sizeof(cs.lastFormat), "%s", "R16G16B16A16_FLOAT");
            gamehdr::ReportCaptureStats(cs);
            const gamehdr::HdrDiagnostics cd = gamehdr::Diagnostics();
            Check("capture-stats-fields", cd.captureAvailable && cd.psoCaptured == 3852 && cd.pixelShaders == 2147 &&
                                              cd.hashMatches == 6 && cd.formatRejected == 6 &&
                                              cd.streamPipelines == 12 && cd.streamParseFailures == 1 &&
                                              cd.pipelineLibraries == 2 && cd.libraryLoads == 5);
            Check("capture-status-format", std::strcmp(cd.captureStatus, "Format incompatible") == 0 &&
                                               std::strcmp(cd.detectedFormat, "R16G16B16A16_FLOAT") == 0);
            const std::string dtext = gamehdr::BuildDiagnosticsText();
            Check("capture-diagnostics-text",
                  dtext.find("capture: PSO=3852 PS=2147 hashMatches=6 formatRejected=6") != std::string::npos &&
                      dtext.find("replacement status: Format incompatible | detected format: R16G16B16A16_FLOAT") !=
                          std::string::npos);
            cs.hashMatches = 0;
            cs.formatRejected = 0;
            std::snprintf(cs.lastFormat, sizeof(cs.lastFormat), "%s", "R8G8B8A8_UNORM");
            gamehdr::ReportCaptureStats(cs);
            Check("capture-status-no-match",
                  std::strcmp(gamehdr::Diagnostics().captureStatus, "No shader hash match") == 0 &&
                      std::strcmp(gamehdr::Diagnostics().detectedFormat, "R8G8B8A8_UNORM") == 0);
            cs.psoCaptured = 0;
            cs.pixelShaders = 0;
            cs.lastFormat[0] = 0;
            gamehdr::ReportCaptureStats(cs);
            Check("capture-status-no-pso",
                  std::strcmp(gamehdr::Diagnostics().captureStatus, "No DX12 PSO captured after hook install") == 0);
            gamehdr::ReportCaptureStats(gamehdr::HdrCaptureStats{});
        }

        // Save/reset through the active profile.
        gamehdr::SetProfileValue("toneMapUINits", 321.0, true);
        std::map<std::string, double> snap;
        filter::GetProfileValuesSnapshot(snap);
        Check("profile-value-save", Near(snap["toneMapUINits"], 321.0, 1e-9) &&
                                        fs::exists(tmp / "gamea" / "settings.json"));
        gamehdr::ResetProfileValues();
        filter::GetProfileValuesSnapshot(snap);
        Check("profile-value-reset", Near(snap["toneMapUINits"], 203.0, 1e-9));
        gamehdr::SaveActiveProfileValues();

        // Conflict scanning (pure helper).
        const auto c1 = gamehdr::ScanModuleConflicts({ "game.exe", "renodx-seaofthieves.addon64", "d3d12.dll" });
        Check("conflict-renodx", c1.reShadeOrRenoDx && !c1.otherHdrTool);
        const auto c2 = gamehdr::ScanModuleConflicts({ "game.exe", "reshade64.dll" });
        Check("conflict-reshade", c2.reShadeOrRenoDx);
        const auto c3 = gamehdr::ScanModuleConflicts({ "game.exe", "SpecialK64.dll" });
        Check("conflict-other", !c3.reShadeOrRenoDx && c3.otherHdrTool);
        const auto c4 = gamehdr::ScanModuleConflicts({ "game.exe", "d3d12.dll", "dxgi.dll" });
        Check("conflict-clean", !c4.reShadeOrRenoDx && !c4.otherHdrTool);

        // Requires-PQ output policy with a Game HDR profile that requests it.
        profile::Profile pqProf = MakeTestProfile();
        pqProf.requiresPqOutput = true;
        pqProf.id = "gamepq";
        pqProf.exeNames = { "*.exe" };
        WriteFile(tmp / "gamepq" / "profile.json", profile::ProfileToJson(pqProf));
        gamehdr::ReloadProfiles(); // env root also scans gamepq; DetectGame prefers gamea (stable? both imported, first sorted dir "gamea")
        q.hdrWorkMode = 2;
        Check("pq-game-legacy-when-not-selected", gamehdr::DesiredOutputPq(q, fsdr10, false) == false);
        gamehdr::Shutdown();
    }

    // ---------------- resource upgrade rules ----------------
    {
        using namespace resource_upgrade;
        Check("format-name-roundtrip", FormatFromName("R16G16B16A16_FLOAT") == DXGI_FORMAT_R16G16B16A16_FLOAT &&
                                           std::strcmp(NameFromFormat(DXGI_FORMAT_R8G8B8A8_UNORM), "R8G8B8A8_UNORM") == 0);
        Check("format-family", FormatFamily(DXGI_FORMAT_R8G8B8A8_TYPELESS) == FormatFamily(DXGI_FORMAT_R8G8B8A8_UNORM) &&
                                   FormatFamily(DXGI_FORMAT_R16G16B16A16_FLOAT) != FormatFamily(DXGI_FORMAT_R8G8B8A8_UNORM));
        Check("remap-view", RemapViewFormat(DXGI_FORMAT_R8G8B8A8_UNORM, DXGI_FORMAT_R8G8B8A8_TYPELESS,
                                            DXGI_FORMAT_R16G16B16A16_TYPELESS) == DXGI_FORMAT_R16G16B16A16_FLOAT);
        Check("remap-view-typed-target", RemapViewFormat(DXGI_FORMAT_R8G8B8A8_UNORM, DXGI_FORMAT_R8G8B8A8_UNORM,
                                                         DXGI_FORMAT_R16G16B16A16_FLOAT) == DXGI_FORMAT_R16G16B16A16_FLOAT);

        profile::ResourceUpgradeRule rule;
        rule.oldFormat = "R8G8B8A8_TYPELESS";
        rule.newFormat = "R16G16B16A16_FLOAT";
        rule.matchRenderTarget = true;
        rule.anyUsage = false;
        RuleSet set;
        set.enabled = true;
        set.rules.push_back(rule);

        D3D12_RESOURCE_DESC desc = {};
        desc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
        desc.Width = 1920;
        desc.Height = 1080;
        desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM; // family match for typeless rule
        desc.Flags = D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
        D3D12_CLEAR_VALUE cv = {};
        cv.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        cv.Color[0] = 1.0f;
        D3D12_RESOURCE_DESC outDesc = {};
        D3D12_CLEAR_VALUE outClear = {};
        bool hasClear = false;
        const bool up = TransformResourceDesc(set, &desc, &cv, &outDesc, &outClear, &hasClear);
        Check("resource-upgrade-match", up && outDesc.Format == DXGI_FORMAT_R16G16B16A16_FLOAT);
        Check("resource-upgrade-clear", hasClear && outClear.Format == DXGI_FORMAT_R16G16B16A16_FLOAT &&
                                            Near(outClear.Color[0], 1.0, 1e-9));

        D3D12_RESOURCE_DESC noRt = desc;
        noRt.Flags = static_cast<D3D12_RESOURCE_FLAGS>(0);
        Check("resource-upgrade-usage-filter", !TransformResourceDesc(set, &noRt, nullptr, &outDesc, &outClear, &hasClear));
        D3D12_RESOURCE_DESC noFmt = desc;
        noFmt.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
        Check("resource-upgrade-format-filter", !TransformResourceDesc(set, &noFmt, nullptr, &outDesc, &outClear, &hasClear));
        D3D12_RESOURCE_DESC dimRule = desc;
        RuleSet sized = set;
        sized.rules[0].width = 1024;
        sized.rules[0].height = 32;
        Check("resource-upgrade-dimension-filter", !TransformResourceDesc(sized, &dimRule, nullptr, &outDesc, &outClear, &hasClear));
        dimRule.Width = 1024;
        dimRule.Height = 32;
        Check("resource-upgrade-dimension-match", TransformResourceDesc(sized, &dimRule, nullptr, &outDesc, &outClear, &hasClear));
        RuleSet disabled = set;
        disabled.enabled = false;
        Check("resource-upgrade-disabled", !TransformResourceDesc(disabled, &desc, nullptr, &outDesc, &outClear, &hasClear));

        auto dynamic=set;
        auto& target=dynamic.rules.front();
        target.dimension=2;
        target.clone2d=true;
        target.sizeMode="backbuffer";
        auto scene=desc;
        scene.MipLevels=scene.DepthOrArraySize=scene.SampleDesc.Count=1;
        Check("unknown-output",!MatchRule(dynamic,scene));
        dynamic.outputWidth=1920;
        dynamic.outputHeight=1080;
        Check("native-output",MatchRule(dynamic,scene)!=nullptr);
        scene.Width=1440;
        scene.Height=810;
        Check("not-native",!MatchRule(dynamic,scene));
        target.sizeMode="scale";
        target.scalePercent=75;
        Check("scaled-output",MatchRule(dynamic,scene)!=nullptr);
        target.sizeMode="aspect";
        scene.Height=811;
        Check("rounded-aspect",MatchRule(dynamic,scene)!=nullptr);
        scene.Height=900;
        Check("wrong-aspect",!MatchRule(dynamic,scene));
        scene.Height=810;
        auto volume=scene;
        volume.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE3D;
        volume.Width=volume.Height=volume.DepthOrArraySize=32;
        Check("exclude-lut",!MatchRule(dynamic,volume));
        auto depth=scene;
        depth.Flags=D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL;
        Check("exclude-depth",!MatchRule(dynamic,depth));
        target.creationIndex=1;
        auto deny=target;
        deny.exclude=true;
        deny.sizeMode="fixed";
        deny.width=1440;
        deny.height=810;
        dynamic.rules.push_back(deny);
        Check("exclude-ui-size",!MatchRule(dynamic,scene));
        dynamic.rules.pop_back();
        dynamic.outputWidth=dynamic.outputHeight=0;
        SetActiveRules(dynamic);
        ObserveOutput(&set,1920,1080);
        ObserveOutput(&scene,800,600);
        auto allocate=[&](){
            bool paired=false;
            return TransformCreate(&scene,nullptr,&outDesc,nullptr,nullptr,&paired) && paired;
        };
        Check("creation-index",!allocate() && allocate() && !allocate());
        ResizeOutput(&set,1920,1080);
        Check("index-after-resize",!allocate() && allocate());
        ForgetOutput(&set);
        Check("forget-output",!allocate());
        // Runtime registry + view remap helpers.
        SetActiveRules(set);
        Check("resource-active", IsActive() && GetActiveRules().rules.size() == 1);
        RegisterResource(reinterpret_cast<ID3D12Resource*>(static_cast<uintptr_t>(0x1000)),
                         DXGI_FORMAT_R8G8B8A8_TYPELESS, DXGI_FORMAT_R16G16B16A16_FLOAT);
        D3D12_SHADER_RESOURCE_VIEW_DESC srvIn = {};
        srvIn.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        srvIn.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
        D3D12_SHADER_RESOURCE_VIEW_DESC srvTmp = {};
        const D3D12_SHADER_RESOURCE_VIEW_DESC* srvOut = nullptr;
        Check("resource-view-remap",
              RemapSrvDesc(reinterpret_cast<ID3D12Resource*>(static_cast<uintptr_t>(0x1000)), &srvIn, &srvTmp, &srvOut) &&
                  srvOut && srvOut->Format == DXGI_FORMAT_R16G16B16A16_FLOAT);
        ForgetResource(reinterpret_cast<ID3D12Resource*>(static_cast<uintptr_t>(0x1000)));
        srvOut = nullptr;
        Check("resource-view-no-remap",
              !RemapSrvDesc(reinterpret_cast<ID3D12Resource*>(static_cast<uintptr_t>(0x1000)), &srvIn, &srvTmp, &srvOut));
        ClearRegistry();
        SetActiveRules(RuleSet{});
    }

    // ---------------- importer output validation ----------------
    if (!importerOut.empty()) {
        const fs::path out = fs::u8path(importerOut);
        std::error_code ec;
        bool foundDemo = false;
        for (const auto& entry : fs::directory_iterator(out / "Profiles", ec)) {
            if (!entry.is_directory(ec))
                continue;
            profile::Profile p;
            std::string err;
            const bool ok = profile::LoadProfileDir(entry.path().u8string(), &p, &err);
            Check(("importer-load-" + p.id).c_str(), ok && p.error.empty());
            if (ok && p.id == "demo") {
                foundDemo = true;
                const profile::SettingDef* tm = profile::FindSetting(p, "toneMapType");
                Check("importer-demo-settings", tm && Near(tm->defaultValue, 1.0, 1e-9) &&
                                                    profile::FindSetting(p, "toneMapPeakNits") != nullptr &&
                                                    profile::FindSetting(p, "colorGradeContrast") != nullptr);
                Check("importer-demo-baseline", profile::FindSetting(p, "toneMapGameNits") &&
                                                    profile::FindSetting(p, "toneMapUINits"));
                Check("importer-demo-params", p.paramsRegister == 13 && p.paramsSpace == 50);
                Check("importer-demo-resource", p.resourceRules.size() == 1 &&
                                                    p.resourceRules[0].oldFormat == "R8G8B8A8_TYPELESS" &&
                                                    p.resourceRules[0].newFormat == "R16G16B16A16_FLOAT" &&
                                                    p.resourceRules[0].matchRenderTarget);
                Check("importer-demo-shader", p.shaders.size() == 1 && p.shaders[0].hash == "crc32:1234abcd" &&
                                                  p.shaders[0].upstreamHash == "0x1234ABCD" &&
                                                  p.shaders[0].status == "needs-conversion" && !p.shaders[0].enabled);
                Check("importer-demo-unverified", !p.verified && p.status == "imported" && !p.exeNames.empty());
                Check("importer-demo-contract", std::strstr(profile::ProfileToJson(p).c_str(), "\"commit\"") != nullptr);
            }
        }
        Check("importer-demo-present", foundDemo);
    }
    if (!bundledDir.empty()) {
        const fs::path root = fs::u8path(bundledDir) / "Profiles";
        std::error_code ec;
        int count = 0;
        int failCount = 0;
        for (const auto& entry : fs::directory_iterator(root, ec)) {
            if (!entry.is_directory(ec))
                continue;
            profile::Profile p;
            std::string err;
            if (!profile::LoadProfileDir(entry.path().u8string(), &p, &err) || !p.error.empty())
                ++failCount;
            ++count;
            std::printf("  bundled profile %s: tier=%s settings=%zu shaders=%zu rules=%zu\n", p.id.c_str(),
                        p.tier.c_str(), p.settings.size(), p.shaders.size(), p.resourceRules.size());
            if (p.id == "unchartedlotc") {
                Check("bundled-converted-params",
                      p.shaders.size() == 1 && p.shaders[0].status == "converted" && p.shaders[0].enabled &&
                          p.shaders[0].paramsRegister == 0 && p.shaders[0].paramsSpace == 0 &&
                          profile::HasUsableShader(p) && p.shaders[0].hash == "crc32:545b3706");
                Check("bundled-converted-unverified", !p.verified);
            }
            if (p.id == "silverpalace") {
                const bool detectOk =
                    profile::DetectGame(std::vector<profile::Profile>{ p }, "SilverPalaceClient-Win64-Shipping.exe", {}) != nullptr &&
                    profile::DetectGame(std::vector<profile::Profile>{ p }, "OtherGame.exe", {}) == nullptr;
                Check("bundled-silverpalace-detect",
                      detectOk && p.UsesUeLut() && p.settings.size() == 25 && std::any_of(p.settings.begin(),p.settings.end(),[](const auto& d){return d.key=="subtitleOffset" && d.defaultValue==0;}) && !p.verified && p.gameHdr &&
                          p.exeNames.size() == 1 && p.exeNames[0] == "SilverPalaceClient-Win64-Shipping.exe");
                int psRules = 0, csRules = 0, badRules = 0;
                for (const auto& sr : p.shaders) {
                    if (sr.stage == "ps")
                        ++psRules;
                    else if (sr.stage == "cs")
                        ++csRules;
                    if (!sr.enabled || sr.status != "converted" || sr.hash.rfind("crc32:", 0) != 0 ||
                        sr.replacementFile.rfind("shaders/", 0) != 0)
                        ++badRules;
                }
                Check("bundled-silverpalace-ue-extended",
                      p.shaders.size() == 95 && psRules == 84 && csRules == 11 && badRules == 0 &&
                          profile::HasUsableShader(p) && !p.handlesToneMap &&
                          p.requiresPqOutput && p.shaderReplacements &&
                          p.upstreamRepo.find("clshortfuse/renodx") != std::string::npos &&
                          p.upstreamCommit == "bfdb52d3c75a943690ab8eb9e6716bc2ed509492" &&
                          p.upstreamPath == "src/games/unrealengine");
                // beta.7: only the 32^3 R10G10B10A2 3D LUT volume is upgraded;
                // 2D render-target families are not upgraded (crash without
                // resource/view cloning).
                Check("bundled-silverpalace-resource-rules",
                      p.resourceRules.size() == 1 && p.resourceRules[0].oldFormat == "R10G10B10A2_UNORM" &&
                          p.resourceRules[0].newFormat == "R16G16B16A16_FLOAT" && p.resourceRules[0].width == 32 &&
                          p.resourceRules[0].height == 32 && p.resourceRules[0].dimension == 3 &&
                          !p.resourceRules[0].ignoreSize && p.resourceRules[0].anyUsage);
                const profile::SettingDef* cdef = profile::FindSetting(p, "colorGradeContrast");
                const profile::SettingDef* sdef = profile::FindSetting(p, "colorGradeSaturation");
                const profile::SettingDef* hdef = profile::FindSetting(p, "colorGradeHighlights");
                const profile::SettingDef* shdef = profile::FindSetting(p, "colorGradeShadows");
                const profile::SettingDef* edef = profile::FindSetting(p, "colorGradeExposure");
                Check("bundled-silverpalace-grade-range",
                      cdef && sdef && hdef && shdef && edef && Near(cdef->defaultValue, 1.0, 1e-9) &&
                          Near(cdef->minValue, 0.0, 1e-9) && Near(cdef->maxValue, 2.0, 1e-9) &&
                          Near(cdef->parseScale, 1.0, 1e-9) && cdef->step <= 0.01 + 1e-9 &&
                          Near(sdef->defaultValue, 1.0, 1e-9) && Near(sdef->maxValue, 2.0, 1e-9) &&
                          Near(sdef->parseScale, 1.0, 1e-9) && Near(hdef->defaultValue, 1.0, 1e-9) &&
                          Near(hdef->maxValue, 2.0, 1e-9) && Near(shdef->defaultValue, 1.0, 1e-9) &&
                          Near(shdef->maxValue, 2.0, 1e-9) && Near(edef->defaultValue, 1.0, 1e-9) &&
                          Near(edef->parseScale, 1.0, 1e-9));
            }
            if (p.id == "1000xresist" && !p.shaders.empty()) {
                Check("bundled-unconverted-params", p.shaders[0].paramsRegister == 13 &&
                                                        p.shaders[0].paramsSpace == 50 &&
                                                        p.shaders[0].status == "needs-conversion");
                Check("bundled-resource-rules",
                      p.resourceRules.size() == 4 && p.resourceRules[0].oldFormat == "R11G11B10_FLOAT" &&
                          p.resourceRules[0].newFormat == "R16G16B16A16_FLOAT" && p.resourceRules[0].anyUsage &&
                          p.resourceRules[3].width == 640 && p.resourceRules[3].height == 360 &&
                          !p.resourceRules[3].ignoreSize);
            }
        }
        Check("bundled-profiles-valid", count >= 5 && failCount == 0);
    }

    std::printf("RESULT: %s\n", g_fail == 0 ? "PASS" : "FAIL");
    return g_fail == 0 ? 0 : 1;
}
