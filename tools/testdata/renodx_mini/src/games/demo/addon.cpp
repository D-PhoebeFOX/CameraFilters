// Fixture for tools/renodx_importer.py offline tests (not real game code).
#include <include/reshade.hpp>
#include "../../mods/shader.hpp"
#include "../../mods/swapchain.hpp"
#include "./shared.h"

namespace {
renodx::mods::shader::CustomShaders custom_shaders = {
    CustomShaderEntry(0x1234ABCD),
};

renodx::utils::settings::Settings settings = {
    new renodx::utils::settings::Setting{
        .key = "toneMapType",
        .binding = &shader_injection.tone_map_type,
        .value_type = renodx::utils::settings::SettingValueType::INTEGER,
        .default_value = 1.f,
        .label = "Tone Mapper",
        .section = "Tone Mapping",
        .tooltip = "Fixture tone mapper",
        .labels = {"Vanilla", "RenoDRT"},
        .parse = [](float value) { return value * 1.f; },
    },
    new renodx::utils::settings::Setting{
        .key = "toneMapPeakNits",
        .binding = &shader_injection.peak_nits,
        .default_value = 1000.f,
        .label = "Peak Brightness",
        .section = "Tone Mapping",
        .min = 48.f,
        .max = 4000.f,
    },
    new renodx::utils::settings::Setting{
        .key = "colorGradeContrast",
        .binding = &shader_injection.contrast,
        .default_value = 50.f,
        .label = "Contrast",
        .section = "Color Grading",
        .max = 100.f,
        .parse = [](float value) { return value * 0.02f; },
    },
};

} // namespace

BOOL APIENTRY DllMain(HMODULE h_module, DWORD fdw_reason, LPVOID lpv_reserved) {
  if (fdw_reason == DLL_PROCESS_ATTACH) {
    renodx::mods::shader::expected_constant_buffer_index = 13;
    renodx::mods::shader::expected_constant_buffer_space = 50;
    renodx::mods::shader::force_pipeline_cloning = true;
    renodx::mods::swapchain::swap_chain_upgrade_targets.push_back({
        .old_format = reshade::api::format::r8g8b8a8_typeless,
        .new_format = reshade::api::format::r16g16b16a16_float,
        .usage_include = reshade::api::resource_usage::render_target,
    });
  }
  return TRUE;
}
