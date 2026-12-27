"""Exercise a real DXC conversion, incremental add/remove, and archive integrity."""
import json
from pathlib import Path
import subprocess
import sys
import tempfile
import zipfile

from reno_convert import translate
from reno_sync import sync, verify
from reno_audit import audit, reflect
from reno_package import prepare, CHECKS
from reno_ue import build as build_ue

SOURCE = """
struct ShaderInjectData { float tone_map_exposure; float custom_gain; };
cbuffer injectedBuffer : register(b13,space50) {
    ShaderInjectData shader_injection : packoffset(c0);
}
#pragma warning(disable: 3571)
float4 main(float4 pos : SV_Position) : SV_Target {
    return float4(shader_injection.tone_map_exposure, shader_injection.custom_gain, pos.x, 1);
}
"""
ADDON = """
auto settings = CreateDefaultSettings({{"ColorGradeExposure", &shader_injection.tone_map_exposure}});
auto item = new renodx::utils::settings::Setting{
    .key = "CustomGain",
    .binding = &shader_injection.custom_gain,
    .default_value = 50.f,
    .parse = [](float value) { return value * 0.02f; },
};
"""


def run(dxc):
    try:
        translate(SOURCE)
    except ValueError as exc:
        assert "custom_gain" in str(exc)
    else:
        raise AssertionError("Unknown field accepted")
    with tempfile.TemporaryDirectory() as tmp:
        base = Path(tmp)
        repo, work = base/"source", base/"output"
        repo.mkdir()

        def git(*args):
            subprocess.run(["git","-C",repo,*args],check=True)

        def build():
            git("add","src")
            git("-c","user.name=QA","-c","user.email=qa@example.invalid","commit","-qm","fixture")
            sync(work, dxc, repo)
            state = json.loads((work/"state.json").read_bytes())
            return state, (work/state["report"]).parent

        git("init","-q")
        game = repo/"src/games/first"
        game.mkdir(parents=True)
        (game/"addon.cpp").write_text(ADDON + """
auto start = std::chrono::steady_clock::now();
void OnPresent() {
    auto end = std::chrono::steady_clock::now();
    shader_injection.elapsedTime = std::chrono::duration_cast<std::chrono::milliseconds>(end-start).count();
}
reshade::register_event<reshade::addon_event::present>(OnPresent);
""")
        (game/"legacy_0x00000004.ps_4_0.hlsl").write_text(SOURCE)
        (game/"legacy_0x00000005.ps_5_0.hlsl").write_text(SOURCE)
        (game/"dispatch_0x00000006.cs_5_0.hlsl").write_text(SOURCE.split("float4 main")[0] + """
RWStructuredBuffer<float> output : register(u0);
[numthreads(1,1,1)] void main() {
    output[0] = shader_injection.custom_gain + shader_injection.elapsedTime;
}
""")
        (game/"final_0x12345678.ps_6_0.hlsl").write_text(SOURCE)
        state, out = build()
        assert audit(work/"state.json",dxc,base/"audit.md")==0
        package = work/state["catalog"]["first"]["file"]
        with zipfile.ZipFile(package) as z:
            p = json.loads(z.read("CameraFilters/Profiles/first/profile.json"))
            assert p["params"]["present_elapsed_ms"] == "elapsedTime"
            assert {s["auto_model"] for s in p["shaders"]} == {"ps_6_0","cs_6_0"}
            assert len(p["shaders"]) == 4
            assert p["params"]["extra"]["custom_gain"] == 0
            assert any(d["parse_scale"] == 0.02 for d in p["settings"])
            assert p["shaders"][0]["params_space"] == 50
            assert not any(f.endswith("settings.json") for f in z.namelist())
        try:
            reflect(dxc,out/"Profiles/first"/p["shaders"][0]["file"],dict(p["shaders"][0],params_space=12))
        except ValueError:
            pass
        else:
            raise AssertionError("Mismatched space not caught")
        dump = subprocess.check_output([dxc,"-dumpbin",next((out/"Profiles/first/shaders").glob("*.cso"))])
        assert b"GameHdrParams" in dump and b"injectedBuffer" not in dump
        qa = prepare(work/"state.json","first","Example.exe",base/"qa")
        with zipfile.ZipFile(qa) as z:
            p = json.loads(z.read("CameraFilters/Profiles/first/profile.json"))
            assert p["status"] == "qa-local" and not p["verified"]
        review = next((base/"qa").glob("*review.json"))
        try:
            prepare(work/"state.json","first","Example.exe",base/"qa",review)
        except ValueError:
            pass
        else:
            raise AssertionError("Incomplete review accepted")
        record = json.loads(review.read_bytes())
        record.update(game_build="synthetic",test_notes="fixture",**dict.fromkeys(CHECKS,True))
        review.write_text(json.dumps(record))
        release = prepare(work/"state.json","first","Example.exe",base/"qa",review)
        from reno_database import build as pack_database
        destination=base/"GameHDR.cfpak"
        assert pack_database(destination,[release],builtin=())[0]["exe"]==["Example.exe"]
        saved=destination.read_bytes()
        try:
            pack_database(destination,[qa],builtin=())
            raise AssertionError("QA profile accepted")
        except ValueError:
            assert destination.read_bytes()==saved
        with zipfile.ZipFile(release) as z:
            assert json.loads(z.read("CameraFilters/Profiles/first/profile.json"))["verified"]
        sync(work,dxc,repo)
        assert len(list(work.glob("*/manifest.json"))) == 1
        spec = dict(id="ue_fixture",ue_version="5",exe_names=["Fixture.exe"],path_hints=["Fixture"])
        (base/"lutdraw.txt").write_text("crc=84D27EB9 t=5\ncrc=8C21FCA8 t=6\n")
        plain = build_ue(spec,base,base/"plain")
        with zipfile.ZipFile(plain) as z:
            p = json.loads(z.read("CameraFilters/Profiles/ue_fixture/profile.json"))
            assert len(p["shaders"])==2 and not p["resource_rules"] and not p["capabilities"]["gpu_lut_replay"]
        native = build_ue(dict(spec,fp16=True,native_lut_clone=True),base,base/"fp16")
        with zipfile.ZipFile(native) as z:
            p = json.loads(z.read("CameraFilters/Profiles/ue_fixture/profile.json"))
            assert p["capabilities"]["native_lut_clone"] and p["capabilities"]["replay_opt_in"]
        (base/"dispatch.txt").write_text("crc=00251631 groups=8,8,8 t=8\n")
        mixed = build_ue(spec,base,base/"mixed")
        with zipfile.ZipFile(mixed) as z:
            p = json.loads(z.read("CameraFilters/Profiles/ue_fixture/profile.json"))
            assert len(p["shaders"]) == 3
        try:
            build_ue(dict(spec,fp16=True),base,base/"unsafe")
        except ValueError:
            pass
        else:
            raise AssertionError("Unmatched CS allowed for replay")
        for version,crc in (("4.27","436CE001"),("5.4.1","24132875")):
            other = base/version
            other.mkdir()
            (other/"lutdraw.txt").write_text("crc="+crc+" t=3\n")
            built = build_ue(dict(spec,ue_version=version,fp16=True),other,other)
            with zipfile.ZipFile(built) as z:
                p = json.loads(z.read("CameraFilters/Profiles/ue_fixture/profile.json"))
                assert p["capabilities"]["replay_crc32"]==crc
                assert not p["capabilities"]["swapchain_upgrade"]
        second = game.parent/"second"
        second.mkdir()
        (second/"addon.cpp").write_text("// added")
        state2, out2 = build()
        assert json.loads((out2/"delta.json").read_bytes())["added"] == ["second"]
        assert state["catalog"] == state2["catalog"]
        (game/"addon.cpp").unlink()
        state3, out3 = build()
        assert not state3["catalog"]
        assert json.loads((out3/"delta.json").read_bytes())["removed"] == ["first"]
        with zipfile.ZipFile(package,"a") as z:
            z.writestr("settings.json", "bad")
        try:
            verify(package,state["commit"])
        except ValueError:
            pass
        else:
            raise AssertionError("Unexpected file accepted")
        clone = repo/"src/games/clone"
        clone.mkdir()
        (clone/"final_0x11111111.ps_5_0.hlsl").write_text(
            "float4 main(float4 pos:SV_Position):SV_Target { return pos; }")
        simple = """
renodx::mods::shader::CustomShaders custom_shaders = {__ALL_CUSTOM_SHADERS};
renodx::mods::shader::force_pipeline_cloning = true;
renodx::mods::shader::Use(fdw_reason, custom_shaders);
"""
        (clone/"addon.cpp").write_text(simple)
        state4, _ = build()
        assert "clone" in state4["catalog"]
        for extra in ("reshade::register_event<reshade::addon_event::present>(OnCustom);",
                      "renodx::mods::swapchain::use_resource_cloning = true;"):
            (clone/"addon.cpp").write_text(simple + extra)
            state5, _ = build()
            assert "clone" not in state5["catalog"]
        pair_source=simple+"""
renodx::mods::swapchain::use_resource_cloning = true;
swap_chain_upgrade_targets.push_back({
    .old_format = r8g8b8a8_unorm,
    .new_format = r16g16b16a16_float,
    .dimensions = {.width=1920,.height=1080},
    .usage_include = render_target,
});
"""
        for snippet,expected in [(pair_source,True),(pair_source.replace("1920","0"),False),
                                 (pair_source.replace("render_target","shader_resource"),False)]:
            (clone/"addon.cpp").write_text(snippet)
            state_pair,out_pair=build()
            assert "clone" not in state_pair["catalog"]
            rule=json.loads((out_pair/"Profiles/clone/profile.json").read_bytes())["resource_rules"][0]
            assert rule.get("clone_2d",False)==expected
        for dims,mode,paired in [
                (".aspect_ratio=SwapChainUpgradeTarget::BACK_BUFFER","aspect",True),
                (".aspect_ratio=16.f / 9.f","16:9",True),
                (".dimensions={.width=Target::BACK_BUFFER,.height=Target::BACK_BUFFER}","backbuffer",True),
                (".dimensions={.width=32,.height=32,.depth=32}","fixed",False),
                (".aspect_ratio=variable","fixed",False)]:
            (clone/"addon.cpp").write_text(pair_source.replace(".dimensions = {.width=1920,.height=1080}",dims+", .index=0"))
            state_pair,out_pair=build()
            assert "clone" not in state_pair["catalog"]
            rule=json.loads((out_pair/"Profiles/clone/profile.json").read_bytes())["resource_rules"][0]
            assert rule["size_mode"]==mode and rule["creation_index"]==0 and rule.get("clone_2d",False)==paired
        dynamic=repo/"src/games/dynamicclone"
        dynamic.mkdir()
        (dynamic/"grade_0x44000011.ps_6_0.hlsl").write_text(SOURCE)
        injected=simple.replace("fdw_reason, custom_shaders);","fdw_reason, custom_shaders, &shader_injection);")
        (dynamic/"addon.cpp").write_text(ADDON+injected)
        candidates,out_dynamic=build()
        assert "dynamicclone" in candidates["catalog"]
        cap=json.loads((out_dynamic/"Profiles/dynamicclone/profile.json").read_bytes())["capabilities"]
        assert cap["graphics_cbv_required"] and cap["dx12_pso_clone"]
        (dynamic/"addon.cpp").write_text(ADDON+injected+"on_preset_changed_callbacks.emplace_back(&Custom);")
        assert "dynamicclone" not in build()[0]["catalog"]
        from renodx_importer import callback_keys,display_callback,clone_required
        assert not clone_required("// use_resource_cloning=true;\nuse_resource_cloning = false;", "use_resource_cloning")
        assert clone_required("use_resource_cloning = flag;", "use_resource_cloning")
        keys=callback_keys('settings=JoinSettings({CreateDefaultSettings({{"ToneMapType",&shader_injection.tm},'
                           '{"ToneMapPeakNits",&shader_injection.peak},{"ToneMapGameNits",&shader_injection.white}})})')
        code=("if(fired_on_init_swapchain)return;autopeak=renodx::utils::swapchain::GetPeakNits(swapchain);"
              "if(peak.has_value()){settings[2]->default_value=roundf(peak.value());}"
              "else{settings[2]->default_value=1000.f;}settings[2]->can_reset=true;"
              "settings[3]->default_value=fmin(renodx::utils::swapchain::ComputeReferenceWhite(settings[2]->default_value),203.f);"
              "fired_on_init_swapchain=true;")
        assert display_callback(code,keys)==["display_peak_default","rounded_peak","reference_white_203"]
        assert not display_callback(code,keys[:3])
        assert not display_callback(code+"CustomEffect();",keys)
        assert not display_callback(code.replace("203.f","400.f"),keys)
        (clone/"addon.cpp").write_text(simple+"void Frame(){ // intentionally empty\n }"+
            "reshade::register_event<reshade::addon_event::present>(Frame);")
        assert "clone" in build()[0]["catalog"]
        callbacks=repo/"src/games/callbacks"
        callbacks.mkdir()
        (callbacks/"shared.h").write_text("#define CUSTOM_RANDOM shader_injection.custom_random\n")
        (callbacks/"grain_0xABCDEF12.ps_6_0.hlsl").write_text(
            SOURCE.replace("custom_gain","custom_random").replace("shader_injection","injectedData"))
        init = """
new Setting{ .key = "ToneMapPeakNits", .default_value = 1000.f, .min = 100.f, .max = 4000.f, };
void Init() {
  if (fired_on_init_swapchain) return;
  fired_on_init_swapchain=true;
  auto peak=renodx::utils::swapchain::GetPeakNits(swapchain);
  if(peak.has_value()){settings[0]->default_value=peak.value();settings[0]->can_reset=true;}
}
void Frame(){
  static std::mt19937 random_generator(std::chrono::system_clock::now().time_since_epoch().count());
  static auto random_range = static_cast<float>(std::mt19937::max() - std::mt19937::min());
  CUSTOM_RANDOM = static_cast<float>(random_generator() + std::mt19937::min()) / random_range;
}
reshade::register_event<reshade::addon_event::init_swapchain>(Init);
reshade::register_event<reshade::addon_event::present>(Frame);
"""
        (callbacks/"addon.cpp").write_text(init)
        state6,out6=build()
        profile=json.loads((out6/"Profiles/callbacks/profile.json").read_bytes())
        assert profile["capabilities"]["present_random"] and profile["capabilities"]["display_peak_default"]
        assert "callbacks" in state6["catalog"]
        assert "cfxParams[4].w" in next((out6/"Profiles/callbacks/shaders").glob("*.hlsl")).read_text()
        (callbacks/"addon.cpp").write_text(init.replace(" / random_range;", " / random_range; CustomEffect();"))
        assert "callbacks" not in build()[0]["catalog"]
    print("PASS: legacy PS, CS, callback, PSO clone, UE, slots, delta and packages")


if __name__ == "__main__":
    run(Path(sys.argv[1]).resolve())
